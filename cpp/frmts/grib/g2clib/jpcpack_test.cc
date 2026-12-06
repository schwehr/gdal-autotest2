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
// Tests g2clib JPEG2000 packer (jpcpack.c).
// Note: google3 builds GDAL without USE_JPEG2000, so enc_jpeg2000() is a stub
// returning 0; thus the -3 retry path in jpcpack() cannot trigger (~92.8%
// max).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/jpcpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstdint>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(JpcPackTest, HandlesConstantFieldsWithAndWithoutDecimalScale) {
  std::array<g2float, 4> const_fld = {1.25f, 1.25f, 1.25f, 1.25f};
  std::array<unsigned char, 64> cpack{};

  // dscale == 1.0 (E=0, D=0).
  std::array<g2int, 7> tmpl_no_d = {0, 0, 0, 8, 0, 0, 0};
  g2int lcpack = 64;
  jpcpack(const_fld.data(), 2, 2, tmpl_no_d.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(0, tmpl_no_d[3]);
  EXPECT_FLOAT_EQ(1.25f,
                  std::bit_cast<g2float>(static_cast<uint32_t>(tmpl_no_d[0])));

  // dscale != 1.0 (D=1 -> resets E/D to 0 and computes floored reference 1.2f).
  std::array<g2int, 7> tmpl_d1 = {0, 1, 1, 8, 0, 0, 0};
  lcpack = 64;
  jpcpack(const_fld.data(), 2, 2, tmpl_d1.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_FLOAT_EQ(1.2f,
                  std::bit_cast<g2float>(static_cast<uint32_t>(tmpl_d1[0])));
  EXPECT_EQ(0, tmpl_d1[1]);
  EXPECT_EQ(0, tmpl_d1[2]);
  EXPECT_EQ(0, tmpl_d1[3]);
}

TEST(JpcPackTest,
     ComputesQuantizationForNonConstantFieldsWithAndWithoutBinaryScale) {
  std::array<g2float, 4> fld = {5.0f, 10.0f, 20.0f, 1.0f};
  std::array<unsigned char, 128> cpack{};

  // idrstmpl[1] == 0 branch (decimal scaling only): range 19 -> 5 bits.
  std::array<g2int, 7> tmpl_e0 = {0, 0, 0, 0, 0, 0, 0};
  g2int lcpack = 128;
  jpcpack(fld.data(), 2, 2, tmpl_e0.data(), cpack.data(), &lcpack);
  // enc_jpeg2000 stub returns 0 -> lcpack is 0.
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(5, tmpl_e0[3]);
  EXPECT_EQ(0, tmpl_e0[4]);

  // idrstmpl[1] != 0 branch (binary scaling E=-1, D=1): range 380 -> 9 bits.
  std::array<g2int, 7> tmpl_e_neg = {0, -1, 1, 0, 0, 1, 10};
  lcpack = 128;
  jpcpack(fld.data(), 2, 2, tmpl_e_neg.data(), cpack.data(), &lcpack);
  EXPECT_EQ(0, lcpack);
  EXPECT_EQ(9, tmpl_e_neg[3]);
}

}  // namespace
}  // namespace autotest2
