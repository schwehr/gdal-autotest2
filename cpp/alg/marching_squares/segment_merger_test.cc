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
// Tests marching_squares::SegmentMerger (segment_merger.h).
//
// Build Note:
//   - google3 builds //third_party/gdal with -DWITHOUT_CPLDEBUG, so this target
//     defines -DWITHOUT_CPLDEBUG for SegmentMerger's debug() calls.
//   - segment_merger.h uses std::vector<int> without #include <vector>, so
//     <vector> is explicitly included before segment_merger.h.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/marching_squares/segment_merger.h

#include <cstddef>
#include <type_traits>
#include <utility>
// clang-format off
#include <vector>  // IWYU pragma: keep (segment_merger.h omits <vector>)
#include "third_party/gdal/alg/marching_squares/segment_merger.h"
// clang-format on

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/marching_squares/point.h"
#include "third_party/gdal/autotest2/cpp/alg/marching_squares/marching_squares_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/port/cpl_error.h"

namespace autotest2 {
namespace {

using ::marching_squares::Point;
using ::marching_squares::SegmentMerger;
using ::testing::AllOf;
using ::testing::DoubleEq;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

class FixedLevelMap {
 public:
  explicit FixedLevelMap(std::vector<double> levels)
      : levels_(std::move(levels)) {}

  double level(int idx) const { return levels_.at(static_cast<size_t>(idx)); }

 private:
  std::vector<double> levels_;
};

TEST(SegmentMergerTest, NonCopyableAndPolygonizeFlag) {
  using MergerT = SegmentMerger<RecordingLineWriter, FixedLevelMap>;
  static_assert(!std::is_copy_constructible_v<MergerT>);
  static_assert(!std::is_copy_assignable_v<MergerT>);

  RecordingLineWriter writer;
  const FixedLevelMap levels({10.0});
  const MergerT m_false(writer, levels, /*polygonize_=*/false);
  const MergerT m_true(writer, levels, /*polygonize_=*/true);
  EXPECT_FALSE(m_false.polygonize);
  EXPECT_TRUE(m_true.polygonize);
}

TEST(SegmentMergerTest, DegenerateSegmentIgnored) {
  RecordingLineWriter writer;
  const FixedLevelMap levels({10.0});
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/false);
    merger.addSegment(0, Point(1.0, 2.0), Point(1.0, 2.0));
  }
  EXPECT_THAT(writer.lines, IsEmpty());
}

TEST(SegmentMergerTest, SingleLineAttachmentAllFourOrientations) {
  const FixedLevelMap levels({10.0, 20.0, 30.0, 40.0});
  RecordingLineWriter writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/false);

    // 1. it->ls.back() == start -> appends end.
    merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
    merger.addSegment(0, Point(1.0, 0.0), Point(2.0, 0.0));

    // 2. it->ls.back() == end -> appends start.
    merger.addSegment(1, Point(0.0, 1.0), Point(1.0, 1.0));
    merger.addSegment(1, Point(2.0, 1.0), Point(1.0, 1.0));

    // 3. it->ls.front() == end -> prepends start.
    merger.addSegment(2, Point(1.0, 2.0), Point(2.0, 2.0));
    merger.addSegment(2, Point(0.0, 2.0), Point(1.0, 2.0));

    // 4. it->ls.front() == start -> prepends end.
    merger.addSegment(3, Point(1.0, 3.0), Point(2.0, 3.0));
    merger.addSegment(3, Point(1.0, 3.0), Point(0.0, 3.0));
  }

  ASSERT_EQ(4u, writer.lines.size());
  EXPECT_DOUBLE_EQ(10.0, writer.lines[0].level);
  EXPECT_FALSE(writer.lines[0].closed);
  EXPECT_THAT(writer.lines[0].points,
              ElementsAre(Point(0.0, 0.0), Point(1.0, 0.0), Point(2.0, 0.0)));

  EXPECT_DOUBLE_EQ(20.0, writer.lines[1].level);
  EXPECT_FALSE(writer.lines[1].closed);
  EXPECT_THAT(writer.lines[1].points,
              ElementsAre(Point(0.0, 1.0), Point(1.0, 1.0), Point(2.0, 1.0)));

  EXPECT_DOUBLE_EQ(30.0, writer.lines[2].level);
  EXPECT_FALSE(writer.lines[2].closed);
  EXPECT_THAT(writer.lines[2].points,
              ElementsAre(Point(0.0, 2.0), Point(1.0, 2.0), Point(2.0, 2.0)));

  EXPECT_DOUBLE_EQ(40.0, writer.lines[3].level);
  EXPECT_FALSE(writer.lines[3].closed);
  EXPECT_THAT(writer.lines[3].points,
              ElementsAre(Point(0.0, 3.0), Point(1.0, 3.0), Point(2.0, 3.0)));
}

TEST(SegmentMergerTest, DifferentLevelsDoNotMergeTouchingEndpoints) {
  const FixedLevelMap levels({10.0, 20.0});
  RecordingLineWriter writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/false);
    merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
    merger.addSegment(1, Point(1.0, 0.0), Point(2.0, 0.0));
  }

  ASSERT_EQ(2u, writer.lines.size());
  EXPECT_DOUBLE_EQ(10.0, writer.lines[0].level);
  EXPECT_FALSE(writer.lines[0].closed);
  EXPECT_THAT(writer.lines[0].points,
              ElementsAre(Point(0.0, 0.0), Point(1.0, 0.0)));
  EXPECT_DOUBLE_EQ(20.0, writer.lines[1].level);
  EXPECT_FALSE(writer.lines[1].closed);
  EXPECT_THAT(writer.lines[1].points,
              ElementsAre(Point(1.0, 0.0), Point(2.0, 0.0)));
}

TEST(SegmentMergerTest, TwoLineMergeAllFourOrientations) {
  const FixedLevelMap levels({1.0, 2.0, 3.0, 4.0});
  RecordingLineWriter writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/false);

    // 1. it->back == other->front: L1=(0,0)->(1,0), L2=(2,0)->(3,0),
    //    bridge (1,0)->(2,0) attaches to L1.back then splices L2.
    merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
    merger.addSegment(0, Point(2.0, 0.0), Point(3.0, 0.0));
    merger.addSegment(0, Point(1.0, 0.0), Point(2.0, 0.0));

    // 2. other->back == it->front: L1=(2,1)->(3,1), L2=(0,1)->(1,1),
    //    bridge (1,1)->(2,1) attaches to L1.front (L1 becomes 1->2->3),
    //    then splices behind L2.
    merger.addSegment(1, Point(2.0, 1.0), Point(3.0, 1.0));
    merger.addSegment(1, Point(0.0, 1.0), Point(1.0, 1.0));
    merger.addSegment(1, Point(1.0, 1.0), Point(2.0, 1.0));

    // 3. it->back == other->back: L1=(0,2)->(1,2), L2=(3,2)->(2,2),
    //    bridge (1,2)->(2,2) attaches to L1.back, then reverses L2.
    merger.addSegment(2, Point(0.0, 2.0), Point(1.0, 2.0));
    merger.addSegment(2, Point(3.0, 2.0), Point(2.0, 2.0));
    merger.addSegment(2, Point(1.0, 2.0), Point(2.0, 2.0));

    // 4. it->front == other->front: L1=(2,3)->(3,3), L2=(1,3)->(0,3),
    //    bridge (1,3)->(2,3) attaches to L1.front, then prepends L2 reversed.
    merger.addSegment(3, Point(2.0, 3.0), Point(3.0, 3.0));
    merger.addSegment(3, Point(1.0, 3.0), Point(0.0, 3.0));
    merger.addSegment(3, Point(1.0, 3.0), Point(2.0, 3.0));
  }

  ASSERT_EQ(4u, writer.lines.size());
  EXPECT_DOUBLE_EQ(1.0, writer.lines[0].level);
  EXPECT_FALSE(writer.lines[0].closed);
  EXPECT_THAT(writer.lines[0].points,
              ElementsAre(Point(0.0, 0.0), Point(1.0, 0.0), Point(2.0, 0.0),
                          Point(3.0, 0.0)));
  EXPECT_DOUBLE_EQ(2.0, writer.lines[1].level);
  EXPECT_FALSE(writer.lines[1].closed);
  EXPECT_THAT(writer.lines[1].points,
              ElementsAre(Point(0.0, 1.0), Point(1.0, 1.0), Point(2.0, 1.0),
                          Point(3.0, 1.0)));
  EXPECT_DOUBLE_EQ(3.0, writer.lines[2].level);
  EXPECT_FALSE(writer.lines[2].closed);
  EXPECT_THAT(writer.lines[2].points,
              ElementsAre(Point(0.0, 2.0), Point(1.0, 2.0), Point(2.0, 2.0),
                          Point(3.0, 2.0)));
  EXPECT_DOUBLE_EQ(4.0, writer.lines[3].level);
  EXPECT_FALSE(writer.lines[3].closed);
  EXPECT_THAT(writer.lines[3].points,
              ElementsAre(Point(0.0, 3.0), Point(1.0, 3.0), Point(2.0, 3.0),
                          Point(3.0, 3.0)));
}

TEST(SegmentMergerTest, PolygonizeClosesRingImmediately) {
  const FixedLevelMap levels({10.0});
  RecordingLineWriter writer;
  SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
      writer, levels, /*polygonize_=*/true);

  merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
  merger.addBorderSegment(0, Point(1.0, 0.0), Point(1.0, 1.0));
  merger.addSegment(0, Point(1.0, 1.0), Point(0.0, 1.0));
  EXPECT_THAT(writer.lines, IsEmpty());

  // Closing 4th segment matches front == end before back == start, so it
  // prepends start and emits the closed ring immediately before destruction.
  merger.addBorderSegment(0, Point(0.0, 1.0), Point(0.0, 0.0));
  EXPECT_THAT(
      writer.lines,
      ElementsAre(AllOf(
          Field(&EmittedLine::level, DoubleEq(10.0)),
          Field(&EmittedLine::closed, true),
          Field(&EmittedLine::points,
                ElementsAre(Point(0.0, 1.0), Point(0.0, 0.0), Point(1.0, 0.0),
                            Point(1.0, 1.0), Point(0.0, 1.0))))));
}

TEST(SegmentMergerTest, NonPolygonizeClosedLoopWaitsForEndOfLineOrDestructor) {
  const FixedLevelMap levels({5.0});
  RecordingLineWriter writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/false);
    merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
    merger.addSegment(0, Point(1.0, 0.0), Point(0.0, 1.0));
    merger.addSegment(0, Point(0.0, 1.0), Point(0.0, 0.0));
    // Closed ring is NOT eagerly emitted in non-polygonize mode.
    EXPECT_THAT(writer.lines, IsEmpty());
  }
  EXPECT_THAT(
      writer.lines,
      ElementsAre(AllOf(Field(&EmittedLine::level, DoubleEq(5.0)),
                        Field(&EmittedLine::closed, false),
                        Field(&EmittedLine::points,
                              ElementsAre(Point(0.0, 1.0), Point(0.0, 0.0),
                                          Point(1.0, 0.0), Point(0.0, 1.0))))));
}

TEST(SegmentMergerTest, BeginningAndEndOfLineFlushesOnlyUnmergedInLineMode) {
  const FixedLevelMap levels({10.0});
  RecordingLineWriter writer;
  SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
      writer, levels, /*polygonize_=*/false);

  // Scanline 0: create two disjoint lines A and B.
  merger.beginningOfLine();
  merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));    // Line A
  merger.addSegment(0, Point(10.0, 0.0), Point(11.0, 0.0));  // Line B
  merger.endOfLine();
  EXPECT_THAT(writer.lines, IsEmpty());

  // Scanline 1: only Line A is extended; Line B is flushed at endOfLine.
  merger.beginningOfLine();
  merger.addSegment(0, Point(1.0, 0.0), Point(2.0, 0.0));
  merger.endOfLine();
  ASSERT_EQ(1u, writer.lines.size());
  EXPECT_DOUBLE_EQ(10.0, writer.lines[0].level);
  EXPECT_FALSE(writer.lines[0].closed);
  EXPECT_THAT(writer.lines[0].points,
              ElementsAre(Point(10.0, 0.0), Point(11.0, 0.0)));

  // Scanline 2: no segments added; Line A is now flushed at endOfLine.
  merger.beginningOfLine();
  merger.endOfLine();
  ASSERT_EQ(2u, writer.lines.size());
  EXPECT_DOUBLE_EQ(10.0, writer.lines[1].level);
  EXPECT_FALSE(writer.lines[1].closed);
  EXPECT_THAT(writer.lines[1].points,
              ElementsAre(Point(0.0, 0.0), Point(1.0, 0.0), Point(2.0, 0.0)));
}

TEST(SegmentMergerTest, BeginningAndEndOfLineAreNoOpsInPolygonizeMode) {
  const FixedLevelMap levels({10.0});
  RecordingLineWriter writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/true);
    merger.beginningOfLine();
    merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
    merger.endOfLine();
    merger.beginningOfLine();
    merger.endOfLine();
    // Unclosed line is NOT flushed by endOfLine() when polygonize == true.
    EXPECT_THAT(writer.lines, IsEmpty());
  }
  // Destructor logs debug("remaining unclosed contour") and flushes unclosed.
  EXPECT_THAT(
      writer.lines,
      ElementsAre(AllOf(Field(&EmittedLine::level, DoubleEq(10.0)),
                        Field(&EmittedLine::closed, false),
                        Field(&EmittedLine::points,
                              ElementsAre(Point(0.0, 0.0), Point(1.0, 0.0))))));
}

TEST(SegmentMergerTest, SetSkipLevelsInPolygonizeMode) {
  const FixedLevelMap levels({10.0, 20.0});
  RecordingLineWriter writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/true);
    merger.setSkipLevels({0});

    // 1. Closed ring on skipped level 0 -> emitted immediately with cleared
    //    (empty) point list.
    merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
    merger.addSegment(0, Point(1.0, 0.0), Point(0.0, 1.0));
    merger.addSegment(0, Point(0.0, 1.0), Point(0.0, 0.0));

    // 2. Unclosed line on skipped level 0 -> skipped completely in destructor.
    merger.addSegment(0, Point(5.0, 5.0), Point(6.0, 5.0));

    // 3. Closed ring and unclosed line on non-skipped level 1 -> emitted
    // intact.
    merger.addSegment(1, Point(2.0, 2.0), Point(3.0, 2.0));
    merger.addSegment(1, Point(3.0, 2.0), Point(2.0, 3.0));
    merger.addSegment(1, Point(2.0, 3.0), Point(2.0, 2.0));
    merger.addSegment(1, Point(8.0, 8.0), Point(9.0, 8.0));
  }

  ASSERT_EQ(3u, writer.lines.size());
  EXPECT_DOUBLE_EQ(10.0, writer.lines[0].level);
  EXPECT_TRUE(writer.lines[0].closed);
  EXPECT_THAT(writer.lines[0].points, IsEmpty());

  EXPECT_DOUBLE_EQ(20.0, writer.lines[1].level);
  EXPECT_TRUE(writer.lines[1].closed);
  EXPECT_THAT(writer.lines[1].points,
              ElementsAre(Point(2.0, 3.0), Point(2.0, 2.0), Point(3.0, 2.0),
                          Point(2.0, 3.0)));

  EXPECT_DOUBLE_EQ(20.0, writer.lines[2].level);
  EXPECT_FALSE(writer.lines[2].closed);
  EXPECT_THAT(writer.lines[2].points,
              ElementsAre(Point(8.0, 8.0), Point(9.0, 8.0)));
}

TEST(SegmentMergerTest, SetSkipLevelsWarnsWhenNotPolygonize) {
  const FixedLevelMap levels({10.0, 20.0});
  RecordingLineWriter writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelMap> merger(
        writer, levels, /*polygonize_=*/false);

    CPLErrorReset();
    {
      WithQuietHandler quiet;
      merger.setSkipLevels({0});
    }
    EXPECT_EQ(CE_Warning, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_NotSupported, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(),
                HasSubstr("setSkipLevels is ignored when polygonize option is "
                          "not set"));
    CPLErrorReset();

    // Scanline 0: unmerged lines on skipped level 0 and non-skipped level 1.
    merger.beginningOfLine();
    merger.addSegment(0, Point(0.0, 0.0), Point(1.0, 0.0));
    merger.addSegment(1, Point(10.0, 0.0), Point(11.0, 0.0));
    merger.endOfLine();

    // Scanline 1: scanline-0 lines flush via endOfLine(); new scanline-1 lines
    // stay open until destructor.
    merger.beginningOfLine();
    merger.addSegment(0, Point(5.0, 5.0), Point(6.0, 5.0));
    merger.addSegment(1, Point(15.0, 5.0), Point(16.0, 5.0));
    merger.endOfLine();
  }

  // TODO(b/595283769): SegmentMerger::setSkipLevels warns it is ignored when
  // !polygonize but still assigns m_anSkipLevels, clearing skipped lines at
  // endOfLine() and dropping them in ~SegmentMerger(); update expectations once
  // fixed upstream.
  ASSERT_EQ(3u, writer.lines.size());
  EXPECT_DOUBLE_EQ(10.0, writer.lines[0].level);
  EXPECT_FALSE(writer.lines[0].closed);
  EXPECT_THAT(writer.lines[0].points, IsEmpty());

  EXPECT_DOUBLE_EQ(20.0, writer.lines[1].level);
  EXPECT_FALSE(writer.lines[1].closed);
  EXPECT_THAT(writer.lines[1].points,
              ElementsAre(Point(10.0, 0.0), Point(11.0, 0.0)));

  EXPECT_DOUBLE_EQ(20.0, writer.lines[2].level);
  EXPECT_FALSE(writer.lines[2].closed);
  EXPECT_THAT(writer.lines[2].points,
              ElementsAre(Point(15.0, 5.0), Point(16.0, 5.0)));
}

// TODO(b/595283851): SegmentMerger::emitLine_() checks
// `if (lines.empty()) lines_.erase(levelIdx);` before `lines.erase(it)`,
// making that branch unreachable dead code.

// TODO(b/595283178): Two-line merges in SegmentMerger::addSegment_()
// (lines 237/248/264/279) check `front == back` after merging two distinct
// open chains at a single shared bridge endpoint, which is mathematically
// unreachable.

}  // namespace
}  // namespace autotest2
