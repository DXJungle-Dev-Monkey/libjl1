/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libjl1 modem core: OFDM waveform, FEC, synchronization.
 *
 * Faithful C11 port of the JungleLink Studio modem
 * (junglelink-modem.mjs, DX Jungle) and its bit-compatible Java port
 * (Jl1Modem.java). Waveform: 12 kHz sample rate, FFT 256 (46.875 Hz
 * spacing), cyclic prefix 64, 43 carriers (bins 11..53, ~516..2484 Hz),
 * 8 pilots, 35 data carriers per 26.7 ms symbol. Speeds: Robust BPSK,
 * Normal QPSK, Fast 16-QAM; rate-1/2 K=7 convolutional code
 * (0133/0171), soft-decision Viterbi, block interleaving, scrambling.
 * Repeated-carrier preamble with Schmidl-Cox timing and frequency
 * offset estimation; per-symbol pilots for channel estimation.
 *
 * This layer transports opaque bytes (one JL1 frame). It knows nothing
 * about callsigns, chat text, audio devices, PTT or CAT.
 */
#include "jl1_internal.h"
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

int jl_bits_per_carrier(int speed)
{
    return speed == 0 ? 1 : speed == 1 ? 2 : 4;
}

int jl_bits_per_symbol(int speed)
{
    return JL_DATA_COUNT * jl_bits_per_carrier(speed);
}

int jl_is_pilot(int carrier_index)
{
    return carrier_index % 6 == 0;
}

int jl_data_carrier_index(int data_pos)
{
    int pos = 0;
    for (int i = 0; i < JL_CARRIER_COUNT; i++) {
        if (jl_is_pilot(i)) continue;
        if (pos == data_pos) return i;
        pos++;
    }
    return -1;
}

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* ------------------------------------------------------------------ FFT */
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
            double cwr = 1.0, cwi = 0.0;
            for (size_t j = 0; j < len / 2; j++) {
                size_t a = i + j, b = i + j + len / 2;
                double vr = re[b] * cwr - im[b] * cwi;
                double vi = re[b] * cwi + im[b] * cwr;
                re[b] = re[a] - vr;
                im[b] = im[a] - vi;
                re[a] += vr;
                im[a] += vi;
                double next = cwr * wr - cwi * wi;
                cwi = cwr * wi + cwi * wr;
                cwr = next;
            }
        }
    }
    if (inverse) {
        for (size_t i = 0; i < n; i++) { re[i] /= (double)n; im[i] /= (double)n; }
    }
}

/* ------------------------------------------------------- FEC (K=7, 1/2) */
static const int FEC_POLY[2] = { 0133, 0171 };

static int parity(int value)
{
    int p = 0;
    while (value) { p ^= value & 1; value >>= 1; }
    return p;
}

static void fec_encode(const uint8_t *info, size_t info_len, uint8_t *out)
{
    int state = 0;
    for (size_t i = 0; i < info_len; i++) {
        int reg = ((info[i] & 1) << 6) | state;
        out[i * 2] = (uint8_t)parity(reg & FEC_POLY[0]);
        out[i * 2 + 1] = (uint8_t)parity(reg & FEC_POLY[1]);
        state = reg >> 1;
    }
}

/* Soft-decision Viterbi. LLR convention: positive means bit 1 likely.
 * The encoder is terminated with six zero bits, final state is 0. */
static int fec_decode(const double *llrs, size_t info_len, uint8_t *out)
{
    const int states = 64;
    double *metrics = malloc(sizeof(double) * states);
    double *next = malloc(sizeof(double) * states);
    uint8_t *decisions = malloc(info_len * states);
    if (!metrics || !next || !decisions) {
        free(metrics); free(next); free(decisions);
        return JL1_ERR_NO_MEMORY;
    }
    for (int s = 0; s < states; s++) metrics[s] = -1e100;
    metrics[0] = 0.0;
    for (size_t step = 0; step < info_len; step++) {
        double l0 = clampd(llrs[step * 2], -30, 30);
        double l1 = clampd(llrs[step * 2 + 1], -30, 30);
        uint8_t *choice = decisions + step * states;
        for (int s = 0; s < states; s++) { next[s] = -1e100; choice[s] = 0; }
        for (int state = 0; state < states; state++) {
            if (metrics[state] <= -1e99) continue;
            for (int bit = 0; bit <= 1; bit++) {
                int reg = (bit << 6) | state;
                int c0 = parity(reg & FEC_POLY[0]);
                int c1 = parity(reg & FEC_POLY[1]);
                double branch = (c0 ? l0 : -l0) + (c1 ? l1 : -l1);
                int target = reg >> 1;
                double value = metrics[state] + branch;
                if (value > next[target]) {
                    next[target] = value;
                    choice[target] = (uint8_t)state;
                }
            }
        }
        double *tmp = metrics; metrics = next; next = tmp;
    }
    int state = 0;
    for (size_t step = info_len; step-- > 0;) {
        int previous = decisions[step * states + state];
        out[step] = (uint8_t)((state >> 5) & 1);
        state = previous;
    }
    free(metrics); free(next); free(decisions);
    return JL1_OK;
}

/* ------------------------------------------------- interleaver/scrambler */
static uint32_t *interleave_permutation(size_t length, size_t *perm_len)
{
    size_t cols = JL_DATA_COUNT; /* 35 */
    size_t rows = (length + cols - 1) / cols;
    uint32_t *perm = malloc(sizeof(uint32_t) * rows * cols);
    if (!perm) return NULL;
    size_t pos = 0;
    for (size_t col = 0; col < cols; col++)
        for (size_t row = 0; row < rows; row++)
            perm[pos++] = (uint32_t)(row * cols + col);
    *perm_len = rows * cols;
    return perm;
}

static int scramble_bit(size_t index)
{
    uint32_t x = (uint32_t)((index + 1) * 2654435761u);
    x ^= x >> 13;
    x = x * 0x5bd1e995u;
    x ^= x >> 15;
    return (int)(x & 1u);
}

/* ------------------------------------------------------------ bit helpers */
static void bytes_to_bits(const uint8_t *bytes, size_t len, uint8_t *bits)
{
    for (size_t i = 0; i < len; i++)
        for (int b = 0; b < 8; b++)
            bits[i * 8 + b] = (uint8_t)((bytes[i] >> (7 - b)) & 1);
}

static void bits_to_bytes(const uint8_t *bits, size_t byte_len, uint8_t *out)
{
    for (size_t i = 0; i < byte_len; i++) {
        int value = 0;
        for (int b = 0; b < 8; b++) value = (value << 1) | (bits[i * 8 + b] & 1);
        out[i] = (uint8_t)value;
    }
}

static uint16_t crc16(const uint8_t *bytes, size_t len)
{
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < len; i++) {
        crc = (uint16_t)(crc ^ ((uint16_t)bytes[i] << 8));
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021)
                                 : (uint16_t)(crc << 1);
    }
    return crc;
}

/* ------------------------------------------------------------- modulation */
static double pilot_symbol(int symbol_index, int carrier_index)
{
    return ((symbol_index * 7 + carrier_index * 3) % 2) ? -1.0 : 1.0;
}

static double preamble_bit(int carrier_index, int second)
{
    uint32_t x = (uint32_t)(carrier_index + 1) *
                 (second ? 40503u : 2654435761u);
    x ^= x >> 11;
    return (x & 1u) ? -1.0 : 1.0;
}

static void map_bits(const uint8_t *bits, int speed, double *re, double *im)
{
    if (speed == 0) {
        *re = bits[0] ? 1.0 : -1.0;
        *im = 0.0;
    } else if (speed == 1) {
        double s = sqrt(0.5);
        *re = (bits[0] ? 1.0 : -1.0) * s;
        *im = (bits[1] ? 1.0 : -1.0) * s;
    } else {
        double norm = sqrt(10.0);
        int l0 = bits[0] ? (bits[1] ? 1 : 3) : (bits[1] ? -1 : -3);
        int l1 = bits[2] ? (bits[3] ? 1 : 3) : (bits[3] ? -1 : -3);
        *re = l0 / norm;
        *im = l1 / norm;
    }
}

/* carrier_re/im indexed by carrier index; present[] marks active ones. */
static void ofdm_symbol(const double *carrier_re, const double *carrier_im,
                        const int *present, float *out)
{
    double re[JL_FFT_SIZE] = {0};
    double im[JL_FFT_SIZE] = {0};
    for (int index = 0; index < JL_CARRIER_COUNT; index++) {
        if (!present[index]) continue;
        int bin = JL_FIRST_BIN + index;
        re[bin] = carrier_re[index];
        im[bin] = carrier_im[index];
        /* Hermitian mirror keeps the time signal real. */
        re[JL_FFT_SIZE - bin] = carrier_re[index];
        im[JL_FFT_SIZE - bin] = -carrier_im[index];
    }
    fft(re, im, JL_FFT_SIZE, 1);
    double scale = JL_FFT_SIZE / sqrt((double)JL_CARRIER_COUNT) * 0.55;
    for (int i = 0; i < JL_CP; i++)
        out[i] = (float)(re[JL_FFT_SIZE - JL_CP + i] * scale);
    for (int i = 0; i < JL_FFT_SIZE; i++)
        out[JL_CP + i] = (float)(re[i] * scale);
}

static void preamble_symbols(float *p1, float *p2)
{
    double re[JL_CARRIER_COUNT], im[JL_CARRIER_COUNT];
    int present[JL_CARRIER_COUNT];
    for (int index = 0; index < JL_CARRIER_COUNT; index++) {
        int bin = JL_FIRST_BIN + index;
        present[index] = (bin % 4 == 0);
        re[index] = preamble_bit(index, 0) * 1.9;
        im[index] = 0.0;
    }
    ofdm_symbol(re, im, present, p1);
    for (int index = 0; index < JL_CARRIER_COUNT; index++) {
        present[index] = 1;
        re[index] = preamble_bit(index, 1);
        im[index] = 0.0;
    }
    ofdm_symbol(re, im, present, p2);
}

/* Encode one block (header or payload) into OFDM symbols appended at
 * out + *pos. Returns symbol count or negative error. */
static int encode_block_symbols(const uint8_t *info_bits, size_t info_len,
                                int speed, int first_symbol_index,
                                float *out, size_t *pos)
{
    size_t with_tail_len = info_len + 6;
    uint8_t *with_tail = calloc(with_tail_len, 1);
    uint8_t *coded = malloc(with_tail_len * 2);
    if (!with_tail || !coded) { free(with_tail); free(coded); return JL1_ERR_NO_MEMORY; }
    memcpy(with_tail, info_bits, info_len);
    fec_encode(with_tail, with_tail_len, coded);
    free(with_tail);

    int bits_per_symbol = jl_bits_per_symbol(speed);
    size_t coded_len = with_tail_len * 2;
    size_t symbol_count = (coded_len + bits_per_symbol - 1) / bits_per_symbol;
    size_t padded_len = symbol_count * bits_per_symbol;
    uint8_t *padded = calloc(padded_len, 1);
    size_t perm_len = 0;
    uint32_t *perm = interleave_permutation(padded_len, &perm_len);
    uint8_t *interleaved = malloc(perm_len ? perm_len : 1);
    if (!padded || !perm || !interleaved) {
        free(coded); free(padded); free(perm); free(interleaved);
        return JL1_ERR_NO_MEMORY;
    }
    memcpy(padded, coded, coded_len);
    free(coded);
    for (size_t i = 0; i < perm_len; i++) {
        int source = perm[i] < padded_len ? padded[perm[i]] : 0;
        interleaved[i] = (uint8_t)(source ^ scramble_bit(i));
    }
    free(padded); free(perm);

    int bits_per_carrier = jl_bits_per_carrier(speed);
    for (size_t s = 0; s < symbol_count; s++) {
        double re[JL_CARRIER_COUNT], im[JL_CARRIER_COUNT];
        int present[JL_CARRIER_COUNT];
        for (int index = 0; index < JL_CARRIER_COUNT; index++) {
            present[index] = 1;
            re[index] = im[index] = 0.0;
            if (jl_is_pilot(index))
                re[index] = pilot_symbol(first_symbol_index + (int)s, index);
        }
        for (int data_pos = 0; data_pos < JL_DATA_COUNT; data_pos++) {
            int carrier_index = jl_data_carrier_index(data_pos);
            size_t offset = s * bits_per_symbol + data_pos * bits_per_carrier;
            uint8_t chunk[4] = {0, 0, 0, 0};
            for (int b = 0; b < bits_per_carrier; b++)
                chunk[b] = offset + b < perm_len ? interleaved[offset + b] : 0;
            map_bits(chunk, speed, &re[carrier_index], &im[carrier_index]);
        }
        ofdm_symbol(re, im, present, out + *pos);
        *pos += JL_SYMBOL_SAMPLES;
    }
    free(interleaved);
    return (int)symbol_count;
}

static void header_info_bits(int speed, size_t payload_len, uint8_t *bits)
{
    uint8_t head[3];
    head[0] = 0x4a;
    head[1] = (uint8_t)(((speed & 3) << 6) | ((payload_len >> 6) & 0x3f));
    head[2] = (uint8_t)((payload_len & 0x3f) << 2);
    uint16_t crc = crc16(head, 3);
    uint8_t bytes[5];
    memcpy(bytes, head, 3);
    bytes[3] = (uint8_t)(crc >> 8);
    bytes[4] = (uint8_t)(crc & 0xff);
    bytes_to_bits(bytes, 5, bits); /* 40 bits */
}

int jl_modem_modulate(const uint8_t *bytes, size_t len, int speed,
                      float *out, size_t out_cap, size_t *out_len)
{
    if (!bytes || len < 1 || len > JL1_MAX_PACKET_BYTES ||
        speed < 0 || speed > 2)
        return JL1_ERR_INVALID;
    int header_symbols = 3;
    size_t payload_symbols =
        ((len * 8 + 6) * 2 + jl_bits_per_symbol(speed) - 1) /
        jl_bits_per_symbol(speed);
    size_t guard = (size_t)(JL1_SAMPLE_RATE * 0.03); /* 360 */
    size_t total = guard * 2 +
        (2 + header_symbols + payload_symbols) * JL_SYMBOL_SAMPLES;
    if (out_len) *out_len = total;
    if (!out || out_cap < total) return JL1_ERR_NO_SPACE;
    memset(out, 0, total * sizeof(float));

    size_t pos = guard;
    preamble_symbols(out + pos, out + pos + JL_SYMBOL_SAMPLES);
    pos += 2 * JL_SYMBOL_SAMPLES;

    uint8_t header_bits[40];
    header_info_bits(speed, len, header_bits);
    int rc = encode_block_symbols(header_bits, 40, 0, 0, out, &pos);
    if (rc < 0) return rc;

    uint8_t *payload_bits = malloc(len * 8);
    if (!payload_bits) return JL1_ERR_NO_MEMORY;
    bytes_to_bits(bytes, len, payload_bits);
    rc = encode_block_symbols(payload_bits, len * 8, speed,
                              header_symbols, out, &pos);
    free(payload_bits);
    if (rc < 0) return rc;

    /* Short raised-cosine edges avoid keying clicks. */
    const int taper = 36;
    for (int i = 0; i < taper; i++) {
        double gain = 0.5 - 0.5 * cos(M_PI * i / taper);
        out[guard + i] = (float)(out[guard + i] * gain);
        out[total - guard - 1 - i] =
            (float)(out[total - guard - 1 - i] * gain);
    }
    /* Normalize peak to 0.85 for predictable audio levels. */
    double peak = 0.0;
    for (size_t i = 0; i < total; i++)
        if (fabs(out[i]) > peak) peak = fabs(out[i]);
    if (peak > 0) {
        double gain = 0.85 / peak;
        for (size_t i = 0; i < total; i++) out[i] = (float)(out[i] * gain);
    }
    return JL1_OK;
}

/* ----------------------------------------------------------- demodulation */
static int schmidl_cox(const float *samples, size_t count,
                       size_t *start_out, double *metric_out)
{
    const int lag = 64, window = 192;
    if (count < (size_t)(window + lag + 2)) return 0;
    size_t max_start = count - window - lag - 2;
    double *metrics = malloc(sizeof(double) * (max_start + 1));
    double *energies = malloc(sizeof(double) * (max_start + 1));
    if (!metrics || !energies) { free(metrics); free(energies); return 0; }
    /* Complex correlation approximated with a 2-sample quadrature shift
     * (quarter period at the 1500 Hz band centre), so the metric
     * survives frequency offset. Running sums keep the scan O(n). */
    double p_re = 0, p_im = 0, r = 0;
    for (int m = 0; m < window; m++) {
        p_re += (double)samples[m] * samples[m + lag];
        p_im += (double)samples[m] * samples[m + lag + 2];
        r += (double)samples[m + lag] * samples[m + lag];
    }
    double max_energy = 0;
    for (size_t d = 0; d <= max_start; d++) {
        if (d > 0) {
            p_re -= (double)samples[d - 1] * samples[d - 1 + lag];
            p_re += (double)samples[d + window - 1] *
                    samples[d + window - 1 + lag];
            p_im -= (double)samples[d - 1] * samples[d - 1 + lag + 2];
            p_im += (double)samples[d + window - 1] *
                    samples[d + window - 1 + lag + 2];
            r -= (double)samples[d - 1 + lag] * samples[d - 1 + lag];
            r += (double)samples[d + window - 1 + lag] *
                 samples[d + window - 1 + lag];
        }
        energies[d] = r;
        if (r > max_energy) max_energy = r;
        metrics[d] = r > 1e-12
            ? fmin(1.2, (p_re * p_re + p_im * p_im) / (r * r)) : 0;
    }
    int found = 0;
    if (max_energy > 0) {
        /* First strong, energetic plateau; refine to its local peak. */
        for (size_t d = 0; d <= max_start && !found; d++) {
            if (metrics[d] > 0.3 && energies[d] > 0.08 * max_energy) {
                size_t peak = d;
                size_t hi = d + 160 <= max_start ? d + 160 : max_start;
                for (size_t i = d; i <= hi; i++)
                    if (metrics[i] > metrics[peak]) peak = i;
                *start_out = peak;
                *metric_out = metrics[peak];
                found = 1;
            }
        }
    }
    free(metrics); free(energies);
    return found;
}

static double estimate_cfo(const float *samples, size_t count, size_t start)
{
    /* The first preamble symbol repeats every 64 samples. Comparing the
     * 64-point spectra of two consecutive blocks gives the phase advance
     * over 64 samples at the active carriers, hence the frequency
     * offset (unambiguous within +/-93.75 Hz). */
    size_t base = start;
    if (count >= 192 && base > count - 192) base = count - 192;
    double are[64] = {0}, aim[64] = {0}, bre[64] = {0}, bim[64] = {0};
    for (int i = 0; i < 64; i++) {
        are[i] = base + i < count ? samples[base + i] : 0;
        bre[i] = base + 64 + i < count ? samples[base + 64 + i] : 0;
    }
    fft(are, aim, 64, 0);
    fft(bre, bim, 64, 0);
    double sum_re = 0, sum_im = 0;
    for (int bin = 3; bin <= 13; bin++) { /* carriers 12..52 (256-bins) */
        sum_re += are[bin] * bre[bin] + aim[bin] * bim[bin];
        sum_im += are[bin] * bim[bin] - aim[bin] * bre[bin];
    }
    if (sum_re == 0 && sum_im == 0) return 0;
    double phase = atan2(sum_im, sum_re);
    return phase * JL1_SAMPLE_RATE / (2 * M_PI * 64);
}

/* Frequency-shift by -freq_hz via FFT Hilbert transform. Returns a
 * malloc'd copy (or a plain copy when freq_hz == 0). */
static float *derotate(const float *samples, size_t count,
                       double freq_hz, size_t origin)
{
    float *out = malloc(sizeof(float) * (count ? count : 1));
    if (!out) return NULL;
    if (freq_hz == 0) {
        memcpy(out, samples, count * sizeof(float));
        return out;
    }
    size_t size = 1;
    while (size < count) size <<= 1;
    double *re = calloc(size, sizeof(double));
    double *im = calloc(size, sizeof(double));
    if (!re || !im) { free(re); free(im); free(out); return NULL; }
    for (size_t i = 0; i < count; i++) re[i] = samples[i];
    fft(re, im, size, 0);
    for (size_t i = 1; i < size / 2; i++) { re[i] *= 2; im[i] *= 2; }
    for (size_t i = size / 2 + 1; i < size; i++) { re[i] = 0; im[i] = 0; }
    fft(re, im, size, 1);
    double step = 2 * M_PI * freq_hz / JL1_SAMPLE_RATE;
    for (size_t i = 0; i < count; i++) {
        double phase = step * ((double)i - (double)origin);
        out[i] = (float)(re[i] * cos(phase) + im[i] * sin(phase));
    }
    free(re); free(im);
    return out;
}

static void correlate_template(const float *samples, size_t count,
                               const float *tmpl, size_t tmpl_len,
                               long from, long to,
                               long *best_pos, double *best_value)
{
    double template_energy = 0;
    for (size_t i = 0; i < tmpl_len; i++)
        template_energy += (double)tmpl[i] * tmpl[i];
    *best_pos = -1;
    *best_value = -1e100;
    long lo = from < 0 ? 0 : from;
    long hi = to;
    if (hi > (long)count - (long)tmpl_len) hi = (long)count - (long)tmpl_len;
    for (long pos = lo; pos <= hi; pos++) {
        double dot = 0, energy = 0;
        for (size_t i = 0; i < tmpl_len; i++) {
            dot += (double)samples[pos + i] * tmpl[i];
            energy += (double)samples[pos + i] * samples[pos + i];
        }
        double value = energy > 0
            ? dot / sqrt(energy * template_energy) : -1e100;
        if (value > *best_value) {
            *best_value = value;
            *best_pos = pos;
        }
    }
}

static void symbol_spectrum(const float *samples, size_t count, size_t start,
                            double *re, double *im)
{
    size_t offset = start + JL_CP;
    for (int i = 0; i < JL_FFT_SIZE; i++) {
        re[i] = offset + i < count ? samples[offset + i] : 0;
        im[i] = 0;
    }
    fft(re, im, JL_FFT_SIZE, 0);
}

static void channel_from_pilots(const double *spec_re, const double *spec_im,
                                int symbol_index,
                                double *chan_re, double *chan_im)
{
    /* Pilot channel samples, linearly interpolated over carrier index. */
    double pilot_re[JL_CARRIER_COUNT], pilot_im[JL_CARRIER_COUNT];
    int pilots[JL_PILOT_COUNT], np = 0;
    for (int index = 0; index < JL_CARRIER_COUNT; index++) {
        if (!jl_is_pilot(index)) continue;
        int bin = JL_FIRST_BIN + index;
        double pilot = pilot_symbol(symbol_index, index);
        pilot_re[index] = spec_re[bin] * pilot;
        pilot_im[index] = spec_im[bin] * pilot;
        pilots[np++] = index;
    }
    for (int index = 0; index < JL_CARRIER_COUNT; index++) {
        int lo = pilots[0], hi = pilots[np - 1];
        for (int p = 0; p < np; p++) {
            if (pilots[p] <= index) lo = pilots[p];
            if (pilots[p] >= index) { hi = pilots[p]; break; }
        }
        double t = hi == lo ? 0 : (double)(index - lo) / (hi - lo);
        chan_re[index] = pilot_re[lo] + (pilot_re[hi] - pilot_re[lo]) * t;
        chan_im[index] = pilot_im[lo] + (pilot_im[hi] - pilot_im[lo]) * t;
    }
}

static int demap_llrs(double re, double im, int speed, double noise_var,
                      double *llrs)
{
    double scale = 2.0 / fmax(noise_var, 1e-6);
    if (speed == 0) {
        llrs[0] = clampd(2 * re * scale, -30, 30);
        return 1;
    }
    if (speed == 1) {
        double s = sqrt(0.5);
        llrs[0] = clampd(2 * re * s * scale, -30, 30);
        llrs[1] = clampd(2 * im * s * scale, -30, 30);
        return 2;
    }
    double levels[4], norm = sqrt(10.0);
    levels[0] = -3 / norm; levels[1] = -1 / norm;
    levels[2] = 1 / norm;  levels[3] = 3 / norm;
    static const int bits_for_level[4][2] =
        {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    double values[2] = {re, im};
    for (int dim = 0; dim < 2; dim++) {
        double distances[4];
        for (int i = 0; i < 4; i++) {
            double d = values[dim] - levels[i];
            distances[i] = d * d;
        }
        for (int bit_pos = 0; bit_pos < 2; bit_pos++) {
            double min_one = 1e100, min_zero = 1e100;
            for (int i = 0; i < 4; i++) {
                if (bits_for_level[i][bit_pos]) {
                    if (distances[i] < min_one) min_one = distances[i];
                } else {
                    if (distances[i] < min_zero) min_zero = distances[i];
                }
            }
            llrs[dim * 2 + bit_pos] =
                clampd((min_zero - min_one) * scale / 2, -30, 30);
        }
    }
    return 4;
}

static void nearest_symbol(double re, double im, int speed,
                           double *near_re, double *near_im)
{
    if (speed == 0) {
        *near_re = re >= 0 ? 1 : -1;
        *near_im = 0;
    } else if (speed == 1) {
        double s = sqrt(0.5);
        *near_re = (re >= 0 ? 1 : -1) * s;
        *near_im = (im >= 0 ? 1 : -1) * s;
    } else {
        double norm = sqrt(10.0);
        double levels[4] = {-3 / norm, -1 / norm, 1 / norm, 3 / norm};
        double best_re = levels[0], best_im = levels[0];
        for (int i = 1; i < 4; i++) {
            if (fabs(levels[i] - re) < fabs(best_re - re)) best_re = levels[i];
            if (fabs(levels[i] - im) < fabs(best_im - im)) best_im = levels[i];
        }
        *near_re = best_re;
        *near_im = best_im;
    }
}

static int decode_block(const float *samples, size_t count,
                        size_t start_symbol_pos, size_t symbol_count,
                        int speed, size_t info_bit_length,
                        int first_symbol_index, double noise_var_hint,
                        uint8_t *info_bits_out, double *snr_db_out)
{
    int bits_per_symbol = jl_bits_per_symbol(speed);
    size_t padded_len = symbol_count * bits_per_symbol;
    size_t perm_len = 0;
    uint32_t *perm = interleave_permutation(padded_len, &perm_len);
    double *interleaved_llrs = calloc(perm_len ? perm_len : 1, sizeof(double));
    double *coded_llrs = calloc(padded_len ? padded_len : 1, sizeof(double));
    uint8_t *decoded = malloc(info_bit_length + 6);
    if (!perm || !interleaved_llrs || !coded_llrs || !decoded) {
        free(perm); free(interleaved_llrs); free(coded_llrs); free(decoded);
        return JL1_ERR_NO_MEMORY;
    }
    double noise_accum = 0, signal_accum = 0;
    size_t noise_count = 0;
    for (size_t s = 0; s < symbol_count; s++) {
        size_t pos = start_symbol_pos + s * JL_SYMBOL_SAMPLES;
        double spec_re[JL_FFT_SIZE], spec_im[JL_FFT_SIZE];
        symbol_spectrum(samples, count, pos, spec_re, spec_im);
        double chan_re[JL_CARRIER_COUNT], chan_im[JL_CARRIER_COUNT];
        channel_from_pilots(spec_re, spec_im,
                            first_symbol_index + (int)s, chan_re, chan_im);
        /* LLR scaling only needs to be approximately right. */
        double noise_var = noise_var_hint ? noise_var_hint : 0.1;
        for (int data_pos = 0; data_pos < JL_DATA_COUNT; data_pos++) {
            int carrier_index = jl_data_carrier_index(data_pos);
            int bin = JL_FIRST_BIN + carrier_index;
            double hr = chan_re[carrier_index], hi = chan_im[carrier_index];
            double denom = hr * hr + hi * hi;
            if (denom == 0) denom = 1e-12;
            double eq_re = (spec_re[bin] * hr + spec_im[bin] * hi) / denom;
            double eq_im = (spec_im[bin] * hr - spec_re[bin] * hi) / denom;
            double near_re, near_im;
            nearest_symbol(eq_re, eq_im, speed, &near_re, &near_im);
            noise_accum += (eq_re - near_re) * (eq_re - near_re) +
                           (eq_im - near_im) * (eq_im - near_im);
            signal_accum += 1;
            noise_count++;
            double llrs[4];
            int n = demap_llrs(eq_re, eq_im, speed, noise_var, llrs);
            size_t offset = s * bits_per_symbol + data_pos * n;
            for (int b = 0; b < n; b++) interleaved_llrs[offset + b] = llrs[b];
        }
    }
    /* Descramble (sign flip) and deinterleave. */
    for (size_t i = 0; i < perm_len; i++) {
        if (perm[i] < padded_len)
            coded_llrs[perm[i]] =
                interleaved_llrs[i] * (scramble_bit(i) ? -1 : 1);
    }
    int rc = fec_decode(coded_llrs, info_bit_length + 6, decoded);
    if (rc == JL1_OK) memcpy(info_bits_out, decoded, info_bit_length);
    if (snr_db_out) {
        *snr_db_out = noise_count
            ? fmin(40.0, 10 * log10((signal_accum / noise_count) /
                    fmax(noise_accum / noise_count, 1e-12)))
            : 0.0;
    }
    free(perm); free(interleaved_llrs); free(coded_llrs); free(decoded);
    return rc;
}

int jl_modem_demodulate(const float *samples, size_t count,
                        uint8_t *bytes, size_t *len, int *speed_out,
                        double *snr_db_out, double *freq_offset_out,
                        size_t *start_sample_out, size_t *end_sample_out,
                        double *sync_quality_out, size_t *needed_out)
{
    if (!samples || count < JL_SYMBOL_SAMPLES * 6) return 0;
    size_t coarse_start = 0;
    double coarse_metric = 0;
    if (!schmidl_cox(samples, count, &coarse_start, &coarse_metric))
        return 0;
    float p1[JL_SYMBOL_SAMPLES], p2_template[JL_SYMBOL_SAMPLES];
    preamble_symbols(p1, p2_template);
    double estimated = estimate_cfo(samples, count, coarse_start);
    double candidates[2];
    if (fabs(estimated) > 3) { candidates[0] = estimated; candidates[1] = 0; }
    else { candidates[0] = 0; candidates[1] = estimated; }

    for (int c = 0; c < 2; c++) {
        double cfo = candidates[c];
        float *corrected = derotate(samples, count, cfo, coarse_start);
        if (!corrected) return 0;
        long search_from = (long)coarse_start + JL_SYMBOL_SAMPLES - 192;
        long search_to = (long)coarse_start + JL_SYMBOL_SAMPLES + 192;
        long match_pos = -1;
        double match_value = 0;
        correlate_template(corrected, count, p2_template, JL_SYMBOL_SAMPLES,
                           search_from, search_to, &match_pos, &match_value);
        if (match_pos < JL_SYMBOL_SAMPLES) { free(corrected); continue; }
        size_t packet_start = (size_t)match_pos - JL_SYMBOL_SAMPLES;
        size_t header_start = (size_t)match_pos + JL_SYMBOL_SAMPLES;
        if (header_start + 3 * JL_SYMBOL_SAMPLES > count) {
            free(corrected);
            continue;
        }
        uint8_t header_bits[40];
        double header_snr = 0;
        if (decode_block(corrected, count, header_start, 3, 0, 40, 0, 0,
                         header_bits, &header_snr) != JL1_OK) {
            free(corrected);
            continue;
        }
        uint8_t header_bytes[5];
        bits_to_bytes(header_bits, 5, header_bytes);
        if (header_bytes[0] != 0x4a) { free(corrected); continue; }
        int speed = header_bytes[1] >> 6;
        size_t length = ((header_bytes[1] & 0x3f) << 6) |
                        (header_bytes[2] >> 2);
        uint16_t crc = (uint16_t)((header_bytes[3] << 8) | header_bytes[4]);
        if (speed > 2 || length < 1 || length > JL1_MAX_PACKET_BYTES) {
            free(corrected);
            continue;
        }
        if (crc16(header_bytes, 3) != crc) { free(corrected); continue; }
        size_t payload_symbols =
            ((length * 8 + 6) * 2 + jl_bits_per_symbol(speed) - 1) /
            jl_bits_per_symbol(speed);
        size_t payload_start = header_start + 3 * JL_SYMBOL_SAMPLES;
        size_t end_sample = payload_start +
                            payload_symbols * JL_SYMBOL_SAMPLES;
        if (end_sample > count) {
            if (needed_out) *needed_out = end_sample;
            if (start_sample_out) *start_sample_out = packet_start;
            free(corrected);
            return -1; /* incomplete */
        }
        uint8_t *payload_bits = malloc(length * 8);
        if (!payload_bits) { free(corrected); return 0; }
        double snr_db = 0;
        int rc = decode_block(corrected, count, payload_start,
                              payload_symbols, speed, length * 8, 3, 0,
                              payload_bits, &snr_db);
        free(corrected);
        if (rc != JL1_OK) { free(payload_bits); continue; }
        bits_to_bytes(payload_bits, length, bytes);
        free(payload_bits);
        if (len) *len = length;
        if (speed_out) *speed_out = speed;
        if (snr_db_out) *snr_db_out = snr_db;
        if (freq_offset_out) *freq_offset_out = cfo;
        if (start_sample_out) *start_sample_out = packet_start;
        if (end_sample_out) *end_sample_out = end_sample;
        if (sync_quality_out) *sync_quality_out = match_value;
        return 1;
    }
    return 0;
}
