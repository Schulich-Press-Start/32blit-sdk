#pragma once

#include <cstdint>

namespace blit {
  struct Surface;
  struct Pen;

  /// @brief Blends a pen onto `cnt` pixels of `dest` starting at pixel index `off`.
  /// Applies pen alpha, the surface's global alpha and its mask where present.
  using PenBlendFunc = void(*)(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt);

  /// @brief Blends `cnt` pixels from `src` (starting at index `soff`, stepping `src_step` pixels) onto `dest`
  /// starting at index `doff`. Applies source alpha, global alpha and the mask where present.
  using BlitBlendFunc = void(*)(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step);

  /// @brief Reads the pixel at index `off` of a surface as a Pen.
  using PenGetFunc = Pen(*)(const Surface* surf, uint32_t off);

  /// @brief Pen blend onto an RGBA surface. Surfaces choose their blend functions; games rarely call these directly.
  extern void RGBA_RGBA(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt);
  /// @brief Pen blend onto an RGB surface.
  extern void RGBA_RGB(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt);
  /// @brief Pen blend onto an RGB565 surface.
  extern void RGBA_RGB565(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt);
  /// @brief Pen write onto a paletted surface (the pen's `a` is the palette index).
  extern void P_P(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt);
  /// @brief Pen write onto a mask surface.
  extern void M_M(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt);

  /// @brief Blit blend onto an RGBA surface.
  extern void RGBA_RGBA(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step);
  /// @brief Blit blend from an RGB, RGBA or paletted source onto an RGB surface.
  extern void RGBA_RGB(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step);
  /// @brief Blit blend from an RGB, RGBA or paletted source onto an RGB565 surface.
  extern void RGBA_RGB565(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step);
  /// @brief Blit between paletted surfaces, skipping pixels equal to the destination's transparent index.
  extern void P_P(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step);
  /// @brief Blit between mask surfaces.
  extern void M_M(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step);

  /// @brief Read an RGB pixel.
  Pen get_pen_rgb(const Surface *surf, uint32_t offset);
  /// @brief Read an RGBA pixel.
  Pen get_pen_rgba(const Surface *surf, uint32_t offset);
  /// @brief Read a paletted pixel as its palette colour.
  Pen get_pen_p(const Surface *surf, uint32_t offset);
  /// @brief Read a mask pixel; the value is returned in the pen's `a`.
  Pen get_pen_m(const Surface *surf, uint32_t offset);
  /// @brief Read an RGB565 pixel.
  Pen get_pen_rgb565(const Surface *surf, uint32_t offset);
}
