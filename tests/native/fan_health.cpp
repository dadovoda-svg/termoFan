#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "FanHealth.h"

int main() {
    FanHealthParameters p;
    assert(validFanHealthParameters(p));
    FanHealth h;
    h.update(0,false,false,0,2900,p);
    assert(!h.alarm() && !strcmp(h.status(),"off"));
    h.update(1000,true,true,1500,0,p);
    h.update(15999,true,true,1500,0,p);
    assert(!h.alarm() && !strcmp(h.status(),"starting"));
    h.update(16000,true,true,1500,0,p);
    h.update(20999,true,true,1500,0,p); assert(!h.alarm());
    h.update(21000,true,true,1500,0,p); assert(h.alarm());
    assert(!strcmp(h.reason(),"rotation_not_detected"));
    h.update(22000,true,true,1500,800,p); assert(h.alarm());
    h.update(23000,true,true,1500,2400,p); assert(h.alarm());
    h.update(32999,true,true,1500,2400,p); assert(h.alarm());
    h.update(33000,true,true,1500,2400,p); assert(!h.alarm());
    h.update(48000,true,true,1500,900,p);
    h.update(63000,true,true,1500,900,p); assert(h.alarm());
    assert(!strcmp(h.reason(),"insufficient_speed"));
    h.update(64000,false,true,0,0,p);
    assert(h.alarm() && !strcmp(h.status(),"fault_stopped"));
    h.restartObservation(); assert(h.alarm()); // salvare i parametri non cancella l'allarme
    h.update(65000,true,true,3000,2400,p);
    h.update(80000,true,true,3000,2400,p); assert(!h.alarm());
    // Interruzione del recupero azzera il conteggio.
    FanHealth r; p.startupSeconds=1; p.stoppedSeconds=1;
    r.update(0,true,false,0,0,p); r.update(1000,true,false,0,0,p);
    r.update(2000,true,false,0,0,p); assert(r.alarm());
    r.update(3000,true,false,0,2400,p); r.update(12000,true,false,0,800,p);
    r.update(13000,true,false,0,2400,p); r.update(22000,true,false,0,2400,p); assert(r.alarm());
    r.update(23000,true,false,0,2400,p); assert(!r.alarm());
    // Manuale basso: 85 RPM sono accettabili, nessuna curva RPM inventata.
    FanHealth manual;
    for(uint32_t t=0;t<=100000;t+=1000) manual.update(t,true,false,0,85,p);
    assert(!manual.alarm());
    // Impulsi intermittenti non azzerano il ritardo continuo di velocita' insufficiente.
    FanHealth intermittent; p.stoppedSeconds=5; p.slowSeconds=5;
    for(uint32_t t=0;t<=7000;t+=1000) intermittent.update(t,true,true,1500,(t/1000)%2?60:0,p);
    assert(intermittent.alarm() && !strcmp(intermittent.reason(),"insufficient_speed"));
    // La soglia relativa resta vincolante anche al massimo se configurata piu' alta.
    p.minimumPercent=95;
    intermittent.update(8000,true,true,3000,2500,p);
    intermittent.update(20000,true,true,3000,2500,p); assert(intermittent.alarm());
    // Rollover dei temporizzatori.
    FanHealth wrap; p=FanHealthParameters{}; p.startupSeconds=1; p.stoppedSeconds=1;
    wrap.update(UINT32_MAX-1500,true,false,0,0,p);
    wrap.update(UINT32_MAX-500,true,false,0,0,p);
    wrap.update(499,true,false,0,0,p); assert(wrap.alarm());
    p.recoveryRpm=p.stoppedRpm; assert(!validFanHealthParameters(p));
    puts("PASS: avviamento, due guasti, recupero, rientro interrotto, allarme da fermo, manuale basso, impulsi intermittenti e rollover");
}
