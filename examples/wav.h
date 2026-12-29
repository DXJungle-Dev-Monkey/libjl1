/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Minimal 16-bit mono WAV read/write for the libjl1 examples.
 * Not part of the library: libjl1 itself works on float PCM buffers. */
#ifndef JL1_EXAMPLE_WAV_H
#define JL1_EXAMPLE_WAV_H
#if defined(__GNUC__) || defined(__clang__)
#define JL1_MAYBE_UNUSED __attribute__((unused))
#else
#define JL1_MAYBE_UNUSED
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

JL1_MAYBE_UNUSED static int wav_write(const char *path, const float *samples, size_t count,
                     int sample_rate)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    uint32_t data_bytes = (uint32_t)(count * 2);
    uint8_t header[44];
    memcpy(header, "RIFF", 4);
    uint32_t riff_size = 36 + data_bytes;
    memcpy(header + 4, &riff_size, 4);
    memcpy(header + 8, "WAVEfmt ", 8);
    uint32_t fmt_size = 16;
    memcpy(header + 16, &fmt_size, 4);
    uint16_t audio_format = 1, channels = 1, bits = 16;
    uint32_t rate = (uint32_t)sample_rate;
    uint32_t byte_rate = rate * 2;
    uint16_t block_align = 2;
    memcpy(header + 20, &audio_format, 2);
    memcpy(header + 22, &channels, 2);
    memcpy(header + 24, &rate, 4);
    memcpy(header + 28, &byte_rate, 4);
    memcpy(header + 32, &block_align, 2);
    memcpy(header + 34, &bits, 2);
    memcpy(header + 36, "data", 4);
    memcpy(header + 40, &data_bytes, 4);
    /* WAV is little-endian; the examples target little-endian hosts
     * (x86_64, ARM64, Windows x64) -- see BUILD.md. */
    fwrite(header, 1, 44, f);
    for (size_t i = 0; i < count; i++) {
        double v = samples[i];
        if (v > 1.0) v = 1.0;
        if (v < -1.0) v = -1.0;
        int16_t s = (int16_t)(v * 32767.0);
        uint8_t bytes[2] = {(uint8_t)(s & 0xff), (uint8_t)((s >> 8) & 0xff)};
        fwrite(bytes, 1, 2, f);
    }
    fclose(f);
    return 0;
}

/* Read a WAV file (PCM16 or float32, mono or stereo->left) or raw
 * s16le PCM when raw_pcm is set. Returns malloc'd float samples. */
JL1_MAYBE_UNUSED static float *wav_read(const char *path, size_t *count_out, int *rate_out,
                       int raw_pcm)
{
    FILE *f = path ? fopen(path, "rb") : stdin;
    if (!f) return NULL;
    size_t cap = 1 << 16, len = 0;
    uint8_t *data = malloc(cap);
    if (!data) { if (path) fclose(f); return NULL; }
    size_t n;
    while ((n = fread(data + len, 1, cap - len, f)) > 0) {
        len += n;
        if (len == cap) {
            cap *= 2;
            uint8_t *grown = realloc(data, cap);
            if (!grown) { free(data); if (path) fclose(f); return NULL; }
            data = grown;
        }
    }
    if (path) fclose(f);
    const uint8_t *pcm = data;
    size_t pcm_len = len;
    int rate = 12000, channels = 1, format = 1, bits = 16;
    if (!raw_pcm && len >= 44 && memcmp(data, "RIFF", 4) == 0) {
        size_t pos = 12;
        const uint8_t *data_chunk = NULL;
        size_t data_len = 0;
        while (pos + 8 <= len) {
            uint32_t chunk_len = (uint32_t)data[pos + 4] |
                                 ((uint32_t)data[pos + 5] << 8) |
                                 ((uint32_t)data[pos + 6] << 16) |
                                 ((uint32_t)data[pos + 7] << 24);
            if (memcmp(data + pos, "fmt ", 4) == 0 && chunk_len >= 16) {
                format = data[pos + 8] | (data[pos + 9] << 8);
                channels = data[pos + 10] | (data[pos + 11] << 8);
                rate = (int)((uint32_t)data[pos + 12] |
                             ((uint32_t)data[pos + 13] << 8) |
                             ((uint32_t)data[pos + 14] << 16) |
                             ((uint32_t)data[pos + 15] << 24));
                bits = data[pos + 22] | (data[pos + 23] << 8);
            } else if (memcmp(data + pos, "data", 4) == 0) {
                data_chunk = data + pos + 8;
                data_len = chunk_len;
                if (pos + 8 + data_len > len) data_len = len - pos - 8;
                break;
            }
            pos += 8 + chunk_len + (chunk_len & 1);
        }
        if (!data_chunk) { free(data); return NULL; }
        pcm = data_chunk;
        pcm_len = data_len;
    }
    if (channels < 1) channels = 1;
    size_t bytes_per_sample = bits == 32 ? 4 : 2;
    size_t frames = pcm_len / (bytes_per_sample * (size_t)channels);
    float *samples = malloc(sizeof(float) * (frames ? frames : 1));
    if (!samples) { free(data); return NULL; }
    for (size_t i = 0; i < frames; i++) {
        const uint8_t *p = pcm + i * bytes_per_sample * (size_t)channels;
        if (format == 3 && bits == 32) {
            float v;
            memcpy(&v, p, 4);
            samples[i] = v;
        } else {
            int16_t s = (int16_t)(p[0] | (p[1] << 8));
            samples[i] = s / 32768.0f;
        }
    }
    free(data);
    *count_out = frames;
    if (rate_out) *rate_out = rate;
    return samples;
}

#endif
