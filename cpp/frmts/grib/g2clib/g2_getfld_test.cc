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
// Tests g2clib GRIB2 field reader (g2_getfld.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_getfld.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>  // NOLINT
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

using ::testing::ElementsAre;
using ::testing::FloatNear;

constexpr g2int kSec0And1Len = 37;
constexpr size_t kSec5NdptsLsbOffset = 8;
constexpr size_t kSec6IbmapOffset = 5;
constexpr size_t kSec6BitmapOffset = 6;
constexpr g2int kIbmapExplicit = 0;
constexpr g2int kIbmapPrev = 254;
constexpr g2int kIbmapNone = 255;

void InitTwoByTwoGridMessage(std::vector<unsigned char>& cgrib, size_t capacity,
                             bool with_local) {
  cgrib.assign(capacity, 0);
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1 = {7, 0, 2, 1, 1, 2026, 4, 1, 12, 0, 0, 0, 1};
  ASSERT_EQ(kSec0And1Len,
            g2_create(cgrib.data(), listsec0.data(), listsec1.data()));
  if (with_local) {
    std::array<unsigned char, 3> local_bytes = {'A', 'B', 'C'};
    ASSERT_GT(g2_addlocal(cgrib.data(), local_bytes.data(), 3), kSec0And1Len);
  }
  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;
  ASSERT_GT(g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            kSec0And1Len);
}

void FinalizeMessage(std::vector<unsigned char>& cgrib) {
  const g2int total = g2_gribend(cgrib.data());
  ASSERT_GT(total, kSec0And1Len);
  ASSERT_LE(total, static_cast<g2int>(cgrib.size()));
  cgrib.resize(total);
}

void BuildMessageWithBitmapAndTwoFields(std::vector<unsigned char>& cgrib) {
  ASSERT_NO_FATAL_FAILURE(InitTwoByTwoGridMessage(cgrib, 2048,
                                                  /*with_local=*/true));
  std::array<g2int, 40> pds{};
  std::array<g2int, 20> drs{};
  drs[2] = 1;
  std::array<g2float, 4> fld1 = {1.0f, 99.0f, 2.0f, 3.0f};
  std::array<g2int, 4> bmap = {1, 0, 1, 1};
  ASSERT_GT(g2_addfield(cgrib.data(), 0, pds.data(), nullptr, 0, 0, drs.data(),
                        fld1.data(), 4, kIbmapExplicit, bmap.data()),
            kSec0And1Len);

  // Field 2 reuses bitmap from field 1 (ibmap = 254). Upstream g2_addfield()
  // still indexes bmap[] during packing even when ibmap == 254.
  std::array<g2float, 4> fld2 = {4.0f, 99.0f, 5.0f, 6.0f};
  ASSERT_GT(g2_addfield(cgrib.data(), 0, pds.data(), nullptr, 0, 0, drs.data(),
                        fld2.data(), 4, kIbmapPrev, bmap.data()),
            kSec0And1Len);
  ASSERT_NO_FATAL_FAILURE(FinalizeMessage(cgrib));
}

void BuildMessageWithoutBitmap(std::vector<unsigned char>& cgrib) {
  ASSERT_NO_FATAL_FAILURE(InitTwoByTwoGridMessage(cgrib, 512,
                                                  /*with_local=*/false));
  std::array<g2int, 40> pds{};
  std::array<g2int, 20> drs{};
  std::array<g2float, 4> fld = {1.0f, 2.0f, 3.0f, 4.0f};
  ASSERT_GT(g2_addfield(cgrib.data(), 0, pds.data(), nullptr, 0, 0, drs.data(),
                        fld.data(), 4, kIbmapNone, nullptr),
            kSec0And1Len);
  ASSERT_NO_FATAL_FAILURE(FinalizeMessage(cgrib));
}

void PatchSectionByte(std::span<unsigned char> cgrib, int sec, size_t offset,
                      unsigned char expected_old, unsigned char new_val) {
  const std::optional<size_t> pos = FindGribSectionOffset(cgrib, sec);
  ASSERT_TRUE(pos.has_value());
  ASSERT_GT(cgrib.size(), *pos + offset);
  ASSERT_EQ(expected_old, cgrib[*pos + offset]);
  cgrib[*pos + offset] = new_val;
}

TEST(G2GetFldTest, UnpacksMetadataUnexpandedExpandedAndReusedBitmaps) {
  std::vector<unsigned char> msg;
  ASSERT_NO_FATAL_FAILURE(BuildMessageWithBitmapAndTwoFields(msg));

  // 1. Metadata-only (unpack = 0).
  gribfield* raw1 = nullptr;
  const g2int err1 =
      g2_getfld(msg.data(), static_cast<g2int>(msg.size()), 1, 0, 0, &raw1);
  G2FieldPtr g1(raw1);
  ASSERT_EQ(0, err1);
  EXPECT_EQ(nullptr, g1->fld);
  EXPECT_EQ(4, g1->ngrdpts);
  EXPECT_EQ(3, g1->locallen);
  EXPECT_EQ(1, g1->ifldnum);

  // 2. Field 1 unpacked, NOT expanded (expand = 0) -> leaves compacted 3 pts.
  gribfield* raw2 = nullptr;
  const g2int err2 =
      g2_getfld(msg.data(), static_cast<g2int>(msg.size()), 1, 1, 0, &raw2);
  G2FieldPtr g2(raw2);
  ASSERT_EQ(0, err2);
  EXPECT_EQ(0, g2->expanded);
  ASSERT_EQ(3, g2->ndpts);
  ASSERT_NE(nullptr, g2->fld);
  EXPECT_THAT(std::span<const g2float>(g2->fld, 3),
              ElementsAre(FloatNear(1.0f, 0.1f), FloatNear(2.0f, 0.1f),
                          FloatNear(3.0f, 0.1f)));

  // 3. Field 2 directly (reusing field 1 bitmap via iofst_last_sect6) expanded.
  gribfield* raw3 = nullptr;
  const g2int err3 =
      g2_getfld(msg.data(), static_cast<g2int>(msg.size()), 2, 1, 1, &raw3);
  G2FieldPtr g3(raw3);
  ASSERT_EQ(0, err3);
  EXPECT_EQ(1, g3->expanded);
  EXPECT_EQ(254, g3->ibmap);
  ASSERT_EQ(4, g3->ngrdpts);
  ASSERT_NE(nullptr, g3->bmap);
  ASSERT_NE(nullptr, g3->fld);
  EXPECT_THAT(std::span<const g2int>(g3->bmap, 4), ElementsAre(1, 0, 1, 1));
  EXPECT_FLOAT_EQ(4.0f, g3->fld[0]);
  EXPECT_FLOAT_EQ(0.0f, g3->fld[1]);
  EXPECT_FLOAT_EQ(5.0f, g3->fld[2]);
  EXPECT_FLOAT_EQ(6.0f, g3->fld[3]);
}

TEST(G2GetFldTest, ReportsHeaderSectionAndMissingBitmapErrors) {
  std::vector<unsigned char> base;
  ASSERT_NO_FATAL_FAILURE(BuildMessageWithBitmapAndTwoFields(base));
  std::vector<unsigned char> no_bitmap;
  ASSERT_NO_FATAL_FAILURE(BuildMessageWithoutBitmap(no_bitmap));

  auto run_getfld = [](std::span<unsigned char> buf, g2int ifldnum) {
    gribfield* raw = nullptr;
    const g2int err = g2_getfld(buf.data(), static_cast<g2int>(buf.size()),
                                ifldnum, /*unpack=*/1, /*expand=*/1, &raw);
    G2FieldPtr guard(raw);
    return err;
  };

  // 1. No "GRIB" -> 1.
  std::vector<unsigned char> zeros(128, 0);
  EXPECT_EQ(1, run_getfld(zeros, 1));

  // 2. Wrong edition -> 2.
  {
    auto b = base;
    b[7] = 1;
    EXPECT_EQ(2, run_getfld(b, 1));
  }

  // 3. ifldnum <= 0 -> 3.
  EXPECT_EQ(3, run_getfld(base, 0));

  // 4. Field number beyond available fields -> 6.
  EXPECT_EQ(6, run_getfld(base, 5));

  // 5. Early "7777" -> 4.
  {
    auto b = base;
    std::memcpy(&b[kSec0And1Len], "7777", 4);
    EXPECT_EQ(4, run_getfld(b, 1));
  }

  // 6. Section 7 length corrupted to overflow past lengrib ("7777" missed)
  // -> 7.
  {
    auto b = base;
    const std::optional<size_t> pos = FindGribSectionOffset(b, 7);
    ASSERT_TRUE(pos.has_value());
    b[*pos + 2] = 0x7F;
    EXPECT_EQ(7, run_getfld(b, 2));
  }

  // 7. Invalid section number (e.g. Section 8) -> 8.
  {
    auto b = base;
    b[kSec0And1Len + 4] = 8;
    EXPECT_EQ(8, run_getfld(b, 1));
  }

  // 8. Section 3 undefined GDT (999) -> 10.
  {
    auto b = base;
    const std::optional<size_t> pos = FindGribSectionOffset(b, 3);
    ASSERT_TRUE(pos.has_value());
    b[*pos + 12] = 0x03;
    b[*pos + 13] = 0xE7;
    EXPECT_EQ(10, run_getfld(b, 1));
  }

  // 9. Section 5 undefined DRT (999) -> 12.
  {
    auto b = base;
    const std::optional<size_t> pos = FindGribSectionOffset(b, 5);
    ASSERT_TRUE(pos.has_value());
    b[*pos + 9] = 0x03;
    b[*pos + 10] = 0xE7;
    EXPECT_EQ(12, run_getfld(b, 1));
  }

  // 10. Section 6 ibmap == 0 with ngrdpts == 0 -> 13.
  {
    auto b = base;
    const std::optional<size_t> pos = FindGribSectionOffset(b, 3);
    ASSERT_TRUE(pos.has_value());
    b[*pos + 6] = 0;
    b[*pos + 7] = 0;
    b[*pos + 8] = 0;
    b[*pos + 9] = 0;
    EXPECT_EQ(13, run_getfld(b, 1));
  }

  // 11. Section 5 ndpts exceeds Section 3 ngrdpts (9 > 4) -> 14.
  {
    auto b = base;
    ASSERT_NO_FATAL_FAILURE(
        PatchSectionByte(b, 5, kSec5NdptsLsbOffset, /*expected_old=*/3, 9));
    EXPECT_EQ(14, run_getfld(b, 1));
  }

  // 12. No-bitmap (ibmap == 255) ngrdpts != ndpts (4 != 3) with expand == 1 ->
  // 14 (OSS-Fuzz 2183 guard in g2_getfld.c, even though expand has no bitmap).
  {
    auto b = no_bitmap;
    ASSERT_NO_FATAL_FAILURE(
        PatchSectionByte(b, 5, kSec5NdptsLsbOffset, /*expected_old=*/4, 3));
    EXPECT_EQ(14, run_getfld(b, 1));
  }

  // 13. Bitmap 1-bit count exceeding Section 5 ndpts (4 > 3) with expand == 1
  // -> 14: flip {1, 0, 1, 1} (0b1011'0000) to {1, 1, 1, 1} (0b1111'0000).
  {
    auto b = base;
    ASSERT_NO_FATAL_FAILURE(PatchSectionByte(
        b, 6, kSec6BitmapOffset, /*expected_old=*/0b1011'0000, 0b1111'0000));
    EXPECT_EQ(14, run_getfld(b, 1));
  }

  // 14. Missing prior bitmap when field 1 declares ibmap = 254 -> 17.
  {
    auto b = no_bitmap;
    ASSERT_NO_FATAL_FAILURE(PatchSectionByte(
        b, 6, kSec6IbmapOffset, /*expected_old=*/kIbmapNone, kIbmapPrev));
    EXPECT_EQ(17, run_getfld(b, 1));
  }
}

TEST(G2GetFldTest, UnpacksNoBitmapAndLeavesExpandedZeroOnPointCountMismatch) {
  std::vector<unsigned char> msg;
  ASSERT_NO_FATAL_FAILURE(BuildMessageWithoutBitmap(msg));

  // 1. Unmodified no-bitmap message with expand == 0 sets expanded == 1 when
  // ngrdpts == ndpts.
  {
    gribfield* raw = nullptr;
    const g2int err = g2_getfld(msg.data(), static_cast<g2int>(msg.size()), 1,
                                /*unpack=*/1, /*expand=*/0, &raw);
    G2FieldPtr gfld(raw);
    ASSERT_EQ(0, err);
    EXPECT_EQ(kIbmapNone, gfld->ibmap);
    EXPECT_EQ(4, gfld->ngrdpts);
    ASSERT_EQ(4, gfld->ndpts);
    EXPECT_EQ(1, gfld->expanded);
    ASSERT_NE(nullptr, gfld->fld);
    EXPECT_THAT(std::span<const g2float>(gfld->fld, 4),
                ElementsAre(1.0f, 2.0f, 3.0f, 4.0f));
  }

  // 2. Corrupted ndpts = 3 (< ngrdpts = 4) with expand == 0 succeeds and
  // leaves expanded == 0 (OSS-Fuzz 2070 guard in g2_getfld.c). Shrinking ndpts
  // from 4 to 3 stays in-bounds in Section 7 because DRT 5.0 packs {1, 2, 3, 4}
  // at 2 bits/point into 1 byte (0x1B) and simunpack reads the first 3 points.
  ASSERT_NO_FATAL_FAILURE(
      PatchSectionByte(msg, 5, kSec5NdptsLsbOffset, /*expected_old=*/4, 3));
  gribfield* raw = nullptr;
  const g2int err = g2_getfld(msg.data(), static_cast<g2int>(msg.size()), 1,
                              /*unpack=*/1, /*expand=*/0, &raw);
  G2FieldPtr gfld(raw);
  ASSERT_EQ(0, err);
  EXPECT_EQ(kIbmapNone, gfld->ibmap);
  EXPECT_EQ(4, gfld->ngrdpts);
  ASSERT_EQ(3, gfld->ndpts);
  EXPECT_EQ(0, gfld->expanded);
  ASSERT_NE(nullptr, gfld->fld);
  EXPECT_THAT(std::span<const g2float>(gfld->fld, 3),
              ElementsAre(1.0f, 2.0f, 3.0f));
}

// TODO: b/335317901 - Cover remaining g2_getfld.c branches: g2_unpack1/2/4/7
// error returns (15/16/11/14), reused-bitmap g2_unpack6 failure, and duplicate
// Section 6 bitmap replacement (bmpsave).

}  // namespace
}  // namespace autotest2
