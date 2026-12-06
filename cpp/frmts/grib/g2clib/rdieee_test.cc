// Copyright 2026 Google LLC
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Tests g2clib 32-bit IEEE float decoder (rdieee.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/rdieee.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(RdIeeeTest, ZeroLengthIsNoOp) {
  std::array<g2int, 1> in = {0x3F800000};
  std::array<g2float, 1> out = {42.0f};
  rdieee(in.data(), out.data(), 0);
  EXPECT_FLOAT_EQ(42.0f, out[0]);
}

TEST(RdIeeeTest, DecodesNormalSubnormalZeroAndExp255) {
  struct DecodeCase {
    uint32_t bits;
    g2float expected;
  };
  constexpr auto kCases = std::to_array<DecodeCase>({
      // +0.0 and -0.0 (iexp == 0, imant == 0)
      {.bits = 0x00000000u, .expected = 0.0f},
      {.bits = 0x80000000u, .expected = -0.0f},
      // Positive and negative subnormals (iexp == 0, imant != 0)
      {.bits = 0x00400000u, .expected = std::bit_cast<float>(0x00400000u)},
      {.bits = 0x80400000u, .expected = std::bit_cast<float>(0x80400000u)},
      // Normal positive and negative values (0 < iexp < 255)
      {.bits = 0x3F800000u, .expected = 1.0f},
      {.bits = 0xBF800000u, .expected = -1.0f},
      {.bits = 0xC0400000u, .expected = -3.0f},
      {.bits = 0x42F6E979u, .expected = std::bit_cast<float>(0x42F6E979u)},
      // Special iexp == 255 maps to +/-1E+37f in g2clib.
      {.bits = 0x7F800000u, .expected = 1.0e37f},
      {.bits = 0xFF800000u, .expected = -1.0e37f},
  });

  std::array<g2int, kCases.size()> encoded{};
  for (size_t i = 0; i < kCases.size(); ++i) {
    encoded[i] = static_cast<g2int>(kCases[i].bits);
  }
  std::array<g2float, kCases.size()> decoded{};
  rdieee(encoded.data(), decoded.data(), static_cast<g2int>(kCases.size()));

  for (size_t i = 0; i < kCases.size(); ++i) {
    EXPECT_FLOAT_EQ(kCases[i].expected, decoded[i]) << "index=" << i;
  }
  // Distinguish signed zero bit patterns for +0.0 and -0.0.
  EXPECT_EQ(0x00000000u, std::bit_cast<uint32_t>(decoded[0]));
  EXPECT_EQ(0x80000000u, std::bit_cast<uint32_t>(decoded[1]));
}

}  // namespace
}  // namespace autotest2
