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
// Tests cumulative viewshed generation (alg/viewshed/cumulative.h and
// alg/viewshed/cumulative.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/cumulative.h
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/cumulative.cpp

#include "third_party/gdal/alg/viewshed/cumulative.h"

#include <array>
#include <cstdint>
#include <format>  // NOLINT
#include <string>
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
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

using ::gdal::viewshed::Cumulative;
using ::gdal::viewshed::Options;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::HasSubstr;

// TODO(b/594848186): Under ThreadSanitizer, limit Cumulative::numJobs to 1
// because concurrent executor threads open separate GTiff datasets and race in
// upstream GDALRasterBlock::Touch() on non-atomic global `poNewest` (unfixed
// upstream as of GDAL master ab8058bdb9, 2026-12-08).
#if defined(THREAD_SANITIZER) || defined(__SANITIZE_THREAD__)
constexpr uint8_t kDefaultNumJobs = 1;
#else
constexpr uint8_t kDefaultNumJobs = 2;
#endif

class CumulativeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    GDALRegister_MEM();
    GDALRegister_GTiff();
  }
};

TEST_F(CumulativeTest, NonExistentSourceFileReturnsFalse) {
  Options opts;
  opts.outputFormat = "GTiff";
  opts.outputFilename = "/vsimem/cumulative_test/missing/out.tif";
  Cumulative cumulative(opts);

  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  WithQuietHandler quiet;
  CPLErrorReset();
  EXPECT_FALSE(cumulative.run("/vsimem/cumulative_test/does_not_exist.tif"));
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
  EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("Unable open source file"));
}

TEST_F(CumulativeTest, FlatDemProducesUniformMaxVisibility) {
  constexpr char kDir[] = "/vsimem/cumulative_test/flat";
  constexpr char kInPath[] = "/vsimem/cumulative_test/flat/dem.tif";
  constexpr char kOutPath[] = "/vsimem/cumulative_test/flat/out.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };

  const OGRSpatialReference utm = MakeUtmSrs();
  constexpr std::array<double, 6> kGt = {100.0, 10.0, 0.0, 500.0, 0.0, -10.0};
  const std::vector<double> dem(16, 0.0);
  ASSERT_TRUE(CreateVsiTiffRaster(kInPath, 4, 4, dem, kGt, &utm));

  Options opts;
  opts.observer.z = 5.0;
  opts.curveCoeff = 0.0;
  opts.observerSpacing = 2;
  opts.numJobs = kDefaultNumJobs;
  opts.outputFormat = "GTiff";
  opts.outputFilename = kOutPath;

  ProgressRecorder progress;
  Cumulative cumulative(opts);
  ASSERT_TRUE(cumulative.run(kInPath, ProgressRecorder::Callback, &progress));
  ASSERT_FALSE(progress.entries.empty());
  EXPECT_DOUBLE_EQ(1.0, progress.entries.back().fraction);

  GDALDatasetUniquePtr out_ds(
      GDALDataset::Open(kOutPath, GDAL_OF_READONLY | GDAL_OF_RASTER));
  ASSERT_NE(nullptr, out_ds);
  EXPECT_EQ(4, out_ds->GetRasterXSize());
  EXPECT_EQ(4, out_ds->GetRasterYSize());

  std::array<double, 6> out_gt{};
  ASSERT_EQ(CE_None, out_ds->GetGeoTransform(out_gt.data()));
  EXPECT_THAT(out_gt, ElementsAre(100.0, 10.0, 0.0, 500.0, 0.0, -10.0));
  ASSERT_NE(nullptr, out_ds->GetSpatialRef());
  EXPECT_THAT(*out_ds->GetSpatialRef(), IsSameAs(utm));

  GDALRasterBand* out_band = out_ds->GetRasterBand(1);
  ASSERT_NE(nullptr, out_band);
  EXPECT_EQ(GDT_Byte, out_band->GetRasterDataType());
  auto pixels = ReadBandAsBytes(out_band);
  ASSERT_TRUE(pixels.has_value());
  EXPECT_THAT(*pixels, Each(255));
}

TEST_F(CumulativeTest, WallObstructionProducesExactScaledHeatmap) {
  constexpr char kDir[] = "/vsimem/cumulative_test/wall";
  constexpr char kInPath[] = "/vsimem/cumulative_test/wall/dem.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };

  // Tall wall along column x=1 separates left observers (x=0) from x=2,3.
  // clang-format off
  constexpr std::array<double, 16> kDem = {
      0.0, 100.0, 0.0, 0.0,
      0.0, 100.0, 0.0, 0.0,
      0.0, 100.0, 0.0, 0.0,
      0.0, 100.0, 0.0, 0.0,
  };
  // clang-format on
  constexpr std::array<double, 6> kGt = {0.0, 1.0, 0.0, 4.0, 0.0, -1.0};
  ASSERT_TRUE(CreateVsiTiffRaster(kInPath, 4, 4, kDem, kGt));

  // Raw observer visibility counts across observers (0,0), (0,2), (2,0), (2,2):
  // x=0: 2 (from x=0 observers) -> floor(2 * 255 / 4) = 127
  // x=1: 4 (wall top visible from all 4 observers) -> 255
  // x=2,3: 2 (from x=2 observers) -> floor(2 * 255 / 4) = 127
#if defined(THREAD_SANITIZER) || defined(__SANITIZE_THREAD__)
  for (uint8_t num_jobs : {uint8_t{1}}) {
#else
  for (uint8_t num_jobs : {uint8_t{1}, uint8_t{3}}) {
#endif
    const std::string out_path = std::format("{}/out_{}.tif", kDir, num_jobs);
    Options opts;
    opts.observer.z = 1.0;
    opts.curveCoeff = 0.0;
    opts.observerSpacing = 2;
    opts.numJobs = num_jobs;
    opts.outputFormat = "GTiff";
    opts.outputFilename = out_path;

    Cumulative cumulative(opts);
    ASSERT_TRUE(cumulative.run(kInPath))
        << "with numJobs=" << static_cast<int>(num_jobs);

    GDALDatasetUniquePtr out_ds(
        GDALDataset::Open(out_path.c_str(), GDAL_OF_READONLY | GDAL_OF_RASTER));
    ASSERT_NE(nullptr, out_ds);
    auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    EXPECT_THAT(*pixels, ElementsAre(127, 255, 127, 127,  //
                                     127, 255, 127, 127,  //
                                     127, 255, 127, 127,  //
                                     127, 255, 127, 127))
        << "with numJobs=" << static_cast<int>(num_jobs);
  }
}

TEST_F(CumulativeTest, AllZeroHeatmapSkipsScaling) {
  constexpr char kDir[] = "/vsimem/cumulative_test/zero";
  constexpr char kInPath[] = "/vsimem/cumulative_test/zero/dem.tif";
  constexpr char kOutPath[] = "/vsimem/cumulative_test/zero/out.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };

  const std::vector<double> dem(16, 0.0);
  constexpr std::array<double, 6> kGt = {0.0, 1.0, 0.0, 4.0, 0.0, -1.0};
  ASSERT_TRUE(CreateVsiTiffRaster(kInPath, 4, 4, dem, kGt));

  Options opts;
  opts.observer.z = 5.0;
  opts.minDistance = 100.0;
  opts.outOfRangeVal = 0.0;
  opts.curveCoeff = 0.0;
  opts.observerSpacing = 2;
  opts.numJobs = kDefaultNumJobs;
  opts.outputFormat = "GTiff";
  opts.outputFilename = kOutPath;

  Cumulative cumulative(opts);
  ASSERT_TRUE(cumulative.run(kInPath));

  GDALDatasetUniquePtr out_ds(
      GDALDataset::Open(kOutPath, GDAL_OF_READONLY | GDAL_OF_RASTER));
  ASSERT_NE(nullptr, out_ds);
  auto pixels = ReadBandAsBytes(out_ds->GetRasterBand(1));
  ASSERT_TRUE(pixels.has_value());
  EXPECT_THAT(*pixels, Each(0));
}

TEST_F(CumulativeTest, NoDataInputEmitsWarning) {
  constexpr char kDir[] = "/vsimem/cumulative_test/nodata";
  constexpr char kInPath[] = "/vsimem/cumulative_test/nodata/dem.tif";
  constexpr char kOutPath[] = "/vsimem/cumulative_test/nodata/out.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };

  // Place nodata at (3, 0) on row 0 and use a 4x2 DEM with observerSpacing=2
  // so observers only lie on row 0 (avoiding upstream non-atomic
  // ViewshedExecutor::m_hasFoundNoData TSan race) while keeping sightlines
  // among the 6 clean pixels unobstructed by nodata.
  // clang-format off
  constexpr std::array<double, 8> kDem = {
      0.0, 0.0, 0.0, -9999.0,
      0.0, 0.0, 0.0,     0.0,
  };
  // clang-format on
  constexpr std::array<double, 6> kGt = {0.0, 1.0, 0.0, 2.0, 0.0, -1.0};
  ASSERT_TRUE(CreateVsiTiffRaster(kInPath, 4, 2, kDem, kGt, nullptr, -9999.0));

  Options opts;
  opts.observer.z = 5.0;
  opts.curveCoeff = 0.0;
  opts.observerSpacing = 2;
  opts.numJobs = 1;
  opts.outputFormat = "GTiff";
  opts.outputFilename = kOutPath;

  Cumulative cumulative(opts);
  {
    absl::Cleanup reset_error = [] { CPLErrorReset(); };
    WithQuietHandler quiet;
    CPLErrorReset();
    ASSERT_TRUE(cumulative.run(kInPath));
    EXPECT_EQ(CE_Warning, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(),
                HasSubstr("Nodata value found in input DEM"));
  }

  GDALDatasetUniquePtr out_ds(
      GDALDataset::Open(kOutPath, GDAL_OF_READONLY | GDAL_OF_RASTER));
  ASSERT_NE(nullptr, out_ds);
  EXPECT_EQ(4, out_ds->GetRasterXSize());
  EXPECT_EQ(2, out_ds->GetRasterYSize());
  GDALRasterBand* out_band = out_ds->GetRasterBand(1);
  ASSERT_NE(nullptr, out_band);
  EXPECT_EQ(GDT_Byte, out_band->GetRasterDataType());
  auto pixels = ReadBandAsBytes(out_band);
  ASSERT_TRUE(pixels.has_value());
  ASSERT_EQ(8U, pixels->size());
  for (int idx : {0, 1, 2, 4, 5, 6}) {
    EXPECT_EQ(255, (*pixels)[idx]) << "at unobstructed index " << idx;
  }
}

TEST_F(CumulativeTest, OutputCreationFailureReturnsFalse) {
  constexpr char kDir[] = "/vsimem/cumulative_test/bad_out";
  constexpr char kInPath[] = "/vsimem/cumulative_test/bad_out/dem.tif";
  absl::Cleanup cleanup_dir = [&kDir] { VSIRmdirRecursive(kDir); };

  const std::vector<double> dem(4, 0.0);
  constexpr std::array<double, 6> kGt = {0.0, 1.0, 0.0, 2.0, 0.0, -1.0};
  ASSERT_TRUE(CreateVsiTiffRaster(kInPath, 2, 2, dem, kGt));

  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  WithQuietHandler quiet;

  {
    Options opts;
    opts.observer.z = 5.0;
    opts.observerSpacing = 2;
    opts.numJobs = 1;
    opts.outputFormat = "NONEXISTENT_DRIVER";
    opts.outputFilename = "/vsimem/cumulative_test/bad_out/unused.tif";

    Cumulative cumulative(opts);
    CPLErrorReset();
    EXPECT_FALSE(cumulative.run(kInPath));
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(),
                HasSubstr("Unable to write to output file"));
  }

  {
    Options opts;
    opts.observer.z = 5.0;
    opts.observerSpacing = 2;
    opts.numJobs = 1;
    opts.outputFormat = "GTiff";
    opts.outputFilename = "";

    Cumulative cumulative(opts);
    CPLErrorReset();
    EXPECT_FALSE(cumulative.run(kInPath));
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(),
                HasSubstr("Unable to write to output file"));
  }
  CPLErrorReset();
}

// TODO(b/594846920): Cumulative::run returns early on
// m_datasetQueue.isStopped() (cumulative.cpp:98-99) without calling
// m_rollupQueue.done() or sum.join(), which triggers std::terminate() in
// ~std::thread() (unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08).
// Progress-cancellation and executor-error paths cannot be tested safely until
// upstream fixes teardown.

}  // namespace
}  // namespace autotest2
