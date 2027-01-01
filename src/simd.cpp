#include "lower.hpp"

namespace rj {
// Operate on complete 16-byte chunks only. Scalar paths define the exact
// semantics for every target, including big-endian and short buffers.
string media_runtime(const std::set<string> &uses, bool speed) {
    if (!uses.count("invert_bytes") && !uses.count("lower_ascii") && !uses.count("mix_pcm16")) return {};
    string c;
    if (speed) c += R"C(
#if defined(__SSE2__) && !defined(RJ_SCALAR)
#include <emmintrin.h>
#include <string.h>
#define RJ_SSE2
#elif defined(__ARM_NEON) && defined(__AARCH64EL__) && !defined(RJ_SCALAR)
#include <arm_neon.h>
#define RJ_NEON
#endif
)C";
    if (uses.count("invert_bytes")) c += R"C(
static void rj_invert_bytes(uint8_t *p, uint64_t n) {
    uint64_t i = 0;
#ifdef RJ_SSE2
    for (; i + 16 <= n; i += 16) {
        __m128i x;
        memcpy(&x, p+i, 16);
        x = _mm_xor_si128(x, _mm_set1_epi8(-1));
        memcpy(p+i, &x, 16);
    }
#elif defined(RJ_NEON)
    for (; i + 16 <= n; i += 16) vst1q_u8(p+i, vmvnq_u8(vld1q_u8(p+i)));
#endif
    for (; i < n; ++i) p[i] ^= 255;
}
)C";
    if (uses.count("lower_ascii")) c += R"C(
static void rj_lower_ascii(uint8_t *p, uint64_t n) {
    uint64_t i = 0;
#ifdef RJ_SSE2
    for (; i + 16 <= n; i += 16) {
        __m128i x;
        memcpy(&x, p+i, 16);
        __m128i upper = _mm_and_si128(_mm_cmpgt_epi8(x, _mm_set1_epi8(64)),
                                      _mm_cmpgt_epi8(_mm_set1_epi8(91), x));
        x = _mm_or_si128(x, _mm_and_si128(upper, _mm_set1_epi8(32)));
        memcpy(p+i, &x, 16);
    }
#elif defined(RJ_NEON)
    for (; i + 16 <= n; i += 16) {
        uint8x16_t x = vld1q_u8(p+i);
        uint8x16_t upper = vcleq_u8(vsubq_u8(x, vdupq_n_u8(65)), vdupq_n_u8(25));
        vst1q_u8(p+i, vorrq_u8(x, vandq_u8(upper, vdupq_n_u8(32))));
    }
#endif
    for (; i < n; ++i) if (p[i] >= 65 && p[i] <= 90) p[i] += 32;
}
)C";
    if (uses.count("mix_pcm16")) c += R"C(
static int32_t rj_sample(const uint8_t *p) {
    uint32_t bits = p[0] | ((uint32_t)p[1] << 8);
    return (int32_t)(bits ^ 32768u) - 32768;
}
static void rj_mix_pcm16(uint8_t *a, const uint8_t *b, uint64_t n) {
    uint64_t i = 0;
#ifdef RJ_SSE2
    for (; i + 16 <= n; i += 16) {
        __m128i x, y;
        memcpy(&x, a+i, 16);
        memcpy(&y, b+i, 16);
        x = _mm_adds_epi16(x, y);
        memcpy(a+i, &x, 16);
    }
#elif defined(RJ_NEON)
    for (; i + 16 <= n; i += 16) {
        int16x8_t x = vreinterpretq_s16_u8(vld1q_u8(a+i));
        int16x8_t y = vreinterpretq_s16_u8(vld1q_u8(b+i));
        vst1q_u8(a+i, vreinterpretq_u8_s16(vqaddq_s16(x,y)));
    }
#endif
    for (; i < n; i += 2) {
        int32_t s = rj_sample(a+i) + rj_sample(b+i);
        uint16_t bits = (uint16_t)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
        a[i] = (uint8_t)bits;
        a[i+1] = (uint8_t)(bits >> 8);
    }
}
)C";
    return c;
}
}
