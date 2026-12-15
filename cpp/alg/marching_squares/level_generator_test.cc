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
// Tests marching_squares level range iterators (level_generator.h).
//
// Build Note:
//   level_generator.h throws TooManyLevelsException, so this target uses
//   -fexceptions and disables header modules (-use_header_modules).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/marching_squares/level_generator.h

#include "third_party/gdal/alg/marching_squares/level_generator.h"

#include <array>
#include <climits>
#include <exception>
#include <type_traits>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/marching_squares/utility.h"

namespace autotest2 {
namespace {

using ::marching_squares::ExponentialLevelRangeIterator;
using ::marching_squares::FixedLevelRangeIterator;
using ::marching_squares::Inf;
using ::marching_squares::IntervalLevelRangeIterator;
using ::marching_squares::knMAX_NUMBER_LEVELS;
using ::marching_squares::NaN;
using ::marching_squares::TooManyLevelsException;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pair;

template <typename RangeType>
std::vector<std::pair<int, double>> CollectRange(const RangeType& range) {
  std::vector<std::pair<int, double>> result;
  for (auto it = range.begin(); it != range.end(); ++it) {
    result.push_back(*it);
  }
  return result;
}

TEST(LevelGeneratorTest, ConstantsAndExceptionMessage) {
  static_assert(knMAX_NUMBER_LEVELS == 100000);
  static_assert(std::is_base_of_v<std::exception, TooManyLevelsException>);

  const TooManyLevelsException ex;
  EXPECT_STREQ(
      "Input values and/or interval settings would lead to too many "
      "levels",
      ex.what());
}

TEST(LevelGeneratorTest, FixedLevelBasicAndReversedRange) {
  constexpr std::array<double, 4> kLevels = {10.0, 20.0, 30.0, 40.0};
  const FixedLevelRangeIterator gen(kLevels.data(), kLevels.size(), -Inf, Inf);

  EXPECT_EQ(4u, gen.levelsCount());
  EXPECT_EQ(-Inf, gen.minLevel());
  EXPECT_DOUBLE_EQ(10.0, gen.level(0));
  EXPECT_DOUBLE_EQ(20.0, gen.level(1));
  EXPECT_DOUBLE_EQ(30.0, gen.level(2));
  EXPECT_DOUBLE_EQ(40.0, gen.level(3));
  // Indices at or past count return maxLevel.
  EXPECT_EQ(Inf, gen.level(4));
  EXPECT_EQ(Inf, gen.level(10));

  EXPECT_THAT(CollectRange(gen.range(15.0, 35.0)),
              ElementsAre(Pair(1, 20.0), Pair(2, 30.0)));
  // Swapped min/max produces the identical range.
  EXPECT_THAT(CollectRange(gen.range(35.0, 15.0)),
              ElementsAre(Pair(1, 20.0), Pair(2, 30.0)));
}

TEST(LevelGeneratorTest, FixedLevelEmptyAndOutOfBoundsRanges) {
  constexpr std::array<double, 4> kLevels = {10.0, 20.0, 30.0, 40.0};
  const FixedLevelRangeIterator gen(kLevels.data(), kLevels.size(), 0.0, 100.0);

  // 1. min == max produces an empty range pointing at the next level slot.
  const auto eq_mid = gen.range(25.0, 25.0);
  EXPECT_THAT(CollectRange(eq_mid), IsEmpty());
  EXPECT_EQ(2, (*eq_mid.begin()).first);
  EXPECT_DOUBLE_EQ(30.0, (*eq_mid.begin()).second);

  const auto eq_above = gen.range(50.0, 50.0);
  EXPECT_THAT(CollectRange(eq_above), IsEmpty());
  EXPECT_EQ(4, (*eq_above.begin()).first);
  EXPECT_DOUBLE_EQ(100.0, (*eq_above.begin()).second);

  // 2. Disjoint ranges below and above all levels.
  EXPECT_THAT(CollectRange(gen.range(0.0, 5.0)), IsEmpty());
  EXPECT_THAT(CollectRange(gen.range(50.0, 90.0)), IsEmpty());

  // 3. Zero-count fixed levels.
  const FixedLevelRangeIterator empty_gen(nullptr, 0, 0.0, 50.0);
  EXPECT_EQ(0u, empty_gen.levelsCount());
  EXPECT_DOUBLE_EQ(50.0, empty_gen.level(0));
  EXPECT_THAT(CollectRange(empty_gen.range(10.0, 20.0)), IsEmpty());
}

TEST(LevelGeneratorTest, FixedLevelFudgeAndMinLevelBoundary) {
  constexpr std::array<double, 3> kLevels = {10.0, 20.0, 30.0};

  // 1. When minLevel != 10.0, min == 10.0 is fudged to 10.0 + 1e-6, skipping
  //    level 10.0.
  const FixedLevelRangeIterator fudge_gen(kLevels.data(), kLevels.size(), -Inf,
                                          Inf);
  EXPECT_THAT(CollectRange(fudge_gen.range(10.0, 25.0)),
              ElementsAre(Pair(1, 20.0)));

  // 2. When minLevel == 10.0, fudge() leaves min unperturbed so 10.0 stays in.
  const FixedLevelRangeIterator min_level_gen(kLevels.data(), kLevels.size(),
                                              10.0, Inf);
  EXPECT_THAT(CollectRange(min_level_gen.range(10.0, 25.0)),
              ElementsAre(Pair(0, 10.0), Pair(1, 20.0)));

  // 3. max within 1e-6 below 30.0 is fudged past 30.0, pulling 30.0 in.
  EXPECT_THAT(CollectRange(fudge_gen.range(15.0, 30.0 - 5e-7)),
              ElementsAre(Pair(1, 20.0), Pair(2, 30.0)));

  // 4. min == max directly on a level boundary: fudged when level != minLevel,
  //    preserved on its slot when level == minLevel.
  const auto eq_fudged = fudge_gen.range(10.0, 10.0);
  EXPECT_THAT(CollectRange(eq_fudged), IsEmpty());
  EXPECT_EQ(1, (*eq_fudged.begin()).first);
  EXPECT_DOUBLE_EQ(20.0, (*eq_fudged.begin()).second);

  const auto eq_min_level = min_level_gen.range(10.0, 10.0);
  EXPECT_THAT(CollectRange(eq_min_level), IsEmpty());
  EXPECT_EQ(0, (*eq_min_level.begin()).first);
  EXPECT_DOUBLE_EQ(10.0, (*eq_min_level.begin()).second);
}

TEST(LevelGeneratorTest, IntervalLevelBasicNegativeOffsetAndReversed) {
  const IntervalLevelRangeIterator gen(/*offset=*/5.0, /*interval=*/10.0,
                                       /*minLevel=*/-Inf);
  EXPECT_EQ(-Inf, gen.minLevel());
  EXPECT_DOUBLE_EQ(-15.0, gen.level(-2));
  EXPECT_DOUBLE_EQ(5.0, gen.level(0));
  EXPECT_DOUBLE_EQ(25.0, gen.level(2));

  EXPECT_THAT(CollectRange(gen.range(-20.0, 20.0)),
              ElementsAre(Pair(-2, -15.0), Pair(-1, -5.0), Pair(0, 5.0),
                          Pair(1, 15.0)));
  EXPECT_THAT(CollectRange(gen.range(20.0, -20.0)),
              ElementsAre(Pair(-2, -15.0), Pair(-1, -5.0), Pair(0, 5.0),
                          Pair(1, 15.0)));

  // min == max returns empty range with iterator positioned at
  // ceil((12-5)/10)=1.
  const auto eq_range = gen.range(12.0, 12.0);
  EXPECT_THAT(CollectRange(eq_range), IsEmpty());
  EXPECT_EQ(1, (*eq_range.begin()).first);
}

TEST(LevelGeneratorTest, IntervalLevelFudgeMinAndMaxBoundaries) {
  // 1. min == level(1) = 10.0 is fudged upward when minLevel != 10.0.
  const IntervalLevelRangeIterator fudge_gen(0.0, 10.0, -Inf);
  EXPECT_THAT(CollectRange(fudge_gen.range(10.0, 25.0)),
              ElementsAre(Pair(2, 20.0)));

  // 2. When minLevel == 10.0, level 10.0 is retained.
  const IntervalLevelRangeIterator min_level_gen(0.0, 10.0, 10.0);
  EXPECT_DOUBLE_EQ(10.0, min_level_gen.minLevel());
  EXPECT_THAT(CollectRange(min_level_gen.range(10.0, 25.0)),
              ElementsAre(Pair(1, 10.0), Pair(2, 20.0)));

  // 3. max = 20.0 - 5e-7 is fudged past 20.0, advancing end index to 3.
  EXPECT_THAT(CollectRange(fudge_gen.range(5.0, 20.0 - 5e-7)),
              ElementsAre(Pair(1, 10.0), Pair(2, 20.0)));

  // 4. min == max directly on a level boundary: fudged when level != minLevel,
  //    preserved on its slot when level == minLevel.
  const auto eq_fudged = fudge_gen.range(10.0, 10.0);
  EXPECT_THAT(CollectRange(eq_fudged), IsEmpty());
  EXPECT_EQ(2, (*eq_fudged.begin()).first);

  const auto eq_min_level = min_level_gen.range(10.0, 10.0);
  EXPECT_THAT(CollectRange(eq_min_level), IsEmpty());
  EXPECT_EQ(1, (*eq_min_level.begin()).first);
}

TEST(LevelGeneratorTest, IntervalLevelTooManyLevelsAndOverflowExceptions) {
  const IntervalLevelRangeIterator unit_gen(0.0, 1.0, -Inf);

  // 1. Exactly knMAX_NUMBER_LEVELS levels (i1 = 1, i2 = 100001) succeeds.
  const auto max_ok = unit_gen.range(0.5, 100000.5);
  EXPECT_EQ(1, (*max_ok.begin()).first);
  EXPECT_EQ(knMAX_NUMBER_LEVELS + 1, (*max_ok.end()).first);

  // 2. Exceeding knMAX_NUMBER_LEVELS by 1 throws TooManyLevelsException.
  EXPECT_THROW(unit_gen.range(0.5, 100001.5), TooManyLevelsException);

  // 3. Initial df_i1 overflow / NaN / -Inf throws.
  EXPECT_THROW(unit_gen.range(1e20, 1e20 + 1.0), TooManyLevelsException);
  EXPECT_THROW(unit_gen.range(-Inf, 10.0), TooManyLevelsException);
  EXPECT_THROW(unit_gen.range(NaN, 10.0), TooManyLevelsException);

  // 4. Initial df_i2 overflow throws.
  EXPECT_THROW(unit_gen.range(0.0, 1e20), TooManyLevelsException);
  EXPECT_THROW(unit_gen.range(0.0, Inf), TooManyLevelsException);

  // 5. Post-fudge df_i1 overflow: step = 2^-23 is exact in binary FP.
  //    At min = (INT_MAX - 1) * 2^-23, initial i1 = INT_MAX - 1 fits, but
  //    fudge(min) = min + 1e-6 advances ceil(l1 / step) past INT_MAX.
  static_assert(INT_MAX == 2147483647);
  constexpr double kStep = 1.0 / (1 << 23);
  const IntervalLevelRangeIterator fine_gen(0.0, kStep, -Inf);
  const double near_max_min = static_cast<double>(INT_MAX - 1) * kStep;
  EXPECT_THROW(fine_gen.range(near_max_min, near_max_min + kStep),
               TooManyLevelsException);

  // 6. Post-fudge df_i2 overflow: max = ((INT_MAX - 1) - 0.5) * 2^-23 gives
  //    initial i2 = INT_MAX - 1, within 2^-24 < 1e-6 of level(i2), so fudge
  //    pushes floor(l2 / step) + 1 past INT_MAX.
  const double near_max_hi = (static_cast<double>(INT_MAX - 1) - 0.5) * kStep;
  const double near_max_lo = (static_cast<double>(INT_MAX - 1) - 10.0) * kStep;
  EXPECT_THROW(fine_gen.range(near_max_lo, near_max_hi),
               TooManyLevelsException);
}

TEST(LevelGeneratorTest, ExponentialLevelBasicAndLevelLookup) {
  const ExponentialLevelRangeIterator gen(/*base=*/2.0, /*minLevel=*/-Inf);
  EXPECT_EQ(-Inf, gen.minLevel());
  EXPECT_DOUBLE_EQ(0.0, gen.level(-1));
  EXPECT_DOUBLE_EQ(0.0, gen.level(0));
  EXPECT_DOUBLE_EQ(1.0, gen.level(1));
  EXPECT_DOUBLE_EQ(2.0, gen.level(2));
  EXPECT_DOUBLE_EQ(4.0, gen.level(3));
  EXPECT_DOUBLE_EQ(8.0, gen.level(4));

  // Normal and reversed bounds.
  EXPECT_THAT(CollectRange(gen.range(1.5, 9.0)),
              ElementsAre(Pair(2, 2.0), Pair(3, 4.0), Pair(4, 8.0)));
  EXPECT_THAT(CollectRange(gen.range(9.0, 1.5)),
              ElementsAre(Pair(2, 2.0), Pair(3, 4.0), Pair(4, 8.0)));

  // Lower bound < 1.0 exercises index1(plevel < 1.0) -> 1 safely when max >= 1.
  EXPECT_THAT(CollectRange(gen.range(-5.0, 4.0)),
              ElementsAre(Pair(1, 1.0), Pair(2, 2.0), Pair(3, 4.0)));

  // min == max returns empty range (both >= 1.0 and < 1.0).
  const auto eq_hi = gen.range(4.0, 4.0);
  EXPECT_THAT(CollectRange(eq_hi), IsEmpty());
  EXPECT_EQ(4, (*eq_hi.begin()).first);

  const auto eq_lo = gen.range(0.5, 0.5);
  EXPECT_THAT(CollectRange(eq_lo), IsEmpty());
  EXPECT_EQ(1, (*eq_lo.begin()).first);
}

TEST(LevelGeneratorTest, ExponentialLevelFudgeBoundaries) {
  const ExponentialLevelRangeIterator fudge_gen(2.0, -Inf);
  EXPECT_THAT(CollectRange(fudge_gen.range(2.0, 5.0)),
              ElementsAre(Pair(3, 4.0)));

  const ExponentialLevelRangeIterator min_level_gen(2.0, 2.0);
  EXPECT_DOUBLE_EQ(2.0, min_level_gen.minLevel());
  EXPECT_THAT(CollectRange(min_level_gen.range(2.0, 5.0)),
              ElementsAre(Pair(2, 2.0), Pair(3, 4.0)));

  EXPECT_THAT(CollectRange(fudge_gen.range(1.5, 4.0 - 5e-7)),
              ElementsAre(Pair(2, 2.0), Pair(3, 4.0)));
}

TEST(LevelGeneratorTest, ExponentialLevelTooManyLevelsAndOverflowExceptions) {
  // 1. Exceeds knMAX_NUMBER_LEVELS threshold.
  const ExponentialLevelRangeIterator dense_gen(1.0001, -Inf);
  EXPECT_THROW(dense_gen.range(1.0, 1e10), TooManyLevelsException);

  // 2. index1 and index2 INT_MAX overflow.
  const ExponentialLevelRangeIterator tiny_base(1.0 + 1e-12, -Inf);
  EXPECT_THROW(tiny_base.range(1e10, 1e11), TooManyLevelsException);
  EXPECT_THROW(tiny_base.range(0.5, 1e10), TooManyLevelsException);
}

TEST(LevelGeneratorTest, ExponentialLevelInvertedRangeQuirks) {
  // Inspect begin/end slot indices only; never iterate inverted ranges until
  // upstream fixes them.

  // TODO(b/595282442): ExponentialLevelRangeIterator::range(min, max) with
  // min < max < 1.0 returns an inverted [1, 0) range because index1 returns 1
  // and index2 returns 0; do not iterate until fixed upstream.
  const ExponentialLevelRangeIterator gen(2.0, -Inf);
  const auto inv_lt_one = gen.range(0.2, 0.5);
  EXPECT_EQ(1, (*inv_lt_one.begin()).first);
  EXPECT_EQ(0, (*inv_lt_one.end()).first);

  // TODO(b/595284064): ExponentialLevelRangeIterator with 0 < base < 1.0 has
  // negative base_ln_, producing an inverted [0, -1) range for values > 1.0;
  // do not iterate until fixed upstream.
  const ExponentialLevelRangeIterator frac_base(0.5, -Inf);
  const auto inv_frac = frac_base.range(2.0, 8.0);
  EXPECT_EQ(0, (*inv_frac.begin()).first);
  EXPECT_EQ(-1, (*inv_frac.end()).first);
}

}  // namespace
}  // namespace autotest2
