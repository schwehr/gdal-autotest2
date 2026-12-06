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
// Tests g2clib 32-bit IEEE float encoder (mkieee.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/mkieee.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>  // NOLINT

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;

TEST(MkIeeeTest, ZeroLengthIsNoOp) {
  std::array<g2float, 1> in = {1.0f};
  std::array<g2int, 1> out = {12345};
  mkieee(in.data(), out.data(), 0);
  EXPECT_EQ(12345, out[0]);
}

TEST(MkIeeeTest, EncodesZeroPositiveNegativeAndSubnormals) {
  struct IeeeCase {
    g2float input;
    uint32_t expected_bits;
  };
  constexpr auto kCases = std::to_array<IeeeCase>({
      {.input = 0.0f, .expected_bits = 0x00000000u},
      // Upstream quirk: mkieee() treats -0.0f as unsigned zero (+0.0f).
      {.input = -0.0f, .expected_bits = 0x00000000u},
      {.input = 1.0f, .expected_bits = 0x3F800000u},
      {.input = -1.0f, .expected_bits = 0xBF800000u},
      {.input = 0.5f, .expected_bits = 0x3F000000u},
      {.input = -0.125f, .expected_bits = 0xBE000000u},
      {.input = 123.456f, .expected_bits = std::bit_cast<uint32_t>(123.456f)},
      {.input = -42.25f, .expected_bits = 0xC2290000u},
      // Subnormal triggers n < -127 -> iexp = 0 branch.
      {.input = 1e-40f, .expected_bits = std::bit_cast<uint32_t>(1e-40f)},
      {.input = -1e-40f, .expected_bits = std::bit_cast<uint32_t>(-1e-40f)},
      {.input = std::numeric_limits<float>::max(),
       .expected_bits =
           std::bit_cast<uint32_t>(std::numeric_limits<float>::max())},
  });

  std::array<g2float, kCases.size()> inputs{};
  for (size_t i = 0; i < kCases.size(); ++i) {
    inputs[i] = kCases[i].input;
  }
  std::array<g2int, kCases.size()> encoded{};
  mkieee(inputs.data(), encoded.data(), static_cast<g2int>(kCases.size()));

  for (size_t i = 0; i < kCases.size(); ++i) {
    EXPECT_EQ(static_cast<g2int>(kCases[i].expected_bits), encoded[i])
        << "index=" << i << " input=" << kCases[i].input;
  }

  std::array<g2float, kCases.size()> decoded{};
  rdieee(encoded.data(), decoded.data(), static_cast<g2int>(kCases.size()));
  for (size_t i = 0; i < kCases.size(); ++i) {
    EXPECT_FLOAT_EQ(kCases[i].input, decoded[i]) << "index=" << i;
  }
}

TEST(MkIeeeTest, PreservesTrailingElements) {
  std::array<g2float, 2> in = {2.5f, -7.75f};
  std::array<g2int, 3> out = {0, 0, -999};
  mkieee(in.data(), out.data(), 2);
  EXPECT_THAT(std::span<const g2int>(out),
              ElementsAre(0x40200000, static_cast<g2int>(0xC0F80000u), -999));
}

}  // namespace
}  // namespace autotest2
