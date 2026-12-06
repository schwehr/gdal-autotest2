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
// Tests g2clib Section 4-7 field encoder (g2_addfield.c).
// Note:
//   - google3 builds GDAL without USE_JPEG2000 (enc_jpeg2000() returns 0), and
//     with USE_PNG enabled (//third_party/gdal/BUILD).
//   - Upstream g2_addfield() frees mappds without freeing mappds->ext when
//     needext == 1, so the PDT 4.32 test case scopes absl::LeakCheckDisabler.
//   - TODO(schwehr): File upstream bugs for the needext == 1 ext leak and the
//     -7/-8/-9/-10 error-path leaks (cpack/pfld/mapdrs) omitted from this LSan
//     test.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_addfield.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <cstddef>
#include <span>  // NOLINT
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/debugging/leak_check.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::FloatNear;

TEST(G2AddFieldTest, ValidatesMessagePreconditions) {
  std::vector<unsigned char> cgrib(1024, 0);
  std::array<g2int, 40> ipdstmpl{};
  std::array<g2int, 20> idrstmpl{};
  std::array<g2float, 4> fld = {1.0f, 2.0f, 3.0f, 4.0f};

  // 1. No "GRIB" magic -> -1.
  EXPECT_EQ(-1, g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                            idrstmpl.data(), fld.data(), 4, 255, nullptr));

  // 2. Only Sec 0 + Sec 1 (last section is 1, not 3 or 7) -> -4.
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));
  EXPECT_EQ(-4, g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                            idrstmpl.data(), fld.data(), 4, 255, nullptr));

  // 3. Fake Sec 7 without Sec 3 -> -6 ("Section 3 was not found").
  std::vector<unsigned char> no_sec3 = cgrib;
  no_sec3[15] = 43;  // total length = 37 + 6
  no_sec3[40] = 6;   // sec7 len = 6
  no_sec3[41] = 7;   // sec7 number = 7
  EXPECT_EQ(-6, g2_addfield(no_sec3.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                            idrstmpl.data(), fld.data(), 4, 255, nullptr));

  // 4. Add valid Sec 3 grid, then test bad PDT/DRT (-5) and corrupt length
  // (-3).
  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;
  const g2int after_grid =
      g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0);
  ASSERT_GT(after_grid, 37);

  EXPECT_EQ(-5, g2_addfield(cgrib.data(), 999, ipdstmpl.data(), nullptr, 0, 0,
                            idrstmpl.data(), fld.data(), 4, 255, nullptr));
  EXPECT_EQ(-5, g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 999,
                            idrstmpl.data(), fld.data(), 4, 255, nullptr));

  const unsigned char saved_len = cgrib[15];
  cgrib[15] = 20;
  EXPECT_EQ(-3, g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                            idrstmpl.data(), fld.data(), 4, 255, nullptr));
  cgrib[15] = saved_len;

  // 5. Complete message -> "7777" already exists (-2).
  ASSERT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                        idrstmpl.data(), fld.data(), 4, 255, nullptr),
            after_grid);
  ASSERT_GT(g2_gribend(cgrib.data()), after_grid);
  EXPECT_EQ(-2, g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                            idrstmpl.data(), fld.data(), 4, 255, nullptr));
}

TEST(G2AddFieldTest, EncodesMultipleDrtsCoordinatesAndBitmaps) {
  std::vector<unsigned char> cgrib(8192, 0);
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  std::array<g2int, 5> igds = {0, 64, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 8;
  igdstmpl[8] = 8;
  g2int cur_len =
      g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0);
  ASSERT_GT(cur_len, 37);

  // Use a 64-point multi-regime field with 62 valid points via bitmap so
  // pack_gp() forms distinct groups cleanly.
  std::vector<g2float> fld = MakeMultiRegimeField64();
  std::vector<g2int> bmap(64, 1);
  bmap[1] = 0;
  bmap[35] = 0;
  std::array<g2float, 2> coords = {10.0f, 20.0f};

  // 1. Field 1: DRT 0, explicit bitmap (ibmap=0), coords, PDT 4.32
  // (scoped LeakCheckDisabler for upstream needext==1 ext leak).
  {
    std::array<g2int, 40> pds32{};
    pds32[9] = 2;    // 2 bands -> 10 extra entries
    pds32[13] = -5;  // signed entry
    pds32[14] = -10;
    std::array<g2int, 20> drs0 = {0, 0, 1, 0, 0};
    absl::LeakCheckDisabler leak_disabler;
    cur_len = g2_addfield(cgrib.data(), 32, pds32.data(), coords.data(), 2, 0,
                          drs0.data(), fld.data(), 64, 0, bmap.data());
    ASSERT_GT(cur_len, 0);
  }

  // 2. Field 2: PDT 4.0 with signed negative entry (pds0[10] = -3).
  {
    std::array<g2int, 40> pds0{};
    pds0[10] = -3;
    std::array<g2int, 20> drs0 = {0, 0, 1, 0, 0};
    cur_len = g2_addfield(cgrib.data(), 0, pds0.data(), nullptr, 0, 0,
                          drs0.data(), fld.data(), 64, 0, bmap.data());
    ASSERT_GT(cur_len, 0);
  }

  // 3. Field 3: DRT 2 (complex), reuse prior bitmap (ibmap=254).
  // Upstream g2_addfield() still indexes bmap[] when ibmap==254, so pass
  // bmap.data() to avoid null dereference.
  {
    std::array<g2int, 40> pds0{};
    std::array<g2int, 20> drs2{};
    drs2[2] = 1;
    cur_len = g2_addfield(cgrib.data(), 0, pds0.data(), nullptr, 0, 2,
                          drs2.data(), fld.data(), 64, 254, bmap.data());
    ASSERT_GT(cur_len, 0);
  }

  // 4. Field 4: DRT 3 (complex w/ spatial diff), no bitmap (ibmap=255).
  {
    std::array<g2int, 40> pds0{};
    std::array<g2int, 20> drs3{};
    drs3[2] = 1;
    drs3[16] = 2;  // 2nd order spatial diff
    cur_len = g2_addfield(cgrib.data(), 0, pds0.data(), nullptr, 0, 3,
                          drs3.data(), fld.data(), 64, 255, nullptr);
    ASSERT_GT(cur_len, 0);
  }

  // 5. Field 5: DRT 41 (PNG), no bitmap.
  {
    std::array<g2int, 40> pds0{};
    std::array<g2int, 20> drs41{};
    drs41[2] = 1;
    drs41[3] = 8;
    cur_len = g2_addfield(cgrib.data(), 0, pds0.data(), nullptr, 0, 41,
                          drs41.data(), fld.data(), 64, 255, nullptr);
    ASSERT_GT(cur_len, 0);
  }

  // 6. Field 6: DRT 40 (JPEG2000 stub returns lcpack = 0 with USE_JPEG2000
  // disabled).
  {
    std::array<g2int, 40> pds0{};
    std::array<g2int, 20> drs40{};
    drs40[2] = 1;
    cur_len = g2_addfield(cgrib.data(), 0, pds0.data(), nullptr, 0, 40,
                          drs40.data(), fld.data(), 64, 255, nullptr);
    ASSERT_GT(cur_len, 0);
  }

  const g2int msg_len = g2_gribend(cgrib.data());
  ASSERT_GT(msg_len, cur_len);

  // Verify fields 1..5 decode accurately (D=1 gives 0.05 max error + slack).
  for (g2int ifldnum = 1; ifldnum <= 5; ++ifldnum) {
    SCOPED_TRACE(ifldnum);
    gribfield* raw_gfld = nullptr;
    const g2int err =
        g2_getfld(cgrib.data(), msg_len, ifldnum, 1, 1, &raw_gfld);
    G2FieldPtr gfld(raw_gfld);
    ASSERT_EQ(0, err);
    EXPECT_EQ(1, gfld->expanded);
    if (ifldnum == 1) {
      EXPECT_EQ(32, gfld->ipdtnum);
      EXPECT_EQ(-5, gfld->ipdtmpl[13]);
      EXPECT_EQ(-10, gfld->ipdtmpl[14]);
      ASSERT_EQ(2, gfld->num_coord);
      EXPECT_THAT(std::span<const g2float>(gfld->coord_list, 2),
                  ElementsAre(10.0f, 20.0f));
    } else if (ifldnum == 2) {
      EXPECT_EQ(-3, gfld->ipdtmpl[10]);
    } else if (ifldnum == 3) {
      EXPECT_EQ(254, gfld->ibmap);
      EXPECT_THAT(std::span<const g2int>(gfld->bmap, 64),
                  ElementsAreArray(bmap));
    }
    const bool has_bmap = (ifldnum <= 3);
    for (size_t i = 0; i < 64; ++i) {
      const g2float expected = (has_bmap && bmap[i] == 0) ? 0.0f : fld[i];
      EXPECT_THAT(gfld->fld[i], FloatNear(expected, 0.2f));
    }
  }
}

TEST(G2AddFieldTest, EncodesSpectralSimpleAndSwappedScanPngJ2kFields) {
  // 1. Spectral grid (GDT 50 -> getdim() returns width=height=0).
  {
    std::vector<unsigned char> cgrib(1024, 0);
    std::array<g2int, 3> listsec0 = {0, 2, 0};
    std::array<g2int, 13> listsec1{};
    ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

    std::array<g2int, 5> igds = {0, 4, 0, 0, 50};
    std::array<g2int, 40> igdstmpl = {1, 1, 1, 1, 1};
    ASSERT_GT(
        g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0), 37);

    std::array<g2int, 40> ipdstmpl{};
    std::array<g2int, 20> idrstmpl = {0, 0, 1, 8, 0};
    std::array<g2float, 4> spec = {1.0f, 2.0f, 3.0f, 4.0f};
    EXPECT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 50,
                          idrstmpl.data(), spec.data(), 4, 255, nullptr),
              37);
    // DRTs 40 & 41 on GDT 50 exercise width==0 fallback, and ibmap==0 branch.
    EXPECT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 40,
                          idrstmpl.data(), spec.data(), 4, 255, nullptr),
              37);
    EXPECT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 41,
                          idrstmpl.data(), spec.data(), 4, 255, nullptr),
              37);
    std::array<g2int, 4> bmap = {1, 1, 1, 1};
    EXPECT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 40,
                          idrstmpl.data(), spec.data(), 4, 0, bmap.data()),
              37);
    const g2int after_png_bmap =
        g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 41,
                    idrstmpl.data(), spec.data(), 4, 0, bmap.data());
    ASSERT_GT(after_png_bmap, 37);
    const g2int msg_len = g2_gribend(cgrib.data());
    ASSERT_GT(msg_len, after_png_bmap);

    gribfield* raw_spec = nullptr;
    const g2int err = g2_getfld(cgrib.data(), msg_len, 1, 1, 1, &raw_spec);
    G2FieldPtr spec_fld(raw_spec);
    ASSERT_EQ(0, err);
    EXPECT_THAT(std::span<const g2float>(spec_fld->fld, 4),
                ElementsAre(FloatNear(1.0f, 0.1f), FloatNear(2.0f, 0.1f),
                            FloatNear(3.0f, 0.1f), FloatNear(4.0f, 0.1f)));
  }

  // 2. Lat/Lon grid with column-major scan flag (iscan & 32 == 32) swaps W/H.
  {
    std::vector<unsigned char> cgrib(1024, 0);
    std::array<g2int, 3> listsec0 = {0, 2, 0};
    std::array<g2int, 13> listsec1{};
    ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

    std::array<g2int, 5> igds = {0, 6, 0, 0, 0};
    std::array<g2int, 40> igdstmpl{};
    igdstmpl[7] = 3;
    igdstmpl[8] = 2;
    igdstmpl[18] = 32;  // bit 3 scan flag -> swap width & height
    ASSERT_GT(
        g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0), 37);

    std::array<g2int, 40> ipdstmpl{};
    std::array<g2int, 20> idrstmpl = {0, 0, 1, 8, 0};
    std::array<g2float, 6> fld = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
    EXPECT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 40,
                          idrstmpl.data(), fld.data(), 6, 255, nullptr),
              37);
    const g2int after_png =
        g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 41,
                    idrstmpl.data(), fld.data(), 6, 255, nullptr);
    ASSERT_GT(after_png, 37);
    const g2int msg_len = g2_gribend(cgrib.data());
    ASSERT_GT(msg_len, after_png);

    gribfield* raw_png = nullptr;
    const g2int err = g2_getfld(cgrib.data(), msg_len, 2, 1, 1, &raw_png);
    G2FieldPtr png_fld(raw_png);
    ASSERT_EQ(0, err);
    EXPECT_EQ(32, png_fld->igdtmpl[18]);
    for (size_t i = 0; i < 6; ++i) {
      EXPECT_THAT(png_fld->fld[i], FloatNear(fld[i], 0.1f));
    }
  }
}

}  // namespace
}  // namespace autotest2
