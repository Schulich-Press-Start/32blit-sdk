#include "three_d.hpp"
#include "environment_3d.hpp"
// Billboard poses are Affine3D, which three_d.hpp only forward declares; the helper that
// builds one from a Transform3DValue lives with the type. Public header, same library.
#include "affine_3d.hpp"
#include "environment_3d.hpp"
// The zone pass prices the SDK's own culling primitive rather than a stand-in, so the number
// recorded is the cost of what libs/game_scene would actually call.
#include "vec3d_math.hpp"
#include "graphics/surface.hpp"
#if BLIT3D_BENCH_MESH
// Optional real-asset fixture (--mesh). ProjectAssets is public SDK C++17: the
// .mesh.json is parsed, validated and converted exactly as a running scene loads it.
#include "project_assets.hpp"
#include "scene_3d_assets.hpp"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace {
using WallClock = std::chrono::steady_clock;
constexpr unsigned max_cubes = 512, max_frames = 120, warmups = 4;

// Copies sit on the smallest cubic grid that holds them, so any count from 1 to
// max_cubes can be placed while 1, 64 and 512 land on exactly the 1x1, 4x4 and 8x8
// layouts they always used. Lets the bench express an authored triangle budget
// (the NDS slices target <=1,500 visible triangles) instead of only the three
// legacy power-ish sizes.
constexpr int grid_side(unsigned cubes) noexcept {
    int side = 1;
    while (unsigned(side * side * side) < cubes) ++side;
    return side;
}
constexpr unsigned width = BLIT3D_BENCH_WIDTH, height = BLIT3D_BENCH_HEIGHT;
constexpr unsigned default_texture_size = 32;

[[noreturn]] void fail(const char* message) {
    std::fprintf(stderr, "renderer_bench: %s\n", message);
    std::exit(1);
}
void require(bool result, sdk::Error3D error) {
    if (!result || error != sdk::Error3D::None)
        fail(sdk::error_text(error));
}

struct Arguments {
    unsigned cubes = 64, frames = 16, lights = 0;
    // Spot lights held at the camera. Small pools lie side by side and cover about 6% of the picture each;
    // large ones overlap, and each covers about 60%. With --occluder the surface they fall on is one flat wall.
    unsigned spot_lights = 0;
    bool large_spots = false;
    bool moving_camera = false, textured = true, flat = false, unlit = false, vertex_colors = false;
    // Back-face culling: closed models (the imported fixture) do not need the
    // default double-sided draw, so this prices what authoring discipline buys.
    bool single_sided = false;
    // PixelArt sampling is the shipped 2D/3D hybrid look; its span cost was never
    // measured against Nearest.
    bool pixel_art = false;
    // Affine texture mapping is documented as cheaper than perspective correction,
    // and is the classic low-budget look, but its cost was never measured here.
    bool affine = false;
    // Height in metres of a flat camera's picture; 0 keeps the perspective one. The same cubes fill about the
    // same part of the picture at 10, but what is seen of each differs, so compare pixels as well as time.
    unsigned flat_camera = 0;
    // Ground shadows need a directional light with a downward component: the fixture's
    // {0,0,1} light runs parallel to the shadow plane and would draw no shadow at all.
    // --sun asks for that downward light on its own, and --shadows implies it, so
    // `--sun` versus `--sun --shadows` changes exactly one thing and prices shadows
    // against the same lighting.
    bool sun = false, shadows = false;
    // The guides tell authors to keep textures no larger than they appear on screen and
    // never priced it. UVs are fixed, so a larger texture means more texels per screen
    // pixel and a bigger working set: exactly the oversized-asset case. Only the
    // procedural fixture's checker is resizable; an imported model's textures come from
    // its asset, so --texture-size is rejected with --mesh rather than reported as a
    // one-variable change that did not change the asset.
    unsigned texture_size = default_texture_size;
    // The guides say "merge many small meshes that share a material into one" without
    // pricing it. --meshes splits the procedural cubes into that many separate meshes and
    // instances at identical total triangles and identical world positions, so the only
    // variable is how many submissions the renderer has to set up and walk.
    unsigned meshes = 1;
    // Renderer3D::render() walks every instance slot it was configured with, not just the
    // live ones, so capacity chosen in Config3D is a per-frame cost rather than a memory
    // reservation. --capacity sets max_instances above what the fixture uses, at identical
    // live geometry and identical pixels, to price that walk.
    unsigned capacity = 0;
    // Renderer3D::render() walks every configured instance slot; render_scene() takes an
    // explicit list and walks only what it is given. GameScene3D uses the list form, so an
    // author who grows max_instances pays the walk only if they call render() directly.
    // --render-list switches the measured call so the two paths can be compared at
    // identical geometry and identical capacity.
    bool render_list = false;
    // The guides' seventh lever is to stop drawing what is not on screen, and GameScene3D
    // implements it by leaving invisible objects out of the list handed to render_scene().
    // --draw hands the renderer only the first N placed instances, which for this fixture
    // are the near grid layers (cube index rises with depth), so it measures culling the
    // far half of a level the way a scene does. Nothing is destroyed: every instance still
    // exists, so capacity, memory and handle churn are unchanged.
    unsigned draw = 0;
    // The materials page says update_texture has "no allocation, so it can run every frame"
    // for water, screens and scrolling signs, and the plan's water plane depends on that.
    // No measurement backs the claim. --animate-texture re-uploads every texture the run
    // created, immediately before each timed frame, which is what a scene does: GameScene3D
    // calls update_texture before rendering when a texture's pixels changed
    // (libs/game_scene/scene_3d.cpp:1587, :1653). Bytes copied per frame is width*height*2,
    // so the size axis is the cost axis.
    bool animate_texture = false;
    // Reprojection needs the renderer's full-frame depth copy, and the API doc says enabling
    // it "allocates render_width()*render_height() uint16_t values; each render then also
    // copies every band's depth (2 bytes per pixel)". That per-render charge is what every
    // reprojection mode pays before its own warp, and it had never been measured.
    bool depth_capture = false;
    // Full-strength rain or snow that falls 1/60 s per frame, drawn in the bands as in Off and Overlap.
    // The warp modes draw the same drops once, on the presenting thread; effects_bench prices that.
    const char* weather = nullptr;
    // Renderer3D::set_band_reuse(): copy bands that match the previous frame. Without
    // --moving-camera the run is a still scene, so the warmups are enough to reach full reuse;
    // with it, the pair prices what the feature costs when it can never help.
    bool band_reuse = false;
    // Surroundings: --sky 1 draws the gradient, sun and halo, 2 adds clouds; --fog START,END in metres.
    unsigned sky = 0, fog_start = 0, fog_end = 0;
    // Slides the first placed instance sideways before every timed frame, under a fixed camera:
    // only the bands that instance touches change. Use --meshes N so it is not the whole level.
    bool moving_object = false;
    // How many of the first placed instances are held in front of the camera (held_in_front): the price of keeping
    // the world off them. They move to the front of the draw order.
    unsigned held = 0;
    // The performance guide tells authors "the renderer skips triangles outside the view, but
    // every visible mesh still costs scene work and setup each frame". The second half is what
    // --draw measures; the first half has never been measured, and it decides whether an
    // off-screen chunk costs pixels or only bookkeeping. --shift-z moves the whole procedural
    // level along the camera's view axis by an instance transform, so the same 6,144 triangles
    // can be placed in front of the camera, beyond the far plane, or behind it. Nothing is
    // removed: the instances still exist and are still submitted, so only the renderer's own
    // culling can save anything.
    int shift_z = 0;
    // Which instance the shift starts applying to. Half the chunks beyond the far plane and
    // half in front of the camera is what an authored level actually looks like from inside
    // it, and it is the only way to price a chunk that is submitted but automatically
    // rejected against one a scene left out of the list entirely (--draw).
    unsigned shift_from = 0;
    // The culling ladder prices draws the renderer is declining, and the off-screen record shows the renderer
    // already declines everything outside the frustum for about 1.6 us. What neither can measure is the case
    // Phase 5's portal pass actually targets: geometry *inside* the frustum that is hidden behind something
    // else, which the renderer cannot decline. --occluder places one opaque quad across the view between the
    // camera and the level, so the level is inside the frustum and invisible. Pair it with --draw: the rows
    // render the same picture, and the difference is what hidden-but-submitted geometry costs.
    unsigned occluder_z = 0;
    // Billboards are the sprite/UI layer every 3D guide page describes, and they have never been
    // measured: no number for how much one costs, whether the facing mode matters, or what Alpha
    // costs over Cutout. --billboards places N textured quads on the procedural grid, and the
    // remaining flags pick the axes the guide tells authors to choose between. They are passed
    // through the explicit render_scene() list, which is what GameScene3D does.
    unsigned billboards = 0;
    // Billboard facing mode: 0 Fixed, 1 AxialY (the shipped default), 2 Camera.
    unsigned billboard_mode = 1;
    // Billboard blend: 0 Cutout (the shipped default), 1 Alpha.
    unsigned billboard_blend = 0;
    bool billboard_lit = false;
    // Renderer3D::set_round_shadows with this many shadows, one on the camera-facing side of each cube in
    // cube order, or on the --occluder plate at the same x and y, where no pixel of theirs is rejected.
    // The radius is in tenths of a unit; the default is a person's at about nine metres.
    unsigned round_shadows = 0, round_shadow_radius = 5;
    // How many of the placed billboards stay in the list but are marked invisible. The renderer
    // rejects an invisible billboard before it computes any corners, so this measures the price of
    // a listed, hidden sprite - the sprite-side answer to --occluder's hidden geometry.
    unsigned billboard_hidden = 0;
    // World-unit side of each billboard quad, so screen coverage is controllable.
    unsigned billboard_size = 2;
    // 3d-scenes.md counts every rope segment in max_draws, but no rope measurement existed.
    // A Rope3D renders as one hexagonal-prism instance per segment (libs/game_scene/scene_3d.cpp
    // builds the mesh and places each segment), and segments take their appearance from Rope3D
    // itself, so an entity's MeshRenderer3D never styles them. --rope-single and --rope-match
    // price what applying the level's cheaper options to segments would have bought, before the
    // rope carried its own fields.
    // --ropes places that many segment instances of the shipped prism geometry in a straight
    // row, which is what one rope of N segments looks like once it settles. Only the renderer
    // side is priced: the physics solver, rope_node reads and the scene's per-frame transform
    // work are not in this fixture.
    unsigned ropes = 0;
    // Segment radius in hundredths of a world unit; the shipped Rope3D default is .04, so the
    // default here is 4. The ladder over radius separates setup cost from fill.
    unsigned rope_radius = 4;
    // Set the single-sided render options on rope segments, which the scene path never does. The
    // prism is closed and convex, so back faces should never be visible and the pair should be a
    // pure cost comparison - measured, it is not quite: on a one-cube frame with one segment at
    // radius 0.5, 3 of 76,800 pixels show a shaded interior back face double-sided that single-sided
    // replaces with the correct background. The shipped cap fans leave sub-pixel gaps at these
    // sizes, so culling back faces is both cheaper and, there, more correct. The frame difference
    // is reported with the cost rather than assumed away.
    bool rope_single = false;
    // Apply the run's full MeshRenderOptions3D to rope segments, which is what an author gets
    // by setting the level's shading on the rope too: a Flat, single-sided, PixelArt level then
    // draws its ropes Flat and single-sided. Segments otherwise stay Gouraud with perspective
    // mapping, so this prices the whole set rather than one field of it.
    bool rope_match = false;
    const char* capture_prefix = nullptr;
    // Imported-model fixture: a project root plus a project-relative .mesh.json name,
    // i.e. exactly what ProjectAssets::mesh3d() takes. --cubes then counts placed
    // copies of the model, one instance per primitive per copy.
    const char* mesh_root = nullptr;
    const char* mesh_name = nullptr;
    // The scene used to hand every draw's render options and shadow flag to the renderer on
    // every frame so an editor option edit showed up without a reload; it now re-applies them
    // only when the component changed. --sync prices that path:
    //   0  never re-apply after placement - the floor the scene now reaches
    //   1  re-apply the identical options and flag every frame - what the scene used to do
    //   2  re-apply, but toggling vertex_colors and the shadow flag so a per-instance
    //      options cache in the renderer would miss and take the full setter walk
    // Arm 2 is inert on the shipped tree: Renderer3D holds no options cache, so 1 and 2 cost
    // the same. miyoo-render-sync.json records both arms measured on the
    // build that did hold such a cache (it was reverted at 0.0%), which is the only build
    // whose sync=2 rows reproduce; sync=0 and sync=1 rows reproduce on any build with this
    // flag. Every arm draws byte-identical pixels: arm 2's vertex_colors toggle selects a
    // colour stream the mesh does not have, so the setter hands Pip3D a null array either way.
    unsigned sync = 0;
    // Phase 4.3's plan is a zone/portal pass in the scene: rooms with world bounds, doors
    // between them, and a per-frame flood fill from the camera's room that hands
    // render_scene() only the rooms it can reach. Nothing about that has been priced, and it
    // is a mechanism that costs every frame whether or not it saves anything, so it is
    // measured here before any component exists.
    //
    // --rooms 1..64 replaces the single cubic grid with that many rooms along the view axis,
    // each holding cubes/rooms cubes on its own grid_side(per_room) grid, room r's front face
    // at z = 3 + r*(room_depth + 3). The camera moves inside room 0: a camera outside every
    // room makes the plan's own "unzoned stays always-visible" rule fire on every frame, so
    // every row would price nothing. Far plane widens to cover the whole chain, otherwise
    // the far rooms sit outside the frustum and the renderer's existing cull already declines
    // them - which is a finding, not a fixture. Each room's submissions are contiguous, and
    // --meshes must split into a whole number of groups per room, so a zone is a slice.
    // Each boundary between rooms gets a wall across the room's cross-section, with an
    // opening only where a portal exists; those walls are what make a sealed room's geometry
    // genuinely invisible today rather than merely unreached, which is the difference between
    // "the pass saved work" and "the pass deleted the level".
    unsigned rooms = 0;
    // --portals 0..rooms-1 is how many of the boundaries are doors; the rest are solid wall.
    // Fewer portals than boundaries is the shape of the win: a room the fill cannot reach is
    // hidden behind a real wall, so skipping it draws a byte-identical frame. Unset means
    // every boundary open, i.e. one straight corridor the fill must traverse, which prices the
    // mechanism with nothing to save; --portals 0 is the other extreme, a sealed room per
    // zone, where skipping unreached zones must leave the frame byte-identical.
    int portals = -1;
    // Which of the three states of the pass is measured:
    //   0  no pass at all - the scene today, every submission handed over
    //   1  pass runs every frame, list still holds everything - the mechanism's cost alone
    //   2  pass runs and only reached zones are handed over - the mechanism plus its saving
    // Arm 1 and arm 2 may or may not draw the same frame; the reported checksum decides
    // whether what the pass skipped was actually invisible.
    unsigned visibility = 0;
};
[[noreturn]] void usage() {
    std::fprintf(stderr, "usage: blit_renderer_bench [--cubes 1..512] [--frames 1..120] [--lights 0..4] "
                         "[--spot-lights 0..4] [--spot-size small|large] "
                         "[--moving-camera] [--untextured] [--flat | --unlit] [--vertex-colors] "
                         "[--single-sided] [--pixel-art] [--affine] [--flat-camera 1..1000] [--sun] [--shadows] "
                         "[--texture-size 8..256 power of two] [--meshes 1..cubes] "
                         "[--capacity live..4096] [--render-list] [--draw 1..instances] "
                         "[--animate-texture] [--depth-capture] [--weather rain|snow] [--band-reuse] [--held 1..instances] [--sky 0|1|2] [--fog START,END] [--moving-object] [--shift-z -2000..2000] "
                         "[--shift-from 0..instances] [--occluder 4..8] "
                         "[--billboards 1..512] [--billboard-mode fixed|axial|camera] "
                         "[--billboard-blend cutout|alpha] [--billboard-lit] "
                         "[--billboard-hidden 0..billboards] [--billboard-size 1..8] "
                         "[--round-shadows 1..32] [--round-shadow-radius 1..40] "
                         "[--ropes 1..512] [--rope-radius 1..100] [--rope-single] [--rope-match] "
                         "[--sync 0|1|2] [--rooms 1..64] [--portals 0..rooms-1] "
                         "[--visibility 0|1|2] [--capture-prefix PATH]\n"
                         "       blit_renderer_bench --mesh PROJECT_ROOT MESH_NAME [same options; --cubes = copies]\n");
    std::exit(2);
}
unsigned number(const char* text) {
    if (!*text) usage();
    unsigned result = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') usage();
        result = result * 10 + unsigned(*text - '0');
        // Only a guard against runaway input and overflow: each flag's own range check
        // rejects wrong values, and they differ (cubes stop at max_cubes, instance
        // capacity at the renderer's 4096). A shared per-flag ceiling here silently
        // rejected --capacity above max_cubes, so sweeps looked like usage errors.
        if (result > 65535u) usage();
    }
    return result;
}
Arguments arguments(int argc, char** argv) {
    Arguments result;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--moving-camera")) {
            result.moving_camera = true;
        } else if (!std::strcmp(argv[i], "--untextured")) {
            // Untextured Gouraud takes the Smooth (per-vertex RGB) raster path.
            result.textured = false;
        } else if (!std::strcmp(argv[i], "--flat")) {
            result.flat = true;
        } else if (!std::strcmp(argv[i], "--unlit")) {
            // No shading at all: what a fully baked model (vertex colours carrying the
            // lighting) would be drawn with, so it prices the baker's runtime win.
            result.unlit = true;
        } else if (!std::strcmp(argv[i], "--vertex-colors")) {
            result.vertex_colors = true;
        } else if (!std::strcmp(argv[i], "--single-sided")) {
            result.single_sided = true;
        } else if (!std::strcmp(argv[i], "--pixel-art")) {
            result.pixel_art = true;
        } else if (!std::strcmp(argv[i], "--affine")) {
            result.affine = true;
        } else if (!std::strcmp(argv[i], "--flat-camera")) {
            if (++i == argc) usage();
            result.flat_camera = number(argv[i]);
            if (!result.flat_camera || result.flat_camera > 1000) usage();
        } else if (!std::strcmp(argv[i], "--sun")) {
            result.sun = true;
        } else if (!std::strcmp(argv[i], "--shadows")) {
            result.shadows = true;
            // Shadows need the downward light to be visible at all.
            result.sun = true;
        } else if (!std::strcmp(argv[i], "--cubes")) {
            if (++i == argc) usage();
            result.cubes = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--frames")) {
            if (++i == argc) usage();
            result.frames = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--lights")) {
            // Forward point-light slots, all lit through the whole run. Answers whether
            // per-pixel lighting ever dominates; 4 is the renderer's fixed slot count.
            if (++i == argc) usage();
            result.lights = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--spot-lights")) {
            if (++i == argc) usage();
            result.spot_lights = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--spot-size")) {
            if (++i == argc) usage();
            result.large_spots = !std::strcmp(argv[i], "large");
            if (!result.large_spots && std::strcmp(argv[i], "small")) usage();
        } else if (!std::strcmp(argv[i], "--texture-size")) {
            if (++i == argc) usage();
            result.texture_size = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--meshes")) {
            if (++i == argc) usage();
            result.meshes = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--capacity")) {
            if (++i == argc) usage();
            result.capacity = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--render-list")) {
            result.render_list = true;
        } else if (!std::strcmp(argv[i], "--draw")) {
            if (++i == argc) usage();
            result.draw = number(argv[i]);
            // Zero is this harness's "no limit" sentinel, so --draw 0 must not be read as
            // "draw nothing".
            if (!result.draw) usage();
        } else if (!std::strcmp(argv[i], "--animate-texture")) {
            result.animate_texture = true;
        } else if (!std::strcmp(argv[i], "--depth-capture")) {
            result.depth_capture = true;
        } else if (!std::strcmp(argv[i], "--weather")) {
            if (++i == argc || (std::strcmp(argv[i], "rain") && std::strcmp(argv[i], "snow"))) usage();
            result.weather = argv[i];
        } else if (!std::strcmp(argv[i], "--band-reuse")) {
            result.band_reuse = true;
        } else if (!std::strcmp(argv[i], "--sky")) {
            if (++i == argc) usage();
            result.sky = number(argv[i]);
            if (result.sky > 2) usage();
        } else if (!std::strcmp(argv[i], "--fog")) {
            if (++i == argc) usage();
            const std::string range = argv[i];
            const auto comma = range.find(',');
            if (comma == range.npos) usage();
            result.fog_start = number(range.substr(0, comma).c_str());
            result.fog_end = number(range.substr(comma + 1).c_str());
            if (result.fog_end <= result.fog_start) usage();
        } else if (!std::strcmp(argv[i], "--held")) {
            if (++i == argc) usage();
            result.held = number(argv[i]);
            if (!result.held) usage();
        } else if (!std::strcmp(argv[i], "--moving-object")) {
            result.moving_object = true;
        } else if (!std::strcmp(argv[i], "--shift-z")) {
            if (++i == argc) usage();
            // signed: the two directions are different code paths (beyond the far plane and
            // behind the camera), so both must be reachable.
            const char* text = argv[i];
            bool negative = *text == '-';
            if (negative || *text == '+') ++text;
            result.shift_z = int(number(text));
            if (negative)
                result.shift_z = -result.shift_z;
            if (result.shift_z < -2000 || result.shift_z > 2000) usage();
        } else if (!std::strcmp(argv[i], "--shift-from")) {
            if (++i == argc) usage();
            result.shift_from = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--occluder")) {
            if (++i == argc) usage();
            result.occluder_z = number(argv[i]);
            // The nearest cube face sits at z 8.45, so the plate has to be nearer than that.
            // Distances 2 and 3 leak the level through the plate (the quad straddles the
            // rasteriser's near-plane handling and stops covering the whole frame), so only
            // the verified full-coverage window 4..8 is accepted: a partial plate would
            // price an uncontrolled mix of visible and hidden geometry.
            if (result.occluder_z < 4 || result.occluder_z > 8) usage();
        } else if (!std::strcmp(argv[i], "--round-shadows")) {
            if (++i == argc) usage();
            result.round_shadows = number(argv[i]);
            if (result.round_shadows < 1 || result.round_shadows > 32) usage();
        } else if (!std::strcmp(argv[i], "--round-shadow-radius")) {
            if (++i == argc) usage();
            result.round_shadow_radius = number(argv[i]);
            if (result.round_shadow_radius < 1 || result.round_shadow_radius > 40) usage();
        } else if (!std::strcmp(argv[i], "--billboards")) {
            if (++i == argc) usage();
            result.billboards = number(argv[i]);
            if (result.billboards < 1 || result.billboards > 512) usage();
        } else if (!std::strcmp(argv[i], "--billboard-mode")) {
            if (++i == argc) usage();
            if (!std::strcmp(argv[i], "fixed")) result.billboard_mode = 0;
            else if (!std::strcmp(argv[i], "axial")) result.billboard_mode = 1;
            else if (!std::strcmp(argv[i], "camera")) result.billboard_mode = 2;
            else usage();
        } else if (!std::strcmp(argv[i], "--billboard-blend")) {
            if (++i == argc) usage();
            if (!std::strcmp(argv[i], "cutout")) result.billboard_blend = 0;
            else if (!std::strcmp(argv[i], "alpha")) result.billboard_blend = 1;
            else usage();
        } else if (!std::strcmp(argv[i], "--billboard-lit")) {
            result.billboard_lit = true;
        } else if (!std::strcmp(argv[i], "--billboard-hidden")) {
            if (++i == argc) usage();
            result.billboard_hidden = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--billboard-size")) {
            if (++i == argc) usage();
            result.billboard_size = number(argv[i]);
            if (result.billboard_size < 1 || result.billboard_size > 8) usage();
        } else if (!std::strcmp(argv[i], "--ropes")) {
            if (++i == argc) usage();
            result.ropes = number(argv[i]);
            if (result.ropes < 1 || result.ropes > 512) usage();
        } else if (!std::strcmp(argv[i], "--rope-radius")) {
            if (++i == argc) usage();
            result.rope_radius = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--rope-single")) {
            result.rope_single = true;
        } else if (!std::strcmp(argv[i], "--rope-match")) {
            result.rope_match = true;
        } else if (!std::strcmp(argv[i], "--rooms")) {
            if (++i == argc) usage();
            result.rooms = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--portals")) {
            if (++i == argc) usage();
            result.portals = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--visibility")) {
            if (++i == argc) usage();
            result.visibility = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--sync")) {
            if (++i == argc) usage();
            result.sync = number(argv[i]);
            if (result.sync > 2) usage();
        } else if (!std::strcmp(argv[i], "--capture-prefix")) {
            if (++i == argc || !*argv[i] || argv[i][0] == '-') usage();
            result.capture_prefix = argv[i];
        } else if (!std::strcmp(argv[i], "--mesh")) {
            if (++i == argc || argv[i][0] == '-') usage();
            result.mesh_root = argv[i];
            if (++i == argc || argv[i][0] == '-') usage();
            result.mesh_name = argv[i];
        } else {
            usage();
        }
    }
    if (!result.cubes || result.cubes > max_cubes ||
        result.lights > 4 || result.spot_lights > sdk::max_spot_lights3d || !result.frames || result.frames > max_frames) usage();
    if (bool(result.mesh_root) != bool(result.mesh_name) || (result.flat && result.unlit) ||
        (result.pixel_art && !result.textured) || (result.affine && !result.textured)) usage();
    // The renderer accepts powers of two from 1 to 2048; the bench caps the sweep at 256
    // so an accidental 2048 cannot silently allocate 8 MB of texture per fixture texture.
    if (result.texture_size < 8 || result.texture_size > 256 ||
        (result.texture_size & (result.texture_size - 1))) usage();
    // Nothing for this flag to change unless a procedural texture is actually attached: a
    // loaded model takes its textures from its asset, and --untextured attaches none. Fail
    // explicitly instead of reporting a comparison that held the variable fixed.
    if ((result.mesh_root || !result.textured) && result.texture_size != default_texture_size)
        usage();
    // Splitting applies to the procedural fixture, which owns one mesh holding every
    // cube. An imported model is already one mesh per primitive, so its instance count is
    // a property of the asset; splitting it would be a different fixture, not a knob.
    if (result.mesh_root && result.meshes != 1)
        usage();
    if (!result.meshes || result.meshes > result.cubes)
        usage();
    // 4096 is Renderer3D's own ceiling for max_instances. The lower bound depends on how
    // many instances the fixture will actually place, which needs the loaded model, so it
    // is checked after loading; the ceiling is a static rule and belongs here.
    if (result.capacity && result.capacity > 4096)
        usage();
    // The upper bound is the number of instances actually placed, which an imported model
    // decides by its primitive count, so that is checked after placement.
    if (result.draw)
        result.render_list = true;
    // No texture attached means nothing to upload.
    if (result.animate_texture && !result.textured)
        usage();
    // The imported fixture places its copies through transforms that already carry
    // per-copy scale and centring, so a whole-level shift would fight that placement.
    if (result.shift_z && (result.mesh_root || result.mesh_name))
        usage();
    // The moved instance has to be one of the level's own: these fixtures either place their first
    // instance through a transform of its own or put something else in that place.
    if (result.moving_object && (result.mesh_root || result.shift_z || result.occluder_z ||
                                 result.ropes || result.rooms))
        usage();
    // --shift-from only selects where the shift starts, so without a shift it changes
    // nothing; accepting it would let a run look like a culling row and not be one.
    if (result.shift_from && !result.shift_z)
        usage();
    // The occluder is sized against the procedural layout, and it is placed as the first
    // instance so a --draw prefix always keeps it.
    if (result.occluder_z && (result.mesh_root || result.mesh_name))
        usage();
    // A shift answers where the frustum boundary falls; an occluder answers what happens
    // inside it. Together they would make a row that cannot be attributed to either.
    if (result.occluder_z && result.shift_z)
        usage();
    if (result.billboards && result.billboard_hidden > result.billboards)
        usage();
    // The shadows are laid out against the procedural cubes' fixed places.
    if (result.round_shadows ? (result.mesh_root || result.rooms > 1 || result.shift_z) : result.round_shadow_radius != 5)
        usage();
    // A billboard modifier with no billboards draws nothing either way, so accepting it would
    // let a row look like a sprite measurement without being one.
    if (!result.billboards && (result.billboard_hidden || result.billboard_lit ||
                               result.billboard_mode != 1 || result.billboard_blend != 0 ||
                               result.billboard_size != 2))
        usage();
    // The billboard grid is laid out against the procedural cube cells, and a loaded model's
    // copies carry their own scale and centring, so the two fixtures cannot share a run.
    if (result.billboards && (result.mesh_root || result.mesh_name))
        usage();
    if (result.ropes && (result.rope_radius < 1 || result.rope_radius > 100))
        usage();
    if (!result.ropes && (result.rope_radius != 4 || result.rope_single || result.rope_match))
        usage();
    // --rope-match sets the field --rope-single sets, so the two cannot be combined.
    if (result.rope_single && result.rope_match)
        usage();
    // Ropes sit on the procedural grid like billboards; a loaded model's copies carry their
    // own scale and centring, so the two fixtures cannot share a run.
    if (result.ropes && (result.mesh_root || result.mesh_name))
        usage();
    // Arm 2 defeats the renderer's caches by toggling the two fields whose cache defeat has
    // to be inert for the pixels to stay identical: vertex_colors is inert only when no mesh
    // carries a colour stream, and a shadow flag is inert only while shadows are off. With
    // either on, the row would change the image and stop being a pure cost comparison.
    if (result.sync == 2 && (result.vertex_colors || result.shadows))
        usage();
    // Zone/portal pricing. A room chain is a property of the procedural layout, so it shares
    // no run with an imported model (whose copies carry their own centring), ropes or
    // billboards (separate instances with no zone to belong to), --draw (which already picks a
    // prefix of the list by hand, the same thing the pass would do), --shift-z (which would
    // slide whole groups through walls) or --occluder (which asks what happens inside the
    // frustum, a different question). Combining them would produce a row that cannot be
    // attributed to either mechanism.
    if (result.visibility > 2) usage();
    if (result.rooms) {
        if (result.rooms > 64 || result.mesh_root || result.mesh_name || result.ropes ||
            result.billboards || result.draw || result.shift_z || result.occluder_z || result.sync)
            usage();
        // Every room must hold the same number of cubes, and the level must split into a whole
        // number of groups per room, or a submission straddles two rooms and no bucketing could
        // name which zone it belongs to. --rooms 1 is the control: one zone, no boundaries.
        if (result.cubes % result.rooms || result.meshes < result.rooms || result.meshes % result.rooms)
            usage();
        // Unset means every boundary is a door: one corridor the fill must cross, which prices
        // the mechanism with nothing to skip. --portals 0 is the other extreme, a sealed room
        // per zone, where skipping unreached zones has to leave the frame byte-identical.
        if (result.portals < 0) result.portals = int(result.rooms) - 1;
        if (result.portals >= int(result.rooms)) usage();
    }
    else if (result.portals >= 0 || result.visibility) usage();
    return result;
}

// A loaded model placed on the same grid as the procedural cubes. Fit is exact and
// deterministic for a given asset: the AABB centre moves to the origin and the longest
// axis becomes 1.6 world units, so a copy occupies the footprint one cube does.
struct PlacedAsset {
#if BLIT3D_BENCH_MESH
    std::shared_ptr<const sdk::MeshAsset3D> mesh;
    sdk::Vec3D origin{};
    float scale = 1.0f;
    unsigned triangles = 0;
    // Longest-axis fit; a degenerate (zero-extent) axis contributes nothing.
    void fit() {
        float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
        for (const auto& vertex : mesh->vertices) {
            const float p[3] = {vertex.position.x, vertex.position.y, vertex.position.z};
            for (int axis = 0; axis < 3; ++axis) {
                if (p[axis] < low[axis]) low[axis] = p[axis];
                if (p[axis] > high[axis]) high[axis] = p[axis];
            }
        }
        origin = {(low[0] + high[0]) * .5f, (low[1] + high[1]) * .5f, (low[2] + high[2]) * .5f};
        float span = 0;
        for (int axis = 0; axis < 3; ++axis)
            if (high[axis] - low[axis] > span) span = high[axis] - low[axis];
        scale = span > 0.0f ? 1.6f / span : 1.0f;
        for (const auto& primitive : mesh->primitives) triangles += unsigned(primitive.indices.size()) / 3u;
    }
#endif
};

// Fixed-size fixture storage is reused, never grown during a measurement.
//
// The room chain --rooms builds. Rooms lie along the view axis in the order their cubes were
// generated, so a room's submissions are one contiguous slice of the placement order, which
// is what the scene's planned zone bucketing needs. Room r's first cube layer sits at
// front_z(r); the boundary wall with room r+1 stands halfway across the gap between them,
// and a room's own bounds run wall to wall so a camera standing in empty floor still counts
// as inside it - the plan's rule, since an outside camera makes every zone always-visible and
// would price nothing. Room 0 starts at the z the single-grid fixture has always used, so
// --rooms 1 reproduces the existing layouts and their checksums exactly and the room axis is
// self-checking against every measurement already recorded.
constexpr unsigned max_rooms = 64;
struct RoomLayout {
    unsigned rooms = 1, per_room = 1, side = 1, layers = 1, groups_per_room = 1, portals = 0;
    float half_x = 0.0f, half_y = 0.0f, room_span = 0.0f;
    float front_z(unsigned room) const { return 9.0f + float(room) * (room_span + 3.0f); }
    float wall_z(unsigned boundary) const { return front_z(boundary) + room_span + 1.5f; }
    // Room 0's bounds run back behind the eye. The fixture's camera has always stood at the
    // origin with the level ahead of it, so a room that starts at its first cube would leave
    // the camera unzoned on every row and every row would price the "unzoned keeps everything"
    // escape hatch instead of the pass.
    float bounds_min_z(unsigned room) const { return room ? wall_z(room - 1) : -1.0f; }
    float bounds_max_z(unsigned room) const { return room + 1u < rooms ? wall_z(room) : front_z(room) + room_span + 1.5f; }
    // A boundary is a door when its index is below the portal count; every other boundary is a
    // wall with a door-shaped opening in it.
    bool open(unsigned boundary) const { return boundary < portals; }
    unsigned closed_walls() const { return rooms - 1u - portals; }
    void build(unsigned cubes, unsigned room_count, unsigned groups, unsigned portal_count) {
        rooms = room_count;
        portals = portal_count;
        per_room = cubes / room_count;
        side = unsigned(grid_side(per_room));
        layers = (per_room + side * side - 1) / (side * side);
        groups_per_room = groups / room_count;
        // The cross-section is the outer cube faces, exactly as the single-grid fixture has them.
        half_x = float(side - 1) * .5f * 1.6f + .55f;
        half_y = half_x;
        room_span = float(layers - 1) * 2.0f;
    }
    unsigned room_of_group(unsigned group) const { return group / groups_per_room; }
    // The boundary wall with the next room belongs to this room, so skipping a room takes its
    // own far wall with it while the wall that hides it stays with the room in front of it.
    bool wall_after_group(unsigned group) const {
        return (group + 1u) % groups_per_room == 0u && (group + 1u) / groups_per_room < rooms
               && !open((group + 1u) / groups_per_room - 1u);
    }
};

// The zone graph and the per-frame pass a scene would run, priced against the same arithmetic
// the real thing would use. Fixed-size arrays throughout: the pass allocates nothing, which is
// the scene's own rule for its render path. Rooms form a chain, so boundary i joins room i and
// room i + 1 and a room's only boundaries are i-1 behind it and i in front of it - no adjacency
// list is needed to walk the graph.
struct ZoneGraph {
    unsigned rooms = 1;
    float low[max_rooms][3]{};
    float high[max_rooms][3]{};
    // One entry per boundary: the plane it sits in, the opening's extent, and whether it is a
    // wall (closed to the fill) or a door.
    float boundary_z[max_rooms]{};
    float boundary_half_x = 0.0f, boundary_bottom = 0.0f, boundary_top = 0.0f;
    bool closed[max_rooms]{};
    unsigned wall_count = 0;
    // Bounds outside the view are pruned once per frame by an AABB test and reused by the walk,
    // so it is scratch state the pass writes: visible_zones is not const for that reason.
    bool zone_in_view[max_rooms]{};
    unsigned zone_for(const sdk::Vec3D& point) const {
        for (unsigned room = 0; room < rooms; ++room)
            if (point.x >= low[room][0] && point.x <= high[room][0]
                && point.y >= low[room][1] && point.y <= high[room][1]
                && point.z >= low[room][2] && point.z <= high[room][2])
                return room;
        // No room contains the camera. The plan's rule is that unzoned content stays visible,
        // which the caller reads as "keep everything"; pricing that row would measure nothing.
        return max_rooms;
    }
    // Portal opening as a testable box: thin in z, so a slab half a world unit either side.
    bool portal_in_view(const sdk::Frustum3D& frustum, unsigned boundary) const {
        const float z = boundary_z[boundary];
        return frustum.intersects_box({-boundary_half_x, boundary_bottom, z - .5f},
                                      {boundary_half_x, boundary_top, z + .5f});
    }
    // The pass: locate the camera's room, then walk outward through boundaries that are open,
    // still in view, and lead to a room still in view. queue is caller-owned and reused per
    // frame. Returns the mask of rooms to submit; ~0 means the camera is unzoned.
    uint64_t visible_zones(const sdk::Frustum3D& frustum, const sdk::Vec3D& eye, unsigned queue[max_rooms]) {
        const unsigned start = zone_for(eye);
        if (start >= rooms) return ~0ull;
        for (unsigned room = 0; room < rooms; ++room)
            zone_in_view[room] = frustum.intersects_box(
                {low[room][0], low[room][1], low[room][2]},
                {high[room][0], high[room][1], high[room][2]});
        uint64_t mask = 1ull << start;
        unsigned head = 0, tail = 0;
        queue[tail++] = start;
        while (head < tail) {
            const unsigned room = queue[head++];
            // Boundary room joins room and room+1; boundary room-1 joins room-1 and room.
            for (unsigned side = 0; side < 2; ++side) {
                const unsigned boundary = side ? room : room - 1u;
                if (room == 0u && side == 0u) continue;
                if (room + 1u >= rooms && side == 1u) continue;
                if (closed[boundary]) continue;
                const unsigned other = side ? room + 1u : room - 1u;
                if (mask & (1ull << other)) continue;
                if (!zone_in_view[other] || !portal_in_view(frustum, boundary)) continue;
                mask |= 1ull << other;
                queue[tail++] = other;
            }
        }
        return mask;
    }
};

struct Geometry {
    std::array<sdk::Vertex3D, max_cubes * 24> vertices{};
    std::array<uint32_t, max_cubes * 36> indices{};
    // A different colour on each corner of every cube face, so each face is a gradient.
    std::array<sdk::Color3D, max_cubes * 24> colors{};
    // One cubic grid for the whole level (every measurement taken before --rooms).
    void generate(unsigned cubes) {
        constexpr float q = .55f;
        constexpr sdk::Vertex3D faces[6][4] = {
            {{{-q,-q,-q},{0,0,-1},0,1},{{-q,q,-q},{0,0,-1},0,0},{{q,q,-q},{0,0,-1},1,0},{{q,-q,-q},{0,0,-1},1,1}},
            {{{-q,-q,q},{-1,0,0},0,1},{{-q,q,q},{-1,0,0},0,0},{{-q,q,-q},{-1,0,0},1,0},{{-q,-q,-q},{-1,0,0},1,1}},
            {{{q,-q,-q},{1,0,0},0,1},{{q,q,-q},{1,0,0},0,0},{{q,q,q},{1,0,0},1,0},{{q,-q,q},{1,0,0},1,1}},
            {{{q,-q,q},{0,0,1},0,1},{{q,q,q},{0,0,1},0,0},{{-q,q,q},{0,0,1},1,0},{{-q,-q,q},{0,0,1},1,1}},
            {{{-q,q,-q},{0,1,0},0,1},{{-q,q,q},{0,1,0},0,0},{{q,q,q},{0,1,0},1,0},{{q,q,-q},{0,1,0},1,1}},
            {{{-q,-q,q},{0,-1,0},0,1},{{-q,-q,-q},{0,-1,0},0,0},{{q,-q,-q},{0,-1,0},1,0},{{q,-q,q},{0,-1,0},1,1}}
        };
        constexpr unsigned triangle_indices[]{0,1,2,0,2,3};
        const int side = grid_side(cubes);
        for (unsigned cube = 0; cube < cubes; ++cube) {
            const float x = (int(cube % side) - (side - 1) * .5f) * 1.6f;
            const float y = (int(cube / side % side) - (side - 1) * .5f) * 1.6f;
            const float z = 9 + int(cube / (side * side)) * 2.0f;
            for (unsigned face = 0; face < 6; ++face) {
                const unsigned base = cube * 24 + face * 4;
                for (unsigned vertex = 0; vertex < 4; ++vertex) {
                    auto value = faces[face][vertex];
                    value.position.x += x;
                    value.position.y += y;
                    value.position.z += z;
                    vertices[base + vertex] = value;
                    constexpr sdk::Color3D corner_colors[4]{{255,64,32},{32,255,64},{64,32,255},{255,255,255}};
                    colors[base + vertex] = corner_colors[vertex];
                }
                for (unsigned index = 0; index < 6; ++index)
                    indices[cube * 36 + face * 6 + index] = base + triangle_indices[index];
            }
        }
    }
    // The same cubes and the same face/colour construction, laid out as rooms instead of one
    // grid: each room reuses the small cubic grid, so per-room density matches the single-grid
    // fixture at that cube count rather than thinning out.
    void generate_rooms(const RoomLayout& layout, unsigned cubes) {
        constexpr float q = .55f;
        constexpr sdk::Vertex3D faces[6][4] = {
            {{{-q,-q,-q},{0,0,-1},0,1},{{-q,q,-q},{0,0,-1},0,0},{{q,q,-q},{0,0,-1},1,0},{{q,-q,-q},{0,0,-1},1,1}},
            {{{-q,-q,q},{-1,0,0},0,1},{{-q,q,q},{-1,0,0},0,0},{{-q,q,-q},{-1,0,0},1,0},{{-q,-q,-q},{-1,0,0},1,1}},
            {{{q,-q,-q},{1,0,0},0,1},{{q,q,-q},{1,0,0},0,0},{{q,q,q},{1,0,0},1,0},{{q,-q,q},{1,0,0},1,1}},
            {{{q,-q,q},{0,0,1},0,1},{{q,q,q},{0,0,1},0,0},{{-q,q,q},{0,0,1},1,0},{{-q,-q,q},{0,0,1},1,1}},
            {{{-q,q,-q},{0,1,0},0,1},{{-q,q,q},{0,1,0},0,0},{{q,q,q},{0,1,0},1,0},{{q,q,-q},{0,1,0},1,1}},
            {{{-q,-q,q},{0,-1,0},0,1},{{-q,-q,-q},{0,-1,0},0,0},{{q,-q,-q},{0,-1,0},1,0},{{q,-q,q},{0,-1,0},1,1}}
        };
        constexpr unsigned triangle_indices[]{0,1,2,0,2,3};
        constexpr sdk::Color3D corner_colors[4]{{255,64,32},{32,255,64},{64,32,255},{255,255,255}};
        for (unsigned cube = 0; cube < cubes; ++cube) {
            const unsigned room = cube / layout.per_room;
            const unsigned index_in_room = cube % layout.per_room;
            const float x = (float(int(index_in_room % layout.side)) - float(layout.side - 1) * .5f) * 1.6f;
            const float y = (float(int(index_in_room / layout.side % layout.side))
                             - float(layout.side - 1) * .5f) * 1.6f;
            const float z = layout.front_z(room) + float(index_in_room / (layout.side * layout.side)) * 2.0f;
            for (unsigned face = 0; face < 6; ++face) {
                const unsigned base = cube * 24 + face * 4;
                for (unsigned vertex = 0; vertex < 4; ++vertex) {
                    auto value = faces[face][vertex];
                    value.position.x += x;
                    value.position.y += y;
                    value.position.z += z;
                    vertices[base + vertex] = value;
                    colors[base + vertex] = corner_colors[vertex];
                }
                for (unsigned index = 0; index < 6; ++index)
                    indices[cube * 36 + face * 6 + index] = base + triangle_indices[index];
            }
        }
    }
};

struct Frame {
    static constexpr size_t guard = 32, padding = 16, stride = width * 2 + padding;
    alignas(16) std::array<uint8_t, guard * 2 + stride * height> bytes{};
    blit::Surface surface;
    Frame() : surface(bytes.data() + guard, blit::PixelFormat::RGB565, blit::Size(width, height)) {
        bytes.fill(0xa5);
        surface.row_stride = static_cast<uint16_t>(stride);
    }
    void check_guards() const {
        for (size_t i = 0; i < guard; ++i)
            if (bytes[i] != 0xa5 || bytes[bytes.size() - 1 - i] != 0xa5)
                fail("surface guard overwritten");
        for (unsigned y = 0; y < height; ++y)
            for (size_t i = width * 2; i < stride; ++i)
                if (bytes[guard + y * stride + i] != 0xa5)
                    fail("surface row padding overwritten");
    }
    uint64_t checksum() const {
        uint64_t hash = 14695981039346656037ull;
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width * 2; ++x)
                hash = (hash ^ bytes[guard + y * stride + x]) * 1099511628211ull;
        return hash;
    }
    void capture(const char* prefix) const {
        const std::string path = std::string(prefix) + ".ppm";
        FILE* file = std::fopen(path.c_str(), "wb");
        if (!file) fail("cannot open capture");
        if (std::fprintf(file, "P6\n%u %u\n255\n", width, height) < 0)
            fail("cannot write capture header");
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                uint16_t pixel;
                std::memcpy(&pixel, bytes.data() + guard + y * stride + x * 2, sizeof(pixel));
                // SDK RGB565 stores red low and blue high, not canonical RGB565.
                const uint8_t rgb[]{uint8_t((pixel & 31) * 255 / 31),
                                    uint8_t(((pixel >> 5) & 63) * 255 / 63),
                                    uint8_t((pixel >> 11) * 255 / 31)};
                if (std::fwrite(rgb, 1, sizeof(rgb), file) != sizeof(rgb))
                    fail("cannot write capture pixels");
            }
        }
        if (std::fclose(file)) fail("cannot close capture");
    }
};

#if defined(_WIN32)
constexpr const char* process_cpu_clock = "GetProcessTimes";
uint64_t process_cpu_ns() {
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        fail("process CPU clock unavailable");
    const uint64_t kernel_ticks = (uint64_t(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
    const uint64_t user_ticks = (uint64_t(user.dwHighDateTime) << 32) | user.dwLowDateTime;
    return (kernel_ticks + user_ticks) * 100;
}
#else
constexpr const char* process_cpu_clock = "CLOCK_PROCESS_CPUTIME_ID";
uint64_t process_cpu_ns() {
    timespec value{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &value)) fail("process CPU clock unavailable");
    return uint64_t(value.tv_sec) * 1000000000ull + uint64_t(value.tv_nsec);
}
#endif

struct Samples {
    std::array<double, max_frames> values{};
    void print(const char* prefix, unsigned count) {
        std::sort(values.begin(), values.begin() + count);
        const double median = (values[(count - 1) / 2] + values[count / 2]) * .5;
        // Nearest rank, including for very short runs; no interpolated tail claims.
        const auto rank = [&](unsigned percentile) { return values[(count * percentile + 99) / 100 - 1]; };
        std::printf(" %s_min_us=%.3f %s_median_us=%.3f %s_p95_us=%.3f %s_p99_us=%.3f %s_max_us=%.3f",
                    prefix, values[0], prefix, median, prefix, rank(95), prefix, rank(99), prefix, values[count - 1]);
    }
};
}

int main(int argc, char** argv) {
    const auto args = arguments(argc, argv);
    if (sdk::Renderer3D::render_width() != width || sdk::Renderer3D::render_height() != height)
        fail("benchmark configuration differs from renderer");
    static Geometry geometry;
    static RoomLayout layout;
    static ZoneGraph graph;
    static Frame frame;
    // The imported-model fixture uses the same loader a running scene uses:
    // ProjectAssets::mesh3d() parses the descriptor, validates vertices, normals and
    // indices, and resolves each primitive's material and texture. Nothing here
    // re-implements that validation.
    PlacedAsset placed;
    if (args.mesh_name) {
#if BLIT3D_BENCH_MESH
        std::shared_ptr<sdk::ProjectAssets> assets;
        try {
            assets = std::make_shared<sdk::ProjectAssets>(args.mesh_root);
            placed.mesh = assets->mesh3d(args.mesh_name);
        } catch (const sdk::ProjectAssetError& failure) {
            std::fprintf(stderr, "renderer_bench: %s: %s\n", failure.path.c_str(), failure.what());
            return 1;
        }
        if (!placed.mesh || placed.mesh->primitives.empty()) fail("loaded mesh has no primitives");
        placed.fit();
#else
        fail("--mesh needs an SDK build that provides the asset loader (use tools/three-d-checks)");
#endif
    } else {
        if (args.rooms)
            layout.build(args.cubes, args.rooms, args.meshes, unsigned(args.portals));
        if (layout.rooms > 1)
            geometry.generate_rooms(layout, args.cubes);
        else
            geometry.generate(args.cubes);
    }
    // The same checker pattern at any power-of-two size: UVs are fixed by the geometry, so
    // a larger texture means more texels per screen pixel, which is the oversized-asset
    // case the guides warn about. Four screen pixels per texel at every size, so the
    // pattern stays legible rather than aliasing away.
    std::vector<uint16_t> checker(size_t(args.texture_size) * args.texture_size);
    for (unsigned y = 0; y < args.texture_size; ++y) {
        for (unsigned x = 0; x < args.texture_size; ++x) {
            const uint16_t rgb565 = ((x / 4 + y / 4) & 1) ? 0x04dd : 0xfca4;
            checker[size_t(y) * args.texture_size + x] =
                uint16_t(((rgb565 & 31) << 11) | (rgb565 & 0x7e0) | (rgb565 >> 11));
        }
    }
    // A loaded model supplies one mesh per primitive, reused by every placed copy;
    // a copy adds one instance per primitive, exactly as a scene does.
#if BLIT3D_BENCH_MESH
    const unsigned primitives = placed.mesh ? unsigned(placed.mesh->primitives.size()) : 1u;
#else
    const unsigned primitives = 1u;
#endif
#if BLIT3D_BENCH_MESH
    const unsigned copies = placed.mesh ? primitives * args.cubes : 1u;
    // Renderer3D rejects any capacity above 4096, so a model with many primitives
    // cannot be repeated up to 512 times. Fail with the real limit instead of
    // reporting a silently reduced placement count.
    if (copies > 4096u)
        fail("--mesh: primitives x copies must stay within the renderer's 4096 instance limit; lower --cubes");
#else
    const unsigned copies = 1u;
#endif
    // The procedural fixture's submission count is the variable --meshes controls, so the
    // renderer's capacity has to cover it; --meshes only ever splits one mesh, so the
    // texture count stays one.
    // Wall geometry is shared by every closed boundary: all rooms are the same size, so one mesh
    // serves the whole chain and each wall is a translated instance, the way an authored level's
    // rooms would share wall meshes. Computed after the layout exists.
    const unsigned wall_mesh = layout.closed_walls() ? 1u : 0u;
    const unsigned procedural_submissions = args.meshes + layout.closed_walls();
    // --occluder adds one mesh and one instance of its own, so capacity has to cover it.
    const unsigned plate = args.occluder_z ? 1u : 0u;
    // --ropes adds one shared mesh plus one instance per segment, exactly as the scene runtime
    // does (one GpuMesh per rope, one Instance3D per segment), so both budgets have to cover it.
    const unsigned rope_mesh = args.ropes ? 1u : 0u;
    const unsigned level_submissions = procedural_submissions + plate + args.ropes;
    const unsigned live = copies > level_submissions ? copies : level_submissions;
    // Capacity has to cover the live geometry; --capacity only ever adds empty slots.
    if (args.capacity && args.capacity < live)
        fail("--capacity must be at least the instances this run places");
    sdk::Config3D config;
    config.max_meshes = uint16_t(primitives > level_submissions + rope_mesh + wall_mesh
        ? primitives : level_submissions + rope_mesh + wall_mesh);
    config.max_textures = uint16_t(primitives);
    config.max_instances = uint16_t(args.capacity ? args.capacity : live);
    config.max_billboards = uint16_t(args.billboards > 1 ? args.billboards : 1);
    config.resource_budget_bytes = 4 * 1024 * 1024;
    config.clear_color = {16,25,45};
    sdk::Error3D error = sdk::Error3D::None;
    auto renderer = sdk::Renderer3D::create(config, error);
    require(bool(renderer), error);
    // Every handle the fixture places, in placement order, for --render-list, with the
    // mesh faces each one contributes so an omitted prefix can report the triangle count
    // that actually reached the renderer.
    std::vector<sdk::Instance3D> placed_instances;
    std::vector<unsigned> instance_triangles;
    // Which zone each placed submission belongs to, so the measured pass can drop a whole
    // contiguous slice of the list rather than search it. max_rooms means unzoned: kept on
    // every frame, which is the plan's rule for content with no zone.
    std::vector<unsigned> instance_zone;
    // The options each instance was placed with, so --sync replays exactly what
    // placement set rather than a struct that happens to differ for some instances.
    std::vector<sdk::MeshRenderOptions3D> placed_options;
    std::vector<sdk::Billboard3D> placed_billboards;
    // Textures --animate-texture re-uploads before each timed frame, with the source
    // pixels update_texture reads from. Distinct GPU handles only: a scene re-uploads the
    // texture whose pixels changed, not one entry per primitive that samples it.
    struct UpdatableTexture {
        sdk::Texture3D handle;
        sdk::Texture3DView view;
    };
    std::vector<UpdatableTexture> updatable_textures;
    sdk::MeshRenderOptions3D options;
    options.lighting = args.unlit ? sdk::LightingMode3D::Unlit
                   : args.flat ? sdk::LightingMode3D::Flat : sdk::LightingMode3D::Gouraud;
    options.texture_mapping = args.affine ? sdk::TextureMapping3D::Affine
                                          : sdk::TextureMapping3D::Perspective;
    options.double_sided = !args.single_sided;
    options.filter = args.pixel_art ? sdk::TextureFilter3D::PixelArt : sdk::TextureFilter3D::Nearest;
    // One opaque quad across the view. Half-extent 60 at any allowed distance subtends far
    // past the field of view, so the plate covers the frame for the whole moving-camera path
    // instead of merely narrowing it. Normals face the camera; two triangles, no texture.
    // Placed before the level so every --draw prefix keeps the plate: the comparison is
    // always "the same plate, with or without the geometry behind it".
    if (args.occluder_z) {
        const float half = 60.0f;
        const float z = float(args.occluder_z);
        const sdk::Vertex3D plate[4]{
            {{-half, -half, z}, {0, 0, -1}, 0, 1},
            {{-half,  half, z}, {0, 0, -1}, 0, 0},
            {{ half,  half, z}, {0, 0, -1}, 1, 0},
            {{ half, -half, z}, {0, 0, -1}, 1, 1}};
        const uint32_t plate_indices[6]{0, 1, 2, 0, 2, 3};
        const auto plate_mesh = renderer->create_mesh({plate, 4, plate_indices, 6, nullptr}, error);
        require(bool(plate_mesh), error);
        const auto plate_instance = renderer->create_instance(plate_mesh, sdk::Texture3D{}, error);
        require(bool(plate_instance), error);
        require(renderer->set_render_options(plate_instance, options, error), error);
        placed_instances.push_back(plate_instance);
        instance_triangles.push_back(2u);
        placed_options.push_back(options);
        instance_zone.push_back(max_rooms);
    }
#if BLIT3D_BENCH_MESH
    if (placed.mesh) {
        std::vector<sdk::Mesh3D> models;
        std::vector<sdk::Texture3D> textures;
        // One GPU texture per distinct loaded texture, as the scene runtime does:
        // primitives that share a material texture must share one handle.
        std::vector<const sdk::TextureAsset3D*> uploaded;
        std::vector<sdk::Texture3D> uploaded_handles;
        for (const auto& primitive : placed.mesh->primitives) {
            const auto model = renderer->create_mesh(
                {placed.mesh->vertices.data(), placed.mesh->vertices.size(),
                 primitive.indices.data(), primitive.indices.size(),
                 args.vertex_colors && !placed.mesh->colors.empty() ? placed.mesh->colors.data() : nullptr},
                error);
            require(bool(model), error);
            models.push_back(model);
            // Authored material first; --untextured drops the texture and is how the
            // Smooth (untextured) raster path is measured for a real model.
            const auto texture_asset = args.textured && primitive.material ? primitive.material->texture : nullptr;
            if (!texture_asset) {
                textures.push_back({});
                continue;
            }
            const auto reused = std::find(uploaded.begin(), uploaded.end(), texture_asset.get());
            if (reused != uploaded.end()) {
                textures.push_back(uploaded_handles[size_t(reused - uploaded.begin())]);
                continue;
            }
            const sdk::Texture3DView view{texture_asset->pixels.data(), texture_asset->width, texture_asset->height,
                texture_asset->alpha.empty() ? nullptr : texture_asset->alpha.data()};
            const auto gpu_texture = renderer->create_texture(view, error);
            require(bool(gpu_texture), error);
            uploaded.push_back(texture_asset.get());
            uploaded_handles.push_back(gpu_texture);
            textures.push_back(gpu_texture);
            updatable_textures.push_back({gpu_texture, view});
        }
        // Each copy occupies the same grid cell a cube would, keeping the two
        // fixtures directly comparable at the same --cubes setting.
        const int side = grid_side(args.cubes);
        for (unsigned copy = 0; copy < args.cubes; ++copy) {
            const float x = (int(copy % side) - (side - 1) * .5f) * 1.6f;
            const float y = (int(copy / side % side) - (side - 1) * .5f) * 1.6f;
            const float z = 9 + int(copy / (side * side)) * 2.0f;
            for (unsigned index = 0; index < primitives; ++index) {
                const auto instance = renderer->create_instance(models[index], textures[index], error);
                require(bool(instance), error);
                placed_instances.push_back(instance);
                instance_triangles.push_back(
                    unsigned(placed.mesh->primitives[index].indices.size()) / 3u);
                const auto& material = placed.mesh->primitives[index].material;
                const sdk::Color3D tint = material ? material->color : sdk::Color3D{255, 255, 255};
                require(renderer->set_material(instance, textures[index], tint, error), error);
                require(renderer->set_render_options(instance, options, error), error);
                require(renderer->set_cast_shadows(instance, args.shadows, error), error);
                placed_options.push_back(options);
                // Uniform scale about the model's AABB centre, folded into position:
                // position + scale * vertex == cell + scale * (vertex - centre).
                sdk::Transform3DValue transform;
                transform.position = {x - placed.origin.x * placed.scale,
                                      y - placed.origin.y * placed.scale,
                                      z - placed.origin.z * placed.scale};
                transform.scale = {placed.scale, placed.scale, placed.scale};
                require(renderer->set_transform(instance, transform, error), error);
            }
        }
    }
    else
#endif
    {
        const auto texture = renderer->create_texture(
            {checker.data(), uint16_t(args.texture_size), uint16_t(args.texture_size)}, error);
        require(bool(texture), error);
        updatable_textures.push_back({texture, {checker.data(), uint16_t(args.texture_size),
                                               uint16_t(args.texture_size)}});
        // Billboards on the same grid cells as the cubes, one per cell in cube order, so a
        // ladder over --billboards changes only how many sprites are submitted, at fixed world
        // positions and fixed coverage. pivot_y 0 stands each quad on its cell floor.
        for (unsigned index = 0; index < args.billboards; ++index) {
            const auto billboard = renderer->create_billboard(texture, error);
            require(bool(billboard), error);
            const int side = grid_side(args.cubes);
            const float x = (int(index % side) - (side - 1) * .5f) * 1.6f;
            const float y = (int(index / side % side) - (side - 1) * .5f) * 1.6f;
            const float z = 9 + int(index / (side * side)) * 2.0f;
            sdk::Transform3DValue pose;
            pose.position = {x, y - .5f * float(args.billboard_size), z};
            sdk::Billboard3DValue value;
            value.width = float(args.billboard_size);
            value.height = float(args.billboard_size);
            value.pivot_y = 0.0f;
            value.color = {255, 255, 255};
            value.mode = sdk::BillboardMode3D(args.billboard_mode);
            value.blend = sdk::BillboardBlend3D(args.billboard_blend);
            value.lit = args.billboard_lit;
            value.filter = options.filter;
            // Invisible billboards stay in the list handed to the renderer, which is what a
            // scene does with a hidden sprite: the slot is still walked and the value still
            // validated, only the corner work and the pixels are skipped.
            value.visible = index >= args.billboard_hidden;
            require(renderer->set_billboard(billboard, sdk::affine3d(pose), value, error), error);
            placed_billboards.push_back(billboard);
        }
        // Rope segments: the shipped hexagonal prism from scene_3d.cpp:648-684 (12 side
        // vertices plus two 6-fan caps, 24 triangles), one instance per segment, on the same
        // grid cells as the cubes and billboards in cube order, offset 0.6 towards the camera
        // so a segment hangs in front of its cube instead of inside it. A ladder over the
        // segment count then changes nothing else. The scene builds one mesh per rope and
        // shares it across the segments (scene_3d.cpp:1243-1252), so one GPU mesh serves the
        // whole ladder. Segment length is the shipped default rope's: Rope3D spans 2 units
        // with segments=16, so 0.125 long, and radius comes in hundredths of a world unit
        // because Rope3D::radius defaults to .04. --rope-single applies the render options the
        // scene path never applies to segments.
        if (args.ropes) {
            const unsigned rope_side = 12;
            const unsigned rope_cap = 7;
            sdk::Vertex3D rope_vertices[rope_side + 2 * rope_cap];
            for (unsigned side = 0; side < 6; ++side) {
                const float angle = 6.283185307179586f * float(side) / 6.0f;
                const float x = std::cos(angle), z = std::sin(angle);
                rope_vertices[side * 2] = {{x, 0, z}, {x, 0, z}, float(side) / 6.0f, 0.0f};
                rope_vertices[side * 2 + 1] = {{x, 1, z}, {x, 0, z}, float(side) / 6.0f, 1.0f};
            }
            std::vector<uint32_t> rope_indices;
            for (unsigned side = 0; side < 6; ++side) {
                const unsigned next = (side + 1) % 6;
                rope_indices.insert(rope_indices.end(),
                    {side * 2, side * 2 + 1, next * 2, side * 2 + 1, next * 2 + 1, side * 2});
            }
            for (unsigned cap = 0; cap < 2; ++cap) {
                const unsigned center = rope_side + cap * rope_cap;
                const float height = cap ? 1.0f : 0.0f;
                const float normal = cap ? 1.0f : -1.0f;
                rope_vertices[center] = {{0, height, 0}, {0, normal, 0}, 0.5f, 0.5f};
                for (unsigned side = 0; side < 6; ++side) {
                    const float angle = 6.283185307179586f * float(side) / 6.0f;
                    const float x = std::cos(angle), z = std::sin(angle);
                    rope_vertices[center + 1 + side] = {{x, height, z}, {0, normal, 0},
                        (x + 1.0f) * .5f, (z + 1.0f) * .5f};
                }
                for (unsigned side = 0; side < 6; ++side) {
                    const unsigned a = center + 1 + side, b = center + 1 + (side + 1) % 6;
                    if (cap) rope_indices.insert(rope_indices.end(), {center, b, a});
                    else rope_indices.insert(rope_indices.end(), {center, a, b});
                }
            }
            const auto rope_mesh = renderer->create_mesh(
                {rope_vertices, rope_side + 2 * rope_cap, rope_indices.data(),
                 unsigned(rope_indices.size()), nullptr}, error);
            require(bool(rope_mesh), error);
            // Deliberately NOT built from the run's options: this is what a shipped rope is
            // drawn with whatever the level is set to - Rope3D's own defaults are Gouraud,
            // perspective and double-sided, which is the same struct as the renderer default.
            // --rope-single changes only the one field the rope could change, leaving every
            // other axis identical.
            sdk::MeshRenderOptions3D rope_options;
            const float rope_length = .125f;
            const float rope_radius = float(args.rope_radius) * .01f;
            for (unsigned segment = 0; segment < args.ropes; ++segment) {
                const auto instance = renderer->create_instance(rope_mesh, sdk::Texture3D{}, error);
                require(bool(instance), error);
                const int side = grid_side(args.cubes);
                const float x = (int(segment % side) - (side - 1) * .5f) * 1.6f;
                const float y = (int(segment / side % side) - (side - 1) * .5f) * 1.6f;
                const float z = 9 + int(segment / (side * side)) * 2.0f - .6f;
                // The scene's per-segment transform scales the unit prism by radius about the
                // segment axis and moves it to the node position (scene_3d.cpp:1572-1575); the
                // axis here is y, the same construction with the rope hanging rather than
                // spanning, so radius is x/z scale and length is y scale.
                sdk::Transform3DValue pose;
                pose.position = {x, y, z};
                pose.scale = {rope_radius, rope_length, rope_radius};
                require(renderer->set_transform(instance, pose, error), error);
                // Exactly the scene's per-segment work minus the physics read: instance,
                // untextured material of the scene's rope colour, transform.
                const sdk::Color3D rope_color{165, 115, 65};
                require(renderer->set_material(instance, sdk::Texture3D{}, rope_color, error), error);
                if (args.rope_single) {
                    rope_options.double_sided = false;
                    require(renderer->set_render_options(instance, rope_options, error), error);
                    placed_options.push_back(rope_options);
                } else if (args.rope_match) {
                    require(renderer->set_render_options(instance, options, error), error);
                    placed_options.push_back(options);
                } else {
                    // No call at all, which leaves the instance on create_instance's
                    // options; recorded so a --sync replay can repeat the same thing.
                    placed_options.push_back({});
                }
                placed_instances.push_back(instance);
                instance_triangles.push_back(24u);
                instance_zone.push_back(max_rooms);
            }
        }
        // One mesh holding every cube (the default, and every earlier measurement), or the
        // same cubes cut into args.meshes meshes with one instance each. Cube positions are
        // baked into the vertices, so the instance transform stays identity and the cubes
        // occupy exactly the same world cells either way: total triangles, coverage and
        // pixel area are fixed, and only the submission count changes.
        //
        // Splitting is not pixel-neutral, and that is a finding rather than a bug:
        // create_mesh quantises positions to int16 against each mesh's own extent, so a
        // mesh holding a whole level quantises coarsely while a mesh holding one cube is
        // far finer. The index buffers are rebuilt per group with remapped indices because
        // indices are mesh-local.
        // Boundary walls, shared by every closed boundary: all rooms are the same size, so one
        // mesh serves the whole chain and each wall is a translated instance, the way an authored
        // level's rooms would share wall meshes. A closed boundary is a solid rect across the
        // room's whole cross-section - the opening belongs to the boundaries that ARE portals,
        // which get no wall at all. That is what makes the arms comparable: a room the fill
        // cannot reach is behind solid wall, so skipping it must draw a byte-identical frame, and
        // a door-shaped hole would leak the room and turn the saving into a visual change. Each
        // wall sits inside its own room's slice, keeping a zone one contiguous run of submissions
        // as the plan's ZoneSlice bucketing needs; the wall that hides a room belongs to the room
        // in front of it, so skipping a room takes its own far wall with it.
        sdk::Mesh3D wall;
        if (wall_mesh) {
            const float hx = layout.half_x, hy = layout.half_y;
            const sdk::Vertex3D wall_vertices[4]{
                {{-hx, -hy, 0}, {0, 0, -1}, 0, 1}, {{-hx, hy, 0}, {0, 0, -1}, 0, 0},
                {{hx, hy, 0}, {0, 0, -1}, 1, 0}, {{hx, -hy, 0}, {0, 0, -1}, 1, 1}};
            const uint32_t wall_indices[6]{0, 1, 2, 0, 2, 3};
            wall = renderer->create_mesh({wall_vertices, 4, wall_indices, 6, nullptr}, error);
            require(bool(wall), error);
        }
        std::vector<uint32_t> group_indices;
        for (unsigned group = 0; group < args.meshes; ++group) {
            const unsigned lo = args.cubes * group / args.meshes;
            const unsigned hi = args.cubes * (group + 1) / args.meshes;
            const unsigned span = hi - lo;
            sdk::Mesh3D mesh;
            if (args.meshes == 1) {
                mesh = renderer->create_mesh({geometry.vertices.data(), args.cubes * 24u,
                                              geometry.indices.data(), args.cubes * 36u,
                                              args.vertex_colors ? geometry.colors.data() : nullptr}, error);
            } else {
                // Indices are mesh-local, so every index in the group's slice of the shared
                // buffer shifts down by the vertices the group does not carry.
                group_indices.resize(size_t(span) * 36u);
                for (unsigned index = 0; index < size_t(span) * 36u; ++index)
                    group_indices[index] = geometry.indices[size_t(lo) * 36u + index] - lo * 24u;
                mesh = renderer->create_mesh({geometry.vertices.data() + size_t(lo) * 24u, span * 24u,
                                              group_indices.data(), span * 36u,
                                              args.vertex_colors ? geometry.colors.data() + size_t(lo) * 24u
                                                                 : nullptr}, error);
            }
            require(bool(mesh), error);
            const auto instance = renderer->create_instance(mesh, args.textured ? texture : sdk::Texture3D{}, error);
            require(bool(instance), error);
            placed_instances.push_back(instance);
            instance_triangles.push_back(span * 12u);
            const bool options_set = renderer->set_render_options(instance, options, error);
            require(options_set, error);
            require(renderer->set_cast_shadows(instance, args.shadows, error), error);
            placed_options.push_back(options);
            // The level is one mesh per group, positions baked in the vertices, so a single
            // translation per instance moves the whole level and leaves the triangles,
            // quantisation and submission count untouched.
            if (args.shift_z && group >= args.shift_from) {
                sdk::Transform3DValue shifted;
                shifted.position = {0, 0, float(args.shift_z)};
                require(renderer->set_transform(instance, shifted, error), error);
            }
            instance_zone.push_back(args.rooms ? layout.room_of_group(group) : max_rooms);
            if (wall && layout.wall_after_group(group)) {
                const auto instance = renderer->create_instance(wall, sdk::Texture3D{}, error);
                require(bool(instance), error);
                sdk::Transform3DValue pose;
                pose.position = {0, 0, layout.wall_z(layout.room_of_group(group))};
                require(renderer->set_transform(instance, pose, error), error);
                require(renderer->set_material(instance, sdk::Texture3D{}, {110, 104, 96}, error), error);
                require(renderer->set_render_options(instance, options, error), error);
                placed_instances.push_back(instance);
                instance_triangles.push_back(2u);
                placed_options.push_back(options);
                instance_zone.push_back(layout.room_of_group(group));
            }
        }
        // The zone graph the measured pass walks. Bounds are the rooms' own volumes, wall to
        // wall, so the fill's "which room is the camera in" step matches the geometry.
        graph.rooms = layout.rooms;
        // A portal's aperture is the whole cross-section, because a boundary that is a portal has
        // no wall in it at all.
        graph.boundary_half_x = layout.half_x;
        graph.boundary_bottom = -layout.half_y;
        graph.boundary_top = layout.half_y;
        for (unsigned room = 0; room < layout.rooms; ++room) {
            graph.low[room][0] = -layout.half_x;
            graph.low[room][1] = -layout.half_y;
            graph.low[room][2] = layout.bounds_min_z(room);
            graph.high[room][0] = layout.half_x;
            graph.high[room][1] = layout.half_y;
            graph.high[room][2] = layout.bounds_max_z(room);
        }
        for (unsigned boundary = 0; boundary + 1u < layout.rooms; ++boundary) {
            graph.boundary_z[boundary] = layout.wall_z(boundary);
            graph.closed[boundary] = !layout.open(boundary);
            if (graph.closed[boundary]) ++graph.wall_count;
        }
    }
    // The default {0,0,1} light is what every earlier measurement used, so leaving it
    // in place keeps all existing reference frames valid. --sun/--shadows swap in a
    // normalised down-and-across direction, which is what the shipped ground-shadow
    // path needs (an upward or parallel directional light produces no shadow).
    // Unit length (sum of squares 1.0000), pointing down and slightly across, so the
    // shadow it casts falls on the receiver rather than running off along it.
    constexpr sdk::Vec3D sun_direction{0.356382f, -0.896046f, 0.264741f};
    const sdk::Vec3D light_direction = args.sun ? sun_direction : sdk::Vec3D{0,0,1};
    const bool light_set = renderer->set_directional_light(light_direction, {255,255,255}, .8f, error);
    require(light_set, error);
    if (args.round_shadows) {
        sdk::RoundShadow3DValue round[32];
        const int side = grid_side(args.cubes);
        for (unsigned index = 0; index < args.round_shadows; ++index) {
            round[index].position = {(int(index % side) - (side - 1) * .5f) * 1.6f, (int(index / side % side) - (side - 1) * .5f) * 1.6f,
                                     args.occluder_z ? float(args.occluder_z) : 8.45f + int(index / (side * side)) * 2.0f};
            round[index].normal = {0, 0, -1};
            round[index].radius = args.round_shadow_radius * .1f;
        }
        require(renderer->set_round_shadows(round, args.round_shadows, error), error);
    }
    if (args.shadows) {
        // A ground the copies appear to stand on, not an arbitrary distance below
        // them: too low and the projected shadow leaves the camera frustum entirely,
        // which would price nothing. Copies sit on a cubic grid of side
        // grid_side(cubes) at 1.6 spacing; the lowest point of any copy is no lower
        // than -((side-1)/2)*1.6 - 0.8, because models are fit to a longest axis of
        // 1.6 and procedural cubes span +/-0.55.
        const int side = grid_side(args.cubes);
        const float plane_y = -(float(side - 1) * .5f * 1.6f + 0.8f) - 0.05f;
        sdk::DirectionalShadow3DValue shadow;
        shadow.enabled = true;
        shadow.plane_y = plane_y;
        shadow.opacity = .3f;
        shadow.color = {0,0,0};
        const bool shadow_set = renderer->set_directional_shadows(shadow, error);
        require(shadow_set, error);
    }
    // Lights sit around the cube grid so their falloff covers real span area. Positions
    // are static, keeping the measured delta attributable to per-pixel lighting alone.
    for (unsigned slot = 0; slot < args.lights; ++slot) {
        const float angle = float(slot) * 1.5707963f;
        const bool point_set = renderer->set_point_light(uint8_t(slot),
            {std::sin(angle) * 4.0f, std::cos(angle) * 4.0f, 10.0f}, {255,255,255}, 8.0f, .9f, error);
        require(point_set, error);
    }

    const auto shine = [&](bool on) {
        for (unsigned slot = 0; slot < args.spot_lights; ++slot) {
            constexpr float aims[sdk::max_spot_lights3d][2] = {{-.25f, .2f}, {.25f, .2f}, {-.25f, -.2f}, {.25f, -.2f}};
            const float spread = args.large_spots ? .2f : 1.0f;
            sdk::SpotLight3DValue light;
            light.direction = {aims[slot][0] * spread, aims[slot][1] * spread, 1};
            light.color = {uint8_t(slot & 1 ? 180 : 255), 230, uint8_t(slot & 2 ? 180 : 255)};
            light.range = 30;
            light.angle = args.large_spots ? 60.0f : 20.0f;
            light.intensity = on ? .5f : 0;
            require(renderer->set_spot_light(uint8_t(slot), light, error), error);
        }
    };
    shine(true);

    std::array<sdk::Camera3DValue, max_frames> cameras{};
    // The whole room chain has to be inside the frustum. Left at the historic 40, the far
    // rooms would sit past the far plane and the renderer's existing frustum cull would
    // already decline them, which measures the far plane rather than the portal pass. The
    // wide value is a documented part of these rows, never a hidden extra lever.
    const float room_far = layout.rooms > 1
        ? std::max(40.0f, layout.bounds_max_z(layout.rooms - 1) + 2.0f) : 40.0f;
    for (unsigned i = 0; i < args.frames; ++i) {
        auto& camera = cameras[i];
        camera.position = {0,0,0};
        camera.target = {0,0,1};
        camera.far_plane = room_far;
        if (args.flat_camera) {
            camera.projection = sdk::Projection3D::Flat;
            camera.view_height = float(args.flat_camera);
        }
        if (args.moving_camera) {
            // Fixed frame-index path, independent of measured speed or frame count.
            const float phase = float(i) * .075f;
            camera.position = {std::sin(phase) * .75f, std::cos(phase) * .25f, 0};
            camera.target = {0,0,9};
        }
    }
    const bool camera_set = renderer->set_camera(cameras[0], error);
    require(camera_set, error);
    // render() walks every configured instance slot; render_scene() walks only the list it
    // is handed, which is the form GameScene3D uses (libs/game_scene/scene_3d.cpp).
    // --draw is an instance count. Cube and copy indices both rise with depth in this
    // fixture, so a prefix of the placement order is exactly "stop drawing the far part of
    // the level". With --meshes 1 the whole level is one instance and cannot be culled in
    // parts, which is why --draw is checked against what was actually placed.
    if (args.draw && args.ropes)
        fail("--draw and --ropes together are not measured: rope segments are placed before the "
             "level's instances, so a prefix would not be the far part of the level");
    if (args.draw && args.draw > placed_instances.size())
        fail("--draw cannot exceed the instances this run places (raise --meshes to cull a "
             "procedural level in parts)");
    const size_t drawn_instances = args.draw ? size_t(args.draw) : placed_instances.size();
    if (args.held > placed_instances.size()) fail("--held cannot exceed the instances this run places");
    for (unsigned i = 0; i < args.held; ++i) {
        placed_options[i].held_in_front = true;
        require(renderer->set_render_options(placed_instances[i], placed_options[i], error), error);
    }
    // Bytes pushed through update_texture per frame, reported so a cost can be attributed
    // to the copy rather than guessed at.
    size_t upload_bytes = 0;
    for (const auto& texture : updatable_textures)
        upload_bytes += size_t(texture.view.width) * texture.view.height * (texture.view.alpha ? 3u : 2u);
    const auto upload_textures = [&] {
        for (const auto& texture : updatable_textures)
            require(renderer->update_texture(texture.handle, texture.view, error), error);
    };
    // The reprojection prerequisite itself: allocating the depth buffer and asking the
    // renderer to fill it happens once, outside the timed loop, which is what a scene does
    // when it first leaves Off. The charge measured is the per-render copy.
    if (args.depth_capture)
        require(renderer->set_depth_capture(true, error), error);
    sdk::Environment3DValue surroundings;
    if (args.sky || args.fog_end || args.weather) {
        surroundings.sky.enabled = args.sky > 0;
        surroundings.sky.sun = {.3f, .4f, .866f};
        surroundings.sky.clouds = args.sky == 2 ? .5f : 0;
        surroundings.fog.enabled = args.fog_end > 0;
        surroundings.fog.start = float(args.fog_start);
        surroundings.fog.end = float(args.fog_end);
        surroundings.fog.color = surroundings.sky.enabled ? surroundings.sky.horizon : surroundings.fog.color;
        if (args.weather) {
            surroundings.weather.enabled = true;
            surroundings.weather.kind = std::strcmp(args.weather, "snow") ? sdk::WeatherKind3D::Rain : sdk::WeatherKind3D::Snow;
            surroundings.weather.amount = 1;
        }
        require(renderer->prepare_environment(error), error);
        require(renderer->set_environment(surroundings, error), error);
    }
    if (args.band_reuse)
        require(renderer->set_band_reuse(true, error), error);
    const size_t depth_bytes = args.depth_capture ? size_t(width) * height * 2u : 0u;
    // Billboards reach the renderer only through the explicit list entry point, so a run that
    // places any uses the list form rather than silently drawing none. This is what
    // GameScene3D calls. A room run uses it on every arm, including --visibility 0: the arms
    // must differ only in whether the pass runs, not in which entry point they measure, so the
    // control row has to be the same render_scene() call the acting arm uses.
    const bool list_form = args.render_list || args.billboards > 0 || args.rooms > 0;
    // Zones as contiguous submission ranges, which is what the plan's bucketing needs and what
    // makes skipping a room one memcpy instead of a test per submission. Built once here, from
    // the placement order, so no per-frame work pays for the layout.
    struct ZoneSlice { size_t offset, count; };
    std::vector<ZoneSlice> slices(graph.rooms);
    unsigned unzoned_offset = 0, unzoned_count = 0;
    if (layout.rooms > 1) {
        if (instance_zone.size() != placed_instances.size())
            fail("--rooms recorded a zone for a submission it did not place");
        size_t cursor = 0;
        for (unsigned room = 0; room < graph.rooms; ++room) {
            size_t end = cursor;
            while (end < instance_zone.size() && instance_zone[end] == room) ++end;
            if (end == cursor) fail("--rooms placed no submissions for a zone");
            slices[room] = {cursor, end - cursor};
            cursor = end;
        }
        // Anything left after the last zone is unzoned and stays on every frame.
        unzoned_offset = cursor;
        unzoned_count = unsigned(instance_zone.size() - cursor);
    }
    // The pass a scene would run: find the camera's zone, flood outward through boundaries that
    // are open and still in view, then hand render_scene() the slices on the mask.
    // --visibility 1 runs it and passes the full list anyway, so the row prices the mechanism
    // alone; --visibility 2 acts on the answer. The pass is timed on its own as well, because
    // arm 2's wall folds its cost together with its saving and only a separate timer can say
    // which is which. zone_list is reserved once: the measured interval allocates nothing.
    std::vector<sdk::Instance3D> zone_list;
    zone_list.reserve(placed_instances.size());
    unsigned zone_queue[max_rooms]{};
    size_t zone_submissions = 0;
    unsigned zone_triangles = 0, zones_visible = 0, zones_min = 0, zones_max = 0;
    size_t submissions_min = 0, submissions_max = 0;
    const auto zone_pass = [&](const sdk::Camera3DValue& camera) {
        if (layout.rooms <= 1 || args.visibility == 0) return;
        // The SDK's own culling primitive, so the recorded cost is the cost of the real call.
        const sdk::Frustum3D frustum(camera);
        const uint64_t mask = graph.visible_zones(frustum, camera.position, zone_queue);
        // Unzoned submissions (the occluder, ropes, anything with no zone) stay, exactly as the
        // plan specifies for content with no zone.
        zone_list.assign(placed_instances.begin() + unzoned_offset,
                        placed_instances.begin() + unzoned_offset + unzoned_count);
        unsigned triangles = 0;
        for (unsigned room = 0; room < graph.rooms; ++room) {
            if (!(mask & (1ull << room))) continue;
            const ZoneSlice& slice = slices[room];
            zone_list.insert(zone_list.end(), placed_instances.begin() + slice.offset,
                             placed_instances.begin() + slice.offset + slice.count);
            for (size_t i = slice.offset; i < slice.offset + slice.count; ++i)
                triangles += instance_triangles[i];
        }
        unsigned visible_zones = 0;
        for (unsigned room = 0; room < graph.rooms; ++room)
            if (mask & (1ull << room)) ++visible_zones;
        zone_submissions = zone_list.size();
        zone_triangles = triangles;
        zones_visible = visible_zones;
        if (!zones_min || visible_zones < zones_min) zones_min = visible_zones;
        if (visible_zones > zones_max) zones_max = visible_zones;
        if (!submissions_min || zone_submissions < submissions_min) submissions_min = zone_submissions;
        if (zone_submissions > submissions_max) submissions_max = zone_submissions;
    };
    const auto draw = [&](blit::Surface& target) {
        const bool filtered = layout.rooms > 1 && args.visibility == 2;
        return list_form
            ? renderer->render_scene(target,
                                     filtered ? zone_list.data() : placed_instances.data(),
                                     filtered ? zone_submissions : drawn_instances,
                                     placed_billboards.data(), placed_billboards.size(), error)
            : renderer->render(target, error);
    };
    // The re-apply sits inside the timed interval because the scene paid for it in its own
    // frame. Arm 1 hands back the struct placement used; arm 2 also flips vertex_colors and
    // the shadow flag, which only matters on a build whose renderer caches per-instance
    // options. Both flips are inert on this fixture (no colour stream, shadows off), so the
    // checksum proves all arms drew the same frame. The toggle alternates every call, so
    // arm 2 never lets a frame land back on the value the cache holds.
    bool sync_toggle = false;
    const auto sync_apply = [&] {
        if (args.sync == 0) return;
        if (args.sync == 2) sync_toggle = !sync_toggle;
        for (size_t i = 0; i < drawn_instances; ++i) {
            auto value = placed_options[i];
            if (sync_toggle) value.vertex_colors = !value.vertex_colors;
            require(renderer->set_render_options(placed_instances[i], value, error), error);
            require(renderer->set_cast_shadows(placed_instances[i],
                                               args.sync == 2 ? sync_toggle : args.shadows, error), error);
        }
    };
    for (unsigned i = 0; i < warmups; ++i) {
        if (args.animate_texture) upload_textures();
        sync_apply();
        if (args.visibility) zone_pass(cameras[0]);
        const bool rendered = draw(frame.surface);
        require(rendered, error);
    }
    Samples wall, cpu, pass;
    unsigned long long reused_bands = 0;
    for (unsigned i = 0; i < args.frames; ++i) {
        const bool positioned = renderer->set_camera(cameras[i], error);
        require(positioned, error);
        if (args.weather) {
            surroundings.weather.time = double(i) / 60.0;
            require(renderer->set_environment(surroundings, error), error);
        }
        if (args.moving_object) {
            sdk::Transform3DValue pose;
            pose.position.x = std::sin(float(i + 1) * .075f) * .5f;
            require(renderer->set_transform(placed_instances[0], pose, error), error);
        }
        // CPU surrounds the wall interval and includes every process thread.
        // Its clock-call overhead is not subtracted. These are not additive times.
        // The upload sits inside the interval on purpose: an author's frame pays for it,
        // so the comparison has to charge it to the frame rather than exclude it.
        const auto cpu_start = process_cpu_ns();
        const auto wall_start = WallClock::now();
        sync_apply();
        if (args.animate_texture) upload_textures();
        // Timed inside the frame's interval, because the frame pays for it, and again on its
        // own so arm 2's saving can be separated from arm 2's cost.
        const auto pass_start = WallClock::now();
        if (args.visibility) zone_pass(cameras[i]);
        const auto pass_end = WallClock::now();
        const bool rendered = draw(frame.surface);
        const auto wall_end = WallClock::now();
        const auto cpu_end = process_cpu_ns();
        require(rendered, error);
        reused_bands += renderer->stats().reused_bands;
        wall.values[i] = std::chrono::duration<double, std::micro>(wall_end - wall_start).count();
        cpu.values[i] = double(cpu_end - cpu_start) / 1000.0;
        pass.values[i] = std::chrono::duration<double, std::micro>(pass_end - pass_start).count();
    }
    frame.check_guards();
    const uint64_t checksum = frame.checksum();
    if (args.capture_prefix) frame.capture(args.capture_prefix);
    // How much of the last picture the spot lights changed, from one more frame without them.
    unsigned spot_pixels = 0;
    if (args.spot_lights) {
        const std::vector<uint8_t> lit(frame.surface.data, frame.surface.data + size_t(height) * frame.surface.row_stride);
        shine(false);
        require(draw(frame.surface), error);
        for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
            const size_t at = size_t(y) * frame.surface.row_stride + size_t(x) * 2;
            spot_pixels += std::memcmp(lit.data() + at, frame.surface.data + at, 2) != 0;
        }
    }
    // Summed from the instances actually handed to the renderer, so a --draw run reports
    // the faces it drew rather than the faces it placed.
    const bool zone_filtered = layout.rooms > 1 && args.visibility == 2;
    const size_t submitted = zone_filtered ? zone_submissions : drawn_instances;
    // The filtered list is rebuilt per frame in zone order, so its face count is what the last
    // measured frame actually handed over; otherwise this is the placement prefix --draw used.
    const unsigned triangles = zone_filtered ? zone_triangles
        : [&] { unsigned sum = 0; for (size_t i = 0; i < submitted; ++i) sum += instance_triangles[i]; return sum; }();
#if BLIT3D_BENCH_MESH
    // Report the colour stream that actually reached the renderer, not just the flag:
    // an imported model without a "colors" array renders uncoloured either way.
    const bool colors_in = args.vertex_colors && (!placed.mesh || !placed.mesh->colors.empty());
#else
    const bool colors_in = args.vertex_colors;
#endif
    // The procedural fixture is one mesh and one instance holding every cube; an
    // imported model is one mesh per primitive and one instance per primitive copy.
#if BLIT3D_BENCH_MESH
    const unsigned meshes = (placed.mesh ? primitives : args.meshes) + plate;
#else
    const unsigned meshes = args.meshes + plate + wall_mesh;
#endif
    // Instances placed, not instances drawn: --draw leaves handles alive and simply omits
    // them from the frame, which is what an author's culling does.
    const unsigned instances = unsigned(placed_instances.size());
    const unsigned drawn = unsigned(submitted);
    // Only the procedural fixture's checker is resizable; a loaded model's texture size
    // belongs to its asset, so the field is reported for the fixture it describes.
#if BLIT3D_BENCH_MESH
    const bool procedural_fixture = !placed.mesh;
#else
    const bool procedural_fixture = true;
#endif
    std::printf("renderer_bench_version=1 cubes=%u submitted_triangles=%u meshes=%u instances=%u drawn=%u"
                " instance_capacity=%u"
                " frames=%u warmups=%u moving_camera=%u width=%u height=%u bands=%d lanes=%d worker_cpu=%d"
                " lighting=%s mapping=%s double_sided=%u filter=%s textured=%u vertex_colors=%u"
                " lights=%u spot_lights=%u spot_size=%s spot_pixels=%u light=%s shadows=%u render_call=%s depth_capture=%u depth_copy_bytes=%u weather=%s"
                " band_reuse=%u moving_object=%u reused_bands=%llu"
                " billboards=%u billboard_mode=%s billboard_blend=%s billboard_lit=%u"
                " billboard_hidden=%u billboard_size=%u billboard_triangles=%u"
                " round_shadows=%u round_shadow_radius=%u"
                " ropes=%u rope_radius=%u rope_single=%u rope_match=%u rope_triangles=%u sync=%u"
                " rooms=%u room_side=%u room_layers=%u per_room=%u portals=%u walls=%u "
                "groups_per_room=%u visibility=%u zones_visible=%u zones_visible_min=%u "
                "zones_visible_max=%u zone_submissions=%u zone_submissions_min=%u "
                "zone_submissions_max=%u zone_triangles=%u room_far_plane=%d"
                " shift_z=%d shift_from=%u shifted_instances=%u occluder_z=%u"
                " texture_uploads=%u texture_upload_bytes=%u"
                " compiler_id=%s compiler_version=%s consumer_cxx=17 build_config=%s fp_contract=%s process_cpu_clock=%s",
                args.cubes, triangles, meshes, instances, drawn, unsigned(config.max_instances),
                args.frames, warmups, unsigned(args.moving_camera), width, height,
                BLIT3D_BENCH_BANDS, BLIT3D_BENCH_LANES, BLIT3D_BENCH_WORKER_CPU,
                args.unlit ? "Unlit" : args.flat ? "Flat" : "Gouraud",
                args.affine ? "Affine" : "Perspective",
                unsigned(!args.single_sided),
                args.pixel_art ? "PixelArt" : "Nearest",
                unsigned(args.textured), unsigned(colors_in), args.lights,
                args.spot_lights, args.large_spots ? "large" : "small", spot_pixels,
                args.sun ? "downward" : "forward", unsigned(args.shadows),
                list_form ? "render_scene" : "render",
                args.depth_capture ? 1u : 0u, unsigned(depth_bytes), args.weather ? args.weather : "off",
                unsigned(args.band_reuse), unsigned(args.moving_object), reused_bands,
                args.billboards,
                args.billboard_mode == 0 ? "Fixed" : args.billboard_mode == 1 ? "AxialY" : "Camera",
                args.billboard_blend == 0 ? "Cutout" : "Alpha",
                unsigned(args.billboard_lit), args.billboard_hidden, args.billboard_size,
                2u * (args.billboards - args.billboard_hidden),
                args.round_shadows, args.round_shadow_radius,
                args.ropes, args.rope_radius, unsigned(args.rope_single), unsigned(args.rope_match),
                24u * args.ropes, args.sync,
                layout.rooms, layout.side, layout.layers, layout.per_room,
                layout.rooms > 1 ? unsigned(args.portals) : 0u, graph.wall_count,
                layout.groups_per_room, args.visibility, zones_visible, zones_min, zones_max,
                unsigned(zone_submissions), unsigned(submissions_min), unsigned(submissions_max),
                zone_triangles, int(room_far),
                args.shift_z,
                args.shift_from, unsigned(args.shift_z ? (meshes > args.shift_from ? meshes - args.shift_from : 0u) : 0u),
                args.occluder_z,
                args.animate_texture ? unsigned(updatable_textures.size()) : 0u,
                args.animate_texture ? unsigned(upload_bytes) : 0u,
                BLIT3D_BENCH_COMPILER_ID, BLIT3D_BENCH_COMPILER_VERSION, BLIT3D_BENCH_BUILD_CONFIG,
                BLIT3D_BENCH_FP_CONTRACT, process_cpu_clock);
    if (args.flat_camera) std::printf(" flat_camera=%u", args.flat_camera);
    if (args.held) std::printf(" held=%u", args.held);
    if (procedural_fixture)
        std::printf(" texture=%u", args.texture_size);
    if (args.sky || args.fog_end)
        std::printf(" sky=%u fog=%u,%u", args.sky, args.fog_start, args.fog_end);
#if BLIT3D_BENCH_MESH
    if (placed.mesh)
        std::printf(" mesh=%s mesh_vertices=%u mesh_primitives=%u mesh_triangles_per_copy=%u",
                    args.mesh_name, unsigned(placed.mesh->vertices.size()), primitives, placed.triangles);
#endif
    wall.print("render_wall", args.frames);
    cpu.print("render_process_cpu", args.frames);
    // Reported separately so arm 2 can be split into what the pass costs and what it saves.
    if (args.visibility) pass.print("zone_pass_wall", args.frames);
    std::printf(" checksum=%016llx\n", static_cast<unsigned long long>(checksum));
    return 0;
}
