/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libjl1 robustness/performance measurements (simulation, deterministic
 * seeds). Writes CSV files to the directory given as argv[1].
 * Part of libjl1 by DX Jungle (https://dxjungle.nl).
 *
 * SNR definition: 10*log10(mean square of the modulated packet,
 * silence guards included / noise variance), AWGN added to the whole
 * buffer. This is a simulation, not an on-air measurement. */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 199309L
#endif
#include "libjl1/jl1.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static uint32_t rng_state;
static double rng_uniform(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return (rng_state >> 8) / 16777216.0;
}
static double rng_gaussian(void)
{
    /* Box-Muller */
    double u1 = rng_uniform();
    if (u1 < 1e-12) u1 = 1e-12;
    double u2 = rng_uniform();
    return sqrt(-2.0 * log(u1)) * cos(2 * M_PI * u2);
}

static jl1_ctx *make_ctx(const char *call, int speed)
{
    jl1_ctx *ctx = jl1_create();
    jl1_config config;
    memset(&config, 0, sizeof(config));
    config.callsign = call;
    config.grid = "JO22NC";
    config.speed = (jl1_speed)speed;
    jl1_configure(ctx, &config);
    return ctx;
}

static float *encode_message(int speed, const char *text, size_t *count)
{
    jl1_ctx *tx = make_ctx("PD1ABC", speed);
    jl1_tx_options options;
    memset(&options, 0, sizeof(options));
    options.type = JL1_TYPE_CHAT;
    options.dst = "PD1XYZ";
    options.text = text;
    options.speed = -1;
    options.encrypt = -1;
    options.msg_id = 0x1234;
    jl1_encode(tx, &options, NULL, 0, count, NULL);
    float *pcm = malloc(sizeof(float) * *count);
    jl1_encode(tx, &options, pcm, *count, count, NULL);
    jl1_destroy(tx);
    return pcm;
}

static int try_decode(const float *pcm, size_t count, const char *expect)
{
    jl1_ctx *rx = make_ctx("PD1XYZ", JL1_SPEED_NORMAL);
    int decoded = jl1_decode(rx, pcm, count);
    int ok = 0;
    jl1_message msg;
    if (decoded == 1 && jl1_poll(rx, &msg) == 1 &&
        strcmp(msg.text, expect) == 0)
        ok = 1;
    jl1_destroy(rx);
    return ok;
}

static double signal_power(const float *pcm, size_t count)
{
    double sum = 0;
    for (size_t i = 0; i < count; i++) sum += (double)pcm[i] * pcm[i];
    return sum / (double)count;
}

/* Frequency-shift a real signal via FFT Hilbert transform. */
static void fft(double *re, double *im, size_t n, int inverse)
{
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            double t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double angle = (inverse ? 2.0 : -2.0) * M_PI / (double)len;
        double wr = cos(angle), wi = sin(angle);
        for (size_t i = 0; i < n; i += len) {
            double cwr = 1, cwi = 0;
            for (size_t j = 0; j < len / 2; j++) {
                size_t a = i + j, b = i + j + len / 2;
                double vr = re[b] * cwr - im[b] * cwi;
                double vi = re[b] * cwi + im[b] * cwr;
                re[b] = re[a] - vr; im[b] = im[a] - vi;
                re[a] += vr; im[a] += vi;
                double next = cwr * wr - cwi * wi;
                cwi = cwr * wi + cwi * wr;
                cwr = next;
            }
        }
    }
    if (inverse)
        for (size_t i = 0; i < n; i++) { re[i] /= n; im[i] /= n; }
}

static float *freq_shift(const float *pcm, size_t count, double hz)
{
    size_t size = 1;
    while (size < count) size <<= 1;
    double *re = calloc(size, sizeof(double));
    double *im = calloc(size, sizeof(double));
    for (size_t i = 0; i < count; i++) re[i] = pcm[i];
    fft(re, im, size, 0);
    for (size_t i = 1; i < size / 2; i++) { re[i] *= 2; im[i] *= 2; }
    for (size_t i = size / 2 + 1; i < size; i++) { re[i] = 0; im[i] = 0; }
    fft(re, im, size, 1);
    float *out = malloc(sizeof(float) * count);
    for (size_t i = 0; i < count; i++) {
        double phase = 2 * M_PI * hz * (double)i / JL1_SAMPLE_RATE;
        out[i] = (float)(re[i] * cos(phase) - im[i] * sin(phase));
    }
    free(re);
    free(im);
    return out;
}

static double now_seconds(void)
{
#ifdef _WIN32
    LARGE_INTEGER freq, count;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&count);
    return (double)count.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
#endif
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[512];
    const char *speed_names[3] = {"robust", "normal", "fast"};
    const char *text = "Hello Jungle, this is a libjl1 measurement frame.";

    /* ---- decode success vs SNR (AWGN) ---- */
    snprintf(path, sizeof(path), "%s/snr.csv", dir);
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); return 1; }
    fprintf(f, "speed,snr_db,trials,decoded,success_rate\n");
    for (int speed = 0; speed < 3; speed++) {
        size_t count;
        float *pcm = encode_message(speed, text, &count);
        double power = signal_power(pcm, count);
        for (int snr = -6; snr <= 24; snr += 2) {
            int trials = 20, ok = 0;
            double sigma = sqrt(power / pow(10.0, snr / 10.0));
            for (int trial = 0; trial < trials; trial++) {
                rng_state = 0x9e3779b9u ^ (uint32_t)(speed * 100000 +
                            (snr + 10) * 1000 + trial);
                float *noisy = malloc(sizeof(float) * count);
                for (size_t i = 0; i < count; i++)
                    noisy[i] = (float)(pcm[i] + sigma * rng_gaussian());
                ok += try_decode(noisy, count, text);
                free(noisy);
            }
            fprintf(f, "%s,%d,%d,%d,%.3f\n", speed_names[speed], snr,
                    trials, ok, (double)ok / trials);
            printf("snr %s %d dB: %d/%d\n", speed_names[speed], snr, ok,
                   trials);
        }
        free(pcm);
    }
    fclose(f);

    /* ---- frequency offset tolerance (clean, no noise) ---- */
    snprintf(path, sizeof(path), "%s/freq_offset.csv", dir);
    f = fopen(path, "w");
    if (!f) { perror(path); return 1; }
    fprintf(f, "speed,offset_hz,decoded\n");
    for (int speed = 0; speed < 3; speed++) {
        size_t count;
        float *pcm = encode_message(speed, text, &count);
        for (int hz = -120; hz <= 120; hz += 10) {
            float *shifted = freq_shift(pcm, count, hz);
            int ok = try_decode(shifted, count, text);
            fprintf(f, "%s,%d,%d\n", speed_names[speed], hz, ok);
            printf("freq %s %+d Hz: %s\n", speed_names[speed], hz,
                   ok ? "ok" : "fail");
            free(shifted);
        }
        free(pcm);
    }
    fclose(f);

    /* ---- damaged / truncated frames (Normal) ---- */
    snprintf(path, sizeof(path), "%s/damage.csv", dir);
    f = fopen(path, "w");
    if (!f) { perror(path); return 1; }
    fprintf(f, "case,decoded\n");
    {
        size_t count;
        float *pcm = encode_message(JL1_SPEED_NORMAL, text, &count);
        struct { const char *name; double keep; } truncations[] = {
            {"truncated_90pct", 0.9}, {"truncated_75pct", 0.75},
            {"truncated_50pct", 0.5}, {"truncated_25pct", 0.25},
        };
        for (size_t i = 0; i < sizeof(truncations) / sizeof(truncations[0]);
             i++) {
            int ok = try_decode(pcm, (size_t)(count * truncations[i].keep),
                                text);
            fprintf(f, "%s,%d\n", truncations[i].name, ok);
            printf("damage %s: %s\n", truncations[i].name,
                   ok ? "decoded" : "rejected");
        }
        /* Zeroed burst in the middle of the payload. */
        for (int burst_ms = 10; burst_ms <= 200; burst_ms *= 2) {
            float *damaged = malloc(sizeof(float) * count);
            memcpy(damaged, pcm, sizeof(float) * count);
            size_t burst = (size_t)(burst_ms * JL1_SAMPLE_RATE / 1000);
            size_t at = count / 2;
            if (at + burst > count) burst = count - at;
            memset(damaged + at, 0, sizeof(float) * burst);
            int ok = try_decode(damaged, count, text);
            fprintf(f, "zero_burst_%dms,%d\n", burst_ms, ok);
            printf("damage zero_burst_%dms: %s\n", burst_ms,
                   ok ? "decoded" : "rejected");
            free(damaged);
        }
        /* Hard clipping. */
        for (int clip_pct = 50; clip_pct >= 10; clip_pct -= 20) {
            float *damaged = malloc(sizeof(float) * count);
            double limit = 0.85 * clip_pct / 100.0;
            for (size_t i = 0; i < count; i++) {
                double v = pcm[i];
                if (v > limit) v = limit;
                if (v < -limit) v = -limit;
                damaged[i] = (float)v;
            }
            int ok = try_decode(damaged, count, text);
            fprintf(f, "clip_%dpct_peak,%d\n", clip_pct, ok);
            printf("damage clip_%dpct: %s\n", clip_pct,
                   ok ? "decoded" : "rejected");
            free(damaged);
        }
        free(pcm);
    }
    fclose(f);

    /* ---- performance ---- */
    snprintf(path, sizeof(path), "%s/performance.csv", dir);
    f = fopen(path, "w");
    if (!f) { perror(path); return 1; }
    fprintf(f, "speed,frame_samples,airtime_s,encode_ms,decode_ms,"
               "net_bit_rate_bps\n");
    for (int speed = 0; speed < 3; speed++) {
        int iterations = 50;
        double start = now_seconds();
        size_t count = 0;
        float *pcm = NULL;
        for (int i = 0; i < iterations; i++) {
            free(pcm);
            pcm = encode_message(speed, text, &count);
        }
        double encode_ms = (now_seconds() - start) * 1000 / iterations;
        start = now_seconds();
        int ok = 0;
        for (int i = 0; i < iterations; i++)
            ok += try_decode(pcm, count, text);
        double decode_ms = (now_seconds() - start) * 1000 / iterations;
        fprintf(f, "%s,%zu,%.3f,%.3f,%.3f,%.1f\n", speed_names[speed],
                count, (double)count / JL1_SAMPLE_RATE, encode_ms,
                decode_ms, jl1_net_bit_rate((jl1_speed)speed));
        printf("perf %s: %zu samples, encode %.3f ms, decode %.3f ms "
               "(%d/%d ok)\n", speed_names[speed], count, encode_ms,
               decode_ms, ok, iterations);
        free(pcm);
    }
    fclose(f);

    /* Memory: RSS delta for 200 contexts (Linux /proc). */
    {
        long rss_before = 0, rss_after = 0;
        FILE *status = fopen("/proc/self/status", "r");
        char line[256];
        if (status) {
            while (fgets(line, sizeof(line), status))
                if (sscanf(line, "VmRSS: %ld kB", &rss_before) == 1) break;
            fclose(status);
        }
        jl1_ctx *contexts[200];
        for (int i = 0; i < 200; i++)
            contexts[i] = make_ctx("PD1XYZ", JL1_SPEED_NORMAL);
        status = fopen("/proc/self/status", "r");
        if (status) {
            while (fgets(line, sizeof(line), status))
                if (sscanf(line, "VmRSS: %ld kB", &rss_after) == 1) break;
            fclose(status);
        }
        printf("memory: RSS before %ld kB, with 200 contexts %ld kB "
               "(~%ld bytes/context), sizeof(jl1_message)=%zu\n",
               rss_before, rss_after,
               rss_before ? (rss_after - rss_before) * 1024 / 200 : 0,
               sizeof(jl1_message));
        snprintf(path, sizeof(path), "%s/memory.txt", dir);
        f = fopen(path, "w");
        if (f) {
            fprintf(f, "rss_before_kb=%ld\nrss_200_contexts_kb=%ld\n"
                       "bytes_per_context_approx=%ld\n"
                       "sizeof_jl1_message=%zu\n",
                    rss_before, rss_after,
                    rss_before ? (rss_after - rss_before) * 1024 / 200 : 0,
                    sizeof(jl1_message));
            fclose(f);
        }
        for (int i = 0; i < 200; i++) jl1_destroy(contexts[i]);
    }
    return 0;
}
