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
// Tests g2clib GRIB2 message scanner (g2_info.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_info.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <cstring>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAreArray;

void BuildMultiFieldMessageWithLocals(std::vector<unsigned char>& buf) {
  buf.assign(1024, 0);
  std::array<g2int, 3> listsec0 = {10, 2, 0};
  std::array<g2int, 13> listsec1 = {7, 0, 2, 1, 1, 2026, 4, 1, 6, 0, 0, 0, 1};
  ASSERT_EQ(37, g2_create(buf.data(), listsec0.data(), listsec1.data()));

  std::array<unsigned char, 3> sec2_a = {1, 2, 3};
  ASSERT_GT(g2_addlocal(buf.data(), sec2_a.data(), 3), 37);

  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;
  ASSERT_GT(g2_addgrid(buf.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            37);

  std::array<g2int, 40> ipdstmpl{};
  std::array<g2int, 20> idrstmpl{};
  std::array<g2float, 4> fld = {1.0f, 2.0f, 3.0f, 4.0f};
  ASSERT_GT(g2_addfield(buf.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                        idrstmpl.data(), fld.data(), 4, 255, nullptr),
            37);

  // After Section 2 local section, Section 3 grid must follow before Section 4.
  std::array<unsigned char, 2> sec2_b = {4, 5};
  ASSERT_GT(g2_addlocal(buf.data(), sec2_b.data(), 2), 37);
  ASSERT_GT(g2_addgrid(buf.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            37);
  ASSERT_GT(g2_addfield(buf.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                        idrstmpl.data(), fld.data(), 4, 255, nullptr),
            37);

  const g2int total = g2_gribend(buf.data());
  ASSERT_GT(total, 37);
  buf.resize(total);
}

TEST(G2InfoTest, CountsFieldsAndLocalsWithWmoPrefix) {
  std::vector<unsigned char> msg;
  ASSERT_NO_FATAL_FAILURE(BuildMultiFieldMessageWithLocals(msg));

  // Prepend 16 bytes of WMO header (must still find "GRIB" within 100 bytes).
  std::vector<unsigned char> prefixed(16, ' ');
  prefixed.insert(prefixed.end(), msg.begin(), msg.end());

  std::array<g2int, 3> sec0{};
  std::array<g2int, 13> sec1{};
  g2int numfields = 0;
  g2int numlocal = 0;

  ASSERT_EQ(0, g2_info(prefixed.data(), sec0.data(), sec1.data(), &numfields,
                       &numlocal));
  EXPECT_EQ(10, sec0[0]);
  EXPECT_EQ(2, sec0[1]);
  EXPECT_EQ(static_cast<g2int>(msg.size()), sec0[2]);
  EXPECT_EQ(2, numfields);
  EXPECT_EQ(2, numlocal);
  EXPECT_THAT(sec1, ElementsAreArray(std::array<g2int, 13>{
                        7, 0, 2, 1, 1, 2026, 4, 1, 6, 0, 0, 0, 1}));
}

TEST(G2InfoTest, DetectsHeaderAndSectionErrors) {
  std::array<g2int, 3> sec0{};
  std::array<g2int, 13> sec1{};
  g2int numfields = 0;
  g2int numlocal = 0;

  // 1. No "GRIB" in first 100 bytes -> 1.
  std::array<unsigned char, 128> blanks{};
  EXPECT_EQ(1, g2_info(blanks.data(), sec0.data(), sec1.data(), &numfields,
                       &numlocal));

  std::vector<unsigned char> base;
  ASSERT_NO_FATAL_FAILURE(BuildMultiFieldMessageWithLocals(base));

  // 2. Wrong edition (edition = 1) -> 2.
  {
    std::vector<unsigned char> bad = base;
    bad[7] = 1;
    EXPECT_EQ(2, g2_info(bad.data(), sec0.data(), sec1.data(), &numfields,
                         &numlocal));
  }

  // 3. Section 1 number byte overwritten to 2 -> 3.
  {
    std::vector<unsigned char> bad = base;
    bad[20] = 2;
    EXPECT_EQ(3, g2_info(bad.data(), sec0.data(), sec1.data(), &numfields,
                         &numlocal));
  }

  // 4. Corrupt Section 2 number to invalid section 9 -> 6.
  {
    std::vector<unsigned char> bad = base;
    bad[37 + 4] = 9;
    EXPECT_EQ(6, g2_info(bad.data(), sec0.data(), sec1.data(), &numfields,
                         &numlocal));
  }

  // 5. Early "7777" before reaching Section 0 total length -> 4.
  {
    std::vector<unsigned char> bad = base;
    std::memcpy(&bad[37], "7777", 4);
    EXPECT_EQ(4, g2_info(bad.data(), sec0.data(), sec1.data(), &numfields,
                         &numlocal));
  }

  // 6. Overlarge Section 2 length exceeding Section 0 total length -> 5.
  // Overwriting trailing "7777" in place would trigger an upstream 1-byte OOB
  // read in g2_info() when reading `isecnum` before checking `ipos > lengrib`.
  {
    std::vector<unsigned char> bad = base;
    bad[37] = 0x01;
    EXPECT_EQ(5, g2_info(bad.data(), sec0.data(), sec1.data(), &numfields,
                         &numlocal));
  }
}

}  // namespace
}  // namespace autotest2
