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
// Tests g2clib group reference/width reduction helper (reduce.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/reduce.c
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

constexpr std::array<g2int, 31> MakePowersOfTwo() {
  std::array<g2int, 31> ibxx2{};
  for (int i = 0; i < 31; ++i) {
    ibxx2[i] = 1 << i;
  }
  return ibxx2;
}

TEST(ReduceTest, SplitsOversizedGroupsWhenPercentImprovementExceedsThreshold) {
  std::array<g2int, 31> ibxx2 = MakePowersOfTwo();

  // With lx = 30, nov = {524288, 0, ...} (kbit = 20) and small ibit/jbit = 1,
  // splitting group 0 at j = 18 (newboxt = 2 -> total 32 groups) reduces total
  // header bits from 660 to 640 (3.03% >= 2.0%), exercising full split logic.
  g2int kfildo = 6;
  g2int ndg = 64;
  g2int lx = 30;
  std::vector<g2int> jmin(ndg, 0);
  std::vector<g2int> jmax(ndg, 0);
  std::vector<g2int> lbit(ndg, 1);
  std::vector<g2int> nov(ndg, 0);
  nov[0] = 524288;
  jmax[0] = 1;

  g2int ibit = 1;
  g2int jbit = 1;
  g2int kbit = 20;
  g2int novref = 0;
  g2int ier = -1;

  reduce(&kfildo, jmin.data(), jmax.data(), lbit.data(), nov.data(), &lx, &ndg,
         &ibit, &jbit, &kbit, &novref, ibxx2.data(), &ier);
  EXPECT_EQ(0, ier);
  EXPECT_EQ(32, lx);
  EXPECT_EQ(18, kbit);
}

TEST(ReduceTest, HandlesZeroPercentImprovementAndErrorCodes714And715) {
  std::array<g2int, 31> ibxx2 = MakePowersOfTwo();
  g2int kfildo = 6;

  // 1. Capacity ndg = 31 exceeded when lx = 30 splits by +2 -> ier = 715.
  {
    g2int ndg = 31;
    g2int lx = 30;
    std::vector<g2int> jmin(ndg, 0);
    std::vector<g2int> jmax(ndg, 0);
    std::vector<g2int> lbit(ndg, 1);
    std::vector<g2int> nov(ndg, 0);
    nov[0] = 524288;
    g2int ibit = 1;
    g2int jbit = 1;
    g2int kbit = 20;
    g2int novref = 0;
    g2int ier = 0;

    reduce(&kfildo, jmin.data(), jmax.data(), lbit.data(), nov.data(), &lx,
           &ndg, &ibit, &jbit, &kbit, &novref, ibxx2.data(), &ier);
    EXPECT_EQ(715, ier);
  }

  // 2. kbit = 2 bypasses loop (j = kbit - 1 = 1 < 2), leaving jj = 0 -> 714.
  {
    g2int ndg = 8;
    g2int lx = 2;
    std::array<g2int, 8> jmin{};
    std::array<g2int, 8> jmax{};
    std::array<g2int, 8> lbit = {2, 2};
    std::array<g2int, 8> nov = {2, 2};
    g2int ibit = 2;
    g2int jbit = 2;
    g2int kbit = 2;
    g2int novref = 0;
    g2int ier = 0;

    reduce(&kfildo, jmin.data(), jmax.data(), lbit.data(), nov.data(), &lx,
           &ndg, &ibit, &jbit, &kbit, &novref, ibxx2.data(), &ier);
    EXPECT_EQ(714, ier);
  }

  // 3. Large ibit/jbit makes splitting suboptimal -> pimp < 2%, ier = 0, lx
  // unchanged.
  {
    g2int ndg = 8;
    g2int lx = 2;
    std::array<g2int, 8> jmin = {10, 20};
    std::array<g2int, 8> jmax = {25, 35};
    std::array<g2int, 8> lbit = {4, 4};
    std::array<g2int, 8> nov = {10, 12};
    g2int ibit = 12;
    g2int jbit = 4;
    g2int kbit = 4;
    g2int novref = 0;
    g2int ier = -1;

    reduce(&kfildo, jmin.data(), jmax.data(), lbit.data(), nov.data(), &lx,
           &ndg, &ibit, &jbit, &kbit, &novref, ibxx2.data(), &ier);
    EXPECT_EQ(0, ier);
    EXPECT_EQ(2, lx);
  }
}

}  // namespace
}  // namespace autotest2
