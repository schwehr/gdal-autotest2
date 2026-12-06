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
// Tests g2clib Section 1 identification unpacker (g2_unpack1.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_unpack1.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <memory>
#include <span>  // NOLINT

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAreArray;

TEST(G2Unpack1Test, UnpacksSection1) {
  std::array<unsigned char, 64> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1 = {9,  161, 2,  1,  0, 2025, 11,
                                    20, 18,  45, 30, 1, 2};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  g2int iofst = 16 * 8;
  g2int* raw_ids = nullptr;
  g2int idslen = 0;
  const g2int err = g2_unpack1(cgrib.data(), &iofst, &raw_ids, &idslen);
  std::unique_ptr<g2int[], FreeDeleter> ids_guard(raw_ids);
  ASSERT_EQ(0, err);
  EXPECT_EQ(37 * 8, iofst);
  ASSERT_EQ(13, idslen);
  EXPECT_THAT(std::span<const g2int>(raw_ids, idslen),
              ElementsAreArray(listsec1));
}

TEST(G2Unpack1Test, RejectsWrongSectionNumber) {
  std::array<unsigned char, 64> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1 = {9,  161, 2,  1,  0, 2025, 11,
                                    20, 18,  45, 30, 1, 2};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  // Wrong section number (not 1) -> returns 2 without allocating ids.
  cgrib[20] = 3;
  g2int iofst = 16 * 8;
  g2int* err_ids = nullptr;
  g2int err_len = 0;
  EXPECT_EQ(2, g2_unpack1(cgrib.data(), &iofst, &err_ids, &err_len));
  EXPECT_EQ(nullptr, err_ids);
}

}  // namespace
}  // namespace autotest2
