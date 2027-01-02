// Small RGBA PNG files for tests, with an uncompressed zlib stream, so the production loader decodes them.
#pragma once

#include <cstdint>
#include <string>

namespace test_support {
  inline void be32(std::string &out, uint32_t value) {
    for(int shift = 24; shift >= 0; shift -= 8) out += char(value >> shift);
  }
  inline void png_chunk(std::string &png, const std::string &type, const std::string &bytes) {
    be32(png, uint32_t(bytes.size()));
    uint32_t crc = 0xffffffff;
    for(unsigned char byte : type + bytes) {
      crc ^= byte;
      for(int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    png += type; png += bytes; be32(png, ~crc);
  }
  /// @brief Encode an image of less than 64 KB.
  /// @param width Width in pixels.
  /// @param height Height in pixels.
  /// @param pixel Called with x and y; returns four channels.
  /// @return The file's bytes.
  template<class Pixel>
  std::string rgba_png(unsigned width, unsigned height, Pixel pixel) {
    std::string result = "\x89PNG\r\n\x1a\n", header, pixels;
    be32(header, width); be32(header, height);
    header += char(8); header += char(6); header.append(3, '\0');
    png_chunk(result, "IHDR", header);
    for(unsigned y = 0; y < height; ++y) {
      pixels += '\0';
      for(unsigned x = 0; x < width; ++x) for(const auto channel : pixel(x, y)) pixels += char(channel);
    }
    std::string deflate = "\x78\x01";
    deflate += char(1);
    const uint16_t length = uint16_t(pixels.size()), inverse = uint16_t(~length);
    deflate += char(length); deflate += char(length >> 8); deflate += char(inverse); deflate += char(inverse >> 8);
    deflate += pixels;
    uint32_t a = 1, c = 0;
    for(unsigned char byte : pixels) { a = (a + byte) % 65521; c = (c + a) % 65521; }
    be32(deflate, (c << 16) | a);
    png_chunk(result, "IDAT", deflate); png_chunk(result, "IEND", {});
    return result;
  }
}
