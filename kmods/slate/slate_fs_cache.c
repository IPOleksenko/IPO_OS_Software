#include "slate_common.h"

ipo_de_state_t g_de;

/* ============================================================================
 * Dynamic Vector Growth Helper & Safe Atomic-Style Config I/O
 * ============================================================================ */

static void *de_vec_grow(void *ptr, int *cap, int elem_size, int init_cap) {
    int old_cap = *cap;
    int new_cap = (old_cap > 0) ? (old_cap * 2) : init_cap;
    if (new_cap < init_cap) new_cap = init_cap;
    if (new_cap <= old_cap || (size_t)new_cap > SIZE_MAX / (size_t)elem_size) return NULL;
    void *np = krealloc(ptr, (size_t)new_cap * (size_t)elem_size);
    if (!np) return NULL;
    memset((uint8_t *)np + (size_t)old_cap * (size_t)elem_size, 0,
           (size_t)(new_cap - old_cap) * (size_t)elem_size);
    *cap = new_cap;
    return np;
}

char *de_strndup(const char *s, size_t n) {
    if (!s) {
        char *p = (char *)kmalloc(1u);
        if (p) p[0] = '\0';
        return p;
    }
    size_t sl = strlen(s);
    if (n > sl) n = sl;
    char *p = (char *)kmalloc(n + 1u);
    if (!p) return NULL;
    if (n > 0u) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *de_strdup(const char *s) {
    return de_strndup(s ? s : "", strlen(s ? s : ""));
}

bool de_set_strn(char **dst, const char *s, size_t n) {
    if (!dst) return false;
    char *ns = de_strndup(s ? s : "", n);
    if (!ns) return false;
    if (*dst) kfree(*dst);
    *dst = ns;
    return true;
}

bool de_set_str(char **dst, const char *s) {
    return de_set_strn(dst, s ? s : "", strlen(s ? s : ""));
}

char *de_str_fmt(const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0u, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return NULL; }
    char *out = (char *)kmalloc((size_t)n + 1u);
    if (out) vsnprintf(out, (size_t)n + 1u, fmt, ap2);
    va_end(ap2);
    return out;
}

bool de_str_set_fmt(char **dst, const char *fmt, ...) {
    if (!dst) return false;
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0u, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return false; }
    char *out = (char *)kmalloc((size_t)n + 1u);
    if (!out) { va_end(ap2); return false; }
    vsnprintf(out, (size_t)n + 1u, fmt, ap2);
    va_end(ap2);
    if (*dst) kfree(*dst);
    *dst = out;
    return true;
}

static bool de_edit_ensure(char **buf, int *cap, int need) {
    if (need <= *cap && *buf) return true;
    int nc = (*cap > 0) ? *cap : 64;
    while (nc < need) {
        if (nc > 0x1000000) return false;
        nc *= 2;
    }
    char *nb = (char *)krealloc(*buf, (size_t)nc);
    if (!nb) return false;
    if (!*buf) nb[0] = '\0';
    *buf = nb;
    *cap = nc;
    return true;
}

bool de_edit_insert(char **buf, int *len, int *cap, int pos, const char *ins) {
    if (!buf || !len || !cap || !ins) return false;
    int il = (int)strlen(ins);
    if (il == 0) return true;
    if (!de_edit_ensure(buf, cap, *len + il + 1)) return false;
    if (pos < 0) pos = 0;
    if (pos > *len) pos = *len;
    memmove(*buf + pos + il, *buf + pos, (size_t)(*len - pos + 1));
    memcpy(*buf + pos, ins, (size_t)il);
    *len += il;
    return true;
}

bool de_edit_append(char **buf, int *len, int *cap, const char *ins) {
    return de_edit_insert(buf, len, cap, *len, ins);
}

bool de_edit_append_ch(char **buf, int *len, int *cap, char ch) {
    char s[2] = { ch, '\0' };
    return de_edit_insert(buf, len, cap, *len, s);
}

void de_edit_bksp(char *buf, int *len) {
    if (!buf || !len || *len <= 0) return;
    (*len)--;
    buf[*len] = '\0';
}

void de_edit_del_at(char *buf, int *len, int pos) {
    if (!buf || !len || pos < 0 || pos >= *len) return;
    memmove(buf + pos, buf + pos + 1, (size_t)(*len - pos));
    (*len)--;
}

void de_edit_clear(char **buf, int *len, int *cap) {
    if (buf && len && cap && de_edit_ensure(buf, cap, 1)) (*buf)[0] = '\0';
    if (len) *len = 0;
}

bool de_edit_set(char **buf, int *len, int *cap, const char *s) {
    if (!buf || !len || !cap) return false;
    const char *src = s ? s : "";
    int sl = (int)strlen(src);
    if (!de_edit_ensure(buf, cap, sl + 1)) return false;
    memcpy(*buf, src, (size_t)sl + 1u);
    *len = sl;
    return true;
}

typedef struct {
    char *buf;
    int len;
    int cap;
} de_sbuf_t;

static void de_sbuf_free(de_sbuf_t *sb) {
    if (sb->buf) { kfree(sb->buf); sb->buf = NULL; }
    sb->len = 0; sb->cap = 0;
}

static bool de_sbuf_appendf(de_sbuf_t *sb, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0u, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return false; }
    if (!de_edit_ensure(&sb->buf, &sb->cap, sb->len + n + 1)) {
        va_end(ap2);
        return false;
    }
    vsnprintf(sb->buf + sb->len, (size_t)n + 1u, fmt, ap2);
    va_end(ap2);
    sb->len += n;
    return true;
}

char *de_fs_list_dir_alloc(const char *path, int *out_bytes) {
    if (!path || !path[0]) path = "/";
    struct ipo_inode st;
    size_t cap = 4096u;
    if (ipo_fs_stat(path, &st) && (st.mode & IPO_INODE_TYPE_DIR) != 0) {
        size_t need = (size_t)st.size + 1024u;
        if (need > cap) cap = need;
    }
    for (int tries = 0; tries < 8; tries++) {
        char *raw = (char *)kmalloc(cap);
        if (!raw) return NULL;
        int n = ipo_fs_list_dir(path, raw, (int)cap);
        if (n < 0) { kfree(raw); return NULL; }
        if ((size_t)n + 256u < cap || cap >= 4194304u) {
            if (out_bytes) *out_bytes = n;
            return raw;
        }
        kfree(raw);
        cap *= 2u;
    }
    return NULL;
}

char *de_fs_read_text_alloc(const char *path, int *out_len) {
    uint32_t ul = 0u;
    struct ipo_inode st;
    if (!path || !ipo_fs_stat(path, &st) || (st.mode & IPO_INODE_TYPE_DIR) != 0) return NULL;
    if (st.size > 4194304u) return NULL;
    if (st.size == 0u) {
        if (out_len) *out_len = 0;
        return de_strdup("");
    }
    int fd = ipo_fs_open(path);
    if (fd < 0) return NULL;
    uint32_t sz = (uint32_t)st.size;
    char *buf = (char *)kmalloc((size_t)sz + 1u);
    if (!buf) { ipo_fs_close(fd); return NULL; }
    while (ul < sz) {
        int r = ipo_fs_read(fd, buf + ul, sz - ul, ul);
        if (r <= 0) break;
        ul += (uint32_t)r;
    }
    ipo_fs_close(fd);
    buf[ul] = '\0';
    if (out_len) *out_len = (int)ul;
    return buf;
}

static char *de_read_entire_file(const char *path, uint32_t max_bytes, uint32_t *out_len);

bool de_safe_write_text(const char *path, const char *text) {
    if (!path || !text) return false;
    size_t tlen = strlen(text);
    struct ipo_inode st;
    if (ipo_fs_stat(path, &st) && (st.mode & IPO_INODE_TYPE_DIR) == 0 && (size_t)st.size == tlen) {
        if (tlen == 0u) return true;
        if (tlen <= 262144u) {
            uint32_t rlen = 0u;
            char *cur = de_read_entire_file(path, 262144u, &rlen);
            if (cur) {
                bool same = ((size_t)rlen == tlen && memcmp(cur, text, tlen) == 0);
                kfree(cur);
                if (same) return true;
            }
        }
    }
    char *tmp = de_str_fmt("%s.tmp", path);
    if (!tmp) return false;
    if (ipo_fs_stat(tmp, &st)) {
        (void)ipo_fs_delete(tmp);
    }
    if (ipo_fs_create(tmp, IPO_INODE_TYPE_FILE) < 0) {
        kfree(tmp);
        /* Fallback direct truncate+write if tmp cannot be created */
        if (!ipo_fs_stat(path, &st)) (void)ipo_fs_create(path, IPO_INODE_TYPE_FILE);
        else (void)ipo_fs_truncate(path, 0u);
        return ipo_fs_write_text(path, text, false);
    }
    bool ok = ipo_fs_write_text(tmp, text, false);
    if (!ok) {
        (void)ipo_fs_delete(tmp);
        kfree(tmp);
        return false;
    }
    if (ipo_fs_stat(path, &st)) {
        (void)ipo_fs_delete(path);
    }
    if (!ipo_fs_rename(tmp, path)) {
        if (!ipo_fs_stat(path, &st)) (void)ipo_fs_create(path, IPO_INODE_TYPE_FILE);
        else (void)ipo_fs_truncate(path, 0u);
        ok = ipo_fs_write_text(path, text, false);
        (void)ipo_fs_delete(tmp);
    }
    kfree(tmp);
    return ok;
}

static char *de_read_entire_file(const char *path, uint32_t max_bytes, uint32_t *out_len) {
    struct ipo_inode st;
    if (!ipo_fs_stat(path, &st) || (st.mode & IPO_INODE_TYPE_DIR) != 0) return NULL;
    if (st.size == 0u || st.size > max_bytes) return NULL;
    int fd = ipo_fs_open(path);
    if (fd < 0) return NULL;
    uint32_t sz = (uint32_t)st.size;
    char *buf = (char *)kmalloc((size_t)sz + 1u);
    if (!buf) { ipo_fs_close(fd); return NULL; }
    uint32_t off = 0u;
    while (off < sz) {
        int n = ipo_fs_read(fd, buf + off, sz - off, off);
        if (n <= 0) break;
        off += (uint32_t)n;
    }
    ipo_fs_close(fd);
    buf[off] = '\0';
    if (out_len) *out_len = off;
    return buf;
}

void de_ensure_dir(const char *path) {
    struct ipo_inode st;
    if (!ipo_fs_stat(path, &st)) {
        (void)ipo_fs_mkdir(path);
    }
}

/* ============================================================================
 * Path Helpers & True Magic-Byte Type/Executable Detection
 * ============================================================================ */

typedef struct {
    const char *s;
    size_t l;
} de_pseg_t;

char *de_norm_path_alloc(const char *in) {
    if (!in || !in[0]) return de_strdup("/");
    int n = 0, cap = 0;
    de_pseg_t *segs = NULL;
    const char *p = in;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/') p++;
        size_t len = (size_t)(p - start);
        if (len == 1u && start[0] == '.') {
            continue;
        } else if (len == 2u && start[0] == '.' && start[1] == '.') {
            if (n > 0) n--;
        } else {
            if (n >= cap) {
                de_pseg_t *ns = (de_pseg_t *)de_vec_grow(segs, &cap, (int)sizeof(de_pseg_t), 16);
                if (!ns) { if (segs) kfree(segs); return NULL; }
                segs = ns;
            }
            segs[n].s = start;
            segs[n].l = len;
            n++;
        }
    }
    if (n == 0) {
        if (segs) kfree(segs);
        return de_strdup("/");
    }
    size_t total = 0u;
    for (int i = 0; i < n; i++) total += 1u + segs[i].l;
    char *out = (char *)kmalloc(total + 1u);
    if (!out) { kfree(segs); return NULL; }
    size_t pos = 0u;
    for (int i = 0; i < n; i++) {
        out[pos++] = '/';
        memcpy(out + pos, segs[i].s, segs[i].l);
        pos += segs[i].l;
    }
    out[pos] = '\0';
    kfree(segs);
    return out;
}

char *de_join_path_alloc(const char *dir, const char *name) {
    if (!name || !name[0]) return de_norm_path_alloc(dir);
    if (name[0] == '/') return de_norm_path_alloc(name);
    char *raw = de_str_fmt("%s/%s", (dir && dir[0]) ? dir : "/", name);
    if (!raw) return NULL;
    char *norm = de_norm_path_alloc(raw);
    kfree(raw);
    return norm;
}

char *de_parent_path_alloc(const char *path) {
    return de_join_path_alloc(path, "..");
}

void de_norm_path(const char *in, char *out, size_t cap) {
    char *res = de_norm_path_alloc(in);
    de_strlcpy(out, res ? res : "/", cap);
    if (res) kfree(res);
}

void de_join_path(const char *dir, const char *name, char *out, size_t cap) {
    char *res = de_join_path_alloc(dir, name);
    de_strlcpy(out, res ? res : "/", cap);
    if (res) kfree(res);
}

void de_parent_path(const char *path, char *out, size_t cap) {
    char *res = de_parent_path_alloc(path);
    de_strlcpy(out, res ? res : "/", cap);
    if (res) kfree(res);
}

bool de_ends_with_ci(const char *s, const char *ext) {
    if (!s || !ext) return false;
    size_t ls = strlen(s), le = strlen(ext);
    if (ls < le) return false;
    return de_strcasecmp(s + (ls - le), ext) == 0;
}

typedef struct {
    const char *key;
    const char *name_fb;
    const char *dkey;
    const char *desc_fb;
    const char *cmd;
    const char *ico_p;
    uint8_t     ico;
    uint8_t     cat;
} de_builtin_spec_t;

static const de_builtin_spec_t s_builtin_specs[] = {
    { "app.files",    "Files",          "app.files.desc",    "Dynamic IPO_FS File Manager",        "builtin:files",    "/system/icons/files.ico",    DE_ICON_FILES,    DE_CAT_SYS },
    { "app.term",     "Terminal",       "app.term.desc",     "System Console & Shell Commands",    "builtin:terminal", "/system/icons/terminal.ico", DE_ICON_TERM,     DE_CAT_SYS },
    { "app.settings", "Settings",       "app.settings.desc", "Themes, Display, Sound, Input, Ext", "builtin:settings", "/system/icons/settings.ico", DE_ICON_SETTINGS, DE_CAT_SYS },
    { "app.monitor",  "System Monitor", "app.monitor.desc",  "Processes, RAM, Storage & FPS",      "builtin:monitor",  "/system/icons/monitor.ico",  DE_ICON_MONITOR,  DE_CAT_SYS },
    { "app.editor",   "DraftPad",       "app.editor.desc",   "Text, Code, Config & Layout Editor", "builtin:editor",   "/system/icons/editor.ico",   DE_ICON_EDITOR,   DE_CAT_TOOLS },
    { "app.viewer",   "PixView",        "app.viewer.desc",   "View ICO, BMP and PPM Images",       "builtin:viewer",   "/system/icons/viewer.ico",   DE_ICON_IMAGE,    DE_CAT_TOOLS }
};

typedef struct {
    const char *ext;
    uint8_t     icon_kind;
} de_ext_icon_t;

static const de_ext_icon_t s_ext_icons[] = {
    { ".ico",  DE_ICON_IMAGE }, { ".bmp",  DE_ICON_IMAGE }, { ".ppm",  DE_ICON_IMAGE },
    { ".png",  DE_ICON_IMAGE }, { ".jpg",  DE_ICON_IMAGE }, { ".jpeg", DE_ICON_IMAGE },
    { ".gif",  DE_ICON_IMAGE }, { ".tga",  DE_ICON_IMAGE }, { ".webp", DE_ICON_IMAGE },
    { ".hdr",  DE_ICON_IMAGE }, { ".qoi",  DE_ICON_IMAGE }, { ".psd",  DE_ICON_IMAGE },
    { ".avi",  DE_ICON_VIDEO }, { ".mp4",  DE_ICON_VIDEO }, { ".mov",  DE_ICON_VIDEO },
    { ".y4m",  DE_ICON_VIDEO }, { ".fli",  DE_ICON_VIDEO }, { ".flc",  DE_ICON_VIDEO },
    { ".wav",  DE_ICON_AUDIO }, { ".mp3",  DE_ICON_AUDIO }, { ".aac",  DE_ICON_AUDIO },
    { ".aiff", DE_ICON_AUDIO }, { ".m4a",  DE_ICON_AUDIO }, { ".au",   DE_ICON_AUDIO },
    { ".mid",  DE_ICON_AUDIO }, { ".midi", DE_ICON_AUDIO },
    { ".lay",  DE_ICON_LAYOUT }, { ".thm", DE_ICON_THEME },
    { ".cfg",  DE_ICON_CONFIG }, { ".svc", DE_ICON_CONFIG }, { ".lng",  DE_ICON_CONFIG },
    { ".meta", DE_ICON_CONFIG }, { ".ini", DE_ICON_CONFIG },
    { ".c",    DE_ICON_SCRIPT }, { ".h",   DE_ICON_SCRIPT }, { ".cpp",  DE_ICON_SCRIPT },
    { ".py",   DE_ICON_SCRIPT }, { ".lua", DE_ICON_SCRIPT }, { ".sh",   DE_ICON_SCRIPT },
    { ".asm",  DE_ICON_SCRIPT },
    { ".txt",  DE_ICON_DOC },    { ".md",  DE_ICON_DOC },    { ".log",  DE_ICON_DOC }
};

static const de_builtin_spec_t *find_builtin_spec(const char *path) {
    if (!path || strncmp(path, "builtin:", 8) != 0) return NULL;
    for (size_t i = 0; i < sizeof(s_builtin_specs) / sizeof(s_builtin_specs[0]); i++) {
        if (strcmp(path, s_builtin_specs[i].cmd) == 0) return &s_builtin_specs[i];
    }
    return NULL;
}

static uint8_t icon_kind_for_category(uint8_t cat) {
    if (cat == DE_CAT_GAMES) return DE_ICON_GAME;
    if (cat == DE_CAT_DRV)   return DE_ICON_DRV;
    return DE_ICON_APP;
}

static uint8_t classify_ext_icon(const char *path) {
    if (!path) return 0xFFu;
    for (size_t i = 0; i < sizeof(s_ext_icons) / sizeof(s_ext_icons[0]); i++) {
        if (de_ends_with_ci(path, s_ext_icons[i].ext)) return s_ext_icons[i].icon_kind;
    }
    return 0xFFu;
}

static bool str_prefix_title_ci(const char *title, const char *name, size_t *out_len) {
    if (!title || !name) return false;
    size_t n = 0u;
    while (name[n]) {
        char a = title[n], b = name[n];
        if (!a) return false;
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return false;
        n++;
    }
    if (n < 3u) return false;
    char nxt = title[n];
    if (nxt != '\0' && nxt != ' ' && nxt != '-' && nxt != ':' && nxt != '(') return false;
    if (out_len) *out_len = n;
    return true;
}

static const de_app_entry_t *catalog_find_target(const char *target) {
    if (!target || !target[0]) return NULL;
    for (int i = 0; i < g_de.app_count; i++) {
        const de_app_entry_t *a = &g_de.apps[i];
        if ((a->exec_cmd && de_strcasecmp(a->exec_cmd, target) == 0) ||
            (a->name && de_strcasecmp(a->name, target) == 0)) {
            return a;
        }
    }
    if (target[0] != '/') {
        for (int i = 0; i < g_de.app_count; i++) {
            const de_app_entry_t *a = &g_de.apps[i];
            if (a->exec_cmd && de_strcasecmp(de_basename(a->exec_cmd), target) == 0) {
                return a;
            }
        }
    }
    const de_app_entry_t *best = NULL;
    size_t best_len = 0u;
    for (int i = 0; i < g_de.app_count; i++) {
        const de_app_entry_t *a = &g_de.apps[i];
        size_t mlen = 0u;
        if (a->name && str_prefix_title_ci(target, a->name, &mlen) && mlen > best_len) {
            best = a;
            best_len = mlen;
        }
    }
    return best;
}

const char *de_basename(const char *path) {
    if (!path) return "";
    const de_builtin_spec_t *bs = find_builtin_spec(path);
    if (bs) return TR(bs->key, bs->name_fb);
    const char *sl = strrchr(path, '/');
    return (sl && sl[1]) ? (sl + 1) : path;
}

uint8_t de_classify_icon(const char *full_path, bool is_dir) {
    if (!full_path) return DE_ICON_DOC;
    const de_builtin_spec_t *bs = find_builtin_spec(full_path);
    if (bs) return bs->ico;
    if (is_dir) return DE_ICON_DIR;
    if (strncmp(full_path, "/kmods/", 7) == 0 ||
        strncmp(full_path, "/drivers/", 9) == 0 ||
        de_ends_with_ci(full_path, ".kmd")) {
        return DE_ICON_DRV;
    }
    uint8_t ek = classify_ext_icon(full_path);
    if (ek != 0xFFu) return ek;
    if (strcmp(full_path, "/autorun") == 0) return DE_ICON_SCRIPT;
    const de_app_entry_t *app = catalog_find_target(full_path);
    if (app) {
        uint8_t ck = icon_kind_for_category(app->category);
        if (ck != DE_ICON_APP) return ck;
        if (app->icon_kind != DE_ICON_DOC) return app->icon_kind;
        return DE_ICON_APP;
    }
    if (de_strcasestr(full_path, "/games/")) return DE_ICON_GAME;
    if (strncmp(full_path, "/applications/", 14) == 0) return DE_ICON_APP;
    return DE_ICON_DOC;
}

static bool match_binfmt_header(const uint8_t *hdr, uint32_t hlen) {
    /* Safely inspect dynamic kernel g_binfmt_list + built-in shebang/tag headers */
    for (const k_custom_binfmt_t *f = g_binfmt_list; f != NULL; f = f->next) {
        if ((uintptr_t)f < 0x100000u) break;
        if (f->magic && f->magic_len > 0u && f->offset + f->magic_len <= hlen) {
            if (memcmp(hdr + f->offset, f->magic, f->magic_len) == 0) return true;
        }
    }
    if (hlen >= 2u && hdr[0] == '#' && hdr[1] == '!') return true;
    if (hlen >= 7u && memcmp(hdr, "#python", 7) == 0) return true;
    if (hlen >= 4u && memcmp(hdr, "#lua", 4) == 0) return true;
    if (hlen >= 5u && (memcmp(hdr, "//tcc", 5) == 0 || memcmp(hdr, "/*tcc", 5) == 0)) return true;
    if (hlen >= 4u && memcmp(hdr, "\x1bLua", 4) == 0) return true;
    return false;
}

void de_classify_file_magic(const char *full_path, bool is_dir, uint32_t file_size,
                            uint8_t *out_ftype, char *out_lbl, size_t lbl_cap, uint8_t *out_icon) {
    uint8_t icon = de_classify_icon(full_path, is_dir);
    if (is_dir) {
        *out_ftype = DE_FTYPE_DIR;
        de_strlcpy(out_lbl, "Folder", lbl_cap);
        *out_icon = DE_ICON_DIR;
        return;
    }
    if (strncmp(full_path, "builtin:", 8) == 0) {
        *out_ftype = DE_FTYPE_BUILTIN;
        de_strlcpy(out_lbl, "System App", lbl_cap);
        *out_icon = icon;
        return;
    }

    uint8_t hdr[128];
    uint32_t nr = 0u;
    int fd = ipo_fs_open(full_path);
    if (fd >= 0) {
        int r = ipo_fs_read(fd, hdr, (uint32_t)sizeof(hdr), 0u);
        ipo_fs_close(fd);
        if (r > 0) nr = (uint32_t)r;
    }

    if (nr >= 5u && hdr[0] == 0x7Fu && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F') {
        if (hdr[4] == 2u) {
            *out_ftype = DE_FTYPE_ELF64;
            de_strlcpy(out_lbl, "ELF64 App", lbl_cap);
        } else {
            *out_ftype = DE_FTYPE_ELF32;
            de_strlcpy(out_lbl, "ELF32 App", lbl_cap);
        }
        *out_icon = (icon == DE_ICON_DOC) ? DE_ICON_APP : icon;
        return;
    }
    if (nr >= 4u && hdr[0] == 0u && hdr[1] == 0u && hdr[2] == 1u && hdr[3] == 0u &&
        de_ends_with_ci(full_path, ".ico")) {
        *out_ftype = DE_FTYPE_IMAGE;
        de_strlcpy(out_lbl, "ICO Icon", lbl_cap);
        *out_icon = DE_ICON_IMAGE;
        return;
    }
    if (nr >= 2u && hdr[0] == 'B' && hdr[1] == 'M' && de_ends_with_ci(full_path, ".bmp")) {
        *out_ftype = DE_FTYPE_IMAGE;
        de_strlcpy(out_lbl, "BMP Image", lbl_cap);
        *out_icon = DE_ICON_IMAGE;
        return;
    }
    if (nr >= 3u && hdr[0] == 'P' && (hdr[1] == '6' || hdr[1] == '3') &&
        (hdr[2] == '\n' || hdr[2] == ' ' || hdr[2] == '\r')) {
        *out_ftype = DE_FTYPE_IMAGE;
        de_strlcpy(out_lbl, "PPM Image", lbl_cap);
        *out_icon = DE_ICON_IMAGE;
        return;
    }
    if (de_ends_with_ci(full_path, ".lay")) {
        *out_ftype = DE_FTYPE_THEME;
        de_strlcpy(out_lbl, "Layout", lbl_cap);
        *out_icon = DE_ICON_LAYOUT;
        return;
    }
    if (de_ends_with_ci(full_path, ".thm")) {
        *out_ftype = DE_FTYPE_THEME;
        de_strlcpy(out_lbl, "Theme", lbl_cap);
        *out_icon = DE_ICON_THEME;
        return;
    }
    if (match_binfmt_header(hdr, nr)) {
        *out_ftype = DE_FTYPE_BINFMT;
        de_strlcpy(out_lbl, "Script/Exec", lbl_cap);
        *out_icon = DE_ICON_APP;
        return;
    }
    if (strncmp(full_path, "/kmods/", 7) == 0 && !de_ends_with_ci(full_path, ".txt")) {
        *out_ftype = DE_FTYPE_DRV;
        de_strlcpy(out_lbl, "Kernel Module", lbl_cap);
        *out_icon = DE_ICON_DRV;
        return;
    }
    if (strncmp(full_path, "/drivers/", 9) == 0 && !de_ends_with_ci(full_path, ".txt")) {
        *out_ftype = DE_FTYPE_DRV;
        de_strlcpy(out_lbl, "Driver", lbl_cap);
        *out_icon = DE_ICON_DRV;
        return;
    }
    if (strncmp(full_path, "/applications/", 14) == 0 &&
        !de_ends_with_ci(full_path, ".meta") &&
        !de_ends_with_ci(full_path, ".txt") &&
        !de_ends_with_ci(full_path, ".cfg") &&
        file_size >= 64u) {
        /* Verify it is actually binary or valid flat executable, not plain notes */
        bool has_bin = false;
        for (uint32_t i = 0; i < nr; i++) {
            if (hdr[i] == 0u || (hdr[i] < 0x20u && hdr[i] != '\n' && hdr[i] != '\r' && hdr[i] != '\t')) {
                has_bin = true; break;
            }
        }
        if (has_bin) {
            *out_ftype = DE_FTYPE_FLATEXE;
            de_strlcpy(out_lbl, "Executable", lbl_cap);
            *out_icon = (icon == DE_ICON_DOC) ? DE_ICON_APP : icon;
            return;
        }
    }

    /* Inspect byte printability to separate real text from arbitrary binary data */
    uint32_t printable = 0u;
    bool has_nul = false;
    for (uint32_t i = 0; i < nr; i++) {
        uint8_t c = hdr[i];
        if (c == 0u) { has_nul = true; break; }
        if ((c >= 0x20u && c != 0x7Fu) || c == '\n' || c == '\r' || c == '\t') printable++;
    }
    if (nr == 0u || (!has_nul && (printable * 100u >= nr * 85u))) {
        *out_ftype = DE_FTYPE_TEXT;
        de_strlcpy(out_lbl, (icon == DE_ICON_SETTINGS) ? "Config" : "Text File", lbl_cap);
        *out_icon = (icon == DE_ICON_APP) ? DE_ICON_DOC : icon;
    } else {
        *out_ftype = DE_FTYPE_DATA;
        de_strlcpy(out_lbl, "Data File", lbl_cap);
        *out_icon = DE_ICON_DOC;
    }
}

/* ============================================================================
 * Native Multi-Resolution .ICO / .BMP / .PPM Decoder & Bounded Icon Cache
 * ============================================================================ */

void de_icons_seed_defaults(void) {
    de_ensure_dir(DE_ICONS_DIR);
}

void de_icon_cache_clear(void) {
    for (int i = 0; i < g_de.icon_cache_count; i++) {
        if (g_de.icon_cache[i].pixels) kfree(g_de.icon_cache[i].pixels);
        if (g_de.icon_cache[i].name) kfree(g_de.icon_cache[i].name);
        if (g_de.icon_cache[i].file_path) kfree(g_de.icon_cache[i].file_path);
    }
    if (g_de.icon_cache) {
        kfree(g_de.icon_cache);
        g_de.icon_cache = NULL;
    }
    g_de.icon_cache_count = 0;
    g_de.icon_cache_cap = 0;
    g_de.icon_cache_bytes = 0u;
}

static inline uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline int32_t rd_i32(const uint8_t *p) {
    return (int32_t)rd_u32(p);
}

static bool decode_ico_dib_entry(const uint8_t *dib, uint32_t dib_len,
                                 int *out_w, int *out_h, uint32_t **out_px) {
    if (!dib || dib_len < 40u) return false;
    if (dib[0] == 0x89u && dib[1] == 'P' && dib[2] == 'N' && dib[3] == 'G') return false;

    uint32_t bi_size = rd_u32(dib);
    if (bi_size < 40u || bi_size > dib_len) return false;

    int32_t bw_s = rd_i32(dib + 4);
    int32_t bh_s = rd_i32(dib + 8);
    uint16_t bpp = rd_u16(dib + 14);
    uint32_t comp = rd_u32(dib + 16);
    uint32_t clr_used = rd_u32(dib + 32);

    if (bw_s <= 0 || bw_s > 512) return false;
    bool top_down = (bh_s < 0);
    int32_t bh_abs = top_down ? -bh_s : bh_s;
    if (bh_abs < 2 || bh_abs > 1024) return false;
    int w = (int)bw_s;
    int h = (int)(bh_abs / 2);
    if (h <= 0) h = w;
    if (comp != 0u && comp != 3u) return false;
    if (bpp != 32u && bpp != 24u && bpp != 8u && bpp != 4u && bpp != 1u) return false;

    uint32_t masks_extra = (comp == 3u && bi_size == 40u) ? 12u : 0u;
    uint32_t pal_colors = 0u;
    if (bpp <= 8u) {
        pal_colors = (clr_used > 0u && clr_used <= 256u) ? clr_used : (1u << bpp);
    } else if (clr_used > 0u && clr_used <= 256u) {
        pal_colors = clr_used;
    }

    uint32_t pal_off = bi_size + masks_extra;
    uint32_t xor_off = pal_off + pal_colors * 4u;
    uint32_t xor_stride = (uint32_t)((((w * (int)bpp) + 31) / 32) * 4);
    uint32_t xor_size = xor_stride * (uint32_t)h;
    if (xor_off > dib_len || xor_size > dib_len - xor_off) return false;

    uint32_t and_off = xor_off + xor_size;
    uint32_t and_stride = (uint32_t)(((w + 31) / 32) * 4);
    bool has_and = (and_off <= dib_len) && (and_stride * (uint32_t)h <= dib_len - and_off);

    uint32_t *px = (uint32_t *)kmalloc((size_t)w * (size_t)h * sizeof(uint32_t));
    if (!px) return false;

    const uint8_t *pal = dib + pal_off;
    const uint8_t *xor_base = dib + xor_off;
    const uint8_t *and_base = has_and ? (dib + and_off) : NULL;
    bool any_alpha32 = false;

    for (int y = 0; y < h; y++) {
        int src_y = top_down ? y : (h - 1 - y);
        const uint8_t *srow = xor_base + (size_t)src_y * (size_t)xor_stride;
        const uint8_t *arow = and_base ? (and_base + (size_t)src_y * (size_t)and_stride) : NULL;
        for (int x = 0; x < w; x++) {
            uint8_t r = 0, g = 0, b = 0, a = 255;
            if (bpp == 32u) {
                b = srow[x * 4 + 0];
                g = srow[x * 4 + 1];
                r = srow[x * 4 + 2];
                a = srow[x * 4 + 3];
                if (a != 0u) any_alpha32 = true;
            } else if (bpp == 24u) {
                b = srow[x * 3 + 0];
                g = srow[x * 3 + 1];
                r = srow[x * 3 + 2];
            } else if (bpp == 8u) {
                uint8_t idx = srow[x];
                if ((uint32_t)idx < pal_colors) {
                    b = pal[idx * 4u + 0u]; g = pal[idx * 4u + 1u]; r = pal[idx * 4u + 2u];
                }
            } else if (bpp == 4u) {
                uint8_t byte = srow[x >> 1];
                uint8_t idx = (x & 1) ? (byte & 0x0Fu) : ((byte >> 4) & 0x0Fu);
                if ((uint32_t)idx < pal_colors) {
                    b = pal[idx * 4u + 0u]; g = pal[idx * 4u + 1u]; r = pal[idx * 4u + 2u];
                }
            } else {
                uint8_t idx = (srow[x >> 3] & (0x80u >> (x & 7))) ? 1u : 0u;
                if ((uint32_t)idx < pal_colors) {
                    b = pal[idx * 4u + 0u]; g = pal[idx * 4u + 1u]; r = pal[idx * 4u + 2u];
                }
            }

            if (bpp != 32u && arow) {
                if (arow[x >> 3] & (uint8_t)(0x80u >> (x & 7))) a = 0u;
            }
            px[y * w + x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }

    if (bpp == 32u && !any_alpha32) {
        for (int y = 0; y < h; y++) {
            int src_y = top_down ? y : (h - 1 - y);
            const uint8_t *arow = and_base ? (and_base + (size_t)src_y * (size_t)and_stride) : NULL;
            for (int x = 0; x < w; x++) {
                uint8_t a = 255u;
                if (arow && (arow[x >> 3] & (uint8_t)(0x80u >> (x & 7)))) a = 0u;
                px[y * w + x] = (px[y * w + x] & 0x00FFFFFFu) | ((uint32_t)a << 24);
            }
        }
    }

    *out_w = w;
    *out_h = h;
    *out_px = px;
    return true;
}

static bool parse_ico_buffer(const uint8_t *buf, uint32_t len, int want_sz,
                             int *out_w, int *out_h, uint32_t **out_px) {
    if (!buf || len < 22u) return false;
    uint16_t reserved = rd_u16(buf + 0);
    uint16_t type = rd_u16(buf + 2);
    uint16_t count = rd_u16(buf + 4);
    if (reserved != 0u || (type != 1u && type != 2u) || count == 0u || count > 64u) return false;
    if (6u + (uint32_t)count * 16u > len) return false;

    int target = (want_sz > 0) ? want_sz : 32;
    int best_idx = -1;
    int best_score = 0x7FFFFFFF;
    uint16_t best_bpp = 0u;

    for (uint16_t i = 0u; i < count; i++) {
        const uint8_t *ent = buf + 6u + (size_t)i * 16u;
        int ew = (ent[0] == 0u) ? 256 : (int)ent[0];
        uint16_t ebpp = rd_u16(ent + 6);
        uint32_t esz = rd_u32(ent + 8);
        uint32_t eoff = rd_u32(ent + 12);
        if (esz < 40u || eoff >= len || esz > len - eoff) continue;

        const uint8_t *dib = buf + eoff;
        if (dib[0] == 0x89u && dib[1] == 'P' && dib[2] == 'N' && dib[3] == 'G') continue;
        uint32_t bi_size = rd_u32(dib);
        if (bi_size < 40u || bi_size > esz) continue;
        int32_t dw = rd_i32(dib + 4);
        if (dw > 0 && dw <= 512) ew = (int)dw;
        uint16_t dib_bpp = rd_u16(dib + 14);
        if (dib_bpp > 0u) ebpp = dib_bpp;

        int score = (ew >= target) ? (ew - target) : (10000 + (target - ew));
        if (score < best_score || (score == best_score && ebpp > best_bpp)) {
            best_score = score;
            best_bpp = ebpp;
            best_idx = (int)i;
        }
    }

    if (best_idx < 0) return false;
    const uint8_t *bent = buf + 6u + (size_t)best_idx * 16u;
    uint32_t bsz = rd_u32(bent + 8);
    uint32_t boff = rd_u32(bent + 12);
    return decode_ico_dib_entry(buf + boff, bsz, out_w, out_h, out_px);
}

static bool parse_image_file(const char *path, int want_sz,
                             int *out_w, int *out_h, uint32_t **out_px, uint32_t *out_fsize) {
    struct ipo_inode st;
    if (!ipo_fs_stat(path, &st) || (st.mode & IPO_INODE_TYPE_DIR) != 0) return false;
    if (st.size < 16u || st.size > 1048576u) return false;
    uint32_t len = 0u;
    uint8_t *buf = (uint8_t *)de_read_entire_file(path, 1048576u, &len);
    if (!buf) return false;

    if (out_fsize) *out_fsize = (uint32_t)st.size;

    if (len >= 22u && buf[0] == 0u && buf[1] == 0u && (buf[2] == 1u || buf[2] == 2u) && buf[3] == 0u) {
        bool ok = parse_ico_buffer(buf, len, want_sz, out_w, out_h, out_px);
        kfree(buf);
        return ok;
    }

    if (len >= 54u && buf[0] == 'B' && buf[1] == 'M') {
        uint32_t off = rd_u32(buf + 10);
        int32_t bw = rd_i32(buf + 18);
        int32_t bh = rd_i32(buf + 22);
        uint16_t bpp = rd_u16(buf + 28);
        bool top_down = (bh < 0);
        int h = top_down ? -bh : bh;
        int w = bw;
        if (w <= 0 || h <= 0 || w > 512 || h > 512 || (bpp != 24u && bpp != 32u)) {
            kfree(buf); return false;
        }
        int row_bytes = (((w * (int)bpp) + 31) / 32) * 4;
        if (off > len || (uint32_t)row_bytes * (uint32_t)h > len - off) { kfree(buf); return false; }
        uint32_t *px = (uint32_t *)kmalloc((size_t)w * (size_t)h * sizeof(uint32_t));
        if (!px) { kfree(buf); return false; }
        for (int y = 0; y < h; y++) {
            int src_y = top_down ? y : (h - 1 - y);
            const uint8_t *srow = buf + off + (size_t)src_y * (size_t)row_bytes;
            for (int x = 0; x < w; x++) {
                if (bpp == 24u) {
                    uint8_t b = srow[x * 3 + 0], g = srow[x * 3 + 1], r = srow[x * 3 + 2];
                    uint32_t c = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                    px[y * w + x] = (c == 0u) ? 0x00000000u : (0xFF000000u | c);
                } else {
                    uint8_t b = srow[x * 4 + 0], g = srow[x * 4 + 1], r = srow[x * 4 + 2], a = srow[x * 4 + 3];
                    px[y * w + x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
            }
        }
        kfree(buf);
        *out_w = w; *out_h = h; *out_px = px;
        return true;
    }

    if (len >= 9u && buf[0] == 'P' && buf[1] == '6') {
        size_t i = 2u;
        int vals[3] = {0, 0, 0};
        for (int vi = 0; vi < 3; vi++) {
            while (i < len && (buf[i] <= ' ' || buf[i] == '#')) {
                if (buf[i] == '#') { while (i < len && buf[i] != '\n') i++; }
                else i++;
            }
            while (i < len && buf[i] >= '0' && buf[i] <= '9') {
                vals[vi] = vals[vi] * 10 + (buf[i] - '0');
                i++;
            }
        }
        if (i < len) i++;
        int w = vals[0], h = vals[1];
        if (w <= 0 || h <= 0 || w > 512 || h > 512 || vals[2] <= 0 ||
            i + (size_t)w * (size_t)h * 3u > len) {
            kfree(buf); return false;
        }
        uint32_t *px = (uint32_t *)kmalloc((size_t)w * (size_t)h * sizeof(uint32_t));
        if (!px) { kfree(buf); return false; }
        const uint8_t *rgb = buf + i;
        for (int p = 0; p < w * h; p++) {
            px[p] = 0xFF000000u | ((uint32_t)rgb[p * 3] << 16) | ((uint32_t)rgb[p * 3 + 1] << 8) | (uint32_t)rgb[p * 3 + 2];
        }
        kfree(buf);
        *out_w = w; *out_h = h; *out_px = px;
        return true;
    }

    kfree(buf);
    return false;
}

static int norm_ico_req_sz(int want_sz) {
    if (want_sz <= 0) return 32;
    if (want_sz <= 20) return 16;
    if (want_sz <= 36) return 32;
    return 48;
}

const de_icon_bmp_t *de_icon_get_sized_cached(const char *path, int want_sz) {
    if (!path || !path[0]) return NULL;
    int req = norm_ico_req_sz(want_sz);
    uint32_t now = timer_millis();

    for (int i = 0; i < g_de.icon_cache_count; i++) {
        if (g_de.icon_cache[i].req_sz == req &&
            strcmp(DE_S(g_de.icon_cache[i].file_path), path) == 0) {
            g_de.icon_cache[i].last_use_ms = now;
            return g_de.icon_cache[i].pixels ? &g_de.icon_cache[i] : NULL;
        }
    }

    const char *load_path = path;
    char alt_buf[160];
    alt_buf[0] = '\0';
    struct ipo_inode tst;
    if (!ipo_fs_stat(path, &tst) && de_ends_with_ci(path, ".bmp")) {
        size_t pl = strlen(path);
        if (pl + 1u < sizeof(alt_buf)) {
            memcpy(alt_buf, path, pl - 4u);
            memcpy(alt_buf + (pl - 4u), ".ico", 5u);
            load_path = alt_buf;
        }
    }

    int w = 0, h = 0;
    uint32_t *px = NULL;
    uint32_t fsize = 0u;
    bool ok = parse_image_file(load_path, req, &w, &h, &px, &fsize);

    size_t add_bytes = ok ? ((size_t)w * (size_t)h * sizeof(uint32_t)) : 0u;
    while ((g_de.icon_cache_bytes + add_bytes > (2u * 1024u * 1024u) ||
            (!ok && g_de.icon_cache_count >= 256)) && g_de.icon_cache_count > 0) {
        int oldest = 0;
        for (int i = 1; i < g_de.icon_cache_count; i++) {
            if (g_de.icon_cache[i].last_use_ms < g_de.icon_cache[oldest].last_use_ms) oldest = i;
        }
        size_t rm_bytes = g_de.icon_cache[oldest].pixels
                        ? ((size_t)g_de.icon_cache[oldest].w * (size_t)g_de.icon_cache[oldest].h * sizeof(uint32_t))
                        : 0u;
        if (g_de.icon_cache[oldest].pixels) kfree(g_de.icon_cache[oldest].pixels);
        if (g_de.icon_cache[oldest].name) kfree(g_de.icon_cache[oldest].name);
        if (g_de.icon_cache[oldest].file_path) kfree(g_de.icon_cache[oldest].file_path);
        g_de.icon_cache_bytes = (g_de.icon_cache_bytes >= rm_bytes) ? (g_de.icon_cache_bytes - rm_bytes) : 0u;
        for (int j = oldest; j + 1 < g_de.icon_cache_count; j++) {
            g_de.icon_cache[j] = g_de.icon_cache[j + 1];
        }
        g_de.icon_cache_count--;
    }

    if (g_de.icon_cache_count >= g_de.icon_cache_cap) {
        de_icon_bmp_t *ni = (de_icon_bmp_t *)de_vec_grow(g_de.icon_cache, &g_de.icon_cache_cap,
                                                         (int)sizeof(de_icon_bmp_t), 32);
        if (!ni) { if (px) kfree(px); return NULL; }
        g_de.icon_cache = ni;
    }

    de_icon_bmp_t *slot = &g_de.icon_cache[g_de.icon_cache_count++];
    memset(slot, 0, sizeof(*slot));
    slot->name = de_strdup(de_basename(path));
    slot->file_path = de_strdup(path);
    slot->w = ok ? w : 0;
    slot->h = ok ? h : 0;
    slot->req_sz = req;
    slot->pixels = ok ? px : NULL;
    slot->last_use_ms = now;
    slot->file_size = fsize;
    g_de.icon_cache_bytes += add_bytes;
    return ok ? slot : NULL;
}

const de_icon_bmp_t *de_icon_get_cached(const char *path) {
    return de_icon_get_sized_cached(path, 32);
}

static bool probe_ico_path(const char *candidate, char *buf, size_t cap) {
    if (!candidate || !candidate[0]) return false;
    if (de_icon_get_sized_cached(candidate, 32) != NULL) {
        de_strlcpy(buf, candidate, cap);
        return true;
    }
    return false;
}

static void build_norm_stem(const char *base, char *out, size_t cap,
                            bool plus_to_x, bool first_word_only) {
    if (!base || !out || cap == 0u) return;
    size_t si = 0u, wi = 0u;
    bool prev_sep = false;
    while (base[wi] && si + 1u < cap) {
        char c = base[wi++];
        if (first_word_only && (c == ' ' || c == ':' || c == '-')) break;
        if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
        if (plus_to_x && c == '+') c = 'x';
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out[si++] = c;
            prev_sep = false;
        } else if (si > 0u && !prev_sep) {
            out[si++] = '_';
            prev_sep = true;
        }
    }
    while (si > 0u && out[si - 1u] == '_') si--;
    out[si] = '\0';
}

static bool is_shared_root_dir(const char *dir) {
    static const char *const k_shared[] = {
        "/", "/applications", "/apps", "/kmods", "/drivers", "/system", "/system/meta",
        "/home", "/home/user", "/home/user/Desktop", "/home/user/Documents",
        "/home/user/Downloads", "/home/user/Pictures", "/home/user/Music",
        "/home/user/Videos", "/saves"
    };
    for (size_t i = 0; i < sizeof(k_shared) / sizeof(k_shared[0]); i++) {
        if (strcmp(dir, k_shared[i]) == 0) return true;
    }
    return false;
}

static bool probe_sidecar_icon(const char *path, char *buf, size_t cap) {
    char probe[256];
    size_t pl = strlen(path);
    if (pl > 1u && pl + 5u < sizeof(probe)) {
        snprintf(probe, sizeof(probe), "%s.ico", path);
        if (probe_ico_path(probe, buf, cap)) return true;
    }
    const char *sl = strrchr(path, '/');
    if (sl && sl > path) {
        size_t dl = (size_t)(sl - path);
        if (dl > 0u && dl + 10u < sizeof(probe)) {
            char dir[240];
            if (dl < sizeof(dir)) {
                memcpy(dir, path, dl);
                dir[dl] = '\0';
                if (!is_shared_root_dir(dir)) {
                    snprintf(probe, sizeof(probe), "%s/icon.ico", dir);
                    if (probe_ico_path(probe, buf, cap)) return true;
                }
            }
        }
    }
    return false;
}

static bool probe_system_stem_icon(const char *base, char *buf, size_t cap) {
    char stem_full[64], stem_x[64], stem_tok[64], probe[128];
    build_norm_stem(base, stem_full, sizeof(stem_full), false, false);
    if (stem_full[0]) {
        snprintf(probe, sizeof(probe), "/system/icons/%s.ico", stem_full);
        if (probe_ico_path(probe, buf, cap)) return true;
    }
    if (strchr(base, '+') != NULL) {
        build_norm_stem(base, stem_x, sizeof(stem_x), true, false);
        if (stem_x[0] && strcmp(stem_x, stem_full) != 0) {
            snprintf(probe, sizeof(probe), "/system/icons/%s.ico", stem_x);
            if (probe_ico_path(probe, buf, cap)) return true;
        }
    }
    build_norm_stem(base, stem_tok, sizeof(stem_tok), false, true);
    if (stem_tok[0] && strcmp(stem_tok, stem_full) != 0) {
        snprintf(probe, sizeof(probe), "/system/icons/%s.ico", stem_tok);
        if (probe_ico_path(probe, buf, cap)) return true;
    }
    return false;
}

const char *de_icon_path_for_target(const char *target, bool is_dir, uint8_t kind,
                                    char *buf, size_t cap) {
    if (!buf || cap < 32u) return "/system/icons/app.ico";
    buf[0] = '\0';

    if (is_dir) {
        if (target && target[0] == '/' && strcmp(target, "/") != 0) {
            char dprobe[256];
            snprintf(dprobe, sizeof(dprobe), "%s/icon.ico", target);
            if (probe_ico_path(dprobe, buf, cap)) return buf;
        }
        de_strlcpy(buf, "/system/icons/folder.ico", cap);
        return buf;
    }

    if (target && target[0]) {
        const de_builtin_spec_t *bs = find_builtin_spec(target);
        if (bs) {
            de_strlcpy(buf, bs->ico_p, cap);
            return buf;
        }
        if (strncmp(target, "builtin:", 8) == 0 && target[8]) {
            char bprobe[112];
            snprintf(bprobe, sizeof(bprobe), "/system/icons/%s.ico", target + 8);
            if (probe_ico_path(bprobe, buf, cap)) return buf;
        }

        if (de_ends_with_ci(target, ".ico") || de_ends_with_ci(target, ".bmp") || de_ends_with_ci(target, ".ppm")) {
            de_strlcpy(buf, target, cap);
            return buf;
        }

        /* Dynamic metadata lookup (.meta / catalog entries & window title prefix) */
        const de_app_entry_t *app = catalog_find_target(target);
        if (app) {
            if (app->icon_path && app->icon_path[0] && probe_ico_path(app->icon_path, buf, cap)) {
                return buf;
            }
            uint8_t ck = icon_kind_for_category(app->category);
            if (kind == DE_ICON_DOC || ck != DE_ICON_APP) kind = ck;
        }

        /* Document / media / config / script formats resolve directly by type */
        uint8_t ext_kind = classify_ext_icon(target);
        if (ext_kind != 0xFFu || strcmp(target, "/autorun") == 0) {
            if (de_ends_with_ci(target, ".mid") || de_ends_with_ci(target, ".midi")) {
                return probe_ico_path("/system/icons/midi.ico", buf, cap)
                     ? buf : (de_strlcpy(buf, "/system/icons/audio.ico", cap), buf);
            }
            kind = (ext_kind != 0xFFu) ? ext_kind : DE_ICON_SCRIPT;
        } else {
            /* Zero-hardcode sidecar and stem discovery for executables/custom apps */
            if (target[0] == '/' && probe_sidecar_icon(target, buf, cap)) return buf;
            const char *base = de_basename(target);
            if (base && base[0] && probe_system_stem_icon(base, buf, cap)) return buf;
            kind = (kind == DE_ICON_DOC) ? de_classify_icon(target, false) : kind;
        }
    }

    switch (kind) {
    case DE_ICON_FILES:    de_strlcpy(buf, "/system/icons/files.ico", cap); break;
    case DE_ICON_TERM:     de_strlcpy(buf, "/system/icons/terminal.ico", cap); break;
    case DE_ICON_SETTINGS: de_strlcpy(buf, "/system/icons/settings.ico", cap); break;
    case DE_ICON_DIR:      de_strlcpy(buf, "/system/icons/folder.ico", cap); break;
    case DE_ICON_GAME:     de_strlcpy(buf, "/system/icons/game.ico", cap); break;
    case DE_ICON_DRV:      de_strlcpy(buf, "/system/icons/driver.ico", cap); break;
    case DE_ICON_MONITOR:  de_strlcpy(buf, "/system/icons/monitor.ico", cap); break;
    case DE_ICON_EDITOR:   de_strlcpy(buf, "/system/icons/editor.ico", cap); break;
    case DE_ICON_IMAGE:    de_strlcpy(buf, "/system/icons/image.ico", cap); break;
    case DE_ICON_POWER:    de_strlcpy(buf, "/system/icons/power.ico", cap); break;
    case DE_ICON_VIDEO:    de_strlcpy(buf, "/system/icons/video.ico", cap); break;
    case DE_ICON_AUDIO:    de_strlcpy(buf, "/system/icons/audio.ico", cap); break;
    case DE_ICON_CONFIG:   de_strlcpy(buf, "/system/icons/config.ico", cap); break;
    case DE_ICON_SCRIPT:   de_strlcpy(buf, "/system/icons/script.ico", cap); break;
    case DE_ICON_THEME:    de_strlcpy(buf, "/system/icons/theme.ico", cap); break;
    case DE_ICON_LAYOUT:   de_strlcpy(buf, "/system/icons/layout.ico", cap); break;
    case DE_ICON_APP:      de_strlcpy(buf, "/system/icons/app.ico", cap); break;
    default:               de_strlcpy(buf, "/system/icons/doc.ico", cap); break;
    }
    return buf;
}

/* ============================================================================
 * Theme System (/system/themes)
 * ============================================================================ */

static const de_theme_t s_builtin_themes[4] = {
    {
        .name = (char *)(uintptr_t)"Dusk Slate", .wp_mode = 0u, .wp_grid = 0u,
        .bg_top = 0xFF0E1420u, .bg_bot = 0xFF1A2840u, .bg_glow = 0xFF2860A8u,
        .panel_bg = 0xFF141923u, .panel_border = 0xFF2A3447u, .panel_highlight = 0xFF2D3E58u,
        .btn_idle = 0xFF202736u, .btn_hover = 0xFF2C384Eu, .btn_active = 0xFF314462u,
        .btn_close_bg = 0xFFC42B1Cu, .btn_close_fg = 0xFFFFFFFFu,
        .accent = 0xFF3584E4u, .accent_hi = 0xFF60A8FFu,
        .orange = 0xFFE95420u, .green = 0xFF3FB950u, .amber = 0xFFE5A50Au, .red = 0xFFE05252u,
        .win_bg = 0xFF1A1F29u, .win_hdr_act = 0xFF232B3Bu, .win_hdr_idle = 0xFF1D222Eu,
        .win_border = 0xFF38445Au, .win_active_border = 0xFF4C8BE0u,
        .text = 0xFFF2F6FCu, .text_dim = 0xFF9AA8BCu, .text_muted = 0xFF6B788Cu,
        .desktop_sel_bg = 0xFF2A3C58u, .desktop_sel_border = 0xFF60A8FFu,
        .desktop_text = 0xFFF6F9FFu, .desktop_text_shadow = 0xFF060A12u,
        .sidebar_bg = 0xFF161B25u, .start_footer_bg = 0xFF11161Fu, .search_bg = 0xFF0E131Cu,
        .list_alt = 0xFF1F2633u, .term_bg = 0xFF0C0F14u
    },
    {
        .name = (char *)(uintptr_t)"Obsidian Amber", .wp_mode = 1u, .wp_grid = 0u,
        .bg_top = 0xFF121010u, .bg_bot = 0xFF241D17u, .bg_glow = 0xFF8C5318u,
        .panel_bg = 0xFF171412u, .panel_border = 0xFF362C24u, .panel_highlight = 0xFF453628u,
        .btn_idle = 0xFF241E1Au, .btn_hover = 0xFF342B24u, .btn_active = 0xFF453628u,
        .btn_close_bg = 0xFFC42B1Cu, .btn_close_fg = 0xFFFFFFFFu,
        .accent = 0xFFE59819u, .accent_hi = 0xFFFFBA49u,
        .orange = 0xFFE95420u, .green = 0xFF52C462u, .amber = 0xFFFFC13Bu, .red = 0xFFE05252u,
        .win_bg = 0xFF1A1715u, .win_hdr_act = 0xFF28221Du, .win_hdr_idle = 0xFF1E1A17u,
        .win_border = 0xFF46392Eu, .win_active_border = 0xFFE59819u,
        .text = 0xFFF8F3ECu, .text_dim = 0xFFB8ACA0u, .text_muted = 0xFF7D7267u,
        .desktop_sel_bg = 0xFF423222u, .desktop_sel_border = 0xFFFFBA49u,
        .desktop_text = 0xFFFAF5EEu, .desktop_text_shadow = 0xFF080605u,
        .sidebar_bg = 0xFF151311u, .start_footer_bg = 0xFF110E0Cu, .search_bg = 0xFF0E0B0Au,
        .list_alt = 0xFF211C19u, .term_bg = 0xFF0D0B0Au
    },
    {
        .name = (char *)(uintptr_t)"Cobalt Pulse", .wp_mode = 2u, .wp_grid = 1u,
        .bg_top = 0xFF0C1222u, .bg_bot = 0xFF16274Eu, .bg_glow = 0xFF2E6AF0u,
        .panel_bg = 0xFF10172Bu, .panel_border = 0xFF25375Eu, .panel_highlight = 0xFF2E4980u,
        .btn_idle = 0xFF1A2644u, .btn_hover = 0xFF243760u, .btn_active = 0xFF2E4980u,
        .btn_close_bg = 0xFFC42B1Cu, .btn_close_fg = 0xFFFFFFFFu,
        .accent = 0xFF4EA1FFu, .accent_hi = 0xFF84C1FFu,
        .orange = 0xFFFF7846u, .green = 0xFF38D399u, .amber = 0xFFF5B731u, .red = 0xFFF05E5Eu,
        .win_bg = 0xFF131B30u, .win_hdr_act = 0xFF1D2948u, .win_hdr_idle = 0xFF161F36u,
        .win_border = 0xFF34497Au, .win_active_border = 0xFF4EA1FFu,
        .text = 0xFFEEF4FFu, .text_dim = 0xFF96AAD0u, .text_muted = 0xFF60749Eu,
        .desktop_sel_bg = 0xFF253D6Eu, .desktop_sel_border = 0xFF84C1FFu,
        .desktop_text = 0xFFF0F6FFu, .desktop_text_shadow = 0xFF050812u,
        .sidebar_bg = 0xFF0F1627u, .start_footer_bg = 0xFF0B1120u, .search_bg = 0xFF090E1Bu,
        .list_alt = 0xFF17213Bu, .term_bg = 0xFF090D18u
    },
    {
        .name = (char *)(uintptr_t)"Frosted Ash", .wp_mode = 0u, .wp_grid = 0u,
        .bg_top = 0xFFC8D4E6u, .bg_bot = 0xFFDDE5F0u, .bg_glow = 0xFFA2BCE0u,
        .panel_bg = 0xFFE3E9F2u, .panel_border = 0xFFB0BDD0u, .panel_highlight = 0xFFC2D1E6u,
        .btn_idle = 0xFFD2DBE8u, .btn_hover = 0xFFC0CCE0u, .btn_active = 0xFFABC0E0u,
        .btn_close_bg = 0xFFC42B1Cu, .btn_close_fg = 0xFFFFFFFFu,
        .accent = 0xFF2563EBu, .accent_hi = 0xFF1D4ED8u,
        .orange = 0xFFD9480Fu, .green = 0xFF15803Du, .amber = 0xFFB45309u, .red = 0xFFDC2626u,
        .win_bg = 0xFFF4F7FBu, .win_hdr_act = 0xFFDCE4F0u, .win_hdr_idle = 0xFFE6ECF4u,
        .win_border = 0xFF9EB0C7u, .win_active_border = 0xFF2563EBu,
        .text = 0xFF141B26u, .text_dim = 0xFF475569u, .text_muted = 0xFF64748Bu,
        .desktop_sel_bg = 0xFFABC0E0u, .desktop_sel_border = 0xFF2563EBu,
        .desktop_text = 0xFFF8FAFFu, .desktop_text_shadow = 0xFF142032u,
        .sidebar_bg = 0xFFEAEFF6u, .start_footer_bg = 0xFFD9E2EEu, .search_bg = 0xFFFFFFFFu,
        .list_alt = 0xFFEBF0F7u, .term_bg = 0xFF11161Fu
    }
};

static uint32_t parse_hex_color(const char *s, uint32_t fb) {
    if (!s) return fb;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    else if (s[0] == '#') s += 1;
    uint32_t v = 0u;
    int digits = 0;
    while ((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f') || (*s >= 'A' && *s <= 'F')) {
        uint32_t d = (*s <= '9') ? (uint32_t)(*s - '0')
                   : (uint32_t)(de_tolower(*s) - 'a' + 10);
        v = (v << 4) | d;
        digits++;
        s++;
    }
    if (digits == 6) v |= 0xFF000000u;
    return (digits >= 6) ? v : fb;
}

bool de_theme_assign(de_theme_t *dst, const de_theme_t *src) {
    if (!dst || !src) return false;
    char *nn = de_strdup(src->name ? src->name : "Custom");
    if (!nn) return false;
    if (dst->name) kfree(dst->name);
    *dst = *src;
    dst->name = nn;
    return true;
}

void de_theme_free(de_theme_t *t) {
    if (t && t->name) {
        kfree(t->name);
        t->name = NULL;
    }
}

static char *next_line_copy(const char **p_inout, char **scratch, int *scratch_cap) {
    const char *p = *p_inout;
    if (!p || !*p) return NULL;
    const char *eol = strchr(p, '\n');
    size_t len = eol ? (size_t)(eol - p) : strlen(p);
    while (len > 0u && (p[len - 1u] == '\r' || p[len - 1u] == ' ')) len--;
    if (!de_edit_ensure(scratch, scratch_cap, (int)len + 1)) return NULL;
    if (len > 0u) memcpy(*scratch, p, len);
    (*scratch)[len] = '\0';
    *p_inout = eol ? (eol + 1) : (p + strlen(p));
    return *scratch;
}

static bool theme_save_file(const char *path, const de_theme_t *t) {
    char *buf = de_str_fmt(
        "# IPO_OS Theme Definition\n"
        "name=%s\nwp_mode=%u\nwp_grid=%u\n"
        "bg_top=0x%08X\nbg_bot=0x%08X\nbg_glow=0x%08X\n"
        "panel_bg=0x%08X\npanel_border=0x%08X\npanel_highlight=0x%08X\n"
        "btn_idle=0x%08X\nbtn_hover=0x%08X\nbtn_active=0x%08X\n"
        "btn_close_bg=0x%08X\nbtn_close_fg=0x%08X\n"
        "accent=0x%08X\naccent_hi=0x%08X\n"
        "orange=0x%08X\ngreen=0x%08X\namber=0x%08X\nred=0x%08X\n"
        "win_bg=0x%08X\nwin_hdr_act=0x%08X\nwin_hdr_idle=0x%08X\n"
        "win_border=0x%08X\nwin_active_border=0x%08X\n"
        "text=0x%08X\ntext_dim=0x%08X\ntext_muted=0x%08X\n"
        "desktop_sel_bg=0x%08X\ndesktop_sel_border=0x%08X\n"
        "desktop_text=0x%08X\ndesktop_text_shadow=0x%08X\n"
        "sidebar_bg=0x%08X\nstart_footer_bg=0x%08X\nsearch_bg=0x%08X\n"
        "list_alt=0x%08X\nterm_bg=0x%08X\n",
        DE_S(t->name), (unsigned)t->wp_mode, (unsigned)t->wp_grid,
        t->bg_top, t->bg_bot, t->bg_glow,
        t->panel_bg, t->panel_border, t->panel_highlight,
        t->btn_idle, t->btn_hover, t->btn_active,
        t->btn_close_bg, t->btn_close_fg,
        t->accent, t->accent_hi,
        t->orange, t->green, t->amber, t->red,
        t->win_bg, t->win_hdr_act, t->win_hdr_idle,
        t->win_border, t->win_active_border,
        t->text, t->text_dim, t->text_muted,
        t->desktop_sel_bg, t->desktop_sel_border,
        t->desktop_text, t->desktop_text_shadow,
        t->sidebar_bg, t->start_footer_bg, t->search_bg,
        t->list_alt, t->term_bg);
    if (!buf) return false;
    bool ok = de_safe_write_text(path, buf);
    kfree(buf);
    return ok;
}

static bool theme_load_file(const char *path, de_theme_t *out) {
    memset(out, 0, sizeof(*out));
    if (!de_theme_assign(out, &s_builtin_themes[0])) return false;
    char *txt = de_read_entire_file(path, 65536u, NULL);
    if (!txt) { de_theme_free(out); return false; }
    bool has_grid = false, has_phl = false, has_wab = false, has_dsel = false,
         has_dselb = false, has_sf = false, has_sbg = false;
    const char *p = txt;
    char *line = NULL; int lcap = 0;
    while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
        if (line[0] && line[0] != '#') {
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                const char *k = line, *v = eq + 1;
                if (strcmp(k, "name") == 0) (void)de_set_str(&out->name, v);
                else if (strcmp(k, "wp_mode") == 0) out->wp_mode = (uint32_t)(v[0] - '0');
                else if (strcmp(k, "wp_grid") == 0) { out->wp_grid = (uint32_t)(v[0] != '0'); has_grid = true; }
                else if (strcmp(k, "bg_top") == 0) out->bg_top = parse_hex_color(v, out->bg_top);
                else if (strcmp(k, "bg_bot") == 0) out->bg_bot = parse_hex_color(v, out->bg_bot);
                else if (strcmp(k, "bg_glow") == 0) out->bg_glow = parse_hex_color(v, out->bg_glow);
                else if (strcmp(k, "panel_bg") == 0) out->panel_bg = parse_hex_color(v, out->panel_bg);
                else if (strcmp(k, "panel_border") == 0) out->panel_border = parse_hex_color(v, out->panel_border);
                else if (strcmp(k, "panel_highlight") == 0) { out->panel_highlight = parse_hex_color(v, out->panel_highlight); has_phl = true; }
                else if (strcmp(k, "btn_idle") == 0) out->btn_idle = parse_hex_color(v, out->btn_idle);
                else if (strcmp(k, "btn_hover") == 0) out->btn_hover = parse_hex_color(v, out->btn_hover);
                else if (strcmp(k, "btn_active") == 0) out->btn_active = parse_hex_color(v, out->btn_active);
                else if (strcmp(k, "btn_close_bg") == 0) out->btn_close_bg = parse_hex_color(v, out->btn_close_bg);
                else if (strcmp(k, "btn_close_fg") == 0) out->btn_close_fg = parse_hex_color(v, out->btn_close_fg);
                else if (strcmp(k, "accent") == 0) out->accent = parse_hex_color(v, out->accent);
                else if (strcmp(k, "accent_hi") == 0) out->accent_hi = parse_hex_color(v, out->accent_hi);
                else if (strcmp(k, "orange") == 0) out->orange = parse_hex_color(v, out->orange);
                else if (strcmp(k, "green") == 0) out->green = parse_hex_color(v, out->green);
                else if (strcmp(k, "amber") == 0) out->amber = parse_hex_color(v, out->amber);
                else if (strcmp(k, "red") == 0) out->red = parse_hex_color(v, out->red);
                else if (strcmp(k, "win_bg") == 0) out->win_bg = parse_hex_color(v, out->win_bg);
                else if (strcmp(k, "win_hdr_act") == 0) out->win_hdr_act = parse_hex_color(v, out->win_hdr_act);
                else if (strcmp(k, "win_hdr_idle") == 0) out->win_hdr_idle = parse_hex_color(v, out->win_hdr_idle);
                else if (strcmp(k, "win_border") == 0) out->win_border = parse_hex_color(v, out->win_border);
                else if (strcmp(k, "win_active_border") == 0) { out->win_active_border = parse_hex_color(v, out->win_active_border); has_wab = true; }
                else if (strcmp(k, "text") == 0) out->text = parse_hex_color(v, out->text);
                else if (strcmp(k, "text_dim") == 0) out->text_dim = parse_hex_color(v, out->text_dim);
                else if (strcmp(k, "text_muted") == 0) out->text_muted = parse_hex_color(v, out->text_muted);
                else if (strcmp(k, "desktop_sel_bg") == 0) { out->desktop_sel_bg = parse_hex_color(v, out->desktop_sel_bg); has_dsel = true; }
                else if (strcmp(k, "desktop_sel_border") == 0) { out->desktop_sel_border = parse_hex_color(v, out->desktop_sel_border); has_dselb = true; }
                else if (strcmp(k, "desktop_text") == 0) out->desktop_text = parse_hex_color(v, out->desktop_text);
                else if (strcmp(k, "desktop_text_shadow") == 0) out->desktop_text_shadow = parse_hex_color(v, out->desktop_text_shadow);
                else if (strcmp(k, "sidebar_bg") == 0) out->sidebar_bg = parse_hex_color(v, out->sidebar_bg);
                else if (strcmp(k, "start_footer_bg") == 0) { out->start_footer_bg = parse_hex_color(v, out->start_footer_bg); has_sf = true; }
                else if (strcmp(k, "search_bg") == 0) { out->search_bg = parse_hex_color(v, out->search_bg); has_sbg = true; }
                else if (strcmp(k, "list_alt") == 0) out->list_alt = parse_hex_color(v, out->list_alt);
                else if (strcmp(k, "term_bg") == 0) out->term_bg = parse_hex_color(v, out->term_bg);
            }
        }
    }
    if (!has_grid) out->wp_grid = (out->wp_mode == 2u) ? 1u : 0u;
    if (!has_phl) out->panel_highlight = out->btn_active;
    if (!has_wab) out->win_active_border = out->accent;
    if (!has_dsel) out->desktop_sel_bg = out->btn_active;
    if (!has_dselb) out->desktop_sel_border = out->accent_hi;
    if (!has_sf) out->start_footer_bg = out->sidebar_bg;
    if (!has_sbg) out->search_bg = out->term_bg;
    if (line) kfree(line);
    kfree(txt);
    return true;
}

void de_themes_init(void) {
    de_ensure_dir(DE_THEMES_DIR);
    static const char *const filenames[4] = {
        "/system/themes/dusk_slate.thm",
        "/system/themes/obsidian_amber.thm",
        "/system/themes/cobalt_pulse.thm",
        "/system/themes/frosted_ash.thm"
    };
    struct ipo_inode st;
    for (int i = 0; i < 4; i++) {
        if (!ipo_fs_stat(filenames[i], &st)) {
            (void)theme_save_file(filenames[i], &s_builtin_themes[i]);
        }
    }

    for (int i = 0; i < g_de.theme_count; i++) de_theme_free(&g_de.themes[i]);
    g_de.theme_count = 0;

    char *raw = de_fs_list_dir_alloc(DE_THEMES_DIR, NULL);
    if (raw) {
        const char *p = raw;
        while (*p) {
            const char *eol = strchr(p, '\n');
            size_t el = eol ? (size_t)(eol - p) : strlen(p);
            if (el > 0u) {
                char *nm = de_strndup(p, el);
                if (nm) {
                    if (de_ends_with_ci(nm, ".thm")) {
                        char *fpath = de_join_path_alloc(DE_THEMES_DIR, nm);
                        if (fpath) {
                            de_theme_t loaded;
                            if (theme_load_file(fpath, &loaded)) {
                                if (g_de.theme_count >= g_de.theme_cap) {
                                    de_theme_t *nt = (de_theme_t *)de_vec_grow(g_de.themes, &g_de.theme_cap, (int)sizeof(de_theme_t), 8);
                                    if (nt) g_de.themes = nt;
                                }
                                if (g_de.theme_count < g_de.theme_cap) {
                                    g_de.themes[g_de.theme_count++] = loaded;
                                } else {
                                    de_theme_free(&loaded);
                                }
                            }
                            kfree(fpath);
                        }
                    }
                    kfree(nm);
                }
            }
            p = eol ? (eol + 1) : (p + strlen(p));
        }
        kfree(raw);
    }
    if (g_de.theme_count == 0) {
        g_de.themes = (de_theme_t *)de_vec_grow(NULL, &g_de.theme_cap, (int)sizeof(de_theme_t), 4);
        if (g_de.themes) {
            for (int i = 0; i < 4; i++) {
                memset(&g_de.themes[g_de.theme_count], 0, sizeof(de_theme_t));
                if (de_theme_assign(&g_de.themes[g_de.theme_count], &s_builtin_themes[i])) {
                    g_de.theme_count++;
                }
            }
        }
    }
    if (!de_theme_apply(g_de.cfg.theme_name) && g_de.theme_count > 0) {
        (void)de_theme_assign(&g_de.theme, &g_de.themes[0]);
        (void)de_set_str(&g_de.cfg.theme_name, DE_S(g_de.theme.name));
    }
}

bool de_theme_apply(const char *name) {
    if (!name || !name[0]) return false;
    for (int i = 0; i < g_de.theme_count; i++) {
        const char *tn = g_de.themes[i].name;
        bool match = (de_strcasecmp(tn, name) == 0);
        if (!match && tn) {
            /* Also allow underscore/space insensitive matching (e.g. dusk_slate <-> Dusk Slate) */
            const char *a = tn, *b = name;
            match = true;
            while (*a && *b) {
                char ca = (*a == '_') ? ' ' : de_tolower((unsigned char)*a);
                char cb = (*b == '_') ? ' ' : de_tolower((unsigned char)*b);
                if (ca != cb) { match = false; break; }
                a++; b++;
            }
            if (*a || *b) match = false;
        }
        if (match) {
            (void)de_theme_assign(&g_de.theme, &g_de.themes[i]);
            if (g_de.cfg.custom_wp_c1 != 0u) g_de.theme.bg_top = g_de.cfg.custom_wp_c1;
            if (g_de.cfg.custom_wp_c2 != 0u) g_de.theme.bg_bot = g_de.cfg.custom_wp_c2;
            if (g_de.cfg.custom_wp_mode < 4u) g_de.theme.wp_mode = g_de.cfg.custom_wp_mode;
            (void)de_set_str(&g_de.cfg.theme_name, DE_S(g_de.theme.name));
            de_gfx_rebuild_wallpaper();
            de_gfx_invalidate_all();
            return true;
        }
    }
    return false;
}

bool de_theme_save_custom(const char *name, const de_theme_t *t) {
    if (!name || !name[0] || !t) return false;
    de_theme_t copy;
    memset(&copy, 0, sizeof(copy));
    if (!de_theme_assign(&copy, t)) return false;
    if (!de_set_str(&copy.name, name)) { de_theme_free(&copy); return false; }

    size_t nl = strlen(name);
    char *safe = (char *)kmalloc(nl + 16u);
    if (!safe) { de_theme_free(&copy); return false; }
    size_t si = 0u;
    for (size_t i = 0u; i < nl; i++) {
        char c = name[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') safe[si++] = c;
        else if (c == ' ') safe[si++] = '_';
    }
    safe[si] = '\0';
    if (!safe[0]) memcpy(safe, "custom", 7u);
    char *path = de_str_fmt("%s/%s.thm", DE_THEMES_DIR, safe);
    kfree(safe);
    if (!path) { de_theme_free(&copy); return false; }
    bool saved = theme_save_file(path, &copy);
    kfree(path);
    if (!saved) { de_theme_free(&copy); return false; }

    bool found = false;
    for (int i = 0; i < g_de.theme_count; i++) {
        if (de_strcasecmp(g_de.themes[i].name, copy.name) == 0) {
            (void)de_theme_assign(&g_de.themes[i], &copy);
            found = true; break;
        }
    }
    if (!found) {
        if (g_de.theme_count >= g_de.theme_cap) {
            de_theme_t *nt = (de_theme_t *)de_vec_grow(g_de.themes, &g_de.theme_cap, (int)sizeof(de_theme_t), 8);
            if (nt) g_de.themes = nt;
        }
        if (g_de.theme_count < g_de.theme_cap) {
            g_de.themes[g_de.theme_count++] = copy;
            copy.name = NULL;
        }
    }
    (void)de_set_str(&g_de.cfg.theme_name, name);
    de_theme_free(&copy);
    g_de.cfg.custom_wp_c1 = 0u;
    g_de.cfg.custom_wp_c2 = 0u;
    de_theme_apply(name);
    de_cfg_save();
    return true;
}

/* ============================================================================
 * File-Driven Layout Engine (/system/layouts .lay files)
 * ============================================================================ */

static const de_layout_t s_builtin_layouts[3] = {
    {
        .name = (char *)(uintptr_t)"Slate Modern", .file_id = (char *)(uintptr_t)"slate_modern",
        .desk_pad_x = 18, .desk_pad_y = 18, .desk_cell_w = 96, .desk_cell_h = 94,
        .desk_icon_sz = 36, .desk_icon_y = 8, .desk_label_y = 50,
        .desk_label_align = DE_ALIGN_CENTER, .desk_label_lines = 2, .desk_label_shadow = true,
        .tb_edge = DE_EDGE_BOTTOM, .tb_height = 44, .tb_floating = false,
        .tb_margin_x = 12, .tb_margin_y = 8, .tb_radius = 1, .tb_item_align = DE_ALIGN_CENTER,
        .tb_start_w = 40, .tb_start_text = false, .tb_search_w = 138, .tb_pin_w = 36,
        .tb_win_w = 126, .tb_btn_gap = 4, .tb_show_labels = true,
        .tb_indicator_pos = DE_EDGE_BOTTOM, .tb_indicator_w = 20, .tb_indicator_h = 3,
        .tb_show_fps = true, .tb_show_vol = true, .tb_show_lang = true,
        .tb_show_notif = true, .tb_show_clock = true, .tb_show_desktop_btn = true,
        .sm_style = DE_START_MODERN, .sm_w = 640, .sm_h = 496, .sm_align = -1,
        .sm_offset_x = 0, .sm_offset_y = 8, .sm_radius = 1, .sm_pad = 14,
        .sm_search_h = 32, .sm_rail_w = 148, .sm_row_h = 28, .sm_header_h = 44,
        .sm_footer_h = 44, .sm_show_folders = true, .sm_cols = 5,
        .win_title_h = 30, .win_border_px = 1, .win_radius = 1, .win_shadow = true,
        .win_title_align = DE_ALIGN_LEFT, .win_btn_order = "min,max,close",
        .win_btn_side = 0, .win_btn_style = DE_BTN_FLAT,
        .win_btn_w = 36, .win_btn_h = 24, .win_btn_gap = 1, .win_close_accent = true, .win_resize_grip = true,
        .fs_toolbar_h = 66, .fs_sidebar_w = 152, .fs_preview_w = 212, .fs_row_h = 24,
        .fs_grid_cell_w = 112, .fs_grid_cell_h = 88, .fs_grid_label_align = DE_ALIGN_CENTER,
        .ctx_w = 194, .ctx_row_h = 24, .flyout_radius = 1,
        .notif_w = 308, .notif_h = 264, .quick_w = 276, .quick_h = 204, .clock_w = 246, .clock_h = 156
    },
    {
        .name = (char *)(uintptr_t)"Slate Classic", .file_id = (char *)(uintptr_t)"slate_classic",
        .desk_pad_x = 16, .desk_pad_y = 16, .desk_cell_w = 92, .desk_cell_h = 92,
        .desk_icon_sz = 32, .desk_icon_y = 8, .desk_label_y = 46,
        .desk_label_align = DE_ALIGN_CENTER, .desk_label_lines = 2, .desk_label_shadow = true,
        .tb_edge = DE_EDGE_BOTTOM, .tb_height = 40, .tb_floating = false,
        .tb_margin_x = 0, .tb_margin_y = 0, .tb_radius = 0, .tb_item_align = DE_ALIGN_LEFT,
        .tb_start_w = 78, .tb_start_text = true, .tb_search_w = 148, .tb_pin_w = 34,
        .tb_win_w = 130, .tb_btn_gap = 3, .tb_show_labels = true,
        .tb_indicator_pos = DE_EDGE_BOTTOM, .tb_indicator_w = 120, .tb_indicator_h = 2,
        .tb_show_fps = true, .tb_show_vol = true, .tb_show_lang = true,
        .tb_show_notif = true, .tb_show_clock = true, .tb_show_desktop_btn = true,
        .sm_style = DE_START_CLASSIC, .sm_w = 560, .sm_h = 472, .sm_align = 0,
        .sm_offset_x = 6, .sm_offset_y = 6, .sm_radius = 0, .sm_pad = 10,
        .sm_search_h = 28, .sm_rail_w = 148, .sm_row_h = 30, .sm_header_h = 46,
        .sm_footer_h = 42, .sm_show_folders = true, .sm_cols = 4,
        .win_title_h = 28, .win_border_px = 1, .win_radius = 0, .win_shadow = true,
        .win_title_align = DE_ALIGN_LEFT, .win_btn_order = "min,max,close",
        .win_btn_side = 0, .win_btn_style = DE_BTN_FLAT,
        .win_btn_w = 34, .win_btn_h = 24, .win_btn_gap = 1, .win_close_accent = true, .win_resize_grip = true,
        .fs_toolbar_h = 66, .fs_sidebar_w = 148, .fs_preview_w = 210, .fs_row_h = 24,
        .fs_grid_cell_w = 112, .fs_grid_cell_h = 88, .fs_grid_label_align = DE_ALIGN_CENTER,
        .ctx_w = 188, .ctx_row_h = 24, .flyout_radius = 0,
        .notif_w = 302, .notif_h = 260, .quick_w = 272, .quick_h = 200, .clock_w = 242, .clock_h = 152
    },
    {
        .name = (char *)(uintptr_t)"Compact Top", .file_id = (char *)(uintptr_t)"compact_top",
        .desk_pad_x = 20, .desk_pad_y = 18, .desk_cell_w = 96, .desk_cell_h = 92,
        .desk_icon_sz = 36, .desk_icon_y = 8, .desk_label_y = 50,
        .desk_label_align = DE_ALIGN_CENTER, .desk_label_lines = 2, .desk_label_shadow = true,
        .tb_edge = DE_EDGE_TOP, .tb_height = 34, .tb_floating = true,
        .tb_margin_x = 10, .tb_margin_y = 6, .tb_radius = 1, .tb_item_align = DE_ALIGN_LEFT,
        .tb_start_w = 74, .tb_start_text = true, .tb_search_w = 0, .tb_pin_w = 28,
        .tb_win_w = 122, .tb_btn_gap = 4, .tb_show_labels = true,
        .tb_indicator_pos = DE_EDGE_TOP, .tb_indicator_w = 24, .tb_indicator_h = 2,
        .tb_show_fps = true, .tb_show_vol = true, .tb_show_lang = true,
        .tb_show_notif = true, .tb_show_clock = true, .tb_show_desktop_btn = true,
        .sm_style = DE_START_CLASSIC, .sm_w = 548, .sm_h = 454, .sm_align = 0,
        .sm_offset_x = 10, .sm_offset_y = 6, .sm_radius = 1, .sm_pad = 10,
        .sm_search_h = 28, .sm_rail_w = 144, .sm_row_h = 28, .sm_header_h = 44,
        .sm_footer_h = 40, .sm_show_folders = true, .sm_cols = 5,
        .win_title_h = 28, .win_border_px = 1, .win_radius = 1, .win_shadow = true,
        .win_title_align = DE_ALIGN_CENTER, .win_btn_order = "close,min,max",
        .win_btn_side = 1, .win_btn_style = DE_BTN_PILL,
        .win_btn_w = 20, .win_btn_h = 18, .win_btn_gap = 4, .win_close_accent = true, .win_resize_grip = true,
        .fs_toolbar_h = 66, .fs_sidebar_w = 146, .fs_preview_w = 204, .fs_row_h = 24,
        .fs_grid_cell_w = 112, .fs_grid_cell_h = 88, .fs_grid_label_align = DE_ALIGN_CENTER,
        .ctx_w = 186, .ctx_row_h = 24, .flyout_radius = 1,
        .notif_w = 302, .notif_h = 260, .quick_w = 272, .quick_h = 200, .clock_w = 242, .clock_h = 152
    }
};

static int lay_parse_int(const char *s, int fb, int lo, int hi) {
    if (!s || !s[0]) return fb;
    int sign = 1, v = 0;
    if (*s == '-') { sign = -1; s++; }
    if (*s < '0' || *s > '9') return fb;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    v *= sign;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

static bool lay_parse_bool(const char *s, bool fb) {
    if (!s || !s[0]) return fb;
    if (s[0] == '1' || de_strcasecmp(s, "true") == 0 || de_strcasecmp(s, "yes") == 0 || de_strcasecmp(s, "on") == 0) return true;
    if (s[0] == '0' || de_strcasecmp(s, "false") == 0 || de_strcasecmp(s, "no") == 0 || de_strcasecmp(s, "off") == 0) return false;
    return fb;
}

static uint8_t lay_parse_align(const char *s, uint8_t fb) {
    if (!s || !s[0]) return fb;
    if (de_strcasecmp(s, "center") == 0 || strcmp(s, "1") == 0) return DE_ALIGN_CENTER;
    if (de_strcasecmp(s, "left") == 0 || strcmp(s, "0") == 0) return DE_ALIGN_LEFT;
    if (de_strcasecmp(s, "right") == 0 || strcmp(s, "2") == 0) return DE_ALIGN_RIGHT;
    return fb;
}

bool de_layout_assign(de_layout_t *dst, const de_layout_t *src) {
    if (!dst || !src) return false;
    char *nn = de_strdup(src->name ? src->name : "Custom Layout");
    char *nf = de_strdup(src->file_id ? src->file_id : "custom");
    if (!nn || !nf) { if (nn) kfree(nn); if (nf) kfree(nf); return false; }
    if (dst->name) kfree(dst->name);
    if (dst->file_id) kfree(dst->file_id);
    *dst = *src;
    dst->name = nn;
    dst->file_id = nf;
    return true;
}

void de_layout_free(de_layout_t *l) {
    if (!l) return;
    if (l->name) { kfree(l->name); l->name = NULL; }
    if (l->file_id) { kfree(l->file_id); l->file_id = NULL; }
}

static bool layout_save_file(const char *path, const de_layout_t *l) {
    de_sbuf_t sb = {0};
    const char *lbl_al = (l->desk_label_align == DE_ALIGN_CENTER) ? "center"
                       : (l->desk_label_align == DE_ALIGN_RIGHT) ? "right" : "left";
    const char *fs_al = (l->fs_grid_label_align == DE_ALIGN_CENTER) ? "center"
                      : (l->fs_grid_label_align == DE_ALIGN_RIGHT) ? "right" : "left";
    const char *sm_al = (l->sm_align < 0) ? "auto" : (l->sm_align == DE_ALIGN_CENTER ? "center" : "left");

    (void)de_sbuf_appendf(&sb,
        "# Slate Desktop Layout Profile\n"
        "name=%s\n"
        "desk_pad_x=%d\ndesk_pad_y=%d\ndesk_cell_w=%d\ndesk_cell_h=%d\n"
        "desk_icon_sz=%d\ndesk_icon_y=%d\ndesk_label_y=%d\n"
        "desk_label_align=%s\ndesk_label_lines=%d\ndesk_label_shadow=%d\n",
        DE_S(l->name),
        l->desk_pad_x, l->desk_pad_y, l->desk_cell_w, l->desk_cell_h,
        l->desk_icon_sz, l->desk_icon_y, l->desk_label_y,
        lbl_al, l->desk_label_lines, l->desk_label_shadow ? 1 : 0);

    (void)de_sbuf_appendf(&sb,
        "tb_edge=%s\ntb_height=%d\ntb_floating=%d\ntb_margin_x=%d\ntb_margin_y=%d\n"
        "tb_radius=%d\ntb_item_align=%s\ntb_start_w=%d\ntb_start_text=%d\ntb_search_w=%d\n"
        "tb_pin_w=%d\ntb_win_w=%d\ntb_btn_gap=%d\ntb_show_labels=%d\n"
        "tb_indicator_pos=%s\ntb_indicator_w=%d\ntb_indicator_h=%d\n"
        "tb_show_fps=%d\ntb_show_vol=%d\ntb_show_lang=%d\ntb_show_notif=%d\ntb_show_clock=%d\ntb_show_desktop_btn=%d\n",
        (l->tb_edge == DE_EDGE_TOP) ? "top" : "bottom",
        l->tb_height, l->tb_floating ? 1 : 0, l->tb_margin_x, l->tb_margin_y,
        l->tb_radius, (l->tb_item_align == DE_ALIGN_CENTER) ? "center" : "left",
        l->tb_start_w, l->tb_start_text ? 1 : 0, l->tb_search_w,
        l->tb_pin_w, l->tb_win_w, l->tb_btn_gap, l->tb_show_labels ? 1 : 0,
        (l->tb_indicator_pos == DE_EDGE_TOP) ? "top" : "bottom", l->tb_indicator_w, l->tb_indicator_h,
        l->tb_show_fps ? 1 : 0, l->tb_show_vol ? 1 : 0, l->tb_show_lang ? 1 : 0,
        l->tb_show_notif ? 1 : 0, l->tb_show_clock ? 1 : 0, l->tb_show_desktop_btn ? 1 : 0);

    (void)de_sbuf_appendf(&sb,
        "sm_style=%s\nsm_w=%d\nsm_h=%d\nsm_align=%s\nsm_offset_x=%d\nsm_offset_y=%d\n"
        "sm_radius=%d\nsm_pad=%d\nsm_search_h=%d\nsm_rail_w=%d\nsm_row_h=%d\n"
        "sm_header_h=%d\nsm_footer_h=%d\nsm_show_folders=%d\nsm_cols=%d\n",
        (l->sm_style == DE_START_CLASSIC) ? "classic" : "modern",
        l->sm_w, l->sm_h, sm_al, l->sm_offset_x, l->sm_offset_y,
        l->sm_radius, l->sm_pad, l->sm_search_h, l->sm_rail_w, l->sm_row_h,
        l->sm_header_h, l->sm_footer_h, l->sm_show_folders ? 1 : 0, l->sm_cols);

    (void)de_sbuf_appendf(&sb,
        "win_title_h=%d\nwin_border_px=%d\nwin_radius=%d\nwin_shadow=%d\n"
        "win_title_align=%s\nwin_btn_order=%s\nwin_btn_side=%s\nwin_btn_style=%s\n"
        "win_btn_w=%d\nwin_btn_h=%d\nwin_btn_gap=%d\nwin_close_accent=%d\nwin_resize_grip=%d\n"
        "fs_toolbar_h=%d\nfs_sidebar_w=%d\nfs_preview_w=%d\nfs_row_h=%d\n"
        "fs_grid_cell_w=%d\nfs_grid_cell_h=%d\nfs_grid_label_align=%s\n"
        "ctx_w=%d\nctx_row_h=%d\nflyout_radius=%d\n"
        "notif_w=%d\nnotif_h=%d\nquick_w=%d\nquick_h=%d\nclock_w=%d\nclock_h=%d\n",
        l->win_title_h, l->win_border_px, l->win_radius, l->win_shadow ? 1 : 0,
        (l->win_title_align == DE_ALIGN_CENTER) ? "center" : "left",
        l->win_btn_order, (l->win_btn_side == 1) ? "left" : "right",
        (l->win_btn_style == DE_BTN_PILL) ? "pill" : "flat",
        l->win_btn_w, l->win_btn_h, l->win_btn_gap,
        l->win_close_accent ? 1 : 0, l->win_resize_grip ? 1 : 0,
        l->fs_toolbar_h, l->fs_sidebar_w, l->fs_preview_w, l->fs_row_h,
        l->fs_grid_cell_w, l->fs_grid_cell_h, fs_al,
        l->ctx_w, l->ctx_row_h, l->flyout_radius,
        l->notif_w, l->notif_h, l->quick_w, l->quick_h, l->clock_w, l->clock_h);

    bool ok = sb.buf ? de_safe_write_text(path, sb.buf) : false;
    de_sbuf_free(&sb);
    return ok;
}

static bool layout_load_file(const char *path, de_layout_t *out) {
    memset(out, 0, sizeof(*out));
    if (!de_layout_assign(out, &s_builtin_layouts[0])) return false;

    const char *bn = de_basename(path);
    size_t bl = strlen(bn);
    size_t stem = (bl > 4u && de_ends_with_ci(bn, ".lay")) ? (bl - 4u) : bl;
    char *fid = de_strndup(bn, stem);
    if (fid) {
        if (out->file_id) kfree(out->file_id);
        out->file_id = fid;
    }

    char *txt = de_read_entire_file(path, 65536u, NULL);
    if (!txt) { de_layout_free(out); return false; }
    const char *p = txt;
    char *line = NULL; int lcap = 0;
    while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        while (*v == ' ') v++;

        if (strcmp(k, "name") == 0 && v[0]) (void)de_set_str(&out->name, v);
        else if (strcmp(k, "desk_pad_x") == 0) out->desk_pad_x = lay_parse_int(v, out->desk_pad_x, 4, 96);
        else if (strcmp(k, "desk_pad_y") == 0) out->desk_pad_y = lay_parse_int(v, out->desk_pad_y, 4, 96);
        else if (strcmp(k, "desk_cell_w") == 0) out->desk_cell_w = lay_parse_int(v, out->desk_cell_w, 60, 180);
        else if (strcmp(k, "desk_cell_h") == 0) out->desk_cell_h = lay_parse_int(v, out->desk_cell_h, 60, 160);
        else if (strcmp(k, "desk_icon_sz") == 0) out->desk_icon_sz = lay_parse_int(v, out->desk_icon_sz, 0, 64);
        else if (strcmp(k, "desk_icon_y") == 0) out->desk_icon_y = lay_parse_int(v, out->desk_icon_y, 2, 24);
        else if (strcmp(k, "desk_label_y") == 0) out->desk_label_y = lay_parse_int(v, out->desk_label_y, 24, 96);
        else if (strcmp(k, "desk_label_align") == 0) out->desk_label_align = lay_parse_align(v, out->desk_label_align);
        else if (strcmp(k, "desk_label_lines") == 0) out->desk_label_lines = lay_parse_int(v, out->desk_label_lines, 1, 2);
        else if (strcmp(k, "desk_label_shadow") == 0) out->desk_label_shadow = lay_parse_bool(v, out->desk_label_shadow);
        else if (strcmp(k, "tb_edge") == 0) out->tb_edge = (de_strcasecmp(v, "top") == 0 || strcmp(v, "1") == 0) ? DE_EDGE_TOP : DE_EDGE_BOTTOM;
        else if (strcmp(k, "tb_height") == 0) out->tb_height = lay_parse_int(v, out->tb_height, 0, 64);
        else if (strcmp(k, "tb_floating") == 0) out->tb_floating = lay_parse_bool(v, out->tb_floating);
        else if (strcmp(k, "tb_margin_x") == 0) out->tb_margin_x = lay_parse_int(v, out->tb_margin_x, 0, 64);
        else if (strcmp(k, "tb_margin_y") == 0) out->tb_margin_y = lay_parse_int(v, out->tb_margin_y, 0, 32);
        else if (strcmp(k, "tb_radius") == 0) out->tb_radius = lay_parse_int(v, out->tb_radius, 0, 4);
        else if (strcmp(k, "tb_item_align") == 0) out->tb_item_align = (de_strcasecmp(v, "center") == 0 || strcmp(v, "1") == 0) ? DE_ALIGN_CENTER : DE_ALIGN_LEFT;
        else if (strcmp(k, "tb_start_w") == 0) out->tb_start_w = lay_parse_int(v, out->tb_start_w, 28, 130);
        else if (strcmp(k, "tb_start_text") == 0) out->tb_start_text = lay_parse_bool(v, out->tb_start_text);
        else if (strcmp(k, "tb_search_w") == 0) out->tb_search_w = lay_parse_int(v, out->tb_search_w, 0, 220);
        else if (strcmp(k, "tb_pin_w") == 0) out->tb_pin_w = lay_parse_int(v, out->tb_pin_w, 0, 56);
        else if (strcmp(k, "tb_win_w") == 0) out->tb_win_w = lay_parse_int(v, out->tb_win_w, 48, 220);
        else if (strcmp(k, "tb_btn_gap") == 0) out->tb_btn_gap = lay_parse_int(v, out->tb_btn_gap, 1, 16);
        else if (strcmp(k, "tb_show_labels") == 0) out->tb_show_labels = lay_parse_bool(v, out->tb_show_labels);
        else if (strcmp(k, "tb_indicator_pos") == 0) out->tb_indicator_pos = (de_strcasecmp(v, "top") == 0 || strcmp(v, "1") == 0) ? DE_EDGE_TOP : DE_EDGE_BOTTOM;
        else if (strcmp(k, "tb_indicator_w") == 0) out->tb_indicator_w = lay_parse_int(v, out->tb_indicator_w, 4, 200);
        else if (strcmp(k, "tb_indicator_h") == 0) out->tb_indicator_h = lay_parse_int(v, out->tb_indicator_h, 1, 6);
        else if (strcmp(k, "tb_show_fps") == 0) out->tb_show_fps = lay_parse_bool(v, out->tb_show_fps);
        else if (strcmp(k, "tb_show_vol") == 0) out->tb_show_vol = lay_parse_bool(v, out->tb_show_vol);
        else if (strcmp(k, "tb_show_lang") == 0) out->tb_show_lang = lay_parse_bool(v, out->tb_show_lang);
        else if (strcmp(k, "tb_show_notif") == 0) out->tb_show_notif = lay_parse_bool(v, out->tb_show_notif);
        else if (strcmp(k, "tb_show_clock") == 0) out->tb_show_clock = lay_parse_bool(v, out->tb_show_clock);
        else if (strcmp(k, "tb_show_desktop_btn") == 0) out->tb_show_desktop_btn = lay_parse_bool(v, out->tb_show_desktop_btn);
        else if (strcmp(k, "sm_style") == 0) out->sm_style = (de_strcasecmp(v, "classic") == 0 || strcmp(v, "1") == 0) ? DE_START_CLASSIC : DE_START_MODERN;
        else if (strcmp(k, "sm_w") == 0) out->sm_w = lay_parse_int(v, out->sm_w, 340, 900);
        else if (strcmp(k, "sm_h") == 0) out->sm_h = lay_parse_int(v, out->sm_h, 300, 720);
        else if (strcmp(k, "sm_align") == 0) {
            if (de_strcasecmp(v, "auto") == 0) out->sm_align = -1;
            else if (de_strcasecmp(v, "center") == 0 || strcmp(v, "1") == 0) out->sm_align = 1;
            else out->sm_align = 0;
        }
        else if (strcmp(k, "sm_offset_x") == 0) out->sm_offset_x = lay_parse_int(v, out->sm_offset_x, 0, 128);
        else if (strcmp(k, "sm_offset_y") == 0) out->sm_offset_y = lay_parse_int(v, out->sm_offset_y, 0, 64);
        else if (strcmp(k, "sm_radius") == 0) out->sm_radius = lay_parse_int(v, out->sm_radius, 0, 4);
        else if (strcmp(k, "sm_pad") == 0) out->sm_pad = lay_parse_int(v, out->sm_pad, 4, 32);
        else if (strcmp(k, "sm_search_h") == 0) out->sm_search_h = lay_parse_int(v, out->sm_search_h, 22, 44);
        else if (strcmp(k, "sm_rail_w") == 0) out->sm_rail_w = lay_parse_int(v, out->sm_rail_w, 96, 240);
        else if (strcmp(k, "sm_row_h") == 0) out->sm_row_h = lay_parse_int(v, out->sm_row_h, 22, 44);
        else if (strcmp(k, "sm_header_h") == 0) out->sm_header_h = lay_parse_int(v, out->sm_header_h, 34, 68);
        else if (strcmp(k, "sm_footer_h") == 0) out->sm_footer_h = lay_parse_int(v, out->sm_footer_h, 32, 64);
        else if (strcmp(k, "sm_show_folders") == 0) out->sm_show_folders = lay_parse_bool(v, out->sm_show_folders);
        else if (strcmp(k, "sm_cols") == 0) out->sm_cols = lay_parse_int(v, out->sm_cols, 3, 7);
        else if (strcmp(k, "win_title_h") == 0) out->win_title_h = lay_parse_int(v, out->win_title_h, 0, 48);
        else if (strcmp(k, "win_border_px") == 0) out->win_border_px = lay_parse_int(v, out->win_border_px, 0, 4);
        else if (strcmp(k, "win_radius") == 0) out->win_radius = lay_parse_int(v, out->win_radius, 0, 4);
        else if (strcmp(k, "win_shadow") == 0) out->win_shadow = lay_parse_bool(v, out->win_shadow);
        else if (strcmp(k, "win_title_align") == 0) out->win_title_align = lay_parse_align(v, out->win_title_align);
        else if (strcmp(k, "win_btn_order") == 0 && v[0]) de_strlcpy(out->win_btn_order, v, sizeof(out->win_btn_order));
        else if (strcmp(k, "win_btn_side") == 0) out->win_btn_side = (de_strcasecmp(v, "left") == 0 || strcmp(v, "1") == 0) ? 1 : 0;
        else if (strcmp(k, "win_btn_style") == 0) out->win_btn_style = (de_strcasecmp(v, "pill") == 0 || strcmp(v, "1") == 0) ? DE_BTN_PILL : DE_BTN_FLAT;
        else if (strcmp(k, "win_btn_w") == 0) out->win_btn_w = lay_parse_int(v, out->win_btn_w, 16, 48);
        else if (strcmp(k, "win_btn_h") == 0) out->win_btn_h = lay_parse_int(v, out->win_btn_h, 14, 38);
        else if (strcmp(k, "win_btn_gap") == 0) out->win_btn_gap = lay_parse_int(v, out->win_btn_gap, 0, 12);
        else if (strcmp(k, "win_close_accent") == 0) out->win_close_accent = lay_parse_bool(v, out->win_close_accent);
        else if (strcmp(k, "win_resize_grip") == 0) out->win_resize_grip = lay_parse_bool(v, out->win_resize_grip);
        else if (strcmp(k, "fs_toolbar_h") == 0) out->fs_toolbar_h = lay_parse_int(v, out->fs_toolbar_h, 54, 90);
        else if (strcmp(k, "fs_sidebar_w") == 0) out->fs_sidebar_w = lay_parse_int(v, out->fs_sidebar_w, 100, 260);
        else if (strcmp(k, "fs_preview_w") == 0) out->fs_preview_w = lay_parse_int(v, out->fs_preview_w, 0, 320);
        else if (strcmp(k, "fs_row_h") == 0) out->fs_row_h = lay_parse_int(v, out->fs_row_h, 18, 40);
        else if (strcmp(k, "fs_grid_cell_w") == 0) out->fs_grid_cell_w = lay_parse_int(v, out->fs_grid_cell_w, 64, 160);
        else if (strcmp(k, "fs_grid_cell_h") == 0) out->fs_grid_cell_h = lay_parse_int(v, out->fs_grid_cell_h, 64, 150);
        else if (strcmp(k, "fs_grid_label_align") == 0) out->fs_grid_label_align = lay_parse_align(v, out->fs_grid_label_align);
        else if (strcmp(k, "ctx_w") == 0) out->ctx_w = lay_parse_int(v, out->ctx_w, 140, 300);
        else if (strcmp(k, "ctx_row_h") == 0) out->ctx_row_h = lay_parse_int(v, out->ctx_row_h, 18, 36);
        else if (strcmp(k, "flyout_radius") == 0) out->flyout_radius = lay_parse_int(v, out->flyout_radius, 0, 4);
        else if (strcmp(k, "notif_w") == 0) out->notif_w = lay_parse_int(v, out->notif_w, 220, 460);
        else if (strcmp(k, "notif_h") == 0) out->notif_h = lay_parse_int(v, out->notif_h, 160, 420);
        else if (strcmp(k, "quick_w") == 0) out->quick_w = lay_parse_int(v, out->quick_w, 220, 420);
        else if (strcmp(k, "quick_h") == 0) out->quick_h = lay_parse_int(v, out->quick_h, 160, 360);
        else if (strcmp(k, "clock_w") == 0) out->clock_w = lay_parse_int(v, out->clock_w, 190, 360);
        else if (strcmp(k, "clock_h") == 0) out->clock_h = lay_parse_int(v, out->clock_h, 130, 300);
    }
    if (line) kfree(line);
    kfree(txt);
    return true;
}

void de_layouts_init(void) {
    de_ensure_dir(DE_LAYOUTS_DIR);
    static const char *const filenames[3] = {
        "/system/layouts/slate_modern.lay",
        "/system/layouts/slate_classic.lay",
        "/system/layouts/compact_top.lay"
    };
    struct ipo_inode st;
    for (int i = 0; i < 3; i++) {
        if (!ipo_fs_stat(filenames[i], &st)) {
            (void)layout_save_file(filenames[i], &s_builtin_layouts[i]);
        }
    }

    for (int i = 0; i < g_de.layout_count; i++) de_layout_free(&g_de.layouts[i]);
    g_de.layout_count = 0;

    char *raw = de_fs_list_dir_alloc(DE_LAYOUTS_DIR, NULL);
    if (raw) {
        const char *p = raw;
        while (*p) {
            const char *eol = strchr(p, '\n');
            size_t el = eol ? (size_t)(eol - p) : strlen(p);
            if (el > 0u) {
                char *nm = de_strndup(p, el);
                if (nm) {
                    if (de_ends_with_ci(nm, ".lay")) {
                        char *fpath = de_join_path_alloc(DE_LAYOUTS_DIR, nm);
                        if (fpath) {
                            de_layout_t loaded;
                            if (layout_load_file(fpath, &loaded)) {
                                if (g_de.layout_count >= g_de.layout_cap) {
                                    de_layout_t *nl = (de_layout_t *)de_vec_grow(g_de.layouts, &g_de.layout_cap, (int)sizeof(de_layout_t), 8);
                                    if (nl) g_de.layouts = nl;
                                }
                                if (g_de.layout_count < g_de.layout_cap) {
                                    g_de.layouts[g_de.layout_count++] = loaded;
                                } else {
                                    de_layout_free(&loaded);
                                }
                            }
                            kfree(fpath);
                        }
                    }
                    kfree(nm);
                }
            }
            p = eol ? (eol + 1) : (p + strlen(p));
        }
        kfree(raw);
    }

    if (g_de.layout_count == 0) {
        g_de.layouts = (de_layout_t *)de_vec_grow(NULL, &g_de.layout_cap, (int)sizeof(de_layout_t), 4);
        if (g_de.layouts) {
            for (int i = 0; i < 3; i++) {
                memset(&g_de.layouts[g_de.layout_count], 0, sizeof(de_layout_t));
                if (de_layout_assign(&g_de.layouts[g_de.layout_count], &s_builtin_layouts[i])) {
                    g_de.layout_count++;
                }
            }
        }
    }

    if (!de_layout_apply(g_de.cfg.layout_name) && g_de.layout_count > 0) {
        (void)de_layout_assign(&g_de.layout, &g_de.layouts[0]);
        (void)de_set_str(&g_de.cfg.layout_name, DE_S(g_de.layout.name));
    }
}

bool de_layout_apply(const char *name) {
    if (!name || !name[0]) return false;
    for (int i = 0; i < g_de.layout_count; i++) {
        if (de_strcasecmp(g_de.layouts[i].name, name) == 0 ||
            de_strcasecmp(g_de.layouts[i].file_id, name) == 0) {
            (void)de_layout_assign(&g_de.layout, &g_de.layouts[i]);
            (void)de_set_str(&g_de.cfg.layout_name, DE_S(g_de.layout.name));
            if (g_de.layout.tb_height >= 28 && g_de.layout.tb_height <= 56) g_de.cfg.panel_h = g_de.layout.tb_height;
            if (g_de.layout.win_title_h >= 22 && g_de.layout.win_title_h <= 44) g_de.cfg.titlebar_h = g_de.layout.win_title_h;
            if (g_de.layout.desk_icon_sz >= 24 && g_de.layout.desk_icon_sz <= 48) g_de.cfg.icon_size = g_de.layout.desk_icon_sz;
            if (g_de.layout.win_border_px >= 1 && g_de.layout.win_border_px <= 3) g_de.cfg.border_px = g_de.layout.win_border_px;

            int wx = 0, wy = 0, ww = g_de.fb_w, wh = g_de.fb_h;
            de_work_area(&wx, &wy, &ww, &wh);
            for (int k = 0; k < DE_WIN_COUNT; k++) {
                de_win_t *w = &g_de.wins[k];
                if (!w->open) continue;
                if (w->maximized) {
                    w->x = wx + 4; w->y = wy + 4; w->w = ww - 8; w->h = wh - 8;
                } else {
                    if (w->y < wy) w->y = wy + 4;
                    if (w->y + 40 > wy + wh) w->y = wy + 4;
                }
            }
            de_gfx_invalidate_all();
            return true;
        }
    }
    return false;
}

bool de_layout_save_custom(const char *name, const de_layout_t *l) {
    if (!name || !name[0] || !l) return false;
    de_layout_t copy;
    memset(&copy, 0, sizeof(copy));
    if (!de_layout_assign(&copy, l)) return false;
    if (!de_set_str(&copy.name, name)) { de_layout_free(&copy); return false; }

    size_t nl = strlen(name);
    char *safe = (char *)kmalloc(nl + 16u);
    if (!safe) { de_layout_free(&copy); return false; }
    size_t si = 0u;
    for (size_t i = 0u; i < nl; i++) {
        char c = name[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') safe[si++] = c;
        else if (c == ' ' || c == '-') safe[si++] = '_';
    }
    safe[si] = '\0';
    if (!safe[0]) memcpy(safe, "custom", 7u);
    (void)de_set_str(&copy.file_id, safe);

    char *path = de_str_fmt("%s/%s.lay", DE_LAYOUTS_DIR, safe);
    kfree(safe);
    if (!path) { de_layout_free(&copy); return false; }
    bool saved = layout_save_file(path, &copy);
    kfree(path);
    if (!saved) { de_layout_free(&copy); return false; }

    bool found = false;
    for (int i = 0; i < g_de.layout_count; i++) {
        if (de_strcasecmp(g_de.layouts[i].name, copy.name) == 0 ||
            de_strcasecmp(g_de.layouts[i].file_id, copy.file_id) == 0) {
            (void)de_layout_assign(&g_de.layouts[i], &copy);
            found = true; break;
        }
    }
    if (!found) {
        if (g_de.layout_count >= g_de.layout_cap) {
            de_layout_t *nl = (de_layout_t *)de_vec_grow(g_de.layouts, &g_de.layout_cap, (int)sizeof(de_layout_t), 8);
            if (nl) g_de.layouts = nl;
        }
        if (g_de.layout_count < g_de.layout_cap) {
            g_de.layouts[g_de.layout_count++] = copy;
            copy.name = NULL; copy.file_id = NULL;
        }
    }
    (void)de_set_str(&g_de.cfg.layout_name, name);
    de_layout_free(&copy);
    (void)de_layout_apply(name);
    de_cfg_save();
    return true;
}

void de_reload_all_styles(void) {
    de_cfg_load();
    de_themes_init();
    de_layouts_init();
    de_locales_init();
    (void)de_locale_load((g_de.cfg.locale_code && g_de.cfg.locale_code[0]) ? g_de.cfg.locale_code : "en");
    de_icon_cache_clear();
    de_gfx_rebuild_wallpaper();
    de_gfx_invalidate_all();
    serial_printf("[slate] Reloaded style/layout files (theme=%s, layout=%s)\n",
                  DE_S(g_de.theme.name), DE_S(g_de.layout.name));
}

/* ============================================================================
 * Dynamic Shell & App Localization Engine (/system/locale .lng files)
 * ============================================================================ */

static const char *const s_default_loc_en =
    "# IPO_OS Localization File (English - Default)\n"
    "meta.code=en\n"
    "meta.name=English\n"
    "meta.author=IPO_OS\n"
    "ui.start=Start\n"
    "ui.search_placeholder=Search apps, files, settings...\n"
    "ui.search_prefix=Search: \n"
    "ui.nothing_found=No matches found\n"
    "ui.categories=CATEGORIES\n"
    "ui.folders=FOLDERS\n"
    "ui.recent_files=RECENT FILES\n"
    "ui.settings=Settings\n"
    "ui.power=Power\n"
    "pwr.lock=Lock\n"
    "pwr.logout=Log Out\n"
    "pwr.reboot=Reboot\n"
    "pwr.shutdown=Shut Down\n"
    "win.files=Files\n"
    "win.terminal=Terminal\n"
    "win.settings=Settings\n"
    "win.monitor=System Monitor\n"
    "win.editor=DraftPad\n"
    "win.viewer=PixView\n"
    "cat.all=All\n"
    "cat.pinned=Pinned\n"
    "cat.recent=Recent\n"
    "cat.system=System\n"
    "cat.tools=Utilities\n"
    "cat.dev=Developer\n"
    "cat.games=Games\n"
    "cat.drivers=Drivers\n"
    "set.title=SLATE SETTINGS\n"
    "set.extensions=EXTENSIONS\n"
    "set.tab.0=Personalization\n"
    "set.tab.1=Display\n"
    "set.tab.2=Sound\n"
    "set.tab.3=Keyboard & Mouse\n"
    "set.tab.4=Date & Time\n"
    "set.tab.5=Users\n"
    "set.tab.6=Applications\n"
    "set.tab.7=System\n"
    "set.tab.8=About\n"
    "dlg.yes=Yes\n"
    "dlg.cancel=Cancel\n"
    "dlg.open=Open\n"
    "dlg.save=Save\n"
    "dlg.open_with=Open with...\n"
    "dlg.remember_ext=Remember for this file extension\n"
    "dlg.properties=Object Properties\n"
    "lock.locked=Session locked\n"
    "lock.unlock=Unlock\n";

static const char *const s_default_loc_de =
    "# IPO_OS Sprachdatei (Deutsch)\n"
    "meta.code=de\n"
    "meta.name=Deutsch\n"
    "meta.author=IPO_OS\n"
    "ui.start=Start\n"
    "ui.search_placeholder=Apps, Dateien, Einstellungen suchen...\n"
    "ui.search_prefix=Suche: \n"
    "ui.nothing_found=Keine Treffer gefunden\n"
    "ui.categories=KATEGORIEN\n"
    "ui.folders=ORDNER\n"
    "ui.recent_files=ZULETZT GEOPEN\n"
    "ui.settings=Einstellungen\n"
    "ui.power=Energie\n"
    "pwr.lock=Sperren\n"
    "pwr.logout=Abmelden\n"
    "pwr.reboot=Neustart\n"
    "pwr.shutdown=Herunterfahren\n"
    "win.files=Dateien\n"
    "win.terminal=Terminal\n"
    "win.settings=Einstellungen\n"
    "win.monitor=Systemmonitor\n"
    "win.editor=DraftPad\n"
    "win.viewer=PixView\n"
    "cat.all=Alle\n"
    "cat.pinned=Angeheftet\n"
    "cat.recent=Zuletzt\n"
    "cat.system=System\n"
    "cat.tools=Werkzeuge\n"
    "cat.dev=Entwicklung\n"
    "cat.games=Spiele\n"
    "cat.drivers=Treiber\n"
    "set.title=SLATE SYSTEM\n"
    "set.extensions=ERWEITERUNGEN\n"
    "set.tab.0=Design & Stil\n"
    "set.tab.1=Bildschirm\n"
    "set.tab.2=Audio\n"
    "set.tab.3=Tastatur/Maus\n"
    "set.tab.4=Datum & Zeit\n"
    "set.tab.5=Benutzer\n"
    "set.tab.6=Programme\n"
    "set.tab.7=System & Sprache\n"
    "set.tab.8=Info\n"
    "dlg.yes=Ja\n"
    "dlg.cancel=Abbrechen\n"
    "dlg.open=Oeffnen\n"
    "dlg.save=Speichern\n"
    "dlg.open_with=Oeffnen mit...\n"
    "dlg.remember_ext=Fuer diese Erweiterung merken\n"
    "dlg.properties=Eigenschaften\n"
    "lock.locked=Sitzung gesperrt\n"
    "lock.unlock=Entsperren\n"
    "paint.open=Oeffnen\n"
    "paint.save=Speich.PNG\n"
    "paint.new=Neu\n"
    "paint.undo=Rueckg.\n"
    "player.open=Oeffnen\n"
    "player.play=Start\n"
    "player.pause=Pause\n"
    "player.stop=Stopp\n";

static const char *const s_default_loc_es =
    "# Archivo de idioma IPO_OS (Espanol)\n"
    "meta.code=es\n"
    "meta.name=Espanol\n"
    "meta.author=IPO_OS\n"
    "ui.start=Inicio\n"
    "ui.search_placeholder=Buscar apps, archivos, ajustes...\n"
    "ui.search_prefix=Buscar: \n"
    "ui.nothing_found=Sin resultados\n"
    "ui.categories=CATEGORIAS\n"
    "ui.folders=CARPETAS\n"
    "ui.recent_files=RECIENTES\n"
    "ui.settings=Ajustes\n"
    "ui.power=Energia\n"
    "pwr.lock=Bloquear\n"
    "pwr.logout=Cerrar sesion\n"
    "pwr.reboot=Reiniciar\n"
    "pwr.shutdown=Apagar\n"
    "win.files=Archivos\n"
    "win.terminal=Terminal\n"
    "win.settings=Ajustes\n"
    "win.monitor=Monitor\n"
    "win.editor=DraftPad\n"
    "win.viewer=PixView\n"
    "cat.all=Todo\n"
    "cat.pinned=Fijados\n"
    "cat.recent=Recientes\n"
    "cat.system=Sistema\n"
    "cat.tools=Utilidades\n"
    "cat.dev=Desarrollo\n"
    "cat.games=Juegos\n"
    "cat.drivers=Controladores\n"
    "set.title=AJUSTES SLATE\n"
    "set.extensions=EXTENSIONES\n"
    "set.tab.0=Personalizacion\n"
    "set.tab.1=Pantalla\n"
    "set.tab.2=Sonido\n"
    "set.tab.3=Teclado/Raton\n"
    "set.tab.4=Fecha y Hora\n"
    "set.tab.5=Usuarios\n"
    "set.tab.6=Aplicaciones\n"
    "set.tab.7=Sistema e Idioma\n"
    "set.tab.8=Acerca de\n"
    "dlg.yes=Si\n"
    "dlg.cancel=Cancelar\n"
    "dlg.open=Abrir\n"
    "dlg.save=Guardar\n"
    "dlg.open_with=Abrir con...\n"
    "dlg.remember_ext=Recordar para esta extension\n"
    "dlg.properties=Propiedades\n"
    "lock.locked=Sesion bloqueada\n"
    "lock.unlock=Desbloquear\n"
    "paint.open=Abrir\n"
    "paint.save=Guard.PNG\n"
    "paint.new=Nuevo\n"
    "paint.undo=Deshacer\n"
    "player.open=Abrir\n"
    "player.play=Reprod.\n"
    "player.pause=Pausa\n"
    "player.stop=Detener\n";

static const char *const s_default_loc_template =
    "# IPO_OS Custom Localization Template\n"
    "# Instructions:\n"
    "#   1. Copy this file to /system/locale/<code >.lng (for example: fr.lng, uk.lng, ru.lng)\n"
    "#   2. Edit meta.code and meta.name plus any key=value lines you want to translate (UTF-8 supported)\n"
    "#   3. Any omitted key automatically falls back to English\n"
    "#   4. Select your new language in Settings -> System -> Language (or restart Reload Locales)\n"
    "meta.code=custom\n"
    "meta.name=Custom Language\n"
    "meta.author=User\n"
    "ui.start=Start\n"
    "ui.search_placeholder=Search apps, files, settings...\n"
    "ui.search_prefix=Search: \n"
    "ui.nothing_found=No matches found\n"
    "ui.categories=CATEGORIES\n"
    "ui.folders=FOLDERS\n"
    "ui.recent_files=RECENT FILES\n"
    "ui.settings=Settings\n"
    "ui.power=Power\n"
    "pwr.lock=Lock\n"
    "pwr.logout=Log Out\n"
    "pwr.reboot=Reboot\n"
    "pwr.shutdown=Shut Down\n"
    "win.files=Files\n"
    "win.terminal=Terminal\n"
    "win.settings=Settings\n"
    "win.monitor=System Monitor\n"
    "win.editor=DraftPad\n"
    "win.viewer=PixView\n"
    "cat.all=All\n"
    "cat.pinned=Pinned\n"
    "cat.recent=Recent\n"
    "cat.system=System\n"
    "cat.tools=Utilities\n"
    "cat.dev=Developer\n"
    "cat.games=Games\n"
    "cat.drivers=Drivers\n"
    "set.title=SLATE SETTINGS\n"
    "set.extensions=EXTENSIONS\n"
    "set.tab.0=Personalization\n"
    "set.tab.1=Display\n"
    "set.tab.2=Sound\n"
    "set.tab.3=Keyboard & Mouse\n"
    "set.tab.4=Date & Time\n"
    "set.tab.5=Users\n"
    "set.tab.6=Applications\n"
    "set.tab.7=System\n"
    "set.tab.8=About\n"
    "dlg.yes=Yes\n"
    "dlg.cancel=Cancel\n"
    "dlg.open=Open\n"
    "dlg.save=Save\n"
    "dlg.open_with=Open with...\n"
    "dlg.remember_ext=Remember for this extension\n"
    "dlg.properties=Object Properties\n"
    "lock.locked=Session locked\n"
    "lock.unlock=Unlock\n"
    "paint.open=Open\n"
    "paint.save=Save PNG\n"
    "paint.new=New\n"
    "paint.undo=Undo\n"
    "player.open=Open\n"
    "player.play=Play\n"
    "player.pause=Pause\n"
    "player.stop=Stop\n";

void de_locale_free(void) {
    if (g_de.loc_kv) {
        for (int i = 0; i < g_de.loc_count; i++) {
            if (g_de.loc_kv[i].key) kfree(g_de.loc_kv[i].key);
            if (g_de.loc_kv[i].val) kfree(g_de.loc_kv[i].val);
        }
        kfree(g_de.loc_kv);
        g_de.loc_kv = NULL;
    }
    g_de.loc_count = 0;
    g_de.loc_cap = 0;
}

static void de_loc_meta_free(de_loc_meta_t *m) {
    if (!m) return;
    if (m->code) { kfree(m->code); m->code = NULL; }
    if (m->name) { kfree(m->name); m->name = NULL; }
    if (m->path) { kfree(m->path); m->path = NULL; }
}

void de_locales_init(void) {
    de_ensure_dir(DE_LOCALE_DIR);
    struct ipo_inode st;
    if (!ipo_fs_stat("/system/locale/en.lng", &st)) (void)de_safe_write_text("/system/locale/en.lng", s_default_loc_en);
    if (!ipo_fs_stat("/system/locale/de.lng", &st)) (void)de_safe_write_text("/system/locale/de.lng", s_default_loc_de);
    if (!ipo_fs_stat("/system/locale/es.lng", &st)) (void)de_safe_write_text("/system/locale/es.lng", s_default_loc_es);
    if (!ipo_fs_stat("/system/locale/template.lng", &st)) (void)de_safe_write_text("/system/locale/template.lng", s_default_loc_template);

    for (int i = 0; i < g_de.locale_count; i++) de_loc_meta_free(&g_de.locales[i]);
    g_de.locale_count = 0;
    char *raw = de_fs_list_dir_alloc(DE_LOCALE_DIR, NULL);
    if (!raw) return;
    const char *p = raw;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t el = eol ? (size_t)(eol - p) : strlen(p);
        if (el > 0u) {
            char *nm = de_strndup(p, el);
            if (nm) {
                if (de_ends_with_ci(nm, ".lng") && de_strcasecmp(nm, "template.lng") != 0) {
                    de_loc_meta_t m;
                    memset(&m, 0, sizeof(m));
                    m.path = de_join_path_alloc(DE_LOCALE_DIR, nm);
                    size_t stem = (strlen(nm) >= 4u) ? (strlen(nm) - 4u) : strlen(nm);
                    m.code = de_strndup(nm, stem);
                    m.name = de_strdup(DE_S(m.code));

                    char *txt = m.path ? de_read_entire_file(m.path, 65536u, NULL) : NULL;
                    if (txt) {
                        const char *q = txt;
                        while (*q) {
                            const char *ql = strchr(q, '\n');
                            size_t ll = ql ? (size_t)(ql - q) : strlen(q);
                            while (ll > 0u && (q[ll - 1u] == '\r' || q[ll - 1u] == ' ')) ll--;
                            if (ll > 10u && strncmp(q, "meta.name=", 10) == 0) {
                                (void)de_set_strn(&m.name, q + 10, ll - 10u);
                                break;
                            }
                            q = ql ? (ql + 1) : (q + strlen(q));
                        }
                        kfree(txt);
                    }
                    if (g_de.locale_count >= g_de.locale_cap) {
                        de_loc_meta_t *nl = (de_loc_meta_t *)de_vec_grow(
                            g_de.locales, &g_de.locale_cap, (int)sizeof(de_loc_meta_t), 8);
                        if (nl) g_de.locales = nl;
                    }
                    if (g_de.locale_count < g_de.locale_cap) {
                        g_de.locales[g_de.locale_count++] = m;
                    } else {
                        de_loc_meta_free(&m);
                    }
                }
                kfree(nm);
            }
        }
        p = eol ? (eol + 1) : (p + strlen(p));
    }
    kfree(raw);
}

static de_pin_t **pin_arr_ptr(int list, int **out_cnt, int **out_cap);

bool de_locale_load(const char *code) {
    de_locale_free();
    const char *use_code = (code && code[0]) ? code : "en";
    (void)de_set_str(&g_de.cfg.locale_code, use_code);

    char *path = de_str_fmt("%s/%s.lng", DE_LOCALE_DIR, use_code);
    char *txt = path ? de_read_entire_file(path, 262144u, NULL) : NULL;
    if (path) kfree(path);
    if (txt) {
        const char *p = txt;
        char *line = NULL; int lcap = 0;
        while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
            if (line[0] && line[0] != '#') {
                char *eq = strchr(line, '=');
                if (eq && eq != line) {
                    *eq = '\0';
                    const char *k = line, *v = eq + 1;
                    if (g_de.loc_count >= g_de.loc_cap) {
                        de_loc_kv_t *nv = (de_loc_kv_t *)de_vec_grow(
                            g_de.loc_kv, &g_de.loc_cap, (int)sizeof(de_loc_kv_t), 64);
                        if (nv) g_de.loc_kv = nv;
                    }
                    if (g_de.loc_count < g_de.loc_cap) {
                        g_de.loc_kv[g_de.loc_count].key = de_strdup(k);
                        g_de.loc_kv[g_de.loc_count].val = de_strdup(v);
                        if (g_de.loc_kv[g_de.loc_count].key && g_de.loc_kv[g_de.loc_count].val) {
                            g_de.loc_count++;
                        } else {
                            if (g_de.loc_kv[g_de.loc_count].key) kfree(g_de.loc_kv[g_de.loc_count].key);
                            if (g_de.loc_kv[g_de.loc_count].val) kfree(g_de.loc_kv[g_de.loc_count].val);
                        }
                    }
                }
            }
        }
        if (line) kfree(line);
        kfree(txt);
    }

    /* Sort by key with Shell sort for O(log N) binary lookup */
    for (int gap = g_de.loc_count / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < g_de.loc_count; i++) {
            de_loc_kv_t tmp = g_de.loc_kv[i];
            int j = i;
            while (j >= gap && strcmp(g_de.loc_kv[j - gap].key, tmp.key) > 0) {
                g_de.loc_kv[j] = g_de.loc_kv[j - gap];
                j -= gap;
            }
            g_de.loc_kv[j] = tmp;
        }
    }

    /* Refresh builtin pin display labels and catalog to active locale */
    for (int l = 0; l < 3; l++) {
        int *cnt = NULL, *cap = NULL;
        de_pin_t **arr = pin_arr_ptr(l, &cnt, &cap);
        for (int i = 0; i < *cnt; i++) {
            if (strncmp(DE_S((*arr)[i].cmd), "builtin:", 8) == 0) {
                (void)de_set_str(&(*arr)[i].label, de_basename((*arr)[i].cmd));
            }
        }
    }
    if (g_de.wins[DE_WIN_FILES].open) (void)de_str_set_fmt(&g_de.wins[DE_WIN_FILES].title, "%s - %s", TR("win.files", "Files"), DE_S(g_de.fs_cwd));
    if (g_de.wins[DE_WIN_TERM].open) (void)de_str_set_fmt(&g_de.wins[DE_WIN_TERM].title, "%s - IPO_OS", TR("win.terminal", "Terminal"));
    if (g_de.wins[DE_WIN_SETTINGS].open) (void)de_str_set_fmt(&g_de.wins[DE_WIN_SETTINGS].title, "%s - Slate", TR("win.settings", "Settings"));
    if (g_de.wins[DE_WIN_MON].open) (void)de_str_set_fmt(&g_de.wins[DE_WIN_MON].title, "%s - Slate", TR("win.monitor", "System Monitor"));
    de_catalog_scan_apps(true);
    de_gfx_invalidate_all();
    return txt != NULL;
}

const char *de_tr(const char *key, const char *en_fallback) {
    if (!key || !g_de.loc_kv || g_de.loc_count <= 0) return en_fallback ? en_fallback : "";
    int lo = 0, hi = g_de.loc_count - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        int c = strcmp(g_de.loc_kv[mid].key, key);
        if (c == 0) return g_de.loc_kv[mid].val;
        if (c < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return en_fallback ? en_fallback : "";
}

/* ============================================================================
 * System Filesystem Tree Initialization & Legacy Migration
 * ============================================================================ */

void de_fs_ensure_system_tree(void) {
    static const char *const dirs[] = {
        "/system", "/system/config", "/system/services", "/system/themes",
        "/system/layouts", "/system/locale", "/system/icons", "/system/meta", "/system/fonts", "/system/data",
        "/home", "/home/user", "/home/user/Desktop", "/home/user/Documents",
        "/home/user/Downloads", "/home/user/Pictures", "/home/user/Music",
        "/home/user/Videos", "/saves"
    };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        de_ensure_dir(dirs[i]);
    }
    de_icons_seed_defaults();

    struct ipo_inode st;
    if (!ipo_fs_stat("/home/user/Documents/Welcome.txt", &st)) {
        (void)de_safe_write_text("/home/user/Documents/Welcome.txt",
            "Slate Graphical Shell\n"
            "=====================\n\n"
            "Welcome to Slate on IPO_OS!\n\n"
            "Useful Shortcuts:\n"
            "  Super / Alt+F1  : Open Start Menu\n"
            "  Ctrl+Alt+T      : Open Terminal\n"
            "  Ctrl+Alt+E      : Open File Explorer\n"
            "  Alt+F4          : Close active window\n"
            "  F11             : Toggle fullscreen\n"
            "  Ctrl+Tab        : Switch open windows\n"
            "  F2              : Cycle keyboard layout\n\n"
            "Localization files live in /system/locale/*.lng (select or customize via Settings -> System).\n"
            "Double-click any file in Explorer or Desktop to launch or edit.\n");
    }

    if (!ipo_fs_stat("/system/services/desktop_shell.svc", &st)) {
        (void)de_safe_write_text("/system/services/desktop_shell.svc",
            "service=slate\ntype=compositor\nabi=1\nstatus=active\n");
    }

    if (!ipo_fs_stat(DE_ASSOC_PATH, &st)) {
        (void)de_safe_write_text(DE_ASSOC_PATH,
            "# IPO_OS File Associations: ext|runner|label\n"
            ".txt|builtin:editor|DraftPad (Text)\n"
            ".md|builtin:editor|DraftPad (Markdown)\n"
            ".log|builtin:editor|DraftPad (Log)\n"
            ".cfg|builtin:editor|DraftPad (Config)\n"
            ".thm|builtin:editor|DraftPad (Theme)\n"
            ".lay|builtin:editor|DraftPad (Layout)\n"
            ".svc|builtin:editor|DraftPad (Service)\n"
            ".c|builtin:editor|DraftPad (C Source)\n"
            ".h|builtin:editor|DraftPad (Header)\n"
            ".meta|builtin:editor|DraftPad (Metadata)\n"
            ".lng|builtin:editor|DraftPad (Locale)\n"
            ".bmp|/applications/player|PrismPlay\n"
            ".ppm|/applications/player|PrismPlay\n"
            ".png|/applications/player|PrismPlay\n"
            ".jpg|/applications/player|PrismPlay\n"
            ".jpeg|/applications/player|PrismPlay\n"
            ".gif|/applications/player|PrismPlay\n"
            ".tga|/applications/player|PrismPlay\n"
            ".webp|/applications/player|PrismPlay\n"
            ".qoi|/applications/player|PrismPlay\n"
            ".hdr|/applications/player|PrismPlay\n"
            ".psd|/applications/player|PrismPlay\n"
            ".avi|/applications/player|PrismPlay\n"
            ".y4m|/applications/player|PrismPlay\n"
            ".fli|/applications/player|PrismPlay\n"
            ".flc|/applications/player|PrismPlay\n"
            ".mp4|/applications/player|PrismPlay\n"
            ".mov|/applications/player|PrismPlay\n"
            ".wav|/applications/player|PrismPlay\n"
            ".aiff|/applications/player|PrismPlay\n"
            ".au|/applications/player|PrismPlay\n"
            ".aac|/applications/player|PrismPlay\n"
            ".m4a|/applications/player|PrismPlay\n"
            ".mid|/applications/audioedit|WaveCraft\n"
            ".midi|/applications/audioedit|WaveCraft\n"
            ".py|/applications/micropython|MicroPython\n"
            ".lua|/applications/lua|Lua Runtime\n");
    }

    if (!ipo_fs_stat(DE_AUTOSTART_PATH, &st)) {
        (void)de_safe_write_text(DE_AUTOSTART_PATH,
            "# IPO_OS Autostart Entries (path|enabled)\n");
    }
}

/* ============================================================================
 * Pins, Config, Recent Files, Associations & App Discovery
 * ============================================================================ */

static de_pin_t **pin_arr_ptr(int list, int **out_cnt, int **out_cap) {
    if (list == 0) { *out_cnt = &g_de.desk_pin_count; *out_cap = &g_de.desk_pin_cap; return &g_de.desk_pins; }
    if (list == 1) { *out_cnt = &g_de.panel_pin_count; *out_cap = &g_de.panel_pin_cap; return &g_de.panel_pins; }
    *out_cnt = &g_de.start_pin_count; *out_cap = &g_de.start_pin_cap; return &g_de.start_pins;
}

static void de_pin_free_fields(de_pin_t *p) {
    if (!p) return;
    if (p->cmd) { kfree(p->cmd); p->cmd = NULL; }
    if (p->label) { kfree(p->label); p->label = NULL; }
    if (p->icon_path) { kfree(p->icon_path); p->icon_path = NULL; }
}

static void de_pins_clear_list(int list) {
    int *cnt = NULL, *cap = NULL;
    de_pin_t **arr = pin_arr_ptr(list, &cnt, &cap);
    if (*arr) {
        for (int i = 0; i < *cnt; i++) de_pin_free_fields(&(*arr)[i]);
    }
    *cnt = 0;
}

void de_apps_init_defaults(void) {
    de_pins_clear_list(0);
    de_pins_clear_list(1);
    de_pins_clear_list(2);

    /* Core desktop icons: Files, Terminal, and Settings */
    de_pin_add(0, "builtin:files",    TR("win.files", "Files"),       DE_ICON_FILES,    "/system/icons/files.ico");
    de_pin_add(0, "builtin:terminal", TR("win.terminal", "Terminal"), DE_ICON_TERM,     "/system/icons/terminal.ico");
    de_pin_add(0, "builtin:settings", TR("win.settings", "Settings"), DE_ICON_SETTINGS, "/system/icons/settings.ico");

    /* Taskbar pinned launchers */
    de_pin_add(1, "builtin:files",    TR("win.files", "Files"),       DE_ICON_FILES,    "/system/icons/files.ico");
    de_pin_add(1, "builtin:terminal", TR("win.terminal", "Terminal"), DE_ICON_TERM,     "/system/icons/terminal.ico");
    de_pin_add(1, "builtin:settings", TR("win.settings", "Settings"), DE_ICON_SETTINGS, "/system/icons/settings.ico");

    /* Start menu pinned favorites */
    de_pin_add(2, "builtin:files",    TR("win.files", "Files"),        DE_ICON_FILES,    "/system/icons/files.ico");
    de_pin_add(2, "builtin:terminal", TR("win.terminal", "Terminal"),  DE_ICON_TERM,     "/system/icons/terminal.ico");
    de_pin_add(2, "builtin:settings", TR("win.settings", "Settings"),  DE_ICON_SETTINGS, "/system/icons/settings.ico");
    de_pin_add(2, "builtin:monitor",  TR("win.monitor", "Monitor"),    DE_ICON_MONITOR,  "/system/icons/monitor.ico");

    /* Sensible UI sizing & hardware defaults */
    g_de.cfg.panel_h = 44;
    g_de.cfg.titlebar_h = 30;
    g_de.cfg.icon_size = 36;
    g_de.cfg.font_scale = 1;
    g_de.cfg.border_px = 1;
    g_de.cfg.anim_enabled = true;
    g_de.cfg.show_fps_tray = true;
    g_de.cfg.mouse_speed_pct = 100;
    g_de.cfg.dbl_click_ms = 420;
    g_de.cfg.cursor_scale = 1;
    g_de.cfg.swap_buttons = false;
    g_de.cfg.master_vol = 100;
    g_de.cfg.muted = false;
    g_de.cfg.explorer_icons = false;
    g_de.cfg.explorer_sort = 0;
    (void)de_set_str(&g_de.cfg.theme_name, "Dusk Slate");
    (void)de_set_str(&g_de.cfg.layout_name, "Slate Modern");
    g_de.cfg.custom_wp_mode = 99u;
    (void)de_set_str(&g_de.cfg.user_name, "User");
    g_de.cfg.user_avatar_col = 0xFF3584E4u;
    (void)de_set_str(&g_de.cfg.lock_pin, "");
    (void)de_set_str(&g_de.cfg.locale_code, "en");
}

bool de_pin_exists(const de_pin_t *arr, int count, const char *cmd) {
    if (!arr || !cmd || !cmd[0]) return false;
    for (int i = 0; i < count; i++) {
        if (arr[i].used && strcmp(DE_S(arr[i].cmd), cmd) == 0) return true;
    }
    return false;
}

bool de_pin_add(int target_list, const char *cmd, const char *label,
                uint8_t icon_kind, const char *icon_path) {
    if (!cmd || !cmd[0]) return false;
    int *cnt = NULL, *cap = NULL;
    de_pin_t **arr = pin_arr_ptr(target_list, &cnt, &cap);
    if (de_pin_exists(*arr, *cnt, cmd)) return true;

    if (*cnt >= *cap) {
        de_pin_t *np = (de_pin_t *)de_vec_grow(*arr, cap, (int)sizeof(de_pin_t), 12);
        if (!np) return false;
        *arr = np;
    }
    de_pin_t *slot = &(*arr)[(*cnt)++];
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->cmd = de_strdup(cmd);
    const char *lbl = (label && label[0]) ? label : de_basename(cmd);
    slot->label = de_strdup(lbl);
    slot->icon_kind = icon_kind;
    if (icon_path && icon_path[0]) slot->icon_path = de_strdup(icon_path);
    de_gfx_invalidate_all();
    return true;
}

bool de_pin_remove(int target_list, const char *cmd) {
    if (!cmd || !cmd[0]) return false;
    int *cnt = NULL, *cap = NULL;
    de_pin_t **arr = pin_arr_ptr(target_list, &cnt, &cap);
    for (int i = 0; i < *cnt; i++) {
        if ((*arr)[i].used && strcmp(DE_S((*arr)[i].cmd), cmd) == 0) {
            de_pin_free_fields(&(*arr)[i]);
            for (int j = i; j + 1 < *cnt; j++) (*arr)[j] = (*arr)[j + 1];
            (*cnt)--;
            de_gfx_invalidate_all();
            return true;
        }
    }
    return false;
}

static void save_assocs_and_recent(void) {
    de_sbuf_t sb = {0};
    if (de_sbuf_appendf(&sb, "# IPO_OS File Associations: ext|runner|label\n")) {
        for (int i = 0; i < g_de.assoc_count; i++) {
            (void)de_sbuf_appendf(&sb, "%s|%s|%s\n",
                                  DE_S(g_de.assocs[i].ext),
                                  DE_S(g_de.assocs[i].runner),
                                  DE_S(g_de.assocs[i].label));
        }
        (void)de_safe_write_text(DE_ASSOC_PATH, DE_S(sb.buf));
    }
    de_sbuf_free(&sb);

    if (de_sbuf_appendf(&sb, "# IPO_OS Recent Files & App Usage\n")) {
        for (int i = 0; i < g_de.recent_count; i++) {
            (void)de_sbuf_appendf(&sb, "REC=%s|%u|%u\n",
                                  DE_S(g_de.recents[i].path), (unsigned)g_de.recents[i].icon_kind,
                                  (unsigned)g_de.recents[i].last_used_seq);
        }
        for (int i = 0; i < g_de.app_count; i++) {
            if (g_de.apps[i].launch_count > 0u) {
                (void)de_sbuf_appendf(&sb, "FREQ=%s|%u|%u\n",
                                      DE_S(g_de.apps[i].exec_cmd), (unsigned)g_de.apps[i].launch_count,
                                      (unsigned)g_de.apps[i].last_launch_seq);
            }
        }
        (void)de_safe_write_text(DE_RECENT_PATH, DE_S(sb.buf));
    }
    de_sbuf_free(&sb);

    char *ubuf = de_str_fmt("user=%s\navatar=0x%08X\npin=%s\n",
                            DE_S(g_de.cfg.user_name), g_de.cfg.user_avatar_col, DE_S(g_de.cfg.lock_pin));
    if (ubuf) {
        (void)de_safe_write_text(DE_USERS_PATH, ubuf);
        kfree(ubuf);
    }
}

void de_cfg_save(void) {
    de_ensure_dir(DE_SYS_CFG_DIR);
    de_sbuf_t sb = {0};
    (void)de_sbuf_appendf(&sb, "# Slate Shell Configuration\n");
    (void)de_sbuf_appendf(&sb,
                          "UI=%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d\n",
                          g_de.cfg.panel_h, g_de.cfg.titlebar_h, g_de.cfg.icon_size,
                          g_de.cfg.font_scale, g_de.cfg.border_px,
                          g_de.cfg.anim_enabled ? 1 : 0, g_de.cfg.show_fps_tray ? 1 : 0,
                          g_de.cfg.mouse_speed_pct, g_de.cfg.dbl_click_ms,
                          g_de.cfg.cursor_scale, g_de.cfg.swap_buttons ? 1 : 0,
                          g_de.cfg.master_vol, g_de.cfg.muted ? 1 : 0,
                          g_de.cfg.explorer_icons ? 1 : 0, g_de.cfg.explorer_sort);
    (void)de_sbuf_appendf(&sb,
                          "THEME=%s|%u|0x%08X|0x%08X\nLAYOUT=%s\nLOCALE=%s\n",
                          DE_S(g_de.cfg.theme_name), (unsigned)g_de.cfg.custom_wp_mode,
                          g_de.cfg.custom_wp_c1, g_de.cfg.custom_wp_c2,
                          (g_de.cfg.layout_name && g_de.cfg.layout_name[0]) ? g_de.cfg.layout_name : "Slate Modern",
                          (g_de.cfg.locale_code && g_de.cfg.locale_code[0]) ? g_de.cfg.locale_code : "en");

    for (int i = 0; i < g_de.desk_pin_count; i++) {
        if (!g_de.desk_pins[i].used) continue;
        (void)de_sbuf_appendf(&sb, "DESK=%s|%s|%u|%s\n",
                              DE_S(g_de.desk_pins[i].cmd), DE_S(g_de.desk_pins[i].label),
                              (unsigned)g_de.desk_pins[i].icon_kind, DE_S(g_de.desk_pins[i].icon_path));
    }
    for (int i = 0; i < g_de.panel_pin_count; i++) {
        if (!g_de.panel_pins[i].used) continue;
        (void)de_sbuf_appendf(&sb, "PANEL=%s|%s|%u|%s\n",
                              DE_S(g_de.panel_pins[i].cmd), DE_S(g_de.panel_pins[i].label),
                              (unsigned)g_de.panel_pins[i].icon_kind, DE_S(g_de.panel_pins[i].icon_path));
    }
    for (int i = 0; i < g_de.start_pin_count; i++) {
        if (!g_de.start_pins[i].used) continue;
        (void)de_sbuf_appendf(&sb, "START=%s|%s|%u|%s\n",
                              DE_S(g_de.start_pins[i].cmd), DE_S(g_de.start_pins[i].label),
                              (unsigned)g_de.start_pins[i].icon_kind, DE_S(g_de.start_pins[i].icon_path));
    }
    if (sb.buf) (void)de_safe_write_text(DE_CFG_PATH, sb.buf);
    de_sbuf_free(&sb);
    save_assocs_and_recent();
}

static int parse_int_token(const char *s, int def_val) {
    if (!s || !s[0]) return def_val;
    int sign = 1, val = 0;
    if (*s == '-') { sign = -1; s++; }
    bool any = false;
    while (*s >= '0' && *s <= '9') {
        val = val * 10 + (*s - '0');
        any = true;
        s++;
    }
    return any ? (sign * val) : def_val;
}

static void de_assoc_free_fields(de_assoc_t *a) {
    if (!a) return;
    if (a->ext) { kfree(a->ext); a->ext = NULL; }
    if (a->runner) { kfree(a->runner); a->runner = NULL; }
    if (a->label) { kfree(a->label); a->label = NULL; }
}

static void de_recent_free_fields(de_recent_t *r) {
    if (!r) return;
    if (r->path) { kfree(r->path); r->path = NULL; }
    if (r->name) { kfree(r->name); r->name = NULL; }
}

static void de_app_free_fields(de_app_entry_t *a) {
    if (!a) return;
    if (a->name) { kfree(a->name); a->name = NULL; }
    if (a->desc) { kfree(a->desc); a->desc = NULL; }
    if (a->exec_cmd) { kfree(a->exec_cmd); a->exec_cmd = NULL; }
    if (a->icon_path) { kfree(a->icon_path); a->icon_path = NULL; }
    if (a->args) { kfree(a->args); a->args = NULL; }
    if (a->exts) { kfree(a->exts); a->exts = NULL; }
}

static void load_assocs_recent_users(void) {
    for (int i = 0; i < g_de.assoc_count; i++) de_assoc_free_fields(&g_de.assocs[i]);
    g_de.assoc_count = 0;
    char *line = NULL; int lcap = 0;
    char *txt = de_read_entire_file(DE_ASSOC_PATH, 131072u, NULL);
    if (txt) {
        const char *p = txt;
        while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
            if (strlen(line) > 3u && line[0] != '#') {
                char *s1 = strchr(line, '|');
                char *s2 = s1 ? strchr(s1 + 1, '|') : NULL;
                if (s1) {
                    *s1 = '\0';
                    if (s2) *s2 = '\0';
                    de_assoc_set(line, s1 + 1, s2 ? (s2 + 1) : (s1 + 1));
                }
            }
        }
        kfree(txt);
    }

    txt = de_read_entire_file(DE_RECENT_PATH, 131072u, NULL);
    if (txt) {
        const char *p = txt;
        while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
            if (strncmp(line, "REC=", 4) == 0) {
                char *v = line + 4;
                char *s1 = strchr(v, '|');
                char *s2 = s1 ? strchr(s1 + 1, '|') : NULL;
                if (s1) {
                    *s1 = '\0';
                    uint8_t ik = (uint8_t)parse_int_token(s1 + 1, DE_ICON_DOC);
                    uint32_t seq = s2 ? (uint32_t)parse_int_token(s2 + 1, 1) : 1u;
                    de_recent_add(v, ik);
                    if (g_de.recent_count > 0) g_de.recents[0].last_used_seq = seq;
                }
            }
        }
        kfree(txt);
    }

    txt = de_read_entire_file(DE_USERS_PATH, 32768u, NULL);
    if (txt) {
        const char *p = txt;
        while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
            if (strncmp(line, "user=", 5) == 0 && line[5]) (void)de_set_str(&g_de.cfg.user_name, line + 5);
            else if (strncmp(line, "avatar=", 7) == 0) g_de.cfg.user_avatar_col = parse_hex_color(line + 7, 0xFF3584E4u);
            else if (strncmp(line, "pin=", 4) == 0) (void)de_set_str(&g_de.cfg.lock_pin, line + 4);
        }
        kfree(txt);
    }
    if (line) kfree(line);
}

void de_cfg_load(void) {
    char *buf = de_read_entire_file(DE_CFG_PATH, 262144u, NULL);
    if (buf) {
        bool cleared[3] = { false, false, false };
        const char *p = buf;
        char *line = NULL; int lcap = 0;
        while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
            if (line[0] && line[0] != '#') {
                if (strncmp(line, "UI=", 3) == 0) {
                    int vals[15] = {40,28,32,1,1,1,1,100,420,1,0,100,0,0,0};
                    char *s = line + 3;
                    for (int vi = 0; vi < 15 && s; vi++) {
                        char *sep = strchr(s, '|');
                        if (sep) *sep = '\0';
                        vals[vi] = parse_int_token(s, vals[vi]);
                        s = sep ? (sep + 1) : NULL;
                    }
                    if (vals[0] >= 28 && vals[0] <= 56) g_de.cfg.panel_h = vals[0];
                    if (vals[1] >= 22 && vals[1] <= 40) g_de.cfg.titlebar_h = vals[1];
                    if (vals[2] >= 24 && vals[2] <= 48) g_de.cfg.icon_size = vals[2];
                    g_de.cfg.font_scale = (vals[3] == 2) ? 2 : 1;
                    g_de.cfg.border_px = (vals[4] >= 1 && vals[4] <= 3) ? vals[4] : 1;
                    g_de.cfg.anim_enabled = (vals[5] != 0);
                    g_de.cfg.show_fps_tray = (vals[6] != 0);
                    if (vals[7] >= 50 && vals[7] <= 250) g_de.cfg.mouse_speed_pct = vals[7];
                    if (vals[8] >= 200 && vals[8] <= 800) g_de.cfg.dbl_click_ms = vals[8];
                    if (vals[9] >= 1 && vals[9] <= 3) g_de.cfg.cursor_scale = vals[9];
                    g_de.cfg.swap_buttons = (vals[10] != 0);
                    if (vals[11] >= 0 && vals[11] <= 100) g_de.cfg.master_vol = vals[11];
                    g_de.cfg.muted = (vals[12] != 0);
                    g_de.cfg.explorer_icons = (vals[13] != 0);
                    g_de.cfg.explorer_sort = (vals[14] >= 0 && vals[14] <= 2) ? vals[14] : 0;
                } else if (strncmp(line, "THEME=", 6) == 0) {
                    char *v = line + 6;
                    char *s1 = strchr(v, '|');
                    char *s2 = s1 ? strchr(s1 + 1, '|') : NULL;
                    char *s3 = s2 ? strchr(s2 + 1, '|') : NULL;
                    if (s1) *s1 = '\0';
                    if (s2) *s2 = '\0';
                    if (s3) *s3 = '\0';
                    (void)de_set_str(&g_de.cfg.theme_name, v);
                    if (s1) g_de.cfg.custom_wp_mode = (uint32_t)parse_int_token(s1 + 1, 99);
                    if (s2) g_de.cfg.custom_wp_c1 = parse_hex_color(s2 + 1, 0u);
                    if (s3) g_de.cfg.custom_wp_c2 = parse_hex_color(s3 + 1, 0u);
                } else if (strncmp(line, "LAYOUT=", 7) == 0 && line[7]) {
                    (void)de_set_str(&g_de.cfg.layout_name, line + 7);
                } else if (strncmp(line, "LOCALE=", 7) == 0 && line[7]) {
                    (void)de_set_str(&g_de.cfg.locale_code, line + 7);
                } else {
                    int tgt = -1;
                    char *val = NULL;
                    if (strncmp(line, "DESK=", 5) == 0) { tgt = 0; val = line + 5; }
                    else if (strncmp(line, "PANEL=", 6) == 0) { tgt = 1; val = line + 6; }
                    else if (strncmp(line, "START=", 6) == 0) { tgt = 2; val = line + 6; }
                    if (tgt >= 0 && val) {
                        char *s1 = strchr(val, '|');
                        char *s2 = s1 ? strchr(s1 + 1, '|') : NULL;
                        char *s3 = s2 ? strchr(s2 + 1, '|') : NULL;
                        if (s1) {
                            *s1 = '\0';
                            if (s2) *s2 = '\0';
                            if (s3) *s3 = '\0';
                            const char *cmd = val;
                            const char *lbl = s1 + 1;
                            if (strncmp(cmd, "builtin:", 8) == 0) lbl = de_basename(cmd);
                            uint8_t ik = s2 ? (uint8_t)parse_int_token(s2 + 1, de_classify_icon(cmd, false))
                                            : de_classify_icon(cmd, false);
                            const char *ip = (s3 && s3[0]) ? s3 : "";
                            if (!cleared[tgt]) {
                                de_pins_clear_list(tgt);
                                cleared[tgt] = true;
                            }
                            de_pin_add(tgt, cmd, lbl, ik, ip);
                        }
                    }
                }
            }
        }
        if (line) kfree(line);
        kfree(buf);
    }

    load_assocs_recent_users();

    /* Apply persisted audio volume immediately */
    uint8_t av = g_de.cfg.muted ? 0u : (uint8_t)((g_de.cfg.master_vol * 255) / 100);
    (void)ipo_audio_set_master_volume(av, av);
}

/* ============================================================================
 * Dynamic Application Discovery + .meta Parser + Associations + Recents
 * ============================================================================ */

static void add_or_update_app(de_app_entry_t *src) {
    for (int i = 0; i < g_de.app_count; i++) {
        if (strcmp(DE_S(g_de.apps[i].exec_cmd), DE_S(src->exec_cmd)) == 0) {
            uint32_t lc = g_de.apps[i].launch_count;
            uint32_t ls = g_de.apps[i].last_launch_seq;
            de_app_free_fields(&g_de.apps[i]);
            g_de.apps[i] = *src;
            g_de.apps[i].launch_count = lc;
            g_de.apps[i].last_launch_seq = ls;
            memset(src, 0, sizeof(*src));
            return;
        }
    }
    if (g_de.app_count >= g_de.app_cap) {
        de_app_entry_t *na = (de_app_entry_t *)de_vec_grow(g_de.apps, &g_de.app_cap, (int)sizeof(de_app_entry_t), 32);
        if (!na) { de_app_free_fields(src); return; }
        g_de.apps = na;
    }
    g_de.apps[g_de.app_count++] = *src;
    memset(src, 0, sizeof(*src));
}

static uint8_t classify_app_category(const char *path, const char *cat_str) {
    if (cat_str && cat_str[0]) {
        if (de_strcasestr(cat_str, "game")) return DE_CAT_GAMES;
        if (de_strcasestr(cat_str, "dev")) return DE_CAT_DEV;
        if (de_strcasestr(cat_str, "sys")) return DE_CAT_SYS;
        if (de_strcasestr(cat_str, "drv") || de_strcasestr(cat_str, "driv") || de_strcasestr(cat_str, "kmod")) return DE_CAT_DRV;
        if (de_strcasestr(cat_str, "tool") || de_strcasestr(cat_str, "acc")) return DE_CAT_TOOLS;
    }
    if (strncmp(DE_S(path), "/kmods/", 7) == 0 ||
        strncmp(DE_S(path), "/drivers/", 9) == 0 ||
        de_ends_with_ci(path, ".kmd")) return DE_CAT_DRV;
    if (strncmp(DE_S(path), "builtin:", 8) == 0) return DE_CAT_SYS;
    if (de_strcasestr(path, "/games/")) return DE_CAT_GAMES;
    return DE_CAT_TOOLS;
}

static void parse_meta_into_app(const char *meta_path, de_app_entry_t *app) {
    char *txt = de_read_entire_file(meta_path, 32768u, NULL);
    if (!txt) return;
    char *cat_str = NULL;
    const char *p = txt;
    char *line = NULL; int lcap = 0;
    while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
        if (line[0] && line[0] != '#') {
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                const char *k = line, *v = eq + 1;
                if (strcmp(k, "name") == 0) (void)de_set_str(&app->name, v);
                else if (strcmp(k, "desc") == 0) (void)de_set_str(&app->desc, v);
                else if (strcmp(k, "exec") == 0 && v[0]) (void)de_set_str(&app->exec_cmd, v);
                else if (strcmp(k, "icon") == 0) (void)de_set_str(&app->icon_path, v);
                else if (strcmp(k, "args") == 0) (void)de_set_str(&app->args, v);
                else if (strcmp(k, "extensions") == 0) (void)de_set_str(&app->exts, v);
                else if (strcmp(k, "category") == 0) (void)de_set_str(&cat_str, v);
                else if (strcmp(k, "type") == 0) {
                    if (de_strcasecmp(v, "gui") == 0) app->exec_type = 1;
                    else if (de_strcasecmp(v, "cli") == 0) app->exec_type = 2;
                    else if (de_strcasecmp(v, "driver") == 0) app->exec_type = 3;
                }
            }
        }
    }
    if (line) kfree(line);
    if (cat_str && cat_str[0]) app->category = classify_app_category(app->exec_cmd, cat_str);
    if (cat_str) kfree(cat_str);
    kfree(txt);
}

static void scan_app_directory(const char *dir, int depth_left) {
    char *raw = de_fs_list_dir_alloc(dir, NULL);
    if (!raw) return;
    const char *p = raw;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t el = eol ? (size_t)(eol - p) : strlen(p);
        if (el > 0u) {
            bool is_dir = (p[el - 1u] == '/');
            size_t nl = is_dir ? (el - 1u) : el;
            char *nm = de_strndup(p, nl);
            if (nm) {
                if (strcmp(nm, ".") != 0 && strcmp(nm, "..") != 0 &&
                    strcmp(nm, "elf_loader") != 0 && strcmp(nm, "elf64_loader") != 0) {
                    char *fpath = de_join_path_alloc(dir, nm);
                    if (fpath) {
                        if (is_dir) {
                            bool skip_sysroot = (strcmp(nm, "usr") == 0 || strcmp(nm, "lib") == 0 ||
                                                 strcmp(nm, "etc") == 0 || strcmp(nm, "var") == 0 ||
                                                 strcmp(nm, "share") == 0 || strcmp(nm, "include") == 0 ||
                                                 strcmp(nm, "fonts") == 0 || strcmp(nm, "ff") == 0 ||
                                                 strcmp(nm, "bin") == 0 || strcmp(nm, "sbin") == 0);
                            if (depth_left > 0 && !skip_sysroot) scan_app_directory(fpath, depth_left - 1);
                        } else if (de_ends_with_ci(nm, ".meta")) {
                            de_app_entry_t ma;
                            memset(&ma, 0, sizeof(ma));
                            ma.name = de_strdup(nm);
                            ma.icon_kind = DE_ICON_APP;
                            parse_meta_into_app(fpath, &ma);
                            ma.icon_kind = icon_kind_for_category(ma.category);
                            struct ipo_inode bst;
                            if (ma.exec_cmd && ma.exec_cmd[0] && ipo_fs_stat(ma.exec_cmd, &bst)) {
                                if (!ma.icon_path || !ma.icon_path[0]) {
                                    char ibuf[160];
                                    const char *res = de_icon_path_for_target(ma.exec_cmd, false, ma.icon_kind, ibuf, sizeof(ibuf));
                                    if (res && res[0]) ma.icon_path = de_strdup(res);
                                }
                                char *local_meta = de_str_fmt("%s.meta", ma.exec_cmd);
                                bool has_override = (local_meta && strcmp(local_meta, fpath) != 0 && ipo_fs_stat(local_meta, &bst));
                                if (local_meta) kfree(local_meta);
                                if (!has_override) add_or_update_app(&ma);
                                else de_app_free_fields(&ma);
                            } else {
                                de_app_free_fields(&ma);
                            }
                        } else {
                            struct ipo_inode st;
                            uint32_t sz = ipo_fs_stat(fpath, &st) ? (uint32_t)st.size : 0u;
                            uint8_t ftype = 0, ico = 0;
                            char tlbl[24];
                            de_classify_file_magic(fpath, false, sz, &ftype, tlbl, sizeof(tlbl), &ico);
                            if (ftype == DE_FTYPE_ELF32 || ftype == DE_FTYPE_ELF64 ||
                                ftype == DE_FTYPE_BINFMT || ftype == DE_FTYPE_FLATEXE ||
                                ftype == DE_FTYPE_DRV) {
                                de_app_entry_t a;
                                memset(&a, 0, sizeof(a));
                                const de_app_entry_t *prev = catalog_find_target(fpath);
                                a.name = de_strdup((prev && prev->name && prev->name[0]) ? prev->name : nm);
                                a.exec_cmd = de_strdup(fpath);
                                a.desc = de_strdup((prev && prev->desc && prev->desc[0]) ? prev->desc : tlbl);
                                if (prev && prev->icon_path && prev->icon_path[0]) a.icon_path = de_strdup(prev->icon_path);
                                if (prev && prev->args && prev->args[0]) a.args = de_strdup(prev->args);
                                if (prev && prev->exts && prev->exts[0]) a.exts = de_strdup(prev->exts);
                                a.category = prev ? prev->category : classify_app_category(fpath, NULL);
                                a.exec_type = (prev && prev->exec_type != 0u) ? prev->exec_type
                                            : ((ftype == DE_FTYPE_DRV) ? 3u : (ftype == DE_FTYPE_BINFMT ? 2u : 0u));
                                a.icon_kind = prev ? icon_kind_for_category(a.category) : ico;

                                char *meta_p = de_str_fmt("%s.meta", fpath);
                                if (meta_p) {
                                    if (ipo_fs_stat(meta_p, &st)) {
                                        parse_meta_into_app(meta_p, &a);
                                        uint8_t ck = icon_kind_for_category(a.category);
                                        if (ck != DE_ICON_APP) a.icon_kind = ck;
                                    }
                                    kfree(meta_p);
                                }
                                if (!a.icon_path || !a.icon_path[0]) {
                                    char ibuf[160];
                                    const char *resolved = de_icon_path_for_target(fpath, false, a.icon_kind, ibuf, sizeof(ibuf));
                                    if (resolved && resolved[0]) a.icon_path = de_strdup(resolved);
                                }
                                add_or_update_app(&a);
                            }
                        }
                        kfree(fpath);
                    }
                }
                kfree(nm);
            }
        }
        p = eol ? (eol + 1) : (p + strlen(p));
    }
    kfree(raw);
}

static uint64_t s_cat_dirs_sig = 0ULL;

static uint64_t compute_catalog_dirs_sig(void) {
    static const char *const dirs[] = { "/applications", "/kmods", "/drivers", "/system/meta", "/home/user/Desktop" };
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        int rlen = 0;
        char *raw = de_fs_list_dir_alloc(dirs[i], &rlen);
        if (raw) {
            for (int k = 0; k < rlen; k++) {
                h ^= (uint64_t)(uint8_t)raw[k];
                h *= 1099511628211ULL;
            }
            kfree(raw);
        }
        h ^= (uint64_t)(i + 1u) * 0x9E3779B97F4A7C15ULL;
    }
    return h;
}

void de_catalog_scan_apps_if_dir_changed(void) {
    uint64_t sig = compute_catalog_dirs_sig();
    if (g_de.app_count > 0 && sig != 0ULL && sig == s_cat_dirs_sig) {
        return;
    }
    de_catalog_scan_apps(true);
}

void de_catalog_scan_apps(bool force) {
    if (!force && g_de.app_count > 0 && g_de.apps_scan_epoch == g_de.fs_epoch) {
        return;
    }
    uint64_t cur_sig = compute_catalog_dirs_sig();
    if (!force && g_de.app_count > 0 && cur_sig != 0ULL && cur_sig == s_cat_dirs_sig) {
        g_de.apps_scan_epoch = g_de.fs_epoch;
        return;
    }
    g_de.apps_scan_epoch = g_de.fs_epoch;
    s_cat_dirs_sig = cur_sig;

    /* Preserve launch frequency metrics across fresh rebuild */
    typedef struct { char *cmd; uint32_t lc; uint32_t ls; } launch_snap_t;
    launch_snap_t *snaps = NULL;
    int snap_cnt = 0;
    if (g_de.app_count > 0) {
        snaps = (launch_snap_t *)kmalloc((size_t)g_de.app_count * sizeof(launch_snap_t));
        for (int ai = 0; ai < g_de.app_count; ai++) {
            if (snaps && g_de.apps[ai].launch_count > 0u && g_de.apps[ai].exec_cmd) {
                snaps[snap_cnt].cmd = de_strdup(g_de.apps[ai].exec_cmd);
                snaps[snap_cnt].lc = g_de.apps[ai].launch_count;
                snaps[snap_cnt].ls = g_de.apps[ai].last_launch_seq;
                if (snaps[snap_cnt].cmd) snap_cnt++;
            }
            de_app_free_fields(&g_de.apps[ai]);
        }
        g_de.app_count = 0;
    }

    /* Populate built-in shell apps from shared spec table */
    for (size_t i = 0; i < sizeof(s_builtin_specs) / sizeof(s_builtin_specs[0]); i++) {
        de_app_entry_t b;
        memset(&b, 0, sizeof(b));
        b.name = de_strdup(TR(s_builtin_specs[i].key, s_builtin_specs[i].name_fb));
        b.desc = de_strdup(TR(s_builtin_specs[i].dkey, s_builtin_specs[i].desc_fb));
        b.exec_cmd = de_strdup(s_builtin_specs[i].cmd);
        b.icon_path = de_strdup(s_builtin_specs[i].ico_p);
        b.icon_kind = s_builtin_specs[i].ico;
        b.category = s_builtin_specs[i].cat;
        b.exec_type = 4;
        add_or_update_app(&b);
    }

    scan_app_directory(DE_META_DIR, 0);
    scan_app_directory("/applications", 2);
    scan_app_directory("/kmods", 0);
    scan_app_directory("/drivers", 0);
    scan_app_directory("/home/user/Desktop", 0);
    scan_app_directory("/home/user/Downloads", 0);

    if (snaps) {
        for (int si = 0; si < snap_cnt; si++) {
            for (int ai = 0; ai < g_de.app_count; ai++) {
                if (strcmp(DE_S(g_de.apps[ai].exec_cmd), snaps[si].cmd) == 0) {
                    g_de.apps[ai].launch_count = snaps[si].lc;
                    g_de.apps[ai].last_launch_seq = snaps[si].ls;
                    break;
                }
            }
            kfree(snaps[si].cmd);
        }
        kfree(snaps);
    }

    /* Apply saved launch frequency metrics & autostart flags */
    char *line = NULL; int lcap = 0;
    char *rtxt = de_read_entire_file(DE_RECENT_PATH, 131072u, NULL);
    if (rtxt) {
        const char *p = rtxt;
        while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
            if (strncmp(line, "FREQ=", 5) == 0) {
                char *v = line + 5;
                char *s1 = strchr(v, '|');
                char *s2 = s1 ? strchr(s1 + 1, '|') : NULL;
                if (s1) {
                    *s1 = '\0';
                    uint32_t cnt = (uint32_t)parse_int_token(s1 + 1, 0);
                    uint32_t seq = s2 ? (uint32_t)parse_int_token(s2 + 1, 0) : 0u;
                    for (int ai = 0; ai < g_de.app_count; ai++) {
                        if (strcmp(DE_S(g_de.apps[ai].exec_cmd), v) == 0 && g_de.apps[ai].launch_count == 0u) {
                            g_de.apps[ai].launch_count = cnt;
                            g_de.apps[ai].last_launch_seq = seq;
                            if (seq >= g_de.seq_counter) g_de.seq_counter = seq + 1u;
                        }
                    }
                }
            }
        }
        kfree(rtxt);
    }

    char *atxt = de_read_entire_file(DE_AUTOSTART_PATH, 32768u, NULL);
    if (atxt) {
        for (int ai = 0; ai < g_de.app_count; ai++) g_de.apps[ai].autostart = false;
        const char *p = atxt;
        while ((line = next_line_copy(&p, &line, &lcap)) != NULL) {
            if (line[0] && line[0] != '#') {
                char *sep = strchr(line, '|');
                bool en = true;
                if (sep) { *sep = '\0'; en = (parse_int_token(sep + 1, 1) != 0); }
                if (en) {
                    for (int ai = 0; ai < g_de.app_count; ai++) {
                        if (strcmp(DE_S(g_de.apps[ai].exec_cmd), line) == 0) g_de.apps[ai].autostart = true;
                    }
                }
            }
        }
        kfree(atxt);
    }
    if (line) kfree(line);
}

const char *de_app_display_name(const char *exec_path) {
    if (!exec_path || !exec_path[0]) return NULL;
    if (strcmp(exec_path, "/applications/elf_loader") == 0)   return "ELF32 Loader";
    if (strcmp(exec_path, "/applications/elf64_loader") == 0) return "ELF64 Loader";
    for (int i = 0; i < g_de.app_count; i++) {
        if (strcmp(DE_S(g_de.apps[i].exec_cmd), exec_path) == 0 &&
            g_de.apps[i].name && g_de.apps[i].name[0]) {
            return g_de.apps[i].name;
        }
    }
    return NULL;
}

void de_catalog_probe_binary_meta(const char *exec_path, const char *type_lbl,
                                  uint8_t ftype, uint8_t *io_icon_kind) {
    if (!exec_path || exec_path[0] != '/') return;
    if (ftype != DE_FTYPE_ELF32 && ftype != DE_FTYPE_ELF64 &&
        ftype != DE_FTYPE_BINFMT && ftype != DE_FTYPE_FLATEXE &&
        ftype != DE_FTYPE_DRV) {
        return;
    }
    if (catalog_find_target(exec_path) != NULL) return;
    char *meta_p = de_str_fmt("%s.meta", exec_path);
    if (!meta_p) return;
    struct ipo_inode st;
    if (ipo_fs_stat(meta_p, &st)) {
        de_app_entry_t a;
        memset(&a, 0, sizeof(a));
        a.name = de_strdup(de_basename(exec_path));
        a.exec_cmd = de_strdup(exec_path);
        a.desc = de_strdup(type_lbl ? type_lbl : "Executable");
        a.category = classify_app_category(exec_path, NULL);
        a.exec_type = (ftype == DE_FTYPE_DRV) ? 3u : (ftype == DE_FTYPE_BINFMT ? 2u : 0u);
        a.icon_kind = io_icon_kind ? *io_icon_kind : DE_ICON_APP;
        parse_meta_into_app(meta_p, &a);
        uint8_t ck = icon_kind_for_category(a.category);
        if (ck != DE_ICON_APP) a.icon_kind = ck;
        if (!a.icon_path || !a.icon_path[0]) {
            char ibuf[160];
            const char *res = de_icon_path_for_target(exec_path, false, a.icon_kind, ibuf, sizeof(ibuf));
            if (res && res[0]) a.icon_path = de_strdup(res);
        }
        if (io_icon_kind) *io_icon_kind = a.icon_kind;
        add_or_update_app(&a);
    }
    kfree(meta_p);
}

void de_catalog_record_launch(const char *cmd_or_path) {
    if (!cmd_or_path || !cmd_or_path[0]) return;
    g_de.seq_counter++;
    for (int i = 0; i < g_de.app_count; i++) {
        if (strcmp(DE_S(g_de.apps[i].exec_cmd), cmd_or_path) == 0) {
            g_de.apps[i].launch_count++;
            g_de.apps[i].last_launch_seq = g_de.seq_counter;
            return;
        }
    }
}

void de_recent_add(const char *path, uint8_t icon_kind) {
    if (!path || !path[0]) return;
    g_de.seq_counter++;
    for (int i = 0; i < g_de.recent_count; i++) {
        if (strcmp(DE_S(g_de.recents[i].path), path) == 0) {
            de_recent_t tmp = g_de.recents[i];
            for (int j = i; j > 0; j--) g_de.recents[j] = g_de.recents[j - 1];
            tmp.last_used_seq = g_de.seq_counter;
            g_de.recents[0] = tmp;
            return;
        }
    }
    if (g_de.recent_count >= g_de.recent_cap && g_de.recent_count < 32) {
        de_recent_t *nr = (de_recent_t *)de_vec_grow(g_de.recents, &g_de.recent_cap, (int)sizeof(de_recent_t), 16);
        if (nr) g_de.recents = nr;
    }
    int max_keep = (g_de.recent_cap > 0) ? g_de.recent_cap : 0;
    if (max_keep == 0) return;
    if (g_de.recent_count >= max_keep) {
        de_recent_free_fields(&g_de.recents[max_keep - 1]);
    }
    int shift_end = (g_de.recent_count < max_keep) ? g_de.recent_count : (max_keep - 1);
    for (int j = shift_end; j > 0; j--) g_de.recents[j] = g_de.recents[j - 1];
    memset(&g_de.recents[0], 0, sizeof(de_recent_t));
    g_de.recents[0].path = de_strdup(path);
    g_de.recents[0].name = de_strdup(de_basename(path));
    g_de.recents[0].icon_kind = icon_kind;
    g_de.recents[0].last_used_seq = g_de.seq_counter;
    if (g_de.recent_count < max_keep) g_de.recent_count++;
}

const de_assoc_t *de_assoc_find(const char *path) {
    if (!path) return NULL;
    const char *base = de_basename(path);
    const char *dot = strrchr(base, '.');
    const char *ext = dot ? dot : "";
    for (int i = 0; i < g_de.assoc_count; i++) {
        if (de_strcasecmp(g_de.assocs[i].ext, ext) == 0) return &g_de.assocs[i];
    }
    /* Match well-known config/layout/theme extensions even on upgraded disks */
    if (strcmp(path, "/autorun") == 0 || de_strcasecmp(ext, ".lay") == 0 ||
        de_strcasecmp(ext, ".thm") == 0 || de_strcasecmp(ext, ".lng") == 0) {
        static const de_assoc_t s_autorun_assoc = {
            (char *)(uintptr_t)"cfg",
            (char *)(uintptr_t)"builtin:editor",
            (char *)(uintptr_t)"Text Editor"
        };
        return &s_autorun_assoc;
    }
    return NULL;
}

void de_assoc_set(const char *ext, const char *runner, const char *label) {
    if (!ext || !ext[0] || !runner || !runner[0]) return;
    for (int i = 0; i < g_de.assoc_count; i++) {
        if (de_strcasecmp(g_de.assocs[i].ext, ext) == 0) {
            (void)de_set_str(&g_de.assocs[i].runner, runner);
            (void)de_set_str(&g_de.assocs[i].label, label ? label : runner);
            return;
        }
    }
    if (g_de.assoc_count >= g_de.assoc_cap) {
        de_assoc_t *na = (de_assoc_t *)de_vec_grow(g_de.assocs, &g_de.assoc_cap, (int)sizeof(de_assoc_t), 16);
        if (!na) return;
        g_de.assocs = na;
    }
    de_assoc_t *slot = &g_de.assocs[g_de.assoc_count++];
    memset(slot, 0, sizeof(*slot));
    slot->ext = de_strdup(ext);
    slot->runner = de_strdup(runner);
    slot->label = de_strdup(label ? label : runner);
}

/* ============================================================================
 * File Manipulation Helpers (Copy / Move / Recursive Delete / Storage Telemetry)
 * ============================================================================ */

bool de_fs_copy_file(const char *src, const char *dst) {
    if (!src || !dst || strcmp(src, dst) == 0) return false;
    struct ipo_inode st;
    if (!ipo_fs_stat(src, &st) || (st.mode & IPO_INODE_TYPE_DIR) != 0) return false;

    int sfd = ipo_fs_open(src);
    if (sfd < 0) return false;
    if (ipo_fs_stat(dst, &st)) {
        (void)ipo_fs_delete(dst);
    }
    if (ipo_fs_create(dst, IPO_INODE_TYPE_FILE) < 0) {
        ipo_fs_close(sfd);
        return false;
    }
    int dfd = ipo_fs_open(dst);
    if (dfd < 0) {
        ipo_fs_close(sfd);
        return false;
    }

    uint8_t *chunk = (uint8_t *)kmalloc(4096u);
    if (!chunk) {
        ipo_fs_close(sfd); ipo_fs_close(dfd);
        return false;
    }
    uint32_t total = (uint32_t)st.size;
    uint32_t off = 0u;
    bool ok = true;
    /* Re-stat src size for safety */
    if (ipo_fs_stat(src, &st)) total = (uint32_t)st.size;
    while (off < total) {
        uint32_t want = total - off;
        if (want > 4096u) want = 4096u;
        int nr = ipo_fs_read(sfd, chunk, want, off);
        if (nr <= 0) break;
        int nw = ipo_fs_write(dfd, chunk, (uint32_t)nr, off);
        if (nw != nr) { ok = false; break; }
        off += (uint32_t)nr;
    }
    kfree(chunk);
    ipo_fs_close(sfd);
    ipo_fs_close(dfd);
    de_fs_notify_mutated();
    return ok;
}

bool de_fs_move_file(const char *src, const char *dst) {
    if (!src || !dst || strcmp(src, dst) == 0) return false;
    if (ipo_fs_rename(src, dst)) {
        de_fs_notify_mutated();
        return true;
    }
    struct ipo_inode st;
    if (ipo_fs_stat(src, &st) && (st.mode & IPO_INODE_TYPE_DIR) == 0) {
        if (de_fs_copy_file(src, dst)) {
            (void)ipo_fs_delete(src);
            de_fs_notify_mutated();
            return true;
        }
    }
    return false;
}

bool de_fs_delete_recursive(const char *path) {
    if (!path || strcmp(path, "/") == 0 || strcmp(path, "/autorun") == 0) return false;
    struct ipo_inode st;
    if (!ipo_fs_stat(path, &st)) return false;
    if ((st.mode & IPO_INODE_TYPE_DIR) == 0) {
        bool ok = ipo_fs_delete(path);
        de_fs_notify_mutated();
        return ok;
    }
    char *raw = de_fs_list_dir_alloc(path, NULL);
    if (raw) {
        const char *p = raw;
        while (*p) {
            const char *eol = strchr(p, '\n');
            size_t el = eol ? (size_t)(eol - p) : strlen(p);
            if (el > 0u) {
                size_t nl = (p[el - 1u] == '/') ? (el - 1u) : el;
                char *nm = de_strndup(p, nl);
                if (nm) {
                    if (strcmp(nm, ".") != 0 && strcmp(nm, "..") != 0) {
                        char *child = de_join_path_alloc(path, nm);
                        if (child) {
                            (void)de_fs_delete_recursive(child);
                            kfree(child);
                        }
                    }
                    kfree(nm);
                }
            }
            p = eol ? (eol + 1) : (p + strlen(p));
        }
        kfree(raw);
    }
    bool ok = ipo_fs_rmdir(path);
    de_fs_notify_mutated();
    return ok;
}

void de_fs_refresh_storage_stats(void) {
    uint64_t total_b = 0ULL, used_b = 0ULL, free_b = 0ULL;
    if (ipo_fs_get_block_stats(&total_b, &used_b, &free_b)) {
        g_de.disk_total_kb = total_b / 2ULL;
        g_de.disk_free_kb = free_b / 2ULL;
    }
}

void de_fs_notify_mutated(void) {
    g_de.fs_epoch++;
    g_de.fs_dir_hash = 0ULL;
    de_fs_refresh_storage_stats();
}

#define DE_KFREE_NULL(p) do { if (p) { kfree(p); (p) = NULL; } } while (0)

void de_free_all_state(void) {
    de_locale_free();
    if (g_de.locales) {
        for (int i = 0; i < g_de.locale_count; i++) de_loc_meta_free(&g_de.locales[i]);
        kfree(g_de.locales); g_de.locales = NULL; g_de.locale_count = 0; g_de.locale_cap = 0;
    }
    de_icon_cache_clear();
    de_theme_free(&g_de.theme);
    if (g_de.themes) {
        for (int i = 0; i < g_de.theme_count; i++) de_theme_free(&g_de.themes[i]);
        kfree(g_de.themes); g_de.themes = NULL; g_de.theme_count = 0; g_de.theme_cap = 0;
    }
    de_layout_free(&g_de.layout);
    if (g_de.layouts) {
        for (int i = 0; i < g_de.layout_count; i++) de_layout_free(&g_de.layouts[i]);
        kfree(g_de.layouts); g_de.layouts = NULL; g_de.layout_count = 0; g_de.layout_cap = 0;
    }
    de_pins_clear_list(0); DE_KFREE_NULL(g_de.desk_pins);
    de_pins_clear_list(1); DE_KFREE_NULL(g_de.panel_pins);
    de_pins_clear_list(2); DE_KFREE_NULL(g_de.start_pins);
    if (g_de.apps) {
        for (int i = 0; i < g_de.app_count; i++) de_app_free_fields(&g_de.apps[i]);
        DE_KFREE_NULL(g_de.apps); g_de.app_count = 0;
    }
    if (g_de.recents) {
        for (int i = 0; i < g_de.recent_count; i++) de_recent_free_fields(&g_de.recents[i]);
        DE_KFREE_NULL(g_de.recents); g_de.recent_count = 0;
    }
    if (g_de.assocs) {
        for (int i = 0; i < g_de.assoc_count; i++) de_assoc_free_fields(&g_de.assocs[i]);
        DE_KFREE_NULL(g_de.assocs); g_de.assoc_count = 0;
    }
    if (g_de.fs_entries) {
        for (int i = 0; i < g_de.fs_count; i++) {
            DE_KFREE_NULL(g_de.fs_entries[i].name);
            DE_KFREE_NULL(g_de.fs_entries[i].full_path);
        }
        DE_KFREE_NULL(g_de.fs_entries); g_de.fs_count = 0;
    }
    if (g_de.fs_hist) {
        for (int i = 0; i < g_de.fs_hist_len; i++) DE_KFREE_NULL(g_de.fs_hist[i]);
        DE_KFREE_NULL(g_de.fs_hist); g_de.fs_hist_len = 0;
    }
    if (g_de.search_hits) {
        for (int i = 0; i < g_de.search_hit_count; i++) {
            DE_KFREE_NULL(g_de.search_hits[i].title);
            DE_KFREE_NULL(g_de.search_hits[i].subtitle);
            DE_KFREE_NULL(g_de.search_hits[i].target);
        }
        DE_KFREE_NULL(g_de.search_hits); g_de.search_hit_count = 0;
    }
    if (g_de.notifs) {
        for (int i = 0; i < g_de.notif_count; i++) {
            DE_KFREE_NULL(g_de.notifs[i].title);
            DE_KFREE_NULL(g_de.notifs[i].msg);
        }
        DE_KFREE_NULL(g_de.notifs); g_de.notif_count = 0;
    }
    if (g_de.clip_paths) {
        for (int i = 0; i < g_de.clip_count; i++) DE_KFREE_NULL(g_de.clip_paths[i]);
        DE_KFREE_NULL(g_de.clip_paths); g_de.clip_count = 0;
    }
    if (g_de.mon_procs) {
        for (int i = 0; i < g_de.mon_proc_count; i++) DE_KFREE_NULL(g_de.mon_procs[i].name);
        DE_KFREE_NULL(g_de.mon_procs); g_de.mon_proc_count = 0;
    }
    DE_KFREE_NULL(g_de.ed_buf);
    DE_KFREE_NULL(g_de.iv_pixels);
    if (g_de.providers) {
        for (int i = 0; i < g_de.provider_count; i++) {
            DE_KFREE_NULL(g_de.providers[i].tab_id);
            DE_KFREE_NULL(g_de.providers[i].title);
            DE_KFREE_NULL(g_de.providers[i].subtitle);
            DE_KFREE_NULL(g_de.providers[i].items);
            DE_KFREE_NULL(g_de.providers[i].ev_queue);
        }
        DE_KFREE_NULL(g_de.providers);
        g_de.provider_count = 0;
    }
    for (int i = 0; i < DE_WIN_COUNT; i++) DE_KFREE_NULL(g_de.wins[i].title);
    DE_KFREE_NULL(g_de.ctx.target_cmd);
    DE_KFREE_NULL(g_de.ctx.target_label);
    for (int i = 0; i < 8; i++) DE_KFREE_NULL(g_de.ctx.labels[i]);
    DE_KFREE_NULL(g_de.cfg.theme_name);
    DE_KFREE_NULL(g_de.cfg.layout_name);
    DE_KFREE_NULL(g_de.cfg.user_name);
    DE_KFREE_NULL(g_de.cfg.lock_pin);
    DE_KFREE_NULL(g_de.cfg.locale_code);
    DE_KFREE_NULL(g_de.start_search);
    DE_KFREE_NULL(g_de.modal_title);
    DE_KFREE_NULL(g_de.modal_msg);
    DE_KFREE_NULL(g_de.modal_path);
    DE_KFREE_NULL(g_de.lock_input);
    DE_KFREE_NULL(g_de.drag_fs_path);
    DE_KFREE_NULL(g_de.fs_cwd);
    DE_KFREE_NULL(g_de.fs_filter);
    DE_KFREE_NULL(g_de.fs_addr_buf);
    DE_KFREE_NULL(g_de.fs_prompt_buf);
    DE_KFREE_NULL(g_de.fs_preview);
    DE_KFREE_NULL(g_de.fs_preview_path);
    DE_KFREE_NULL(g_de.set_theme_new);
    DE_KFREE_NULL(g_de.set_pin_buf);
    DE_KFREE_NULL(g_de.set_assoc_ext);
    DE_KFREE_NULL(g_de.set_status);
    DE_KFREE_NULL(g_de.mon_cap_line);
    DE_KFREE_NULL(g_de.ed_path);
    DE_KFREE_NULL(g_de.ed_status);
    DE_KFREE_NULL(g_de.iv_path);
    DE_KFREE_NULL(g_de.iv_status);
    de_term_free();
    DE_KFREE_NULL(g_de.pending_cmd);
}
