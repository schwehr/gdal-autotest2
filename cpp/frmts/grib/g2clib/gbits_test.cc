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
// Tests g2clib bit packing and unpacking utilities (gbits.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/gbits.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <climits>
#include <cstddef>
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

TEST(GbitsTest, SingleBitAndScalarRoundTrip) {
  std::array<unsigned char, 8> buf{};
  g2int out = -1;

  sbit(buf.data(), &out, 0, 1);  // low bit is 1 because out == -1
  EXPECT_EQ(0, gbit(buf.data(), &out, 0, 1));
  EXPECT_EQ(1, out);

  constexpr g2int kVal = 0x1A5B3;
  sbit(buf.data(), &kVal, 5, 17);
  EXPECT_EQ(0, gbit2(buf.data(), static_cast<g2int>(buf.size()), &out, 5, 17));
  EXPECT_EQ(kVal, out);
}

TEST(GbitsTest, MultiElementPackingAndUnpackingAllAlignments) {
  struct BitCase {
    g2int iskip;
    g2int nbyte;
    g2int nskip;
    std::array<g2int, 4> values;
  };
  constexpr auto kCases = std::to_array<BitCase>({
      // Sub-byte within single octet (ibit < 7, tbit == nbyte)
      {.iskip = 2, .nbyte = 3, .nskip = 0, .values = {5, 3, 7, 1}},
      // Byte-aligned 8-bit and 16-bit (ibit == 7)
      {.iskip = 0, .nbyte = 8, .nskip = 0, .values = {0x12, 0xAB, 0xFF, 0x01}},
      {.iskip = 8,
       .nbyte = 16,
       .nskip = 8,
       .values = {0x1234, 0xABCD, 0x00FF, 0x8001}},
      // Crosses partial first byte, whole middle bytes, and partial last byte
      {.iskip = 3,
       .nbyte = 21,
       .nskip = 5,
       .values = {0x1FFFFF, 0x0A5A5A, 0x000001, 0x100000}},
      // 31-bit values across unaligned boundaries
      {.iskip = 1,
       .nbyte = 31,
       .nskip = 1,
       .values = {0x7FFFFFFF, 0x12345678, 0x00000000, 0x40000001}},
  });

  for (size_t i = 0; i < kCases.size(); ++i) {
    SCOPED_TRACE(i);
    const BitCase& tc = kCases[i];
    std::vector<unsigned char> buf(32, 0);
    sbits(buf.data(), tc.values.data(), tc.iskip, tc.nbyte, tc.nskip,
          static_cast<g2int>(tc.values.size()));

    std::array<g2int, 4> unpacked = {-1, -1, -1, -1};
    EXPECT_EQ(0, gbits(buf.data(), static_cast<g2int>(buf.size()),
                       unpacked.data(), tc.iskip, tc.nbyte, tc.nskip,
                       static_cast<g2int>(unpacked.size())));
    EXPECT_EQ(tc.values, unpacked);
  }
}

TEST(GbitsTest, ZeroCountIsNoOp) {
  std::array<unsigned char, 4> buf = {0xAA, 0xBB, 0xCC, 0xDD};
  std::array<g2int, 1> in = {7};
  std::array<g2int, 1> out = {99};

  sbits(buf.data(), in.data(), 0, 8, 0, 0);
  EXPECT_THAT(buf, ElementsAre(0xAA, 0xBB, 0xCC, 0xDD));
  EXPECT_EQ(0, gbits(buf.data(), 4, out.data(), 0, 8, 0, 0));
  EXPECT_EQ(99, out[0]);
}

TEST(GbitsTest, BoundsAndOverflowChecksReturnError) {
  std::array<unsigned char, 4> buf = {0x12, 0x34, 0x56, 0x78};
  g2int val = 0;

  // Overflow in bit position calculation.
  EXPECT_EQ(-1, gbits(buf.data(), 4, &val, 0, INT_MAX / 2 + 1, 0, 2));
  EXPECT_EQ(-1, gbits(buf.data(), 4, &val, INT_MAX - 4, 8, 0, 1));

  // Out-of-bounds in first byte.
  EXPECT_EQ(-1, gbit2(buf.data(), 4, &val, 32, 8));
  // Out-of-bounds in whole-byte loop.
  EXPECT_EQ(-1, gbit2(buf.data(), 4, &val, 24, 16));
  // Out-of-bounds in trailing partial byte.
  EXPECT_EQ(-1, gbit2(buf.data(), 4, &val, 28, 8));
}

}  // namespace
}  // namespace autotest2
