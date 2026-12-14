#include "detail/textured_span.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace {
namespace span = sdk::textured_span_detail;
using Clock = std::chrono::steady_clock;
constexpr int chunk_size = 16;
constexpr int chunks = 256;
constexpr int pixels = chunk_size * chunks;
constexpr int groups = pixels / 4;

struct Fixture {
    std::array<uint16_t, pixels> depth, frame;
    std::array<span::State, chunks> state;
    span::Steps step;
    span::Texture tex;
    span::Weights weights;
};
static std::array<uint16_t, 256 * 256> texture;
static Fixture initial, reference, selected;
static std::array<uint32_t, pixels> address_reference, address_selected;
static std::array<uint16_t, pixels> component_reference, component_selected;
static std::array<span::State, groups> component_state;

inline void barrier() {
#if defined(_MSC_VER)
    _ReadWriteBarrier();
#elif defined(__GNUC__) || defined(__clang__)
    asm volatile("" : : : "memory");
#endif
}
[[noreturn]] void mismatch(const char* what) {
    std::fprintf(stderr, "textured_span_bench mismatch: %s\n", what);
    std::exit(1);
}
uint64_t checksum(const uint16_t* data, int count) {
    uint64_t value = 1469598103934665603ull;
    for (int i = 0; i < count; ++i) value = (value ^ data[i]) * 1099511628211ull;
    return value;
}
bool same_state(const span::State& a, const span::State& b) {
    return a.z == b.z && a.u == b.u && a.v == b.v &&
        a.r == b.r && a.g == b.g && a.b == b.b;
}
void prepare(int texture_size, bool scattered, int visibility) {
    const uint32_t mask = static_cast<uint32_t>(texture_size - 1);
    initial.tex = {texture.data(), texture_size == 64 ? 6u : 8u, mask, mask};
    initial.weights = {17, 33, 15};
    initial.step = {197, scattered ? 57 * 65536 + 19531 : 49152,
        scattered ? -83 * 65536 - 8192 : 8192, 79123, -139721, 51317};
    for (int chunk = 0; chunk < chunks; ++chunk) {
        const int32_t u = ((chunk * 17) % (texture_size * 2) - texture_size) * 65536 + 32767;
        const int32_t v = ((chunk * 29) % (texture_size * 2) - texture_size) * 65536 - 1;
        initial.state[chunk] = {static_cast<int32_t>((180 + chunk % 47) * 16384 + 8191), u, v,
            (chunk % 40 - 3) * 65536 + 65535, (68 - chunk % 76) * 65536, (chunk % 38 - 3) * 65536};
        for (int i = 0; i < chunk_size; ++i) {
            const int index = chunk * chunk_size + i;
            const uint16_t d = span::depth_value(initial.state[chunk].z + i * initial.step.z);
            const bool pass = visibility == 0 || (visibility == 2 &&
                ((static_cast<uint32_t>(index) * 2654435761u) >> 28) < 9);
            initial.depth[index] = static_cast<uint16_t>((pass ? d - 1 : 0x7fff) | ((index & 1) ? 0x8000 : 0));
            initial.frame[index] = static_cast<uint16_t>(0x1234 ^ index);
        }
    }
}
template<bool Selected, bool Flat>
void draw(Fixture& fixture) {
    uint16_t* depth = fixture.depth.data();
    uint16_t* frame = fixture.frame.data();
    for (int i = 0; i < chunks; ++i) {
        if constexpr (Selected)
            span::draw_selected<Flat>(depth, frame, chunk_size, fixture.state[i], fixture.step, fixture.tex, fixture.weights);
        else
            span::draw_reference<Flat>(depth, frame, chunk_size, fixture.state[i], fixture.step, fixture.tex, fixture.weights);
    }
    barrier();
}
template<bool Selected, bool Flat>
double measure_span(Fixture& fixture, int iterations) {
    int64_t elapsed = 0;
    for (int iteration = 0; iteration < iterations; ++iteration) {
        // Depth/flags, framebuffer and interpolation state are reset OUTSIDE
        // every timed section. No repeat measures already-accepted depths.
        std::memcpy(&fixture, &initial, sizeof(Fixture));
        barrier();
        const auto start = Clock::now();
        draw<Selected, Flat>(fixture);
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    }
    return static_cast<double>(elapsed) / (iterations * pixels);
}
template<bool Flat>
void benchmark_span(int texture_size, bool scattered, int visibility, int iterations) {
    prepare(texture_size, scattered, visibility);
    reference = initial;
    selected = initial;
    draw<false, Flat>(reference);
    draw<true, Flat>(selected);
    if (reference.depth != selected.depth || reference.frame != selected.frame) mismatch("span buffers");
    for (int i = 0; i < chunks; ++i)
        if (!same_state(reference.state[i], selected.state[i])) mismatch("span state");
    const double ref = measure_span<false, Flat>(reference, iterations);
    const double opt = measure_span<true, Flat>(selected, iterations);
    const char* cases[]{"all-pass", "all-fail", "mixed"};
    std::printf("span texture=%dx%d address=%s visibility=%s light=%s reference_ns_per_pixel=%.3f selected_ns_per_pixel=%.3f ratio=%.3f checksum=%llu\n",
        texture_size, texture_size, scattered ? "scattered" : "local", cases[visibility], Flat ? "flat" : "gradient", ref, opt,
        opt ? ref / opt : 0.0, static_cast<unsigned long long>(checksum(selected.frame.data(), pixels) ^ checksum(selected.depth.data(), pixels)));
}

enum class Component { Depth, UV, Gather, Flat, Gradient };
template<bool Selected, Component Part>
void run_component() {
    auto& result = Selected ? component_selected : component_reference;
    auto& addresses = Selected ? address_selected : address_reference;
    for (int group = 0; group < groups; ++group) {
        const int index = group * 4;
        const span::State& start = component_state[group];
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
        if constexpr (Selected) {
            if constexpr (Part == Component::Depth)
                vst1_u16(result.data() + index, span::depth_pass4(span::depths4(start.z, initial.step.z), initial.depth.data() + index));
            else if constexpr (Part == Component::UV)
                vst1q_u32(addresses.data() + index, span::addresses4(start, initial.step, initial.tex));
            else if constexpr (Part == Component::Gather)
                vst1_u16(result.data() + index, span::gather4(vld1q_u32(address_reference.data() + index), initial.tex.data));
            else if constexpr (Part == Component::Flat)
                vst1_u16(result.data() + index, span::light_flat4(vld1_u16(initial.frame.data() + index), initial.weights));
            else
                vst1_u16(result.data() + index, span::light_gradient4(vld1_u16(initial.frame.data() + index), start, initial.step));
            continue;
        }
#endif
        span::State state = start;
        for (int lane = 0; lane < 4; ++lane) {
            if constexpr (Part == Component::Depth) {
                result[index + lane] = span::depth_pass(span::depth_value(state.z), initial.depth[index + lane]) ? 0xffff : 0;
                state.z += initial.step.z;
            } else if constexpr (Part == Component::UV) {
                addresses[index + lane] = span::texture_address(state.u, state.v, initial.tex);
                state.u += initial.step.u;
                state.v += initial.step.v;
            } else if constexpr (Part == Component::Gather)
                result[index + lane] = initial.tex.data[address_reference[index + lane]];
            else if constexpr (Part == Component::Flat)
                result[index + lane] = span::light_flat(initial.frame[index + lane], initial.weights);
            else {
                result[index + lane] = span::light_gradient(initial.frame[index + lane], state);
                state.r += initial.step.r;
                state.g += initial.step.g;
                state.b += initial.step.b;
            }
        }
    }
    barrier();
}
template<bool Selected, Component Part>
double measure_component(int iterations) {
    const auto start = Clock::now();
    for (int i = 0; i < iterations; ++i) run_component<Selected, Part>();
    return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count()) / (iterations * pixels);
}
template<Component Part>
void benchmark_component(const char* name, int texture_size, bool scattered, int iterations) {
    run_component<false, Part>();
    run_component<true, Part>();
    if constexpr (Part == Component::UV) {
        if (address_reference != address_selected) mismatch(name);
    } else if (component_reference != component_selected) mismatch(name);
    const double ref = measure_component<false, Part>(iterations);
    const double opt = measure_component<true, Part>(iterations);
    uint64_t sum = checksum(component_selected.data(), pixels);
    if constexpr (Part == Component::UV) {
        sum = 0;
        for (uint32_t address : address_selected) sum = sum * 131 + address;
    }
    std::printf("component=%s texture=%dx%d address=%s reference_ns_per_pixel=%.3f selected_ns_per_pixel=%.3f checksum=%llu\n",
        name, texture_size, texture_size, scattered ? "scattered" : "local", ref, opt, static_cast<unsigned long long>(sum));
}
void benchmark_components(int texture_size, bool scattered, int iterations) {
    prepare(texture_size, scattered, 2);
    for (int group = 0; group < groups; ++group) {
        component_state[group] = initial.state[group / 4];
        span::advance<false>(component_state[group], initial.step, static_cast<uint32_t>((group % 4) * 4));
    }
    // Independent, stable input/output buffers: gather times only indexed loads,
    // not UV calculation; lighting times no texture loads or depth tests. These
    // are cache-warm component costs, NOT additive estimates of span cost.
    benchmark_component<Component::Depth>("depth", texture_size, scattered, iterations);
    benchmark_component<Component::UV>("uv", texture_size, scattered, iterations);
    benchmark_component<Component::Gather>("gather", texture_size, scattered, iterations);
    benchmark_component<Component::Flat>("lighting-flat", texture_size, scattered, iterations);
    benchmark_component<Component::Gradient>("lighting-gradient", texture_size, scattered, iterations);
}
}

int main(int argc, char** argv) {
    int iterations = 64;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], "--iterations") == 0) {
            const long requested = std::strtol(argv[++i], nullptr, 10);
            if (requested < 1 || requested > 2048) {
                std::fprintf(stderr, "--iterations must be in [1,2048]\n");
                return 2;
            }
            iterations = static_cast<int>(requested);
        }
    // Unrecognized wrapper arguments, including --save_dir, are ignored.
    for (size_t i = 0; i < texture.size(); ++i)
        texture[i] = static_cast<uint16_t>((i * 4051u) ^ (i >> 3));
    std::printf("textured_span_bench selected=%s iterations=%d pixels_per_batch=%d\n", span::selected_neon ? "neon" : "scalar", iterations, pixels);
    for (int texture_size : {64, 256})
        for (bool scattered : {false, true}) {
            for (int visibility = 0; visibility < 3; ++visibility) {
                benchmark_span<true>(texture_size, scattered, visibility, iterations);
                benchmark_span<false>(texture_size, scattered, visibility, iterations);
            }
            benchmark_components(texture_size, scattered, iterations);
        }
}
