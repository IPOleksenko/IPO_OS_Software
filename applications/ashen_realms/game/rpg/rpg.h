#ifndef ASHEN_RPG_H
#define ASHEN_RPG_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "../../engine/util/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CLASS_WARRIOR = 0,
    CLASS_MAGE,
    CLASS_ARCHER,
    CLASS_ROGUE,
    CLASS_NECROMANCER,
    CLASS_PALADIN,
    CLASS_COUNT
} rpg_class_t;

typedef enum {
    ATTR_STR = 0,
    ATTR_AGI,
    ATTR_INT,
    ATTR_VIT,
    ATTR_LUCK,
    ATTR_DEF,
    ATTR_SPD,
    ATTR_CRIT,
    ATTR_COUNT
} rpg_attr_t;

typedef enum {
    DMG_PHYSICAL = 0,
    DMG_FIRE,
    DMG_ICE,
    DMG_POISON,
    DMG_SHADOW,
    DMG_HOLY,
    DMG_TYPE_COUNT
} dmg_type_t;

typedef enum {
    STATUS_POISON = 0,
    STATUS_BLEED,
    STATUS_BURN,
    STATUS_FREEZE,
    STATUS_STUN,
    STATUS_CURSE,
    STATUS_HEAL,
    STATUS_COUNT,
    STATUS_NONE = 255
} status_type_t;

typedef enum {
    RARITY_COMMON = 0,
    RARITY_UNCOMMON,
    RARITY_RARE,
    RARITY_EPIC,
    RARITY_LEGENDARY,
    RARITY_MYTHIC,
    RARITY_ARTIFACT,
    RARITY_COUNT
} item_rarity_t;

typedef enum {
    IKIND_WEAPON = 0,
    IKIND_ARMOR,
    IKIND_HELM,
    IKIND_BOOTS,
    IKIND_RING,
    IKIND_AMULET,
    IKIND_PET,
    IKIND_MOUNT,
    IKIND_CONSUMABLE,
    IKIND_MATERIAL,
    IKIND_KEY_RELIC,
    IKIND_COUNT
} item_kind_t;

typedef enum {
    SLOT_WEAPON = 0,
    SLOT_ARMOR,
    SLOT_HELM,
    SLOT_BOOTS,
    SLOT_RING,
    SLOT_AMULET,
    SLOT_PET,
    SLOT_MOUNT,
    EQUIP_SLOT_COUNT
} equip_slot_t;

typedef enum {
    PET_NONE = 0,
    PET_EMBER_IMP,
    PET_FROST_WISP,
    PET_SHADOW_CROW,
    PET_BONE_HOUND,
    PET_SANCTUM_OWL,
    PET_ASHEN_HATCHLING,
    PET_PHOENIX_CHICK,
    PET_VOID_SERAPH,
    PET_COUNT
} pet_id_t;

typedef enum {
    MOUNT_NONE = 0,
    MOUNT_DUSK_STEED,
    MOUNT_IRON_BOAR,
    MOUNT_BONE_STALLION,
    MOUNT_FROST_SABER,
    MOUNT_ASHEN_DRAKE,
    MOUNT_SHADOW_GRIFFIN,
    MOUNT_SOLAR_PEGASUS,
    MOUNT_COUNT
} mount_id_t;

typedef enum {
    MAT_ASH_SHARD = 0,
    MAT_SHADOW_ESSENCE,
    MAT_DEMON_HORN,
    MAT_FROST_CORE,
    MAT_SUNLIT_DUST,
    MAT_ANCIENT_RUNE,
    MAT_COUNT
} material_id_t;

typedef enum {
    CONS_HP_POTION = 0,
    CONS_GREATER_HP_POTION,
    CONS_MANA_ELIXIR,
    CONS_ANTIDOTE,
    CONS_SCROLL_EMBER,
    CONS_SCROLL_SANCTUARY,
    CONS_WAR_TONIC,
    CONS_OMEGA_ELIXIR,
    CONS_FROST_SCROLL,
    CONS_VORTEX_SCROLL,
    CONS_FORTITUDE_BREW,
    CONS_XP_TOME,
    CONS_COUNT
} consumable_id_t;

#define RPG_CLASS_SKILLS 7
#define RPG_PASSIVE_SLOT 6

typedef enum {
    SKILL_KIND_PRIMARY = 0,
    SKILL_KIND_PROJECTILE,
    SKILL_KIND_AOE_SELF,
    SKILL_KIND_AOE_TARGET,
    SKILL_KIND_BUFF,
    SKILL_KIND_DASH,
    SKILL_KIND_SUMMON,
    SKILL_KIND_CHAIN,
    SKILL_KIND_VORTEX
} skill_shape_t;

typedef struct {
    const char   *id;
    const char   *name_en;
    const char   *desc;
    skill_shape_t shape;
    dmg_type_t    dmg_type;
    status_type_t status_proc;
    float         status_chance;
    float         mana_cost;
    float         cooldown_s;
    float         power_scale;  /* multiplier vs attribute/weapon */
    float         range;
    float         radius;
    bool          is_passive;
    uint32_t      color_rgb;
    char          fx_char;
} rpg_skill_def_t;

typedef struct {
    rpg_class_t   id;
    const char   *name_en;
    const char   *weapon_label;
    char          glyph;
    uint32_t      color_rgb;
    int16_t       base_attrs[ATTR_COUNT];
    int16_t       per_level_attrs[ATTR_COUNT];
    rpg_skill_def_t skills[RPG_CLASS_SKILLS]; /* slot 0..5 active, slot 6 passive aura */
} rpg_class_def_t;

typedef struct {
    uint64_t      uid;          /* globally unique anti-duplication token */
    uint8_t       kind;         /* item_kind_t */
    uint8_t       rarity;       /* item_rarity_t */
    uint8_t       dmg_type;     /* dmg_type_t (for weapons/enchants) */
    uint8_t       upgrade;      /* +0 .. +10 */
    uint8_t       enchant_id;   /* 0=none, 1..6 elemental/vamp/ward */
    uint8_t       req_class;    /* 0xFF = any class */
    uint8_t       stack_count;
    uint8_t       sub_id;       /* material_id / consumable_id / archetype */
    uint16_t      level_req;
    int16_t       power;        /* base weapon damage or armor defense */
    int16_t       attr_bonus[ATTR_COUNT];
    int8_t        res_bonus[DMG_TYPE_COUNT];
    uint32_t      gold_value;
    char          name[40];
} rpg_item_t;

#define RPG_INV_CAP 48
#define RPG_QUEST_CAP 12

typedef struct {
    uint8_t id;
    uint8_t target_region;
    uint8_t completed;
    uint8_t claimed;
    uint16_t progress;
    uint16_t required;
    uint32_t reward_gold;
    uint32_t reward_xp;
} rpg_quest_state_t;

typedef struct {
    char          name[24];
    uint64_t      char_uuid;

    /* Strict Primary-vs-Switch Progression Enforcement */
    uint8_t       primary_class;        /* rpg_class_t */
    uint8_t       active_class;         /* rpg_class_t (if != primary_class, Base Rank-1 & XP locked) */
    uint16_t      primary_level;
    uint32_t      primary_xp;
    uint32_t      primary_xp_next;
    uint16_t      primary_attr_points;
    int16_t       primary_attrs[ATTR_COUNT];
    uint8_t       primary_skill_ranks[RPG_CLASS_SKILLS];

    uint32_t      gold;
    uint32_t      kills;
    uint32_t      bosses_slain;
    bool          ashen_king_slain;
    uint8_t       endgame_tier;
    bool          mounted;
    uint8_t       unlocked_class_mask;
    uint8_t       hybrid_class;         /* secondary multiclass signature (0xFF = none) */
    uint16_t      class_levels[CLASS_COUNT];

    /* Derived active effective combat state */
    int32_t       hp, max_hp;
    int32_t       mana, max_mana;
    int32_t       stamina, max_stamina;
    int16_t       eff_attrs[ATTR_COUNT];
    int16_t       eff_res[DMG_TYPE_COUNT];
    float         skill_cd[RPG_CLASS_SKILLS];

    rpg_item_t    equipped[EQUIP_SLOT_COUNT];
    bool          has_equipped[EQUIP_SLOT_COUNT];
    rpg_item_t    inventory[RPG_INV_CAP];
    uint8_t       inv_count;

    rpg_quest_state_t quests[RPG_QUEST_CAP];
    uint8_t           quest_count;
} rpg_sheet_t;

/* Queries */
const rpg_class_def_t *rpg_get_class_def(rpg_class_t cls);
const char *rpg_rarity_name(item_rarity_t r);
uint32_t    rpg_rarity_color(item_rarity_t r);
const char *rpg_dmg_type_name(dmg_type_t dt);
const char *rpg_status_name(status_type_t st);
const char *rpg_material_name(material_id_t m);
const char *rpg_attr_name(rpg_attr_t a);

/* Character Lifecycle & Strict Class-Switch Enforcement */
void rpg_sheet_init(rpg_sheet_t *s, const char *name, rpg_class_t primary_cls, uint64_t seed);
void rpg_sheet_recompute(rpg_sheet_t *s);
bool rpg_sheet_is_xp_locked(const rpg_sheet_t *s);
bool rpg_sheet_switch_class(rpg_sheet_t *s, rpg_class_t new_cls);
bool rpg_sheet_reprofile_class(rpg_sheet_t *s, rpg_class_t new_cls, bool grant_kit);
bool rpg_sheet_respec_attrs(rpg_sheet_t *s);
bool rpg_sheet_alloc_attr(rpg_sheet_t *s, rpg_attr_t attr);
bool rpg_sheet_upgrade_skill(rpg_sheet_t *s, int slot);
bool rpg_sheet_grant_xp(rpg_sheet_t *s, uint32_t xp, bool *out_leveled_up);

/* Item Generation, Loot, Crafting, Enchanting, Upgrades & Economy */
rpg_item_t rpg_generate_loot(ashen_rng_t *rng, int area_level, float luck_bonus, bool guarantee_rare, bool force_artifact);
rpg_item_t rpg_make_unique_relic(int tier, ashen_rng_t *rng);
rpg_item_t rpg_make_starter_weapon(rpg_class_t cls, ashen_rng_t *rng);
rpg_item_t rpg_make_pet(pet_id_t pid, item_rarity_t rarity, ashen_rng_t *rng);
rpg_item_t rpg_make_mount(mount_id_t mid, item_rarity_t rarity, ashen_rng_t *rng);
rpg_item_t rpg_make_consumable(consumable_id_t cid, uint8_t count);
rpg_item_t rpg_make_material(material_id_t mid, uint8_t count);
const char *rpg_pet_name(pet_id_t pid);
uint32_t    rpg_pet_color(pet_id_t pid);
char        rpg_pet_glyph(pet_id_t pid, uint32_t anim_frame);
const char *rpg_mount_name(mount_id_t mid);
uint32_t    rpg_mount_color(mount_id_t mid);
float       rpg_mount_speed_mul(mount_id_t mid);

bool rpg_inv_add(rpg_sheet_t *s, const rpg_item_t *item);
bool rpg_inv_remove(rpg_sheet_t *s, int inv_idx, uint8_t count);
int  rpg_inv_count_material(const rpg_sheet_t *s, material_id_t mid);
bool rpg_inv_consume_material(rpg_sheet_t *s, material_id_t mid, uint8_t count);

bool rpg_equip_from_inv(rpg_sheet_t *s, int inv_idx);
bool rpg_unequip_to_inv(rpg_sheet_t *s, equip_slot_t slot);
bool rpg_use_consumable(rpg_sheet_t *s, int inv_idx, uint8_t *out_cure_poison, bool *out_aoe_scroll);

bool rpg_upgrade_item(rpg_sheet_t *s, int inv_idx, char *out_msg, size_t cap);
bool rpg_enchant_item(rpg_sheet_t *s, int inv_idx, dmg_type_t elem, char *out_msg, size_t cap);
bool rpg_craft_recipe(rpg_sheet_t *s, int recipe_id, ashen_rng_t *rng, char *out_msg, size_t cap);
int  rpg_get_recipe_count(void);
void rpg_get_recipe_desc(int recipe_id, char *buf, size_t cap);

/* Serialization */
void rpg_item_write(const rpg_item_t *it, uint8_t *buf, size_t *pos, size_t cap);
bool rpg_item_read(rpg_item_t *it, const uint8_t *buf, size_t *pos, size_t len);
void rpg_sheet_write(const rpg_sheet_t *s, uint8_t *buf, size_t *pos, size_t cap);
bool rpg_sheet_read(rpg_sheet_t *s, const uint8_t *buf, size_t *pos, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_RPG_H */
