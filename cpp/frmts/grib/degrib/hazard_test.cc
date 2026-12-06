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
// Tests degrib hazard.c and hazard.h.
// Note: In google3 (and upstream by default), #ifdef VERBOSE (stderr logging)
// and #ifdef DEBUG_HAZARD (standalone main()) in hazard.c are compiled out.
//
// See also:
//   https://www.weather.gov/mdl/degrib_home
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/hazard.c

#include "third_party/gdal/frmts/grib/degrib/degrib/hazard.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>

#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"

namespace autotest2 {
namespace {

static_assert(NUM_HAZARD_WORD == 5);
static_assert(sizeof(HazardStringType::haz) == 5 * sizeof(uChar));
static_assert(sizeof(HazardStringType::sig) == 5 * sizeof(uChar));
static_assert(sizeof(HazardStringType::english) == 5 * sizeof(char*));

constexpr uChar kHazFl = 61;
constexpr uChar kHazSs = 60;
constexpr uChar kHazNone = 64;

constexpr uChar kSigA = 0;
constexpr uChar kSigS = 1;
constexpr uChar kSigY = 2;
constexpr uChar kSigW = 3;
constexpr uChar kSigNone = 4;

struct HazCodeCase {
  std::string_view abrev;
  std::string_view name;
  uChar haz;
};

// All 62 non-swapped hazard codes in HazCode[] (indices 0..59 and 62..63).
// Note: In hazard.c, enum defines {HAZ_SS = 60, HAZ_FL = 61}, whereas HazCode[]
// lists {"FL", "Flood", HAZ_FL} at index 60 and {"SS", "Storm Surge", HAZ_SS}
// at index 61; Hazard2English indexes HazCode[haz->haz[i]].name directly.
// "FL" and "SS" are therefore tested separately for haz, sig, and SimpleCode.
constexpr HazCodeCase kNonSwappedHazCodes[] = {
    {.abrev = "FA", .name = "Areal Flood", .haz = 0},
    {.abrev = "BZ", .name = "Blizzard", .haz = 1},
    {.abrev = "CF", .name = "Coastal Flood", .haz = 2},
    {.abrev = "EH", .name = "Excessive Heat", .haz = 3},
    {.abrev = "EC", .name = "Extreme Cold", .haz = 4},
    {.abrev = "FW", .name = "Fire Weather", .haz = 5},
    {.abrev = "FF", .name = "Flash Flood", .haz = 6},
    {.abrev = "FZ", .name = "Freeze", .haz = 7},
    {.abrev = "GL", .name = "Gale", .haz = 8},
    {.abrev = "HZ", .name = "Hard Freeze", .haz = 9},
    {.abrev = "SE", .name = "Hazardous Seas", .haz = 10},
    {.abrev = "UP", .name = "Heavy Freezing Spray", .haz = 11},
    {.abrev = "HW", .name = "High Wind", .haz = 12},
    {.abrev = "HF", .name = "Hurricane Force", .haz = 13},
    {.abrev = "HU", .name = "Hurricane", .haz = 14},
    {.abrev = "HI", .name = "Hurricane Wind", .haz = 15},
    {.abrev = "LE", .name = "Lake Effect Snow", .haz = 16},
    {.abrev = "LS", .name = "Lakeshore Flood", .haz = 17},
    {.abrev = "SV", .name = "Severe Thunderstorm", .haz = 18},
    {.abrev = "SR", .name = "Storm", .haz = 19},
    {.abrev = "TO", .name = "Tornado", .haz = 20},
    {.abrev = "TR", .name = "Tropical Storm", .haz = 21},
    {.abrev = "TI", .name = "Tropical Storm Wind", .haz = 22},
    {.abrev = "TS", .name = "Tsunami", .haz = 23},
    {.abrev = "TY", .name = "Typhoon", .haz = 24},
    {.abrev = "WC", .name = "Wind Chill", .haz = 25},
    {.abrev = "WS", .name = "Winter Storm", .haz = 26},
    {.abrev = "DS", .name = "Dust Storm", .haz = 27},
    {.abrev = "HS", .name = "Heavy Snow", .haz = 28},
    {.abrev = "SU", .name = "High Surf", .haz = 29},
    {.abrev = "IS", .name = "Ice Storm", .haz = 30},
    {.abrev = "IP", .name = "Sleet", .haz = 31},
    {.abrev = "AS", .name = "Air Stagnation", .haz = 32},
    {.abrev = "AF", .name = "Ashfall", .haz = 33},
    {.abrev = "MH", .name = "Ashfall", .haz = 34},
    {.abrev = "DU", .name = "Blowing Dust", .haz = 35},
    {.abrev = "BS", .name = "Blowing Snow", .haz = 36},
    {.abrev = "BW", .name = "Brisk Wind", .haz = 37},
    {.abrev = "FG", .name = "Dense Fog", .haz = 38},
    {.abrev = "MF", .name = "Dense Fog", .haz = 39},
    {.abrev = "SM", .name = "Dense Smoke", .haz = 40},
    {.abrev = "MS", .name = "Dense Smoke", .haz = 41},
    {.abrev = "ZF", .name = "Freezing Fog", .haz = 42},
    {.abrev = "ZR", .name = "Freezing Rain", .haz = 43},
    {.abrev = "ZY", .name = "Heavy Freezing Spray", .haz = 44},
    {.abrev = "FR", .name = "Frost", .haz = 45},
    {.abrev = "HT", .name = "Heat", .haz = 46},
    {.abrev = "LB", .name = "Lake Effect Snow and Blowing Snow", .haz = 47},
    {.abrev = "LW", .name = "Lake Wind", .haz = 48},
    {.abrev = "LO", .name = "Low Water", .haz = 49},
    {.abrev = "SC", .name = "Small Craft", .haz = 50},
    {.abrev = "SW", .name = "Small Craft for Hazardous Seas", .haz = 51},
    {.abrev = "RB", .name = "Small Craft for Rough Bar", .haz = 52},
    {.abrev = "SI", .name = "Small Craft for Winds", .haz = 53},
    {.abrev = "SN", .name = "Snow", .haz = 54},
    {.abrev = "SB", .name = "Snow and Blowing Snow", .haz = 55},
    {.abrev = "WI", .name = "Wind", .haz = 56},
    {.abrev = "WW", .name = "Winter Weather", .haz = 57},
    {.abrev = "MA", .name = "Special Marine", .haz = 58},
    {.abrev = "EW", .name = "Excessive Wind", .haz = 59},
    {.abrev = "BH", .name = "Beach Hazard", .haz = 62},
    {.abrev = "RP", .name = "Rip Current", .haz = 63},
};

struct SwappedHazCodeCase {
  std::string_view abrev;
  uChar haz;
};

constexpr SwappedHazCodeCase kSwappedHazCodes[] = {
    {.abrev = "FL", .haz = kHazFl},
    {.abrev = "SS", .haz = kHazSs},
};

consteval std::array<std::string_view, 64> MakeAllHazardAbrevs() {
  std::array<std::string_view, 64> abrevs{};
  size_t idx = 0;
  for (const HazCodeCase& hc : kNonSwappedHazCodes) {
    abrevs[idx++] = hc.abrev;
  }
  for (const SwappedHazCodeCase& hc : kSwappedHazCodes) {
    abrevs[idx++] = hc.abrev;
  }
  return abrevs;
}

constexpr std::array<std::string_view, 64> kAllHazardAbrevs =
    MakeAllHazardAbrevs();

struct SigCase {
  std::string_view code;
  uChar sig;
  std::string_view word;
};

constexpr SigCase kSigCases[] = {
    {.code = "A", .sig = kSigA, .word = "Watch"},
    {.code = "S", .sig = kSigS, .word = "Statement"},
    {.code = "Y", .sig = kSigY, .word = "Advisory"},
    {.code = "W", .sig = kSigW, .word = "Warning"},
};

struct RankCase {
  std::string_view code;
  int r1;
  int r2;
  int r3;
  int r4;
};

// Complete table of all 109 active (haz, sig) pairs across HazardRank1..4.
constexpr RankCase kRankCases[] = {
    {.code = "HF.W", .r1 = 15, .r2 = 15, .r3 = 15, .r4 = 15},
    {.code = "HI.W", .r1 = 16, .r2 = 16, .r3 = 16, .r4 = 16},
    {.code = "HU.W", .r1 = 17, .r2 = 17, .r3 = 17, .r4 = 18},
    {.code = "TY.W", .r1 = 20, .r2 = 19, .r3 = 19, .r4 = 20},
    {.code = "BZ.W", .r1 = 23, .r2 = 23, .r3 = 23, .r4 = 24},
    {.code = "IS.W", .r1 = 24, .r2 = 24, .r3 = 24, .r4 = 25},
    {.code = "TI.W", .r1 = 25, .r2 = 25, .r3 = 25, .r4 = 26},
    {.code = "HS.W", .r1 = 26, .r2 = 26, .r3 = 26, .r4 = 27},
    {.code = "WS.W", .r1 = 27, .r2 = 27, .r3 = 27, .r4 = 28},
    {.code = "HW.W", .r1 = 28, .r2 = 28, .r3 = 28, .r4 = 29},
    {.code = "TR.W", .r1 = 29, .r2 = 29, .r3 = 29, .r4 = 30},
    {.code = "SR.W", .r1 = 31, .r2 = 31, .r3 = 31, .r4 = 32},
    {.code = "CF.W", .r1 = 36, .r2 = 36, .r3 = 37, .r4 = 37},
    {.code = "LS.W", .r1 = 37, .r2 = 37, .r3 = 38, .r4 = 38},
    {.code = "SU.W", .r1 = 40, .r2 = 40, .r3 = 41, .r4 = 41},
    {.code = "IP.W", .r1 = 41, .r2 = 41, .r3 = 42, .r4 = 42},
    {.code = "LE.W", .r1 = 42, .r2 = 42, .r3 = 43, .r4 = 43},
    {.code = "EH.W", .r1 = 43, .r2 = 43, .r3 = 44, .r4 = 44},
    {.code = "DS.W", .r1 = 44, .r2 = 44, .r3 = 45, .r4 = 45},
    {.code = "TO.A", .r1 = 46, .r2 = 45, .r3 = 46, .r4 = 46},
    {.code = "SV.A", .r1 = 48, .r2 = 47, .r3 = 48, .r4 = 48},
    {.code = "FF.A", .r1 = 49, .r2 = 49, .r3 = 50, .r4 = 50},
    {.code = "GL.W", .r1 = 53, .r2 = 53, .r3 = 54, .r4 = 54},
    {.code = "WC.W", .r1 = 57, .r2 = 57, .r3 = 58, .r4 = 58},
    {.code = "EC.W", .r1 = 58, .r2 = 58, .r3 = 59, .r4 = 59},
    {.code = "HZ.W", .r1 = 59, .r2 = 59, .r3 = 60, .r4 = 60},
    {.code = "FZ.W", .r1 = 60, .r2 = 60, .r3 = 61, .r4 = 61},
    {.code = "FW.W", .r1 = 61, .r2 = 61, .r3 = 62, .r4 = 62},
    {.code = "HU.A", .r1 = 62, .r2 = 62, .r3 = 63, .r4 = 64},
    {.code = "TY.A", .r1 = 64, .r2 = 64, .r3 = 65, .r4 = 66},
    {.code = "SB.Y", .r1 = 68, .r2 = 68, .r3 = 69, .r4 = 70},
    {.code = "ZR.Y", .r1 = 69, .r2 = 69, .r3 = 70, .r4 = 71},
    {.code = "IP.Y", .r1 = 71, .r2 = 71, .r3 = 72, .r4 = 73},
    {.code = "WW.Y", .r1 = 72, .r2 = 72, .r3 = 73, .r4 = 74},
    {.code = "LB.Y", .r1 = 73, .r2 = 73, .r3 = 74, .r4 = 75},
    {.code = "LE.Y", .r1 = 74, .r2 = 74, .r3 = 75, .r4 = 76},
    {.code = "WC.Y", .r1 = 75, .r2 = 75, .r3 = 76, .r4 = 77},
    {.code = "HT.Y", .r1 = 76, .r2 = 76, .r3 = 77, .r4 = 78},
    {.code = "LS.Y", .r1 = 82, .r2 = 83, .r3 = 84, .r4 = 85},
    {.code = "CF.Y", .r1 = 83, .r2 = 84, .r3 = 85, .r4 = 86},
    {.code = "SU.Y", .r1 = 85, .r2 = 85, .r3 = 86, .r4 = 87},
    {.code = "BS.Y", .r1 = 86, .r2 = 86, .r3 = 87, .r4 = 88},
    {.code = "SN.Y", .r1 = 87, .r2 = 87, .r3 = 88, .r4 = 89},
    {.code = "UP.W", .r1 = 88, .r2 = 88, .r3 = 89, .r4 = 90},
    {.code = "SM.Y", .r1 = 89, .r2 = 89, .r3 = 90, .r4 = 91},
    {.code = "SW.Y", .r1 = 90, .r2 = 91, .r3 = 92, .r4 = 93},
    {.code = "RB.Y", .r1 = 91, .r2 = 92, .r3 = 93, .r4 = 94},
    {.code = "SI.Y", .r1 = 92, .r2 = 93, .r3 = 94, .r4 = 95},
    {.code = "SC.Y", .r1 = 93, .r2 = 94, .r3 = 95, .r4 = 96},
    {.code = "BW.Y", .r1 = 94, .r2 = 95, .r3 = 96, .r4 = 97},
    {.code = "SE.W", .r1 = 95, .r2 = 96, .r3 = 97, .r4 = 98},
    {.code = "FG.Y", .r1 = 96, .r2 = 97, .r3 = 98, .r4 = 99},
    {.code = "LW.Y", .r1 = 97, .r2 = 99, .r3 = 100, .r4 = 101},
    {.code = "WI.Y", .r1 = 98, .r2 = 100, .r3 = 101, .r4 = 102},
    {.code = "DU.Y", .r1 = 99, .r2 = 101, .r3 = 102, .r4 = 103},
    {.code = "FR.Y", .r1 = 100, .r2 = 102, .r3 = 103, .r4 = 104},
    {.code = "AF.Y", .r1 = 101, .r2 = 103, .r3 = 104, .r4 = 105},
    {.code = "ZF.Y", .r1 = 102, .r2 = 105, .r3 = 106, .r4 = 107},
    {.code = "UP.Y", .r1 = 103, .r2 = 106, .r3 = 107, .r4 = 108},
    {.code = "AS.Y", .r1 = 104, .r2 = 109, .r3 = 110, .r4 = 109},
    {.code = "LO.Y", .r1 = 105, .r2 = 110, .r3 = 111, .r4 = 110},
    {.code = "BZ.A", .r1 = 108, .r2 = 113, .r3 = 114, .r4 = 113},
    {.code = "TI.A", .r1 = 109, .r2 = 114, .r3 = 115, .r4 = 116},
    {.code = "TR.A", .r1 = 110, .r2 = 117, .r3 = 118, .r4 = 119},
    {.code = "HI.A", .r1 = 112, .r2 = 116, .r3 = 117, .r4 = 118},
    {.code = "WS.A", .r1 = 113, .r2 = 121, .r3 = 122, .r4 = 123},
    {.code = "CF.A", .r1 = 114, .r2 = 124, .r3 = 125, .r4 = 126},
    {.code = "LS.A", .r1 = 115, .r2 = 125, .r3 = 126, .r4 = 127},
    {.code = "FA.A", .r1 = 117, .r2 = 127, .r3 = 128, .r4 = 128},
    {.code = "HW.A", .r1 = 118, .r2 = 128, .r3 = 129, .r4 = 129},
    {.code = "EH.A", .r1 = 119, .r2 = 129, .r3 = 130, .r4 = 130},
    {.code = "EC.A", .r1 = 120, .r2 = 130, .r3 = 131, .r4 = 131},
    {.code = "WC.A", .r1 = 121, .r2 = 131, .r3 = 132, .r4 = 132},
    {.code = "LE.A", .r1 = 122, .r2 = 132, .r3 = 133, .r4 = 133},
    {.code = "FZ.A", .r1 = 123, .r2 = 134, .r3 = 135, .r4 = 135},
    {.code = "FW.A", .r1 = 124, .r2 = 135, .r3 = 136, .r4 = 136},
    {.code = "TS.W", .r1 = 0, .r2 = 1, .r3 = 1, .r4 = 1},
    {.code = "TS.A", .r1 = 0, .r2 = 32, .r3 = 32, .r4 = 33},
    {.code = "MS.Y", .r1 = 0, .r2 = 90, .r3 = 91, .r4 = 92},
    {.code = "MF.Y", .r1 = 0, .r2 = 98, .r3 = 99, .r4 = 100},
    {.code = "MH.Y", .r1 = 0, .r2 = 104, .r3 = 105, .r4 = 106},
    {.code = "ZY.Y", .r1 = 0, .r2 = 107, .r3 = 108, .r4 = 0},
    {.code = "HF.A", .r1 = 0, .r2 = 115, .r3 = 116, .r4 = 117},
    {.code = "SR.A", .r1 = 0, .r2 = 119, .r3 = 120, .r4 = 121},
    {.code = "GL.A", .r1 = 0, .r2 = 120, .r3 = 121, .r4 = 122},
    {.code = "SE.A", .r1 = 0, .r2 = 122, .r3 = 123, .r4 = 124},
    {.code = "UP.A", .r1 = 0, .r2 = 123, .r3 = 124, .r4 = 125},
    {.code = "HZ.A", .r1 = 0, .r2 = 133, .r3 = 134, .r4 = 134},
    {.code = "CF.S", .r1 = 0, .r2 = 139, .r3 = 140, .r4 = 140},
    {.code = "AF.W", .r1 = 0, .r2 = 0, .r3 = 36, .r4 = 36},
    {.code = "TO.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 2},
    {.code = "EW.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 3},
    {.code = "SV.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 4},
    {.code = "FF.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 5},
    {.code = "SS.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 17},
    {.code = "MA.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 22},
    {.code = "FA.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 39},
    {.code = "FL.W", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 40},
    {.code = "TS.Y", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 57},
    {.code = "SS.A", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 63},
    {.code = "HU.S", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 68},
    {.code = "TY.S", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 69},
    {.code = "FA.Y", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 79},
    {.code = "FL.Y", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 83},
    {.code = "RP.S", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 114},
    {.code = "BH.S", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 115},
    {.code = "LS.S", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 141},
    {.code = "MA.S", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 142},
    {.code = "TR.S", .r1 = 0, .r2 = 0, .r3 = 0, .r4 = 147},
};

static_assert(std::size(kNonSwappedHazCodes) == 62);
static_assert(std::size(kSwappedHazCodes) == 2);
static_assert(std::size(kSigCases) == 4);
static_assert(std::size(kRankCases) == 109);

TEST(HazardTest, ParseLiteralNoneAndIdempotentFreeHazardString) {
  for (int simple_ver : {0, 1, 2, 3, 4, 5}) {
    SCOPED_TRACE(simple_ver);
    HazardStringType haz{};
    absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
    // Seed non-default fields so ParseHazardString must actively reset them
    // (including SimpleCode on out-of-range simple_ver == 0 and 5).
    haz.numValid = 5;
    haz.SimpleCode = 999;
    for (int i = 0; i < NUM_HAZARD_WORD; ++i) {
      haz.haz[i] = 1;
      haz.sig[i] = kSigW;
    }
    std::string input = "<None>";

    ParseHazardString(&haz, input.data(), simple_ver);

    EXPECT_EQ("<None>", input);
    ASSERT_EQ(1, haz.numValid);
    EXPECT_EQ(kHazNone, haz.haz[0]);
    EXPECT_EQ(kSigNone, haz.sig[0]);
    ASSERT_NE(nullptr, haz.english[0]);
    EXPECT_STREQ("<None>", haz.english[0]);
    EXPECT_EQ(0, haz.SimpleCode);
    for (int i = 1; i < NUM_HAZARD_WORD; ++i) {
      EXPECT_EQ(kHazNone, haz.haz[i]);
      EXPECT_EQ(kSigNone, haz.sig[i]);
      EXPECT_EQ(nullptr, haz.english[i]);
    }
  }

  // Exercise FreeHazardString after parsing a five-hazard input so all five
  // slots and SimpleCode reset from a populated state, and verify idempotence.
  HazardStringType full_haz{};
  absl::Cleanup free_full_haz = [&full_haz] { FreeHazardString(&full_haz); };
  std::string five_input = "FA.A^CF.Y^EH.A^EC.A^FW.W";

  ParseHazardString(&full_haz, five_input.data(), 4);

  ASSERT_EQ(5, full_haz.numValid);
  EXPECT_EQ(62, full_haz.SimpleCode);
  for (int i = 0; i < NUM_HAZARD_WORD; ++i) {
    EXPECT_NE(kHazNone, full_haz.haz[i]);
    EXPECT_NE(kSigNone, full_haz.sig[i]);
    EXPECT_NE(nullptr, full_haz.english[i]);
  }

  for (int pass = 0; pass < 2; ++pass) {
    SCOPED_TRACE(pass);
    FreeHazardString(&full_haz);
    EXPECT_EQ(0, full_haz.numValid);
    EXPECT_EQ(0, full_haz.SimpleCode);
    for (int i = 0; i < NUM_HAZARD_WORD; ++i) {
      EXPECT_EQ(kHazNone, full_haz.haz[i]);
      EXPECT_EQ(kSigNone, full_haz.sig[i]);
      EXPECT_EQ(nullptr, full_haz.english[i]);
    }
  }
}

TEST(HazardTest, AllHazardCodesAndSignificances) {
  for (const HazCodeCase& hc : kNonSwappedHazCodes) {
    for (const SigCase& sc : kSigCases) {
      const std::string original =
          std::string(hc.abrev) + "." + std::string(sc.code);
      SCOPED_TRACE(original);
      HazardStringType haz{};
      absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
      std::string input = original;

      ParseHazardString(&haz, input.data(), 4);

      EXPECT_EQ(original, input);
      ASSERT_EQ(1, haz.numValid);
      EXPECT_EQ(hc.haz, haz.haz[0]);
      EXPECT_EQ(sc.sig, haz.sig[0]);
      ASSERT_NE(nullptr, haz.english[0]);
      const std::string expected_english =
          std::string(hc.name) + " " + std::string(sc.word);
      EXPECT_STREQ(expected_english.c_str(), haz.english[0]);
    }
  }

  // "None.<sig>" matches HazCode[64] ("None", HAZ_NONE) and emits "<None>".
  for (const SigCase& sc : kSigCases) {
    HazardStringType haz{};
    absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
    std::string input = "None." + std::string(sc.code);

    ParseHazardString(&haz, input.data(), 1);

    ASSERT_EQ(1, haz.numValid);
    EXPECT_EQ(kHazNone, haz.haz[0]);
    EXPECT_EQ(sc.sig, haz.sig[0]);
    ASSERT_NE(nullptr, haz.english[0]);
    EXPECT_STREQ("<None>", haz.english[0]);
    EXPECT_EQ(0, haz.SimpleCode);
  }

  // "FL" (HAZ_FL == 61) and "SS" (HAZ_SS == 60): verify parsed hazard ID and
  // significance across all four significance codes without cementing the
  // upstream HazCode[60/61] English name swap in Hazard2English.
  for (const SwappedHazCodeCase& hc : kSwappedHazCodes) {
    for (const SigCase& sc : kSigCases) {
      const std::string original =
          std::string(hc.abrev) + "." + std::string(sc.code);
      SCOPED_TRACE(original);
      HazardStringType haz{};
      absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
      std::string input = original;

      ParseHazardString(&haz, input.data(), 4);

      EXPECT_EQ(original, input);
      ASSERT_EQ(1, haz.numValid);
      EXPECT_EQ(hc.haz, haz.haz[0]);
      EXPECT_EQ(sc.sig, haz.sig[0]);
      EXPECT_NE(nullptr, haz.english[0]);
    }
  }
}

TEST(HazardTest, SimpleCodeRankTablesVersions1To4) {
  int ranked_count = 0;
  int unranked_count = 0;

  for (std::string_view abrev : kAllHazardAbrevs) {
    for (const SigCase& sc : kSigCases) {
      const std::string code = std::string(abrev) + "." + std::string(sc.code);
      SCOPED_TRACE(code);
      const auto it =
          std::find_if(std::begin(kRankCases), std::end(kRankCases),
                       [&code](const RankCase& rc) { return rc.code == code; });

      std::array<int, 6> expected_by_ver = {0, 0, 0, 0, 0, 0};
      if (it != std::end(kRankCases)) {
        ++ranked_count;
        expected_by_ver = {0, it->r1, it->r2, it->r3, it->r4, 0};
      } else {
        ++unranked_count;
      }

      for (int simple_ver = 0; simple_ver <= 5; ++simple_ver) {
        HazardStringType haz{};
        absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
        haz.SimpleCode = 999;
        std::string input = code;

        ParseHazardString(&haz, input.data(), simple_ver);

        EXPECT_EQ(code, input);
        ASSERT_EQ(1, haz.numValid);
        EXPECT_EQ(expected_by_ver[simple_ver], haz.SimpleCode)
            << "simple_ver=" << simple_ver;
      }
    }
  }

  EXPECT_EQ(109, ranked_count);
  EXPECT_EQ(147, unranked_count);
}

TEST(HazardTest, MultiHazardPriorityAndMaxFiveWordsTruncation) {
  // Minimum rank across valid words wins regardless of token order, and
  // suffixes after the significance character (e.g. ":2") are ignored.
  {
    HazardStringType haz{};
    absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
    constexpr std::string_view kOriginal = "CF.S^FW.W:2^BZ.W:1";
    std::string input(kOriginal);

    ParseHazardString(&haz, input.data(), 2);

    EXPECT_EQ(kOriginal, input);
    ASSERT_EQ(3, haz.numValid);
    EXPECT_STREQ("Coastal Flood Statement", haz.english[0]);
    EXPECT_STREQ("Fire Weather Warning", haz.english[1]);
    EXPECT_STREQ("Blizzard Warning", haz.english[2]);
    // Ranks in v2: CF.S=139, FW.W=61, BZ.W=23 -> min is 23.
    EXPECT_EQ(23, haz.SimpleCode);
  }

  // More than 5 hazards: only the first 5 words are retained; the 6th and 7th
  // words ("TS.W^TO.W", which would have rank 1 and 2 in v4) are ignored.
  {
    HazardStringType haz{};
    absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
    constexpr std::string_view kOriginal = "FA.A^CF.Y^EH.A^EC.A^FW.A^TS.W^TO.W";
    std::string input(kOriginal);

    ParseHazardString(&haz, input.data(), 4);

    EXPECT_EQ(kOriginal, input);
    ASSERT_EQ(5, haz.numValid);
    EXPECT_STREQ("Areal Flood Watch", haz.english[0]);
    EXPECT_STREQ("Coastal Flood Advisory", haz.english[1]);
    EXPECT_STREQ("Excessive Heat Watch", haz.english[2]);
    EXPECT_STREQ("Extreme Cold Watch", haz.english[3]);
    EXPECT_STREQ("Fire Weather Watch", haz.english[4]);
    // Ranks in v4 among first 5 words: FA.A=128, CF.Y=86, EH.A=130, EC.A=131,
    // FW.A=136 -> min is 86 (TS.W=1 and TO.W=2 were truncated at word==5).
    EXPECT_EQ(86, haz.SimpleCode);
  }
}

TEST(HazardTest, MalformedTokensSkippedAndAllInvalidFallback) {
  // Mix of malformed tokens (missing '.', unknown hazard code, invalid or
  // missing significance) and valid tokens: malformed tokens are skipped and
  // in-place delimiters ('.' and '^') are restored in the caller buffer.
  {
    HazardStringType haz{};
    absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
    constexpr std::string_view kOriginal = "NoDot^XX.W^BZ.X^BZ.^CF.W^EndNoDot";
    std::string input(kOriginal);

    ParseHazardString(&haz, input.data(), 3);

    EXPECT_EQ(kOriginal, input);
    ASSERT_EQ(1, haz.numValid);
    EXPECT_EQ(2, haz.haz[0]);
    EXPECT_EQ(kSigW, haz.sig[0]);
    EXPECT_STREQ("Coastal Flood Warning", haz.english[0]);
    EXPECT_EQ(37, haz.SimpleCode);
  }

  // Trailing unknown hazard code and trailing invalid significance (exercises
  // the f_continue == 0 branches when '.' is present at the end of input).
  for (std::string_view raw : {"NoDot^XX.W", "XX.W^BZ.Z", "RecHiPos", ""}) {
    SCOPED_TRACE(raw);
    for (int simple_ver : {0, 1, 2, 3, 4, 5}) {
      SCOPED_TRACE(simple_ver);
      HazardStringType haz{};
      absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
      std::string input(raw);

      ParseHazardString(&haz, input.data(), simple_ver);

      EXPECT_EQ(raw, input);
      ASSERT_EQ(1, haz.numValid);
      EXPECT_EQ(kHazNone, haz.haz[0]);
      EXPECT_EQ(kSigNone, haz.sig[0]);
      ASSERT_NE(nullptr, haz.english[0]);
      EXPECT_STREQ(input.c_str(), haz.english[0]);
      EXPECT_EQ(0, haz.SimpleCode);
    }
  }
}

TEST(HazardTest, PrintHazardStringFormatsStdout) {
  HazardStringType haz{};
  absl::Cleanup free_haz = [&haz] { FreeHazardString(&haz); };
  std::string input = "BZ.W^CF.Y";
  ParseHazardString(&haz, input.data(), 4);

  testing::internal::CaptureStdout();
  PrintHazardString(&haz);
  const std::string output = testing::internal::GetCapturedStdout();

  EXPECT_EQ(
      "numValid 2\n"
      "Haz=1, Sig=3 ::HazName=Blizzard ::SimpleHazCode=24 "
      "::English=Blizzard Warning\n"
      "Haz=2, Sig=2 ::HazName=Coastal Flood ::SimpleHazCode=24 "
      "::English=Coastal Flood Advisory\n\n",
      output);
}

}  // namespace
}  // namespace autotest2
