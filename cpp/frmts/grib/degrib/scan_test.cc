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
// Tests degrib scan.c and scan.h.
// Note: XY2ScanIndex is compiled out (#if 0) in //third_party/gdal.
// See also:
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/scan.c
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/scan.h

#include "third_party/gdal/frmts/grib/degrib/degrib/scan.h"

#include <cstddef>
#include <set>
#include <utility>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"

namespace autotest2 {
namespace {

TEST(ScanTest, RowMajorNonBoustrophedonicModes) {
  constexpr sInt4 kNx = 3;
  constexpr sInt4 kNy = 2;

  // Scan 0x00: +x, -y (top-left across, moving downward).
  sInt4 x = 0;
  sInt4 y = 0;
  ScanIndex2XY(0, &x, &y, 0x00, kNx, kNy);
  EXPECT_EQ(1, x);
  EXPECT_EQ(2, y);
  ScanIndex2XY(2, &x, &y, 0x00, kNx, kNy);
  EXPECT_EQ(3, x);
  EXPECT_EQ(2, y);
  ScanIndex2XY(3, &x, &y, 0x00, kNx, kNy);
  EXPECT_EQ(1, x);
  EXPECT_EQ(1, y);

  // Scan GRIB2BIT_2 (0x40): +x, +y (standard bottom-left internal orientation).
  for (sInt4 row = 0; row < kNx * kNy; ++row) {
    ScanIndex2XY(row, &x, &y, GRIB2BIT_2, kNx, kNy);
    EXPECT_EQ((row % kNx) + 1, x);
    EXPECT_EQ((row / kNx) + 1, y);
  }

  // Scan GRIB2BIT_1 (0x80): -x, -y.
  ScanIndex2XY(0, &x, &y, GRIB2BIT_1, kNx, kNy);
  EXPECT_EQ(3, x);
  EXPECT_EQ(2, y);
  ScanIndex2XY(5, &x, &y, GRIB2BIT_1, kNx, kNy);
  EXPECT_EQ(1, x);
  EXPECT_EQ(1, y);
}

TEST(ScanTest, ColumnMajorAndBoustrophedonicModes) {
  constexpr sInt4 kNx = 3;
  constexpr sInt4 kNy = 4;

  // Col-major (+x, +y): GRIB2BIT_2 | GRIB2BIT_3 (0x60).
  sInt4 x = 0;
  sInt4 y = 0;
  ScanIndex2XY(0, &x, &y, GRIB2BIT_2 | GRIB2BIT_3, kNx, kNy);
  EXPECT_EQ(1, x);
  EXPECT_EQ(1, y);
  ScanIndex2XY(3, &x, &y, GRIB2BIT_2 | GRIB2BIT_3, kNx, kNy);
  EXPECT_EQ(1, x);
  EXPECT_EQ(4, y);
  ScanIndex2XY(4, &x, &y, GRIB2BIT_2 | GRIB2BIT_3, kNx, kNy);
  EXPECT_EQ(2, x);
  EXPECT_EQ(1, y);

  // Row-major boustrophedonic (+x/+y): GRIB2BIT_2 | GRIB2BIT_4 (0x50).
  // Row y=0 goes 1..3; row y=1 goes 3..1.
  ScanIndex2XY(3, &x, &y, GRIB2BIT_2 | GRIB2BIT_4, kNx, kNy);
  EXPECT_EQ(3, x);
  EXPECT_EQ(2, y);
  ScanIndex2XY(5, &x, &y, GRIB2BIT_2 | GRIB2BIT_4, kNx, kNy);
  EXPECT_EQ(1, x);
  EXPECT_EQ(2, y);

  // Col-major boustrophedonic (+x/+y): GRIB2BIT_2 | GRIB2BIT_3 | GRIB2BIT_4.
  // Col x=0 goes y=1..4; col x=1 goes y=4..1.
  constexpr uChar kColBoust = GRIB2BIT_2 | GRIB2BIT_3 | GRIB2BIT_4;
  ScanIndex2XY(4, &x, &y, kColBoust, kNx, kNy);
  EXPECT_EQ(2, x);
  EXPECT_EQ(4, y);
  ScanIndex2XY(7, &x, &y, kColBoust, kNx, kNy);
  EXPECT_EQ(2, x);
  EXPECT_EQ(1, y);
}

TEST(ScanTest, All16ScanFlagsFormBijectionOntoGrid) {
  for (const auto& [nx, ny] :
       {std::pair<sInt4, sInt4>{3, 4}, std::pair<sInt4, sInt4>{4, 3}}) {
    for (int mode = 0; mode < 16; ++mode) {
      const uChar scan = static_cast<uChar>(mode << 4);
      std::set<std::pair<sInt4, sInt4>> seen;
      for (sInt4 row = 0; row < nx * ny; ++row) {
        sInt4 x = 0;
        sInt4 y = 0;
        ScanIndex2XY(row, &x, &y, scan, nx, ny);
        EXPECT_GE(x, 1);
        EXPECT_LE(x, nx);
        EXPECT_GE(y, 1);
        EXPECT_LE(y, ny);
        seen.emplace(x, y);
      }
      EXPECT_EQ(static_cast<size_t>(nx * ny), seen.size());
    }
  }
}

// TODO(b/335317901): Test invalid/non-rectangular dimensions if ScanIndex2XY
// adds error handling.

}  // namespace
}  // namespace autotest2
