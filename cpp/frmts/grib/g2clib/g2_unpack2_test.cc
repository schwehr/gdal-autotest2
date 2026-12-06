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
// Tests g2clib Section 2 local-use unpacker (g2_unpack2.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_unpack2.c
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

TEST(G2Unpack2Test, UnpacksNonEmptyAndEmptySection2) {
  std::array<unsigned char, 128> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  const g2int sec1_end =
      g2_create(cgrib.data(), listsec0.data(), listsec1.data());
  ASSERT_EQ(37, sec1_end);

  std::array<unsigned char, 4> payload = {0xDE, 0xAD, 0xBE, 0xEF};
  ASSERT_EQ(sec1_end + 9, g2_addlocal(cgrib.data(), payload.data(), 4));

  g2int iofst = sec1_end * 8;
  g2int lencsec2 = -1;
  unsigned char* raw_sec2 = nullptr;
  const g2int err = g2_unpack2(cgrib.data(), &iofst, &lencsec2, &raw_sec2);
  std::unique_ptr<unsigned char[], FreeDeleter> sec2_guard(raw_sec2);
  ASSERT_EQ(0, err);
  EXPECT_EQ((sec1_end + 9) * 8, iofst);
  ASSERT_EQ(4, lencsec2);
  EXPECT_THAT(std::span<const unsigned char>(raw_sec2, lencsec2),
              ElementsAre(0xDE, 0xAD, 0xBE, 0xEF));

  // Empty Section 2 (5-byte header only) sets *csec2 = nullptr and returns 0.
  std::array<unsigned char, 128> empty_msg{};
  ASSERT_EQ(37, g2_create(empty_msg.data(), listsec0.data(), listsec1.data()));
  ASSERT_EQ(37 + 5, g2_addlocal(empty_msg.data(), nullptr, 0));
  iofst = 37 * 8;
  lencsec2 = -1;
  raw_sec2 = nullptr;
  ASSERT_EQ(0, g2_unpack2(empty_msg.data(), &iofst, &lencsec2, &raw_sec2));
  EXPECT_EQ(0, lencsec2);
  EXPECT_EQ(nullptr, raw_sec2);
}

TEST(G2Unpack2Test, RejectsWrongSectionNumber) {
  std::array<unsigned char, 128> msg{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(msg.data(), listsec0.data(), listsec1.data()));
  ASSERT_EQ(37 + 5, g2_addlocal(msg.data(), nullptr, 0));

  msg[37 + 4] = 3;
  g2int iofst = 37 * 8;
  g2int lencsec2 = -1;
  unsigned char* raw_sec2 = nullptr;
  EXPECT_EQ(2, g2_unpack2(msg.data(), &iofst, &lencsec2, &raw_sec2));
  EXPECT_EQ(nullptr, raw_sec2);
}

}  // namespace
}  // namespace autotest2
