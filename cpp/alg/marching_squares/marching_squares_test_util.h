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
// Shared matchers and recording writers for marching_squares unit tests.

#ifndef THIRD_PARTY_GDAL_AUTOTEST2_CPP_ALG_MARCHING_SQUARES_MARCHING_SQUARES_TEST_UTIL_H_
#define THIRD_PARTY_GDAL_AUTOTEST2_CPP_ALG_MARCHING_SQUARES_MARCHING_SQUARES_TEST_UTIL_H_

#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/marching_squares/point.h"

namespace autotest2 {

inline ::testing::Matcher<::marching_squares::Point> PointNear(
    double x, double y, double tol = 1e-9) {
  return ::testing::AllOf(::testing::Field(&::marching_squares::Point::x,
                                           ::testing::DoubleNear(x, tol)),
                          ::testing::Field(&::marching_squares::Point::y,
                                           ::testing::DoubleNear(y, tol)));
}

struct EmittedLine {
  double level;
  std::vector<::marching_squares::Point> points;
  bool closed;
};

struct RecordingLineWriter {
  void addLine(double level, const ::marching_squares::LineString& ls,
               bool closed) {
    lines.push_back(
        {level, std::vector<::marching_squares::Point>(ls.begin(), ls.end()),
         closed});
  }

  std::vector<EmittedLine> lines;
};

struct RecordedSegment {
  int level_idx;
  ::marching_squares::Point start;
  ::marching_squares::Point end;
  bool is_border;
};

inline ::testing::Matcher<RecordedSegment> SegmentNear(int level_idx, double sx,
                                                       double sy, double ex,
                                                       double ey,
                                                       bool is_border,
                                                       double tol = 1e-9) {
  return ::testing::AllOf(
      ::testing::Field(&RecordedSegment::level_idx, level_idx),
      ::testing::Field(&RecordedSegment::start, PointNear(sx, sy, tol)),
      ::testing::Field(&RecordedSegment::end, PointNear(ex, ey, tol)),
      ::testing::Field(&RecordedSegment::is_border, is_border));
}

struct RecordingSegmentWriter {
  explicit RecordingSegmentWriter(bool poly = false) : polygonize(poly) {}

  void beginningOfLine() { ++beginning_count; }
  void endOfLine() { ++end_count; }

  void addSegment(int level_idx, const ::marching_squares::Point& start,
                  const ::marching_squares::Point& end) {
    segments.push_back({level_idx, start, end, false});
  }

  void addBorderSegment(int level_idx, const ::marching_squares::Point& start,
                        const ::marching_squares::Point& end) {
    segments.push_back({level_idx, start, end, true});
  }

  const bool polygonize;
  int beginning_count = 0;
  int end_count = 0;
  std::vector<RecordedSegment> segments;
};

struct RecordedPart {
  std::vector<::marching_squares::Point> exterior;
  std::vector<std::vector<::marching_squares::Point>> interiors;
};

struct RecordedPolygon {
  double level = 0.0;
  std::vector<RecordedPart> parts;
};

class RecordingPolygonWriter {
 public:
  ~RecordingPolygonWriter() { EXPECT_FALSE(in_polygon_); }

  void startPolygon(double level) {
    EXPECT_FALSE(in_polygon_);
    in_polygon_ = true;
    polygons.push_back({level, {}});
  }

  void addPart(const ::marching_squares::LineString& ring) {
    if (!in_polygon_ || polygons.empty()) {
      ADD_FAILURE() << "addPart called outside startPolygon/endPolygon";
      return;
    }
    polygons.back().parts.push_back(
        {std::vector<::marching_squares::Point>(ring.begin(), ring.end()), {}});
  }

  void addInteriorRing(const ::marching_squares::LineString& ring) {
    if (!in_polygon_ || polygons.empty() || polygons.back().parts.empty()) {
      ADD_FAILURE() << "addInteriorRing called without an active part";
      return;
    }
    polygons.back().parts.back().interiors.emplace_back(ring.begin(),
                                                        ring.end());
  }

  void endPolygon() {
    EXPECT_TRUE(in_polygon_);
    in_polygon_ = false;
  }

  std::vector<RecordedPolygon> polygons;

 private:
  bool in_polygon_ = false;
};

}  // namespace autotest2

#endif  // THIRD_PARTY_GDAL_AUTOTEST2_CPP_ALG_MARCHING_SQUARES_MARCHING_SQUARES_TEST_UTIL_H_
