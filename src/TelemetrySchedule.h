#pragma once
#include <stdint.h>

class TelemetrySchedule {
    uint32_t lastSent_ = 0;
    uint32_t seconds_ = 5;
public:
    static bool valid(uint32_t seconds) { return seconds >= 1 && seconds <= 3600; }
    void configure(uint32_t seconds) { if (valid(seconds)) seconds_ = seconds; }
    uint32_t interval() const { return seconds_; }
    bool due(uint32_t now) const { return uint32_t(now - lastSent_) >= seconds_ * 1000UL; }
    void sent(uint32_t now) { lastSent_ = now; }
    uint32_t expiry() const { return seconds_ * 3 + 5 < 20 ? 20 : seconds_ * 3 + 5; }
};
