#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace sdk {
  /// @brief Stable one-based native tile references (0 is empty).
  class TileProps {
  public:
    /// @brief Read legacy BTP1 or sparse BTP2. Failure leaves the live table unchanged.
    /// @param data File bytes.
    /// @param size Bytes in data.
    /// @param schema Property-name schema the file must have been written for; a mismatch is rejected.
    /// @return false for a bad header, schema, size or unsorted table.
    bool load(const uint8_t *data, std::size_t size, uint64_t schema) {
      if(!data || size < 12 || data[0] != 'B' || data[1] != 'T' || data[2] != 'P' ||
         (data[3] != '1' && data[3] != '2')) return false;
      for(unsigned i = 0; i < 8; ++i)
        if(data[4 + i] != static_cast<uint8_t>(schema >> (8 * i))) return false;
      std::vector<std::pair<uint32_t, uint32_t>> flags;
      if(data[3] == '1') {
        if(size != 12 + 256 * 4 || read_word(data + 12)) return false;
        for(uint32_t ref = 1; ref < 256; ++ref) {
          const auto mask = read_word(data + 12 + ref * 4);
          if(mask) flags.emplace_back(ref, mask);
        }
      } else {
        if(size < 16) return false;
        const auto count = read_word(data + 12);
        if(count > 4u * 1024 * 1024 || size != 16 + uint64_t(count) * 8) return false;
        flags.reserve(count);
        uint32_t previous = 0;
        for(uint32_t i = 0; i < count; ++i) {
          const auto ref = read_word(data + 16 + size_t(i) * 8), mask = read_word(data + 20 + size_t(i) * 8);
          if(ref <= previous) return false;
          previous = ref;
          if(mask) flags.emplace_back(ref, mask);
        }
      }
      flags_ = std::move(flags);
      return true;
    }

    /// @brief Replace the table with masks built in memory.
    /// @param flags (ref, mask) pairs sorted by ref, without zero masks.
    void assign(std::vector<std::pair<uint32_t, uint32_t>> flags) { flags_ = std::move(flags); }

    /// @brief Bytes the table owns.
    /// @return The table's heap storage in bytes.
    std::size_t memory_size() const { return flags_.capacity() * sizeof(flags_[0]); }

    /// @brief All property bits of a tile.
    /// @param ref One-based tile reference.
    /// @return The mask; 0 for empty or unknown tiles.
    uint32_t mask(uint32_t ref) const {
      const auto found = std::lower_bound(flags_.begin(), flags_.end(), ref,
        [](const auto &entry, uint32_t key) { return entry.first < key; });
      return found == flags_.end() || found->first != ref ? 0 : found->second;
    }

    /// @brief Test whether a tile has every requested property bit.
    /// @param ref One-based tile reference.
    /// @param flags One or more property bits.
    /// @return false when flags is empty or any bit is missing.
    template<class Flag> bool has(uint32_t ref, Flag flags) const {
      const auto requested = static_cast<uint32_t>(flags);
      return requested && (mask(ref) & requested) == requested;
    }

  private:
    static uint32_t read_word(const uint8_t *bytes) {
      return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
    }
    std::vector<std::pair<uint32_t, uint32_t>> flags_;
  };
}
