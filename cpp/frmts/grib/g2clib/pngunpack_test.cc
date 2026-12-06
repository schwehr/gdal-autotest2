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
// Tests g2clib PNG unpacker (pngunpack.c).
// Note:
//   - google3 builds GDAL with USE_PNG enabled (//third_party/gdal/BUILD).
//   - 4 OOM-handler lines inside pngunpack.c cannot fire under normal
//     allocations (~87.9% max line coverage).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/pngunpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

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

TEST(PngUnpackTest, UnpacksZeroBitsAndAllBitDepthsWithScaling) {
  const g2int ref_50 = static_cast<g2int>(std::bit_cast<uint32_t>(50.0f));
  std::array<g2int, 5> tmpl_const = {ref_50, 0, 1, 0, 0};  // D=1 -> 5.0
  std::array<unsigned char, 4> dummy{};
  std::array<g2float, 4> out{};
  EXPECT_EQ(0, pngunpack(dummy.data(), 0, tmpl_const.data(), 4, out.data()));
  EXPECT_THAT(out, ElementsAre(FloatEq(5.0f), FloatEq(5.0f), FloatEq(5.0f),
                               FloatEq(5.0f)));

  // Unpack 8, 16, 24, and 32-bit streams encoded by enc_png with E=1, D=1.
  for (g2int nbits : {8, 16, 24, 32}) {
    SCOPED_TRACE(nbits);
    const g2int bytes_per_px = nbits / 8;
    std::vector<char> raw(static_cast<size_t>(4 * bytes_per_px), 0);
    for (g2int i = 0; i < 4; ++i) {
      raw[(i + 1) * bytes_per_px - 1] = static_cast<char>(i + 1);
    }
    std::vector<char> png(512, 0);
    const g2int png_len = enc_png(raw.data(), 2, 2, nbits, png.data());
    ASSERT_GT(png_len, 8);

    std::array<g2int, 5> tmpl = {ref_50, 1, 1, nbits, 0};  // (50 + val*2)*0.1
    std::array<g2float, 4> fld{};
    ASSERT_EQ(0, pngunpack(reinterpret_cast<unsigned char*>(png.data()),
                           png_len, tmpl.data(), 4, fld.data()));
    EXPECT_THAT(fld, ElementsAre(FloatEq(5.2f), FloatEq(5.4f), FloatEq(5.6f),
                                 FloatEq(5.8f)));
  }
}

TEST(PngUnpackTest, RejectsInvalidPngPayloadAndIntegerOverflow) {
  std::array<g2int, 5> tmpl = {0, 0, 0, 8, 0};
  std::array<unsigned char, 16> bad = {0, 1, 2, 3, 4, 5, 6, 7};
  std::array<g2float, 4> fld{};
  EXPECT_EQ(-3, pngunpack(bad.data(), static_cast<g2int>(bad.size()),
                          tmpl.data(), 4, fld.data()));

  // Overflow check: ndpts * (nbits / 8) > INT_MAX returns 1 immediately.
  tmpl[3] = 16;
  EXPECT_EQ(1, pngunpack(bad.data(), static_cast<g2int>(bad.size()),
                         tmpl.data(), 0x40000001, fld.data()));
}

}  // namespace
}  // namespace autotest2
