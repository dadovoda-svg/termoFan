#pragma once
#include <stdint.h>
#include <stdio.h>
#define IRAM_ATTR
constexpr uint8_t D1 = 5, D2 = 4, D5 = 14, D6 = 12;
constexpr int INPUT = 0, OUTPUT = 1, FALLING = 2;
extern uint32_t fakeNow;
extern int pinDuty[17];
extern void (*handlers[17])();
inline unsigned long millis() { return fakeNow; }
inline void analogWriteFreq(uint32_t) {}
inline void analogWriteRange(uint16_t) {}
inline void analogWrite(uint8_t pin, int duty) { pinDuty[pin] = duty; }
inline void pinMode(uint8_t, int) {}
inline int digitalPinToInterrupt(uint8_t pin) { return pin; }
inline void attachInterrupt(int pin, void (*handler)(), int) { handlers[pin] = handler; }
inline void noInterrupts() {}
inline void interrupts() {}
