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
// Tests g2clib PNG encoder (enc_png.c).
// Note:
//   - google3 builds GDAL with USE_PNG enabled (//third_party/gdal/BUILD).
//   - Remaining uncovered lines inside enc_png.c (~89.1% max line coverage)
//     are unused `user_flush_data` (png_set_flush is never configured) and
//     libpng struct-creation OOM guards.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/enc_png.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <cstring>
#include <vector>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(EncPngTest, EncodesAndRoundTripsAllBitDepths) {
  constexpr std::array<unsigned char, 8> kPngSig = {0x89, 'P',  'N',  'G',
                                                    0x0D, 0x0A, 0x1A, 0x0A};

  for (g2int nbits : {8, 16, 24, 32}) {
    SCOPED_TRACE(nbits);
    constexpr g2int kWidth = 3;
    constexpr g2int kHeight = 2;
    const g2int bytes_per_px = nbits / 8;
    std::vector<char> raw(static_cast<size_t>(kWidth * kHeight * bytes_per_px));
    for (size_t i = 0; i < raw.size(); ++i) {
      raw[i] = static_cast<char>((i * 29 + nbits) & 0xFF);
    }

    std::vector<char> png(1024, 0);
    const int png_len = enc_png(raw.data(), kWidth, kHeight, nbits, png.data());
    ASSERT_GT(png_len, 8);
    EXPECT_EQ(0, std::memcmp(png.data(), kPngSig.data(), kPngSig.size()));

    std::vector<unsigned char> decoded(raw.size(), 0);
    g2int out_w = 0;
    g2int out_h = 0;
    ASSERT_EQ(0,
              dec_png(reinterpret_cast<unsigned char*>(png.data()), png_len,
                      &out_w, &out_h, decoded.data(), kWidth * kHeight, nbits));
    EXPECT_EQ(kWidth, out_w);
    EXPECT_EQ(kHeight, out_h);
    EXPECT_EQ(0, std::memcmp(raw.data(), decoded.data(), raw.size()));
  }
}

TEST(EncPngTest, InvalidBitDepthTriggersLibpngErrorCallback) {
  std::array<char, 16> raw{};
  std::array<char, 256> png{};
  // Bit depth 7 is rejected by png_set_IHDR before row_pointers allocation.
  EXPECT_EQ(-3, enc_png(raw.data(), 2, 2, 7, png.data()));
}

}  // namespace
}  // namespace autotest2
