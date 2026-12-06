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
// Tests degrib degrib1.cpp and degrib1.h.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/degrib1.cpp
//   https://www.weather.gov/mdl/degrib_home
//   https://gdal.org/drivers/raster/grib.html

#include "third_party/gdal/frmts/grib/degrib/degrib/degrib1.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <span>  // NOLINT
#include <string>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/degrib/degrib_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/degrib2.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/inventory.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/myerror.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"
// clang-format off
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_vsi.h"  // IWYU pragma: keep
// clang-format on

namespace autotest2 {
namespace {

using ::testing::HasSubstr;
using UniqueCString = std::unique_ptr<char, FreeDeleter>;

constexpr std::uint32_t kIbmFloatOne = 0x41100000U;

void AppendS24SignMag(std::vector<std::uint8_t>& out, std::int32_t v) {
  const std::uint32_t u = (v < 0) ? (0x800000U | static_cast<std::uint32_t>(-v))
                                  : static_cast<std::uint32_t>(v);
  AppendU24BE(out, u);
}

void AppendS16SignMag(std::vector<std::uint8_t>& out, std::int16_t v) {
  const std::uint16_t u = (v < 0) ? (0x8000U | static_cast<std::uint16_t>(-v))
                                  : static_cast<std::uint16_t>(v);
  AppendU16BE(out, u);
}

struct G1PdsSpec {
  std::uint8_t mstr_ver = 3;
  std::uint8_t center = 7;
  std::uint8_t grid_id = 255;
  std::uint8_t flag = 0x80;  // GDS present, no BMS
  std::uint8_t cat = 11;     // TMP
  std::uint8_t level_type = 1;
  std::uint16_t level_val = 0;
  std::uint8_t year = 24;
  std::uint8_t month = 3;
  std::uint8_t day = 5;
  std::uint8_t hour = 12;
  std::uint8_t minute = 0;
  std::uint8_t fore_unit = 1;
  std::uint8_t p1 = 6;
  std::uint8_t p2 = 12;
  std::uint8_t time_range = 0;
  std::uint8_t century = 21;
  std::uint8_t subcenter = 0;
  std::int16_t dsf = 0;
  std::uint8_t gen_process = 1;
  std::span<const std::uint8_t> extra = {};
};

std::vector<std::uint8_t> BuildPds(const G1PdsSpec& s) {
  std::vector<std::uint8_t> pds(28, 0);
  pds.insert(pds.end(), s.extra.begin(), s.extra.end());
  const std::uint32_t len = static_cast<std::uint32_t>(pds.size());
  pds[0] = static_cast<std::uint8_t>((len >> 16) & 0xff);
  pds[1] = static_cast<std::uint8_t>((len >> 8) & 0xff);
  pds[2] = static_cast<std::uint8_t>(len & 0xff);
  pds[3] = s.mstr_ver;
  pds[4] = s.center;
  pds[5] = s.gen_process;
  pds[6] = s.grid_id;
  pds[7] = s.flag;
  pds[8] = s.cat;
  pds[9] = s.level_type;
  pds[10] = static_cast<std::uint8_t>((s.level_val >> 8) & 0xff);
  pds[11] = static_cast<std::uint8_t>(s.level_val & 0xff);
  pds[12] = s.year;
  pds[13] = s.month;
  pds[14] = s.day;
  pds[15] = s.hour;
  pds[16] = s.minute;
  pds[17] = s.fore_unit;
  pds[18] = s.p1;
  pds[19] = s.p2;
  pds[20] = s.time_range;
  pds[24] = s.century;
  pds[25] = s.subcenter;
  const std::uint16_t dsf_u =
      (s.dsf < 0) ? (0x8000U | static_cast<std::uint16_t>(-s.dsf))
                  : static_cast<std::uint16_t>(s.dsf);
  pds[26] = static_cast<std::uint8_t>((dsf_u >> 8) & 0xff);
  pds[27] = static_cast<std::uint8_t>(dsf_u & 0xff);
  return pds;
}

std::vector<std::uint8_t> BuildGds(std::uint8_t grid_type, std::uint16_t nx,
                                   std::uint16_t ny, std::uint8_t scan = 64,
                                   std::uint8_t res_flag = 0x80,
                                   std::uint8_t proj_flag = 0) {
  std::vector<std::uint8_t> gds;
  std::uint32_t len = 32;
  if (grid_type == 3 || grid_type == 10 || grid_type == 1) {
    len = 42;
  }
  AppendU24BE(gds, len);
  gds.push_back(0);    // NV
  gds.push_back(255);  // PV
  gds.push_back(grid_type);
  AppendU16BE(gds, nx);
  AppendU16BE(gds, ny);
  AppendS24SignMag(gds, 30000);    // lat1 = 30.0 deg
  AppendS24SignMag(gds, -100000);  // lon1 = -100.0 deg
  gds.push_back(res_flag);
  if (grid_type == 0 || grid_type == 4 || grid_type == 10) {
    AppendS24SignMag(gds, 32000);                  // lat2
    AppendS24SignMag(gds, -98000);                 // lon2
    AppendU16BE(gds, 1000);                        // Di
    AppendU16BE(gds, grid_type == 4 ? 10 : 1000);  // Dj or N (parallels)
    gds.push_back(scan);
    while (gds.size() < 32) {
      gds.push_back(0);
    }
    if (grid_type == 10) {
      AppendS24SignMag(gds, -35000);  // southLat
      AppendS24SignMag(gds, 10000);   // southLon
      gds.resize(len, 0);
    }
  } else if (grid_type == 5 || grid_type == 3) {
    AppendS24SignMag(gds, -95000);  // LoV
    AppendU24BE(gds, 10000);        // Dx (10 km)
    AppendU24BE(gds, 10000);        // Dy
    gds.push_back(proj_flag);
    gds.push_back(scan);
    if (grid_type == 3) {
      AppendS24SignMag(gds, 25000);  // Latin1
      AppendS24SignMag(gds, 45000);  // Latin2
      AppendS24SignMag(gds, -90000);
      AppendS24SignMag(gds, 0);
    }
    gds.resize(len, 0);
  } else if (grid_type == 1) {
    AppendS24SignMag(gds, 32000);   // lat2
    AppendS24SignMag(gds, -98000);  // lon2
    AppendS24SignMag(gds, 20000);   // Latin
    gds.push_back(0);
    gds.push_back(scan);
    AppendU24BE(gds, 10000);  // Dx
    AppendU24BE(gds, 10000);  // Dy
    gds.resize(len, 0);
  } else {
    gds.resize(len, 0);
  }
  return gds;
}

std::vector<std::uint8_t> BuildBms(std::span<const bool> present,
                                   std::uint16_t predef = 0) {
  const std::size_t nbytes = (present.size() + 7) / 8;
  std::vector<std::uint8_t> bms;
  AppendU24BE(bms, static_cast<std::uint32_t>(6 + nbytes));
  const std::uint8_t unused =
      static_cast<std::uint8_t>((8 - (present.size() % 8)) % 8);
  bms.push_back(unused);
  AppendU16BE(bms, predef);
  bms.resize(6 + nbytes, 0);
  for (std::size_t i = 0; i < present.size(); ++i) {
    if (present[i]) {
      bms[6 + (i / 8)] |= static_cast<std::uint8_t>(1U << (7 - (i % 8)));
    }
  }
  return bms;
}

std::vector<std::uint8_t> BuildBms(std::initializer_list<bool> present,
                                   std::uint16_t predef = 0) {
  return BuildBms(std::span<const bool>(present.begin(), present.size()),
                  predef);
}

std::vector<std::uint8_t> BuildBds(std::span<const std::uint8_t> packed,
                                   std::uint8_t num_bits,
                                   std::uint32_t ibm_ref = kIbmFloatOne,
                                   std::int16_t esf = 0,
                                   std::uint8_t bds_flag = 0) {
  std::vector<std::uint8_t> bds;
  const std::uint32_t len =
      static_cast<std::uint32_t>(11 + std::max<std::size_t>(1, packed.size()));
  AppendU24BE(bds, len);
  bds.push_back(bds_flag);
  AppendS16SignMag(bds, esf);
  AppendU32BE(bds, ibm_ref);
  bds.push_back(num_bits);
  if (packed.empty()) {
    bds.push_back(0);
  } else {
    bds.insert(bds.end(), packed.begin(), packed.end());
  }
  return bds;
}

std::vector<std::uint8_t> BuildBds(std::initializer_list<std::uint8_t> packed,
                                   std::uint8_t num_bits,
                                   std::uint32_t ibm_ref = kIbmFloatOne,
                                   std::int16_t esf = 0,
                                   std::uint8_t bds_flag = 0) {
  return BuildBds(std::span<const std::uint8_t>(packed.begin(), packed.size()),
                  num_bits, ibm_ref, esf, bds_flag);
}

std::vector<std::uint8_t> AssembleGrib1(std::span<const std::uint8_t> pds,
                                        std::span<const std::uint8_t> gds,
                                        std::span<const std::uint8_t> bms,
                                        std::span<const std::uint8_t> bds,
                                        const char* trailer = "7777") {
  std::vector<std::uint8_t> msg = {'G', 'R', 'I', 'B'};
  const std::size_t trailer_len = (trailer != nullptr) ? 4 : 0;
  const std::uint32_t total = static_cast<std::uint32_t>(
      8 + pds.size() + gds.size() + bms.size() + bds.size() + trailer_len);
  AppendU24BE(msg, total);
  msg.push_back(1);
  msg.insert(msg.end(), pds.begin(), pds.end());
  msg.insert(msg.end(), gds.begin(), gds.end());
  msg.insert(msg.end(), bms.begin(), bms.end());
  msg.insert(msg.end(), bds.begin(), bds.end());
  if (trailer != nullptr) {
    msg.insert(msg.end(), trailer, trailer + 4);
  }
  return msg;
}

int RunReadGrib1(const std::string& path, std::span<const std::uint8_t> msg,
                 sChar f_unit, bool want_data, double maj = 0.0,
                 double min = 0.0, grib_MetaData* meta_out = nullptr,
                 std::vector<double>* data_out = nullptr,
                 std::string* err_out = nullptr) {
  ScopedVsiFile file(path, msg);
  EXPECT_TRUE(file.ok());
  if (!file.ok()) {
    return -999;
  }

  VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
  EXPECT_NE(nullptr, fp);
  if (fp == nullptr) {
    return -999;
  }
  absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };

  char* buff = nullptr;
  uInt4 buff_len = 0;
  sInt4 sect0[SECT0LEN_WORD] = {};
  uInt4 grib_len = 0;
  int version = 0;
  const int s0_rc =
      ReadSECT0(fp, &buff, &buff_len, -1, sect0, &grib_len, &version);
  std::free(buff);
  if (s0_rc != 0) {
    ADD_FAILURE() << "ReadSECT0 unexpectedly failed with rc=" << s0_rc;
    UniqueCString s0_err(errSprintf(nullptr));
    return -998;
  }

  grib_MetaData local_meta = {};
  grib_MetaData* meta = meta_out ? meta_out : &local_meta;
  MetaInit(meta);
  absl::Cleanup free_local = [&]() {
    if (!meta_out) {
      MetaFree(&local_meta);
    }
  };
  IS_dataType is = {};
  IS_Init(&is);
  absl::Cleanup free_is = [&is]() { IS_Free(&is); };
  double* data = nullptr;
  uInt4 data_len = 0;
  const int rc =
      ReadGrib1Record(fp, f_unit, want_data ? &data : nullptr, &data_len, meta,
                      &is, sect0, grib_len, maj, min);
  if (data_out != nullptr && data != nullptr) {
    data_out->assign(data, data + data_len);
  }
  std::free(data);
  UniqueCString err(errSprintf(nullptr));
  if (err_out != nullptr) {
    *err_out = (err != nullptr) ? err.get() : "";
  }
  return rc;
}

TEST(Degrib1Test, CenterTablesTimeRangesLevelsAndExtensions) {
  struct TableCase {
    std::uint8_t center = 7;
    std::uint8_t subcenter = 0;
    std::uint8_t ver = 2;
    std::uint8_t cat = 11;
    std::uint8_t time_range = 0;
    std::uint8_t gen_process = 1;
    const char* expected_elem = nullptr;
  };
  // Covers NCEP (2, 128..141, ON388, NCEP subcenters 4/11/14, genProcess 80),
  // AFWA (57, subcenters 0..11 & fallback), ECMWF (98, 128..228 & fallback),
  // DWD (78, 2/201..203 & fallback), FNMOC (58/46), NOAA/RFC (9, 161/163),
  // UQAM (96), and Korea (88). Using local/distinct parameter IDs verifies
  // that table selection resolves to the intended table rather than falling
  // back to parm_table_undefined.
  constexpr TableCase kCases[] = {
      {.center = 7,
       .ver = 2,
       .cat = 128,
       .time_range = 0,
       .expected_elem = "MSLSA"},
      {.center = 7,
       .ver = 128,
       .cat = 11,
       .time_range = 1,
       .expected_elem = "MSU1"},
      {.center = 7,
       .ver = 129,
       .cat = 180,
       .time_range = 3,
       .expected_elem = "AVGOZCON"},
      {.center = 7,
       .ver = 129,
       .cat = 128,
       .time_range = 2,
       .expected_elem = "PAOT"},
      {.center = 7,
       .ver = 130,
       .cat = 146,
       .time_range = 4,
       .expected_elem = "VEGT"},
      {.center = 7,
       .ver = 131,
       .cat = 134,
       .time_range = 5,
       .expected_elem = "PRESN"},
      {.center = 7,
       .ver = 133,
       .cat = 139,
       .time_range = 10,
       .expected_elem = "POZT"},
      {.center = 7,
       .ver = 140,
       .cat = 168,
       .time_range = 51,
       .expected_elem = "MEIP"},
      {.center = 7,
       .ver = 141,
       .cat = 128,
       .time_range = 99,
       .expected_elem = "EXTNC"},
      {.center = 7,
       .ver = 11,
       .cat = 128,
       .expected_elem = "var128 of table 11 of center 7"},
      {.center = 7,
       .subcenter = 1,
       .ver = 3,
       .cat = 10,
       .expected_elem = "HVAR"},
      {.center = 7,
       .subcenter = 0,
       .ver = 0,
       .cat = 128,
       .expected_elem = "MSLSA"},
      {.center = 7,
       .subcenter = 14,
       .ver = 2,
       .cat = 128,
       .expected_elem = "TMPF"},
      {.center = 7,
       .subcenter = 11,
       .ver = 2,
       .cat = 131,
       .expected_elem = "MINF"},
      {.center = 7,
       .subcenter = 4,
       .ver = 2,
       .cat = 128,
       .expected_elem = "MSLSA"},
      {.center = 7,
       .ver = 1,
       .cat = 90,
       .gen_process = 80,
       .expected_elem = "RUNOF"},
      // AFWA table switch checks pds1.subcenter (bytes 26), not ver.
      {.center = 57,
       .subcenter = 0,
       .ver = 3,
       .cat = 131,
       .expected_elem = "PRESS"},
      {.center = 57,
       .subcenter = 1,
       .ver = 3,
       .cat = 144,
       .expected_elem = "PRECAT"},
      {.center = 57,
       .subcenter = 2,
       .ver = 3,
       .cat = 136,
       .expected_elem = "DUST"},
      {.center = 57,
       .subcenter = 3,
       .ver = 3,
       .cat = 128,
       .expected_elem = "EDEN"},
      {.center = 57,
       .subcenter = 10,
       .ver = 3,
       .cat = 128,
       .expected_elem = "DTEMP"},
      {.center = 57,
       .subcenter = 11,
       .ver = 3,
       .cat = 130,
       .expected_elem = "HSL"},
      {.center = 57,
       .subcenter = 5,
       .ver = 3,
       .cat = 128,
       .expected_elem = "var128 of table 3 of center 57"},
      {.center = 98, .ver = 128, .cat = 130, .expected_elem = "T"},
      {.center = 98, .ver = 129, .cat = 218, .expected_elem = "VDZWGRD"},
      {.center = 98, .ver = 130, .cat = 208, .expected_elem = "TSRU"},
      {.center = 98, .ver = 131, .cat = 130, .expected_elem = "TAP"},
      {.center = 98, .ver = 140, .cat = 229, .expected_elem = "SWH"},
      {.center = 98,
       .ver = 150,
       .cat = 130,
       .expected_elem = "var130 of table 150 of center ECMWF"},
      {.center = 98, .ver = 160, .cat = 139, .expected_elem = "STL1"},
      {.center = 98, .ver = 170, .cat = 140, .expected_elem = "SWL1"},
      {.center = 98, .ver = 180, .cat = 137, .expected_elem = "TCWV"},
      {.center = 98, .ver = 210, .cat = 130, .expected_elem = "TCNOX"},
      {.center = 98, .ver = 215, .cat = 130, .expected_elem = "AODFM1240"},
      {.center = 98, .ver = 217, .cat = 3, .expected_elem = "H2O2"},
      {.center = 98, .ver = 218, .cat = 3, .expected_elem = "TC_H2O2"},
      {.center = 98, .ver = 228, .cat = 218, .expected_elem = "CRR"},
      {.center = 98,
       .ver = 99,
       .cat = 150,
       .expected_elem = "var150 of table 99 of center ECMWF"},
      {.center = 78, .ver = 2, .cat = 11, .expected_elem = "T"},
      {.center = 78, .ver = 201, .cat = 11, .expected_elem = "DLWRF_CLFR"},
      {.center = 78, .ver = 202, .cat = 150, .expected_elem = "SO2-conc"},
      {.center = 78, .ver = 203, .cat = 11, .expected_elem = "Schnee-Mge"},
      {.center = 78,
       .ver = 99,
       .cat = 128,
       .expected_elem = "var128 of table 99 of center 78"},
      {.center = 46, .ver = 254, .cat = 11, .expected_elem = "temp"},
      {.center = 46,
       .ver = 99,
       .cat = 128,
       .expected_elem = "var128 of table 99 of center 46"},
      {.center = 9,
       .subcenter = 163,
       .ver = 2,
       .cat = 207,
       .expected_elem = "SC"},
      {.center = 9,
       .subcenter = 161,
       .ver = 2,
       .cat = 128,
       .expected_elem = "MSLSA"},
      {.center = 9,
       .subcenter = 99,
       .ver = 2,
       .cat = 128,
       .expected_elem = "var128 of table 2 of center 9"},
      {.center = 96, .ver = 2, .cat = 128, .expected_elem = "CLW"},
      {.center = 88, .ver = 128, .cat = 11, .expected_elem = "t"},
      {.center = 88,
       .ver = 99,
       .cat = 128,
       .expected_elem = "var128 of table 99 of center 88"},
  };

  const auto gds = BuildGds(0, 2, 2);
  const auto bds = BuildBds({}, 0);
  for (std::size_t i = 0; i < std::size(kCases); ++i) {
    G1PdsSpec spec;
    spec.center = kCases[i].center;
    spec.subcenter = kCases[i].subcenter;
    spec.mstr_ver = kCases[i].ver;
    spec.cat = kCases[i].cat;
    spec.time_range = kCases[i].time_range;
    spec.gen_process = kCases[i].gen_process;
    if (i == 0) {
      spec.year = 0;          // century * 100 branch (2000)
      spec.fore_unit = 99;    // unknown foreUnit warning branch
      spec.level_type = 112;  // two-part surface
      spec.level_val = 0x050A;
    }
    const auto msg = AssembleGrib1(BuildPds(spec), gds, {}, bds);
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    // Unknown/local parameter table versions emit GDAL CPLError warnings.
    WithQuietHandler quiet;
    EXPECT_EQ(
        0, RunReadGrib1("/vsimem/degrib1_test/c_" + std::to_string(i) + ".grb",
                        msg, static_cast<sChar>(i % 3), i % 2 == 0, 6371.229,
                        6356.0, &meta))
        << "case " << i;
    CPLErrorReset();
    EXPECT_NE(nullptr, meta.element) << "case " << i;
    EXPECT_STREQ(kCases[i].expected_elem, meta.element) << "case " << i;
    if (i == 0) {
      EXPECT_EQ(meta.pds1.refTime, meta.pds1.validTime);
    }
  }

  // CMC (54), fallback center (200), and out-of-range table entry (cat = 250).
  for (const std::uint8_t center : {54, 200}) {
    G1PdsSpec spec;
    spec.center = center;
    spec.mstr_ver = 5;
    spec.cat = center == 54 ? 144 : 150;
    if (center == 54) {
      spec.time_range = 10;
      spec.fore_unit = 99;
    }
    const auto msg =
        AssembleGrib1(BuildPds(spec), BuildGds(0, 2, 2), {}, BuildBds({}, 0));
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    WithQuietHandler quiet;
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/cmc_fb.grb", msg, 0, true,
                              0.0, 0.0, &meta));
    CPLErrorReset();
    EXPECT_STREQ(center == 54 ? "SOILW" : "var150 of table 5 of center 200",
                 meta.element);
  }
  {
    G1PdsSpec spec;
    spec.center = 7;
    spec.cat = 250;
    const auto msg =
        AssembleGrib1(BuildPds(spec), BuildGds(0, 2, 2), {}, BuildBds({}, 0));
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/c250.grb", msg, 0, true));
  }
}

TEST(Degrib1Test, EnsembleClusterProbabilityAndEcmwfPds) {
  const auto gds = BuildGds(0, 2, 2);
  const auto bds = BuildBds({}, 0);

  struct ExtCase {
    std::uint8_t center;
    std::uint8_t subcenter;
    std::uint8_t cat;
    std::size_t extra_len;  // sectLen = 28 + extra_len
    std::uint8_t ens_type;  // extra[13] = pds[41]
    bool expect_ens;
    bool expect_prob;
    bool expect_cluster;
  };
  // NCEP Ensemble requires sectLen >= 45; Probability requires >= 60 (cat=191);
  // Cluster requires sectLen == 86 or 100 with ens.Type == 4 or 5. Note
  // sectLen == 92 falls outside cluster checks.
  constexpr ExtCase kExtCases[] = {
      {7, 2, 11, 14, 1, false, false, false},  // short ens (42 B < 45)
      {7, 2, 11, 17, 2, true, false, false},   // valid ens (45 B)
      {7, 2, 191, 20, 1, true, false, false},  // short prob (48 B < 60)
      {7, 2, 191, 32, 3, true, true, false},   // valid prob (60 B)
      {7, 2, 11, 64, 4, true, false, false},   // sectLen == 92 -> not cluster
      {7, 2, 11, 58, 4, true, false, true},  // sectLen == 86, Type 4 -> cluster
      {7, 2, 191, 72, 5, true, true,
       true},  // sectLen == 100, Type 5 -> cluster
      {99, 1, 11, 15, 0, false, false, false},  // unhandled center ens
  };
  for (std::size_t i = 0; i < std::size(kExtCases); ++i) {
    const auto& tc = kExtCases[i];
    std::vector<std::uint8_t> extra(tc.extra_len, 0);
    if (tc.extra_len >= 17) {
      extra[40 - 28] = 1;            // ens.Application (byte 41 1-based)
      extra[41 - 28] = tc.ens_type;  // ens.Type (byte 42 1-based)
      extra[42 - 28] = 3;            // ens.Number (ensMember)
    }
    if (tc.cat == 191 && tc.extra_len >= 32) {
      extra[47 - 28] = 0x41;
      extra[48 - 28] = 0x10;
      extra[51 - 28] = 0x42;
      extra[52 - 28] = 0x10;
    }
    if (tc.extra_len >= 58) {
      // After 17B ens + 14B prob/padding (offset 59 = extra[31]), cluster
      // fields start with ensSize, clusterSize, ..., Member[10] at extra[47].
      extra[59 - 28] = 2;    // cluster.ensSize
      extra[60 - 28] = 5;    // cluster.clusterSize
      extra[75 - 28] = 'A';  // cluster.Member[0]
    }
    G1PdsSpec spec;
    spec.center = tc.center;
    spec.subcenter = tc.subcenter;
    spec.cat = tc.cat;
    spec.extra = extra;
    const auto msg = AssembleGrib1(BuildPds(spec), gds, {}, bds);
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, RunReadGrib1(
                     "/vsimem/degrib1_test/ext_" + std::to_string(i) + ".grb",
                     msg, 0, true, 0.0, 0.0, &meta))
        << "ext case " << i;
    EXPECT_EQ(tc.expect_ens ? 1 : 0, meta.pds1.f_hasEns) << "case " << i;
    EXPECT_EQ(tc.expect_prob ? 1 : 0, meta.pds1.f_hasProb) << "case " << i;
    EXPECT_EQ(tc.expect_cluster ? 1 : 0, meta.pds1.f_hasCluster)
        << "case " << i;
    if (tc.expect_cluster) {
      EXPECT_EQ(2, meta.pds1.cluster.ensSize);
      EXPECT_EQ(5, meta.pds1.cluster.clusterSize);
      EXPECT_STREQ("A", meta.pds1.cluster.Member);
    }
  }

  // ECMWF extended PDS (center 98, table 128, sectLen = 52).
  {
    std::vector<std::uint8_t> extra(24, 0);
    G1PdsSpec ecmwf;
    ecmwf.center = 98;
    ecmwf.mstr_ver = 128;
    ecmwf.extra = extra;
    const auto msg = AssembleGrib1(BuildPds(ecmwf), gds, {}, bds);
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/ecmwf.grb", msg, 0, true));
  }
}

TEST(Degrib1Test, ProjectionsGridValuesBitmapAndResetPrim) {
  // All supported GDS projections (0, 1, 3, 4, 5, 10) with scan=0/64,
  // res_flag=0x88, oblate res_flag=0xC8, BMS, and DSF=-1 / ESF=1.
  for (const std::uint8_t gtype : {0, 1, 3, 4, 5, 10}) {
    for (const std::uint8_t scan : {0, 64}) {
      G1PdsSpec spec;
      spec.flag = 0x80 | 0x40;  // GDS + BMS
      spec.dsf = -1;
      const auto gds = BuildGds(gtype, 2, 2, scan, 0x88, scan == 0 ? 0x80 : 0);
      const auto bms = BuildBms({false, true, true, true});
      const auto bds = BuildBds({10, 20, 30}, 8, kIbmFloatOne, 1);
      const auto msg = AssembleGrib1(BuildPds(spec), gds, bms, bds);
      grib_MetaData meta = {};
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      std::vector<double> grid;
      EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/proj.grb", msg, 2, true,
                                0.0, 0.0, &meta, &grid))
          << "gtype=" << static_cast<int>(gtype)
          << " scan=" << static_cast<int>(scan);
      EXPECT_EQ(2U, meta.gds.Nx);
      EXPECT_EQ(2U, meta.gds.Ny);
      EXPECT_EQ(scan, meta.gds.scan);
      EXPECT_NEAR(30.0, meta.gds.lat1, 1e-6);
      EXPECT_NEAR(-100.0, meta.gds.lon1, 1e-6);
      EXPECT_DOUBLE_EQ(9999.0, meta.gridAttrib.missPri);
      EXPECT_EQ(1U, meta.gridAttrib.numMiss);
      ASSERT_EQ(4U, grid.size());
      if (scan == 64) {
        // f_unit=2 converts TMP from Kelvin to Celsius: (1 + v*2)*10 - 273.15.
        EXPECT_DOUBLE_EQ(9999.0, grid[0]);
        EXPECT_NEAR(-63.15, grid[1], 1e-6);
        EXPECT_NEAR(136.85, grid[2], 1e-6);
        EXPECT_NEAR(336.85, grid[3], 1e-6);
      } else {
        EXPECT_EQ(1, std::count(grid.begin(), grid.end(), 9999.0));
      }
    }
  }

  // Oblate spheroid flag (resFlag & 0x40 -> 0xC8) across projections.
  for (const std::uint8_t gtype : {0, 1, 3, 5, 10}) {
    const auto msg =
        AssembleGrib1(BuildPds({}), BuildGds(gtype, 2, 2, 64, 0xC8), {},
                      BuildBds({1, 2, 3, 4}, 8));
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/oblate.grb", msg, 0, true,
                              0.0, 0.0, &meta));
    EXPECT_EQ(0, meta.gds.f_sphere);
    EXPECT_NEAR(6378.160, meta.gds.majEarth, 1e-6);
    EXPECT_NEAR(6356.775, meta.gds.minEarth, 1e-6);
  }

  // Predefined gridID=3 without GDS is unsupported by degrib1 (-2).
  {
    G1PdsSpec spec;
    spec.flag = 0;  // no GDS, no BMS
    spec.grid_id = 3;
    const auto msg =
        AssembleGrib1(BuildPds(spec), {}, {}, BuildBds({}, 0, kIbmFloatOne));
    std::string err;
    EXPECT_EQ(-2, RunReadGrib1("/vsimem/degrib1_test/predef3.grb", msg, 0,
                               false, 0.0, 0.0, nullptr, nullptr, &err));
    EXPECT_THAT(err, HasSubstr("gridID lookup"));
  }

  // Value = 9999 collides with default UNDEFINED (9999): resetPrim sets
  // missPri = UNDEFINED_PRIM (9.999e20) when max < UNDEFINED_PRIM.
  {
    G1PdsSpec spec;
    spec.flag = 0x80 | 0x40;
    const auto gds = BuildGds(0, 2, 2, 64);
    const auto bms = BuildBms({false, true, true, true});
    const auto bds_coll =
        BuildBds({0x27, 0x0F, 0x00, 0x01, 0x27, 0x10}, 16, 0x40000000U);
    const auto msg = AssembleGrib1(BuildPds(spec), gds, bms, bds_coll);
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    std::vector<double> grid;
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/coll_prim.grb", msg, 0,
                              true, 0.0, 0.0, &meta, &grid));
    EXPECT_EQ(1, meta.gridAttrib.f_miss);
    EXPECT_EQ(1U, meta.gridAttrib.numMiss);
    EXPECT_DOUBLE_EQ(10000.0, meta.gridAttrib.max);
    EXPECT_DOUBLE_EQ(9.999e20, meta.gridAttrib.missPri);
    ASSERT_EQ(4U, grid.size());
    EXPECT_DOUBLE_EQ(9.999e20, grid[0]);
  }

  // Range spanning BOTH UNDEFINED (9999) and UNDEFINED_PRIM (9.999e20) hits
  // `else if (max >= UNDEFINED && min <= UNDEFINED)` and resets missPri to
  // `max + 1`. Here DSF = -20 scales [0, 10] -> [0.0, 1e21].
  {
    G1PdsSpec spec;
    spec.flag = 0x80 | 0x40;
    spec.dsf = -20;
    const auto gds = BuildGds(0, 2, 2, 64);
    const auto bms = BuildBms({false, true, true, false});
    const auto bds = BuildBds({0, 10}, 8, 0x40000000U);  // refVal = 0.0
    const auto msg = AssembleGrib1(BuildPds(spec), gds, bms, bds);
    grib_MetaData meta = {};
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    std::vector<double> grid;
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/coll_max1.grb", msg, 0,
                              true, 0.0, 0.0, &meta, &grid));
    EXPECT_DOUBLE_EQ(0.0, meta.gridAttrib.min);
    EXPECT_DOUBLE_EQ(1e21, meta.gridAttrib.max);
    EXPECT_DOUBLE_EQ(meta.gridAttrib.max + 1.0, meta.gridAttrib.missPri);
    ASSERT_EQ(4U, grid.size());
    EXPECT_DOUBLE_EQ(meta.gridAttrib.missPri, grid[0]);
  }

  // Constant-field bitmap (numBits=0) and all-zero bitmap.
  {
    G1PdsSpec bspec;
    bspec.flag = 0x80 | 0x40;
    const auto gds22 = BuildGds(0, 2, 2);
    std::vector<double> grid;
    EXPECT_EQ(0,
              RunReadGrib1("/vsimem/degrib1_test/bms_const.grb",
                           AssembleGrib1(BuildPds(bspec), gds22,
                                         BuildBms({true, false, true, false}),
                                         BuildBds({}, 0)),
                           0, true, 0.0, 0.0, nullptr, &grid));
    EXPECT_EQ((std::vector<double>{1.0, 9999.0, 1.0, 9999.0}), grid);

    EXPECT_EQ(0,
              RunReadGrib1("/vsimem/degrib1_test/bms_all0.grb",
                           AssembleGrib1(BuildPds(bspec), gds22,
                                         BuildBms({false, false, false, false}),
                                         BuildBds({0, 0, 0, 0}, 8)),
                           0, true, 0.0, 0.0, nullptr, &grid));
    EXPECT_EQ((std::vector<double>{9999.0, 9999.0, 9999.0, 9999.0}), grid);
  }
}

TEST(Degrib1Test, InventoryRefTimeAndCorruptSections) {
  const auto good_gds = BuildGds(0, 2, 2);
  const auto good_bds = BuildBds({}, 0);

  // Valid GRIB1_Inventory and GRIB1_RefTime check outputs (2024-03-05 12:00Z =
  // 1709640000).
  {
    G1PdsSpec spec;
    spec.level_type = 112;
    spec.level_val = 0x0102;
    const auto msg = AssembleGrib1(BuildPds(spec), good_gds, {}, good_bds);
    ScopedVsiFile file("/vsimem/degrib1_test/inv.grb", msg);
    ASSERT_TRUE(file.ok());
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    ASSERT_NE(nullptr, fp);
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };

    VSIFSeekL(fp, 8, SEEK_SET);
    inventoryType inv = {};
    absl::Cleanup free_inv = [&inv]() { GRIB2InventoryFree(&inv); };
    EXPECT_EQ(0, GRIB1_Inventory(fp, static_cast<uInt4>(msg.size()), &inv));
    EXPECT_DOUBLE_EQ(1709640000.0, inv.refTime);
    EXPECT_STREQ("TMP", inv.element);

    VSIFSeekL(fp, 8, SEEK_SET);
    double ref_time = 0.0;
    EXPECT_EQ(0, GRIB1_RefTime(fp, static_cast<uInt4>(msg.size()), &ref_time));
    EXPECT_DOUBLE_EQ(1709640000.0, ref_time);
  }

  // GRIB1_Inventory and GRIB1_RefTime shared error cases (2B EOF,
  // sectLen > gribLen, short sectLen=10, truncated PDS body, invalid month=13).
  struct G1InvRefErrCase {
    const char* name;
    std::vector<std::uint8_t> bytes;
    uInt4 grib_len;
    const char* err_substr;
  };
  const std::vector<G1InvRefErrCase> kSharedErrCases = {
      {"eof_2b.grb", {0, 0}, 200, "Ran out of file"},
      {"len_ovf.grb", {0, 0, 50, 0, 0, 0}, 20, "Ran out of data in PDS"},
      {"len_short.grb",
       {0, 0, 10, 0, 0, 0, 0, 0, 0, 0},
       200,
       "Inside GRIB1_Inventory"},
      {"trunc_body.grb", {0, 0, 40, 0, 0, 0, 0, 0}, 200, "Ran out of file"},
      {"bad_date.grb",
       []() {
         G1PdsSpec s;
         s.month = 13;
         return BuildPds(s);
       }(),
       200, "Inside GRIB1_Inventory"},
  };
  for (const auto& tc : kSharedErrCases) {
    ScopedVsiFile file(std::string("/vsimem/degrib1_test/") + tc.name,
                       tc.bytes);
    ASSERT_TRUE(file.ok());
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    ASSERT_NE(nullptr, fp);
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
    inventoryType inv = {};
    absl::Cleanup free_inv = [&inv]() { GRIB2InventoryFree(&inv); };
    double ref_t = 0.0;
    EXPECT_EQ(-1, GRIB1_Inventory(fp, tc.grib_len, &inv)) << tc.name;
    UniqueCString inv_err(errSprintf(nullptr));
    ASSERT_NE(nullptr, inv_err) << tc.name;
    EXPECT_THAT(inv_err.get(), HasSubstr(tc.err_substr)) << tc.name;

    VSIFSeekL(fp, 0, SEEK_SET);
    EXPECT_EQ(-1, GRIB1_RefTime(fp, tc.grib_len, &ref_t)) << tc.name;
    UniqueCString ref_err(errSprintf(nullptr));
    ASSERT_NE(nullptr, ref_err) << tc.name;
    EXPECT_THAT(ref_err.get(), HasSubstr(tc.err_substr)) << tc.name;
  }

  // sectLen < 3 is only guarded in GRIB1_Inventory (GRIB1_RefTime lacks this
  // check and would underflow `sectLen - 3`).
  {
    const std::vector<std::uint8_t> sect2b = {0, 0, 2};
    ScopedVsiFile file("/vsimem/degrib1_test/inv_len2.grb", sect2b);
    ASSERT_TRUE(file.ok());
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    ASSERT_NE(nullptr, fp);
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
    inventoryType inv = {};
    absl::Cleanup free_inv = [&inv]() { GRIB2InventoryFree(&inv); };
    EXPECT_EQ(-1, GRIB1_Inventory(fp, 200, &inv));
    UniqueCString err(errSprintf(nullptr));
    ASSERT_NE(nullptr, err);
    EXPECT_THAT(err.get(), HasSubstr("Invalid sectLen"));
  }

  // ReadGrib1Record exact error codes across PDS/GDS/BMS/BDS corruption.
  {
    G1PdsSpec spec_gid;
    spec_gid.flag = 0;
    spec_gid.grid_id = 255;
    EXPECT_EQ(
        -2, RunReadGrib1("/vsimem/degrib1_test/bad_gid.grb",
                         AssembleGrib1(BuildPds(spec_gid), {}, {}, good_bds), 0,
                         true));

    EXPECT_EQ(
        -2, RunReadGrib1("/vsimem/degrib1_test/nx65535.grb",
                         AssembleGrib1(BuildPds({}), BuildGds(0, 65535, 2), {},
                                       good_bds),
                         0, true));

    // Gaussian Np == 0 sits at gds[25..26] (degrib1.cpp checks np == 0 -> -2).
    auto gauss_np0 = BuildGds(4, 2, 2);
    gauss_np0[25] = 0;
    gauss_np0[26] = 0;
    std::string np0_err;
    EXPECT_EQ(-2,
              RunReadGrib1("/vsimem/degrib1_test/gauss_np0.grb",
                           AssembleGrib1(BuildPds({}), gauss_np0, {}, good_bds),
                           0, true, 0.0, 0.0, nullptr, nullptr, &np0_err));
    EXPECT_THAT(np0_err, HasSubstr("Invalid Gaussian LatLon"));

    EXPECT_EQ(-2, RunReadGrib1("/vsimem/degrib1_test/bad_gtype.grb",
                               AssembleGrib1(BuildPds({}), BuildGds(99, 2, 2),
                                             {}, good_bds),
                               0, true));

    G1PdsSpec spec_bms;
    spec_bms.flag = 0x80 | 0x40;
    EXPECT_EQ(
        -3, RunReadGrib1(
                "/vsimem/degrib1_test/predef_bms.grb",
                AssembleGrib1(BuildPds(spec_bms), good_gds,
                              BuildBms({true, true, true, true}, 1), good_bds),
                0, true));

    for (const std::uint8_t flag : {0x80, 0x40}) {
      EXPECT_EQ(-4, RunReadGrib1(
                        "/vsimem/degrib1_test/bad_bds_flag.grb",
                        AssembleGrib1(BuildPds({}), good_gds, {},
                                      BuildBds({}, 0, kIbmFloatOne, 0, flag)),
                        0, true));
    }

    EXPECT_EQ(-4, RunReadGrib1("/vsimem/degrib1_test/bad_nbits.grb",
                               AssembleGrib1(BuildPds({}), good_gds, {},
                                             BuildBds({0, 0, 0, 0, 0}, 33)),
                               0, true));

    EXPECT_EQ(-5, RunReadGrib1("/vsimem/degrib1_test/bad7777.grb",
                               AssembleGrib1(BuildPds({}), good_gds, {},
                                             good_bds, "8888"),
                               0, true));

    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/no7777.grb",
                              AssembleGrib1(BuildPds({}), good_gds, {},
                                            good_bds, nullptr),
                              0, true));

    auto pds_ovf = BuildPds({});
    pds_ovf[2] = 200;
    EXPECT_EQ(-1,
              RunReadGrib1("/vsimem/degrib1_test/pds_ovf.grb",
                           AssembleGrib1(pds_ovf, {}, {}, good_bds), 0, true));

    G1PdsSpec bad_date_spec;
    bad_date_spec.month = 13;
    EXPECT_EQ(-1, RunReadGrib1("/vsimem/degrib1_test/bad_pds_date.grb",
                               AssembleGrib1(BuildPds(bad_date_spec), good_gds,
                                             {}, good_bds),
                               0, true));
  }

  for (const std::uint8_t gtype : {0, 1, 3, 5, 10}) {
    auto short_gds = BuildGds(gtype, 2, 2);
    short_gds.resize(16);
    short_gds[2] = 16;  // < 32 or < 42
    EXPECT_EQ(-2,
              RunReadGrib1("/vsimem/degrib1_test/short_gds.grb",
                           AssembleGrib1(BuildPds({}), short_gds, {}, good_bds),
                           0, true));
  }

  {
    auto ovf_gds = BuildGds(0, 2, 2);
    ovf_gds[2] = 200;
    EXPECT_EQ(
        -2, RunReadGrib1("/vsimem/degrib1_test/ovf_gds.grb",
                         AssembleGrib1(BuildPds({}), ovf_gds, {}, good_bds), 0,
                         true));

    G1PdsSpec spec;
    spec.flag = 0x80 | 0x40;
    auto bad_bms_unused = BuildBms({true, true, true, true});
    bad_bms_unused[3] = 9;
    EXPECT_EQ(-3, RunReadGrib1("/vsimem/degrib1_test/bms_unused.grb",
                               AssembleGrib1(BuildPds(spec), good_gds,
                                             bad_bms_unused, good_bds),
                               0, true));

    auto short_bms = BuildBms({true, true, true, true});
    short_bms[2] = 4;  // sectLen < 6
    EXPECT_EQ(-3, RunReadGrib1("/vsimem/degrib1_test/bms_short.grb",
                               AssembleGrib1(BuildPds(spec), good_gds,
                                             short_bms, good_bds),
                               0, true));

    auto trunc_bds = BuildBds({1, 2, 3}, 16);
    trunc_bds[2] = 5;  // sectLen < 11
    EXPECT_EQ(-4,
              RunReadGrib1("/vsimem/degrib1_test/trunc_bds.grb",
                           AssembleGrib1(BuildPds({}), good_gds, {}, trunc_bds),
                           0, true));

    G1PdsSpec bad_dsf;
    bad_dsf.dsf = -400;
    EXPECT_EQ(-4, RunReadGrib1("/vsimem/degrib1_test/bad_dsf.grb",
                               AssembleGrib1(BuildPds(bad_dsf), good_gds, {},
                                             BuildBds({1, 2, 3, 4}, 8)),
                               0, true));

    // Huge IBM360 refVal values clamp meta.gridAttrib.refVal to +/-FLT_MAX.
    grib_MetaData meta_hi = {};
    absl::Cleanup fmh = [&meta_hi]() { MetaFree(&meta_hi); };
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/ref_hi.grb",
                              AssembleGrib1(BuildPds({}), good_gds, {},
                                            BuildBds({}, 0, 0x7F800000U)),
                              0, true, 0.0, 0.0, &meta_hi));
    EXPECT_FLOAT_EQ(FLT_MAX, meta_hi.gridAttrib.refVal);

    grib_MetaData meta_lo = {};
    absl::Cleanup fml = [&meta_lo]() { MetaFree(&meta_lo); };
    EXPECT_EQ(0, RunReadGrib1("/vsimem/degrib1_test/ref_lo.grb",
                              AssembleGrib1(BuildPds({}), good_gds, {},
                                            BuildBds({}, 0, 0xFF800000U)),
                              0, true, 0.0, 0.0, &meta_lo));
    EXPECT_FLOAT_EQ(-FLT_MAX, meta_lo.gridAttrib.refVal);
  }
}

TEST(Degrib1Test, DirectReadGrib1RecordBufferReuseAndTruncations) {
  const auto gds22 = BuildGds(0, 2, 2);
  const auto bds4 = BuildBds({1, 2, 3, 4}, 8);
  const auto msg22 = AssembleGrib1(BuildPds({}), gds22, {}, bds4);
  const auto gds33 = BuildGds(0, 3, 3);
  const auto msg33 = AssembleGrib1(BuildPds({}), gds33, {},
                                   BuildBds({1, 2, 3, 4, 5, 6, 7, 8, 9}, 8));

  double* shared_data = nullptr;
  uInt4 shared_len = 0;
  absl::Cleanup free_shared = [&shared_data]() { std::free(shared_data); };

  auto call_direct = [&](const std::string& name,
                         std::span<const std::uint8_t> file_bytes,
                         uInt4 grib_len, double** data_ptr, uInt4* data_len_ptr,
                         double maj, double min, sChar f_unit) -> int {
    ScopedVsiFile file("/vsimem/degrib1_test/" + name, file_bytes);
    EXPECT_TRUE(file.ok());
    if (!file.ok()) {
      return -999;
    }
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    EXPECT_NE(nullptr, fp);
    if (fp == nullptr) {
      return -999;
    }
    absl::Cleanup cfp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
    sInt4 sect0[SECT0LEN_WORD] = {};
    if (file_bytes.size() >= 8) {
      std::memcpy(sect0, file_bytes.data(), 8);
      VSIFSeekL(fp, 8, SEEK_SET);
    }
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    IS_dataType is = {};
    IS_Init(&is);
    absl::Cleanup fi = [&is]() { IS_Free(&is); };
    const int rc = ReadGrib1Record(fp, f_unit, data_ptr, data_len_ptr, &meta,
                                   &is, sect0, grib_len, maj, min);
    UniqueCString err(errSprintf(nullptr));
    return rc;
  };

  // Allocate 4, reuse 4 (maj==min), grow to 9 (maj-only), exercising
  // f_unit=1,2.
  EXPECT_EQ(0,
            call_direct("reuse1.grb", msg22, static_cast<uInt4>(msg22.size()),
                        &shared_data, &shared_len, 6371.0, 6371.0, 1));
  EXPECT_EQ(4U, shared_len);
  EXPECT_EQ(0,
            call_direct("reuse2.grb", msg22, static_cast<uInt4>(msg22.size()),
                        &shared_data, &shared_len, 6371.229, 0.0, 2));
  EXPECT_EQ(4U, shared_len);
  EXPECT_EQ(0,
            call_direct("reuse3.grb", msg33, static_cast<uInt4>(msg33.size()),
                        &shared_data, &shared_len, 0.0, 0.0, 0));
  EXPECT_EQ(9U, shared_len);

  // numPts > 100M guard overwrites *Grib_Data with nullptr without freeing
  // existing memory, so free shared_data first.
  std::free(shared_data);
  shared_data = nullptr;
  shared_len = 0;
  const auto gds_huge = BuildGds(0, 20000, 10000);
  const auto msg_huge_pts = AssembleGrib1(BuildPds({}), gds_huge, {}, bds4);
  EXPECT_EQ(-2, call_direct("huge_pts.grb", msg_huge_pts,
                            static_cast<uInt4>(msg_huge_pts.size()),
                            &shared_data, &shared_len, 0.0, 0.0, 0));

  // gribLen > 100MB guard on small file + truncated file body guard.
  EXPECT_EQ(-1, call_direct("huge_len.grb", msg22, 150U * 1024U * 1024U,
                            &shared_data, &shared_len, 0.0, 0.0, 0));
  const std::vector<std::uint8_t> trunc_file(msg22.begin(), msg22.begin() + 20);
  EXPECT_EQ(-1, call_direct("short_file.grb", trunc_file,
                            static_cast<uInt4>(msg22.size()), &shared_data,
                            &shared_len, 0.0, 0.0, 0));

  // Exact BDS boundary truncations (delta = 0, 2, 3, 5, 9, 10, 11 -> -4).
  const auto pds = BuildPds({});
  const uInt4 bds_off = static_cast<uInt4>(8 + pds.size() + gds22.size());
  for (const uInt4 delta : {0U, 2U, 3U, 5U, 9U, 10U, 11U}) {
    auto m = msg22;
    if (delta >= 3U) {
      m[bds_off] = 0;
      m[bds_off + 1] = 0;
      m[bds_off + 2] = static_cast<std::uint8_t>(delta == 11U ? 12U : delta);
    }
    EXPECT_EQ(-4, call_direct("bds_d" + std::to_string(delta) + ".grb", m,
                              bds_off + delta, &shared_data, &shared_len, 0.0,
                              0.0, 0));
  }
}

// Note: degrib1.cpp contains #if 0 complex-packing and stretched-grid paths
// that are compiled out under GDAL builds.
// TODO(b/335317901): Cover remaining sub-branches of ReadGrib1Sect2 (e.g.
// rotated/Lambert edge cases) and FNMOC/Grib1Table edge cases.

}  // namespace
}  // namespace autotest2
