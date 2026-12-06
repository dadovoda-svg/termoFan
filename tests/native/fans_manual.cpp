// Test host sul modulo Fans reale, con GPIO e clock simulati.
#include <assert.h>
#include "Arduino.h"
#include "Fans.h"
#include "WifiConfig.h"
// Persistenza simulata per le prove del modulo Fans su host.
bool loadFanPiConfig(FanPiConfig&) { return false; }
bool saveFanPiConfig(const FanPiConfig&) { return true; }
bool loadFanHealthConfig(FanHealthConfig&) { return false; }
bool saveFanHealthConfig(const FanHealthConfig&) { return true; }
uint32_t fakeNow = 0;
int pinDuty[17] = {};
void (*handlers[17])() = {};

int main() {
    Print output;
    Logger logger(output);
    Fans::begin(logger);
    assert(pinDuty[D1] == 1000 && pinDuty[D2] == 1000); // NPN: spento
    assert(!Fans::state(0).rpmValid);
    assert(Fans::setManualSpeed(0, 100));
    assert(pinDuty[D1] == 0 && pinDuty[D2] == 1000);
    assert(Fans::state(0).speed == 100 && Fans::state(0).pwm == 100);
    assert(Fans::setManualSpeed(1, 1));
    assert(pinDuty[D1] == 0 && pinDuty[D2] == 900);
    assert(Fans::state(1).pwm == 10);
    const uint8_t speeds[] = {75, 50, 25};
    const uint8_t expected[] = {77, 54, 31};
    for (unsigned i = 0; i < 3; ++i) {
        assert(Fans::setManualSpeed(0, speeds[i]));
        assert(Fans::state(0).pwm == expected[i]);
        assert(pinDuty[D2] == 900);
    }
    assert(!Fans::setManualSpeed(2, 50));
    assert(!Fans::setManualSpeed(0, 101));
    // Tempo reale di 1,5 s: 150 impulsi -> 3000 RPM, 75 -> 1500 RPM.
    for (unsigned i = 0; i < 150; ++i) handlers[D5]();
    for (unsigned i = 0; i < 75; ++i) handlers[D6]();
    fakeNow = 1500;
    Fans::update();
    assert(Fans::state(0).rpm == 3000 && Fans::state(1).rpm == 1500);
    assert(Fans::state(0).rpmValid && Fans::state(1).rpmValid);
    assert(Fans::setManualSpeed(0, 0));
    assert(pinDuty[D1] == 1000 && pinDuty[D2] == 900);
    Fans::startTachTest();
    assert(Fans::tachTestRunning());
    assert(!Fans::setManualSpeed(1, 0));
    assert(pinDuty[D1] == 0 && pinDuty[D2] == 0);
    for (unsigned second = 0; second < 180; ++second) {
        fakeNow += 1000;
        Fans::update();
    }
    assert(!Fans::tachTestRunning());
    assert(pinDuty[D1] == 1000 && pinDuty[D2] == 1000);
    assert(Fans::setManualSpeed(1, 100));
    assert(pinDuty[D1] == 1000 && pinDuty[D2] == 0);
    assert(Fans::setTargetRpm(0, 1500));
    assert(Fans::state(0).piMode && Fans::state(0).targetRpm == 1500);
    assert(!Fans::state(1).piMode && pinDuty[D2] == 0);
    assert(!Fans::setTargetRpm(0, 3001));
    assert(Fans::setTargetRpm(0, 0));
    assert(Fans::state(0).piMode && pinDuty[D1] == 1000);
    assert(Fans::setManualSpeed(0, 25));
    assert(!Fans::state(0).piMode && Fans::state(0).targetRpm == 0);
    assert(Fans::state(0).pwm == 31 && pinDuty[D2] == 0);
    puts("PASS: indipendenza, mapping, limiti, RPM su tempo reale, blocco test e ripresa manuale");
}
