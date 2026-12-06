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
// Tests degrib metaparse.cpp and meta.h.
// Note: FreqPrint() is compiled out under #ifdef unused_by_GDAL, and
// MetaPrint() / MetaPrintGDS() are compiled out under #if 0.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/metaparse.cpp
//   https://www.weather.gov/mdl/degrib_home
//   https://gdal.org/drivers/raster/grib.html

#include <array>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/vsimem.h"
// clang-format off
#include "third_party/gdal/port/cpl_vsi.h"  // IWYU pragma: keep
// clang-format on
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/myerror.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"

namespace autotest2 {
namespace {

using ::testing::HasSubstr;
using UniqueCString = std::unique_ptr<char, FreeDeleter>;

constexpr sInt4 kGribMagic = 1196575042L;  // "GRIB" big-endian int32.

struct MetaInputs {
  std::vector<sInt4> is0 = std::vector<sInt4>(16, 0);
  std::vector<sInt4> is1 = std::vector<sInt4>(21, 0);
  std::vector<sInt4> is2 = std::vector<sInt4>(8, 0);
  std::vector<float> rdat = std::vector<float>(16, 0.0f);
  std::vector<sInt4> idat = std::vector<sInt4>(64, 0);
  std::vector<sInt4> is3 = std::vector<sInt4>(96, 0);
  std::vector<sInt4> is4 = std::vector<sInt4>(80, 0);
  std::vector<sInt4> is5 = std::vector<sInt4>(32, 0);
  sInt4 grib_len = 256;
  float xmissp = 9999.0f;
  float xmisss = 9998.0f;
  int simp_ver = 4;
  int simp_wwa = 1;

  MetaInputs() {
    is0[0] = kGribMagic;
    is0[6] = 0;  // meteo
    is0[7] = 2;  // edition 2
    is0[8] = grib_len;

    is1[4] = 1;
    is1[5] = 7;   // NCEP
    is1[7] = 0;   // subcenter
    is1[9] = 2;   // master version
    is1[10] = 1;  // local version
    is1[11] = 1;  // sigTime
    is1[12] = 2024;
    is1[14] = 3;
    is1[15] = 5;
    is1[16] = 12;
    is1[17] = 0;
    is1[18] = 0;
    is1[19] = 0;  // operStatus
    is1[20] = 1;  // dataType

    is3[4] = 3;
    is3[5] = 0;  // Table 3.1
    is3[6] = 6;  // numPts = Nx * Ny
    is3[10] = 0;
    is3[11] = 0;
    is3[12] = GS3_LATLON;
    is3[14] = 6;  // sphere 6371.229 km
    is3[30] = 3;  // Nx
    is3[34] = 2;  // Ny
    is3[46] = 30000000;
    is3[50] = 260000000;
    is3[54] = 0;
    is3[55] = 31000000;
    is3[59] = 262000000;
    is3[63] = 1000000;
    is3[67] = 1000000;
    is3[71] = GRIB2BIT_2;  // scan = 64

    is4[4] = 4;
    is4[5] = 0;  // numCoord
    is4[7] = GS4_ANALYSIS;
    is4[9] = CAT_TEMP;
    is4[10] = TEMP_TEMP;
    is4[11] = 2;  // genProcess
    is4[14] = 0;  // cutoff hr
    is4[16] = 0;  // cutoff min
    is4[17] = 1;  // hour
    is4[18] = 6;  // +6h
    is4[22] = 1;  // SFC
    is4[23] = 0;
    is4[24] = 0;
    is4[28] = GRIB2MISSING_u1;
    is4[29] = GRIB2MISSING_s1;
    is4[30] = GRIB2MISSING_s4;

    is5[4] = 5;
    is5[9] = GS5_SIMPLE;
    is5[20] = 0;  // float
  }

  int Parse(grib_MetaData* meta, std::string* err_out = nullptr) {
    const int rc = MetaParse(meta, is0.data(), static_cast<sInt4>(is0.size()),
                             is1.data(), static_cast<sInt4>(is1.size()),
                             is2.data(), static_cast<sInt4>(is2.size()),
                             rdat.data(), static_cast<sInt4>(rdat.size()),
                             idat.data(), static_cast<sInt4>(idat.size()),
                             is3.data(), static_cast<sInt4>(is3.size()),
                             is4.data(), static_cast<sInt4>(is4.size()),
                             is5.data(), static_cast<sInt4>(is5.size()),
                             grib_len, xmissp, xmisss, simp_ver, simp_wwa);
    UniqueCString err(errSprintf(nullptr));
    if (err_out != nullptr) {
      *err_out = (err != nullptr) ? err.get() : "";
    }
    return rc;
  }
};

std::vector<sInt4> EncodeNullStringsToIdat(const std::vector<std::string>& strs,
                                           bool include_trailing_nul = true) {
  std::vector<sInt4> idat;
  for (const std::string& item : strs) {
    const std::size_t len = item.size() + (include_trailing_nul ? 1 : 0);
    idat.push_back(static_cast<sInt4>(len));
    idat.push_back(0);  // decimal scale factor (ignored)
    for (const char c : item) {
      idat.push_back(static_cast<unsigned char>(c));
    }
    if (include_trailing_nul) {
      idat.push_back('\0');
    }
  }
  idat.push_back(0);  // groupLen == 0 terminator
  return idat;
}

TEST(MetaParseTest, InitFreeTimeAndTwoCompHelpers) {
  grib_MetaData meta = {};
  MetaInit(&meta);
  absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
  EXPECT_EQ(GS2_NONE, meta.pds2.sect2.ptrType);
  EXPECT_EQ(nullptr, meta.element);

  // Valid ParseTime including pre-1970 negative timestamps (handled by Clock).
  double ans_time = 0.0;
  EXPECT_EQ(0, ParseTime(&ans_time, 2024, 3, 5, 12, 30, 45));
  EXPECT_DOUBLE_EQ(1709641845.0, ans_time);
  EXPECT_EQ(0, ParseTime(&ans_time, 1960, 1, 15, 0, 0, 0));
  EXPECT_DOUBLE_EQ(-314409600.0, ans_time);

  // Out-of-range month/day fields fail ParseTime.
  EXPECT_EQ(-1, ParseTime(&ans_time, 2024, 13, 1, 0, 0, 0));
  EXPECT_EQ(-1, ParseTime(&ans_time, 2024, 1, 0, 0, 0, 0));
  EXPECT_EQ(-1, ParseTime(&ans_time, 2024, 1, 32, 0, 0, 0));
  UniqueCString err(errSprintf(nullptr));
  ASSERT_NE(nullptr, err);
  EXPECT_THAT(err.get(), HasSubstr("ParseTime:: Problems with"));

  // GRIB1 time units (ParseSect4Time2secV1).
  constexpr std::array<std::pair<int, double>, 7> kV1Units = {{
      {0, 120.0},
      {1, 7200.0},
      {2, 172800.0},
      {10, 21600.0},
      {11, 43200.0},
      {12, 86400.0},
      {254, 2.0},
  }};
  for (const auto& [unit, expected] : kV1Units) {
    double sec = -1.0;
    EXPECT_EQ(0, ParseSect4Time2secV1(2, unit, &sec)) << "unit=" << unit;
    EXPECT_DOUBLE_EQ(expected, sec);
  }
  EXPECT_EQ(-1, ParseSect4Time2secV1(2, 3, &ans_time));
  EXPECT_EQ(-1, ParseSect4Time2secV1(2, 99, &ans_time));

  // GRIB2 time units (ParseSect4Time2sec), calendar units, and overflows.
  double ref_time = 0.0;
  ASSERT_EQ(0, ParseTime(&ref_time, 2024, 1, 15, 0, 0, 0));
  double sec = 0.0;
  EXPECT_EQ(0, ParseSect4Time2sec(ref_time, 3, 13, &sec));
  EXPECT_DOUBLE_EQ(3.0, sec);
  EXPECT_EQ(0, ParseSect4Time2sec(ref_time, 2, 3, &sec));
  EXPECT_DOUBLE_EQ(5184000.0, sec);  // Jan 15 -> Mar 15 2024 (60 leap days)
  EXPECT_EQ(0, ParseSect4Time2sec(ref_time, 1, 4, &sec));
  EXPECT_EQ(0, ParseSect4Time2sec(ref_time, 1, 5, &sec));
  EXPECT_EQ(0, ParseSect4Time2sec(ref_time, 1, 6, &sec));
  EXPECT_EQ(0, ParseSect4Time2sec(ref_time, 1, 7, &sec));

  constexpr sInt4 kMaxSInt4 = std::numeric_limits<sInt4>::max();
  constexpr sInt4 kMinSInt4 = std::numeric_limits<sInt4>::min();
  EXPECT_EQ(-1, ParseSect4Time2sec(ref_time, kMaxSInt4 / 10 + 1, 5, &sec));
  EXPECT_EQ(-1, ParseSect4Time2sec(ref_time, kMinSInt4 / 10 - 1, 5, &sec));
  EXPECT_EQ(-1, ParseSect4Time2sec(ref_time, kMaxSInt4 / 30 + 1, 6, &sec));
  EXPECT_EQ(-1, ParseSect4Time2sec(ref_time, kMinSInt4 / 30 - 1, 6, &sec));
  EXPECT_EQ(-1, ParseSect4Time2sec(ref_time, kMaxSInt4 / 100 + 1, 7, &sec));
  EXPECT_EQ(-1, ParseSect4Time2sec(ref_time, kMinSInt4 / 100 - 1, 7, &sec));
  EXPECT_EQ(-1, ParseSect4Time2sec(ref_time, 1, 99, &sec));

  // sbit_2Comp_fourByte & sbit_2Comp_oneByte.
  EXPECT_EQ(5, sbit_2Comp_fourByte(5));
  EXPECT_EQ(GRIB2MISSING_s4, sbit_2Comp_fourByte(GRIB2MISSING_s4));
  EXPECT_EQ(0, sbit_2Comp_fourByte(kMinSInt4));
  EXPECT_EQ(-2, sbit_2Comp_fourByte(-2));
  EXPECT_EQ(-2, sbit_2Comp_fourByte(static_cast<sInt4>(0x80000002U)));

  EXPECT_EQ(5, sbit_2Comp_oneByte(5));
  EXPECT_EQ(GRIB2MISSING_s1, sbit_2Comp_oneByte(GRIB2MISSING_s1));
  EXPECT_EQ(-2, sbit_2Comp_oneByte(static_cast<sChar>(-2)));
  EXPECT_EQ(-2, sbit_2Comp_oneByte(static_cast<sChar>(0x82)));
}

TEST(MetaParseTest, Section0AndSection1VariantsAndErrors) {
  {
    MetaInputs in;
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    std::string err;
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_STREQ("TMP", meta.element);

    // Re-parsing into the same meta frees previous element/unitName/comment.
    in.is1[9] = 0;  // mstrVersion == 0 logs printf warning (no errSprintf)
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_EQ(0, meta.pds2.mstrVersion);
    in.is1[9] = 255;  // mstrVersion == 255 local branch
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ(255, meta.pds2.mstrVersion);
    in.is1[9] = 6;   // mstrVersion > 5 warning branch
    in.is1[10] = 2;  // lclVersion > 1 warning branch
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ(6, meta.pds2.mstrVersion);
    EXPECT_EQ(2, meta.pds2.lclVersion);
  }

  // Note: MetaParse logs section 0..5 errors via errSprintf and comments out
  // `return ierr;`, returning 0.
  {
    MetaInputs in;
    in.is0[0] = 0;     // bad magic
    in.is1[4] = 99;    // mislabeled sect 1
    in.is2.resize(3);  // ns2 < 7
    in.is3[4] = 99;
    in.is4[4] = 99;
    in.is5[4] = 99;
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    std::string err;
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Parse error Section 0"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 1"));
    EXPECT_THAT(err, HasSubstr("ns2 was too small"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 5"));
  }
  {
    MetaInputs in;
    in.is0.resize(5);
    in.is1.resize(10);
    in.is3.resize(5);
    in.is4.resize(5);
    in.is5.resize(5);
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    std::string err;
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Parse error Section 0"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 1"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
    EXPECT_THAT(err, HasSubstr("Parse error Section 5"));
  }
  {
    // Separate valid-length Section 1 with bad month (99) hits ParseTime
    // failure inside ParseSect1.
    MetaInputs in;
    in.is1[14] = 99;
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    std::string err;
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Parse error Section 1"));
  }
}

template <typename CustomizeFn>
double ParseWithS3(CustomizeFn&& customize, std::string* err_out = nullptr,
                   grib_MetaData* meta_out = nullptr) {
  MetaInputs in;
  customize(in);
  grib_MetaData local_meta = {};
  grib_MetaData* meta = meta_out ? meta_out : &local_meta;
  MetaInit(meta);
  absl::Cleanup free_local = [&]() {
    if (!meta_out) {
      MetaFree(&local_meta);
    }
  };
  std::string err;
  EXPECT_EQ(0, in.Parse(meta, &err));
  if (err_out != nullptr) {
    *err_out = std::move(err);
  }
  return meta->gds.majEarth;
}

TEST(MetaParseTest, Section3EarthShapesAndProjections) {
  std::string err;
  EXPECT_DOUBLE_EQ(6367.47,
                   ParseWithS3([](MetaInputs& in) { in.is3[14] = 0; }, &err));
  EXPECT_EQ("", err);
  EXPECT_DOUBLE_EQ(6378.160,
                   ParseWithS3([](MetaInputs& in) { in.is3[14] = 2; }, &err));
  EXPECT_DOUBLE_EQ(6378.137,
                   ParseWithS3([](MetaInputs& in) { in.is3[14] = 4; }, &err));
  EXPECT_DOUBLE_EQ(6378.137,
                   ParseWithS3([](MetaInputs& in) { in.is3[14] = 5; }, &err));
  EXPECT_DOUBLE_EQ(6371.2,
                   ParseWithS3([](MetaInputs& in) { in.is3[14] = 8; }, &err));
  EXPECT_DOUBLE_EQ(6371.2, ParseWithS3([](MetaInputs& in) {
                     in.is3[14] = 1;
                     in.is3[15] = 0;
                     in.is3[16] = 6371200;  // in m -> 6371.2 km
                   }));
  EXPECT_DOUBLE_EQ(6371.0, ParseWithS3([](MetaInputs& in) {
                     in.is3[14] = 1;
                     in.is3[15] = 0;
                     in.is3[16] = 6371;  // < 6.4 -> scaled by 1000
                   }));
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[14] = 1;
        in.is3[15] = 255;
        in.is3[16] = -1;
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[14] = 1;
        in.is3[15] = -500;  // denom == 0
        in.is3[16] = 6371000;
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));

  for (const int shape : {3, 7}) {
    grib_MetaData m1 = {};
    absl::Cleanup fm1 = [&m1]() { MetaFree(&m1); };
    ParseWithS3(
        [&](MetaInputs& in) {
          in.is3[14] = shape;
          in.is3[20] = 0;
          in.is3[21] = (shape == 3) ? 6378 : 6378137;
          in.is3[25] = 0;
          in.is3[26] = (shape == 3) ? 6356 : 6356752;
        },
        &err, &m1);
    EXPECT_DOUBLE_EQ(shape == 3 ? 6378.0 : 6378.137, m1.gds.majEarth);
    EXPECT_DOUBLE_EQ(shape == 3 ? 6356.0 : 6356.752, m1.gds.minEarth);

    ParseWithS3([&](MetaInputs& in) {
      in.is3[14] = shape;
      in.is3[20] = 0;
      in.is3[21] = (shape == 3) ? 6378137 : 6378;
      in.is3[25] = 0;
      in.is3[26] = (shape == 3) ? 6356752 : 6356;
    });
    ParseWithS3(
        [&](MetaInputs& in) {
          in.is3[14] = shape;
          in.is3[20] = -500;  // denom == 0
          in.is3[21] = 6378;
          in.is3[25] = 0;
          in.is3[26] = 6356;
        },
        &err);
    EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
    ParseWithS3(
        [&](MetaInputs& in) {
          in.is3[14] = shape;
          in.is3[21] = GRIB2MISSING_s4;
        },
        &err);
    EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  }
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[14] = 1;
        in.is3[15] = 0;
        in.is3[16] = 100000;  // 100 km < 6300 -> out-of-range earth radius
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3([](MetaInputs& in) { in.is3[14] = 99; }, &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[5] = 1;
        in.is3[10] = 4;
        in.is3.resize(30);  // ns3 < 38
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[30] = 10;
        in.is3[34] = 10;  // Nx * Ny != numPts
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));

  // LatLon / RotatedLatLon / GaussianLatLon variations & errors.
  ParseWithS3([](MetaInputs& in) {
    in.is3[38] = 1;
    in.is3[42] = 0;  // subdivision == 0
  });
  {
    grib_MetaData m_ll = {};
    absl::Cleanup fm = [&m_ll]() { MetaFree(&m_ll); };
    ParseWithS3(
        [](MetaInputs& in) {
          in.is3[38] = 1;
          in.is3[42] = 1000000;
          in.is3[54] = GRIB2BIT_3;  // copy Dx to Dy
        },
        &err, &m_ll);
    EXPECT_DOUBLE_EQ(m_ll.gds.Dx, m_ll.gds.Dy);
  }
  ParseWithS3([](MetaInputs& in) { in.is3[54] = GRIB2BIT_4; });
  ParseWithS3([](MetaInputs& in) { in.is3[46] = GRIB2MISSING_s4; }, &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3([](MetaInputs& in) { in.is3.resize(60); }, &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3([](MetaInputs& in) { in.is3[12] = GS3_ROTATED_LATLON; });
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_ROTATED_LATLON;
        in.is3.resize(75);
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_GAUSSIAN_LATLON;
    in.is3[67] = 10;
  });
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_GAUSSIAN_LATLON;
        in.is3[67] = 0;  // invalid np == 0
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));

  // Mercator: valid, resFlag bits, missing fields, short ns3.
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_MERCATOR;
    in.is3[38] = 10000000;
    in.is3[42] = 260000000;
    in.is3[46] = GRIB2BIT_3;
    in.is3[64] = 5000000;
    in.is3[68] = GRIB2MISSING_s4;
    in.is3[59] = 0;  // scan != 64
  });
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_MERCATOR;
    in.is3[46] = GRIB2BIT_4;
    in.is3[68] = 5000000;
  });
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_MERCATOR;
    in.is3[46] = GRIB2BIT_3;
    in.is3[64] = GRIB2MISSING_s4;
  });
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_MERCATOR;
    in.is3[46] = GRIB2BIT_4;
    in.is3[68] = GRIB2MISSING_s4;
  });
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_MERCATOR;
        in.is3[38] = GRIB2MISSING_s4;
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_MERCATOR;
        in.is3.resize(60);
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));

  // Transverse Mercator (pos and neg scaleLat1 bit pattern), short ns3.
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_TRANSVERSE_MERCATOR;
    in.is3[47] = 0x3f800000;
  });
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_TRANSVERSE_MERCATOR;
    in.is3[47] = -1000;
  });
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_TRANSVERSE_MERCATOR;
        in.is3.resize(75);
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));

  // Polar: south, north, bi-polar error, missing, short ns3.
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_POLAR;
    in.is3[63] = GRIB2BIT_1;
  });
  ParseWithS3([](MetaInputs& in) {
    in.is3[12] = GS3_POLAR;
    in.is3[63] = 0;
  });
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_POLAR;
        in.is3[63] = GRIB2BIT_2;  // bi-polar error
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_POLAR;
        in.is3[38] = GRIB2MISSING_s4;
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  ParseWithS3(
      [](MetaInputs& in) {
        in.is3[12] = GS3_POLAR;
        in.is3.resize(60);
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 3"));

  // Lambert, Albers, Orthographic, Lambert Azimuthal, Unknown.
  for (const int proj : {GS3_LAMBERT, GS3_ALBERS_EQUAL_AREA}) {
    ParseWithS3([&](MetaInputs& in) {
      in.is3[12] = proj;
      in.is3[73] = GRIB2MISSING_s4;
      in.is3[77] = GRIB2MISSING_s4;
    });
    ParseWithS3(
        [&](MetaInputs& in) {
          in.is3[12] = proj;
          in.is3[38] = GRIB2MISSING_s4;
        },
        &err);
    EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
    ParseWithS3(
        [&](MetaInputs& in) {
          in.is3[12] = proj;
          in.is3.resize(70);
        },
        &err);
    EXPECT_THAT(err, HasSubstr("Parse error Section 3"));
  }
  ParseWithS3([](MetaInputs& in) { in.is3[12] = GS3_ORTHOGRAPHIC; });
  ParseWithS3([](MetaInputs& in) { in.is3[12] = GS3_LAMBERT_AZIMUTHAL; });
  ParseWithS3([](MetaInputs& in) { in.is3[12] = 999; }, &err);
  EXPECT_THAT(err, HasSubstr("Un-supported Map Projection. 999"));
}

template <typename CustomizeFn>
void ParseWithS4(CustomizeFn&& customize, std::string* err_out = nullptr,
                 grib_MetaData* meta_out = nullptr) {
  MetaInputs in;
  customize(in);
  grib_MetaData local_meta = {};
  grib_MetaData* meta = meta_out ? meta_out : &local_meta;
  MetaInit(meta);
  absl::Cleanup free_local = [&]() {
    if (!meta_out) {
      MetaFree(&local_meta);
    }
  };
  std::string err;
  EXPECT_EQ(0, in.Parse(meta, &err));
  if (err_out != nullptr) {
    *err_out = std::move(err);
  } else {
    EXPECT_EQ("", err);
  }
}

TEST(MetaParseTest, Section4TemplatesIntervalsAndSurfaces) {
  std::string err;

  // All supported templates with intervals, valid ParseTime, and surfaces.
  constexpr double kValidTime2024030518 = 1709661600.0;
  for (const int tmpl :
       {GS4_ANALYSIS, GS4_ERROR, GS4_ENSEMBLE, GS4_DERIVED, GS4_PROBABIL_PNT,
        GS4_PERCENT_PNT, GS4_STATISTIC, GS4_PROBABIL_TIME, GS4_PERCENT_TIME,
        GS4_ENSEMBLE_STAT, GS4_DERIVED_INTERVAL, GS4_STATISTIC_SPATIAL_AREA,
        GS4_ANALYSIS_CHEMICAL, GS4_OPTICAL_PROPERTIES_AEROSOL}) {
    const int noff = (tmpl == GS4_ANALYSIS_CHEMICAL)
                         ? 2
                         : (tmpl == GS4_OPTICAL_PROPERTIES_AEROSOL ? 24 : 0);
    grib_MetaData meta = {};
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    ParseWithS4(
        [&](MetaInputs& in) {
          in.is4[7] = tmpl;
          in.is4[14 + noff] = GRIB2MISSING_u2;  // missing cutoff
          if (noff == 0) {
            in.is4[18] = -0x40000005;  // 2s-complement negative forecast time
          }
          in.is4[28 + noff] = 100;  // second surface valid
          in.is4[29 + noff] = 0;
          in.is4[30 + noff] = 500;
          if (tmpl == GS4_STATISTIC) {
            in.is4[34] = 2024;
            in.is4[36] = 3;
            in.is4[37] = 5;
            in.is4[38] = 18;
            in.is4[41] = 1;
            in.is4[48] = 1;
            in.is4[49] = 12;
          } else if (tmpl == GS4_PROBABIL_TIME) {
            in.is4[36] = 2;
            in.is4[47] = 2024;
            in.is4[49] = 3;
            in.is4[50] = 5;
            in.is4[51] = 18;
            in.is4[54] = 1;
            in.is4[61] = 1;
            in.is4[62] = 6;
          } else if (tmpl == GS4_PERCENT_TIME) {
            in.is4[34] = 50;
            in.is4[35] = 2024;
            in.is4[37] = 3;
            in.is4[38] = 5;
            in.is4[39] = 18;
            in.is4[42] = 1;
            in.is4[49] = 1;
            in.is4[50] = 6;
          } else if (tmpl == GS4_ENSEMBLE_STAT) {
            in.is4[37] = 2024;
            in.is4[39] = 3;
            in.is4[40] = 5;
            in.is4[41] = 18;
            in.is4[44] = 1;
            in.is4[51] = 1;
            in.is4[52] = 6;
          } else if (tmpl == GS4_DERIVED_INTERVAL) {
            in.is4[36] = 2024;
            in.is4[38] = 3;
            in.is4[39] = 5;
            in.is4[40] = 18;
            in.is4[43] = 1;
            in.is4[50] = 1;
            in.is4[51] = 6;
          }
        },
        &err, &meta);
    EXPECT_EQ("", err) << "tmpl=" << tmpl;
    EXPECT_EQ(tmpl, meta.pds2.sect4.templat);
    EXPECT_EQ(0, meta.pds2.sect4.f_validCutOff);
    EXPECT_EQ(0, meta.pds2.sect4.cutOff);
    EXPECT_EQ(100, meta.pds2.sect4.sndSurfType);
    EXPECT_EQ(0, meta.pds2.sect4.sndSurfScale);
    EXPECT_DOUBLE_EQ(500.0, meta.pds2.sect4.sndSurfValue);
    if (noff == 0) {
      EXPECT_EQ(1, meta.pds2.sect4.fstSurfType);
      EXPECT_DOUBLE_EQ(-1073741819.0 * 3600.0, meta.pds2.sect4.foreSec);
    } else {
      EXPECT_DOUBLE_EQ(0.0, meta.pds2.sect4.foreSec);
    }
    if (tmpl == GS4_STATISTIC || tmpl == GS4_PROBABIL_TIME ||
        tmpl == GS4_PERCENT_TIME || tmpl == GS4_ENSEMBLE_STAT ||
        tmpl == GS4_DERIVED_INTERVAL) {
      EXPECT_DOUBLE_EQ(kValidTime2024030518, meta.pds2.sect4.validTime);
      EXPECT_EQ(1, meta.pds2.sect4.numInterval);
      ASSERT_NE(nullptr, meta.pds2.sect4.Interval);
      EXPECT_EQ(1, meta.pds2.sect4.Interval[0].timeRangeUnit);
      EXPECT_EQ(tmpl == GS4_STATISTIC ? 12 : 6,
                meta.pds2.sect4.Interval[0].lenTime);
      if (tmpl == GS4_PROBABIL_TIME) {
        EXPECT_EQ(2, meta.pds2.sect4.probType);
      } else if (tmpl == GS4_PERCENT_TIME) {
        EXPECT_EQ(50, meta.pds2.sect4.percentile);
      }
    }
  }

  // Satellite 4.30 and 4.32 valid (2 bands) + short ns4 (3 bands -> > 35).
  // GS4_SATELLITE sets shortFstLevel = "0 undefined", whereas
  // GS4_SATELLITE_SYNTHETIC is excluded from that check and falls through to
  // ParseLevelName ("0-MISSING").
  for (const int sat : {GS4_SATELLITE, GS4_SATELLITE_SYNTHETIC}) {
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    ParseWithS4(
        [&](MetaInputs& in) {
          in.is4[7] = sat;
          in.is4[sat == GS4_SATELLITE ? 13 : 22] = 2;
        },
        &err, &meta);
    EXPECT_EQ("", err);
    EXPECT_STREQ(sat == GS4_SATELLITE ? "0 undefined" : "0-MISSING",
                 meta.shortFstLevel);

    ParseWithS4(
        [&](MetaInputs& in) {
          in.is4[7] = sat;
          in.is4[sat == GS4_SATELLITE ? 13 : 22] =
              3;  // 3 bands needs ns4 >= 41
          in.is4.resize(35);
        },
        &err);
    EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
  }

  // Missing interval date warning with numInterval == 1 vs error != 1, and
  // numInterval == 0 caution path.
  for (const int tmpl : {GS4_STATISTIC, GS4_PROBABIL_TIME, GS4_PERCENT_TIME,
                         GS4_ENSEMBLE_STAT, GS4_DERIVED_INTERVAL}) {
    const int nint_idx =
        (tmpl == GS4_STATISTIC)
            ? 41
            : (tmpl == GS4_PROBABIL_TIME
                   ? 54
                   : (tmpl == GS4_PERCENT_TIME
                          ? 42
                          : (tmpl == GS4_ENSEMBLE_STAT ? 44 : 43)));
    const int yr_idx =
        (tmpl == GS4_STATISTIC)
            ? 34
            : (tmpl == GS4_PROBABIL_TIME
                   ? 47
                   : (tmpl == GS4_PERCENT_TIME
                          ? 35
                          : (tmpl == GS4_ENSEMBLE_STAT ? 37 : 36)));
    // Missing end date + numInterval == 1 warning recovery.
    {
      grib_MetaData meta = {};
      absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
      ParseWithS4(
          [&](MetaInputs& in) {
            in.is4[7] = tmpl;
            in.is4[nint_idx] = 1;
          },
          &err, &meta);
      EXPECT_EQ("", err) << "tmpl=" << tmpl;
      EXPECT_EQ(1, meta.pds2.sect4.numInterval);
      EXPECT_DOUBLE_EQ(kValidTime2024030518, meta.pds2.sect4.validTime);
    }
    // Missing end date + numInterval == 2 error path.
    ParseWithS4(
        [&](MetaInputs& in) {
          in.is4[7] = tmpl;
          in.is4[nint_idx] = 2;
        },
        &err);
    EXPECT_THAT(err, HasSubstr("ParseTime"));
    if (tmpl != GS4_PROBABIL_TIME) {
      grib_MetaData meta = {};
      absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
      ParseWithS4(
          [&](MetaInputs& in) {
            in.is4[7] = tmpl;
            in.is4[yr_idx] = 2024;
            in.is4[yr_idx + 2] = 3;
            in.is4[yr_idx + 3] = 5;
            in.is4[yr_idx + 4] = 18;
            in.is4[nint_idx] = 0;
          },
          &err, &meta);
      EXPECT_EQ("", err) << "tmpl=" << tmpl;
      EXPECT_EQ(0, meta.pds2.sect4.numInterval);
      EXPECT_EQ(nullptr, meta.pds2.sect4.Interval);
      EXPECT_DOUBLE_EQ(kValidTime2024030518, meta.pds2.sect4.validTime);
    }
    // Truncated ns4 with numInterval == 1: pre-populate Interval[0] first so
    // realloc preserves initialized memory when ParseSect4 returns -1 early
    // and MetaParse's commented-out `return ierr;` reads Interval[0].
    // Upstream bug: MetaParse leaves Interval[0] uninitialized on fresh meta.
    {
      MetaInputs in;
      in.is4[7] = tmpl;
      in.is4[yr_idx] = 2024;
      in.is4[yr_idx + 2] = 3;
      in.is4[yr_idx + 3] = 5;
      in.is4[yr_idx + 4] = 18;
      in.is4[nint_idx] = 1;
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
      EXPECT_EQ(0, in.Parse(&meta, &err));
      in.is4.resize(47);
      EXPECT_EQ(0, in.Parse(&meta, &err));
      EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
    }
  }

  // Short ns4 for each specific template & numCoord != 0 & unsupported
  // tmpl/unit.
  ParseWithS4([](MetaInputs& in) { in.is4[7] = 999; }, &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
  ParseWithS4(
      [](MetaInputs& in) {
        in.is4[7] = GS4_ANALYSIS;
        in.is4[5] = 2;
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
  ParseWithS4([](MetaInputs& in) { in.is4[17] = 99; }, &err);
  EXPECT_THAT(err, HasSubstr("Unable to convert"));
  ParseWithS4(
      [](MetaInputs& in) {
        in.is4[7] = GS4_OPTICAL_PROPERTIES_AEROSOL;
        in.is4.resize(40);
      },
      &err);
  EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
  for (const auto& [tmpl, len] : std::vector<std::pair<int, std::size_t>>{
           {GS4_ENSEMBLE, 35},
           {GS4_ENSEMBLE_STAT, 40},
           {GS4_DERIVED, 35},
           {GS4_DERIVED_INTERVAL, 40},
           {GS4_STATISTIC, 40},
           {GS4_PERCENT_PNT, 34},
           {GS4_PERCENT_TIME, 40},
           {GS4_PROBABIL_PNT, 40},
           {GS4_PROBABIL_TIME, 45},
           {GS4_ANALYSIS, 20},
       }) {
    ParseWithS4(
        [&](MetaInputs& in) {
          in.is4[7] = tmpl;
          in.is4.resize(len);
        },
        &err);
    EXPECT_THAT(err, HasSubstr("Parse error Section 4"));
  }

  // All timeRangeUnit branches inside MetaParse (0..13, 255, 99, missing).
  // Note: tru=99 prints to stdout without calling errSprintf.
  for (const int tru : {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 255, 99}) {
    ParseWithS4(
        [&](MetaInputs& in) {
          in.is4[7] = GS4_STATISTIC;
          in.is4[34] = 2024;
          in.is4[36] = 3;
          in.is4[37] = 5;
          in.is4[38] = 18;
          in.is4[41] = 1;
          in.is4[48] = tru;
          in.is4[49] = 6;
        },
        &err);
    EXPECT_EQ("", err);
  }
  {
    grib_MetaData meta = {};
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    ParseWithS4(
        [](MetaInputs& in) {
          in.is4[7] = GS4_STATISTIC;
          in.is4[34] = 2024;
          in.is4[36] = 3;
          in.is4[37] = 5;
          in.is4[38] = 18;
          in.is4[41] = 1;
          in.is4[48] = 1;
          in.is4[49] = GRIB2MISSING_s4;
        },
        &err, &meta);
    EXPECT_EQ("", err);
    EXPECT_EQ(1, meta.pds2.sect4.numInterval);
    ASSERT_NE(nullptr, meta.pds2.sect4.Interval);
    EXPECT_EQ(GRIB2MISSING_s4, meta.pds2.sect4.Interval[0].lenTime);
    EXPECT_STREQ("TMP", meta.element);
  }

  // fstSurfValue & sndSurfValue out of sInt4 range triggers preErrSprintf
  // clamp.
  ParseWithS4(
      [](MetaInputs& in) {
        in.is4[22] = 100;
        in.is4[23] = -5;
        in.is4[24] = 1000000000;
        in.is4[28] = 100;
        in.is4[29] = -5;
        in.is4[30] = 1000000000;
      },
      &err);
  EXPECT_THAT(err, HasSubstr("fstSurfValue out of range"));
  EXPECT_THAT(err, HasSubstr("sndSurfValue out of range"));
  // Missing fstSurfType (255) falls back to "0-MISSING" via ParseLevelName.
  {
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    ParseWithS4(
        [](MetaInputs& in) {
          in.is4[22] = GRIB2MISSING_u1;
          in.is4[23] = GRIB2MISSING_s1;
          in.is4[24] = GRIB2MISSING_s4;
        },
        &err, &meta);
    EXPECT_EQ("", err);
    EXPECT_STREQ("0-MISSING", meta.shortFstLevel);
  }
  // NDFD center=8 sets hdatum=1.
  {
    MetaInputs in;
    in.is1[5] = 8;
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_EQ(1, meta.gds.hdatum);
  }
}

TEST(MetaParseTest, Section5PackingAndSection2WxHazardUnknown) {
  std::string err;

  // Sect 5 templates and error paths.
  constexpr std::array<int, 11> kPackTypes = {GS5_SIMPLE,
                                              GS5_CMPLX,
                                              GS5_CMPLXSEC,
                                              GS5_IEEE,
                                              GS5_SPECTRAL,
                                              GS5_HARMONIC,
                                              GS5_JPEG2000,
                                              GS5_PNG,
                                              GS5_JPEG2000_ORG,
                                              GS5_PNG_ORG,
                                              99};
  for (const int pack : kPackTypes) {
    MetaInputs in;
    in.is5[9] = pack;
    in.is5[22] = 2;
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, in.Parse(&meta, &err));
    if (pack == 99) {
      EXPECT_THAT(err, HasSubstr("Parse error Section 5"));
    }
  }
  for (const int f_miss : {3, 1}) {
    MetaInputs in;
    in.is5[9] = GS5_CMPLX;
    in.is5[22] = f_miss;
    if (f_miss == 1) {
      in.is5.resize(22);  // ns5 < 23 for CMPLX
    }
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Parse error Section 5"));
  }
  {
    MetaInputs in;
    in.is5[20] = 2;  // invalid fieldType
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Parse error Section 5"));
  }

  // Sect 2 Weather: missing Sect 2, valid NUL & non-NUL strings, and errors.
  {
    MetaInputs in;
    in.is1[5] = 8;
    in.is4[9] = CAT_MOIST;
    in.is4[10] = 192;  // element = "Wx"
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Weather grid does not have"));

    in.is2[0] = 20;
    in.is2[6] = 2;
    in.idat = EncodeNullStringsToIdat(
        {"<NoCov>:<NoWx>:<NoInten>:<NoVis>:", "Sct:R:-:<NoVis>:", "Sct:BadWx"},
        /*include_trailing_nul=*/true);
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_EQ(GS2_WXTYPE, meta.pds2.sect2.ptrType);
    EXPECT_EQ(3U, meta.pds2.sect2.wx.dataLen);
    EXPECT_EQ(1, meta.pds2.sect2.wx.f_valid[0]);
    EXPECT_EQ(0, meta.pds2.sect2.wx.f_valid[2]);

    in.idat = {17,  0,   'W', 'i', 'd', 'e', ':', 'S', ':', '+',
               ':', '<', 'N', 'o', 'V', 'i', 's', '>', ':', 0};
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_EQ(1U, meta.pds2.sect2.wx.dataLen);

    in.rdat[0] = 1.0f;
    EXPECT_EQ(-2, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Weather Data"));
    in.rdat[0] = 0.0f;
    in.idat = {10, 0, 'A'};
    EXPECT_EQ(-1, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Weather Data"));
    in.idat = {1, 0, 'A', 5, 0, 'B'};
    EXPECT_EQ(-1, in.Parse(&meta, &err));
    in.idat.clear();
    EXPECT_EQ(-1, in.Parse(&meta, &err));
    in.rdat.clear();
    EXPECT_EQ(-1, in.Parse(&meta, &err));
  }

  // Sect 2 Hazard: missing Sect 2, valid NUL & non-NUL strings, and errors.
  {
    MetaInputs in;
    in.is1[5] = 8;
    in.is4[9] = 19;
    in.is4[10] = 217;  // element = "WWA"
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Hazard grid does not have"));

    in.is2[0] = 20;
    in.is2[6] = 1;
    in.idat = EncodeNullStringsToIdat({"<None>", "FF.W"}, true);
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_EQ(GS2_HAZARD, meta.pds2.sect2.ptrType);
    EXPECT_EQ(2U, meta.pds2.sect2.hazard.dataLen);

    in.idat = {6, 0, '<', 'N', 'o', 'n', 'e', '>', 0};
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_EQ(1U, meta.pds2.sect2.hazard.dataLen);

    in.rdat[0] = 1.0f;
    EXPECT_EQ(-2, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Hazard Data"));
    in.rdat[0] = 0.0f;
    in.idat = {10, 0, 'X'};
    EXPECT_EQ(-1, in.Parse(&meta, &err));
    in.idat = {1, 0, 'F', 5, 0, 'A'};
    EXPECT_EQ(-1, in.Parse(&meta, &err));
    in.idat.clear();
    EXPECT_EQ(-1, in.Parse(&meta, &err));
    in.rdat.clear();
    EXPECT_EQ(-1, in.Parse(&meta, &err));
  }

  // Sect 2 Unknown: rdat + idat valid multi-groups and truncation error paths.
  {
    MetaInputs in;
    in.is2[0] = 12;
    in.is2[6] = 1;
    in.rdat = {2, 0, 1.5f, 2.5f, 1, 0, 3.5f, 0};
    in.idat = {2, 0, 10, 20, 1, 0, 30, 0};
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup free_meta = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_EQ("", err);
    EXPECT_EQ(GS2_UNKNOWN, meta.pds2.sect2.ptrType);
    ASSERT_EQ(6U, meta.pds2.sect2.unknown.dataLen);
    EXPECT_DOUBLE_EQ(1.5, meta.pds2.sect2.unknown.data[0]);
    EXPECT_DOUBLE_EQ(2.5, meta.pds2.sect2.unknown.data[1]);
    EXPECT_DOUBLE_EQ(3.5, meta.pds2.sect2.unknown.data[2]);
    EXPECT_DOUBLE_EQ(10.0, meta.pds2.sect2.unknown.data[3]);
    EXPECT_DOUBLE_EQ(20.0, meta.pds2.sect2.unknown.data[4]);
    EXPECT_DOUBLE_EQ(30.0, meta.pds2.sect2.unknown.data[5]);

    // MetaParse swallows ParseSect2_Unknown errors and returns 0.
    in.rdat = {2, 0, 1.0f, 2.0f, 5, 0, 3.0f};
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Unknown Data type"));
    in.rdat = {5, 0, 1.0f};
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Unknown Data type"));
    in.rdat.clear();
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Unknown Data type"));

    // Terminator in rdat[0] == 0 allows testing idat truncations cleanly.
    in.rdat = {0, 0, 0};
    in.idat = {2, 0, 1, 2, 5, 0, 3};
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Ran out of idat data"));
    in.idat = {5, 0, 1};
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Ran out of idat data"));
    in.idat.clear();
    EXPECT_EQ(0, in.Parse(&meta, &err));
    EXPECT_THAT(err, HasSubstr("Ran out of idat data"));
  }
}

TEST(MetaParseTest, ParseGridScanModesMissingSubgridTxtAndBitmap) {
  const std::string vsi_path = "/vsimem/metaparse_test/short.bin";
  const std::string dummy_bytes(32, '\0');
  VsiMemTempWrapper tmp_file(vsi_path, dummy_bytes);

  // 1. Subgrid zero / > 100M against short file error paths.
  {
    gridAttribType attrib = {};
    double* data = nullptr;
    uInt4 data_len = 0;
    sInt4 iain[4] = {1, 2, 3, 4};
    VSILFILE* fp = VSIFOpenL(vsi_path.c_str(), "rb");
    ASSERT_NE(nullptr, fp);
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };

    // stopY < startY -> subNy == 0 -> error.
    ParseGrid(fp, &attrib, &data, &data_len, 2, 2, 64, 4, iain, 0, nullptr, 1.0,
              0.0, 0, 0, nullptr, 1, 1, 2, 2, 1);
    EXPECT_EQ(nullptr, data);
    UniqueCString e1(errSprintf(nullptr));
    ASSERT_NE(nullptr, e1);
    EXPECT_THAT(e1.get(), HasSubstr("Too large raster"));

    // > 100M grid on 32-byte file -> "File too short".
    ParseGrid(fp, &attrib, &data, &data_len, 20000, 20000, 64, 0, iain, 0,
              nullptr, 1.0, 0.0, 0, 0, nullptr, 0, 1, 1, 20000, 20000);
    EXPECT_EQ(nullptr, data);
    UniqueCString e2(errSprintf(nullptr));
    ASSERT_NE(nullptr, e2);
    EXPECT_THAT(e2.get(), HasSubstr("File too short"));
  }

  // 2. scan == 64: f_miss = 0, 1, 2 with float & int, unitM == -10, txt, and
  // subgrid out-of-bounds margins.
  for (const int f_miss : {0, 1, 2}) {
    for (const uChar field_type :
         {static_cast<uChar>(0), static_cast<uChar>(1)}) {
      for (const double unit_m : {1.0, -10.0}) {
        gridAttribType attrib = {};
        attrib.f_miss = static_cast<uChar>(f_miss);
        attrib.missPri = 99.0;
        attrib.missSec = 98.0;
        attrib.fieldType = field_type;

        const sInt4 fourth = (unit_m < 0 && f_miss != 2) ? 1 : 98;
        const sInt4 third = (unit_m < 0 && f_miss == 0) ? 0 : 99;
        std::array<sInt4, 4> int_buf = {0, 1, third, fourth};
        std::array<float, 4> flt_buf = {0.0f, 1.0f, static_cast<float>(third),
                                        static_cast<float>(fourth)};
        static_assert(sizeof(float) == sizeof(sInt4));
        // ParseGrid punning: passes float* via its sInt4* iain parameter when
        // attrib.fieldType == 0.
        sInt4* raw_ptr = field_type ? int_buf.data()
                                    : reinterpret_cast<sInt4*>(flt_buf.data());

        double* data = nullptr;
        uInt4 data_len = 0;
        absl::Cleanup free_data = [&data]() { std::free(data); };
        std::array<uChar, 3> txt_valid = {0, 1, 1};

        ParseGrid(nullptr, &attrib, &data, &data_len, 2, 2, 64, 4, raw_ptr, 0,
                  nullptr, unit_m, 0.0, 1, txt_valid.size(), txt_valid.data(),
                  0, 1, 1, 2, 2);
        ASSERT_NE(nullptr, data);
        EXPECT_EQ(4U, data_len);
        EXPECT_TRUE(attrib.f_maxmin);

        // Subgrid with high-side out-of-bounds margins (1..3 x 1..3 -> 9 pts;
        // ParseGridNoMiss pads with 9999.0 whereas Prim/SecMiss pad missPri).
        ParseGrid(nullptr, &attrib, &data, &data_len, 2, 2, 64, 4, raw_ptr, 0,
                  nullptr, 1.0, 0.0, 0, 0, nullptr, 1, 1, 1, 3, 3);
        ASSERT_NE(nullptr, data);
        EXPECT_EQ(9U, data_len);
        const double expected_pad = (f_miss == 0) ? 9999.0 : attrib.missPri;
        EXPECT_DOUBLE_EQ(expected_pad, data[2]);
        EXPECT_DOUBLE_EQ(expected_pad, data[8]);
      }
    }
  }

  // 3. scan != 64, f_miss = 0, 1, 2, f_readjust collision, txt valid == 0 with
  // f_miss == 0 -> sets txt_f_valid = 3, plus ibitmap == 1 (all missing &
  // mixed).
  {
    gridAttribType attrib = {};
    attrib.f_miss = 2;
    attrib.missPri = 10.0;
    attrib.missSec = 11.0;
    attrib.fieldType = 1;
    std::array<sInt4, 4> iain = {5, 6, 10, 11};
    double* data = nullptr;
    uInt4 data_len = 0;
    absl::Cleanup free_data = [&data]() { std::free(data); };
    ParseGrid(nullptr, &attrib, &data, &data_len, 2, 2, 0, 4, iain.data(), 0,
              nullptr, 2.0, 0.0, 0, 0, nullptr, 0, 1, 1, 2, 2);
    ASSERT_NE(nullptr, data);
    EXPECT_DOUBLE_EQ(13.0, attrib.missPri);
    EXPECT_DOUBLE_EQ(14.0, attrib.missSec);
  }
  {
    gridAttribType attrib = {};
    attrib.f_miss = 0;
    attrib.fieldType = 0;
    std::array<float, 4> flt_buf = {0.0f, 1.0f, 0.0f, 2.0f};
    std::array<uChar, 3> txt_valid = {0, 1, 1};
    std::array<sInt4, 4> ib = {1, 0, 1, 1};
    double* data = nullptr;
    uInt4 data_len = 0;
    absl::Cleanup free_data = [&data]() { std::free(data); };
    ParseGrid(nullptr, &attrib, &data, &data_len, 2, 2, 0, 4,
              reinterpret_cast<sInt4*>(flt_buf.data()), 1, ib.data(), 1.0, 0.0,
              1, txt_valid.size(), txt_valid.data(), 0, 1, 1, 2, 2);
    EXPECT_EQ(3, txt_valid[0]);
    EXPECT_EQ(1, attrib.f_miss);
    EXPECT_EQ(1, attrib.numMiss);

    std::array<sInt4, 4> ib_all_miss = {0, 0, 0, 0};
    attrib.f_miss = 0;
    ParseGrid(nullptr, &attrib, &data, &data_len, 2, 2, 0, 4,
              reinterpret_cast<sInt4*>(flt_buf.data()), 1, ib_all_miss.data(),
              1.0, 0.0, 0, 0, nullptr, 0, 1, 1, 2, 2);
    EXPECT_DOUBLE_EQ(9999.0, attrib.min);
    EXPECT_DOUBLE_EQ(9999.0, attrib.max);
    EXPECT_EQ(4, attrib.numMiss);
  }
}

// Note: FreqPrint (#ifdef unused_by_GDAL) and MetaPrint/MetaPrintGDS (#if 0)
// are excluded from GDAL builds.
// TODO(b/335317901): Add tests for additional Sect 3/4 template edge cases
// once MetaParse error propagation (`//return ierr;`) is cleaned up upstream.

}  // namespace
}  // namespace autotest2
