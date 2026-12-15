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
// Tests marching_squares::PolygonRingAppender (polygon_ring_appender.h).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/marching_squares/polygon_ring_appender.h

#include "third_party/gdal/alg/marching_squares/polygon_ring_appender.h"

#include <cstddef>
#include <initializer_list>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/marching_squares/point.h"
#include "third_party/gdal/autotest2/cpp/alg/marching_squares/marching_squares_test_util.h"

namespace autotest2 {
namespace {

using ::marching_squares::LineString;
using ::marching_squares::Point;
using ::marching_squares::PolygonRingAppender;
using ::testing::DoubleEq;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

LineString MakeRectRing(double x0, double y0, double x1, double y1,
                        bool ccw = true) {
  if (ccw) {
    return {Point(x0, y0), Point(x1, y0), Point(x1, y1), Point(x0, y1),
            Point(x0, y0)};
  }
  return {Point(x0, y0), Point(x0, y1), Point(x1, y1), Point(x1, y0),
          Point(x0, y0)};
}

std::vector<Point> AsVec(const LineString& ls) {
  return std::vector<Point>(ls.begin(), ls.end());
}

TEST(PolygonRingAppenderTest, PolygonizeFlagAndEmptyDestructor) {
  RecordingPolygonWriter writer;
  {
    const PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    EXPECT_TRUE(appender.polygonize);
  }
  EXPECT_THAT(writer.polygons, IsEmpty());
}

TEST(PolygonRingAppenderTest, EmptyLineStringCreatesEmptyLevelPolygon) {
  RecordingPolygonWriter writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    LineString empty_ls;
    appender.addLine(10.0, empty_ls, /*closed=*/true);
  }
  ASSERT_EQ(1u, writer.polygons.size());
  EXPECT_DOUBLE_EQ(10.0, writer.polygons[0].level);
  EXPECT_THAT(writer.polygons[0].parts, IsEmpty());
}

TEST(PolygonRingAppenderTest, AddLineConsumesInputLineString) {
  RecordingPolygonWriter writer;
  PolygonRingAppender<RecordingPolygonWriter> appender(writer);
  LineString ring = MakeRectRing(0.0, 0.0, 4.0, 4.0);
  appender.addLine(10.0, ring, /*closed=*/true);
  EXPECT_TRUE(ring.empty());
}

TEST(PolygonRingAppenderTest, SingleRingCcwAndCwOrientations) {
  // Both CCW (++windingNum) and CW (--windingNum) outer rings resolve holes
  // identically.
  for (const bool ccw_outer : {true, false}) {
    for (const bool ccw_inner : {true, false}) {
      RecordingPolygonWriter writer;
      const LineString outer = MakeRectRing(0.0, 0.0, 10.0, 10.0, ccw_outer);
      const LineString inner = MakeRectRing(2.0, 2.0, 8.0, 8.0, ccw_inner);
      {
        PolygonRingAppender<RecordingPolygonWriter> appender(writer);
        LineString outer_copy = outer;
        LineString inner_copy = inner;
        appender.addLine(5.0, outer_copy, true);
        appender.addLine(5.0, inner_copy, true);
      }
      ASSERT_EQ(1u, writer.polygons.size());
      ASSERT_EQ(1u, writer.polygons[0].parts.size());
      EXPECT_EQ(AsVec(outer), writer.polygons[0].parts[0].exterior);
      EXPECT_THAT(writer.polygons[0].parts[0].interiors,
                  ElementsAre(AsVec(inner)));
    }
  }
}

TEST(PolygonRingAppenderTest, DisjointExteriorRingsAtSameLevel) {
  RecordingPolygonWriter writer;
  const LineString r1 = MakeRectRing(0.0, 0.0, 2.0, 2.0);
  const LineString r2 = MakeRectRing(5.0, 5.0, 7.0, 7.0);
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    LineString c1 = r1;
    LineString c2 = r2;
    appender.addLine(1.0, c1, true);
    appender.addLine(1.0, c2, true);
  }
  ASSERT_EQ(1u, writer.polygons.size());
  ASSERT_EQ(2u, writer.polygons[0].parts.size());
  EXPECT_EQ(AsVec(r1), writer.polygons[0].parts[0].exterior);
  EXPECT_THAT(writer.polygons[0].parts[0].interiors, IsEmpty());
  EXPECT_EQ(AsVec(r2), writer.polygons[0].parts[1].exterior);
  EXPECT_THAT(writer.polygons[0].parts[1].interiors, IsEmpty());
}

TEST(PolygonRingAppenderTest, ConcaveRingWithExternalRingInsideBoundingBox) {
  // U-shaped concave ring spanning [0, 10] x [0, 10], open at y in [4, 10]
  // for x in (2, 8).
  const LineString u_shape = {
      Point(0.0, 0.0),  Point(10.0, 0.0), Point(10.0, 10.0),
      Point(8.0, 10.0), Point(8.0, 4.0),  Point(2.0, 4.0),
      Point(2.0, 10.0), Point(0.0, 10.0), Point(0.0, 0.0)};
  // Sits inside the U's bounding box, but outside the U polygon itself.
  const LineString in_notch = MakeRectRing(4.0, 6.0, 6.0, 8.0);
  // Sits genuinely inside the bottom bar of the U polygon.
  const LineString inside_bar = MakeRectRing(4.0, 1.0, 6.0, 3.0);

  RecordingPolygonWriter writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    LineString u_copy = u_shape;
    LineString notch_copy = in_notch;
    LineString bar_copy = inside_bar;
    appender.addLine(10.0, u_copy, true);
    appender.addLine(10.0, notch_copy, true);
    appender.addLine(10.0, bar_copy, true);
  }

  ASSERT_EQ(1u, writer.polygons.size());
  ASSERT_EQ(2u, writer.polygons[0].parts.size());
  EXPECT_EQ(AsVec(u_shape), writer.polygons[0].parts[0].exterior);
  EXPECT_THAT(writer.polygons[0].parts[0].interiors,
              ElementsAre(AsVec(inside_bar)));
  EXPECT_EQ(AsVec(in_notch), writer.polygons[0].parts[1].exterior);
  EXPECT_THAT(writer.polygons[0].parts[1].interiors, IsEmpty());
}

TEST(PolygonRingAppenderTest, OuterAndHoleTopDownAndBottomUp) {
  const LineString outer = MakeRectRing(0.0, 0.0, 10.0, 10.0);
  const LineString hole = MakeRectRing(2.0, 2.0, 8.0, 8.0);
  const LineString disjoint = MakeRectRing(20.0, 20.0, 22.0, 22.0);

  // Hole added before a disjoint ring and then Outer exercises std::partition
  // swapping Ring objects (Ring::operator=) and reparenting.
  RecordingPolygonWriter writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    LineString hole_copy = hole;
    LineString disjoint_copy = disjoint;
    LineString outer_copy = outer;
    appender.addLine(5.0, hole_copy, true);
    appender.addLine(5.0, disjoint_copy, true);
    appender.addLine(5.0, outer_copy, true);
  }
  ASSERT_EQ(1u, writer.polygons.size());
  ASSERT_EQ(2u, writer.polygons[0].parts.size());
  EXPECT_EQ(AsVec(disjoint), writer.polygons[0].parts[0].exterior);
  EXPECT_THAT(writer.polygons[0].parts[0].interiors, IsEmpty());
  EXPECT_EQ(AsVec(outer), writer.polygons[0].parts[1].exterior);
  EXPECT_THAT(writer.polygons[0].parts[1].interiors, ElementsAre(AsVec(hole)));
}

TEST(PolygonRingAppenderTest, ThreeLevelNestingAllInsertionOrders) {
  const LineString outer = MakeRectRing(0.0, 0.0, 20.0, 20.0);
  const LineString hole = MakeRectRing(2.0, 2.0, 18.0, 18.0);
  const LineString island = MakeRectRing(5.0, 5.0, 15.0, 15.0);

  // Test all 3! = 6 insertion orders (top-down, bottom-up, and mixed).
  const std::vector<std::vector<LineString>> orders = {
      {outer, hole, island}, {outer, island, hole}, {hole, outer, island},
      {hole, island, outer}, {island, outer, hole}, {island, hole, outer},
  };

  for (size_t i = 0; i < orders.size(); ++i) {
    RecordingPolygonWriter writer;
    {
      PolygonRingAppender<RecordingPolygonWriter> appender(writer);
      for (const LineString& ring : orders[i]) {
        LineString copy = ring;
        appender.addLine(10.0, copy, true);
      }
    }
    ASSERT_EQ(1u, writer.polygons.size()) << "order " << i;
    ASSERT_EQ(2u, writer.polygons[0].parts.size()) << "order " << i;
    EXPECT_EQ(AsVec(outer), writer.polygons[0].parts[0].exterior)
        << "order " << i;
    EXPECT_THAT(writer.polygons[0].parts[0].interiors, ElementsAre(AsVec(hole)))
        << "order " << i;
    EXPECT_EQ(AsVec(island), writer.polygons[0].parts[1].exterior)
        << "order " << i;
    EXPECT_THAT(writer.polygons[0].parts[1].interiors, IsEmpty())
        << "order " << i;
  }
}

TEST(PolygonRingAppenderTest, FourLevelNestingParity) {
  const LineString outer = MakeRectRing(0.0, 0.0, 30.0, 30.0);
  const LineString hole = MakeRectRing(2.0, 2.0, 28.0, 28.0);
  const LineString island = MakeRectRing(5.0, 5.0, 25.0, 25.0);
  const LineString pond = MakeRectRing(8.0, 8.0, 22.0, 22.0);

  RecordingPolygonWriter writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    for (const LineString& ring : {outer, hole, island, pond}) {
      LineString copy = ring;
      appender.addLine(7.5, copy, true);
    }
  }

  ASSERT_EQ(1u, writer.polygons.size());
  ASSERT_EQ(2u, writer.polygons[0].parts.size());
  EXPECT_EQ(AsVec(outer), writer.polygons[0].parts[0].exterior);
  EXPECT_THAT(writer.polygons[0].parts[0].interiors, ElementsAre(AsVec(hole)));
  EXPECT_EQ(AsVec(island), writer.polygons[0].parts[1].exterior);
  EXPECT_THAT(writer.polygons[0].parts[1].interiors, ElementsAre(AsVec(pond)));
}

TEST(PolygonRingAppenderTest, MultipleHolesAndMultipleIslands) {
  const LineString outer = MakeRectRing(0.0, 0.0, 40.0, 40.0);
  const LineString hole_left = MakeRectRing(2.0, 2.0, 18.0, 38.0);
  const LineString hole_right = MakeRectRing(22.0, 2.0, 38.0, 38.0);
  const LineString island_a = MakeRectRing(4.0, 4.0, 16.0, 16.0);
  const LineString island_b = MakeRectRing(4.0, 24.0, 16.0, 36.0);

  RecordingPolygonWriter writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    for (const LineString& ring :
         {outer, hole_left, hole_right, island_a, island_b}) {
      LineString copy = ring;
      appender.addLine(1.0, copy, true);
    }
  }

  ASSERT_EQ(1u, writer.polygons.size());
  ASSERT_EQ(3u, writer.polygons[0].parts.size());
  EXPECT_EQ(AsVec(outer), writer.polygons[0].parts[0].exterior);
  EXPECT_THAT(writer.polygons[0].parts[0].interiors,
              UnorderedElementsAre(AsVec(hole_left), AsVec(hole_right)));
  EXPECT_EQ(AsVec(island_a), writer.polygons[0].parts[1].exterior);
  EXPECT_THAT(writer.polygons[0].parts[1].interiors, IsEmpty());
  EXPECT_EQ(AsVec(island_b), writer.polygons[0].parts[2].exterior);
  EXPECT_THAT(writer.polygons[0].parts[2].interiors, IsEmpty());
}

TEST(PolygonRingAppenderTest, MultipleLevelsEmittedInAscendingOrder) {
  const LineString r10 = MakeRectRing(0.0, 0.0, 1.0, 1.0);
  const LineString r20 = MakeRectRing(0.0, 0.0, 2.0, 2.0);
  const LineString r30 = MakeRectRing(0.0, 0.0, 3.0, 3.0);

  RecordingPolygonWriter writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(writer);
    LineString c30 = r30;
    LineString c10 = r10;
    LineString c20 = r20;
    appender.addLine(30.0, c30, true);
    appender.addLine(10.0, c10, true);
    appender.addLine(20.0, c20, true);
  }

  ASSERT_EQ(3u, writer.polygons.size());
  EXPECT_THAT(writer.polygons[0].level, DoubleEq(10.0));
  ASSERT_EQ(1u, writer.polygons[0].parts.size());
  EXPECT_EQ(AsVec(r10), writer.polygons[0].parts[0].exterior);
  EXPECT_THAT(writer.polygons[1].level, DoubleEq(20.0));
  ASSERT_EQ(1u, writer.polygons[1].parts.size());
  EXPECT_EQ(AsVec(r20), writer.polygons[1].parts[0].exterior);
  EXPECT_THAT(writer.polygons[2].level, DoubleEq(30.0));
  ASSERT_EQ(1u, writer.polygons[2].parts.size());
  EXPECT_EQ(AsVec(r30), writer.polygons[2].parts[0].exterior);
}

TEST(PolygonRingAppenderTest, DiagonalRingAndVertexAlignedCheckPoint) {
  const LineString diamond_ccw = {Point(5.0, 0.0), Point(10.0, 5.0),
                                  Point(5.0, 10.0), Point(0.0, 5.0),
                                  Point(5.0, 0.0)};
  const LineString diamond_cw = {Point(5.0, 0.0), Point(0.0, 5.0),
                                 Point(5.0, 10.0), Point(10.0, 5.0),
                                 Point(5.0, 0.0)};
  // Inner triangle and both outer diamonds start at y == 5.0, aligned with the
  // outer diamond's horizontal vertices (0, 5) and (10, 5).
  const LineString inner_triangle = {Point(5.0, 5.0), Point(7.0, 5.0),
                                     Point(5.0, 7.0), Point(5.0, 5.0)};
  const LineString right_exterior = {Point(12.0, 5.0), Point(14.0, 4.0),
                                     Point(16.0, 5.0), Point(14.0, 6.0),
                                     Point(12.0, 5.0)};
  const LineString left_exterior = {Point(-2.0, 5.0), Point(-4.0, 4.0),
                                    Point(-6.0, 5.0), Point(-4.0, 6.0),
                                    Point(-2.0, 5.0)};

  for (const LineString& outer : {diamond_ccw, diamond_cw}) {
    RecordingPolygonWriter writer;
    {
      PolygonRingAppender<RecordingPolygonWriter> appender(writer);
      LineString outer_copy = outer;
      LineString inner_copy = inner_triangle;
      LineString right_copy = right_exterior;
      LineString left_copy = left_exterior;
      appender.addLine(10.0, outer_copy, true);
      appender.addLine(10.0, inner_copy, true);
      appender.addLine(10.0, right_copy, true);
      appender.addLine(10.0, left_copy, true);
    }

    ASSERT_EQ(1u, writer.polygons.size());
    ASSERT_EQ(3u, writer.polygons[0].parts.size());
    EXPECT_EQ(AsVec(outer), writer.polygons[0].parts[0].exterior);
    EXPECT_THAT(writer.polygons[0].parts[0].interiors,
                ElementsAre(AsVec(inner_triangle)));
    EXPECT_EQ(AsVec(right_exterior), writer.polygons[0].parts[1].exterior);
    EXPECT_THAT(writer.polygons[0].parts[1].interiors, IsEmpty());
    EXPECT_EQ(AsVec(left_exterior), writer.polygons[0].parts[2].exterior);
    EXPECT_THAT(writer.polygons[0].parts[2].interiors, IsEmpty());
  }
}

// TODO(b/595284127): PolygonRingAppender::Ring::isIn() checks !isLeft()
// (cross <= 0) on downward edges instead of cross < 0, misclassifying external
// rings whose front() lies on a CW outer edge as interior holes; add a
// boundary-touching regression test once fixed upstream.

}  // namespace
}  // namespace autotest2
