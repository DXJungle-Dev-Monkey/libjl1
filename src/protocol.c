/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libjl1 protocol layer: framing, identities, payload formats and the
 * relay extension trailer. Faithful C11 port of junglelink-protocol.mjs
 * (DX Jungle Studio) and Jl1Protocol.java / Jl1Ext.java (JL1 Chat),
 * which are byte-identical on the wire. See PROTOCOL.md in the
 * JungleLink-JL1 repository for the specification.
 *
 * A callsign in a frame is a claim, never proof of identity. Received
 * text is data only; nothing here executes it or auto-replies.
 */
#include "jl1_internal.h"
#include <ctype.h>
#include <stdio.h>

/* ---------------------------------------------------------------- CRC32 */
uint32_t jl_crc32(const uint8_t *bytes, size_t len)
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; i++) {
        crc ^= bytes[i];
        for (int k = 0; k < 8; k++)
            crc = (crc & 1) ? 0xedb88320u ^ (crc >> 1) : crc >> 1;
    }
    return crc ^ 0xffffffffu;
}

/* ------------------------------------------------------------- identities */
/* Identity wire form: "CALLSIGN[-SSID][@username]" (SSID 0..15, 0 is
 * the bare call and canonicalises away). Broadcast is "*", group
 * addresses start with "@" (for example "@JUNGLE"). */
int jl1_normalize_identity(const char *in, char *out, size_t out_cap)
{
    if (!in || !out || out_cap == 0) return JL1_ERR_INVALID;
    char text[64];
    size_t len = strlen(in);
    while (len > 0 && isspace((unsigned char)in[len - 1])) len--;
    size_t start = 0;
    while (start < len && isspace((unsigned char)in[start])) start++;
    len -= start;
    if (len == 0 || len >= sizeof(text)) return JL1_ERR_INVALID;
    for (size_t i = 0; i < len; i++)
        text[i] = (char)toupper((unsigned char)in[start + i]);
    text[len] = '\0';
    if (strcmp(text, "*") == 0) {
        if (out_cap < 2) return JL1_ERR_NO_SPACE;
        memcpy(out, "*", 2);
        return JL1_OK;
    }
    if (text[0] == '@') { /* group */
        if (len < 2 || len > 21) return JL1_ERR_INVALID;
        for (size_t i = 1; i < len; i++) {
            char c = text[i];
            if (!isalnum((unsigned char)c) && c != '_' && c != '.' && c != '-')
                return JL1_ERR_INVALID;
        }
        if (len > JL1_MAX_IDENTITY || len + 1 > out_cap)
            return JL1_ERR_INVALID;
        memcpy(out, text, len + 1);
        return JL1_OK;
    }
    /* station: [A-Z0-9/]{2,16} (-[0-9]{1,2})? (@[A-Z0-9_.-]{1,20})? */
    size_t i = 0;
    while (i < len && (isalnum((unsigned char)text[i]) || text[i] == '/')) i++;
    if (i < 2 || i > 16) return JL1_ERR_INVALID;
    char result[64];
    size_t rlen = i;
    memcpy(result, text, i);
    if (i < len && text[i] == '-') {
        size_t j = i + 1;
        int ssid = 0, digits = 0;
        while (j < len && isdigit((unsigned char)text[j])) {
            ssid = ssid * 10 + (text[j] - '0');
            j++; digits++;
        }
        if (digits < 1 || digits > 2 || ssid > 15) return JL1_ERR_INVALID;
        if (ssid > 0) {
            int n = snprintf(result + rlen, sizeof(result) - rlen,
                             "-%d", ssid);
            if (n < 0) return JL1_ERR_INVALID;
            rlen += (size_t)n;
        }
        i = j;
    }
    if (i < len && text[i] == '@') {
        size_t ulen = len - i - 1;
        if (ulen < 1 || ulen > 20) return JL1_ERR_INVALID;
        for (size_t j = i + 1; j < len; j++) {
            char c = text[j];
            if (!isalnum((unsigned char)c) && c != '_' && c != '.' && c != '-')
                return JL1_ERR_INVALID;
        }
        memcpy(result + rlen, text + i, len - i);
        rlen += len - i;
        i = len;
    }
    if (i != len) return JL1_ERR_INVALID;
    result[rlen] = '\0';
    if (rlen > JL1_MAX_IDENTITY) return JL1_ERR_INVALID;
    if (rlen + 1 > out_cap) return JL1_ERR_NO_SPACE;
    memcpy(out, result, rlen + 1);
    return JL1_OK;
}

int jl_identity_valid_src(const char *normalized)
{
    return normalized && normalized[0] &&
           strcmp(normalized, "*") != 0 && normalized[0] != '@';
}

int jl_is_broadcast_identity(const char *normalized)
{
    return normalized &&
           (strcmp(normalized, "*") == 0 || normalized[0] == '@');
}

int jl_grid_valid(const char *grid)
{
    if (!grid) return 0;
    size_t len = strlen(grid);
    if (len != 4 && len != 6) return 0;
    if (grid[0] < 'A' || grid[0] > 'R' || grid[1] < 'A' || grid[1] > 'R')
        return 0;
    if (!isdigit((unsigned char)grid[2]) || !isdigit((unsigned char)grid[3]))
        return 0;
    if (len == 6 &&
        (grid[4] < 'A' || grid[4] > 'X' || grid[5] < 'A' || grid[5] > 'X'))
        return 0;
    return 1;
}

/* ---------------------------------------------------------------- framing */
/* Frame layout (big-endian): magic "JL", version|type, flags,
 * session id u16, message id u16, fragment index, fragment count,
 * src len + src, dst len + dst, payload len u16 + payload, CRC32. */
int jl1_frame_encode(const jl1_tx_options *options, const char *src,
                     const uint8_t *payload, size_t payload_len,
                     uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (!options || !src || !out) return JL1_ERR_INVALID;
    char src_norm[JL1_MAX_IDENTITY + 1], dst_norm[JL1_MAX_IDENTITY + 1];
    if (jl1_normalize_identity(src, src_norm, sizeof(src_norm)) != JL1_OK ||
        !jl_identity_valid_src(src_norm))
        return JL1_ERR_INVALID;
    const char *dst = options->dst && options->dst[0] ? options->dst : "*";
    if (jl1_normalize_identity(dst, dst_norm, sizeof(dst_norm)) != JL1_OK)
        return JL1_ERR_INVALID;
    int type = options->type ? options->type : JL1_TYPE_CHAT;
    if (payload_len > JL1_MAX_FRAGMENT_DATA && type == JL1_TYPE_CHAT)
        return JL1_ERR_TOO_LARGE;
    if (payload_len > JL1_MAX_PACKET_BYTES) return JL1_ERR_TOO_LARGE;
    size_t src_len = strlen(src_norm), dst_len = strlen(dst_norm);
    size_t total = 12 + src_len + dst_len + 2 + payload_len + 4;
    if (out_len) *out_len = total;
    if (out_cap < total) return JL1_ERR_NO_SPACE;
    out[0] = 0x4a; /* 'J' */
    out[1] = 0x4c; /* 'L' */
    out[2] = (uint8_t)((1 << 4) | (type & 0x0f));
    out[3] = 0; /* flags filled by caller through options below */
    out[4] = (uint8_t)(options->session_id >> 8);
    out[5] = (uint8_t)options->session_id;
    out[6] = (uint8_t)(options->msg_id >> 8);
    out[7] = (uint8_t)options->msg_id;
    out[8] = 0; /* fragment index: internal encoder sets these */
    out[9] = 1; /* fragment count */
    out[10] = (uint8_t)src_len;
    memcpy(out + 11, src_norm, src_len);
    size_t pos = 11 + src_len;
    out[pos] = (uint8_t)dst_len;
    memcpy(out + pos + 1, dst_norm, dst_len);
    pos += 1 + dst_len;
    out[pos] = (uint8_t)(payload_len >> 8);
    out[pos + 1] = (uint8_t)payload_len;
    pos += 2;
    if (payload_len) memcpy(out + pos, payload, payload_len);
    pos += payload_len;
    uint32_t crc = jl_crc32(out, pos);
    out[pos] = (uint8_t)(crc >> 24);
    out[pos + 1] = (uint8_t)(crc >> 16);
    out[pos + 2] = (uint8_t)(crc >> 8);
    out[pos + 3] = (uint8_t)crc;
    return JL1_OK;
}

int jl1_frame_decode(const uint8_t *bytes, size_t len, jl1_message *msg,
                     uint8_t *payload_out, size_t payload_cap,
                     size_t *payload_len)
{
    if (!bytes || !msg || len < 20) return JL1_ERR_INVALID;
    if (bytes[0] != 0x4a || bytes[1] != 0x4c) return JL1_ERR_INVALID;
    int version = bytes[2] >> 4;
    if (version != 1) return JL1_ERR_INVALID;
    uint32_t stored = ((uint32_t)bytes[len - 4] << 24) |
                      ((uint32_t)bytes[len - 3] << 16) |
                      ((uint32_t)bytes[len - 2] << 8) | bytes[len - 1];
    if (jl_crc32(bytes, len - 4) != stored) return JL1_ERR_INVALID;
    size_t src_len = bytes[10];
    if (src_len < 2 || src_len > JL1_MAX_IDENTITY) return JL1_ERR_INVALID;
    size_t pos = 11 + src_len;
    if (pos >= len - 4) return JL1_ERR_INVALID;
    size_t dst_len = bytes[pos];
    if (dst_len < 1 || dst_len > JL1_MAX_IDENTITY) return JL1_ERR_INVALID;
    pos += 1 + dst_len;
    if (pos + 2 > len - 4) return JL1_ERR_INVALID;
    size_t plen = ((size_t)bytes[pos] << 8) | bytes[pos + 1];
    pos += 2;
    if (pos + plen != len - 4) return JL1_ERR_INVALID;
    char src_raw[JL1_MAX_IDENTITY + 1], dst_raw[JL1_MAX_IDENTITY + 1];
    memcpy(src_raw, bytes + 11, src_len);
    src_raw[src_len] = '\0';
    memcpy(dst_raw, bytes + 12 + src_len, dst_len);
    dst_raw[dst_len] = '\0';
    memset(msg, 0, sizeof(*msg));
    if (jl1_normalize_identity(src_raw, msg->src, sizeof(msg->src)) != JL1_OK ||
        jl1_normalize_identity(dst_raw, msg->dst, sizeof(msg->dst)) != JL1_OK)
        return JL1_ERR_INVALID;
    int frag_index = bytes[8], frag_count = bytes[9];
    if (frag_count < 1 || frag_count > JL1_MAX_FRAGMENTS ||
        frag_index >= frag_count)
        return JL1_ERR_INVALID;
    msg->type = bytes[2] & 0x0f;
    msg->flags = bytes[3];
    msg->session_id = (uint16_t)((bytes[4] << 8) | bytes[5]);
    msg->msg_id = (uint16_t)((bytes[6] << 8) | bytes[7]);
    msg->frag_index = frag_index;
    msg->frag_count = frag_count;
    msg->broadcast = jl_is_broadcast_identity(msg->dst);
    msg->encrypted = (msg->flags & JL1_FLAG_ENCRYPTED) != 0;
    if (payload_len) *payload_len = plen;
    if (payload_out) {
        if (payload_cap < plen) return JL1_ERR_NO_SPACE;
        memcpy(payload_out, bytes + pos, plen);
    }
    return JL1_OK;
}

/* ------------------------------------------------------- payload formats */
size_t jl_ack_payload(uint16_t msg_id, uint32_t bitmap, int has_snr,
                      int snr_db, int suggested_speed, uint8_t *out)
{
    out[0] = (uint8_t)(msg_id >> 8);
    out[1] = (uint8_t)msg_id;
    out[2] = (uint8_t)(bitmap >> 24);
    out[3] = (uint8_t)(bitmap >> 16);
    out[4] = (uint8_t)(bitmap >> 8);
    out[5] = (uint8_t)bitmap;
    if (!has_snr) {
        out[6] = 0x80;
    } else {
        int v = snr_db < -127 ? -127 : snr_db > 127 ? 127 : snr_db;
        out[6] = (uint8_t)(v & 0xff);
    }
    out[7] = (uint8_t)suggested_speed;
    return 8;
}

size_t jl_hello_payload(const char *grid, int speeds, int max_fragment,
                        const char *info, uint8_t *out, size_t cap)
{
    char grid_text[8] = "      ";
    if (grid && grid[0]) {
        size_t n = strlen(grid);
        if (n > 6) n = 6;
        for (size_t i = 0; i < n; i++)
            grid_text[i] = (char)toupper((unsigned char)grid[i]);
    }
    size_t info_len = info ? strlen(info) : 0;
    if (info_len > 60) info_len = 60;
    size_t total = 9 + info_len;
    if (cap < total) return 0;
    memcpy(out, grid_text, 6);
    out[6] = (uint8_t)(speeds & 0x07);
    out[7] = (uint8_t)(max_fragment >> 8);
    out[8] = (uint8_t)max_fragment;
    if (info_len) memcpy(out + 9, info, info_len);
    return total;
}

int jl_parse_hello_payload(const uint8_t *payload, size_t len,
                           char *grid, size_t grid_cap,
                           char *info, size_t info_cap)
{
    if (!payload || len < 9) return 0;
    char g[7];
    memcpy(g, payload, 6);
    g[6] = '\0';
    /* trim spaces */
    int end = 6;
    while (end > 0 && g[end - 1] == ' ') g[--end] = '\0';
    int start = 0;
    while (g[start] == ' ') start++;
    if (grid && grid_cap) snprintf(grid, grid_cap, "%s", g + start);
    if (info && info_cap) {
        size_t n = len - 9;
        if (n >= info_cap) n = info_cap - 1;
        memcpy(info, payload + 9, n);
        info[n] = '\0';
    }
    return 1;
}

/* Callsign/grid text convention (PROTOCOL.md): CHAT text is
 * "IDENTITY words GRID6", CQ text is "CQ IDENTITY GRID6 [words...]"
 * in the encrypted-prefix form and "CQ IDENTITY GRID6" plain; older
 * clients send plain text, which stays valid and is returned as-is. */
static int token_is_grid6(const char *tok, size_t len)
{
    if (len != 6) return 0;
    char g[7];
    for (int i = 0; i < 6; i++) g[i] = (char)toupper((unsigned char)tok[i]);
    g[6] = '\0';
    return jl_grid_valid(g);
}

void jl_parse_text_convention(const char *src, int type, const char *raw,
                              char *grid, size_t grid_cap,
                              char *words, size_t words_cap)
{
    if (grid && grid_cap) grid[0] = '\0';
    if (words && words_cap) snprintf(words, words_cap, "%s", raw ? raw : "");
    if (!raw || !src) return;
    /* Find first token. */
    const char *p = raw;
    while (*p == ' ') p++;
    const char *tok1 = p;
    while (*p && *p != ' ') p++;
    size_t tok1_len = (size_t)(p - tok1);
    const char *rest = p;
    while (*rest == ' ') rest++;
    int is_cq_prefix = tok1_len == 2 &&
        toupper((unsigned char)tok1[0]) == 'C' &&
        toupper((unsigned char)tok1[1]) == 'Q';
    const char *id_tok = tok1;
    size_t id_len = tok1_len;
    const char *after_id = rest;
    if (is_cq_prefix && type == JL1_TYPE_CQ) {
        id_tok = rest;
        const char *q = rest;
        while (*q && *q != ' ') q++;
        id_len = (size_t)(q - rest);
        after_id = q;
        while (*after_id == ' ') after_id++;
    }
    char id_norm[JL1_MAX_IDENTITY + 1], src_norm[JL1_MAX_IDENTITY + 1];
    char id_raw[JL1_MAX_IDENTITY + 1];
    if (id_len == 0 || id_len > JL1_MAX_IDENTITY) return;
    memcpy(id_raw, id_tok, id_len);
    id_raw[id_len] = '\0';
    if (jl1_normalize_identity(id_raw, id_norm, sizeof(id_norm)) != JL1_OK ||
        jl1_normalize_identity(src, src_norm, sizeof(src_norm)) != JL1_OK)
        return;
    if (strcmp(id_norm, src_norm) != 0) return; /* plain text */
    /* Convention present. Grid: last token (CHAT) or first token after
     * identity (CQ). */
    const char *body = after_id;
    size_t body_len = strlen(body);
    while (body_len > 0 && body[body_len - 1] == ' ') body_len--;
    if (type == JL1_TYPE_CQ) {
        const char *q = body;
        while (*q && *q != ' ') q++;
        if (token_is_grid6(body, (size_t)(q - body))) {
            if (grid && grid_cap >= 7) {
                for (int i = 0; i < 6; i++)
                    grid[i] = (char)toupper((unsigned char)body[i]);
                grid[6] = '\0';
            }
            body = q;
            while (*body == ' ') body++;
            body_len = strlen(body);
        }
        if (words && words_cap) {
            size_t n = body_len < words_cap - 1 ? body_len : words_cap - 1;
            memcpy(words, body, n);
            words[n] = '\0';
        }
        return;
    }
    /* CHAT: strip trailing grid token if present. */
    if (body_len >= 6) {
        const char *last = body + body_len;
        while (last > body && last[-1] != ' ') last--;
        size_t last_len = (size_t)(body + body_len - last);
        if (token_is_grid6(last, last_len)) {
            if (grid && grid_cap >= 7) {
                for (int i = 0; i < 6; i++)
                    grid[i] = (char)toupper((unsigned char)last[i]);
                grid[6] = '\0';
            }
            body_len = (size_t)(last - body);
            while (body_len > 0 && body[body_len - 1] == ' ') body_len--;
        }
    }
    if (words && words_cap) {
        size_t n = body_len < words_cap - 1 ? body_len : words_cap - 1;
        memcpy(words, body, n);
        words[n] = '\0';
    }
}

/* -------------------------------------------------- relay ext trailer */
/* Trailer at END of payload: [core][ext_body][ext_len u8]['J']['X'],
 * ext_body = [version=1][hop_count][hop_limit][TLVs]. */
enum {
    TLV_ORIGIN = 1, TLV_LAST_RELAY = 2, TLV_PATH = 3,
    TLV_ORIGIN_MSG = 4, TLV_GATEWAY = 5, TLV_SESSION_BINDING = 6,
    TLV_RX_SNR = 7, TLV_FREQ_HZ = 8, TLV_TIMESTAMP = 9, TLV_ROLE = 10
};

void jl_relay_init(jl1_relay *relay)
{
    memset(relay, 0, sizeof(*relay));
    relay->origin_msg = -1;
    relay->freq_hz = -1;
    relay->timestamp = -1;
    relay->role = -1;
}

static int identity_value(const uint8_t *payload, size_t at, size_t len,
                          char *out, size_t out_cap)
{
    if (len == 0 || len > JL1_MAX_IDENTITY) return 0;
    char raw[JL1_MAX_IDENTITY + 1];
    memcpy(raw, payload + at, len);
    raw[len] = '\0';
    return jl1_normalize_identity(raw, out, out_cap) == JL1_OK;
}

int jl_ext_parse(const uint8_t *payload, size_t len, int flags,
                 jl1_relay *relay, size_t *core_len)
{
    if (core_len) *core_len = len;
    if (!payload || !(flags & JL1_FLAG_EXT_TRAILER)) return 0;
    if (len < 6) return 0;
    if (payload[len - 2] != 0x4a || payload[len - 1] != 0x58) return 0;
    size_t ext_len = payload[len - 3];
    if (ext_len < 6 || ext_len > len) return 0;
    size_t body_at = len - ext_len;
    size_t body_len = ext_len - 3;
    if (payload[body_at] != 1) return 0;
    jl1_relay t;
    jl_relay_init(&t);
    t.hop_count = payload[body_at + 1];
    t.hop_limit = payload[body_at + 2];
    size_t pos = body_at + 3, end = body_at + body_len;
    while (pos < end) {
        if (pos + 2 > end) return 0;
        int type = payload[pos];
        size_t vlen = payload[pos + 1];
        if (pos + 2 + vlen > end) return 0;
        size_t at = pos + 2;
        switch (type) {
        case TLV_ORIGIN:
            if (!identity_value(payload, at, vlen, t.origin,
                                sizeof(t.origin))) return 0;
            break;
        case TLV_LAST_RELAY:
            if (!identity_value(payload, at, vlen, t.last_relay,
                                sizeof(t.last_relay))) return 0;
            break;
        case TLV_GATEWAY:
            if (!identity_value(payload, at, vlen, t.gateway,
                                sizeof(t.gateway))) return 0;
            break;
        case TLV_PATH: {
            t.path_count = 0;
            size_t p = at, pend = at + vlen;
            while (p < pend) {
                size_t id_len = payload[p];
                if (id_len == 0 || p + 1 + id_len > pend) return 0;
                char id[JL1_MAX_IDENTITY + 1];
                if (!identity_value(payload, p + 1, id_len, id, sizeof(id)))
                    return 0;
                if (t.path_count < 4) {
                    snprintf(t.path[t.path_count], sizeof(t.path[0]),
                             "%s", id);
                    t.path_count++;
                }
                p += 1 + id_len;
            }
            if (p != pend) return 0;
            break;
        }
        case TLV_ORIGIN_MSG:
            if (vlen != 2) return 0;
            t.origin_msg = (payload[at] << 8) | payload[at + 1];
            break;
        case TLV_SESSION_BINDING:
            if (vlen > sizeof(t.session_binding)) return 0;
            memcpy(t.session_binding, payload + at, vlen);
            t.session_binding_len = vlen;
            break;
        case TLV_RX_SNR:
            if (vlen != 1) return 0;
            t.has_rx_snr = 1;
            t.rx_snr_db = (int8_t)payload[at];
            break;
        case TLV_FREQ_HZ:
            if (vlen != 4) return 0;
            t.freq_hz = ((int64_t)payload[at] << 24) |
                        ((int64_t)payload[at + 1] << 16) |
                        ((int64_t)payload[at + 2] << 8) | payload[at + 3];
            break;
        case TLV_TIMESTAMP:
            if (vlen != 4) return 0;
            t.timestamp = ((int64_t)payload[at] << 24) |
                          ((int64_t)payload[at + 1] << 16) |
                          ((int64_t)payload[at + 2] << 8) | payload[at + 3];
            break;
        case TLV_ROLE:
            if (vlen != 1) return 0;
            t.role = payload[at];
            break;
        default: /* unknown TLV: preserve verbatim for forwarding */
            if (t.unknown_tlvs_len + 2 + vlen > sizeof(t.unknown_tlvs))
                return 0;
            memcpy(t.unknown_tlvs + t.unknown_tlvs_len, payload + pos,
                   2 + vlen);
            t.unknown_tlvs_len += 2 + vlen;
            break;
        }
        pos += 2 + vlen;
    }
    if (pos != end) return 0;
    if (relay) *relay = t;
    if (core_len) *core_len = len - ext_len;
    return 1;
}

static size_t add_tlv(uint8_t *out, size_t pos, size_t cap, int type,
                      const uint8_t *value, size_t vlen)
{
    if (vlen > 255 || pos + 2 + vlen > cap) return 0;
    out[pos] = (uint8_t)type;
    out[pos + 1] = (uint8_t)vlen;
    memcpy(out + pos + 2, value, vlen);
    return pos + 2 + vlen;
}

static size_t add_identity_tlv(uint8_t *out, size_t pos, size_t cap,
                               int type, const char *identity)
{
    if (!identity || !identity[0]) return pos;
    char norm[JL1_MAX_IDENTITY + 1];
    if (jl1_normalize_identity(identity, norm, sizeof(norm)) != JL1_OK)
        return 0;
    return add_tlv(out, pos, cap, type, (const uint8_t *)norm, strlen(norm));
}

size_t jl_ext_encode(const jl1_relay *relay, uint8_t *out, size_t cap)
{
    if (!relay || !out || cap < 6) return 0;
    uint8_t body[255];
    size_t pos = 3;
    body[0] = 1;
    body[1] = (uint8_t)relay->hop_count;
    body[2] = (uint8_t)relay->hop_limit;
    pos = add_identity_tlv(body, pos, sizeof(body), TLV_ORIGIN,
                           relay->origin);
    if (!pos) return 0;
    pos = add_identity_tlv(body, pos, sizeof(body), TLV_LAST_RELAY,
                           relay->last_relay);
    if (!pos) return 0;
    if (relay->path_count > 0) {
        uint8_t value[4 * (JL1_MAX_IDENTITY + 1)];
        size_t vpos = 0;
        int count = relay->path_count > 4 ? 4 : relay->path_count;
        for (int i = 0; i < count; i++) {
            char norm[JL1_MAX_IDENTITY + 1];
            if (jl1_normalize_identity(relay->path[i], norm,
                                       sizeof(norm)) != JL1_OK)
                return 0;
            size_t n = strlen(norm);
            value[vpos++] = (uint8_t)n;
            memcpy(value + vpos, norm, n);
            vpos += n;
        }
        pos = add_tlv(body, pos, sizeof(body), TLV_PATH, value, vpos);
        if (!pos) return 0;
    }
    if (relay->origin_msg >= 0) {
        uint8_t v[2] = {(uint8_t)(relay->origin_msg >> 8),
                        (uint8_t)relay->origin_msg};
        pos = add_tlv(body, pos, sizeof(body), TLV_ORIGIN_MSG, v, 2);
        if (!pos) return 0;
    }
    pos = add_identity_tlv(body, pos, sizeof(body), TLV_GATEWAY,
                           relay->gateway);
    if (!pos) return 0;
    if (relay->session_binding_len > 0) {
        pos = add_tlv(body, pos, sizeof(body), TLV_SESSION_BINDING,
                      relay->session_binding, relay->session_binding_len);
        if (!pos) return 0;
    }
    if (relay->has_rx_snr) {
        uint8_t v = (uint8_t)(relay->rx_snr_db & 0xff);
        pos = add_tlv(body, pos, sizeof(body), TLV_RX_SNR, &v, 1);
        if (!pos) return 0;
    }
    if (relay->freq_hz >= 0) {
        uint32_t f = (uint32_t)relay->freq_hz;
        uint8_t v[4] = {(uint8_t)(f >> 24), (uint8_t)(f >> 16),
                        (uint8_t)(f >> 8), (uint8_t)f};
        pos = add_tlv(body, pos, sizeof(body), TLV_FREQ_HZ, v, 4);
        if (!pos) return 0;
    }
    if (relay->timestamp >= 0) {
        uint32_t f = (uint32_t)relay->timestamp;
        uint8_t v[4] = {(uint8_t)(f >> 24), (uint8_t)(f >> 16),
                        (uint8_t)(f >> 8), (uint8_t)f};
        pos = add_tlv(body, pos, sizeof(body), TLV_TIMESTAMP, v, 4);
        if (!pos) return 0;
    }
    if (relay->role >= 0) {
        uint8_t v = (uint8_t)relay->role;
        pos = add_tlv(body, pos, sizeof(body), TLV_ROLE, &v, 1);
        if (!pos) return 0;
    }
    if (relay->unknown_tlvs_len > 0) {
        if (pos + relay->unknown_tlvs_len > sizeof(body)) return 0;
        memcpy(body + pos, relay->unknown_tlvs, relay->unknown_tlvs_len);
        pos += relay->unknown_tlvs_len;
    }
    size_t ext_len = pos + 3;
    if (ext_len > 255 || ext_len > cap) return 0;
    memcpy(out, body, pos);
    out[pos] = (uint8_t)ext_len;
    out[pos + 1] = 0x4a; /* 'J' */
    out[pos + 2] = 0x58; /* 'X' */
    return ext_len;
}
