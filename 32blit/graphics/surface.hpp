#pragma once
#include <functional>
#include <memory>
#include <string_view>
#include <vector>
#include <array>
#include <cstdint>
#include <string>

#ifdef WIN32
#define __attribute__(A)
#endif

#include "font.hpp"
#include "../engine/file.hpp"
#include "../types/rect.hpp"
#include "../types/size.hpp"
#include "../graphics/blend.hpp"

namespace blit {

  /**
   * All sprite mirroring and rotations (90/180/270) can be composed
   * of simple horizontal/vertical flips and x/y coordinate swaps.
   *
   * The bits set represent the transforms required to achieve the
   * end result. Operations are performed (if needed) in the following
   * order: horizontal flip -> vertical flip -> x/y swap
   *
   * For example a 90 degree rotation needs a vertical flip
   * followed by an x/y coordinate swap.
  */
  enum SpriteTransform {
    NONE = 0b000,
    HORIZONTAL = 0b001,
    VERTICAL = 0b010,
    XYSWAP = 0b100,
    R90 = 0b101,
    R180 = 0b011,
    R270 = 0b110
  };

#pragma pack(push, 1)
  /// @brief Header at the start of an image asset packed by the 32blit tools (`SPRITEPK`, `SPRITERW` or `SPRITERL`).
  struct packed_image {
    /// @brief Magic bytes identifying the encoding.
    uint8_t type[8];
    /// @brief Size of the whole asset in bytes, header included.
    uint32_t byte_count;
    /// @brief Image width in pixels.
    uint16_t width;
    /// @brief Image height in pixels.
    uint16_t height;
    /// @brief PixelFormat of the image data, as a number.
    uint8_t format;
    /// @brief Number of palette entries that follow the header (0 means 256 for paletted images).
    uint8_t palette_entry_count;
  };
#pragma pack(pop)

  /// Text alignment
  enum TextAlign {
    left          = 0b0000,
    center_h      = 0b0100,
    right         = 0b1000,
    top           = 0b0000,
    center_v      = 0b0001,
    bottom        = 0b0010,

    // combinations of above
    top_left      = top      | left,
    center_left   = center_v | left,
    bottom_left   = bottom   | left,
    top_center    = top      | center_h,
    center_center = center_v | center_h,
    bottom_center = bottom   | center_h,
    top_right     = top      | right,
    center_right  = center_v | right,
    bottom_right  = bottom   | right,
  };

  /// @brief How a Surface stores each pixel.
  enum class PixelFormat {
    /// Red, green and blue, 8 bits each (3 bytes per pixel).
    RGB = 0,
    /// Red, green, blue and straight alpha, 8 bits each (4 bytes per pixel).
    RGBA = 1,
    /// One byte per pixel: an index into the surface's palette.
    P = 2,
    /// One byte per pixel: a single-channel mask.
    M = 3,

    /// Red 5 bits, green 6 bits, blue 5 bits (2 bytes per pixel). Supported as a screen format.
    RGB565 = 4,
    /// Blue 5 bits, green 5 bits, red 5 bits (2 bytes per pixel). Supported as a screen format.
    BGR555 = 5,
  };

  /// @brief Bytes per pixel for each PixelFormat, indexed by its numeric value.
  static const uint8_t pixel_format_stride[] = {
    3,             // RGB
    4,             // RGBA
    1,             // P
    1,             // M
    2,             // RGB565
    2,             // BGR555
  };

#pragma pack(push, 1)
  /// @brief A colour with straight (not premultiplied) alpha, or a palette index stored in `a` for paletted surfaces.
  struct alignas(4) Pen {
    /// @brief Red, 0 to 255.
    uint8_t r = 0;
    /// @brief Green, 0 to 255.
    uint8_t g = 0;
    /// @brief Blue, 0 to 255.
    uint8_t b = 0;
    /// @brief Alpha, 0 (transparent) to 255 (opaque). On paletted surfaces, the palette index.
    uint8_t a = 0;

    /// @brief Compare all four channels.
    inline bool operator ==(const Pen rhs) {return r == rhs.r && g == rhs.g && b == rhs.b && a == rhs.a;};

    /// @brief Transparent black.
    constexpr Pen() = default;
    /// @brief A palette index for paletted (PixelFormat::P) surfaces; r, g and b are 0.
    constexpr Pen(int a) : a(a) {}
    /// @brief Transparent black with alpha `a` from 0.0 to 1.0.
    constexpr Pen(float a) : a((uint8_t)(a * 255.0f)) {}
    /// @brief A colour from 0 to 255 channels.
    constexpr Pen(int r, int g, int b, int a = 255) : r(r), g(g), b(b), a(a) {}
    /// @brief A colour from 0.0 to 1.0 channels.
    constexpr Pen(float r, float g, float b, float a = 1.0f) : r((uint8_t)(r * 255.0f)), g((uint8_t)(g * 255.0f)), b((uint8_t)(b * 255.0f)), a((uint8_t)(a * 255.0f)) {}
  };
#pragma pack(pop)

  /// @brief An image in memory that can be drawn on and drawn from: the screen, a sprite sheet or an off-screen buffer.
  ///
  /// Drawing calls use the current `pen`, are limited to the `clip` rectangle and are scaled by the global `alpha`.
  /// A surface does not own `data` unless it was created by load().
  struct Surface {

    /// @brief Pixel data (RGBA uses straight, unassociated alpha).
    uint8_t                        *data;
    /// @brief Size of the surface in pixels.
    Size                            bounds;

    /// @brief Drawing calls only change pixels inside this rectangle.
    Rect                            clip;
    /// @brief Global opacity applied to every drawing call, 0 to 255.
    uint8_t                         alpha = 255;
    /// @brief Colour used by shape and text drawing.
    Pen                             pen;

    /// @brief Pixel format of `data`.
    PixelFormat                     format;
    /// @brief Bytes per pixel.
    uint8_t                         pixel_stride;
    /// @brief Bytes per row.
    uint16_t                        row_stride;

    /// @brief Optional 8-bit mask surface the same size as this one; drawing is scaled by the mask value.
    Surface                        *mask = nullptr;
    /// @brief Palette entries for paletted surfaces (256 entries).
    Pen                            *palette = nullptr;

    /// @brief Sprite sheet used by sprite(); sprites are 8x8 pixel cells.
    Surface                        *sprites = nullptr;

    /// @brief Palette index treated as transparent when blitting from a paletted surface.
    uint8_t                         transparent_index = 0;

    /// @brief Pen blend function for this format, chosen by the constructor.
    blit::PenBlendFunc              pbf;
    /// @brief Blit blend function for this format, chosen by the constructor.
    blit::BlitBlendFunc             bbf;
    /// @brief Pixel read function for this format, chosen by the constructor.
    blit::PenGetFunc                pgf;

    /// @brief Smaller copies made by generate_mipmaps(), used by mode7 drawing.
    std::vector<Surface *>          mipmaps;

    /// @brief Sprite sheet rows (height / 8).
    uint16_t  rows;
    /// @brief Sprite sheet columns (width / 8).
    uint16_t  cols;

  private:
    static Surface *load_from_bmp(File &file, uint8_t *data, size_t data_size);
    static Surface *load_from_packed(File &file, uint8_t *data, size_t data_size, bool readonly);

  public:
    /// @brief Wrap existing pixel memory. The memory is not copied or freed.
    /// @param data Pixel data, at least bounds.w * bounds.h * pixel_format_stride[format] bytes.
    /// @param format Pixel format of `data`.
    /// @param bounds Size in pixels.
    Surface(uint8_t *data, const PixelFormat &format, const Size &bounds);

    static Surface *load(const std::string &filename, uint8_t *data, size_t data_size);
    /// @brief Load a packed image or BMP file into a new heap-allocated surface.
    /// @param filename Path relative to the game's data root.
    /// @return The surface, or nullptr when the file is missing or not a supported image. Delete it when done.
    static Surface *load(const std::string &filename) {return load(filename, nullptr, 0);};

    static Surface *load(const packed_image *image, uint8_t *data, size_t data_size);
    /// @brief Unpack an image asset built into the game into a new heap-allocated surface.
    /// @param image The asset, as generated by the asset tools.
    /// @return The surface, or nullptr when the data is not a supported image. Delete it when done.
    static Surface *load(const packed_image *image) {return load(image, nullptr, 0);};
    /// @brief Unpack an image asset into caller-provided memory.
    /// @param image The asset bytes.
    /// @param data Destination pixel memory.
    /// @param data_size Size of `data` in bytes; too small returns nullptr.
    /// @return The surface, or nullptr when the data is invalid or does not fit.
    static Surface *load(const uint8_t *image, uint8_t *data, size_t data_size) {return load((packed_image *)image, data, data_size);};
    /// @brief Unpack an image asset built into the game into a new heap-allocated surface.
    /// @param image The asset bytes.
    /// @return The surface, or nullptr when the data is not a supported image.
    static Surface *load(const uint8_t *image) {return load((packed_image *)image, nullptr, 0);};

    static Surface *load_read_only(const packed_image *image);
    /// @brief As load_read_only(const packed_image *), taking the asset bytes.
    /// @param image The asset bytes; must stay valid while the surface is used.
    /// @return The surface, or nullptr when the data is not an unpacked (`SPRITERW`) image.
    static Surface *load_read_only(const uint8_t *image) {return load_read_only((packed_image *)image);};

    /// @brief Write the surface to a file. The extension picks the format: `.bmp` or `.blim` (raw packed image).
    /// @param filename Path relative to the game's data root.
    /// @return false for another extension or when the file cannot be written.
    bool save(const std::string &filename);

    // helpers to retrieve pointer to pixel
    /// @brief Address of the pixel at a rectangle's top-left corner. No bounds check.
    __attribute__((always_inline)) inline uint8_t* ptr(const Rect &r)   { return data + r.x * pixel_stride + r.y * row_stride; }
    /// @brief Address of a pixel. No bounds check.
    __attribute__((always_inline)) inline uint8_t* ptr(const Point &p)  { return data + p.x * pixel_stride + p.y * row_stride; }
    /// @brief Address of the pixel at (x, y). No bounds check.
    __attribute__((always_inline)) inline uint8_t* ptr(int32_t x, int32_t y) { return data + x * pixel_stride + y * row_stride; }

    /// @brief Index of a rectangle's top-left pixel, counting along rows.
    __attribute__((always_inline)) inline uint32_t offset(const Rect &r) { return r.x + r.y * bounds.w; }
    /// @brief Index of a pixel, counting along rows.
    __attribute__((always_inline)) inline uint32_t offset(const Point &p) { return p.x + p.y * bounds.w; }
    /// @brief Index of the pixel at (x, y), counting along rows.
    __attribute__((always_inline)) inline uint32_t offset(int32_t x, int32_t y) { return x + y * bounds.w; }

    void generate_mipmaps(uint8_t depth);

    /// @brief Read a pixel by index (see offset()).
    /// @return The colour (for paletted surfaces, the palette entry's colour).
    Pen get_pixel(uint32_t offset) {return pgf(this, offset);}
    /// @brief Read a pixel. No bounds check.
    /// @return The colour (for paletted surfaces, the palette entry's colour).
    Pen get_pixel(Point p) {return pgf(this, offset(p));}

    void clear();
    void pixel(const Point &p);
    void v_span(Point p, int16_t c);
    void h_span(Point p, int16_t c);
    void rectangle(const Rect &r);
    void circle(const Point &c, int32_t r);

    void line(const Point&p1, const Point&p2);
    void triangle(Point p1, Point p2, Point p3);
    void polygon(std::vector<Point> p);

    void text(std::string_view message, const Font &font, const Rect &r, bool variable = true, TextAlign align = TextAlign::top_left);
    void text(std::string_view message, const Font &font, const Point &p, bool variable = true, TextAlign align = TextAlign::top_left);
    Size measure_text(std::string_view message, const Font &font, bool variable = true);
    std::string wrap_text(std::string_view message, int32_t width, const Font &font, bool variable = true, bool words = true);

    /*void outline_circle(const point &c, int32_t r);

    */
    void blit(Surface *src, Rect src_r, Point dst_p);
    void blit(Surface *src, const Rect &src_r, const Point &dst_p, int transforms);

    void stretch_blit(Surface *src, const Rect &src_r, const Rect &dst_r);
    void stretch_blit(Surface *src, const Rect &src_r, const Rect &dst_r, int transforms);

    void stretch_blit_vspan(Surface *src, Point uv, uint16_t sc, Point p, int16_t dc);

    void custom_blend(Surface *src, Rect r, Point p, std::function<void(uint8_t *psrc, uint8_t *pdest, int16_t c)> f);
    void custom_modify(Rect r, std::function<void(uint8_t *p, int16_t c)> f);
    void watermark();


    // origin           (optional - default 0, 0)
    // span repeat x/y  (optional - default 1, 1)
    // scale            (optional - default 1)

    //void sprite(spritesheet &ss, uint16_t index, point pos, size span = size(1, 1), point origin = point(0, 0), float scale = 1.0f);
    //void sprite(spritesheet &ss, point sprite, point position, sprite_p &properties);

    Rect sprite_bounds(uint16_t index);
    Rect sprite_bounds(const Point &p);
    Rect sprite_bounds(const Rect &r);

    void sprite(const Rect &sprite, const Point &position, uint8_t transform = 0);
    void sprite(const Point &sprite, const Point &position, uint8_t transform = 0);
    void sprite(uint16_t sprite, const Point &position, uint8_t transform = 0);

    void sprite(const Rect &sprite, const Point &position, const Point &origin, uint8_t transform = 0);
    void sprite(const Point &sprite, const Point &position, const Point &origin, uint8_t transform = 0);
    void sprite(uint16_t sprite, const Point &position, const Point &origin, uint8_t transform = 0);

    void sprite(const Rect &sprite, const Point &position, const Point &origin, const Vec2 &scale, uint8_t transform = 0);
    void sprite(const Point &sprite, const Point &position, const Point &origin, const Vec2 &scale, uint8_t transform = 0);
    void sprite(uint16_t sprite, const Point &position, const Point &origin, const Vec2 &scale, uint8_t transform = 0);

    void sprite(const Rect &sprite, const Point &position, const Point &origin, float scale, uint8_t transform = 0);
    void sprite(const Point &sprite, const Point &position, const Point &origin, float scale, uint8_t transform = 0);
    void sprite(uint16_t sprite, const Point &position, const Point &origin, float scale, uint8_t transform = 0);

    //extern void texture_triangle(int32_t x1, int32_t y1, int32_t u1, int32_t v1, int32_t x2, int32_t y2, int32_t u2, int32_t v2, int32_t x3, int32_t y3, int32_t u3, int32_t v3);

    /*
      blitting methods
    */
    //extern void blit(rgba *src, int16_t sx, int16_t sy, int16_t sw, int16_t w, int16_t h, int16_t dx, int16_t dy, bool hflip);
  /*  void blit(surface *src, rect from, const point &to, uint8_t flip = 0);
    void vertical_scale_span_blit(const point &p, const uint16_t length, surface *texture, const point &st, const point &et);*/
  };

  /// @brief Draw only the border of a rectangle, `thickness` pixels wide and inside `bounds`.
  ///
  /// Respects the target's clip and leaves its pen unchanged. A border wider than half the rectangle fills it.
  /// @param target Surface to draw on.
  /// @param bounds Outer edge of the border.
  /// @param pen Border colour.
  /// @param thickness Border width in pixels; nothing is drawn below 1.
  void draw_outline(Surface &target, Rect bounds, Pen pen, int thickness = 1);

  /// @brief Fill a rectangle and draw a border `thickness` pixels wide inside it, as for a menu or dialogue panel.
  ///
  /// The fill covers only the area inside the border, so translucent pens do not overlap. Respects the target's
  /// clip and leaves its pen unchanged.
  /// @param target Surface to draw on.
  /// @param bounds Outer edge of the panel.
  /// @param border Border colour.
  /// @param fill Colour inside the border.
  /// @param thickness Border width in pixels; below 1 the whole panel is filled.
  void draw_frame(Surface &target, Rect bounds, Pen border, Pen fill, int thickness = 1);

}
