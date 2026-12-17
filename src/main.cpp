#include <Arduino.h>
#include "Logger.h"
#include "WifiPortal.h"
#include "Fans.h"
#include "Temperatures.h"
#include "Thermal.h"

namespace {
Logger logger(Serial, Logger::Level::ERROR);
// Logger logger(Serial);    //default INFO
}

void setup() {
    Serial.begin(115200);
    Fans::begin(logger);
    logger.printf(Logger::Level::INFO, "\r\ntermoFan - avvio completato\r\n");
    WifiPortal::begin(logger);
    Fans::loadPiConfig();
    Fans::loadHealthConfig();
    Temperatures::begin(logger);
    Thermal::begin(logger);
}

void loop() {
    if (Serial.available() > 0) {
        const char command = static_cast<char>(Serial.read());
        if (command == 't' || command == 'T') {
            if (Thermal::setAutomatic(false)) Fans::startTachTest();
            else logger.printf(Logger::Level::ERROR,"Impossibile passare in manuale per il collaudo\r\n");
        }
    }
    WifiPortal::update();
    Fans::update();
    Temperatures::update();
    Thermal::update();
    delay(10);
}
