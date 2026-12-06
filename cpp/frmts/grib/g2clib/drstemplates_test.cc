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
// Tests g2clib GRIB2 Data Representation Template table lookups
// (drstemplates.c).
// Note: Upstream drstemplates.c comments out DRS Template 5.1 in
// templatesdrs[], leaving the `if (number == 1)` branch in extdrstemplate()
// unreachable dead code (max achievable coverage ~82.2%). Template counts and
// needext == 0 flags are pinned as upgrade sentinels.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/drstemplates.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <span>  // NOLINT

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/drstemplates.h"
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAreArray;

TEST(DrsTemplatesTest, GetTemplatesDrsAndIndexLookup) {
  const drstemplate* table = get_templatesdrs();
  ASSERT_NE(nullptr, table);

  constexpr auto kExpectedNums =
      std::to_array<g2int>({0, 2, 3, 4, 50, 51, 40, 41, 42, 40000, 40010});
  static_assert(kExpectedNums.size() == MAXDRSTEMP);

  for (g2int i = 0; i < MAXDRSTEMP; ++i) {
    EXPECT_EQ(kExpectedNums[i], table[i].template_num);
    EXPECT_EQ(0, table[i].needext);
    EXPECT_EQ(i, getdrsindex(kExpectedNums[i]));
  }

  EXPECT_EQ(-1, getdrsindex(-1));
  EXPECT_EQ(-1, getdrsindex(1));
  EXPECT_EQ(-1, getdrsindex(9999));
}

TEST(DrsTemplatesTest, GetAndExtDrsTemplate) {
  constexpr g2int kDrs0Map[] = {4, -2, -2, 1, 1};
  constexpr g2int kDrs3Map[] = {4, -2, -2, 1, 1, 1, 1, 4, 4,
                                4, 1,  1,  4, 1, 4, 1, 1, 1};
  constexpr g2int kDrs42Map[] = {4, -2, -2, 1, 1, 1, 1, -2};

  const drstemplate* table = get_templatesdrs();
  ASSERT_NE(nullptr, table);

  for (g2int i = 0; i < MAXDRSTEMP; ++i) {
    const g2int num = table[i].template_num;
    GTemplatePtr tmpl(getdrstemplate(num));
    ASSERT_NE(nullptr, tmpl) << "DRT 5." << num;
    EXPECT_EQ(5, tmpl->type);
    EXPECT_EQ(num, tmpl->num);
    EXPECT_EQ(table[i].mapdrslen, tmpl->maplen);
    EXPECT_EQ(0, tmpl->needext);
    EXPECT_EQ(0, tmpl->extlen);
    EXPECT_EQ(nullptr, tmpl->ext);

    std::array<g2int, 20> dummy_list{};
    GTemplatePtr ext_tmpl(extdrstemplate(num, dummy_list.data()));
    ASSERT_NE(nullptr, ext_tmpl);
    EXPECT_EQ(0, ext_tmpl->extlen);
    EXPECT_EQ(nullptr, ext_tmpl->ext);
  }

  {
    GTemplatePtr t0(getdrstemplate(0));
    ASSERT_NE(nullptr, t0);
    EXPECT_THAT(std::span<const g2int>(t0->map, t0->maplen),
                ElementsAreArray(kDrs0Map));
  }
  {
    GTemplatePtr t3(getdrstemplate(3));
    ASSERT_NE(nullptr, t3);
    EXPECT_THAT(std::span<const g2int>(t3->map, t3->maplen),
                ElementsAreArray(kDrs3Map));
  }
  {
    GTemplatePtr t42(getdrstemplate(42));
    ASSERT_NE(nullptr, t42);
    EXPECT_THAT(std::span<const g2int>(t42->map, t42->maplen),
                ElementsAreArray(kDrs42Map));
  }

  EXPECT_EQ(nullptr, getdrstemplate(1));
  EXPECT_EQ(nullptr, getdrstemplate(9999));

  std::array<g2int, 16> list{};
  EXPECT_EQ(nullptr, extdrstemplate(1, list.data()));
  EXPECT_EQ(nullptr, extdrstemplate(9999, list.data()));
}

}  // namespace
}  // namespace autotest2
