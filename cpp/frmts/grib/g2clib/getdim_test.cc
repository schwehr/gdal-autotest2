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
// Tests g2clib Section 3 grid dimension extractor (getdim.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/getdim.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(GetDimTest, ExtractsDimensionsForAllSupportedGridTemplates) {
  struct GridCase {
    g2int gdt_num;
    g2int scan_idx;
    g2int expected_w;
    g2int expected_h;
    g2int expected_scan;
  };
  constexpr auto kCases = std::to_array<GridCase>({
      {.gdt_num = 0,
       .scan_idx = 18,
       .expected_w = 10,
       .expected_h = 20,
       .expected_scan = 64},
      {.gdt_num = 1,
       .scan_idx = 18,
       .expected_w = 11,
       .expected_h = 21,
       .expected_scan = 0},
      {.gdt_num = 2,
       .scan_idx = 18,
       .expected_w = 12,
       .expected_h = 22,
       .expected_scan = 64},
      {.gdt_num = 3,
       .scan_idx = 18,
       .expected_w = 13,
       .expected_h = 23,
       .expected_scan = 128},
      {.gdt_num = 10,
       .scan_idx = 15,
       .expected_w = 14,
       .expected_h = 24,
       .expected_scan = 64},
      {.gdt_num = 20,
       .scan_idx = 17,
       .expected_w = 15,
       .expected_h = 25,
       .expected_scan = 64},
      {.gdt_num = 30,
       .scan_idx = 17,
       .expected_w = 16,
       .expected_h = 26,
       .expected_scan = 64},
      {.gdt_num = 40,
       .scan_idx = 18,
       .expected_w = 17,
       .expected_h = 27,
       .expected_scan = 64},
      {.gdt_num = 41,
       .scan_idx = 18,
       .expected_w = 18,
       .expected_h = 28,
       .expected_scan = 0},
      {.gdt_num = 42,
       .scan_idx = 18,
       .expected_w = 19,
       .expected_h = 29,
       .expected_scan = 64},
      {.gdt_num = 43,
       .scan_idx = 18,
       .expected_w = 20,
       .expected_h = 30,
       .expected_scan = 64},
      {.gdt_num = 90,
       .scan_idx = 16,
       .expected_w = 21,
       .expected_h = 31,
       .expected_scan = 64},
      {.gdt_num = 110,
       .scan_idx = 15,
       .expected_w = 22,
       .expected_h = 32,
       .expected_scan = 64},
  });

  for (const GridCase& c : kCases) {
    SCOPED_TRACE(c.gdt_num);
    std::array<unsigned char, 512> cgrib{};
    std::array<g2int, 3> listsec0 = {0, 2, 0};
    std::array<g2int, 13> listsec1{};
    const g2int sec3_off =
        g2_create(cgrib.data(), listsec0.data(), listsec1.data());
    ASSERT_EQ(37, sec3_off);

    std::array<g2int, 5> igds = {0, c.expected_w * c.expected_h, 0, 0,
                                 c.gdt_num};
    std::array<g2int, 40> igdstmpl{};
    igdstmpl[7] = c.expected_w;
    igdstmpl[8] = c.expected_h;
    igdstmpl[c.scan_idx] = c.expected_scan;
    ASSERT_GT(
        g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0),
        sec3_off);

    g2int width = -1;
    g2int height = -1;
    g2int iscan = -1;
    EXPECT_EQ(0, getdim(cgrib.data() + sec3_off, &width, &height, &iscan));
    EXPECT_EQ(c.expected_w, width);
    EXPECT_EQ(c.expected_h, height);
    EXPECT_EQ(c.expected_scan, iscan);
  }
}

TEST(GetDimTest, ZerosOutputsForUnsupportedTemplateAndUnpackError) {
  std::array<unsigned char, 512> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  const g2int sec3_off =
      g2_create(cgrib.data(), listsec0.data(), listsec1.data());
  ASSERT_EQ(37, sec3_off);

  // GDT 3.50 (Spherical Harmonics) hits default branch in getdim().
  std::array<g2int, 5> igds = {0, 6, 0, 0, 50};
  std::array<g2int, 40> igdstmpl = {1, 1, 1, 1, 1};
  ASSERT_GT(g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            sec3_off);

  g2int width = 99;
  g2int height = 99;
  g2int iscan = 99;
  EXPECT_EQ(0, getdim(cgrib.data() + sec3_off, &width, &height, &iscan));
  EXPECT_EQ(0, width);
  EXPECT_EQ(0, height);
  EXPECT_EQ(0, iscan);

  // Passing Section 1 (not Section 3) triggers g2_unpack3 error ->
  // width/height=0 while still returning 0 per getdim() contract.
  width = 77;
  height = 77;
  iscan = 55;
  EXPECT_EQ(0, getdim(cgrib.data() + 16, &width, &height, &iscan));
  EXPECT_EQ(0, width);
  EXPECT_EQ(0, height);
  EXPECT_EQ(55, iscan);
}

}  // namespace
}  // namespace autotest2
