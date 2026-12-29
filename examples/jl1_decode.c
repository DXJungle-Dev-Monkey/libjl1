/* SPDX-License-Identifier: GPL-3.0-or-later */
/* jl1-decode -- decode JL1 messages from a WAV file.
 * Part of libjl1 by DX Jungle (https://dxjungle.nl).
 * Powered by JungleLink JL1 — DX Jungle (https://dxjungle.nl)
 * Attribution term: GPLv3 section 7(b), see NOTICE.
 *
 * Example: jl1-decode test.wav
 * Options: --passphrase "..."  decrypt encrypted payloads
 *          --raw               input is raw s16le PCM at 12 kHz
 */
#include "libjl1/jl1.h"
#include "wav.h"
#include "print_message.h"
#include <stdio.h>
#include <string.h>

static void on_message(void *user_data, const jl1_message *msg)
{
    (void)user_data;
    jl1_example_print(msg);
}

int main(int argc, char **argv)
{
    const char *path = NULL, *passphrase = NULL;
    int raw = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--passphrase") && i + 1 < argc)
            passphrase = argv[++i];
        else if (!strcmp(argv[i], "--raw"))
            raw = 1;
        else if (argv[i][0] != '-')
            path = argv[i];
        else {
            fprintf(stderr, "Usage: %s [--passphrase \"...\"] [--raw] file.wav\n"
                            "Powered by JungleLink JL1 \u2014 DX Jungle\n"
                            "https://dxjungle.nl\n", argv[0]);
            return 2;
        }
    }
    if (!path) {
        fprintf(stderr, "Usage: %s [--passphrase \"...\"] [--raw] file.wav\n"
                        "Powered by JungleLink JL1 \u2014 DX Jungle\n"
                        "https://dxjungle.nl\n", argv[0]);
        return 2;
    }
    size_t count = 0;
    int rate = 0;
    float *samples = wav_read(path, &count, &rate, raw);
    if (!samples) {
        fprintf(stderr, "jl1-decode: cannot read %s\n", path);
        return 1;
    }
    if (rate != JL1_SAMPLE_RATE) {
        fprintf(stderr,
                "jl1-decode: warning: sample rate %d Hz, JL1 needs %d Hz "
                "(resample first, e.g. sox %s -r %d out.wav)\n",
                rate, JL1_SAMPLE_RATE, path, JL1_SAMPLE_RATE);
    }
    jl1_ctx *ctx = jl1_create();
    jl1_config config;
    memset(&config, 0, sizeof(config));
    config.speed = JL1_SPEED_NORMAL;
    config.passphrase = passphrase;
    config.on_message = on_message;
    jl1_configure(ctx, &config);
    int decoded = jl1_decode(ctx, samples, count);
    if (decoded <= 0) {
        fprintf(stderr, "jl1-decode: no JL1 message found in %s\n", path);
        free(samples);
        jl1_destroy(ctx);
        return 1;
    }
    free(samples);
    jl1_destroy(ctx);
    return 0;
}
