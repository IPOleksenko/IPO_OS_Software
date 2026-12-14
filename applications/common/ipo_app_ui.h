#ifndef IPO_APP_UI_H
#define IPO_APP_UI_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <wm.h>
#include <ipo/audio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Unified key codes normalized from IPO_OS PS/2 & WM_EVENT_KEY_EXT */
enum {
    UIK_NONE = 0,
    UIK_ESC, UIK_ENTER, UIK_TAB, UIK_BKSP, UIK_SPACE, UIK_DEL,
    UIK_LEFT, UIK_RIGHT, UIK_UP, UIK_DOWN, UIK_HOME, UIK_END,
    UIK_PGUP, UIK_PGDN,
    UIK_F1, UIK_F2, UIK_F5, UIK_F11
};

typedef enum {
    UIEV_NONE = 0,
    UIEV_QUIT,
    UIEV_KEY_DOWN,
    UIEV_KEY_UP,
    UIEV_MOUSE_MOVE,
    UIEV_MOUSE_DOWN,
    UIEV_MOUSE_UP,
    UIEV_MOUSE_WHEEL,
    UIEV_RESIZE
} ui_ev_type_t;

typedef struct {
    ui_ev_type_t type;
    int          key;      /* UIK_* or 0 */
    char         ch;       /* Printable ASCII (or 0) */
    bool         ctrl, shift, alt;
    int          x, y;     /* Window-local client coords */
    int          button;   /* 1=left, 2=right, 3=middle */
    int          dz;       /* Wheel delta */
} ui_event_t;

/* Shared dark studio palette (consistent with Slate Shell) */
#define UIC_BG          0xFF12161Eu
#define UIC_PANEL       0xFF19202Bu
#define UIC_TOOLBAR     0xFF202938u
#define UIC_BORDER      0xFF334155u
#define UIC_BTN         0xFF263244u
#define UIC_BTN_HOV     0xFF314158u
#define UIC_ACCENT      0xFF2F7CF6u
#define UIC_ACCENT_HI   0xFF60A5FAu
#define UIC_GREEN       0xFF34D399u
#define UIC_AMBER       0xFFFBBF24u
#define UIC_RED         0xFFF87171u
#define UIC_TEXT        0xFFF1F5F9u
#define UIC_TEXT_DIM    0xFF94A3B8u
#define UIC_TEXT_MUTED  0xFF64748Bu
#define UIC_CANVAS_BG   0xFF0B0E14u

typedef struct {
    wm_window_t *win;
    uint32_t    *fb;       /* XRGB8888 client surface (w * h) */
    uint32_t    *prev_fb;  /* Previous frame copy for dirty-rect blit */
    int          w, h;
    bool         running;
    bool         direct_gfx;
    bool         ctrl, shift, alt;
    int          mx, my;
    uint32_t     mbtns;
    uint32_t     last_click_ms;
    int          last_click_x, last_click_y;
    bool         saw_ext_key;
    bool         e0_latch;
    /* FPS tracker */
    uint32_t     fps_window_ms;
    uint32_t     fps_frames;
    uint32_t     fps_val;
    bool         force_full_blit;
} ipo_app_win_t;

/* Window lifecycle & fast presentation */
ipo_app_win_t *ui_win_create(const char *title, int pref_w, int pref_h);
void           ui_win_destroy(ipo_app_win_t *app);
int            ui_win_poll(ipo_app_win_t *app, ui_event_t *out, int max_ev);
void           ui_win_present(ipo_app_win_t *app);
void           ui_win_toggle_fullscreen(ipo_app_win_t *app);
bool           ui_is_double_click(ipo_app_win_t *app, int x, int y);
uint32_t       ui_millis(void);
void           ui_yield(void);

/* Crisp 8x16 UTF-8 (ASCII + Russian Cyrillic) font & 2D drawing primitives */
void ui_rect_clip(uint32_t *fb, int fw, int fh, int x, int y, int w, int h, uint32_t col,
                  int cx0, int cy0, int cx1, int cy1);
void ui_rect(ipo_app_win_t *a, int x, int y, int w, int h, uint32_t col);
void ui_frame(ipo_app_win_t *a, int x, int y, int w, int h, uint32_t fill, uint32_t border);
void ui_text_clip(uint32_t *fb, int fw, int fh, int x, int y, const char *utf8,
                  uint32_t col, int scale, int cx0, int cy0, int cx1, int cy1);
void ui_text(ipo_app_win_t *a, int x, int y, const char *utf8, uint32_t col);
void ui_text_maxw(ipo_app_win_t *a, int x, int y, int max_w, const char *utf8, uint32_t col);
int  ui_text_cols(const char *utf8);
bool ui_in_rect(int px, int py, int x, int y, int w, int h);
bool ui_draw_btn(ipo_app_win_t *a, int x, int y, int w, int h, const char *label,
                 bool active, bool accent_style);
void ui_draw_slider(ipo_app_win_t *a, int x, int y, int w, int h,
                    float frac, uint32_t fill_col, const char *label);
void ui_draw_checker(ipo_app_win_t *a, int x, int y, int w, int h, int cell_px);

/* Fast inline alpha blending (src RGBA8 over dst XRGB8) */
static inline uint32_t ui_blend_over(uint32_t bg, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
    if (sa == 0u) return bg;
    if (sa == 255u) return 0xFF000000u | ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | sb;
    uint32_t br = (bg >> 16) & 0xFFu;
    uint32_t bg_c = (bg >> 8) & 0xFFu;
    uint32_t bb = bg & 0xFFu;
    uint32_t inv = 255u - (uint32_t)sa;
    uint32_t r = ((uint32_t)sr * sa + br * inv + 127u) / 255u;
    uint32_t g = ((uint32_t)sg * sa + bg_c * inv + 127u) / 255u;
    uint32_t b = ((uint32_t)sb * sa + bb * inv + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

/* Dynamic IPO_FS File Open / Save Modal Dialog (unlimited path/name length) */
typedef struct {
    char     *name;
    bool      is_dir;
    uint32_t  size;
} ui_fent_t;

typedef struct {
    bool       open;
    bool       save_mode;
    char      *cwd;
    char      *exts;       /* Pipe/comma lowercase list e.g. ".png|.jpg|.bmp" or "" for all */
    char      *fname;
    int        fname_len;
    int        fname_cap;
    bool       fname_focus;
    ui_fent_t *items;
    int        count;
    int        cap;
    int        sel;
    int        scroll;
    uint32_t   last_clk_ms;
    int        last_clk_idx;
    bool       accepted;
    char      *result_path;
} ui_file_dlg_t;

void ui_fdlg_open(ui_file_dlg_t *d, bool save_mode, const char *start_dir,
                  const char *default_name, const char *ext_filter);
void ui_fdlg_free(ui_file_dlg_t *d);
void ui_fdlg_draw(ipo_app_win_t *a, const ui_file_dlg_t *d);
bool ui_fdlg_event(ipo_app_win_t *a, ui_file_dlg_t *d, const ui_event_t *ev);

/* Localization engine reading /system/config/desktop.cfg & /system/locale/<code >.lng */
void        ui_loc_load(void);
void        ui_loc_free(void);
const char *ui_tr(const char *key, const char *en_fallback);
#define UI_TR(k, fb) ui_tr((k), (fb))

/* Safe string & dynamic path helpers */
void        ui_strlcpy(char *dst, const char *src, size_t cap);
char       *ui_strdup(const char *src);
bool        ui_str_set(char **dst, const char *src);
char       *ui_path_join(const char *dir, const char *name);
const char *ui_path_basename(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* IPO_APP_UI_H */
