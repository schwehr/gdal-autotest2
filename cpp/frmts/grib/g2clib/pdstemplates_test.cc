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
// Tests g2clib GRIB2 Product Definition Template table lookups
// (pdstemplates.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/pdstemplates.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <span>  // NOLINT
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
#include "third_party/gdal/frmts/grib/degrib/g2clib/pdstemplates.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;

TEST(PdsTemplatesTest, AllStaticEntriesAndIndexLookup) {
  const pdstemplate* table = get_templatespds();
  ASSERT_NE(nullptr, table);

  constexpr auto kExpectedNums = std::to_array<g2int>({
      0,  1,  2,  3,  4,  5,  6,  7,   8,    9,    10,   11,   12,   13, 14, 15,
      20, 30, 31, 40, 41, 42, 43, 254, 1000, 1001, 1002, 1100, 1101, 32, 44, 45,
      46, 47, 48, 50, 52, 51, 91, 33,  34,   53,   54,   57,   60,   61, 35,
  });
  static_assert(kExpectedNums.size() == MAXPDSTEMP);

  for (g2int i = 0; i < MAXPDSTEMP; ++i) {
    EXPECT_EQ(kExpectedNums[i], table[i].template_num);
    EXPECT_EQ(i, getpdsindex(kExpectedNums[i]));

    GTemplatePtr tmpl(getpdstemplate(kExpectedNums[i]));
    ASSERT_NE(nullptr, tmpl);
    EXPECT_EQ(4, tmpl->type);
    EXPECT_EQ(kExpectedNums[i], tmpl->num);
    EXPECT_EQ(table[i].mappdslen, tmpl->maplen);
    EXPECT_EQ(table[i].needext, tmpl->needext);
    EXPECT_EQ(0, tmpl->extlen);
    EXPECT_EQ(nullptr, tmpl->ext);
  }

  EXPECT_EQ(-1, getpdsindex(-1));
  EXPECT_EQ(-1, getpdsindex(9999));
  EXPECT_EQ(nullptr, getpdstemplate(9999));

  constexpr g2int kPdt0Map[] = {1,  1, 1,  1,  1, 2,  1, 1,
                                -4, 1, -1, -4, 1, -1, -4};
  GTemplatePtr t0(getpdstemplate(0));
  ASSERT_NE(nullptr, t0);
  EXPECT_THAT(std::span<const g2int>(t0->map, t0->maplen),
              ElementsAreArray(kPdt0Map));
}

TEST(PdsTemplatesTest, ExtPdsTemplateNonExtendedInvalidAndQuirk35) {
  std::array<g2int, 16> list{};
  EXPECT_EQ(nullptr, extpdstemplate(9999, list.data()));

  GTemplatePtr t0(extpdstemplate(0, list.data()));
  ASSERT_NE(nullptr, t0);
  EXPECT_EQ(0, t0->needext);
  EXPECT_EQ(0, t0->extlen);
  EXPECT_EQ(nullptr, t0->ext);

  // Upstream quirk: PDT 4.35 marks needext == 1 without an extpdstemplate()
  // branch.
  GTemplatePtr t35(extpdstemplate(35, list.data()));
  ASSERT_NE(nullptr, t35);
  EXPECT_EQ(1, t35->needext);
  EXPECT_EQ(0, t35->extlen);
  EXPECT_EQ(nullptr, t35->ext);
}

TEST(PdsTemplatesTest, ExtPdsTemplateTimeIntervalBranches) {
  // Templates whose extension repeats 6 entries {1, 1, 1, 4, 1, 4} when
  // list[idx] > 1.
  struct IntervalCase {
    g2int num;
    g2int count_idx;
  };
  constexpr auto kCases = std::to_array<IntervalCase>({
      {.num = 8, .count_idx = 21},
      {.num = 9, .count_idx = 28},
      {.num = 10, .count_idx = 22},
      {.num = 11, .count_idx = 24},
      {.num = 12, .count_idx = 23},
      {.num = 42, .count_idx = 22},
      {.num = 43, .count_idx = 25},
      {.num = 46, .count_idx = 27},
      {.num = 47, .count_idx = 30},
      {.num = 61, .count_idx = 30},
  });

  for (const IntervalCase& tc : kCases) {
    SCOPED_TRACE(tc.num);
    GTemplatePtr base(getpdstemplate(tc.num));
    ASSERT_NE(nullptr, base);
    std::vector<g2int> list(base->maplen, 0);

    list[tc.count_idx] = 1;
    GTemplatePtr t_one(extpdstemplate(tc.num, list.data()));
    ASSERT_NE(nullptr, t_one);
    EXPECT_EQ(0, t_one->extlen);

    list[tc.count_idx] = 3;
    GTemplatePtr t_three(extpdstemplate(tc.num, list.data()));
    ASSERT_NE(nullptr, t_three);
    EXPECT_EQ(12, t_three->extlen);
    EXPECT_THAT(std::span<const g2int>(t_three->ext, t_three->extlen),
                ElementsAre(1, 1, 1, 4, 1, 4, 1, 1, 1, 4, 1, 4));
  }
}

TEST(PdsTemplatesTest, ExtPdsTemplateRemainingBranches) {
  // Simple count -> all 1s.
  struct OnesCase {
    g2int num;
    g2int count_idx;
    g2int count;
  };
  constexpr auto kOnesCases = std::to_array<OnesCase>({
      {.num = 3, .count_idx = 26, .count = 4},
      {.num = 4, .count_idx = 25, .count = 3},
      {.num = 33, .count_idx = 9, .count = 2},
      {.num = 53, .count_idx = 3, .count = 5},
      {.num = 54, .count_idx = 3, .count = 2},
  });
  for (const OnesCase& tc : kOnesCases) {
    SCOPED_TRACE(tc.num);
    GTemplatePtr base(getpdstemplate(tc.num));
    ASSERT_NE(nullptr, base);
    std::vector<g2int> list(base->maplen, 0);
    list[tc.count_idx] = tc.count;
    GTemplatePtr tmpl(extpdstemplate(tc.num, list.data()));
    ASSERT_NE(nullptr, tmpl);
    EXPECT_EQ(tc.count, tmpl->extlen);
    for (g2int i = 0; i < tmpl->extlen; ++i) {
      EXPECT_EQ(1, tmpl->ext[i]);
    }
  }

  // Combined interval + trailing 1s (13, 14, 34, 91).
  struct CombinedCase {
    g2int num;
    g2int interval_idx;
    g2int tail_idx;
  };
  constexpr auto kCombined = std::to_array<CombinedCase>({
      {.num = 13, .interval_idx = 37, .tail_idx = 26},
      {.num = 14, .interval_idx = 36, .tail_idx = 25},
      {.num = 34, .interval_idx = 24, .tail_idx = 9},
      {.num = 91, .interval_idx = 28, .tail_idx = 15},
  });
  for (const CombinedCase& tc : kCombined) {
    SCOPED_TRACE(tc.num);
    GTemplatePtr base(getpdstemplate(tc.num));
    ASSERT_NE(nullptr, base);
    std::vector<g2int> list(base->maplen, 0);
    list[tc.interval_idx] = 0;
    list[tc.tail_idx] = 2;
    GTemplatePtr t0(extpdstemplate(tc.num, list.data()));
    ASSERT_NE(nullptr, t0);
    EXPECT_EQ(2, t0->extlen);
    EXPECT_THAT(std::span<const g2int>(t0->ext, t0->extlen), ElementsAre(1, 1));

    list[tc.interval_idx] = 2;
    list[tc.tail_idx] = 2;
    GTemplatePtr t2(extpdstemplate(tc.num, list.data()));
    ASSERT_NE(nullptr, t2);
    EXPECT_EQ(8, t2->extlen);
    EXPECT_THAT(std::span<const g2int>(t2->ext, t2->extlen),
                ElementsAre(1, 1, 1, 4, 1, 4, 1, 1));
  }

  // Satellite band extensions (30, 31, 32).
  {
    std::vector<g2int> l30(5, 0);
    l30[4] = 2;
    GTemplatePtr t30(extpdstemplate(30, l30.data()));
    ASSERT_NE(nullptr, t30);
    EXPECT_THAT(std::span<const g2int>(t30->ext, t30->extlen),
                ElementsAre(2, 2, 1, 1, 4, 2, 2, 1, 1, 4));
  }
  {
    std::vector<g2int> l31(5, 0);
    l31[4] = 2;
    GTemplatePtr t31(extpdstemplate(31, l31.data()));
    ASSERT_NE(nullptr, t31);
    EXPECT_THAT(std::span<const g2int>(t31->ext, t31->extlen),
                ElementsAre(2, 2, 2, 1, 4, 2, 2, 2, 1, 4));
  }
  {
    std::vector<g2int> l32(10, 0);
    l32[9] = 2;
    GTemplatePtr t32(extpdstemplate(32, l32.data()));
    ASSERT_NE(nullptr, t32);
    EXPECT_THAT(std::span<const g2int>(t32->ext, t32->extlen),
                ElementsAre(2, 2, 2, -1, -4, 2, 2, 2, -1, -4));
  }

  // Categorical forecasts (51) and constituent distribution functions (57).
  {
    std::vector<g2int> l51(16, 0);
    l51[15] = 2;
    GTemplatePtr t51(extpdstemplate(51, l51.data()));
    ASSERT_NE(nullptr, t51);
    EXPECT_THAT(std::span<const g2int>(t51->ext, t51->extlen),
                ElementsAre(1, 1, -1, -4, -1, -4, 1, 1, -1, -4, -1, -4));
  }
  {
    std::vector<g2int> l57(7, 0);
    l57[6] = 1;
    GTemplatePtr t57(extpdstemplate(57, l57.data()));
    ASSERT_NE(nullptr, t57);
    EXPECT_THAT(std::span<const g2int>(t57->ext, t57->extlen),
                ElementsAre(1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4));
  }
}

}  // namespace
}  // namespace autotest2
