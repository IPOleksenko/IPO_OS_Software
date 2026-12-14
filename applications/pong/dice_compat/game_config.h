#pragma once

struct DipswitchBase;

struct GameConfig {
    GameConfig(const class CircuitDesc*, const char*) {}
    bool isDipswitch(const DipswitchBase*) const { return false; }
};
