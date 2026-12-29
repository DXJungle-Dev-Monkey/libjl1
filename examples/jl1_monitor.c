/* SPDX-License-Identifier: GPL-3.0-or-later */
/* jl1-monitor -- stream-decode JL1 from stdin or a file.
 * Part of libjl1 by DX Jungle (https://dxjungle.nl).
 * Powered by JungleLink JL1 — DX Jungle (https://dxjungle.nl)
 * Attribution term: GPLv3 section 7(b), see NOTICE.
 *
 * Input is WAV (file argument) or raw s16le PCM at 12 kHz on stdin,
 * which keeps the example portable: pipe any capture tool into it, e.g.
 *   arecord -f S16_LE -r 12000 -c 1 | jl1-monitor
 *   sox -d -t raw -r 12000 -e signed -b 16 -c 1 - | jl1-monitor
 * Live device capture itself is deliberately left to the host
 * application (libjl1 has no audio-device code).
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
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--passphrase") && i + 1 < argc)
            passphrase = argv[++i];
        else if (argv[i][0] != '-')
            path = argv[i];
        else {
            fprintf(stderr, "Usage: %s [--passphrase \"...\"] [file.wav]\n"
                            "  (no file: raw s16le 12 kHz PCM on stdin)\n"
                            "Powered by JungleLink JL1 \u2014 DX Jungle\n"
                            "https://dxjungle.nl\n", argv[0]);
            return 2;
        }
    }
    jl1_ctx *ctx = jl1_create();
    jl1_config config;
    memset(&config, 0, sizeof(config));
    config.speed = JL1_SPEED_NORMAL;
    config.passphrase = passphrase;
    config.on_message = on_message;
    jl1_configure(ctx, &config);

    if (path) {
        size_t count = 0;
        int rate = 0;
        float *samples = wav_read(path, &count, &rate, 0);
        if (!samples) {
            fprintf(stderr, "jl1-monitor: cannot read %s\n", path);
            jl1_destroy(ctx);
            return 1;
        }
        /* Feed in 100 ms chunks, as a live capture would arrive. */
        size_t chunk = JL1_SAMPLE_RATE / 10;
        for (size_t pos = 0; pos < count; pos += chunk) {
            size_t n = count - pos < chunk ? count - pos : chunk;
            jl1_process_audio(ctx, samples + pos, n);
        }
        free(samples);
    } else {
#ifdef _WIN32
        /* Binary stdin on Windows. */
        extern int _setmode(int, int);
        _setmode(0, 0x8000 /* _O_BINARY */);
#endif
        int16_t buffer[1200];
        size_t n;
        while ((n = fread(buffer, sizeof(int16_t),
                          sizeof(buffer) / sizeof(buffer[0]), stdin)) > 0) {
            float samples[1200];
            for (size_t i = 0; i < n; i++) samples[i] = buffer[i] / 32768.0f;
            jl1_process_audio(ctx, samples, n);
        }
    }
    jl1_flush(ctx);
    jl1_destroy(ctx);
    return 0;
}
