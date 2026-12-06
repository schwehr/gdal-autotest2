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
// Tests g2clib complex data packer without missing values (compack.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/compack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <cstddef>
#include <format>  // NOLINT
#include <vector>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(ComPackTest, PacksConstantFieldToZeroBytes) {
  std::array<g2float, 16> const_fld{};
  const_fld.fill(42.25f);
  std::array<g2int, 20> drs{};
  std::array<unsigned char, 128> cpack{};
  g2int lcpack = -1;

  compack(const_fld.data(), static_cast<g2int>(const_fld.size()), 2, drs.data(),
          cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(0, drs[3]);
  EXPECT_EQ(0, drs[9]);
}

TEST(ComPackTest, PacksDrts2And3AndRoundTripsThroughComUnpack) {
  struct PackVariant {
    g2int idrsnum;
    g2int order;
  };
  constexpr auto kVariants = std::to_array<PackVariant>({
      {.idrsnum = 2, .order = 0},
      {.idrsnum = 3, .order = 1},
      {.idrsnum = 3, .order = 2},
  });

  // 1. Varied 64-pt multi-regime waveform across DRT 5.2 and DRT 5.3 (orders
  // 1 and 2) with E = 0 and E = -1. D = 1 gives step 0.1 -> tol 0.2f.
  std::vector<g2float> fld = MakeMultiRegimeField64();
  for (const PackVariant& v : kVariants) {
    for (g2int bscale : {0, -1}) {
      SCOPED_TRACE(std::format("idrsnum={} order={} bscale={}", v.idrsnum,
                               v.order, bscale));
      std::array<g2int, 20> drs{};
      drs[1] = bscale;
      drs[2] = 1;  // decimal scale D = 1
      if (v.idrsnum == 3) {
        drs[16] = v.order;
      }
      std::vector<unsigned char> cpack(4096, 0);
      g2int lcpack = 0;
      compack(fld.data(), static_cast<g2int>(fld.size()), v.idrsnum, drs.data(),
              cpack.data(), &lcpack);
      ASSERT_GT(lcpack, 0);
      EXPECT_GT(drs[9], 0);

      std::vector<g2float> unpacked(fld.size(), 0.0f);
      ASSERT_EQ(0,
                comunpack(cpack.data(), lcpack, lcpack, v.idrsnum, drs.data(),
                          static_cast<g2int>(fld.size()), unpacked.data()));
      for (size_t i = 0; i < fld.size(); ++i) {
        EXPECT_NEAR(fld[i], unpacked[i], 0.2f);
      }
    }
  }

  // 2. Piecewise-linear convex ramp produces distinct natural groups with
  // non-negative 1st and 2nd differences (minsd >= 0).
  {
    std::vector<g2float> convex(48);
    for (int i = 0; i < 48; ++i) {
      if (i < 16) {
        convex[i] = static_cast<g2float>(i * 2);
      } else if (i < 32) {
        convex[i] = 30.0f + static_cast<g2float>(i - 15) * 20.0f;
      } else {
        convex[i] = 350.0f + static_cast<g2float>(i - 31) * 200.0f;
      }
    }
    std::array<g2int, 20> drs{};
    drs[16] = 2;
    std::vector<unsigned char> cpack(2048, 0);
    g2int lcpack = 0;
    compack(convex.data(), 48, 3, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    std::vector<g2float> unpacked(48, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 3, drs.data(), 48,
                           unpacked.data()));
    for (size_t i = 0; i < 48; ++i) {
      EXPECT_NEAR(convex[i], unpacked[i], 0.5f);
    }
  }
}

TEST(ComPackTest, HandlesDegenerateGroupHeadersAndPackGpError) {
  std::vector<unsigned char> cpack(1024, 0);

  // 1. Varying group sizes [11, 16, 11] ensure kbit >= 3 so reduce() returns 0;
  // all groups start at 0, forcing gref == 0 everywhere (nbitsgref == 0).
  {
    std::vector<g2float> zero_gref(38);
    for (int i = 0; i < 38; ++i) {
      if (i < 11 || i >= 27) {
        zero_gref[i] = (i % 2 == 0) ? 0.0f : 1.0f;
      } else {
        zero_gref[i] = (i % 2 == 0) ? 0.0f : 20.0f;
      }
    }
    std::array<g2int, 20> drs{};
    g2int lcpack = 0;
    compack(zero_gref.data(), 38, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    EXPECT_EQ(0, drs[3]);  // nbitsgref == 0
    std::vector<g2float> out(38, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 38,
                           out.data()));
    for (size_t i = 0; i < 38; ++i) {
      EXPECT_NEAR(zero_gref[i], out[i], 0.5f);
    }
  }

  // 2. Uniform group widths (iwmax == ngwidthref) -> nbitsgwidth == 0.
  {
    std::vector<g2float> equal_width(38);
    for (int i = 0; i < 38; ++i) {
      const g2float base = (i < 11 || i >= 27) ? 0.0f : 100.0f;
      equal_width[i] = base + static_cast<g2float>(i % 2);
    }
    std::array<g2int, 20> drs{};
    g2int lcpack = 0;
    compack(equal_width.data(), 38, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    EXPECT_EQ(0, drs[11]);  // nbitsgwidth == 0
    std::vector<g2float> out(38, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 38,
                           out.data()));
    for (size_t i = 0; i < 38; ++i) {
      EXPECT_NEAR(equal_width[i], out[i], 0.5f);
    }
  }

  // 3. Two groups [11, 16] make ilmax == nglenref -> nbitsglen == 0.
  {
    std::vector<g2float> same_glen_prefix(27);
    for (int i = 0; i < 27; ++i) {
      const g2float base = (i < 11) ? 0.0f : 100.0f;
      same_glen_prefix[i] = base + static_cast<g2float>(i % 2);
    }
    std::array<g2int, 20> drs{};
    g2int lcpack = 0;
    compack(same_glen_prefix.data(), 27, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    EXPECT_EQ(0, drs[15]);  // nbitsglen == 0
    std::vector<g2float> out(27, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 27,
                           out.data()));
    for (size_t i = 0; i < 27; ++i) {
      EXPECT_NEAR(same_glen_prefix[i], out[i], 0.5f);
    }
  }

  // 4. 12-pt wave fails pack_gp()/reduce() -> lcpack == -1.
  {
    std::array<g2float, 12> small_wave = {1, 2, 3, 4, 5, 6, 1, 2, 3, 4, 5, 6};
    std::array<g2int, 20> drs{};
    g2int lcpack = 0;
    compack(small_wave.data(), 12, 2, drs.data(), cpack.data(), &lcpack);
    EXPECT_EQ(-1, lcpack);
  }
}

}  // namespace
}  // namespace autotest2
