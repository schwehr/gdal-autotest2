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
// Tests g2clib Glahn group-partitioning algorithm (pack_gp.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/pack_gp.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <vector>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(PackGpTest, PartitionsConstantSteppedAndMissingFields) {
  std::vector<g2int> ic(80, 5);
  // Segment 0..19: constant (5)
  // Segment 20..39: large ramp (1000..1950)
  // Segment 40..59: primary/secondary missing sentinels & negative values
  // Segment 60..79: mixed small jumps
  for (int i = 20; i < 40; ++i) {
    ic[i] = 1000 + (i - 20) * 50;
  }
  constexpr g2int kMissP = 99999;
  constexpr g2int kMissS = 88888;
  for (int i = 40; i < 60; ++i) {
    ic[i] = (i % 2 == 0) ? kMissP : kMissS;
  }
  for (int i = 60; i < 80; ++i) {
    ic[i] = (i % 3) * 4;
  }

  for (g2int is523 : {0, 1, 2}) {
    for (g2int minpk : {4, 10}) {
      SCOPED_TRACE(is523 * 100 + minpk);
      std::vector<g2int> data = ic;
      if (is523 == 0) {
        for (int i = 40; i < 60; ++i) {
          data[i] = (i - 40) * 2;
        }
      } else if (is523 == 1) {
        for (int i = 40; i < 60; ++i) {
          if (data[i] == kMissS) {
            data[i] = kMissP;
          }
        }
      }
      g2int kfildo = 6;
      g2int nxy = static_cast<g2int>(data.size());
      g2int is523_arg = is523;
      g2int minpk_arg = minpk;
      g2int inc = 1;
      g2int missp = kMissP;
      g2int misss = kMissS;
      g2int ndg = nxy;
      std::vector<g2int> jmin(ndg, 0);
      std::vector<g2int> jmax(ndg, 0);
      std::vector<g2int> lbit(ndg, 0);
      std::vector<g2int> nov(ndg, 0);
      g2int lx = 0;
      g2int ibit = 0;
      g2int jbit = 0;
      g2int kbit = 0;
      g2int novref = 0;
      g2int lbitref = 0;
      g2int ier = -1;

      pack_gp(&kfildo, data.data(), &nxy, &is523_arg, &minpk_arg, &inc, &missp,
              &misss, jmin.data(), jmax.data(), lbit.data(), nov.data(), &ndg,
              &lx, &ibit, &jbit, &kbit, &novref, &lbitref, &ier);
      EXPECT_EQ(0, ier);
      EXPECT_GT(lx, 0);
      g2int sum_nov = 0;
      for (g2int g = 0; g < lx; ++g) {
        sum_nov += nov[g] + novref;
      }
      EXPECT_EQ(nxy, sum_nov);
    }
  }
}

TEST(PackGpTest, ReportsErrorWhenGridTooSmallOrGroupCapacityExceeded) {
  std::array<g2int, 4> ic = {1, 2, 3, 4};
  g2int kfildo = 6;
  g2int nxy = 4;  // smaller than minpk = 10 -> reduce() returns ier = 714
  g2int is523 = 0;
  g2int minpk = 10;
  g2int inc = 1;
  g2int missp = 0;
  g2int misss = 0;
  g2int ndg = 4;
  std::vector<g2int> jmin(ndg, 0);
  std::vector<g2int> jmax(ndg, 0);
  std::vector<g2int> lbit(ndg, 0);
  std::vector<g2int> nov(ndg, 0);
  g2int lx = 0;
  g2int ibit = 0;
  g2int jbit = 0;
  g2int kbit = 0;
  g2int novref = 0;
  g2int lbitref = 0;
  g2int ier = 0;

  pack_gp(&kfildo, ic.data(), &nxy, &is523, &minpk, &inc, &missp, &misss,
          jmin.data(), jmax.data(), lbit.data(), nov.data(), &ndg, &lx, &ibit,
          &jbit, &kbit, &novref, &lbitref, &ier);
  EXPECT_EQ(714, ier);

  // ndg too small (1) for multi-group 16-element oscillating sequence -> ier =
  // 716 (minpk increased).
  nxy = 16;
  minpk = 2;
  ndg = 1;
  ier = 0;
  jmin.assign(ndg, 0);
  jmax.assign(ndg, 0);
  lbit.assign(ndg, 0);
  nov.assign(ndg, 0);
  std::array<g2int, 16> osc = {0,    1000, 0,    1000, 0, 1, 0, 1,
                               5000, 0,    5000, 0,    2, 3, 2, 3};
  pack_gp(&kfildo, osc.data(), &nxy, &is523, &minpk, &inc, &missp, &misss,
          jmin.data(), jmax.data(), lbit.data(), nov.data(), &ndg, &lx, &ibit,
          &jbit, &kbit, &novref, &lbitref, &ier);
  EXPECT_EQ(716, ier);
}

}  // namespace
}  // namespace autotest2
