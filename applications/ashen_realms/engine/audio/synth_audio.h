#ifndef ASHEN_SYNTH_AUDIO_H
#define ASHEN_SYNTH_AUDIO_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SFX_NONE = 0,
    SFX_UI_CLICK,
    SFX_UI_OPEN,
    SFX_SWORD_SWING,
    SFX_ARROW_SHOT,
    SFX_FIRE_SPELL,
    SFX_ICE_SPELL,
    SFX_SHADOW_CURSE,
    SFX_HOLY_SMITE,
    SFX_HIT_ENEMY,
    SFX_PLAYER_HURT,
    SFX_DODGE_DASH,
    SFX_PICKUP_LOOT,
    SFX_EQUIP,
    SFX_POTION_HEAL,
    SFX_LEVEL_UP,
    SFX_TRAP_TRIGGER,
    SFX_PORTAL,
    SFX_BOSS_ROAR,
    SFX_VICTORY
} ashen_sfx_id_t;

bool synth_audio_init(void);
void synth_audio_shutdown(void);
void synth_audio_set_enabled(bool enabled);
void synth_audio_set_volume(float sfx_vol, float ambient_vol);
void synth_audio_set_biome_mood(int region_id, bool in_boss_fight);
void synth_audio_play(ashen_sfx_id_t sfx, float gain);
void synth_audio_update(uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_SYNTH_AUDIO_H */
