#include "Fans.h"
#include <Arduino.h>
#include "WifiConfig.h"
#include <string.h>

namespace {
constexpr uint8_t pwmPins[] = {D1, D2};
constexpr uint8_t tachPins[] = {D5, D6};
constexpr uint8_t fanCount = sizeof(pwmPins) / sizeof(pwmPins[0]);
constexpr uint8_t tachPulsesPerRevolution = 2;
constexpr uint32_t pwmFrequency = 25000;
constexpr uint16_t pwmRange = 1000;
constexpr uint32_t normalSamplePeriodMs = 1000;
constexpr uint32_t testSamplePeriodMs = 1000;
constexpr uint32_t testStepPeriodMs = 30000;
constexpr uint32_t testSettlingPeriodMs = 5000;
constexpr uint8_t testSpeeds[] = {100, 75, 50, 25, 1, 0};
constexpr uint8_t testStepCount = sizeof(testSpeeds) / sizeof(testSpeeds[0]);

volatile uint32_t pulses[2] = {};
Logger* logger = nullptr;
unsigned long lastSample = 0;
Fans::State fanStates[Fans::count];
uint32_t stateRevision = 0;
PiController controllers[Fans::count];
PiParameters parameters[Fans::count];
FanHealth health[Fans::count];
FanHealthParameters healthParams[Fans::count];
bool forced[Fans::count] = {};
uint8_t desiredOutput[Fans::count] = {}, manualSpeed[Fans::count] = {};
bool automaticDiagnostics = false;
uint32_t healthVersion = 0;

void regulate(uint8_t i, float elapsedSeconds);
void synchronizeOverrides();
void observeHealth(uint32_t now);

struct TachTestState {
    bool running = false;
    uint8_t step = 0;
    unsigned long stepStarted = 0;
    unsigned long nextSample = 0;
    unsigned long lastSample = 0;
    bool settled = false;
    uint32_t samples = 0;
    uint64_t totalPulses[2] = {};
    uint32_t measuredMs = 0;
    uint32_t minRpm[2] = {UINT32_MAX, UINT32_MAX};
    uint32_t maxRpm[2] = {};
} test;

void IRAM_ATTR tach1() { ++pulses[0]; }
void IRAM_ATTR tach2() { ++pulses[1]; }

uint8_t speedToFanPwm(uint8_t speedPercent) {
    if (speedPercent == 0) return 0;
    return static_cast<uint8_t>(10 +
                                (static_cast<uint16_t>(speedPercent - 1) * 90) / 99);
}

void applySpeed(uint8_t channel, uint8_t speedPercent) {
    desiredOutput[channel]=speedPercent;
    if(forced[channel]) speedPercent=100;
    const uint8_t fanPwmPercent = speedToFanPwm(speedPercent);
    // Il transistor open-collector inverte il comando applicato al GPIO.
    const uint8_t gpioPwmPercent = static_cast<uint8_t>(100 - fanPwmPercent);
    const uint16_t value = static_cast<uint16_t>(gpioPwmPercent) * pwmRange / 100;
    analogWrite(pwmPins[channel], value);
    fanStates[channel].speed = speedPercent;
    fanStates[channel].pwm = fanPwmPercent;
    ++stateRevision;
}

void setSpeed(uint8_t speedPercent) {
    for (uint8_t i = 0; i < fanCount; ++i) applySpeed(i, speedPercent);
}

void regulate(uint8_t i, float elapsedSeconds) {
    auto& s = fanStates[i];
    if (!s.piMode || forced[i]) return;
    const float output = controllers[i].update(s.targetRpm, s.rpm, elapsedSeconds, parameters[i]);
    applySpeed(i, static_cast<uint8_t>(roundf(output)));
}

bool requestedActive(uint8_t i) {
    return fanStates[i].piMode?fanStates[i].targetRpm>0:manualSpeed[i]>0;
}

void synchronizeOverrides() {
    bool anyFault=false;
    for(uint8_t i=0;i<Fans::count;++i) if(health[i].alarm() && requestedActive(i)) anyFault=true;
    for(uint8_t i=0;i<Fans::count;++i) {
        const bool next=!test.running && (automaticDiagnostics?anyFault:
            (health[i].alarm() && requestedActive(i)));
        if(next==forced[i]) continue;
        forced[i]=next;
        ++healthVersion;
        if(next) {
            applySpeed(i,desiredOutput[i]);
        } else {
            controllers[i].reset(desiredOutput[i]);
            if(fanStates[i].piMode) regulate(i,0);
            else applySpeed(i,manualSpeed[i]);
        }
    }
}

void observeHealth(uint32_t now) {
    for(uint8_t i=0;i<Fans::count;++i) {
        const bool previousAlarm=health[i].alarm();
        const char* previousStatus=health[i].status();
        health[i].update(now,requestedActive(i),fanStates[i].piMode,
            fanStates[i].targetRpm,fanStates[i].rpm,healthParams[i]);
        if(previousAlarm!=health[i].alarm() || strcmp(previousStatus,health[i].status())) {
            ++healthVersion;
            if(logger) logger->printf(health[i].alarm()?Logger::Level::ERROR:Logger::Level::INFO,
                "FAN HEALTH F%u state=%s alarm=%u cause=%s\r\n",
                i+1,health[i].status(),health[i].alarm(),health[i].reason());
        }
    }
    synchronizeOverrides();
}

void resetPulses() {
    noInterrupts();
    for (uint8_t i = 0; i < fanCount; ++i) pulses[i] = 0;
    interrupts();
}

void readRpm(uint32_t rpm[2], uint32_t elapsedMs, uint32_t* rawCounts = nullptr) {
    uint32_t counts[2];
    noInterrupts();
    for (uint8_t i = 0; i < fanCount; ++i) {
        counts[i] = pulses[i];
        pulses[i] = 0;
    }
    interrupts();

    for (uint8_t i = 0; i < fanCount; ++i) {
        if (rawCounts != nullptr) rawCounts[i] = counts[i];
        rpm[i] = static_cast<uint32_t>(
            static_cast<uint64_t>(counts[i]) * 60000ULL /
            elapsedMs / tachPulsesPerRevolution);
        fanStates[i].rpm = rpm[i];
        fanStates[i].rpmValid = true;
    }
    ++stateRevision;
}

void logRpm(const char* prefix, const uint32_t rpm[2]) {
    if (logger != nullptr) {
        logger->printf(Logger::Level::INFO, "%s %lu, %lu RPM\r\n",
                       prefix, static_cast<unsigned long>(rpm[0]),
                       static_cast<unsigned long>(rpm[1]));
    }
}

void finishTestStep() {
    const uint8_t speed = testSpeeds[test.step];
    const uint8_t fanPwm = speedToFanPwm(speed);
    if (logger != nullptr) {
        if (test.samples == 0 || test.measuredMs == 0) {
            logger->printf(Logger::Level::ERROR,
                           "TACH TEST velocita %u%%: nessun campione valido\r\n", speed);
            return;
        }
        logger->printf(Logger::Level::INFO,
                       "TACH TEST velocita %u%% (PWM ventola %u%%): "
                       "ventola 1 min/avg/max %lu/%lu/%lu RPM, "
                       "ventola 2 min/avg/max %lu/%lu/%lu RPM (%lu campioni, %lu ms; assestamento escluso)\r\n",
                       speed,
                       fanPwm,
                       static_cast<unsigned long>(test.minRpm[0]),
                       static_cast<unsigned long>(test.totalPulses[0] * 60000ULL /
                                                  test.measuredMs / tachPulsesPerRevolution),
                       static_cast<unsigned long>(test.maxRpm[0]),
                       static_cast<unsigned long>(test.minRpm[1]),
                       static_cast<unsigned long>(test.totalPulses[1] * 60000ULL /
                                                  test.measuredMs / tachPulsesPerRevolution),
                       static_cast<unsigned long>(test.maxRpm[1]),
                       static_cast<unsigned long>(test.samples),
                       static_cast<unsigned long>(test.measuredMs));
    }
}
}

void Fans::begin(Logger& outputLogger) {
    logger = &outputLogger;
    analogWriteFreq(pwmFrequency);
    analogWriteRange(pwmRange);
    for (uint8_t pin : pwmPins) {
        pinMode(pin, OUTPUT);
    }
    setSpeed(0);
    for (uint8_t pin : tachPins) pinMode(pin, INPUT);
    attachInterrupt(digitalPinToInterrupt(tachPins[0]), tach1, FALLING);
    attachInterrupt(digitalPinToInterrupt(tachPins[1]), tach2, FALLING);
    lastSample = millis();
}

void Fans::update() {
    const unsigned long now = millis();
    if (test.running) {
        if (!test.settled && now - test.stepStarted >= testSettlingPeriodMs) {
            // Scarta anche la finestra che attraversa la fine dell'assestamento.
            resetPulses();
            test.lastSample = millis();
            test.nextSample = test.lastSample + testSamplePeriodMs;
            test.settled = true;
        } else if (static_cast<long>(now - test.nextSample) >= 0 ||
                   (test.settled && now - test.stepStarted >= testStepPeriodMs &&
                    now != test.lastSample)) {
            const uint32_t elapsed = now - test.lastSample;
            uint32_t rpm[2];
            uint32_t counts[2];
            readRpm(rpm, elapsed, counts);
            test.lastSample = now;
            if (test.settled) {
                ++test.samples;
                test.measuredMs += elapsed;
                for (uint8_t i = 0; i < fanCount; ++i) {
                    test.totalPulses[i] += counts[i];
                    if (rpm[i] < test.minRpm[i]) test.minRpm[i] = rpm[i];
                    if (rpm[i] > test.maxRpm[i]) test.maxRpm[i] = rpm[i];
                }
            }
            char prefix[64];
            snprintf(prefix, sizeof(prefix), "TACH TEST velocita %u%% [%s]:",
                     testSpeeds[test.step], test.settled ? "misura" : "assestamento");
            logRpm(prefix, rpm);
            // Nessun recupero di campioni fittizi se il loop arriva in ritardo.
            test.nextSample = now + testSamplePeriodMs;
        }

        if (now - test.stepStarted >= testStepPeriodMs) {
            finishTestStep();
            ++test.step;
            if (test.step >= testStepCount) {
                test.running = false;
                ++healthVersion;
                setSpeed(0);
                resetPulses();
                lastSample = millis();
                if (logger != nullptr) {
                    logger->printf(Logger::Level::INFO,
                                   "TACH TEST completato; ventole spente (velocita 0%%)\r\n");
                }
            } else {
                setSpeed(testSpeeds[test.step]);
                resetPulses();
                test.stepStarted = millis();
                test.lastSample = test.stepStarted;
                test.nextSample = test.stepStarted + testSamplePeriodMs;
                test.settled = false;
                test.samples = 0;
                test.measuredMs = 0;
                for (uint8_t i = 0; i < fanCount; ++i) {
                    test.totalPulses[i] = 0;
                    test.minRpm[i] = UINT32_MAX;
                    test.maxRpm[i] = 0;
                }
                if (logger != nullptr) {
                    logger->printf(Logger::Level::INFO,
                                   "TACH TEST: nuovo step velocita %u%% (PWM ventola %u%%) per 30 s\r\n",
                                   testSpeeds[test.step],
                                   speedToFanPwm(testSpeeds[test.step]));
                }
            }
        }
        return;
    }

    const unsigned long elapsed = now - lastSample;
    if (elapsed < normalSamplePeriodMs) return;
    uint32_t rpm[2];
    readRpm(rpm, elapsed);
    lastSample = now;
    observeHealth(now);
    for (uint8_t i = 0; i < fanCount; ++i) regulate(i, elapsed / 1000.0f);
    if (logger) {
        logger->printf(Logger::Level::INFO, "FAN CTRL t_ms=%lu dt_ms=%lu",
                       static_cast<unsigned long>(now), static_cast<unsigned long>(elapsed));
        for (uint8_t i = 0; i < fanCount; ++i) {
            const auto& s = fanStates[i];
            logger->printf(Logger::Level::INFO,
                " | F%u mode=%s ref=%u RPM measured=%lu RPM pwm=%u%% command=%u%% forced=%u",
                i + 1, s.piMode ? "PI" : "MANUAL", s.targetRpm,
                static_cast<unsigned long>(s.rpm), s.pwm, s.speed,forced[i]);
        }
        logger->printf(Logger::Level::INFO, "\r\n");
    }
}

void Fans::startTachTest() {
    if (test.running) return;
    for(uint8_t i=0;i<count;++i) {
        forced[i]=false;
        manualSpeed[i]=0;
        health[i].restartObservation();
    }
    ++healthVersion;
    for (uint8_t i = 0; i < count; ++i) {
        fanStates[i].piMode = false;
        fanStates[i].targetRpm = 0;
        controllers[i].reset();
    }
    test = TachTestState{};
    test.running = true;
    setSpeed(testSpeeds[0]);
    resetPulses();
    test.stepStarted = millis();
    test.lastSample = test.stepStarted;
    test.nextSample = test.stepStarted + testSamplePeriodMs;
    if (logger != nullptr) {
        logger->printf(Logger::Level::INFO,
                       "TACH TEST avviato: velocita 100/75/50/25/1%%, poi 0%%, "
                       "30 s ciascuna (primi 5 s esclusi dalle statistiche)\r\n");
    }
}

bool Fans::tachTestRunning() {
    return test.running;
}

bool Fans::setManualSpeed(uint8_t channel, uint8_t speed) {
    if (channel >= count || speed > 100 || test.running) return false;
    fanStates[channel].piMode = false;
    fanStates[channel].targetRpm = 0;
    controllers[channel].reset();
    manualSpeed[channel]=speed;
    applySpeed(channel, speed);
    if(speed==0) {
        health[channel].update(millis(),false,false,0,fanStates[channel].rpm,healthParams[channel]);
        ++healthVersion;
    }
    synchronizeOverrides();
    if (logger) logger->printf(Logger::Level::INFO,
        "Ventola %u: comando %u%%, PWM ventola %u%%\r\n",
        channel + 1, speed, fanStates[channel].pwm);
    return true;
}

const Fans::State& Fans::state(uint8_t channel) { return fanStates[channel]; }
uint32_t Fans::revision() { return stateRevision; }

bool Fans::setTargetRpm(uint8_t channel, uint16_t rpm) {
    if (channel >= count || rpm > maxTargetRpm || test.running) return false;
    auto& s = fanStates[channel];
    if (!s.piMode) controllers[channel].reset(s.speed);
    s.piMode = true;
    s.targetRpm = rpm;
    if(rpm==0) {
        health[channel].update(millis(),false,true,0,s.rpm,healthParams[channel]);
        ++healthVersion;
    }
    synchronizeOverrides();
    // Applica subito il proporzionale; l'integrale avanza solo su nuove misure.
    regulate(channel, 0);
    if (logger) logger->printf(Logger::Level::INFO,
        "Ventola %u: PI riferimento %u RPM (Kp=%.4f Ki=%.4f limite=%.0f%%)\r\n",
        channel + 1, rpm, parameters[channel].kp, parameters[channel].ki,
        parameters[channel].maxOutput);
    return true;
}

const PiParameters& Fans::piParameters(uint8_t channel) { return parameters[channel]; }

void Fans::loadPiConfig() {
    FanPiConfig stored;
    if (!loadFanPiConfig(stored)) return;
    for (const auto& p : stored.channels) if (!validPiParameters(p)) return;
    for (uint8_t i = 0; i < count; ++i) parameters[i] = stored.channels[i];
}

bool Fans::savePiConfig(const PiParameters params[count]) {
    if (test.running) return false;
    FanPiConfig stored;
    for (uint8_t i = 0; i < count; ++i) {
        if (!validPiParameters(params[i])) return false;
        stored.channels[i] = params[i];
    }
    if (!saveFanPiConfig(stored)) return false;
    for (uint8_t i = 0; i < count; ++i) {
        parameters[i] = params[i];
        controllers[i].reset(fanStates[i].speed);
        regulate(i, 0);
    }
    return true;
}

void Fans::loadHealthConfig() {
    FanHealthConfig stored;
    if(!loadFanHealthConfig(stored)) return;
    for(const auto& p:stored.channels) if(!validFanHealthParameters(p)) return;
    for(uint8_t i=0;i<count;++i) healthParams[i]=stored.channels[i];
}
bool Fans::saveHealthConfig(const FanHealthParameters params[count]) {
    if(test.running) return false;
    FanHealthConfig stored;
    for(uint8_t i=0;i<count;++i) {
        if(!validFanHealthParameters(params[i])) return false;
        stored.channels[i]=params[i];
    }
    if(!saveFanHealthConfig(stored)) return false;
    for(uint8_t i=0;i<count;++i) { healthParams[i]=params[i]; health[i].restartObservation(); }
    ++healthVersion;
    return true;
}
const FanHealthParameters& Fans::healthParameters(uint8_t i) { return healthParams[i]; }
bool Fans::alarm(uint8_t i) { return health[i].alarm(); }
const char* Fans::healthStatus(uint8_t i) {
    return test.running?"tach_test":(forced[i] && !health[i].alarm()?"support_full_speed":health[i].status());
}
const char* Fans::faultReason(uint8_t i) { return health[i].reason(); }
bool Fans::forcedFullSpeed(uint8_t i) { return forced[i]; }
uint32_t Fans::healthRevision() { return healthVersion; }
void Fans::setAutomaticDiagnostics(bool automatic) {
    if(automaticDiagnostics==automatic) return;
    automaticDiagnostics=automatic;
    synchronizeOverrides();
}
