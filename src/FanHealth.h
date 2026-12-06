#pragma once
#include <stdint.h>

struct FanHealthParameters {
    uint32_t startupSeconds = 15;
    uint32_t stoppedRpm = 30;
    uint32_t stoppedSeconds = 5;
    uint32_t minimumPercent = 70;
    uint32_t slowSeconds = 15;
    uint32_t recoveryRpm = 2300;
    uint32_t recoverySeconds = 10;
};
inline bool validFanHealthParameters(const FanHealthParameters& p) {
    return p.startupSeconds>=1 && p.startupSeconds<=300 && p.stoppedRpm<=300 &&
        p.stoppedSeconds>=1 && p.stoppedSeconds<=300 && p.minimumPercent>=1 &&
        p.minimumPercent<=100 && p.slowSeconds>=1 && p.slowSeconds<=600 &&
        p.recoveryRpm>p.stoppedRpm && p.recoveryRpm<=3000 &&
        p.recoverySeconds>=1 && p.recoverySeconds<=300;
}

class FanHealth {
public:
    enum class Fault { None, NoRotation, LowSpeed };
private:
    Fault fault_ = Fault::None;
    bool wasActive_ = false, pending_ = false, slowPending_ = false, recovering_ = false;
    uint32_t started_ = 0, pendingSince_ = 0, slowSince_ = 0, recoverySince_ = 0;
    const char* status_ = "off";
public:
    bool alarm() const { return fault_!=Fault::None; }
    const char* reason() const {
        return fault_==Fault::NoRotation?"rotation_not_detected":
            (fault_==Fault::LowSpeed?"insufficient_speed":"none");
    }
    const char* status() const { return status_; }
    void restartObservation() { wasActive_=pending_=slowPending_=recovering_=false; }
    void update(uint32_t now,bool active,bool pi,uint16_t target,uint32_t rpm,
                const FanHealthParameters& p) {
        if(!active) {
            wasActive_=pending_=slowPending_=recovering_=false;
            status_=alarm()?"fault_stopped":"off";
            return;
        }
        if(!wasActive_) { wasActive_=true; started_=now; pending_=slowPending_=recovering_=false; }
        const uint32_t minimum=(uint32_t(target)*p.minimumPercent+99)/100;
        if(alarm()) {
            const uint32_t threshold=pi && minimum>p.recoveryRpm?minimum:p.recoveryRpm;
            if(rpm>=threshold) {
                if(!recovering_) { recovering_=true; recoverySince_=now; }
                if(uint32_t(now-recoverySince_)>=p.recoverySeconds*1000UL) {
                    fault_=Fault::None; recovering_=pending_=slowPending_=false;
                    // Dopo il rientro, il comando normale ha un nuovo assestamento.
                    started_=now; status_="starting"; return;
                }
                status_="recovering";
            } else {
                recovering_=false;
                status_=fault_==Fault::NoRotation?"rotation_not_detected":"insufficient_speed";
            }
            return;
        }
        if(uint32_t(now-started_)<p.startupSeconds*1000UL) {
            status_="starting"; pending_=slowPending_=false; return;
        }
        const bool stopped=rpm<=p.stoppedRpm;
        const bool slow=pi && rpm<minimum;
        if(!stopped) pending_=false;
        else if(!pending_) { pending_=true; pendingSince_=now; }
        if(!slow) slowPending_=false;
        else if(!slowPending_) { slowPending_=true; slowSince_=now; }
        if(pending_ && uint32_t(now-pendingSince_)>=p.stoppedSeconds*1000UL)
            fault_=Fault::NoRotation;
        else if(slowPending_ && uint32_t(now-slowSince_)>=p.slowSeconds*1000UL)
            fault_=Fault::LowSpeed;
        if(alarm()) {
            pending_=slowPending_=false;
            status_=fault_==Fault::NoRotation?"rotation_not_detected":"insufficient_speed";
        } else status_=stopped?"pending_rotation":(slow?"pending_speed":"running");
    }
};

struct FanHealthConfig { FanHealthParameters channels[2]; };

struct FanHealthField { const char* key; const char* label; uint32_t minimum; uint32_t maximum; };
constexpr uint8_t fanHealthFieldCount=7;
inline const FanHealthField& fanHealthField(uint8_t i) {
    static const FanHealthField fields[]={
        {"startup","Tolleranza avviamento e rientro (s)",1,300},
        {"stopped_rpm","Rotazione assente: RPM minori o uguali a",0,300},
        {"stopped_time","Ritardo allarme rotazione assente (s)",1,300},
        {"percent","Velocità minima rispetto al riferimento PI (%)",1,100},
        {"slow_time","Ritardo allarme velocità insufficiente (s)",1,600},
        {"recovery_rpm","RPM minimi per rientro al comando massimo",1,3000},
        {"recovery_time","Conferma continua del recupero (s)",1,300}
    };
    return fields[i];
}
inline void fanHealthToValues(const FanHealthParameters& p,uint32_t v[fanHealthFieldCount]) {
    v[0]=p.startupSeconds; v[1]=p.stoppedRpm; v[2]=p.stoppedSeconds;
    v[3]=p.minimumPercent; v[4]=p.slowSeconds; v[5]=p.recoveryRpm; v[6]=p.recoverySeconds;
}
inline bool fanHealthFromValues(const uint32_t v[fanHealthFieldCount],FanHealthParameters& p) {
    for(uint8_t i=0;i<fanHealthFieldCount;++i) {
        const auto& f=fanHealthField(i);
        if(v[i]<f.minimum || v[i]>f.maximum) return false;
    }
    p.startupSeconds=v[0]; p.stoppedRpm=v[1]; p.stoppedSeconds=v[2];
    p.minimumPercent=v[3]; p.slowSeconds=v[4]; p.recoveryRpm=v[5]; p.recoverySeconds=v[6];
    return validFanHealthParameters(p);
}
