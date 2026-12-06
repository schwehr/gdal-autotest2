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
// Tests g2clib Section 3 grid definition unpacker (g2_unpack3.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_unpack3.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <memory>
#include <span>  // NOLINT

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/debugging/leak_check.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;

TEST(G2Unpack3Test, UnpacksStandardExtendedAndQuasiRegularSections) {
  std::array<unsigned char, 512> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  const g2int sec3_off =
      g2_create(cgrib.data(), listsec0.data(), listsec1.data());
  ASSERT_EQ(37, sec3_off);

  // GDT 3.120 uses needext == 1; igds[2] = 1 adds ideflist.
  std::array<g2int, 5> igds = {0, 5, 1, 1, 120};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[0] = 5;
  igdstmpl[1] = 2;  // nb = 2 -> extlen = 4 extra entries
  igdstmpl[7] = 11;
  igdstmpl[8] = -22;
  igdstmpl[9] = 33;
  igdstmpl[10] = 44;
  std::array<g2int, 2> ideflist = {3, 2};
  g2int after_grid = 0;
  {
    // Upstream g2_addgrid() frees mapgrid without freeing mapgrid->ext.
    absl::LeakCheckDisabler leak_disabler;
    after_grid =
        g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), ideflist.data(),
                   static_cast<g2int>(ideflist.size()));
  }
  ASSERT_GT(after_grid, sec3_off);

  g2int iofst = sec3_off * 8;
  g2int* raw_igds = nullptr;
  g2int* raw_tmpl = nullptr;
  g2int mapgridlen = 0;
  g2int* raw_idef = nullptr;
  g2int idefnum = 0;
  const g2int err = g2_unpack3(cgrib.data(), after_grid, &iofst, &raw_igds,
                               &raw_tmpl, &mapgridlen, &raw_idef, &idefnum);
  std::unique_ptr<g2int[], FreeDeleter> igds_guard(raw_igds);
  std::unique_ptr<g2int[], FreeDeleter> tmpl_guard(raw_tmpl);
  std::unique_ptr<g2int[], FreeDeleter> idef_guard(raw_idef);
  ASSERT_EQ(0, err);
  EXPECT_EQ(after_grid * 8, iofst);
  ASSERT_NE(nullptr, raw_igds);
  EXPECT_THAT(std::span<const g2int>(raw_igds, 5),
              ElementsAre(0, 5, 1, 1, 120));
  EXPECT_EQ(11, mapgridlen);
  EXPECT_EQ(11, raw_tmpl[7]);
  EXPECT_EQ(-22, raw_tmpl[8]);
  ASSERT_EQ(2, idefnum);
  EXPECT_THAT(std::span<const g2int>(raw_idef, idefnum), ElementsAre(3, 2));
}

TEST(G2Unpack3Test, HandlesNoTemplateAndErrorConditions) {
  // Hand-crafted Section 3 with GDT = 65535 ("no grid definition template").
  // Bytes: len=14 (0,0,0,14), sec=3, src=255, npts=0, opt=0, interp=0,
  // gdt=65535 (0xFF,0xFF).
  std::array<unsigned char, 14> no_gdt = {0, 0, 0, 14, 3, 255, 0,
                                          0, 0, 0, 0,  0, 255, 255};
  g2int iofst = 0;
  g2int* raw_igds = nullptr;
  g2int* raw_tmpl = nullptr;
  g2int mapgridlen = -1;
  g2int* raw_idef = nullptr;
  g2int idefnum = -1;
  g2int err = g2_unpack3(no_gdt.data(), no_gdt.size(), &iofst, &raw_igds,
                         &raw_tmpl, &mapgridlen, &raw_idef, &idefnum);
  std::unique_ptr<g2int[], FreeDeleter> igds_guard(raw_igds);
  std::unique_ptr<g2int[], FreeDeleter> tmpl_guard(raw_tmpl);
  std::unique_ptr<g2int[], FreeDeleter> idef_guard(raw_idef);
  ASSERT_EQ(0, err);
  ASSERT_NE(nullptr, raw_igds);
  EXPECT_EQ(65535, raw_igds[4]);
  EXPECT_EQ(0, mapgridlen);

  // Undefined GDT number -> 5 (still allocates igds).
  std::array<unsigned char, 14> bad_gdt = no_gdt;
  bad_gdt[5] = 0;
  bad_gdt[12] = 0x03;
  bad_gdt[13] = 0xE7;  // 999
  iofst = 0;
  raw_igds = nullptr;
  raw_tmpl = nullptr;
  raw_idef = nullptr;
  err = g2_unpack3(bad_gdt.data(), bad_gdt.size(), &iofst, &raw_igds, &raw_tmpl,
                   &mapgridlen, &raw_idef, &idefnum);
  std::unique_ptr<g2int[], FreeDeleter> igds_bad(raw_igds);
  std::unique_ptr<g2int[], FreeDeleter> tmpl_bad(raw_tmpl);
  std::unique_ptr<g2int[], FreeDeleter> idef_bad(raw_idef);
  EXPECT_EQ(5, err);

  // Wrong section number -> 2.
  std::array<unsigned char, 14> bad_sec = no_gdt;
  bad_sec[4] = 4;
  iofst = 0;
  raw_igds = nullptr;
  raw_tmpl = nullptr;
  raw_idef = nullptr;
  EXPECT_EQ(2, g2_unpack3(bad_sec.data(), bad_sec.size(), &iofst, &raw_igds,
                          &raw_tmpl, &mapgridlen, &raw_idef, &idefnum));

  // Truncated cgrib_length inside GDT 3.120 extension -> 6.
  std::array<unsigned char, 512> ext_buf{};
  std::array<g2int, 3> sec0 = {0, 2, 0};
  std::array<g2int, 13> sec1{};
  ASSERT_EQ(37, g2_create(ext_buf.data(), sec0.data(), sec1.data()));
  std::array<g2int, 5> ext_igds = {0, 5, 0, 0, 120};
  std::array<g2int, 40> ext_tmpl{};
  ext_tmpl[1] = 2;
  g2int ext_end = 0;
  {
    absl::LeakCheckDisabler leak_disabler;
    ext_end = g2_addgrid(ext_buf.data(), ext_igds.data(), ext_tmpl.data(),
                         nullptr, 0);
  }
  ASSERT_GT(ext_end, 37 + 20);

  iofst = 37 * 8;
  raw_igds = nullptr;
  raw_tmpl = nullptr;
  raw_idef = nullptr;
  err = g2_unpack3(ext_buf.data(), ext_end - 2, &iofst, &raw_igds, &raw_tmpl,
                   &mapgridlen, &raw_idef, &idefnum);
  std::unique_ptr<g2int[], FreeDeleter> igds_trunc(raw_igds);
  std::unique_ptr<g2int[], FreeDeleter> tmpl_trunc(raw_tmpl);
  std::unique_ptr<g2int[], FreeDeleter> idef_trunc(raw_idef);
  EXPECT_EQ(6, err);
}

}  // namespace
}  // namespace autotest2
