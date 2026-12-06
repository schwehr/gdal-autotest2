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
// Tests degrib myerror.cpp.
//
// https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/myerror.cpp
//
// See also:
//   https://www.weather.gov/mdl/degrib_home
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include "third_party/gdal/frmts/grib/degrib/degrib/myerror.h"

#include <cstdlib>
#include <memory>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"

namespace autotest2 {
namespace {

using UniqueCString = std::unique_ptr<char, FreeDeleter>;

TEST(MyErrorTest, MallocSprintf) {
  // Anything pointed to by ptr will be leaked inside mallocSprintf.
  char* ptr = nullptr;
  mallocSprintf(&ptr, "a");
  ASSERT_NE(nullptr, ptr);
  EXPECT_STREQ("a", ptr);
  free(ptr);

  mallocSprintf(&ptr, "%d", 1);
  EXPECT_STREQ("1", ptr);
  free(ptr);

  // Calling with a nullptr for the format will set ptr to nullptr.
  mallocSprintf(&ptr, nullptr);
  EXPECT_EQ(nullptr, ptr);
}

TEST(MyErrorTest, ReallocSprintf) {
  // Anything pointed to by ptr will be leaked inside mallocSprintf.
  char* ptr = nullptr;
  reallocSprintf(&ptr, "a");
  ASSERT_NE(nullptr, ptr);
  EXPECT_STREQ("a", ptr);

  reallocSprintf(&ptr, "bc");
  EXPECT_STREQ("abc", ptr);

  // Calling with a nullptr for the format is a no-op.
  reallocSprintf(&ptr, nullptr);
  EXPECT_STREQ("abc", ptr);

  // Try shrinking.
  reallocSprintf(&ptr, "");
  EXPECT_STREQ("abc", ptr);

  free(ptr);
}

TEST(MyErrorTest, ErrSprintf) {
  char* msg = errSprintf(nullptr);
  ASSERT_EQ(nullptr, msg);

  EXPECT_EQ(nullptr, errSprintf("a"));
  EXPECT_EQ(nullptr, errSprintf("b"));
  EXPECT_EQ(nullptr, errSprintf("%d", 1));
  msg = errSprintf(nullptr);
  ASSERT_NE(nullptr, msg);
  EXPECT_STREQ("ab1", msg);
  free(msg);

  EXPECT_EQ(nullptr, errSprintf("c"));
  msg = errSprintf(nullptr);
  EXPECT_STREQ("c", msg);
  free(msg);
}

TEST(MyErrorTest, PreErrSprintf) {
  preErrSprintf("a");
  preErrSprintf(nullptr);  // noop.
  errSprintf("b");
  preErrSprintf("%0.1f", 1.2);
  char* msg = errSprintf(nullptr);
  ASSERT_NE(nullptr, msg);
  EXPECT_STREQ("1.2ab", msg);
  free(msg);
}

TEST(MyErrorTest, FormatSpecifiersAndEdgeCases) {
  // %ld and %Ld are omitted because upstream myerror.cpp passes
  // va_arg(ap, sInt4) to snprintf, which is UB on LP64.
  char* raw = nullptr;
  mallocSprintf(&raw, "d=%03d h=%hd", 5, -7);
  UniqueCString out(raw);
  ASSERT_NE(out, nullptr);
  EXPECT_STREQ("d=005 h=-7", out.get());

  raw = nullptr;
  mallocSprintf(&raw, "e=%.1e g=%g c=%c", 125.0, 3.25, 'Z');
  out.reset(raw);
  ASSERT_NE(out, nullptr);
  EXPECT_STREQ("e=1.2e+02 g=3.25 c=Z", out.get());

  // %S joins a NULL-terminated array of C strings with commas, or writes
  // nothing for an empty array.
  char s1[] = "one";
  char s2[] = "two";
  char* list[] = {s1, s2, nullptr};
  char* empty[] = {nullptr};
  raw = nullptr;
  mallocSprintf(&raw, "[%S][%S]", list, empty);
  out.reset(raw);
  ASSERT_NE(out, nullptr);
  EXPECT_STREQ("[one,two][]", out.get());

  // Width modifier on %s/%S falls through to unknown specifier handling; other
  // unknown specifiers and trailing incomplete '%' are handled without
  // crashing.
  raw = nullptr;
  mallocSprintf(&raw, "%02s %02S %z");
  out.reset(raw);
  ASSERT_NE(out, nullptr);
  EXPECT_STREQ("02s 02S z", out.get());

  raw = nullptr;
  mallocSprintf(&raw, "tail%12");
  out.reset(raw);
  ASSERT_NE(out, nullptr);
  EXPECT_STREQ("tail12", out.get());

  // Format specifier longer than internal format[20] buffer is copied verbatim.
  raw = nullptr;
  mallocSprintf(&raw, "%012345678901234567d");
  out.reset(raw);
  ASSERT_NE(out, nullptr);
  EXPECT_STREQ("%012345678901234567d", out.get());

  // Realloc with leading '%' and appending onto non-null buffer.
  raw = nullptr;
  reallocSprintf(&raw, "%s-%d", "k", 5);
  reallocSprintf(&raw, ":%g", 2.5);
  out.reset(raw);
  ASSERT_NE(out, nullptr);
  EXPECT_STREQ("k-5:2.5", out.get());
}

#ifdef unused_by_GDAL
// Disabled in https://trac.osgeo.org/gdal/changeset/40888

constexpr sChar kNoWarnings = -1;
constexpr sChar kNotation = 0;
constexpr sChar kWarnings = 1;
constexpr sChar kErrors = 2;

TEST(MyErrorTest, MyWarnRet) {
  EXPECT_FALSE(myWarnNotEmpty());
  EXPECT_EQ(kNoWarnings, myWarnLevel());

  char* msg = nullptr;
  EXPECT_EQ(kNoWarnings, myWarnClear(&msg, 0));
  ASSERT_EQ(nullptr, msg);

  uChar out_type = 1;     // Memory and stdout.
  uChar detail = 0;       // All.
  uChar file_detail = 0;  // All.
  myWarnSet(out_type, detail, file_detail, nullptr);

  for (const sChar warn_level : {kNotation, kWarnings, kErrors}) {
    constexpr int app_err = 3;
    constexpr int line_num = 4;
    EXPECT_EQ(app_err, myWarnRet(warn_level, app_err, "file", line_num, "msg"));
    EXPECT_TRUE(myWarnNotEmpty());
    EXPECT_EQ(warn_level, myWarnLevel());

    EXPECT_EQ(warn_level, myWarnClear(&msg, 0));
    EXPECT_STREQ("(file, line 4) msg", msg);
    free(msg);
    EXPECT_FALSE(myWarnNotEmpty());
    EXPECT_EQ(kNoWarnings, myWarnLevel());
  }

  for (const sChar warn_level : {kNotation, kWarnings, kErrors}) {
    constexpr int app_err = 5;
    constexpr int line_num = 6;
    EXPECT_EQ(app_err, myWarnRet(warn_level, app_err, "file", line_num, "msg"));
    EXPECT_TRUE(myWarnNotEmpty());
    EXPECT_EQ(warn_level, myWarnLevel());
  }
  EXPECT_EQ(kErrors, myWarnClear(&msg, 0));
  free(msg);
  EXPECT_FALSE(myWarnNotEmpty());
  EXPECT_EQ(kNoWarnings, myWarnLevel());
}
#endif  // unused_by_GDAL

}  // namespace
}  // namespace autotest2
