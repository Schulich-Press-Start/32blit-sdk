#include <gtest/gtest.h>
#include <array>
#include <vector>
#include "tile_props.hpp"

namespace {
  void put_word(std::vector<uint8_t> &out, uint32_t word) {
    for(unsigned shift = 0; shift < 32; shift += 8) out.push_back(uint8_t(word >> shift));
  }
}

TEST(TileProps, LegacyTableRejectsIncompatibleDataWithoutReplacingLiveFlags) {
  sdk::TileProps props;
  std::array<uint8_t, 12 + 256 * 4> bytes{'B', 'T', 'P', '1', 42};
  bytes[12 + 255 * 4 + 3] = 128;
  ASSERT_TRUE(props.load(bytes.data(), bytes.size(), 42));
  EXPECT_TRUE(props.has(255, uint32_t{1} << 31));
  EXPECT_FALSE(props.has(256, uint32_t{1} << 31));
  EXPECT_FALSE(props.has(0, uint32_t{1} << 31));
  EXPECT_FALSE(props.has(255, 0));
  EXPECT_FALSE(props.has(255, (uint32_t{1} << 31) | 1));

  bytes.back() = 0;
  EXPECT_FALSE(props.load(bytes.data(), bytes.size(), 43));
  EXPECT_FALSE(props.load(bytes.data(), bytes.size() - 1, 42));
  bytes[12] = 1;
  EXPECT_FALSE(props.load(bytes.data(), bytes.size(), 42));
  EXPECT_EQ(props.mask(255), uint32_t{1} << 31);
}

TEST(TileProps, SparseTableReadsFullWidthReferencesAndRejectsBadDataWithoutReplacingLiveFlags) {
  std::vector<uint8_t> bytes{'B','T','P','2',42,0,0,0,0,0,0,0};
  put_word(bytes,2); put_word(bytes,70000); put_word(bytes,5); put_word(bytes,UINT32_MAX); put_word(bytes,8);
  sdk::TileProps props; ASSERT_TRUE(props.load(bytes.data(),bytes.size(),42));
  EXPECT_TRUE(props.has(70000,5)); EXPECT_TRUE(props.has(UINT32_MAX,8)); EXPECT_EQ(props.mask(0),0u);
  auto invalid = bytes; invalid[24] = 1; invalid[25] = invalid[26] = invalid[27] = 0;
  EXPECT_FALSE(props.load(invalid.data(),invalid.size(),42)); EXPECT_EQ(props.mask(UINT32_MAX),8u);
  EXPECT_FALSE(props.load(bytes.data(),bytes.size()-1,42)); EXPECT_EQ(props.mask(70000),5u);
}
