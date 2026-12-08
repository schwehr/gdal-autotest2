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
// Tests viewshed types, options predicates, and window/line-limit helpers
// (alg/viewshed/viewshed_types.h).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/viewshed_types.h

#include "third_party/gdal/alg/viewshed/viewshed_types.h"

#include <limits>
#include <sstream>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/port/cpl_string.h"

namespace autotest2 {
namespace {

using ::gdal::viewshed::CellMode;
using ::gdal::viewshed::INVALID_ISECT;
using ::gdal::viewshed::LineLimits;
using ::gdal::viewshed::Options;
using ::gdal::viewshed::OutputMode;
using ::gdal::viewshed::Window;

TEST(ViewshedTypesTest, OptionsDefaultValues) {
  const Options opts;
  EXPECT_DOUBLE_EQ(0.0, opts.observer.x);
  EXPECT_DOUBLE_EQ(0.0, opts.observer.y);
  EXPECT_DOUBLE_EQ(0.0, opts.observer.z);
  EXPECT_DOUBLE_EQ(255.0, opts.visibleVal);
  EXPECT_DOUBLE_EQ(0.0, opts.invisibleVal);
  EXPECT_DOUBLE_EQ(0.0, opts.outOfRangeVal);
  EXPECT_DOUBLE_EQ(-1.0, opts.nodataVal);
  EXPECT_DOUBLE_EQ(0.0, opts.targetHeight);
  EXPECT_DOUBLE_EQ(0.0, opts.maxDistance);
  EXPECT_DOUBLE_EQ(0.0, opts.minDistance);
  EXPECT_DOUBLE_EQ(0.0, opts.startAngle);
  EXPECT_DOUBLE_EQ(0.0, opts.endAngle);
  EXPECT_DOUBLE_EQ(-90.0, opts.lowPitch);
  EXPECT_DOUBLE_EQ(90.0, opts.highPitch);
  EXPECT_DOUBLE_EQ(0.85714, opts.curveCoeff);
  EXPECT_EQ(OutputMode::Normal, opts.outputMode);
  EXPECT_TRUE(opts.outputFormat.empty());
  EXPECT_TRUE(opts.outputFilename.empty());
  EXPECT_TRUE(opts.creationOpts.empty());
  EXPECT_EQ(CellMode::Edge, opts.cellMode);
  EXPECT_EQ(10, opts.observerSpacing);
  EXPECT_EQ(3, opts.numJobs);
  EXPECT_FALSE(opts.angleMasking());
  EXPECT_FALSE(opts.lowPitchMasking());
  EXPECT_FALSE(opts.highPitchMasking());
  EXPECT_FALSE(opts.pitchMasking());
}

TEST(ViewshedTypesTest, OptionsMaskingPredicates) {
  Options opts;
  EXPECT_FALSE(opts.angleMasking());

  opts.startAngle = 45.0;
  opts.endAngle = 45.0;
  EXPECT_FALSE(opts.angleMasking());

  opts.endAngle = 90.0;
  EXPECT_TRUE(opts.angleMasking());

  opts.lowPitch = -95.0;
  EXPECT_FALSE(opts.lowPitchMasking());
  EXPECT_FALSE(opts.pitchMasking());

  opts.lowPitch = -89.5;
  EXPECT_TRUE(opts.lowPitchMasking());
  EXPECT_TRUE(opts.pitchMasking());

  opts.lowPitch = -90.0;
  opts.highPitch = 95.0;
  EXPECT_FALSE(opts.highPitchMasking());
  EXPECT_FALSE(opts.pitchMasking());

  opts.highPitch = 89.5;
  EXPECT_TRUE(opts.highPitchMasking());
  EXPECT_TRUE(opts.pitchMasking());

  opts.lowPitch = 0.0;
  opts.highPitch = 0.0;
  EXPECT_TRUE(opts.lowPitchMasking());
  EXPECT_TRUE(opts.highPitchMasking());
  EXPECT_TRUE(opts.pitchMasking());
}

TEST(ViewshedTypesTest, WindowDefaultAndEquality) {
  constexpr Window kDefaultWin;
  EXPECT_EQ(0, kDefaultWin.xStart);
  EXPECT_EQ(0, kDefaultWin.xStop);
  EXPECT_EQ(0, kDefaultWin.yStart);
  EXPECT_EQ(0, kDefaultWin.yStop);

  constexpr Window kBase{1, 5, 2, 7};
  EXPECT_TRUE(kBase == (Window{1, 5, 2, 7}));
  EXPECT_FALSE(kBase == (Window{0, 5, 2, 7}));
  EXPECT_FALSE(kBase == (Window{1, 6, 2, 7}));
  EXPECT_FALSE(kBase == (Window{1, 5, 3, 7}));
  EXPECT_FALSE(kBase == (Window{1, 5, 2, 8}));
}

TEST(ViewshedTypesTest, WindowSizesAndShiftX) {
  Window win{2, 7, 3, 9};
  EXPECT_EQ(5, win.xSize());
  EXPECT_EQ(6, win.ySize());
  EXPECT_EQ(30U, win.size());

  win.shiftX(4);
  EXPECT_EQ((Window{6, 11, 3, 9}), win);

  win.shiftX(-8);
  EXPECT_EQ((Window{-2, 3, 3, 9}), win);

  win.shiftX(0);
  EXPECT_EQ((Window{-2, 3, 3, 9}), win);
}

TEST(ViewshedTypesTest, WindowContains) {
  constexpr Window kAsymmetric{2, 6, 10, 15};
  EXPECT_FALSE(kAsymmetric.containsX(1));
  EXPECT_TRUE(kAsymmetric.containsX(2));
  EXPECT_TRUE(kAsymmetric.containsX(5));
  EXPECT_FALSE(kAsymmetric.containsX(6));

  // TODO(b/594848087): Window::containsY in viewshed_types.h checks
  // `nY >= xStart` instead of `nY >= yStart` (unfixed upstream as of GDAL
  // master ab8058bdb9, 2026-12-08). Only assert windows where
  // `xStart == yStart` until upstream is fixed.
  constexpr Window kSymmetric{3, 8, 3, 12};
  EXPECT_FALSE(kSymmetric.containsY(2));
  EXPECT_TRUE(kSymmetric.containsY(3));
  EXPECT_TRUE(kSymmetric.containsY(11));
  EXPECT_FALSE(kSymmetric.containsY(12));

  EXPECT_TRUE(kSymmetric.contains(3, 3));
  EXPECT_TRUE(kSymmetric.contains(7, 11));
  EXPECT_FALSE(kSymmetric.contains(2, 5));
  EXPECT_FALSE(kSymmetric.contains(8, 5));
  EXPECT_FALSE(kSymmetric.contains(5, 2));
  EXPECT_FALSE(kSymmetric.contains(5, 12));
}

TEST(ViewshedTypesTest, WindowClamp) {
  constexpr Window kEmpty{4, 4, 7, 7};
  EXPECT_EQ(4, kEmpty.clampX(0));
  EXPECT_EQ(4, kEmpty.clampX(10));
  EXPECT_EQ(7, kEmpty.clampY(0));
  EXPECT_EQ(7, kEmpty.clampY(10));

  constexpr Window kWin{2, 6, 10, 15};
  EXPECT_EQ(2, kWin.clampX(0));
  EXPECT_EQ(2, kWin.clampX(2));
  EXPECT_EQ(4, kWin.clampX(4));
  EXPECT_EQ(5, kWin.clampX(5));
  EXPECT_EQ(5, kWin.clampX(6));
  EXPECT_EQ(5, kWin.clampX(9));

  EXPECT_EQ(10, kWin.clampY(5));
  EXPECT_EQ(10, kWin.clampY(10));
  EXPECT_EQ(12, kWin.clampY(12));
  EXPECT_EQ(14, kWin.clampY(14));
  EXPECT_EQ(14, kWin.clampY(15));
  EXPECT_EQ(14, kWin.clampY(20));
}

TEST(ViewshedTypesTest, WindowAndLineLimitsStreamFormatting) {
  constexpr Window kWin{1, 10, 2, 20};
  std::ostringstream win_stream;
  win_stream << kWin;
  EXPECT_EQ("Xstart/stop Ystart/stop = 1/10 2/20", win_stream.str());

  const LineLimits limits(0, 3, 4, 9);
  std::ostringstream limits_stream;
  limits_stream << limits;
  EXPECT_EQ("Left/LeftMin RightMin/Right = 0/3 4/9", limits_stream.str());

  EXPECT_EQ(std::numeric_limits<int>::max(), INVALID_ISECT);
}

}  // namespace
}  // namespace autotest2
