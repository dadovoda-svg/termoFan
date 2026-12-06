#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "ThermalControl.h"

void sample(ThermalInput in[3],uint32_t t,float ambient,float upper,float lower) {
    const float v[]={ambient,upper,lower};
    for(int i=0;i<3;++i) { in[i].valid=true; in[i].sampledAt=t; in[i].temperature=v[i]; }
}
int main() {
    ThermalParameters p;
    assert(validThermalParameters(p));
    ThermalControl c;
    ThermalInput in[3];
    assert(c.update(0,in,true,p).fullSpeed); // avvio senza sensori
    c.reset();
    sample(in,0,22,22,22);
    auto r=c.update(0,in,true,p);
    assert(!r.fullSpeed && r.rpm[0]==600 && r.rpm[1]==600);
    p.filterSeconds=0;
    for(uint32_t t=5000;t<=50000;t+=5000) {
        sample(in,t,22,34,29);
        r=c.update(t,in,true,p);
    }
    assert(r.rpm[0]==1304 && r.rpm[1]==1480); // domanda alta 40%, bassa coordinata 32%
    // Delta sull'ambiente dominante anche sotto la soglia assoluta.
    ThermalControl relative;
    ThermalParameters fast=p; fast.riseRpm=fast.fallRpm=3000;
    sample(in,50000,10,28,25);
    auto relativeResult=relative.update(50000,in,true,fast);
    assert(relativeResult.rpm[0]==2360 && relativeResult.rpm[1]==2800);
    // Ambiente caldo: la temperatura assoluta prevale sul delta piccolo.
    sample(in,55000,32,39,34);
    relativeResult=relative.update(55000,in,true,fast);
    assert(relativeResult.rpm[0]==2184 && relativeResult.rpm[1]==2580);
    sample(in,50000,22,34,29);
    in[0].valid=false;
    r=c.update(51000,in,true,p);
    assert(!strcmp(r.status,"ambient_fallback") && !r.fullSpeed);
    // Singolo errore interno: mantieni cache, non scendere.
    in[1].valid=false;
    r=c.update(55000,in,true,p);
    assert(!r.fullSpeed && r.rpm[1]>=1480);
    r=c.update(65000,in,false,p);
    assert(r.fullSpeed && !strcmp(r.status,"internal_sensor_fault"));
    sample(in,70000,22,46,25);
    r=c.update(70000,in,true,p);
    assert(r.fullSpeed && !strcmp(r.status,"overtemperature"));
    sample(in,75000,22,41,25);
    assert(c.update(75000,in,true,p).fullSpeed);
    for(uint32_t t=80000;t<=100000;t+=5000) {
        sample(in,t,22,41,25);
        assert(c.update(t,in,true,p).fullSpeed);
    }
    sample(in,105000,22,41,25);
    assert(!c.update(105000,in,true,p).fullSpeed); // 30 s sotto 42
    // Picco interrompe il conteggio di rientro, anche prima del successivo filtro.
    sample(in,110000,22,46,25); assert(c.update(110000,in,true,p).fullSpeed);
    c.reconfigure(); // salvataggio parametri non cancella un allarme latched
    sample(in,115000,22,41,25); assert(c.update(115000,in,true,p).fullSpeed);
    sample(in,120000,22,43,25); assert(c.update(120000,in,true,p).fullSpeed);
    sample(in,125000,22,41,25); assert(c.update(125000,in,true,p).fullSpeed);
    for(uint32_t t=130000;t<155000;t+=5000) {
        sample(in,t,22,41,25); assert(c.update(t,in,true,p).fullSpeed);
    }
    sample(in,155000,22,41,25); assert(!c.update(155000,in,true,p).fullSpeed);
    // Limiti di rampa, filtro e protezione non filtrata.
    c.reset(); p=ThermalParameters{};
    sample(in,0,22,25,25); c.update(0,in,true,p);
    sample(in,5000,22,40,40); r=c.update(5000,in,true,p);
    assert(r.rpm[0]<=900 && r.rpm[0]>=600);
    sample(in,10000,22,46,40); assert(c.update(10000,in,true,p).fullSpeed);
    p.absoluteLow=p.absoluteHigh; assert(!validThermalParameters(p));
    p=ThermalParameters{}; p.coupling=NAN; assert(!validThermalParameters(p));
    // Rollover: eta' reale dei sensori resta corretta.
    c.reset(); p=ThermalParameters{};
    sample(in,UINT32_MAX-4000,22,25,25); c.update(UINT32_MAX-4000,in,true,p);
    assert(!c.update(4999,in,false,p).fullSpeed);
    assert(c.update(11000,in,false,p).fullSpeed);
    puts("PASS: curve, coordinamento, filtro, rampe, allarme, rientro, cache, fallback e rollover");
}
