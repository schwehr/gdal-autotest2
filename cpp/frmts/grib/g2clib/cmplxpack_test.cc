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
// Tests g2clib complex packing dispatcher (cmplxpack.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/cmplxpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstdint>
#include <span>  // NOLINT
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

TEST(CmplxPackTest, DispatchesToCompackWithoutMissingValues) {
  std::vector<g2float> fld(32);
  for (int i = 0; i < 32; ++i) {
    fld[i] = (i == 5 || i == 21) ? 9999.0f : static_cast<g2float>((i % 8) + 1);
  }

  std::array<g2int, 20> drs_cmplx{};
  drs_cmplx[2] = 1;
  drs_cmplx[6] = 0;
  std::vector<unsigned char> cpack_cmplx(512, 0);
  g2int lcpack_cmplx = 0;
  cmplxpack(fld.data(), static_cast<g2int>(fld.size()), 2, drs_cmplx.data(),
            cpack_cmplx.data(), &lcpack_cmplx);
  ASSERT_GT(lcpack_cmplx, 0);

  std::array<g2int, 20> drs_direct{};
  drs_direct[2] = 1;
  drs_direct[6] = 0;
  std::vector<unsigned char> cpack_direct(512, 0);
  g2int lcpack_direct = 0;
  compack(fld.data(), static_cast<g2int>(fld.size()), 2, drs_direct.data(),
          cpack_direct.data(), &lcpack_direct);

  EXPECT_EQ(lcpack_direct, lcpack_cmplx);
  EXPECT_EQ(drs_direct, drs_cmplx);
  EXPECT_THAT(std::span<const unsigned char>(cpack_cmplx.data(), lcpack_cmplx),
              ElementsAreArray(cpack_direct.data(), lcpack_direct));
}

TEST(CmplxPackTest, DispatchesToMisspackAndRejectsInvalidMissingOption) {
  std::vector<g2float> fld(32);
  for (int i = 0; i < 32; ++i) {
    fld[i] = (i == 5 || i == 21) ? 9999.0f : static_cast<g2float>((i % 8) + 1);
  }
  const g2int miss1_bits = static_cast<g2int>(std::bit_cast<uint32_t>(9999.0f));

  // 1. idrstmpl[6] == 1 dispatches to misspack() identically.
  std::array<g2int, 20> drs_cmplx{};
  drs_cmplx[2] = 1;
  drs_cmplx[6] = 1;
  drs_cmplx[7] = miss1_bits;
  std::vector<unsigned char> cpack_cmplx(512, 0);
  g2int lcpack_cmplx = 0;
  cmplxpack(fld.data(), static_cast<g2int>(fld.size()), 2, drs_cmplx.data(),
            cpack_cmplx.data(), &lcpack_cmplx);
  ASSERT_GT(lcpack_cmplx, 0);

  std::array<g2int, 20> drs_direct{};
  drs_direct[2] = 1;
  drs_direct[6] = 1;
  drs_direct[7] = miss1_bits;
  std::vector<unsigned char> cpack_direct(512, 0);
  g2int lcpack_direct = 0;
  misspack(fld.data(), static_cast<g2int>(fld.size()), 2, drs_direct.data(),
           cpack_direct.data(), &lcpack_direct);

  EXPECT_EQ(lcpack_direct, lcpack_cmplx);
  EXPECT_EQ(drs_direct, drs_cmplx);
  EXPECT_THAT(std::span<const unsigned char>(cpack_cmplx.data(), lcpack_cmplx),
              ElementsAreArray(cpack_direct.data(), lcpack_direct));

  // 2. Unrecognized missing option sets lcpack = -1.
  std::array<g2int, 20> drs_bad{};
  drs_bad[6] = 3;
  g2int lcpack = 0;
  cmplxpack(fld.data(), static_cast<g2int>(fld.size()), 2, drs_bad.data(),
            cpack_cmplx.data(), &lcpack);
  EXPECT_EQ(-1, lcpack);
}

}  // namespace
}  // namespace autotest2
