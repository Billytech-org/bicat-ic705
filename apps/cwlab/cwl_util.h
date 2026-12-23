/* CW lab shared helpers: freestanding float maths (no libm) and the Morse table.
 * Accuracy: expf / logf ~2e-7 relative, sinf / cosf ~2e-7 absolute on [-pi, pi], atan2f ~1e-5 rad. Build with
 * -fno-math-errno so __builtin_sqrtf is one VFP instruction (vsqrt.f32) on the radio.
 * SPDX-License-Identifier: MIT */
#ifndef CWL_UTIL_H
#define CWL_UTIL_H
#include <stdint.h>

#define CWL_PI 3.14159265358979f

static inline float cwl_sqrtf(float x) { return x > 0 ? __builtin_sqrtf(x) : 0.0f; }
static inline float cwl_fabsf(float x) { return x < 0 ? -x : x; }
static inline float cwl_minf(float a, float b) { return a < b ? a : b; }
static inline float cwl_maxf(float a, float b) { return a > b ? a : b; }
static inline float cwl_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static inline float cwl_expf(float x)
{
    if (x > 88.0f) x = 88.0f;
    if (x < -87.0f) return 0.0f;
    float kf = x * 1.44269504f;                      /* x / ln2 */
    int k = (int)(kf < 0 ? kf - 0.5f : kf + 0.5f);
    float r = x - (float)k * 0.693145751953125f - (float)k * 1.428606765330187e-06f;
    float p = 1.0f + r * (1.0f + r * (0.5f + r * (0.16666667f + r * (0.041666668f + r * (0.0083333338f +
              r * 0.0013888889f)))));
    union { float f; uint32_t u; } v; v.u = (uint32_t)(k + 127) << 23;
    return p * v.f;
}

static inline float cwl_logf(float x)
{
    if (x <= 0) return -87.0f;
    union { float f; uint32_t u; } v; v.f = x;
    int e = (int)((v.u >> 23) & 0xff) - 127;
    v.u = (v.u & 0x007fffff) | 0x3f800000;           /* m in [1, 2) */
    float m = v.f;
    if (m > 1.41421356f) { m *= 0.5f; e++; }
    float t = (m - 1.0f) / (m + 1.0f), t2 = t * t;
    float s = t * (2.0f + t2 * (0.6666667f + t2 * (0.4f + t2 * (0.2857143f + t2 * 0.2222222f))));
    return s + (float)e * 0.69314718f;
}

static inline float cwl_sinf(float x)
{
    while (x > CWL_PI) x -= 2 * CWL_PI;
    while (x < -CWL_PI) x += 2 * CWL_PI;
    if (x > CWL_PI / 2) x = CWL_PI - x; else if (x < -CWL_PI / 2) x = -CWL_PI - x;
    float x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.0083333310f + x2 * (-0.00019840874f + x2 * 2.7525562e-06f))));
}
static inline float cwl_cosf(float x) { return cwl_sinf(x + CWL_PI / 2); }

static inline float cwl_atan2f(float y, float x)
{
    float ax = cwl_fabsf(x), ay = cwl_fabsf(y);
    if (ax == 0 && ay == 0) return 0;
    float a = ax > ay ? ay / ax : ax / ay, s = a * a;
    float r = a * (0.99997726f + s * (-0.33262347f + s * (0.19354346f + s * (-0.11643287f + s * (0.05265332f +
              s * -0.01172120f)))));
    if (ay > ax) r = CWL_PI / 2 - r;
    if (x < 0) r = CWL_PI - r;
    return y < 0 ? -r : r;
}

/* ---- Morse: a code is 1 followed by its elements, MSB first, 0 = dit, 1 = dah (E = 0b10, T = 0b11, A = 0b101) */
#define CWL_MAXEL 7
static const char CWL_CHARS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/?.,=+-";
static const char *const CWL_CODES[] = {
    ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--", "-.", "---", ".--.",
    "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..", "-----", ".----", "..---", "...--",
    "....-", ".....", "-....", "--...", "---..", "----.", "-..-.", "..--..", ".-.-.-", "--..--", "-...-", ".-.-.",
    "-....-" };
#define CWL_NCHARS ((int)sizeof CWL_CHARS - 1)

typedef struct { char ch[256]; } cwl_morse_t;       /* code (with leading 1, <= 7 elements) -> char, 0 = invalid */
static inline void cwl_morse_init(cwl_morse_t *m)
{
    for (int i = 0; i < 256; i++) m->ch[i] = 0;
    for (int i = 0; i < CWL_NCHARS; i++) {
        int c = 1;
        for (const char *p = CWL_CODES[i]; *p; p++) c = c << 1 | (*p == '-');
        m->ch[c] = CWL_CHARS[i];
    }
}
/* is code a prefix of some valid character? (code with leading 1) */
static inline int cwl_morse_prefix(const cwl_morse_t *m, int code)
{
    for (int len = 0, c = code; len < CWL_MAXEL && c < 256; len++, c <<= 1) {
        int span = 1 << len;
        for (int j = 0; j < span; j++)
            if (c + j < 256 && m->ch[c + j]) return 1;
    }
    return 0;
}

/* output helper: append to a bounded buffer, collapse double spaces, no leading space */
typedef struct { char *p; int n, max; char last; } cwl_out_t;
static inline void cwl_put(cwl_out_t *o, char c)
{
    if (c == ' ' && (o->last == ' ' || o->last == 0)) return;
    if (o->n < o->max) { o->p[o->n++] = c; o->last = c; }
}
#endif
