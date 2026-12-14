#ifndef SLATE_SETTINGS_H
#define SLATE_SETTINGS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Slate Graphical Shell (IPO_OS) — Extensible Settings Hook ABI
 *
 * Shared between:
 *   1. Kernel modules (.kmd) via ipo_ext_call("slate.settings", op, ...)
 *   2. Userland applications via syscall(IPO_SYSCALL_SLATE_SETTINGS_CALL, ...)
 * ============================================================================ */

#define SLATE_SETTINGS_ABI_MAGIC     0x49534554u /* 'ISET' */
#define SLATE_SETTINGS_ABI_VERSION   1u
#define SLATE_SETTINGS_EXT_NAME      "slate.settings"
#define IPO_SYSCALL_SLATE_SETTINGS_CALL 0x2250u

/* Operations (op passed to ipo_ext_call or syscall arg0) */
enum {
    SLATE_SET_OP_PING         = 0u,
    SLATE_SET_OP_REGISTER_TAB = 1u, /* a0 = const slate_settings_tab_t * -> ret id (>0) */
    SLATE_SET_OP_UNREGISTER   = 2u, /* a0 = provider_id */
    SLATE_SET_OP_ADD_ITEM     = 3u, /* a0 = provider_id, a1 = const slate_settings_item_t * */
    SLATE_SET_OP_SET_VALUE    = 4u, /* a0 = provider_id, a1 = key, a2 = int_val, a3 = str_val */
    SLATE_SET_OP_GET_VALUE    = 5u, /* a0 = provider_id, a1 = key, a2 = int32_t*, a3 = char* (cap 64) */
    SLATE_SET_OP_POLL_EVENT   = 6u  /* a0 = provider_id, a1 = slate_settings_event_t * */
};

/* Setting widget types */
enum {
    SLATE_SET_BOOL   = 1u, /* Toggle switch (int_val 0 or 1) */
    SLATE_SET_INT    = 2u, /* Integer stepper [min_val..max_val, step] */
    SLATE_SET_CHOICE = 3u, /* Pipe-separated options in choices ("A|B|C"), index in int_val */
    SLATE_SET_BUTTON = 4u, /* Action trigger button */
    SLATE_SET_INFO   = 5u  /* Read-only status line (str_val) */
};

typedef int (*slate_setting_change_fn_t)(const char *key, int32_t int_val,
                                         const char *str_val, void *ctx);
typedef int (*slate_setting_refresh_fn_t)(const char *key, int32_t *out_int,
                                          char *out_str, uint32_t str_cap, void *ctx);

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t struct_size;
    uint32_t owner_pid;      /* 0 for Ring-0 driver, PID for userland */
    char     tab_id[32];     /* Unique stable id, e.g. "drv.touchpad" */
    char     title[32];      /* Localized/display tab title in Settings sidebar */
    char     subtitle[64];   /* Short header description */
    slate_setting_change_fn_t  on_change;
    slate_setting_refresh_fn_t on_refresh;
    void                      *ctx;
} slate_settings_tab_t;

typedef struct {
    uint32_t type;           /* SLATE_SET_* */
    char     key[32];
    char     label[48];
    char     desc[64];
    int32_t  int_val;
    int32_t  min_val;
    int32_t  max_val;
    int32_t  step;
    char     str_val[64];
    char     choices[128];   /* For SLATE_SET_CHOICE: "Opt1|Opt2|Opt3" */
} slate_settings_item_t;

typedef struct {
    uint32_t type;           /* Setting item type triggered */
    char     key[32];
    int32_t  int_val;
    char     str_val[64];
} slate_settings_event_t;

#ifdef _IPO_SYSCALL_H
static inline int slate_settings_user_call(uint32_t op, uint32_t a0, uint32_t a1,
                                           uint32_t a2, uint32_t a3) {
    uint32_t args[5] = { op, a0, a1, a2, a3 };
    return (int)ipo_syscall(IPO_SYSCALL_SLATE_SETTINGS_CALL, 5u, args);
}
#endif

/* Backwards-compatible aliases */
#define IPO_DE_SETTINGS_ABI_MAGIC    SLATE_SETTINGS_ABI_MAGIC
#define IPO_DE_SETTINGS_ABI_VERSION  SLATE_SETTINGS_ABI_VERSION
#define IPO_DE_SETTINGS_EXT_NAME     SLATE_SETTINGS_EXT_NAME
#define IPO_SYSCALL_DE_SETTINGS_CALL IPO_SYSCALL_SLATE_SETTINGS_CALL
#define IPO_DE_SET_OP_PING           SLATE_SET_OP_PING
#define IPO_DE_SET_OP_REGISTER_TAB   SLATE_SET_OP_REGISTER_TAB
#define IPO_DE_SET_OP_UNREGISTER     SLATE_SET_OP_UNREGISTER
#define IPO_DE_SET_OP_ADD_ITEM       SLATE_SET_OP_ADD_ITEM
#define IPO_DE_SET_OP_SET_VALUE      SLATE_SET_OP_SET_VALUE
#define IPO_DE_SET_OP_GET_VALUE      SLATE_SET_OP_GET_VALUE
#define IPO_DE_SET_OP_POLL_EVENT     SLATE_SET_OP_POLL_EVENT
#define IPO_DE_SET_BOOL              SLATE_SET_BOOL
#define IPO_DE_SET_INT               SLATE_SET_INT
#define IPO_DE_SET_CHOICE            SLATE_SET_CHOICE
#define IPO_DE_SET_BUTTON            SLATE_SET_BUTTON
#define IPO_DE_SET_INFO              SLATE_SET_INFO
typedef slate_setting_change_fn_t    ipo_de_setting_change_fn_t;
typedef slate_setting_refresh_fn_t   ipo_de_setting_refresh_fn_t;
typedef slate_settings_tab_t         ipo_de_settings_tab_t;
typedef slate_settings_item_t        ipo_de_settings_item_t;
typedef slate_settings_event_t       ipo_de_settings_event_t;
#ifdef _IPO_SYSCALL_H
#define ipo_de_settings_user_call    slate_settings_user_call
#endif

#ifdef __cplusplus
}
#endif

#endif /* SLATE_SETTINGS_H */
