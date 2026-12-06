#pragma once
#include "Logger.h"
#include <stdint.h>
#include "PiController.h"
#include "FanHealth.h"

namespace Fans {
constexpr uint8_t count = 2;
constexpr uint16_t maxTargetRpm = 3000;
struct State {
    uint8_t speed = 0;
    uint8_t pwm = 0;
    uint32_t rpm = 0;
    bool rpmValid = false;
    bool piMode = false;
    uint16_t targetRpm = 0;
};
void begin(Logger& logger);
void update();
void startTachTest();
bool tachTestRunning();
bool setManualSpeed(uint8_t channel, uint8_t speed);
const State& state(uint8_t channel);
uint32_t revision();
void loadHealthConfig();
bool saveHealthConfig(const FanHealthParameters params[count]);
const FanHealthParameters& healthParameters(uint8_t channel);
bool alarm(uint8_t channel);
const char* healthStatus(uint8_t channel);
const char* faultReason(uint8_t channel);
bool forcedFullSpeed(uint8_t channel);
uint32_t healthRevision();
void setAutomaticDiagnostics(bool automatic);
bool setTargetRpm(uint8_t channel, uint16_t rpm);
const PiParameters& piParameters(uint8_t channel);
void loadPiConfig();
bool savePiConfig(const PiParameters params[count]);
}
