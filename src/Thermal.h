#pragma once
#include "ThermalControl.h"
#include "Logger.h"

struct ThermalConfig {
    ThermalParameters parameters;
    uint8_t automatic = 0;
    StandbyParameters standby;
};
namespace Thermal {
struct Field { const char* key; const char* label; float minimum; float maximum; bool integer; };
constexpr uint8_t fieldCount = 16;
const Field& field(uint8_t index);
void toValues(const ThermalParameters& params,float values[fieldCount]);
bool fromValues(const float values[fieldCount],ThermalParameters& params);
void begin(Logger& logger);
void update();
bool automatic();
bool setAutomatic(bool enabled);
const ThermalParameters& parameters();
bool saveParameters(const ThermalParameters& params);
const StandbyParameters& standbyParameters();
bool saveStandbyParameters(const StandbyParameters& params);
const char* status();
uint32_t revision();
}
