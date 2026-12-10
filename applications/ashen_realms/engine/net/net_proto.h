#ifndef ASHEN_NET_PROTO_H
#define ASHEN_NET_PROTO_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "../util/types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ASHEN_NET_PROTO_VER   1u
#define ASHEN_DEFAULT_PORT    44777u
#define ASHEN_WIRE_MAGIC      0x4152u /* 'AR' */
#define ASHEN_MAX_PACKET_SZ   1200u

/* Wire packet flags */
#define WIRE_FLAG_RELIABLE    (1u << 0)
#define WIRE_FLAG_ACK_ONLY    (1u << 1)
#define WIRE_FLAG_FRAGMENT    (1u << 2)
#define WIRE_FLAG_TCP_RELAY   (1u << 3)

typedef enum {
    OP_NONE = 0,
    OP_PING = 1,
    OP_PONG = 2,
    OP_DISCOVER_REQ = 3,
    OP_DISCOVER_RESP = 4,
    OP_HELLO = 5,
    OP_WELCOME = 6,
    OP_DISCONNECT = 7,
    OP_CLIENT_INPUT = 8,
    OP_SNAPSHOT = 9,
    OP_RPG_SYNC = 10,
    OP_RPG_ACTION = 11,
    OP_CHAT = 12,
    OP_PARTY_CMD = 13,
    OP_PARTY_STATE = 14,
    OP_TRADE_CMD = 15,
    OP_TRADE_STATE = 16,
    OP_WORLD_EVENT = 17,
    OP_RELAY_JOIN = 18,
    OP_RELAY_FWD = 19,
    OP_HEARTBEAT = 20
} net_opcode_t;

/* RPG Actions (client -> authoritative server) */
typedef enum {
    RACT_SWITCH_CLASS = 1,   /* aux0 = class_id */
    RACT_ALLOC_ATTR,         /* aux0 = attr_id (0..7) */
    RACT_UPGRADE_SKILL,      /* aux0 = skill_slot (0..5) */
    RACT_EQUIP_ITEM,         /* aux0 = inv_idx */
    RACT_UNEQUIP_SLOT,       /* aux0 = equip_slot */
    RACT_USE_ITEM,           /* aux0 = inv_idx */
    RACT_DROP_ITEM,          /* aux0 = inv_idx */
    RACT_PICKUP_NEAREST,
    RACT_UPGRADE_GEAR,       /* aux0 = inv_idx or -1 for equipped weapon/armor(aux1) */
    RACT_ENCHANT_GEAR,       /* aux0 = inv_idx */
    RACT_CRAFT_RECIPE,       /* aux0 = recipe_id */
    RACT_SHOP_BUY,           /* aux0 = shop_item_id */
    RACT_SHOP_SELL,          /* aux0 = inv_idx */
    RACT_USE_PORTAL,
    RACT_RESPAWN,
    RACT_INTERACT_OBJECT,
    RACT_SET_LOOT_MODE,      /* aux0 = loot_mode */
    RACT_SAVE_NOW,
    RACT_TOGGLE_MOUNT,
    RACT_TOGGLE_COOP_HOST,
    RACT_REPROFILE_CLASS,    /* aux0 = class_id */
    RACT_RESPEC_ATTRS,
    RACT_CREATIVE_SPAWN,     /* aux0 = category 0..9 */
    RACT_CREATIVE_TELEPORT,  /* aux0 = region_id 0..10 */
    RACT_CREATIVE_TOGGLE_GOD,
    RACT_SET_DIFFICULTY      /* aux0 = world_difficulty_t */
} rpg_action_t;

typedef enum {
    PCMD_CREATE = 1,
    PCMD_INVITE,
    PCMD_ACCEPT,
    PCMD_LEAVE,
    PCMD_KICK,
    PCMD_REVIVE_ALLY
} party_cmd_t;

typedef enum {
    TCMD_REQUEST = 1,
    TCMD_ACCEPT_REQ,
    TCMD_ADD_ITEM,
    TCMD_SET_GOLD,
    TCMD_LOCK,
    TCMD_CONFIRM,
    TCMD_CANCEL
} trade_cmd_t;

typedef struct {
    uint16_t magic;
    uint8_t  flags;
    uint8_t  opcode;
    uint16_t seq;
    uint16_t ack;
    uint32_t ack_bits;
    uint32_t session_token;
    uint16_t payload_len;
    uint16_t hdr_crc16;
} wire_header_t;

#define WIRE_HDR_SIZE 20u

typedef struct {
    uint8_t *buf;
    size_t   cap;
    size_t   pos;
    bool     overflow;
} proto_wr_t;

typedef struct {
    const uint8_t *buf;
    size_t         len;
    size_t         pos;
    bool           underflow;
} proto_rd_t;

void proto_wr_init(proto_wr_t *w, uint8_t *buf, size_t cap);
void proto_wr_u8(proto_wr_t *w, uint8_t v);
void proto_wr_i16(proto_wr_t *w, int16_t v);
void proto_wr_u16(proto_wr_t *w, uint16_t v);
void proto_wr_i32(proto_wr_t *w, int32_t v);
void proto_wr_u32(proto_wr_t *w, uint32_t v);
void proto_wr_u64(proto_wr_t *w, uint64_t v);
void proto_wr_f32(proto_wr_t *w, float v);
void proto_wr_bytes(proto_wr_t *w, const void *data, size_t len);
void proto_wr_str(proto_wr_t *w, const char *s, size_t max_len);

void     proto_rd_init(proto_rd_t *r, const uint8_t *buf, size_t len);
uint8_t  proto_rd_u8(proto_rd_t *r);
int16_t  proto_rd_i16(proto_rd_t *r);
uint16_t proto_rd_u16(proto_rd_t *r);
int32_t  proto_rd_i32(proto_rd_t *r);
uint32_t proto_rd_u32(proto_rd_t *r);
uint64_t proto_rd_u64(proto_rd_t *r);
float    proto_rd_f32(proto_rd_t *r);
void     proto_rd_bytes(proto_rd_t *r, void *out, size_t len);
void     proto_rd_str(proto_rd_t *r, char *out, size_t cap);

size_t wire_encode_packet(uint8_t *out, size_t out_cap, const wire_header_t *hdr,
                          const void *payload, size_t payload_len);
bool   wire_decode_packet(const uint8_t *raw, size_t raw_len, wire_header_t *out_hdr,
                          const uint8_t **out_payload);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_NET_PROTO_H */
