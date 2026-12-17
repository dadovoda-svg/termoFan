#include "Temperatures.h"
#include <OneWire.h>
#include <LittleFS.h>
#include <math.h>

namespace {
OneWire bus(D7);
Temperatures::Sensor sensors[Temperatures::capacity];
Logger* logOutput;
uint32_t version = 0;
uint32_t settingsVersion = 0;
uint32_t lastScan = 0;
uint32_t cycleStarted = 0;
bool converting = false;
bool firstCycle = true;
bool storageReady = false;
bool registryDirty = false;
constexpr uint32_t cycleMs = 5000;
constexpr uint32_t conversionMs = 750;
constexpr uint32_t scanMs = 30000;
const char* registryPath = "/ds18b20.v1";
const char* offsetsPath = "/temperature-offsets.v1";
constexpr size_t offsetsSize = Temperatures::capacity * 12 + 1;
constexpr size_t entrySize = 12 + Temperatures::nameSize;
constexpr size_t settingsSize = Temperatures::capacity * entrySize + 1;
const char* settingsPath = "/temperature-settings.v2";

bool readOffsets(uint8_t (&data)[offsetsSize]) {
    File f = LittleFS.open(offsetsPath, "r");
    return f && f.size() == sizeof(data) && f.read(data, sizeof(data)) == sizeof(data) &&
           OneWire::crc8(data, sizeof(data) - 1) == data[sizeof(data) - 1];
}

void identify(Temperatures::Sensor& s, const uint8_t* rom) {
    memcpy(s.rom, rom, 8);
    for (uint8_t i = 0; i < 8; ++i) snprintf(s.id + i * 2, 3, "%02x", rom[i]);
    s.known = true;
    snprintf(s.name, sizeof(s.name), "Sonda %u", static_cast<unsigned>(&s - sensors) + 1);
    uint8_t settings[settingsSize];
    File f = storageReady ? LittleFS.open(settingsPath, "r") : File();
    const bool settingsValid = f && f.size() == sizeof(settings) &&
        f.read(settings, sizeof(settings)) == sizeof(settings) &&
        OneWire::crc8(settings, sizeof(settings) - 1) == settings[sizeof(settings) - 1];
    if (settingsValid) {
        for (uint8_t i = 0; i < Temperatures::capacity; ++i) {
            const uint8_t* record = settings + i * entrySize;
            if (memcmp(record, rom, 8)) continue;
            float value;
            memcpy(&value, record + 8, sizeof(value));
            if (!isfinite(value) || value < -20 || value > 20 ||
                record[12] == 0 || !memchr(record + 12, 0, Temperatures::nameSize)) continue;
            memcpy(s.name, record + 12, sizeof(s.name));
            s.offset = value;
            return;
        }
    }
    // Migrazione: conserva gli offset gia' collaudati dal formato precedente.
    uint8_t data[offsetsSize];
    if (storageReady && readOffsets(data)) {
        for (uint8_t i = 0; i < Temperatures::capacity; ++i) {
            if (memcmp(data + i * 12, rom, 8)) continue;
            float value;
            memcpy(&value, data + i * 12 + 8, sizeof(value));
            if (isfinite(value) && value >= -20 && value <= 20) s.offset = value;
        }
    }
}

void saveRegistry() {
    if (!storageReady || !registryDirty) return;
    uint8_t data[Temperatures::capacity * 8] = {};
    for (uint8_t i = 0; i < Temperatures::capacity; ++i)
        memcpy(data + i * 8, sensors[i].rom, 8);
    File f = LittleFS.open("/ds18b20.tmp", "w");
    if (!f) return;
    const bool written = f.write(data, sizeof(data)) == sizeof(data);
    f.close();
    if (written && LittleFS.rename("/ds18b20.tmp", registryPath)) registryDirty = false;
    else logOutput->printf(Logger::Level::ERROR, "DS18B20: salvataggio indirizzi fallito\r\n");
}

void scan() {
    uint8_t rom[8];
    bus.reset_search();
    while (bus.search(rom)) {
        if (rom[0] != 0x28 || OneWire::crc8(rom, 7) != rom[7]) continue;
        bool known = false;
        for (const auto& s : sensors) if (s.known && !memcmp(s.rom, rom, 8)) known = true;
        if (known) continue;
        bool added = false;
        for (auto& s : sensors) {
            if (s.known) continue;
            identify(s, rom);
            registryDirty = true;
            ++version;
            logOutput->printf(Logger::Level::INFO, "DS18B20 rilevato: %s\r\n", s.id);
            added = true;
            break;
        }
        if (!added) logOutput->printf(Logger::Level::ERROR, "DS18B20: limite di tre indirizzi raggiunto\r\n");
        yield();
    }
    lastScan = millis();
    saveRegistry();
}

void recordError(Temperatures::Sensor& s, const char* reason) {
    ++s.errors;
    logOutput->printf(Logger::Level::ERROR, "DS18B20 %s: %s (errori %lu)\r\n",
                     s.id, reason, static_cast<unsigned long>(s.errors));
}

void fail(Temperatures::Sensor& s, const char* reason) {
    s.valid = false;
    s.status = reason;
    recordError(s, reason);
}

constexpr char scratchpadCrcError[] = "crc_error";

const char* readScratchpad(const Temperatures::Sensor& s, uint8_t (&data)[9]) {
    if (!bus.reset()) return "bus_absent";
    bus.select(s.rom);
    bus.write(0xBE); // Read Scratchpad
    bool allHigh = true;
    for (auto& b : data) { b = bus.read(); if (b != 0xff) allHigh = false; }
    if (allHigh) return "sensor_absent";
    if (OneWire::crc8(data, 8) != data[8]) return scratchpadCrcError;
    return nullptr;
}

void readSensor(Temperatures::Sensor& s) {
    uint8_t data[9];
    const char* error = readScratchpad(s, data);
    if (error == scratchpadCrcError) {
        recordError(s, "crc_error (rilettura immediata)");
        error = readScratchpad(s, data);
    }
    if (error) {
        fail(s, error);
        return;
    }
    // CRC nullo da solo non distingue un bus bloccato basso da dati validi.
    if (data[5] != 0xff || data[7] != 0x10 || (data[4] & 0x9f) != 0x1f) {
        fail(s, "scratchpad_error"); return;
    }
    int16_t raw = static_cast<int16_t>((uint16_t(data[1]) << 8) | data[0]);
    // Rispetta anche sonde impostate a risoluzione inferiore a 12 bit.
    const uint8_t resolution = (data[4] >> 5) & 3;
    const uint16_t mask = static_cast<uint16_t>(0xffff << (3 - resolution));
    raw = static_cast<int16_t>(static_cast<uint16_t>(raw) & mask);
    const float value = raw / 16.0f;
    if (value < -55.0f || value > 125.0f) { fail(s, "out_of_range"); return; }
    // 85 C e' il valore di power-on: richiede conferma con un'altra conversione.
    if (raw == 0x0550 && strcmp(s.status, "power_on_85") != 0 &&
        !(s.valid && s.rawCelsius == 85.0f)) {
        fail(s, "power_on_85"); return;
    }
    s.rawCelsius = value;
    s.celsius = value + s.offset;
    s.valid = true;
    s.lastSuccessMs = millis();
    s.status = "ok";
    logOutput->printf(Logger::Level::INFO, "DS18B20 %s: %.2f C (grezza %.2f, offset %+.2f)\r\n",
                     s.id, s.celsius, value, s.offset);
}
}

void Temperatures::begin(Logger& logger) {
    logOutput = &logger;
    // WifiPortal monta LittleFS prima di questa inizializzazione.
    storageReady = LittleFS.begin();
    File f = storageReady ? LittleFS.open(registryPath, "r") : File();
    if (f && f.size() == capacity * 8) {
        uint8_t rom[8];
        for (auto& s : sensors) {
            if (f.read(rom, 8) == 8 && rom[0] == 0x28 && OneWire::crc8(rom, 7) == rom[7])
                identify(s, rom);
        }
    }
    f.close();
    if (!storageReady) logger.printf(Logger::Level::ERROR, "DS18B20: registro indirizzi non persistente\r\n");
    scan();
    ++version;
}

void Temperatures::update() {
    const uint32_t now = millis();
    if (converting) {
        if (now - cycleStarted < conversionMs) return;
        // Il bit di fine conversione evita di accettare risultati ancora in corso.
        const bool complete = bus.read_bit() != 0;
        for (auto& s : sensors) {
            if (!s.known) continue;
            if (complete) readSensor(s);
            else fail(s, "conversion_timeout");
            yield();
        }
        ++version;
        converting = false;
        return;
    }
    if (now - lastScan >= scanMs) scan();
    if (!firstCycle && now - cycleStarted < cycleMs) return;
    firstCycle = false;
    cycleStarted = millis();
    if (!bus.reset()) {
        for (auto& s : sensors) if (s.known) fail(s, "bus_absent");
        ++version;
        return;
    }
    // Alimentazione esterna a 3,3 V: conversione simultanea, nessuno strong pull-up.
    bus.skip();
    bus.write(0x44);
    cycleStarted = millis();
    converting = true;
}

const Temperatures::Sensor& Temperatures::sensor(uint8_t index) { return sensors[index]; }
uint32_t Temperatures::revision() { return version; }

uint32_t Temperatures::settingsRevision() { return settingsVersion; }

bool Temperatures::saveSettings(const float offsets[capacity], const char names[capacity][nameSize]) {
    if (!storageReady) return false;
    uint8_t data[settingsSize] = {};
    for (uint8_t i = 0; i < capacity; ++i) {
        if (!isfinite(offsets[i]) || offsets[i] < -20 || offsets[i] > 20) return false;
        if (sensors[i].known && (!names[i][0] || !memchr(names[i], 0, nameSize))) return false;
        memcpy(data + i * entrySize, sensors[i].rom, 8);
        memcpy(data + i * entrySize + 8, &offsets[i], sizeof(float));
        memcpy(data + i * entrySize + 12, names[i], nameSize);
    }
    data[sizeof(data) - 1] = OneWire::crc8(data, sizeof(data) - 1);
    File f = LittleFS.open("/temperature-settings.tmp", "w");
    if (!f) return false;
    const bool written = f.write(data, sizeof(data)) == sizeof(data);
    f.close();
    if (!written) return false;
    uint8_t check[settingsSize];
    f = LittleFS.open("/temperature-settings.tmp", "r");
    const bool verified = f && f.size() == sizeof(check) &&
        f.read(check, sizeof(check)) == sizeof(check) && !memcmp(check, data, sizeof(data));
    f.close();
    if (!verified || !LittleFS.rename("/temperature-settings.tmp", settingsPath)) return false;
    for (uint8_t i = 0; i < capacity; ++i) {
        sensors[i].offset = offsets[i];
        memcpy(sensors[i].name, names[i], nameSize);
        if (sensors[i].valid) sensors[i].celsius = sensors[i].rawCelsius + offsets[i];
    }
    ++version;
    ++settingsVersion;
    return true;
}
