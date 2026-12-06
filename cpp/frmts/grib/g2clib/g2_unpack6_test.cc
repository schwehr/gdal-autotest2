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
// Tests g2clib Section 6 bitmap unpacker (g2_unpack6.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_unpack6.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <memory>
#include <span>  // NOLINT

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;

TEST(G2Unpack6Test, UnpacksExplicitBitmapAndNoBitmapIndicators) {
  // Explicit 6-bit bitmap: 1, 0, 1, 1, 0, 1 -> MSB-first byte 0b10110100 =
  // 0xB4.
  std::array<unsigned char, 7> sec6 = {0, 0, 0, 7, 6, 0, 0xB4};
  g2int iofst = 0;
  g2int ibmap = -1;
  g2int* raw_bmap = nullptr;
  const g2int err =
      g2_unpack6(sec6.data(), sec6.size(), &iofst, 6, &ibmap, &raw_bmap);
  std::unique_ptr<g2int[], FreeDeleter> bmap_guard(raw_bmap);
  ASSERT_EQ(0, err);
  EXPECT_EQ(0, ibmap);
  EXPECT_EQ(6 * 8 + 6, iofst);
  ASSERT_NE(nullptr, raw_bmap);
  EXPECT_THAT(std::span<const g2int>(raw_bmap, 6),
              ElementsAre(1, 0, 1, 1, 0, 1));

  // ibmap = 255 (no bitmap) and ibmap = 254 (reuse previous) return 0 with
  // *bmap = nullptr.
  for (unsigned char ind : {254, 255}) {
    std::array<unsigned char, 6> empty_sec6 = {0, 0, 0, 6, 6, ind};
    iofst = 0;
    ibmap = -1;
    raw_bmap = nullptr;
    EXPECT_EQ(0, g2_unpack6(empty_sec6.data(), empty_sec6.size(), &iofst, 6,
                            &ibmap, &raw_bmap));
    EXPECT_EQ(ind, ibmap);
    EXPECT_EQ(nullptr, raw_bmap);
  }
}

TEST(G2Unpack6Test, RejectsBadSectionAndZeroPoints) {
  std::array<unsigned char, 7> sec6 = {0, 0, 0, 7, 6, 0, 0xFF};
  g2int iofst = 0;
  g2int ibmap = -1;
  g2int* raw_bmap = nullptr;

  // Wrong section number -> 2.
  sec6[4] = 7;
  EXPECT_EQ(2,
            g2_unpack6(sec6.data(), sec6.size(), &iofst, 6, &ibmap, &raw_bmap));
  sec6[4] = 6;

  // ibmap == 0 with ngpts == 0 -> 6 ("Bitmap not present" / invalid length).
  iofst = 0;
  EXPECT_EQ(6,
            g2_unpack6(sec6.data(), sec6.size(), &iofst, 0, &ibmap, &raw_bmap));
}

}  // namespace
}  // namespace autotest2
