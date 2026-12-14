#pragma once
#include <cstdint>

struct RealTimeClock {
    int64_t get_usecs() const { return 0; }
    RealTimeClock& operator+=(int64_t) { return *this; }
};
