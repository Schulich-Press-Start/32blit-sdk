#include "detail/textured_span.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
namespace span = sdk::textured_span_detail;
[[noreturn]] void fail(const char* expression, int line) {
    std::fprintf(stderr, "textured_span_test.cpp:%d: %s\n", line, expression);
    std::exit(1);
}
#define CHECK(x) do { if (!(x)) fail(#x, __LINE__); } while (false)

// Independent oracle: mathematical floor/modulo and channel division, rather
// than the helper's shifts/masks/vector operations. Values stay within the
// original renderer's defined signed-addition range.
int32_t floor_fixed(int32_t value, int32_t scale) {
    const int32_t quotient = value / scale;
    return quotient - (value % scale < 0 ? 1 : 0);
}
// Depth has 15 bits; rounding past either end stays at that end.
uint16_t expected_depth_value(int32_t z) {
    return static_cast<uint16_t>(std::clamp(floor_fixed(z, 16384), 0, 32767));
}
uint32_t wrap(int32_t value, uint32_t size) {
    const int64_t remainder = static_cast<int64_t>(value) % size;
    return static_cast<uint32_t>(remainder < 0 ? remainder + size : remainder);
}
uint16_t expected_light(uint16_t color, uint32_t r, uint32_t g, uint32_t b) {
    const uint32_t red = color / 2048;
    const uint32_t green = (color / 32) % 64;
    const uint32_t blue = color % 32;
    return static_cast<uint16_t>(((red * r + 16) / 32) * 2048 +
        ((green * g + 32) / 64) * 32 + (blue * b + 16) / 32);
}
uint32_t expected_weight(int32_t value, int maximum) {
    const uint32_t channel = static_cast<uint32_t>(std::clamp(floor_fixed(value, 65536), 0, maximum));
    return channel + channel / (maximum == 31 ? 16 : 32);
}
bool same_state(const span::State& a, const span::State& b) {
    return a.z == b.z && a.u == b.u && a.v == b.v &&
        a.r == b.r && a.g == b.g && a.b == b.b;
}
template<bool Flat>
void oracle(uint16_t* depth, uint16_t* frame, int count, span::State& s,
            const span::Steps& step, const span::Texture& tex, const span::Weights& flat) {
    for (int i = 0; i < count; ++i) {
        const uint16_t d = expected_depth_value(s.z);
        if (d > depth[i] % 32768) {
            depth[i] = d;
            const uint32_t u = wrap(floor_fixed(s.u, 65536), tex.mask_u + 1);
            const uint32_t v = wrap(floor_fixed(s.v, 65536), tex.mask_v + 1);
            const uint16_t color = tex.data[v * (tex.mask_u + 1) + u];
            frame[i] = Flat ? expected_light(color, flat.r, flat.g, flat.b) :
                expected_light(color, expected_weight(s.r, 31), expected_weight(s.g, 63), expected_weight(s.b, 31));
        }
        s.z += step.z;
        s.u += step.u;
        s.v += step.v;
        if (!Flat) {
            s.r += step.r;
            s.g += step.g;
            s.b += step.b;
        }
    }
}

void independent_rgb565_results() {
    const span::Weights half{16, 32, 8};
    CHECK(span::light_flat(0xffff, half) == 0x8408);
    CHECK(span::light_flat(0xf800, half) == 0x8000);
    CHECK(span::light_flat(0x07e0, half) == 0x0400);
    CHECK(span::light_flat(0x001f, half) == 0x0008);
    const span::Weights weights[]{{0, 0, 0}, {15, 31, 17}, {17, 33, 15}, {32, 64, 32}};
    for (uint32_t color = 0; color <= 65535; ++color)
        for (const auto& w : weights)
            CHECK(span::light_flat(static_cast<uint16_t>(color), w) == expected_light(static_cast<uint16_t>(color), w.r, w.g, w.b));
    const span::State saturated{0, 0, 0, -1, 64 * 65536, 32 * 65536};
    CHECK(span::light_gradient(0xffff, saturated) == 0x07ff);
    const span::State fractional{0, 0, 0, 16 * 65536 - 1, 32 * 65536 - 1, -65536};
    CHECK(span::light_gradient(0xffff, fractional) == 0x7be0);
}

void independent_uv_and_depth_results() {
    const span::Texture tex{nullptr, 6, 63, 63};
    CHECK(span::texture_address(-1, -1, tex) == 4095);
    CHECK(span::texture_address(64 * 65536, 64 * 65536, tex) == 0);
    CHECK(span::texture_address(-64 * 65536, -65 * 65536, tex) == 4032);
    CHECK(span::texture_address(63 * 65536 + 65535, 65536 - 1, tex) == 63);
    // Rounding past the far plane must not wrap round to the nearest depth.
    CHECK(span::depth_value(-1) == 0);
    CHECK(span::depth_value(0x7fffffff) == 0x7fff);
    CHECK(span::depth_value(16 * 16384 + 16383) == 16);
    CHECK(!span::depth_pass(16, 0x8010));
    CHECK(span::depth_pass(17, 0x8010));
}

template<bool Flat>
void compare_chunk(int count, int offset, const span::State& start,
                   const span::Steps& steps, const span::Texture& tex,
                   const span::Weights& flat, uint32_t seed) {
    constexpr uint16_t guard = 0xa55a;
    std::array<uint16_t, 40> initial_depth, initial_frame;
    initial_depth.fill(guard);
    initial_frame.fill(guard);
    for (int i = 0; i < count; ++i) {
        const uint16_t d = expected_depth_value(start.z + steps.z * i);
        // Exercise all-pass, all-fail, equal-depth, and interleaved flags.
        const unsigned pattern = (seed / 3 == 0 ? seed : (seed + static_cast<unsigned>(i)) % 3);
        uint16_t stored = pattern == 0 ? 0 : pattern == 1 ? 0x7fff : d;
        if ((i + seed) & 1) stored |= 0x8000;
        initial_depth[offset + i] = stored;
        initial_frame[offset + i] = static_cast<uint16_t>(0x1234 + i);
    }
    auto expected_depth = initial_depth, expected_frame = initial_frame;
    auto reference_depth = initial_depth, reference_frame = initial_frame;
    auto selected_depth = initial_depth, selected_frame = initial_frame;
    span::State expected = start, reference = start, selected = start;
    oracle<Flat>(expected_depth.data() + offset, expected_frame.data() + offset, count, expected, steps, tex, flat);
    uint16_t* rd = reference_depth.data() + offset;
    uint16_t* rf = reference_frame.data() + offset;
    uint16_t* sd = selected_depth.data() + offset;
    uint16_t* sf = selected_frame.data() + offset;
    span::draw_reference<Flat>(rd, rf, count, reference, steps, tex, flat);
    span::draw_selected<Flat>(sd, sf, count, selected, steps, tex, flat);
    CHECK(reference_depth == expected_depth);
    CHECK(reference_frame == expected_frame);
    CHECK(selected_depth == expected_depth);
    CHECK(selected_frame == expected_frame);
    CHECK(same_state(reference, expected));
    CHECK(same_state(selected, expected));
    CHECK(rd == reference_depth.data() + offset + count);
    CHECK(rf == reference_frame.data() + offset + count);
    CHECK(sd == selected_depth.data() + offset + count);
    CHECK(sf == selected_frame.data() + offset + count);
}

void flags_and_no_rejected_fetches() {
    uint16_t depth[]{0x8010, 0x8010, 0x8010, 0x8010, 0xa55a};
    uint16_t frame[]{1, 2, 3, 4, 0xa55a};
    const uint16_t texel = 0xffff;
    span::State state{16 * 16384, 0, 0, 0, 0, 0};
    const span::Steps steps{16384, 0, 0, 0, 0, 0};
    uint16_t* d = depth;
    uint16_t* f = frame;
    span::draw_selected<true>(d, f, 4, state, steps, {&texel, 0, 0, 0}, {32, 64, 32});
    CHECK(depth[0] == 0x8010 && frame[0] == 1);
    CHECK(depth[1] == 17 && depth[2] == 18 && depth[3] == 19);
    CHECK(frame[1] == 0xffff && frame[2] == 0xffff && frame[3] == 0xffff);
    CHECK(depth[4] == 0xa55a && frame[4] == 0xa55a);
    for (int count = 0; count <= 16; ++count) {
        std::array<uint16_t, 18> rejected_depth, rejected_frame;
        rejected_depth.fill(0xffff);
        rejected_frame.fill(0x1357);
        const auto old_depth = rejected_depth, old_frame = rejected_frame;
        span::State start{16384, -1, -1, -65537, 64 * 65536, 16 * 65536};
        d = rejected_depth.data() + 1;
        f = rejected_frame.data() + 1;
        span::draw_selected<false>(d, f, count, start, {1, 65537, -65537, 2, -3, 4}, {nullptr, 6, 63, 63}, {});
        CHECK(rejected_depth == old_depth && rejected_frame == old_frame);
    }
}

void differential_chunks_and_row_tails() {
    static std::array<uint16_t, 256 * 128 + 2> pixels;
    pixels.front() = 0xaaaa;
    pixels.back() = 0xbbbb;
    for (size_t i = 1; i + 1 < pixels.size(); ++i)
        pixels[i] = static_cast<uint16_t>((i * 4051u) ^ (i >> 3));
    const span::Texture textures[]{{pixels.data() + 1, 6, 63, 63}, {pixels.data() + 1, 8, 255, 127}};
    const span::State starts[]{
        {200 * 16384 + 16383, -65537, 64 * 65536 - 1, -65537, 65 * 65536, 15 * 65536 + 65535},
        {32765 * 16384, 255 * 65536 + 65535, -128 * 65536, 32 * 65536, -1, 31 * 65536},
        {-5 * 16384 - 1, -256 * 65536, 127 * 65536, 16 * 65536 - 1, 32 * 65536 - 1, -65536}};
    const span::Steps steps[]{
        {16384, 65537, -131071, 2 * 65536, -5 * 65536, -65536},
        {-16385, -3 * 65536 - 1, 65535, -3 * 65536, 4 * 65536, 65537},
        {16384, 65535, 131073, -65536, 65537, 3 * 65536}};
    for (const auto& tex : textures)
        for (int row_length = 1; row_length <= 65; ++row_length)
            for (int row_x = 0; row_x < row_length; row_x += 16) {
                const int count = std::min(16, row_length - row_x);
                for (int pattern = 0; pattern < 9; ++pattern)
                    for (int start = 0; start < 3; ++start) {
                        compare_chunk<true>(count, 1 + (row_x & 3), starts[start], steps[start], tex, {17, 33, 15}, pattern);
                        compare_chunk<false>(count, 1 + (row_x & 3), starts[start], steps[start], tex, {}, pattern);
                    }
            }
    compare_chunk<false>(0, 1, starts[0], steps[0], textures[0], {}, 0);
    CHECK(pixels.front() == 0xaaaa && pixels.back() == 0xbbbb);
}
}

int main() {
    independent_rgb565_results();
    independent_uv_and_depth_results();
    flags_and_no_rejected_fetches();
    differential_chunks_and_row_tails();
    std::printf("textured_span_test passed selected=%s\n", span::selected_neon ? "neon" : "scalar");
}
