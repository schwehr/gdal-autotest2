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
// Tests g2clib spectral complex unpacker (specunpack.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/specunpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::FloatNear;

TEST(SpecUnpackTest, UnpacksUnscaledSubsetAndLaplacianScaledTail) {
  // Pentagonal truncation (JJ=2, KK=2, MM=2):
  //   m=0: n=0,1,2 (3 pairs)
  //   m=1: n=1,2   (2 pairs)
  //   m=2: n=2     (1 pair)
  // Total = 6 complex pairs = 12 floats.
  // Unpacked subset (Js=1, Ks=1, Ms=1): m=0 (n=0,1), m=1 (n=1) => 3 pairs = 6
  // floats stored directly in IEEE format at start of cpack.
  // Remaining 6 floats are simple-packed (scaled by (n*(n+1))^-P).
  std::vector<g2float> raw_tail = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
  std::array<g2int, 5> sim_drs = {0, 0, 1, 8, 0};
  std::array<unsigned char, 64> packed_tail{};
  g2int lcpack = 0;
  simpack(raw_tail.data(), 6, sim_drs.data(), packed_tail.data(), &lcpack);
  ASSERT_GT(lcpack, 0);

  std::vector<unsigned char> cpack;
  for (float v : {100.0f, 0.0f, 10.0f, -1.0f, 5.0f, 2.0f}) {
    AppendIeeeFloatBE(v, cpack);
  }
  cpack.insert(cpack.end(), packed_tail.begin(), packed_tail.begin() + lcpack);

  // Laplacian scaling P = idrstmpl[4] = 1000000 (tscale = 1.0 -> (n*(n+1))^-1),
  // Js = [5]=1, Ks = [6]=1, Ms = [7]=1, Ts = [8]=6, unpacked precision [9]=1.
  std::array<g2int, 10> drs = {
      sim_drs[0], sim_drs[1], sim_drs[2], sim_drs[3], 1000000, 1, 1, 1, 6, 1};
  std::array<g2float, 12> out{};
  ASSERT_EQ(0, specunpack(cpack.data(), drs.data(), 12, 2, 2, 2, out.data()));

  // Unpacked IEEE subset entries.
  EXPECT_FLOAT_EQ(100.0f, out[0]);
  EXPECT_FLOAT_EQ(0.0f, out[1]);
  EXPECT_FLOAT_EQ(10.0f, out[2]);
  EXPECT_FLOAT_EQ(-1.0f, out[3]);
  EXPECT_FLOAT_EQ(5.0f, out[6]);
  EXPECT_FLOAT_EQ(2.0f, out[7]);

  // Tail entry (m=0, n=2) has factor (2*3)^(-1) = 1/6.
  EXPECT_THAT(out[4], FloatNear(1.0f / 6.0f, 0.05f));
  EXPECT_THAT(out[5], FloatNear(2.0f / 6.0f, 0.05f));
  EXPECT_THAT(out[8], FloatNear(3.0f / 6.0f, 0.05f));
  EXPECT_THAT(out[9], FloatNear(4.0f / 6.0f, 0.05f));
  EXPECT_THAT(out[10], FloatNear(5.0f / 6.0f, 0.05f));
  EXPECT_THAT(out[11], FloatNear(6.0f / 6.0f, 0.05f));

  // Unsupported idrstmpl[9] != 1 (64/128-bit float indicator) -> -3 & zeros.
  drs[9] = 2;
  std::array<g2float, 12> err_out{};
  err_out.fill(99.0f);
  EXPECT_EQ(-3,
            specunpack(cpack.data(), drs.data(), 12, 2, 2, 2, err_out.data()));
  EXPECT_FLOAT_EQ(0.0f, err_out[0]);
}

TEST(SpecUnpackTest, UnpacksRhomboidalSubSpectrum) {
  // Rhomboidal: JJ=1, KK=2, MM=1 (Nm = 1+m => m=0: n=0,1; m=1: n=1,2) = 4
  // pairs = 8 floats; Js=0, Ks=1, Ms=1 (Ns = m => m=0: n=0; m=1: n=1) = 2 pairs
  // = 4 unpacked floats.
  std::vector<g2float> raw_tail = {2.0f, 4.0f, 6.0f, 8.0f};
  std::array<g2int, 5> sim_drs = {0, 0, 1, 8, 0};
  std::array<unsigned char, 64> packed_tail{};
  g2int lcpack = 0;
  simpack(raw_tail.data(), 4, sim_drs.data(), packed_tail.data(), &lcpack);
  ASSERT_GT(lcpack, 0);

  std::vector<unsigned char> cpack;
  for (float v : {11.0f, 12.0f, 13.0f, 14.0f}) {
    AppendIeeeFloatBE(v, cpack);
  }
  cpack.insert(cpack.end(), packed_tail.begin(), packed_tail.begin() + lcpack);

  std::array<g2int, 10> drs = {
      sim_drs[0], sim_drs[1], sim_drs[2], sim_drs[3], 1000000, 0, 1, 1, 4, 1};
  std::array<g2float, 8> out{};
  ASSERT_EQ(0, specunpack(cpack.data(), drs.data(), 8, 1, 2, 1, out.data()));
  EXPECT_FLOAT_EQ(11.0f, out[0]);
  EXPECT_FLOAT_EQ(12.0f, out[1]);
  EXPECT_THAT(out[2], FloatNear(1.0f, 0.05f));  // (m=0,n=1) factor 1/2
  EXPECT_THAT(out[3], FloatNear(2.0f, 0.05f));
  EXPECT_FLOAT_EQ(13.0f, out[4]);
  EXPECT_FLOAT_EQ(14.0f, out[5]);
  EXPECT_THAT(out[6], FloatNear(1.0f, 0.05f));  // (m=1,n=2) factor 1/6
  EXPECT_THAT(out[7], FloatNear(8.0f / 6.0f, 0.05f));
}

}  // namespace
}  // namespace autotest2
