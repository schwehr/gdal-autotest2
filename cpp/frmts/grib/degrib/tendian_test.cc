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
// Tests degrib tendian.cpp and tendian.h.
// Note: Under Google3 little-endian Linux with GDAL_COMPILATION, memswp,
// revmemcpyRay, memBitWrite, norfread, revfwrite, FREAD_BIG/LIT variants for
// big-endian, and fileBitRead/fileBitWrite are compiled out via #ifdef
// unused_by_GDAL or #ifdef BIG_ENDIAN.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/tendian.cpp

#include "third_party/gdal/frmts/grib/degrib/degrib/tendian.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>

#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/util/vsimem.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

static_assert(std::endian::native == std::endian::little,
              "Tendian tests assume a little-endian host");

TEST(TendianTest, RevMemcpyReversesBytes) {
  std::array<unsigned char, 4> src4 = {0x12, 0x34, 0x56, 0x78};
  std::uint32_t out32 = 0;
  EXPECT_EQ(&out32, revmemcpy(&out32, src4.data(), sizeof(out32)));
  EXPECT_EQ(0x12345678U, out32);

  std::array<unsigned char, 2> src2 = {0xAB, 0xCD};
  std::uint16_t out16 = 0;
  EXPECT_EQ(&out16, revmemcpy(&out16, src2.data(), sizeof(out16)));
  EXPECT_EQ(0xABCDU, out16);

  unsigned char src1 = 0x5A;
  unsigned char out1 = 0;
  EXPECT_EQ(&out1, revmemcpy(&out1, &src1, 1));
  EXPECT_EQ(0x5AU, out1);
}

TEST(TendianTest, RevFreadReadsSingleAndMultiByteElements) {
  const std::string path = "/vsimem/tendian_test/revfread.bin";
  const unsigned char payload[] = {
      0x01, 0x02, 0x03, 0x04,  // 32-bit big-endian 0x01020304
      0xAA, 0xBB,              // 16-bit big-endian 0xAABB
      0xCC, 0xDD,              // 16-bit big-endian 0xCCDD
      0x11, 0x22, 0x33         // 3 single bytes
  };
  VsiMemTempWrapper vsimem(
      path,
      std::string(reinterpret_cast<const char*>(payload), sizeof(payload)));

  VSILFILE* fp = VSIFOpenL(path.c_str(), "rb");
  ASSERT_NE(nullptr, fp);
  absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };

  std::uint32_t u32 = 0;
  EXPECT_EQ(1U, revfread(&u32, 4, 1, fp));
  EXPECT_EQ(0x01020304U, u32);

  std::array<std::uint16_t, 2> u16s = {};
  EXPECT_EQ(2U, revfread(u16s.data(), 2, 2, fp));
  EXPECT_EQ(0xAABBU, u16s[0]);
  EXPECT_EQ(0xCCDDU, u16s[1]);

  std::array<unsigned char, 3> bytes = {};
  EXPECT_EQ(3U, revfread(bytes.data(), 1, 3, fp));
  EXPECT_EQ(0x11, bytes[0]);
  EXPECT_EQ(0x22, bytes[1]);
  EXPECT_EQ(0x33, bytes[2]);

  // Short/EOF read when fewer elements remain than requested.
  std::uint32_t eof_val = 0xDEADBEEFU;
  EXPECT_EQ(0U, revfread(&eof_val, 4, 1, fp));
  EXPECT_EQ(0xDEADBEEFU, eof_val);
}

TEST(TendianTest, MemBitReadErrorAndZeroCases) {
  std::array<unsigned char, 4> src = {0xFF, 0x00, 0xFF, 0x00};
  std::uint32_t dst = 0xFFFFFFFFU;
  uChar buf_loc = 8;
  size_t num_used = 99;

  // numBits == 0 zeroes Dst and reports 0 bytes used.
  EXPECT_EQ(0,
            memBitRead(&dst, sizeof(dst), src.data(), 0, &buf_loc, &num_used));
  EXPECT_EQ(0U, dst);
  EXPECT_EQ(0U, num_used);
  EXPECT_EQ(8, buf_loc);

  // dstLen smaller than bytes required returns 1.
  std::uint8_t small_dst = 0;
  buf_loc = 8;
  EXPECT_EQ(1, memBitRead(&small_dst, sizeof(small_dst), src.data(), 9,
                          &buf_loc, &num_used));
}

TEST(TendianTest, MemBitReadByteAlignedAndUnalignedPaths) {
  // Byte-aligned fast path (*bufLoc == 8 && dstLoc == 8).
  {
    std::array<unsigned char, 4> src = {0x12, 0x34, 0x56, 0x00};
    std::uint32_t dst = 0;
    uChar buf_loc = 8;
    size_t num_used = 0;
    EXPECT_EQ(
        0, memBitRead(&dst, sizeof(dst), src.data(), 24, &buf_loc, &num_used));
    EXPECT_EQ(3U, num_used);
    EXPECT_EQ(8, buf_loc);
    EXPECT_EQ(0x00123456U, dst);
  }

  // *bufLoc >= dstLoc within single byte: read 3 bits then 5 bits.
  {
    // 0b101_01110 = 0xAE
    std::array<unsigned char, 4> src = {0xAE, 0x00, 0x00, 0x00};
    std::uint8_t dst = 0;
    uChar buf_loc = 8;
    size_t num_used = 99;

    EXPECT_EQ(
        0, memBitRead(&dst, sizeof(dst), src.data(), 3, &buf_loc, &num_used));
    EXPECT_EQ(0b101U, dst);
    EXPECT_EQ(5, buf_loc);
    EXPECT_EQ(0U, num_used);

    // Remaining 5 bits fill to boundary -> num_used == 1, buf_loc wraps to 8.
    EXPECT_EQ(
        0, memBitRead(&dst, sizeof(dst), src.data(), 5, &buf_loc, &num_used));
    EXPECT_EQ(0b01110U, dst);
    EXPECT_EQ(8, buf_loc);
    EXPECT_EQ(1U, num_used);
  }

  // *bufLoc < dstLoc crossing byte boundary: start at buf_loc = 3, read 6 bits.
  // Bitstream across 2 bytes: 0b00000_101 | 0b011_00000 -> bits = 0b101011
  // = 43.
  {
    std::array<unsigned char, 4> src = {0x05, 0x60, 0x00, 0x00};
    std::uint8_t dst = 0;
    uChar buf_loc = 3;
    size_t num_used = 0;
    EXPECT_EQ(
        0, memBitRead(&dst, sizeof(dst), src.data(), 6, &buf_loc, &num_used));
    EXPECT_EQ(0b101011U, dst);
    EXPECT_EQ(5, buf_loc);
    EXPECT_EQ(1U, num_used);
  }

  // *bufLoc == 0 entering the < dstLoc branch: reads from next byte directly.
  {
    std::array<unsigned char, 4> src = {0xFF, 0xA4, 0x00, 0x00};
    std::uint8_t dst = 0;
    uChar buf_loc = 0;
    size_t num_used = 0;
    // 0xA4 = 0b1010_0100 -> top 4 bits = 0b1010 = 10.
    EXPECT_EQ(
        0, memBitRead(&dst, sizeof(dst), src.data(), 4, &buf_loc, &num_used));
    EXPECT_EQ(0xAU, dst);
    EXPECT_EQ(4, buf_loc);
    EXPECT_EQ(1U, num_used);
  }

  // Multi-byte read entering while loop with *bufLoc == 0 and *bufLoc != 0.
  {
    // 1) Start at buf_loc = 4, read 12 bits:
    //    dstLoc = 4 -> *bufLoc >= dstLoc sets buf_loc = 0, then while loop runs
    //    with *bufLoc == 0.
    //    Bytes: lower 4 bits of src[0] (0xA) + all 8 bits of src[1] (0xBC) =
    //    0x0ABC.
    std::array<unsigned char, 4> src = {0xFA, 0xBC, 0x00, 0x00};
    std::uint16_t dst16 = 0;
    uChar buf_loc = 4;
    size_t num_used = 0;
    EXPECT_EQ(0, memBitRead(&dst16, sizeof(dst16), src.data(), 12, &buf_loc,
                            &num_used));
    EXPECT_EQ(0x0ABCU, dst16);
    EXPECT_EQ(8, buf_loc);
    EXPECT_EQ(2U, num_used);
  }

  {
    // 2) Start at buf_loc = 8, read 13 bits across 2 bytes with tail in byte 2.
    //    src = {0xA5, 0xC0}: top 13 bits of 0xA5C0 = 0xA5C0 >> 3 = 0x14B8.
    std::array<unsigned char, 4> src = {0xA5, 0xC0, 0x00, 0x00};
    std::uint16_t dst16 = 0;
    uChar buf_loc = 8;
    size_t num_used = 0;
    EXPECT_EQ(0, memBitRead(&dst16, sizeof(dst16), src.data(), 13, &buf_loc,
                            &num_used));
    EXPECT_EQ(0x14B8U, dst16);
    EXPECT_EQ(3, buf_loc);
    EXPECT_EQ(1U, num_used);
  }
}

// Remaining unused_by_GDAL / BIG_ENDIAN functions in tendian.cpp are not
// compiled under GDAL little-endian Linux builds.
// TODO(b/335317901): Add big-endian tests if big-endian targets are added.

}  // namespace
}  // namespace autotest2
