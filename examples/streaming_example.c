/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libjl1 continuous-streaming example: the Jungle SDR pattern.
 *
 * A host (SDR, sound card, network stream, ...) delivers 12 kHz mono
 * float PCM in whatever block sizes it happens to produce. libjl1
 * finds frames at unknown offsets in that stream and invokes the
 * callback for each decoded message. No frame-start knowledge, no
 * flush while the stream runs, bounded internal memory.
 *
 * This demo synthesizes a stream (noise + two frames at arbitrary
 * offsets) and feeds it in irregular blocks to prove the point; in a
 * real host the feed loop is your audio/SDR callback.
 *
 * Part of libjl1 by DX Jungle (https://dxjungle.nl).
 * "libjl1 -- One protocol. Any radio. Any platform."
 * Powered by JungleLink JL1 — DX Jungle (https://dxjungle.nl)
 * Attribution term: GPLv3 section 7(b), see NOTICE. Show the line
 * above visibly in your About/credits screen.
 */
#include "libjl1/jl1.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void on_message(void *user_data, const jl1_message *msg)
{
    (void)user_data;
    printf("RX [%s] %s -> %s %s SNR %.1f dB CFO %+.1f Hz: %s\n",
           msg->speed == 0 ? "robust" : msg->speed == 1 ? "normal" : "fast",
           msg->src, msg->dst, msg->grid, msg->snr_db, msg->freq_offset_hz,
           msg->text);
}

int main(void)
{
    /* Transmitter (in a real host this is the other station). */
    jl1_ctx *tx = jl1_create();
    jl1_config tx_config;
    memset(&tx_config, 0, sizeof(tx_config));
    tx_config.callsign = "PD1ABC";
    tx_config.grid = "JO22NC";
    tx_config.speed = JL1_SPEED_NORMAL;
    jl1_configure(tx, &tx_config);

    /* Receiver with callback: this is the whole integration. */
    jl1_ctx *rx = jl1_create();
    jl1_config rx_config;
    memset(&rx_config, 0, sizeof(rx_config));
    rx_config.callsign = "PD1XYZ";
    rx_config.speed = JL1_SPEED_NORMAL;
    rx_config.on_message = on_message;
    jl1_configure(rx, &rx_config);

    /* Build a synthetic continuous stream: noise, frame, noise,
     * frame, noise -- frames at offsets the receiver does not know. */
    size_t cap = 200000, len = 0;
    float *stream = calloc(cap, sizeof(float));
    unsigned rng = 12345;
    for (size_t i = 0; i < 31337; i++) { /* ~2.6 s of low noise */
        rng = rng * 1664525u + 1013904223u;
        stream[len++] = (float)(((rng >> 9) & 0xffff) / 65535.0 - 0.5) * 0.04f;
    }
    const struct { const char *dst, *text; int speed; } frames[2] = {
        {"PD1XYZ", "Hello Jungle SDR", JL1_SPEED_ROBUST},
        {"*", "Broadcast from the jungle", JL1_SPEED_FAST},
    };
    for (int f = 0; f < 2; f++) {
        jl1_tx_options opts;
        memset(&opts, 0, sizeof(opts));
        opts.type = JL1_TYPE_CHAT;
        opts.dst = frames[f].dst;
        opts.text = frames[f].text;
        opts.speed = frames[f].speed;
        opts.encrypt = -1;
        size_t frame_len = 0;
        jl1_encode(tx, &opts, NULL, 0, &frame_len, NULL);
        jl1_encode(tx, &opts, stream + len, cap - len, &frame_len, NULL);
        len += frame_len;
        for (size_t i = 0; i < 7777; i++) { /* noise gap */
            rng = rng * 1664525u + 1013904223u;
            stream[len++] =
                (float)(((rng >> 9) & 0xffff) / 65535.0 - 0.5) * 0.04f;
        }
    }

    /* Feed in irregular block sizes, as an SDR/audio callback might.
     * The callback fires from inside jl1_process_audio(). */
    size_t pos = 0;
    unsigned block_rng = 999;
    int decoded = 0;
    while (pos < len) {
        block_rng = block_rng * 1664525u + 1013904223u;
        size_t block = 1 + (block_rng >> 8) % 3000;
        if (block > len - pos) block = len - pos;
        decoded += jl1_process_audio(rx, stream + pos, block);
        pos += block;
    }
    /* Only at end-of-stream: scan any final frame still buffered. */
    decoded += jl1_flush(rx);
    printf("decoded %d message(s), RX buffer now %zu samples\n",
           decoded, jl1_rx_buffered(rx));

    free(stream);
    jl1_destroy(tx);
    jl1_destroy(rx);
    return decoded == 2 ? 0 : 1;
}
