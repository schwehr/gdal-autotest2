// Copyright 2017 Google Inc. All Rights Reserved.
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
// Tests degrib clock.c.
// Note: Legacy Clock_ScanDate* helpers under #if 0 are compiled out.
//
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/clock.c
//
// See also:
//   https://www.weather.gov/mdl/degrib_home
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include "third_party/gdal/frmts/grib/degrib/degrib/clock.h"

#include <cstring>
#include <limits>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"

namespace autotest2 {
namespace {

constexpr double kSecPerDay = 86400.0;

// Proleptic Gregorian days relative to 1970-01-01 (Howard Hinnant's algorithm).
constexpr sInt4 DaysFromCivil(sInt4 y, int m, int d) {
  y -= m <= 2 ? 1 : 0;
  const sInt4 era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy =
      static_cast<unsigned>((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<sInt4>(doe) - 719468;
}

constexpr double MakeUtcSeconds(sInt4 y, int m, int d, int h = 0, int min = 0,
                                double sec = 0.0) {
  return static_cast<double>(DaysFromCivil(y, m, d)) * kSecPerDay + h * 3600.0 +
         min * 60.0 + sec;
}

TEST(DegribClockTest, Epoch2YearDay) {
  int day = -1;
  sInt4 year = -1;
  Clock_Epoch2YearDay(0, &day, &year);
  EXPECT_EQ(0, day);
  EXPECT_EQ(1970, year);

  Clock_Epoch2YearDay(150000, &day, &year);
  EXPECT_EQ(251, day);
  EXPECT_EQ(2380, year);

  Clock_Epoch2YearDay(-150000, &day, &year);
  EXPECT_EQ(115, day);
  EXPECT_EQ(1559, year);
}

TEST(DegribClockTest, MonthNum) {
  // 2016 was a leap year
  EXPECT_EQ(2, Clock_MonthNum(59, 2016));
  EXPECT_EQ(3, Clock_MonthNum(60, 2016));
  EXPECT_EQ(2, Clock_MonthNum(58, 2017));
  EXPECT_EQ(3, Clock_MonthNum(59, 2017));

  // Special case day.
  EXPECT_EQ(8, Clock_MonthNum (242, 1970));
}

TEST(DegribClockTest, NumDay) {
  // Days of the month
  EXPECT_EQ(29, Clock_NumDay (2, 28, 2016, 0));
  EXPECT_EQ(28, Clock_NumDay (2, 28, 2017, 0));

  // Day of the year.
  EXPECT_EQ(60, Clock_NumDay (3, 1, 2016, 1));
  EXPECT_EQ(59, Clock_NumDay (3, 1, 2017, 1));
}

TEST(DegribClockTest, GetTimeZone) {
  // Returns the process-local timezone offset; exact value depends on TZ.
  EXPECT_LT(-24, Clock_GetTimeZone());
  EXPECT_GT(24, Clock_GetTimeZone());
}

TEST(DegribClockTest, IsDaylightSaving) {
  EXPECT_FALSE(Clock_IsDaylightSaving2(0, 0));
}

TEST(DegribClockTest, PrintDate) {
  sInt4 year = -1;
  int month = -1;
  int day = -1;
  int hour = -1;
  int min = -1;
  double sec = -1.0;
  Clock_PrintDate(0.0, &year, &month, &day, &hour, &min, &sec);
  EXPECT_EQ(1970, year);
  EXPECT_EQ(1, month);
  EXPECT_EQ(1, day);
  EXPECT_EQ(0, hour);
  EXPECT_EQ(0, min);
  EXPECT_EQ(0, sec);

  Clock_PrintDate(1.0e9, &year, &month, &day, &hour, &min, &sec);
  EXPECT_EQ(2001, year);
  EXPECT_EQ(9, month);
  EXPECT_EQ(9, day);
  EXPECT_EQ(1, hour);
  EXPECT_EQ(46, min);
  EXPECT_EQ(40, sec);
}

TEST(DegribClockTest, Print) {
  constexpr int kBufSize = 1000;
  char buffer[kBufSize] = {};
  char format[] = "%Y%m%d%H%M";
  Clock_Print(buffer, kBufSize, 1.0e9, format, 0);
  EXPECT_THAT(buffer, testing::StartsWith("200109"));
  Clock_Print(buffer, kBufSize, 1.0e9, format, 1);
  EXPECT_THAT(buffer, testing::StartsWith("200109"));
}

TEST(DegribClockTest, Print2) {
  constexpr int kBufSize = 1000;
  char buffer[kBufSize] = {};
  char format[] = "%Y%m%d%H%M";
  Clock_Print2(buffer, kBufSize, 1.0e9, format, 0, 0);
  EXPECT_STREQ("200109090146", buffer);
  Clock_Print2(buffer, kBufSize, 1.0e9, format, 0, 1);
  EXPECT_STREQ("200109090246", buffer);
}

TEST(DegribClockTest, Clicks) {
  double a = Clock_Clicks();
  EXPECT_LT(0.0, a);
  double b = Clock_Clicks();
  EXPECT_LE(a, b);
}

TEST(DegribClockTest, Epoch2YearDayAllBranches) {
  int day = -1;
  sInt4 year = -1;

  // 1970 has 365 days, 1971 has 365 days; totDay = 365 triggers !leap exact
  // year boundary.
  Clock_Epoch2YearDay(365, &day, &year);
  EXPECT_EQ(1971, year);
  EXPECT_EQ(0, day);

  // Reach 1972 (leap) at totDay = 730, then test +1096, +731, +366 jumps.
  Clock_Epoch2YearDay(730 + 1096 + 10, &day, &year);
  EXPECT_EQ(1975, year);
  EXPECT_EQ(10, day);

  Clock_Epoch2YearDay(730 + 731 + 5, &day, &year);
  EXPECT_EQ(1974, year);
  EXPECT_EQ(5, day);

  Clock_Epoch2YearDay(730 + 366 + 2, &day, &year);
  EXPECT_EQ(1973, year);
  EXPECT_EQ(2, day);

  // Negative jumps into 1968 leap year (-365 reaches 1969-01-01):
  // -1096 from 1969-01-01 jumps -2 years; -731 jumps -1 year.
  Clock_Epoch2YearDay(-365 - 1096 - 10, &day, &year);
  EXPECT_EQ(1965, year);
  EXPECT_EQ(355, day);

  Clock_Epoch2YearDay(-365 - 731 - 5, &day, &year);
  EXPECT_EQ(1966, year);
  EXPECT_EQ(360, day);

  // Negative residual in leap year (1968-12-31 is totDay = -366).
  Clock_Epoch2YearDay(-366, &day, &year);
  EXPECT_EQ(1968, year);
  EXPECT_EQ(365, day);
}

TEST(DegribClockTest, NumDayAllMonths) {
  // Month 1 (Jan) -> 31; 30-day months: Apr(4), Jun(6), Sep(9), Nov(11);
  // 31-day months: Mar(3), May(5), Jul(7), Aug(8), Oct(10), Dec(12).
  EXPECT_EQ(31, Clock_NumDay(1, 1, 2023, 0));
  EXPECT_EQ(28, Clock_NumDay(2, 1, 2023, 0));
  EXPECT_EQ(29, Clock_NumDay(2, 1, 2024, 0));
  EXPECT_EQ(31, Clock_NumDay(3, 1, 2023, 0));
  EXPECT_EQ(30, Clock_NumDay(4, 1, 2023, 0));
  EXPECT_EQ(31, Clock_NumDay(5, 1, 2023, 0));
  EXPECT_EQ(30, Clock_NumDay(6, 1, 2023, 0));
  EXPECT_EQ(31, Clock_NumDay(7, 1, 2023, 0));
  EXPECT_EQ(31, Clock_NumDay(8, 1, 2023, 0));
  EXPECT_EQ(30, Clock_NumDay(9, 1, 2023, 0));
  EXPECT_EQ(31, Clock_NumDay(10, 1, 2023, 0));
  EXPECT_EQ(30, Clock_NumDay(11, 1, 2023, 0));
  EXPECT_EQ(31, Clock_NumDay(12, 1, 2023, 0));
}

TEST(DegribClockTest, DaylightSavingPreAndPost2007) {
  // Post-2007 regular year (2007 started Mon): July is DST, Jan is not.
  EXPECT_EQ(1, Clock_IsDaylightSaving2(MakeUtcSeconds(2007, 7, 1, 12), 0));
  EXPECT_EQ(0, Clock_IsDaylightSaving2(MakeUtcSeconds(2007, 1, 15, 12), 0));

  // Post-2007 leap year starting Thu (2032): shifted DST bounds.
  EXPECT_EQ(0, Clock_IsDaylightSaving2(MakeUtcSeconds(2032, 3, 10, 12), 0));
  EXPECT_EQ(1, Clock_IsDaylightSaving2(MakeUtcSeconds(2032, 3, 20, 12), 0));
  EXPECT_EQ(1, Clock_IsDaylightSaving2(MakeUtcSeconds(2032, 11, 1, 12), 0));
  EXPECT_EQ(0, Clock_IsDaylightSaving2(MakeUtcSeconds(2032, 11, 10, 12), 0));

  // Pre-2007 leap year starting Mon (1996): start shifted by 1 week to 4/7.
  EXPECT_EQ(0, Clock_IsDaylightSaving2(MakeUtcSeconds(1996, 4, 2, 12), 0));
  EXPECT_EQ(1, Clock_IsDaylightSaving2(MakeUtcSeconds(1996, 4, 10, 12), 0));

  // Pre-2007 leap year starting Thu (2004): end shifted by 1 week to 10/31.
  EXPECT_EQ(1, Clock_IsDaylightSaving2(MakeUtcSeconds(2004, 10, 26, 12), 0));
  EXPECT_EQ(0, Clock_IsDaylightSaving2(MakeUtcSeconds(2004, 11, 1, 12), 0));
}

TEST(DegribClockTest, PrintFormatSpecifiersAndHolidays) {
  constexpr int kBufSize = 256;
  char buf[kBufSize] = {};

  // Test basic specifiers including %E, %G, %S, %f, %n, %t, %y, %I, %p,
  // %B, %A, %b, %h, %a, %w, %j, %e, %D, %T, %r, %R, and unknown %q.
  const double morning_midnight = MakeUtcSeconds(2024, 3, 5, 0, 7, 9.25);
  Clock_Print(
      buf, kBufSize, morning_midnight,
      "%E|%G|%S|%f|%n|%t|%y|%I|%p|%B|%A|%b|%h|%a|%w|%j|%e|%D|%T|%r|%R|%q", 0);
  EXPECT_STREQ(
      " 3| 0|09|09.25|\n|\t|24|12|AM|March|Tuesday|Mar|Mar|Tue|2|065|5|03/05/"
      "2024|00:07:09|12:07:09 AM|00:07|unknown q",
      buf);

  // Note: Clock_Print checks `format[i] == '%'` before checking `f_perc`, so
  // "%%" keeps f_perc=1 and consumes the following character as an unknown
  // format specifier (making Clock_FormatParse case '%' unreachable).
  Clock_Print(buf, kBufSize, morning_midnight, "%%x", 0);
  EXPECT_STREQ("unknown x", buf);

  // PM hour and non-midnight 12-hour (%I != 0, %p == PM).
  const double afternoon = MakeUtcSeconds(2024, 7, 15, 14, 5, 3);
  Clock_Print(buf, kBufSize, afternoon, "%I %p %G", 0);
  EXPECT_STREQ("02 PM 14", buf);

  // Week-of-year %W and %U edge cases (day < i vs day >= i).
  // 2023-01-01 is Sunday (monthStartDOW = 0): %W yields "00".
  Clock_Print(buf, kBufSize, MakeUtcSeconds(2023, 1, 1, 12), "%W %U", 0);
  EXPECT_STREQ("00 01", buf);
  // 1969-01-01 (pre-1970 negative totDay): hits %U day < i and %W >= i.
  Clock_Print(buf, kBufSize, MakeUtcSeconds(1969, 1, 1, 12), "%W %U", 0);
  EXPECT_STREQ("00 00", buf);
  // Later in year: both >= i.
  Clock_Print(buf, kBufSize, MakeUtcSeconds(2023, 1, 10, 12), "%W %U", 0);
  EXPECT_STREQ("02 02", buf);

  // Federal holidays via %v covering every branch of ThirdMonday, Memorialday,
  // Laborday, Columbusday, Thanksgivingday, Clock_Holiday, and monthStartDOW<0.
  struct HolidayCase {
    sInt4 year;
    int month;
    int day;
    const char* expected;
  };
  constexpr HolidayCase kHolidayCases[] = {
      {2024, 1, 1, "New Years Day"},               // DOM % 7 == 1
      {2023, 1, 16, "Martin Luther King Jr Day"},  // Jan StartDOW 0
      {2024, 1, 15, "Martin Luther King Jr Day"},  // Jan StartDOW 1
      {2023, 2, 20, "Presidents Day"},             // Feb StartDOW 3 (>1)
      {2022, 5, 30, "Memorial Day"},               // May StartDOW 0
      {2021, 5, 31, "Memorial Day"},               // May StartDOW 6
      {2023, 5, 29, "Memorial Day"},               // May StartDOW 1 (else)
      {2024, 7, 4, "Independence Day"},
      {2024, 9, 2, "Labor Day"},       // Sep StartDOW 0
      {2025, 9, 1, "Labor Day"},       // Sep StartDOW 1
      {2023, 9, 4, "Labor Day"},       // Sep StartDOW 5 (else)
      {2023, 10, 9, "Columbus Day"},   // Oct StartDOW 0
      {2024, 10, 14, "Columbus Day"},  // Oct StartDOW 2
      {2024, 11, 11, "Veterans Day"},
      {2023, 11, 23, "Thanksgiving Day"},  // Nov StartDOW 3 (0..4)
      {2024, 11, 28, "Thanksgiving Day"},  // Nov StartDOW 5
      {2025, 11, 27, "Thanksgiving Day"},  // Nov StartDOW 6
      {2024, 12, 25, "Christmas Day"},
      // Non-holiday checks (also covers monthStartDOW < 0 on 2023-09-03 Sun):
      {2024, 1, 2, "Tuesday"},
      {2023, 2, 2, "Thursday"},
      {2023, 5, 2, "Tuesday"},
      {2024, 7, 2, "Tuesday"},
      {2023, 9, 3, "Sunday"},
      {2024, 10, 2, "Wednesday"},
      {2024, 11, 2, "Saturday"},
      {2024, 12, 2, "Monday"},
      {2024, 3, 15, "Friday"},
  };
  for (const auto& hc : kHolidayCases) {
    Clock_Print(buf, kBufSize, MakeUtcSeconds(hc.year, hc.month, hc.day, 12),
                "%v", 0);
    EXPECT_STREQ(hc.expected, buf);
  }

  // Literal truncation and format-level truncation in Clock_Print &
  // Clock_Print2 (`n` excludes the terminating NUL written at `buffer[n]`).
  char short_buf[8] = {};
  Clock_Print(short_buf, 5, MakeUtcSeconds(2024, 3, 5, 12), "1234567", 0);
  EXPECT_STREQ("12345", short_buf);
  Clock_Print(buf, kBufSize, MakeUtcSeconds(2024, 3, 5, 12), "ab%Y", 0);
  EXPECT_STREQ("ab2024", buf);

  char format[] = "ab%Ycd";
  Clock_Print2(short_buf, 5, MakeUtcSeconds(2024, 3, 5, 12), format, 0, 0);
  EXPECT_STREQ("ab202", short_buf);
  char literal_fmt[] = "1234567";
  Clock_Print2(short_buf, 5, MakeUtcSeconds(2024, 3, 5, 12), literal_fmt, 0, 0);
  EXPECT_STREQ("12345", short_buf);
  // f_gmt == 2 adjusts using Clock_GetTimeZone(), so only year/month prefix is
  // timezone-independent.
  Clock_Print(buf, kBufSize, MakeUtcSeconds(2024, 3, 5, 12), "%Y%m%d%H%M", 2);
  EXPECT_THAT(buf, testing::StartsWith("202403"));
  char tz_fmt[] = "%Y%m%d%H";
  Clock_Print2(buf, kBufSize, MakeUtcSeconds(2024, 7, 1, 12), tz_fmt, 5, 1);
  EXPECT_STREQ("2024070108", buf);
}

TEST(DegribClockTest, SecondsAndSetSeconds) {
  const double baseline = Clock_Seconds();
  EXPECT_GT(baseline, 0.0);

  // Clock_SetSeconds uses a process-wide static `f_ansSet` latch (never reset):
  // the first call with f_set == 0 returns 0 and leaves `probe` untouched; if
  // repeated in the same process (--gtest_repeat), it returns 1 with `custom`.
  double probe = -1.0;
  const int pre_set_rc = Clock_SetSeconds(&probe, 0);
  if (pre_set_rc == 0) {
    EXPECT_DOUBLE_EQ(-1.0, probe);
  } else {
    EXPECT_EQ(1, pre_set_rc);
  }

  double custom = 1700000000.0;
  EXPECT_EQ(1, Clock_SetSeconds(&custom, 1));
  double readback = 0.0;
  EXPECT_EQ(1, Clock_SetSeconds(&readback, 0));
  EXPECT_DOUBLE_EQ(custom, readback);
  EXPECT_DOUBLE_EQ(custom, Clock_Seconds());
}

TEST(DegribClockTest, PrintAndScanZones) {
  char buf[16] = {};
  EXPECT_EQ(0, Clock_PrintZone2(buf, 0, 0));
  EXPECT_STREQ("UTC", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 5, 1));
  EXPECT_STREQ("EDT", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 5, 0));
  EXPECT_STREQ("EST", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 6, 1));
  EXPECT_STREQ("CDT", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 6, 0));
  EXPECT_STREQ("CST", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 7, 1));
  EXPECT_STREQ("MDT", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 7, 0));
  EXPECT_STREQ("MST", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 8, 1));
  EXPECT_STREQ("PDT", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 8, 0));
  EXPECT_STREQ("PST", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 9, 1));
  EXPECT_STREQ("YDT", buf);
  EXPECT_EQ(0, Clock_PrintZone2(buf, 9, 0));
  EXPECT_STREQ("YST", buf);
  EXPECT_EQ(-1, Clock_PrintZone2(buf, 42, 0));
  EXPECT_STREQ("", buf);

  sChar tz = -1;
  char f_day = 0;
  struct ZoneCase {
    const char* name;
    sChar tz;
    char f_day;
  };
  constexpr ZoneCase kValidZones[] = {
      {"GMT", 0, 0}, {"UTC", 0, 0}, {"Z", 0, 0},   {"EDT", 5, 1}, {"EST", 5, 0},
      {"CDT", 6, 1}, {"CST", 6, 0}, {"MDT", 7, 1}, {"MST", 7, 0}, {"PDT", 8, 1},
      {"PST", 8, 0}, {"YDT", 9, 1}, {"YST", 9, 0},
  };
  for (const auto& zc : kValidZones) {
    char word[8] = {};
    std::strcpy(word, zc.name);
    tz = -1;
    f_day = 2;
    EXPECT_EQ(0, Clock_ScanZone2(word, &tz, &f_day));
    EXPECT_EQ(zc.tz, tz);
    EXPECT_EQ(zc.f_day, f_day);
  }
  for (const char* invalid :
       {"GXX", "UXX", "EXX", "CXX", "MXX", "PXX", "YXX", "ZXX", "QXX"}) {
    char word[8] = {};
    std::strcpy(word, invalid);
    EXPECT_EQ(-1, Clock_ScanZone2(word, &tz, &f_day));
  }
}

TEST(DegribClockTest, ScanAndPrintMonths) {
  struct MonthCase {
    const char* abbr;
    const char* upper_full;
    const char* title_full;
    int num;
  };
  constexpr MonthCase kMonths[] = {
      {"JAN", "JANUARY", "January", 1},
      {"FEB", "FEBRUARY", "February", 2},
      {"MAR", "MARCH", "March", 3},
      {"APR", "APRIL", "April", 4},
      {"MAY", "MAY", "May", 5},
      {"JUN", "JUNE", "June", 6},
      {"JUL", "JULY", "July", 7},
      {"AUG", "AUGUST", "August", 8},
      {"SEP", "SEPTEMBER", "September", 9},
      {"OCT", "OCTOBER", "October", 10},
      {"NOV", "NOVEMBER", "November", 11},
      {"DEC", "DECEMBER", "December", 12},
  };
  char buf[32] = {};
  for (const auto& mc : kMonths) {
    char w1[16] = {};
    char w2[16] = {};
    std::strcpy(w1, mc.abbr);
    std::strcpy(w2, mc.upper_full);
    EXPECT_EQ(mc.num, Clock_ScanMonth(w1));
    EXPECT_EQ(mc.num, Clock_ScanMonth(w2));

    Clock_PrintMonth3(mc.num, buf, sizeof(buf));
    EXPECT_STREQ(mc.abbr, buf);

    Clock_PrintMonth(mc.num, buf, sizeof(buf));
    EXPECT_STREQ(mc.title_full, buf);
  }

  for (const char* bad :
       {"AXX", "DXX", "FXX", "JXX", "MXX", "NXX", "OXX", "SXX", "QXX"}) {
    char w[8] = {};
    std::strcpy(w, bad);
    EXPECT_EQ(-1, Clock_ScanMonth(w));
  }
}

TEST(DegribClockTest, ScanDateAndAddMonthYear) {
  double clk = -1.0;

  // Invalid inputs reset clk to 0.
  Clock_ScanDate(&clk, 2024, 0, 1);
  EXPECT_DOUBLE_EQ(0.0, clk);
  Clock_ScanDate(&clk, 2024, 13, 1);
  EXPECT_DOUBLE_EQ(0.0, clk);
  Clock_ScanDate(&clk, 2024, 2, 30);
  EXPECT_DOUBLE_EQ(0.0, clk);
  Clock_ScanDate(&clk, 20000, 1, 1);
  EXPECT_DOUBLE_EQ(0.0, clk);
  Clock_ScanDate(&clk, -20000, 1, 1);
  EXPECT_DOUBLE_EQ(0.0, clk);

  // Forward and backward across 400-year jumps, leap steps (+4/+3/+2/+1 and
  // -4/-3/-2/-1), and non-leap years.
  constexpr struct {
    sInt4 year;
    int month;
    int day;
  } kDates[] = {
      {1970, 1, 1},  {1971, 6, 15}, {1972, 2, 29},  {1973, 3, 1},
      {1974, 3, 1},  {1975, 3, 1},  {1976, 3, 1},   {1969, 12, 31},
      {1968, 2, 29}, {1967, 5, 5},  {1966, 5, 5},   {1965, 5, 5},
      {1964, 5, 5},  {2405, 8, 9},  {1550, 11, 20},
  };
  for (const auto& d : kDates) {
    Clock_ScanDate(&clk, d.year, d.month, d.day);
    EXPECT_DOUBLE_EQ(MakeUtcSeconds(d.year, d.month, d.day), clk);
  }

  // Clock_AddMonthYear valid positive/negative wraps and day clamping (Jan 31
  // + 1 month -> Feb 29 on 2024, Feb 28 on 2023; leap Feb 29 + 1 year -> Feb
  // 28).
  EXPECT_DOUBLE_EQ(
      MakeUtcSeconds(2024, 2, 29, 6, 30),
      Clock_AddMonthYear(MakeUtcSeconds(2024, 1, 31, 6, 30), 1, 0));
  EXPECT_DOUBLE_EQ(
      MakeUtcSeconds(2023, 2, 28, 6, 30),
      Clock_AddMonthYear(MakeUtcSeconds(2023, 1, 31, 6, 30), 1, 0));
  EXPECT_DOUBLE_EQ(MakeUtcSeconds(2025, 2, 28),
                   Clock_AddMonthYear(MakeUtcSeconds(2024, 2, 29), 0, 1));
  EXPECT_DOUBLE_EQ(MakeUtcSeconds(2025, 3, 15),
                   Clock_AddMonthYear(MakeUtcSeconds(2024, 1, 15), 14, 0));
  EXPECT_DOUBLE_EQ(MakeUtcSeconds(2022, 11, 15),
                   Clock_AddMonthYear(MakeUtcSeconds(2024, 1, 15), -14, 0));

  // Error/overflow guards return 0.
  constexpr sInt4 kMaxSInt4 = std::numeric_limits<sInt4>::max();
  constexpr sInt4 kLargeNegDelta = std::numeric_limits<sInt4>::min() + 8;
  EXPECT_DOUBLE_EQ(0.0, Clock_AddMonthYear(1e15, 1, 0));
  EXPECT_DOUBLE_EQ(0.0, Clock_AddMonthYear(0.0, kMaxSInt4, 0));
  EXPECT_DOUBLE_EQ(0.0, Clock_AddMonthYear(0.0, kLargeNegDelta, 0));
  EXPECT_DOUBLE_EQ(0.0, Clock_AddMonthYear(0.0, 0, kMaxSInt4));
  EXPECT_DOUBLE_EQ(
      0.0, Clock_AddMonthYear(MakeUtcSeconds(-100, 1, 1), 0, kLargeNegDelta));
}

// Note: Clock_Scan* and Clock_ScanZone helpers in clock.c are compiled out
// under #if 0 for GDAL builds.
// TODO(b/335317901): Exercise the remaining 4 lines in clock.c (defensive
// Clock_MonthNum / TZ-dependent paths) if hermetic inputs are identified.

}  // namespace
}  // namespace autotest2
