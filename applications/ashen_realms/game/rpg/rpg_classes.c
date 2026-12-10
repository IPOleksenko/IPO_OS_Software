#include "rpg.h"
#include "../../engine/gfx/ascii_fb.h"
#include "../../engine/net/net_proto.h"
#include <string.h>

static const rpg_class_def_t s_classes[CLASS_COUNT] = {
    {
        CLASS_WARRIOR, "Warrior", "Greatsword & Iron Shield", '@', ASHEN_RGB(235, 110, 95),
        /* STR AGI INT VIT LUCK DEF SPD CRIT */
        { 12,  6,  4, 14,  5, 12,  8,  6 },
        {  3,  1,  0,  3,  1,  2,  0,  1 },
        {
            { "w_cleave", "Crimson Cleave", "Heavy sweeping melee arc",
              SKILL_KIND_PRIMARY, DMG_PHYSICAL, STATUS_BLEED, 0.25f, 0.0f, 0.36f, 1.25f, 2.3f, 2.0f, false, ASHEN_RGB(235, 90, 90), '/' },
            { "w_whirl", "Whirlwind", "Spinning 360 cleave causing Bleed",
              SKILL_KIND_AOE_SELF, DMG_PHYSICAL, STATUS_BLEED, 0.70f, 14.0f, 3.2f, 1.85f, 2.8f, 3.0f, false, ASHEN_RGB(255, 120, 70), '*' },
            { "w_bash", "Shield Bash", "Crushing slam that Stuns foes",
              SKILL_KIND_AOE_TARGET, DMG_PHYSICAL, STATUS_STUN, 0.90f, 12.0f, 4.5f, 1.45f, 2.2f, 1.8f, false, ASHEN_RGB(210, 185, 115), '#' },
            { "w_cry", "War Cry", "Inspires frenzy & restores HP",
              SKILL_KIND_BUFF, DMG_HOLY, STATUS_HEAL, 1.0f, 18.0f, 9.0f, 1.20f, 6.0f, 5.0f, false, ASHEN_RGB(255, 200, 90), '+' },
            { "w_charge", "Iron Rush", "Dash through foes leaving trauma",
              SKILL_KIND_DASH, DMG_PHYSICAL, STATUS_BLEED, 0.45f, 10.0f, 3.0f, 1.35f, 5.5f, 1.6f, false, ASHEN_RGB(240, 140, 90), '>' },
            { "w_shatter", "Earthshatter", "Seismic fissure cracking armor",
              SKILL_KIND_AOE_SELF, DMG_FIRE, STATUS_STUN, 0.80f, 22.0f, 7.0f, 2.25f, 4.2f, 4.2f, false, ASHEN_RGB(255, 145, 75), '^' },
            { "w_pass", "Steel Resolve", "Passive +20% DEF and +Max HP",
              SKILL_KIND_BUFF, DMG_PHYSICAL, STATUS_HEAL, 0.0f, 0.0f, 0.0f, 0.20f, 0.0f, 0.0f, true, ASHEN_RGB(190, 190, 210), 'O' }
        }
    },
    {
        CLASS_MAGE, "Mage", "Runic Staff & Spellbook", '@', ASHEN_RGB(95, 175, 255),
        {  4,  7, 15,  8,  7,  5,  9,  8 },
        {  0,  1,  4,  2,  1,  1,  0,  1 },
        {
            { "m_bolt", "Arcane Bolt", "Fast guided crystalline missile",
              SKILL_KIND_PROJECTILE, DMG_HOLY, STATUS_NONE, 0.0f, 0.0f, 0.28f, 1.25f, 12.0f, 0.8f, false, ASHEN_RGB(125, 210, 255), '*' },
            { "m_fire", "Pyre Meteor", "Scorching meteor leaving fire zone",
              SKILL_KIND_AOE_TARGET, DMG_FIRE, STATUS_BURN, 0.90f, 18.0f, 2.6f, 2.20f, 10.5f, 3.4f, false, ASHEN_RGB(255, 115, 45), '@' },
            { "m_frost", "Glacial Nova", "Concentric ice wave freezing foes",
              SKILL_KIND_AOE_SELF, DMG_ICE, STATUS_FREEZE, 0.95f, 16.0f, 4.0f, 1.70f, 4.8f, 4.8f, false, ASHEN_RGB(145, 235, 255), '%' },
            { "m_chain", "Tempest Chain", "Lightning arc jumping across 4 foes",
              SKILL_KIND_CHAIN, DMG_HOLY, STATUS_STUN, 0.75f, 20.0f, 3.8f, 2.05f, 11.5f, 6.5f, false, ASHEN_RGB(255, 245, 130), '~' },
            { "m_vortex", "Abyssal Vortex", "Pulls enemies into a cursed rift",
              SKILL_KIND_VORTEX, DMG_SHADOW, STATUS_CURSE, 0.92f, 24.0f, 6.2f, 2.40f, 10.5f, 4.2f, false, ASHEN_RGB(195, 105, 255), '#' },
            { "m_blink", "Prismatic Blink", "Arcane teleport + frost & ward heal",
              SKILL_KIND_DASH, DMG_ICE, STATUS_FREEZE, 0.55f, 12.0f, 2.8f, 1.15f, 6.5f, 2.2f, false, ASHEN_RGB(150, 215, 255), '>' },
            { "m_pass", "Spellweaver Mastery", "Passive +Mana & arcane resonance",
              SKILL_KIND_BUFF, DMG_FIRE, STATUS_HEAL, 0.0f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, true, ASHEN_RGB(120, 175, 255), '*' }
        }
    },
    {
        CLASS_ARCHER, "Archer", "Yew Longbow & Quiver", '@', ASHEN_RGB(115, 230, 130),
        {  6, 15,  6,  9,  9,  6, 12, 12 },
        {  1,  4,  1,  2,  1,  1,  1,  2 },
        {
            { "a_shot", "Piercing Arrow", "High-velocity longbow shot",
              SKILL_KIND_PROJECTILE, DMG_PHYSICAL, STATUS_NONE, 0.0f, 0.0f, 0.26f, 1.25f, 13.5f, 0.7f, false, ASHEN_RGB(190, 240, 140), '-' },
            { "a_poison", "Venom Volley", "Blight arrows poisoning a zone",
              SKILL_KIND_AOE_TARGET, DMG_POISON, STATUS_POISON, 0.92f, 14.0f, 3.0f, 1.75f, 11.5f, 3.0f, false, ASHEN_RGB(110, 245, 95), '&' },
            { "a_rain", "Rain of Arrows", "Sustained arrow storm at target",
              SKILL_KIND_AOE_TARGET, DMG_PHYSICAL, STATUS_BLEED, 0.65f, 20.0f, 5.2f, 2.20f, 12.0f, 3.8f, false, ASHEN_RGB(240, 225, 135), '^' },
            { "a_mark", "Hunter Focus", "Boosts haste & restores health",
              SKILL_KIND_BUFF, DMG_PHYSICAL, STATUS_HEAL, 1.0f, 14.0f, 8.0f, 1.15f, 0.0f, 4.0f, false, ASHEN_RGB(145, 255, 175), '+' },
            { "a_leap", "Evasive Roll", "Swift acrobatic evade",
              SKILL_KIND_DASH, DMG_PHYSICAL, STATUS_NONE, 0.0f, 8.0f, 2.2f, 0.8f, 5.2f, 1.2f, false, ASHEN_RGB(130, 235, 170), '>' },
            { "a_frostshot", "Frost Snare", "Freezing broadhead trapping foes",
              SKILL_KIND_AOE_TARGET, DMG_ICE, STATUS_FREEZE, 0.95f, 16.0f, 4.6f, 1.85f, 12.5f, 2.6f, false, ASHEN_RGB(135, 235, 255), '*' },
            { "a_pass", "Hawk Eye", "Passive +Crit Chance & Speed",
              SKILL_KIND_BUFF, DMG_PHYSICAL, STATUS_NONE, 0.0f, 0.0f, 0.0f, 0.20f, 0.0f, 0.0f, true, ASHEN_RGB(140, 230, 120), '^' }
        }
    },
    {
        CLASS_ROGUE, "Rogue", "Twin Venom Daggers", '@', ASHEN_RGB(205, 140, 245),
        {  8, 14,  6,  9, 11,  6, 13, 15 },
        {  1,  3,  1,  2,  2,  1,  1,  2 },
        {
            { "r_slash", "Twin Cut", "Rapid dagger flurry",
              SKILL_KIND_PRIMARY, DMG_PHYSICAL, STATUS_BLEED, 0.35f, 0.0f, 0.22f, 1.15f, 2.0f, 1.6f, false, ASHEN_RGB(220, 170, 255), '/' },
            { "r_backstab", "Ambush Strike", "Lethal Bleed + high crit burst",
              SKILL_KIND_AOE_TARGET, DMG_SHADOW, STATUS_BLEED, 0.90f, 14.0f, 2.8f, 2.35f, 2.5f, 1.8f, false, ASHEN_RGB(190, 95, 255), 'x' },
            { "r_venom", "Venom Flask", "Shatters toxic cloud",
              SKILL_KIND_AOE_TARGET, DMG_POISON, STATUS_POISON, 0.95f, 14.0f, 3.8f, 1.70f, 8.0f, 3.0f, false, ASHEN_RGB(95, 235, 115), '%' },
            { "r_fan", "Fan of Knives", "Radial burst of steel",
              SKILL_KIND_AOE_SELF, DMG_PHYSICAL, STATUS_BLEED, 0.70f, 16.0f, 4.5f, 1.80f, 4.0f, 4.0f, false, ASHEN_RGB(210, 210, 240), '*' },
            { "r_step", "Shadowstep", "Flash behind targets & stun",
              SKILL_KIND_DASH, DMG_SHADOW, STATUS_STUN, 0.55f, 10.0f, 2.4f, 1.40f, 6.2f, 1.6f, false, ASHEN_RGB(165, 95, 235), '>' },
            { "r_exec", "Death Mark", "Cursed shadow vortex & bleed",
              SKILL_KIND_VORTEX, DMG_SHADOW, STATUS_CURSE, 0.88f, 22.0f, 6.0f, 2.10f, 6.0f, 3.2f, false, ASHEN_RGB(205, 85, 255), 'X' },
            { "r_pass", "Deadly Precision", "Passive +Crit & LUCK",
              SKILL_KIND_BUFF, DMG_SHADOW, STATUS_NONE, 0.0f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, true, ASHEN_RGB(210, 140, 245), 'x' }
        }
    },
    {
        CLASS_NECROMANCER, "Necromancer", "Bone Scythe & Grimoire", '@', ASHEN_RGB(140, 225, 195),
        {  5,  7, 14, 10,  8,  7,  9,  7 },
        {  1,  1,  4,  2,  1,  1,  0,  1 },
        {
            { "n_bolt", "Death Bolt", "Shadow bolt siphoning life",
              SKILL_KIND_PROJECTILE, DMG_SHADOW, STATUS_NONE, 0.0f, 0.0f, 0.30f, 1.25f, 11.0f, 0.8f, false, ASHEN_RGB(130, 230, 180), '*' },
            { "n_curse", "Plague Curse", "Weakens & Poisons all foes",
              SKILL_KIND_AOE_TARGET, DMG_POISON, STATUS_CURSE, 0.95f, 16.0f, 4.0f, 1.65f, 10.0f, 3.6f, false, ASHEN_RGB(145, 215, 95), '&' },
            { "n_siphon", "Soul Harvest", "Dark nova healing caster",
              SKILL_KIND_AOE_SELF, DMG_SHADOW, STATUS_HEAL, 1.0f, 20.0f, 5.5f, 1.95f, 4.8f, 4.8f, false, ASHEN_RGB(150, 255, 210), '+' },
            { "n_raise", "Raise Bone Guard", "Summons an Undead minion to fight",
              SKILL_KIND_SUMMON, DMG_SHADOW, STATUS_NONE, 0.0f, 24.0f, 10.0f, 1.60f, 3.0f, 1.5f, false, ASHEN_RGB(220, 220, 205), 's' },
            { "n_wraith", "Wraith Drift", "Spectral dash chilling foes",
              SKILL_KIND_DASH, DMG_ICE, STATUS_FREEZE, 0.50f, 10.0f, 3.0f, 1.15f, 5.5f, 1.6f, false, ASHEN_RGB(135, 210, 210), '~' },
            { "n_vortex", "Grim Tether", "Dark spirit chains leaping foes",
              SKILL_KIND_CHAIN, DMG_SHADOW, STATUS_CURSE, 0.85f, 22.0f, 5.5f, 2.00f, 10.5f, 5.5f, false, ASHEN_RGB(155, 255, 205), '&' },
            { "n_pass", "Bone Pact", "Passive Shadow Res & Lifesteal",
              SKILL_KIND_BUFF, DMG_SHADOW, STATUS_HEAL, 0.0f, 0.0f, 0.0f, 0.20f, 0.0f, 0.0f, true, ASHEN_RGB(140, 225, 195), 's' }
        }
    },
    {
        CLASS_PALADIN, "Paladin", "Sunlit Mace & Aegis", '@', ASHEN_RGB(255, 215, 105),
        { 11,  6,  9, 13,  6, 13,  8,  7 },
        {  3,  1,  2,  3,  1,  2,  0,  1 },
        {
            { "p_strike", "Sunlit Strike", "Holy mace blow vs evil",
              SKILL_KIND_PRIMARY, DMG_HOLY, STATUS_NONE, 0.0f, 0.0f, 0.34f, 1.25f, 2.2f, 1.8f, false, ASHEN_RGB(255, 225, 120), '/' },
            { "p_smite", "Judgment", "Holy bolt & Stun vs Undead/Demon",
              SKILL_KIND_AOE_TARGET, DMG_HOLY, STATUS_STUN, 0.85f, 16.0f, 4.0f, 2.00f, 8.5f, 2.6f, false, ASHEN_RGB(255, 240, 145), '*' },
            { "p_consec", "Consecration", "Hallowed ring burning dark foes",
              SKILL_KIND_AOE_SELF, DMG_HOLY, STATUS_BURN, 0.70f, 18.0f, 5.0f, 1.80f, 4.2f, 4.2f, false, ASHEN_RGB(255, 200, 80), '+' },
            { "p_grace", "Divine Grace", "Restores party & self HP + cure",
              SKILL_KIND_BUFF, DMG_HOLY, STATUS_HEAL, 1.0f, 22.0f, 8.0f, 1.45f, 7.0f, 7.0f, false, ASHEN_RGB(255, 245, 195), '+' },
            { "p_charge", "Crusader Charge", "Holy shield rush",
              SKILL_KIND_DASH, DMG_HOLY, STATUS_STUN, 0.65f, 10.0f, 3.2f, 1.35f, 5.5f, 1.8f, false, ASHEN_RGB(255, 215, 110), '>' },
            { "p_hammer", "Radiant Hammer", "Arcane holy hammer chaining foes",
              SKILL_KIND_CHAIN, DMG_HOLY, STATUS_BURN, 0.75f, 20.0f, 5.2f, 2.15f, 10.0f, 5.2f, false, ASHEN_RGB(255, 245, 160), 'T' },
            { "p_pass", "Aegis of Dawn", "Passive +Holy/Fire Res & DEF",
              SKILL_KIND_BUFF, DMG_HOLY, STATUS_HEAL, 0.0f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, true, ASHEN_RGB(255, 225, 120), 'O' }
        }
    }
};

const rpg_class_def_t *rpg_get_class_def(rpg_class_t cls) {
    if ((int)cls < 0 || cls >= CLASS_COUNT) return &s_classes[0];
    return &s_classes[cls];
}

const char *rpg_rarity_name(item_rarity_t r) {
    static const char *names[RARITY_COUNT] = {
        "Common", "Uncommon", "Rare", "Epic", "Legendary", "Mythic", "Artifact"
    };
    return ((int)r >= 0 && r < RARITY_COUNT) ? names[r] : "Common";
}

uint32_t rpg_rarity_color(item_rarity_t r) {
    static const uint32_t cols[RARITY_COUNT] = {
        ASHEN_RGB(185, 185, 185),
        ASHEN_RGB(95, 225, 125),
        ASHEN_RGB(85, 175, 255),
        ASHEN_RGB(195, 120, 255),
        ASHEN_RGB(255, 160, 65),
        ASHEN_RGB(255, 75, 105),
        ASHEN_RGB(255, 225, 75)
    };
    return ((int)r >= 0 && r < RARITY_COUNT) ? cols[r] : cols[0];
}

const char *rpg_dmg_type_name(dmg_type_t dt) {
    static const char *names[DMG_TYPE_COUNT] = {
        "Physical", "Fire", "Ice", "Poison", "Shadow", "Holy"
    };
    return ((int)dt >= 0 && dt < DMG_TYPE_COUNT) ? names[dt] : "Physical";
}

const char *rpg_status_name(status_type_t st) {
    static const char *names[STATUS_COUNT] = {
        "Poison", "Bleed", "Burn", "Freeze", "Stun", "Curse", "Heal"
    };
    return ((int)st >= 0 && st < STATUS_COUNT) ? names[st] : "None";
}

const char *rpg_material_name(material_id_t m) {
    static const char *names[MAT_COUNT] = {
        "Ash Shard", "Shadow Essence", "Demon Horn", "Frost Core", "Sunlit Dust", "Ancient Rune"
    };
    return ((int)m >= 0 && m < MAT_COUNT) ? names[m] : "Material";
}

const char *rpg_attr_name(rpg_attr_t a) {
    static const char *names[ATTR_COUNT] = {
        "STR", "AGI", "INT", "VIT", "LUCK", "DEF", "SPD", "CRIT"
    };
    return ((int)a >= 0 && a < ATTR_COUNT) ? names[a] : "?";
}

static uint32_t xp_for_next_level(uint16_t level) {
    uint32_t lv = level ? level : 1u;
    return 100u + lv * 75u + (lv * lv * 18u);
}

bool rpg_sheet_is_xp_locked(const rpg_sheet_t *s) {
    return s && (s->active_class != s->primary_class);
}

void rpg_sheet_recompute(rpg_sheet_t *s) {
    if (!s) return;
    const rpg_class_def_t *cdef = rpg_get_class_def((rpg_class_t)s->active_class);
    bool locked = rpg_sheet_is_xp_locked(s);

    memset(s->eff_res, 0, sizeof(s->eff_res));

    if (locked) {
        /* STRICT SPEC RULE: Temporary switch -> strictly Base Rank-1 stats, NO primary progression transfer */
        for (int a = 0; a < ATTR_COUNT; a++) {
            s->eff_attrs[a] = cdef->base_attrs[a];
        }
    } else {
        for (int a = 0; a < ATTR_COUNT; a++) {
            s->eff_attrs[a] = s->primary_attrs[a];
        }
        /* Apply equipped gear stats only on primary progression */
        for (int sl = 0; sl < EQUIP_SLOT_COUNT; sl++) {
            if (!s->has_equipped[sl]) continue;
            const rpg_item_t *it = &s->equipped[sl];
            for (int a = 0; a < ATTR_COUNT; a++) {
                s->eff_attrs[a] = (int16_t)(s->eff_attrs[a] + it->attr_bonus[a]);
            }
            if (it->kind == IKIND_ARMOR || it->kind == IKIND_HELM || it->kind == IKIND_BOOTS) {
                s->eff_attrs[ATTR_DEF] = (int16_t)(s->eff_attrs[ATTR_DEF] + it->power + it->upgrade * 3);
            }
            for (int dt = 0; dt < DMG_TYPE_COUNT; dt++) {
                s->eff_res[dt] = (int16_t)ASHEN_CLAMP((int)s->eff_res[dt] + (int)it->res_bonus[dt], -50, 75);
            }
        }
        /* Passive class skill bonuses */
        uint8_t prank = s->primary_skill_ranks[RPG_PASSIVE_SLOT];
        if (s->active_class == CLASS_WARRIOR) s->eff_attrs[ATTR_DEF] += (int16_t)(3 * prank);
        if (s->active_class == CLASS_ARCHER)  { s->eff_attrs[ATTR_CRIT] += (int16_t)(3 * prank); s->eff_attrs[ATTR_SPD] += (int16_t)prank; }
        if (s->active_class == CLASS_ROGUE)   { s->eff_attrs[ATTR_CRIT] += (int16_t)(4 * prank); s->eff_attrs[ATTR_LUCK] += (int16_t)(2 * prank); }
        if (s->active_class == CLASS_MAGE)    s->eff_attrs[ATTR_INT] += (int16_t)(3 * prank);
        if (s->active_class == CLASS_NECROMANCER) s->eff_res[DMG_SHADOW] = (int16_t)ASHEN_MIN(75, s->eff_res[DMG_SHADOW] + 8 * prank);
        if (s->active_class == CLASS_PALADIN) {
            s->eff_attrs[ATTR_DEF] += (int16_t)(2 * prank);
            s->eff_res[DMG_HOLY] = (int16_t)ASHEN_MIN(75, s->eff_res[DMG_HOLY] + 8 * prank);
        }
        /* Multiclass Mastery Synergy from previously leveled classes */
        for (int c = 0; c < CLASS_COUNT; c++) {
            if (c == (int)s->active_class || s->class_levels[c] == 0u) continue;
            int bonus = ASHEN_MIN(20, (int)s->class_levels[c] * 2);
            if (c == CLASS_WARRIOR)     s->eff_attrs[ATTR_STR]  = (int16_t)(s->eff_attrs[ATTR_STR] + bonus);
            if (c == CLASS_MAGE)        s->eff_attrs[ATTR_INT]  = (int16_t)(s->eff_attrs[ATTR_INT] + bonus);
            if (c == CLASS_ARCHER)      s->eff_attrs[ATTR_AGI]  = (int16_t)(s->eff_attrs[ATTR_AGI] + bonus);
            if (c == CLASS_ROGUE)       s->eff_attrs[ATTR_CRIT] = (int16_t)(s->eff_attrs[ATTR_CRIT] + bonus);
            if (c == CLASS_NECROMANCER) s->eff_attrs[ATTR_VIT]  = (int16_t)(s->eff_attrs[ATTR_VIT] + bonus);
            if (c == CLASS_PALADIN)     s->eff_attrs[ATTR_DEF]  = (int16_t)(s->eff_attrs[ATTR_DEF] + bonus);
        }
    }

    int32_t old_max_hp = s->max_hp;
    uint16_t eff_lv = locked ? 1u : (s->primary_level ? s->primary_level : 1u);
    s->max_hp = 85 + (int32_t)eff_lv * 16 + (int32_t)s->eff_attrs[ATTR_VIT] * 18;
    s->max_mana = 45 + (int32_t)eff_lv * 6 + (int32_t)s->eff_attrs[ATTR_INT] * 10;
    if (!locked && s->active_class == CLASS_MAGE) s->max_mana += 20 * s->primary_skill_ranks[RPG_PASSIVE_SLOT];
    s->max_stamina = 100 + (int32_t)s->eff_attrs[ATTR_SPD] * 4;

    if (old_max_hp <= 0) {
        s->hp = s->max_hp;
        s->mana = s->max_mana;
        s->stamina = s->max_stamina;
    } else {
        s->hp = ASHEN_CLAMP(s->hp, 0, s->max_hp);
        s->mana = ASHEN_CLAMP(s->mana, 0, s->max_mana);
        s->stamina = ASHEN_CLAMP(s->stamina, 0, s->max_stamina);
    }
}

void rpg_sheet_init(rpg_sheet_t *s, const char *name, rpg_class_t primary_cls, uint64_t seed) {
    if (!s) return;
    memset(s, 0, sizeof(*s));
    if ((int)primary_cls < 0 || primary_cls >= CLASS_COUNT) primary_cls = CLASS_WARRIOR;
    ashen_strlcpy(s->name, (name && *name) ? name : "Wanderer", sizeof(s->name));

    ashen_rng_t rng;
    ashen_rng_seed(&rng, seed ^ ashen_hash_u64((uint64_t)s->name[0] + 131u));
    s->char_uuid = ashen_rng_next_u64(&rng);
    s->primary_class = (uint8_t)primary_cls;
    s->active_class  = (uint8_t)primary_cls;
    s->unlocked_class_mask = (uint8_t)(1u << (uint8_t)primary_cls);
    s->hybrid_class = 0xFFu;
    s->class_levels[primary_cls] = 1u;
    s->primary_level = 1u;
    s->primary_xp = 0u;
    s->primary_xp_next = xp_for_next_level(1u);
    s->primary_attr_points = 3u;
    s->gold = 120u;

    const rpg_class_def_t *cd = rpg_get_class_def(primary_cls);
    for (int a = 0; a < ATTR_COUNT; a++) s->primary_attrs[a] = cd->base_attrs[a];
    for (int k = 0; k < RPG_CLASS_SKILLS; k++) s->primary_skill_ranks[k] = 1u;

    s->equipped[SLOT_WEAPON] = rpg_make_starter_weapon(primary_cls, &rng);
    s->has_equipped[SLOT_WEAPON] = true;

    rpg_item_t hp_pot = rpg_make_consumable(CONS_HP_POTION, 4u);
    rpg_item_t mp_pot = rpg_make_consumable(CONS_MANA_ELIXIR, 2u);
    rpg_inv_add(s, &hp_pot);
    rpg_inv_add(s, &mp_pot);

    /* Initial Story & Region Quests */
    s->quest_count = 4u;
    s->quests[0] = (rpg_quest_state_t){ 0u, 1u, 0u, 0u, 0u, 5u,  120u, 180u };  /* Slay 5 monsters in Gloomy Forest */
    s->quests[1] = (rpg_quest_state_t){ 1u, 3u, 0u, 0u, 0u, 8u,  250u, 400u };  /* Purge Abandoned Cemetery */
    s->quests[2] = (rpg_quest_state_t){ 2u, 6u, 0u, 0u, 0u, 1u,  500u, 900u };  /* Defeat a Region Mini-Boss */
    s->quests[3] = (rpg_quest_state_t){ 3u, 10u, 0u, 0u, 0u, 1u, 2500u, 5000u }; /* Slay THE ASHEN KING */

    rpg_sheet_recompute(s);
    s->hp = s->max_hp;
    s->mana = s->max_mana;
}

bool rpg_sheet_switch_class(rpg_sheet_t *s, rpg_class_t new_cls) {
    if (!s || (int)new_cls < 0 || new_cls >= CLASS_COUNT) return false;
    s->active_class = (uint8_t)new_cls;
    rpg_sheet_recompute(s);
    s->hp = ASHEN_MIN(s->hp > 0 ? s->hp : s->max_hp, s->max_hp);
    s->mana = s->max_mana;
    return true;
}

bool rpg_sheet_reprofile_class(rpg_sheet_t *s, rpg_class_t new_cls, bool grant_kit) {
    if (!s || (int)new_cls < 0 || new_cls >= CLASS_COUNT) return false;
    uint8_t prev = s->primary_class;
    if (prev == (uint8_t)new_cls && s->active_class == (uint8_t)new_cls) return false;
    if (prev < CLASS_COUNT) {
        s->unlocked_class_mask |= (uint8_t)(1u << prev);
        if (s->class_levels[prev] == 0u) s->class_levels[prev] = 1u;
        if (prev != (uint8_t)new_cls) s->hybrid_class = prev;
    }
    bool first_unlock = (s->unlocked_class_mask & (1u << (uint8_t)new_cls)) == 0u;
    s->unlocked_class_mask |= (uint8_t)(1u << (uint8_t)new_cls);
    if (s->class_levels[new_cls] == 0u) s->class_levels[new_cls] = 1u;
    s->primary_class = (uint8_t)new_cls;
    s->active_class  = (uint8_t)new_cls;
    if (grant_kit && first_unlock) {
        ashen_rng_t r;
        ashen_rng_seed(&r, s->char_uuid ^ (uint64_t)new_cls * 1337ULL);
        rpg_item_t kit = rpg_make_starter_weapon(new_cls, &r);
        rpg_inv_add(s, &kit);
    }
    rpg_sheet_recompute(s);
    s->hp = ASHEN_MIN(s->hp > 0 ? s->hp : s->max_hp, s->max_hp);
    s->mana = s->max_mana;
    return true;
}

bool rpg_sheet_respec_attrs(rpg_sheet_t *s) {
    if (!s || rpg_sheet_is_xp_locked(s)) return false;
    const rpg_class_def_t *cd = rpg_get_class_def((rpg_class_t)s->primary_class);
    uint16_t refunded = 0u;
    for (int a = 0; a < ATTR_COUNT; a++) {
        if (s->primary_attrs[a] > cd->base_attrs[a]) {
            refunded = (uint16_t)(refunded + (uint16_t)(s->primary_attrs[a] - cd->base_attrs[a]));
            s->primary_attrs[a] = cd->base_attrs[a];
        }
    }
    s->primary_attr_points = (uint16_t)(s->primary_attr_points + refunded);
    rpg_sheet_recompute(s);
    s->hp = s->max_hp;
    s->mana = s->max_mana;
    return refunded > 0u;
}

bool rpg_sheet_alloc_attr(rpg_sheet_t *s, rpg_attr_t attr) {
    if (!s || (int)attr < 0 || attr >= ATTR_COUNT) return false;
    if (rpg_sheet_is_xp_locked(s) || s->primary_attr_points == 0u) return false;
    s->primary_attr_points--;
    s->primary_attrs[attr]++;
    rpg_sheet_recompute(s);
    return true;
}

bool rpg_sheet_upgrade_skill(rpg_sheet_t *s, int slot) {
    if (!s || slot < 0 || slot >= RPG_CLASS_SKILLS) return false;
    if (rpg_sheet_is_xp_locked(s) || s->primary_attr_points == 0u) return false;
    if (s->primary_skill_ranks[slot] >= 10u) return false;
    s->primary_attr_points--;
    s->primary_skill_ranks[slot]++;
    rpg_sheet_recompute(s);
    return true;
}

bool rpg_sheet_grant_xp(rpg_sheet_t *s, uint32_t xp, bool *out_leveled_up) {
    if (out_leveled_up) *out_leveled_up = false;
    if (!s || xp == 0u) return false;
    /* Strict spec rule: NEVER gain XP on temporary non-primary class */
    if (rpg_sheet_is_xp_locked(s)) return false;

    s->primary_xp += xp;
    bool leveled = false;
    const rpg_class_def_t *cd = rpg_get_class_def((rpg_class_t)s->primary_class);
    while (s->primary_xp >= s->primary_xp_next && s->primary_level < 99u) {
        s->primary_xp -= s->primary_xp_next;
        s->primary_level++;
        if (s->primary_class < CLASS_COUNT && s->class_levels[s->primary_class] < 99u) {
            s->class_levels[s->primary_class]++;
        }
        s->primary_attr_points += 3u;
        for (int a = 0; a < ATTR_COUNT; a++) {
            s->primary_attrs[a] = (int16_t)(s->primary_attrs[a] + cd->per_level_attrs[a]);
        }
        s->primary_xp_next = xp_for_next_level(s->primary_level);
        leveled = true;
    }
    if (leveled) {
        rpg_sheet_recompute(s);
        s->hp = s->max_hp;
        s->mana = s->max_mana;
    }
    if (out_leveled_up) *out_leveled_up = leveled;
    return true;
}

void rpg_item_write(const rpg_item_t *it, uint8_t *buf, size_t *pos, size_t cap) {
    proto_wr_t w;
    proto_wr_init(&w, buf + *pos, (cap > *pos) ? (cap - *pos) : 0u);
    proto_wr_u64(&w, it->uid);
    proto_wr_u8(&w, it->kind);
    proto_wr_u8(&w, it->rarity);
    proto_wr_u8(&w, it->dmg_type);
    proto_wr_u8(&w, it->upgrade);
    proto_wr_u8(&w, it->enchant_id);
    proto_wr_u8(&w, it->req_class);
    proto_wr_u8(&w, it->stack_count);
    proto_wr_u8(&w, it->sub_id);
    proto_wr_u16(&w, it->level_req);
    proto_wr_i16(&w, it->power);
    for (int a = 0; a < ATTR_COUNT; a++) proto_wr_i16(&w, it->attr_bonus[a]);
    for (int d = 0; d < DMG_TYPE_COUNT; d++) proto_wr_u8(&w, (uint8_t)it->res_bonus[d]);
    proto_wr_u32(&w, it->gold_value);
    proto_wr_str(&w, it->name, 39u);
    *pos += w.pos;
}

bool rpg_item_read(rpg_item_t *it, const uint8_t *buf, size_t *pos, size_t len) {
    proto_rd_t r;
    proto_rd_init(&r, buf + *pos, (len > *pos) ? (len - *pos) : 0u);
    memset(it, 0, sizeof(*it));
    it->uid         = proto_rd_u64(&r);
    it->kind        = proto_rd_u8(&r);
    it->rarity      = proto_rd_u8(&r);
    it->dmg_type    = proto_rd_u8(&r);
    it->upgrade     = proto_rd_u8(&r);
    it->enchant_id  = proto_rd_u8(&r);
    it->req_class   = proto_rd_u8(&r);
    it->stack_count = proto_rd_u8(&r);
    it->sub_id      = proto_rd_u8(&r);
    it->level_req   = proto_rd_u16(&r);
    it->power       = proto_rd_i16(&r);
    for (int a = 0; a < ATTR_COUNT; a++) it->attr_bonus[a] = proto_rd_i16(&r);
    for (int d = 0; d < DMG_TYPE_COUNT; d++) it->res_bonus[d] = (int8_t)proto_rd_u8(&r);
    it->gold_value  = proto_rd_u32(&r);
    proto_rd_str(&r, it->name, sizeof(it->name));
    *pos += r.pos;
    return !r.underflow;
}

void rpg_sheet_write(const rpg_sheet_t *s, uint8_t *buf, size_t *pos, size_t cap) {
    proto_wr_t w;
    proto_wr_init(&w, buf + *pos, (cap > *pos) ? (cap - *pos) : 0u);
    proto_wr_str(&w, s->name, 23u);
    proto_wr_u64(&w, s->char_uuid);
    proto_wr_u8(&w, s->primary_class);
    proto_wr_u8(&w, s->active_class);
    proto_wr_u16(&w, s->primary_level);
    proto_wr_u32(&w, s->primary_xp);
    proto_wr_u32(&w, s->primary_xp_next);
    proto_wr_u16(&w, s->primary_attr_points);
    for (int a = 0; a < ATTR_COUNT; a++) proto_wr_i16(&w, s->primary_attrs[a]);
    for (int k = 0; k < RPG_CLASS_SKILLS; k++) proto_wr_u8(&w, s->primary_skill_ranks[k]);
    proto_wr_u32(&w, s->gold);
    proto_wr_u32(&w, s->kills);
    proto_wr_u32(&w, s->bosses_slain);
    proto_wr_u8(&w, s->ashen_king_slain ? 1u : 0u);
    proto_wr_u8(&w, s->endgame_tier);
    proto_wr_u8(&w, s->mounted ? 1u : 0u);
    proto_wr_i32(&w, s->hp);
    proto_wr_i32(&w, s->mana);

    uint8_t eq_mask = 0u;
    for (int i = 0; i < EQUIP_SLOT_COUNT; i++) if (s->has_equipped[i]) eq_mask |= (1u << i);
    proto_wr_u8(&w, eq_mask);
    proto_wr_u8(&w, s->inv_count);
    proto_wr_u8(&w, s->quest_count);
    for (uint8_t q = 0u; q < s->quest_count && q < RPG_QUEST_CAP; q++) {
        proto_wr_u8(&w, s->quests[q].id);
        proto_wr_u8(&w, s->quests[q].target_region);
        proto_wr_u8(&w, s->quests[q].completed);
        proto_wr_u8(&w, s->quests[q].claimed);
        proto_wr_u16(&w, s->quests[q].progress);
        proto_wr_u16(&w, s->quests[q].required);
        proto_wr_u32(&w, s->quests[q].reward_gold);
        proto_wr_u32(&w, s->quests[q].reward_xp);
    }
    *pos += w.pos;

    for (int i = 0; i < EQUIP_SLOT_COUNT; i++) {
        if (s->has_equipped[i]) rpg_item_write(&s->equipped[i], buf, pos, cap);
    }
    for (uint8_t i = 0u; i < s->inv_count && i < RPG_INV_CAP; i++) {
        rpg_item_write(&s->inventory[i], buf, pos, cap);
    }
    /* Multiclass extension trailer (safe for forward/backward compatibility) */
    proto_wr_t wt;
    proto_wr_init(&wt, buf + *pos, (cap > *pos) ? (cap - *pos) : 0u);
    proto_wr_u8(&wt, s->unlocked_class_mask);
    proto_wr_u8(&wt, s->hybrid_class);
    for (int c = 0; c < CLASS_COUNT; c++) proto_wr_u16(&wt, s->class_levels[c]);
    *pos += wt.pos;
}

bool rpg_sheet_read(rpg_sheet_t *s, const uint8_t *buf, size_t *pos, size_t len) {
    if (!s || !buf || !pos) return false;
    memset(s, 0, sizeof(*s));
    proto_rd_t r;
    proto_rd_init(&r, buf + *pos, (len > *pos) ? (len - *pos) : 0u);
    proto_rd_str(&r, s->name, sizeof(s->name));
    s->char_uuid           = proto_rd_u64(&r);
    s->primary_class       = proto_rd_u8(&r);
    s->active_class        = proto_rd_u8(&r);
    s->primary_level       = proto_rd_u16(&r);
    s->primary_xp          = proto_rd_u32(&r);
    s->primary_xp_next     = proto_rd_u32(&r);
    s->primary_attr_points = proto_rd_u16(&r);
    for (int a = 0; a < ATTR_COUNT; a++) s->primary_attrs[a] = proto_rd_i16(&r);
    for (int k = 0; k < RPG_CLASS_SKILLS; k++) s->primary_skill_ranks[k] = proto_rd_u8(&r);
    s->gold                = proto_rd_u32(&r);
    s->kills               = proto_rd_u32(&r);
    s->bosses_slain        = proto_rd_u32(&r);
    s->ashen_king_slain    = proto_rd_u8(&r) != 0u;
    s->endgame_tier        = proto_rd_u8(&r);
    s->mounted             = proto_rd_u8(&r) != 0u;
    s->hp                  = proto_rd_i32(&r);
    s->mana                = proto_rd_i32(&r);
    uint8_t eq_mask        = proto_rd_u8(&r);
    s->inv_count           = proto_rd_u8(&r);
    s->quest_count         = proto_rd_u8(&r);
    if (s->inv_count > RPG_INV_CAP) s->inv_count = RPG_INV_CAP;
    if (s->quest_count > RPG_QUEST_CAP) s->quest_count = RPG_QUEST_CAP;
    for (uint8_t q = 0u; q < s->quest_count; q++) {
        s->quests[q].id            = proto_rd_u8(&r);
        s->quests[q].target_region = proto_rd_u8(&r);
        s->quests[q].completed     = proto_rd_u8(&r);
        s->quests[q].claimed       = proto_rd_u8(&r);
        s->quests[q].progress      = proto_rd_u16(&r);
        s->quests[q].required      = proto_rd_u16(&r);
        s->quests[q].reward_gold   = proto_rd_u32(&r);
        s->quests[q].reward_xp     = proto_rd_u32(&r);
    }
    *pos += r.pos;
    if (r.underflow) return false;

    for (int i = 0; i < EQUIP_SLOT_COUNT; i++) {
        if (eq_mask & (1u << i)) {
            if (!rpg_item_read(&s->equipped[i], buf, pos, len)) return false;
            s->has_equipped[i] = true;
        }
    }
    for (uint8_t i = 0u; i < s->inv_count; i++) {
        if (!rpg_item_read(&s->inventory[i], buf, pos, len)) return false;
    }
    /* Initialize multiclass defaults for older saves, then read optional trailer if present */
    if (s->primary_class < CLASS_COUNT) {
        s->unlocked_class_mask = (uint8_t)(1u << s->primary_class);
        s->class_levels[s->primary_class] = s->primary_level ? s->primary_level : 1u;
    }
    s->hybrid_class = 0xFFu;
    if (*pos + 2u + (size_t)CLASS_COUNT * 2u <= len) {
        proto_rd_t rt;
        proto_rd_init(&rt, buf + *pos, len - *pos);
        s->unlocked_class_mask = proto_rd_u8(&rt);
        s->hybrid_class        = proto_rd_u8(&rt);
        for (int c = 0; c < CLASS_COUNT; c++) s->class_levels[c] = proto_rd_u16(&rt);
        if (!rt.underflow) *pos += rt.pos;
    }
    rpg_sheet_recompute(s);
    return true;
}
