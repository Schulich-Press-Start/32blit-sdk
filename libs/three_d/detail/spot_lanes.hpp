#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#define BLIT3D_SPOT_NEON 1
#include <arm_neon.h>
#else
#define BLIT3D_SPOT_NEON 0
#endif

// The vector operations of the spot light pass, once in plain C++ and once in NEON. The pass is written one time
// over either of them, so both give the same picture as long as each pair of functions here agrees.
namespace sdk::spot_detail {

// What VRECPE returns, from its definition in the Arm architecture manual, for a normal positive number.
struct ReciprocalDigits {
  uint32_t of[256] = {};
  constexpr ReciprocalDigits() {
    for(uint32_t i = 0; i < 256; ++i) {
      const uint32_t odd = 2 * (256 + i) + 1;
      of[i] = ((524288 + odd) / (2 * odd) - 256) << 15;
    }
  }
};
inline constexpr ReciprocalDigits reciprocal_digits;

struct ScalarLanes {
  template<class T, int N> struct Array {
    T at[N];
  };
  using I16 = Array<int16_t, 8>;
  using U8 = Array<uint8_t, 8>;
  using F32 = Array<float, 4>;
  struct Bytes {
    U8 low, high;
  };

  static int16_t clip(int32_t v) noexcept { return int16_t(std::min<int32_t>(std::max<int32_t>(v, -32768), 32767)); }

  static I16 load(const int16_t *from) noexcept { I16 r; std::memcpy(r.at, from, sizeof(r.at)); return r; }
  static I16 load(const uint16_t *from) noexcept { I16 r; std::memcpy(r.at, from, sizeof(r.at)); return r; }
  static void store(int16_t *to, const I16 &v) noexcept { std::memcpy(to, v.at, sizeof(v.at)); }
  static I16 all(int16_t v) noexcept { I16 r; std::fill_n(r.at, 8, v); return r; }
  static I16 all(const int16_t *from) noexcept { return all(*from); }
  static I16 add(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = clip(a.at[i] + b.at[i]); return r; }
  static I16 subtract(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = clip(a.at[i] - b.at[i]); return r; }
  // (a + b) / 2 and (a - b) / 2.
  static I16 half_sum(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = int16_t((a.at[i] + b.at[i]) >> 1); return r; }
  static I16 half_difference(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = int16_t((a.at[i] - b.at[i]) >> 1); return r; }
  // a * b / 32768, down and to nearest.
  static I16 multiply(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = clip((int32_t(a.at[i]) * b.at[i]) >> 15); return r; }
  static I16 multiply_near(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = clip((int32_t(a.at[i]) * b.at[i] + 16384) >> 15); return r; }
  static I16 least(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = std::min(a.at[i], b.at[i]); return r; }
  static I16 most(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = std::max(a.at[i], b.at[i]); return r; }
  static I16 both(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = int16_t(a.at[i] & b.at[i]); return r; }
  template<int N> static I16 up(const I16 &a) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = clip(int32_t(a.at[i]) * (1 << N)); return r; }
  template<int N> static I16 down(const I16 &a) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = int16_t(a.at[i] >> N); return r; }
  // All ones where a > b or a == 0, as bytes.
  static U8 above(const I16 &a, const I16 &b) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = a.at[i] > b.at[i] ? 255 : 0; return r; }
  static U8 zero(const I16 &a) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = a.at[i] ? 0 : 255; return r; }
  static I16 distance(const I16 &a, const I16 &b) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = int16_t(std::abs(a.at[i] - b.at[i])); return r; }

  static Bytes load_pixels(const uint16_t *from) noexcept {
    Bytes r;
    for(int i = 0; i < 8; ++i) { r.low.at[i] = uint8_t(from[i]); r.high.at[i] = uint8_t(from[i] >> 8); }
    return r;
  }
  static void store_pixels(uint16_t *to, const U8 &low, const U8 &high) noexcept { for(int i = 0; i < 8; ++i) to[i] = uint16_t(high.at[i] << 8 | low.at[i]); }
  static U8 load(const uint8_t *from) noexcept { U8 r; std::memcpy(r.at, from, 8); return r; }
  static void store(uint8_t *to, const U8 &v) noexcept { std::memcpy(to, v.at, 8); }
  static U8 all_bytes(uint8_t v) noexcept { U8 r; std::fill_n(r.at, 8, v); return r; }
  static U8 both(const U8 &a, const U8 &b) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = a.at[i] & b.at[i]; return r; }
  static U8 either(const U8 &a, const U8 &b) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = a.at[i] | b.at[i]; return r; }
  static U8 add(const U8 &a, const U8 &b) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = uint8_t(std::min(a.at[i] + b.at[i], 255)); return r; }
  static U8 half_sum(const U8 &a, const U8 &b) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = uint8_t((a.at[i] + b.at[i]) >> 1); return r; }
  static U8 least(const U8 &a, const U8 &b) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = std::min(a.at[i], b.at[i]); return r; }
  static U8 most(const U8 &a, const U8 &b) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = std::max(a.at[i], b.at[i]); return r; }
  template<int N> static U8 up(const U8 &a) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = uint8_t(a.at[i] << N); return r; }
  // The top N bits of a, followed by the top bits of b.
  template<int N> static U8 follow(const U8 &a, const U8 &b) noexcept {
    U8 r;
    for(int i = 0; i < 8; ++i) r.at[i] = uint8_t((a.at[i] & ~(255 >> N)) | b.at[i] >> N);
    return r;
  }
  // v * 128, and v / 8 cut to a byte.
  static I16 widen(const U8 &v) noexcept { I16 r; for(int i = 0; i < 8; ++i) r.at[i] = int16_t(v.at[i] << 7); return r; }
  static U8 narrow(const I16 &v) noexcept { U8 r; for(int i = 0; i < 8; ++i) r.at[i] = uint8_t(std::min(std::max(v.at[i] >> 3, 0), 255)); return r; }

  static F32 load(const float *from) noexcept { F32 r; std::memcpy(r.at, from, sizeof(r.at)); return r; }
  static void store(float *to, const F32 &v) noexcept { std::memcpy(to, v.at, sizeof(v.at)); }
  static F32 all(float v) noexcept { F32 r; std::fill_n(r.at, 4, v); return r; }
  static F32 add(const F32 &a, const F32 &b) noexcept { F32 r; for(int i = 0; i < 4; ++i) r.at[i] = a.at[i] + b.at[i]; return r; }
  static F32 subtract(const F32 &a, const F32 &b) noexcept { F32 r; for(int i = 0; i < 4; ++i) r.at[i] = a.at[i] - b.at[i]; return r; }
  static F32 multiply(const F32 &a, const F32 &b) noexcept { F32 r; for(int i = 0; i < 4; ++i) r.at[i] = a.at[i] * b.at[i]; return r; }
  static F32 most(const F32 &a, const F32 &b) noexcept { F32 r; for(int i = 0; i < 4; ++i) r.at[i] = std::max(a.at[i], b.at[i]); return r; }
  static F32 least(const F32 &a, const F32 &b) noexcept { F32 r; for(int i = 0; i < 4; ++i) r.at[i] = std::min(a.at[i], b.at[i]); return r; }
  static F32 reciprocal_estimate(const F32 &v) noexcept {
    F32 r;
    for(int i = 0; i < 4; ++i) {
      uint32_t bits;
      std::memcpy(&bits, &v.at[i], 4);
      bits = (253 - (bits >> 23)) << 23 | reciprocal_digits.of[bits >> 15 & 255];
      std::memcpy(&r.at[i], &bits, 4);
    }
    return r;
  }
  static F32 load_depth(const uint16_t *from) noexcept { F32 r; for(int i = 0; i < 4; ++i) r.at[i] = float(from[i]); return r; }
  // Whole numbers cut to 16 bits; |v| stays below 2^31.
  static void store_cut(int16_t *to, const F32 &v) noexcept { for(int i = 0; i < 4; ++i) to[i] = clip(int32_t(v.at[i])); }
};

#if BLIT3D_SPOT_NEON
struct NeonLanes {
  using I16 = int16x8_t;
  using U8 = uint8x8_t;
  using F32 = float32x4_t;
  struct Bytes {
    U8 low, high;
  };
  static I16 load(const int16_t *from) noexcept { return vld1q_s16(from); }
  static I16 load(const uint16_t *from) noexcept { return vreinterpretq_s16_u16(vld1q_u16(from)); }
  static void store(int16_t *to, I16 v) noexcept { vst1q_s16(to, v); }
  static I16 all(int16_t v) noexcept { return vdupq_n_s16(v); }
  static I16 all(const int16_t *from) noexcept { return vld1q_dup_s16(from); }
  static I16 add(I16 a, I16 b) noexcept { return vqaddq_s16(a, b); }
  static I16 subtract(I16 a, I16 b) noexcept { return vqsubq_s16(a, b); }
  static I16 half_sum(I16 a, I16 b) noexcept { return vhaddq_s16(a, b); }
  static I16 half_difference(I16 a, I16 b) noexcept { return vhsubq_s16(a, b); }
  static I16 multiply(I16 a, I16 b) noexcept { return vqdmulhq_s16(a, b); }
  static I16 multiply_near(I16 a, I16 b) noexcept { return vqrdmulhq_s16(a, b); }
  static I16 least(I16 a, I16 b) noexcept { return vminq_s16(a, b); }
  static I16 most(I16 a, I16 b) noexcept { return vmaxq_s16(a, b); }
  static I16 both(I16 a, I16 b) noexcept { return vandq_s16(a, b); }
  template<int N> static I16 up(I16 a) noexcept { return vqshlq_n_s16(a, N); }
  template<int N> static I16 down(I16 a) noexcept { return vshrq_n_s16(a, N); }
  static U8 above(I16 a, I16 b) noexcept { return vmovn_u16(vcgtq_s16(a, b)); }
  static U8 zero(I16 a) noexcept { return vmovn_u16(vceqq_s16(a, vdupq_n_s16(0))); }
  static I16 distance(I16 a, I16 b) noexcept { return vabdq_s16(a, b); }

  static Bytes load_pixels(const uint16_t *from) noexcept {
    const uint8x8x2_t v = vld2_u8(reinterpret_cast<const uint8_t *>(from));
    return {v.val[0], v.val[1]};
  }
  static void store_pixels(uint16_t *to, U8 low, U8 high) noexcept {
    // GCC moves the pair vst2_u8 needs through memory.
    vst1q_u16(to, vaddw_u8(vshll_n_u8(high, 8), low));
  }
  static U8 load(const uint8_t *from) noexcept { return vld1_u8(from); }
  static void store(uint8_t *to, U8 v) noexcept { vst1_u8(to, v); }
  static U8 all_bytes(uint8_t v) noexcept { return vdup_n_u8(v); }
  static U8 both(U8 a, U8 b) noexcept { return vand_u8(a, b); }
  static U8 either(U8 a, U8 b) noexcept { return vorr_u8(a, b); }
  static U8 add(U8 a, U8 b) noexcept { return vqadd_u8(a, b); }
  static U8 half_sum(U8 a, U8 b) noexcept { return vhadd_u8(a, b); }
  static U8 least(U8 a, U8 b) noexcept { return vmin_u8(a, b); }
  static U8 most(U8 a, U8 b) noexcept { return vmax_u8(a, b); }
  template<int N> static U8 up(U8 a) noexcept { return vshl_n_u8(a, N); }
  template<int N> static U8 follow(U8 a, U8 b) noexcept { return vsri_n_u8(a, b, N); }
  static I16 widen(U8 v) noexcept { return vreinterpretq_s16_u16(vshll_n_u8(v, 7)); }
  static U8 narrow(I16 v) noexcept { return vqshrun_n_s16(v, 3); }

  static F32 load(const float *from) noexcept { return vld1q_f32(from); }
  static void store(float *to, F32 v) noexcept { vst1q_f32(to, v); }
  static F32 all(float v) noexcept { return vdupq_n_f32(v); }
  static F32 add(F32 a, F32 b) noexcept { return vaddq_f32(a, b); }
  static F32 subtract(F32 a, F32 b) noexcept { return vsubq_f32(a, b); }
  static F32 multiply(F32 a, F32 b) noexcept { return vmulq_f32(a, b); }
  static F32 most(F32 a, F32 b) noexcept { return vmaxq_f32(a, b); }
  static F32 least(F32 a, F32 b) noexcept { return vminq_f32(a, b); }
  static F32 reciprocal_estimate(F32 v) noexcept { return vrecpeq_f32(v); }
  static F32 load_depth(const uint16_t *from) noexcept { return vcvtq_f32_u32(vmovl_u16(vld1_u16(from))); }
  static void store_cut(int16_t *to, F32 v) noexcept { vst1_s16(to, vqmovn_s32(vcvtq_s32_f32(v))); }
};
using Lanes = NeonLanes;
#else
using Lanes = ScalarLanes;
#endif

}
