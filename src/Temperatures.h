#pragma once
#include <Arduino.h>
#include "Logger.h"

namespace Temperatures {
constexpr uint8_t capacity = 3;
constexpr uint8_t nameSize = 33;
struct Sensor {
    uint8_t rom[8] = {};
    char id[17] = {};
    char name[nameSize] = {};
    bool known = false;
    bool valid = false;
    float celsius = 0;
    float rawCelsius = 0;
    float offset = 0;
    const char* status = "waiting";
    uint32_t errors = 0;
    uint32_t lastSuccessMs = 0;
};
void begin(Logger& logger);
void update();
const Sensor& sensor(uint8_t index);
uint32_t revision();
bool saveSettings(const float offsets[capacity], const char names[capacity][nameSize]);
uint32_t settingsRevision();
}
