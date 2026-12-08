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
// Tests GDAL viewshed generation (alg/viewshed/viewshed.h,
// alg/viewshed/viewshed.cpp, and GDALViewshedGenerate in alg/gdal_alg.h).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/viewshed.h
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/viewshed.cpp
//   https://gdal.org/api/gdal_alg.html

#include "third_party/gdal/alg/viewshed/viewshed.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/alg/gdal_alg.h"
#include "third_party/gdal/alg/viewshed/util.h"
#include "third_party/gdal/alg/viewshed/viewshed_types.h"
#include "third_party/gdal/autotest2/cpp/alg/viewshed/viewshed_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/autotest2/cpp/util/matchers.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_rasterband.h"
#include "third_party/gdal/ogr/ogr_spatialref.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_string.h"
#include "third_party/gdal/port/cpl_vsi.h"

// Defined in viewshed.cpp without a header declaration for unit testing.
namespace gdal {
namespace viewshed {
void testShrinkWindowForAngles(Window& oOutExtent, int nX, int nY,
                               double startAngle, double endAngle);
}  // namespace viewshed
}  // namespace gdal

namespace autotest2 {
namespace {

using ::gdal::viewshed::adjustCurveCoeff;
using ::gdal::viewshed::DatasetPtr;
using ::gdal::viewshed::normalizeAngle;
using ::gdal::viewshed::Options;
using ::gdal::viewshed::testShrinkWindowForAngles;
using ::gdal::viewshed::Viewshed;
using ::gdal::viewshed::Window;
using ::testing::AnyOf;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::HasSubstr;

class ViewshedTest : public ::testing::Test {
 protected:
  void SetUp() override {
    GDALRegister_MEM();
    GDALRegister_GTiff();
  }
};

TEST_F(ViewshedTest, CApiAllModesAndOutputTypes) {
  constexpr char kDir[] = "/vsimem/viewshed_test/capi";
  constexpr char kOutPath[] = "/vsimem/viewshed_test/capi/out.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };

  // clang-format off
  constexpr std::array<double, 9> kDem = {
       0.0,  0.0, 10.0,
       0.0,  4.0,  6.0,
      10.0,  6.0,  0.0,
  };
  // Second DEM where Diagonal (5.0) < Edge (10.0) at (3, 2) so all four
  // GDALViewshedMode enum values produce pairwise-distinct outputs.
  constexpr std::array<double, 12> kDiagLtEdgeDem = {
      0.0, 0.0,  0.0, 0.0,
      0.0, 0.0, 10.0, 0.0,
      0.0, 0.0,  0.0, 7.0,
  };
  // clang-format on
  constexpr std::array<double, 6> kGt = {100.0, 1.0, 0.0, 300.0, 0.0, -1.0};
  const OGRSpatialReference utm = MakeUtmSrs();
  GDALDatasetUniquePtr src_ds =
      CreateMemRaster(3, 3, GDT_Float64, kDem, kGt, &utm);
  GDALDatasetUniquePtr diag_lt_edge_ds =
      CreateMemRaster(4, 3, GDT_Float64, kDiagLtEdgeDem, kGt, &utm);
  ASSERT_NE(nullptr, src_ds);
  ASSERT_NE(nullptr, diag_lt_edge_ds);
  GDALRasterBandH src_band = GDALRasterBand::ToHandle(src_ds->GetRasterBand(1));
  GDALRasterBandH diag_lt_edge_band =
      GDALRasterBand::ToHandle(diag_lt_edge_ds->GetRasterBand(1));

  // Verify all four GDALViewshedMode values via MEM output and
  // pfnProgress=nullptr.
  struct ModeCase {
    GDALViewshedMode mode;
    uint8_t mid_edge_visible;
    uint8_t diag_lt_edge_visible;
  };
  constexpr ModeCase kModes[] = {
      {.mode = GVM_Edge, .mid_edge_visible = 255, .diag_lt_edge_visible = 0},
      {.mode = GVM_Diagonal,
       .mid_edge_visible = 0,
       .diag_lt_edge_visible = 255},
      {.mode = GVM_Min, .mid_edge_visible = 255, .diag_lt_edge_visible = 255},
      {.mode = GVM_Max, .mid_edge_visible = 0, .diag_lt_edge_visible = 0},
  };
  for (const auto& tc : kModes) {
    GDALDatasetUniquePtr out_ds(GDALDataset::FromHandle(GDALViewshedGenerate(
        src_band, "MEM", "", nullptr, 100.5, 299.5, 0.0, 0.0, 255.0, 0.0, 0.0,
        -1.0, 0.0, tc.mode, 0.0, nullptr, nullptr, GVOT_NORMAL, nullptr)));
    ASSERT_NE(nullptr, out_ds);
    std::array<double, 6> mem_gt{};
    ASSERT_EQ(CE_None, out_ds->GetGeoTransform(mem_gt.data()));
    EXPECT_THAT(mem_gt, ElementsAre(100.0, 1.0, 0.0, 300.0, 0.0, -1.0));
    ASSERT_NE(nullptr, out_ds->GetSpatialRef());
    EXPECT_THAT(*out_ds->GetSpatialRef(), IsSameAs(utm));

    auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    EXPECT_THAT(*pixels, ElementsAre(255, 255, 255,                  //
                                     255, 255, tc.mid_edge_visible,  //
                                     255, tc.mid_edge_visible, 0));

    GDALDatasetUniquePtr out2_ds(GDALDataset::FromHandle(GDALViewshedGenerate(
        diag_lt_edge_band, "MEM", "", nullptr, 100.5, 299.5, 0.0, 0.0, 255.0,
        0.0, 0.0, -1.0, 0.0, tc.mode, 0.0, nullptr, nullptr, GVOT_NORMAL,
        nullptr)));
    ASSERT_NE(nullptr, out2_ds);
    auto pixels2 = ReadBandAsBytes(out2_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels2.has_value());
    ASSERT_EQ(12U, pixels2->size());
    EXPECT_EQ(tc.diag_lt_edge_visible, (*pixels2)[2 * 4 + 3]);
  }

  // Verify height output modes (DEM and Ground).
  {
    GDALDatasetUniquePtr dem_out(GDALDataset::FromHandle(GDALViewshedGenerate(
        src_band, "MEM", "", nullptr, 100.5, 299.5, 0.0, 0.0, 255.0, 0.0, 0.0,
        -1.0, 0.0, GVM_Diagonal, 0.0, nullptr, nullptr,
        GVOT_MIN_TARGET_HEIGHT_FROM_DEM, nullptr)));
    ASSERT_NE(nullptr, dem_out);
    GDALRasterBand* dem_band = dem_out->GetRasterBand(1);
    ASSERT_NE(nullptr, dem_band);
    EXPECT_EQ(GDT_Float64, dem_band->GetRasterDataType());
    auto dem_pixels = ReadBandAsDoubles(dem_band);
    ASSERT_TRUE(dem_pixels.has_value());
    EXPECT_THAT(*dem_pixels, ElementsAre(0.0, 0.0, 10.0,  //
                                         0.0, 4.0, 9.0,   //
                                         10.0, 9.0, 8.0));

    GDALDatasetUniquePtr ground_out(
        GDALDataset::FromHandle(GDALViewshedGenerate(
            src_band, "MEM", "", nullptr, 100.5, 299.5, 0.0, 0.0, 255.0, 0.0,
            0.0, -1.0, 0.0, GVM_Diagonal, 0.0, nullptr, nullptr,
            GVOT_MIN_TARGET_HEIGHT_FROM_GROUND, nullptr)));
    ASSERT_NE(nullptr, ground_out);
    GDALRasterBand* ground_band = ground_out->GetRasterBand(1);
    ASSERT_NE(nullptr, ground_band);
    EXPECT_EQ(GDT_Float64, ground_band->GetRasterDataType());
    auto ground_pixels = ReadBandAsDoubles(ground_band);
    ASSERT_TRUE(ground_pixels.has_value());
    EXPECT_THAT(*ground_pixels, ElementsAre(0.0, 0.0, 0.0,  //
                                            0.0, 0.0, 3.0,  //
                                            0.0, 3.0, 8.0));
  }

  // Verify non-zero dfObserverHeight, dfTargetHeight, dfCurvCoeff,
  // dfMaxDistance, and dfOutOfRangeVal parameter forwarding through C API.
  // On a spherical SRS (R = 100, curvCoeff = 1.0 -> adjFactor = 0.005) with
  // 10-unit pixels and observer at (0, 2), pixel (2, 2) at distance 20 needs
  // obsHeight + targetHeight >= 1.0 to clear Earth curvature, while corner
  // (2, 0) at distance sqrt(800) > 20 gets dfOutOfRangeVal = 77.
  {
    const OGRSpatialReference sphere = MakeSphereSrs("TinySphere", 100.0);
    constexpr std::array<double, 6> kSphereGt = {0.0,  10.0, 0.0,
                                                 50.0, 0.0,  -10.0};
    const std::vector<double> flat_dem(25, 0.0);
    GDALDatasetUniquePtr sphere_ds =
        CreateMemRaster(5, 5, GDT_Float64, flat_dem, kSphereGt, &sphere);
    ASSERT_NE(nullptr, sphere_ds);
    GDALRasterBandH sphere_band =
        GDALRasterBand::ToHandle(sphere_ds->GetRasterBand(1));

    struct HeightCase {
      double obs_height;
      double target_height;
      uint8_t expected_dist20_pixel;
    };
    constexpr HeightCase kHeightCases[] = {
        {.obs_height = 0.25,
         .target_height = 0.25,
         .expected_dist20_pixel = 10},
        {.obs_height = 0.25,
         .target_height = 0.85,
         .expected_dist20_pixel = 255},
        {.obs_height = 1.1, .target_height = 0.0, .expected_dist20_pixel = 255},
    };
    for (const auto& hc : kHeightCases) {
      GDALDatasetUniquePtr out_ds(GDALDataset::FromHandle(GDALViewshedGenerate(
          sphere_band, "MEM", "", nullptr, 5.0, 25.0, hc.obs_height,
          hc.target_height, 255.0, 10.0, 77.0, -1.0, 1.0, GVM_Edge, 20.0,
          nullptr, nullptr, GVOT_NORMAL, nullptr)));
      ASSERT_NE(nullptr, out_ds);
      ASSERT_EQ(3, out_ds->GetRasterXSize());
      ASSERT_EQ(5, out_ds->GetRasterYSize());
      std::array<double, 6> out_gt{};
      ASSERT_EQ(CE_None, out_ds->GetGeoTransform(out_gt.data()));
      EXPECT_THAT(out_gt, ElementsAre(0.0, 10.0, 0.0, 50.0, 0.0, -10.0));
      auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
      ASSERT_TRUE(pixels.has_value());
      ASSERT_EQ(15U, pixels->size());
      EXPECT_EQ(hc.expected_dist20_pixel, (*pixels)[2 * 3 + 2]);
      EXPECT_EQ(77, (*pixels)[0 * 3 + 2]);  // Corner beyond maxDistance=20.
    }
  }

  // Write GTiff with creation options, nodata, and ProgressRecorder, then
  // reopen.
  {
    CPLStringList creation_opts;
    creation_opts.AddNameValue("COMPRESS", "DEFLATE");
    ProgressRecorder progress;
    GDALDatasetUniquePtr out_ds(GDALDataset::FromHandle(GDALViewshedGenerate(
        src_band, "GTiff", kOutPath, creation_opts.List(), 100.5, 299.5, 0.0,
        0.0, 200.0, 10.0, 99.0, 128.0, 0.0, GVM_Edge, 0.0,
        ProgressRecorder::Callback, &progress, GVOT_NORMAL, nullptr)));
    ASSERT_NE(nullptr, out_ds);
    ASSERT_FALSE(progress.entries.empty());
    EXPECT_DOUBLE_EQ(1.0, progress.entries.back().fraction);
  }

  GDALDatasetUniquePtr reopened(
      GDALDataset::Open(kOutPath, GDAL_OF_READONLY | GDAL_OF_RASTER));
  ASSERT_NE(nullptr, reopened);
  EXPECT_EQ(3, reopened->GetRasterXSize());
  EXPECT_EQ(3, reopened->GetRasterYSize());
  EXPECT_STREQ("DEFLATE",
               reopened->GetMetadataItem("COMPRESSION", "IMAGE_STRUCTURE"));
  ASSERT_NE(nullptr, reopened->GetSpatialRef());
  EXPECT_THAT(*reopened->GetSpatialRef(), IsSameAs(utm));

  std::array<double, 6> out_gt{};
  ASSERT_EQ(CE_None, reopened->GetGeoTransform(out_gt.data()));
  EXPECT_THAT(out_gt, ElementsAre(100.0, 1.0, 0.0, 300.0, 0.0, -1.0));

  GDALRasterBand* out_band = reopened->GetRasterBand(1);
  ASSERT_NE(nullptr, out_band);
  int has_nodata = FALSE;
  EXPECT_DOUBLE_EQ(128.0, out_band->GetNoDataValue(&has_nodata));
  EXPECT_EQ(TRUE, has_nodata);
  auto pixels = ReadBandAsBytes(out_band);
  ASSERT_TRUE(pixels.has_value());
  // Pixel (2, 2) is shadowed by (1, 1) = 4.0 (required height 8.0 > 0.0).
  EXPECT_THAT(*pixels, ElementsAre(200, 200, 200,  //
                                   200, 200, 200,  //
                                   200, 200, 10));
}

TEST_F(ViewshedTest, CApiValidationErrors) {
  const std::vector<double> dem(9, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(3, 3, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);
  GDALRasterBandH src_band = GDALRasterBand::ToHandle(src_ds->GetRasterBand(1));

  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  WithQuietHandler quiet;

  struct RangeCase {
    double visible;
    double invisible;
    double out_of_range;
    std::string_view expected_msg;
  };
  constexpr RangeCase kCases[] = {
      {.visible = -1.0,
       .invisible = 0.0,
       .out_of_range = 0.0,
       .expected_msg = "dfVisibleVal out of range"},
      {.visible = 256.0,
       .invisible = 0.0,
       .out_of_range = 0.0,
       .expected_msg = "dfVisibleVal out of range"},
      {.visible = 255.0,
       .invisible = -1.0,
       .out_of_range = 0.0,
       .expected_msg = "dfInvisibleVal out of range"},
      {.visible = 255.0,
       .invisible = 256.0,
       .out_of_range = 0.0,
       .expected_msg = "dfInvisibleVal out of range"},
      {.visible = 255.0,
       .invisible = 0.0,
       .out_of_range = -1.0,
       .expected_msg = "dfOutOfRangeVal out of range"},
      {.visible = 255.0,
       .invisible = 0.0,
       .out_of_range = 256.0,
       .expected_msg = "dfOutOfRangeVal out of range"},
  };

  for (const auto& tc : kCases) {
    CPLErrorReset();
    GDALDatasetUniquePtr out_ds(GDALDataset::FromHandle(GDALViewshedGenerate(
        src_band, "MEM", "", nullptr, 1.5, 1.5, 5.0, 0.0, tc.visible,
        tc.invisible, tc.out_of_range, -1.0, 0.0, GVM_Edge, 0.0, nullptr,
        nullptr, GVOT_NORMAL, nullptr)));
    EXPECT_EQ(nullptr, out_ds);
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr(tc.expected_msg));
  }
}

TEST_F(ViewshedTest, ViewshedClassValidationErrors) {
  const std::vector<double> dem(25, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(5, 5, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);
  GDALRasterBandH valid_band =
      GDALRasterBand::ToHandle(src_ds->GetRasterBand(1));

  constexpr std::array<double, 6> kSingularGt = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
  GDALDatasetUniquePtr singular_ds =
      CreateMemRaster(5, 5, GDT_Float64, dem, kSingularGt);
  ASSERT_NE(nullptr, singular_ds);

  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  auto expect_run_error = [](const Options& opts, GDALRasterBandH band,
                             std::string_view expected_substr) {
    Viewshed v(opts);
    WithQuietHandler quiet;
    CPLErrorReset();
    EXPECT_FALSE(v.run(band));
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr(expected_substr));
    EXPECT_EQ(nullptr, v.output());
    CPLErrorReset();
  };

  // 1. Singular geotransform cannot be inverted.
  {
    Options opts;
    opts.outputFormat = "MEM";
    expect_run_error(opts,
                     GDALRasterBand::ToHandle(singular_ds->GetRasterBand(1)),
                     "Cannot invert geotransform");
  }

  // 2. Observer X out of int range.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {1e20, 2.5, 5.0};
    expect_run_error(opts, valid_band, "Observer X value out of range");
  }

  // 3. Observer Y out of int range.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {2.5, 1e20, 5.0};
    expect_run_error(opts, valid_band, "Observer Y value out of range");
  }

  // 4. Start angle out of [0, 360).
  for (double angle : {-1.0, 360.0}) {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {2.5, 2.5, 5.0};
    opts.startAngle = angle;
    expect_run_error(opts, valid_band, "Start angle out of range");
  }

  // 5. End angle out of [0, 360).
  for (double angle : {-1.0, 360.0}) {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {2.5, 2.5, 5.0};
    opts.endAngle = angle;
    expect_run_error(opts, valid_band, "End angle out of range");
  }

  // 6. Invalid highPitch > 90.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {2.5, 2.5, 5.0};
    opts.highPitch = 91.0;
    expect_run_error(opts, valid_band, "Invalid highPitch");
  }

  // 7. Invalid lowPitch < -90.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {2.5, 2.5, 5.0};
    opts.lowPitch = -91.0;
    expect_run_error(opts, valid_band, "Invalid lowPitch");
  }

  // 8. highPitch <= lowPitch.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {2.5, 2.5, 5.0};
    opts.lowPitch = 10.0;
    opts.highPitch = 10.0;
    expect_run_error(opts, valid_band, "Invalid pitch");
  }

  // 9. Out-of-raster observer with angle masking is rejected.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {2.5, 10.5, 5.0};
    opts.startAngle = 0.0;
    opts.endAngle = 90.0;
    expect_run_error(opts, valid_band, "Angle masking is not supported");
  }

  // 10. maxDistance window completely outside raster produces zero-size error.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {20.5, 2.5, 5.0};
    opts.maxDistance = 2.0;
    expect_run_error(opts, valid_band, "Invalid target raster size");
  }

  // 11. Invalid outputFormat fails createOutputDataset.
  {
    Options opts;
    opts.outputFormat = "NONEXISTENT_DRIVER";
    opts.observer = {2.5, 2.5, 5.0};
    expect_run_error(opts, valid_band, "Cannot get driver");
  }
}

TEST_F(ViewshedTest, MaxDistanceClampsNorthUpAndSouthUpRasters) {
  // North-up anisotropic raster (gt[1] = 10.0, gt[5] = -5.0 -> invGT[1] = 0.1,
  // invGT[5] = -0.2) with an obstacle at (6, 5) = 100.0 shadowing (7, 5).
  // Observer at {55.0, 27.5} -> (5, 5), maxDistance = 20.0 -> x in [3, 8),
  // y in [1, 10) (5x9 output with oOutExtent.xStart = 3 > 0).
  {
    std::vector<double> dem(121, 0.0);
    dem[5 * 11 + 6] = 100.0;
    constexpr std::array<double, 6> kNorthUp = {0.0,  10.0, 0.0,
                                                55.0, 0.0,  -5.0};
    GDALDatasetUniquePtr src_ds =
        CreateMemRaster(11, 11, GDT_Float64, dem, kNorthUp);
    ASSERT_NE(nullptr, src_ds);

    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {55.0, 27.5, 5.0};
    opts.maxDistance = 20.0;
    opts.visibleVal = 255.0;
    opts.invisibleVal = 10.0;
    opts.outOfRangeVal = 77.0;
    opts.curveCoeff = 0.0;
    Viewshed v(opts);
    ASSERT_TRUE(v.run(GDALRasterBand::ToHandle(src_ds->GetRasterBand(1))));
    DatasetPtr out_ds = v.output();
    ASSERT_NE(nullptr, out_ds);
    ASSERT_EQ(5, out_ds->GetRasterXSize());
    ASSERT_EQ(9, out_ds->GetRasterYSize());

    std::array<double, 6> out_gt{};
    ASSERT_EQ(CE_None, out_ds->GetGeoTransform(out_gt.data()));
    EXPECT_THAT(out_gt, ElementsAre(30.0, 10.0, 0.0, 50.0, 0.0, -5.0));

    auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(45U, pixels->size());
    for (int oy = 0; oy < 9; ++oy) {
      for (int ox = 0; ox < 5; ++ox) {
        const double dx = (ox - 2) * 10.0;
        const double dy = (oy - 4) * 5.0;
        uint8_t expected = 255;
        if (dx * dx + dy * dy > 400.0) {
          expected = 77;
        } else if (ox == 4 && oy == 4) {
          expected = 10;  // Input (7, 5) shadowed by wall at (6, 5).
        }
        EXPECT_EQ(expected, (*pixels)[oy * 5 + ox])
            << "at output (" << ox << ", " << oy << ")";
      }
    }
  }

  // South-up raster (gt[5] = +1.0 -> invGT[5] = +1.0 > 0).
  {
    const std::vector<double> dem(121, 0.0);
    constexpr std::array<double, 6> kSouthUp = {0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    GDALDatasetUniquePtr src_ds =
        CreateMemRaster(11, 11, GDT_Float64, dem, kSouthUp);
    ASSERT_NE(nullptr, src_ds);

    Options opts;
    opts.outputFormat = "MEM";
    opts.observer = {5.5, 5.5, 5.0};
    opts.maxDistance = 2.0;
    opts.visibleVal = 255.0;
    opts.outOfRangeVal = 77.0;
    opts.curveCoeff = 0.0;
    Viewshed v(opts);
    ASSERT_TRUE(v.run(GDALRasterBand::ToHandle(src_ds->GetRasterBand(1))));
    DatasetPtr out_ds = v.output();
    ASSERT_NE(nullptr, out_ds);
    ASSERT_EQ(5, out_ds->GetRasterXSize());
    ASSERT_EQ(5, out_ds->GetRasterYSize());

    std::array<double, 6> out_gt{};
    ASSERT_EQ(CE_None, out_ds->GetGeoTransform(out_gt.data()));
    // TODO(b/594848068): Upstream viewshed.cpp:326-332 shifts nYStart/nYStop
    // by -1 when invGT[5] > 0 (y in [2, 7), out_gt[3] = 2.0 instead of 3.0;
    // unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08). Accept 2.0 or
    // 3.0 until upstream fixes the south-up Y window calculation.
    EXPECT_THAT(out_gt, ElementsAre(3.0, 1.0, 0.0, AnyOf(2.0, 3.0), 0.0, 1.0));
    ASSERT_THAT(out_gt[3], AnyOf(2.0, 3.0));

    auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(25U, pixels->size());
    const int obs_oy = 5 - static_cast<int>(out_gt[3]);
    for (int oy = 0; oy < 5; ++oy) {
      for (int ox = 0; ox < 5; ++ox) {
        const int dx = ox - 2;
        const int dy = oy - obs_oy;
        const uint8_t expected = (dx * dx + dy * dy <= 4) ? 255 : 77;
        EXPECT_EQ(expected, (*pixels)[oy * 5 + ox])
            << "at south-up output (" << ox << ", " << oy << ")";
      }
    }
  }
}

TEST_F(ViewshedTest, OutOfRasterObserverEmitsWarningAndSucceeds) {
  const std::vector<double> dem(25, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(5, 5, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);

  Options opts;
  opts.outputFormat = "MEM";
  opts.observer = {2.5, 12.5, 5.0};  // yPixel = -7 (above DEM).
  opts.curveCoeff = 0.0;
  Viewshed v(opts);

  {
    absl::Cleanup reset_error = [] { CPLErrorReset(); };
    WithQuietHandler quiet;
    CPLErrorReset();
    ASSERT_TRUE(v.run(GDALRasterBand::ToHandle(src_ds->GetRasterBand(1))));
    EXPECT_EQ(CE_Warning, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(),
                HasSubstr("falls outside of the DEM area"));
  }

  DatasetPtr out_ds = v.output();
  ASSERT_NE(nullptr, out_ds);
  auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
  ASSERT_TRUE(pixels.has_value());
  EXPECT_THAT(*pixels, Each(255));
}

TEST_F(ViewshedTest, AngleMaskingShrinksOutputWindow) {
  // Direct unit tests of testShrinkWindowForAngles.
  {
    Window unchanged{0, 11, 0, 11};
    testShrinkWindowForAngles(unchanged, 5, 5, 1.0, 1.0);
    EXPECT_EQ((Window{0, 11, 0, 11}), unchanged);

    // Narrow Q1 wedge [10 deg, 80 deg] keeps only NE quadrant [5, 11) x [0, 6).
    Window q1{0, 11, 0, 11};
    testShrinkWindowForAngles(q1, 5, 5, normalizeAngle(10.0),
                              normalizeAngle(80.0));
    EXPECT_EQ((Window{5, 11, 0, 6}), q1);

    // Wide wedge [260 deg, 100 deg] covers W, N, E, shrinking south edge to
    // interior yStop = 7 (vIntersect at x=0 and x=11 rounds to 6, +1 -> 7).
    Window wide_north{0, 11, 0, 11};
    testShrinkWindowForAngles(wide_north, 5, 5, normalizeAngle(260.0),
                              normalizeAngle(100.0));
    EXPECT_EQ((Window{0, 11, 0, 7}), wide_north);

    // Wide wedge [80 deg, 280 deg] covers E, S, W, shrinking north edge to
    // interior yStart = 4 (exercises E, S, W rayBetween branches).
    Window wide_south{0, 11, 0, 11};
    testShrinkWindowForAngles(wide_south, 5, 5, normalizeAngle(80.0),
                              normalizeAngle(280.0));
    EXPECT_EQ((Window{0, 11, 4, 11}), wide_south);
  }

  // End-to-end Viewshed::run with non-axis-aligned SW wedge [195 deg, 255 deg]
  // shrinks to [0, 6) x [5, 11) while masking boundary pixels to outOfRangeVal.
  const std::vector<double> dem(121, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(11, 11, GDT_Float64, dem);
  ASSERT_NE(nullptr, src_ds);

  Options opts;
  opts.outputFormat = "MEM";
  opts.observer = {5.5, 5.5, 5.0};
  opts.startAngle = 195.0;
  opts.endAngle = 255.0;
  opts.visibleVal = 255.0;
  opts.outOfRangeVal = 11.0;
  opts.curveCoeff = 0.0;
  Viewshed v(opts);
  ASSERT_TRUE(v.run(GDALRasterBand::ToHandle(src_ds->GetRasterBand(1))));
  DatasetPtr out_ds = v.output();
  ASSERT_NE(nullptr, out_ds);
  ASSERT_EQ(6, out_ds->GetRasterXSize());
  ASSERT_EQ(6, out_ds->GetRasterYSize());

  std::array<double, 6> out_gt{};
  ASSERT_EQ(CE_None, out_ds->GetGeoTransform(out_gt.data()));
  EXPECT_THAT(out_gt, ElementsAre(0.0, 1.0, 0.0, 6.0, 0.0, -1.0));

  auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
  ASSERT_TRUE(pixels.has_value());
  ASSERT_EQ(36U, pixels->size());
  EXPECT_EQ(255, (*pixels)[0 * 6 + 5]);  // Observer (5, 5).
  EXPECT_EQ(255, (*pixels)[5 * 6 + 0]);  // SW diagonal (0, 10) at 225 deg.
  EXPECT_EQ(11, (*pixels)[0 * 6 + 0]);   // Due West (0, 5) at 270 deg.
  EXPECT_EQ(11, (*pixels)[5 * 6 + 5]);   // Due South (5, 10) at 180 deg.
}

TEST_F(ViewshedTest, AdjustCurveCoeff) {
  const std::vector<double> dem(4, 0.0);

  // No SRS -> unchanged.
  {
    GDALDatasetUniquePtr ds = CreateMemRaster(2, 2, GDT_Float64, dem);
    ASSERT_NE(nullptr, ds);
    EXPECT_DOUBLE_EQ(
        0.85714, adjustCurveCoeff(0.85714, GDALDataset::ToHandle(ds.get())));
  }

  // Earth WGS84 UTM SRS -> unchanged.
  {
    const OGRSpatialReference utm = MakeUtmSrs();
    GDALDatasetUniquePtr ds =
        CreateMemRaster(2, 2, GDT_Float64, dem, std::nullopt, &utm);
    ASSERT_NE(nullptr, ds);
    EXPECT_DOUBLE_EQ(
        0.85714, adjustCurveCoeff(0.85714, GDALDataset::ToHandle(ds.get())));
  }

  // Non-Earth Mars SRS -> adjusted to 1.0.
  {
    const OGRSpatialReference mars = MakeSphereSrs("Mars 2000", 3396190.0);
    GDALDatasetUniquePtr ds =
        CreateMemRaster(2, 2, GDT_Float64, dem, std::nullopt, &mars);
    ASSERT_NE(nullptr, ds);
    EXPECT_DOUBLE_EQ(
        1.0, adjustCurveCoeff(0.85714, GDALDataset::ToHandle(ds.get())));
  }

  // LocalCS SRS (GetSemiMajor fails) -> unchanged.
  {
    OGRSpatialReference local_srs;
    local_srs.SetLocalCS("Engineering");
    GDALDatasetUniquePtr ds =
        CreateMemRaster(2, 2, GDT_Float64, dem, std::nullopt, &local_srs);
    ASSERT_NE(nullptr, ds);
    // GetSemiMajor() on an engineering LocalCS emits expected PROJ errors.
    absl::Cleanup reset_error = [] { CPLErrorReset(); };
    WithQuietHandler quiet;
    CPLErrorReset();
    EXPECT_DOUBLE_EQ(
        0.85714, adjustCurveCoeff(0.85714, GDALDataset::ToHandle(ds.get())));
  }
}

// TODO(b/594847460): GDALViewshedGenerate (viewshed.cpp:129) dereferences
// nullptr if pszDriverName is NULL, contrary to its docstring (unfixed upstream
// as of GDAL master ab8058bdb9, 2026-12-08).

}  // namespace
}  // namespace autotest2
