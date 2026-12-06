#include <assert.h>
#include <stdio.h>
#include "TelemetrySchedule.h"

int main() {
    TelemetrySchedule s;
    assert(s.interval() == 5 && s.expiry() == 20);
    s.sent(1000);
    assert(!s.due(5999) && s.due(6000));
    s.configure(30);
    assert(s.expiry() == 95 && !s.due(30999) && s.due(31000));
    // Letture locali e controlli frequenti non spostano l'ultimo invio.
    for (uint32_t t = 1001; t < 31000; ++t) assert(!s.due(t));
    assert(s.due(31000) && s.due(32000)); // ritenta finche' non confermato
    s.sent(32000);
    assert(!s.due(61999) && s.due(62000));
    s.configure(0); s.configure(3601);
    assert(s.interval() == 30);
    s.configure(3600);
    assert(s.expiry() == 10805);
    s.sent(100);
    assert(!s.due(3600099) && s.due(3600100));
    s.configure(1);
    assert(s.expiry() == 20);
    s.sent(UINT32_MAX - 500);
    assert(!s.due(498) && s.due(499)); // rollover millis
    s.sent(10000);
    assert(!s.due(10999) && s.due(11000));
    puts("PASS: intervalli, limiti, scadenza, ripetizioni, ritardi e rollover");
}
