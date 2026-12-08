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
// Tests thread-safe viewshed progress reporting (alg/viewshed/progress.h and
// alg/viewshed/progress.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/progress.h
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/progress.cpp

#include "third_party/gdal/alg/viewshed/progress.h"

#include <algorithm>
#include <cstddef>
#include <thread>  // NOLINT
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/alg/viewshed/viewshed_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_progress.h"

namespace autotest2 {
namespace {

using ::gdal::viewshed::Progress;
using ::testing::DoubleEq;
using ::testing::HasSubstr;

TEST(ProgressTest, LineCompleteAdvancesToOneAndClamps) {
  ProgressRecorder recorder;
  Progress progress(ProgressRecorder::Callback, &recorder, 4);

  for (int i = 0; i < 6; ++i) {
    EXPECT_TRUE(progress.lineComplete()) << "at call " << i;
  }

  ASSERT_EQ(6U, recorder.entries.size());
  constexpr double kExpected[] = {0.25, 0.5, 0.75, 1.0, 1.0, 1.0};
  for (std::size_t i = 0; i < 6; ++i) {
    EXPECT_THAT(recorder.entries[i].fraction, DoubleEq(kExpected[i]))
        << "at index " << i;
    EXPECT_EQ("", recorder.entries[i].message) << "at index " << i;
  }
}

TEST(ProgressTest, ZeroExpectedLinesClampedToOne) {
  ProgressRecorder recorder;
  Progress progress(ProgressRecorder::Callback, &recorder, 0);

  EXPECT_TRUE(progress.lineComplete());
  ASSERT_EQ(1U, recorder.entries.size());
  EXPECT_DOUBLE_EQ(1.0, recorder.entries[0].fraction);
}

TEST(ProgressTest, EmitDirectFractions) {
  ProgressRecorder recorder;
  Progress progress(ProgressRecorder::Callback, &recorder, 10);

  EXPECT_TRUE(progress.emit(0.0));
  EXPECT_TRUE(progress.emit(0.4));
  EXPECT_TRUE(progress.emit(1.0));

  ASSERT_EQ(3U, recorder.entries.size());
  EXPECT_DOUBLE_EQ(0.0, recorder.entries[0].fraction);
  EXPECT_DOUBLE_EQ(0.4, recorder.entries[1].fraction);
  EXPECT_DOUBLE_EQ(1.0, recorder.entries[2].fraction);
  for (std::size_t i = 0; i < recorder.entries.size(); ++i) {
    EXPECT_EQ("", recorder.entries[i].message) << "at index " << i;
  }
}

TEST(ProgressTest, CancellationSetsUserInterruptError) {
  ProgressRecorder recorder{.cancel_after_calls = 2};
  Progress progress(ProgressRecorder::Callback, &recorder, 4);

  EXPECT_TRUE(progress.lineComplete());

  {
    WithQuietHandler quiet;
    CPLErrorReset();
    EXPECT_FALSE(progress.lineComplete());
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_UserInterrupt, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("User terminated"));

    CPLErrorReset();
    EXPECT_FALSE(progress.emit(0.9));
    EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_UserInterrupt, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("User terminated"));
    CPLErrorReset();
  }
}

TEST(ProgressTest, DummyProgressSucceeds) {
  Progress progress(GDALDummyProgress, nullptr, 3);
  EXPECT_TRUE(progress.lineComplete());
  EXPECT_TRUE(progress.lineComplete());
  EXPECT_TRUE(progress.lineComplete());
  EXPECT_TRUE(progress.emit(1.0));
}

TEST(ProgressTest, ConcurrentLineCompleteSerializesCallbacks) {
  constexpr int kThreads = 4;
  constexpr int kCallsPerThread = 25;
  constexpr int kTotalCalls = kThreads * kCallsPerThread;

  // Intentionally unguarded recorder: Progress::m_mutex must serialize
  // callbacks. Using ProgressRecorder::Callback also preserves CPL_STDCALL.
  ProgressRecorder recorder;
  recorder.entries.reserve(kTotalCalls);

  Progress progress(ProgressRecorder::Callback, &recorder, kTotalCalls);
  {
    std::vector<std::jthread> threads;
    threads.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
      threads.emplace_back([&progress]() {
        for (int i = 0; i < kCallsPerThread; ++i) {
          EXPECT_TRUE(progress.lineComplete());
        }
      });
    }
  }

  ASSERT_EQ(static_cast<std::size_t>(kTotalCalls), recorder.entries.size());
  std::vector<double> recorded;
  recorded.reserve(recorder.entries.size());
  for (const auto& entry : recorder.entries) {
    recorded.push_back(entry.fraction);
  }
  std::ranges::sort(recorded);  // NOLINT
  for (int i = 0; i < kTotalCalls; ++i) {
    EXPECT_DOUBLE_EQ((i + 1) / static_cast<double>(kTotalCalls), recorded[i])
        << "at sorted index " << i;
  }
}

}  // namespace
}  // namespace autotest2
