#pragma once
#include <math.h>

struct PiParameters {
    float kp = 0.02f; // percentuale comando / RPM
    float ki = 0.01f; // percentuale comando / (RPM * secondo)
    float maxOutput = 100.0f;
};

inline bool validPiParameters(const PiParameters& p) {
    return isfinite(p.kp) && isfinite(p.ki) && isfinite(p.maxOutput) &&
        p.kp >= 0 && p.kp <= 1 && p.ki >= 0 && p.ki <= 1 &&
        (p.kp > 0 || p.ki > 0) && p.maxOutput >= 1 && p.maxOutput <= 100;
}

class PiController {
    float integral_ = 0;
    static float clamp(float x, float top) { return x < 0 ? 0 : (x > top ? top : x); }
public:
    void reset(float seed = 0) { integral_ = clamp(seed, 100); }
    float integral() const { return integral_; }
    float update(float target, float measured, float seconds, const PiParameters& p) {
        if (target <= 0) { reset(); return 0; }
        const float error = target - measured;
        // Evita accumuli eccessivi dopo ritardi del loop, mantenendo gli RPM
        // calcolati sulla finestra di misura effettiva.
        const float dt = seconds < 0 ? 0 : (seconds > 2 ? 2 : seconds);
        integral_ = clamp(integral_, p.maxOutput);
        const float candidate = clamp(integral_ + p.ki * error * dt, p.maxOutput);
        const float proposed = p.kp * error + candidate;
        // Integrazione condizionale: non accumula nella direzione di saturazione.
        if (!((proposed > p.maxOutput && error > 0) || (proposed < 0 && error < 0)))
            integral_ = candidate;
        return clamp(p.kp * error + integral_, p.maxOutput);
    }
};
