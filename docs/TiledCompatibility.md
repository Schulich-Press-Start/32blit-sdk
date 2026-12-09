# Tiled one-way asset intake

## Normative target and terminology

The importer targets **Tiled 1.12.2 stable (27 May 2026)**, not merely the older “Version 1.8” label still printed on the TMX reference. The release and current primary specifications are normative:

- [1.12.2 release](https://www.mapeditor.org/2026/05/27/tiled-1-12-2-released.html), [1.12 release](https://www.mapeditor.org/2026/03/13/tiled-1-12-released.html).
- [TMX/TSX](https://doc.mapeditor.org/en/stable/reference/tmx-map-format/), [TMJ/TSJ JSON](https://doc.mapeditor.org/en/stable/reference/json-map-format/), [format changelog](https://doc.mapeditor.org/en/stable/reference/tmx-changelog/), [global IDs and transforms](https://doc.mapeditor.org/en/stable/reference/global-tile-ids/).
- [Image export / tmxrasterizer](https://doc.mapeditor.org/en/stable/manual/export-image/). For the new list values whose wire details are not yet fully described in the reference, see the tagged [XML reader](https://github.com/mapeditor/tiled/blob/v1.12.2/src/libtiled/mapreader.cpp) and [JSON serializer](https://github.com/mapeditor/tiled/blob/v1.12.2/src/libtiled/maptovariantconverter.cpp).

**Native** below means conversion into the SDK-native map/tileset fields consumed by the native asset integration; it does not mean executing Tiled serialization during playback. **Metadata** means data is retained, but is not automatically interpreted as gameplay or drawn as authoring overlays. **Baked** means Tiled's optional host rasterizer creates a PNG during import. It is not a runtime vector/font engine. **Rejected** means an actionable failure, before publication, not a blank-success substitute. Import support is not a promise of arbitrary Tiled plugins, every installed image codec, arbitrary resource sizes, round trips, or identical font rendering on every machine.

## Feature matrix

| Standard feature | Intake / native representation | Runtime behavior versus inert metadata |
| --- | --- | --- |
| TMX maps / TSX tilesets | Native; hardened XML; embedded and external tilesets | XML is host-only. Original XML bytes are retained as base64 source metadata. |
| TMJ maps / TSJ tilesets | Native; duplicate JSON keys and nonfinite numbers rejected | JSON arrays/base64 decoded once. Original source documents retained. |
| Multiple tilesets and image collections, removed/nonconsecutive local IDs | Native u32 refs, explicit pages and art rectangles | Input GIDs are resolved to dense native ranges; no 255-tile assumption, no input GIDs at runtime. |
| Empty/unused image-collection tilesets and imageless tile definitions | Empty sets retain native `first_ref=0,tile_count=0`, source/metadata and no pages. Nonempty metadata-only definitions retain positive refs/properties/animations/Wang; generic `tile_metadata` keys declare known local refs independently of art. | Known no-art cells/animation frames are valid nonvisual content: preserve their refs/properties and draw nothing, with an explicit diagnostic. Tiled's red missing-image authoring marker is not exported as invented game artwork. Unknown refs and failed/missing declared image files remain errors. No fake blank page is created. |
| Atlas tile dimensions, rectangular/non-8px cells, spacing, margin, per-tile images and source rectangles | Native dimensions, page index and source rectangle | Original raster sources normalize to RGBA PNG; color-key transparency becomes pixel alpha. |
| Embedded image data | Native base64 raster decode or optional SVG bake, bounded optional compression | Same PNG pipeline, no external image required. |
| Tile draw offsets; render size `tile` / `grid`; `stretch` / `preserve-aspect-fit`; object alignment | Native descriptor fields | Placement/scaling/alignment are presentation, not collision rules. |
| Orthogonal, isometric, staggered, hexagonal and **oblique** | Native projection enum and independent cell axes; stagger axis/index, hex side, oblique skew | Native shared projection/picking. `skewx` is pixels per row; `skewy` pixels per column. Isometric input object coordinates normalize to logical pixels. |
| Four orthogonal render orders | Native BTMP header `render_order` enum (u16 at byte 6) | Controls native tile traversal, not entity game order. |
| Finite maps | Native dense cells or bounded positioned chunks | No loss of tile transforms. |
| Infinite maps / negative chunks | Native sparse signed chunk rectangles | Empty space is not flattened or allocated. Overlapping chunks are rejected as ambiguous. |
| XML tile elements (deprecated), CSV, JSON integer arrays | Native | Exact tile count and unsigned 32-bit GIDs validated. |
| Base64, uncompressed / zlib / gzip / zstd | Native bounded decode | Includes deprecated gzip/XML and compile-option zstd; no runtime decoder dependency. |
| Horizontal/vertical/diagonal tile transforms | Native separate transform bytes | Native and Tiled forward transforms both apply diagonal swap before H/V reflections. The inverse texture sampler reverses that order; no extra H/V exchange is applied during import. |
| Hex 60° / 120° flags and combinations | Native bits, including 120° bit | All four GID flag bits cleared before ID lookup; nonhex obsolete bit29 ignored per spec. |
| Nested group/tile/image/object layers; duplicate display names | Native preorder, unique keys, parent indexes | Ordered tree retained, not flattened into one opaque image. |
| Opacity, visibility, locking, tint, pixel offsets, parallax and map parallax origin | Native render fields / prepared origin | Parent render attributes compose at runtime; locking is authoring metadata. |
| All 13 blend modes (1.12) | Native named blend | `normal`, `add`, `multiply`, `screen`, `overlay`, `darken`, `lighten`, `color-dodge`, `color-burn`, `hard-light`, `soft-light`, `difference`, `exclusion`; no “normal” substitution. |
| Image layers and repeat X/Y | Native normalized PNG, repeat flags | Runtime presentation; source color key pre-applied. |
| Tile objects | Native ref/transform, dimensions, logical anchor, alignment, rotation, visibility and opacity | Compositor draws prepared tile art. Template GIDs remap, including template-introduced external tilesets. |
| Rectangle, ellipse, capsule (1.12), point, polygon, polyline; tile collision object groups | Metadata with exact source records and normalized object anchors | Not automatic physics, debug outlines, entities or script execution. Application/schema chooses meaning. |
| Object opacity (1.12), object `topdown` / `index` order | Native prepared object fields / `draw_order` | Stable topdown sorting is by original object Y with source-order ties. |
| Text objects, font/style/color/wrap/alignment/kerning | Baked using optional Tiled rasterizer; original object retained | Runtime draws a PNG image object, not replacement-font text. Original rotation/opacity is applied once at runtime, not twice in the bake. Requires local-font acknowledgement and preview. Missing/failed/corrupt/no-output baking is rejected; legitimate fully transparent output is accepted with a preview diagnostic. |
| SVG/SVGZ used as tile/image source | Baked using optional Tiled/Qt SVG image reader | No SDK runtime SVG parser/renderer is added. Source/dependencies/provenance retained. Network/escaping/unsafe SVG resources are rejected; contained local resources are authorized. Only the installed Tiled/Qt renderer's SVG subset is supported; an import-time SVG bake is not general runtime vector support. |
| Tile animations | Native per-frame native local refs and u32 millisecond durations | Prepared native looping frames; 1..1024 frames; no 60-second duration restriction. |
| Wang sets, colors, probabilities, classes/properties, transformation permissions | Native explicit terrain signatures plus full metadata | Explicit assignments are available to native authoring. Probabilities/permissions/classes remain metadata unless an authoring tool uses them; they are not game simulation. Original duplicate/empty names remain metadata; native authoring labels become unique. Swatch alpha is retained in metadata with a warning while native editor swatches use RGB; tile art alpha is unchanged. |
| Legacy separate edge/corner Wang tables and packed IDs / old Wang transforms | Converted to current signatures; originals retained | Edge/corner IDs remap; old assignment transforms materialize signature orientation. |
| Deprecated terrain arrays / tile `terrain` corners | Converted to native corner signatures; originals retained | Unspecified legacy display colors use neutral editor swatches, not altered tile art. |
| String, integer, float, bool, color, file, object, custom enum/class properties | Typed metadata retained; file refs project-contained and object IDs preserved | Explicit schema maps selected classes/properties to scene components. No inferred gameplay. Custom project type defaults not present in the input are not invented. |
| List-valued properties (1.12), including typed/class members | Metadata, XML `<item>` and typed JSON list values | No execution or implicit native array-to-component coercion. |
| XML/JSON object templates | Recursive safe resolution, field/property inheritance and instance overrides | Resolved object metadata and optional explicit entity mappings; cycles rejected. |
| Class/type renaming in 1.9 / 1.10; old JSON property dictionaries / tile dictionaries | Normalized where semantics are defined, originals retained | Does not require opening and resaving assets in Tiled. |
| Editor settings, probabilities, classes, next IDs, unknown XML/JSON extensions | Metadata retained in source documents | No invented runtime behavior. Unknown projection/layer/blend/encoding/compression is rejected rather than silently ignored. |
| Script/plugin/exporter-specific executable behavior | Not executed | Preserved inert when data, rejected when it would require an unknown runtime render mode or unsafe input. |

Tiled 1.12.2 group compositing is per leaf, not an isolated offscreen group: opacity/tint/parallax multiply and offsets add through ancestors, but a parent's blend mode is not inherited by a child with `normal` mode. This follows the official [rasterizer leaf traversal](https://github.com/mapeditor/tiled/blob/v1.12.2/src/tmxrasterizer/tmxrasterizer.cpp) and [`Layer::compositionMode`](https://github.com/mapeditor/tiled/blob/v1.12.2/src/libtiled/layer.h), which reads the leaf's own mode. `make_art.py DESTINATION --reference` produces original overlapping-color reference pixels and PNGs using the installed Tiled rasterizer.

Defined imageless tiles are not the same as undefined GIDs: the primary [Tile constructor](https://github.com/mapeditor/tiled/blob/v1.12.2/src/libtiled/tile.cpp) marks metadata-only definitions `LoadingReady`, and the format makes each tile's image optional. The official renderer accepts such maps but uses a red missing-image authoring diagnostic in [`CellRenderer::render`](https://github.com/mapeditor/tiled/blob/v1.12.2/src/libtiled/maprenderer.cpp). Native game playback intentionally retains the known nonvisual cell and skips art instead of turning that editor marker into a game asset. The `imageless-placed.tmj` fixture retains a no-art animation frame at 0 ms and a real image frame at 100 ms; unknown IDs still fail.


## One converter, native editor and browser boundary

Install the host package with Python **3.9+**:

```sh
python -m pip install ./tools/blit-tools
blit import maps/level.tmj --project-dir /path/to/project
```

The declared runtime dependencies are Pillow (raster normalization), zstandard (standard Tiled zstd tile data) and defusedxml (DTD/entity-safe XML). No Qt/PySide binding is required for ordinary tile/image maps. TSX/TSJ files are resolved tileset assets of a map; the command input is a TMX/TMJ map.
Raster normalization checks Pillow's detected format **before loading/conversion**, not merely the filename extension. The supported non-interpreter formats are PNG, JPEG, GIF, BMP/DIB, TIFF, WebP, PPM-family, ICO, TGA, PCX/DCX, DDS, JPEG2000, AVIF, QOI, SGI, SUN, XBM/XPM, PSD and PCD when supported by the installed Pillow build. EPS/PostScript, PDF, WMF and other formats outside this allowlist are rejected rather than invoking an image interpreter. SVG/SVGZ follows the explicitly selected/discovered, bounded Tiled baking path instead.


Explicit schema-to-entity mapping remains available with paired `--schema authoring.schema.json --registry registry.json`; omitting both retains objects as metadata rather than rejecting unknown gameplay classes. Generated tile flags use sparse BTP2 records, with legacy BTP1 decoding retained in native runtime.

For assets requiring text/SVG baking:

```sh
blit import maps/level.tmj --project-dir /path/to/project \
  --rasterizer /path/to/Tiled/tmxrasterizer --acknowledge-local-fonts
```

`--rasterizer` is optional: discovery uses PATH and, on Windows, the normal Program Files Tiled installation. It is only required when baking is needed. The supported/researched host is **Tiled 1.12.2**; note that its rasterizer `--version` misleadingly reports hardcoded `TmxRasterizer 1.0`, so that string is not treated as an application-release check. Required command capabilities are checked. Bake provenance fingerprints the actual executable and adjacent Tiled/Qt GUI/SVG libraries.

Text rasterization uses the importing host's actual Tiled/Qt font matching and glyph fallback. There is no CLI facility to prove that the original font is installed or to supply a per-import font file. The importer **does not claim to detect font substitution**. Install the original fonts and use the intended Tiled/Qt build, acknowledge `--acknowledge-local-fonts`, and inspect the resulting native scene/PNG. Reimport after source, fonts or renderer changes. PNG content and renderer identity are included in bake cache/provenance keys; no stale persistent font cache is reused. Headless Unix uses Qt's offscreen platform when no display is present and requires that plugin to be installed.

Text bakes use a bounded orthogonal scratch canvas at origin, with object rotation zero and opacity one; the original text frame/style is used. The native image object retains original logical anchor, rotation, opacity and visibility. Canvas pixels are the ceiling of fractional frame dimensions, with a minimum 1-pixel canvas for a zero-sized frame and the original frame retained in source metadata; no second rotation is baked in. SVG bakes use an otherwise empty 1-pixel map whose image layer expands the output to the source image's natural Tiled size. Source page flips, tile offsets and scaling remain native operations.

Native editor calls the **same command**, not another parser:

```sh
python /SDK/tools/blit-tools/blit_tools.py import maps/level.tmx \
  --project-dir /PROJECT --result-json /TEMP/import-result.json
```

The optional JSON result must be outside the project. On success it contains `version`, project-relative `scene`, `map`, `sidecar`, source `dependencies`, absolute `host_dependencies`, structured `diagnostics` and `baked_assets` preview/provenance entries. Baking entries contain `image`, `kind`, `source`, `renderer`, `renderer_digest` and `cache_key`; text adds `font_resolution: "host Tiled/Qt"`. Exit 1 and stderr mean failure; the editor must not open a stale prior result. The editor must show local-font/dependency wording, obtain explicit acknowledgement for text, and offer the converted scene/PNG for inspection.

There is **no raw-Tiled import advertised in the browser**. Convert with the host tools, then open the converted native project through the existing ZIP workflow. Native map/tileset assets are shared by both runtimes; authoring XML/JSON never becomes a per-frame dependency.

## Publication, ownership and safety

Outputs are `generated/<source-stem>.generated.scene`, matching `.map`, `.map.json` and `.map.props`, plus content-addressed native maps, descriptors and normalized PNG pages. Scene markers reference the immutable generation. `.generated.import.json` records exact hashes of importer-owned mutable outputs. Existing unowned or edited generated outputs are never overwritten: move them aside or import under a new source name. Authored scene files remain separate. Existing generated assets from the old converter that lack an ownership manifest must likewise be moved aside or imported under a new name, not silently adopted.
The optional CLI `--depfile`/`--dep-target` interface remains available for external build consumers that actually use GCC-style depfiles. Auxiliary depfile ownership is retained across imports, including separate build directories. An import that does not request a prior depfile preserves its recorded hash without reading or writing that path; a later explicitly authorized consumer still rejects external edits rather than adopting them. The SDK CMake helper no longer uses this interface: some Makefile generators cannot faithfully round-trip valid asset names such as semicolon-containing payload paths.
The generic native `.map.json` sidecar also contains `asset_files`, a sorted array of existing project-relative file-property payload paths, including ordinary paths outside `assets`, `scenes` and `generated`. Project staging consumes this native manifest rather than parsing Tiled. File-property metadata retains its original source-relative `value` and a `resolved` project-relative path used to locate the retained payload; original authoring files are not moved or modified, and no duplicate generated payload is invented. The same files are tracked as importer/build/watch dependencies.



All documents/dependencies/rendering finish before publication. Every output is checked, staged beside its destination and published under an exclusive project import lock. A caught publication failure rolls back previously replaced files. The scene and ownership record publish after immutable assets. This is failure-transactional, not a cross-filesystem crash-atomic filesystem primitive: a process/power failure can leave a stale `.tiled-import.lock`; inspect it before removing. Native scenes use immutable generation paths to avoid partially updated map references. Imports reject content-addressed files with unexpected bytes and detect output changes during publication.

Source and dependency paths must remain inside the authorized project after resolution (including symlinks); parent components are only allowed when they remain contained. Absolute/network/device paths, traversal escapes, control characters, unsafe Windows path syntax, DTDs/entities, duplicate JSON keys, malformed streams, output/input collisions and executable extensions are not accepted as map behavior. File-property assets stay project-relative; they are not silently copied from outside the authorized project. Raster image inputs are copied deliberately as generated native PNGs; original art is never edited.

Host limits are explicit and fail with diagnostics: 32 MiB per input file, 256 MiB aggregate input, 4096 dependencies, 64 levels of nesting, 1,000,000 decoded document nodes, 4,000,000 stored tile cells, 1,000,000 native tile definitions, 4096 tilesets/layers/chunks, 16 Mi-pixels per raster image and 64 Mi-pixels aggregate decoded images. The native codec additionally caps a metadata/text field at 4 MiB and the packed map at 64 MiB. Sparse bounds use signed 32-bit cell coordinates without allocating their area. Images and metadata can reach these limits before the tile-cell cap.
Every raster/native page axis must also be at most 65,535 pixels, including baked text/images; the pixel-area cap does not override this native coordinate limit. Wider/taller images are rejected before publication with a resize/split instruction.
Expanded documents have additional cumulative budgets: 4,000,000 materialized nodes, a 128 MiB conservative materialization charge (container overhead plus worst-case UTF-8/JSON string cost and retained artifact bytes), and 65,536 template instances. The importer charges cached document/template copies and class merges before allocation, counts repeated large strings, and checks tileset reference count before eager expansion. Distinct-source parsing limits alone are not treated as an expansion bound.

Every final output, including appended map sidecars and the ownership manifest, is resolved and checked for project containment before collision/ownership/snapshot reads. Only the explicitly requested depfile may target an authorized external build directory. Snapshot reads accept regular files only and are bounded at 64 MiB per output; ownership manifests are bounded at 4 MiB. Existing unowned mutable outputs are refused before content reads, including large project-local files.



Optional rasterization additionally permits at most 64 distinct bake requests, 10 seconds per external process, a 60-second import bake budget, 16 Mi-pixels per output and 32 Mi-pixels aggregate baked output. SVG inputs have a 4096-pixel declared axis cap, 100,000 XML nodes and a 32-level external SVG-reference cap. External SVG refs must be contained local project resources; network URLs, CSS imports, unsafe XML and embedded executable/vector data URLs are rejected. Fresh, complete, decodable PNGs with valid dimensions and provenance are accepted even when fully transparent, as required for transparent SVG, empty/whitespace text and alpha-zero text. A transparent-output diagnostic invites preview; alpha alone is not a failure detector. Missing/failed/corrupt output never uses a stale or fabricated blank substitute. Renderer/font dependency warnings remain visible.
SVG validation memoizes completed documents while retaining active-stack cycle detection. It permits at most 16,384 dependency visits and 1,000,000 aggregate SVG nodes, with a 60-second validation/baking budget starting before dependency traversal. Repeated DAG subtrees therefore do not expand exponentially. Resource-URL scanning is linear and malformed unterminated URLs fail explicitly.


CMake's `blit_tiled_assets` accepts optional `RASTERIZER /path/to/tmxrasterizer` and `ACKNOWLEDGE_LOCAL_FONTS` and invokes the **same converter** with `--if-changed` on each build. Ownership-manifest `build_check.version=1` records bounded stat signatures for map/tileset/template/image/file-property dependencies, explicit schema/registry/options, trusted discovered renderer/libraries and native outputs, plus a SHA-256 fingerprint of all six host-tool Python modules. This is not a second parser/cache service. Matching source version numbers alone never authorize reuse. Each check also streams bounded output SHA-256 ownership validation, since same-sized authored edits with restored modification times can otherwise be invisible to Windows stat fields. No-change builds do not parse source assets, load images, rasterize text, rewrite assets/headers or force consumer recompilation. Missing or changed outputs return to the ordinary transactional import path; unowned/edited output protection is unchanged. The cost is one bounded dependency-stat walk, host-tool fingerprinting and streaming ownership checks of retained output bytes per map/build, rather than a generator-specific depfile graph.

Unchanged baked outputs are reused when acknowledged font options and renderer/library signatures match. Font installation/fallback changes are not automatically observable: a **normal manual CLI/editor import without `--if-changed` always reconverts and rebakes**, and is required after changing fonts. Build-on-save likewise uses the one resolver/converter; `--tiled-rasterizer` and `--tiled-acknowledge-local-fonts` configure its baked imports. No new runtime or background watcher is introduced.

## Original fixtures and scoped verification

The machine-readable catalog is `tools/blit-tools/tests/fixtures/tiled12/catalog.json`. Its companion `make_art.py DESTINATION` prepares disposable projects with deterministic, original geometric PNG art and the original SVG fixture. No Tiled example art, ROM art or third-party game assets are included.

Focused tests decode the native bytes independently, inspect original/normalized art pixels, verify sparse chunk/ref/transform semantics, typed templates/metadata and native descriptor contents, exercise all standard encoding/compression families and render enums, and cover transaction failure, authored-output protection, malformed/unsafe inputs and caps. The real-rasterizer test verifies actual SVG pixels and text alpha/canvas/rotation/opacity separation; it is skipped explicitly when the optional host executable is absent.

```sh
python -m unittest discover -s tools/blit-tools/tests -p test_blit_tiled.py -v
```

Native codec/compositor/editor verification is separate; a successful parser test alone is not evidence that every displayed projection/blend matches Tiled on every runtime target.
