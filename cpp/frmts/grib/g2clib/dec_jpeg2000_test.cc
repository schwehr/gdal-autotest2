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
// Tests g2clib JPEG2000 decoder via GDAL JP2KAK driver (dec_jpeg2000.cpp).
// Note: Tests assume GDAL's JP2KAK driver handles JPEG2000 decoding and that
// `CODEC=J2K`, `QUALITY=100` encodes 8-bit and 16-bit pixels losslessly.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/dec_jpeg2000.cpp
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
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

namespace autotest2 {
namespace {

using ::testing::ElementsAreArray;

class DecJpeg2000Test : public ::testing::Test {
 protected:
  static void SetUpTestSuite() { GDALRegister_JP2KAK(); }
};

TEST_F(DecJpeg2000Test, DecodesGrayscale8BitAnd16BitCodestreams) {
  // 1. 8-bit lossless J2K codestream round-trip.
  constexpr std::array<uint8_t, 16> kPixels8 = {
      0, 1, 2, 3, 4, 5, 6, 7, 8, 16, 32, 64, 128, 200, 250, 255};
  const std::vector<unsigned char> j2k8 = EncodeJ2kCodestream(
      4, 4, 1, GDT_Byte, kPixels8, "dec_jpeg2000_test", "dec_j2k_gray8.jpc");
  ASSERT_FALSE(j2k8.empty());

  g2int* raw_out = nullptr;
  const g2int err8 =
      dec_jpeg2000(j2k8.data(), static_cast<g2int>(j2k8.size()), &raw_out, 16);
  std::unique_ptr<g2int[], FreeDeleter> out_guard(raw_out);
  ASSERT_EQ(0, err8);
  EXPECT_THAT(std::span<const g2int>(raw_out, 16), ElementsAreArray(kPixels8));

  // 2. 16-bit lossless J2K codestream round-trip.
  constexpr std::array<uint16_t, 12> kPixels16 = {
      0, 100, 500, 1023, 2048, 4095, 8192, 16384, 32768, 40000, 50000, 65535};
  const std::vector<unsigned char> j2k16 = EncodeJ2kCodestream(
      4, 3, 1, GDT_UInt16,
      std::span<const unsigned char>(
          reinterpret_cast<const unsigned char*>(kPixels16.data()),
          kPixels16.size() * sizeof(uint16_t)),
      "dec_jpeg2000_test", "dec_j2k_gray16.jpc");
  ASSERT_FALSE(j2k16.empty());

  g2int* raw_out16 = nullptr;
  const g2int err16 = dec_jpeg2000(
      j2k16.data(), static_cast<g2int>(j2k16.size()), &raw_out16, 12);
  std::unique_ptr<g2int[], FreeDeleter> out16_guard(raw_out16);
  ASSERT_EQ(0, err16);
  EXPECT_THAT(std::span<const g2int>(raw_out16, 12),
              ElementsAreArray(kPixels16));
}

TEST_F(DecJpeg2000Test, RejectsInvalidStreamMultiBandAndDimensionMismatch) {
  g2int* raw_out = nullptr;
  constexpr std::array<unsigned char, 8> kGarbage = {1, 2, 3, 4, 5, 6, 7, 8};

  // 1. Corrupt byte stream causes GDALOpen() failure -> -3.
  {
    CPLErrorReset();
    WithQuietHandler quiet;
    EXPECT_EQ(-3, dec_jpeg2000(kGarbage.data(), kGarbage.size(), &raw_out, 4));
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    CPLErrorReset();
  }
  EXPECT_EQ(nullptr, raw_out);

  // 2. 3-band color image -> -5 ("Grayscale expected").
  std::array<uint8_t, 48> rgb{};
  const std::vector<unsigned char> j2k_rgb = EncodeJ2kCodestream(
      4, 4, 3, GDT_Byte, rgb, "dec_jpeg2000_test", "dec_j2k_rgb.jpc");
  ASSERT_FALSE(j2k_rgb.empty());
  EXPECT_EQ(-5, dec_jpeg2000(j2k_rgb.data(), static_cast<g2int>(j2k_rgb.size()),
                             &raw_out, 16));
  EXPECT_EQ(nullptr, raw_out);

  // 3. Valid 4x4 grayscale image with mismatched outpixels bounds -> -5.
  constexpr std::array<uint8_t, 16> kGray{};
  const std::vector<unsigned char> j2k_gray = EncodeJ2kCodestream(
      4, 4, 1, GDT_Byte, kGray, "dec_jpeg2000_test", "dec_j2k_dim.jpc");
  ASSERT_FALSE(j2k_gray.empty());
  // Too many image pixels for requested outpixels (16 > 8).
  EXPECT_EQ(-5, dec_jpeg2000(j2k_gray.data(),
                             static_cast<g2int>(j2k_gray.size()), &raw_out, 8));
  EXPECT_EQ(nullptr, raw_out);
  // Suspiciously small image compared to outpixels (4 < 4000 / 4 / 100).
  EXPECT_EQ(-5,
            dec_jpeg2000(j2k_gray.data(), static_cast<g2int>(j2k_gray.size()),
                         &raw_out, 4000));
  EXPECT_EQ(nullptr, raw_out);
}

}  // namespace
}  // namespace autotest2
