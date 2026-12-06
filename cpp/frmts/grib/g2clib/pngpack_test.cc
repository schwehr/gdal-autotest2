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
// Tests g2clib PNG packer (pngpack.c).
// Note: google3 builds GDAL with USE_PNG enabled (//third_party/gdal/BUILD).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/pngpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(PngPackTest, HandlesConstantFields) {
  std::array<g2float, 4> const_fld = {15.5f, 15.5f, 15.5f, 15.5f};
  std::array<unsigned char, 64> cpack{};

  // dscale == 1.0 (D=0).
  std::array<g2int, 5> tmpl0 = {0, 0, 0, 8, 0};
  g2int lcpack = -1;
  pngpack(const_fld.data(), 2, 2, tmpl0.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(0, tmpl0[3]);
  EXPECT_FLOAT_EQ(15.5f,
                  std::bit_cast<g2float>(static_cast<uint32_t>(tmpl0[0])));

  // dscale != 1.0 (D=1 -> resets E/D to 0).
  std::array<g2int, 5> tmpl1 = {0, 2, 1, 8, 0};
  lcpack = -1;
  pngpack(const_fld.data(), 2, 2, tmpl1.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(0, tmpl1[1]);
  EXPECT_EQ(0, tmpl1[2]);
  EXPECT_EQ(0, tmpl1[3]);
}

TEST(PngPackTest, PacksAndRoundTripsAllBitDepthsAndBinaryScale) {
  struct DepthCase {
    g2float max_val;
    g2int bscale;
    g2int expected_nbits;
  };
  constexpr auto kCases = std::to_array<DepthCase>({
      {.max_val = 100.0f, .bscale = 0, .expected_nbits = 8},
      {.max_val = 1000.0f, .bscale = 0, .expected_nbits = 16},
      {.max_val = 100000.0f, .bscale = 0, .expected_nbits = 24},
      {.max_val = 20000000.0f, .bscale = 0, .expected_nbits = 32},
      // Non-zero binary scaling (bscale = -1 -> step = 0.5).
      {.max_val = 20.0f, .bscale = -1, .expected_nbits = 8},
  });

  for (const DepthCase& c : kCases) {
    SCOPED_TRACE(c.expected_nbits);
    std::array<g2float, 6> fld = {0.0f,          1.0f, 2.0f,
                                  c.max_val / 2, 3.0f, c.max_val};
    std::array<g2int, 5> idrstmpl = {0, c.bscale, 0, 0, 0};
    std::vector<unsigned char> cpack(512, 0);
    g2int lcpack = 0;
    pngpack(fld.data(), 3, 2, idrstmpl.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 8);
    EXPECT_EQ(c.expected_nbits, idrstmpl[3]);
    EXPECT_EQ(0, idrstmpl[4]);

    std::array<g2float, 6> decoded{};
    ASSERT_EQ(
        0, pngunpack(cpack.data(), lcpack, idrstmpl.data(), 6, decoded.data()));
    // Quantization step is 2^bscale (<= 1.0 here), so max error is <= 0.5.
    for (size_t i = 0; i < fld.size(); ++i) {
      EXPECT_NEAR(fld[i], decoded[i], 0.5f);
    }
  }
}

}  // namespace
}  // namespace autotest2
