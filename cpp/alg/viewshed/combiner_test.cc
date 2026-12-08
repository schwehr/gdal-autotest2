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
// Tests cumulative viewshed raster combiner (alg/viewshed/combiner.h and
// alg/viewshed/combiner.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/combiner.h
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/combiner.cpp

#include "third_party/gdal/alg/viewshed/combiner.h"

#include <array>
#include <cstdint>
#include <thread>  // NOLINT
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/alg/viewshed/notifyqueue.h"
#include "third_party/gdal/alg/viewshed/viewshed_types.h"
#include "third_party/gdal/autotest2/cpp/alg/viewshed/viewshed_test_util.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_frmts.h"

namespace autotest2 {
namespace {

using ::gdal::viewshed::Combiner;
using ::gdal::viewshed::DatasetPtr;
using ::gdal::viewshed::NotifyQueue;
using ::testing::ElementsAre;

class CombinerTest : public ::testing::Test {
 protected:
  void SetUp() override { GDALRegister_MEM(); }
};

TEST_F(CombinerTest, EmptyQueueProducesNoOutput) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;
  Combiner combiner(input_queue, output_queue);

  input_queue.done();
  combiner.run();
  output_queue.done();

  EXPECT_EQ(0U, output_queue.size());
  DatasetPtr out;
  EXPECT_FALSE(output_queue.pop(out));
}

TEST_F(CombinerTest, QueueOutputBufferWhenEmptyIsNoOp) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;
  Combiner combiner(input_queue, output_queue);

  combiner.queueOutputBuffer();
  output_queue.done();

  EXPECT_EQ(0U, output_queue.size());
}

TEST_F(CombinerTest, SingleDatasetPassesThroughUnchanged) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;
  Combiner combiner(input_queue, output_queue);

  constexpr std::array<uint8_t, 6> kPixels = {1, 2, 3, 4, 5, 6};
  DatasetPtr ds = CreateMemByteRaster(3, 2, kPixels);
  ASSERT_NE(nullptr, ds);
  input_queue.push(std::move(ds));
  input_queue.done();

  combiner.run();
  output_queue.done();

  EXPECT_EQ(1U, output_queue.size());
  DatasetPtr out;
  ASSERT_TRUE(output_queue.pop(out));
  ASSERT_NE(nullptr, out);
  auto actual = ReadBandAsBytes(out->GetRasterBand(1));
  ASSERT_TRUE(actual.has_value());
  EXPECT_THAT(*actual, ElementsAre(1, 2, 3, 4, 5, 6));
}

TEST_F(CombinerTest, SumsMultipleDatasetsElementwise) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;
  Combiner combiner(input_queue, output_queue);

  for (uint8_t step = 1; step <= 5; ++step) {
    const std::array<uint8_t, 6> pixels = {
        step, static_cast<uint8_t>(step * 2), 1, 0, 10, 3};
    DatasetPtr ds = CreateMemByteRaster(3, 2, pixels);
    ASSERT_NE(nullptr, ds);
    input_queue.push(std::move(ds));
  }
  input_queue.done();

  combiner.run();
  output_queue.done();

  EXPECT_EQ(1U, output_queue.size());
  DatasetPtr out;
  ASSERT_TRUE(output_queue.pop(out));
  ASSERT_NE(nullptr, out);
  auto actual = ReadBandAsBytes(out->GetRasterBand(1));
  ASSERT_TRUE(actual.has_value());
  EXPECT_THAT(*actual, ElementsAre(15, 30, 5, 0, 50, 15));
}

TEST_F(CombinerTest, CopyConstructorSharesQueues) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;
  Combiner original(input_queue, output_queue);
  Combiner copy(original);

  constexpr std::array<uint8_t, 4> kPixels1 = {1, 2, 3, 4};
  constexpr std::array<uint8_t, 4> kPixels2 = {5, 6, 7, 8};
  DatasetPtr ds1 = CreateMemByteRaster(2, 2, kPixels1);
  DatasetPtr ds2 = CreateMemByteRaster(2, 2, kPixels2);
  ASSERT_NE(nullptr, ds1);
  ASSERT_NE(nullptr, ds2);
  input_queue.push(std::move(ds1));
  input_queue.push(std::move(ds2));
  input_queue.done();

  copy.run();
  output_queue.done();

  EXPECT_EQ(1U, output_queue.size());
  DatasetPtr out;
  ASSERT_TRUE(output_queue.pop(out));
  ASSERT_NE(nullptr, out);
  auto actual = ReadBandAsBytes(out->GetRasterBand(1));
  ASSERT_TRUE(actual.has_value());
  EXPECT_THAT(*actual, ElementsAre(6, 8, 10, 12));
}

TEST_F(CombinerTest, FlushesBatchAtLimit) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;
  Combiner combiner(input_queue, output_queue);

  // TODO(b/594847799): Combiner::run moves the first dataset into m_dataset
  // without incrementing m_count, so `++m_count == 255` flushes after 256
  // summed uint8_t rasters (allowing 256 -> 0 wraparound if every pixel is 1;
  // unfixed upstream as of GDAL master ab8058bdb9, 2026-12-08). Keep pixel sums
  // below 255 across 257 inputs so we exercise the flush path and remain valid
  // if upstream fixes the off-by-one.
  constexpr int kNumDatasets = 257;
  for (int i = 0; i < kNumDatasets; ++i) {
    const uint8_t p0 = (i % 2 == 0) ? 1 : 0;  // 129 ones total.
    const uint8_t p1 = (i < 50) ? 1 : 0;      // 50 ones total.
    const uint8_t p2 = 0;                     // 0 total.
    const uint8_t p3 = (i >= 250) ? 1 : 0;    // 7 ones total.
    const std::array<uint8_t, 4> pixels = {p0, p1, p2, p3};
    DatasetPtr ds = CreateMemByteRaster(2, 2, pixels);
    ASSERT_NE(nullptr, ds);
    input_queue.push(std::move(ds));
  }
  input_queue.done();

  combiner.run();
  output_queue.done();

  EXPECT_EQ(2U, output_queue.size());
  std::vector<int> totals(4, 0);
  DatasetPtr out;
  while (output_queue.pop(out)) {
    ASSERT_NE(nullptr, out);
    auto pixels = ReadBandAsBytes(out->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(4U, pixels->size());
    for (int i = 0; i < 4; ++i) {
      totals[i] += (*pixels)[i];
    }
  }
  EXPECT_THAT(totals, ElementsAre(129, 50, 0, 7));
}

TEST_F(CombinerTest, StoppedInputQueueProducesNoOutput) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;
  Combiner combiner(input_queue, output_queue);

  constexpr std::array<uint8_t, 4> kOnes = {1, 1, 1, 1};
  DatasetPtr ds = CreateMemByteRaster(2, 2, kOnes);
  ASSERT_NE(nullptr, ds);
  input_queue.push(std::move(ds));
  input_queue.stop();

  combiner.run();
  output_queue.done();

  EXPECT_EQ(0U, output_queue.size());
}

TEST_F(CombinerTest, ConcurrentCombinersSumAllInputs) {
  NotifyQueue<DatasetPtr> input_queue;
  NotifyQueue<DatasetPtr> output_queue;

  constexpr int kNumDatasets = 20;
  constexpr std::array<uint8_t, 4> kPixels = {1, 2, 3, 4};
  for (int i = 0; i < kNumDatasets; ++i) {
    DatasetPtr ds = CreateMemByteRaster(2, 2, kPixels);
    ASSERT_NE(nullptr, ds);
    input_queue.push(std::move(ds));
  }
  input_queue.done();

  std::vector<Combiner> combiners(2, Combiner(input_queue, output_queue));
  {
    std::vector<std::jthread> threads;
    threads.reserve(combiners.size());
    for (Combiner& combiner : combiners) {
      threads.emplace_back([&combiner]() { combiner.run(); });
    }
  }
  output_queue.done();

  std::vector<int> totals(4, 0);
  DatasetPtr out;
  while (output_queue.pop(out)) {
    ASSERT_NE(nullptr, out);
    auto pixels = ReadBandAsBytes(out->GetRasterBand(1));
    ASSERT_TRUE(pixels.has_value());
    ASSERT_EQ(4U, pixels->size());
    for (int i = 0; i < 4; ++i) {
      totals[i] += (*pixels)[i];
    }
  }
  EXPECT_THAT(totals, ElementsAre(20, 40, 60, 80));
}

// TODO(b/594847891): combiner.cpp:35-39 (`if (!m_dataset)` inside private
// Combiner::sum) is unreachable because Combiner::run checks `!m_dataset`
// before calling sum() (unfixed upstream as of GDAL master ab8058bdb9,
// 2026-12-08).

}  // namespace
}  // namespace autotest2
