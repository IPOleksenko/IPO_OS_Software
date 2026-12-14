#pragma once
#include <cstdint>

struct KeyAssignment {
    enum InputType { NONE = 0, KEYBOARD, JOYSTICK_AXIS, JOYSTICK_BUTTON };
    unsigned type = NONE;
    unsigned button = 0;
    unsigned joystick = 0;
    KeyAssignment(unsigned t = NONE, unsigned b = 0, unsigned j = 0)
        : type(t), button(b), joystick(j) {}
};

struct Settings {
    unsigned num_mice = 0;
    bool pause = false;
    bool throttle = false;
    bool fullscreen = true;

    struct Audio {
        enum Frequency { FREQ_22500 = 0, FREQ_44100, FREQ_48000, FREQ_96000 };
        static const int FREQUENCIES[];
        unsigned frequency = FREQ_22500;
        unsigned volume = 500;
        bool mute = false;
    } audio;

    struct Video {
        enum Multisampling { NONE = 0, TWO_X, FOUR_X, EIGHT_X };
        unsigned multisampling = 0;
        unsigned brightness = 0;
        unsigned contrast = 100;
        bool keep_aspect = true;
        bool vsync = false;
        bool status_visible = false;
    } video;

    struct Input {
        enum JoystickMode { JOYSTICK_RELATIVE = 0, JOYSTICK_ABSOLUTE = 1 };
        struct Paddle {
            bool use_mouse = false;
            struct { unsigned mouse = 0, axis = 0; } x_axis, y_axis;
            unsigned mouse_sensitivity = 50;
            bool use_keyboard = true;
            unsigned keyboard_sensitivity = 50;
            KeyAssignment up, down, left, right;
            bool use_joystick = false;
            struct { unsigned joystick = 0, axis = 0; } joy_x_axis, joy_y_axis;
            unsigned joystick_mode = 0;
            unsigned joystick_sensitivity = 50;
        } paddle[4];
        struct Wheel {
            bool use_mouse = false;
            struct { unsigned mouse = 0, axis = 0; } axis;
            unsigned mouse_sensitivity = 50;
            bool use_keyboard = false;
            unsigned keyboard_sensitivity = 50;
            KeyAssignment left, right;
        } wheel[4];
        struct Throttle {
            KeyAssignment key;
            unsigned keyboard_sensitivity = 50;
        } throttle[1];
        struct Joystick {
            KeyAssignment up, down, left, right;
        } joystick[2];
        struct Button {
            KeyAssignment button1, button2, button3;
        } buttons[6];
        struct CoinStart {
            KeyAssignment coin1, coin2, coin3, coin4, dollar, start1, start2;
        } coin_start;
    } input;
};
