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
// Tests g2clib Section 3 grid definition builder (g2_addgrid.c).
// Note: Upstream g2_addgrid() calls free(mapgrid) without freeing
// mapgrid->ext after extgridtemplate(), leaking mapgrid->ext whenever
// needext == 1; that single call is scoped with absl::LeakCheckDisabler.
// TODO(schwehr): File upstream bug to free mapgrid->ext in g2_addgrid().
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_addgrid.c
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

TEST(G2AddGridTest, RejectsInvalidMessageStatesAndTemplates) {
  std::array<unsigned char, 512> cgrib{};
  std::array<g2int, 5> igds = {0, 4, 0, 0, 0};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[7] = 2;
  igdstmpl[8] = 2;

  // Missing GRIB signature -> -1.
  EXPECT_EQ(-1,
            g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0));

  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));

  // Unsupported grid template number -> -5.
  std::array<g2int, 5> bad_gdt = {0, 4, 0, 0, 999};
  EXPECT_EQ(-5, g2_addgrid(cgrib.data(), bad_gdt.data(), igdstmpl.data(),
                           nullptr, 0));

  // GDAL patch: igds[0] != 0 leaves mapgrid == nullptr -> -5.
  std::array<g2int, 5> nonzero_src = {1, 4, 0, 0, 0};
  EXPECT_EQ(-5, g2_addgrid(cgrib.data(), nonzero_src.data(), igdstmpl.data(),
                           nullptr, 0));

  // Corrupted Section 0 length -> -3.
  cgrib[15] = 20;
  EXPECT_EQ(-3,
            g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0));

  // Restore Sec 0 length, add a valid grid, then try adding another grid -> -4.
  cgrib[15] = 37;
  const g2int after_grid =
      g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0);
  ASSERT_GT(after_grid, 37);
  EXPECT_EQ(-4,
            g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0));

  // Complete message with field and "7777", then try g2_addgrid -> -2.
  std::array<g2int, 40> ipdstmpl{};
  std::array<g2int, 20> idrstmpl{};
  std::array<g2float, 4> fld = {1.0f, 2.0f, 3.0f, 4.0f};
  ASSERT_GT(g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, 0,
                        idrstmpl.data(), fld.data(), 4, 255, nullptr),
            after_grid);
  ASSERT_GT(g2_gribend(cgrib.data()), after_grid);
  EXPECT_EQ(-2,
            g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), nullptr, 0));
}

TEST(G2AddGridTest, PacksExtendedTemplateAndQuasiRegularDefList) {
  std::array<unsigned char, 512> cgrib{};
  std::array<g2int, 3> listsec0 = {0, 2, 0};
  std::array<g2int, 13> listsec1{};
  const g2int sec1_end =
      g2_create(cgrib.data(), listsec0.data(), listsec1.data());
  ASSERT_EQ(37, sec1_end);

  // GDT 3.120 has needext == 1 and negative/large values in mapgridext.
  // igds[2] = 2 (2 octets per quasi-regular point count) exercises ideflist.
  std::array<g2int, 5> igds = {0, 6, 2, 1, 120};
  std::array<g2int, 40> igdstmpl{};
  igdstmpl[0] = 6;     // number of data points / bins
  igdstmpl[1] = 3;     // nb = 3 -> extlen appends 2 * 3 = 6 values
  igdstmpl[2] = -500;  // signed coordinate
  igdstmpl[7] = 10;
  igdstmpl[8] = -20;
  igdstmpl[9] = 30;
  igdstmpl[10] = 40;
  igdstmpl[11] = 50;
  igdstmpl[12] = 60;
  std::array<g2int, 3> ideflist = {2, 2, 2};

  g2int after_grid = 0;
  {
    // Upstream g2_addgrid() frees mapgrid without freeing mapgrid->ext.
    absl::LeakCheckDisabler leak_disabler;
    after_grid =
        g2_addgrid(cgrib.data(), igds.data(), igdstmpl.data(), ideflist.data(),
                   static_cast<g2int>(ideflist.size()));
  }
  ASSERT_GT(after_grid, sec1_end);

  g2int iofst = sec1_end * 8;
  g2int* raw_igds = nullptr;
  g2int* raw_tmpl = nullptr;
  g2int tmpl_len = 0;
  g2int* raw_idef = nullptr;
  g2int idef_num = 0;
  const g2int err = g2_unpack3(cgrib.data(), after_grid, &iofst, &raw_igds,
                               &raw_tmpl, &tmpl_len, &raw_idef, &idef_num);
  std::unique_ptr<g2int[], FreeDeleter> igds_guard(raw_igds);
  std::unique_ptr<g2int[], FreeDeleter> tmpl_guard(raw_tmpl);
  std::unique_ptr<g2int[], FreeDeleter> idef_guard(raw_idef);
  ASSERT_EQ(0, err);
  ASSERT_EQ(13, tmpl_len);
  EXPECT_THAT(std::span<const g2int>(raw_tmpl, 13),
              ElementsAre(6, 3, -500, 0, 0, 0, 0, 10, -20, 30, 40, 50, 60));
  ASSERT_EQ(3, idef_num);
  EXPECT_THAT(std::span<const g2int>(raw_idef, idef_num), ElementsAre(2, 2, 2));
}

}  // namespace
}  // namespace autotest2
