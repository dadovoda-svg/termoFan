#pragma once
class Print {
public:
    template<typename... Args> void printf(const char*, Args...) {}
};
