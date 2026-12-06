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

// Unit tests for third_party/gdal/frmts/hdf4/hdf-eos/gctp_wrap.c.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/hdf4/hdf-eos/gctp_wrap.c
//   https://gdal.org/drivers/raster/hdf4.html

#include <array>
#include <cstdint>
#include <numbers>

#include "testing/base/public/gunit.h"

// clang-format off
#pragma push_macro("FAIL")
#pragma push_macro("SUCCEED")
#undef FAIL
#undef SUCCEED
#include "third_party/hdf4/hdf/src/hdf.h"
#include "third_party/gdal/frmts/hdf4/hdf-eos/HdfEosDef.h"
#undef FAIL
#undef SUCCEED
#pragma pop_macro("SUCCEED")
#pragma pop_macro("FAIL")
// clang-format on

extern "C" {
using GctpTransformFn = int32_t (*)(double, double, double*, double*);

void for_init(int32_t outsys, int32_t outzone, float64* outparm,
              int32_t outdatum, char* fn27, char* fn83, int32_t* iflg,
              GctpTransformFn for_trans[]);

void inv_init(int32_t insys, int32_t inzone, float64* inparm, int32_t indatum,
              char* fn27, char* fn83, int32_t* iflg,
              GctpTransformFn inv_trans[]);
}  // extern "C"

namespace autotest2 {
namespace {

TEST(GctpWrapTest, UtmForwardAndInverseRoundTrip) {
  // Call for_init and inv_init once each so static hForCT / hInvCT handles in
  // gctp_wrap.c are not overwritten without being freed (gctp_destroy is
  // compiled out under GDAL_COMPILATION).
  constexpr double kDegToRad = std::numbers::pi / 180.0;
  constexpr double kLonDeg = -122.4;
  constexpr double kLatDeg = 37.8;
  constexpr double kLonRad = kLonDeg * kDegToRad;
  constexpr double kLatRad = kLatDeg * kDegToRad;
  constexpr double kCmLonRad = -123.0 * kDegToRad;
  constexpr int32_t kUtmZone10 = 10;
  constexpr int32_t kWgs84Spheroid = 12;

  std::array<float64, 15> proj_params{};
  std::array<GctpTransformFn, 128> for_trans{};
  std::array<GctpTransformFn, 128> inv_trans{};

  int32_t iflg = -1;
  for_init(GCTP_UTM, kUtmZone10, proj_params.data(), kWgs84Spheroid, nullptr,
           nullptr, &iflg, for_trans.data());
  ASSERT_EQ(0, iflg);
  ASSERT_NE(nullptr, for_trans[GCTP_UTM]);

  double x = 0.0;
  double y = 0.0;
  EXPECT_EQ(0, for_trans[GCTP_UTM](kLonRad, kLatRad, &x, &y));
  EXPECT_NEAR(552821.383, x, 0.01);
  EXPECT_NEAR(4183794.499, y, 0.01);

  // Verify central meridian at the equator reuses the initialized transform.
  double cm_x = 0.0;
  double cm_y = 0.0;
  EXPECT_EQ(0, for_trans[GCTP_UTM](kCmLonRad, 0.0, &cm_x, &cm_y));
  EXPECT_NEAR(500000.0, cm_x, 0.01);
  EXPECT_NEAR(0.0, cm_y, 0.01);

  iflg = -1;
  inv_init(GCTP_UTM, kUtmZone10, proj_params.data(), kWgs84Spheroid, nullptr,
           nullptr, &iflg, inv_trans.data());
  ASSERT_EQ(0, iflg);
  ASSERT_NE(nullptr, inv_trans[GCTP_UTM]);

  double lon_back_rad = 0.0;
  double lat_back_rad = 0.0;
  EXPECT_EQ(0, inv_trans[GCTP_UTM](x, y, &lon_back_rad, &lat_back_rad));
  EXPECT_NEAR(kLonRad, lon_back_rad, 1e-9);
  EXPECT_NEAR(kLatRad, lat_back_rad, 1e-9);

  double cm_lon_back_rad = 0.0;
  double cm_lat_back_rad = 0.0;
  EXPECT_EQ(
      0, inv_trans[GCTP_UTM](cm_x, cm_y, &cm_lon_back_rad, &cm_lat_back_rad));
  EXPECT_NEAR(kCmLonRad, cm_lon_back_rad, 1e-9);
  EXPECT_NEAR(0.0, cm_lat_back_rad, 1e-9);
}

// TODO: b/335317901 - gctp_destroy is compiled out under GDAL_COMPILATION, so
// unsupported-projection and null-CT error paths cannot be tested here without
// overwriting static hForCT/hInvCT.

}  // namespace
}  // namespace autotest2
