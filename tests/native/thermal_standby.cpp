#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "ThermalControl.h"

void sample(ThermalInput in[3],uint32_t t,float ambient=21,float upper=22,float lower=22) {
    const float v[]={ambient,upper,lower};
    for(int i=0;i<3;++i) { in[i].valid=true; in[i].temperature=v[i]; in[i].sampledAt=t; }
}
void sleep(ThermalControl& c,ThermalInput in[3],const ThermalParameters& p,const StandbyParameters& s,uint32_t start=0) {
    for(uint32_t dt=0;dt<=60000;dt+=5000) {
        sample(in,start+dt);
        const auto& r=c.update(start+dt,in,true,p,s);
        assert(!strcmp(r.status,dt<60000?"regulating":"standby"));
        assert(!r.fullSpeed);
        assert(dt<60000?r.rpm[0]>=600:r.rpm[0]==0);
    }
}
int main() {
    ThermalParameters p; p.filterSeconds=0;
    StandbyParameters s;
    ThermalInput in[3]; ThermalControl c;
    assert(validStandbyParameters(s,p));
    sleep(c,in,p,s);
    auto r=c.update(60500,in,false,p,s);
    assert(!strcmp(r.status,"standby") && r.rpm[0]==0 && r.rpm[1]==0);
    sample(in,61000,24.5f,29.5f,29.5f); // banda d'isteresi: resta fermo
    assert(!strcmp(c.update(61000,in,true,p,s).status,"standby"));
    sample(in,66000,25,29.5f,29.5f);
    r=c.update(66000,in,true,p,s);
    assert(strcmp(r.status,"standby") && r.rpm[0]>=600 && r.rpm[1]>=600);
    c.reset(); sleep(c,in,p,s);
    sample(in,65000,21,30,22);
    assert(strcmp(c.update(65000,in,true,p,s).status,"standby"));
    c.reset(); sleep(c,in,p,s);
    sample(in,65000,20,28,22); // delta=8 riavvia pur con temperatura assoluta bassa
    assert(strcmp(c.update(65000,in,true,p,s).status,"standby"));
    c.reset(); sleep(c,in,p,s);
    sample(in,65000); in[0].valid=false;
    r=c.update(65000,in,true,p,s);
    assert(!strcmp(r.status,"ambient_fallback") && r.rpm[0]>=600);
    c.reset(); sleep(c,in,p,s);
    in[1].valid=false;
    r=c.update(61000,in,true,p,s);
    assert(strcmp(r.status,"standby") && r.rpm[0]>=600);
    r=c.update(75000,in,false,p,s);
    assert(r.fullSpeed && !strcmp(r.status,"internal_sensor_fault"));
    c.reset(); sleep(c,in,p,s);
    sample(in,65000,21,45,22);
    assert(c.update(65000,in,true,p,s).fullSpeed);
    c.reset(); sleep(c,in,p,s);
    r=c.update(60500,in,false,p,s,true);
    assert(strcmp(r.status,"standby") && r.rpm[0]>=600);
    // Un allarme impedisce ingresso e conferma anche con aria fresca.
    for(uint32_t t=65000;t<=130000;t+=5000) {
        sample(in,t); assert(strcmp(c.update(t,in,true,p,s,true).status,"standby"));
    }
    // Un errore intermedio azzera i 60 secondi di conferma.
    c.reset();
    for(uint32_t t=0;t<=30000;t+=5000) { sample(in,t); c.update(t,in,true,p,s); }
    in[0].valid=false; c.update(31000,in,true,p,s);
    for(uint32_t t=35000;t<95000;t+=5000) {
        sample(in,t); assert(strcmp(c.update(t,in,true,p,s).status,"standby"));
    }
    sample(in,95000); assert(!strcmp(c.update(95000,in,true,p,s).status,"standby"));
    s.enabled=0; r=c.update(96000,in,false,p,s);
    assert(strcmp(r.status,"standby") && r.rpm[0]>=600);
    // Il filtro non ritarda il risveglio: allarme e wake usano anche i dati correnti.
    s=StandbyParameters{}; p.filterSeconds=300; c.reset(); sleep(c,in,p,s);
    sample(in,65000,25,22,22);
    assert(strcmp(c.update(65000,in,true,p,s).status,"standby"));
    // Uguaglianza alla soglia OFF non basta a far partire il conteggio.
    p.filterSeconds=0; c.reset();
    for(uint32_t t=0;t<=70000;t+=5000) {
        sample(in,t,24,28,28); assert(strcmp(c.update(t,in,true,p,s).status,"standby"));
    }
    // Deadline attraversa il rollover, senza bloccare letture o controlli.
    c.reset(); sleep(c,in,p,s,UINT32_MAX-30000);
    s.deltaHysteresis=0; assert(!validStandbyParameters(s,p));
    s=StandbyParameters{}; s.delaySeconds=0; assert(!validStandbyParameters(s,p));
    puts("PASS: timer standby, isteresi, 3 risvegli, sonde/allarmi, emergenza, filtro, disabilitazione e rollover");
}
