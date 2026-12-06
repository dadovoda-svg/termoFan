#pragma once
#include "WifiConfig.h"

namespace Mqtt {
const MqttConfig& config();
void configure(const MqttConfig& next);
void update();
const char* status();
void loadTelemetrySettings();
uint32_t telemetryInterval();
bool saveTelemetryInterval(uint32_t seconds);
}
