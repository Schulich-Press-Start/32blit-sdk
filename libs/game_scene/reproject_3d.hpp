#pragma once
// Private to BlitScene3D: the image maths behind Reprojection3D. A rendered frame (colour plus
// Renderer3D depth) is forward-splatted to another camera, its holes are filled, and dynamic
// billboards are drawn on top at their current pose. Everything here is a pure function of its
// arguments, so the tests exercise it without a renderer. It assumes a static world: only the
// camera moves between the source frame and the target.
#include "scene_3d.hpp"

#include <cstddef>
#include <cstdint>

namespace sdk {
  namespace effects { struct Fog; struct SkyRow; struct SkyPicture; }
  BLIT3D_VARIANT_BEGIN
  namespace reproject_detail {
    /// Renderer3D::depth_capture() stores depth_numerator * near_plane / view_depth; 0 is background.
    constexpr float depth_numerator = 32766.0f;

    /// A camera's look-at basis (right s, up u, forward f) and projection scales.
    struct View {
      /// @brief Eye position, then the right, up and forward unit vectors.
      float eye[3], s[3], u[3], f[3];
      /// @brief Projection x and y scale: cot(fov / 2) / aspect, and cot(fov / 2).
      float p0, p5;
      /// @brief The camera's near plane, which scales Renderer3D depth.
      float near_plane;
    };
    /// The view `camera` gives a width x height frame (the aspect defaults to width / height).
    View make_view(const Camera3DValue &camera, int width, int height);

    /// One projective form G = px * dx + py * dy + c0 + z * dz of a source pixel (px, py) with depth z.
    struct Form { float dx, dy, c0, dz; };
    /// Destination x = x / w and y = y / w; destination raw depth = z * depth_ratio / w.
    struct Map {
      /// @brief Numerators of x and y, and the shared denominator w.
      Form x, y, w;
      /// @brief Destination near plane over source near plane.
      float depth_ratio;
    };
    /// Maps a sw x sh frame seen by `source` onto a dw x dh frame seen by `destination`.
    Map make_map(const View &source, int sw, int sh, const View &destination, int dw, int dh);

    /// A rendered frame: colour and depth share stride `width`.
    struct Source { const uint16_t *color; const uint16_t *depth; int width, height; };
    /// The warp target: colour plus key = raw depth + 1 (0 marks a hole, 1 background); stride `width`.
    struct Target { uint16_t *color; uint16_t *key; int width, height; };

    /// Something held in front of the camera moves with it, so a warp leaves it where it was on the screen. Its
    /// pixels are those whose captured depth has the highest bit set (see Renderer3D::depth_capture()).
    /// Moves the held pixels of rows [first, end) out of a frame into a layer of the same stride: their colour, and
    /// their captured depth, which is 0 for every other pixel. In the frame they become the nearest depth there is.
    void split_held(const uint16_t *color, uint16_t *depth, int width, int first, int end, uint16_t *held_color, uint16_t *held_depth);
    /// Gives the pixels split_held() took away the mirrored surroundings of their row, so the strip that comes out
    /// beside a held thing after a turn looks like the world next to it.
    void fill_behind_held(uint16_t *color, uint16_t *depth, int width, int first, int end);
    /// Puts the layer back on a warped picture and in front of all that is drawn later. `first` and `end` are rows of
    /// the layer, and the target's first pixel is the layer's (x, y).
    void paste_held(const uint16_t *held_color, const uint16_t *held_depth, int width, int first, int end, int x, int y, Target &target);

    /// Marks every target pixel a hole.
    void clear_keys(Target &target);
    /// Forward splat to the nearest destination pixel; the nearer depth wins.
    void splat(const Source &source, const Map &map, Target &target);
    /// Whether splat_neon can take these frames: the source width a multiple of 4, and the target's
    /// pixel index fitting the 17 bits it packs beside the key.
    bool neon_fits(const Source &source, const Target &target) noexcept;
#if defined(__ARM_NEON)
    /// splat() four pixels per step; needs neon_fits().
    void splat_neon(const Source &source, const Map &map, Target &target);
#endif
    /// For a camera that only turned: looks up each target pixel in `source`, so there are no cracks and
    /// depth is not read to place a pixel. Pixels outside the source stay holes. `inverse` maps the
    /// target's view onto the source's: make_map(target view, ..., source view, ...).
    void rotate_view(const Source &source, const Map &inverse, Target &target);
    /// Marks the keys rotate_view would write without moving colour or depth, so hole checks can run first.
    void rotate_coverage(const Source &source, const Map &inverse, Target &target);
    /// rotate_view without depth, for frames with nothing to depth-test: keys must already hold rotate_coverage.
    void rotate_color(const Source &source, const Map &inverse, Target &target);
    /// 2x2 source blocks whose four depths agree move as one (one transform, four stores); other
    /// blocks splat per pixel. Exact for a translating camera at unit scale. Needs even source sizes.
    void splat_blocks(const Source &source, const Map &map, Target &target);

    /// Row-only nearest fill preferring the farther side; the baseline fill_holes() replaced.
    void fill_rows(Target &target);
    /// Widest target fill_holes() supports.
    constexpr int max_fill_width = 1024;
    /// True when the source's centre pixel moves more vertically than horizontally on screen.
    /// ox, oy: offset of the target inside the source when the camera has not moved (guard band).
    bool vertical_motion(const Source &source, const Map &map, int ox, int oy);

    /// The flat ground's mapped area in world units (`y` is its height) and what the renderer shows
    /// past it: one colour, or with a sky one entry of `sky` per target row or a
    /// painted `picture` seen from the target.
    struct Ground { float y, min_x, max_x, min_z, max_z; uint16_t background; const effects::SkyRow *sky = nullptr;
                    const effects::SkyPicture *picture = nullptr; };
    /// Finds a background pixel (depth 0) on the border of `source`, trying index `hint` first and
    /// updating it, and stores its colour. False when the frame shows no background.
    bool find_background(const Source &source, size_t &hint, uint16_t &colour);
    /// Optional edge knowledge for fill_holes(): the target's view and the ground it shows.
    struct Edge { const View *view = nullptr; const Ground *ground = nullptr; };
    /// Fills every hole along the screen motion first (columns when `vertical`, else rows, where a
    /// one-line crack takes the farther of its two neighbours across it), then the other direction
    /// for lines that had no pixels. With `edge`, holes on a screen edge whose view ray misses the
    /// ground area get its background. Needs target.width <= max_fill_width.
    void fill_holes(Target &target, bool vertical, const Edge &edge = {});
    /// Number of holes in `target`.
    uint32_t count_holes(const Target &target);

    /// @brief Unreliable holes before filling, excluding known background and cross-neighbour cracks.
    struct WarpQuality {
      /// @brief Number of unreliable missing pixels, counted once each.
      uint32_t missing_pixels = 0;
      /// @brief Longest consecutive unreliable run along the primary fill direction.
      uint16_t max_fill_span_px = 0;
    };
    /// @brief Inspects raw keys without changing keys or colour; needs width <= max_fill_width.
    WarpQuality inspect_warp_quality(const Target &target, bool vertical, const Edge &edge = {}) noexcept;

    /// @brief Refreshes only when all enabled gap limits are exceeded; zero disables a limit.
    bool warp_needs_refresh(WarpQuality quality, uint32_t pixel_count, uint16_t max_fill_span_px,
                            float max_missing_fraction) noexcept;

    /// Draws one dynamic billboard at its current pose: nearest texels, alpha cutout, one depth
    /// tested against target.key. Unlit and untinted. `fog` covers it as the renderer's fog would.
    void draw_overlay(const ScenePacket3D::Overlay &overlay, const Camera3DValue &camera, const View &view,
                      Target &target, const effects::Fog *fog = nullptr);

    /// Rolling 75th percentile of the last 16 native render times, the adaptive mode's input.
    class RenderTimes {
    public:
      /// Adds one render time in milliseconds.
      void add(float ms) noexcept;
      /// Samples held, at most 16.
      unsigned count() const noexcept { return count_; }
      /// The 75th percentile, 0 before any sample.
      float p75() const noexcept { return p75_; }
    private:
      float samples_[16] = {};
      unsigned count_ = 0, next_ = 0;
      float p75_ = 0;
    };

    /// What adaptive mode does next.
    enum class AdaptiveStep : uint8_t { Stay, Warp, Native };
    /// Adaptive switching with hysteresis: warp once the p75 render time exceeds `on_ms`, return to
    /// native once it falls below `off_ms`, never twice within `dwell_ms`, and only after 4 samples.
    AdaptiveStep adaptive_step(bool warping, const RenderTimes &times, uint64_t since_switch_ms,
                               float on_ms, float off_ms, uint32_t dwell_ms) noexcept;

    /// The render hold before a map seam: once a load is due within two renders, one last render
    /// of the old scene is made ahead along the camera's motion, and no other starts until the
    /// scene changes or the hold times out.
    class SeamHold {
    public:
      /// The hold ends this long after it starts even if the scene never changes.
      static constexpr uint64_t timeout_ns = 250000000ull;
      /// A load is due in `ms`; true when this starts the hold.
      /// @param render_ms The expected render time; 0 when unknown.
      bool request(uint32_t ms, float render_ms, uint64_t now_ns, uint64_t epoch) noexcept;
      /// Ends the hold once the scene changed or it timed out; true while it lasts.
      bool update(uint64_t now_ns, uint64_t epoch) noexcept;
      /// Whether renders are held.
      bool held() const noexcept { return held_; }
      /// How far ahead the look-ahead render aims, in ms; 0 once it was submitted.
      float lead_ms() const noexcept { return lead_ms_; }
      /// The look-ahead render was submitted.
      void lead_submitted() noexcept { lead_ms_ = 0; }
    private:
      bool held_ = false;
      uint64_t start_ns_ = 0, epoch_ = 0;
      float lead_ms_ = 0;
    };
  }
  BLIT3D_VARIANT_END
}
