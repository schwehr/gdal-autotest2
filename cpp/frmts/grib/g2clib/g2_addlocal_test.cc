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
// Tests g2clib Section 2 local-use builder (g2_addlocal.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_addlocal.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <cstring>
#include <memory>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(G2AddLocalTest, ValidatesMessageStateErrors) {
  std::array<unsigned char, 512> cgrib{};
  std::array<unsigned char, 4> payload = {'L', 'O', 'C', '2'};

  // Not initialized with "GRIB" -> -1.
  EXPECT_EQ(-1, g2_addlocal(cgrib.data(), payload.data(), 4));

  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  // Add a grid (Section 3) so previous section is 3 (neither 1 nor 7) -> -4.
  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;
  const g2int after_grid =
      g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0);
  ASSERT_GT(after_grid, 37);
  EXPECT_EQ(-4, g2_addlocal(cgrib.data(), payload.data(), 4));

  // Add a field (Section 4-7) and close with "7777" -> -2.
  std::array<g2int, 40> ipdstmpl{};
  std::array<g2int, 20> idrstmpl{};
  std::array<g2float, 4> fld = {1.0f, 2.0f, 3.0f, 4.0f};
  ASSERT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                        idrstmpl.data(), fld.data(), 4, 255, nullptr),
            after_grid);
  ASSERT_GT(g2_gribend(cgrib.data()), after_grid);
  EXPECT_EQ(-2, g2_addlocal(cgrib.data(), payload.data(), 4));
}

TEST(G2AddLocalTest, RejectsCorruptedSectionLengths) {
  std::array<unsigned char, 256> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  // Shrink Section 0 total length byte below 37 -> len > lencurr (-3).
  cgrib[15] = 20;
  std::array<unsigned char, 4> payload = {'A', 'B', 'C', 'D'};
  EXPECT_EQ(-3, g2_addlocal(cgrib.data(), payload.data(), 4));
}

TEST(G2AddLocalTest, AddsNonEmptyAndEmptyLocalSectionsAfterSec1AndSec7) {
  std::array<unsigned char, 512> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  const g2int sec1_len =
      g2_create(cgrib.data(), listsec0.data(), listsec1.data());
  ASSERT_EQ(37, sec1_len);

  std::array<unsigned char, 5> local_data = {10, 20, 30, 40, 50};
  const g2int after_sec2 = g2_addlocal(cgrib.data(), local_data.data(), 5);
  EXPECT_EQ(sec1_len + 5 + 5, after_sec2);

  g2int iofst = sec1_len * 8;
  g2int out_len = 0;
  unsigned char* raw_sec2 = nullptr;
  ASSERT_EQ(0, g2_unpack2(cgrib.data(), &iofst, &out_len, &raw_sec2));
  std::unique_ptr<unsigned char[], FreeDeleter> sec2_guard(raw_sec2);
  ASSERT_EQ(5, out_len);
  EXPECT_EQ(0, std::memcmp(raw_sec2, local_data.data(), 5));

  // Add Section 3 and Section 4-7, then add a 0-length Section 2 after
  // Section 7.
  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;
  ASSERT_GT(g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            after_sec2);
  std::array<g2int, 40> ipdstmpl{};
  std::array<g2int, 20> idrstmpl{};
  std::array<g2float, 4> fld = {5.0f, 6.0f, 7.0f, 8.0f};
  const g2int after_field =
      g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                  idrstmpl.data(), fld.data(), 4, 255, nullptr);
  ASSERT_GT(after_field, after_sec2);

  const g2int after_empty_sec2 = g2_addlocal(cgrib.data(), nullptr, 0);
  EXPECT_EQ(after_field + 5, after_empty_sec2);
}

}  // namespace
}  // namespace autotest2
