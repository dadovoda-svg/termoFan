#include <assert.h>
#include <stdio.h>
#include "PiController.h"

int main() {
    PiParameters p;
    PiController a, b;
    assert(validPiParameters(p));
    assert(fabsf(a.update(1000, 0, 1, p) - 30) < 0.001f);
    assert(b.integral() == 0); // stato indipendente
    assert(a.update(0, 1000, 1, p) == 0 && a.integral() == 0);
    p.kp = 1;
    for (int i = 0; i < 100; ++i) assert(a.update(3000, 0, 1, p) == 100);
    assert(a.integral() == 0); // nessun windup su riferimento irraggiungibile
    assert(a.update(100, 1000, 1, p) == 0);
    p = PiParameters{};
    p.maxOutput = 40;
    assert(a.update(3000, 0, 1, p) == 40);
    a.reset();
    assert(fabsf(a.update(100, 0, 100, p) - 4) < 0.001f); // dt limitato a 2 s
    p.kp = NAN;
    assert(!validPiParameters(p));
    p = PiParameters{};
    p.kp = p.ki = 0;
    assert(!validPiParameters(p));
    // Impianto simulato di primo ordine, due riferimenti differenti.
    p = PiParameters{};
    a.reset(); b.reset();
    float rpmA = 0, rpmB = 0;
    for (int i = 0; i < 120; ++i) {
        const float uA = a.update(1500, rpmA, 1, p);
        const float uB = b.update(2200, rpmB, 1, p);
        assert(uA >= 0 && uA <= 100 && uB >= 0 && uB <= 100);
        rpmA += 0.4f * (uA * 30 - rpmA);
        rpmB += 0.4f * (uB * 30 - rpmB);
    }
    assert(fabsf(rpmA - 1500) < 10 && fabsf(rpmB - 2200) < 10);
    puts("PASS: PI, arresto, indipendenza, anti-windup, limite, dt e convergenza simulata");
}
