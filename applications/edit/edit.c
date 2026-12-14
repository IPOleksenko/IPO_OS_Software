/**
 * edit - Vim-like Full-Screen Modal Text Editor for IPO_OS
 *
 * Features:
 *  - Modes: NORMAL, INSERT, COMMAND (:)
 *  - Full 80x25 screen visual editing with line numbers and '~' for empty lines
 *  - Free cursor navigation (arrows, hjkl, Home/End, PgUp/PgDn, w, b, 0, $, gg, G)
 *  - Insert mode (i, I, a, A, o, O) with full character insertion, backspace, enter, tab
 *  - Delete commands (x, dd, D), join (J), undo (u)
 *  - Command mode (:w, :q, :wq, :q!, :help)
 *  - Smooth horizontal and vertical viewport scrolling
 *  - Double-buffered flicker-free VGA rendering
 *  - Restores original terminal screen on exit
 */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syscall.h>
#include <vga.h>
#include <vga_gfx.h>
#include <wm.h>
#include <ioport.h>
#include <memory/kmalloc.h>
#include <file_system/ipo_fs.h>
#include <driver/input/keyboard.h>
#include <driver/input/keymap/keymap.h>
#include <system/timer.h>
#include <system/state.h>
#include <kernel/process.h>

#define VIEW_ROWS ((int)VGA_HEIGHT - 1)
#define GUTTER_WIDTH 5
#define TEXT_COLS ((int)VGA_WIDTH - GUTTER_WIDTH)

/* Editor modes */
typedef enum {
    MODE_NORMAL = 0,
    MODE_INSERT,
    MODE_COMMAND
} editor_mode_t;

/* Scancodes */
#define SC_ESC        0x01
#define SC_BACKSPACE  0x0E
#define SC_TAB        0x0F
#define SC_ENTER      0x1C
#define SC_ARROW_UP   0x48
#define SC_ARROW_DOWN 0x50
#define SC_ARROW_LEFT 0x4B
#define SC_ARROW_RIGHT 0x4D
#define SC_PAGE_UP    0x49
#define SC_PAGE_DOWN  0x51
#define SC_HOME       0x47
#define SC_END        0x4F
#define SC_DELETE     0x53

/* Editor state - Dynamic Self-Expanding Buffer (Unlimited lines, Unlimited line lengths) */
static char **lines = NULL;
static size_t *line_caps = NULL;
static int line_count = 0;
static int line_capacity = 0;
static char *current_file = NULL;
static size_t current_file_cap = 0;
static bool is_modified = false;
static bool show_line_numbers = true;
static bool show_help_screen = false;
static editor_mode_t mode = MODE_NORMAL;

/* Cursor and viewport */
static int cur_line = 0;   /* 0 .. line_count - 1 */
static int cur_col = 0;    /* 0 .. strlen(lines[cur_line]) */
static int row_offset = 0; /* line at top of viewport */
static int col_offset = 0; /* column at left of text area */

/* Command mode and status buffers (dynamically sized, no fixed length limit) */
static char *cmd_buf = NULL;
static size_t cmd_cap = 0;
static int cmd_len = 0;
static char *status_msg = NULL;
static size_t status_msg_cap = 0;
static uint32_t status_timer = 0;

static bool strbuf_ensure(char **buf, size_t *cap, size_t needed) {
    if (*buf && *cap >= needed) return true;
    size_t new_cap = (*cap == 0) ? 128 : *cap;
    while (new_cap < needed) {
        if (new_cap > ((size_t)-1) / 2) {
            new_cap = needed;
            break;
        }
        new_cap *= 2;
    }
    char *nb = (char *)krealloc(*buf, new_cap);
    if (!nb) return false;
    if (*buf == NULL && new_cap > 0) nb[0] = '\0';
    *buf = nb;
    *cap = new_cap;
    return true;
}

static const char *get_current_file(void) {
    return current_file ? current_file : "";
}

static bool has_current_file(void) {
    return current_file != NULL && current_file[0] != '\0';
}

static bool set_current_file(const char *s, size_t len) {
    if (!strbuf_ensure(&current_file, &current_file_cap, len + 1)) return false;
    if (s && len > 0) memcpy(current_file, s, len);
    current_file[len] = '\0';
    return true;
}

static void set_status_msg(const char *fmt, ...) {
    if (!strbuf_ensure(&status_msg, &status_msg_cap, 128)) return;
    va_list ap;
    va_start(ap, fmt);
    int need = vsnprintf(status_msg, status_msg_cap, fmt, ap);
    va_end(ap);
    if (need >= 0 && (size_t)need >= status_msg_cap) {
        if (strbuf_ensure(&status_msg, &status_msg_cap, (size_t)need + 1)) {
            va_start(ap, fmt);
            vsnprintf(status_msg, status_msg_cap, fmt, ap);
            va_end(ap);
        }
    }
}

static void clear_status_msg(void) {
    if (status_msg) status_msg[0] = '\0';
}

static bool has_status_msg(void) {
    return status_msg != NULL && status_msg[0] != '\0';
}

static void reset_cmd_buf(void) {
    cmd_len = 0;
    if (strbuf_ensure(&cmd_buf, &cmd_cap, 1)) cmd_buf[0] = '\0';
}

static void append_cmd_str(const char *s) {
    if (!s || !*s) return;
    size_t slen = strlen(s);
    if (!strbuf_ensure(&cmd_buf, &cmd_cap, (size_t)cmd_len + slen + 1)) return;
    memcpy(cmd_buf + cmd_len, s, slen + 1);
    cmd_len += (int)slen;
}

/* Undo single step - Dynamic Self-Expanding Buffer */
static char **undo_lines = NULL;
static size_t *undo_line_caps = NULL;
static int undo_count = 0;
static int undo_capacity = 0;
static int undo_cur_line = 0;
static int undo_cur_col = 0;
static bool can_undo = false;

/* Screen preservation & double-buffering */
static uint16_t *saved_screen = NULL;
static uint16_t saved_cursor = 0;
static uint16_t *back_buffer = NULL;
static size_t vga_screen_cells = 0;
static size_t vga_screen_bytes = 0;
static wm_window_t *s_wm_win = NULL;
static bool s_wm_shift = false;
static bool s_wm_ctrl = false;
static bool s_wm_close_req = false;
static int  s_wm_cw = 8;
static int  s_wm_ch = 16;

static inline bool edit_shift_pressed(void) {
    return s_wm_win ? s_wm_shift : keyboard_is_shift_pressed();
}

static inline bool edit_ctrl_pressed(void) {
    return s_wm_win ? s_wm_ctrl : keyboard_is_ctrl_pressed();
}

static void edit_present_wm(int cur_pos, bool show_cur) {
    if (!s_wm_win || !s_wm_win->framebuf || !back_buffer) return;
    uint16_t gw = vga_get_width();
    uint16_t gh = vga_get_height();
    uint8_t *fb = s_wm_win->framebuf;
    int bw = (int)s_wm_win->w;
    int bh = (int)s_wm_win->h;
    int cw = s_wm_cw, ch = s_wm_ch;
    for (int r = 0; r < (int)gh; r++) {
        int py0 = r * ch;
        if (py0 >= bh) break;
        for (int c = 0; c < (int)gw; c++) {
            int px0 = c * cw;
            if (px0 >= bw) break;
            int idx = r * (int)gw + c;
            uint16_t ent = back_buffer[idx];
            uint8_t ch_code = (uint8_t)(ent & 0xFFu);
            uint8_t fg = (uint8_t)((ent >> 8) & 0x0Fu);
            uint8_t bg = (uint8_t)((ent >> 12) & 0x0Fu);
            if (show_cur && idx == cur_pos) {
                uint8_t tmp = fg; fg = bg; bg = (tmp == fg) ? 7u : tmp;
            }
            const uint8_t *gl = vga_font_get_cached_glyph(ch_code);
            if (!gl) gl = vga_default_font_get_glyph(ch_code);
            if (gl && cw == 8 && ch <= 16) {
                for (int gy = 0; gy < ch && py0 + gy < bh; gy++) {
                    uint8_t bits = gl[(gy * 16) / ch];
                    uint8_t *rowp = fb + (size_t)(py0 + gy) * (size_t)bw + (size_t)px0;
                    for (int gx = 0; gx < 8 && px0 + gx < bw; gx++) {
                        rowp[gx] = (bits & (0x80u >> gx)) ? fg : bg;
                    }
                }
            } else {
                wm_buf_draw_char_bg(fb, (uint16_t)bw, (uint16_t)bh, px0, py0, (char)ch_code, fg, bg);
            }
        }
    }
    wm_invalidate(s_wm_win);
}

static uint8_t edit_wait_scancode(void) {
    if (!s_wm_win) {
        return keyboard_wait_scancode();
    }
    wm_event_t wev;
    for (;;) {
        if (system_is_interrupted() || !wm_session_active() || !wm_is_window_valid(s_wm_win)) {
            s_wm_close_req = true;
            return 0u;
        }
        while (wm_poll_event(s_wm_win, &wev)) {
            if (wev.type == WM_EVENT_CLOSE) {
                s_wm_close_req = true;
                return 0u;
            }
            if (wev.type == WM_EVENT_FOCUS_OUT) {
                s_wm_shift = false;
                s_wm_ctrl = false;
                continue;
            }
            if (wev.type == WM_EVENT_KEY_DOWN || wev.type == WM_EVENT_KEY_UP) {
                uint8_t sc = (uint8_t)(wev.data & 0xFFu);
                if (sc == 0xE0u || sc == 0xE1u) continue;
                bool brk = (wev.type == WM_EVENT_KEY_UP) || ((sc & 0x80u) != 0u);
                uint8_t mk = sc & 0x7Fu;
                if (mk == 0x2Au || mk == 0x36u) s_wm_shift = !brk;
                if (mk == 0x1Du) s_wm_ctrl = !brk;
                update_hot_key_state(brk ? (uint8_t)(mk | 0x80u) : mk);
                return brk ? (uint8_t)(mk | 0x80u) : mk;
            }
        }
        ipo_syscall(IPO_SYSCALL_PROCESS_YIELD, 0u, NULL);
    }
}

/* Pending normal command state (e.g. 'd' for 'dd', 'g' for 'gg') */
static char pending_op = '\0';

static void ensure_line_capacity(int line_idx, size_t needed_len) {
    if (line_idx < 0) return;
    if (line_idx >= line_capacity) {
        int new_cap = (line_capacity == 0) ? 16 : line_capacity * 2;
        if (new_cap <= line_idx) new_cap = line_idx + 16;
        lines = krealloc(lines, (size_t)new_cap * sizeof(char *));
        line_caps = krealloc(line_caps, (size_t)new_cap * sizeof(size_t));
        for (int i = line_capacity; i < new_cap; i++) {
            lines[i] = NULL;
            line_caps[i] = 0;
        }
        line_capacity = new_cap;
    }

    if (needed_len + 1 > line_caps[line_idx] || lines[line_idx] == NULL) {
        size_t new_cap = (line_caps[line_idx] == 0) ? 32 : line_caps[line_idx] * 2;
        if (new_cap <= needed_len + 1) new_cap = needed_len + 32;
        lines[line_idx] = krealloc(lines[line_idx], new_cap);
        if (line_caps[line_idx] == 0 && lines[line_idx] != NULL) {
            lines[line_idx][0] = '\0';
        }
        line_caps[line_idx] = new_cap;
    }
}

static void ensure_undo_line_capacity(int line_idx, size_t needed_len) {
    if (line_idx < 0) return;
    if (line_idx >= undo_capacity) {
        int new_cap = (undo_capacity == 0) ? 16 : undo_capacity * 2;
        if (new_cap <= line_idx) new_cap = line_idx + 16;
        undo_lines = krealloc(undo_lines, (size_t)new_cap * sizeof(char *));
        undo_line_caps = krealloc(undo_line_caps, (size_t)new_cap * sizeof(size_t));
        for (int i = undo_capacity; i < new_cap; i++) {
            undo_lines[i] = NULL;
            undo_line_caps[i] = 0;
        }
        undo_capacity = new_cap;
    }

    if (needed_len + 1 > undo_line_caps[line_idx] || undo_lines[line_idx] == NULL) {
        size_t new_cap = (undo_line_caps[line_idx] == 0) ? 32 : undo_line_caps[line_idx] * 2;
        if (new_cap <= needed_len + 1) new_cap = needed_len + 32;
        undo_lines[line_idx] = krealloc(undo_lines[line_idx], new_cap);
        if (undo_line_caps[line_idx] == 0 && undo_lines[line_idx] != NULL) {
            undo_lines[line_idx][0] = '\0';
        }
        undo_line_caps[line_idx] = new_cap;
    }
}

static void buffer_clear(void) {
    if (lines) {
        for (int i = 0; i < line_capacity; i++) {
            if (lines[i]) {
                kfree(lines[i]);
                lines[i] = NULL;
            }
            line_caps[i] = 0;
        }
    }
    line_count = 0;
}

static void undo_clear(void) {
    if (undo_lines) {
        for (int i = 0; i < undo_capacity; i++) {
            if (undo_lines[i]) {
                kfree(undo_lines[i]);
                undo_lines[i] = NULL;
            }
            undo_line_caps[i] = 0;
        }
    }
    undo_count = 0;
    can_undo = false;
}

static void buffer_init(void) {
    buffer_clear();
    ensure_line_capacity(0, 0);
    if (lines && lines[0]) lines[0][0] = '\0';
    line_count = 1;
    cur_line = 0;
    cur_col = 0;
    row_offset = 0;
    col_offset = 0;
}

static void save_undo_state(void) {
    for (int i = 0; i < line_count; i++) {
        size_t len = (lines && lines[i]) ? strlen(lines[i]) : 0;
        ensure_undo_line_capacity(i, len);
        if (lines && lines[i]) {
            memcpy(undo_lines[i], lines[i], len + 1);
        } else if (undo_lines && undo_lines[i]) {
            undo_lines[i][0] = '\0';
        }
    }
    undo_count = line_count;
    undo_cur_line = cur_line;
    undo_cur_col = cur_col;
    can_undo = true;
}

static void restore_undo_state(void) {
    if (!can_undo) {
        set_status_msg("Already at oldest change");
        return;
    }

    char **tmp_lines = lines;
    size_t *tmp_caps = line_caps;
    int tmp_count = line_count;
    int tmp_cap = line_capacity;
    int tmp_cur_line = cur_line;
    int tmp_cur_col = cur_col;

    lines = undo_lines;
    line_caps = undo_line_caps;
    line_count = undo_count;
    line_capacity = undo_capacity;
    cur_line = undo_cur_line;
    cur_col = undo_cur_col;

    undo_lines = tmp_lines;
    undo_line_caps = tmp_caps;
    undo_count = tmp_count;
    undo_capacity = tmp_cap;
    undo_cur_line = tmp_cur_line;
    undo_cur_col = tmp_cur_col;

    if (cur_line >= line_count) cur_line = (line_count > 0) ? line_count - 1 : 0;
    if (lines && lines[cur_line]) {
        int clen = (int)strlen(lines[cur_line]);
        if (cur_col > clen) cur_col = clen;
    } else {
        cur_col = 0;
    }

    is_modified = true;
    set_status_msg("1 change undone");
}

/* File operations */
static bool load_file(const char *path) {
    buffer_clear();
    undo_clear();
    is_modified = false;
    can_undo = false;

    struct ipo_inode st;
    if (ipo_stat(path, &st) != 0) {
        /* New file */
        buffer_init();
        set_status_msg("\"%s\" [New File]", path);
        return true;
    }

    if ((st.mode & IPO_INODE_TYPE_DIR) != 0) {
        set_status_msg("Error: \"%s\" is a directory", path);
        buffer_init();
        return false;
    }

    if (st.size == 0) {
        buffer_init();
        set_status_msg("\"%s\" [Empty File]", path);
        return true;
    }

    int fd = ipo_open(path);
    if (fd < 0) {
        set_status_msg("Error: Cannot open \"%s\"", path);
        buffer_init();
        return false;
    }

    char *buf = kmalloc((size_t)st.size + 2);
    if (!buf) {
        ipo_close(fd);
        set_status_msg("Error: Out of memory");
        buffer_init();
        return false;
    }

    int rd = ipo_read(fd, buf, (uint32_t)st.size, 0);
    ipo_close(fd);

    if (rd < 0) {
        kfree(buf);
        set_status_msg("Error reading \"%s\"", path);
        buffer_init();
        return false;
    }

    buf[rd] = '\0';

    /* Parse lines dynamically with NO limits on line_count or line_length */
    int l_idx = 0;
    size_t c_idx = 0;
    ensure_line_capacity(0, 0);

    for (int i = 0; i < rd; i++) {
        char ch = buf[i];
        if (ch == '\r') continue;
        if (ch == '\n') {
            ensure_line_capacity(l_idx, c_idx);
            lines[l_idx][c_idx] = '\0';
            l_idx++;
            c_idx = 0;
            ensure_line_capacity(l_idx, 0);
            lines[l_idx][0] = '\0';
        } else {
            ensure_line_capacity(l_idx, c_idx + 1);
            lines[l_idx][c_idx++] = ch;
        }
    }
    if (c_idx > 0 || l_idx == 0) {
        ensure_line_capacity(l_idx, c_idx);
        lines[l_idx][c_idx] = '\0';
        l_idx++;
    }
    line_count = l_idx;
    kfree(buf);

    cur_line = 0;
    cur_col = 0;
    row_offset = 0;
    col_offset = 0;

    set_status_msg("\"%s\" %d lines, %d bytes", path, line_count, rd);
    return true;
}

static bool save_file(const char *path) {
    /* Calculate total size */
    size_t total = 0;
    for (int i = 0; i < line_count; i++) {
        if (lines && lines[i]) {
            total += strlen(lines[i]) + 1; /* include \n */
        } else {
            total += 1;
        }
    }

    char *buf = kmalloc(total + 1);
    if (!buf) {
        set_status_msg("Error: Out of memory saving file");
        return false;
    }

    size_t pos = 0;
    for (int i = 0; i < line_count; i++) {
        if (lines && lines[i]) {
            size_t len = strlen(lines[i]);
            memcpy(buf + pos, lines[i], len);
            pos += len;
        }
        buf[pos++] = '\n';
    }

    ipo_delete(path);
    ipo_create(path, IPO_INODE_TYPE_FILE);
    int fd = ipo_open(path);
    if (fd < 0) {
        kfree(buf);
        set_status_msg("Error: Cannot write to \"%s\"", path);
        return false;
    }

    int wr = ipo_write(fd, buf, (uint32_t)pos, 0);
    ipo_close(fd);
    kfree(buf);

    if (wr < 0) {
        set_status_msg("Error: Write failed for \"%s\"", path);
        return false;
    }

    is_modified = false;
    set_status_msg("\"%s\" %d lines, %d bytes written", path, line_count, wr);
    return true;
}

/* UTF-8 helpers for multi-byte character navigation and rendering */
static int get_screen_col(const char *line, int byte_col) {
    int col = 0;
    int idx = 0;
    int len = (int)strlen(line);
    while (idx < byte_col && idx < len) {
        size_t bytes = 1;
        utf8_to_vga_glyph(&line[idx], len - idx, &bytes);
        if (bytes == 0) bytes = 1;
        idx += (int)bytes;
        col++;
    }
    return col;
}

static int render_utf8_to_status(uint16_t *status_row, int start_col, int max_cols,
                                 const char *str, enum vga_color fg, enum vga_color bg) {
    if (!str || start_col >= max_cols) return start_col;
    int col = start_col;
    int bpos = 0;
    int len = (int)strlen(str);
    while (bpos < len && col < max_cols) {
        size_t b = 1;
        uint8_t glyph = utf8_to_vga_glyph(&str[bpos], len - bpos, &b);
        if (b == 0) b = 1;
        status_row[col++] = vga_entry(glyph, fg, bg);
        bpos += (int)b;
    }
    return col;
}

static int utf8_next_char_offset(const char *line, int cur) {
    int len = (int)strlen(line);
    if (cur >= len) return len;
    size_t bytes = 1;
    utf8_to_vga_glyph(&line[cur], len - cur, &bytes);
    if (bytes == 0) bytes = 1;
    return cur + (int)bytes;
}

static int utf8_prev_char_offset(const char *line, int cur) {
    if (cur <= 0) return 0;
    cur--;
    while (cur > 0 && ((unsigned char)line[cur] & 0xC0) == 0x80) {
        cur--;
    }
    return cur;
}

/* Adjust scrolling to keep cursor visible */
static void update_viewport(void) {
    if (cur_line < 0) cur_line = 0;
    if (cur_line >= line_count) cur_line = line_count > 0 ? line_count - 1 : 0;

    int cur_len = (int)strlen(lines[cur_line]);
    if (cur_col < 0) cur_col = 0;
    if (mode == MODE_NORMAL) {
        if (cur_col >= cur_len && cur_len > 0) cur_col = utf8_prev_char_offset(lines[cur_line], cur_len);
    } else {
        if (cur_col > cur_len) cur_col = cur_len;
    }

    /* Vertical scrolling */
    if (cur_line < row_offset) {
        row_offset = cur_line;
    }
    if (cur_line >= row_offset + VIEW_ROWS) {
        row_offset = cur_line - VIEW_ROWS + 1;
    }

    /* Horizontal scrolling based on screen character columns */
    int cur_screen_col = get_screen_col(lines[cur_line], cur_col);
    int text_width = show_line_numbers ? TEXT_COLS : VGA_WIDTH;
    if (cur_screen_col < col_offset) {
        col_offset = cur_screen_col;
    }
    if (cur_screen_col >= col_offset + text_width) {
        col_offset = cur_screen_col - text_width + 1;
    }
}

/* Dynamic Keymap & Layout Helpers - Query directly from OS runtime */
static bool keymap_name_matches(const char *name, const char *pattern) {
    if (!name || !pattern || pattern[0] == '\0') return false;
    size_t nlen = strlen(pattern);
    size_t hlen = strlen(name);
    if (nlen > hlen) return false;

    for (size_t h = 0; h <= hlen - nlen; h++) {
        size_t k = 0;
        while (k < nlen) {
            char c1 = name[h + k];
            char c2 = pattern[k];
            if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 + ('a' - 'A'));
            if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 + ('a' - 'A'));
            if (c1 != c2) break;
            k++;
        }
        if (k == nlen) return true;
    }
    return false;
}

static bool switch_to_dynamic_layout(const char *target) {
    if (!target || target[0] == '\0') return false;

    const char *start_name = dynamic_keymap_get_name();
    char *origin = start_name ? strdup(start_name) : NULL;

    if (origin && keymap_name_matches(origin, target)) {
        free(origin);
        return true; /* Already active */
    }

    while (true) {
        dynamic_keymap_cycle_next();
        const char *cur = dynamic_keymap_get_name();
        if (!cur) break;
        if (keymap_name_matches(cur, target)) {
            free(origin);
            return true;
        }
        if (origin && origin[0] != '\0' && strcmp(cur, origin) == 0) {
            /* Cycled through all registered OS layouts and returned to start */
            break;
        }
    }
    free(origin);
    return false;
}

static char *alloc_dynamic_lang_tag(void) {
    const char *name = dynamic_keymap_get_name();
    if (!name || name[0] == '\0') {
        return strdup("KEY");
    }

    /* Check if name contains tag in parentheses e.g. "English (US)" -> "US" */
    const char *open_paren = strchr(name, '(');
    if (open_paren != NULL) {
        const char *p = open_paren + 1;
        while (*p == ' ') p++;
        const char *close_paren = strchr(p, ')');
        if (close_paren != NULL && close_paren > p && (size_t)(close_paren - p) <= 4) {
            size_t len = (size_t)(close_paren - p);
            char *tag = (char *)malloc(len + 1u);
            if (!tag) return NULL;
            for (size_t i = 0; i < len; i++) {
                char c = p[i];
                if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
                tag[i] = c;
            }
            tag[len] = '\0';
            return tag;
        }
    }

    /* Otherwise, take first 2-3 characters and uppercase them */
    char *tag = (char *)malloc(4u);
    if (!tag) return NULL;
    size_t ti = 0;
    for (size_t i = 0; name[i] != '\0' && ti < 3; i++) {
        char c = name[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
            tag[ti++] = c;
        }
    }
    tag[ti] = '\0';
    if (ti == 0) {
        strcpy(tag, "KEY");
    }
    return tag;
}

/* Full-screen Vim Help Reference Overlay */
static void render_help_screen(void) {
    static const char *help_lines[] = {
        "========================= VIM EDITOR - HELP REFERENCE =========================",
        " MODES:",
        "   NORMAL (navigation/cmds) | INSERT (text input) | COMMAND (:)",
        " HOW TO ENTER INSERT MODE (from Normal mode):",
        "   i: Insert at cursor       | a: Append after cursor",
        "   I: Insert at line start   | A: Append at line end",
        "   o: Open line below        | O: Open line above",
        "   <ESC>: Return to Normal mode (exit insert / cancel)",
        "",
        " NAVIGATION (Normal mode):",
        "   h, j, k, l: Left, Down, Up, Right (or Arrow keys)",
        "   w, b: Next / Prev word    | 0, $: Start / End of line",
        "   gg, G: First / Last line  | PgUp, PgDn: Page scroll (Home / End)",
        "",
        " EDITING & UNDO (Normal mode):",
        "   x: Delete character under cursor | dd: Delete (cut) current line",
        "   D: Delete to line end            | J: Join with next line",
        "   u: Undo last change",
        "",
        " COMMANDS (Type ':' in Normal mode):",
        "   :w [file]   Save file to disk    | :q    Quit (fails if modified)",
        "   :wq, :x     Save file and quit   | :q!   Force quit without saving",
        "   :lang [name] Switch layout       | <F2> / Ctrl+Space: Cycle layout",
        "==================== Press <ESC>, <F1>, or <Enter> to close ===================="
    };

    int vw = (int)VGA_WIDTH;
    int vh = (int)VGA_HEIGHT;
    if (!back_buffer || vw <= 0 || vh <= 0) return;

    for (size_t i = 0; i < (size_t)(vw * vh); i++) {
        back_buffer[i] = vga_entry(' ', VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    }

    const int help_count = (int)(sizeof(help_lines) / sizeof(help_lines[0]));
    for (int i = 0; i < help_count; i++) {
        int r = (i == help_count - 1) ? (vh - 1) : i;
        if (i < help_count - 1 && r >= vh - 1) continue;
        const char *line = help_lines[i];
        int len = (int)strlen(line);
        uint16_t *dst_row = &back_buffer[r * vw];

        enum vga_color fg = VGA_COLOR_LIGHT_GREY;
        enum vga_color bg = VGA_COLOR_BLACK;

        if (i == 0 || i == help_count - 1) {
            fg = VGA_COLOR_BLACK;
            bg = VGA_COLOR_LIGHT_CYAN;
        } else if (strncmp(line, " MODES:", 7) == 0 ||
                   strncmp(line, " HOW TO ENTER", 13) == 0 ||
                   strncmp(line, " NAVIGATION", 11) == 0 ||
                   strncmp(line, " EDITING", 8) == 0 ||
                   strncmp(line, " COMMANDS", 9) == 0) {
            fg = VGA_COLOR_LIGHT_GREEN;
        } else if (line[0] == ' ' && line[1] == ' ' && line[2] == ' ' && line[3] != ' ') {
            fg = VGA_COLOR_WHITE;
        }

        for (int c = 0; c < vw; c++) {
            char ch = (c < len) ? line[c] : ' ';
            dst_row[c] = vga_entry((unsigned char)ch, fg, bg);
        }
    }

    if (s_wm_win) {
        edit_present_wm(-1, false);
    } else {
        memcpy((void *)VGA_MEMORY, back_buffer, vga_screen_bytes);
        vga_hide_cursor();
    }
}

/* Render editor to back_buffer and blit to VGA */
static void render(void) {
    if (show_help_screen) {
        render_help_screen();
        return;
    }

    update_viewport();

    int text_x = show_line_numbers ? GUTTER_WIDTH : 0;
    int text_w = VGA_WIDTH - text_x;

    bool is_splash = (line_count <= 1 && lines[0][0] == '\0' && !is_modified &&
                      !has_current_file() && mode == MODE_NORMAL);

    static const char *splash_lines[] = {
        "VIM for IPO_OS",
        "Modal Console Text Editor",
        "",
        "type  i                 to insert text",
        "type  :w <Enter>        to save file",
        "type  :q <Enter>        to exit editor",
        "type  :q! <Enter>       to exit without saving",
        "type  :help  or  <F1>   for command reference",
        "",
        "Press <F1> or <?> at any time for Help"
    };
    int splash_count = (int)(sizeof(splash_lines) / sizeof(splash_lines[0]));
    int splash_start = 5;

    /* Render text rows 0 .. VIEW_ROWS - 1 */
    for (int r = 0; r < VIEW_ROWS; r++) {
        int file_line = row_offset + r;
        uint16_t *dst_row = &back_buffer[r * VGA_WIDTH];

        if (file_line < line_count) {
            /* Line number gutter */
            if (show_line_numbers) {
                int n = file_line + 1;
                for (int c = 0; c < GUTTER_WIDTH; c++) {
                    unsigned char ch = ' ';
                    if (c == 0) ch = (unsigned char)((n >= 1000) ? (0 + (n / 1000) % 10) : ' ');
                    else if (c == 1) ch = (unsigned char)((n >= 100) ? (0 + (n / 100) % 10) : ' ');
                    else if (c == 2) ch = (unsigned char)((n >= 10) ? (0 + (n / 10) % 10) : ' ');
                    else if (c == 3) ch = (unsigned char)('0' + (n % 10));
                    dst_row[c] = vga_entry(ch, VGA_COLOR_CYAN, VGA_COLOR_BLACK);
                }
            }

            /* Line text decoded from UTF-8 to VGA font glyphs */
            const char *line = lines[file_line];
            int len = (int)strlen(line);
            int bpos = 0;
            int cpos = 0;

            /* Skip character columns scrolled off horizontally */
            while (bpos < len && cpos < col_offset) {
                size_t b = 1;
                utf8_to_vga_glyph(&line[bpos], len - bpos, &b);
                if (b == 0) b = 1;
                bpos += (int)b;
                cpos++;
            }

            /* Render text_w screen columns */
            for (int c = 0; c < text_w; c++) {
                if (bpos < len) {
                    size_t b = 1;
                    uint8_t glyph = utf8_to_vga_glyph(&line[bpos], len - bpos, &b);
                    if (b == 0) b = 1;
                    dst_row[text_x + c] = vga_entry(glyph, VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
                    bpos += (int)b;
                } else {
                    dst_row[text_x + c] = vga_entry(' ', VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
                }
            }
        } else {
            /* Beyond EOF: '~' */
            if (show_line_numbers) {
                dst_row[0] = vga_entry('~', VGA_COLOR_LIGHT_BLUE, VGA_COLOR_BLACK);
                for (int c = 1; c < GUTTER_WIDTH; c++) {
                    dst_row[c] = vga_entry(' ', VGA_COLOR_BLACK, VGA_COLOR_BLACK);
                }
            } else {
                dst_row[0] = vga_entry('~', VGA_COLOR_LIGHT_BLUE, VGA_COLOR_BLACK);
            }

            /* Clear remainder of line */
            for (int c = (show_line_numbers ? 0 : 1); c < text_w; c++) {
                dst_row[text_x + c] = vga_entry(' ', VGA_COLOR_BLACK, VGA_COLOR_BLACK);
            }

            /* Render Vim splash screen if buffer is brand new & empty */
            if (is_splash && r >= splash_start && r < splash_start + splash_count) {
                const char *sp_line = splash_lines[r - splash_start];
                int slen = (int)strlen(sp_line);
                if (slen > 0) {
                    int start_c = (text_w - slen) / 2;
                    if (start_c < 0) start_c = 0;
                    enum vga_color sp_fg = (r == splash_start) ? VGA_COLOR_LIGHT_CYAN :
                                           (r == splash_start + 1 ? VGA_COLOR_CYAN :
                                           (r == splash_start + splash_count - 1 ? VGA_COLOR_BROWN : VGA_COLOR_LIGHT_GREY));
                    for (int c = 0; c < slen && (start_c + c) < text_w; c++) {
                        dst_row[text_x + start_c + c] = vga_entry((unsigned char)sp_line[c], sp_fg, VGA_COLOR_BLACK);
                    }
                }
            }
        }
    }

    /* Status row (Row 24) */
    uint16_t *status_row = &back_buffer[VIEW_ROWS * VGA_WIDTH];
    int cmd_view_cols = 0;

    if (mode == MODE_COMMAND) {
        const char *cmd_str = cmd_buf ? cmd_buf : "";
        const char *cmd_hint = "[Enter: Run | ESC: Cancel]";
        int hlen = (int)strlen(cmd_hint);
        int max_cmd_area = VGA_WIDTH - hlen - 1;
        if (max_cmd_area < 2) max_cmd_area = 2;
        int max_body_cols = max_cmd_area - 1;

        for (int c = 0; c < VGA_WIDTH; c++) {
            status_row[c] = vga_entry(' ', VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        }

        int view_off = 0;
        int total_cols = get_screen_col(cmd_str, cmd_len);
        while (view_off < cmd_len && total_cols > max_body_cols) {
            view_off = utf8_next_char_offset(cmd_str, view_off);
            total_cols--;
        }

        status_row[0] = vga_entry(':', VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        cmd_view_cols = render_utf8_to_status(status_row, 1, max_cmd_area,
                                              cmd_str + view_off,
                                              VGA_COLOR_WHITE, VGA_COLOR_BLACK) - 1;

        for (int i = 0; i < hlen; i++) {
            int col = VGA_WIDTH - hlen + i;
            if (col >= 0) {
                status_row[col] = vga_entry((unsigned char)cmd_hint[i], VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
            }
        }
    } else {
        const char *mode_str = (mode == MODE_INSERT) ? "-- INSERT --" : "-- NORMAL --";
        enum vga_color mode_fg = (mode == MODE_INSERT) ? VGA_COLOR_LIGHT_GREEN : VGA_COLOR_BLACK;
        enum vga_color mode_bg = (mode == MODE_INSERT) ? VGA_COLOR_BLACK : VGA_COLOR_LIGHT_GREY;
        const char *fname = has_current_file() ? get_current_file() : "[No Name]";

        char *lang_tag = alloc_dynamic_lang_tag();
        const char *tag_str = lang_tag ? lang_tag : "KEY";

        int cur_screen_col = get_screen_col(lines[cur_line], cur_col);
        int rp_len = snprintf(NULL, 0, "[%s|F2] ln %d/%d col %d",
                              tag_str, cur_line + 1, line_count, cur_screen_col + 1);
        char *right_part = (rp_len >= 0) ? (char *)malloc((size_t)rp_len + 1u) : NULL;
        if (right_part) {
            snprintf(right_part, (size_t)rp_len + 1u, "[%s|F2] ln %d/%d col %d",
                     tag_str, cur_line + 1, line_count, cur_screen_col + 1);
        }
        const char *right_str = right_part ? right_part : "";

        const char *center_hint = has_status_msg() ? status_msg :
                                  (mode == MODE_NORMAL ? "[F1:Help | F2:Lang | i:Insert | :w:Save]" :
                                                         "[F2:Lang | ESC:Normal | Arrows:Move]");

        /* Clear entire status bar with background color */
        for (int c = 0; c < VGA_WIDTH; c++) {
            status_row[c] = vga_entry(' ', mode_fg, mode_bg);
        }

        int right_cols = get_screen_col(right_str, (int)strlen(right_str));
        int hint_cols = get_screen_col(center_hint, (int)strlen(center_hint));

        int right_start = VGA_WIDTH - right_cols;
        if (right_start < 0) right_start = 0;

        /* Render left part directly without intermediate path truncation */
        int left_limit = right_start > 0 ? right_start - 1 : 0;
        int left_cols = render_utf8_to_status(status_row, 0, left_limit, mode_str, mode_fg, mode_bg);
        left_cols = render_utf8_to_status(status_row, left_cols, left_limit, " ", mode_fg, mode_bg);
        left_cols = render_utf8_to_status(status_row, left_cols, left_limit, fname, mode_fg, mode_bg);
        if (is_modified) {
            left_cols = render_utf8_to_status(status_row, left_cols, left_limit, " [+]", mode_fg, mode_bg);
        }

        /* Render right part */
        render_utf8_to_status(status_row, right_start, VGA_WIDTH,
                              right_str, mode_fg, mode_bg);
        free(right_part);
        free(lang_tag);

        /* Render centered hint/status */
        int hint_start = (VGA_WIDTH - hint_cols) / 2;
        if (hint_start < left_cols + 1) {
            hint_start = left_cols + 1;
        }
        int max_hint_end = right_start - 1;
        if (hint_start < max_hint_end) {
            enum vga_color hint_fg = has_status_msg() ? VGA_COLOR_LIGHT_BROWN :
                                     (mode == MODE_INSERT ? VGA_COLOR_LIGHT_CYAN : VGA_COLOR_BLUE);
            render_utf8_to_status(status_row, hint_start, max_hint_end,
                                  center_hint, hint_fg, mode_bg);
        }
    }

    /* Position hardware cursor or WM cursor */
    int hw_cursor = -1;
    if (mode == MODE_COMMAND) {
        hw_cursor = VIEW_ROWS * VGA_WIDTH + 1 + cmd_view_cols;
        if (hw_cursor >= VGA_WIDTH * VGA_HEIGHT) hw_cursor = VGA_WIDTH * VGA_HEIGHT - 1;
    } else {
        int cur_screen_col = get_screen_col(lines[cur_line], cur_col);
        int screen_r = cur_line - row_offset;
        int screen_c = text_x + (cur_screen_col - col_offset);
        if (screen_r >= 0 && screen_r < VIEW_ROWS && screen_c >= text_x && screen_c < VGA_WIDTH) {
            hw_cursor = screen_r * VGA_WIDTH + screen_c;
        }
    }
    if (s_wm_win) {
        edit_present_wm(hw_cursor, hw_cursor >= 0);
    } else {
        /* Fast blit to VGA text buffer */
        vga_hide_cursor();
        memcpy((void *)VGA_MEMORY, back_buffer, vga_screen_bytes);
        if (hw_cursor >= 0) {
            vga_set_cursor((uint16_t)hw_cursor);
        }
        vga_show_cursor();
    }
}

/* Insert mode operations */
static void insert_char(char c) {
    save_undo_state();
    int len = (lines && lines[cur_line]) ? (int)strlen(lines[cur_line]) : 0;
    if (cur_col > len) cur_col = len;

    ensure_line_capacity(cur_line, (size_t)len + 1);
    char *line = lines[cur_line];
    memmove(&line[cur_col + 1], &line[cur_col], len - cur_col + 1);
    line[cur_col] = c;
    cur_col++;
    is_modified = true;
}

static void insert_string(const char *s) {
    while (*s) {
        insert_char(*s++);
    }
}

static void split_line(void) {
    save_undo_state();
    ensure_line_capacity(line_count, 0);

    char *cur = (lines && lines[cur_line]) ? lines[cur_line] : "";
    int len = (int)strlen(cur);
    if (cur_col > len) cur_col = len;

    size_t right_len = (size_t)(len - cur_col);
    char *right_str = kmalloc(right_len + 32);
    if (right_str) {
        memcpy(right_str, &cur[cur_col], right_len + 1);
    }
    cur[cur_col] = '\0';

    for (int i = line_count; i > cur_line + 1; i--) {
        lines[i] = lines[i - 1];
        line_caps[i] = line_caps[i - 1];
    }

    lines[cur_line + 1] = right_str ? right_str : kmalloc(32);
    if (lines[cur_line + 1] && !right_str) lines[cur_line + 1][0] = '\0';
    line_caps[cur_line + 1] = right_len + 32;

    line_count++;
    cur_line++;
    cur_col = 0;
    is_modified = true;
}

static void delete_char_backwards(void) {
    if (cur_col > 0) {
        save_undo_state();
        char *line = lines[cur_line];
        int len = line ? (int)strlen(line) : 0;
        int prev = utf8_prev_char_offset(line, cur_col);
        memmove(&line[prev], &line[cur_col], len - cur_col + 1);
        cur_col = prev;
        is_modified = true;
    } else if (cur_line > 0) {
        /* Join with previous line */
        save_undo_state();
        char *prev = lines[cur_line - 1];
        int prev_len = prev ? (int)strlen(prev) : 0;
        char *cur = lines[cur_line];
        int cur_len = cur ? (int)strlen(cur) : 0;

        ensure_line_capacity(cur_line - 1, (size_t)(prev_len + cur_len));
        prev = lines[cur_line - 1];
        memcpy(&prev[prev_len], cur, cur_len + 1);

        char *to_free = lines[cur_line];
        for (int i = cur_line; i < line_count - 1; i++) {
            lines[i] = lines[i + 1];
            line_caps[i] = line_caps[i + 1];
        }
        lines[line_count - 1] = NULL;
        line_caps[line_count - 1] = 0;
        if (to_free) kfree(to_free);

        line_count--;
        cur_line--;
        cur_col = prev_len;
        is_modified = true;
    }
}

static void delete_char_under_cursor(void) {
    char *line = lines[cur_line];
    int len = line ? (int)strlen(line) : 0;
    if (cur_col < len) {
        save_undo_state();
        int next = utf8_next_char_offset(line, cur_col);
        memmove(&line[cur_col], &line[next], len - next + 1);
        is_modified = true;
    } else if (cur_line < line_count - 1) {
        /* Join with next line */
        save_undo_state();
        char *next = lines[cur_line + 1];
        int next_len = next ? (int)strlen(next) : 0;

        ensure_line_capacity(cur_line, (size_t)(len + next_len));
        line = lines[cur_line];
        memcpy(&line[len], next, next_len + 1);

        char *to_free = lines[cur_line + 1];
        for (int i = cur_line + 1; i < line_count - 1; i++) {
            lines[i] = lines[i + 1];
            line_caps[i] = line_caps[i + 1];
        }
        lines[line_count - 1] = NULL;
        line_caps[line_count - 1] = 0;
        if (to_free) kfree(to_free);

        line_count--;
        is_modified = true;
    }
}

static void delete_current_line(void) {
    if (line_count <= 1) {
        save_undo_state();
        if (lines && lines[0]) lines[0][0] = '\0';
        cur_col = 0;
        is_modified = true;
        return;
    }
    save_undo_state();
    char *to_free = lines[cur_line];
    for (int i = cur_line; i < line_count - 1; i++) {
        lines[i] = lines[i + 1];
        line_caps[i] = line_caps[i + 1];
    }
    lines[line_count - 1] = NULL;
    line_caps[line_count - 1] = 0;
    if (to_free) kfree(to_free);

    line_count--;
    if (cur_line >= line_count) cur_line = line_count - 1;
    cur_col = 0;
    is_modified = true;
}

static void delete_to_line_end(void) {
    save_undo_state();
    if (lines && lines[cur_line]) {
        lines[cur_line][cur_col] = '\0';
    }
    if (cur_col > 0) cur_col--;
    is_modified = true;
}

static void join_lines(void) {
    if (cur_line >= line_count - 1) return;
    save_undo_state();
    char *cur = lines[cur_line];
    int cur_len = cur ? (int)strlen(cur) : 0;
    char *next = lines[cur_line + 1];
    int next_len = next ? (int)strlen(next) : 0;

    ensure_line_capacity(cur_line, (size_t)(cur_len + 1 + next_len));
    cur = lines[cur_line];
    cur[cur_len] = ' ';
    memcpy(&cur[cur_len + 1], next, next_len + 1);

    char *to_free = lines[cur_line + 1];
    for (int i = cur_line + 1; i < line_count - 1; i++) {
        lines[i] = lines[i + 1];
        line_caps[i] = line_caps[i + 1];
    }
    lines[line_count - 1] = NULL;
    line_caps[line_count - 1] = 0;
    if (to_free) kfree(to_free);

    line_count--;
    cur_col = cur_len;
    is_modified = true;
}

/* Word navigation */
static void move_word_forward(void) {
    char *line = lines[cur_line];
    int len = (int)strlen(line);
    while (cur_col < len && line[cur_col] != ' ') cur_col++;
    while (cur_col < len && line[cur_col] == ' ') cur_col++;
    if (cur_col >= len && cur_line < line_count - 1) {
        cur_line++;
        cur_col = 0;
        line = lines[cur_line];
        len = (int)strlen(line);
        while (cur_col < len && line[cur_col] == ' ') cur_col++;
    }
}

static void move_word_backward(void) {
    if (cur_col > 0) {
        char *line = lines[cur_line];
        cur_col--;
        while (cur_col > 0 && line[cur_col] == ' ') cur_col--;
        while (cur_col > 0 && line[cur_col - 1] != ' ') cur_col--;
    } else if (cur_line > 0) {
        cur_line--;
        cur_col = (int)strlen(lines[cur_line]);
        if (cur_col > 0) cur_col--;
    }
}

/* Execute command mode input (:w, :q, :wq, :q!) */
static bool execute_command(void) {
    const char *cmd = cmd_buf ? cmd_buf : "";
    while (*cmd == ' ') cmd++;

    if (strcmp(cmd, "q") == 0 || strcmp(cmd, "Q") == 0) {
        if (is_modified) {
            set_status_msg("No write since last change (add ! to override)");
            return false;
        }
        return true; /* Exit editor */
    } else if (strcmp(cmd, "q!") == 0 || strcmp(cmd, "Q!") == 0) {
        return true; /* Force exit */
    } else if (strcmp(cmd, "w") == 0 || strcmp(cmd, "W") == 0) {
        if (!has_current_file()) {
            set_status_msg("Error: No file name");
        } else {
            save_file(get_current_file());
        }
    } else if (strncmp(cmd, "w ", 2) == 0 || strncmp(cmd, "W ", 2) == 0 ||
               strncmp(cmd, "wq ", 3) == 0 || strncmp(cmd, "WQ ", 3) == 0) {
        bool and_quit = (cmd[1] == 'q' || cmd[1] == 'Q');
        const char *new_path = and_quit ? cmd + 3 : cmd + 2;
        while (*new_path == ' ') new_path++;
        if (*new_path) {
            size_t nplen = strlen(new_path);
            bool saved_path_ok;
            if ((*new_path == '"' || *new_path == '\'') && nplen >= 2 && new_path[nplen - 1] == *new_path) {
                saved_path_ok = set_current_file(new_path + 1, nplen - 2);
            } else {
                saved_path_ok = set_current_file(new_path, nplen);
            }
            if (!saved_path_ok) {
                set_status_msg("Error: Out of memory");
            } else if (save_file(get_current_file())) {
                if (and_quit) return true;
            }
        }
    } else if (strcmp(cmd, "wq") == 0 || strcmp(cmd, "WQ") == 0 ||
               strcmp(cmd, "wq!") == 0 || strcmp(cmd, "WQ!") == 0 ||
               strcmp(cmd, "x") == 0 || strcmp(cmd, "X") == 0) {
        if (!has_current_file()) {
            set_status_msg("Error: No file name");
        } else {
            if (save_file(get_current_file())) {
                return true; /* Exit editor */
            }
        }
    } else if (strcmp(cmd, "set nu") == 0) {
        show_line_numbers = true;
        set_status_msg("Line numbers enabled");
    } else if (strcmp(cmd, "set nonu") == 0) {
        show_line_numbers = false;
        set_status_msg("Line numbers disabled");
    } else if (strncmp(cmd, "lang", 4) == 0 || strncmp(cmd, "keymap", 6) == 0 || strncmp(cmd, "layout", 6) == 0) {
        const char *arg = (strncmp(cmd, "keymap", 6) == 0 || strncmp(cmd, "layout", 6) == 0) ? cmd + 6 : cmd + 4;
        while (*arg == ' ') arg++;

        if (*arg == '\0') {
            dynamic_keymap_cycle_next();
            set_status_msg("Layout: %s", dynamic_keymap_get_name());
        } else {
            if (switch_to_dynamic_layout(arg)) {
                set_status_msg("Layout: %s", dynamic_keymap_get_name());
            } else {
                set_status_msg("Layout '%s' not found in OS keymap", arg);
            }
        }
    } else if (strncmp(cmd, "font", 4) == 0) {
        const char *arg = cmd + 4;
        while (*arg == ' ') arg++;
        if (*arg == '\0') {
            const char *fname = vga_font_get_current_name();
            uint32_t count = vga_font_get_glyph_count();
            if (fname == NULL || fname[0] == '\0') {
                fname = "System VGA Hardware Font";
                if (count == 0) count = 256;
            }
            set_status_msg("Font: %s (%u glyphs)", fname, count);
        } else {
            int res = vga_font_load_database(arg);
            if (res == 0) {
                set_status_msg("Font: %s (%u glyphs)",
                               vga_font_get_current_name(), vga_font_get_glyph_count());
            } else {
                set_status_msg("Cannot load font from '%s'", arg);
            }
        }
    } else if (strcmp(cmd, "help") == 0 || strcmp(cmd, "h") == 0) {
        show_help_screen = true;
        return false;
    } else {
        /* Check if entered command directly matches an active OS keymap */
        if (cmd[0] != '\0' && switch_to_dynamic_layout(cmd)) {
            set_status_msg("Layout: %s", dynamic_keymap_get_name());
        } else {
            set_status_msg("Unknown command: :%s (type :help or press F1)", cmd);
        }
    }
    return false;
}

int main(int argc, char **argv) {
    if (argc > 1 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        printf("Usage: edit [filename]\n");
        printf("Modal text editor (Vim-like) for IPO_OS.\n\n");
        printf("Modes:\n");
        printf("  NORMAL   Navigation and editing commands (default)\n");
        printf("  INSERT   Text input mode (type 'i' to enter, <ESC> to exit)\n");
        printf("  COMMAND  Command mode (type ':' to enter)\n\n");
        printf("Quick commands:\n");
        printf("  i        Enter INSERT mode\n");
        printf("  <ESC>    Return to NORMAL mode\n");
        printf("  :w       Save file\n");
        printf("  :q       Quit editor (:q! to force quit)\n");
        printf("  :wq      Save and quit\n");
        printf("  u        Undo change\n");
        printf("  dd       Delete line\n");
        printf("  F1 / ?   Open in-editor Help reference\n");
        return 0;
    }

    set_current_file("", 0);
    if (argc > 1) {
        size_t total_len = 0;
        for (int i = 1; i < argc; i++) {
            total_len += strlen(argv[i]) + (i > 1 ? 1u : 0u);
        }
        if (strbuf_ensure(&current_file, &current_file_cap, total_len + 1)) {
            current_file[0] = '\0';
            for (int i = 1; i < argc; i++) {
                if (i > 1) strcat(current_file, " ");
                strcat(current_file, argv[i]);
            }
        }
    }

    /* If running in a batch behind another process, wait until we become foreground */
    while (!process_is_foreground()) {
        process_yield();
        if (system_is_interrupted()) {
            return 0;
        }
    }

    uint16_t hw_w = VGA_WIDTH;
    uint16_t hw_h = VGA_HEIGHT;
    if (hw_w == 0 || hw_h == 0) {
        hw_w = 80;
        hw_h = 25;
    }
    vga_screen_cells = (size_t)hw_w * (size_t)hw_h;
    vga_screen_bytes = vga_screen_cells * sizeof(uint16_t);
    saved_screen = (uint16_t *)kmalloc(vga_screen_bytes);
    back_buffer = (uint16_t *)kmalloc(vga_screen_bytes);
    if (!saved_screen || !back_buffer) {
        if (saved_screen) { kfree(saved_screen); saved_screen = NULL; }
        if (back_buffer) { kfree(back_buffer); back_buffer = NULL; }
        return 1;
    }

    if (wm_session_active()) {
        int sw = 0, sh = 0;
        wm_get_screen_bounds(&sw, &sh);
        if ((int)hw_w * 8 + 16 <= sw && (int)hw_h * 16 + 48 <= sh) {
            s_wm_cw = 8; s_wm_ch = 16;
        } else {
            s_wm_cw = 6; s_wm_ch = 8;
        }
        int ww = (int)hw_w * s_wm_cw;
        int wh = (int)hw_h * s_wm_ch;
        wm_window_options_t opt = WM_WINDOW_OPTIONS_DEFAULT;
        opt.title = has_current_file() ? get_current_file() : "IPO Edit";
        opt.x = (int16_t)((sw > ww) ? (sw - ww) / 2 : 8);
        opt.y = (int16_t)((sh > wh + 40) ? (sh - wh - 32) / 2 : 16);
        opt.w = (uint16_t)ww;
        opt.h = (uint16_t)wh;
        opt.bg_color = 0;
        s_wm_win = wm_create_window(&opt);
    }

    if (!s_wm_win) {
        /* Save previous screen & cursor position to restore cleanly upon exit */
        saved_cursor = vga_get_cursor_position();
        if (vga_is_graphics_mode()) {
            for (size_t i = 0; i < vga_screen_cells; i++) {
                saved_screen[i] = 0x0720;
            }
            saved_cursor = VGA_START_CURSOR_POSITION;
        } else {
            memcpy(saved_screen, (const void *)VGA_MEMORY, vga_screen_bytes);
            for (size_t i = 0; i < vga_screen_cells; i++) {
                uint16_t ent = saved_screen[i];
                uint8_t ch = (uint8_t)(ent & 0xFF);
                uint8_t attr = (uint8_t)(ent >> 8);
                if (ch == VGA_CURSOR_GLYPH_SLOT) {
                    saved_screen[i] = (ent & 0xFF00) | ' ';
                } else if (ent == 0xFFFF || attr == 0xFF) {
                    saved_screen[i] = 0x0720;
                }
            }
        }
        /* Ensure text mode is set (in case previous app was in Mode 13h) */
        vga_set_mode_text();
        vga_hide_cursor();
    }

    /* Load target file */
    if (has_current_file()) {
        load_file(get_current_file());
    } else {
        buffer_init();
        clear_status_msg();
    }

    /* Ensure font and keymap subsystems are in app mode */
    if (!s_wm_win) {
        vga_font_set_app_mode(true);
        dynamic_keymap_set_app_mode(true);
        keyboard_set_app_input_mode(true);
        keyboard_flush_hardware();
        keyboard_flush_app_queue();
    }
    bool running = true;
    while (running) {
        if (system_is_interrupted()) {
            break;
        }

        render();

        /* Fetch scancode safely via WM window queue (under Slate) or keyboard driver */
        uint8_t sc = edit_wait_scancode();

        if (s_wm_close_req || system_is_interrupted()) {
            break;
        }

        if (!s_wm_win) update_hot_key_state(sc);
        bool is_break = (sc & 0x80) != 0;
        if (is_break) {
            continue;
        }

        /* F2 key or Ctrl+Space: dedicated language switch */
        if (sc == 0x3C || (sc == 0x39 && edit_ctrl_pressed())) {
            dynamic_keymap_cycle_next();
            set_status_msg("Layout: %s", dynamic_keymap_get_name());
            status_timer = 0;
            continue;
        }

        /* Ctrl+C: Global interrupt and exit */
        if (edit_ctrl_pressed() && (sc == 0x2E || sc == 0xAE)) {
            if (!s_wm_win) {
                uint32_t t0 = timer_millis();
                while (timer_elapsed_ms(t0) < 50u) {
                    while (inb(0x64) & 0x01) {
                        (void)inb(0x60);
                    }
                    io_wait();
                }
                keyboard_flush_hardware();
                keyboard_flush_queue();
                keyboard_flush_app_queue();
                keyboard_clear_key_state();
                system_request_interrupt();
            }
            running = false;
            break;
        }

        /* Ctrl+Q: Exit editor cleanly */
        if (edit_ctrl_pressed() && (sc == 0x10 || sc == 0x90)) {
            if (!s_wm_win) {
                uint32_t t0 = timer_millis();
                while (timer_elapsed_ms(t0) < 150u) {
                    while (inb(0x64) & 0x01) {
                        (void)inb(0x60);
                    }
                    io_wait();
                }
                keyboard_flush_hardware();
                keyboard_flush_queue();
                keyboard_flush_app_queue();
                keyboard_clear_key_state();
            }
            running = false;
            break;
        }

        /* Ctrl+S: Quick save file */
        if (edit_ctrl_pressed() && (sc == 0x1F || sc == 0x9F)) {
            if (!has_current_file()) {
                set_status_msg("Error: No file name (use :w <filename>)");
            } else {
                save_file(get_current_file());
            }
            continue;
        }

        /* If help screen is active, dismiss on any key */
        if (show_help_screen) {
            if (sc == SC_ESC || sc == 0x3B /* F1 */ || sc == SC_ENTER ||
                sc == 0x10 /* q */ || sc == 0x39 /* Space */) {
                show_help_screen = false;
            }
            continue;
        }

        /* Clear status message upon any interaction */
        status_timer++;
        if (status_timer > 3 && has_status_msg()) {
            clear_status_msg();
            status_timer = 0;
        }

        /* Global navigation keys (Arrow keys, PgUp/PgDn, Home, End) */
        if (sc == SC_ARROW_UP) {
            if (cur_line > 0) cur_line--;
            pending_op = '\0';
            continue;
        }
        if (sc == SC_ARROW_DOWN) {
            if (cur_line < line_count - 1) cur_line++;
            pending_op = '\0';
            continue;
        }
        if (sc == SC_ARROW_LEFT) {
            cur_col = utf8_prev_char_offset(lines[cur_line], cur_col);
            pending_op = '\0';
            continue;
        }
        if (sc == SC_ARROW_RIGHT) {
            int len = (int)strlen(lines[cur_line]);
            int next = utf8_next_char_offset(lines[cur_line], cur_col);
            if (mode == MODE_NORMAL) {
                if (next < len) cur_col = next;
            } else {
                if (cur_col < len) cur_col = next;
            }
            pending_op = '\0';
            continue;
        }
        if (sc == SC_PAGE_UP) {
            cur_line -= 15;
            if (cur_line < 0) cur_line = 0;
            pending_op = '\0';
            continue;
        }
        if (sc == SC_PAGE_DOWN) {
            cur_line += 15;
            if (cur_line >= line_count) cur_line = line_count - 1;
            pending_op = '\0';
            continue;
        }
        if (sc == SC_HOME) {
            cur_col = 0;
            pending_op = '\0';
            continue;
        }
        if (sc == SC_END) {
            cur_col = (int)strlen(lines[cur_line]);
            pending_op = '\0';
            continue;
        }

        /* Mode-specific processing */
        if (mode == MODE_NORMAL) {
            /* Help reference: F1 or '?' */
            if (sc == 0x3B || (sc == 0x35 && edit_shift_pressed())) {
                show_help_screen = true;
                pending_op = '\0';
                continue;
            }

            /* Normal Mode */
            if (sc == SC_ESC) {
                pending_op = '\0';
                clear_status_msg();
            } else if (sc == 0x52) { /* 'Insert' key -> Insert mode */
                mode = MODE_INSERT;
                pending_op = '\0';
            } else if (sc == 0x17 && edit_shift_pressed()) { /* 'I' -> Insert at line start */
                cur_col = 0;
                while (lines[cur_line][cur_col] == ' ') cur_col++;
                mode = MODE_INSERT;
                pending_op = '\0';
            } else if (sc == 0x17) { /* 'i' key -> Insert mode */
                mode = MODE_INSERT;
                pending_op = '\0';
            } else if (sc == 0x1E && edit_shift_pressed()) { /* 'A' -> Append at line end */
                cur_col = (int)strlen(lines[cur_line]);
                mode = MODE_INSERT;
                pending_op = '\0';
            } else if (sc == 0x1E) { /* 'a' key -> Append */
                cur_col = utf8_next_char_offset(lines[cur_line], cur_col);
                mode = MODE_INSERT;
                pending_op = '\0';
            } else if (sc == 0x18 && !edit_shift_pressed()) { /* 'o' -> Open line below */
                save_undo_state();
                ensure_line_capacity(line_count, 0);
                for (int i = line_count; i > cur_line + 1; i--) {
                    lines[i] = lines[i - 1];
                    line_caps[i] = line_caps[i - 1];
                }
                lines[cur_line + 1] = kmalloc(32);
                if (lines[cur_line + 1]) lines[cur_line + 1][0] = '\0';
                line_caps[cur_line + 1] = 32;
                line_count++;
                cur_line++;
                cur_col = 0;
                is_modified = true;
                mode = MODE_INSERT;
                pending_op = '\0';
            } else if (sc == 0x18 && edit_shift_pressed()) { /* 'O' -> Open line above */
                save_undo_state();
                ensure_line_capacity(line_count, 0);
                for (int i = line_count; i > cur_line; i--) {
                    lines[i] = lines[i - 1];
                    line_caps[i] = line_caps[i - 1];
                }
                lines[cur_line] = kmalloc(32);
                if (lines[cur_line]) lines[cur_line][0] = '\0';
                line_caps[cur_line] = 32;
                line_count++;
                cur_col = 0;
                is_modified = true;
                mode = MODE_INSERT;
                pending_op = '\0';
            } else if (sc == 0x2D) { /* 'x' -> Delete char */
                delete_char_under_cursor();
                pending_op = '\0';
            } else if (sc == 0x20) { /* 'd' key */
                if (pending_op == 'd') {
                    delete_current_line();
                    pending_op = '\0';
                } else {
                    pending_op = 'd';
                }
            } else if (sc == 0x20 && edit_shift_pressed()) { /* 'D' -> Del to line end */
                delete_to_line_end();
                pending_op = '\0';
            } else if (sc == 0x24 && edit_shift_pressed()) { /* 'J' -> Join lines */
                join_lines();
                pending_op = '\0';
            } else if (sc == 0x16) { /* 'u' -> Undo */
                restore_undo_state();
                pending_op = '\0';
            } else if (sc == 0x23) { /* 'h' -> Left */
                cur_col = utf8_prev_char_offset(lines[cur_line], cur_col);
                pending_op = '\0';
            } else if (sc == 0x24 && !edit_shift_pressed()) { /* 'j' -> Down */
                if (cur_line < line_count - 1) cur_line++;
                pending_op = '\0';
            } else if (sc == 0x25) { /* 'k' -> Up */
                if (cur_line > 0) cur_line--;
                pending_op = '\0';
            } else if (sc == 0x26) { /* 'l' -> Right */
                int len = (int)strlen(lines[cur_line]);
                int next = utf8_next_char_offset(lines[cur_line], cur_col);
                if (next < len) cur_col = next;
                pending_op = '\0';
            } else if (sc == 0x11) { /* 'w' -> Next word */
                move_word_forward();
                pending_op = '\0';
            } else if (sc == 0x30) { /* 'b' -> Prev word */
                move_word_backward();
                pending_op = '\0';
            } else if (sc == 0x0B) { /* '0' -> Line start */
                cur_col = 0;
                pending_op = '\0';
            } else if (sc == 0x05 && edit_shift_pressed()) { /* '$' -> Line end */
                int len = (int)strlen(lines[cur_line]);
                cur_col = len > 0 ? len - 1 : 0;
                pending_op = '\0';
            } else if (sc == 0x22 && !edit_shift_pressed()) { /* 'g' */
                if (pending_op == 'g') {
                    cur_line = 0;
                    cur_col = 0;
                    pending_op = '\0';
                } else {
                    pending_op = 'g';
                }
            } else if (sc == 0x22 && edit_shift_pressed()) { /* 'G' -> End of file */
                cur_line = line_count > 0 ? line_count - 1 : 0;
                cur_col = 0;
                pending_op = '\0';
            } else if ((sc == 0x27 && edit_shift_pressed()) ||
                       (sc == 0x07 && edit_shift_pressed())) { /* ':' -> Command mode */
                mode = MODE_COMMAND;
                reset_cmd_buf();
                pending_op = '\0';
            } else {
                const char *ks = keyboard_get_key_string(sc);
                if (ks && strcmp(ks, ":") == 0) {
                    mode = MODE_COMMAND;
                    reset_cmd_buf();
                    pending_op = '\0';
                } else if (ks && (unsigned char)ks[0] >= 32) {
                    set_status_msg("Press 'i' to enter Insert mode");
                }
            }
        } else if (mode == MODE_INSERT) {
            /* Insert Mode */
            if (sc == SC_ESC || sc == 0x52) {
                mode = MODE_NORMAL;
                if (cur_col > 0) cur_col--;
            } else if (sc == SC_BACKSPACE) {
                delete_char_backwards();
            } else if (sc == SC_DELETE) {
                delete_char_under_cursor();
            } else if (sc == SC_ENTER) {
                split_line();
            } else if (sc == SC_TAB) {
                insert_string("    ");
            } else {
                const char *s = keyboard_get_key_string(sc);
                if (s && s[0] != '\0' && s[0] != '\n' && s[0] != '\r' && s[0] != '\b' && s[0] != 127) {
                    insert_string(s);
                }
            }
        } else if (mode == MODE_COMMAND) {
            /* Command Mode (:) */
            if (sc == SC_ESC) {
                mode = MODE_NORMAL;
            } else if (sc == SC_BACKSPACE) {
                if (cmd_len > 0 && cmd_buf) {
                    int prev = utf8_prev_char_offset(cmd_buf, cmd_len);
                    cmd_len = prev;
                    cmd_buf[cmd_len] = '\0';
                } else {
                    mode = MODE_NORMAL;
                }
            } else if (sc == SC_ENTER) {
                mode = MODE_NORMAL;
                if (execute_command()) {
                    running = false;
                }
            } else {
                const char *s = keyboard_get_key_string(sc);
                if (s && s[0] != '\0' && s[0] != '\n' && s[0] != '\r' && s[0] != '\b' && s[0] != 127) {
                    append_cmd_str(s);
                }
            }
        }
    }

    /* Restore screen & cursor on exit */
    if (s_wm_win) {
        if (wm_is_window_valid(s_wm_win)) {
            wm_destroy_window(s_wm_win);
        }
        s_wm_win = NULL;
    } else {
        vga_hide_cursor();
        for (size_t i = 0; i < vga_screen_cells; i++) {
            uint16_t ent = saved_screen[i];
            uint8_t attr = (uint8_t)(ent >> 8);
            if (ent == 0xFFFF || attr == 0xFF) {
                saved_screen[i] = 0x0720;
            }
        }
        memcpy((void *)VGA_MEMORY, saved_screen, vga_screen_bytes);
        vga_set_cursor(saved_cursor);
        vga_font_set_app_mode(false);
        dynamic_keymap_set_app_mode(false);
        keyboard_set_app_input_mode(false);
        keyboard_flush_hardware();
        keyboard_flush_queue();
        keyboard_flush_app_queue();
        keyboard_clear_key_state();
    }
    if (saved_screen) { kfree(saved_screen); saved_screen = NULL; }
    if (back_buffer) { kfree(back_buffer); back_buffer = NULL; }

    buffer_clear();
    undo_clear();
    if (lines) { kfree(lines); lines = NULL; }
    if (line_caps) { kfree(line_caps); line_caps = NULL; }
    if (undo_lines) { kfree(undo_lines); undo_lines = NULL; }
    if (undo_line_caps) { kfree(undo_line_caps); undo_line_caps = NULL; }
    if (current_file) { kfree(current_file); current_file = NULL; current_file_cap = 0; }
    if (cmd_buf) { kfree(cmd_buf); cmd_buf = NULL; cmd_cap = 0; }
    if (status_msg) { kfree(status_msg); status_msg = NULL; status_msg_cap = 0; }

    return 0;
}

