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
// Tests g2clib Section 8 ("7777") finalizer (g2_gribend.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_gribend.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <span>  // NOLINT

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;

TEST(G2GribEndTest, RejectsInvalidMessageStates) {
  std::array<unsigned char, 512> cgrib{};

  // No "GRIB" signature -> -1.
  EXPECT_EQ(-1, g2_gribend(cgrib.data()));

  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  // Last section is Section 1 (not 7) -> -4.
  EXPECT_EQ(-4, g2_gribend(cgrib.data()));

  // Corrupted Section 0 total length (< 37) -> -3.
  cgrib[15] = 20;
  EXPECT_EQ(-3, g2_gribend(cgrib.data()));
}

TEST(G2GribEndTest, Appends7777AndUpdatesTotalLength) {
  std::array<unsigned char, 512> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;
  ASSERT_GT(g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            37);

  std::array<g2int, 40> ipdstmpl{};
  std::array<g2int, 20> idrstmpl{};
  std::array<g2float, 4> fld = {1.0f, 2.0f, 3.0f, 4.0f};
  const g2int before_end =
      g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                  idrstmpl.data(), fld.data(), 4, 255, nullptr);
  ASSERT_GT(before_end, 37);

  const g2int total_len = g2_gribend(cgrib.data());
  ASSERT_EQ(before_end + 4, total_len);
  EXPECT_THAT(std::span<const unsigned char>(cgrib).subspan(before_end, 4),
              ElementsAre('7', '7', '7', '7'));

  std::array<g2int, 3> out_sec0{};
  std::array<g2int, 13> out_sec1{};
  g2int numfields = 0;
  g2int numlocal = 0;
  EXPECT_EQ(0, g2_info(cgrib.data(), out_sec0.data(), out_sec1.data(),
                       &numfields, &numlocal));
  EXPECT_EQ(total_len, out_sec0[2]);
  EXPECT_EQ(1, numfields);
  EXPECT_EQ(0, numlocal);
}

}  // namespace
}  // namespace autotest2
