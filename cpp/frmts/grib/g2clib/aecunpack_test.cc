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
// Tests g2clib CCSDS/AEC Data Representation Template 5.42 decoder
// (aecunpack.c).
// Note:
//   - google3 builds GDAL with USE_AEC enabled (//third_party/gdal/BUILD).
//   - 16-bit decoding uses flags = 4 (AEC_DATA_MSB) because aecunpack() reads
//     the decoded buffer via big-endian gbits().
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/aecunpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstdint>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::FloatEq;

TEST(AecUnpackTest, ConstantFieldWhenNbitsZero) {
  std::array<g2int, 8> idrstmpl = {
      static_cast<g2int>(std::bit_cast<uint32_t>(25.5f)),
      0,  // binary scale
      1,  // decimal scale (refD = 25.5 * 10^-1 = 2.55)
      0,  // nbits = 0
      0,
      0,
      8,
      1,
  };
  std::array<g2float, 4> fld{};
  std::array<unsigned char, 1> dummy{};
  EXPECT_EQ(0, aecunpack(dummy.data(), 0, idrstmpl.data(), 4, fld.data()));
  EXPECT_THAT(fld, Each(FloatEq(2.55f)));
}

TEST(AecUnpackTest, RejectsIntegerOverflowAndInvalidStream) {
  std::array<g2int, 8> idrstmpl = {0, 0, 0, 16, 0, 0, 8, 1};
  std::array<unsigned char, 4> empty{};
  std::array<g2float, 8> fld{};

  // ndpts * nbytes_per_sample > INT_MAX triggers overflow guard -> 1.
  EXPECT_EQ(
      1, aecunpack(empty.data(), 0, idrstmpl.data(), 0x40000001, fld.data()));

  // Invalid block size (block_size = 3, odd) triggers AEC_CONF_ERROR -> 1.
  std::array<g2int, 8> bad_tmpl = {0, 0, 0, 8, 0, 0, 3, 1};
  EXPECT_EQ(1, aecunpack(empty.data(), static_cast<g2int>(empty.size()),
                         bad_tmpl.data(), 8, fld.data()));
}

TEST(AecUnpackTest, Unpacks8BitAnd16BitMsbStreamsWithScaling) {
  // 8-bit CCSDS uncompressed block (block_size = 8, rsi = 1).
  constexpr auto kSamples8 =
      std::to_array<uint32_t>({0, 1, 2, 5, 10, 50, 100, 255});
  std::vector<unsigned char> cpack8 =
      BuildUncompressedCcsdsStream(/*id_bits=*/3, /*sample_bits=*/8, kSamples8);
  std::array<g2int, 8> tmpl8 = {
      static_cast<g2int>(std::bit_cast<uint32_t>(100.0f)),
      1,  // bscale = 2
      1,  // dscale = 0.1 -> refD = 10.0, bdscale = 0.2
      8,  // nbits
      0,
      0,  // flags
      8,  // block_size
      1,  // rsi
  };
  std::array<g2float, 8> fld8{};
  ASSERT_EQ(0, aecunpack(cpack8.data(), static_cast<g2int>(cpack8.size()),
                         tmpl8.data(), 8, fld8.data()));
  EXPECT_THAT(fld8, ElementsAre(FloatEq(10.0f), FloatEq(10.2f), FloatEq(10.4f),
                                FloatEq(11.0f), FloatEq(12.0f), FloatEq(20.0f),
                                FloatEq(30.0f), FloatEq(61.0f)));

  // 16-bit MSB CCSDS uncompressed block (flags = AEC_DATA_MSB = 4).
  constexpr auto kSamples16 =
      std::to_array<uint32_t>({0, 100, 256, 1000, 5000, 10000, 30000, 65535});
  std::vector<unsigned char> cpack16 = BuildUncompressedCcsdsStream(
      /*id_bits=*/4, /*sample_bits=*/16, kSamples16);
  std::array<g2int, 8> tmpl16 = {0, 0, 0, 16, 0, 4, 8, 1};
  std::array<g2float, 8> fld16{};
  ASSERT_EQ(0, aecunpack(cpack16.data(), static_cast<g2int>(cpack16.size()),
                         tmpl16.data(), 8, fld16.data()));
  EXPECT_THAT(fld16, ElementsAre(0.0f, 100.0f, 256.0f, 1000.0f, 5000.0f,
                                 10000.0f, 30000.0f, 65535.0f));
}

}  // namespace
}  // namespace autotest2
