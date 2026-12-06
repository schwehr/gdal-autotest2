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
// Tests g2clib gribfield memory cleanup (g2_free.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_free.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <cstdlib>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(G2FreeTest, FreesAllNullSubPointers) {
  auto* gfld = static_cast<gribfield*>(std::calloc(1, sizeof(gribfield)));
  ASSERT_NE(nullptr, gfld);
  g2_free(gfld);
}

TEST(G2FreeTest, FreesAllAllocatedSubPointers) {
  // LeakSanitizer under --config=asan-chlor verifies all sub-allocations are
  // released cleanly by g2_free().
  auto* gfld = static_cast<gribfield*>(std::calloc(1, sizeof(gribfield)));
  ASSERT_NE(nullptr, gfld);
  gfld->idsect = static_cast<g2int*>(std::calloc(13, sizeof(g2int)));
  gfld->local = static_cast<unsigned char*>(std::malloc(8));
  gfld->list_opt = static_cast<g2int*>(std::calloc(4, sizeof(g2int)));
  gfld->igdtmpl = static_cast<g2int*>(std::calloc(19, sizeof(g2int)));
  gfld->ipdtmpl = static_cast<g2int*>(std::calloc(15, sizeof(g2int)));
  gfld->coord_list = static_cast<g2float*>(std::calloc(2, sizeof(g2float)));
  gfld->idrtmpl = static_cast<g2int*>(std::calloc(5, sizeof(g2int)));
  gfld->bmap = static_cast<g2int*>(std::calloc(16, sizeof(g2int)));
  gfld->fld = static_cast<g2float*>(std::calloc(16, sizeof(g2float)));
  g2_free(gfld);
}

}  // namespace
}  // namespace autotest2
