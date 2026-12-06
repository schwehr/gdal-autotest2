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
// Tests degrib grib1tab.cpp parameter and surface lookup tables.
// Note: grib1tab.cpp consists solely of read-only GRIB1ParmTable and
// GRIB1SurfTable data arrays (0 compiled executable lines).
// See also:
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/grib1tab.cpp

#include <array>
#include <cstddef>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/degrib1.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"

namespace autotest2 {
namespace {

TEST(Grib1TabTest, AllParameterTablesAreCompleteAndValid) {
  constexpr std::array<const GRIB1ParmTable*, 41> kTables = {
      parm_table_ncep_opn,    parm_table_ncep_reanal, parm_table_ncep_tdl,
      parm_table_ncep_mdl,    parm_table_omb,         parm_table_nceptab_129,
      parm_table_nceptab_130, parm_table_nceptab_131, parm_table_nceptab_133,
      parm_table_nceptab_140, parm_table_nceptab_141, parm_table_nohrsc,
      parm_table_cptec_254,   parm_table_afwa_000,    parm_table_afwa_001,
      parm_table_afwa_002,    parm_table_afwa_003,    parm_table_afwa_010,
      parm_table_afwa_011,    parm_table_dwd_002,     parm_table_dwd_201,
      parm_table_dwd_202,     parm_table_dwd_203,     parm_table_ecmwf_128,
      parm_table_ecmwf_129,   parm_table_ecmwf_130,   parm_table_ecmwf_131,
      parm_table_ecmwf_140,   parm_table_ecmwf_150,   parm_table_ecmwf_160,
      parm_table_ecmwf_170,   parm_table_ecmwf_180,   parm_table_ecmwf_210,
      parm_table_ecmwf_215,   parm_table_ecmwf_217,   parm_table_ecmwf_218,
      parm_table_ecmwf_228,   parm_table_athens,      parm_table_norway128,
      parm_table_cmc,         parm_table_undefined,
  };

  for (const GRIB1ParmTable* table : kTables) {
    ASSERT_NE(nullptr, table);
    for (std::size_t i = 0; i < 256; ++i) {
      EXPECT_NE(nullptr, table[i].name);
      EXPECT_NE(nullptr, table[i].comment);
      EXPECT_NE(nullptr, table[i].unit);
      EXPECT_GE(table[i].convert, UC_NONE);
      EXPECT_LE(table[i].convert, UC_M2StatuteMile);
    }
  }

  EXPECT_STREQ("PRES", parm_table_ncep_opn[1].name);
  EXPECT_STREQ("STRM", parm_table_ecmwf_128[1].name);
  EXPECT_STREQ("PS", parm_table_dwd_002[1].name);
  EXPECT_STREQ("PRES", parm_table_cmc[1].name);
  EXPECT_STREQ("ps", parm_table_norway128[1].name);
}

TEST(Grib1TabTest, SurfaceTableIsCompleteAndValid) {
  for (std::size_t i = 0; i < 256; ++i) {
    EXPECT_NE(nullptr, GRIB1Surface[i].name);
    EXPECT_NE(nullptr, GRIB1Surface[i].comment);
    EXPECT_NE(nullptr, GRIB1Surface[i].unit);
    EXPECT_TRUE(GRIB1Surface[i].f_twoPart == 0 ||
                GRIB1Surface[i].f_twoPart == 1);
  }
  EXPECT_STREQ("var0", GRIB1Surface[0].name);
  EXPECT_STREQ("SFC", GRIB1Surface[1].name);
  EXPECT_STREQ("TMPL", GRIB1Surface[20].name);
}

// TODO(b/335317901): Verify additional spot entries if new local tables are
// added to grib1tab.cpp.

}  // namespace
}  // namespace autotest2
