#include <assert.h>
#include <string.h>
#include "Arduino.h"
#include "Fans.h"
#include "Temperatures.h"
#include "Thermal.h"
#include "WifiConfig.h"

uint32_t fakeNow=0;
int pinDuty[17]={};
void (*handlers[17])()={};
ThermalConfig savedThermal;
bool saved=false, failWrite=false;
bool loadThermalConfig(ThermalConfig& c) { if(!saved) return false; c=savedThermal; return true; }
bool saveThermalConfig(const ThermalConfig& c) { if(failWrite) return false; savedThermal=c; saved=true; return true; }
bool loadFanPiConfig(FanPiConfig&) { return false; }
bool saveFanPiConfig(const FanPiConfig&) { return true; }
bool loadFanHealthConfig(FanHealthConfig&) { return false; }
bool saveFanHealthConfig(const FanHealthConfig&) { return true; }
Temperatures::Sensor probes[3];
uint32_t probeRevision=0;
const Temperatures::Sensor& Temperatures::sensor(uint8_t i) { return probes[i]; }
uint32_t Temperatures::revision() { return probeRevision; }

int main() {
    Print output; Logger logger(output);
    Fans::begin(logger); Thermal::begin(logger);
    assert(!Thermal::automatic());
    assert(Thermal::setAutomatic(true) && savedThermal.automatic);
    assert(pinDuty[D1]==0 && pinDuty[D2]==0); // avvio Auto senza sonde: 100% PWM
    // ROM in ordine volutamente diverso dagli slot.
    const char* ids[]={"283fa3d4000000a5","28dc58d600000004","289fc3d4000000e8"};
    for(int i=0;i<3;++i) {
        strcpy(probes[i].id,ids[i]); probes[i].known=true; probes[i].valid=true;
        probes[i].celsius=25; probes[i].lastSuccessMs=1000;
    }
    fakeNow=1000; ++probeRevision; Thermal::update();
    assert(!strcmp(Thermal::status(),"regulating") && Fans::state(0).piMode);
    auto standby=Thermal::standbyParameters();
    standby.delaySeconds=10;
    failWrite=true;
    assert(!Thermal::saveStandbyParameters(standby) && Thermal::standbyParameters().delaySeconds==60);
    failWrite=false;
    assert(Thermal::saveStandbyParameters(standby) && savedThermal.standby.delaySeconds==10);
    auto noFilter=Thermal::parameters(); noFilter.filterSeconds=0;
    assert(Thermal::saveParameters(noFilter));
    // Tutte le sonde fredde: riferimenti zero e arresto PI, senza allarme.
    for(uint32_t t=2000;t<=12000;t+=1000) {
        fakeNow=t;
        for(auto& probe:probes) { probe.celsius=21; probe.lastSuccessMs=t; }
        ++probeRevision; Thermal::update();
    }
    assert(!strcmp(Thermal::status(),"standby") && Thermal::automatic());
    assert(Fans::state(0).targetRpm==0 && Fans::state(1).targetRpm==0);
    assert(pinDuty[D1]==1000 && pinDuty[D2]==1000);
    assert(!Fans::alarm(0) && !Fans::alarm(1));
    // Cambio di stato visibile a MQTT senza aspettare l'intervallo di telemetria.
    const auto standbyRevision=Thermal::revision();
    fakeNow=13000; probes[1].celsius=25; probes[1].lastSuccessMs=fakeNow;
    ++probeRevision; Thermal::update();
    assert(strcmp(Thermal::status(),"standby") && Thermal::revision()>standbyRevision);
    assert(Fans::state(0).targetRpm>=600 && Fans::state(1).targetRpm>=600);
    // Configurazione caricata dopo un riavvio simulato conserva anche lo standby.
    Thermal::begin(logger);
    assert(Thermal::automatic() && Thermal::standbyParameters().delaySeconds==10);
    probes[2].celsius=46; probes[2].lastSuccessMs=18000;
    fakeNow=18000; ++probeRevision; Thermal::update();
    assert(!strcmp(Thermal::status(),"overtemperature") && pinDuty[D1]==0 && pinDuty[D2]==0);
    failWrite=true;
    assert(!Thermal::setAutomatic(false) && Thermal::automatic());
    auto p=Thermal::parameters(); p.minimum[0]=700;
    assert(!Thermal::saveParameters(p) && Thermal::parameters().minimum[0]==600);
    failWrite=false;
    assert(Thermal::saveParameters(p) && savedThermal.parameters.minimum[0]==700);
    assert(Thermal::setAutomatic(false));
    assert(pinDuty[D1]==1000 && pinDuty[D2]==1000 && !Fans::state(0).piMode);
    assert(Fans::setManualSpeed(0,50));
    assert(Thermal::setAutomatic(true));
    assert(Thermal::setAutomatic(false));
    Fans::startTachTest();
    assert(!Thermal::setAutomatic(true));
    p=Thermal::parameters(); assert(!Thermal::saveParameters(p));
    Thermal::update(); assert(!strcmp(Thermal::status(),"tach_test"));
    float fields[Thermal::fieldCount];
    Thermal::toValues(p,fields); assert(Thermal::fromValues(fields,p));
    fields[12]=600.5f; assert(!Thermal::fromValues(fields,p));
    puts("PASS: ROM/ruoli, Auto/Manuale, emergenza, persistenza fallita/riuscita, blocco test e campi");
}
