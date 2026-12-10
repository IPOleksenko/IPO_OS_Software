#include "combat.h"
#include <string.h>

combat_hit_result_t combat_resolve_hit(
    ashen_rng_t *rng,
    float base_power,
    dmg_type_t dmg_type,
    int crit_chance_pct,
    int dodge_chance_pct,
    bool defender_blocking,
    int defender_def,
    const int16_t defender_res[DMG_TYPE_COUNT],
    const combat_statuses_t *attacker_st,
    const combat_statuses_t *defender_st) {

    combat_hit_result_t out;
    memset(&out, 0, sizeof(out));
    if (base_power < 1.0f) base_power = 1.0f;

    /* Dodge check */
    int eff_dodge = ASHEN_CLAMP(dodge_chance_pct, 0, 55);
    if (defender_st && defender_st->timer[STATUS_FREEZE] > 0.0f) eff_dodge /= 2;
    if (defender_st && combat_status_is_stunned(defender_st)) eff_dodge = 0;
    if (rng && ashen_rng_range_i32(rng, 1, 100) <= eff_dodge) {
        out.was_dodged = true;
        return out;
    }

    float dmg = base_power;
    if (rng) {
        dmg *= (0.90f + ashen_rng_float01(rng) * 0.20f);
    }

    /* Curse on attacker weakens outgoing damage */
    if (attacker_st && attacker_st->timer[STATUS_CURSE] > 0.0f) {
        dmg *= 0.78f;
    }

    /* Crit check */
    int eff_crit = ASHEN_CLAMP(crit_chance_pct, 2, 70);
    if (rng && ashen_rng_range_i32(rng, 1, 100) <= eff_crit) {
        out.was_crit = true;
        dmg *= 1.65f;
    }

    /* Armor defense (applies 100% to Physical, 40% to elemental) */
    float armor_factor = (dmg_type == DMG_PHYSICAL) ? 0.55f : 0.22f;
    float mitigated = dmg - (float)defender_def * armor_factor;
    if (mitigated < dmg * 0.20f) mitigated = dmg * 0.20f;
    dmg = mitigated;

    /* Blocking reduces damage by 55% */
    if (defender_blocking && !(defender_st && combat_status_is_stunned(defender_st))) {
        out.was_blocked = true;
        dmg *= 0.45f;
    }

    /* Elemental Vulnerability (-100..+85) & Resistance (+%) */
    int res = (defender_res && (int)dmg_type >= 0 && (int)dmg_type < DMG_TYPE_COUNT) ? defender_res[dmg_type] : 0;
    res = ASHEN_CLAMP(res, -100, 85);
    float mul = 1.0f - ((float)res / 100.0f);
    if (mul > 1.15f) out.was_vulnerable = true;
    if (mul < 0.85f) out.was_resisted = true;
    dmg *= mul;

    /* Curse on defender increases incoming damage by +20% */
    if (defender_st && defender_st->timer[STATUS_CURSE] > 0.0f) {
        dmg *= 1.20f;
    }

    out.raw_dmg = (int32_t)base_power;
    out.final_dmg = ASHEN_MAX(1, (int32_t)(dmg + 0.5f));
    return out;
}

void combat_apply_status(combat_statuses_t *st, status_type_t type, float dur_s, float dps, uint32_t src_id) {
    if (!st || type == STATUS_NONE || (int)type < 0 || (int)type >= STATUS_COUNT) return;
    if (dur_s > st->timer[type]) st->timer[type] = dur_s;
    if (dps > st->dps[type] || st->dps[type] <= 0.0f) st->dps[type] = dps;
    st->applier_id[type] = src_id;
}

void combat_clear_negative_statuses(combat_statuses_t *st) {
    if (!st) return;
    for (int i = 0; i < STATUS_COUNT; i++) {
        if (i == STATUS_HEAL) continue;
        st->timer[i] = 0.0f;
        st->dps[i] = 0.0f;
    }
}

int32_t combat_tick_statuses(combat_statuses_t *st, float dt, bool is_moving,
                             int16_t res_poison, int16_t res_fire) {
    if (!st || dt <= 0.0f) return 0;
    float net = 0.0f;
    for (int i = 0; i < STATUS_COUNT; i++) {
        if (st->timer[i] <= 0.0f) continue;
        float slice = ASHEN_MIN(dt, st->timer[i]);
        st->timer[i] -= dt;
        if (st->timer[i] < 0.0f) st->timer[i] = 0.0f;

        if (i == STATUS_HEAL) {
            net += st->dps[i] * slice;
        } else if (i == STATUS_POISON) {
            float m = 1.0f - (float)ASHEN_CLAMP((int)res_poison, -100, 85) / 100.0f;
            net -= st->dps[i] * slice * m;
        } else if (i == STATUS_BURN) {
            float m = 1.0f - (float)ASHEN_CLAMP((int)res_fire, -100, 85) / 100.0f;
            net -= st->dps[i] * slice * m;
        } else if (i == STATUS_BLEED) {
            float move_mul = is_moving ? 1.50f : 1.0f;
            net -= st->dps[i] * slice * move_mul;
        }
    }
    return (int32_t)net;
}

float combat_status_speed_mul(const combat_statuses_t *st) {
    if (!st) return 1.0f;
    if (st->timer[STATUS_STUN] > 0.0f) return 0.0f;
    if (st->timer[STATUS_FREEZE] > 0.0f) return 0.45f;
    return 1.0f;
}

bool combat_status_is_stunned(const combat_statuses_t *st) {
    return st && st->timer[STATUS_STUN] > 0.0f;
}
