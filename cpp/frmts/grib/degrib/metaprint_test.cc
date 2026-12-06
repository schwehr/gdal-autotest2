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
// Tests degrib metaprint.cpp Print() formatting accumulator.
// Note: MetaPrint, MetaPrintGDS, and Lookup in metaprint.cpp are disabled
// under #if 0 for GDAL builds.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/metaprint.cpp

#include <memory>
#include <string>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"

namespace autotest2 {
namespace {

using ::testing::HasSubstr;

using UniqueCString = std::unique_ptr<char, FreeDeleter>;

TEST(MetaPrintTest, FlushEmptyReturnsNull) {
  EXPECT_EQ(nullptr, Print(nullptr, nullptr, Prt_NULL));
}

TEST(MetaPrintTest, AllPrintFormatsAndReset) {
  EXPECT_EQ(nullptr, Print("PDS", "Count", Prt_D, static_cast<sInt4>(42)));
  EXPECT_EQ(nullptr,
            Print("PDS", "Center", Prt_DS, static_cast<sInt4>(7), "NCEP"));
  EXPECT_EQ(nullptr,
            Print("PDS", "Elem", Prt_DSS, static_cast<sInt4>(2), "TEMP", "K"));
  EXPECT_EQ(nullptr, Print("GDS", "Proj", Prt_S, "Mercator"));
  EXPECT_EQ(nullptr, Print("GDS", "Radius", Prt_SS, "Sphere", "km"));
  EXPECT_EQ(nullptr, Print("GDS", "Lat1", Prt_F, 12.5));
  EXPECT_EQ(nullptr, Print("GDS", "Sci", Prt_E, 1.5e-3));
  EXPECT_EQ(nullptr, Print("GDS", "Gen", Prt_G, 250.25));
  EXPECT_EQ(nullptr, Print("GDS", "Dx", Prt_FS, 5.5, "km"));
  EXPECT_EQ(nullptr, Print("GDS", "Scale", Prt_ES, 2.5e4, "m"));
  EXPECT_EQ(nullptr, Print("GDS", "Dy", Prt_GS, 10.5, "km"));
  EXPECT_EQ(nullptr, Print("GDS", "Bad", 999));

  UniqueCString out(Print(nullptr, nullptr, Prt_NULL));
  ASSERT_NE(nullptr, out);
  const std::string text(out.get());
  EXPECT_THAT(text, HasSubstr("PDS | Count | 42\n"));
  EXPECT_THAT(text, HasSubstr("PDS | Center | 7 (NCEP)\n"));
  EXPECT_THAT(text, HasSubstr("PDS | Elem | 2 (TEMP [K])\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Proj | Mercator\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Radius | Sphere (km)\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Lat1 | 12.500000\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Sci | 1.500000e-03\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Gen | 250.25\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Dx | 5.500000 (km)\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Scale | 2.500000e+04 (m)\n"));
  EXPECT_THAT(text, HasSubstr("GDS | Dy | 10.5 (km)\n"));
  EXPECT_THAT(text, HasSubstr("ERROR: Invalid Print option '999'\n"));

  // Subsequent Prt_NULL confirms internal static buffer was reset.
  EXPECT_EQ(nullptr, Print(nullptr, nullptr, Prt_NULL));
}

// MetaPrint, MetaPrintGDS, and Lookup are #if 0 out in GDAL builds.
// TODO(b/335317901): Add tests if MetaPrint functions are ever enabled.

}  // namespace
}  // namespace autotest2
