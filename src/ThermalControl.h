#pragma once
#include <stdint.h>
#include <math.h>

struct ThermalParameters {
    float absoluteLow = 30, absoluteHigh = 40;
    float deltaLow = 8, deltaHigh = 18;
    float coupling = 0.8f, filterSeconds = 15;
    float riseRpm = 300, fallRpm = 100; // per aggiornamento nominale di 5 s
    float emergency = 45, recovery = 42;
    uint32_t recoverySeconds = 30, staleSeconds = 15;
    uint16_t minimum[2] = {600, 600};
    uint16_t maximum[2] = {2800, 2800};
};

inline bool validThermalParameters(const ThermalParameters& p) {
    const float values[] = {p.absoluteLow,p.absoluteHigh,p.deltaLow,p.deltaHigh,
        p.coupling,p.filterSeconds,p.riseRpm,p.fallRpm,p.emergency,p.recovery};
    for (float v : values) if (!isfinite(v)) return false;
    if (p.absoluteLow < -55 || p.absoluteHigh > 125 || p.absoluteLow >= p.absoluteHigh ||
        p.deltaLow < 0 || p.deltaLow >= p.deltaHigh || p.deltaHigh > 100 ||
        p.emergency < p.absoluteHigh || p.emergency > 125 ||
        p.recovery < -55 || p.recovery >= p.emergency ||
        p.coupling < 0 || p.coupling > 1 || p.filterSeconds < 0 || p.filterSeconds > 300 ||
        p.riseRpm < 1 || p.riseRpm > 3000 || p.fallRpm < 1 || p.fallRpm > 3000 ||
        p.recoverySeconds < 1 || p.recoverySeconds > 600 ||
        p.staleSeconds < 5 || p.staleSeconds > 300) return false;
    for (int i=0;i<2;++i)
        if (p.minimum[i] < 1 || p.minimum[i] > p.maximum[i] || p.maximum[i] > 3000) return false;
    return true;
}

struct ThermalInput {
    bool valid = false;
    float temperature = 0;
    uint32_t sampledAt = 0;
};

struct StandbyParameters {
    uint32_t enabled = 1;
    float ambientWake = 25;
    float internalHysteresis = 1, ambientHysteresis = 1, deltaHysteresis = 1;
    uint32_t delaySeconds = 60;
};
inline bool validStandbyParameters(const StandbyParameters& s,const ThermalParameters& p) {
    const float values[]={s.ambientWake,s.internalHysteresis,s.ambientHysteresis,s.deltaHysteresis};
    for(float v:values) if(!isfinite(v)) return false;
    return s.enabled<=1 && s.delaySeconds>=1 && s.delaySeconds<=3600 &&
        s.ambientWake>=-54 && s.ambientWake<=125 &&
        s.internalHysteresis>0 && s.internalHysteresis<=10 &&
        s.ambientHysteresis>0 && s.ambientHysteresis<=10 &&
        s.deltaHysteresis>0 && s.deltaHysteresis<=10 && validThermalParameters(p);
}
struct ThermalResult {
    uint16_t rpm[2] = {};
    bool fullSpeed = false;
    const char* status = "waiting_sensors";
};

// Ordine fisso: esterna, superiore, inferiore. Nessuna dipendenza da MQTT o GPIO.
class ThermalControl {
    bool seen_[3] = {}, filtered_[3] = {};
    uint32_t lastGood_[3] = {}, lastFilter_[3] = {};
    float raw_[3] = {}, filter_[3] = {}, targets_[2] = {};
    bool hot_ = false, cooling_ = false, haveStep_ = false;
    bool sleeping_ = false, standbyPending_ = false;
    uint32_t coolSince_ = 0, lastStep_ = 0;
    uint32_t standbySince_ = 0;
    ThermalResult result_;
    static float maximum(float a,float b) { return a>b?a:b; }
    static float curve(float t,float low,float high) {
        return t<=low?0:(t>=high?1:(t-low)/(high-low));
    }
public:
    void reset(float firstTarget=0,float secondTarget=0) {
        *this = ThermalControl{};
        targets_[0]=firstTarget; targets_[1]=secondTarget;
    }
    void reconfigure() {
        // Conserva richiesta corrente e allarme attivo durante il salvataggio.
        for(int i=0;i<3;++i) filtered_[i]=false;
        cooling_=false;
        haveStep_=false;
        sleeping_=standbyPending_=false;
    }
    const ThermalResult& update(uint32_t now,const ThermalInput in[3],bool newReading,
                                const ThermalParameters& p,
                                const StandbyParameters& standby=StandbyParameters{},bool fanAlarm=false) {
        if (newReading) for (int i=0;i<3;++i) {
            if (!in[i].valid || !isfinite(in[i].temperature)) continue;
            raw_[i] = in[i].temperature;
            seen_[i] = true;
            lastGood_[i] = in[i].sampledAt;
            const float dt = uint32_t(in[i].sampledAt-lastFilter_[i])/1000.0f;
            if (!filtered_[i] || p.filterSeconds == 0) filter_[i] = raw_[i];
            else filter_[i] += (1-expf(-dt/p.filterSeconds))*(raw_[i]-filter_[i]);
            lastFilter_[i] = in[i].sampledAt;
            filtered_[i] = true;
        }
        bool fresh[3];
        for(int i=0;i<3;++i) fresh[i]=seen_[i] && uint32_t(now-lastGood_[i]) < p.staleSeconds*1000UL;
        if ((fresh[1] && raw_[1]>=p.emergency) || (fresh[2] && raw_[2]>=p.emergency)) hot_=true;
        if (hot_) {
            const bool cool = fresh[1] && fresh[2] && in[1].valid && in[2].valid &&
                raw_[1]<p.recovery && raw_[2]<p.recovery;
            if (!cool) cooling_=false;
            else if (!cooling_) { cooling_=true; coolSince_=now; }
            else if (uint32_t(now-coolSince_)>=p.recoverySeconds*1000UL) { hot_=false; cooling_=false; }
        }
        result_.fullSpeed = !fresh[1] || !fresh[2] || hot_;
        if (result_.fullSpeed) {
            sleeping_=standbyPending_=false;
            result_.status = !fresh[1] || !fresh[2] ? "internal_sensor_fault" : "overtemperature";
            for(int i=0;i<2;++i) { targets_[i]=p.maximum[i]; result_.rpm[i]=p.maximum[i]; }
            lastStep_=now; haveStep_=true;
            return result_;
        }
        const bool ambient = fresh[0] && in[0].valid;
        const bool allValid=ambient && fresh[1] && fresh[2] && in[1].valid && in[2].valid;
        bool woke=false;
        if(sleeping_) {
            // Riavvio sulle temperature correnti non filtrate: nessuna attesa del filtro.
            const bool warm=raw_[0]>=standby.ambientWake || raw_[1]>=p.absoluteLow ||
                raw_[2]>=p.absoluteLow || raw_[1]-raw_[0]>=p.deltaLow || raw_[2]-raw_[0]>=p.deltaLow;
            if(!standby.enabled || !allValid || fanAlarm || warm) {
                sleeping_=false; standbyPending_=false; woke=true;
                for(int i=0;i<2;++i) targets_[i]=p.minimum[i];
                haveStep_=false;
            }
        }
        bool cold=standby.enabled && allValid && !fanAlarm;
        if(cold) for(int i=1;i<3;++i) {
            // Sia valori correnti sia filtrati devono confermare il raffreddamento.
            if(raw_[i]>=p.absoluteLow-standby.internalHysteresis ||
               filter_[i]>=p.absoluteLow-standby.internalHysteresis ||
               raw_[i]-raw_[0]>=p.deltaLow-standby.deltaHysteresis ||
               filter_[i]-filter_[0]>=p.deltaLow-standby.deltaHysteresis) cold=false;
        }
        if(raw_[0]>=standby.ambientWake-standby.ambientHysteresis ||
           filter_[0]>=standby.ambientWake-standby.ambientHysteresis) cold=false;
        if(!sleeping_) {
            if(!cold) standbyPending_=false;
            else if(!standbyPending_) { standbyPending_=true; standbySince_=now; }
            else if(uint32_t(now-standbySince_)>=standby.delaySeconds*1000UL) sleeping_=true;
        }
        if(sleeping_) {
            result_.status="standby";
            for(int i=0;i<2;++i) { targets_[i]=0; result_.rpm[i]=0; }
            lastStep_=now; haveStep_=true;
            return result_;
        }
        result_.status = ambient ? "regulating" : "ambient_fallback";
        if (!newReading && !woke) return result_;
        float demand[2];
        for (int channel=0;channel<2;++channel) {
            const int zone=channel==0?2:1;
            demand[channel]=curve(filter_[zone],p.absoluteLow,p.absoluteHigh);
            if (ambient) demand[channel]=maximum(demand[channel],
                curve(filter_[zone]-filter_[0],p.deltaLow,p.deltaHigh));
        }
        // Durante un errore breve la richiesta puo' salire ma non scendere.
        const bool invalidInternal = !in[1].valid || !in[2].valid;
        const float dt = haveStep_ ? uint32_t(now-lastStep_)/5000.0f : 1;
        const float step = dt>1?1:dt; // niente salti di rampa dopo blocchi prolungati
        for(int i=0;i<2;++i) {
            const float d=maximum(demand[i],p.coupling*demand[1-i]);
            float wanted=p.minimum[i]+d*(p.maximum[i]-p.minimum[i]);
            if(invalidInternal && wanted<targets_[i]) wanted=targets_[i];
            float diff=wanted-targets_[i];
            if(diff>p.riseRpm*step) diff=p.riseRpm*step;
            if(diff< -p.fallRpm*step) diff= -p.fallRpm*step;
            targets_[i]+=diff;
            if(targets_[i]<p.minimum[i]) targets_[i]=p.minimum[i];
            if(targets_[i]>p.maximum[i]) targets_[i]=p.maximum[i];
            result_.rpm[i]=static_cast<uint16_t>(roundf(targets_[i]));
        }
        lastStep_=now; haveStep_=true;
        return result_;
    }
};
