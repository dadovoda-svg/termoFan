#pragma once
#include "PiController.h"
#include <stdint.h>
#include "Thermal.h"
#include "FanHealth.h"
bool loadFanHealthConfig(FanHealthConfig& config);
bool saveFanHealthConfig(const FanHealthConfig& config);
bool loadThermalConfig(ThermalConfig& config);
bool saveThermalConfig(const ThermalConfig& config);

struct TelemetryConfig { uint32_t intervalSeconds = 5; };
bool loadTelemetryConfig(TelemetryConfig& config);
bool saveTelemetryConfig(const TelemetryConfig& config);

struct FanPiConfig { PiParameters channels[2]; };
bool loadFanPiConfig(FanPiConfig& config);
bool saveFanPiConfig(const FanPiConfig& config);

struct WifiConfig {
    char ssid[33] = {};
    char password[65] = {};
    char adminPassword[65] = "default";
};

bool loadWifiConfig(WifiConfig& config);
bool saveWifiConfig(const WifiConfig& config);

struct MqttConfig {
    char host[254] = {};
    char username[65] = {};
    char password[129] = {};
    unsigned short port = 1883;
};

bool loadMqttConfig(MqttConfig& config);
bool saveMqttConfig(const MqttConfig& config);
