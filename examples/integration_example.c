/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Minimal libjl1 integration example: encode a message to PCM, feed
 * the PCM to a second decoder instance in small streaming chunks, and
 * print what comes out. In a real application the PCM would go to /
 * come from a sound device, SDR or radio; libjl1 only sees buffers.
 * Part of libjl1 by DX Jungle (https://dxjungle.nl).
 * Powered by JungleLink JL1 — DX Jungle (https://dxjungle.nl)
 * Attribution term: GPLv3 section 7(b), see NOTICE. Show the line
 * above visibly in your About/credits screen. */
#include "libjl1/jl1.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void on_message(void *user_data, const jl1_message *msg)
{
    (void)user_data;
    printf("RX %s -> %s grid %s SNR %.1f dB: %s\n", msg->src, msg->dst,
           msg->grid[0] ? msg->grid : "-", msg->snr_db, msg->text);
}

int main(void)
{
    printf("libjl1 %s\n", jl1_version());
    printf("Powered by JungleLink JL1 \u2014 DX Jungle\n"
           "https://dxjungle.nl\n");

    jl1_ctx *tx = jl1_create();
    jl1_config tx_config;
    memset(&tx_config, 0, sizeof(tx_config));
    tx_config.callsign = "PD1ABC";
    tx_config.grid = "JO22NC";
    tx_config.speed = JL1_SPEED_NORMAL;
    if (jl1_configure(tx, &tx_config) != JL1_OK) return 1;

    jl1_tx_options options;
    memset(&options, 0, sizeof(options));
    options.type = JL1_TYPE_CHAT;
    options.dst = "PD1XYZ";
    options.text = "Hello Jungle";
    options.speed = -1;
    options.encrypt = -1;
    options.ack_requested = 1;

    size_t count = 0;
    jl1_encode(tx, &options, NULL, 0, &count, NULL);
    float *pcm = malloc(sizeof(float) * count);
    if (!pcm) return 1;
    if (jl1_encode(tx, &options, pcm, count, &count, NULL) != JL1_OK)
        return 1;
    printf("TX %zu samples (%.2f s at %d Hz)\n", count,
           (double)count / JL1_SAMPLE_RATE, JL1_SAMPLE_RATE);

    jl1_ctx *rx = jl1_create();
    jl1_config rx_config;
    memset(&rx_config, 0, sizeof(rx_config));
    rx_config.callsign = "PD1XYZ";
    rx_config.speed = JL1_SPEED_NORMAL;
    rx_config.on_message = on_message;
    jl1_configure(rx, &rx_config);

    /* Stream in 20 ms chunks, like a sound-card callback. */
    size_t chunk = JL1_SAMPLE_RATE / 50;
    int decoded = 0;
    for (size_t pos = 0; pos < count; pos += chunk) {
        size_t n = count - pos < chunk ? count - pos : chunk;
        decoded += jl1_process_audio(rx, pcm + pos, n);
    }
    printf("decoded %d message(s), last SNR %.1f dB\n", decoded,
           jl1_get_snr(rx));

    free(pcm);
    jl1_destroy(tx);
    jl1_destroy(rx);
    return decoded == 1 ? 0 : 1;
}
