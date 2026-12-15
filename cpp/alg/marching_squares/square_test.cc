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
// Tests marching_squares::Square (square.h).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/marching_squares/square.h

#include "third_party/gdal/alg/marching_squares/square.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/marching_squares/point.h"
#include "third_party/gdal/alg/marching_squares/utility.h"
#include "third_party/gdal/autotest2/cpp/alg/marching_squares/marching_squares_test_util.h"

namespace autotest2 {
namespace {

using ::marching_squares::fudge;
using ::marching_squares::Inf;
using ::marching_squares::NaN;
using ::marching_squares::Point;
using ::marching_squares::Square;
using ::marching_squares::ValuedPoint;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Minimal local LevelGenerator avoiding level_generator.h (which throws
// exceptions) so square_test builds with -fno-exceptions and header modules.
class TestLevelGenerator {
 public:
  class Iterator {
   public:
    Iterator(const TestLevelGenerator& parent, int idx)
        : parent_(parent), idx_(idx) {}

    std::pair<int, double> operator*() const {
      return {idx_, parent_.level(idx_)};
    }

    bool operator!=(const Iterator& other) const { return idx_ != other.idx_; }

    const Iterator& operator++() {
      ++idx_;
      return *this;
    }

   private:
    const TestLevelGenerator& parent_;
    int idx_;
  };

  struct Range {
    Iterator b;
    Iterator e;
    Iterator begin() const { return b; }
    Iterator end() const { return e; }
  };

  TestLevelGenerator(std::vector<double> levels, double min_level,
                     double max_level)
      : levels_(std::move(levels)),
        min_level_(min_level),
        max_level_(max_level) {}

  Range range(double min, double max) const {
    if (min > max) {
      std::swap(min, max);
    }
    size_t b = 0;
    while (b < levels_.size() &&
           levels_[b] < fudge(min, min_level_, levels_[b])) {
      ++b;
    }
    if (min == max) {
      return {Iterator(*this, static_cast<int>(b)),
              Iterator(*this, static_cast<int>(b))};
    }
    size_t e = b;
    while (e < levels_.size() &&
           levels_[e] <= fudge(max, min_level_, levels_[e])) {
      ++e;
    }
    return {Iterator(*this, static_cast<int>(b)),
            Iterator(*this, static_cast<int>(e))};
  }

  double level(int idx) const {
    if (idx >= static_cast<int>(levels_.size())) {
      return max_level_;
    }
    return levels_[static_cast<size_t>(idx)];
  }

  double minLevel() const { return min_level_; }

 private:
  std::vector<double> levels_;
  double min_level_;
  double max_level_;
};

Square MakeUnitSquare(double ul, double ur, double ll, double lr,
                      uint8_t borders = Square::NO_BORDER, bool split = false) {
  return Square(ValuedPoint(0.0, 1.0, ul), ValuedPoint(1.0, 1.0, ur),
                ValuedPoint(0.0, 0.0, ll), ValuedPoint(1.0, 0.0, lr), borders,
                split);
}

TEST(SquareTest, ConstantsHaveExpectedBitValues) {
  static_assert(Square::NO_BORDER == 0);
  static_assert(Square::LEFT_BORDER == 1);
  static_assert(Square::LOWER_BORDER == 2);
  static_assert(Square::RIGHT_BORDER == 4);
  static_assert(Square::UPPER_BORDER == 8);

  static_assert(Square::ALL_LOW == 0);
  static_assert(Square::UPPER_LEFT == 1);
  static_assert(Square::LOWER_LEFT == 2);
  static_assert(Square::LOWER_RIGHT == 4);
  static_assert(Square::UPPER_RIGHT == 8);
  static_assert(Square::ALL_HIGH == 15);
  static_assert(Square::SADDLE_NW == 5);
  static_assert(Square::SADDLE_NE == 10);
  SUCCEED();
}

TEST(SquareTest, SegmentsContainerConstructors) {
  const Square::Segment s1(Point(0.0, 1.0), Point(2.0, 3.0));
  const Square::Segment s2(Point(4.0, 5.0), Point(6.0, 7.0));
  const Square::Segment s3(Point(8.0, 9.0), Point(10.0, 11.0));

  const Square::Segments empty;
  EXPECT_EQ(0u, empty.size());

  const Square::Segments one(s1);
  EXPECT_EQ(1u, one.size());
  EXPECT_EQ(s1, one[0]);

  const Square::Segments two(s1, s2);
  EXPECT_EQ(2u, two.size());
  EXPECT_EQ(s1, two[0]);
  EXPECT_EQ(s2, two[1]);

  const Square::Segments three(s1, s2, s3);
  EXPECT_EQ(3u, three.size());
  EXPECT_EQ(s1, three[0]);
  EXPECT_EQ(s2, three[1]);
  EXPECT_EQ(s3, three[2]);
}

TEST(SquareTest, ConstructorMinMaxAndNanCount) {
  const Square full = MakeUnitSquare(2.0, 8.0, -3.0, 5.0, Square::LEFT_BORDER,
                                     /*split=*/false);
  EXPECT_EQ(0, full.nanCount);
  // TODO(b/595284069): square.h declares static const uint8_t bit flags without
  // constexpr or out-of-line definitions; remove uint8_t{...} prvalue casts
  // once fixed upstream.
  EXPECT_EQ(uint8_t{Square::LEFT_BORDER}, full.borders);
  EXPECT_FALSE(full.split);
  EXPECT_DOUBLE_EQ(-3.0, full.minValue());
  EXPECT_DOUBLE_EQ(8.0, full.maxValue());

  EXPECT_EQ(1, MakeUnitSquare(NaN, 1.0, 2.0, 3.0).nanCount);
  EXPECT_EQ(2, MakeUnitSquare(NaN, NaN, 2.0, 3.0).nanCount);
  EXPECT_EQ(3, MakeUnitSquare(NaN, NaN, NaN, 3.0).nanCount);
  EXPECT_EQ(4, MakeUnitSquare(NaN, NaN, NaN, NaN).nanCount);
}

TEST(SquareTest, BorderSegmentReturnsOrientedEdges) {
  const Square sq = MakeUnitSquare(1.0, 2.0, 3.0, 4.0);

  const auto left = sq.segment(Square::LEFT_BORDER);
  EXPECT_DOUBLE_EQ(0.0, left.first.x);
  EXPECT_DOUBLE_EQ(1.0, left.first.y);
  EXPECT_DOUBLE_EQ(1.0, left.first.value);
  EXPECT_DOUBLE_EQ(0.0, left.second.x);
  EXPECT_DOUBLE_EQ(0.0, left.second.y);
  EXPECT_DOUBLE_EQ(3.0, left.second.value);

  const auto lower = sq.segment(Square::LOWER_BORDER);
  EXPECT_DOUBLE_EQ(0.0, lower.first.x);
  EXPECT_DOUBLE_EQ(0.0, lower.first.y);
  EXPECT_DOUBLE_EQ(3.0, lower.first.value);
  EXPECT_DOUBLE_EQ(1.0, lower.second.x);
  EXPECT_DOUBLE_EQ(0.0, lower.second.y);
  EXPECT_DOUBLE_EQ(4.0, lower.second.value);

  const auto right = sq.segment(Square::RIGHT_BORDER);
  EXPECT_DOUBLE_EQ(1.0, right.first.x);
  EXPECT_DOUBLE_EQ(0.0, right.first.y);
  EXPECT_DOUBLE_EQ(4.0, right.first.value);
  EXPECT_DOUBLE_EQ(1.0, right.second.x);
  EXPECT_DOUBLE_EQ(1.0, right.second.y);
  EXPECT_DOUBLE_EQ(2.0, right.second.value);

  const auto upper = sq.segment(Square::UPPER_BORDER);
  EXPECT_DOUBLE_EQ(1.0, upper.first.x);
  EXPECT_DOUBLE_EQ(1.0, upper.first.y);
  EXPECT_DOUBLE_EQ(2.0, upper.first.value);
  EXPECT_DOUBLE_EQ(0.0, upper.second.x);
  EXPECT_DOUBLE_EQ(1.0, upper.second.y);
  EXPECT_DOUBLE_EQ(1.0, upper.second.value);
}

TEST(SquareTest, SubSquareSplittingWithNaNCorners) {
  // 1. All-valid square: averages midpoints and sets split = true, NO_BORDER.
  const Square all_valid = MakeUnitSquare(0.0, 4.0, 8.0, 12.0);
  const Square ul_full = all_valid.upperLeftSquare();
  EXPECT_TRUE(ul_full.split);
  EXPECT_EQ(uint8_t{Square::NO_BORDER}, ul_full.borders);
  EXPECT_DOUBLE_EQ(0.0, ul_full.upperLeft.x);
  EXPECT_DOUBLE_EQ(1.0, ul_full.upperLeft.y);
  EXPECT_DOUBLE_EQ(0.0, ul_full.upperLeft.value);
  EXPECT_DOUBLE_EQ(0.5, ul_full.upperRight.x);
  EXPECT_DOUBLE_EQ(1.0, ul_full.upperRight.y);
  EXPECT_DOUBLE_EQ(2.0, ul_full.upperRight.value);
  EXPECT_DOUBLE_EQ(0.0, ul_full.lowerLeft.x);
  EXPECT_DOUBLE_EQ(0.5, ul_full.lowerLeft.y);
  EXPECT_DOUBLE_EQ(4.0, ul_full.lowerLeft.value);
  EXPECT_DOUBLE_EQ(0.5, ul_full.lowerRight.x);
  EXPECT_DOUBLE_EQ(0.5, ul_full.lowerRight.y);
  EXPECT_DOUBLE_EQ(6.0, ul_full.lowerRight.value);

  // 2. Single NaN in each of the 4 corners checks edge fallback & border flags.
  const Square ur_nan = MakeUnitSquare(10.0, NaN, 20.0, 30.0);
  const Square ul_from_ur_nan = ur_nan.upperLeftSquare();
  EXPECT_EQ(uint8_t{Square::RIGHT_BORDER}, ul_from_ur_nan.borders);
  EXPECT_DOUBLE_EQ(10.0, ul_from_ur_nan.upperRight.value);
  EXPECT_DOUBLE_EQ(15.0, ul_from_ur_nan.lowerLeft.value);
  EXPECT_DOUBLE_EQ(20.0, ul_from_ur_nan.lowerRight.value);

  const Square lr_from_ur_nan = ur_nan.lowerRightSquare();
  EXPECT_EQ(uint8_t{Square::UPPER_BORDER}, lr_from_ur_nan.borders);
  EXPECT_DOUBLE_EQ(30.0, lr_from_ur_nan.upperRight.value);

  const Square ul_nan = MakeUnitSquare(NaN, 10.0, 20.0, 30.0);
  EXPECT_EQ(uint8_t{Square::UPPER_BORDER}, ul_nan.lowerLeftSquare().borders);
  EXPECT_DOUBLE_EQ(20.0, ul_nan.lowerLeftSquare().upperLeft.value);
  EXPECT_EQ(uint8_t{Square::LEFT_BORDER}, ul_nan.upperRightSquare().borders);
  EXPECT_DOUBLE_EQ(10.0, ul_nan.upperRightSquare().upperLeft.value);

  const Square ll_nan = MakeUnitSquare(10.0, 20.0, NaN, 30.0);
  EXPECT_EQ(uint8_t{Square::LOWER_BORDER}, ll_nan.upperLeftSquare().borders);
  EXPECT_DOUBLE_EQ(10.0, ll_nan.upperLeftSquare().lowerLeft.value);
  EXPECT_EQ(uint8_t{Square::LEFT_BORDER}, ll_nan.lowerRightSquare().borders);
  EXPECT_DOUBLE_EQ(30.0, ll_nan.lowerRightSquare().lowerLeft.value);

  const Square lr_nan = MakeUnitSquare(10.0, 20.0, 30.0, NaN);
  EXPECT_EQ(uint8_t{Square::RIGHT_BORDER}, lr_nan.lowerLeftSquare().borders);
  EXPECT_DOUBLE_EQ(30.0, lr_nan.lowerLeftSquare().lowerRight.value);
  EXPECT_EQ(uint8_t{Square::LOWER_BORDER}, lr_nan.upperRightSquare().borders);
  EXPECT_DOUBLE_EQ(20.0, lr_nan.upperRightSquare().lowerRight.value);

  // 3. Three NaNs: surviving corner sub-square gets two borders & uniform
  // value.
  const Square only_ul = MakeUnitSquare(42.0, NaN, NaN, NaN);
  const Square only_ul_sub = only_ul.upperLeftSquare();
  EXPECT_EQ(Square::RIGHT_BORDER | Square::LOWER_BORDER, only_ul_sub.borders);
  EXPECT_DOUBLE_EQ(42.0, only_ul_sub.upperLeft.value);
  EXPECT_DOUBLE_EQ(42.0, only_ul_sub.upperRight.value);
  EXPECT_DOUBLE_EQ(42.0, only_ul_sub.lowerLeft.value);
  EXPECT_DOUBLE_EQ(42.0, only_ul_sub.lowerRight.value);
}

struct MarchingCaseParam {
  std::string_view name;
  uint8_t mask;
  std::vector<std::pair<Point, Point>> expected;
};

class MarchingCaseTest : public ::testing::TestWithParam<MarchingCaseParam> {};

TEST_P(MarchingCaseTest, ProducesExpectedOrientedSegments) {
  const MarchingCaseParam& tc = GetParam();
  constexpr double kLow = 0.0;
  constexpr double kHigh = 10.0;
  const Square sq =
      MakeUnitSquare((tc.mask & Square::UPPER_LEFT) ? kHigh : kLow,
                     (tc.mask & Square::UPPER_RIGHT) ? kHigh : kLow,
                     (tc.mask & Square::LOWER_LEFT) ? kHigh : kLow,
                     (tc.mask & Square::LOWER_RIGHT) ? kHigh : kLow);

  // With level=5.0 and minLevel=-Inf on [0, 10], need_split=true splits at the
  // midpoint 5.0, which fudge() shifts by 1e-6, shifting the coordinate by
  // 1e-7.
  const Square::Segments segs = sq.segments(/*level=*/5.0, /*minLevel=*/-Inf);
  ASSERT_EQ(tc.expected.size(), segs.size());
  for (size_t i = 0; i < tc.expected.size(); ++i) {
    EXPECT_THAT(segs[i].first,
                PointNear(tc.expected[i].first.x, tc.expected[i].first.y, 1e-6))
        << "segment " << i << " start";
    EXPECT_THAT(segs[i].second, PointNear(tc.expected[i].second.x,
                                          tc.expected[i].second.y, 1e-6))
        << "segment " << i << " end";
  }
}

INSTANTIATE_TEST_SUITE_P(
    AllSixteenCases, MarchingCaseTest,
    ::testing::Values(
        MarchingCaseParam{"AllLow", Square::ALL_LOW, {}},
        MarchingCaseParam{"UpperLeft",
                          Square::UPPER_LEFT,
                          {{Point(0.5, 1.0), Point(0.0, 0.5)}}},
        MarchingCaseParam{"LowerLeft",
                          Square::LOWER_LEFT,
                          {{Point(0.0, 0.5), Point(0.5, 0.0)}}},
        MarchingCaseParam{"LeftEdgeHigh",
                          Square::UPPER_LEFT | Square::LOWER_LEFT,
                          {{Point(0.5, 1.0), Point(0.5, 0.0)}}},
        MarchingCaseParam{"LowerRight",
                          Square::LOWER_RIGHT,
                          {{Point(0.5, 0.0), Point(1.0, 0.5)}}},
        // Upstream intentionally emits identical segments for SADDLE_NW and
        // SADDLE_NE (square.h:263-274) to prevent cross-level crossings.
        MarchingCaseParam{"SaddleNW",
                          Square::SADDLE_NW,
                          {{Point(0.0, 0.5), Point(0.5, 0.0)},
                           {Point(1.0, 0.5), Point(0.5, 1.0)}}},
        MarchingCaseParam{"BottomEdgeHigh",
                          Square::LOWER_LEFT | Square::LOWER_RIGHT,
                          {{Point(0.0, 0.5), Point(1.0, 0.5)}}},
        MarchingCaseParam{"NotUpperRight",
                          Square::ALL_HIGH & ~Square::UPPER_RIGHT,
                          {{Point(0.5, 1.0), Point(1.0, 0.5)}}},
        MarchingCaseParam{"UpperRight",
                          Square::UPPER_RIGHT,
                          {{Point(1.0, 0.5), Point(0.5, 1.0)}}},
        MarchingCaseParam{"TopEdgeHigh",
                          Square::UPPER_RIGHT | Square::UPPER_LEFT,
                          {{Point(1.0, 0.5), Point(0.0, 0.5)}}},
        MarchingCaseParam{"SaddleNE",
                          Square::SADDLE_NE,
                          {{Point(0.0, 0.5), Point(0.5, 0.0)},
                           {Point(1.0, 0.5), Point(0.5, 1.0)}}},
        MarchingCaseParam{"NotLowerRight",
                          Square::ALL_HIGH & ~Square::LOWER_RIGHT,
                          {{Point(1.0, 0.5), Point(0.5, 0.0)}}},
        MarchingCaseParam{"RightEdgeHigh",
                          Square::LOWER_RIGHT | Square::UPPER_RIGHT,
                          {{Point(0.5, 0.0), Point(0.5, 1.0)}}},
        MarchingCaseParam{"NotLowerLeft",
                          Square::ALL_HIGH & ~Square::LOWER_LEFT,
                          {{Point(0.5, 0.0), Point(0.0, 0.5)}}},
        MarchingCaseParam{"NotUpperLeft",
                          Square::ALL_HIGH & ~Square::UPPER_LEFT,
                          {{Point(0.0, 0.5), Point(0.5, 1.0)}}},
        MarchingCaseParam{"AllHigh", Square::ALL_HIGH, {}}),
    [](const ::testing::TestParamInfo<MarchingCaseParam>& info) {
      return std::string(info.param.name);
    });

TEST(SquareTest, InterpolationNonLinearAndSplitConsistency) {
  // Non-split square: UL=10, UR=0, LL=0, LR=10.
  // Level 2.5 falls in the [0, 5] half; level 7.5 falls in the [5, 10] half.
  const Square non_split = MakeUnitSquare(10.0, 0.0, 0.0, 10.0);

  const Square::Segments segs_low = non_split.segments(2.5, -Inf);
  ASSERT_EQ(2u, segs_low.size());
  // Left edge goes LL(0,0)=0 -> UL(0,1)=10; midpoint is 5 -> level 2.5 at
  // y=0.25.
  EXPECT_THAT(segs_low[0].first, PointNear(0.0, 0.25));
  // Lower edge goes LL(0,0)=0 -> LR(1,0)=10; level 2.5 at x=0.25.
  EXPECT_THAT(segs_low[0].second, PointNear(0.25, 0.0));
  // Right edge goes LR(1,0)=10 -> UR(1,1)=0; level 2.5 at y=0.75.
  EXPECT_THAT(segs_low[1].first, PointNear(1.0, 0.75));
  // Upper edge goes UL(0,1)=10 -> UR(1,1)=0; level 2.5 at x=0.75.
  EXPECT_THAT(segs_low[1].second, PointNear(0.75, 1.0));

  const Square::Segments segs_high = non_split.segments(7.5, -Inf);
  ASSERT_EQ(2u, segs_high.size());
  EXPECT_THAT(segs_high[0].first, PointNear(0.0, 0.75));
  EXPECT_THAT(segs_high[0].second, PointNear(0.75, 0.0));
  EXPECT_THAT(segs_high[1].first, PointNear(1.0, 0.25));
  EXPECT_THAT(segs_high[1].second, PointNear(0.25, 1.0));

  // Verify shared-edge bit-for-bit equality between non-split square and a
  // NaN-split sub-square sharing the lower edge (LOWER_BORDER -> UPPER_BORDER).
  const Square with_top_nan = MakeUnitSquare(NaN, NaN, 0.0, 10.0);
  const Square sub_ll = with_top_nan.lowerLeftSquare();
  const Square::Segments sub_segs = sub_ll.segments(2.5, -Inf);
  ASSERT_EQ(1u, sub_segs.size());
  EXPECT_DOUBLE_EQ(segs_low[0].second.x, sub_segs[0].first.x);
  EXPECT_DOUBLE_EQ(segs_low[0].second.y, sub_segs[0].first.y);
}

TEST(SquareTest, FudgeBoundaryAtCornerValue) {
  const Square sq = MakeUnitSquare(10.0, 0.0, 0.0, 0.0);

  // When level != minLevel, UL==10.0 is fudged to 10.0+1e-6 > 10.0 ->
  // UPPER_LEFT corner near (0, 1).
  const Square::Segments segs = sq.segments(10.0, -Inf);
  ASSERT_EQ(1u, segs.size());
  EXPECT_THAT(segs[0].first, PointNear(0.0, 1.0, 1e-6));
  EXPECT_THAT(segs[0].second, PointNear(0.0, 1.0, 1e-6));

  // When level == minLevel, UL==10.0 is not fudged (10.0 < 10.0 false) ->
  // ALL_LOW.
  EXPECT_EQ(0u, sq.segments(10.0, 10.0).size());
}

TEST(SquareTest, ProcessAllNaNEmitsNothing) {
  const Square all_nan = MakeUnitSquare(NaN, NaN, NaN, NaN);
  const TestLevelGenerator gen({5.0}, -Inf, Inf);
  RecordingSegmentWriter writer(/*poly=*/true);

  all_nan.process(gen, writer);
  EXPECT_THAT(writer.segments, IsEmpty());
}

TEST(SquareTest, ProcessPartialNaNSplitsRecursively) {
  // Single valid corner (UL=10) and 3 NaNs: splits to upperLeftSquare with
  // RIGHT_BORDER | LOWER_BORDER and uniform value 10.0.
  const Square one_valid = MakeUnitSquare(10.0, NaN, NaN, NaN);
  const TestLevelGenerator gen({5.0, 15.0}, -Inf, Inf);
  RecordingSegmentWriter writer(/*poly=*/true);

  one_valid.process(gen, writer);
  // Both RIGHT_BORDER and LOWER_BORDER sit at value 10.0 -> levelIdx 1 (15.0).
  EXPECT_THAT(
      writer.segments,
      ElementsAre(SegmentNear(1, 0.5, 0.5, 0.5, 1.0, /*is_border=*/true),
                  SegmentNear(1, 0.0, 0.5, 0.5, 0.5, /*is_border=*/true)));

  // Three valid corners (UL=NaN, UR=10, LL=10, LR=10) exercise the remaining
  // upperRightSquare, lowerLeftSquare, and lowerRightSquare branches.
  const Square ul_nan = MakeUnitSquare(NaN, 10.0, 10.0, 10.0);
  RecordingSegmentWriter writer_three(/*poly=*/true);
  ul_nan.process(gen, writer_three);
  EXPECT_THAT(
      writer_three.segments,
      ElementsAre(SegmentNear(1, 0.5, 1.0, 0.5, 0.5, /*is_border=*/true),
                  SegmentNear(1, 0.5, 0.5, 0.0, 0.5, /*is_border=*/true)));
}

TEST(SquareTest, ProcessNonPolygonizeIgnoresBordersAndEmitsSingleLevel) {
  const Square sq = MakeUnitSquare(10.0, 0.0, 0.0, 0.0,
                                   Square::UPPER_BORDER | Square::LEFT_BORDER);
  const TestLevelGenerator gen({5.0, 15.0}, -Inf, Inf);
  RecordingSegmentWriter writer(/*poly=*/false);

  sq.process(gen, writer);
  EXPECT_THAT(writer.segments,
              ElementsAre(SegmentNear(0, 0.5, 1.0, 0.0, 0.5,
                                      /*is_border=*/false, 1e-6)));
}

TEST(SquareTest, ProcessPolygonizeDuplicatesContourToNextLevel) {
  const Square sq = MakeUnitSquare(10.0, 0.0, 0.0, 0.0, Square::NO_BORDER);
  const TestLevelGenerator gen({5.0, 15.0}, -Inf, Inf);
  RecordingSegmentWriter writer(/*poly=*/true);

  sq.process(gen, writer);
  EXPECT_THAT(
      writer.segments,
      ElementsAre(
          SegmentNear(0, 0.5, 1.0, 0.0, 0.5, /*is_border=*/false, 1e-6),
          SegmentNear(1, 0.5, 1.0, 0.0, 0.5, /*is_border=*/false, 1e-6)));
}

TEST(SquareTest, ProcessPolygonizeAllBordersAscendingDescendingAndMultiLevel) {
  const TestLevelGenerator gen({5.0, 15.0}, -Inf, Inf);

  // 1. Flat square at 10.0 with all 4 borders: no intermediate crossings, emits
  //    one trailing border segment per edge in UPPER, LEFT, RIGHT, LOWER order.
  {
    const Square flat =
        MakeUnitSquare(10.0, 10.0, 10.0, 10.0,
                       Square::UPPER_BORDER | Square::LEFT_BORDER |
                           Square::RIGHT_BORDER | Square::LOWER_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    flat.process(gen, writer);
    EXPECT_THAT(
        writer.segments,
        ElementsAre(SegmentNear(1, 1.0, 1.0, 0.0, 1.0, /*is_border=*/true),
                    SegmentNear(1, 0.0, 1.0, 0.0, 0.0, /*is_border=*/true),
                    SegmentNear(1, 1.0, 0.0, 1.0, 1.0, /*is_border=*/true),
                    SegmentNear(1, 0.0, 0.0, 1.0, 0.0, /*is_border=*/true)));
  }

  // 2. UPPER_BORDER descending (s.first.value > s.second.value) -> reverse ==
  //    true. UPPER_BORDER segment is (UR=20 -> UL=0): crosses levels 5
  //    (x=0.25) and 15 (x=0.75); reversed segments remain oriented from x=1
  //    toward x=0, followed by UPPER_RIGHT interior contours at both levels.
  {
    const Square desc_ul =
        MakeUnitSquare(0.0, 20.0, 0.0, 0.0, Square::UPPER_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    desc_ul.process(gen, writer);
    EXPECT_THAT(
        writer.segments,
        ElementsAre(SegmentNear(0, 0.25, 1.0, 0.0, 1.0, /*is_border=*/true),
                    SegmentNear(1, 0.75, 1.0, 0.25, 1.0, /*is_border=*/true),
                    SegmentNear(2, 1.0, 1.0, 0.75, 1.0, /*is_border=*/true),
                    SegmentNear(0, 1.0, 0.25, 0.25, 1.0, /*is_border=*/false),
                    SegmentNear(1, 1.0, 0.25, 0.25, 1.0, /*is_border=*/false),
                    SegmentNear(1, 1.0, 0.75, 0.75, 1.0, /*is_border=*/false),
                    SegmentNear(2, 1.0, 0.75, 0.75, 1.0, /*is_border=*/false)));
  }

  // 3. UPPER_BORDER ascending (UR=0 -> UL=20) -> reverse == false.
  {
    const Square asc_upper =
        MakeUnitSquare(20.0, 0.0, 20.0, 0.0, Square::UPPER_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    asc_upper.process(gen, writer);
    EXPECT_THAT(
        writer.segments,
        ElementsAre(SegmentNear(0, 1.0, 1.0, 0.75, 1.0, /*is_border=*/true),
                    SegmentNear(1, 0.75, 1.0, 0.25, 1.0, /*is_border=*/true),
                    SegmentNear(2, 0.25, 1.0, 0.0, 1.0, /*is_border=*/true),
                    // Plus the two interior contours duplicated to level+1:
                    SegmentNear(0, 0.75, 1.0, 0.75, 0.0, /*is_border=*/false),
                    SegmentNear(1, 0.75, 1.0, 0.75, 0.0, /*is_border=*/false),
                    SegmentNear(1, 0.25, 1.0, 0.25, 0.0, /*is_border=*/false),
                    SegmentNear(2, 0.25, 1.0, 0.25, 0.0, /*is_border=*/false)));
  }

  // 4. LEFT_BORDER descending (UL=20 -> LL=0) -> reverse == true.
  //    UPPER_LEFT | UPPER_RIGHT interior contours run RIGHT_BORDER ->
  //    LEFT_BORDER.
  {
    const Square desc_left =
        MakeUnitSquare(20.0, 20.0, 0.0, 0.0, Square::LEFT_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    desc_left.process(gen, writer);
    EXPECT_THAT(
        writer.segments,
        ElementsAre(SegmentNear(0, 0.0, 0.25, 0.0, 0.0, /*is_border=*/true),
                    SegmentNear(1, 0.0, 0.75, 0.0, 0.25, /*is_border=*/true),
                    SegmentNear(2, 0.0, 1.0, 0.0, 0.75, /*is_border=*/true),
                    SegmentNear(0, 1.0, 0.25, 0.0, 0.25, /*is_border=*/false),
                    SegmentNear(1, 1.0, 0.25, 0.0, 0.25, /*is_border=*/false),
                    SegmentNear(1, 1.0, 0.75, 0.0, 0.75, /*is_border=*/false),
                    SegmentNear(2, 1.0, 0.75, 0.0, 0.75, /*is_border=*/false)));
  }

  // 5. LOWER_BORDER descending (LL=20 -> LR=0) -> reverse == false (swaps
  //    endpoints to go from LR(1,0)=0 to LL(0,0)=20).
  {
    const Square desc_lower =
        MakeUnitSquare(20.0, 0.0, 20.0, 0.0, Square::LOWER_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    desc_lower.process(gen, writer);
    EXPECT_THAT(
        writer.segments,
        ElementsAre(SegmentNear(0, 1.0, 0.0, 0.75, 0.0, /*is_border=*/true),
                    SegmentNear(1, 0.75, 0.0, 0.25, 0.0, /*is_border=*/true),
                    SegmentNear(2, 0.25, 0.0, 0.0, 0.0, /*is_border=*/true),
                    SegmentNear(0, 0.75, 1.0, 0.75, 0.0, /*is_border=*/false),
                    SegmentNear(1, 0.75, 1.0, 0.75, 0.0, /*is_border=*/false),
                    SegmentNear(1, 0.25, 1.0, 0.25, 0.0, /*is_border=*/false),
                    SegmentNear(2, 0.25, 1.0, 0.25, 0.0, /*is_border=*/false)));
  }

  // 6. RIGHT_BORDER descending (LR=20 -> UR=0) -> reverse == false (swaps
  //    endpoints to go from UR(1,1)=0 to LR(1,0)=20).
  {
    const Square desc_right =
        MakeUnitSquare(0.0, 0.0, 20.0, 20.0, Square::RIGHT_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    desc_right.process(gen, writer);
    EXPECT_THAT(
        writer.segments,
        ElementsAre(SegmentNear(0, 1.0, 1.0, 1.0, 0.75, /*is_border=*/true),
                    SegmentNear(1, 1.0, 0.75, 1.0, 0.25, /*is_border=*/true),
                    SegmentNear(2, 1.0, 0.25, 1.0, 0.0, /*is_border=*/true),
                    SegmentNear(0, 0.0, 0.75, 1.0, 0.75, /*is_border=*/false),
                    SegmentNear(1, 0.0, 0.75, 1.0, 0.75, /*is_border=*/false),
                    SegmentNear(1, 0.0, 0.25, 1.0, 0.25, /*is_border=*/false),
                    SegmentNear(2, 0.0, 0.25, 1.0, 0.25, /*is_border=*/false)));
  }
}

TEST(SquareTest, ProcessPolygonizeBordersAtMinLevel) {
  const TestLevelGenerator gen({5.0, 15.0}, /*min_level=*/5.0, Inf);

  // 1. Flat square sitting exactly at minLevel (5.0) lands in slot 0 instead
  //    of being fudged past 5.0 into slot 1.
  {
    const Square flat_min =
        MakeUnitSquare(5.0, 5.0, 5.0, 5.0, Square::UPPER_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    flat_min.process(gen, writer);
    EXPECT_THAT(writer.segments, ElementsAre(SegmentNear(0, 1.0, 1.0, 0.0, 1.0,
                                                         /*is_border=*/true)));
  }

  // 2. Border edge rising from minLevel (UR=5.0 -> UL=10.0) includes level
  //    5.0 (emits zero-length border at (1,1) in slot 0 and trailing border
  //    (1,1)->(0,1) in slot 1) plus interior contour duplicated to slot 1.
  {
    const Square rising_from_min =
        MakeUnitSquare(10.0, 5.0, 10.0, 5.0, Square::UPPER_BORDER);
    RecordingSegmentWriter writer(/*poly=*/true);
    rising_from_min.process(gen, writer);
    EXPECT_THAT(
        writer.segments,
        ElementsAre(SegmentNear(0, 1.0, 1.0, 1.0, 1.0, /*is_border=*/true),
                    SegmentNear(1, 1.0, 1.0, 0.0, 1.0, /*is_border=*/true),
                    SegmentNear(0, 1.0, 1.0, 1.0, 0.0, /*is_border=*/false),
                    SegmentNear(1, 1.0, 1.0, 1.0, 0.0, /*is_border=*/false)));
  }
}

}  // namespace
}  // namespace autotest2
