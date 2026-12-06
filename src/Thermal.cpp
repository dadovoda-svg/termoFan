#include "Thermal.h"
#include "Fans.h"
#include "Temperatures.h"
#include "WifiConfig.h"
#include <Arduino.h>
#include <string.h>

namespace {
ThermalConfig configuration;
ThermalControl engine;
Logger* logOutput;
bool initialized = false, forceReading = true;
uint32_t sensorRevision = 0, version = 0;
const char* currentStatus = "manual";
// Ruoli definiti dall'utente, indipendenti dai nomi modificabili nel portale.
const char* addresses[] = {"28dc58d600000004", "289fc3d4000000e8", "283fa3d4000000a5"};
const Thermal::Field fields[] = {
    {"abs_low","Temperatura interna: richiesta minima (°C)",-55,124,false},
    {"abs_high","Temperatura interna: richiesta massima (°C)",-54,125,false},
    {"delta_low","Aumento sull'ambiente: richiesta minima (°C)",0,99,false},
    {"delta_high","Aumento sull'ambiente: richiesta massima (°C)",0.01f,100,false},
    {"coupling","Coordinamento canali (0–1)",0,1,false},
    {"filter","Tempo del filtro temperature (s)",0,300,false},
    {"rise","Rampa crescente (RPM ogni 5 s)",1,3000,false},
    {"fall","Rampa decrescente (RPM ogni 5 s)",1,3000,false},
    {"emergency","Allarme temperatura interna (°C)",-54,125,false},
    {"recovery","Rientro allarme sotto (°C)",-55,124,false},
    {"hold","Permanenza sotto soglia per rientro (s)",1,600,true},
    {"stale","Validità ultima misura interna (s)",5,300,true},
    {"min1","Ventola 1 minimo normale (RPM)",1,3000,true},
    {"max1","Ventola 1 massimo normale (RPM)",1,3000,true},
    {"min2","Ventola 2 minimo normale (RPM)",1,3000,true},
    {"max2","Ventola 2 massimo normale (RPM)",1,3000,true}
};

void refresh() {
    float targets[2];
    for(uint8_t i=0;i<2;++i) {
        const auto& s=Fans::state(i);
        targets[i]=s.piMode?s.targetRpm:(s.rpmValid?s.rpm:0);
    }
    engine.reset(targets[0],targets[1]);
    forceReading = true;
    ++version;
}
}

const Thermal::Field& Thermal::field(uint8_t index) { return fields[index]; }
void Thermal::toValues(const ThermalParameters& p,float v[fieldCount]) {
    const float values[]={p.absoluteLow,p.absoluteHigh,p.deltaLow,p.deltaHigh,p.coupling,
        p.filterSeconds,p.riseRpm,p.fallRpm,p.emergency,p.recovery,
        float(p.recoverySeconds),float(p.staleSeconds),float(p.minimum[0]),float(p.maximum[0]),
        float(p.minimum[1]),float(p.maximum[1])};
    memcpy(v,values,sizeof(values));
}
bool Thermal::fromValues(const float v[fieldCount],ThermalParameters& p) {
    for(uint8_t i=0;i<fieldCount;++i) {
        const auto& f=fields[i];
        if(!isfinite(v[i]) || v[i]<f.minimum || v[i]>f.maximum || (f.integer && floorf(v[i])!=v[i])) return false;
    }
    p.absoluteLow=v[0]; p.absoluteHigh=v[1]; p.deltaLow=v[2]; p.deltaHigh=v[3];
    p.coupling=v[4]; p.filterSeconds=v[5]; p.riseRpm=v[6]; p.fallRpm=v[7];
    p.emergency=v[8]; p.recovery=v[9]; p.recoverySeconds=v[10]; p.staleSeconds=v[11];
    p.minimum[0]=v[12]; p.maximum[0]=v[13]; p.minimum[1]=v[14]; p.maximum[1]=v[15];
    return validThermalParameters(p);
}

void Thermal::begin(Logger& logger) {
    logOutput = &logger;
    ThermalConfig stored;
    if (loadThermalConfig(stored) && stored.automatic<=1 && validThermalParameters(stored.parameters) &&
        validStandbyParameters(stored.standby,stored.parameters))
        configuration=stored;
    initialized=true;
    refresh();
    update();
}

bool Thermal::automatic() { return configuration.automatic != 0; }
const ThermalParameters& Thermal::parameters() { return configuration.parameters; }
const char* Thermal::status() { return currentStatus; }
uint32_t Thermal::revision() { return version; }

bool Thermal::setAutomatic(bool enabled) {
    if (!initialized || Fans::tachTestRunning()) return false;
    if (enabled==automatic()) return true;
    ThermalConfig next=configuration;
    next.automatic=enabled;
    if (!saveThermalConfig(next)) return false;
    configuration=next;
    refresh();
    if (!enabled) for(uint8_t i=0;i<Fans::count;++i) Fans::setManualSpeed(i,0);
    update();
    logOutput->printf(Logger::Level::INFO,"THERMAL modalita %s\r\n",enabled?"Automatica":"Manuale");
    return true;
}

bool Thermal::saveParameters(const ThermalParameters& params) {
    if (!initialized || Fans::tachTestRunning() || !validThermalParameters(params) ||
        !validStandbyParameters(configuration.standby,params)) return false;
    ThermalConfig next=configuration;
    next.parameters=params;
    if (!saveThermalConfig(next)) return false;
    configuration=next;
    engine.reconfigure();
    forceReading=true;
    ++version;
    update();
    return true;
}

const StandbyParameters& Thermal::standbyParameters() { return configuration.standby; }
bool Thermal::saveStandbyParameters(const StandbyParameters& params) {
    if(!initialized || Fans::tachTestRunning() || !validStandbyParameters(params,configuration.parameters)) return false;
    ThermalConfig next=configuration;
    next.standby=params;
    if(!saveThermalConfig(next)) return false;
    configuration=next;
    engine.reconfigure();
    forceReading=true;
    ++version;
    update();
    return true;
}

void Thermal::update() {
    if (!initialized) return;
    Fans::setAutomaticDiagnostics(automatic());
    const char* nextStatus="manual";
    if (Fans::tachTestRunning()) nextStatus="tach_test";
    else if (automatic()) {
        ThermalInput inputs[3];
        for(int role=0;role<3;++role) for(uint8_t i=0;i<Temperatures::capacity;++i) {
            const auto& s=Temperatures::sensor(i);
            if (s.known && !strcmp(s.id,addresses[role])) {
                inputs[role].valid=s.valid;
                inputs[role].temperature=s.celsius;
                inputs[role].sampledAt=s.lastSuccessMs;
            }
        }
        const bool newData=forceReading || sensorRevision!=Temperatures::revision();
        sensorRevision=Temperatures::revision();
        forceReading=false;
        bool fanAlarm=false;
        for(uint8_t i=0;i<Fans::count;++i) if(Fans::alarm(i)) fanAlarm=true;
        const auto& result=engine.update(millis(),inputs,newData,configuration.parameters,
                                         configuration.standby,fanAlarm);
        nextStatus=result.status;
        for(uint8_t i=0;i<Fans::count;++i) {
            const auto& fan=Fans::state(i);
            // Emergenza: 100% PWM immediato, indipendente da PI e limite normale.
            if(result.fullSpeed) {
                if(fan.piMode || fan.speed!=100) Fans::setManualSpeed(i,100);
            } else if(!fan.piMode || fan.targetRpm!=result.rpm[i]) Fans::setTargetRpm(i,result.rpm[i]);
        }
        if(newData) logOutput->printf(Logger::Level::INFO,
            "THERMAL %s ref1=%u ref2=%u RPM full_speed=%u\r\n",
            result.status,result.rpm[0],result.rpm[1],result.fullSpeed);
    }
    if(strcmp(nextStatus,currentStatus)) {
        currentStatus=nextStatus;
        ++version;
        logOutput->printf(Logger::Level::INFO,"THERMAL stato %s\r\n",currentStatus);
    }
}
