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
// Tests degrib weather.c and weather.h.
// Note: STORE_ERRORS is enabled (and VERBOSE is disabled) in
// //third_party/gdal. See also:
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/weather.c
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/weather.h

#include "third_party/gdal/frmts/grib/degrib/degrib/weather.h"

#include <array>
#include <string>
#include <string_view>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"

namespace autotest2 {
namespace {

using ::testing::HasSubstr;

struct SimpleWxExpect {
  const char* ugly;
  int ver1;
  int ver2;
  int ver3;
  int ver4;
};

// RAII wrapper for UglyStringType. Upstream FreeUglyString frees english[] and
// errors without nulling them, so Reset() must free and zero atomically to
// prevent double-frees.
struct ScopedUglyString {
  UglyStringType value = {};

  ScopedUglyString() = default;
  ScopedUglyString(const ScopedUglyString&) = delete;
  ScopedUglyString& operator=(const ScopedUglyString&) = delete;
  ~ScopedUglyString() { Reset(); }

  void Reset() {
    FreeUglyString(&value);
    value = {};
  }
};

int ParseAndCheckSimple(std::string_view text, int simple_ver,
                        ScopedUglyString* ugly) {
  std::string mutable_str(text);
  ugly->Reset();
  return ParseUglyString(&ugly->value, mutable_str.data(), simple_ver);
}

TEST(WeatherTest, NoWeatherAndSimpleTokens) {
  ScopedUglyString ugly;

  ASSERT_EQ(0,
            ParseAndCheckSimple("<NoCov>:<NoWx>:<NoInten>:<NoVis>:", 3, &ugly));
  EXPECT_EQ(nullptr, ugly.value.errors);
  EXPECT_EQ(1, ugly.value.numValid);
  EXPECT_EQ(0, ugly.value.SimpleCode);
  EXPECT_EQ(0, ugly.value.wx_inten[0]);
  EXPECT_STREQ("No Weather", ugly.value.english[0]);
  PrintUglyString(&ugly.value);
}

TEST(WeatherTest, VisibilityCoverageEmptyFieldsAndAttributes) {
  ScopedUglyString ugly;

  // Empty fields default to NoCov / NoWx / NoInten / vis=0, plus multiple
  // unordered hazards trigger attribute sorting and minVis tracking.
  ASSERT_EQ(0, ParseAndCheckSimple(
                   ":::<NoVis>:^Sct:T:+:6SM:TOR,DmgW,HvyRn,GW,FL^Iso:RW:-:"
                   "1/4SM:Primary^Wide:S:m:P6SM:Mention^Ocnl:R:-:2SM:OR",
                   4, &ugly));
  EXPECT_EQ(5, ugly.value.numValid);
  // "1/4SM" -> "8", smaller than "2SM" (64), "6SM" (192), "P6SM" (224), and
  // "<NoVis>" (255).
  EXPECT_EQ(8, ugly.value.minVis);
  // Note: UglyLookUp stores WxAttrib table indices (12="Primary",
  // 13="Mention", 14="OR", 15="MX"), whereas upstream compares against the
  // enum numbers (253..255), so f_priority and f_or remain 0.
  EXPECT_EQ(0, ugly.value.f_priority[2]);
  EXPECT_EQ(12, ugly.value.attrib[2][0]);
  EXPECT_EQ(0, ugly.value.f_priority[3]);
  EXPECT_EQ(13, ugly.value.attrib[3][0]);
  EXPECT_EQ(0, ugly.value.f_or[4]);
  EXPECT_EQ(14, ugly.value.attrib[4][0]);
  EXPECT_STREQ(
      "Scattered Heavy Thunderstorms with Tornado, Damaging Wind, "
      "Heavy Rain, Gusty Winds, Frequent Lightning",
      ugly.value.english[1]);
  EXPECT_STREQ("Isolated Light Rain Showers with Highest Ranking",
               ugly.value.english[2]);
  PrintUglyString(&ugly.value);

  // Word 1 visibility smaller than Word 0 lowers minVis; Word 2 larger vis
  // preserves minVis.
  ASSERT_EQ(
      0, ParseAndCheckSimple(
             "Iso:R:-:6SM:^Iso:F:m:1/2SM:MX^Iso:H:<NoInten>:3SM:", 3, &ugly));
  EXPECT_EQ(16, ugly.value.minVis);
  EXPECT_EQ(0, ugly.value.f_or[1]);
  EXPECT_EQ(15, ugly.value.attrib[1][0]);
  EXPECT_STREQ("Isolated Haze", ugly.value.english[2]);
}

TEST(WeatherTest, AllSimpleWeatherTables) {
  constexpr SimpleWxExpect kCases[] = {
      // NoWx, Hail, Frost, Fog, Haze, Smoke, Blowing Snow/Dust, extras (v3/v4)
      {"<NoCov>:<NoWx>:<NoInten>:<NoVis>:", 0, 0, 0, 0},
      {"Wide:A:<NoInten>:<NoVis>:", 0, 0, 0, 1100},
      {"Wide:FR:<NoInten>:<NoVis>:OLA", 0, 0, 0, 1100},
      {"Wide:F:<NoInten>:<NoVis>:", 54, 117, 117, 1128},
      {"Wide:F:+:<NoVis>:", 54, 118, 118, 1130},
      {"Wide:H:<NoInten>:<NoVis>:", 55, 119, 119, 1141},
      {"Wide:K:<NoInten>:<NoVis>:", 56, 120, 120, 1131},
      {"Wide:BS:<NoInten>:<NoVis>:", 57, 121, 121, 1132},
      {"Wide:BD:<NoInten>:<NoVis>:", 58, 122, 122, 1133},
      {"Wide:ZF:<NoInten>:<NoVis>:", 0, 0, 123, 1134},
      {"Wide:IF:<NoInten>:<NoVis>:", 0, 0, 124, 1135},
      {"Wide:IC:<NoInten>:<NoVis>:", 0, 0, 125, 1136},
      {"Wide:BN:<NoInten>:<NoVis>:", 0, 0, 126, 1137},
      {"Wide:ZY:<NoInten>:<NoVis>:", 0, 0, 127, 1138},
      {"Wide:VA:<NoInten>:<NoVis>:", 0, 0, 128, 1139},
      {"Wide:WP:<NoInten>:<NoVis>:", 0, 0, 129, 1140},

      // Rain: LoProb & HiProb, intensities, pairs
      {"Sct:R:--:<NoVis>:", 2, 4, 4, 2},
      {"SChc:R:-:<NoVis>:", 2, 4, 4, 2},
      {"Patchy:R:m:<NoVis>:", 3, 5, 5, 1},
      {"Iso:R:+:<NoVis>:", 4, 6, 6, 3},
      {"Chc:R:-:<NoVis>:^Chc:S:-:<NoVis>:", 18, 39, 39, 174},
      {"Sct:R:m:<NoVis>:^Sct:SW:m:<NoVis>:", 18, 40, 40, 160},
      {"Sct:R:m:<NoVis>:^Sct:ZR:m:<NoVis>:", 34, 76, 76, 140},
      {"Sct:R:+:<NoVis>:^Sct:IP:+:<NoVis>:", 20, 47, 47, 158},
      {"Sct:R:m:<NoVis>:^Sct:ZL:m:<NoVis>:", 30, 70, 70, 130},
      {"Sct:R:-:<NoVis>:^Sct:T:-:<NoVis>:", 5, 9, 9, 184},
      {"Sct:R:+:<NoVis>:^Sct:T:+:<NoVis>:", 5, 8, 8, 188},
      {"Sct:R:m:<NoVis>:^Sct:T:m:<NoVis>:", 5, 27, 27, 180},
      {"Wide:R:-:<NoVis>:", 10, 23, 23, 1102},
      {"Ocnl:R:m:<NoVis>:", 11, 24, 24, 1101},
      {"Num:R:+:<NoVis>:", 12, 25, 25, 1103},
      {"Lkly:R:m:<NoVis>:^Lkly:S:m:<NoVis>:", 22, 52, 52, 1270},
      {"Def:R:m:<NoVis>:^Def:SW:m:<NoVis>:", 22, 52, 52, 1260},
      {"Areas:R:m:<NoVis>:^Areas:ZR:m:<NoVis>:", 44, 94, 94, 1240},
      {"Pds:R:m:<NoVis>:^Pds:IP:m:<NoVis>:", 24, 58, 58, 1250},
      {"Frq:R:m:<NoVis>:^Frq:ZL:m:<NoVis>:", 40, 88, 88, 1230},
      {"Inter:R:-:<NoVis>:^Inter:T:-:<NoVis>:", 13, 29, 29, 1284},
      {"Brf:R:+:<NoVis>:^Brf:T:+:<NoVis>:", 13, 28, 28, 1288},
      {"Wide:R:m:<NoVis>:^Wide:T:m:<NoVis>:", 13, 27, 27, 1280},

      // Rain Showers: LoProb & HiProb
      {"Sct:RW:-:<NoVis>:", 6, 11, 11, 5},
      {"Sct:RW:m:<NoVis>:^Sct:T:m:<NoVis>:", 7, 15, 15, 280},
      {"Sct:RW:-:<NoVis>:^Sct:T:-:<NoVis>:", 7, 17, 17, 284},
      {"Sct:RW:+:<NoVis>:^Sct:T:+:<NoVis>:", 7, 16, 16, 288},
      {"Sct:RW:m:<NoVis>:^Sct:SW:m:<NoVis>:", 19, 43, 43, 260},
      {"Wide:RW:+:<NoVis>:", 14, 32, 32, 1106},
      {"Wide:RW:-:<NoVis>:^Wide:T:-:<NoVis>:", 15, 36, 36, 1384},
      {"Wide:RW:+:<NoVis>:^Wide:T:+:<NoVis>:", 15, 35, 35, 1388},
      {"Wide:RW:m:<NoVis>:^Wide:T:m:<NoVis>:", 15, 33, 33, 1380},
      {"Wide:RW:m:<NoVis>:^Wide:SW:m:<NoVis>:", 23, 55, 55, 1360},

      // Drizzle: LoProb & HiProb
      {"Sct:L:m:<NoVis>:", 1, 2, 2, 7},
      {"Sct:L:m:<NoVis>:^Sct:ZL:m:<NoVis>:", 29, 100, 100, 330},
      {"Sct:L:m:<NoVis>:^Sct:F:m:<NoVis>:", 1, 2, 2, 390},
      {"Wide:L:m:<NoVis>:", 9, 21, 21, 1107},
      {"Wide:L:m:<NoVis>:^Wide:ZL:m:<NoVis>:", 40, 103, 103, 1430},
      {"Wide:L:m:<NoVis>:^Wide:F:m:<NoVis>:", 9, 21, 21, 1490},

      // Freezing Drizzle: LoProb & HiProb
      {"Sct:ZL:m:<NoVis>:", 29, 67, 67, 10},
      {"Sct:ZL:m:<NoVis>:^Sct:R:m:<NoVis>:", 30, 70, 70, 400},
      {"Sct:ZL:m:<NoVis>:^Sct:L:m:<NoVis>:", 29, 100, 100, 420},
      {"Wide:ZL:m:<NoVis>:", 39, 85, 85, 1110},
      {"Wide:ZL:m:<NoVis>:^Wide:R:m:<NoVis>:", 40, 88, 88, 1500},
      {"Wide:ZL:m:<NoVis>:^Wide:L:m:<NoVis>:", 39, 103, 103, 1520},

      // Freezing Rain: LoProb & HiProb
      {"Sct:ZR:-:<NoVis>:", 31, 72, 72, 14},
      {"Sct:ZR:m:<NoVis>:", 32, 73, 73, 13},
      {"Sct:ZR:+:<NoVis>:", 33, 74, 74, 15},
      {"Sct:ZR:m:<NoVis>:^Sct:R:m:<NoVis>:", 34, 76, 76, 500},
      {"Sct:ZR:m:<NoVis>:^Sct:IP:m:<NoVis>:", 35, 79, 79, 550},
      {"Wide:ZR:-:<NoVis>:", 41, 90, 90, 1114},
      {"Wide:ZR:m:<NoVis>:", 42, 91, 91, 1113},
      {"Wide:ZR:+:<NoVis>:", 43, 92, 92, 1115},
      {"Wide:ZR:m:<NoVis>:^Wide:R:m:<NoVis>:", 44, 94, 94, 1600},
      {"Wide:ZR:m:<NoVis>:^Wide:IP:m:<NoVis>:", 45, 97, 97, 1650},

      // Sleet (IP): LoProb & HiProb
      {"Sct:IP:-:<NoVis>:", 26, 63, 63, 17},
      {"Sct:IP:m:<NoVis>:", 27, 64, 64, 16},
      {"Sct:IP:+:<NoVis>:", 28, 65, 65, 18},
      {"Sct:IP:m:<NoVis>:^Sct:R:m:<NoVis>:", 20, 46, 46, 600},
      {"Sct:IP:m:<NoVis>:^Sct:S:m:<NoVis>:", 21, 49, 49, 670},
      {"Sct:IP:m:<NoVis>:^Sct:ZR:m:<NoVis>:", 35, 79, 79, 640},
      {"Wide:IP:-:<NoVis>:", 36, 81, 81, 1117},
      {"Wide:IP:m:<NoVis>:", 37, 82, 82, 1116},
      {"Wide:IP:+:<NoVis>:", 38, 83, 83, 1118},
      {"Wide:IP:m:<NoVis>:^Wide:R:m:<NoVis>:", 24, 58, 58, 1700},
      {"Wide:IP:m:<NoVis>:^Wide:S:m:<NoVis>:", 25, 61, 61, 1770},
      {"Wide:IP:m:<NoVis>:^Wide:ZR:m:<NoVis>:", 45, 97, 97, 1740},

      // Snow Showers: LoProb & HiProb
      {"Sct:SW:m:<NoVis>:", 46, 106, 106, 19},
      {"Sct:SW:m:<NoVis>:^Sct:R:m:<NoVis>:", 18, 43, 43, 700},
      {"Sct:SW:m:<NoVis>:^Sct:RW:m:<NoVis>:", 19, 43, 43, 710},
      {"Wide:SW:m:<NoVis>:", 50, 112, 112, 1119},
      {"Wide:SW:m:<NoVis>:^Wide:R:m:<NoVis>:", 22, 55, 55, 1800},
      {"Wide:SW:m:<NoVis>:^Wide:RW:m:<NoVis>:", 23, 55, 55, 1810},

      // Snow: LoProb & HiProb
      {"Sct:S:-:<NoVis>:", 47, 108, 108, 23},
      {"Sct:S:m:<NoVis>:", 48, 109, 109, 22},
      {"Sct:S:+:<NoVis>:", 49, 110, 110, 24},
      {"Sct:S:m:<NoVis>:^Sct:R:m:<NoVis>:", 18, 40, 40, 800},
      {"Sct:S:m:<NoVis>:^Sct:IP:m:<NoVis>:", 21, 49, 49, 850},
      {"Wide:S:-:<NoVis>:", 51, 114, 114, 1123},
      {"Wide:S:m:<NoVis>:", 52, 115, 115, 1122},
      {"Wide:S:+:<NoVis>:", 53, 116, 116, 1124},
      {"Wide:S:m:<NoVis>:^Wide:R:m:<NoVis>:", 22, 52, 52, 1900},
      {"Wide:S:m:<NoVis>:^Wide:IP:m:<NoVis>:", 25, 61, 61, 1950},

      // Thunderstorms: LoProb & HiProb
      {"Sct:T:m:<NoVis>:", 8, 18, 18, 25},
      {"Sct:T:+:<NoVis>:", 17, 19, 19, 27},
      {"Sct:T:-:<NoVis>:^Sct:R:-:<NoVis>:", 5, 9, 9, 904},
      {"Sct:T:+:<NoVis>:^Sct:R:+:<NoVis>:", 17, 7, 7, 908},
      {"Sct:T:m:<NoVis>:^Sct:R:m:<NoVis>:", 5, 10, 10, 900},
      {"Sct:T:-:<NoVis>:^Sct:RW:-:<NoVis>:", 7, 17, 17, 914},
      {"Sct:T:+:<NoVis>:^Sct:RW:+:<NoVis>:", 17, 14, 14, 918},
      {"Sct:T:m:<NoVis>:^Sct:RW:m:<NoVis>:", 7, 15, 15, 910},
      {"Wide:T:m:<NoVis>:", 16, 37, 37, 1125},
      {"Wide:T:+:<NoVis>:", 17, 38, 38, 1127},
      {"Wide:T:-:<NoVis>:^Wide:R:-:<NoVis>:", 13, 29, 29, 2004},
      {"Wide:T:+:<NoVis>:^Wide:R:+:<NoVis>:", 17, 26, 26, 2008},
      {"Wide:T:m:<NoVis>:^Wide:R:m:<NoVis>:", 13, 27, 27, 2000},
      {"Wide:T:-:<NoVis>:^Wide:RW:-:<NoVis>:", 15, 36, 36, 2014},
      {"Wide:T:+:<NoVis>:^Wide:RW:+:<NoVis>:", 17, 34, 34, 2018},
      {"Wide:T:m:<NoVis>:^Wide:RW:m:<NoVis>:", 15, 33, 33, 2010},

      // NDFD_WxTable4 extra second word resets and cover[1] promotion
      {"Sct:R:-:<NoVis>:^Sct:H:<NoInten>:<NoVis>:", 2, 4, 4, 2},
      {"Sct:R:-:<NoVis>:^Wide:R:+:<NoVis>:", 2, 4, 4, 1207},
  };

  for (const auto& tc : kCases) {
    ScopedUglyString ugly;

    ASSERT_EQ(0, ParseAndCheckSimple(tc.ugly, 1, &ugly)) << tc.ugly;
    EXPECT_EQ(tc.ver1, ugly.value.SimpleCode) << tc.ugly;

    ASSERT_EQ(0, ParseAndCheckSimple(tc.ugly, 2, &ugly)) << tc.ugly;
    EXPECT_EQ(tc.ver2, ugly.value.SimpleCode) << tc.ugly;

    ASSERT_EQ(0, ParseAndCheckSimple(tc.ugly, 3, &ugly)) << tc.ugly;
    EXPECT_EQ(tc.ver3, ugly.value.SimpleCode) << tc.ugly;

    ASSERT_EQ(0, ParseAndCheckSimple(tc.ugly, 4, &ugly)) << tc.ugly;
    EXPECT_EQ(tc.ver4, ugly.value.SimpleCode) << tc.ugly;
  }
}

TEST(WeatherTest, ParseErrorsAcrossAllDelimiters) {
  // Unknown coverage sets errors string but does not abort parsing.
  {
    ScopedUglyString ugly;
    EXPECT_EQ(0, ParseAndCheckSimple("BadCov:R:<NoInten>:<NoVis>:", 3, &ugly));
    ASSERT_NE(nullptr, ugly.value.errors);
    EXPECT_THAT(ugly.value.errors, HasSubstr("WxCover"));
  }

  // Error sites (A) '^', (B) > NUM_UGLY_WORD, (C) ':', (D) ',', (E) end,
  // plus invalid intensity / visibility / extra ':' (place > 4).
  struct BadWxCase {
    const char* input;
    const char* err_substr;
  };
  constexpr std::array<BadWxCase, 8> kBadInputs = {{
      {.input = "Sct:T:<NoInten>:<NoVis>:BadAttr^Sct:R:<NoInten>:<NoVis>:",
       .err_substr = "(A)"},
      {.input = ":<NoWx>::^:<NoWx>::^:<NoWx>::^:<NoWx>::^:<NoWx>::^",
       .err_substr = "(B)"},
      {.input = "Sct:BadWx:<NoInten>:<NoVis>:", .err_substr = "(C)"},
      {.input = "Sct:R:BadInt:<NoVis>:", .err_substr = "WxIntens"},
      {.input = "Sct:R:<NoInten>:BadVis:", .err_substr = "WxVisib"},
      {.input = "Sct:T:<NoInten>:<NoVis>:BadAttr,FL", .err_substr = "(D)"},
      {.input = "Sct:T:<NoInten>:<NoVis>:BadAttr", .err_substr = "(E)"},
      {.input = "Sct:T:<NoInten>:<NoVis>:FL:ExtraField", .err_substr = "(E)"},
  }};
  for (const auto& tc : kBadInputs) {
    for (int ver : {1, 2, 3, 4}) {
      ScopedUglyString ugly;
      EXPECT_EQ(-1, ParseAndCheckSimple(tc.input, ver, &ugly))
          << "bad=" << tc.input << " ver=" << ver;
      ASSERT_NE(nullptr, ugly.value.errors);
      EXPECT_THAT(ugly.value.errors, HasSubstr(tc.err_substr))
          << "bad=" << tc.input << " ver=" << ver;
    }
  }
}

// TODO(b/335317901): Add unit tests for weather translation edge cases if
// upstream NDFD tables evolve.

}  // namespace
}  // namespace autotest2
