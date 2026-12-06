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
// Tests g2clib PNG decoder (dec_png.c).
// Note:
//   - google3 builds GDAL with USE_PNG enabled (//third_party/gdal/BUILD).
//   - Remaining uncovered lines inside dec_png.c (81.7% line coverage,
//     67/82 lines) are either unreachable or unsafe to trigger: the EOF branch
//     in user_read_data() (png_create_read_struct() passes NULL error_ptr,
//     causing uninitialized-stack-read UB on EOF), libpng struct-creation OOM
//     guards, and post-read IHDR/INT_MAX width guards already enforced by
//     libpng.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/dec_png.c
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

TEST(DecPngTest, RejectsInvalidSignatureAndTruncatedStream) {
  std::array<unsigned char, 16> garbage = {'N', 'O', 'T', 'A',
                                           'P', 'N', 'G', 0};
  std::array<unsigned char, 16> out{};
  g2int width = 0;
  g2int height = 0;

  EXPECT_EQ(-3, dec_png(garbage.data(), 4, &width, &height, out.data(), 4, 8));
  EXPECT_EQ(-3, dec_png(garbage.data(), 16, &width, &height, out.data(), 4, 8));

  // Valid PNG with corrupted payload hits libpng error callback (setjmp -> -3).
  std::array<char, 4> raw = {10, 20, 30, 40};
  std::vector<char> png(512, 0);
  const int png_len = enc_png(raw.data(), 2, 2, 8, png.data());
  ASSERT_GT(png_len, 24);
  std::vector<char> corrupt = png;
  corrupt[20] ^= '\xFF';
  EXPECT_EQ(-3, dec_png(reinterpret_cast<unsigned char*>(corrupt.data()),
                        png_len, &width, &height, out.data(), 4, 8));

  // TODO: b/335317901 - File and link an upstream GDAL issue for dec_png.c
  // passing NULL as error_ptr to png_create_read_struct(), which causes
  // user_read_data() to skip longjmp on EOF (>= 8-byte truncated stream) and
  // leave libpng's stack read buffer uninitialized (UB on non-MSan builds).
  // Re-add a >= 8-byte truncated-stream test once fixed upstream.
}

TEST(DecPngTest, RejectsNdptsAndBitDepthMismatches) {
  std::array<char, 4> raw = {1, 2, 3, 4};
  std::vector<char> png(512, 0);
  const int png_len = enc_png(raw.data(), 2, 2, 8, png.data());
  ASSERT_GT(png_len, 8);

  std::array<unsigned char, 16> out{};
  g2int width = 0;
  g2int height = 0;

  // Expected ndpts = 5 != 2 * 2 -> -6.
  EXPECT_EQ(-6, dec_png(reinterpret_cast<unsigned char*>(png.data()), png_len,
                        &width, &height, out.data(), 5, 8));
  // Expected nbits = 16 != 8 -> -7.
  EXPECT_EQ(-7, dec_png(reinterpret_cast<unsigned char*>(png.data()), png_len,
                        &width, &height, out.data(), 4, 16));
}

TEST(DecPngTest, DecodesGray8Gray16Rgb24AndRgba32) {
  for (g2int nbits : {8, 16, 24, 32}) {
    SCOPED_TRACE(nbits);
    constexpr g2int kWidth = 2;
    constexpr g2int kHeight = 3;
    const g2int bytes_per_px = nbits / 8;
    std::vector<char> raw(static_cast<size_t>(kWidth * kHeight * bytes_per_px));
    for (size_t i = 0; i < raw.size(); ++i) {
      raw[i] = static_cast<char>((i * 17 + 3) & 0xFF);
    }

    std::vector<char> png(1024, 0);
    const int png_len = enc_png(raw.data(), kWidth, kHeight, nbits, png.data());
    ASSERT_GT(png_len, 8);

    std::vector<unsigned char> decoded(raw.size(), 0);
    g2int width = 0;
    g2int height = 0;
    ASSERT_EQ(
        0, dec_png(reinterpret_cast<unsigned char*>(png.data()), png_len,
                   &width, &height, decoded.data(), kWidth * kHeight, nbits));
    EXPECT_EQ(kWidth, width);
    EXPECT_EQ(kHeight, height);
    EXPECT_EQ(0, std::memcmp(raw.data(), decoded.data(), raw.size()));
  }
}

}  // namespace
}  // namespace autotest2
