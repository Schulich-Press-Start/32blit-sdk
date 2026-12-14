// Isolated proposal: move existing projected rejection before world backface work.
// This deliberately does not patch the renderer or predict game-frame speed.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#if defined(__linux__)
#include <sched.h>
#include <time.h>
#endif

#if defined(_MSC_VER)
#define BLIT3D_REJECT_NOINLINE __declspec(noinline)
#else
#define BLIT3D_REJECT_NOINLINE __attribute__((noinline))
#endif

namespace {
constexpr unsigned width = 320, height = 240, bands = 4;
constexpr unsigned face_count = 256, sample_count = 5;
constexpr float near_threshold = 1000.0f;
struct Vertex { float x, y, z; };
struct Face { std::array<Vertex, 3> world, screen; };
using Fixture = std::array<Face, face_count>;
using Classifier = bool (*)(const Face&, unsigned, bool);
volatile uint64_t sink;

#if defined(__linux__)
constexpr const char* timing_clock = "CLOCK_THREAD_CPUTIME_ID";
uint64_t clock_ns() {
    timespec value{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) != 0) {
        std::perror("CLOCK_THREAD_CPUTIME_ID");
        std::exit(1);
    }
    return static_cast<uint64_t>(value.tv_sec) * 1000000000ull + static_cast<uint64_t>(value.tv_nsec);
}
#else
constexpr const char* timing_clock = "std::chrono::steady_clock";
uint64_t clock_ns() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
#endif

bool backface(const Face& face) {
    const Vertex& v0 = face.world[0];
    const Vertex& v1 = face.world[1];
    const Vertex& v2 = face.world[2];
    const float e1x = v1.x - v0.x, e1y = v1.y - v0.y, e1z = v1.z - v0.z;
    const float e2x = v2.x - v0.x, e2y = v2.y - v0.y, e2z = v2.z - v0.z;
    const float nx = e1y * e2z - e1z * e2y;
    const float ny = e1z * e2x - e1x * e2z;
    const float nz = e1x * e2y - e1y * e2x;
    return nx * v0.x + ny * v0.y + nz * v0.z >= 0.0f;
}

bool projected_reject(const Face& face, unsigned band) {
    const Vertex& p0 = face.screen[0];
    const Vertex& p1 = face.screen[1];
    const Vertex& p2 = face.screen[2];
    const bool behind0 = (p0.z <= 0.0f) | (p0.z > near_threshold);
    const bool behind1 = (p1.z <= 0.0f) | (p1.z > near_threshold);
    const bool behind2 = (p2.z <= 0.0f) | (p2.z > near_threshold);
    if (behind0 & behind1 & behind2)
        return true;
    if (!(behind0 | behind1 | behind2)) {
        const float minY = (p0.y < p1.y) ? ((p0.y < p2.y) ? p0.y : p2.y) : ((p1.y < p2.y) ? p1.y : p2.y);
        const float maxY = (p0.y > p1.y) ? ((p0.y > p2.y) ? p0.y : p2.y) : ((p1.y > p2.y) ? p1.y : p2.y);
        if (maxY < band * (height / bands) || minY >= (band + 1) * (height / bands))
            return true;
        const float minX = (p0.x < p1.x) ? ((p0.x < p2.x) ? p0.x : p2.x) : ((p1.x < p2.x) ? p1.x : p2.x);
        const float maxX = (p0.x > p1.x) ? ((p0.x > p2.x) ? p0.x : p2.x) : ((p1.x > p2.x) ? p1.x : p2.x);
        if (maxX < 0.0f || minX >= width)
            return true;
    }
    return false;
}

BLIT3D_REJECT_NOINLINE bool reference(const Face& face, unsigned band, bool cull) {
    return !(cull && backface(face)) && !projected_reject(face, band);
}
BLIT3D_REJECT_NOINLINE bool proposed(const Face& face, unsigned band, bool cull) {
    return !projected_reject(face, band) && !(cull && backface(face));
}

// Independent determinant and bounds expressions; no candidate helper calls.
bool oracle(const Face& face, unsigned band, bool cull) {
    const auto& a = face.world[0];
    const auto& b = face.world[1];
    const auto& c = face.world[2];
    const long double determinant =
        static_cast<long double>(a.x) * (static_cast<long double>(b.y) * c.z - static_cast<long double>(b.z) * c.y) -
        static_cast<long double>(a.y) * (static_cast<long double>(b.x) * c.z - static_cast<long double>(b.z) * c.x) +
        static_cast<long double>(a.z) * (static_cast<long double>(b.x) * c.y - static_cast<long double>(b.y) * c.x);
    if (cull && determinant >= 0)
        return false;
    unsigned behind = 0;
    long double min_x = std::numeric_limits<long double>::infinity(), min_y = min_x;
    long double max_x = -min_x, max_y = max_x;
    for (const auto& p : face.screen) {
        behind += p.z <= 0 || p.z > near_threshold;
        min_x = std::min(min_x, static_cast<long double>(p.x));
        max_x = std::max(max_x, static_cast<long double>(p.x));
        min_y = std::min(min_y, static_cast<long double>(p.y));
        max_y = std::max(max_y, static_cast<long double>(p.y));
    }
    if (behind == 3)
        return false;
    return behind != 0 || !(max_y < band * (height / bands) || min_y >= (band + 1) * (height / bands) || max_x < 0 || min_x >= width);
}

Fixture fixture(unsigned backface_percent, bool broad, bool near_cases) {
    Fixture out{};
    for (unsigned i = 0; i < face_count; ++i) {
        const float x = static_cast<float>((i * 29) % 400) - 40.0f;
        const float y = static_cast<float>((i * 37) % height);
        auto& f = out[i];
        f.world = {{{x, y, 100}, {x, y + 8, 100}, {x + 8, y, 100}}};
        f.screen = {{{x, broad ? 0.0f : y, 100}, {x, broad ? 239.0f : y + 8, 100}, {x + 8, broad ? 120.0f : y, 100}}};
        if ((i * 43) % 100 < backface_percent)
            std::swap(f.world[1], f.world[2]);
        if (near_cases && i % 4 == 0)
            f.screen[i % 3].z = -1;
        if (near_cases && i % 8 == 1)
            for (auto& p : f.screen) p.z = 1001;
    }
    return out;
}

uint64_t checksum(const Fixture& data, Classifier classify, bool cull) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned band = 0; band < bands; ++band)
        for (const auto& f : data)
            hash = (hash ^ classify(f, band, cull)) * 1099511628211ull;
    return hash;
}

BLIT3D_REJECT_NOINLINE uint64_t timed(const Fixture& data, Classifier classify, bool cull, unsigned iterations) {
    uint64_t accepted = 0;
    const uint64_t start = clock_ns();
    for (unsigned iteration = 0; iteration < iterations; ++iteration)
        for (unsigned band = 0; band < bands; ++band)
            for (const auto& f : data)
                accepted += classify(f, band, cull);
    const uint64_t elapsed = clock_ns() - start;
    sink = accepted;
    return elapsed;
}

struct Case { const char* name; unsigned backfaces; bool broad, near_cases, cull; };
constexpr std::array<Case, 6> cases{{
    {"narrow-front", 0, false, false, true},
    {"narrow-quarter-back", 25, false, false, true},
    {"narrow-half-back", 50, false, false, true},
    {"broad-half-back", 50, true, false, true},
    {"near-half-back", 50, false, true, true},
    {"culling-disabled", 0, false, false, false}
}};

bool edge_oracles() {
    const Face base{{{{0, 0, 10}, {0, 1, 10}, {1, 0, 10}}},
                    {{{0, 0, 100}, {0, 1, 100}, {1, 0, 100}}}};
    for (unsigned edge = 0; edge < 12; ++edge) {
        Face f = base;
        if (edge == 0) f.world[2] = f.world[1];
        if (edge == 1) std::swap(f.world[1], f.world[2]);
        if (edge == 2 || edge == 3)
            for (auto& p : f.screen) p.y = edge == 2 ? 60.0f : std::nextafter(60.0f, 0.0f);
        if (edge == 4 || edge == 5)
            for (auto& p : f.screen) p.x = edge == 4 ? 320.0f : 0.0f;
        if (edge >= 6 && edge <= 8)
            for (auto& p : f.screen) p.z = edge == 6 ? 0.0f : (edge == 7 ? 1000.0f : 1001.0f);
        if (edge == 9) {
            for (auto& p : f.screen) p.x = 400.0f;
            f.screen[0].z = -1.0f;
        }
        if (edge == 10) f.screen[0].z = -0.0f;
        if (edge == 11) {
            f.world[1].y = 0x1p-10f;
            f.world[2].x = 0x1p-10f;
        }
        for (unsigned band = 0; band < bands; ++band)
            for (bool cull : {false, true})
                if (reference(f, band, cull) != oracle(f, band, cull) || proposed(f, band, cull) != oracle(f, band, cull))
                    return false;
    }
    return true;
}
}

int main(int argc, char** argv) {
    unsigned iterations = 2000;
    if (argc > 2) return 2;
    if (argc == 2) {
        char* end = nullptr;
        const unsigned long value = std::strtoul(argv[1], &end, 10);
        if (*argv[1] == '\0' || *end != '\0' || value == 0 || value > 10000) return 2;
        iterations = static_cast<unsigned>(value);
    }
    if (!edge_oracles()) {
        std::fprintf(stderr, "boundary classification oracle failed\n");
        return 1;
    }
#if defined(__linux__)
    cpu_set_t affinity;
    CPU_ZERO(&affinity);
    CPU_SET(0, &affinity);
    if (sched_setaffinity(0, sizeof(affinity), &affinity) != 0) {
        std::perror("sched_setaffinity CPU 0");
        return 1;
    }
#endif
    std::printf("{\"record_format\":1,\"fixture\":\"mesh-reject-v1\",\"scope\":\"isolated-cached-face-classification-not-render-throughput\",\"clock\":\"%s\",\"render_size\":[%u,%u],\"bands\":%u,\"lanes\":1,\"backend\":\"none\",\"pcm\":false,\"renderer_diagnostics\":\"not-linked\",\"edge_oracle_cases\":96,\"faces\":%u,\"iterations\":%u,\"samples\":%u,\"cases\":[", timing_clock, width, height, bands, face_count, iterations, sample_count);
    bool first = true;
    for (const auto& c : cases) {
        const Fixture data = fixture(c.backfaces, c.broad, c.near_cases);
        for (unsigned band = 0; band < bands; ++band)
            for (const auto& f : data)
                if (reference(f, band, c.cull) != oracle(f, band, c.cull) || proposed(f, band, c.cull) != oracle(f, band, c.cull)) {
                    std::fprintf(stderr, "classification oracle failed: %s band %u\n", c.name, band);
                    return 1;
                }
        timed(data, reference, c.cull, 16);
        timed(data, proposed, c.cull, 16);
        std::array<uint64_t, sample_count> before{}, after{};
        for (unsigned i = 0; i < sample_count; ++i) {
            if (i % 2 == 0) {
                before[i] = timed(data, reference, c.cull, iterations);
                after[i] = timed(data, proposed, c.cull, iterations);
            } else {
                after[i] = timed(data, proposed, c.cull, iterations);
                before[i] = timed(data, reference, c.cull, iterations);
            }
        }
        unsigned projected_reference = 0, backface_proposed = 0;
        for (unsigned band = 0; band < bands; ++band)
            for (const auto& f : data) {
                projected_reference += !c.cull || !backface(f);
                backface_proposed += c.cull && !projected_reject(f, band);
            }
        std::printf("%s{\"name\":\"%s\",\"checksum\":\"%016llx\",\"oracle_cases\":%u,\"reference_backface_evaluations\":%u,\"proposal_backface_evaluations\":%u,\"reference_projected_evaluations\":%u,\"proposal_projected_evaluations\":%u,\"reference_ns\":[", first ? "" : ",", c.name, static_cast<unsigned long long>(checksum(data, reference, c.cull)), face_count * bands, c.cull ? face_count * bands : 0, backface_proposed, projected_reference, face_count * bands);
        for (unsigned i = 0; i < sample_count; ++i) std::printf("%s%llu", i ? "," : "", static_cast<unsigned long long>(before[i]));
        std::printf("],\"proposal_ns\":[");
        for (unsigned i = 0; i < sample_count; ++i) std::printf("%s%llu", i ? "," : "", static_cast<unsigned long long>(after[i]));
        std::printf("]}");
        first = false;
    }
    std::printf("]}\n");
}
