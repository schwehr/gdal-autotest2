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
// Tests marching_squares::Point, ValuedPoint, LineString, and isLeft (point.h).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/marching_squares/point.h

#include "third_party/gdal/alg/marching_squares/point.h"

#include <cmath>
#include <cstddef>
#include <iterator>
#include <sstream>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/marching_squares/utility.h"

namespace autotest2 {
namespace {

using ::marching_squares::Inf;
using ::marching_squares::isLeft;
using ::marching_squares::LineString;
using ::marching_squares::NaN;
using ::marching_squares::Point;
using ::marching_squares::ValuedPoint;

TEST(PointTest, DefaultConstructorInitializesToNaN) {
  const Point p;
  EXPECT_TRUE(std::isnan(p.x));
  EXPECT_TRUE(std::isnan(p.y));
}

TEST(PointTest, ValueConstructorAndEquality) {
  const Point p1(3.25, -4.5);
  EXPECT_DOUBLE_EQ(3.25, p1.x);
  EXPECT_DOUBLE_EQ(-4.5, p1.y);

  EXPECT_TRUE(p1 == Point(3.25, -4.5));
  EXPECT_FALSE(p1 == Point(3.0, -4.5));
  EXPECT_FALSE(p1 == Point(3.25, -4.0));
  EXPECT_FALSE(p1 == Point(0.0, 0.0));

  EXPECT_TRUE(Point(-0.0, 0.0) == Point(0.0, -0.0));
  EXPECT_FALSE(Point() == Point());
  EXPECT_FALSE(Point(NaN, 1.0) == Point(NaN, 1.0));
  EXPECT_FALSE(Point(1.0, NaN) == Point(1.0, NaN));
  EXPECT_TRUE(Point(Inf, -Inf) == Point(Inf, -Inf));
}

TEST(PointTest, StreamFormatting) {
  std::ostringstream single;
  single << Point(1.5, -2.25);
  EXPECT_EQ("1.5 -2.25", single.str());

  std::ostringstream chained;
  chained << Point(0.0, 1.0) << ";" << Point(2.0, 3.0);
  EXPECT_EQ("0 1;2 3", chained.str());
}

struct IsLeftCase {
  double p0x;
  double p0y;
  double p1x;
  double p1y;
  double p2x;
  double p2y;
  bool expected;
};

constexpr IsLeftCase kIsLeftCases[] = {
    // Horizontal ray (+X): y > 0 is left, y <= 0 is not left.
    {.p0x = 0.0,
     .p0y = 0.0,
     .p1x = 10.0,
     .p1y = 0.0,
     .p2x = 5.0,
     .p2y = 1.0,
     .expected = true},
    {.p0x = 0.0,
     .p0y = 0.0,
     .p1x = 10.0,
     .p1y = 0.0,
     .p2x = 5.0,
     .p2y = -1.0,
     .expected = false},
    // Vertical ray (+Y): x < 0 is left, x >= 0 is not left.
    {.p0x = 0.0,
     .p0y = 0.0,
     .p1x = 0.0,
     .p1y = 10.0,
     .p2x = -1.0,
     .p2y = 5.0,
     .expected = true},
    {.p0x = 0.0,
     .p0y = 0.0,
     .p1x = 0.0,
     .p1y = 10.0,
     .p2x = 1.0,
     .p2y = 5.0,
     .expected = false},
    // Diagonal with negative coordinates.
    {.p0x = -4.0,
     .p0y = -4.0,
     .p1x = 4.0,
     .p1y = 4.0,
     .p2x = -1.0,
     .p2y = 0.0,
     .expected = true},
    {.p0x = -4.0,
     .p0y = -4.0,
     .p1x = 4.0,
     .p1y = 4.0,
     .p2x = 1.0,
     .p2y = 0.0,
     .expected = false},
    // Reversed diagonal swaps left and right.
    {.p0x = 4.0,
     .p0y = 4.0,
     .p1x = -4.0,
     .p1y = -4.0,
     .p2x = 1.0,
     .p2y = 0.0,
     .expected = true},
    // Collinear points (at p0, midpoint, p1, before p0, beyond p1) -> false.
    {.p0x = 1.0,
     .p0y = 2.0,
     .p1x = 5.0,
     .p1y = 6.0,
     .p2x = 1.0,
     .p2y = 2.0,
     .expected = false},
    {.p0x = 1.0,
     .p0y = 2.0,
     .p1x = 5.0,
     .p1y = 6.0,
     .p2x = 3.0,
     .p2y = 4.0,
     .expected = false},
    {.p0x = 1.0,
     .p0y = 2.0,
     .p1x = 5.0,
     .p1y = 6.0,
     .p2x = 5.0,
     .p2y = 6.0,
     .expected = false},
    {.p0x = 1.0,
     .p0y = 2.0,
     .p1x = 5.0,
     .p1y = 6.0,
     .p2x = -1.0,
     .p2y = 0.0,
     .expected = false},
    {.p0x = 1.0,
     .p0y = 2.0,
     .p1x = 5.0,
     .p1y = 6.0,
     .p2x = 7.0,
     .p2y = 8.0,
     .expected = false},
    // Degenerate zero-length line segment p0 == p1 -> false.
    {.p0x = 2.0,
     .p0y = 3.0,
     .p1x = 2.0,
     .p1y = 3.0,
     .p2x = 10.0,
     .p2y = 10.0,
     .expected = false},
};

TEST(PointTest, IsLeftPredicate) {
  for (size_t i = 0; i < std::size(kIsLeftCases); ++i) {
    const auto& tc = kIsLeftCases[i];
    EXPECT_EQ(tc.expected, isLeft(Point(tc.p0x, tc.p0y), Point(tc.p1x, tc.p1y),
                                  Point(tc.p2x, tc.p2y)))
        << "at case index " << i;
  }

  // Non-finite coordinates: NaN comparisons evaluate false; +/-Inf follows
  // standard signed cross-product ordering.
  EXPECT_FALSE(isLeft(Point(NaN, 0.0), Point(1.0, 0.0), Point(0.5, 1.0)));
  EXPECT_FALSE(isLeft(Point(0.0, 0.0), Point(1.0, 0.0), Point(0.5, NaN)));
  EXPECT_TRUE(isLeft(Point(0.0, 0.0), Point(1.0, 0.0), Point(0.5, Inf)));
  EXPECT_FALSE(isLeft(Point(0.0, 0.0), Point(1.0, 0.0), Point(0.5, -Inf)));
}

TEST(PointTest, LineStringStreamFormatting) {
  std::ostringstream empty_stream;
  const LineString empty_ls;
  empty_stream << empty_ls;
  EXPECT_EQ("{}", empty_stream.str());

  std::ostringstream single_stream;
  const LineString single_ls = {Point(1.0, 2.0)};
  single_stream << single_ls;
  EXPECT_EQ("{1 2, }", single_stream.str());

  std::ostringstream multi_stream;
  const LineString multi_ls = {Point(1.0, 2.0), Point(3.5, -4.0)};
  multi_stream << multi_ls;
  EXPECT_EQ("{1 2, 3.5 -4, }", multi_stream.str());
}

TEST(PointTest, ValuedPointStoresCoordinatesAndValue) {
  const ValuedPoint vp1(1.5, -2.5, 42.75);
  EXPECT_DOUBLE_EQ(1.5, vp1.x);
  EXPECT_DOUBLE_EQ(-2.5, vp1.y);
  EXPECT_DOUBLE_EQ(42.75, vp1.value);

  const ValuedPoint vp_nan(0.0, 0.0, NaN);
  EXPECT_TRUE(std::isnan(vp_nan.value));

  const ValuedPoint vp_inf(0.0, 0.0, Inf);
  EXPECT_TRUE(std::isinf(vp_inf.value));
  EXPECT_GT(vp_inf.value, 0.0);
}

}  // namespace
}  // namespace autotest2
