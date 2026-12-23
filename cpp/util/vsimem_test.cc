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

#include "third_party/gdal/autotest2/cpp/util/vsimem.h"

#include <string>
#include <vector>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

TEST(VsimemTest, VsiMemTempWrapper) {
  const char kFilename[] = "/vsimem/a";
  {
    const std::string kData = "b";
    VsiMemTempWrapper wrapper(kFilename, kData);
    VSILFILE *file = VSIFOpenL(kFilename, "rb");
    EXPECT_NE(nullptr, file);
    std::vector<char> buf(10, 0);
    EXPECT_EQ(1, VSIFReadL(&buf[0], 1, buf.size(), file));
    EXPECT_EQ(0, VSIFCloseL(file));
  }

  EXPECT_EQ(nullptr, VSIFOpenL(kFilename, "rb"));
}

TEST(VsimemTest, VsiMemMaybeTempWrapper) {
  const char kFilename[] = "/vsimem/c";
  const std::string kData = "d";
  {
    VsiMemMaybeTempWrapper wrapper(kFilename, kData, false);
    EXPECT_EQ(nullptr, VSIFOpenL(kFilename, "rb"));
  }

  {
    VsiMemMaybeTempWrapper wrapper(kFilename, kData, true);
    VSILFILE *file = VSIFOpenL(kFilename, "rb");
    EXPECT_NE(nullptr, file);
    std::vector<char> buf(10, 0);
    EXPECT_EQ(1, VSIFReadL(&buf[0], 1, buf.size(), file));
    EXPECT_EQ(0, VSIFCloseL(file));
  }

  EXPECT_EQ(nullptr, VSIFOpenL(kFilename, "rb"));
}

TEST(VsimemTest, ScopedVsiDirCreatesAndRemovesRecursively) {
  const char kDir[] = "/vsimem/vsimem_test_scoped_dir";
  std::string nested_path;
  {
    ScopedVsiDir dir(kDir);
    EXPECT_EQ(kDir, dir.dir());
    const std::string sub = dir.Subdir("nested");
    nested_path = dir.Path("nested/file.txt");
    VsiMemTempWrapper file(nested_path, "data");
    VSIStatBufL st{};
    EXPECT_EQ(0, VSIStatL(sub.c_str(), &st));
    EXPECT_EQ(0, VSIStatL(nested_path.c_str(), &st));
  }
  VSIStatBufL st{};
  EXPECT_NE(0, VSIStatL(nested_path.c_str(), &st));
  EXPECT_NE(0, VSIStatL(kDir, &st));
}

TEST(VsimemTest, ScopedVsiDirStripsTrailingSlashes) {
  {
    ScopedVsiDir dir("/vsimem/vsimem_test_trailing_slash///");
    EXPECT_EQ("/vsimem/vsimem_test_trailing_slash", dir.dir());
    EXPECT_EQ("/vsimem/vsimem_test_trailing_slash/file.txt",
              dir.Path("file.txt"));
  }
  VSIStatBufL st{};
  EXPECT_NE(0, VSIStatL("/vsimem/vsimem_test_trailing_slash", &st));
}

TEST(VsimemDeathTest, ScopedVsiDirRejectsInvalidPaths) {
  EXPECT_DEATH(ScopedVsiDir("/vsimem"), "subdirectory under /vsimem/");
  EXPECT_DEATH(ScopedVsiDir("/vsimem/"), "subdirectory under /vsimem/");
  EXPECT_DEATH(ScopedVsiDir("/tmp/not_vsimem"), "subdirectory under /vsimem/");
  EXPECT_DEATH(ScopedVsiDir("/vsimem/foo/../bar"), "must not contain");
}

}  // namespace
}  // namespace autotest2
