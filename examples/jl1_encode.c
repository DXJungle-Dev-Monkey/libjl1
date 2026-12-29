/* SPDX-License-Identifier: GPL-3.0-or-later */
/* jl1-encode -- encode a JL1 message to a WAV file (12 kHz mono).
 * Part of libjl1 by DX Jungle (https://dxjungle.nl).
 * Powered by JungleLink JL1 — DX Jungle (https://dxjungle.nl)
 * Attribution term: GPLv3 section 7(b), see NOTICE.
 *
 * Example:
 *   jl1-encode --from PD1ABC --to PD1XYZ --mode robust \
 *              --text "Hello Jungle" --output test.wav
 */
#include "libjl1/jl1.h"
#include "wav.h"
#include <stdio.h>
#include <string.h>

static void usage(const char *argv0)
{
    fprintf(stderr,
        "Usage: %s --from CALL [--to CALL|--broadcast] [--grid JO22NC]\n"
        "          [--mode robust|normal|fast] [--type chat|cq|hello|beacon|ping]\n"
        "          [--text \"...\"] [--msg-id N] [--passphrase \"...\"]\n"
        "          --output file.wav\n"
        "Powered by JungleLink JL1 \u2014 DX Jungle\n"
        "https://dxjungle.nl\n", argv0);
}

int main(int argc, char **argv)
{
    const char *from = NULL, *to = NULL, *grid = NULL, *text = "";
    const char *output = NULL, *passphrase = NULL;
    int speed = JL1_SPEED_NORMAL, type = JL1_TYPE_CHAT, broadcast = 0;
    long msg_id = 0;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const char *value = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(arg, "--from") && value) { from = value; i++; }
        else if (!strcmp(arg, "--to") && value) { to = value; i++; }
        else if (!strcmp(arg, "--broadcast")) broadcast = 1;
        else if (!strcmp(arg, "--grid") && value) { grid = value; i++; }
        else if (!strcmp(arg, "--text") && value) { text = value; i++; }
        else if (!strcmp(arg, "--output") && value) { output = value; i++; }
        else if (!strcmp(arg, "--passphrase") && value) {
            passphrase = value; i++;
        } else if (!strcmp(arg, "--msg-id") && value) {
            msg_id = strtol(value, NULL, 0); i++;
        } else if (!strcmp(arg, "--mode") && value) {
            if (!strcmp(value, "robust")) speed = JL1_SPEED_ROBUST;
            else if (!strcmp(value, "normal")) speed = JL1_SPEED_NORMAL;
            else if (!strcmp(value, "fast")) speed = JL1_SPEED_FAST;
            else { usage(argv[0]); return 2; }
            i++;
        } else if (!strcmp(arg, "--type") && value) {
            if (!strcmp(value, "chat")) type = JL1_TYPE_CHAT;
            else if (!strcmp(value, "cq")) type = JL1_TYPE_CQ;
            else if (!strcmp(value, "hello")) type = JL1_TYPE_HELLO;
            else if (!strcmp(value, "beacon")) type = -1; /* HELLO beacon */
            else if (!strcmp(value, "ping")) type = JL1_TYPE_PING;
            else { usage(argv[0]); return 2; }
            i++;
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (!from || !output) { usage(argv[0]); return 2; }
    if (type == -1) { /* beacon: HELLO broadcast, standard info text */
        type = JL1_TYPE_HELLO;
        broadcast = 1;
        if (!text[0]) text = "JungleLink beacon";
    }
    if (type == JL1_TYPE_CQ || type == JL1_TYPE_HELLO) broadcast = 1;

    jl1_ctx *ctx = jl1_create();
    if (!ctx) return 1;
    jl1_config config;
    memset(&config, 0, sizeof(config));
    config.callsign = from;
    config.grid = grid;
    config.speed = (jl1_speed)speed;
    config.passphrase = passphrase;
    config.encryption_enabled = passphrase != NULL;
    if (jl1_configure(ctx, &config) != JL1_OK) {
        fprintf(stderr, "jl1-encode: invalid callsign or grid\n");
        jl1_destroy(ctx);
        return 1;
    }
    jl1_tx_options options;
    memset(&options, 0, sizeof(options));
    options.type = type;
    options.dst = broadcast ? "*" : to;
    options.text = text;
    options.speed = -1;
    options.msg_id = (uint16_t)msg_id;
    options.encrypt = passphrase ? 1 : -1;
    options.ack_requested = !broadcast && type == JL1_TYPE_CHAT;

    size_t count = 0;
    int rc = jl1_encode(ctx, &options, NULL, 0, &count, NULL);
    if (rc != JL1_ERR_NO_SPACE) {
        fprintf(stderr, "jl1-encode: encode failed (%d)\n", rc);
        jl1_destroy(ctx);
        return 1;
    }
    float *samples = malloc(sizeof(float) * count);
    if (!samples) { jl1_destroy(ctx); return 1; }
    uint16_t used_msg_id = 0;
    rc = jl1_encode(ctx, &options, samples, count, &count, &used_msg_id);
    if (rc != JL1_OK) {
        fprintf(stderr, "jl1-encode: encode failed (%d)\n", rc);
        free(samples);
        jl1_destroy(ctx);
        return 1;
    }
    if (wav_write(output, samples, count, JL1_SAMPLE_RATE) != 0) {
        fprintf(stderr, "jl1-encode: cannot write %s\n", output);
        free(samples);
        jl1_destroy(ctx);
        return 1;
    }
    printf("wrote %s: %zu samples (%.2f s) at %d Hz, msg_id %u\n",
           output, count, (double)count / JL1_SAMPLE_RATE,
           JL1_SAMPLE_RATE, used_msg_id);
    free(samples);
    jl1_destroy(ctx);
    return 0;
}
