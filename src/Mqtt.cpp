#include "Mqtt.h"
#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include "Temperatures.h"
#include "Fans.h"
#include "TelemetrySchedule.h"
#include "Thermal.h"

namespace {
WiFiClient transport;
PubSubClient client(transport);
MqttConfig broker;
unsigned long lastAttempt;
unsigned long lastState;
bool attempted = false;
bool discoveryPending = false;
char deviceId[24];
char availabilityTopic[64];
char stateTopic[64];
TelemetrySchedule telemetry;
uint8_t announcedSensors = 0;
uint32_t announcedSettings = 0;
char fanCommandTopics[Fans::count][80];
char fanRpmCommandTopics[Fans::count][80];
char fanStateTopics[Fans::count][80];
char fanControlTopics[Fans::count][80];
Fans::State lastControls[Fans::count];
bool lastControlTest = false;
bool controlsPublished = false;
bool lastAutomatic = false;
char thermalCommandTopic[80], thermalStateTopic[80];
uint32_t thermalRevision = 0;
uint32_t healthRevision = 0;
char healthTopics[Fans::count][80];

bool publishHealth() {
    char payload[200];
    for(uint8_t i=0;i<Fans::count;++i) {
        snprintf(payload,sizeof(payload),"{\"state\":\"%s\",\"alarm\":%s,\"reason\":\"%s\",\"forced\":%s}",
            Fans::healthStatus(i),Fans::alarm(i)?"true":"false",Fans::faultReason(i),
            Fans::forcedFullSpeed(i)?"true":"false");
        if(!client.publish(healthTopics[i],payload,false)) return false;
    }
    healthRevision=Fans::healthRevision();
    return true;
}

bool publishHealthDiscovery() {
    char topic[112],payload[700];
    for(uint8_t i=0;i<Fans::count;++i) {
        const char* components[]={"sensor","binary_sensor"};
        const char* keys[]={"health","alarm"};
        const char* names[]={"stato","allarme"};
        for(uint8_t k=0;k<2;++k) {
            snprintf(topic,sizeof(topic),"homeassistant/%s/%s/fan%u_%s/config",components[k],deviceId,i+1,keys[k]);
            const char* options=k==0?"\"icon\":\"mdi:fan-alert\",":
                "\"device_class\":\"problem\",\"payload_on\":\"ON\",\"payload_off\":\"OFF\",";
            const char* value=k==0?"{{ value_json.state }}":"{{ 'ON' if value_json.alarm else 'OFF' }}";
            const int n=snprintf(payload,sizeof(payload),
                "{\"name\":\"Ventola %u %s\",\"unique_id\":\"%s_fan%u_%s\",%s"
                "\"state_topic\":\"%s\",\"value_template\":\"%s\",\"json_attributes_topic\":\"%s\","
                "\"availability_topic\":\"%s\",\"entity_category\":\"diagnostic\","
                "\"device\":{\"identifiers\":[\"%s\"]}}",
                i+1,names[k],deviceId,i+1,keys[k],options,healthTopics[i],value,
                healthTopics[i],availabilityTopic,deviceId);
            if(n<=0 || static_cast<size_t>(n)>=sizeof(payload) || !client.publish(topic,payload,true)) return false;
        }
    }
    return true;
}

bool publishThermalState() {
    char payload[160];
    snprintf(payload,sizeof(payload),"{\"mode\":\"%s\",\"status\":\"%s\",\"test\":%s}",
        Thermal::automatic()?"Automatica":"Manuale",Thermal::status(),Fans::tachTestRunning()?"true":"false");
    if(!client.publish(thermalStateTopic,payload,false)) return false;
    thermalRevision=Thermal::revision();
    return true;
}

bool publishThermalDiscovery() {
    char topic[112], payload[900];
    snprintf(topic,sizeof(topic),"homeassistant/select/%s/thermal_mode/config",deviceId);
    const int n=snprintf(payload,sizeof(payload),
        "{\"name\":\"Termoregolazione\",\"unique_id\":\"%s_thermal_mode\","
        "\"options\":[\"Automatica\",\"Manuale\"],\"command_topic\":\"%s\","
        "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.mode }}\","
        "\"json_attributes_topic\":\"%s\",\"retain\":false,\"optimistic\":false,"
        "\"availability_mode\":\"all\",\"availability\":[{\"topic\":\"%s\"},"
        "{\"topic\":\"%s\",\"value_template\":\"{{ 'offline' if value_json.test else 'online' }}\"}],"
        "\"device\":{\"identifiers\":[\"%s\"]}}",
        deviceId,thermalCommandTopic,thermalStateTopic,thermalStateTopic,
        availabilityTopic,thermalStateTopic,deviceId);
    if(n<=0 || static_cast<size_t>(n)>=sizeof(payload) || !client.publish(topic,payload,true)) return false;
    snprintf(topic,sizeof(topic),"homeassistant/sensor/%s/thermal_status/config",deviceId);
    const int statusLength=snprintf(payload,sizeof(payload),
        "{\"name\":\"Stato termoregolazione\",\"unique_id\":\"%s_thermal_status\","
        "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.status }}\","
        "\"json_attributes_topic\":\"%s\",\"availability_topic\":\"%s\","
        "\"icon\":\"mdi:thermostat\",\"device\":{\"identifiers\":[\"%s\"]}}",
        deviceId,thermalStateTopic,thermalStateTopic,availabilityTopic,deviceId);
    return statusLength>0 && static_cast<size_t>(statusLength)<sizeof(payload) && client.publish(topic,payload,true);
}

bool controlsChanged() {
    if (!controlsPublished || lastControlTest != Fans::tachTestRunning() || lastAutomatic!=Thermal::automatic()) return true;
    for (uint8_t i = 0; i < Fans::count; ++i) {
        const auto& s = Fans::state(i);
        if (s.speed != lastControls[i].speed || s.targetRpm != lastControls[i].targetRpm ||
            s.piMode != lastControls[i].piMode) return true;
    }
    return false;
}

bool publishFanControls() {
    char payload[128];
    for (uint8_t i = 0; i < Fans::count; ++i) {
        const auto& s = Fans::state(i);
        snprintf(payload, sizeof(payload), "{\"speed\":%u,\"target_rpm\":%u,\"mode\":\"%s\",\"automatic\":%s,\"test\":%s}",
                 s.speed, s.targetRpm, s.piMode ? "pi" : "manual",
                 Thermal::automatic()?"true":"false",
                 Fans::tachTestRunning() ? "true" : "false");
        if (!client.publish(fanControlTopics[i], payload, false)) return false;
    }
    for (uint8_t i = 0; i < Fans::count; ++i) lastControls[i] = Fans::state(i);
    lastControlTest = Fans::tachTestRunning();
    controlsPublished = true;
    lastAutomatic=Thermal::automatic();
    return true;
}

bool publishFanDiscovery() {
    char topic[112];
    char payload[900];
    for (uint8_t i = 0; i < Fans::count; ++i) {
        snprintf(topic, sizeof(topic), "homeassistant/number/%s/fan%u_speed/config", deviceId, i + 1);
        int length = snprintf(payload, sizeof(payload),
            "{\"name\":\"Ventola %u velocita\",\"unique_id\":\"%s_fan%u_speed\","
            "\"icon\":\"mdi:fan\",\"min\":0,\"max\":100,\"step\":1,\"mode\":\"slider\","
            "\"unit_of_measurement\":\"%%\",\"retain\":false,\"optimistic\":false,"
            "\"command_topic\":\"%s\",\"command_template\":\"{{ value | int }}\","
            "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.speed }}\","
            "\"availability_mode\":\"all\",\"availability\":[{\"topic\":\"%s\"},"
            "{\"topic\":\"%s\",\"value_template\":\"{{ 'offline' if value_json.test or value_json.automatic else 'online' }}\"}],"
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            i + 1, deviceId, i + 1, fanCommandTopics[i], fanControlTopics[i],
            availabilityTopic, fanControlTopics[i], deviceId);
        if (length < 0 || static_cast<size_t>(length) >= sizeof(payload) ||
            !client.publish(topic, payload, true)) return false;
        snprintf(topic, sizeof(topic), "homeassistant/number/%s/fan%u_target_rpm/config", deviceId, i + 1);
        length = snprintf(payload, sizeof(payload),
            "{\"name\":\"Ventola %u riferimento RPM\",\"unique_id\":\"%s_fan%u_target_rpm\","
            "\"icon\":\"mdi:fan\",\"min\":0,\"max\":%u,\"step\":1,\"mode\":\"box\","
            "\"unit_of_measurement\":\"RPM\",\"retain\":false,\"optimistic\":false,"
            "\"command_topic\":\"%s\",\"command_template\":\"{{ value | int }}\","
            "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.target_rpm }}\","
            "\"json_attributes_topic\":\"%s\","
            "\"availability_mode\":\"all\",\"availability\":[{\"topic\":\"%s\"},"
            "{\"topic\":\"%s\",\"value_template\":\"{{ 'offline' if value_json.test or value_json.automatic else 'online' }}\"}],"
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            i + 1, deviceId, i + 1, Fans::maxTargetRpm, fanRpmCommandTopics[i],
            fanControlTopics[i], fanControlTopics[i], availabilityTopic, fanControlTopics[i], deviceId);
        if (length < 0 || static_cast<size_t>(length) >= sizeof(payload) ||
            !client.publish(topic, payload, true)) return false;
        const char* keys[] = {"pwm", "rpm"};
        const char* labels[] = {"PWM", "RPM"};
        for (uint8_t k = 0; k < 2; ++k) {
            snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/fan%u_%s/config", deviceId, i + 1, keys[k]);
            length = snprintf(payload, sizeof(payload),
                "{\"name\":\"Ventola %u %s\",\"unique_id\":\"%s_fan%u_%s\","
                "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.%s }}\","
                "\"unit_of_measurement\":\"%s\",\"state_class\":\"measurement\","
                "\"expire_after\":%lu,\"availability_topic\":\"%s\","
                "\"device\":{\"identifiers\":[\"%s\"]}}",
                i + 1, labels[k], deviceId, i + 1, keys[k], fanStateTopics[i],
                keys[k], k == 0 ? "%" : "RPM", static_cast<unsigned long>(telemetry.expiry()), availabilityTopic, deviceId);
            if (length < 0 || static_cast<size_t>(length) >= sizeof(payload) ||
                !client.publish(topic, payload, true)) return false;
        }
    }
    return true;
}

bool publishFans() {
    char payload[160];
    for (uint8_t i = 0; i < Fans::count; ++i) {
        const auto& s = Fans::state(i);
        char rpm[16] = "null";
        if (s.rpmValid) snprintf(rpm, sizeof(rpm), "%lu", static_cast<unsigned long>(s.rpm));
        snprintf(payload, sizeof(payload), "{\"pwm\":%u,\"rpm\":%s}", s.pwm, rpm);
        if (!client.publish(fanStateTopics[i], payload, false)) return false;
    }
    return true;
}

uint8_t sensorMask() {
    uint8_t mask = 0;
    for (uint8_t i = 0; i < Temperatures::capacity; ++i)
        if (Temperatures::sensor(i).known) mask |= 1U << i;
    return mask;
}

bool publishTemperatureDiscovery() {
    char topic[128];
    char sensorTopic[112];
    char payload[900];
    for (uint8_t i = 0; i < Temperatures::capacity; ++i) {
        const auto& s = Temperatures::sensor(i);
        if (!s.known) continue;
        String name(s.name);
        name.replace("\\", "\\\\");
        name.replace("\"", "\\\"");
        snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/temp_%s/config", deviceId, s.id);
        snprintf(sensorTopic, sizeof(sensorTopic), "termofan/%s/temperature/%s/state", deviceId, s.id);
        const int length = snprintf(payload, sizeof(payload),
            "{\"name\":\"%s\",\"unique_id\":\"%s_temp_%s\","
            "\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\","
            "\"state_class\":\"measurement\",\"state_topic\":\"%s\","
            "\"value_template\":\"{{ value_json.temperature }}\","
            "\"json_attributes_topic\":\"%s\",\"expire_after\":%lu,"
            "\"availability_mode\":\"all\",\"availability\":[{\"topic\":\"%s\"},"
            "{\"topic\":\"%s\",\"value_template\":\"{{ 'online' if value_json.valid else 'offline' }}\"}],"
            "\"device\":{\"identifiers\":[\"%s\"]}}",
            name.c_str(), deviceId, s.id, sensorTopic, sensorTopic, static_cast<unsigned long>(telemetry.expiry()),
            availabilityTopic, sensorTopic, deviceId);
        if (length < 0 || static_cast<size_t>(length) >= sizeof(payload) ||
            !client.publish(topic, payload, true)) return false;
    }
    return true;
}

bool publishTemperatures() {
    char topic[112];
    char payload[240];
    for (uint8_t i = 0; i < Temperatures::capacity; ++i) {
        const auto& s = Temperatures::sensor(i);
        if (!s.known) continue;
        char value[24] = "null";
        char raw[24] = "null";
        if (s.valid) snprintf(value, sizeof(value), "%.4f", s.celsius);
        if (s.valid) snprintf(raw, sizeof(raw), "%.4f", s.rawCelsius);
        snprintf(topic, sizeof(topic), "termofan/%s/temperature/%s/state", deviceId, s.id);
        snprintf(payload, sizeof(payload),
                 "{\"temperature\":%s,\"raw_temperature\":%s,\"offset\":%.2f,\"valid\":%s,"
                 "\"status\":\"%s\",\"errors\":%lu}",
                 value, raw, s.offset, s.valid ? "true" : "false", s.status,
                 static_cast<unsigned long>(s.errors));
        // Misure non retained: evita di riproporre temperature vecchie al riavvio HA.
        if (!client.publish(topic, payload, false)) return false;
    }
    return true;
}

bool publishDiscovery() {
    char topic[96];
    char payload[700];
    const char* names[] = {"Indirizzo IP", "Segnale Wi-Fi"};
    const char* keys[] = {"ip", "rssi"};
    const char* units[] = {"", ",\"device_class\":\"signal_strength\",\"unit_of_measurement\":\"dBm\",\"state_class\":\"measurement\""};
    for (size_t i = 0; i < 2; ++i) {
        snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/%s/config", deviceId, keys[i]);
        int length = snprintf(payload, sizeof(payload),
            "{\"name\":\"%s\",\"unique_id\":\"%s_%s\","
            "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.%s }}\","
            "\"availability_topic\":\"%s\",\"entity_category\":\"diagnostic\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"termoFan %06x\","
            "\"manufacturer\":\"termoFan\",\"model\":\"NodeMCU 1.0\"}%s}",
            names[i], deviceId, keys[i], stateTopic, keys[i], availabilityTopic,
            deviceId, ESP.getChipId(), units[i]);
        if (length < 0 || static_cast<size_t>(length) >= sizeof(payload) ||
            !client.publish(topic, payload, true)) return false;
    }
    return publishTemperatureDiscovery() && publishFanDiscovery() && publishThermalDiscovery() && publishHealthDiscovery();
}

bool publishState() {
    char payload[100];
    snprintf(payload, sizeof(payload), "{\"ip\":\"%s\",\"rssi\":%ld}",
             WiFi.localIP().toString().c_str(), static_cast<long>(WiFi.RSSI()));
    return client.publish(stateTopic, payload, true);
}

void disconnect() {
    if (client.connected()) {
        client.publish(availabilityTopic, "offline", true);
        client.disconnect();
    } else {
        transport.stop();
    }
}

void receive(char* topic, byte* payload, unsigned int length) {
    if(strcmp(topic,thermalCommandTopic)==0) {
        if(length==10 && !memcmp(payload,"Automatica",10)) Thermal::setAutomatic(true);
        else if(length==7 && !memcmp(payload,"Manuale",7)) Thermal::setAutomatic(false);
        publishThermalState();
        publishFanControls();
        return;
    }
    if (strcmp(topic, "homeassistant/status") == 0 && length == 6 &&
        memcmp(payload, "online", 6) == 0) {
        discoveryPending = true;
        return;
    }
    for (uint8_t i = 0; i < Fans::count; ++i) {
        const bool rpmCommand = strcmp(topic, fanRpmCommandTopics[i]) == 0;
        if (!rpmCommand && strcmp(topic, fanCommandTopics[i]) != 0) continue;
        if(Thermal::automatic()) { publishFanControls(); return; }
        // Il payload non e' terminato da NUL: valida ogni byte, senza atoi().
        if (length == 0 || length > (rpmCommand ? 4U : 3U)) return;
        unsigned value = 0;
        for (unsigned j = 0; j < length; ++j) {
            if (payload[j] < '0' || payload[j] > '9') return;
            value = value * 10 + payload[j] - '0';
        }
        if (value > (rpmCommand ? Fans::maxTargetRpm : 100)) return;
        if (rpmCommand) Fans::setTargetRpm(i, static_cast<uint16_t>(value));
        else Fans::setManualSpeed(i, static_cast<uint8_t>(value));
        // Conferma lo stato effettivo anche se il test ha rifiutato il comando.
        publishFanControls();
        return;
    }
}
}

const MqttConfig& Mqtt::config() { return broker; }

void Mqtt::loadTelemetrySettings() {
    TelemetryConfig saved;
    if (loadTelemetryConfig(saved)) telemetry.configure(saved.intervalSeconds);
}

uint32_t Mqtt::telemetryInterval() { return telemetry.interval(); }

bool Mqtt::saveTelemetryInterval(uint32_t seconds) {
    if (!TelemetrySchedule::valid(seconds)) return false;
    TelemetryConfig next;
    next.intervalSeconds = seconds;
    if (!saveTelemetryConfig(next)) return false;
    telemetry.configure(seconds);
    discoveryPending = true; // Aggiorna expire_after e invia una prima fotografia.
    return true;
}

void Mqtt::configure(const MqttConfig& next) {
    disconnect();
    broker = next;
    snprintf(deviceId, sizeof(deviceId), "termofan_%06x", ESP.getChipId());
    snprintf(availabilityTopic, sizeof(availabilityTopic), "termofan/%s/availability", deviceId);
    snprintf(stateTopic, sizeof(stateTopic), "termofan/%s/state", deviceId);
    snprintf(thermalCommandTopic,sizeof(thermalCommandTopic),"termofan/%s/thermal/mode/set",deviceId);
    snprintf(thermalStateTopic,sizeof(thermalStateTopic),"termofan/%s/thermal/state",deviceId);
    for (uint8_t i = 0; i < Fans::count; ++i) {
        snprintf(fanCommandTopics[i], sizeof(fanCommandTopics[i]), "termofan/%s/fan%u/speed/set", deviceId, i + 1);
        snprintf(fanRpmCommandTopics[i], sizeof(fanRpmCommandTopics[i]), "termofan/%s/fan%u/rpm/set", deviceId, i + 1);
        snprintf(fanStateTopics[i], sizeof(fanStateTopics[i]), "termofan/%s/fan%u/state", deviceId, i + 1);
        snprintf(fanControlTopics[i], sizeof(fanControlTopics[i]), "termofan/%s/fan%u/control/state", deviceId, i + 1);
        snprintf(healthTopics[i],sizeof(healthTopics[i]),"termofan/%s/fan%u/health/state",deviceId,i+1);
    }
    client.setServer(broker.host, broker.port);
    client.setSocketTimeout(2);
    client.setBufferSize(1024);
    client.setCallback(receive);
    attempted = false;
}

void Mqtt::update() {
    if (!WiFi.isConnected() || !broker.host[0]) {
        if (attempted) disconnect();
        attempted = false;
        return;
    }
    if (!client.connected()) {
        if (attempted && millis() - lastAttempt < 15000) return;
        attempted = true;
        char id[24];
        snprintf(id, sizeof(id), "termoFan-%06x", ESP.getChipId());
        if (client.connect(id, broker.username[0] ? broker.username : nullptr,
                           broker.password[0] ? broker.password : nullptr,
                           availabilityTopic, 1, true, "offline")) {
            if (!client.subscribe("homeassistant/status")) {
                disconnect();
                lastAttempt = millis();
                return;
            }
            for (const auto& topic : fanCommandTopics) {
                if (!client.subscribe(topic)) {
                    disconnect();
                    lastAttempt = millis();
                    return;
                }
            }
            for (const auto& topic : fanRpmCommandTopics) {
                if (!client.subscribe(topic)) {
                    disconnect();
                    lastAttempt = millis();
                    return;
                }
            }
            discoveryPending = true;
            lastState = 0;
            if(!client.subscribe(thermalCommandTopic)) {
                disconnect(); lastAttempt=millis(); return;
            }
        }
        lastAttempt = millis();
        return;
    }
    client.loop();
    if (sensorMask() != announcedSensors) discoveryPending = true;
    if (Temperatures::settingsRevision() != announcedSettings) discoveryPending = true;
    if (discoveryPending) {
        if (publishDiscovery() && publishState() && publishTemperatures() && publishFans() && publishFanControls() && publishThermalState() && publishHealth() &&
            client.publish(availabilityTopic, "online", true)) {
            discoveryPending = false;
            announcedSensors = sensorMask();
            announcedSettings = Temperatures::settingsRevision();
            telemetry.sent(millis());
            lastState = millis();
        } else {
            disconnect();
            lastAttempt = millis();
        }
    } else if (millis() - lastState >= 60000) {
        if (publishState()) lastState = millis();
    }
    if (client.connected() && !discoveryPending && telemetry.due(millis())) {
        if (publishTemperatures() && publishFans()) telemetry.sent(millis());
        else {
            disconnect();
            lastAttempt = millis();
            return;
        }
    }
    if (client.connected() && !discoveryPending && controlsChanged()) publishFanControls();
    if (client.connected() && !discoveryPending && thermalRevision!=Thermal::revision()) publishThermalState();
    if (client.connected() && !discoveryPending && healthRevision!=Fans::healthRevision()) publishHealth();
}

const char* Mqtt::status() {
    if (!broker.host[0]) return "Da configurare";
    if (!WiFi.isConnected()) return "In attesa del Wi-Fi";
    if (client.connected()) return "Connesso";
    if (!attempted) return "Connessione in corso";
    switch (client.state()) {
        case MQTT_CONNECT_BAD_CREDENTIALS:
        case MQTT_CONNECT_UNAUTHORIZED: return "Accesso rifiutato";
        case MQTT_CONNECT_BAD_PROTOCOL:
        case MQTT_CONNECT_BAD_CLIENT_ID: return "Connessione rifiutata";
        default: return "Disconnesso";
    }
}
