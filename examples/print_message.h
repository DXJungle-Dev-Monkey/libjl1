/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Shared message printing for the libjl1 examples. */
#ifndef JL1_EXAMPLE_PRINT_H
#define JL1_EXAMPLE_PRINT_H

#include "libjl1/jl1.h"
#include <stdio.h>

static const char *jl1_example_type_name(int type)
{
    switch (type) {
    case JL1_TYPE_HELLO: return "HELLO";
    case JL1_TYPE_CONNECT: return "CONNECT";
    case JL1_TYPE_CONNECT_ACK: return "CONNECT_ACK";
    case JL1_TYPE_CHAT: return "CHAT";
    case JL1_TYPE_CQ: return "CQ";
    case JL1_TYPE_ACK: return "ACK";
    case JL1_TYPE_BYE: return "BYE";
    case JL1_TYPE_PING: return "PING";
    case JL1_TYPE_PONG: return "PONG";
    default: return "UNKNOWN";
    }
}

static const char *jl1_example_speed_name(int speed)
{
    return speed == 0 ? "robust" : speed == 1 ? "normal" : "fast";
}

static void jl1_example_print(const jl1_message *msg)
{
    printf("%s %s -> %s", jl1_example_type_name(msg->type),
           msg->src, msg->dst);
    if (msg->is_beacon) printf(" (beacon)");
    if (msg->grid[0]) printf(" grid %s", msg->grid);
    printf(" msg_id %u", msg->msg_id);
    if (msg->frag_count > 1)
        printf(" fragments %d", msg->frag_count);
    printf(" [%s, SNR %.1f dB, freq offset %+.1f Hz]\n",
           jl1_example_speed_name(msg->speed), msg->snr_db,
           msg->freq_offset_hz);
    if (msg->type == JL1_TYPE_ACK) {
        printf("  ack for msg_id %u bitmap 0x%x", msg->ack_msg_id,
               msg->ack_bitmap);
        if (msg->ack_has_snr) printf(" peer SNR %d dB", msg->ack_snr_db);
        if (msg->ack_suggested_speed <= 2)
            printf(" suggested %s",
                   jl1_example_speed_name(msg->ack_suggested_speed));
        printf("\n");
    } else if (msg->text[0]) {
        printf("  %s\n", msg->text);
    }
    if (msg->encrypted)
        printf("  encrypted: %s (prefix \"%s\")\n",
               msg->decrypted ? "decrypted" : "not decrypted", msg->enc_prefix);
    if (msg->has_relay && (msg->relay.hop_count > 0 ||
                           msg->relay.last_relay[0])) {
        printf("  relayed: hop %d", msg->relay.hop_count);
        if (msg->relay.hop_limit > 0) printf("/%d", msg->relay.hop_limit);
        if (msg->relay.last_relay[0])
            printf(" via %s", msg->relay.last_relay);
        if (msg->relay.origin[0]) printf(" origin %s", msg->relay.origin);
        printf("\n");
    }
    fflush(stdout);
}

#endif
