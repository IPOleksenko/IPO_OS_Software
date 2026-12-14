#pragma once
#include "chip_desc.h"
#include "input_desc.h"
#include "settings.h"

struct Coin {
    enum COINS {
        COIN1_LO = 1, COIN2_LO = 2, COIN3_LO = 3, COIN4_LO = 4,
        COIN1_HI = i1, COIN2_HI = i2, COIN3_HI = i3, COIN4_HI = i4
    };
    enum DOLLARS { DOLLAR_LO = 5, DOLLAR_HI = i5 };
};

class Input {
public:
    /* Normalized paddle vertical positions: 0.0 = top, 1.0 = bottom */
    double paddle_pos[2] = { 0.5, 0.5 };
    bool coin_active = false;
};

class Mono555Desc;

template <unsigned PADDLE, bool HORIZONTAL>
class AnalogInputDesc {
public:
    double min_val, max_val;
    Mono555Desc *desc;

    AnalogInputDesc(double mn, double mx, Mono555Desc *d)
        : min_val(mn), max_val(mx), desc(d) {}

    static CUSTOM_LOGIC( analog_input );
};

typedef AnalogInputDesc<0, false> Paddle1VerticalDesc;
typedef AnalogInputDesc<1, false> Paddle2VerticalDesc;

extern CHIP_DESC( PADDLE1_VERTICAL_INPUT );
extern CHIP_DESC( PADDLE2_VERTICAL_INPUT );
extern CHIP_DESC( COIN_INPUT );

#define PADDLE_CONNECTION( c1, c2 ) CONNECTION(c1, i3, c2, i3)
#define THROTTLE_CONNECTION( c1, c2 ) CONNECTION(c1, i3, c2, i3)
