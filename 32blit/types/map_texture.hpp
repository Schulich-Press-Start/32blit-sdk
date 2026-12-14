#pragma once

namespace blit {
  namespace detail {
    inline constexpr double map_sample_scale = 65536;
    inline double map_sample_fixed(double coordinate) { return std::trunc(coordinate * map_sample_scale); }
    inline int map_sample_index(double fixed, int count, bool repeat = false) {
      double index = std::floor(fixed / map_sample_scale);
      if(repeat) {
        index = std::fmod(index, count);
        if(index < 0) index += count;
      } else index = std::clamp<double>(index, 0, count - 1);
      return int(index);
    }
  }

  /// One continuous texture primitive, never a loop over image copies. Source and
  /// destination pixels are exposed separately so native/browser consumers share phase.
  template<class Visit>
  inline void for_each_map_texture_pixel(Size source_size, MapProjectionPoint image_position,
                                         MapProjectionRect viewport, Rect clip, Point destination,
                                         double scale, bool repeat_x, bool repeat_y, Visit &&visit) {
    if(source_size.w <= 0 || source_size.h <= 0 || viewport.empty() || clip.empty() ||
       !std::isfinite(image_position.x) || !std::isfinite(image_position.y) || !std::isfinite(scale) || scale <= 0) return;
    double left = std::max<double>(clip.x, destination.x), top = std::max<double>(clip.y, destination.y);
    double right = std::min(double(clip.x) + clip.w, double(destination.x) + viewport.w * scale);
    double bottom = std::min(double(clip.y) + clip.h, double(destination.y) + viewport.h * scale);
    if(!repeat_x) {
      left = std::max(left, std::round(double(destination.x) + (image_position.x - viewport.x) * scale));
      right = std::min(right, std::round(double(destination.x) + (image_position.x - viewport.x + source_size.w) * scale));
    }
    if(!repeat_y) {
      top = std::max(top, std::round(double(destination.y) + (image_position.y - viewport.y) * scale));
      bottom = std::min(bottom, std::round(double(destination.y) + (image_position.y - viewport.y + source_size.h) * scale));
    }
    if(!(right > left && bottom > top)) return;
    const int first_x = int(std::ceil(left)), first_y = int(std::ceil(top));
    const int end_x = int(std::ceil(right)), end_y = int(std::ceil(bottom));
    const bool translated = scale == 1;
    const auto phase = [translated](double camera, double origin, int extent, bool repeat, int destination) {
      if(translated) {
        const double offset = std::round(camera - origin - destination);
        return repeat ? std::fmod(offset, extent) : offset;
      }
      return repeat ? std::fmod(camera, extent) - std::fmod(origin, extent) : camera - origin;
    };
    const double phase_x = phase(viewport.x, image_position.x, source_size.w, repeat_x, destination.x);
    const double phase_y = phase(viewport.y, image_position.y, source_size.h, repeat_y, destination.y);
    // An unscaled texture uses an integer inverse translation. A transformed
    // nearest texture instead puts its device phase just before a fixed subpixel
    // boundary, then quantizes the inverse once per scanline (not per image copy).
    constexpr double device_phase = double(1) / detail::map_sample_scale;
    const double source_step = translated ? detail::map_sample_scale : detail::map_sample_fixed(double(1) / scale);
    const double start_x = translated ? (first_x + phase_x) * detail::map_sample_scale :
      detail::map_sample_fixed(phase_x + (double(first_x) - destination.x + detail::map_half - device_phase) / scale);
    for(int y = first_y; y < end_y; ++y) {
      const double source_y = translated ? (y + phase_y) * detail::map_sample_scale :
        detail::map_sample_fixed(phase_y + (double(y) - destination.y + detail::map_half - device_phase) / scale);
      const int sample_y = detail::map_sample_index(source_y, source_size.h, repeat_y);
      double source_x = start_x;
      for(int x = first_x; x < end_x; ++x, source_x += source_step)
        visit(Point(x, y), Point(detail::map_sample_index(source_x, source_size.w, repeat_x), sample_y));
    }
  }

  /// @brief Draw an image layer: one texture placed in the world, optionally repeating, seen through a viewport.
  /// @param dest Target surface; drawing respects its clip.
  /// @param source The image.
  /// @param image_position World pixel position of the image's top-left corner.
  /// @param viewport Visible area in world pixels.
  /// @param destination Where the viewport's top-left corner lands on dest.
  /// @param scale Destination pixels per world pixel; must be positive.
  /// @param repeat_x Repeat the image horizontally.
  /// @param repeat_y Repeat the image vertically.
  /// @param writer Optional pixel hook; null blends with dest's blend function.
  /// @param writer_context Passed to writer.
  inline void draw_map_texture(Surface &dest, Surface &source, MapProjectionPoint image_position,
                                MapProjectionRect viewport, Point destination = {}, double scale = 1,
                                bool repeat_x = true, bool repeat_y = true,
                                MapArtPixelWriter writer = nullptr, void *writer_context = nullptr) {
    const Rect clip = dest.clip.intersection({0, 0, dest.bounds.w, dest.bounds.h});
    for_each_map_texture_pixel(source.bounds, image_position, viewport, clip, destination, scale, repeat_x, repeat_y,
      [&](Point pixel, Point sample) {
        if(writer) writer(writer_context, dest, pixel, source.get_pixel(sample));
        else dest.bbf(&source, source.offset(sample), &dest, dest.offset(pixel), 1, 1);
      });
  }
}
