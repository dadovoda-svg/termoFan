#include <assert.h>
#include <string.h>
#include "Arduino.h"
#include "Fans.h"
#include "WifiConfig.h"

uint32_t fakeNow=0;
int pinDuty[17]={};
void (*handlers[17])()={};
bool failWrite=false;
bool loadFanPiConfig(FanPiConfig&) { return false; }
bool saveFanPiConfig(const FanPiConfig&) { return true; }
bool loadFanHealthConfig(FanHealthConfig&) { return false; }
bool saveFanHealthConfig(const FanHealthConfig&) { return !failWrite; }
void tick(uint32_t count1,uint32_t count2) {
    for(uint32_t i=0;i<count1;++i) handlers[D5]();
    for(uint32_t i=0;i<count2;++i) handlers[D6]();
    fakeNow+=1000; Fans::update();
}
int main() {
    Print output; Logger logger(output); Fans::begin(logger);
    FanHealthParameters p[Fans::count];
    for(auto& c:p) { c.startupSeconds=1; c.stoppedSeconds=1; c.slowSeconds=2; c.recoverySeconds=2; }
    failWrite=true; assert(!Fans::saveHealthConfig(p));
    assert(Fans::healthParameters(0).startupSeconds==15);
    failWrite=false; assert(Fans::saveHealthConfig(p));
    assert(Fans::setManualSpeed(0,50)); assert(Fans::setManualSpeed(1,25));
    tick(0,30); tick(0,30); tick(0,30);
    assert(Fans::alarm(0) && !Fans::alarm(1));
    assert(pinDuty[D1]==0 && pinDuty[D2]!=0);
    assert(Fans::forcedFullSpeed(0) && !Fans::forcedFullSpeed(1));
    Fans::setAutomaticDiagnostics(true);
    assert(pinDuty[D2]==0 && Fans::forcedFullSpeed(1));
    assert(!Fans::alarm(1));
    Fans::setAutomaticDiagnostics(false);
    assert(pinDuty[D2]!=0 && Fans::forcedFullSpeed(0));
    tick(30,30); tick(30,30); tick(30,30); assert(Fans::alarm(0)); // 900 RPM non bastano
    tick(80,30); tick(80,30); tick(80,30);
    assert(!Fans::alarm(0) && !Fans::forcedFullSpeed(0));
    assert(Fans::state(0).speed==50 && Fans::state(1).speed==25);
    tick(0,30); tick(0,30); tick(0,30); tick(0,30);
    assert(Fans::alarm(0));
    Fans::setManualSpeed(0,0);
    assert(Fans::alarm(0) && !Fans::forcedFullSpeed(0) && pinDuty[D1]==1000);
    assert(!strcmp(Fans::healthStatus(0),"fault_stopped"));
    assert(Fans::setTargetRpm(0,1500));
    assert(Fans::forcedFullSpeed(0) && Fans::state(0).piMode && Fans::state(0).targetRpm==1500);
    tick(80,30); tick(80,30); tick(80,30);
    assert(!Fans::alarm(0) && Fans::state(0).piMode && Fans::state(0).targetRpm==1500);
    tick(0,30); tick(0,30); tick(0,30); tick(0,30);
    assert(Fans::alarm(0));
    Fans::startTachTest();
    assert(Fans::tachTestRunning() && Fans::alarm(0) && !Fans::forcedFullSpeed(0));
    assert(!Fans::saveHealthConfig(p));
    for(int i=0;i<180;++i) tick(0,0);
    assert(!Fans::tachTestRunning() && pinDuty[D1]==1000 && pinDuty[D2]==1000);
    tick(0,0); assert(Fans::alarm(0));
    puts("PASS: persistenza, forzatura selettiva/Auto, recupero manuale/PI, stop, recidiva e test T");
}
