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
// Tests g2clib Section 5 data representation unpacker (g2_unpack5.c).
// Note:
//   - google3 sets GRIB_MAX_POINTS=134217728 in //third_party/gdal/BUILD
//     (local_defines_gdal).
//   - Upstream g2_unpack5() `if (needext == 1)` block is dead code because none
//     of the active DRS templates set needext == 1, and calloc() OOM checks
//     cannot fire under normal allocations (~68.8% max line coverage).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_unpack5.c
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

TEST(G2Unpack5Test, UnpacksSimpleSection5Template) {
  // Section 5 for DRT 5.0 (length = 21 bytes):
  //   bytes 0..3: len = 21
  //   byte  4:    sec = 5
  //   bytes 5..8: ndpts = 6
  //   bytes 9..10: idrsnum = 0
  //   bytes 11..14: reference value (IEEE float 1.0f = 0x3F800000)
  //   bytes 15..16: E = -2 (signed big-endian: 0x8002)
  //   bytes 17..18: D = 1  (0x0001)
  //   byte  19: nbits = 8
  //   byte  20: type = 0 (float)
  std::array<unsigned char, 21> sec5 = {0, 0,    0,    21,   5,    0,    0,
                                        0, 6,    0,    0,    0x3F, 0x80, 0,
                                        0, 0x80, 0x02, 0x00, 1,    8,    0};
  g2int iofst = 0;
  g2int ndpts = 0;
  g2int idrsnum = -1;
  g2int* raw_tmpl = nullptr;
  g2int mapdrslen = 0;
  const g2int err = g2_unpack5(sec5.data(), sec5.size(), &iofst, &ndpts,
                               &idrsnum, &raw_tmpl, &mapdrslen);
  std::unique_ptr<g2int[], FreeDeleter> tmpl_guard(raw_tmpl);
  ASSERT_EQ(0, err);
  EXPECT_EQ(21 * 8, iofst);
  EXPECT_EQ(6, ndpts);
  EXPECT_EQ(0, idrsnum);
  ASSERT_EQ(5, mapdrslen);
  EXPECT_THAT(std::span<const g2int>(raw_tmpl, mapdrslen),
              ElementsAre(0x3F800000, -2, 1, 8, 0));
}

TEST(G2Unpack5Test,
     RejectsInvalidSectionExcessivePointsTruncationAndBadTemplate) {
  std::array<unsigned char, 21> sec5 = {0, 0, 0, 21, 5, 0, 0, 0, 6, 0, 0};

  g2int iofst = 0;
  g2int ndpts = 0;
  g2int idrsnum = -1;
  g2int* raw_tmpl = nullptr;
  g2int mapdrslen = 0;

  // Wrong section number -> 2.
  sec5[4] = 4;
  EXPECT_EQ(2, g2_unpack5(sec5.data(), sec5.size(), &iofst, &ndpts, &idrsnum,
                          &raw_tmpl, &mapdrslen));
  sec5[4] = 5;

  // Truncated before ndpts field finishes (6 bytes) -> 6.
  iofst = 0;
  EXPECT_EQ(6, g2_unpack5(sec5.data(), 6, &iofst, &ndpts, &idrsnum, &raw_tmpl,
                          &mapdrslen));

  // Truncated at idrsnum field (10 bytes): upstream g2_unpack5.c ignores the
  // gbit2() return value when reading idrsnum, so it leaves caller-initialized
  // idrsnum = 0 unchanged, treats it as DRT 5.0, allocates a zero-filled
  // *idrstmpl, and returns 0.
  iofst = 0;
  idrsnum = 0;
  raw_tmpl = nullptr;
  const g2int trunc_err = g2_unpack5(sec5.data(), 10, &iofst, &ndpts, &idrsnum,
                                     &raw_tmpl, &mapdrslen);
  std::unique_ptr<g2int[], FreeDeleter> trunc_tmpl_guard(raw_tmpl);
  EXPECT_EQ(0, trunc_err);
  EXPECT_EQ(0, idrsnum);
  ASSERT_EQ(5, mapdrslen);
  ASSERT_NE(nullptr, trunc_tmpl_guard);
  EXPECT_THAT(std::span<const g2int>(trunc_tmpl_guard.get(), mapdrslen),
              ElementsAre(0, 0, 0, 0, 0));

  // ndpts > GRIB_MAX_POINTS (134217728) -> 6.
  std::array<unsigned char, 21> huge = sec5;
  huge[5] = 0x10;  // 0x10000000 = 268435456 points
  iofst = 0;
  raw_tmpl = nullptr;
  EXPECT_EQ(6, g2_unpack5(huge.data(), huge.size(), &iofst, &ndpts, &idrsnum,
                          &raw_tmpl, &mapdrslen));

  // Unsupported DRT 5.999 -> 7.
  std::array<unsigned char, 21> undef = sec5;
  undef[9] = 0x03;
  undef[10] = 0xE7;
  iofst = 0;
  raw_tmpl = nullptr;
  EXPECT_EQ(7, g2_unpack5(undef.data(), undef.size(), &iofst, &ndpts, &idrsnum,
                          &raw_tmpl, &mapdrslen));
}

}  // namespace
}  // namespace autotest2
