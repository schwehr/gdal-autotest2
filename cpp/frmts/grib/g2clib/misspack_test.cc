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
// Tests g2clib complex data packer with missing values (misspack.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/misspack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>  // NOLINT
#include <vector>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(MissPackTest, HandlesAllMissingAndInvalidOptions) {
  constexpr g2float kMiss1 = -9999.0f;
  constexpr g2float kMiss2 = -8888.0f;
  const g2int miss1_bits = static_cast<g2int>(std::bit_cast<uint32_t>(kMiss1));
  const g2int miss2_bits = static_cast<g2int>(std::bit_cast<uint32_t>(kMiss2));
  std::array<unsigned char, 256> cpack{};

  // 1. All points equal primary missing -> lcpack == -1.
  {
    std::array<g2float, 12> all_miss1;
    all_miss1.fill(kMiss1);
    std::array<g2int, 20> drs{};
    drs[6] = 1;
    drs[7] = miss1_bits;
    g2int lcpack = 0;
    misspack(all_miss1.data(), 12, 2, drs.data(), cpack.data(), &lcpack);
    EXPECT_EQ(-1, lcpack);
  }

  // 2. All primary + secondary missing -> lcpack == -1.
  {
    std::array<g2float, 12> all_miss2;
    for (size_t i = 0; i < all_miss2.size(); ++i) {
      all_miss2[i] = (i % 2 == 0) ? kMiss1 : kMiss2;
    }
    std::array<g2int, 20> drs{};
    drs[2] = 1;
    drs[6] = 2;
    drs[7] = miss1_bits;
    drs[8] = miss2_bits;
    g2int lcpack = 0;
    misspack(all_miss2.data(), 12, 2, drs.data(), cpack.data(), &lcpack);
    EXPECT_EQ(-1, lcpack);
  }

  // 3. Unrecognized missopt (!= 1, 2) -> lcpack == -1.
  {
    std::array<g2float, 12> fld{};
    std::array<g2int, 20> drs{};
    drs[6] = 3;
    g2int lcpack = 0;
    misspack(fld.data(), 12, 2, drs.data(), cpack.data(), &lcpack);
    EXPECT_EQ(-1, lcpack);
  }
}

TEST(MissPackTest, PacksDrts2And3WithPrimaryAndSecondaryMissingValues) {
  constexpr g2float kMiss1 = -9999.0f;
  constexpr g2float kMiss2 = -8888.0f;
  const g2int miss1_bits = static_cast<g2int>(std::bit_cast<uint32_t>(kMiss1));
  const g2int miss2_bits = static_cast<g2int>(std::bit_cast<uint32_t>(kMiss2));

  std::vector<g2float> fld;
  for (int i = 0; i < 48; ++i) {
    if (i % 7 == 0) {
      fld.push_back(kMiss1);
    } else if (i % 11 == 0) {
      fld.push_back(kMiss2);
    } else if (i < 24) {
      fld.push_back(10.0f + static_cast<g2float>(i) * 1.2f);
    } else {
      fld.push_back(100.0f - static_cast<g2float>(i - 24) * 2.5f);
    }
  }

  struct PackVariant {
    g2int idrsnum;
    g2int order;
  };
  constexpr auto kVariants = std::to_array<PackVariant>({
      {.idrsnum = 2, .order = 0},
      {.idrsnum = 3, .order = 1},
      {.idrsnum = 3, .order = 2},
  });

  // 1. Round-trip across DRT 5.2 and DRT 5.3 (orders 1 & 2) with missing modes
  // 1 & 2 and bscale 0 & -1 (D = 1 gives step 0.1 -> tol 0.25f).
  for (const PackVariant& v : kVariants) {
    for (g2int miss_mode : {1, 2}) {
      for (g2int bscale : {0, -1}) {
        SCOPED_TRACE(std::format("idrsnum={} order={} miss={} bscale={}",
                                 v.idrsnum, v.order, miss_mode, bscale));
        std::vector<g2float> src = fld;
        if (miss_mode == 1) {
          for (g2float& val : src) {
            if (val == kMiss2) {
              val = kMiss1;
            }
          }
        }
        std::array<g2int, 20> drs{};
        drs[1] = bscale;
        drs[2] = 1;
        drs[6] = miss_mode;
        drs[7] = miss1_bits;
        drs[8] = miss2_bits;
        if (v.idrsnum == 3) {
          drs[16] = v.order;
        }
        std::vector<unsigned char> cpack(4096, 0);
        g2int lcpack = 0;
        misspack(src.data(), static_cast<g2int>(src.size()), v.idrsnum,
                 drs.data(), cpack.data(), &lcpack);
        ASSERT_GT(lcpack, 0);

        std::vector<g2float> out(src.size(), 0.0f);
        ASSERT_EQ(0,
                  comunpack(cpack.data(), lcpack, lcpack, v.idrsnum, drs.data(),
                            static_cast<g2int>(src.size()), out.data()));
        for (size_t i = 0; i < src.size(); ++i) {
          if (src[i] == kMiss1 || src[i] == kMiss2) {
            EXPECT_FLOAT_EQ(src[i], out[i]);
          } else {
            EXPECT_NEAR(src[i], out[i], 0.25f);
          }
        }
      }
    }
  }

  // 2. Include missing plateaus plus piecewise-linear convex valid values
  // (exercising non-negative minsd in misspack/comunpack).
  {
    std::vector<g2float> mixed;
    for (int i = 0; i < 96; ++i) {
      if (i < 16) {
        mixed.push_back(kMiss1);
      } else if (i < 32) {
        mixed.push_back(kMiss2);
      } else if (i < 48) {
        mixed.push_back((i % 2 == 0) ? kMiss1 : kMiss2);
      } else if (i < 64) {
        mixed.push_back(static_cast<g2float>((i - 48) * 2));
      } else if (i < 80) {
        mixed.push_back(30.0f + static_cast<g2float>(i - 63) * 20.0f);
      } else {
        mixed.push_back(350.0f + static_cast<g2float>(i - 79) * 200.0f);
      }
    }
    std::array<g2int, 20> drs{};
    drs[2] = 0;
    drs[6] = 2;
    drs[7] = miss1_bits;
    drs[8] = miss2_bits;
    drs[16] = 2;
    std::vector<unsigned char> cpack(4096, 0);
    g2int lcpack = 0;
    misspack(mixed.data(), static_cast<g2int>(mixed.size()), 3, drs.data(),
             cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);

    std::vector<g2float> decoded(mixed.size(), 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 3, drs.data(),
                           static_cast<g2int>(mixed.size()), decoded.data()));
    EXPECT_FLOAT_EQ(kMiss1, decoded[0]);
    EXPECT_FLOAT_EQ(kMiss2, decoded[16]);
    EXPECT_FLOAT_EQ(kMiss1, decoded[32]);
    EXPECT_FLOAT_EQ(kMiss2, decoded[33]);
    EXPECT_NEAR(mixed[95], decoded[95], 0.5f);
  }

  // 3. DRT 5.2 isolated all-missing groups:
  // missopt=1 (ibita=0 prevents forward stealing); trailing all-miss2 and
  // mixed-missing with 100000 boundary blocking backward pull.
  {
    std::array<g2int, 20> drs{};
    std::vector<unsigned char> cpack(4096, 0);
    g2int lcpack = 0;

    std::vector<g2float> only_miss1(45);
    for (int i = 0; i < 45; ++i) {
      only_miss1[i] = (i < 20) ? kMiss1 : ((i % 2 == 0) ? 0.0f : 100000.0f);
    }
    drs = {};
    drs[6] = 1;
    drs[7] = miss1_bits;
    misspack(only_miss1.data(), 45, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    std::vector<g2float> decoded(45, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 45,
                           decoded.data()));
    EXPECT_FLOAT_EQ(kMiss1, decoded[0]);
    EXPECT_FLOAT_EQ(0.0f, decoded[20]);
    EXPECT_FLOAT_EQ(100000.0f, decoded[21]);

    std::vector<g2float> tail_miss2(30);
    for (int i = 0; i < 30; ++i) {
      tail_miss2[i] = (i < 10) ? ((i % 2 == 0) ? 0.0f : 100000.0f) : kMiss2;
    }
    drs = {};
    drs[6] = 2;
    drs[7] = miss1_bits;
    drs[8] = miss2_bits;
    lcpack = 0;
    misspack(tail_miss2.data(), 30, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    decoded.assign(30, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 30,
                           decoded.data()));
    EXPECT_FLOAT_EQ(100000.0f, decoded[9]);
    EXPECT_FLOAT_EQ(kMiss2, decoded[10]);

    std::vector<g2float> tail_mixed_miss(30);
    for (int i = 0; i < 30; ++i) {
      tail_mixed_miss[i] = (i < 10) ? ((i % 2 == 0) ? 0.0f : 100000.0f)
                                    : ((i % 2 == 0) ? kMiss1 : kMiss2);
    }
    drs = {};
    drs[6] = 2;
    drs[7] = miss1_bits;
    drs[8] = miss2_bits;
    lcpack = 0;
    misspack(tail_mixed_miss.data(), 30, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    decoded.assign(30, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 30,
                           decoded.data()));
    EXPECT_FLOAT_EQ(kMiss1, decoded[10]);
    EXPECT_FLOAT_EQ(kMiss2, decoded[11]);

    // 4. Varying widths over [11, 16, 12] -> octet-padded gwidth header.
    std::vector<g2float> pad_widths(39);
    for (int i = 0; i < 39; ++i) {
      if (i == 5) {
        pad_widths[i] = kMiss1;
      } else if (i < 11) {
        pad_widths[i] = static_cast<g2float>(i % 2);
      } else if (i < 27) {
        pad_widths[i] = (i % 2 == 0) ? 0.0f : 20.0f;
      } else {
        pad_widths[i] = (i % 2 == 0) ? 0.0f : 500.0f;
      }
    }
    drs = {};
    drs[6] = 2;
    drs[7] = miss1_bits;
    drs[8] = miss2_bits;
    lcpack = 0;
    misspack(pad_widths.data(), 39, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    decoded.assign(39, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 39,
                           decoded.data()));
    for (size_t i = 0; i < pad_widths.size(); ++i) {
      if (pad_widths[i] == kMiss1) {
        EXPECT_FLOAT_EQ(kMiss1, decoded[i]);
      } else {
        EXPECT_NEAR(pad_widths[i], decoded[i], 0.5f);
      }
    }

    // 5. Binary scaling overflow (E = -30 -> bscale = 2^30) on idrstmpl[1] !=
    // 0.
    drs = {};
    drs[1] = -30;
    drs[6] = 1;
    drs[7] = miss1_bits;
    lcpack = 0;
    misspack(only_miss1.data(), 45, 2, drs.data(), cpack.data(), &lcpack);
    EXPECT_EQ(-1, lcpack);

    // 6. Uniform group widths (iwmax == ngwidthref -> nbitsgwidth == 0).
    std::vector<g2float> uni(38);
    for (int i = 0; i < 38; ++i) {
      if (i == 5 || i == 18 || i == 32) {
        uni[i] = kMiss1;
      } else {
        const g2float base = (i < 11 || i >= 27) ? 0.0f : 100.0f;
        uni[i] = base + static_cast<g2float>(i % 2);
      }
    }
    drs = {};
    drs[6] = 1;
    drs[7] = miss1_bits;
    lcpack = 0;
    misspack(uni.data(), 38, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    EXPECT_EQ(0, drs[11]);  // nbitsgwidth == 0
    decoded.assign(38, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 38,
                           decoded.data()));
    EXPECT_FLOAT_EQ(kMiss1, decoded[5]);
    EXPECT_NEAR(100.0f, decoded[12], 0.5f);

    // 7. Two groups [11, 16] make ilmax == nglenref -> nbitsglen == 0.
    std::vector<g2float> same_glen(27);
    for (int i = 0; i < 27; ++i) {
      if (i == 5) {
        same_glen[i] = kMiss1;
      } else {
        const g2float base = (i < 11) ? 0.0f : 100.0f;
        same_glen[i] = base + static_cast<g2float>(i % 2);
      }
    }
    drs = {};
    drs[6] = 1;
    drs[7] = miss1_bits;
    lcpack = 0;
    misspack(same_glen.data(), 27, 2, drs.data(), cpack.data(), &lcpack);
    ASSERT_GT(lcpack, 0);
    EXPECT_EQ(0, drs[15]);  // nbitsglen == 0
    decoded.assign(27, 0.0f);
    ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, 2, drs.data(), 27,
                           decoded.data()));
    for (size_t i = 0; i < same_glen.size(); ++i) {
      if (same_glen[i] == kMiss1) {
        EXPECT_FLOAT_EQ(kMiss1, decoded[i]);
      } else {
        EXPECT_NEAR(same_glen[i], decoded[i], 0.5f);
      }
    }

    // 8. pack_gp failure (12-pt wave with missopt=1) -> lcpack = -1.
    std::array<g2float, 12> small_miss = {1,      2, 3, 4, 5, 6,
                                          kMiss1, 2, 3, 4, 5, 6};
    drs = {};
    drs[6] = 1;
    drs[7] = miss1_bits;
    lcpack = 0;
    misspack(small_miss.data(), 12, 2, drs.data(), cpack.data(), &lcpack);
    EXPECT_EQ(-1, lcpack);
  }
}

}  // namespace
}  // namespace autotest2
