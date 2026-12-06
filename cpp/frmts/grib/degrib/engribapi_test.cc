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
// Tests degrib engribapi.c and engribapi.h.
// See also:
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/engribapi.c
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/engribapi.h

#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/degrib/engribapi.h"
}

#include <array>
#include <bit>
#include <span>  // NOLINT
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;

TEST(EngribApiTest, InitFreeAndBasicSections) {
  enGribMeta en = {};
  initEnGribMeta(&en);
  absl::Cleanup cleanup = [&en]() { freeEnGribMeta(&en); };

  fillSect0(&en, 0);
  EXPECT_EQ(0, en.sec0[0]);
  EXPECT_EQ(2, en.sec0[1]);

  fillSect1(&en, 7, 14, 3, 1, 1, 2024, 3, 5, 12, 30, 0, 0, 1);
  EXPECT_EQ(7, en.sec1[0]);
  EXPECT_EQ(14, en.sec1[1]);
  EXPECT_EQ(2024, en.sec1[5]);

  // Sect 2: free when empty, allocate, shrink, grow, free again.
  fillSect2(&en, nullptr, 0);
  EXPECT_EQ(nullptr, en.sec2);

  std::array<uChar, 6> s2_small = {1, 2, 3, 4, 5, 6};
  fillSect2(&en, s2_small.data(), 4);
  EXPECT_EQ(4, en.lenSec2);
  ASSERT_NE(nullptr, en.sec2);

  fillSect2(&en, s2_small.data(), 6);
  EXPECT_EQ(6, en.lenSec2);

  fillSect2(&en, s2_small.data(), 2);
  EXPECT_EQ(2, en.lenSec2);

  fillSect2(&en, nullptr, 0);
  EXPECT_EQ(nullptr, en.sec2);
  EXPECT_EQ(0, en.lenSec2);
}

TEST(EngribApiTest, FillSect3ProjectionsEarthShapesAndErrors) {
  enGribMeta en = {};
  initEnGribMeta(&en);
  absl::Cleanup cleanup = [&en]() { freeEnGribMeta(&en); };

  // Error codes.
  EXPECT_EQ(-1, fillSect3(&en, 65535, 6371.229, 6371.229, 2, 2, 0, 0, 1, 1, 1,
                          1, 0, 64, 0, 0, 0, 0, 0, 0, 0, 0, 0));
  EXPECT_EQ(-2, fillSect3(&en, 9999, 6371.229, 6371.229, 2, 2, 0, 0, 1, 1, 1, 1,
                          0, 64, 0, 0, 0, 0, 0, 0, 0, 0, 0));
  EXPECT_EQ(-1, fillSect3(&en, 120, 6371.229, 6371.229, 2, 2, 0, 0, 1, 1, 1, 1,
                          0, 64, 0, 0, 0, 0, 0, 0, 0, 0, 0));
  EXPECT_EQ(-3, fillSect3(&en, 0, 6371.229, 6371.229, 2, 2, 0, 0, 1, 1, 1, 1, 0,
                          64, 0, 1, 0, 0, 0, 0, 0, 0, 0));
  EXPECT_EQ(-4, fillSect3(&en, 1, 6371.229, 6371.229, 2, 2, 0, 0, 1, 1, 1, 1, 0,
                          64, 0, 0, 0, 0, 0, 0, 0, 0, 0));

  // Lat/Lon (tmpl 0) with custom angle/subDivis and wrapped lon + shapes 0,
  // 1, 6.
  EXPECT_EQ(
      72, fillSect3(&en, 0, 6367.47, 6367.47, 10, 8, 30.0, -100.0, 40.0, 370.0,
                    1.0, 1.0, 48, 64, 0, 1, 1000000, 0, 0, 0, 0, 0, 0));
  EXPECT_EQ(0, en.gdsTmpl[0]);
  EXPECT_EQ(10, en.gdsTmpl[7]);
  EXPECT_EQ(8, en.gdsTmpl[8]);
  EXPECT_EQ(260000000, en.gdsTmpl[12]);
  EXPECT_EQ(48, en.gdsTmpl[13]);
  EXPECT_EQ(64, en.gdsTmpl[18]);

  // Mercator (tmpl 10), Polar (tmpl 20), Lambert (tmpl 30) with shapes 1, 2,
  // 4, 6, 7.
  EXPECT_EQ(72,
            fillSect3(&en, 10, 6371.0, 6371.0, 10, 8, 20.0, -90.0, 30.0, -80.0,
                      5.0, 5.0, 48, 64, 0, 0, 0, 22.5, -85.0, 0, 0, 0, 0));
  EXPECT_EQ(1, en.gdsTmpl[0]);
  EXPECT_EQ(10, en.gdsTmpl[7]);
  EXPECT_EQ(8, en.gdsTmpl[8]);
  EXPECT_EQ(22500000, en.gdsTmpl[12]);
  EXPECT_EQ(30000000, en.gdsTmpl[13]);

  EXPECT_EQ(
      65, fillSect3(&en, 20, 6378.16, 6356.775, 10, 8, 40.0, -105.0, 0, 0, 10.0,
                    10.0, 48, 64, 0, 0, 0, 60.0, -95.0, 0, 0, 0, 0));
  EXPECT_EQ(2, en.gdsTmpl[0]);
  EXPECT_EQ(10, en.gdsTmpl[7]);
  EXPECT_EQ(8, en.gdsTmpl[8]);
  EXPECT_EQ(60000000, en.gdsTmpl[12]);
  EXPECT_EQ(265000000, en.gdsTmpl[13]);

  EXPECT_EQ(81, fillSect3(&en, 30, 6378.137, 6356.752314, 10, 8, 30.0, -100.0,
                          0, 0, 5.0, 5.0, 48, 64, 0, 0, 0, 35.0, -95.0, 30.0,
                          40.0, -90.0, 0.0));
  EXPECT_EQ(4, en.gdsTmpl[0]);
  EXPECT_EQ(30000000, en.gdsTmpl[18]);
  EXPECT_EQ(40000000, en.gdsTmpl[19]);

  EXPECT_EQ(
      81, fillSect3(&en, 30, 6371.229, 6371.229, 10, 8, 30.0, -100.0, 0, 0, 5.0,
                    5.0, 48, 64, 0, 0, 0, 35.0, -95.0, 30.0, 40.0, -90.0, 0.0));
  EXPECT_EQ(6, en.gdsTmpl[0]);

  EXPECT_EQ(
      81, fillSect3(&en, 30, 6378.0, 6357.0, 10, 8, 30.0, -100.0, 0, 0, 5.0,
                    5.0, 48, 64, 0, 0, 0, 35.0, -95.0, 30.0, 40.0, -90.0, 0.0));
  EXPECT_EQ(7, en.gdsTmpl[0]);
}

TEST(EngribApiTest, FillSect4AllTemplatesAndErrors) {
  enGribMeta en = {};
  initEnGribMeta(&en);
  absl::Cleanup cleanup = [&en]() { freeEnGribMeta(&en); };

  sect4IntervalType interval = {};
  interval.processID = 1;
  interval.incrType = 2;
  interval.timeRangeUnit = 1;
  interval.lenTime = 6;
  interval.incrUnit = 1;
  interval.timeIncr = 0;

  // Error checks before fillSect4_0.
  EXPECT_EQ(-1, fillSect4_0(&en, 20, 0, 0, 2, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(-3, fillSect4_0(&en, 0, 0, 0, 2, 0, 1, 0, 0, 3, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(-3, fillSect4_0(&en, 0, 0, 0, 2, 0, 1, 0, 0, 99, 3600, 1, 0, 0, 255,
                            0, 0));

  // Template 4.0 with both cutoff missing/present and both surfaces
  // missing/present.
  EXPECT_EQ(34, fillSect4_0(&en, 0, 0, 0, 2, 0, 1, 1, 5400, 1, 3600, 255, 0, 0,
                            1, 0, 0));
  EXPECT_EQ(1, en.pdsTmpl[5]);
  EXPECT_EQ(30, en.pdsTmpl[6]);
  EXPECT_EQ(1, en.pdsTmpl[8]);
  EXPECT_EQ(GRIB2MISSING_s1, en.pdsTmpl[10]);
  EXPECT_EQ(-1, fillSect4_1(&en, 99, 1, 1, 10));
  EXPECT_EQ(-1, fillSect4_1(&en, 1, 1, 1, 10));  // ipdsnum == 0

  // Template 4.1.
  EXPECT_EQ(34, fillSect4_0(&en, 1, 0, 0, 2, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(37, fillSect4_1(&en, 1, 3, 2, 20));
  EXPECT_EQ(1, en.ipdsnum);
  ASSERT_EQ(18, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(3, 2, 20));

  // Template 4.2.
  EXPECT_EQ(-1, fillSect4_2(&en, 99, 10, 0));
  EXPECT_EQ(-1, fillSect4_2(&en, 2, 10, 0));
  EXPECT_EQ(34, fillSect4_0(&en, 2, 0, 0, 2, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(36, fillSect4_2(&en, 2, 10, 4));
  EXPECT_EQ(2, en.ipdsnum);
  ASSERT_EQ(17, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(4, 10));

  // Template 4.5 (missing & valid limit scales).
  EXPECT_EQ(-1, fillSect4_5(&en, 99, 10, 1, 1, 0, 0, 0, 1));
  EXPECT_EQ(-1, fillSect4_5(&en, 5, 10, 1, 1, 0, 0, 0, 1));
  EXPECT_EQ(34, fillSect4_0(&en, 5, 1, 8, 5, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(47, fillSect4_5(&en, 5, 10, 1, 2, GRIB2MISSING_s1, 0,
                            GRIB2MISSING_s1, 0));
  EXPECT_EQ(5, en.ipdsnum);
  ASSERT_EQ(22, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(1, 10, 2, GRIB2MISSING_s1, GRIB2MISSING_s4,
                          GRIB2MISSING_s1, GRIB2MISSING_s4));
  EXPECT_EQ(47, fillSect4_5(&en, 5, 10, 1, 2, 2, 0.5, 2, 2.5));
  ASSERT_EQ(22, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(1, 10, 2, 2, 50, 2, 250));

  // Template 4.8.
  EXPECT_EQ(-1, fillSect4_8(&en, 99, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(-1, fillSect4_8(&en, 8, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(34, fillSect4_0(&en, 8, 1, 8, 2, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(-4, fillSect4_8(&en, 8, 2024, 3, 5, 12, 0, 0, 2, 0, &interval));
  EXPECT_EQ(58, fillSect4_8(&en, 8, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(8, en.ipdsnum);
  ASSERT_EQ(29, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(2024, 3, 5, 12, 0, 0, 1, 0, 1, 2, 1, 6, 1, 0));

  // Template 4.9.
  EXPECT_EQ(-1, fillSect4_9(&en, 99, 10, 1, 1, 0, 0, 0, 1, 2024, 3, 5, 12, 0, 0,
                            1, 0, &interval));
  EXPECT_EQ(-1, fillSect4_9(&en, 9, 10, 1, 1, 0, 0, 0, 1, 2024, 3, 5, 12, 0, 0,
                            1, 0, &interval));
  EXPECT_EQ(34, fillSect4_0(&en, 9, 1, 8, 5, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(-4, fillSect4_9(&en, 9, 10, 1, 1, 0, 0, 0, 1, 2024, 3, 5, 12, 0, 0,
                            2, 0, &interval));
  EXPECT_EQ(
      71, fillSect4_9(&en, 9, 10, 1, 2, GRIB2MISSING_s1, 0, GRIB2MISSING_s1, 0,
                      2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(9, en.ipdsnum);
  ASSERT_EQ(36, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(1, 10, 2, GRIB2MISSING_s1, GRIB2MISSING_s4,
                          GRIB2MISSING_s1, GRIB2MISSING_s4, 2024, 3, 5, 12, 0,
                          0, 1, 0, 1, 2, 1, 6, 1, 0));
  EXPECT_EQ(71, fillSect4_9(&en, 9, 10, 1, 2, 2, 0.25, 2, 1.25, 2024, 3, 5, 12,
                            0, 0, 1, 0, &interval));
  ASSERT_EQ(36, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(1, 10, 2, 2, 25, 2, 125, 2024, 3, 5, 12, 0, 0, 1, 0,
                          1, 2, 1, 6, 1, 0));

  // Template 4.10.
  EXPECT_EQ(-1,
            fillSect4_10(&en, 99, 50, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(-1,
            fillSect4_10(&en, 10, 50, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(34, fillSect4_0(&en, 10, 0, 0, 6, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(-4,
            fillSect4_10(&en, 10, 50, 2024, 3, 5, 12, 0, 0, 2, 0, &interval));
  EXPECT_EQ(59,
            fillSect4_10(&en, 10, 50, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(10, en.ipdsnum);
  ASSERT_EQ(30, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(50, 2024, 3, 5, 12, 0, 0, 1, 0, 1, 2, 1, 6, 1, 0));

  // Template 4.12.
  EXPECT_EQ(
      -1, fillSect4_12(&en, 99, 10, 0, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(
      -1, fillSect4_12(&en, 12, 10, 0, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(34, fillSect4_0(&en, 12, 0, 0, 4, 0, 1, 0, 0, 1, 3600, 1, 0, 0, 255,
                            0, 0));
  EXPECT_EQ(
      -4, fillSect4_12(&en, 12, 10, 2, 2024, 3, 5, 12, 0, 0, 2, 0, &interval));
  EXPECT_EQ(
      60, fillSect4_12(&en, 12, 10, 2, 2024, 3, 5, 12, 0, 0, 1, 0, &interval));
  EXPECT_EQ(12, en.ipdsnum);
  ASSERT_EQ(31, en.lenPdsTmpl);
  EXPECT_THAT(std::span(en.pdsTmpl, en.lenPdsTmpl).subspan(15),
              ElementsAre(2, 10, 2024, 3, 5, 12, 0, 0, 1, 0, 1, 2, 1, 6, 1, 0));
}

TEST(EngribApiTest, FillSect5AndFillGrid) {
  enGribMeta en = {};
  initEnGribMeta(&en);
  absl::Cleanup cleanup = [&en]() { freeEnGribMeta(&en); };

  EXPECT_EQ(-2, fillSect5(&en, 9999, 0, 0, 0, 0, 0, 0, 0));
  EXPECT_EQ(21, fillSect5(&en, 0, 0, 1, 0, 0, 0, 0, 0));
  EXPECT_EQ(0, en.idrsnum);
  ASSERT_EQ(5, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 0));

  EXPECT_EQ(47, fillSect5(&en, 2, 0, 1, 1, 1, 9999, 0, 0));
  EXPECT_EQ(2, en.idrsnum);
  ASSERT_EQ(16, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 1, 9999, 1, 9999, 0, 9999, 9999,
                          9999, 9999, 9999, 9999, 9999));

  EXPECT_EQ(47, fillSect5(&en, 2, 0, 1, 0, 2, 9999, 9998, 0));
  EXPECT_EQ(2, en.idrsnum);
  ASSERT_EQ(16, en.lenDrsTmpl);
  EXPECT_THAT(
      std::span(en.drsTmpl, en.lenDrsTmpl),
      ElementsAre(9999, 0, 1, 9999, 0, 9999, 2, std::bit_cast<sInt4>(9999.0f),
                  std::bit_cast<sInt4>(9998.0f), 9999, 9999, 9999, 9999, 9999,
                  9999, 9999));

  EXPECT_EQ(49, fillSect5(&en, 3, 0, 1, 1, 1, 9999, 0, 2));
  EXPECT_EQ(3, en.idrsnum);
  ASSERT_EQ(18, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 1, 9999, 1, 9999, 0, 9999, 9999,
                          9999, 9999, 9999, 9999, 9999, 2, 9999));

  EXPECT_EQ(-3, fillSect5(&en, 3, 0, 1, 0, 1, 9999, 0, 3));
  EXPECT_EQ(49, fillSect5(&en, 3, 0, 1, 0, 1, 9999, 0, 1));
  EXPECT_EQ(3, en.idrsnum);
  ASSERT_EQ(18, en.lenDrsTmpl);
  EXPECT_THAT(
      std::span(en.drsTmpl, en.lenDrsTmpl),
      ElementsAre(9999, 0, 1, 9999, 0, 9999, 1, std::bit_cast<sInt4>(9999.0f),
                  std::bit_cast<sInt4>(0.0f), 9999, 9999, 9999, 9999, 9999,
                  9999, 9999, 1, 9999));

  EXPECT_EQ(23, fillSect5(&en, 40, 0, 1, 0, 0, 0, 0, 0));
  EXPECT_EQ(40, en.idrsnum);
  ASSERT_EQ(7, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 0, 9999, 9999));

  EXPECT_EQ(23, fillSect5(&en, 40000, 0, 1, 0, 0, 0, 0, 0));
  EXPECT_EQ(40000, en.idrsnum);
  ASSERT_EQ(7, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 0, 9999, 9999));

  EXPECT_EQ(21, fillSect5(&en, 41, 0, 1, 0, 0, 0, 0, 0));
  EXPECT_EQ(41, en.idrsnum);
  ASSERT_EQ(5, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 0));

  EXPECT_EQ(21, fillSect5(&en, 40010, 0, 1, 0, 0, 0, 0, 0));
  EXPECT_EQ(40010, en.idrsnum);
  ASSERT_EQ(5, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 0));

  EXPECT_EQ(24, fillSect5(&en, 50, 0, 1, 0, 0, 0, 0, 0));
  EXPECT_EQ(50, en.idrsnum);
  ASSERT_EQ(5, en.lenDrsTmpl);
  EXPECT_THAT(std::span(en.drsTmpl, en.lenDrsTmpl),
              ElementsAre(9999, 0, 1, 9999, 9999));

  EXPECT_EQ(35, fillSect5(&en, 51, 0, 1, 0, 0, 0, 0, 0));
  EXPECT_EQ(51, en.idrsnum);
  ASSERT_EQ(10, en.lenDrsTmpl);
  EXPECT_THAT(
      std::span(en.drsTmpl, en.lenDrsTmpl),
      ElementsAre(9999, 0, 1, 9999, 9999, 9999, 9999, 9999, 9999, 9999));

  EXPECT_EQ(-4, fillSect5(&en, 4, 0, 1, 0, 0, 0, 0, 0));

  std::vector<double> data = {1.0, 9999.0, 3.0, 9998.0, 5.0, 6.0};
  EXPECT_EQ(-1, fillGrid(&en, data.data(), 6, 3, 2, 1, 0, 0, 0, 0));
  EXPECT_EQ(-2, fillGrid(&en, data.data(), 6, 3, 2, 0, 0, 0, 0, 0));
  EXPECT_EQ(-3, fillGrid(&en, data.data(), 5, 3, 2, 0, 0, 1, 9999, 0));

  // ibmap=255 non-boustified & boustified: return = 6 + (5 + 6 * 4) = 35.
  EXPECT_EQ(35, fillGrid(&en, data.data(), 6, 3, 2, 255, 0, 0, 0, 0));
  EXPECT_FLOAT_EQ(5.0f, en.fld[4]);
  EXPECT_EQ(35, fillGrid(&en, data.data(), 6, 3, 2, 255, 1, 0, 0, 0));
  // Second row reversed: indices 3, 4, 5 become elements 5, 4, 3.
  EXPECT_FLOAT_EQ(6.0f, en.fld[3]);
  EXPECT_FLOAT_EQ(9998.0f, en.fld[5]);

  // Grow buffer with ibmap=0, boustified & non-boustified, primary &
  // secondary missing values: return = (6 + 8/8 + 1) + (5 + 8 * 4) = 45.
  std::vector<double> larger_data = {1.0, 9999.0, 3.0, 9998.0,
                                     5.0, 6.0,    7.0, 8.0};
  EXPECT_EQ(45, fillGrid(&en, larger_data.data(), 8, 4, 2, 0, 0, 2, 9999.0f,
                         9998.0f));
  EXPECT_EQ(1, en.bmap[0]);
  EXPECT_EQ(0, en.bmap[1]);
  EXPECT_EQ(0, en.bmap[3]);

  EXPECT_EQ(45, fillGrid(&en, larger_data.data(), 8, 4, 2, 0, 1, 2, 9999.0f,
                         9998.0f));
  EXPECT_EQ(1, en.bmap[4]);
  EXPECT_EQ(1, en.bmap[7]);
  EXPECT_FLOAT_EQ(8.0f, en.fld[4]);
  EXPECT_FLOAT_EQ(5.0f, en.fld[7]);
}

// TODO(b/335317901): Exercise remaining projection earth-shape branches in
// engribapi.c.

}  // namespace
}  // namespace autotest2
