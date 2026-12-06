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
// Tests g2clib spectral complex packer (specpack.c).
// Notes:
//   - Upstream specpack() allocates malloc((JJ + MM) * sizeof(g2float)) while
//     looping n <= JJ + MM (specpack.c:60-63), causing a 4-byte heap buffer
//     overflow at pscale[JJ + MM]. Both tests are disabled outright rather than
//     executing UB under non-ASan builds or guarding with sanitizer #ifs.
//   - TODO: b/335317901 - File and link an upstream GDAL issue for the
//     off-by-one pscale allocation ((JJ + MM + 1) * sizeof(g2float)) in
//     specpack(), land the upstream fix/patch first, and re-enable these tests.
//   - Upstream specpack() calls mkieee(unpk, (g2int *)cpack, Ts) instead of
//     converting to big-endian bytes via sbits(), so the leading 4 * Ts bytes
//     in cpack are host-endian g2int values on little-endian CPUs while the
//     remaining bytes are big-endian simpack() output. Passing std::vector
//     backing memory ensures at least 4-byte alignment for that cast.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/specpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <vector>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

// TODO: b/335317901 - File and link an upstream GDAL issue and re-enable once
// specpack.c allocates (JJ + MM + 1) * sizeof(g2float) for pscale.
TEST(SpecPackTest, DISABLED_PacksTriangularSpectralField) {
  // Triangular truncation (JJ=3, KK=3, MM=2): 9 pairs = 18 floats.
  // Sub-spectrum (Js=1, Ks=1, Ms=1) has Ts = 6 unpacked floats.
  constexpr g2int kJJ = 3;
  constexpr g2int kKK = 3;
  constexpr g2int kMM = 2;
  std::array<g2float, 18> fld = {100.0f, 0.0f,   12.5f, -3.5f, 4.0f,  1.5f,
                                 0.5f,   -0.25f, 8.0f,  -2.0f, 3.25f, 1.25f,
                                 0.75f,  0.5f,   2.5f,  -1.5f, 0.4f,  0.1f};
  std::array<g2int, 10> drs = {0, 0, 1, 8, 1000000, 1, 1, 1, 6, 0};
  std::vector<unsigned char> cpack(512, 0);
  g2int lcpack = 0;

  specpack(fld.data(), static_cast<g2int>(fld.size()), kJJ, kKK, kMM,
           drs.data(), cpack.data(), &lcpack);
  EXPECT_GT(lcpack, 24);
  EXPECT_EQ(6, drs[8]);
  EXPECT_EQ(1, drs[9]);

  // Convert host-endian mkieee words to big-endian bytes if needed for
  // round-trip through specunpack().
  if constexpr (std::endian::native == std::endian::little) {
    for (int i = 0; i < 6; ++i) {
      std::reverse(cpack.begin() + i * 4, cpack.begin() + (i + 1) * 4);
    }
  }
  std::array<g2float, 18> unpacked{};
  ASSERT_EQ(0,
            specunpack(cpack.data(), drs.data(), static_cast<g2int>(fld.size()),
                       kJJ, kKK, kMM, unpacked.data()));
  // D = 1 gives step 0.1 and max Laplacian-scaled round-trip slack < 0.25f.
  for (size_t i = 0; i < fld.size(); ++i) {
    EXPECT_NEAR(fld[i], unpacked[i], 0.25f);
  }
}

// TODO: b/335317901 - File and link an upstream GDAL issue and re-enable once
// specpack.c allocates (JJ + MM + 1) * sizeof(g2float) for pscale.
TEST(SpecPackTest, DISABLED_PacksRhomboidalSpectralField) {
  // Rhomboidal truncation (KK == JJ + MM, Ks == Js + Ms) and mismatched Ts
  // triggers specpack()'s reset diagnostic and adjusts idrstmpl[8].
  // JJ=3, KK=5, MM=2 (Nm = 3 + m => 4+4+4 = 12 pairs = 24 floats).
  // Js=1, Ks=2, Ms=1 (Ns = 1 + m => 2+2 = 4 pairs = 8 unpacked floats).
  std::array<g2float, 24> fld{};
  for (size_t i = 0; i < fld.size(); ++i) {
    fld[i] = static_cast<g2float>(i + 1);
  }
  std::array<g2int, 10> drs = {0, 0, 1, 8, 500000, 1, 2, 1, 1, 0};
  std::vector<unsigned char> cpack(512, 0);
  g2int lcpack = 0;

  specpack(fld.data(), static_cast<g2int>(fld.size()), 3, 5, 2, drs.data(),
           cpack.data(), &lcpack);
  EXPECT_GT(lcpack, 32);
  EXPECT_EQ(8, drs[8]);
  EXPECT_EQ(1, drs[9]);

  if constexpr (std::endian::native == std::endian::little) {
    for (int i = 0; i < 8; ++i) {
      std::reverse(cpack.begin() + i * 4, cpack.begin() + (i + 1) * 4);
    }
  }
  std::array<g2float, 24> unpacked{};
  ASSERT_EQ(
      0, specunpack(cpack.data(), drs.data(), static_cast<g2int>(fld.size()), 3,
                    5, 2, unpacked.data()));
  for (size_t i = 0; i < fld.size(); ++i) {
    EXPECT_NEAR(fld[i], unpacked[i], 0.25f);
  }
}

}  // namespace
}  // namespace autotest2
