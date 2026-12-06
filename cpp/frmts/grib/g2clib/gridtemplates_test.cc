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
// Tests g2clib GRIB2 Grid Definition Template table lookups
// (gridtemplates.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/gridtemplates.c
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
#include "third_party/gdal/frmts/grib/degrib/g2clib/gridtemplates.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;

TEST(GridTemplatesTest, GetTemplatesGridAndIndexLookup) {
  const gridtemplate* table = get_templatesgrid();
  ASSERT_NE(nullptr, table);

  constexpr auto kExpectedNums = std::to_array<g2int>({
      0,   1,   2,   3,   4,     5,     12,   101,  140,  10, 20,
      30,  31,  40,  41,  42,    43,    50,   51,   52,   53, 90,
      100, 110, 120, 204, 32768, 32769, 1000, 1100, 1200,
  });
  static_assert(kExpectedNums.size() == MAXGRIDTEMP);

  for (g2int i = 0; i < MAXGRIDTEMP; ++i) {
    EXPECT_EQ(kExpectedNums[i], table[i].template_num);
    EXPECT_EQ(i, getgridindex(kExpectedNums[i]));
  }
  EXPECT_EQ(-1, getgridindex(-1));
  EXPECT_EQ(-1, getgridindex(9999));
}

TEST(GridTemplatesTest, GetGridTemplateStaticAndUnknown) {
  const gridtemplate* table = get_templatesgrid();
  ASSERT_NE(nullptr, table);

  for (g2int i = 0; i < MAXGRIDTEMP; ++i) {
    const g2int num = table[i].template_num;
    GTemplatePtr tmpl(getgridtemplate(num));
    ASSERT_NE(nullptr, tmpl) << "GDT 3." << num;
    EXPECT_EQ(3, tmpl->type);
    EXPECT_EQ(num, tmpl->num);
    EXPECT_EQ(table[i].mapgridlen, tmpl->maplen);
    EXPECT_EQ(table[i].needext, tmpl->needext);
    EXPECT_EQ(0, tmpl->extlen);
    EXPECT_EQ(nullptr, tmpl->ext);
  }

  constexpr g2int kGdt0Map[] = {1, 1,  4,  1, 4,  1,  4, 4, 4, 4,
                                4, -4, -4, 1, -4, -4, 4, 4, 1};
  GTemplatePtr gdt0(getgridtemplate(0));
  ASSERT_NE(nullptr, gdt0);
  EXPECT_THAT(std::span<const g2int>(gdt0->map, gdt0->maplen),
              ElementsAreArray(kGdt0Map));

  EXPECT_EQ(nullptr, getgridtemplate(9999));
}

TEST(GridTemplatesTest, ExtGridTemplateAllBranches) {
  std::array<g2int, 30> list{};

  // Invalid and non-extended templates.
  EXPECT_EQ(nullptr, extgridtemplate(9999, list.data()));
  {
    GTemplatePtr gdt0(extgridtemplate(0, list.data()));
    ASSERT_NE(nullptr, gdt0);
    EXPECT_EQ(0, gdt0->extlen);
    EXPECT_EQ(nullptr, gdt0->ext);
  }

  // Templates 4 and 5 have needext == 1, with extension disabled via #if 0.
  for (g2int num : {4, 5}) {
    GTemplatePtr tmpl(extgridtemplate(num, list.data()));
    ASSERT_NE(nullptr, tmpl);
    EXPECT_EQ(1, tmpl->needext);
    EXPECT_EQ(0, tmpl->extlen);
    EXPECT_EQ(nullptr, tmpl->ext);
  }

  // Template 120: list[1] bins -> extlen = list[1] * 2 alternating {2, -2}.
  {
    std::vector<g2int> l120(7, 0);
    l120[1] = 3;
    GTemplatePtr t120(extgridtemplate(120, l120.data()));
    ASSERT_NE(nullptr, t120);
    EXPECT_EQ(6, t120->extlen);
    EXPECT_THAT(std::span<const g2int>(t120->ext, t120->extlen),
                ElementsAre(2, -2, 2, -2, 2, -2));

    for (g2int bad : {-1, 100001}) {
      l120[1] = bad;
      GTemplatePtr bad_tmpl(extgridtemplate(120, l120.data()));
      ASSERT_NE(nullptr, bad_tmpl);
      EXPECT_EQ(0, bad_tmpl->extlen);
      EXPECT_EQ(nullptr, bad_tmpl->ext);
    }
  }

  // Template 1000: list[19] values -> extlen = list[19] all 4-byte entries.
  {
    std::vector<g2int> l1000(20, 0);
    l1000[19] = 4;
    GTemplatePtr t1000(extgridtemplate(1000, l1000.data()));
    ASSERT_NE(nullptr, t1000);
    EXPECT_EQ(4, t1000->extlen);
    EXPECT_THAT(std::span<const g2int>(t1000->ext, t1000->extlen),
                ElementsAre(4, 4, 4, 4));

    for (g2int bad : {-1, 100001}) {
      l1000[19] = bad;
      GTemplatePtr bad_tmpl(extgridtemplate(1000, l1000.data()));
      ASSERT_NE(nullptr, bad_tmpl);
      EXPECT_EQ(0, bad_tmpl->extlen);
      EXPECT_EQ(nullptr, bad_tmpl->ext);
    }
  }

  // Template 1200: list[15] values -> extlen = list[15] all 4-byte entries.
  {
    std::vector<g2int> l1200(16, 0);
    l1200[15] = 3;
    GTemplatePtr t1200(extgridtemplate(1200, l1200.data()));
    ASSERT_NE(nullptr, t1200);
    EXPECT_EQ(3, t1200->extlen);
    EXPECT_THAT(std::span<const g2int>(t1200->ext, t1200->extlen),
                ElementsAre(4, 4, 4));

    for (g2int bad : {-1, 100001}) {
      l1200[15] = bad;
      GTemplatePtr bad_tmpl(extgridtemplate(1200, l1200.data()));
      ASSERT_NE(nullptr, bad_tmpl);
      EXPECT_EQ(0, bad_tmpl->extlen);
      EXPECT_EQ(nullptr, bad_tmpl->ext);
    }
  }
}

}  // namespace
}  // namespace autotest2
