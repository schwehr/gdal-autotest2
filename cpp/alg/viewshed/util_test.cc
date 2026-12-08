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
// Tests viewshed geometry, angle, and dataset helpers (alg/viewshed/util.h and
// alg/viewshed/util.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/util.h
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/util.cpp

#include "third_party/gdal/alg/viewshed/util.h"

#include <array>
#include <cmath>
#include <numbers>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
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

namespace autotest2 {
namespace {

using ::gdal::viewshed::bandSize;
using ::gdal::viewshed::createOutputDataset;
using ::gdal::viewshed::DatasetPtr;
using ::gdal::viewshed::hIntersect;
using ::gdal::viewshed::horizontalIntersect;
using ::gdal::viewshed::INVALID_ISECT;
using ::gdal::viewshed::normalizeAngle;
using ::gdal::viewshed::Options;
using ::gdal::viewshed::OutputMode;
using ::gdal::viewshed::rayBetween;
using ::gdal::viewshed::verticalIntersect;
using ::gdal::viewshed::vIntersect;
using ::gdal::viewshed::Window;
using ::testing::DoubleNear;
using ::testing::ElementsAre;
using ::testing::HasSubstr;

constexpr double kPi = std::numbers::pi;

class UtilTest : public ::testing::Test {
 protected:
  void SetUp() override {
    GDALRegister_MEM();
    GDALRegister_GTiff();
  }
};

TEST_F(UtilTest, NormalizeAngle) {
  struct AngleCase {
    double azimuth_deg;
    double expected_rad;
  };
  constexpr AngleCase kCases[] = {
      {.azimuth_deg = 0.0, .expected_rad = kPi / 2.0},
      {.azimuth_deg = 45.0, .expected_rad = kPi / 4.0},
      {.azimuth_deg = 90.0, .expected_rad = 0.0},
      {.azimuth_deg = 135.0, .expected_rad = 7.0 * kPi / 4.0},
      {.azimuth_deg = 180.0, .expected_rad = 3.0 * kPi / 2.0},
      {.azimuth_deg = 225.0, .expected_rad = 5.0 * kPi / 4.0},
      {.azimuth_deg = 270.0, .expected_rad = kPi},
      {.azimuth_deg = 315.0, .expected_rad = 3.0 * kPi / 4.0},
      {.azimuth_deg = 360.0, .expected_rad = kPi / 2.0},
  };
  for (const auto& tc : kCases) {
    EXPECT_THAT(normalizeAngle(tc.azimuth_deg),
                DoubleNear(tc.expected_rad, 1e-12))
        << "for azimuth " << tc.azimuth_deg;
  }
}

TEST_F(UtilTest, HorizontalIntersect) {
  // Same line as observer.
  EXPECT_DOUBLE_EQ(10.0, horizontalIntersect(0.0, 10, 20, 20));
  EXPECT_EQ(10, hIntersect(kPi, 10, 20, 20));

  // Above observer (nY > y).
  EXPECT_DOUBLE_EQ(10.0, horizontalIntersect(kPi / 2.0, 10, 20, 15));
  EXPECT_EQ(10, hIntersect(kPi / 2.0, 10, 20, 15));
  EXPECT_THAT(horizontalIntersect(kPi / 4.0, 10, 20, 15),
              DoubleNear(15.0, 1e-12));
  EXPECT_EQ(15, hIntersect(kPi / 4.0, 10, 20, 15));
  EXPECT_THAT(horizontalIntersect(3.0 * kPi / 4.0, 10, 20, 15),
              DoubleNear(5.0, 1e-12));
  // Angle yielding fractional intersection rounds to nearest integer.
  EXPECT_EQ(13, hIntersect(std::atan2(5.0, 2.7), 10, 20, 15));

  EXPECT_TRUE(std::isnan(horizontalIntersect(0.0, 10, 20, 15)));
  EXPECT_EQ(INVALID_ISECT, hIntersect(0.0, 10, 20, 15));
  EXPECT_TRUE(std::isnan(horizontalIntersect(kPi, 10, 20, 15)));
  EXPECT_EQ(INVALID_ISECT, hIntersect(5.0 * kPi / 4.0, 10, 20, 15));
  EXPECT_EQ(INVALID_ISECT, hIntersect(3.0 * kPi / 2.0, 10, 20, 15));

  // Below observer (nY < y).
  EXPECT_DOUBLE_EQ(10.0, horizontalIntersect(3.0 * kPi / 2.0, 10, 20, 25));
  EXPECT_EQ(10, hIntersect(3.0 * kPi / 2.0, 10, 20, 25));
  EXPECT_THAT(horizontalIntersect(5.0 * kPi / 4.0, 10, 20, 25),
              DoubleNear(5.0, 1e-12));
  EXPECT_EQ(5, hIntersect(5.0 * kPi / 4.0, 10, 20, 25));
  EXPECT_THAT(horizontalIntersect(7.0 * kPi / 4.0, 10, 20, 25),
              DoubleNear(15.0, 1e-12));
  EXPECT_EQ(15, hIntersect(7.0 * kPi / 4.0, 10, 20, 25));

  EXPECT_TRUE(std::isnan(horizontalIntersect(0.0, 10, 20, 25)));
  EXPECT_EQ(INVALID_ISECT, hIntersect(kPi / 4.0, 10, 20, 25));
  EXPECT_EQ(INVALID_ISECT, hIntersect(kPi / 2.0, 10, 20, 25));
  EXPECT_EQ(INVALID_ISECT, hIntersect(kPi, 10, 20, 25));
}

TEST_F(UtilTest, HorizontalIntersectWindow) {
  constexpr Window kWin{0, 20, 0, 10};
  EXPECT_EQ(0, hIntersect(kPi, 10, 5, kWin));
  EXPECT_EQ(20, hIntersect(0.0, 10, 5, kWin));
  EXPECT_EQ(10, hIntersect(kPi / 2.0, 10, 5, kWin));
  EXPECT_EQ(15, hIntersect(kPi / 4.0, 10, 5, kWin));
  EXPECT_EQ(5, hIntersect(3.0 * kPi / 4.0, 10, 5, kWin));
  EXPECT_EQ(5, hIntersect(5.0 * kPi / 4.0, 10, 5, kWin));
  EXPECT_EQ(10, hIntersect(3.0 * kPi / 2.0, 10, 5, kWin));
  EXPECT_EQ(15, hIntersect(7.0 * kPi / 4.0, 10, 5, kWin));

  // Shallow rays clamp to window X bounds.
  EXPECT_EQ(20, hIntersect(0.1, 10, 5, kWin));
  EXPECT_EQ(0, hIntersect(kPi - 0.1, 10, 5, kWin));
}

TEST_F(UtilTest, VerticalIntersect) {
  // Same column as observer.
  EXPECT_DOUBLE_EQ(20.0, verticalIntersect(kPi / 2.0, 10, 20, 10));
  EXPECT_EQ(20, vIntersect(kPi, 10, 20, 10));

  // Right of observer (nX < x).
  EXPECT_DOUBLE_EQ(20.0, verticalIntersect(0.0, 10, 20, 15));
  EXPECT_EQ(20, vIntersect(0.0, 10, 20, 15));
  EXPECT_THAT(verticalIntersect(kPi / 4.0, 10, 20, 15),
              DoubleNear(15.0, 1e-12));
  EXPECT_EQ(15, vIntersect(kPi / 4.0, 10, 20, 15));
  EXPECT_THAT(verticalIntersect(7.0 * kPi / 4.0, 10, 20, 15),
              DoubleNear(25.0, 1e-12));
  EXPECT_EQ(25, vIntersect(7.0 * kPi / 4.0, 10, 20, 15));

  EXPECT_TRUE(std::isnan(verticalIntersect(kPi / 2.0, 10, 20, 15)));
  EXPECT_EQ(INVALID_ISECT, vIntersect(kPi / 2.0, 10, 20, 15));
  EXPECT_EQ(INVALID_ISECT, vIntersect(3.0 * kPi / 4.0, 10, 20, 15));
  EXPECT_EQ(INVALID_ISECT, vIntersect(kPi, 10, 20, 15));
  EXPECT_EQ(INVALID_ISECT, vIntersect(3.0 * kPi / 2.0, 10, 20, 15));

  // Left of observer (nX > x).
  EXPECT_DOUBLE_EQ(20.0, verticalIntersect(kPi, 10, 20, 5));
  EXPECT_EQ(20, vIntersect(kPi, 10, 20, 5));
  EXPECT_THAT(verticalIntersect(3.0 * kPi / 4.0, 10, 20, 5),
              DoubleNear(15.0, 1e-12));
  EXPECT_EQ(15, vIntersect(3.0 * kPi / 4.0, 10, 20, 5));
  EXPECT_THAT(verticalIntersect(5.0 * kPi / 4.0, 10, 20, 5),
              DoubleNear(25.0, 1e-12));
  EXPECT_EQ(25, vIntersect(5.0 * kPi / 4.0, 10, 20, 5));

  EXPECT_TRUE(std::isnan(verticalIntersect(0.0, 10, 20, 5)));
  EXPECT_EQ(INVALID_ISECT, vIntersect(kPi / 4.0, 10, 20, 5));
  EXPECT_EQ(INVALID_ISECT, vIntersect(kPi / 2.0, 10, 20, 5));
  EXPECT_EQ(INVALID_ISECT, vIntersect(3.0 * kPi / 2.0, 10, 20, 5));
  EXPECT_EQ(INVALID_ISECT, vIntersect(7.0 * kPi / 4.0, 10, 20, 5));
}

TEST_F(UtilTest, VerticalIntersectWindow) {
  constexpr Window kWin{0, 10, 0, 20};
  EXPECT_EQ(0, vIntersect(kPi / 2.0, 5, 10, kWin));
  EXPECT_EQ(20, vIntersect(3.0 * kPi / 2.0, 5, 10, kWin));
  EXPECT_EQ(10, vIntersect(kPi, 5, 10, kWin));
  EXPECT_EQ(10, vIntersect(0.0, 5, 10, kWin));
  // 45-degree diagonals hit interior points along x=0 and x=10.
  EXPECT_EQ(5, vIntersect(3.0 * kPi / 4.0, 5, 10, kWin));
  EXPECT_EQ(15, vIntersect(5.0 * kPi / 4.0, 5, 10, kWin));
  EXPECT_EQ(5, vIntersect(kPi / 4.0, 5, 10, kWin));
  EXPECT_EQ(15, vIntersect(7.0 * kPi / 4.0, 5, 10, kWin));

  // Steep rays clamp to window Y bounds.
  EXPECT_EQ(0, vIntersect(kPi / 2.0 - 0.1, 5, 10, kWin));
  EXPECT_EQ(20, vIntersect(3.0 * kPi / 2.0 + 0.1, 5, 10, kWin));
}

TEST_F(UtilTest, RayBetween) {
  // Equal angles never contain any ray.
  EXPECT_FALSE(rayBetween(kPi / 4.0, kPi / 4.0, kPi / 4.0));

  // Clockwise from North (pi/2) to East (0) -> [0, pi/2] in CCW radians.
  EXPECT_TRUE(rayBetween(kPi / 2.0, 0.0, kPi / 2.0));
  EXPECT_TRUE(rayBetween(kPi / 2.0, 0.0, kPi / 4.0));
  EXPECT_TRUE(rayBetween(kPi / 2.0, 0.0, 0.0));
  EXPECT_FALSE(rayBetween(kPi / 2.0, 0.0, kPi));
  EXPECT_FALSE(rayBetween(kPi / 2.0, 0.0, 7.0 * kPi / 4.0));

  // Wrapping clockwise slice from NE (pi/4) to NW (3*pi/4) covers E, S, W.
  EXPECT_TRUE(rayBetween(kPi / 4.0, 3.0 * kPi / 4.0, 0.0));
  EXPECT_TRUE(rayBetween(kPi / 4.0, 3.0 * kPi / 4.0, 3.0 * kPi / 2.0));
  EXPECT_TRUE(rayBetween(kPi / 4.0, 3.0 * kPi / 4.0, kPi));
  EXPECT_TRUE(rayBetween(kPi / 4.0, 3.0 * kPi / 4.0, kPi / 4.0));
  EXPECT_TRUE(rayBetween(kPi / 4.0, 3.0 * kPi / 4.0, 3.0 * kPi / 4.0));
  EXPECT_FALSE(rayBetween(kPi / 4.0, 3.0 * kPi / 4.0, kPi / 2.0));
}

TEST_F(UtilTest, BandSize) {
  const std::vector<double> values(12, 1.0);
  GDALDatasetUniquePtr ds = CreateMemRaster(4, 3, GDT_Float64, values);
  ASSERT_NE(nullptr, ds);
  EXPECT_EQ(12U, bandSize(*ds->GetRasterBand(1)));
}

TEST_F(UtilTest, CreateOutputDatasetNormalAndHeightModes) {
  constexpr char kDir[] = "/vsimem/util_test/out";
  constexpr char kTifPath[] = "/vsimem/util_test/out/normal.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };

  constexpr std::array<double, 6> kSrcGt = {100.0, 2.0,   0.5,
                                            200.0, -0.25, -3.0};
  const OGRSpatialReference utm = MakeUtmSrs();
  const std::vector<double> src_values(100, 10.0);
  GDALDatasetUniquePtr src_ds =
      CreateMemRaster(10, 10, GDT_Float64, src_values, kSrcGt, &utm);
  ASSERT_NE(nullptr, src_ds);
  GDALRasterBand* src_band = src_ds->GetRasterBand(1);
  ASSERT_NE(nullptr, src_band);

  constexpr Window kExtent{2, 6, 3, 8};

  // Normal mode -> GDT_Byte, shifted geotransform, copied SRS, nodata, DEFLATE.
  {
    Options opts;
    opts.outputFormat = "GTiff";
    opts.outputFilename = kTifPath;
    opts.outputMode = OutputMode::Normal;
    opts.nodataVal = 123.0;
    opts.creationOpts.AddNameValue("COMPRESS", "DEFLATE");

    DatasetPtr out_ds = createOutputDataset(*src_band, opts, kExtent);
    ASSERT_NE(nullptr, out_ds);
  }

  GDALDatasetUniquePtr reopened(
      GDALDataset::Open(kTifPath, GDAL_OF_READONLY | GDAL_OF_RASTER));
  ASSERT_NE(nullptr, reopened);
  EXPECT_EQ(4, reopened->GetRasterXSize());
  EXPECT_EQ(5, reopened->GetRasterYSize());
  GDALRasterBand* out_band = reopened->GetRasterBand(1);
  ASSERT_NE(nullptr, out_band);
  EXPECT_EQ(GDT_Byte, out_band->GetRasterDataType());

  int has_nodata = FALSE;
  EXPECT_DOUBLE_EQ(123.0, out_band->GetNoDataValue(&has_nodata));
  EXPECT_EQ(TRUE, has_nodata);
  EXPECT_STREQ("DEFLATE",
               reopened->GetMetadataItem("COMPRESSION", "IMAGE_STRUCTURE"));

  const OGRSpatialReference* out_srs = reopened->GetSpatialRef();
  ASSERT_NE(nullptr, out_srs);
  EXPECT_THAT(*out_srs, IsSameAs(utm));

  std::array<double, 6> dst_gt{};
  ASSERT_EQ(CE_None, reopened->GetGeoTransform(dst_gt.data()));
  // dst_gt[0] = 100 + 2*2 + 0.5*3 = 105.5; dst_gt[3] = 200 - 0.25*2 - 3*3 =
  // 190.5
  EXPECT_THAT(dst_gt, ElementsAre(DoubleNear(105.5, 1e-12), 2.0, 0.5,
                                  DoubleNear(190.5, 1e-12), -0.25, -3.0));

  // DEM mode with negative nodata (-1) -> GDT_Float64 and no nodata set.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.outputMode = OutputMode::DEM;
    opts.nodataVal = -1.0;

    DatasetPtr out_ds = createOutputDataset(*src_band, opts, kExtent);
    ASSERT_NE(nullptr, out_ds);
    GDALRasterBand* band = out_ds->GetRasterBand(1);
    ASSERT_NE(nullptr, band);
    EXPECT_EQ(GDT_Float64, band->GetRasterDataType());
    int nodata_flag = TRUE;
    band->GetNoDataValue(&nodata_flag);
    EXPECT_EQ(FALSE, nodata_flag);
  }

  // Ground mode with nodata = 0 -> GDT_Float64 and nodata = 0.0.
  {
    Options opts;
    opts.outputFormat = "MEM";
    opts.outputMode = OutputMode::Ground;
    opts.nodataVal = 0.0;

    DatasetPtr out_ds = createOutputDataset(*src_band, opts, kExtent);
    ASSERT_NE(nullptr, out_ds);
    GDALRasterBand* band = out_ds->GetRasterBand(1);
    ASSERT_NE(nullptr, band);
    EXPECT_EQ(GDT_Float64, band->GetRasterDataType());
    int nodata_flag = FALSE;
    EXPECT_DOUBLE_EQ(0.0, band->GetNoDataValue(&nodata_flag));
    EXPECT_EQ(TRUE, nodata_flag);
  }
}

TEST_F(UtilTest, CreateOutputDatasetErrors) {
  const std::vector<double> src_values(9, 0.0);
  GDALDatasetUniquePtr src_ds = CreateMemRaster(3, 3, GDT_Float64, src_values);
  ASSERT_NE(nullptr, src_ds);
  GDALRasterBand* src_band = src_ds->GetRasterBand(1);
  ASSERT_NE(nullptr, src_band);
  constexpr Window kExtent{0, 3, 0, 3};

  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  WithQuietHandler quiet;

  Options bad_driver;
  bad_driver.outputFormat = "NO_SUCH_DRIVER";
  CPLErrorReset();
  EXPECT_EQ(nullptr, createOutputDataset(*src_band, bad_driver, kExtent));
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
  EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("Cannot get driver"));

  Options bad_path;
  bad_path.outputFormat = "GTiff";
  bad_path.outputFilename = "";
  CPLErrorReset();
  EXPECT_EQ(nullptr, createOutputDataset(*src_band, bad_path, kExtent));
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
  EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("Cannot create dataset"));
}

// TODO(b/594848067): util.cpp:237-242 (`if (!pBand)`) is unreachable for
// standard 1-band MEM/GTiff Create() calls (still present upstream as of GDAL
// master ab8058bdb9, 2026-12-08).

}  // namespace
}  // namespace autotest2
