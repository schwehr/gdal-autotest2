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
// Tests g2clib Section 4 product definition unpacker (g2_unpack4.c).
// Note:
//   - Remaining uncovered lines inside g2_unpack4() are calloc() OOM checks
//     that cannot fire under normal allocations (~87.8% max line coverage).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_unpack4.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstdint>
#include <memory>
#include <span>  // NOLINT

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;

TEST(G2Unpack4Test, UnpacksExtendedTemplateWithVerticalCoordinates) {
  static_assert(std::bit_cast<uint32_t>(100.5f) == 0x42C90000u);
  static_assert(std::bit_cast<uint32_t>(500.25f) == 0x43FA2000u);

  // Hand-crafted Section 4 with PDT 4.32 (simulated satellite, length = 53
  // bytes). Built directly instead of via g2_addfield() so LSan stays active
  // (upstream g2_addfield() leaks mappds->ext when needext == 1).
  //   bytes 0..3:   len = 53
  //   byte  4:      sec = 4
  //   bytes 5..6:   numcoord = 2
  //   bytes 7..8:   ipdsnum = 32
  //   bytes 9..22:  static PDT 4.32 (map {1,1,1,1,1,2,1,1,-4,1}):
  //                 [0]=2, [1]=1, [8]=-12 (0x8000000C), [9]=2 (NB=2 spectral
  //                 bands -> 10 ext fields)
  //   bytes 23..44: 2-band extension (2 * {2,2,2,-1,-4}):
  //                 band 0 [10]=101, [13]=-55 (0xB7), [14]=-202 (0x800000CA)
  //   bytes 45..52: 2 IEEE-754 BE vertical coords: 100.5f, 500.25f
  constexpr std::array<unsigned char, 53> kSec4 = {
      0x00, 0x00, 0x00, 53,   4,    0x00, 2,    0x00, 32,  // header
      2,    1,    0,    0,    0,    0,    0,    0,    0,   // static [0..7]
      0x80, 0x00, 0x00, 0x0C, 2,                           // static [8..9]
      0x00, 0x65, 0,    0,    0,    0,    0xB7,            // ext band 0
      0x80, 0x00, 0x00, 0xCA,                              // ext [14]=-202
      0,    0,    0,    0,    0,    0,    0,    0,    0,  0, 0,  // ext band 1
      0x42, 0xC9, 0x00, 0x00, 0x43, 0xFA, 0x20, 0x00,            // coords
  };

  auto sec4 = kSec4;

  g2int iofst = 0;
  g2int ipdsnum = -1;
  g2int* raw_pds = nullptr;
  g2int mappdslen = 0;
  g2float* raw_coords = nullptr;
  g2int numcoord = 0;
  const g2int err =
      g2_unpack4(sec4.data(), static_cast<g2int>(sec4.size()), &iofst, &ipdsnum,
                 &raw_pds, &mappdslen, &raw_coords, &numcoord);
  std::unique_ptr<g2int[], FreeDeleter> pds_guard(raw_pds);
  std::unique_ptr<g2float[], FreeDeleter> coords_guard(raw_coords);
  ASSERT_EQ(0, err);
  EXPECT_EQ(static_cast<g2int>(sec4.size()) * 8, iofst);
  EXPECT_EQ(32, ipdsnum);
  ASSERT_EQ(20, mappdslen);
  ASSERT_NE(nullptr, pds_guard);
  EXPECT_THAT(std::span<const g2int>(pds_guard.get(), mappdslen),
              ElementsAre(2, 1, 0, 0, 0, 0, 0, 0, -12, 2, 101, 0, 0, -55, -202,
                          0, 0, 0, 0, 0));
  ASSERT_EQ(2, numcoord);
  ASSERT_NE(nullptr, coords_guard);
  EXPECT_THAT(std::span<const g2float>(coords_guard.get(), numcoord),
              ElementsAre(100.5f, 500.25f));
}

TEST(G2Unpack4Test, HandlesInvalidSectionUndefinedTemplateAndZeroCoords) {
  // Valid minimal Section 4 with PDT 4.0 (34 bytes).
  std::array<unsigned char, 34> sec4{};
  sec4[3] = 34;  // Section length = 34
  sec4[4] = 4;   // Section number = 4
  constexpr auto kSec4Len = static_cast<g2int>(sec4.size());

  g2int iofst = 0;
  g2int ipdsnum = -1;
  g2int* raw_pds = nullptr;
  g2int mappdslen = 0;
  g2float* raw_coords = nullptr;
  g2int numcoord = 0;

  // 1. Wrong section number -> 2.
  sec4[4] = 5;
  g2int err = g2_unpack4(sec4.data(), kSec4Len, &iofst, &ipdsnum, &raw_pds,
                         &mappdslen, &raw_coords, &numcoord);
  std::unique_ptr<g2int[], FreeDeleter> pds_wrong_sec(raw_pds);
  std::unique_ptr<g2float[], FreeDeleter> coords_wrong_sec(raw_coords);
  EXPECT_EQ(2, err);
  EXPECT_EQ(nullptr, pds_wrong_sec);
  EXPECT_EQ(nullptr, coords_wrong_sec);

  // 2. Undefined PDT 4.999 -> 5.
  sec4[4] = 4;
  sec4[7] = 0x03;
  sec4[8] = 0xE7;
  iofst = 0;
  raw_pds = nullptr;
  raw_coords = nullptr;
  err = g2_unpack4(sec4.data(), kSec4Len, &iofst, &ipdsnum, &raw_pds,
                   &mappdslen, &raw_coords, &numcoord);
  std::unique_ptr<g2int[], FreeDeleter> pds_bad(raw_pds);
  std::unique_ptr<g2float[], FreeDeleter> coords_bad(raw_coords);
  EXPECT_EQ(5, err);
  EXPECT_EQ(nullptr, pds_bad);
  EXPECT_EQ(nullptr, coords_bad);

  // 3. Valid minimal Section 4 with PDT 4.0 and 0 coords unpacks cleanly -> 0.
  sec4[7] = 0;
  sec4[8] = 0;
  iofst = 0;
  raw_pds = nullptr;
  raw_coords = nullptr;
  err = g2_unpack4(sec4.data(), kSec4Len, &iofst, &ipdsnum, &raw_pds,
                   &mappdslen, &raw_coords, &numcoord);
  std::unique_ptr<g2int[], FreeDeleter> pds_min(raw_pds);
  std::unique_ptr<g2float[], FreeDeleter> coords_min(raw_coords);
  EXPECT_EQ(0, err);
  EXPECT_EQ(kSec4Len * 8, iofst);
  EXPECT_EQ(0, ipdsnum);
  EXPECT_EQ(15, mappdslen);
  EXPECT_NE(nullptr, pds_min);
  EXPECT_EQ(0, numcoord);
  EXPECT_EQ(nullptr, coords_min);
}

}  // namespace
}  // namespace autotest2
