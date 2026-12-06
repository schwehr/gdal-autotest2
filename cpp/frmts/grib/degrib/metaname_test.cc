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
// Tests degrib metaname.cpp and metaname.h.
// See also:
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/metaname.cpp
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/metaname.h

#include "third_party/gdal/frmts/grib/degrib/degrib/metaname.h"

#include <array>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/myerror.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"
#include "third_party/gdal/port/cpl_conv.h"
#include "third_party/gdal/port/cpl_csv.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

using ::testing::HasSubstr;

struct ScopedElemStrings {
  char* name = nullptr;
  char* comment = nullptr;
  char* unit = nullptr;
  int convert = UC_NONE;

  ~ScopedElemStrings() { Reset(); }

  void Reset() {
    std::free(name);
    std::free(comment);
    std::free(unit);
    name = nullptr;
    comment = nullptr;
    unit = nullptr;
    convert = UC_NONE;
  }
};

struct ElemQuery {
  uChar mstr_version = 2;
  uShort2 center = 7;
  uShort2 subcenter = 0;
  int prod_type = 0;
  int tmpl = GS4_ANALYSIS;
  int cat = 0;
  int subcat = 0;
  sInt4 len_time = 0;
  uChar time_range_unit = 1;
  uChar stat_process_id = 0;
  uChar time_incr_type = 0;
  uChar gen_id = 0;
  uChar prob_type = 0;
  double lower_prob = 0.0;
  double upper_prob = 0.0;
  uChar derived_fcst = 0;
  uChar percentile = 0;
  uChar gen_process = 0;
  sChar f_fst_value = 0;
  double fst_surf_value = 0.0;
  sChar f_snd_value = 0;
  double snd_surf_value = 0.0;
};

void RunParseElem(const ElemQuery& q, ScopedElemStrings* out) {
  out->Reset();
  ParseElemName(q.mstr_version, q.center, q.subcenter, q.prod_type, q.tmpl,
                q.cat, q.subcat, q.len_time, q.time_range_unit,
                q.stat_process_id, q.time_incr_type, q.gen_id, q.prob_type,
                q.lower_prob, q.upper_prob, q.derived_fcst, &out->name,
                &out->comment, &out->unit, &out->convert, q.percentile,
                q.gen_process, q.f_fst_value, q.fst_surf_value, q.f_snd_value,
                q.snd_surf_value);
}

struct ScopedLevelStrings {
  char* short_name = nullptr;
  char* long_name = nullptr;

  ~ScopedLevelStrings() { Reset(); }

  void Reset() {
    std::free(short_name);
    std::free(long_name);
    short_name = nullptr;
    long_name = nullptr;
  }
};

void WriteVsiCsv(const std::string& path, std::string_view content) {
  VSILFILE* fp = VSIFOpenL(path.c_str(), "wb");
  ASSERT_NE(nullptr, fp) << path;
  absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
  if (!content.empty()) {
    ASSERT_EQ(content.size(),
              VSIFWriteL(content.data(), 1, content.size(), fp));
  }
}

TEST(MetanameTest, CenterAndSubCenterLookups) {
  EXPECT_STREQ("US-NCEP", centerLookup(7));
  EXPECT_STREQ("US-NWSTG", centerLookup(8));
  EXPECT_EQ(nullptr, centerLookup(9999));

  EXPECT_STREQ("Meteorological Development Laboratory (MDL)",
               subCenterLookup(7, 14));
  EXPECT_STREQ("National Digital Forecast Database", subCenterLookup(8, 0));
  EXPECT_EQ(nullptr, subCenterLookup(7, 9999));
}

TEST(MetanameTest, PredicatesIsDataNdfdAndMos) {
  EXPECT_TRUE(IsData_NDFD(8, 0));
  EXPECT_TRUE(IsData_NDFD(8, GRIB2MISSING_u2));
  EXPECT_FALSE(IsData_NDFD(8, 1));
  EXPECT_FALSE(IsData_NDFD(7, 0));

  EXPECT_TRUE(IsData_MOS(7, 14));
  EXPECT_FALSE(IsData_MOS(7, 0));
  EXPECT_FALSE(IsData_MOS(8, 14));
}

TEST(MetanameTest, Table45LookupAndParseLevelName) {
  int f_reserved = -1;
  const char* short_name = nullptr;
  const char* name = nullptr;
  const char* unit = nullptr;

  // Out-of-range codes fail and reset outputs to RESERVED.
  EXPECT_FALSE(Table45Lookup(-1, 7, 0, &f_reserved, &short_name, &name, &unit));
  EXPECT_EQ(1, f_reserved);
  EXPECT_STREQ("RESERVED", short_name);

  EXPECT_FALSE(
      Table45Lookup(256, 7, 0, &f_reserved, &short_name, &name, &unit));
  EXPECT_EQ(1, f_reserved);

  // Standard code 1 (SFC).
  EXPECT_TRUE(Table45Lookup(1, 7, 0, &f_reserved, &short_name, &name, &unit));
  EXPECT_EQ(0, f_reserved);
  EXPECT_STREQ("SFC", short_name);
  EXPECT_STREQ("Ground or water surface", name);
  EXPECT_STREQ("-", unit);

  // Local code [192,254] for non-NCEP center returns Reserved Local use.
  EXPECT_TRUE(Table45Lookup(200, 8, 0, &f_reserved, &short_name, &name, &unit));
  EXPECT_EQ(1, f_reserved);
  EXPECT_STREQ("RESERVED", short_name);
  EXPECT_STREQ("Reserved Local use", name);

  // NCEP (center 7) looks up local code in CSV: 200 is defined, 193 is
  // reserved for local use.
  EXPECT_TRUE(Table45Lookup(200, 7, 0, &f_reserved, &short_name, &name, &unit));
  EXPECT_EQ(0, f_reserved);
  EXPECT_STREQ("EATM", short_name);

  EXPECT_TRUE(Table45Lookup(193, 7, 0, &f_reserved, &short_name, &name, &unit));
  EXPECT_EQ(1, f_reserved);
  EXPECT_STREQ("RESERVED", short_name);

  // ParseLevelName single and two-part levels, reserved and unreserved.
  ScopedLevelStrings lv;
  ParseLevelName(7, 0, 1, 0.0, 0, 0.0, &lv.short_name, &lv.long_name);
  EXPECT_STREQ("0-SFC", lv.short_name);
  EXPECT_STREQ("0[-] SFC=\"Ground or water surface\"", lv.long_name);

  ParseLevelName(7, 0, 100, 500.0, 1, 250.5, &lv.short_name, &lv.long_name);
  EXPECT_STREQ("500-250.5-ISBL", lv.short_name);
  EXPECT_STREQ("500-250.5[Pa] ISBL=\"Isobaric surface\"", lv.long_name);

  ParseLevelName(8, 0, 200, 10.0, 0, 0.0, &lv.short_name, &lv.long_name);
  EXPECT_STREQ("10-RESERVED(200)", lv.short_name);
  EXPECT_STREQ("10[-] RESERVED(200) (Reserved Local use)", lv.long_name);

  ParseLevelName(8, 0, 200, 10.0, 1, 20.0, &lv.short_name, &lv.long_name);
  EXPECT_STREQ("10-20-RESERVED(200)", lv.short_name);
  EXPECT_STREQ("10-20[-] RESERVED(200) (Reserved Local use)", lv.long_name);
}

TEST(MetanameTest, ComputeUnitAllConversions) {
  char out_name[64] = {};
  double unit_m = 0.0;
  double unit_b = 0.0;
  char dummy_orig[] = "unused";

  EXPECT_EQ(1, ComputeUnit(UC_NONE, dummy_orig, 1, &unit_m, &unit_b, out_name));
  EXPECT_DOUBLE_EQ(1.0, unit_m);
  EXPECT_DOUBLE_EQ(0.0, unit_b);
  EXPECT_STREQ("[GRIB2 unit]", out_name);

  EXPECT_EQ(1, ComputeUnit(UC_K2F, dummy_orig, 0, &unit_m, &unit_b, out_name));
  EXPECT_EQ(0, ComputeUnit(UC_K2F, dummy_orig, 1, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[F]", out_name);
  EXPECT_NEAR(1.8, unit_m, 1e-12);
  EXPECT_NEAR(-459.67, unit_b, 1e-12);
  EXPECT_EQ(0, ComputeUnit(UC_K2F, dummy_orig, 2, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[C]", out_name);
  EXPECT_DOUBLE_EQ(1.0, unit_m);
  EXPECT_DOUBLE_EQ(-273.15, unit_b);

  EXPECT_EQ(
      0, ComputeUnit(UC_InchWater, dummy_orig, 1, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[inch]", out_name);
  EXPECT_NEAR(1.0 / 25.4, unit_m, 1e-12);
  EXPECT_EQ(
      1, ComputeUnit(UC_InchWater, dummy_orig, 2, &unit_m, &unit_b, out_name));

  EXPECT_EQ(0,
            ComputeUnit(UC_M2Feet, dummy_orig, 1, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[feet]", out_name);
  EXPECT_NEAR(100.0 / 30.48, unit_m, 1e-12);
  EXPECT_EQ(1,
            ComputeUnit(UC_M2Feet, dummy_orig, 0, &unit_m, &unit_b, out_name));

  EXPECT_EQ(0,
            ComputeUnit(UC_M2Inch, dummy_orig, 1, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[inch]", out_name);
  EXPECT_NEAR(100.0 / 2.54, unit_m, 1e-12);
  EXPECT_EQ(1,
            ComputeUnit(UC_M2Inch, dummy_orig, 0, &unit_m, &unit_b, out_name));

  EXPECT_EQ(0, ComputeUnit(UC_M2StatuteMile, dummy_orig, 1, &unit_m, &unit_b,
                           out_name));
  EXPECT_STREQ("[statute mile]", out_name);
  EXPECT_NEAR(1.0 / 1609.344, unit_m, 1e-12);
  EXPECT_EQ(1, ComputeUnit(UC_M2StatuteMile, dummy_orig, 0, &unit_m, &unit_b,
                           out_name));

  EXPECT_EQ(
      0, ComputeUnit(UC_MS2Knots, dummy_orig, 1, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[knots]", out_name);
  EXPECT_NEAR(3600.0 / 1852.0, unit_m, 1e-12);
  EXPECT_EQ(
      1, ComputeUnit(UC_MS2Knots, dummy_orig, 0, &unit_m, &unit_b, out_name));

  EXPECT_EQ(0,
            ComputeUnit(UC_UVIndex, dummy_orig, 1, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[UVI]", out_name);
  EXPECT_DOUBLE_EQ(40.0, unit_m);
  EXPECT_EQ(1,
            ComputeUnit(UC_UVIndex, dummy_orig, 0, &unit_m, &unit_b, out_name));

  char log_short[] = "[log10(g/m^3)]";
  EXPECT_EQ(0, ComputeUnit(UC_LOG10, log_short, 2, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[g/m^3]", out_name);
  EXPECT_DOUBLE_EQ(-10.0, unit_m);

  char log_long[] = "[log10(10^-6g_very_long_unit/m^3)]";
  EXPECT_EQ(0, ComputeUnit(UC_LOG10, log_long, 1, &unit_m, &unit_b, out_name));
  EXPECT_STREQ("[10^-6g_very_l", out_name);
  EXPECT_DOUBLE_EQ(-10.0, unit_m);
  EXPECT_EQ(1, ComputeUnit(UC_LOG10, log_long, 0, &unit_m, &unit_b, out_name));
}

TEST(MetanameTest, ParseElemNameStandardOverridesAndSpecials) {
  ScopedElemStrings e;

  // Generic temperature.
  RunParseElem({}, &e);
  EXPECT_STREQ("TMP", e.name);
  EXPECT_STREQ("Temperature [K]", e.comment);
  EXPECT_STREQ("[K]", e.unit);
  EXPECT_EQ(UC_K2F, e.convert);

  // NDFD override TMP -> T.
  RunParseElem({.center = 8}, &e);
  EXPECT_STREQ("T", e.name);
  EXPECT_STREQ("Temperature [K]", e.comment);

  // NDFD cat=19 under GS4_PROBABIL_PNT routes through ElemNameNorm.
  RunParseElem({.center = 8, .tmpl = GS4_PROBABIL_PNT, .cat = 19, .subcat = 2},
               &e);
  EXPECT_STREQ("TSTM", e.name);

  // Non-NDFD/non-MOS accumulation labels (APCP, timeRangeUnit 1 / 3 / 4).
  struct AccumCase {
    uChar tru;
    const char* expected;
  };
  constexpr std::array<AccumCase, 3> kApcpCases = {{
      {.tru = 1, .expected = "APCP06"},
      {.tru = 3, .expected = "APCP06m"},
      {.tru = 4, .expected = "APCP06y"},
  }};
  for (const auto& tc : kApcpCases) {
    RunParseElem({.tmpl = GS4_STATISTIC,
                  .cat = 1,
                  .subcat = 8,
                  .len_time = 6,
                  .time_range_unit = tc.tru,
                  .stat_process_id = 1},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }

  // MOS (center=7, subcenter=14) APCP, ASNOW, EVP overrides.
  constexpr std::array<AccumCase, 3> kMosQpfCases = {{
      {.tru = 1, .expected = "QPF12"},
      {.tru = 3, .expected = "QPF12m"},
      {.tru = 4, .expected = "QPF12y"},
  }};
  for (const auto& tc : kMosQpfCases) {
    RunParseElem({.subcenter = 14,
                  .tmpl = GS4_STATISTIC,
                  .cat = 1,
                  .subcat = 8,
                  .len_time = 12,
                  .time_range_unit = tc.tru,
                  .stat_process_id = 1},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }
  constexpr std::array<AccumCase, 3> kMosSnowCases = {{
      {.tru = 1, .expected = "SnowAmt06"},
      {.tru = 3, .expected = "SnowAmt06m"},
      {.tru = 4, .expected = "SnowAmt06y"},
  }};
  for (const auto& tc : kMosSnowCases) {
    RunParseElem({.subcenter = 14,
                  .tmpl = GS4_STATISTIC,
                  .cat = 1,
                  .subcat = 29,
                  .len_time = 6,
                  .time_range_unit = tc.tru,
                  .stat_process_id = 1},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }
  struct StatCase {
    uChar stat_id;
    const char* expected;
  };
  constexpr std::array<StatCase, 2> kMosEvpCases = {{
      {.stat_id = 1, .expected = "Evp03"},
      {.stat_id = 10, .expected = "EvpDep03"},
  }};
  for (const auto& tc : kMosEvpCases) {
    RunParseElem({.subcenter = 14,
                  .tmpl = GS4_STATISTIC,
                  .cat = 1,
                  .subcat = 6,
                  .len_time = 3,
                  .stat_process_id = tc.stat_id},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }

  // Ozone override (prod=0, tmpl=8, cat=14, subcat=193).
  RunParseElem({.tmpl = GS4_STATISTIC, .cat = 14, .subcat = 193}, &e);
  EXPECT_STREQ("AVGOZCON", e.name);
  constexpr std::array<AccumCase, 3> kOzoneCases = {{
      {.tru = 1, .expected = "Ozone08"},
      {.tru = 3, .expected = "Ozone08m"},
      {.tru = 4, .expected = "Ozone08y"},
  }};
  for (const auto& tc : kOzoneCases) {
    RunParseElem({.tmpl = GS4_STATISTIC,
                  .cat = 14,
                  .subcat = 193,
                  .len_time = 8,
                  .time_range_unit = tc.tru},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }

  // NCEP Smoke & Dust overrides (center=7, prod=0, cat=13, subcat=195).
  struct SmokeDustCase {
    uChar gen_id;
    double snd_val;
    const char* expected;
  };
  constexpr std::array<SmokeDustCase, 4> kSmokeDustCases = {{
      {.gen_id = 6, .snd_val = 50.0, .expected = "dusts"},
      {.gen_id = 6, .snd_val = 1000.0, .expected = "dustc"},
      {.gen_id = 0, .snd_val = 50.0, .expected = "smokes"},
      {.gen_id = 0, .snd_val = 1000.0, .expected = "smokec"},
  }};
  for (const auto& tc : kSmokeDustCases) {
    RunParseElem({.cat = 13,
                  .subcat = 195,
                  .gen_id = tc.gen_id,
                  .f_fst_value = 1,
                  .f_snd_value = 1,
                  .snd_surf_value = tc.snd_val},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
    EXPECT_EQ(UC_LOG10, e.convert);
  }

  // Local table lookup (mstrVersion == 255 skips generic table) & unknown.
  RunParseElem({.mstr_version = 255, .subcat = 192}, &e);
  EXPECT_STREQ("SNOHF", e.name);

  RunParseElem({.mstr_version = 255,
                .center = 99,
                .prod_type = 250,
                .cat = 250,
                .subcat = 250},
               &e);
  EXPECT_STREQ("unknown", e.name);
  EXPECT_STREQ("[-]", e.unit);

  // derivedFcst overrides and genProcess error suffix.
  struct DerivedCase {
    uChar derived_fcst;
    const char* expected_unit;
  };
  constexpr std::array<DerivedCase, 5> kDerivedCases = {{
      {.derived_fcst = 2, .expected_unit = "[stddev]"},
      {.derived_fcst = 3, .expected_unit = "[stddev normalized]"},
      {.derived_fcst = 4, .expected_unit = "[spread]"},
      {.derived_fcst = 5, .expected_unit = "[large anomaly index]"},
      {.derived_fcst = 7, .expected_unit = "[interquantile range]"},
  }};
  for (const auto& tc : kDerivedCases) {
    RunParseElem({.tmpl = GS4_DERIVED,
                  .derived_fcst = tc.derived_fcst,
                  .gen_process = 6},
                 &e);
    EXPECT_STREQ("TMPERR", e.name);
    EXPECT_STREQ(tc.expected_unit, e.unit);
    EXPECT_EQ(UC_NONE, e.convert);
  }
}

TEST(MetanameTest, ParseElemNameProbabilityTemplates) {
  ScopedElemStrings e;

  // NDFD / MOS PoP overrides: probType 0, 3, 1, lenTime 0 & >0, tru 1/3/4,
  // upperProb = 0.254, 300, 12.7.
  struct PopCase {
    uChar prob_type;
    sInt4 len_time;
    uChar tru;
    double upper_prob;
    const char* expected_name;
  };
  constexpr std::array<PopCase, 12> kPopCases = {{
      {.prob_type = 0,
       .len_time = 12,
       .tru = 1,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpBlw12"},
      {.prob_type = 0,
       .len_time = 1,
       .tru = 3,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpBlw01m"},
      {.prob_type = 0,
       .len_time = 1,
       .tru = 4,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpBlw01y"},
      {.prob_type = 0,
       .len_time = 0,
       .tru = 1,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpBlw"},
      {.prob_type = 3,
       .len_time = 12,
       .tru = 1,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpAbv12"},
      {.prob_type = 3,
       .len_time = 1,
       .tru = 3,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpAbv01m"},
      {.prob_type = 3,
       .len_time = 1,
       .tru = 4,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpAbv01y"},
      {.prob_type = 3,
       .len_time = 0,
       .tru = 1,
       .upper_prob = 0.254,
       .expected_name = "ProbPrcpAbv"},
      {.prob_type = 1,
       .len_time = 12,
       .tru = 1,
       .upper_prob = 0.254,
       .expected_name = "PoP12"},
      {.prob_type = 1,
       .len_time = 12,
       .tru = 1,
       .upper_prob = 300.0,
       .expected_name = "PoP12"},
      {.prob_type = 1,
       .len_time = 12,
       .tru = 1,
       .upper_prob = 12.7,
       .expected_name = "PoP12-050"},
      {.prob_type = 1,
       .len_time = 0,
       .tru = 1,
       .upper_prob = 12.7,
       .expected_name = "PoP-p050"},
  }};
  for (const auto& tc : kPopCases) {
    RunParseElem({.center = 8,
                  .tmpl = GS4_PROBABIL_TIME,
                  .cat = 1,
                  .subcat = 8,
                  .len_time = tc.len_time,
                  .time_range_unit = tc.tru,
                  .prob_type = tc.prob_type,
                  .upper_prob = tc.upper_prob},
                 &e);
    EXPECT_STREQ(tc.expected_name, e.name);
    EXPECT_STREQ("[%]", e.unit);
  }
  struct PopTruCase {
    uChar tru;
    double upper_prob;
    const char* expected_name;
  };
  constexpr std::array<PopTruCase, 4> kPopTruCases = {{
      {.tru = 3, .upper_prob = 0.254, .expected_name = "PoP06m"},
      {.tru = 3, .upper_prob = 12.7, .expected_name = "PoP06m-050"},
      {.tru = 4, .upper_prob = 0.254, .expected_name = "PoP06y"},
      {.tru = 4, .upper_prob = 12.7, .expected_name = "PoP06y-050"},
  }};
  for (const auto& tc : kPopTruCases) {
    RunParseElem({.center = 8,
                  .tmpl = GS4_PROBABIL_TIME,
                  .cat = 1,
                  .subcat = 8,
                  .len_time = 6,
                  .time_range_unit = tc.tru,
                  .prob_type = 1,
                  .upper_prob = tc.upper_prob},
                 &e);
    EXPECT_STREQ(tc.expected_name, e.name);
  }
  RunParseElem({.center = 8,
                .tmpl = GS4_PROBABIL_PNT,
                .cat = 1,
                .subcat = 8,
                .prob_type = 1,
                .upper_prob = 0.254},
               &e);
  EXPECT_STREQ("PoP", e.name);

  // upperProb out of range sets errSprintf and resets to 0.
  RunParseElem({.center = 8,
                .tmpl = GS4_PROBABIL_PNT,
                .cat = 1,
                .subcat = 8,
                .prob_type = 1,
                .upper_prob = 1e12},
               &e);
  std::unique_ptr<char, FreeDeleter> err(errSprintf(nullptr));
  ASSERT_NE(nullptr, err);
  EXPECT_THAT(err.get(), HasSubstr("upperProb out of range"));

  // ProbSurge (prod=10, cat=3, subcat=192) & ProbWindSpd (prod=0, cat=2,
  // subcat=1).
  struct SurgeWindCase {
    uChar incr;
    uChar tru;
    const char* expected_name;
  };
  constexpr std::array<SurgeWindCase, 3> kSurgeCases = {{
      {.incr = 2, .tru = 1, .expected_name = "ProbSurge05i"},
      {.incr = 192, .tru = 3, .expected_name = "ProbSurge05c"},
      {.incr = 192, .tru = 4, .expected_name = "ProbSurge05c"},
  }};
  for (const auto& tc : kSurgeCases) {
    RunParseElem({.center = 8,
                  .prod_type = 10,
                  .tmpl = GS4_PROBABIL_TIME,
                  .cat = 3,
                  .subcat = 192,
                  .len_time = 6,
                  .time_range_unit = tc.tru,
                  .time_incr_type = tc.incr,
                  .prob_type = 1,
                  .upper_prob = 1.524},
                 &e);
    EXPECT_STREQ(tc.expected_name, e.name);
  }
  constexpr std::array<SurgeWindCase, 3> kWindCases = {{
      {.incr = 2, .tru = 1, .expected_name = "ProbWindSpd34i"},
      {.incr = 192, .tru = 3, .expected_name = "ProbWindSpd34c"},
      {.incr = 192, .tru = 4, .expected_name = "ProbWindSpd34c"},
  }};
  for (const auto& tc : kWindCases) {
    RunParseElem({.center = 8,
                  .tmpl = GS4_PROBABIL_TIME,
                  .cat = 2,
                  .subcat = 1,
                  .len_time = 6,
                  .time_range_unit = tc.tru,
                  .time_incr_type = tc.incr,
                  .prob_type = 1,
                  .upper_prob = 17.5},
                 &e);
    EXPECT_STREQ(tc.expected_name, e.name);
  }

  // Generic probability across probType 0..5, lenTime 0/>0, tru 1/3/4, plus
  // NDFD/MOS TMP prob overrides.
  struct GenericProbCase {
    uShort2 center;
    uChar prob_type;
    sInt4 len_time;
    uChar tru;
    const char* expected;
  };
  constexpr std::array<GenericProbCase, 14> kTmpProbCases = {{
      {.center = 7,
       .prob_type = 0,
       .len_time = 0,
       .tru = 1,
       .expected = "ProbTMP"},
      {.center = 7,
       .prob_type = 1,
       .len_time = 6,
       .tru = 1,
       .expected = "ProbTMP06"},
      {.center = 7,
       .prob_type = 2,
       .len_time = 6,
       .tru = 3,
       .expected = "ProbTMP06m"},
      {.center = 7,
       .prob_type = 3,
       .len_time = 6,
       .tru = 4,
       .expected = "ProbTMP06y"},
      {.center = 7,
       .prob_type = 4,
       .len_time = 0,
       .tru = 1,
       .expected = "ProbTMP"},
      {.center = 7,
       .prob_type = 5,
       .len_time = 0,
       .tru = 1,
       .expected = "ProbTMP"},
      {.center = 8,
       .prob_type = 0,
       .len_time = 6,
       .tru = 3,
       .expected = "ProbTMPBlw06m"},
      {.center = 8,
       .prob_type = 1,
       .len_time = 6,
       .tru = 4,
       .expected = "ProbTMPAbv06y"},
      {.center = 8,
       .prob_type = 3,
       .len_time = 6,
       .tru = 1,
       .expected = "ProbTMPAbv06"},
      {.center = 8,
       .prob_type = 4,
       .len_time = 0,
       .tru = 1,
       .expected = "ProbTMPBlw"},
      {.center = 8,
       .prob_type = 0,
       .len_time = 0,
       .tru = 1,
       .expected = "ProbTMPBlw"},
      {.center = 8,
       .prob_type = 1,
       .len_time = 0,
       .tru = 1,
       .expected = "ProbTMPAbv"},
      {.center = 8,
       .prob_type = 3,
       .len_time = 0,
       .tru = 1,
       .expected = "ProbTMPAbv"},
      {.center = 8,
       .prob_type = 4,
       .len_time = 6,
       .tru = 3,
       .expected = "ProbTMPBlw06m"},
  }};
  for (const auto& tc : kTmpProbCases) {
    RunParseElem({.center = tc.center,
                  .tmpl = GS4_PROBABIL_PNT,
                  .len_time = tc.len_time,
                  .time_range_unit = tc.tru,
                  .prob_type = tc.prob_type,
                  .lower_prob = 270.0,
                  .upper_prob = 280.0},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }

  // Local table probability (mstrVersion=255) & ProbUnknown.
  struct LocalProbCase {
    uChar prob_type;
    sInt4 len_time;
    uChar tru;
    const char* expected;
  };
  constexpr std::array<LocalProbCase, 6> kLocalProbCases = {{
      {.prob_type = 0, .len_time = 0, .tru = 1, .expected = "ProbSNOHF"},
      {.prob_type = 1, .len_time = 6, .tru = 1, .expected = "ProbSNOHF06"},
      {.prob_type = 2, .len_time = 6, .tru = 3, .expected = "ProbSNOHF06m"},
      {.prob_type = 3, .len_time = 6, .tru = 4, .expected = "ProbSNOHF06y"},
      {.prob_type = 4, .len_time = 0, .tru = 1, .expected = "ProbSNOHF"},
      {.prob_type = 5, .len_time = 0, .tru = 1, .expected = "ProbSNOHF"},
  }};
  for (const auto& tc : kLocalProbCases) {
    RunParseElem({.mstr_version = 255,
                  .tmpl = GS4_PROBABIL_PNT,
                  .subcat = 192,
                  .len_time = tc.len_time,
                  .time_range_unit = tc.tru,
                  .prob_type = tc.prob_type,
                  .lower_prob = 1.0,
                  .upper_prob = 2.0},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }
  RunParseElem({.mstr_version = 255,
                .center = 99,
                .prod_type = 250,
                .tmpl = GS4_PROBABIL_PNT,
                .cat = 250,
                .subcat = 250,
                .upper_prob = 1.0},
               &e);
  EXPECT_STREQ("ProbUnknown", e.name);
}

TEST(MetanameTest, ParseElemNamePercentileTemplates) {
  ScopedElemStrings e;

  // Generic, NDFD ASNOW & T overrides across lenTime/timeRangeUnit.
  struct PercTimeCase {
    uShort2 center;
    int cat;
    int subcat;
    sInt4 len_time;
    uChar tru;
    const char* expected;
  };
  constexpr std::array<PercTimeCase, 9> kPercTimeCases = {{
      {.center = 8,
       .cat = 1,
       .subcat = 29,
       .len_time = 6,
       .tru = 1,
       .expected = "Snow06e50"},
      {.center = 8,
       .cat = 1,
       .subcat = 29,
       .len_time = 6,
       .tru = 3,
       .expected = "Snow06me50m"},
      {.center = 8,
       .cat = 1,
       .subcat = 29,
       .len_time = 6,
       .tru = 4,
       .expected = "Snow06ye50y"},
      {.center = 8,
       .cat = 0,
       .subcat = 0,
       .len_time = 0,
       .tru = 1,
       .expected = "T50"},
      {.center = 8,
       .cat = 0,
       .subcat = 0,
       .len_time = 6,
       .tru = 3,
       .expected = "T50"},
      {.center = 8,
       .cat = 0,
       .subcat = 0,
       .len_time = 6,
       .tru = 4,
       .expected = "T50"},
      {.center = 7,
       .cat = 0,
       .subcat = 0,
       .len_time = 0,
       .tru = 1,
       .expected = "TMP50"},
      {.center = 7,
       .cat = 0,
       .subcat = 0,
       .len_time = 6,
       .tru = 3,
       .expected = "TMP50"},
      {.center = 7,
       .cat = 0,
       .subcat = 0,
       .len_time = 6,
       .tru = 4,
       .expected = "TMP50"},
  }};
  for (const auto& tc : kPercTimeCases) {
    RunParseElem({.center = tc.center,
                  .tmpl = GS4_PERCENT_TIME,
                  .cat = tc.cat,
                  .subcat = tc.subcat,
                  .len_time = tc.len_time,
                  .time_range_unit = tc.tru,
                  .percentile = 50},
                 &e);
    EXPECT_STREQ(tc.expected, e.name);
  }

  // Local percentile: 2-digit suffix ("PoP12"), "Surge" (100 - percentile),
  // standard local ("PPI"), and unknown.
  RunParseElem({.mstr_version = 255,
                .center = 8,
                .tmpl = GS4_PERCENT_PNT,
                .cat = 10,
                .subcat = 8,
                .percentile = 25},
               &e);
  EXPECT_STREQ("PoP12", e.name);

  RunParseElem({.mstr_version = 255,
                .center = 8,
                .prod_type = 10,
                .tmpl = GS4_PERCENT_TIME,
                .cat = 3,
                .subcat = 192,
                .len_time = 6,
                .time_range_unit = 3,
                .percentile = 10},
               &e);
  EXPECT_STREQ("Surge90", e.name);

  struct LocalPercCase {
    sInt4 len_time;
    uChar tru;
  };
  constexpr std::array<LocalPercCase, 2> kLocalPercCases = {{
      {.len_time = 6, .tru = 1},
      {.len_time = 6, .tru = 4},
  }};
  for (const auto& tc : kLocalPercCases) {
    RunParseElem({.mstr_version = 255,
                  .center = 8,
                  .tmpl = GS4_PERCENT_TIME,
                  .cat = 1,
                  .subcat = 193,
                  .len_time = tc.len_time,
                  .time_range_unit = tc.tru,
                  .percentile = 75},
                 &e);
    EXPECT_STREQ("PPI75", e.name);
  }

  RunParseElem({.mstr_version = 255,
                .center = 99,
                .prod_type = 250,
                .tmpl = GS4_PERCENT_PNT,
                .cat = 250,
                .subcat = 250,
                .percentile = 50},
               &e);
  EXPECT_STREQ("unknown", e.name);
}

TEST(MetanameTest, CustomResourceDirErrorAndMalformedCsvPaths) {
  // Declare directory cleanups before cleanup_csv so reverse stack destruction
  // runs CSVDeaccess(nullptr) to close cached VSILFILE* handles before
  // VSIRmdirRecursive removes the /vsimem/ directories.
  const std::string bad_dir = "/vsimem/metaname_test_bad";
  const std::string bad_idx_dir = "/vsimem/metaname_test_bad_idx";
  absl::Cleanup rm_dirs = [&bad_dir, &bad_idx_dir]() {
    VSIRmdirRecursive(bad_idx_dir.c_str());
    VSIRmdirRecursive(bad_dir.c_str());
  };
  absl::Cleanup cleanup_csv = []() {
    CSVDeaccess(nullptr);
    MetanameCleanup();
    CPLErrorReset();
  };

  // 1. Missing resource directory logs CE_Failure cleanly.
  const std::string missing_dir = "/vsimem/metaname_test_missing";
  {
    WithQuietHandler quiet;
    CPLConfigOptionSetter setter("GRIB_RESOURCE_DIR", missing_dir.c_str(),
                                 false);
    CPLErrorReset();
    EXPECT_EQ(nullptr, centerLookup(7));
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("Cannot find"));
    EXPECT_EQ(nullptr, subCenterLookup(7, 14));
    int f_res = 0;
    EXPECT_FALSE(Table45Lookup(1, 7, 0, &f_res, nullptr, nullptr, nullptr));
    ScopedElemStrings e;
    RunParseElem({}, &e);
    EXPECT_STREQ("unknown", e.name);
  }

  // 2. Malformed CSV headers trigger "Bad structure" branches, and a custom
  // CSV exercises "Reserved for local use" and unknown unit conversion warning.
  VSIMkdir(bad_dir.c_str(), 0755);

  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/grib2_subcenter.csv", "wrong_col\n1\n"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/grib2_table_4_5.csv", "wrong_col\n1\n"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/grib2_table_4_2_0_0.csv",
                  "\"subcat\",\"short_name\",\"name\",\"unit\",\"unit_conv\"\n"
                  "0,\"\",\"LongOnly\",\"K\",\"UC_BOGUS\"\n"
                  "1,\"LOC\",\"Reserved for local use\",\"-\",\"UC_NONE\"\n"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/grib2_table_4_2_0_1.csv", "wrong_col\n1\n"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/grib2_table_4_2_local_index.csv",
                  "center_code,subcenter_code,filename\n"
                  "7,,local_good.csv\n"
                  "8,,local_bad.csv\n"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/local_good.csv",
                  "prod,cat,subcat,short_name,name,unit,unit_conv\n"
                  "0,0,1,\"L\",\"Local Fallback\",\"-\",UC_NONE\n"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/local_bad.csv", "wrong_col\n1\n"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVsiCsv(bad_dir + "/grib2_table_4_2_0_2.csv", "prod,cat\n1,2\n"));

  {
    WithQuietHandler quiet;
    CPLConfigOptionSetter setter("GRIB_RESOURCE_DIR", bad_dir.c_str(), false);
    EXPECT_EQ(nullptr, subCenterLookup(7, 14));
    int f_res = 0;
    EXPECT_FALSE(Table45Lookup(1, 7, 0, &f_res, nullptr, nullptr, nullptr));

    // Empty short_name falls back to long name; UC_BOGUS warns & returns NONE.
    ScopedElemStrings e;
    RunParseElem({}, &e);
    EXPECT_STREQ("LongOnly", e.name);
    EXPECT_EQ(UC_NONE, e.convert);

    // Generic "Reserved for local use" falls through to local_good.csv in
    // Norm, Prob, and Perc modes.
    RunParseElem({.subcat = 1}, &e);
    EXPECT_STREQ("L", e.name);

    RunParseElem({.tmpl = GS4_PROBABIL_PNT, .subcat = 1}, &e);
    EXPECT_STREQ("ProbL", e.name);

    RunParseElem({.tmpl = GS4_PERCENT_PNT, .subcat = 1, .percentile = 50}, &e);
    EXPECT_STREQ("L50", e.name);

    // Bad generic table (0, 1) and bad local table (center 8 -> local_bad.csv).
    RunParseElem({.center = 8, .cat = 1}, &e);
    EXPECT_STREQ("unknown", e.name);
  }

  // Bad local index CSV structure.
  VSIMkdir(bad_idx_dir.c_str(), 0755);
  ASSERT_NO_FATAL_FAILURE(WriteVsiCsv(
      bad_idx_dir + "/grib2_table_4_2_local_index.csv", "wrong\n1\n"));
  {
    WithQuietHandler quiet;
    CPLConfigOptionSetter setter("GRIB_RESOURCE_DIR", bad_idx_dir.c_str(),
                                 false);
    ScopedElemStrings e;
    RunParseElem({.mstr_version = 255, .subcat = 1}, &e);
    EXPECT_STREQ("unknown", e.name);
  }
}

// Note: EMBED_RESOURCE_FILES is not defined in Google3's //third_party/gdal
// build, so embedded resource fallback paths in metaname.cpp are not compiled.
// TODO(b/335317901): Exercise remaining minor CSV/table edge branches in
// metaname.cpp.

}  // namespace
}  // namespace autotest2
