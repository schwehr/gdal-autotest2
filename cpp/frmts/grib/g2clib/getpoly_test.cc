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
// Tests g2clib Section 3 spectral truncation extractor (getpoly.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/getpoly.c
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

TEST(GetPolyTest, ExtractsTruncationParametersForSpectralTemplates) {
  for (g2int gdt_num : {50, 51, 52, 53}) {
    SCOPED_TRACE(gdt_num);
    std::array<unsigned char, 512> cgrib{};
    std::array<g2int, 3> listsec0 = {0, 2, 0};
    std::array<g2int, 13> listsec1{};
    const g2int sec3_off =
        g2_create(cgrib.data(), listsec0.data(), listsec1.data());
    ASSERT_EQ(37, sec3_off);

    std::array<g2int, 5> igds = {0, 12, 0, 0, gdt_num};
    std::array<g2int, 40> igdstmpl{};
    igdstmpl[0] = 20 + gdt_num;
    igdstmpl[1] = 21 + gdt_num;
    igdstmpl[2] = 22 + gdt_num;
    ASSERT_GT(
        g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0),
        sec3_off);

    g2int jj = -1;
    g2int kk = -1;
    g2int mm = -1;
    EXPECT_EQ(0, getpoly(cgrib.data() + sec3_off, &jj, &kk, &mm));
    EXPECT_EQ(igdstmpl[0], jj);
    EXPECT_EQ(igdstmpl[1], kk);
    EXPECT_EQ(igdstmpl[2], mm);
  }
}

TEST(GetPolyTest, ZerosOutputsForNonSpectralTemplateAndUnpackError) {
  std::array<unsigned char, 512> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  const g2int sec3_off =
      g2_create(cgrib.data(), listsec0.data(), listsec1.data());
  ASSERT_EQ(37, sec3_off);

  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;
  ASSERT_GT(g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            sec3_off);

  g2int jj = 99;
  g2int kk = 99;
  g2int mm = 99;
  EXPECT_EQ(0, getpoly(cgrib.data() + sec3_off, &jj, &kk, &mm));
  EXPECT_EQ(0, jj);
  EXPECT_EQ(0, kk);
  EXPECT_EQ(0, mm);

  // Passing Section 1 instead of Section 3 triggers g2_unpack3 failure -> zeros
  // while still returning 0 per getpoly() contract.
  jj = 77;
  kk = 77;
  mm = 77;
  EXPECT_EQ(0, getpoly(cgrib.data() + 16, &jj, &kk, &mm));
  EXPECT_EQ(0, jj);
  EXPECT_EQ(0, kk);
  EXPECT_EQ(0, mm);
}

}  // namespace
}  // namespace autotest2
