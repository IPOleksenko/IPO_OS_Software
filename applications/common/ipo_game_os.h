#ifndef IPO_GAME_OS_H
#define IPO_GAME_OS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IPO_GAME_AUDIO_FREQ 22050u

typedef enum {
    IPO_GEV_NONE = 0,
    IPO_GEV_QUIT,
    IPO_GEV_KEY_DOWN,
    IPO_GEV_KEY_UP,
    IPO_GEV_MOUSE_MOVE,
    IPO_GEV_MOUSE_DOWN,
    IPO_GEV_MOUSE_UP,
    IPO_GEV_MOUSE_WHEEL
} ipo_gev_type_t;

enum {
    IPO_MBTN_LEFT   = 1,
    IPO_MBTN_RIGHT  = 2,
    IPO_MBTN_MIDDLE = 3
};

typedef struct {
    ipo_gev_type_t type;
    uint8_t scancode;
    bool e0;
    char ascii;
    int x, y;
    int button;
    int dz;
} ipo_game_event_t;

typedef struct ipo_game_ctx ipo_game_ctx_t;

ipo_game_ctx_t *ipo_game_init(const char *title, int req_w, int req_h,
                              bool show_cursor, bool enable_audio);
void ipo_game_shutdown(ipo_game_ctx_t *ctx);

void ipo_game_get_size(const ipo_game_ctx_t *ctx, int *out_w, int *out_h);
void ipo_game_get_mouse(const ipo_game_ctx_t *ctx, int *out_x, int *out_y, uint32_t *out_btns);
bool ipo_game_needs_sw_cursor(const ipo_game_ctx_t *ctx);
bool ipo_game_should_quit(const ipo_game_ctx_t *ctx);
void ipo_game_request_quit(ipo_game_ctx_t *ctx);

int  ipo_game_poll_events(ipo_game_ctx_t *ctx, ipo_game_event_t *out, int max_ev);
void ipo_game_present_xrgb32(ipo_game_ctx_t *ctx, const uint32_t *fb);

uint32_t ipo_game_millis(void);
void     ipo_game_yield(void);

/* Audio helpers */
void ipo_game_audio_submit_pcm(ipo_game_ctx_t *ctx, const int16_t *pcm, int count);
void ipo_game_audio_tone(ipo_game_ctx_t *ctx, int freq_hz, int duration_ms, int volume_pct);
void ipo_game_audio_pump(ipo_game_ctx_t *ctx);

#ifdef __cplusplus
}
#endif

#endif /* IPO_GAME_OS_H */
