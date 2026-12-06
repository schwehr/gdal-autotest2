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
// Tests g2clib simple data packer (simpack.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/simpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <cstddef>
#include <vector>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(SimPackTest, HandlesEmptyAndConstantFields) {
  std::array<g2int, 5> idrstmpl = {0, 0, 1, 8, 0};
  std::array<unsigned char, 32> cpack{};
  std::array<g2float, 4> const_fld = {12.5f, 12.5f, 12.5f, 12.5f};

  // Assumes calloc(0, sizeof(g2int)) returns non-NULL on glibc/tcmalloc.
  g2int lcpack = -1;
  simpack(const_fld.data(), 0, idrstmpl.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);

  idrstmpl = {0, 0, 0, 0, 0};
  lcpack = -1;
  simpack(const_fld.data(), 4, idrstmpl.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(0, idrstmpl[1]);
  EXPECT_EQ(0, idrstmpl[3]);

  std::array<g2float, 4> unpacked{};
  ASSERT_EQ(
      0, simunpack(cpack.data(), lcpack, idrstmpl.data(), 4, unpacked.data()));
  for (g2float v : unpacked) {
    EXPECT_FLOAT_EQ(12.5f, v);
  }
  // Constant field with decimal scaling (dscale != 1.0).
  idrstmpl = {0, 2, 1, 0, 0};
  lcpack = -1;
  simpack(const_fld.data(), 4, idrstmpl.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(0, idrstmpl[1]);
  EXPECT_EQ(0, idrstmpl[3]);

  // Error guards: dscale underflowing to 0 and float range overflow on min/max.
  idrstmpl = {0, 0, -400, 0, 0};
  lcpack = 0;
  simpack(const_fld.data(), 4, idrstmpl.data(), cpack.data(), &lcpack);
  EXPECT_EQ(-1, lcpack);

  std::array<g2float, 2> min_overflow = {-1.0e38f, 0.0f};
  idrstmpl = {0, 0, 5, 0, 0};
  lcpack = 0;
  simpack(min_overflow.data(), 2, idrstmpl.data(), cpack.data(), &lcpack);
  EXPECT_EQ(-1, lcpack);

  std::array<g2float, 2> max_overflow = {0.0f, 1.0e38f};
  lcpack = 0;
  simpack(max_overflow.data(), 2, idrstmpl.data(), cpack.data(), &lcpack);
  EXPECT_EQ(-1, lcpack);
}

TEST(SimPackTest, PacksWithAutoAndFixedBitWidthsAndRoundTrips) {
  std::vector<g2float> fld = {-10.0f, -2.5f, 0.0f, 3.25f, 15.75f, 100.5f};
  std::vector<unsigned char> cpack(256, 0);
  std::vector<g2float> out(fld.size(), 0.0f);

  // Case 0: E == 0, D == 1, nbits == 0 (no binary scaling, non-unit dscale).
  {
    std::array<g2int, 5> idrstmpl = {0, 0, 1, 0, 0};
    g2int lcpack = 0;
    simpack(fld.data(), static_cast<g2int>(fld.size()), idrstmpl.data(),
            cpack.data(), &lcpack);
    EXPECT_GT(lcpack, 0);
    ASSERT_EQ(0, simunpack(cpack.data(), lcpack, idrstmpl.data(),
                           static_cast<g2int>(fld.size()), out.data()));
    for (size_t i = 0; i < fld.size(); ++i) {
      EXPECT_NEAR(fld[i], out[i], 0.1f);
    }
  }

  // Case 1: idrstmpl[3] == 0 (compute bit width with negative binary scale).
  {
    std::array<g2int, 5> idrstmpl = {0, -2, 1, 0, 0};
    g2int lcpack = 0;
    simpack(fld.data(), static_cast<g2int>(fld.size()), idrstmpl.data(),
            cpack.data(), &lcpack);
    EXPECT_GT(lcpack, 0);
    EXPECT_GT(idrstmpl[3], 0);

    ASSERT_EQ(0, simunpack(cpack.data(), lcpack, idrstmpl.data(),
                           static_cast<g2int>(fld.size()), out.data()));
    for (size_t i = 0; i < fld.size(); ++i) {
      EXPECT_NEAR(fld[i], out[i], 0.05f);
    }
  }

  // Case 2: idrstmpl[3] > 0 (compute binary scaling to fit fixed 12 bits).
  {
    std::array<g2int, 5> idrstmpl = {0, 0, -1, 12, 0};
    g2int lcpack = 0;
    simpack(fld.data(), static_cast<g2int>(fld.size()), idrstmpl.data(),
            cpack.data(), &lcpack);
    EXPECT_GT(lcpack, 0);
    EXPECT_EQ(12, idrstmpl[3]);

    ASSERT_EQ(0, simunpack(cpack.data(), lcpack, idrstmpl.data(),
                           static_cast<g2int>(fld.size()), out.data()));
    for (size_t i = 0; i < fld.size(); ++i) {
      EXPECT_NEAR(fld[i], out[i], 0.5f);
    }
  }

  // Case 3: nbits > 31 clamping with E = 0, D = 0, range > INT_MAX, and E=-10.
  {
    std::array<g2float, 2> exceeds_int_max = {0.0f, 3.0e9f};
    std::array<g2int, 5> idrstmpl = {0, 0, 0, 0, 0};
    g2int lcpack = 0;
    simpack(exceeds_int_max.data(), 2, idrstmpl.data(), cpack.data(), &lcpack);
    EXPECT_EQ(31, idrstmpl[3]);

    std::array<g2float, 3> wide = {0.0f, 1e6f, 2e6f};
    idrstmpl = {0, -10, 0, 0, 0};
    lcpack = 0;
    simpack(wide.data(), 3, idrstmpl.data(), cpack.data(), &lcpack);
    EXPECT_GT(lcpack, 0);
  }
}

}  // namespace
}  // namespace autotest2
