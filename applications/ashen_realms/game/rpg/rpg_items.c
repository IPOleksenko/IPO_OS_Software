#include "rpg.h"
#include <stdio.h>
#include <string.h>

static uint64_t g_item_uid_seq = 1ULL;

static uint64_t next_item_uid(ashen_rng_t *rng) {
    uint64_t seq = __atomic_add_fetch(&g_item_uid_seq, 1ULL, __ATOMIC_RELAXED);
    return rng ? (ashen_rng_next_u64(rng) ^ (seq << 16) ^ seq) : ashen_hash_u64(seq * 0x9E3779B9ULL);
}

static const char *s_prefixes[7] = {
    "Worn", "Iron", "Tempered", "Dread", "Ashen", "Sunforged", "Eternal"
};
static const char *s_weapon_nouns[24] = {
    "Claymore", "Halberd", "Battleaxe", "Morningstar",
    "Arcane Staff", "Spellblade", "Grimoire", "Crystal Wand",
    "Yew Longbow", "Crossbow", "Shadow Kris", "Twin Fangs",
    "Bone Scythe", "Soul Lantern", "Sunlit Mace", "Greatsword",
    "Runeblade", "Warhammer", "Obsidian Glaive", "Archmage Tome",
    "Repeater Arbalest", "Assassin Dirk", "Relic Censer", "Dawnbreaker"
};
static const char *s_armor_slot_nouns[5][10] = {
    { "Plate Mail", "Runic Coat", "Shadow Garb", "Crypt Shroud", "Scale Vest", "Sunplate", "Bloodforged Plate", "Astral Vestments", "Viper Leathers", "Dragonscale Vest" },
    { "Iron Barbute", "Wizard Hat", "Ranger Hood", "Skull Crown", "Frost Circlet", "Suncrest Helm", "Ashen Crown", "Cowl of Echoes", "Gilded Greathelm", "Phantom Hood" },
    { "Iron Greaves", "Blink Treads", "Strider Boots", "Crypt Boots", "Frost Greaves", "Dawn Sabatons", "Demonhide Boots", "Wraithsteps", "Obsidian Sabatons", "Titans Treads" },
    { "Iron Ring", "Ember Band", "Frost Signet", "Venom Loop", "Shadow Coil", "Sunfire Ring", "Bloodstone Band", "Archmage Signet", "Vampiric Loop", "Void Core Ring" },
    { "Bone Charm", "Runic Locket", "Cinder Medallion", "Rime Pendant", "Hex Idol", "Dawn Talisman", "Lich Phylactery", "Ashen Heart", "Seraph Crest", "Chrono Medallion" }
};
static const char *s_suffixes[18] = {
    "of Might", "of Cinders", "of Glaciers", "of Venom",
    "of Shadows", "of Dawn", "of Fury", "of Alacrity",
    "of Ward", "of Precision", "of Titans", "of Flow",
    "of Vampirism", "of Slaughter", "of Eternity", "of Swiftness",
    "of Arcane", "of Fortitude"
};

const char *rpg_pet_name(pet_id_t pid) {
    static const char *names[PET_COUNT] = {
        "None", "Ember Imp", "Frost Wisp", "Shadow Crow", "Bone Hound", "Sanctum Owl", "Ashen Hatchling",
        "Phoenix Hatchling", "Void Seraph"
    };
    return ((int)pid > 0 && pid < PET_COUNT) ? names[pid] : "Companion";
}

uint32_t rpg_pet_color(pet_id_t pid) {
    static const uint32_t cols[PET_COUNT] = {
        0x888888u, 0xFF7733u, 0x77EEFFu, 0xC888FFu, 0xE2DFCCu, 0xFFE678u, 0xFF3355u,
        0xFFAA33u, 0xAA66FFu
    };
    return ((int)pid > 0 && pid < PET_COUNT) ? cols[pid] : 0xFFFFFFu;
}

char rpg_pet_glyph(pet_id_t pid, uint32_t anim_frame) {
    uint32_t f = anim_frame & 1u;
    switch (pid) {
        case PET_EMBER_IMP:       return f ? 'p' : 'P';
        case PET_FROST_WISP:      return f ? '*' : '+';
        case PET_SHADOW_CROW:     return f ? 'v' : '^';
        case PET_BONE_HOUND:      return f ? 'd' : 'b';
        case PET_SANCTUM_OWL:     return f ? 'O' : '0';
        case PET_ASHEN_HATCHLING: return f ? 'w' : 'M';
        case PET_PHOENIX_CHICK:   return f ? 'f' : 'F';
        case PET_VOID_SERAPH:     return f ? 'v' : 'V';
        default:                  return '*';
    }
}

rpg_item_t rpg_make_pet(pet_id_t pid, item_rarity_t rarity, ashen_rng_t *rng) {
    if ((int)pid <= 0 || pid >= PET_COUNT) pid = PET_EMBER_IMP;
    if ((int)rarity < RARITY_RARE) rarity = RARITY_RARE;
    rpg_item_t it;
    memset(&it, 0, sizeof(it));
    it.uid = next_item_uid(rng);
    it.kind = IKIND_PET;
    it.rarity = (uint8_t)rarity;
    it.sub_id = (uint8_t)pid;
    it.req_class = 0xFFu;
    it.stack_count = 1u;
    it.level_req = 1u;
    int bonus = (rarity >= RARITY_MYTHIC) ? 8 : (rarity >= RARITY_LEGENDARY ? 5 : (rarity >= RARITY_EPIC ? 4 : 3));
    switch (pid) {
        case PET_EMBER_IMP:
            it.dmg_type = DMG_FIRE; it.power = 12 + bonus * 2;
            it.attr_bonus[ATTR_INT] = bonus; it.attr_bonus[ATTR_CRIT] = bonus;
            it.res_bonus[DMG_FIRE] = 20;
            break;
        case PET_FROST_WISP:
            it.dmg_type = DMG_ICE; it.power = 10 + bonus * 2;
            it.attr_bonus[ATTR_INT] = bonus + 2; it.attr_bonus[ATTR_SPD] = bonus;
            it.res_bonus[DMG_ICE] = 22;
            break;
        case PET_SHADOW_CROW:
            it.dmg_type = DMG_SHADOW; it.power = 11 + bonus * 2;
            it.attr_bonus[ATTR_AGI] = bonus; it.attr_bonus[ATTR_CRIT] = bonus + 3; it.attr_bonus[ATTR_LUCK] = bonus + 2;
            it.res_bonus[DMG_SHADOW] = 18;
            break;
        case PET_BONE_HOUND:
            it.dmg_type = DMG_PHYSICAL; it.power = 14 + bonus * 2;
            it.attr_bonus[ATTR_STR] = bonus; it.attr_bonus[ATTR_VIT] = bonus + 2; it.attr_bonus[ATTR_DEF] = bonus + 3;
            it.res_bonus[DMG_POISON] = 18;
            break;
        case PET_SANCTUM_OWL:
            it.dmg_type = DMG_HOLY; it.power = 12 + bonus * 2;
            it.attr_bonus[ATTR_INT] = bonus + 1; it.attr_bonus[ATTR_VIT] = bonus + 1;
            it.res_bonus[DMG_HOLY] = 25; it.res_bonus[DMG_SHADOW] = 15;
            break;
        case PET_ASHEN_HATCHLING:
            it.dmg_type = DMG_FIRE; it.power = 22 + bonus * 3;
            for (int a = 0; a < ATTR_COUNT; a++) it.attr_bonus[a] = bonus;
            it.res_bonus[DMG_FIRE] = 28; it.res_bonus[DMG_SHADOW] = 20;
            break;
        case PET_PHOENIX_CHICK:
            it.dmg_type = DMG_FIRE; it.power = 20 + bonus * 3;
            it.attr_bonus[ATTR_INT] = bonus + 3; it.attr_bonus[ATTR_VIT] = bonus + 2; it.attr_bonus[ATTR_LUCK] = bonus + 3;
            it.res_bonus[DMG_FIRE] = 35; it.res_bonus[DMG_HOLY] = 15;
            break;
        case PET_VOID_SERAPH:
            it.dmg_type = DMG_SHADOW; it.power = 24 + bonus * 3;
            it.attr_bonus[ATTR_STR] = bonus + 2; it.attr_bonus[ATTR_INT] = bonus + 2; it.attr_bonus[ATTR_CRIT] = bonus + 3;
            it.res_bonus[DMG_SHADOW] = 32; it.res_bonus[DMG_HOLY] = 22;
            break;
        default: break;
    }
    char full[80];
    snprintf(full, sizeof(full), "%s", rpg_pet_name(pid));
    ashen_strlcpy(it.name, full, sizeof(it.name));
    it.gold_value = 350u + (uint32_t)rarity * 250u;
    return it;
}

const char *rpg_mount_name(mount_id_t mid) {
    static const char *names[MOUNT_COUNT] = {
        "None", "Dusk Warhorse", "Armored Dire Boar",
        "Skeletal Nightmare", "Glacial Direwolf", "Ashen Hellsteed",
        "Shadowmoon Griffin", "Solaris Charger"
    };
    return ((int)mid > 0 && mid < MOUNT_COUNT) ? names[mid] : "Mount";
}

uint32_t rpg_mount_color(mount_id_t mid) {
    static const uint32_t cols[MOUNT_COUNT] = {
        0x888888u, 0xC89564u, 0xA89585u, 0xC075FFu, 0x85E8FFu, 0xFF5533u,
        0x9966FFu, 0xFFE655u
    };
    return ((int)mid > 0 && mid < MOUNT_COUNT) ? cols[mid] : 0xFFFFFFu;
}

float rpg_mount_speed_mul(mount_id_t mid) {
    switch (mid) {
        case MOUNT_DUSK_STEED:     return 1.40f;
        case MOUNT_IRON_BOAR:      return 1.35f;
        case MOUNT_BONE_STALLION:  return 1.48f;
        case MOUNT_FROST_SABER:    return 1.54f;
        case MOUNT_ASHEN_DRAKE:    return 1.66f;
        case MOUNT_SHADOW_GRIFFIN: return 1.72f;
        case MOUNT_SOLAR_PEGASUS:  return 1.78f;
        default:                   return 1.0f;
    }
}

rpg_item_t rpg_make_mount(mount_id_t mid, item_rarity_t rarity, ashen_rng_t *rng) {
    if ((int)mid <= 0 || mid >= MOUNT_COUNT) mid = MOUNT_DUSK_STEED;
    if ((int)rarity < RARITY_EPIC) rarity = RARITY_EPIC;
    rpg_item_t it;
    memset(&it, 0, sizeof(it));
    it.uid = next_item_uid(rng);
    it.kind = IKIND_MOUNT;
    it.rarity = (uint8_t)rarity;
    it.sub_id = (uint8_t)mid;
    it.req_class = 0xFFu;
    it.stack_count = 1u;
    it.level_req = 10u;
    int tier = (rarity >= RARITY_ARTIFACT) ? 14 : (rarity >= RARITY_MYTHIC ? 10 : 7);
    switch (mid) {
        case MOUNT_DUSK_STEED:
            it.dmg_type = DMG_PHYSICAL; it.power = 18 + tier;
            it.attr_bonus[ATTR_SPD] = 18 + tier / 2; it.attr_bonus[ATTR_VIT] = 8;
            break;
        case MOUNT_IRON_BOAR:
            it.dmg_type = DMG_PHYSICAL; it.power = 24 + tier;
            it.attr_bonus[ATTR_SPD] = 14 + tier / 2; it.attr_bonus[ATTR_DEF] = 14 + tier; it.attr_bonus[ATTR_STR] = 10;
            it.res_bonus[DMG_PHYSICAL] = 12;
            break;
        case MOUNT_BONE_STALLION:
            it.dmg_type = DMG_SHADOW; it.power = 22 + tier;
            it.attr_bonus[ATTR_SPD] = 22 + tier / 2; it.attr_bonus[ATTR_INT] = 12; it.attr_bonus[ATTR_CRIT] = 8;
            it.res_bonus[DMG_SHADOW] = 25;
            break;
        case MOUNT_FROST_SABER:
            it.dmg_type = DMG_ICE; it.power = 25 + tier;
            it.attr_bonus[ATTR_SPD] = 25 + tier / 2; it.attr_bonus[ATTR_AGI] = 14; it.attr_bonus[ATTR_CRIT] = 10;
            it.res_bonus[DMG_ICE] = 28;
            break;
        case MOUNT_ASHEN_DRAKE:
            it.dmg_type = DMG_FIRE; it.power = 34 + tier * 2;
            it.attr_bonus[ATTR_SPD] = 30 + tier / 2;
            it.attr_bonus[ATTR_STR] = 14; it.attr_bonus[ATTR_INT] = 14; it.attr_bonus[ATTR_VIT] = 16;
            it.res_bonus[DMG_FIRE] = 32; it.res_bonus[DMG_SHADOW] = 20;
            break;
        case MOUNT_SHADOW_GRIFFIN:
            it.dmg_type = DMG_SHADOW; it.power = 38 + tier * 2;
            it.attr_bonus[ATTR_SPD] = 34 + tier / 2;
            it.attr_bonus[ATTR_AGI] = 18; it.attr_bonus[ATTR_CRIT] = 14; it.attr_bonus[ATTR_LUCK] = 16;
            it.res_bonus[DMG_SHADOW] = 35; it.res_bonus[DMG_POISON] = 20;
            break;
        case MOUNT_SOLAR_PEGASUS:
            it.dmg_type = DMG_HOLY; it.power = 42 + tier * 2;
            it.attr_bonus[ATTR_SPD] = 36 + tier / 2;
            for (int a = 0; a < ATTR_COUNT; a++) it.attr_bonus[a] = (int16_t)ASHEN_MAX(it.attr_bonus[a], 12);
            it.res_bonus[DMG_HOLY] = 38; it.res_bonus[DMG_FIRE] = 25;
            break;
        default: break;
    }
    ashen_strlcpy(it.name, rpg_mount_name(mid), sizeof(it.name));
    it.gold_value = 950u + (uint32_t)rarity * 650u;
    return it;
}

rpg_item_t rpg_make_starter_weapon(rpg_class_t cls, ashen_rng_t *rng) {
    rpg_item_t it;
    memset(&it, 0, sizeof(it));
    it.uid = next_item_uid(rng);
    it.kind = IKIND_WEAPON;
    it.rarity = RARITY_COMMON;
    it.req_class = (uint8_t)cls;
    it.stack_count = 1u;
    it.level_req = 1u;
    it.power = 12;
    it.gold_value = 35u;
    switch (cls) {
        case CLASS_WARRIOR:     it.dmg_type = DMG_PHYSICAL; it.attr_bonus[ATTR_STR] = 2; snprintf(it.name, sizeof(it.name), "Recruit Claymore"); break;
        case CLASS_MAGE:        it.dmg_type = DMG_FIRE;     it.attr_bonus[ATTR_INT] = 3; snprintf(it.name, sizeof(it.name), "Apprentice Staff"); break;
        case CLASS_ARCHER:      it.dmg_type = DMG_PHYSICAL; it.attr_bonus[ATTR_AGI] = 3; snprintf(it.name, sizeof(it.name), "Ashwood Shortbow"); break;
        case CLASS_ROGUE:       it.dmg_type = DMG_SHADOW;   it.attr_bonus[ATTR_CRIT]= 3; snprintf(it.name, sizeof(it.name), "Gutter Daggers"); break;
        case CLASS_NECROMANCER: it.dmg_type = DMG_SHADOW;   it.attr_bonus[ATTR_INT] = 2; snprintf(it.name, sizeof(it.name), "Bone Wand"); break;
        case CLASS_PALADIN:     it.dmg_type = DMG_HOLY;     it.attr_bonus[ATTR_STR] = 2; snprintf(it.name, sizeof(it.name), "Acolyte Mace"); break;
        default:                snprintf(it.name, sizeof(it.name), "Rusty Blade"); break;
    }
    return it;
}

rpg_item_t rpg_make_consumable(consumable_id_t cid, uint8_t count) {
    rpg_item_t it;
    memset(&it, 0, sizeof(it));
    it.uid = next_item_uid(NULL);
    it.kind = IKIND_CONSUMABLE;
    it.sub_id = (uint8_t)cid;
    it.stack_count = count ? count : 1u;
    it.req_class = 0xFFu;
    switch (cid) {
        case CONS_HP_POTION:        it.rarity = RARITY_COMMON;   it.power = 75;  it.gold_value = 25u;  snprintf(it.name, sizeof(it.name), "Crimson Potion"); break;
        case CONS_GREATER_HP_POTION:it.rarity = RARITY_UNCOMMON; it.power = 180; it.gold_value = 65u;  snprintf(it.name, sizeof(it.name), "Greater Crimson"); break;
        case CONS_MANA_ELIXIR:      it.rarity = RARITY_COMMON;   it.power = 70;  it.gold_value = 25u;  snprintf(it.name, sizeof(it.name), "Mana Elixir"); break;
        case CONS_ANTIDOTE:         it.rarity = RARITY_UNCOMMON; it.power = 40;  it.gold_value = 30u;  snprintf(it.name, sizeof(it.name), "Purifying Draught"); break;
        case CONS_SCROLL_EMBER:     it.rarity = RARITY_RARE;     it.power = 120; it.gold_value = 95u;  snprintf(it.name, sizeof(it.name), "Ember Scroll"); break;
        case CONS_SCROLL_SANCTUARY: it.rarity = RARITY_RARE;     it.power = 100; it.gold_value = 110u; snprintf(it.name, sizeof(it.name), "Sanctuary Scroll"); break;
        case CONS_WAR_TONIC:        it.rarity = RARITY_RARE;      it.power = 60;  it.gold_value = 85u;  snprintf(it.name, sizeof(it.name), "Berserk Tonic"); break;
        case CONS_OMEGA_ELIXIR:     it.rarity = RARITY_MYTHIC;    it.power = 999; it.gold_value = 260u; snprintf(it.name, sizeof(it.name), "Phoenix Elixir"); break;
        case CONS_FROST_SCROLL:     it.rarity = RARITY_EPIC;      it.power = 160; it.gold_value = 140u; snprintf(it.name, sizeof(it.name), "Blizzard Scroll"); break;
        case CONS_VORTEX_SCROLL:    it.rarity = RARITY_LEGENDARY; it.power = 210; it.gold_value = 190u; snprintf(it.name, sizeof(it.name), "Rift Scroll"); break;
        case CONS_FORTITUDE_BREW:   it.rarity = RARITY_RARE;      it.power = 120; it.gold_value = 90u;  snprintf(it.name, sizeof(it.name), "Ironbark Flask"); break;
        case CONS_XP_TOME:          it.rarity = RARITY_LEGENDARY; it.power = 450; it.gold_value = 320u; snprintf(it.name, sizeof(it.name), "Tome of Wisdom"); break;
        default:                    snprintf(it.name, sizeof(it.name), "Elixir"); break;
    }
    return it;
}

rpg_item_t rpg_make_material(material_id_t mid, uint8_t count) {
    rpg_item_t it;
    memset(&it, 0, sizeof(it));
    it.uid = next_item_uid(NULL);
    it.kind = IKIND_MATERIAL;
    it.sub_id = (uint8_t)mid;
    it.stack_count = count ? count : 1u;
    it.rarity = (mid >= MAT_SUNLIT_DUST) ? RARITY_RARE : RARITY_UNCOMMON;
    it.req_class = 0xFFu;
    it.gold_value = 20u + (uint32_t)mid * 15u;
    ashen_strlcpy(it.name, rpg_material_name(mid), sizeof(it.name));
    return it;
}

rpg_item_t rpg_generate_loot(ashen_rng_t *rng, int area_level, float luck_bonus, bool guarantee_rare, bool force_artifact) {
    ashen_rng_t local_rng;
    if (!rng) {
        ashen_rng_seed(&local_rng, next_item_uid(NULL));
        rng = &local_rng;
    }

    int lv = ASHEN_CLAMP(area_level, 1, 60);
    item_rarity_t rarity = RARITY_COMMON;
    if (force_artifact) {
        rarity = (ashen_rng_float01(rng) < 0.45f) ? RARITY_ARTIFACT : RARITY_MYTHIC;
    } else {
        float roll = ashen_rng_float01(rng) - luck_bonus * 0.004f;
        if (roll < 0.01f)      rarity = RARITY_ARTIFACT;
        else if (roll < 0.03f) rarity = RARITY_MYTHIC;
        else if (roll < 0.08f) rarity = RARITY_LEGENDARY;
        else if (roll < 0.18f) rarity = RARITY_EPIC;
        else if (roll < 0.36f) rarity = RARITY_RARE;
        else if (roll < 0.65f) rarity = RARITY_UNCOMMON;
        if (guarantee_rare && rarity < RARITY_RARE) rarity = RARITY_RARE;
    }

    rpg_item_t it;
    memset(&it, 0, sizeof(it));
    it.uid = next_item_uid(rng);
    it.rarity = (uint8_t)rarity;
    it.kind = (uint8_t)ashen_rng_range_i32(rng, IKIND_WEAPON, IKIND_AMULET);
    it.req_class = 0xFFu;
    it.stack_count = 1u;
    it.level_req = (uint16_t)lv;

    float rar_mul = 1.0f + (float)rarity * 0.42f;
    it.power = (int16_t)(((it.kind == IKIND_WEAPON) ? 10.0f : 5.0f) + (float)lv * 2.1f * rar_mul);
    int suf_idx = ashen_rng_range_i32(rng, 0, 17);
    int dt = suf_idx % DMG_TYPE_COUNT;
    it.dmg_type = (uint8_t)dt;
    it.sub_id = (uint8_t)((it.kind == IKIND_WEAPON) ? ashen_rng_range_i32(rng, 0, 23) : ashen_rng_range_i32(rng, 0, 9));

    /* Number of affixes scales cleanly with rarity */
    int affixes = 1 + (int)rarity;
    for (int i = 0; i < affixes; i++) {
        int a = (suf_idx >= 6 && i == 0) ? ((suf_idx % 6 == 0) ? ATTR_STR : (suf_idx % 6 == 1 ? ATTR_SPD :
                 (suf_idx % 6 == 2 ? ATTR_DEF : (suf_idx % 6 == 3 ? ATTR_CRIT : (suf_idx % 6 == 4 ? ATTR_VIT : ATTR_INT)))))
                : ashen_rng_range_i32(rng, 0, ATTR_COUNT - 1);
        int val = ashen_rng_range_i32(rng, 1 + lv / 6, 3 + lv / 3 + (int)rarity * 2);
        it.attr_bonus[a] = (int16_t)(it.attr_bonus[a] + val);
    }
    if (rarity >= RARITY_UNCOMMON) {
        it.res_bonus[dt] = (int8_t)ASHEN_MIN(35, 5 + (int)rarity * 4);
    }

    const char *noun = (it.kind == IKIND_WEAPON)
                     ? s_weapon_nouns[it.sub_id % 24u]
                     : s_armor_slot_nouns[it.kind - IKIND_ARMOR][it.sub_id % 10u];
    char nbuf[96];
    if (rarity >= RARITY_RARE && !strstr(noun, " of ")) {
        snprintf(nbuf, sizeof(nbuf), "%s %s %s", s_prefixes[rarity], noun, s_suffixes[suf_idx]);
    } else {
        snprintf(nbuf, sizeof(nbuf), "%s %s", s_prefixes[rarity], noun);
    }
    ashen_strlcpy(it.name, nbuf, sizeof(it.name));
    it.gold_value = (uint32_t)(25 + lv * 12) * (uint32_t)(1 + (int)rarity * 2);
    return it;
}

rpg_item_t rpg_make_unique_relic(int tier, ashen_rng_t *rng) {
    ashen_rng_t local_rng;
    if (!rng) { ashen_rng_seed(&local_rng, next_item_uid(NULL)); rng = &local_rng; }
    static const struct {
        const char *name; uint8_t kind; uint8_t dmg; int16_t pwr;
        int16_t a0; int16_t v0; int16_t a1; int16_t v1;
    } uq[8] = {
        { "Ashbringer Greatsword", IKIND_WEAPON, DMG_FIRE,     95,  ATTR_STR, 18, ATTR_CRIT, 14 },
        { "Sovereign Doomblade",   IKIND_WEAPON, DMG_SHADOW,   112, ATTR_STR, 22, ATTR_INT,  22 },
        { "Solaris Archstaff",     IKIND_WEAPON, DMG_HOLY,     105, ATTR_INT, 24, ATTR_SPD,  12 },
        { "Ashen Sovereign Crown", IKIND_HELM,   DMG_FIRE,     48,  ATTR_VIT, 20, ATTR_INT,  16 },
        { "Soulforge Plate",       IKIND_ARMOR,  DMG_HOLY,     64,  ATTR_DEF, 26, ATTR_STR,  16 },
        { "Phantom Wraithsteps",   IKIND_BOOTS,  DMG_SHADOW,   36,  ATTR_SPD, 24, ATTR_AGI,  18 },
        { "Ring of the Void",      IKIND_RING,   DMG_SHADOW,   44,  ATTR_CRIT,18, ATTR_LUCK, 18 },
        { "Ashen Sovereign Heart", IKIND_AMULET, DMG_FIRE,     52,  ATTR_VIT, 22, ATTR_INT,  20 }
    };
    int pick = ashen_rng_range_i32(rng, 0, 7);
    int sc = ASHEN_CLAMP(tier, 1, 10);
    rpg_item_t it;
    memset(&it, 0, sizeof(it));
    it.uid = next_item_uid(rng);
    it.kind = uq[pick].kind;
    it.rarity = (sc >= 5) ? RARITY_ARTIFACT : RARITY_MYTHIC;
    it.dmg_type = uq[pick].dmg;
    it.req_class = 0xFFu;
    it.stack_count = 1u;
    it.level_req = (uint16_t)(sc * 4);
    it.power = (int16_t)(uq[pick].pwr + sc * 8);
    it.attr_bonus[uq[pick].a0] = (int16_t)(uq[pick].v0 + sc * 2);
    it.attr_bonus[uq[pick].a1] = (int16_t)(uq[pick].v1 + sc * 2);
    it.attr_bonus[ATTR_LUCK] += 6;
    it.res_bonus[it.dmg_type] = 35;
    ashen_strlcpy(it.name, uq[pick].name, sizeof(it.name));
    it.gold_value = 3500u + (uint32_t)sc * 900u;
    return it;
}

bool rpg_inv_add(rpg_sheet_t *s, const rpg_item_t *item) {
    if (!s || !item) return false;
    if (item->kind == IKIND_CONSUMABLE || item->kind == IKIND_MATERIAL) {
        for (uint8_t i = 0u; i < s->inv_count; i++) {
            rpg_item_t *e = &s->inventory[i];
            if (e->kind == item->kind && e->sub_id == item->sub_id && e->stack_count < 99u) {
                uint16_t sum = (uint16_t)e->stack_count + (uint16_t)item->stack_count;
                if (sum <= 99u) {
                    e->stack_count = (uint8_t)sum;
                    return true;
                }
            }
        }
    }
    if (s->inv_count >= RPG_INV_CAP) return false;
    s->inventory[s->inv_count++] = *item;
    return true;
}

bool rpg_inv_remove(rpg_sheet_t *s, int inv_idx, uint8_t count) {
    if (!s || inv_idx < 0 || inv_idx >= (int)s->inv_count) return false;
    rpg_item_t *it = &s->inventory[inv_idx];
    if (count == 0u) count = 1u;
    if (it->stack_count > count) {
        it->stack_count = (uint8_t)(it->stack_count - count);
        return true;
    }
    for (int i = inv_idx; i + 1 < (int)s->inv_count; i++) {
        s->inventory[i] = s->inventory[i + 1];
    }
    s->inv_count--;
    return true;
}

int rpg_inv_count_material(const rpg_sheet_t *s, material_id_t mid) {
    if (!s) return 0;
    int total = 0;
    for (uint8_t i = 0u; i < s->inv_count; i++) {
        if (s->inventory[i].kind == IKIND_MATERIAL && s->inventory[i].sub_id == (uint8_t)mid) {
            total += s->inventory[i].stack_count;
        }
    }
    return total;
}

bool rpg_inv_consume_material(rpg_sheet_t *s, material_id_t mid, uint8_t count) {
    if (rpg_inv_count_material(s, mid) < (int)count) return false;
    uint8_t rem = count;
    for (int i = 0; i < (int)s->inv_count && rem > 0u; ) {
        if (s->inventory[i].kind == IKIND_MATERIAL && s->inventory[i].sub_id == (uint8_t)mid) {
            uint8_t take = ASHEN_MIN(rem, s->inventory[i].stack_count);
            rem = (uint8_t)(rem - take);
            rpg_inv_remove(s, i, take);
            continue;
        }
        i++;
    }
    return true;
}

bool rpg_equip_from_inv(rpg_sheet_t *s, int inv_idx) {
    if (!s || inv_idx < 0 || inv_idx >= (int)s->inv_count) return false;
    rpg_item_t chosen = s->inventory[inv_idx];
    if (chosen.kind >= EQUIP_SLOT_COUNT) return false;
    equip_slot_t slot = (equip_slot_t)chosen.kind;
    if (s->has_equipped[slot]) {
        rpg_item_t prev = s->equipped[slot];
        s->equipped[slot] = chosen;
        s->inventory[inv_idx] = prev;
    } else {
        s->equipped[slot] = chosen;
        s->has_equipped[slot] = true;
        rpg_inv_remove(s, inv_idx, 1u);
    }
    if (slot == SLOT_MOUNT) s->mounted = true;
    rpg_sheet_recompute(s);
    return true;
}

bool rpg_unequip_to_inv(rpg_sheet_t *s, equip_slot_t slot) {
    if (!s || (int)slot < 0 || slot >= EQUIP_SLOT_COUNT || !s->has_equipped[slot]) return false;
    if (!rpg_inv_add(s, &s->equipped[slot])) return false;
    memset(&s->equipped[slot], 0, sizeof(s->equipped[slot]));
    s->has_equipped[slot] = false;
    if (slot == SLOT_MOUNT) s->mounted = false;
    rpg_sheet_recompute(s);
    return true;
}

bool rpg_use_consumable(rpg_sheet_t *s, int inv_idx, uint8_t *out_cure_poison, bool *out_aoe_scroll) {
    if (out_cure_poison) *out_cure_poison = 0u;
    if (out_aoe_scroll)  *out_aoe_scroll  = false;
    if (!s || inv_idx < 0 || inv_idx >= (int)s->inv_count) return false;
    const rpg_item_t *it = &s->inventory[inv_idx];
    if (it->kind != IKIND_CONSUMABLE) return false;

    switch (it->sub_id) {
        case CONS_HP_POTION:
        case CONS_GREATER_HP_POTION:
            s->hp = ASHEN_MIN(s->max_hp, s->hp + it->power);
            break;
        case CONS_MANA_ELIXIR:
            s->mana = ASHEN_MIN(s->max_mana, s->mana + it->power);
            break;
        case CONS_ANTIDOTE:
            s->hp = ASHEN_MIN(s->max_hp, s->hp + it->power);
            if (out_cure_poison) *out_cure_poison = 1u;
            break;
        case CONS_SCROLL_EMBER:
            if (out_aoe_scroll) *out_aoe_scroll = true;
            break;
        case CONS_SCROLL_SANCTUARY:
            s->hp = s->max_hp;
            s->mana = s->max_mana;
            if (out_cure_poison) *out_cure_poison = 2u;
            break;
        case CONS_WAR_TONIC:
            s->hp = ASHEN_MIN(s->max_hp, s->hp + 30);
            s->mana = ASHEN_MIN(s->max_mana, s->mana + 30);
            s->stamina = ASHEN_MIN(s->max_stamina, s->stamina + 45);
            break;
        case CONS_OMEGA_ELIXIR:
            s->hp = s->max_hp;
            s->mana = s->max_mana;
            s->stamina = s->max_stamina;
            if (out_cure_poison) *out_cure_poison = 2u;
            break;
        case CONS_FROST_SCROLL:
            if (out_aoe_scroll) *out_aoe_scroll = true;
            break;
        case CONS_VORTEX_SCROLL:
            if (out_aoe_scroll) *out_aoe_scroll = true;
            break;
        case CONS_FORTITUDE_BREW:
            s->hp = ASHEN_MIN(s->max_hp, s->hp + it->power);
            s->stamina = s->max_stamina;
            break;
        case CONS_XP_TOME: {
            bool dummy_lvl = false;
            if (!rpg_sheet_grant_xp(s, (uint32_t)it->power, &dummy_lvl)) {
                return false; /* Keep tome if XP locked! */
            }
            break;
        }
        default:
            return false;
    }
    rpg_inv_remove(s, inv_idx, 1u);
    return true;
}

bool rpg_upgrade_item(rpg_sheet_t *s, int inv_idx, char *out_msg, size_t cap) {
    if (!s || inv_idx < 0 || inv_idx >= (int)s->inv_count) return false;
    rpg_item_t *it = &s->inventory[inv_idx];
    if (it->kind >= EQUIP_SLOT_COUNT) {
        snprintf(out_msg, cap, "Only weapons/armor can be tempered.");
        return false;
    }
    if (it->upgrade >= 10u) {
        snprintf(out_msg, cap, "Already +10 maximum temper.");
        return false;
    }
    uint32_t cost_gold = 50u + (uint32_t)it->upgrade * 45u;
    uint8_t cost_shards = (uint8_t)(1u + it->upgrade / 3u);
    if (s->gold < cost_gold || rpg_inv_count_material(s, MAT_ASH_SHARD) < cost_shards) {
        snprintf(out_msg, cap, "Need %u gold + %u Ash Shards.", (unsigned)cost_gold, (unsigned)cost_shards);
        return false;
    }
    s->gold -= cost_gold;
    rpg_inv_consume_material(s, MAT_ASH_SHARD, cost_shards);
    it->upgrade++;
    it->power = (int16_t)(it->power + 4 + (int)it->rarity);
    snprintf(out_msg, cap, "Tempered %s -> +%u!", it->name, (unsigned)it->upgrade);
    return true;
}

bool rpg_enchant_item(rpg_sheet_t *s, int inv_idx, dmg_type_t elem, char *out_msg, size_t cap) {
    if (!s || inv_idx < 0 || inv_idx >= (int)s->inv_count) return false;
    rpg_item_t *it = &s->inventory[inv_idx];
    if (it->kind >= EQUIP_SLOT_COUNT) {
        snprintf(out_msg, cap, "Only equipment can be enchanted.");
        return false;
    }
    if (s->gold < 90u || rpg_inv_count_material(s, MAT_SHADOW_ESSENCE) < 1) {
        snprintf(out_msg, cap, "Need 90 gold + 1 Shadow Essence.");
        return false;
    }
    s->gold -= 90u;
    rpg_inv_consume_material(s, MAT_SHADOW_ESSENCE, 1u);
    it->dmg_type = (uint8_t)elem;
    it->enchant_id = (uint8_t)(elem + 1);
    it->res_bonus[elem] = (int8_t)ASHEN_MIN(40, it->res_bonus[elem] + 10);
    it->attr_bonus[ATTR_INT] = (int16_t)(it->attr_bonus[ATTR_INT] + 2);
    snprintf(out_msg, cap, "Enchanted %s with %s!", it->name, rpg_dmg_type_name(elem));
    return true;
}

int rpg_get_recipe_count(void) { return 8; }

void rpg_get_recipe_desc(int recipe_id, char *buf, size_t cap) {
    static const char *descs[8] = {
        "[0] Brew Crimson Potion (1 Ash Shard + 15g)",
        "[1] Brew Greater Crimson (2 Shadow Essences + 35g)",
        "[2] Forge Rare Weapon (3 Ash Shards + 1 Demon Horn + 120g)",
        "[3] Weave Frost Ward Armor (2 Frost Cores + 1 Ash Shard + 150g)",
        "[4] Scribe Sanctuary Scroll (1 Sunlit Dust + 1 Ancient Rune + 180g)",
        "[5] Distill Phoenix Elixir (1 Sunlit Dust + 2 Frost Cores + 200g)",
        "[6] Bind Tome of Wisdom (2 Ancient Runes + 2 Shadow Essences + 250g)",
        "[7] Forge Mythic Boss Relic (4 Demon Horns + 3 Ancient Runes + 450g)"
    };
    if (recipe_id >= 0 && recipe_id < 8) ashen_strlcpy(buf, descs[recipe_id], cap);
    else if (buf && cap) buf[0] = '\0';
}

bool rpg_craft_recipe(rpg_sheet_t *s, int recipe_id, ashen_rng_t *rng, char *out_msg, size_t cap) {
    if (!s || recipe_id < 0 || recipe_id >= 8) return false;
    switch (recipe_id) {
        case 0:
            if (s->gold < 15u || !rpg_inv_consume_material(s, MAT_ASH_SHARD, 1u)) {
                snprintf(out_msg, cap, "Missing 15g or 1 Ash Shard.");
                return false;
            }
            s->gold -= 15u;
            { rpg_item_t it = rpg_make_consumable(CONS_HP_POTION, 2u); rpg_inv_add(s, &it); }
            snprintf(out_msg, cap, "Crafted 2x Crimson Potion!");
            return true;
        case 1:
            if (s->gold < 35u || !rpg_inv_consume_material(s, MAT_SHADOW_ESSENCE, 2u)) {
                snprintf(out_msg, cap, "Missing 35g or 2 Shadow Essences.");
                return false;
            }
            s->gold -= 35u;
            { rpg_item_t it = rpg_make_consumable(CONS_GREATER_HP_POTION, 2u); rpg_inv_add(s, &it); }
            snprintf(out_msg, cap, "Crafted 2x Greater Crimson!");
            return true;
        case 2:
            if (s->gold < 120u || rpg_inv_count_material(s, MAT_ASH_SHARD) < 3 || rpg_inv_count_material(s, MAT_DEMON_HORN) < 1) {
                snprintf(out_msg, cap, "Need 120g + 3 Ash Shards + 1 Demon Horn.");
                return false;
            }
            s->gold -= 120u;
            rpg_inv_consume_material(s, MAT_ASH_SHARD, 3u);
            rpg_inv_consume_material(s, MAT_DEMON_HORN, 1u);
            {
                rpg_item_t it = rpg_generate_loot(rng, (int)s->primary_level + 3, (float)s->eff_attrs[ATTR_LUCK], true, false);
                it.kind = IKIND_WEAPON;
                rpg_inv_add(s, &it);
                snprintf(out_msg, cap, "Forged %s!", it.name);
            }
            return true;
        case 3:
            if (s->gold < 150u || rpg_inv_count_material(s, MAT_FROST_CORE) < 2 || rpg_inv_count_material(s, MAT_ASH_SHARD) < 1) {
                snprintf(out_msg, cap, "Need 150g + 2 Frost Cores + 1 Ash Shard.");
                return false;
            }
            s->gold -= 150u;
            rpg_inv_consume_material(s, MAT_FROST_CORE, 2u);
            rpg_inv_consume_material(s, MAT_ASH_SHARD, 1u);
            {
                rpg_item_t it = rpg_generate_loot(rng, (int)s->primary_level + 4, (float)s->eff_attrs[ATTR_LUCK], true, false);
                it.kind = IKIND_ARMOR;
                it.res_bonus[DMG_ICE] = 28;
                rpg_inv_add(s, &it);
                snprintf(out_msg, cap, "Crafted %s!", it.name);
            }
            return true;
        case 4:
            if (s->gold < 180u || rpg_inv_count_material(s, MAT_SUNLIT_DUST) < 1 || rpg_inv_count_material(s, MAT_ANCIENT_RUNE) < 1) {
                snprintf(out_msg, cap, "Need 180g + 1 Sunlit Dust + 1 Ancient Rune.");
                return false;
            }
            s->gold -= 180u;
            rpg_inv_consume_material(s, MAT_SUNLIT_DUST, 1u);
            rpg_inv_consume_material(s, MAT_ANCIENT_RUNE, 1u);
            { rpg_item_t it = rpg_make_consumable(CONS_SCROLL_SANCTUARY, 2u); rpg_inv_add(s, &it); }
            snprintf(out_msg, cap, "Scribed 2x Sanctuary Scroll!");
            return true;
        case 5:
            if (s->gold < 200u || rpg_inv_count_material(s, MAT_SUNLIT_DUST) < 1 || rpg_inv_count_material(s, MAT_FROST_CORE) < 2) {
                snprintf(out_msg, cap, "Need 200g + 1 Sunlit Dust + 2 Frost Cores.");
                return false;
            }
            s->gold -= 200u;
            rpg_inv_consume_material(s, MAT_SUNLIT_DUST, 1u);
            rpg_inv_consume_material(s, MAT_FROST_CORE, 2u);
            { rpg_item_t it = rpg_make_consumable(CONS_OMEGA_ELIXIR, 1u); rpg_inv_add(s, &it); }
            snprintf(out_msg, cap, "Distilled Phoenix Elixir!");
            return true;
        case 6:
            if (s->gold < 250u || rpg_inv_count_material(s, MAT_ANCIENT_RUNE) < 2 || rpg_inv_count_material(s, MAT_SHADOW_ESSENCE) < 2) {
                snprintf(out_msg, cap, "Need 250g + 2 Ancient Runes + 2 Shadow Essences.");
                return false;
            }
            s->gold -= 250u;
            rpg_inv_consume_material(s, MAT_ANCIENT_RUNE, 2u);
            rpg_inv_consume_material(s, MAT_SHADOW_ESSENCE, 2u);
            { rpg_item_t it = rpg_make_consumable(CONS_XP_TOME, 1u); rpg_inv_add(s, &it); }
            snprintf(out_msg, cap, "Bound Tome of Wisdom (+450 XP)!");
            return true;
        case 7:
            if (s->gold < 450u || rpg_inv_count_material(s, MAT_DEMON_HORN) < 4 || rpg_inv_count_material(s, MAT_ANCIENT_RUNE) < 3) {
                snprintf(out_msg, cap, "Need 450g + 4 Demon Horns + 3 Ancient Runes.");
                return false;
            }
            s->gold -= 450u;
            rpg_inv_consume_material(s, MAT_DEMON_HORN, 4u);
            rpg_inv_consume_material(s, MAT_ANCIENT_RUNE, 3u);
            {
                rpg_item_t rel = rpg_make_unique_relic((int)s->primary_level / 4 + 2, rng);
                rpg_inv_add(s, &rel);
                snprintf(out_msg, cap, "Forged Unique Relic: %s!", rel.name);
            }
            return true;
        default:
            return false;
    }
}
