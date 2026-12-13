#pragma once

/// @file render_variant.hpp
/// @brief Keeps each compiled render size's symbols apart when one program links several.
///
/// The render size is fixed at compile time. Games build the size-dependent 3D layer once and leave
/// BLIT3D_VARIANT undefined, so both macros expand to nothing and every name stays directly in `sdk`.
/// The editor builds that layer once per supported size; each copy is compiled with BLIT3D_VARIANT set
/// to its own identifier (for example `v320x240`). Declarations whose definitions depend on the render
/// size sit between BLIT3D_VARIANT_BEGIN and BLIT3D_VARIANT_END, so each copy's symbols land in a
/// distinct inline namespace and all copies link into one executable. Code inside a copy still spells
/// them `sdk::Renderer3D` and so on.

#ifdef BLIT3D_VARIANT
/// @brief Opens the current render size's namespace inside `sdk`.
#define BLIT3D_VARIANT_BEGIN inline namespace BLIT3D_VARIANT {
/// @brief Closes the namespace BLIT3D_VARIANT_BEGIN opened.
#define BLIT3D_VARIANT_END }
#else
#define BLIT3D_VARIANT_BEGIN
#define BLIT3D_VARIANT_END
#endif
