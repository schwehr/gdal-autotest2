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
// Tests marching_squares constants, fudge(), and debug macro (utility.h).
//
// Build Note:
//   google3 builds //third_party/gdal with -DWITHOUT_CPLDEBUG, so this test
//   defines -DWITHOUT_CPLDEBUG to match when exercising the debug() macro.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/marching_squares/utility.h

#include "third_party/gdal/alg/marching_squares/utility.h"

#include <cmath>
#include <limits>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/port/cpl_error.h"  // IWYU pragma: keep (utility.h omits cpl_error.h; required by debug() macro)

namespace autotest2 {
namespace {

using ::marching_squares::fudge;
using ::marching_squares::Inf;
using ::marching_squares::NaN;

TEST(UtilityTest, ConstantsInfAndNaN) {
  static_assert(Inf == std::numeric_limits<double>::infinity());
  EXPECT_TRUE(std::isinf(Inf));
  EXPECT_GT(Inf, 0.0);

  EXPECT_TRUE(std::isnan(NaN));
  EXPECT_NE(NaN, NaN);
}

TEST(UtilityTest, FudgeDoesNotPerturbMinLevel) {
  // Regression guard for https://github.com/OSGeo/gdal/issues/10167:
  // when level == minLevel, values are never perturbed so the minimum level
  // remains included.
  constexpr double kMinLevel = 10.0;
  EXPECT_DOUBLE_EQ(10.0, fudge(10.0, kMinLevel, kMinLevel));
  EXPECT_DOUBLE_EQ(10.0 - 5e-7, fudge(10.0 - 5e-7, kMinLevel, kMinLevel));
  EXPECT_DOUBLE_EQ(10.0 + 5e-7, fudge(10.0 + 5e-7, kMinLevel, kMinLevel));
  EXPECT_DOUBLE_EQ(-5.0, fudge(-5.0, -5.0, -5.0));
}

TEST(UtilityTest, FudgePerturbsValuesWithinToleranceOfLevel) {
  constexpr double kAbsTol = 1e-6;
  constexpr double kMinLevel = -Inf;

  // 1. Exact match to level is shifted by +1e-6.
  EXPECT_DOUBLE_EQ(10.0 + kAbsTol, fudge(10.0, kMinLevel, 10.0));
  EXPECT_DOUBLE_EQ(kAbsTol, fudge(0.0, kMinLevel, 0.0));
  EXPECT_DOUBLE_EQ(-10.0 + kAbsTol, fudge(-10.0, kMinLevel, -10.0));

  // 2. Values strictly inside (level - 1e-6, level + 1e-6) are shifted by
  // +1e-6.
  EXPECT_DOUBLE_EQ((10.0 - 5e-7) + kAbsTol, fudge(10.0 - 5e-7, 0.0, 10.0));
  EXPECT_GT(fudge(10.0 - 5e-7, 0.0, 10.0), 10.0);
  EXPECT_DOUBLE_EQ((10.0 + 5e-7) + kAbsTol, fudge(10.0 + 5e-7, 0.0, 10.0));
  EXPECT_DOUBLE_EQ((-10.0 - 5e-7) + kAbsTol, fudge(-10.0 - 5e-7, -20.0, -10.0));
}

TEST(UtilityTest, FudgeLeavesValuesAtOrOutsideToleranceUnchanged) {
  constexpr double kAbsTol = 1e-6;

  // Exact IEEE-754 boundary around 0.0: |0.0 - (+/-1e-6)| == 1e-6 (not < 1e-6).
  EXPECT_DOUBLE_EQ(kAbsTol, fudge(kAbsTol, -Inf, 0.0));
  EXPECT_DOUBLE_EQ(-kAbsTol, fudge(-kAbsTol, -Inf, 0.0));

  // Clearly outside tolerance.
  EXPECT_DOUBLE_EQ(9.0, fudge(9.0, 0.0, 10.0));
  EXPECT_DOUBLE_EQ(11.0, fudge(11.0, 0.0, 10.0));
  EXPECT_DOUBLE_EQ(-1e6, fudge(-1e6, -Inf, 1e6));
}

TEST(UtilityTest, FudgeSpecialFloatingPointValues) {
  EXPECT_TRUE(std::isnan(fudge(NaN, 0.0, 10.0)));
  EXPECT_DOUBLE_EQ(10.0, fudge(10.0, 0.0, NaN));
  EXPECT_TRUE(std::isinf(fudge(Inf, 0.0, 10.0)));
  EXPECT_GT(fudge(Inf, 0.0, 10.0), 0.0);
  EXPECT_TRUE(std::isinf(fudge(-Inf, -Inf, 10.0)));
  EXPECT_LT(fudge(-Inf, -Inf, 10.0), 0.0);
  EXPECT_EQ(Inf, fudge(Inf, -Inf, Inf));
  EXPECT_DOUBLE_EQ(10.0 + 1e-6, fudge(10.0, NaN, 10.0));
}

TEST(UtilityTest, DebugMacroCompilesUnderWithoutCplDebug) {
  // Under -DWITHOUT_CPLDEBUG in google3, debug() expands to a no-op CPLDebug.
  debug("marching_squares utility_test %d %s", 42, "ok");
  SUCCEED();
}

}  // namespace
}  // namespace autotest2
