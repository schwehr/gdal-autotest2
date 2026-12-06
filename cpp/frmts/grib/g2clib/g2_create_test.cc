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
// Tests g2clib GRIB2 message initialization (g2_create.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_create.c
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

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;

TEST(G2CreateTest, RejectsNonGrib2Edition) {
  std::array<unsigned char, 64> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 1, 0};
  std::array<g2int, 13> listsec1{};

  EXPECT_EQ(-1, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));
}

TEST(G2CreateTest, WritesSection0AndSection1AndRoundTrips) {
  std::array<unsigned char, 128> cgrib{};
  std::array<g2int, 3> listsec0 = {2, 2, 0};  // discipline=2, edition=2
  std::array<g2int, 13> listsec1 = {7,  4,  2,  1,  1, 2026, 3,
                                    15, 12, 30, 45, 0, 1};

  const g2int len = g2_create(cgrib.data(), listsec0.data(), listsec1.data());
  ASSERT_EQ(37, len);

  // Verify GRIB magic, edition, initial length (37), and Section 1 number.
  EXPECT_THAT(std::span<const unsigned char>(cgrib).first(4),
              ElementsAre('G', 'R', 'I', 'B'));
  EXPECT_EQ(2, cgrib[6]);
  EXPECT_EQ(2, cgrib[7]);
  EXPECT_EQ(37, cgrib[15]);
  EXPECT_EQ(21, cgrib[19]);  // Section 1 length = 21 bytes
  EXPECT_EQ(1, cgrib[20]);   // Section number = 1

  g2int iofst = 16 * 8;
  g2int* raw_ids = nullptr;
  g2int idslen = 0;
  const g2int err = g2_unpack1(cgrib.data(), &iofst, &raw_ids, &idslen);
  std::unique_ptr<g2int[], FreeDeleter> ids(raw_ids);
  ASSERT_EQ(0, err);
  ASSERT_EQ(13, idslen);
  EXPECT_THAT(std::span<const g2int>(ids.get(), idslen),
              ElementsAreArray(listsec1));
}

}  // namespace
}  // namespace autotest2
