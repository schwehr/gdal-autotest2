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
// Tests g2clib integer exponentiation helper (int_power.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/int_power.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

struct PowerCase {
  double base;
  g2int exp;
  double expected;
};

TEST(IntPowerTest, ZeroAndPositiveExponents) {
  constexpr PowerCase kCases[] = {
      {.base = 2.0, .exp = 0, .expected = 1.0},
      {.base = 0.0, .exp = 0, .expected = 1.0},
      {.base = 0.0, .exp = 3, .expected = 0.0},
      {.base = 2.0, .exp = 1, .expected = 2.0},
      {.base = 2.0, .exp = 2, .expected = 4.0},
      {.base = 2.0, .exp = 10, .expected = 1024.0},
      {.base = 10.0, .exp = 3, .expected = 1000.0},
      {.base = -3.0, .exp = 3, .expected = -27.0},
      {.base = -3.0, .exp = 4, .expected = 81.0},
      {.base = 0.5, .exp = 3, .expected = 0.125},
  };
  for (const PowerCase& tc : kCases) {
    EXPECT_DOUBLE_EQ(tc.expected, int_power(tc.base, tc.exp))
        << "base=" << tc.base << " exp=" << tc.exp;
  }
}

TEST(IntPowerTest, NegativeExponents) {
  constexpr PowerCase kCases[] = {
      {.base = 2.0, .exp = -1, .expected = 0.5},
      {.base = 2.0, .exp = -4, .expected = 0.0625},
      {.base = 10.0, .exp = -2, .expected = 0.01},
      {.base = -2.0, .exp = -3, .expected = -0.125},
      {.base = -2.0, .exp = -2, .expected = 0.25},
      {.base = 0.5, .exp = -3, .expected = 8.0},
  };
  for (const PowerCase& tc : kCases) {
    EXPECT_DOUBLE_EQ(tc.expected, int_power(tc.base, tc.exp))
        << "base=" << tc.base << " exp=" << tc.exp;
  }
}

}  // namespace
}  // namespace autotest2
