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
// Tests g2clib JPEG2000 unpacker (jpcunpack.c).
// Note:
//   - dec_jpeg2000() delegates to GDAL's JP2KAK driver; test expectations rely
//     on JP2KAK `CODEC=J2K` + `QUALITY=100` producing lossless integer samples.
//   - jpcunpack.c calloc() OOM paths cannot fire under normal allocations.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/jpcunpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstdint>
#include <memory>
#include <span>  // NOLINT
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/port/cpl_error.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;
using ::testing::FloatEq;

class JpcUnpackTest : public ::testing::Test {
 protected:
  static void SetUpTestSuite() { GDALRegister_JP2KAK(); }
};

TEST_F(JpcUnpackTest, UnpacksZeroBitsAndScaledJ2kCodestream) {
  const g2int ref_100 = static_cast<g2int>(std::bit_cast<uint32_t>(100.0f));
  std::array<g2int, 7> drs_const = {ref_100, 0, 1, 0, 0, 0, 0};
  std::array<unsigned char, 4> dummy{};
  g2float* raw_const = nullptr;
  const g2int const_err =
      jpcunpack(dummy.data(), 0, drs_const.data(), 4, &raw_const);
  std::unique_ptr<g2float[], FreeDeleter> const_guard(raw_const);
  ASSERT_EQ(0, const_err);
  EXPECT_THAT(std::span<const g2float>(raw_const, 4),
              ElementsAre(FloatEq(10.0f), FloatEq(10.0f), FloatEq(10.0f),
                          FloatEq(10.0f)));

  // Unpack non-constant J2K codestream with E=1 (bscale=2), D=1 (dscale=0.1).
  constexpr std::array<uint8_t, 4> kPixels = {0, 5, 10, 15};
  const std::vector<unsigned char> j2k = EncodeJ2kCodestream(
      2, 2, 1, GDT_Byte, kPixels, "jpcunpack_test", "jpcunpack_2x2.jpc");
  ASSERT_FALSE(j2k.empty());

  std::array<g2int, 7> drs_scaled = {ref_100, 1, 1, 8, 0, 0, 0};
  g2float* raw_fld = nullptr;
  const g2int fld_err =
      jpcunpack(const_cast<unsigned char*>(j2k.data()),
                static_cast<g2int>(j2k.size()), drs_scaled.data(), 4, &raw_fld);
  std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
  ASSERT_EQ(0, fld_err);
  // (ref + pixel * 2) * 0.1 = 10, 11, 12, 13.
  EXPECT_THAT(std::span<const g2float>(raw_fld, 4),
              ElementsAre(FloatEq(10.0f), FloatEq(11.0f), FloatEq(12.0f),
                          FloatEq(13.0f)));
}

TEST_F(JpcUnpackTest, RejectsInvalidCountsAndCorruptCodestream) {
  std::array<g2int, 7> drs = {0, 0, 0, 8, 0, 0, 0};
  std::array<unsigned char, 8> garbage = {1, 2, 3, 4, 5, 6, 7, 8};
  g2float* raw_fld = nullptr;

  // 1. Valid 2x2 J2K codestream with mismatched ndpts fails dec_jpeg2000 (-5)
  // -> jpcunpack returns -1 without allocating *fld.
  constexpr std::array<uint8_t, 4> kPixels = {1, 2, 3, 4};
  const std::vector<unsigned char> j2k = EncodeJ2kCodestream(
      2, 2, 1, GDT_Byte, kPixels, "jpcunpack_test", "jpcunpack_bad_ndpts.jpc");
  ASSERT_FALSE(j2k.empty());
  EXPECT_EQ(-1,
            jpcunpack(const_cast<unsigned char*>(j2k.data()),
                      static_cast<g2int>(j2k.size()), drs.data(), 0, &raw_fld));
  EXPECT_EQ(nullptr, raw_fld);
  EXPECT_EQ(-1, jpcunpack(const_cast<unsigned char*>(j2k.data()),
                          static_cast<g2int>(j2k.size()), drs.data(), 4000,
                          &raw_fld));
  EXPECT_EQ(nullptr, raw_fld);

  // 2. ndpts > 500 * 1024 * 1024 when nbits == 0 triggers explicit 2 GB guard.
  drs[3] = 0;
  EXPECT_EQ(-1, jpcunpack(garbage.data(), 8, drs.data(), 500 * 1024 * 1024 + 1,
                          &raw_fld));
  EXPECT_EQ(nullptr, raw_fld);
  drs[3] = 8;

  // 3. Corrupt J2K payload triggers GDALOpen error -> -1 with *fld == nullptr.
  {
    CPLErrorReset();
    WithQuietHandler quiet;
    EXPECT_EQ(-1, jpcunpack(garbage.data(), 8, drs.data(), 4, &raw_fld));
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    CPLErrorReset();
  }
  EXPECT_EQ(nullptr, raw_fld);
}

}  // namespace
}  // namespace autotest2
