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
// Tests marching_squares::ContourGenerator, newContourGenerator, and
// ContourGeneratorFromRaster (contour_generator.h).
//
// Build Note:
//   - google3 builds //third_party/gdal with -DWITHOUT_CPLDEBUG, so this
//     target defines -DWITHOUT_CPLDEBUG for contour_generator.h / utility.h.
//   - level_generator.h throws TooManyLevelsException, so this target uses
//     -fexceptions and disables header modules (-use_header_modules).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/marching_squares/contour_generator.h

#include "third_party/gdal/alg/marching_squares/contour_generator.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <span>  // NOLINT
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/marching_squares/level_generator.h"
#include "third_party/gdal/alg/marching_squares/point.h"
#include "third_party/gdal/alg/marching_squares/polygon_ring_appender.h"
#include "third_party/gdal/alg/marching_squares/segment_merger.h"
#include "third_party/gdal/alg/marching_squares/utility.h"
#include "third_party/gdal/autotest2/cpp/alg/marching_squares/marching_squares_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_driver.h"
#include "third_party/gdal/gcore/gdal_drivermanager.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_rasterband.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"

namespace autotest2 {
namespace {

using ::marching_squares::ContourGenerator;
using ::marching_squares::ContourGeneratorFromRaster;
using ::marching_squares::FixedLevelRangeIterator;
using ::marching_squares::Inf;
using ::marching_squares::IntervalLevelRangeIterator;
using ::marching_squares::NaN;
using ::marching_squares::newContourGenerator;
using ::marching_squares::Point;
using ::marching_squares::PolygonRingAppender;
using ::marching_squares::SegmentMerger;
using ::testing::DoubleNear;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pair;

// Tolerance accommodating utility.h::fudge() midpoint shifts (~1e-7 when an
// edge midpoint coincides with a contour level).
constexpr double kFudgeTol = 1e-6;

// Raster band whose IReadBlock fails with CE_Failure.
class FailRasterBand final : public GDALRasterBand {
 public:
  FailRasterBand(int x_size, int y_size) {
    poDS = nullptr;
    nBand = 1;
    eDataType = GDT_Float64;
    nRasterXSize = x_size;
    nRasterYSize = y_size;
    nBlockXSize = x_size;
    nBlockYSize = 1;
  }

 protected:
  CPLErr IReadBlock(int, int, void*) override { return CE_Failure; }
};

GDALDatasetUniquePtr CreateMemRaster(int width, int height,
                                     std::span<const double> pixels) {
  if (width <= 0 || height <= 0 ||
      pixels.size() !=
          static_cast<size_t>(width) * static_cast<size_t>(height)) {
    return nullptr;
  }
  GDALDriver* mem_drv = GetGDALDriverManager()->GetDriverByName("MEM");
  if (mem_drv == nullptr) {
    return nullptr;
  }
  GDALDatasetUniquePtr ds(
      mem_drv->Create("", width, height, 1, GDT_Float64, nullptr));
  if (ds == nullptr) {
    return nullptr;
  }
  GDALRasterBand* band = ds->GetRasterBand(1);
  if (band == nullptr) {
    return nullptr;
  }
  std::vector<double> buf(pixels.begin(), pixels.end());
  const CPLErr err = band->RasterIO(GF_Write, 0, 0, width, height, buf.data(),
                                    width, height, GDT_Float64, 0, 0);
  if (err != CE_None) {
    return nullptr;
  }
  return ds;
}

class ContourGeneratorRasterTest : public ::testing::Test {
 protected:
  void SetUp() override { GDALRegister_MEM(); }
};

TEST(ContourGeneratorTest, ScanlineLifecycleAndExtraFeedLineIgnored) {
  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), -Inf, Inf);
  RecordingSegmentWriter writer;
  ContourGenerator<RecordingSegmentWriter, FixedLevelRangeIterator> cg(
      /*width=*/2, /*height=*/2, /*hasNoData=*/false, /*noDataValue=*/0.0,
      writer, levels);

  constexpr std::array<double, 2> row0 = {0.0, 10.0};
  constexpr std::array<double, 2> row1 = {0.0, 10.0};

  EXPECT_EQ(CE_None, cg.feedLine(row0.data()));
  EXPECT_EQ(1, writer.beginning_count);
  EXPECT_EQ(1, writer.end_count);

  // Feeding row1 (lineIdx == height) automatically feeds the trailing nullptr
  // bottom border row.
  EXPECT_EQ(CE_None, cg.feedLine(row1.data()));
  EXPECT_EQ(3, writer.beginning_count);
  EXPECT_EQ(3, writer.end_count);
  EXPECT_THAT(
      writer.segments,
      ElementsAre(
          SegmentNear(0, 1.0, 0.5, 1.0, 0.0, /*is_border=*/false, kFudgeTol),
          SegmentNear(0, 1.0, 1.5, 1.0, 0.5, /*is_border=*/false, kFudgeTol),
          SegmentNear(0, 1.0, 2.0, 1.0, 1.5, /*is_border=*/false, kFudgeTol)));
  const size_t segments_after_height = writer.segments.size();

  // Extra feedLine past height + 1 is a no-op returning CE_None.
  EXPECT_EQ(CE_None, cg.feedLine(row1.data()));
  EXPECT_EQ(3, writer.beginning_count);
  EXPECT_EQ(3, writer.end_count);
  EXPECT_EQ(segments_after_height, writer.segments.size());
}

TEST(ContourGeneratorTest, ZeroHeightFeedLineQuirk) {
  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), -Inf, Inf);
  RecordingSegmentWriter writer;
  // TODO(b/595283912): ContourGenerator::feedLine checks `lineIdx_ <= height_`,
  // so height == 0 processes one scanline on the first call and skips the
  // closing nullptr pass; update expectations once fixed upstream.
  ContourGenerator<RecordingSegmentWriter, FixedLevelRangeIterator> cg(
      /*width=*/2, /*height=*/0, /*hasNoData=*/false, /*noDataValue=*/0.0,
      writer, levels);

  constexpr std::array<double, 2> row = {0.0, 10.0};
  EXPECT_EQ(CE_None, cg.feedLine(row.data()));
  EXPECT_EQ(1, writer.beginning_count);
  EXPECT_EQ(1, writer.end_count);
  EXPECT_THAT(writer.segments,
              ElementsAre(SegmentNear(0, 1.0, 0.5, 1.0, 0.0,
                                      /*is_border=*/false, kFudgeTol)));

  EXPECT_EQ(CE_None, cg.feedLine(row.data()));
  EXPECT_EQ(1, writer.beginning_count);
  EXPECT_EQ(1, writer.end_count);
}

TEST(ContourGeneratorTest, NoDataMaskingEnabledVsDisabled) {
  constexpr double kNoData = -9999.0;
  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), -Inf, Inf);
  constexpr std::array<std::array<double, 2>, 2> grid = {{
      {kNoData, 10.0},
      {10.0, 10.0},
  }};

  // 1. With hasNoData = true, -9999.0 becomes NaN -> only finite 10.0 corners
  //    remain, so level 5.0 produces zero contour segments.
  RecordingSegmentWriter masked_writer;
  {
    ContourGenerator<RecordingSegmentWriter, FixedLevelRangeIterator> cg(
        2, 2, /*hasNoData=*/true, kNoData, masked_writer, levels);
    EXPECT_EQ(CE_None, cg.feedLine(grid[0].data()));
    EXPECT_EQ(CE_None, cg.feedLine(grid[1].data()));
  }
  EXPECT_THAT(masked_writer.segments, IsEmpty());

  // 2. With hasNoData = false, -9999.0 is treated as a real elevation, so
  //    level 5.0 crosses around pixel (0.5, 0.5) on its two finite neighbors.
  RecordingSegmentWriter unmasked_writer;
  {
    ContourGenerator<RecordingSegmentWriter, FixedLevelRangeIterator> cg(
        2, 2, /*hasNoData=*/false, kNoData, unmasked_writer, levels);
    EXPECT_EQ(CE_None, cg.feedLine(grid[0].data()));
    EXPECT_EQ(CE_None, cg.feedLine(grid[1].data()));
  }
  constexpr double kExpectedCoord =
      1.0 +
      0.5 * ((5.0 - 0.5 * (kNoData + 10.0)) / (10.0 - 0.5 * (kNoData + 10.0)));
  EXPECT_THAT(
      unmasked_writer.segments,
      ElementsAre(SegmentNear(0, kExpectedCoord, 0.5, kExpectedCoord, 0.0,
                              /*is_border=*/false, 1e-9),
                  SegmentNear(0, 0.0, kExpectedCoord, 0.5, kExpectedCoord,
                              /*is_border=*/false, 1e-9),
                  SegmentNear(0, 0.5, kExpectedCoord, kExpectedCoord, 0.5,
                              /*is_border=*/false, 1e-9)));

  // 3. Native NaN pixel with hasNoData = false is still masked out.
  constexpr std::array<std::array<double, 2>, 2> nan_grid = {{
      {NaN, 10.0},
      {10.0, 10.0},
  }};
  RecordingSegmentWriter nan_writer;
  {
    ContourGenerator<RecordingSegmentWriter, FixedLevelRangeIterator> cg(
        2, 2, /*hasNoData=*/false, 0.0, nan_writer, levels);
    EXPECT_EQ(CE_None, cg.feedLine(nan_grid[0].data()));
    EXPECT_EQ(CE_None, cg.feedLine(nan_grid[1].data()));
  }
  EXPECT_THAT(nan_writer.segments, IsEmpty());
}

TEST(ContourGeneratorTest, SinglePixelRasterGeneratesBorderPolygon) {
  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), -Inf, Inf);
  RecordingPolygonWriter poly_writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(poly_writer);
    SegmentMerger<PolygonRingAppender<RecordingPolygonWriter>,
                  FixedLevelRangeIterator>
        merger(appender, levels, /*polygonize=*/true);
    ContourGenerator<decltype(merger), FixedLevelRangeIterator> cg(
        1, 1, /*hasNoData=*/false, 0.0, merger, levels);
    constexpr std::array<double, 1> pixel = {10.0};
    EXPECT_EQ(CE_None, cg.feedLine(pixel.data()));
  }

  ASSERT_EQ(1u, poly_writer.polygons.size());
  EXPECT_EQ(Inf, poly_writer.polygons[0].level);
  ASSERT_EQ(1u, poly_writer.polygons[0].parts.size());
  EXPECT_THAT(poly_writer.polygons[0].parts[0].interiors, IsEmpty());
  // Single pixel center (0.5, 0.5) expanded by 4 NaN-split sub-squares
  // emits 8 border segments (9 vertices) around [0.0, 1.0] x [0.0, 1.0].
  const auto& exterior = poly_writer.polygons[0].parts[0].exterior;
  ASSERT_EQ(9u, exterior.size());
  EXPECT_EQ(exterior.front(), exterior.back());
  EXPECT_THAT(exterior,
              ElementsAre(Point(0.5, 1.0), Point(1.0, 1.0), Point(1.0, 0.5),
                          Point(1.0, 0.0), Point(0.5, 0.0), Point(0.0, 0.0),
                          Point(0.0, 0.5), Point(0.0, 1.0), Point(0.5, 1.0)));
}

TEST(ContourGeneratorTest, EndToEndHillContourLines) {
  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), 0.0, 10.0);
  RecordingLineWriter line_writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelRangeIterator> merger(
        line_writer, levels, /*polygonize=*/false);
    ContourGenerator<decltype(merger), FixedLevelRangeIterator> cg(
        3, 3, /*hasNoData=*/false, 0.0, merger, levels);
    constexpr std::array<double, 3> r0 = {0.0, 0.0, 0.0};
    constexpr std::array<double, 3> r1 = {0.0, 10.0, 0.0};
    constexpr std::array<double, 3> r2 = {0.0, 0.0, 0.0};
    EXPECT_EQ(CE_None, cg.feedLine(r0.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r1.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r2.data()));
  }

  ASSERT_EQ(1u, line_writer.lines.size());
  EXPECT_DOUBLE_EQ(5.0, line_writer.lines[0].level);
  const auto& pts = line_writer.lines[0].points;
  ASSERT_EQ(5u, pts.size());
  EXPECT_EQ(pts.front(), pts.back());
  // Pixel centers are at (0.5,0.5)..(2.5,2.5); center peak (1.5,1.5) = 10,
  // neighbors = 0 -> diamond at level 5 has vertices at midpoints around
  // (1.5, 1.5).
  EXPECT_THAT(pts, ElementsAre(PointNear(2.0, 1.5, kFudgeTol),
                               PointNear(1.5, 2.0, kFudgeTol),
                               PointNear(1.0, 1.5, kFudgeTol),
                               PointNear(1.5, 1.0, kFudgeTol),
                               PointNear(2.0, 1.5, kFudgeTol)));
}

TEST(ContourGeneratorTest, EndToEndHillContourPolygons) {
  constexpr std::array<double, 3> kLevels = {0.0, 5.0, 15.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), -Inf, 15.0);
  RecordingPolygonWriter poly_writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(poly_writer);
    SegmentMerger<PolygonRingAppender<RecordingPolygonWriter>,
                  FixedLevelRangeIterator>
        merger(appender, levels, /*polygonize=*/true);
    // Mirrors third_party/gdal/alg/contour.cpp skipping outer slots 0 and
    // levelsCount(); with 0.0..10.0 pixels, slots 0 and 3 receive no rings.
    merger.setSkipLevels({0, 3});
    ContourGenerator<decltype(merger), FixedLevelRangeIterator> cg(
        3, 3, /*hasNoData=*/false, 0.0, merger, levels);
    constexpr std::array<double, 3> r0 = {0.0, 0.0, 0.0};
    constexpr std::array<double, 3> r1 = {0.0, 10.0, 0.0};
    constexpr std::array<double, 3> r2 = {0.0, 0.0, 0.0};
    EXPECT_EQ(CE_None, cg.feedLine(r0.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r1.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r2.data()));
  }

  // Level 0.0 receives no closed rings; levels 5.0 and 15.0 hold the [0, 5]
  // outer [0,3]x[0,3] polygon with diamond hole and the [5, 15] diamond peak
  // polygon.
  ASSERT_EQ(2u, poly_writer.polygons.size());
  EXPECT_DOUBLE_EQ(5.0, poly_writer.polygons[0].level);
  ASSERT_EQ(1u, poly_writer.polygons[0].parts.size());
  const auto& outer_ring = poly_writer.polygons[0].parts[0].exterior;
  ASSERT_GE(outer_ring.size(), 5u);
  EXPECT_EQ(outer_ring.front(), outer_ring.back());
  double min_x = outer_ring[0].x;
  double max_x = outer_ring[0].x;
  double min_y = outer_ring[0].y;
  double max_y = outer_ring[0].y;
  for (size_t i = 0; i < outer_ring.size(); ++i) {
    const Point& pt = outer_ring[i];
    EXPECT_TRUE(pt.x == 0.0 || pt.x == 3.0 || pt.y == 0.0 || pt.y == 3.0)
        << "at vertex " << i << ": " << pt;
    min_x = std::min(min_x, pt.x);
    max_x = std::max(max_x, pt.x);
    min_y = std::min(min_y, pt.y);
    max_y = std::max(max_y, pt.y);
  }
  EXPECT_DOUBLE_EQ(0.0, min_x);
  EXPECT_DOUBLE_EQ(3.0, max_x);
  EXPECT_DOUBLE_EQ(0.0, min_y);
  EXPECT_DOUBLE_EQ(3.0, max_y);

  ASSERT_EQ(1u, poly_writer.polygons[0].parts[0].interiors.size());
  EXPECT_THAT(poly_writer.polygons[0].parts[0].interiors[0],
              ElementsAre(PointNear(2.0, 1.5, kFudgeTol),
                          PointNear(1.5, 2.0, kFudgeTol),
                          PointNear(1.0, 1.5, kFudgeTol),
                          PointNear(1.5, 1.0, kFudgeTol),
                          PointNear(2.0, 1.5, kFudgeTol)));

  EXPECT_DOUBLE_EQ(15.0, poly_writer.polygons[1].level);
  ASSERT_EQ(1u, poly_writer.polygons[1].parts.size());
  EXPECT_THAT(poly_writer.polygons[1].parts[0].interiors, IsEmpty());
  EXPECT_THAT(poly_writer.polygons[1].parts[0].exterior,
              ElementsAre(PointNear(2.0, 1.5, kFudgeTol),
                          PointNear(1.5, 2.0, kFudgeTol),
                          PointNear(1.0, 1.5, kFudgeTol),
                          PointNear(1.5, 1.0, kFudgeTol),
                          PointNear(2.0, 1.5, kFudgeTol)));
}

TEST(ContourGeneratorTest, EndToEndPolygonSkipLevelsFiltersOuterSlots) {
  constexpr std::array<double, 3> kLevels = {0.0, 5.0, 15.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), -Inf, 25.0);
  // Pixels span (-10.0, 20.0) with a 20.0 border pixel, so all four slots
  // [0..3] (levels 0, 5, 15, 25) receive closed rings unless filtered by
  // setSkipLevels({0, 3}).
  constexpr std::array<double, 3> r0 = {-10.0, -10.0, -10.0};
  constexpr std::array<double, 3> r1 = {-10.0, 20.0, 20.0};
  constexpr std::array<double, 3> r2 = {-10.0, -10.0, -10.0};

  RecordingPolygonWriter unfiltered_writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(unfiltered_writer);
    SegmentMerger<PolygonRingAppender<RecordingPolygonWriter>,
                  FixedLevelRangeIterator>
        merger(appender, levels, /*polygonize=*/true);
    ContourGenerator<decltype(merger), FixedLevelRangeIterator> cg(
        3, 3, /*hasNoData=*/false, 0.0, merger, levels);
    EXPECT_EQ(CE_None, cg.feedLine(r0.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r1.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r2.data()));
  }
  ASSERT_EQ(4u, unfiltered_writer.polygons.size());
  EXPECT_DOUBLE_EQ(0.0, unfiltered_writer.polygons[0].level);
  EXPECT_FALSE(unfiltered_writer.polygons[0].parts.empty());
  EXPECT_DOUBLE_EQ(5.0, unfiltered_writer.polygons[1].level);
  EXPECT_FALSE(unfiltered_writer.polygons[1].parts.empty());
  EXPECT_DOUBLE_EQ(15.0, unfiltered_writer.polygons[2].level);
  EXPECT_FALSE(unfiltered_writer.polygons[2].parts.empty());
  EXPECT_DOUBLE_EQ(25.0, unfiltered_writer.polygons[3].level);
  EXPECT_FALSE(unfiltered_writer.polygons[3].parts.empty());

  RecordingPolygonWriter filtered_writer;
  {
    PolygonRingAppender<RecordingPolygonWriter> appender(filtered_writer);
    SegmentMerger<PolygonRingAppender<RecordingPolygonWriter>,
                  FixedLevelRangeIterator>
        merger(appender, levels, /*polygonize=*/true);
    merger.setSkipLevels({0, 3});
    ContourGenerator<decltype(merger), FixedLevelRangeIterator> cg(
        3, 3, /*hasNoData=*/false, 0.0, merger, levels);
    EXPECT_EQ(CE_None, cg.feedLine(r0.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r1.data()));
    EXPECT_EQ(CE_None, cg.feedLine(r2.data()));
  }
  // Skipped slots 0 and 3 still emit empty-part polygons because
  // SegmentMerger::emitLine_ clears the ring before calling addLine().
  ASSERT_EQ(4u, filtered_writer.polygons.size());
  EXPECT_DOUBLE_EQ(0.0, filtered_writer.polygons[0].level);
  EXPECT_THAT(filtered_writer.polygons[0].parts, IsEmpty());
  EXPECT_DOUBLE_EQ(5.0, filtered_writer.polygons[1].level);
  EXPECT_FALSE(filtered_writer.polygons[1].parts.empty());
  EXPECT_DOUBLE_EQ(15.0, filtered_writer.polygons[2].level);
  EXPECT_FALSE(filtered_writer.polygons[2].parts.empty());
  EXPECT_DOUBLE_EQ(25.0, filtered_writer.polygons[3].level);
  EXPECT_THAT(filtered_writer.polygons[3].parts, IsEmpty());
}

TEST(ContourGeneratorTest, NewContourGeneratorFactory) {
  IntervalLevelRangeIterator levels(/*offset=*/0.0, /*interval=*/5.0,
                                    /*minLevel=*/-Inf);
  RecordingLineWriter line_writer;
  {
    SegmentMerger<RecordingLineWriter, IntervalLevelRangeIterator> merger(
        line_writer, levels, /*polygonize=*/false);
    std::unique_ptr<
        ContourGenerator<decltype(merger), IntervalLevelRangeIterator>>
        cg(newContourGenerator(2, 2, /*hasNoData=*/false, 0.0, merger, levels));
    ASSERT_NE(nullptr, cg);
    constexpr std::array<double, 2> r0 = {0.0, 8.0};
    constexpr std::array<double, 2> r1 = {0.0, 8.0};
    EXPECT_EQ(CE_None, cg->feedLine(r0.data()));
    EXPECT_EQ(CE_None, cg->feedLine(r1.data()));
  }

  ASSERT_EQ(1u, line_writer.lines.size());
  EXPECT_DOUBLE_EQ(5.0, line_writer.lines[0].level);
  // Linear interpolation from x=0.5 (val 0) to x=1.5 (val 8) at level 5 ->
  // x = 0.5 + 5/8 = 1.125, spanning y=2.0..0.0 across the NaN border rows.
  EXPECT_THAT(line_writer.lines[0].points,
              ElementsAre(PointNear(1.125, 2.0), PointNear(1.125, 1.5),
                          PointNear(1.125, 0.5), PointNear(1.125, 0.0)));
}

TEST(ContourGeneratorTest, FromRasterNonCopyable) {
  using RasterCg = ContourGeneratorFromRaster<RecordingSegmentWriter,
                                              FixedLevelRangeIterator>;
  static_assert(!std::is_copy_constructible_v<RasterCg>);
  static_assert(!std::is_copy_assignable_v<RasterCg>);
  SUCCEED();
}

TEST_F(ContourGeneratorRasterTest, FromRasterProcessesMemBandWithoutProgress) {
  constexpr std::array<double, 9> kHill = {
      0.0, 0.0,  0.0,  // Row 0
      0.0, 10.0, 0.0,  // Row 1
      0.0, 0.0,  0.0,  // Row 2
  };
  GDALDatasetUniquePtr ds = CreateMemRaster(3, 3, kHill);
  ASSERT_NE(nullptr, ds);

  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), 0.0, 10.0);
  RecordingLineWriter line_writer;
  {
    SegmentMerger<RecordingLineWriter, FixedLevelRangeIterator> merger(
        line_writer, levels, /*polygonize=*/false);
    ContourGeneratorFromRaster<decltype(merger), FixedLevelRangeIterator> cg(
        GDALRasterBand::ToHandle(ds->GetRasterBand(1)), /*hasNoData=*/false,
        0.0, merger, levels);
    EXPECT_TRUE(cg.process());
  }

  ASSERT_EQ(1u, line_writer.lines.size());
  EXPECT_DOUBLE_EQ(5.0, line_writer.lines[0].level);
  EXPECT_THAT(line_writer.lines[0].points,
              ElementsAre(PointNear(2.0, 1.5, kFudgeTol),
                          PointNear(1.5, 2.0, kFudgeTol),
                          PointNear(1.0, 1.5, kFudgeTol),
                          PointNear(1.5, 1.0, kFudgeTol),
                          PointNear(2.0, 1.5, kFudgeTol)));
}

TEST_F(ContourGeneratorRasterTest, FromRasterReportsProgressAndSupportsNoData) {
  constexpr double kNoData = -9999.0;
  constexpr std::array<double, 9> kPixels = {
      kNoData, kNoData, kNoData,  // Row 0
      kNoData, 10.0,    0.0,      // Row 1
      kNoData, 0.0,     0.0,      // Row 2
  };
  GDALDatasetUniquePtr ds = CreateMemRaster(3, 3, kPixels);
  ASSERT_NE(nullptr, ds);

  struct ProgressState {
    std::vector<std::pair<double, std::string>> calls;
  } state;

  auto progress_cb = [](double complete, const char* msg, void* data) -> int {
    auto* s = static_cast<ProgressState*>(data);
    s->calls.emplace_back(complete, msg != nullptr ? msg : "");
    return TRUE;
  };

  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), 0.0, 10.0);
  RecordingSegmentWriter writer;
  ContourGeneratorFromRaster<RecordingSegmentWriter, FixedLevelRangeIterator>
      cg(GDALRasterBand::ToHandle(ds->GetRasterBand(1)), /*hasNoData=*/true,
         kNoData, writer, levels);

  EXPECT_TRUE(cg.process(progress_cb, &state));
  EXPECT_THAT(state.calls,
              ElementsAre(Pair(DoubleNear(0.0, 1e-12), "Processing line"),
                          Pair(DoubleNear(1.0 / 3.0, 1e-12), "Processing line"),
                          Pair(DoubleNear(2.0 / 3.0, 1e-12), "Processing line"),
                          Pair(DoubleNear(1.0, 1e-12), "")));
  // With row 0 and col 0 masked as NoData, all emitted segments lie inside the
  // valid [1.0, 3.0] x [1.0, 3.0] subgrid.
  ASSERT_FALSE(writer.segments.empty());
  for (size_t i = 0; i < writer.segments.size(); ++i) {
    EXPECT_GE(writer.segments[i].start.x, 1.0) << "at segment " << i;
    EXPECT_LE(writer.segments[i].start.x, 3.0) << "at segment " << i;
    EXPECT_GE(writer.segments[i].start.y, 1.0) << "at segment " << i;
    EXPECT_LE(writer.segments[i].start.y, 3.0) << "at segment " << i;
    EXPECT_GE(writer.segments[i].end.x, 1.0) << "at segment " << i;
    EXPECT_LE(writer.segments[i].end.x, 3.0) << "at segment " << i;
    EXPECT_GE(writer.segments[i].end.y, 1.0) << "at segment " << i;
    EXPECT_LE(writer.segments[i].end.y, 3.0) << "at segment " << i;
  }
}

TEST_F(ContourGeneratorRasterTest, FromRasterCancelsWhenProgressReturnsFalse) {
  constexpr std::array<double, 9> kPixels = {
      0.0, 0.0, 0.0,  // Row 0
      0.0, 5.0, 0.0,  // Row 1
      0.0, 0.0, 0.0,  // Row 2
  };
  GDALDatasetUniquePtr ds = CreateMemRaster(3, 3, kPixels);
  ASSERT_NE(nullptr, ds);

  std::vector<double> progress_values;
  auto cancel_cb = [](double complete, const char*, void* data) -> int {
    auto* vals = static_cast<std::vector<double>*>(data);
    vals->push_back(complete);
    return complete > 0.0 ? FALSE : TRUE;
  };

  constexpr std::array<double, 1> kLevels = {2.5};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), 0.0, 5.0);
  RecordingSegmentWriter writer;
  ContourGeneratorFromRaster<RecordingSegmentWriter, FixedLevelRangeIterator>
      cg(GDALRasterBand::ToHandle(ds->GetRasterBand(1)), /*hasNoData=*/false,
         0.0, writer, levels);

  EXPECT_FALSE(cg.process(cancel_cb, &progress_values));
  EXPECT_THAT(progress_values, ElementsAre(DoubleNear(0.0, 1e-12),
                                           DoubleNear(1.0 / 3.0, 1e-12)));
  EXPECT_EQ(1, writer.beginning_count);
  EXPECT_EQ(1, writer.end_count);
}

TEST(ContourGeneratorTest, FromRasterReturnsFalseOnBandReadError) {
  FailRasterBand fail_band(3, 3);
  constexpr std::array<double, 1> kLevels = {5.0};
  FixedLevelRangeIterator levels(kLevels.data(), kLevels.size(), 0.0, 10.0);
  RecordingSegmentWriter writer;
  ContourGeneratorFromRaster<RecordingSegmentWriter, FixedLevelRangeIterator>
      cg(GDALRasterBand::ToHandle(&fail_band), /*hasNoData=*/false, 0.0, writer,
         levels);

  CPLErrorReset();
  {
    WithQuietHandler quiet;
    EXPECT_FALSE(cg.process());
  }
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(0, writer.beginning_count);
  EXPECT_THAT(writer.segments, IsEmpty());
  CPLErrorReset();
}

// TODO(b/595283075): ContourGenerator::feedLine_ and
// ContourGeneratorFromRaster::process index `&previousLine_[0]` / `&line[0]`
// unconditionally, causing UB / libc++ bounds abort if width == 0.

}  // namespace
}  // namespace autotest2
