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
// Tests g2clib JPEG2000 encoder entry point (enc_jpeg2000.c).
// Note: google3 builds GDAL without USE_JPEG2000 (JasPer is not enabled), so
// only the stub returning 0 is compiled into //third_party/gdal.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/enc_jpeg2000.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>

#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

TEST(EncJpeg2000Test, DisabledStubReturnsZero) {
  std::array<unsigned char, 4> in = {1, 2, 3, 4};
  std::array<char, 64> out{};
  EXPECT_EQ(0, enc_jpeg2000(in.data(), 2, 2, 8, 0, 1, 0, out.data(),
                            static_cast<g2int>(out.size())));
}

}  // namespace
}  // namespace autotest2
