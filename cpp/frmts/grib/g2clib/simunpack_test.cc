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
// Tests g2clib simple data unpacker (simunpack.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/simunpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstdint>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;
using ::testing::FloatEq;

TEST(SimUnpackTest, UnpacksZeroBitsAndScaledNonZeroBits) {
  // Reference value IEEE bits as g2int stored directly in idrstmpl[0].
  const g2int ref_250 = static_cast<g2int>(std::bit_cast<uint32_t>(250.0f));
  std::array<g2int, 5> idrstmpl = {ref_250, 0, 1, 0, 0};  // R=250, D=1, nbits=0
  std::array<unsigned char, 16> cpack{};
  std::array<g2float, 4> fld{};

  EXPECT_EQ(0, simunpack(cpack.data(), 0, idrstmpl.data(), 4, fld.data()));
  // With D = 1, ref / 10^1 = 25.0.
  EXPECT_THAT(fld, ElementsAre(FloatEq(25.0f), FloatEq(25.0f), FloatEq(25.0f),
                               FloatEq(25.0f)));

  // Non-zero nbits = 8 with bscale = 1 (2^1 = 2), dscale = 0.
  const g2int ref_10 = static_cast<g2int>(std::bit_cast<uint32_t>(10.0f));
  idrstmpl = {ref_10, 1, 0, 8, 0};
  std::array<unsigned char, 4> packed_bytes = {0, 1, 2, 5};
  EXPECT_EQ(0,
            simunpack(packed_bytes.data(), 4, idrstmpl.data(), 4, fld.data()));
  EXPECT_THAT(fld, ElementsAre(10.0f, 12.0f, 14.0f, 20.0f));

  // G2_UNKNOWN_SIZE (-1) also allowed when buffer length is unknown.
  std::array<g2float, 4> fld2{};
  EXPECT_EQ(0, simunpack(packed_bytes.data(), G2_UNKNOWN_SIZE, idrstmpl.data(),
                         4, fld2.data()));
  EXPECT_THAT(fld2, ElementsAre(10.0f, 12.0f, 14.0f, 20.0f));
}

TEST(SimUnpackTest, UnpacksFull32BitAndEmptyFields) {
  const g2int ref_zero = static_cast<g2int>(std::bit_cast<uint32_t>(0.0f));
  std::array<g2int, 5> idrstmpl = {ref_zero, 0, 0, 32, 0};
  std::array<unsigned char, 8> raw = {0, 0, 0, 3, 0, 0, 0, 7};
  std::array<g2float, 2> fld{};
  EXPECT_EQ(0, simunpack(raw.data(), 8, idrstmpl.data(), 2, fld.data()));
  EXPECT_THAT(fld, ElementsAre(3.0f, 7.0f));

  // Unpacking 0 points succeeds cleanly (assumes calloc(0) returns non-NULL).
  EXPECT_EQ(0, simunpack(raw.data(), 0, idrstmpl.data(), 0, fld.data()));
}

}  // namespace
}  // namespace autotest2
