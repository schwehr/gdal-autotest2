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
// Tests ViewshedExecutor and Lines (alg/viewshed/viewshed_executor.h and
// alg/viewshed/viewshed_executor.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/viewshed_executor.h
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/viewshed_executor.cpp

#include "third_party/gdal/alg/viewshed/viewshed_executor.h"

#include <array>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/alg/viewshed/progress.h"
#include "third_party/gdal/alg/viewshed/util.h"
#include "third_party/gdal/alg/viewshed/viewshed_types.h"
#include "third_party/gdal/autotest2/cpp/alg/viewshed/viewshed_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_rasterband.h"
#include "third_party/gdal/ogr/ogr_spatialref.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_progress.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

using ::gdal::viewshed::CellMode;
using ::gdal::viewshed::Lines;
using ::gdal::viewshed::normalizeAngle;
using ::gdal::viewshed::Options;
using ::gdal::viewshed::OutputMode;
using ::gdal::viewshed::Progress;
using ::gdal::viewshed::ViewshedExecutor;
using ::gdal::viewshed::Window;
using ::testing::DoubleNear;
using ::testing::Each;
using ::testing::HasSubstr;

class ViewshedExecutorTest : public ::testing::Test {
 protected:
  void SetUp() override {
    GDALRegister_MEM();
    GDALRegister_GTiff();
  }
};

TEST_F(ViewshedExecutorTest, LinesConstructors) {
  const Lines empty_lines;
  EXPECT_TRUE(empty_lines.cur.empty());
  EXPECT_TRUE(empty_lines.result.empty());
  EXPECT_TRUE(empty_lines.prev.empty());
  EXPECT_TRUE(empty_lines.pitchMask.empty());

  const Lines sized_lines(5);
  EXPECT_EQ(5U, sized_lines.cur.size());
  EXPECT_EQ(5U, sized_lines.result.size());
  EXPECT_TRUE(sized_lines.prev.empty());
  EXPECT_TRUE(sized_lines.pitchMask.empty());
}

TEST_F(ViewshedExecutorTest, FlatTerrainNormalDemAndGroundModes) {
  const std::vector<double> dem(25, 10.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(5, 5, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);
  constexpr Window kExtent{0, 5, 0, 5};

  // Normal mode.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.observer.z = 5.0;
    opts.visibleVal = 200.0;
    opts.invisibleVal = 7.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::Normal;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    EXPECT_THAT(*pixels, Each(200));
  }

  // DEM mode: minimum target height from DEM equals terrain elevation 10.0.
  {
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, GDT_Float64, std::vector<double>(25, -1.0));
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.observer.z = 5.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::DEM;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    EXPECT_THAT(*pixels, Each(DoubleNear(10.0, 1e-12)));
  }

  // Ground mode: minimum target height from ground is 0.0 on flat terrain.
  {
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, GDT_Float64, std::vector<double>(25, -1.0));
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.observer.z = 5.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::Ground;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    EXPECT_THAT(*pixels, Each(DoubleNear(0.0, 1e-12)));
  }
}

TEST_F(ViewshedExecutorTest, WallObstructionAllFourDirectionsAndTargetHeight) {
  // Observer at (2, 2) at height 0; four cardinal walls of height 10 at
  // (1,2), (3,2), (2,1), (2,3) cast shadows requiring height 20 at distance 2.
  // Also place height 10 at (1,1) to test diagonal CalcHeightLine at (0,0).
  // clang-format off
  constexpr std::array<double, 25> kDem = {
      0.0,  0.0,  0.0,  0.0, 0.0,
      0.0, 10.0, 10.0,  0.0, 0.0,
      0.0, 10.0,  0.0, 10.0, 0.0,
      0.0,  0.0, 10.0,  0.0, 0.0,
      0.0,  0.0,  0.0,  0.0, 0.0,
  };
  // clang-format on
  GDALDatasetUniquePtr src_ds = CreateMemRaster(5, 5, GDT_Float64, kDem);
  ASSERT_NE(nullptr, src_ds);
  constexpr Window kExtent{0, 5, 0, 5};

  // Normal mode with targetHeight = 0: shadowed pixels are invisible (0).
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::Normal;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_EQ(0, (*pixels)[0 * 5 + 0]);  // NW diagonal behind (1,1)
    EXPECT_EQ(0, (*pixels)[0 * 5 + 2]);  // N behind (2,1)
    EXPECT_EQ(0, (*pixels)[2 * 5 + 0]);  // W behind (1,2)
    EXPECT_EQ(0, (*pixels)[2 * 5 + 4]);  // E behind (3,2)
    EXPECT_EQ(0, (*pixels)[4 * 5 + 2]);  // S behind (2,3)
    EXPECT_EQ(255, (*pixels)[1 * 5 + 1]);
    EXPECT_EQ(255, (*pixels)[2 * 5 + 2]);
    EXPECT_EQ(255, (*pixels)[4 * 5 + 4]);
  }

  // Normal mode with targetHeight = 20.0 makes all distance-2 shadows visible.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.targetHeight = 20.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::Normal;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_EQ(255, (*pixels)[0 * 5 + 0]);
    EXPECT_EQ(255, (*pixels)[0 * 5 + 2]);
    EXPECT_EQ(255, (*pixels)[2 * 5 + 0]);
    EXPECT_EQ(255, (*pixels)[2 * 5 + 4]);
    EXPECT_EQ(255, (*pixels)[4 * 5 + 2]);
  }

  // Ground and DEM modes both report 20.0 at those zero-elevation shadowed
  // cells, while diverging on elevated wall cells such as (2, 1).
  for (OutputMode mode : {OutputMode::DEM, OutputMode::Ground}) {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Float64, {});
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.curveCoeff = 0.0;
    opts.outputMode = mode;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_DOUBLE_EQ(20.0, (*pixels)[0 * 5 + 0]);
    EXPECT_DOUBLE_EQ(20.0, (*pixels)[0 * 5 + 2]);
    EXPECT_DOUBLE_EQ(20.0, (*pixels)[2 * 5 + 0]);
    EXPECT_DOUBLE_EQ(20.0, (*pixels)[2 * 5 + 4]);
    EXPECT_DOUBLE_EQ(20.0, (*pixels)[4 * 5 + 2]);
    EXPECT_DOUBLE_EQ(mode == OutputMode::DEM ? 10.0 : 0.0,
                     (*pixels)[1 * 5 + 2]);
  }
}

TEST_F(ViewshedExecutorTest, CellModesDivergeAnalytically) {
  // Case 1 (Edge < Diagonal): observer at (0, 0), elevation 0.
  // At (2, 1) (nXOffset=2 > nYOffset=1):
  //   dfLastPrev=(1,0)=0, dfLast=(2,0)=10, dfThisPrev=(1,1)=4.
  //   Edge = (0*1 + 4*(2-1))/(2-1) = 4.0
  //   Diagonal = (4*2 + 10*1)/(2+1-1) = 9.0
  // Symmetrically at (1, 2) (nXOffset=1 < nYOffset=2):
  //   dfLastPrev=(0,1)=0, dfThisPrev=(0,2)=10, dfLast=(1,1)=4.
  //   Edge = 4.0, Diagonal = 9.0.
  // Set (2,1) and (1,2) to height 6.0 so Edge/Min see them, Diagonal/Max don't.
  // clang-format off
  constexpr std::array<double, 9> kEdgeLtDiagDem = {
       0.0,  0.0, 10.0,
       0.0,  4.0,  6.0,
      10.0,  6.0,  0.0,
  };
  // Case 2 (Diagonal < Edge): observer at (0, 0), elevation 0, spike (2,1)=10.
  // Row 1 gives Z(3,1)=10 identically across all 4 modes. At (3, 2)
  // (nXOffset=3, nYOffset=2, dfThisPrev=(2,2)=0, dfLast=(3,1)=10,
  // dfLastPrev=(2,1)=10):
  //   Edge = (10*2 + 0*1)/(3-1) = 10.0
  //   Diagonal = (0*3 + 10*2)/(3+2-1) = 5.0
  // Set (3,2)=7.0 so Diagonal/Min see it while Edge/Max don't, giving all four
  // CellMode values pairwise-distinct outputs across Cases 1 and 2.
  constexpr std::array<double, 12> kDiagLtEdgeDem = {
      0.0, 0.0,  0.0, 0.0,
      0.0, 0.0, 10.0, 0.0,
      0.0, 0.0,  0.0, 7.0,
  };
  // clang-format on
  GDALDatasetUniquePtr src_edge_lt_diag =
      CreateMemRaster(3, 3, GDT_Float64, kEdgeLtDiagDem);
  GDALDatasetUniquePtr src_diag_lt_edge =
      CreateMemRaster(4, 3, GDT_Float64, kDiagLtEdgeDem);
  ASSERT_NE(nullptr, src_edge_lt_diag);
  ASSERT_NE(nullptr, src_diag_lt_edge);
  constexpr Window kExtent3x3{0, 3, 0, 3};
  constexpr Window kExtent4x3{0, 4, 0, 3};

  struct ModeExpectation {
    CellMode mode;
    uint8_t edge_lt_diag_vis;
    double edge_lt_diag_ground;
    uint8_t diag_lt_edge_vis;
    double diag_lt_edge_ground;
  };
  constexpr ModeExpectation kCases[] = {
      {.mode = CellMode::Edge,
       .edge_lt_diag_vis = 255,
       .edge_lt_diag_ground = 0.0,
       .diag_lt_edge_vis = 0,
       .diag_lt_edge_ground = 3.0},
      {.mode = CellMode::Diagonal,
       .edge_lt_diag_vis = 0,
       .edge_lt_diag_ground = 3.0,
       .diag_lt_edge_vis = 255,
       .diag_lt_edge_ground = 0.0},
      {.mode = CellMode::Min,
       .edge_lt_diag_vis = 255,
       .edge_lt_diag_ground = 0.0,
       .diag_lt_edge_vis = 255,
       .diag_lt_edge_ground = 0.0},
      {.mode = CellMode::Max,
       .edge_lt_diag_vis = 0,
       .edge_lt_diag_ground = 3.0,
       .diag_lt_edge_vis = 0,
       .diag_lt_edge_ground = 3.0},
  };

  for (const auto& tc : kCases) {
    // Case 1 (3x3, Edge < Diagonal): Normal and Ground modes.
    {
      GDALDatasetUniquePtr dst_ds =
          CreateMemRaster(3, 3, GDT_Byte, std::vector<double>(9, 123.0));
      ASSERT_NE(nullptr, dst_ds);
      Options opts;
      opts.curveCoeff = 0.0;
      opts.cellMode = tc.mode;
      opts.outputMode = OutputMode::Normal;
      Progress progress(GDALDummyProgress, nullptr, 3);
      ViewshedExecutor executor(*src_edge_lt_diag->GetRasterBand(1),
                                *dst_ds->GetRasterBand(1), 0, 0, kExtent3x3,
                                kExtent3x3, opts, progress, true);
      ASSERT_TRUE(executor.run());
      auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
      ASSERT_TRUE(pixels.has_value());
      ASSERT_EQ(9U, pixels->size());
      EXPECT_EQ(tc.edge_lt_diag_vis, (*pixels)[1 * 3 + 2]);
      EXPECT_EQ(tc.edge_lt_diag_vis, (*pixels)[2 * 3 + 1]);
    }
    {
      GDALDatasetUniquePtr dst_ds =
          CreateMemRaster(3, 3, GDT_Float64, std::vector<double>(9, -99.0));
      ASSERT_NE(nullptr, dst_ds);
      Options opts;
      opts.curveCoeff = 0.0;
      opts.cellMode = tc.mode;
      opts.outputMode = OutputMode::Ground;
      Progress progress(GDALDummyProgress, nullptr, 3);
      ViewshedExecutor executor(*src_edge_lt_diag->GetRasterBand(1),
                                *dst_ds->GetRasterBand(1), 0, 0, kExtent3x3,
                                kExtent3x3, opts, progress, true);
      ASSERT_TRUE(executor.run());
      auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
      ASSERT_TRUE(pixels.has_value());
      ASSERT_EQ(9U, pixels->size());
      EXPECT_DOUBLE_EQ(tc.edge_lt_diag_ground, (*pixels)[1 * 3 + 2]);
      EXPECT_DOUBLE_EQ(tc.edge_lt_diag_ground, (*pixels)[2 * 3 + 1]);
    }
    // Case 2 (4x3, Diagonal < Edge): Normal and Ground modes.
    {
      GDALDatasetUniquePtr dst_ds =
          CreateMemRaster(4, 3, GDT_Byte, std::vector<double>(12, 123.0));
      ASSERT_NE(nullptr, dst_ds);
      Options opts;
      opts.curveCoeff = 0.0;
      opts.cellMode = tc.mode;
      opts.outputMode = OutputMode::Normal;
      Progress progress(GDALDummyProgress, nullptr, 3);
      ViewshedExecutor executor(*src_diag_lt_edge->GetRasterBand(1),
                                *dst_ds->GetRasterBand(1), 0, 0, kExtent4x3,
                                kExtent4x3, opts, progress, true);
      ASSERT_TRUE(executor.run());
      auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
      ASSERT_TRUE(pixels.has_value());
      ASSERT_EQ(12U, pixels->size());
      EXPECT_EQ(tc.diag_lt_edge_vis, (*pixels)[2 * 4 + 3]);
    }
    {
      GDALDatasetUniquePtr dst_ds =
          CreateMemRaster(4, 3, GDT_Float64, std::vector<double>(12, -99.0));
      ASSERT_NE(nullptr, dst_ds);
      Options opts;
      opts.curveCoeff = 0.0;
      opts.cellMode = tc.mode;
      opts.outputMode = OutputMode::Ground;
      Progress progress(GDALDummyProgress, nullptr, 3);
      ViewshedExecutor executor(*src_diag_lt_edge->GetRasterBand(1),
                                *dst_ds->GetRasterBand(1), 0, 0, kExtent4x3,
                                kExtent4x3, opts, progress, true);
      ASSERT_TRUE(executor.run());
      auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
      ASSERT_TRUE(pixels.has_value());
      ASSERT_EQ(12U, pixels->size());
      EXPECT_DOUBLE_EQ(tc.diag_lt_edge_ground, (*pixels)[2 * 4 + 3]);
    }
  }
}

TEST_F(ViewshedExecutorTest, CurvatureAdjustmentWithSphereAndLocalSrs) {
  constexpr std::array<double, 6> kGt = {0.0, 10.0, 0.0, 50.0, 0.0, -10.0};
  const std::vector<double> dem(25, 0.0);
  constexpr Window kExtent{0, 5, 0, 5};

  // ViewshedExecutor::calcHeightAdjFactor() reads the SRS from dstBand (not
  // srcBand), so attach the SRS to dst_ds as createOutputDataset() does.
  // Spherical SRS with semiMajor = 100.0, curveCoeff = 1.0 ->
  // m_dfHeightAdjFactor = 1.0 / 200.0 = 0.005.
  // Along row y=2 from observer (0,2):
  //   x=1 (d=10): adj = -0.5
  //   x=2 (d=20): adj = -2.0, required sightline = CalcHeightLine(2, -0.5) =
  //   -1.0
  // Ground output at (2, 2) = -1.0 - (-2.0) = 1.0.
  {
    const OGRSpatialReference sphere = MakeSphereSrs("TinySphere", 100.0);
    GDALDatasetUniquePtr src_ds =
        CreateMemRaster(5, 5, GDT_Float64, dem, kGt, &sphere);
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(
        5, 5, GDT_Float64, std::vector<double>(25, -99.0), kGt, &sphere);
    ASSERT_NE(nullptr, src_ds);
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.curveCoeff = 1.0;
    opts.outputMode = OutputMode::Ground;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 0, 2, kExtent, kExtent,
                              opts, progress, true);
    CPLErrorReset();
    ASSERT_TRUE(executor.run());
    EXPECT_EQ(CE_None, CPLGetLastErrorType());
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_THAT((*pixels)[2 * 5 + 1], DoubleNear(0.0, 1e-12));
    EXPECT_THAT((*pixels)[2 * 5 + 2], DoubleNear(1.0, 1e-12));
  }

  // LocalCS SRS has no ellipsoid -> GetSemiMajor fails -> adjFactor = 0.
  {
    OGRSpatialReference local_srs;
    local_srs.SetLocalCS("Engineering");
    GDALDatasetUniquePtr src_ds =
        CreateMemRaster(5, 5, GDT_Float64, dem, kGt, &local_srs);
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(
        5, 5, GDT_Float64, std::vector<double>(25, -99.0), kGt, &local_srs);
    ASSERT_NE(nullptr, src_ds);
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.curveCoeff = 1.0;
    opts.outputMode = OutputMode::Ground;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 0, 2, kExtent, kExtent,
                              opts, progress, true);
    {
      // GetSemiMajor() on an engineering LocalCS emits expected PROJ errors.
      absl::Cleanup reset_error = [] { CPLErrorReset(); };
      WithQuietHandler quiet;
      CPLErrorReset();
      ASSERT_TRUE(executor.run());
    }
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    EXPECT_THAT(*pixels, Each(DoubleNear(0.0, 1e-12)));
  }
}

TEST_F(ViewshedExecutorTest, MinAndMaxDistanceMaskingAndRotatedGeoTransform) {
  const std::vector<double> dem(49, 0.0);
  constexpr Window kExtent{0, 7, 0, 7};

  // Ring masking: minDistance = 1.5, maxDistance = 2.5.
  {
    GDALDatasetUniquePtr src_ds = CreateMemRaster(7, 7, GDT_Float64, dem);
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(7, 7, GDT_Byte, {});
    ASSERT_NE(nullptr, src_ds);
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.observer.z = 5.0;
    opts.minDistance = 1.5;
    opts.maxDistance = 2.5;
    opts.visibleVal = 255.0;
    opts.outOfRangeVal = 99.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 7);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 3, 3, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(49U, pixels->size());
    for (int y = 0; y < 7; ++y) {
      for (int x = 0; x < 7; ++x) {
        const double d2 = (x - 3) * (x - 3) + (y - 3) * (y - 3);
        const uint8_t expected =
            (d2 >= 1.5 * 1.5 && d2 <= 2.5 * 2.5) ? 255 : 99;
        EXPECT_EQ(expected, (*pixels)[y * 7 + x])
            << "at (" << x << ", " << y << ")";
      }
    }
  }

  // 90-degree rotated geotransform exercises m_gt[2] and m_gt[4].
  {
    constexpr std::array<double, 6> kRotatedGt = {0.0, 0.0,  2.0,
                                                  0.0, -2.0, 0.0};
    GDALDatasetUniquePtr src_ds =
        CreateMemRaster(7, 7, GDT_Float64, dem, kRotatedGt);
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(7, 7, GDT_Byte, {}, kRotatedGt);
    ASSERT_NE(nullptr, src_ds);
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.observer.z = 5.0;
    opts.maxDistance = 4.0;
    opts.visibleVal = 255.0;
    opts.outOfRangeVal = 77.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 7);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 3, 3, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(49U, pixels->size());
    EXPECT_EQ(255, (*pixels)[3 * 7 + 5]);  // Distance 4.0.
    EXPECT_EQ(77, (*pixels)[3 * 7 + 6]);   // Distance 6.0.
    EXPECT_EQ(255, (*pixels)[5 * 7 + 3]);  // Distance 4.0.
    EXPECT_EQ(77, (*pixels)[6 * 7 + 3]);   // Distance 6.0.
  }
}

TEST_F(ViewshedExecutorTest, PitchMaskingLowHighAndBoth) {
  // Observer at (2, 2), z=0:
  // - (1, 2) = -5.0 (firstLine) and (2, 1) = -5.0 (upward processLine) are at
  //   pitch ~ -78.7 deg; (2, 0) = 0.0 behind (2, 1) verifies upward pitchMask
  //   reset between rows.
  // - (3, 2) = +5.0 (firstLine, ~78.7 deg) and (3, 3) = +5.0 (downward
  //   processLine, ~74.2 deg) exceed +45 deg; (3, 4) = 0.0 behind (3, 3) is
  //   shadowed (invisible 0) and must not inherit a stale pitchMask (66).
  // - (2, 4) = +1.0 (~26.6 deg) stays unmasked in [-10, 45].
  // clang-format off
  constexpr std::array<double, 25> kDem = {
      0.0,  0.0,  0.0, 0.0, 0.0,
      0.0,  0.0, -5.0, 0.0, 0.0,
      0.0, -5.0,  0.0, 5.0, 0.0,
      0.0,  0.0,  0.0, 5.0, 0.0,
      0.0,  0.0,  1.0, 0.0, 0.0,
  };
  // clang-format on
  GDALDatasetUniquePtr src_ds = CreateMemRaster(5, 5, GDT_Float64, kDem);
  ASSERT_NE(nullptr, src_ds);
  constexpr Window kExtent{0, 5, 0, 5};

  // Low pitch in Normal mode masks negative cells on firstLine and processLine
  // while leaving (2, 0) behind (2, 1) visible after per-row pitchMask reset.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.lowPitch = 0.0;
    opts.visibleVal = 255.0;
    opts.outOfRangeVal = 88.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_EQ(88, (*pixels)[2 * 5 + 1]);   // firstLine masked.
    EXPECT_EQ(88, (*pixels)[1 * 5 + 2]);   // upward processLine masked.
    EXPECT_EQ(255, (*pixels)[0 * 5 + 2]);  // unmasked after row reset.
    EXPECT_EQ(255, (*pixels)[2 * 5 + 3]);
  }

  // Low pitch (-45 deg) in Ground mode: at distance 1, dfZMask = -1.0, so
  // adjustment = -1.0 - (-5.0) = 4.0 (exercises non-zero dfDist * m_lowTanPitch
  // into a non-zero sentinel-initialized destination band).
  {
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, GDT_Float64, std::vector<double>(25, -99.0));
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.lowPitch = -45.0;
    opts.outOfRangeVal = 88.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::Ground;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_THAT((*pixels)[2 * 5 + 1], DoubleNear(4.0, 1e-12));
    EXPECT_THAT((*pixels)[1 * 5 + 2], DoubleNear(4.0, 1e-12));
    EXPECT_THAT((*pixels)[0 * 5 + 2], DoubleNear(0.0, 1e-12));
  }

  // Low pitch (-45 deg) in DEM mode adds adjustment (+4.0) to DEM base (-5.0)
  // -> -1.0, while unmasked cells keep their DEM base (0.0 and 5.0).
  {
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, GDT_Float64, std::vector<double>(25, -99.0));
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.lowPitch = -45.0;
    opts.outOfRangeVal = 88.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::DEM;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_THAT((*pixels)[2 * 5 + 1], DoubleNear(-1.0, 1e-12));
    EXPECT_THAT((*pixels)[1 * 5 + 2], DoubleNear(-1.0, 1e-12));
    EXPECT_THAT((*pixels)[0 * 5 + 2], DoubleNear(0.0, 1e-12));
    EXPECT_THAT((*pixels)[2 * 5 + 3], DoubleNear(5.0, 1e-12));
  }

  // High pitch in Ground mode writes outOfRangeVal (88.0) via +inf mask.
  {
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, GDT_Float64, std::vector<double>(25, -99.0));
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.highPitch = 45.0;
    opts.outOfRangeVal = 88.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = OutputMode::Ground;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_THAT((*pixels)[2 * 5 + 3], DoubleNear(88.0, 1e-12));
    EXPECT_THAT((*pixels)[3 * 5 + 3], DoubleNear(88.0, 1e-12));
    EXPECT_THAT((*pixels)[4 * 5 + 2], DoubleNear(0.0, 1e-12));
  }

  // Combined lowPitch = -10 deg and highPitch = 45 deg in Normal mode verifies
  // firstLine, upward/downward processLine, and both per-row pitchMask resets.
  {
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, GDT_Byte, std::vector<double>(25, 123.0));
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.lowPitch = -10.0;
    opts.highPitch = 45.0;
    opts.visibleVal = 255.0;
    opts.invisibleVal = 0.0;
    opts.outOfRangeVal = 66.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_EQ(66, (*pixels)[2 * 5 + 1]);   // firstLine below -10 deg.
    EXPECT_EQ(66, (*pixels)[1 * 5 + 2]);   // upward processLine below -10 deg.
    EXPECT_EQ(255, (*pixels)[0 * 5 + 2]);  // upward row reset unmasked.
    EXPECT_EQ(66, (*pixels)[2 * 5 + 3]);   // firstLine above +45 deg.
    EXPECT_EQ(66, (*pixels)[3 * 5 + 3]);  // downward processLine above +45 deg.
    EXPECT_EQ(0, (*pixels)[4 * 5 + 3]);   // shadowed, NOT stale pitchMask 66.
    EXPECT_EQ(255, (*pixels)[4 * 5 + 2]);  // +26.6 deg is in [-10, 45].
  }
}

TEST_F(ViewshedExecutorTest, AngleMaskingAllQuadrantsAndWraparound) {
  const std::vector<double> dem(49, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(7, 7, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);
  constexpr Window kExtent{0, 7, 0, 7};

  struct WedgeCase {
    double start_deg;
    double end_deg;
    int expected_visible_x;
    int expected_visible_y;
    int expected_masked_x;
    int expected_masked_y;
    uint8_t cardinal_val;
    bool check_notch_neighbors;
  };
  constexpr WedgeCase kCases[] = {
      // Narrow Q1, Q2, Q3, Q4 wedges (cardinal rays outside wedge -> 44).
      {.start_deg = 15.0,
       .end_deg = 75.0,
       .expected_visible_x = 5,
       .expected_visible_y = 1,
       .expected_masked_x = 1,
       .expected_masked_y = 5,
       .cardinal_val = 44,
       .check_notch_neighbors = false},
      {.start_deg = 285.0,
       .end_deg = 345.0,
       .expected_visible_x = 1,
       .expected_visible_y = 1,
       .expected_masked_x = 5,
       .expected_masked_y = 5,
       .cardinal_val = 44,
       .check_notch_neighbors = false},
      {.start_deg = 195.0,
       .end_deg = 255.0,
       .expected_visible_x = 1,
       .expected_visible_y = 5,
       .expected_masked_x = 5,
       .expected_masked_y = 1,
       .cardinal_val = 44,
       .check_notch_neighbors = false},
      {.start_deg = 105.0,
       .end_deg = 165.0,
       .expected_visible_x = 5,
       .expected_visible_y = 5,
       .expected_masked_x = 1,
       .expected_masked_y = 1,
       .cardinal_val = 44,
       .check_notch_neighbors = false},
      // Complementary (wide) wedges exercising startAngleX > endAngleX notch
      // masking across all 4 quadrants: cardinals and immediate horizontal
      // neighbors of the masked pixel in the same quadrant stay visible (255).
      {.start_deg = 60.0,
       .end_deg = 30.0,
       .expected_visible_x = 1,
       .expected_visible_y = 5,
       .expected_masked_x = 5,
       .expected_masked_y = 1,
       .cardinal_val = 255,
       .check_notch_neighbors = true},
      {.start_deg = 330.0,
       .end_deg = 300.0,
       .expected_visible_x = 5,
       .expected_visible_y = 5,
       .expected_masked_x = 1,
       .expected_masked_y = 1,
       .cardinal_val = 255,
       .check_notch_neighbors = true},
      {.start_deg = 240.0,
       .end_deg = 210.0,
       .expected_visible_x = 5,
       .expected_visible_y = 1,
       .expected_masked_x = 1,
       .expected_masked_y = 5,
       .cardinal_val = 255,
       .check_notch_neighbors = true},
      {.start_deg = 150.0,
       .end_deg = 120.0,
       .expected_visible_x = 1,
       .expected_visible_y = 1,
       .expected_masked_x = 5,
       .expected_masked_y = 5,
       .cardinal_val = 255,
       .check_notch_neighbors = true},
  };

  for (const auto& tc : kCases) {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(7, 7, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.observer.z = 5.0;
    opts.startAngle = normalizeAngle(tc.start_deg);
    opts.endAngle = normalizeAngle(tc.end_deg);
    opts.visibleVal = 255.0;
    opts.outOfRangeVal = 44.0;
    opts.curveCoeff = 0.0;

    Progress progress(GDALDummyProgress, nullptr, 7);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 3, 3, kExtent, kExtent,
                              opts, progress, true);
    ASSERT_TRUE(executor.run());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(49U, pixels->size());
    EXPECT_EQ(255, (*pixels)[3 * 7 + 3])
        << "observer for [" << tc.start_deg << ", " << tc.end_deg << "]";
    EXPECT_EQ(255, (*pixels)[tc.expected_visible_y * 7 + tc.expected_visible_x])
        << "for [" << tc.start_deg << ", " << tc.end_deg << "]";
    EXPECT_EQ(44, (*pixels)[tc.expected_masked_y * 7 + tc.expected_masked_x])
        << "for [" << tc.start_deg << ", " << tc.end_deg << "]";
    // Verify all 4 cardinal rays (maskInitial and nLine == m_nY branches).
    EXPECT_EQ(tc.cardinal_val, (*pixels)[0 * 7 + 3])
        << "North for [" << tc.start_deg << ", " << tc.end_deg << "]";
    EXPECT_EQ(tc.cardinal_val, (*pixels)[3 * 7 + 6])
        << "East for [" << tc.start_deg << ", " << tc.end_deg << "]";
    EXPECT_EQ(tc.cardinal_val, (*pixels)[6 * 7 + 3])
        << "South for [" << tc.start_deg << ", " << tc.end_deg << "]";
    EXPECT_EQ(tc.cardinal_val, (*pixels)[3 * 7 + 0])
        << "West for [" << tc.start_deg << ", " << tc.end_deg << "]";
    if (tc.check_notch_neighbors) {
      EXPECT_EQ(
          255, (*pixels)[tc.expected_masked_y * 7 + (tc.expected_masked_x - 1)])
          << "left of notch for [" << tc.start_deg << ", " << tc.end_deg << "]";
      EXPECT_EQ(
          255, (*pixels)[tc.expected_masked_y * 7 + (tc.expected_masked_x + 1)])
          << "right of notch for [" << tc.start_deg << ", " << tc.end_deg
          << "]";
    }
  }
}

TEST_F(ViewshedExecutorTest, ObserverOnRightEdgeAndOutsideOtherSides) {
  const std::vector<double> dem(25, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(5, 5, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);
  constexpr Window kExtent{0, 5, 0, 5};

  struct ObserverCase {
    int obs_x;
    int obs_y;
    OutputMode mode;
    double max_distance;
  };
  constexpr ObserverCase kCases[] = {
      {.obs_x = 2,
       .obs_y = -2,
       .mode = OutputMode::Normal,
       .max_distance = 0.0},
      {.obs_x = 2,
       .obs_y = -2,
       .mode = OutputMode::Ground,
       .max_distance = 2.5},
      {.obs_x = 2, .obs_y = 6, .mode = OutputMode::Normal, .max_distance = 0.0},
      {.obs_x = -1,
       .obs_y = 2,
       .mode = OutputMode::Normal,
       .max_distance = 0.0},
      {.obs_x = -1,
       .obs_y = 2,
       .mode = OutputMode::Ground,
       .max_distance = 0.0},
      // TODO(b/594848049): Use obs_x = 4 (right edge) rather than obs_x >= 5
      // because right-outside observers trigger OOB iterator UB in
      // maskLineRight (unfixed upstream as of GDAL master ab8058bdb9,
      // 2026-12-08).
      {.obs_x = 4, .obs_y = 2, .mode = OutputMode::Normal, .max_distance = 0.0},
      {.obs_x = 4, .obs_y = 2, .mode = OutputMode::Ground, .max_distance = 0.0},
  };

  for (const auto& tc : kCases) {
    const GDALDataType dtype =
        tc.mode == OutputMode::Normal ? GDT_Byte : GDT_Float64;
    const double sentinel = tc.mode == OutputMode::Normal ? 123.0 : -99.0;
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, dtype, std::vector<double>(25, sentinel));
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.observer.z = 5.0;
    opts.maxDistance = tc.max_distance;
    opts.visibleVal = 255.0;
    opts.outOfRangeVal = 33.0;
    opts.curveCoeff = 0.0;
    opts.outputMode = tc.mode;

    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), tc.obs_x, tc.obs_y,
                              kExtent, kExtent, opts, progress, true);
    ASSERT_TRUE(executor.run());
    if (tc.mode == OutputMode::Normal) {
      auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
      ASSERT_TRUE(pixels.has_value());
      ASSERT_EQ(25U, pixels->size());
      EXPECT_THAT(*pixels, Each(255));
    } else {
      auto pixels = ReadBandAsDoubles(dst_ds->GetRasterBand(1));
      ASSERT_TRUE(pixels.has_value());
      ASSERT_EQ(25U, pixels->size());
      // Ground mode at y=0 for obs=(2,-2) with max_distance=2.5: corners (0,0)
      // and (4,0) are at distance sqrt(8) > 2.5 -> outOfRangeVal (33.0), while
      // (2,0) (dist 2.0) and (2,1) (dist 3.0 > 2.5) check subsequent lines too.
      if (tc.max_distance > 0.0) {
        EXPECT_DOUBLE_EQ(33.0, (*pixels)[0 * 5 + 0]);
        EXPECT_DOUBLE_EQ(0.0, (*pixels)[0 * 5 + 2]);
        EXPECT_DOUBLE_EQ(33.0, (*pixels)[0 * 5 + 4]);
        EXPECT_DOUBLE_EQ(33.0, (*pixels)[1 * 5 + 2]);
      } else {
        EXPECT_THAT(*pixels, Each(DoubleNear(0.0, 1e-12)));
      }
    }
  }
}

TEST_F(ViewshedExecutorTest, NoDataAndNaNDetection) {
  constexpr Window kExtent{0, 5, 0, 5};
  absl::Cleanup reset_error = [] { CPLErrorReset(); };

  // Clean DEM (both without nodata metadata and with unmatched nodata value)
  // leaves hasFoundNoData() == false and emits no warning.
  for (std::optional<double> nodata :
       {std::optional<double>{std::nullopt}, std::optional<double>{-9999.0}}) {
    const std::vector<double> clean_dem(25, 0.0);
    GDALDatasetUniquePtr src_clean = CreateMemRaster(
        5, 5, GDT_Float64, clean_dem, std::nullopt, nullptr, nodata);
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, src_clean);
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.observer.z = 5.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_clean->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    CPLErrorReset();
    ASSERT_TRUE(executor.run());
    EXPECT_FALSE(executor.hasFoundNoData());
    EXPECT_EQ(CE_None, CPLGetLastErrorType());
  }

  // Place nodata/NaN on observer row y=2 so it is detected synchronously in
  // processFirstLine (avoiding upstream non-atomic m_hasFoundNoData TSan race).
  std::vector<double> nodata_dem(25, 0.0);
  nodata_dem[2 * 5 + 4] = -9999.0;
  GDALDatasetUniquePtr src_nodata = CreateMemRaster(
      5, 5, GDT_Float64, nodata_dem, std::nullopt, nullptr, -9999.0);
  ASSERT_NE(nullptr, src_nodata);

  // emitWarningIfNoData = true emits CE_Warning.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.observer.z = 5.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_nodata->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    {
      WithQuietHandler quiet;
      CPLErrorReset();
      ASSERT_TRUE(executor.run());
      EXPECT_EQ(CE_Warning, CPLGetLastErrorType());
      EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
      EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("Nodata value found"));
      CPLErrorReset();
    }
    EXPECT_TRUE(executor.hasFoundNoData());
  }

  // emitWarningIfNoData = false suppresses CE_Warning.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    Options opts;
    opts.observer.z = 5.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_nodata->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, false);
    CPLErrorReset();
    ASSERT_TRUE(executor.run());
    EXPECT_TRUE(executor.hasFoundNoData());
    EXPECT_EQ(CE_None, CPLGetLastErrorType());
  }

  // NaN input without nodata metadata still triggers detection.
  {
    std::vector<double> nan_dem(25, 0.0);
    nan_dem[2 * 5 + 0] = std::numeric_limits<double>::quiet_NaN();
    GDALDatasetUniquePtr src_nan = CreateMemRaster(5, 5, GDT_Float64, nan_dem);
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, src_nan);
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.observer.z = 5.0;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_nan->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    {
      WithQuietHandler quiet;
      CPLErrorReset();
      ASSERT_TRUE(executor.run());
      EXPECT_EQ(CE_Warning, CPLGetLastErrorType());
      EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
      EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("Nodata value found"));
      CPLErrorReset();
    }
    EXPECT_TRUE(executor.hasFoundNoData());
  }

  // Non-Float64 (GDT_Int16) DEM exercises RasterIO double-widening for both
  // terrain occlusion and nodata matching.
  {
    std::vector<double> int16_dem(25, 0.0);
    int16_dem[2 * 5 + 0] = -32768.0;  // Nodata on observer row y=2.
    int16_dem[2 * 5 + 3] = 10.0;      // Wall at (3, 2) shadows (4, 2).
    GDALDatasetUniquePtr src_int16 = CreateMemRaster(
        5, 5, GDT_Int16, int16_dem, std::nullopt, nullptr, -32768.0);
    GDALDatasetUniquePtr dst_ds =
        CreateMemRaster(5, 5, GDT_Byte, std::vector<double>(25, 123.0));
    ASSERT_NE(nullptr, src_int16);
    ASSERT_NE(nullptr, dst_ds);

    Options opts;
    opts.curveCoeff = 0.0;
    Progress progress(GDALDummyProgress, nullptr, 5);
    ViewshedExecutor executor(*src_int16->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 2, 2, kExtent, kExtent,
                              opts, progress, true);
    {
      WithQuietHandler quiet;
      CPLErrorReset();
      ASSERT_TRUE(executor.run());
      EXPECT_EQ(CE_Warning, CPLGetLastErrorType());
      EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
      EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("Nodata value found"));
      CPLErrorReset();
    }
    EXPECT_TRUE(executor.hasFoundNoData());
    auto pixels = ReadBandAsBytes(dst_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    EXPECT_EQ(255, (*pixels)[2 * 5 + 3]);  // Wall top visible.
    EXPECT_EQ(0, (*pixels)[2 * 5 + 4]);    // Shadowed behind wall.
  }
}

TEST_F(ViewshedExecutorTest, ReadWriteAndProgressErrors) {
  constexpr char kDir[] = "/vsimem/viewshed_executor_test/ro";
  constexpr char kRoPath[] = "/vsimem/viewshed_executor_test/ro/readonly.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };
  absl::Cleanup reset_error = [] { CPLErrorReset(); };

  const std::vector<double> dem(9, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(3, 3, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);

  // 1. readLine failure on first line (outExtent wider than srcBand).
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(5, 3, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    constexpr Window kWideExtent{0, 5, 0, 3};
    Options opts;
    Progress progress(GDALDummyProgress, nullptr, 3);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 1, 1, kWideExtent,
                              kWideExtent, opts, progress, false);
    WithQuietHandler quiet;
    CPLErrorReset();
    EXPECT_FALSE(executor.run());
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("RasterIO error when reading"));
    CPLErrorReset();
  }

  // 2. writeLine failure on read-only GTiff destination band.
  {
    constexpr std::array<double, 6> kGt = {0.0, 1.0, 0.0, 3.0, 0.0, -1.0};
    ASSERT_TRUE(CreateVsiTiffRaster(kRoPath, 3, 3, dem, kGt));
    GDALDatasetUniquePtr ro_ds(
        GDALDataset::Open(kRoPath, GDAL_OF_READONLY | GDAL_OF_RASTER));
    ASSERT_NE(nullptr, ro_ds);
    GDALRasterBand* ro_band = ro_ds->GetRasterBand(1);
    ASSERT_NE(nullptr, ro_band);

    constexpr Window kExtent{0, 3, 0, 3};
    Options opts;
    Progress progress(GDALDummyProgress, nullptr, 3);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1), *ro_band, 1, 1,
                              kExtent, kExtent, opts, progress, false);
    WithQuietHandler quiet;
    CPLErrorReset();
    EXPECT_FALSE(executor.run());
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("RasterIO error when writing"));
    CPLErrorReset();
  }

  // Captures CPLError calls from CPLWorkerThreadPool worker threads, which do
  // not inherit the main thread's thread-local CPLPushErrorHandler stack.
  struct ScopedGlobalErrorCapture {
    struct Record {
      CPLErr err_class;
      CPLErrorNum err_num;
      std::string msg;
    };
    std::mutex mutex;  // NOLINT
    std::vector<Record> records;
    void* old_user_data = nullptr;
    CPLErrorHandler old_handler = nullptr;

    ScopedGlobalErrorCapture() {
      old_handler = CPLGetErrorHandler(&old_user_data);
      CPLErrorHandler prev_global = CPLSetErrorHandlerEx(Handle, this);
      EXPECT_EQ(old_handler, prev_global)
          << "Thread-local error handler must not be active during global "
             "capture";
      if (old_handler != prev_global) {
        old_handler = prev_global;
        old_user_data = nullptr;
      }
    }
    ~ScopedGlobalErrorCapture() {
      CPLSetErrorHandlerEx(old_handler, old_user_data);
    }

    std::vector<Record> Snapshot() {
      std::lock_guard<std::mutex> lock(mutex);  // NOLINT
      return records;
    }

    static void CPL_STDCALL Handle(CPLErr err_class, CPLErrorNum err_num,
                                   const char* msg) {
      auto* self =
          static_cast<ScopedGlobalErrorCapture*>(CPLGetErrorHandlerUserData());
      if (self == nullptr) {
        return;
      }
      std::lock_guard<std::mutex> lock(self->mutex);  // NOLINT
      self->records.push_back({.err_class = err_class,
                               .err_num = err_num,
                               .msg = msg != nullptr ? msg : ""});
    }
  };

  // 3. readLine failure on non-first line in downward worker thread.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(3, 5, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    constexpr Window kTallExtent{0, 3, 0, 5};
    Options opts;
    Progress progress(GDALDummyProgress, nullptr, 5);

    ScopedGlobalErrorCapture capture;
    {
      ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                                *dst_ds->GetRasterBand(1), 1, 1, kTallExtent,
                                kTallExtent, opts, progress, false);
      // TODO(b/594846922): Upstream ViewshedExecutor::run() unconditionally
      // returns true even when worker threads fail (viewshed_executor.cpp:1025;
      // unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08). Tighten to
      // EXPECT_FALSE(executor.run()) once upstream returns !err.
      (void)executor.run();
    }
    bool found_read_error = false;
    for (const auto& rec : capture.Snapshot()) {
      if (rec.err_class == CE_Failure && rec.err_num == CPLE_AppDefined &&
          rec.msg.find("RasterIO error when reading") !=
              std::string::npos) {  // NOLINT
        found_read_error = true;
      }
    }
    EXPECT_TRUE(found_read_error);
  }

  // 4. Progress cancellation on first line returns false.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(3, 3, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    constexpr Window kExtent{0, 3, 0, 3};
    Options opts;
    ProgressRecorder recorder{.cancel_after_calls = 1};
    Progress progress(ProgressRecorder::Callback, &recorder, 3);
    ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                              *dst_ds->GetRasterBand(1), 1, 1, kExtent, kExtent,
                              opts, progress, false);
    WithQuietHandler quiet;
    CPLErrorReset();
    EXPECT_FALSE(executor.run());
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_UserInterrupt, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("User terminated"));
    CPLErrorReset();
  }

  // 5. Progress cancellation on subsequent scan line triggers worker error.
  {
    GDALDatasetUniquePtr dst_ds = CreateMemRaster(3, 3, GDT_Byte, {});
    ASSERT_NE(nullptr, dst_ds);
    constexpr Window kExtent{0, 3, 0, 3};
    Options opts;
    ProgressRecorder recorder{.cancel_after_calls = 2};
    Progress progress(ProgressRecorder::Callback, &recorder, 3);

    ScopedGlobalErrorCapture capture;
    {
      ViewshedExecutor executor(*src_ds->GetRasterBand(1),
                                *dst_ds->GetRasterBand(1), 1, 1, kExtent,
                                kExtent, opts, progress, false);
      // TODO(b/594846922): Tighten to EXPECT_FALSE(executor.run()) once
      // upstream ViewshedExecutor::run() propagates worker thread errors
      // (unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08).
      (void)executor.run();
    }
    bool found_interrupt = false;
    for (const auto& rec : capture.Snapshot()) {
      if (rec.err_class == CE_Failure && rec.err_num == CPLE_UserInterrupt) {
        found_interrupt = true;
      }
    }
    EXPECT_TRUE(found_interrupt);
  }
}

// TODO(b/594848090): viewshed_executor.cpp:327-337 (`else` branch in
// adjustHeight) is unreachable because the constructor sets
// m_dfMaxDistance2 = DBL_MAX (unfixed upstream as of GDAL master ab8058bdb9,
// 2026-12-08).
// TODO(b/594848049): viewshed_executor.cpp:666 (`vResult.begin() + m_nX + 1`)
// forms an out-of-bounds iterator when m_nX >= xSize(), preventing direct
// coverage of the right-outside branch at viewshed_executor.cpp:749-758
// (unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08).
// TODO(b/594847238): viewshed_executor.h:80 (`m_hasFoundNoData`) is a
// non-atomic bool accessed concurrently by upward and downward line threads
// (unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08).
// TODO(b/594846922): viewshed_executor.cpp:909 (writeLine failure in worker
// processLine) and line 1025 (ViewshedExecutor::run returning true despite
// worker errors; unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08).

}  // namespace
}  // namespace autotest2
