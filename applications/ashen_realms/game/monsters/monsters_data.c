#include "monsters.h"
#include "../../engine/gfx/ascii_fb.h"
#include <string.h>

/*
 * Real resistances / vulnerabilities per monster archetype:
 * Positive = resistance (+50% takes 0.5x), Negative = vulnerability (-80% takes 1.8x).
 * Order: { Physical, Fire, Ice, Poison, Shadow, Holy }
 */
static const monster_def_t s_monsters[MON_ARCHETYPE_COUNT] = {
    /* 0..3 Forgotten Lands & Gloomy Forest */
    { MON_ASH_RAT,      "Ash Rat",       MTIER_WEAK,   AI_ROLE_MELEE,   REGION_FORGOTTEN_LANDS,  1,  45,  8,  2, 3.8f, 1.4f, 1.1f, 9.0f,
      DMG_PHYSICAL, STATUS_BLEED, 0.20f, {  0, -25,  0,  20,  0,  0 }, 'r', 1, ASHEN_RGB(175, 155, 130), 22, 8 },
    { MON_RISEN_THRALL, "Risen Thrall",  MTIER_WEAK,   AI_ROLE_MELEE,   REGION_FORGOTTEN_LANDS,  2,  65, 11,  4, 2.7f, 1.5f, 1.3f, 10.0f,
      DMG_PHYSICAL, STATUS_NONE,  0.00f, { 10, -45,  0,  40, 45, -75 }, 'z', 1, ASHEN_RGB(150, 185, 155), 32, 12 },
    { MON_FERAL_WOLF,   "Feral Wolf",    MTIER_WEAK,   AI_ROLE_CHARGER, REGION_GLOOMY_FOREST,    4,  85, 15,  5, 4.9f, 1.5f, 0.9f, 12.0f,
      DMG_PHYSICAL, STATUS_BLEED, 0.40f, {  0, -35, 10,   0,  0,  0 }, 'w', 1, ASHEN_RGB(165, 170, 180), 46, 16 },
    { MON_GLOOM_SPIDER, "Gloom Spider",  MTIER_MEDIUM, AI_ROLE_RANGED,  REGION_GLOOMY_FOREST,    6, 120, 18,  7, 4.1f, 7.5f, 1.5f, 12.0f,
      DMG_POISON,   STATUS_POISON,0.65f, {  0, -50, -20, 75, 25,  0 }, 'S', 1, ASHEN_RGB(130, 225, 110), 68, 24 },

    /* 4..7 Cursed Swamp */
    { MON_BLIGHT_TOAD,  "Blight Toad",   MTIER_WEAK,   AI_ROLE_RANGED,  REGION_CURSED_SWAMP,     7, 135, 20,  8, 3.0f, 6.5f, 1.6f, 11.0f,
      DMG_POISON,   STATUS_POISON,0.70f, {  0, -40, -15, 70, 10,  0 }, 'b', 1, ASHEN_RGB(115, 210, 95),  75, 25 },
    { MON_SWAMP_LEECH,  "Swamp Leech",   MTIER_WEAK,   AI_ROLE_MELEE,   REGION_CURSED_SWAMP,     8, 115, 22,  6, 4.3f, 1.5f, 1.0f, 11.0f,
      DMG_POISON,   STATUS_BLEED, 0.50f, { -20, -40, 0,  60, 15,  0 }, 'l', 1, ASHEN_RGB(170, 95, 125),  80, 28 },
    { MON_BOG_HAG,      "Bog Hag",       MTIER_MEDIUM, AI_ROLE_CASTER,  REGION_CURSED_SWAMP,    10, 185, 28, 10, 3.1f, 9.5f, 1.9f, 13.0f,
      DMG_SHADOW,   STATUS_CURSE, 0.75f, {  0, -35,  0,  65, 50, -40 }, 'H', 1, ASHEN_RGB(175, 130, 225), 115, 42 },
    { MON_PLAGUE_SLIME, "Plague Slime",  MTIER_MEDIUM, AI_ROLE_MELEE,   REGION_CURSED_SWAMP,    11, 220, 24, 14, 2.2f, 1.6f, 1.3f, 10.0f,
      DMG_POISON,   STATUS_POISON,0.80f, { 35, -60, -25, 85,  0, -20 }, 'o', 1, ASHEN_RGB(90, 235, 135),  125, 45 },

    /* 8..11 Abandoned Cemetery */
    { MON_GRAVE_SKELETON,"Grave Skeleton",MTIER_WEAK,  AI_ROLE_MELEE,   REGION_ABANDONED_CEMETERY,10,165, 26, 12, 3.4f, 1.6f, 1.1f, 12.0f,
      DMG_PHYSICAL, STATUS_NONE,  0.00f, { 25, -20, 20,  80, 45, -80 }, 's', 1, ASHEN_RGB(220, 220, 210), 110, 38 },
    { MON_WAILING_WRAITH,"Wailing Wraith",MTIER_MEDIUM, AI_ROLE_CASTER,  REGION_ABANDONED_CEMETERY,12,190, 32,  9, 4.2f, 9.0f, 1.7f, 14.0f,
      DMG_SHADOW,   STATUS_FREEZE,0.55f, { 40, -30, 60,  75, 65, -85 }, 'W', 1, ASHEN_RGB(130, 205, 255), 150, 52 },
    { MON_CRYPT_GHOUL,  "Crypt Ghoul",   MTIER_MEDIUM, AI_ROLE_CHARGER, REGION_ABANDONED_CEMETERY,13,235, 35, 13, 4.6f, 1.6f, 1.0f, 12.0f,
      DMG_POISON,   STATUS_BLEED, 0.60f, { 10, -40,  0,  70, 40, -70 }, 'g', 1, ASHEN_RGB(165, 195, 135), 165, 58 },
    { MON_TOMB_GARGOYLE,"Tomb Gargoyle", MTIER_STRONG, AI_ROLE_MELEE,   REGION_ABANDONED_CEMETERY,14,340, 42, 26, 2.9f, 1.8f, 1.4f, 11.0f,
      DMG_PHYSICAL, STATUS_STUN,  0.40f, { 50, 20,  20,  80, 20, -40 }, 'G', 1, ASHEN_RGB(155, 160, 175), 220, 80 },

    /* 12..14 Ancient Kingdom Ruins */
    { MON_RUIN_SENTINEL,"Ruin Sentinel", MTIER_MEDIUM, AI_ROLE_MELEE,   REGION_ANCIENT_RUINS,   14, 320, 40, 24, 3.0f, 1.9f, 1.3f, 12.0f,
      DMG_PHYSICAL, STATUS_STUN,  0.30f, { 45, 10,  10,  80,  0, -25 }, 'T', 1, ASHEN_RGB(205, 190, 145), 225, 85 },
    { MON_FALLEN_KNIGHT,"Fallen Knight", MTIER_STRONG, AI_ROLE_CHARGER, REGION_ANCIENT_RUINS,   16, 410, 48, 22, 4.4f, 1.8f, 1.1f, 13.0f,
      DMG_SHADOW,   STATUS_BLEED, 0.55f, { 25, 15,  15,  50, 45, -60 }, 'K', 1, ASHEN_RGB(190, 125, 155), 290, 110 },
    { MON_CURSED_AUTOMATON,"Cursed Automaton",MTIER_STRONG,AI_ROLE_RANGED,REGION_ANCIENT_RUINS,17, 450, 52, 28, 2.7f, 9.5f, 1.8f, 13.0f,
      DMG_FIRE,     STATUS_BURN,  0.50f, { 55, 35, -40,  85,  0,   0 }, 'A', 1, ASHEN_RGB(220, 165, 95),  320, 120 },

    /* 15..17 Underground Catacombs */
    { MON_CATACOMB_SHADE,"Catacomb Shade",MTIER_MEDIUM,AI_ROLE_CHARGER, REGION_CATACOMBS,       18, 360, 54, 15, 5.2f, 1.6f, 0.9f, 14.0f,
      DMG_SHADOW,   STATUS_CURSE, 0.60f, { 25, -20, 20,  60, 70, -85 }, 'h', 1, ASHEN_RGB(145, 110, 215), 310, 115 },
    { MON_BONE_ARCHER,  "Bone Archer",   MTIER_MEDIUM, AI_ROLE_RANGED,  REGION_CATACOMBS,       19, 310, 50, 14, 3.6f,11.0f, 1.4f, 14.0f,
      DMG_PHYSICAL, STATUS_BLEED, 0.45f, { 15, -20, 15,  75, 40, -75 }, 'a', 1, ASHEN_RGB(215, 205, 175), 300, 108 },
    { MON_CHARNEL_BRUTE,"Charnel Brute", MTIER_STRONG, AI_ROLE_MELEE,   REGION_CATACOMBS,       21, 580, 65, 25, 3.1f, 2.0f, 1.4f, 12.0f,
      DMG_PHYSICAL, STATUS_STUN,  0.55f, { 20, -35, 10,  50, 35, -65 }, 'B', 1, ASHEN_RGB(205, 110, 110), 420, 150 },

    /* 18..20 Demon Caves */
    { MON_IMP_PYROMANCER,"Imp Pyromancer",MTIER_MEDIUM,AI_ROLE_CASTER,  REGION_DEMON_CAVES,     22, 420, 64, 16, 3.8f, 9.5f, 1.5f, 14.0f,
      DMG_FIRE,     STATUS_BURN,  0.80f, {  0, 75, -75,  30, 30, -55 }, 'i', 1, ASHEN_RGB(255, 125, 65),  430, 155 },
    { MON_HELLHOUND,    "Hellhound",     MTIER_MEDIUM, AI_ROLE_CHARGER, REGION_DEMON_CAVES,     23, 470, 68, 18, 5.4f, 1.7f, 0.9f, 14.0f,
      DMG_FIRE,     STATUS_BURN,  0.65f, { 10, 70, -70,  25, 30, -50 }, 'd', 1, ASHEN_RGB(255, 95, 70),   460, 165 },
    { MON_DEMON_CULTIST,"Demon Cultist", MTIER_STRONG, AI_ROLE_SUMMONER,REGION_DEMON_CAVES,     25, 560, 72, 22, 3.3f,10.0f, 1.8f, 14.0f,
      DMG_SHADOW,   STATUS_CURSE, 0.70f, { 10, 45, -35,  30, 60, -70 }, 'C', 1, ASHEN_RGB(220, 75, 145),  540, 195 },

    /* 21..23 Frozen Wastes */
    { MON_FROST_SPRITE, "Frost Sprite",  MTIER_WEAK,   AI_ROLE_RANGED,  REGION_FROZEN_WASTES,   25, 440, 66, 15, 4.5f,10.0f, 1.4f, 14.0f,
      DMG_ICE,      STATUS_FREEZE,0.75f, { 10, -80, 80,  40, 10,   0 }, 'f', 1, ASHEN_RGB(140, 230, 255), 480, 175 },
    { MON_GLACIAL_YETI, "Glacial Yeti",  MTIER_STRONG, AI_ROLE_MELEE,   REGION_FROZEN_WASTES,   27, 780, 84, 30, 3.4f, 2.0f, 1.3f, 12.0f,
      DMG_ICE,      STATUS_STUN,  0.50f, { 25, -75, 80,  25,  0,   0 }, 'Y', 1, ASHEN_RGB(190, 235, 255), 620, 220 },
    { MON_ICE_REVENANT, "Ice Revenant",  MTIER_STRONG, AI_ROLE_CASTER,  REGION_FROZEN_WASTES,   29, 720, 88, 25, 3.9f,10.0f, 1.5f, 14.0f,
      DMG_ICE,      STATUS_FREEZE,0.85f, { 25, -70, 85,  60, 45, -70 }, 'R', 1, ASHEN_RGB(115, 200, 255), 680, 245 },

    /* 24..25 Fiery Lands */
    { MON_MAGMA_ELEMENTAL,"Magma Elemental",MTIER_STRONG,AI_ROLE_MELEE, REGION_FIERY_LANDS,     31, 920, 96, 34, 3.1f, 2.0f, 1.3f, 13.0f,
      DMG_FIRE,     STATUS_BURN,  0.85f, { 35, 85, -85,  50, 15, -30 }, 'M', 1, ASHEN_RGB(255, 135, 55),  780, 280 },
    { MON_EMBER_DRAKE,  "Ember Drake",   MTIER_STRONG, AI_ROLE_RANGED,  REGION_FIERY_LANDS,     33, 980,104, 32, 4.3f,10.5f, 1.4f, 15.0f,
      DMG_FIRE,     STATUS_BURN,  0.85f, { 25, 80, -80,  35, 25, -35 }, 'D', 1, ASHEN_RGB(255, 95, 45),   860, 310 },

    /* 26..27 Citadel of Darkness */
    { MON_CITADEL_WARLOCK,"Citadel Warlock",MTIER_STRONG,AI_ROLE_CASTER,REGION_CITADEL,         36,1050,112, 28, 3.6f,11.0f, 1.5f, 15.0f,
      DMG_SHADOW,   STATUS_CURSE, 0.85f, { 15, 30,  30,  50, 75, -75 }, 'V', 1, ASHEN_RGB(185, 95, 255),  980, 350 },
    { MON_OBSIDIAN_GUARD,"Obsidian Guard",MTIER_STRONG,AI_ROLE_MELEE,   REGION_CITADEL,         38,1320,122, 45, 3.5f, 2.1f, 1.2f, 14.0f,
      DMG_PHYSICAL, STATUS_STUN,  0.55f, { 45, 35,  35,  60, 50, -50 }, 'O', 1, ASHEN_RGB(145, 135, 175),1120, 400 },

    /* 28 Necromancer Ally Summon */
    { MON_PLAYER_MINION,"Risen Bone Guard",MTIER_SUMMON_ALLY,AI_ROLE_MELEE,REGION_FORGOTTEN_LANDS, 1,180, 22, 12, 4.6f, 1.7f, 0.9f, 14.0f,
      DMG_SHADOW,   STATUS_NONE,  0.00f, { 20,  0,  20,  70, 50, -30 }, 's', 1, ASHEN_RGB(175, 235, 210),   0,   0 },

    /* 29..37 Region Mini-Bosses (3x3 ASCII Bosses!) */
    { MON_BOSS_TREANT,      "Elder Corrupted Treant", MTIER_MINIBOSS, AI_ROLE_SUMMONER, REGION_GLOOMY_FOREST,     8,  720,  32, 16, 2.4f, 2.8f, 1.5f, 16.0f,
      DMG_POISON,   STATUS_POISON,0.75f, { 30, -80, 15, 70, 20,   0 }, 'T', 3, ASHEN_RGB(95, 195, 85),  380, 160 },
    { MON_BOSS_HYDRA,       "Mire Plague Hydra",      MTIER_MINIBOSS, AI_ROLE_CASTER,   REGION_CURSED_SWAMP,     12, 1080,  42, 18, 2.9f, 9.5f, 1.5f, 16.0f,
      DMG_POISON,   STATUS_POISON,0.85f, { 20, -60, -10, 85, 20, -30 }, 'Y', 3, ASHEN_RGB(110, 245, 115), 540, 240 },
    { MON_BOSS_CRYPT_LORD,  "Crypt Lord Vorn",        MTIER_MINIBOSS, AI_ROLE_SUMMONER, REGION_ABANDONED_CEMETERY,15, 1450,  54, 24, 3.2f, 9.0f, 1.5f, 16.0f,
      DMG_SHADOW,   STATUS_CURSE, 0.80f, { 30, -30, 30, 80, 70, -85 }, 'L', 3, ASHEN_RGB(185, 130, 255), 720, 320 },
    { MON_BOSS_COLOSSUS,    "Gilded Vault Colossus",  MTIER_MINIBOSS, AI_ROLE_CHARGER,  REGION_ANCIENT_RUINS,    19, 1950,  66, 36, 2.8f, 2.6f, 1.4f, 16.0f,
      DMG_PHYSICAL, STATUS_STUN,  0.65f, { 55, 15,  15, 85, 15, -35 }, 'C', 3, ASHEN_RGB(245, 205, 95),  960, 420 },
    { MON_BOSS_BONE_ARCHON, "Ossuary Bone Archon",    MTIER_MINIBOSS, AI_ROLE_CASTER,   REGION_CATACOMBS,        23, 2450,  78, 30, 3.3f,10.5f, 1.4f, 17.0f,
      DMG_SHADOW,   STATUS_BLEED, 0.75f, { 30, -35, 35, 80, 70, -80 }, 'X', 3, ASHEN_RGB(235, 220, 195),1200, 520 },
    { MON_BOSS_PITLORD,     "Abyssal Pitlord",        MTIER_MINIBOSS, AI_ROLE_CHARGER,  REGION_DEMON_CAVES,      27, 3200,  94, 36, 3.5f, 2.8f, 1.3f, 17.0f,
      DMG_FIRE,     STATUS_BURN,  0.85f, { 25, 75, -75, 45, 50, -65 }, 'P', 3, ASHEN_RGB(255, 85, 75),  1550, 680 },
    { MON_BOSS_GLACIAL_LICH,"Arch-Lich Kaelis",       MTIER_MINIBOSS, AI_ROLE_CASTER,   REGION_FROZEN_WASTES,    31, 3800, 106, 34, 3.6f,11.5f, 1.4f, 18.0f,
      DMG_ICE,      STATUS_FREEZE,0.90f, { 25, -75, 85, 70, 55, -75 }, 'K', 3, ASHEN_RGB(125, 225, 255),1850, 820 },
    { MON_BOSS_PYRO_TITAN,  "Ignis Forge Titan",      MTIER_MINIBOSS, AI_ROLE_SUMMONER, REGION_FIERY_LANDS,      35, 4700, 122, 42, 3.1f, 9.5f, 1.4f, 18.0f,
      DMG_FIRE,     STATUS_BURN,  0.90f, { 35, 85, -80, 50, 25, -45 }, 'F', 3, ASHEN_RGB(255, 130, 55), 2250, 980 },
    { MON_BOSS_DREADKNIGHT, "Citadel Dreadknight",    MTIER_MINIBOSS, AI_ROLE_CHARGER,  REGION_CITADEL,          40, 5800, 138, 48, 3.9f, 2.8f, 1.1f, 18.0f,
      DMG_SHADOW,   STATUS_CURSE, 0.80f, { 40, 35,  35, 65, 65, -65 }, 'N', 3, ASHEN_RGB(210, 95, 245), 2800,1250 },

    /* 38 FINAL BOSS: THE ASHEN KING (5x5 3-Phase Boss!) */
    { MON_ASHEN_KING, "THE ASHEN KING", MTIER_FINAL_BOSS, AI_ROLE_ASHEN_KING, REGION_ASHEN_THRONE, 45, 14500, 155, 45, 3.8f, 3.2f, 1.15f, 36.0f,
      DMG_FIRE, STATUS_BURN, 0.90f, { 25, 45, -25, 60, 55, -40 }, 'K', 5, ASHEN_RGB(255, 80, 55), 8500, 5000 }
};

const monster_def_t *monsters_get_def(monster_archetype_t id) {
    if ((int)id < 0 || id >= MON_ARCHETYPE_COUNT) return &s_monsters[0];
    return &s_monsters[id];
}

monster_archetype_t monsters_pick_for_region(region_id_t r, ashen_rng_t *rng, bool include_strong) {
    ashen_rng_t local;
    if (!rng) { ashen_rng_seed(&local, (uint64_t)r + 77u); rng = &local; }
    monster_archetype_t pool[8];
    int n = 0;
    for (int i = 0; i < MON_PLAYER_MINION; i++) {
        if (s_monsters[i].home_region == r) {
            if (!include_strong && s_monsters[i].tier == MTIER_STRONG && n > 0) continue;
            pool[n++] = (monster_archetype_t)i;
        }
    }
    if (n == 0) {
        if (r == REGION_ASHEN_THRONE) return MON_OBSIDIAN_GUARD;
        return MON_ASH_RAT;
    }
    return pool[ashen_rng_range_i32(rng, 0, n - 1)];
}

monster_archetype_t monsters_get_region_miniboss(region_id_t r) {
    switch (r) {
        case REGION_GLOOMY_FOREST:      return MON_BOSS_TREANT;
        case REGION_CURSED_SWAMP:       return MON_BOSS_HYDRA;
        case REGION_ABANDONED_CEMETERY: return MON_BOSS_CRYPT_LORD;
        case REGION_ANCIENT_RUINS:      return MON_BOSS_COLOSSUS;
        case REGION_CATACOMBS:          return MON_BOSS_BONE_ARCHON;
        case REGION_DEMON_CAVES:        return MON_BOSS_PITLORD;
        case REGION_FROZEN_WASTES:      return MON_BOSS_GLACIAL_LICH;
        case REGION_FIERY_LANDS:        return MON_BOSS_PYRO_TITAN;
        case REGION_CITADEL:            return MON_BOSS_DREADKNIGHT;
        case REGION_ASHEN_THRONE:       return MON_ASHEN_KING;
        default:                        return MON_BOSS_TREANT;
    }
}

void monster_spawn(monster_inst_t *m, uint32_t id, monster_archetype_t arch,
                   region_id_t reg, float x, float y, uint8_t level_scale) {
    if (!m) return;
    memset(m, 0, sizeof(*m));
    const monster_def_t *def = monsters_get_def(arch);
    m->alive = true;
    m->id = id;
    m->archetype = arch;
    m->region_id = (uint8_t)reg;
    m->level = level_scale ? level_scale : def->base_level;
    m->boss_phase = 1u;
    m->x = x;
    m->y = y;
    m->home_x = x;
    m->home_y = y;

    float mul = 1.0f + (float)(ASHEN_MAX(0, (int)m->level - (int)def->base_level)) * 0.14f;
    m->max_hp = (int32_t)((float)def->base_hp * mul);
    if (m->max_hp < 20) m->max_hp = 20;
    m->hp = m->max_hp;
}

void monsters_get_multicell_sprite(monster_archetype_t arch, uint8_t phase, char out_grid[5][6]) {
    if (arch == MON_ASHEN_KING) {
        if (phase <= 1u) {
            memcpy(out_grid[0], " /M\\ ", 6);
            memcpy(out_grid[1], "/[K]\\", 6);
            memcpy(out_grid[2], "|=#=|", 6);
            memcpy(out_grid[3], " |#| ", 6);
            memcpy(out_grid[4], "/   \\", 6);
        } else if (phase == 2u) {
            memcpy(out_grid[0], "*\\W/*", 6);
            memcpy(out_grid[1], "\\{K}/", 6);
            memcpy(out_grid[2], "~=*~=", 6);
            memcpy(out_grid[3], " /#\\ ", 6);
            memcpy(out_grid[4], "*   *", 6);
        } else {
            memcpy(out_grid[0], "#^W^#", 6);
            memcpy(out_grid[1], "<{K}>", 6);
            memcpy(out_grid[2], "=*X*=", 6);
            memcpy(out_grid[3], "/###\\", 6);
            memcpy(out_grid[4], "~* *~", 6);
        }
        return;
    }
    const monster_def_t *d = monsters_get_def(arch);
    char ch = d->glyph;
    memset(out_grid, ' ', 30u);
    for (int r = 0; r < 5; r++) out_grid[r][5] = '\0';
    memcpy(out_grid[1] + 1, "/^\\", 3);
    out_grid[2][1] = '<'; out_grid[2][2] = ch; out_grid[2][3] = '>';
    memcpy(out_grid[3] + 1, "/_\\", 3);
}
