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
// Tests thread-safe NotifyQueue (alg/viewshed/notifyqueue.h).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/alg/viewshed/notifyqueue.h

#include "third_party/gdal/alg/viewshed/notifyqueue.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <latch>  // NOLINT
#include <memory>
#include <mutex>
#include <thread>  // NOLINT
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"

namespace autotest2 {
namespace {

using ::gdal::viewshed::NotifyQueue;
using ::testing::ElementsAre;

TEST(NotifyQueueTest, InitialStateIsEmptyActive) {
  NotifyQueue<int> queue;
  EXPECT_EQ(0U, queue.size());
  EXPECT_FALSE(queue.isDone());
  EXPECT_FALSE(queue.isStopped());
}

TEST(NotifyQueueTest, PushPopFifoOrderAndSize) {
  NotifyQueue<int> queue;
  queue.push(10);
  queue.push(20);
  queue.push(30);
  EXPECT_EQ(3U, queue.size());

  int val = -1;
  EXPECT_TRUE(queue.pop(val));
  EXPECT_EQ(10, val);
  EXPECT_EQ(2U, queue.size());

  EXPECT_TRUE(queue.pop(val));
  EXPECT_EQ(20, val);
  EXPECT_TRUE(queue.pop(val));
  EXPECT_EQ(30, val);
  EXPECT_EQ(0U, queue.size());
}

TEST(NotifyQueueTest, MoveOnlyValueType) {
  NotifyQueue<std::unique_ptr<int>> queue;
  queue.push(std::make_unique<int>(42));
  queue.push(std::make_unique<int>(99));
  queue.done();

  std::unique_ptr<int> out;
  EXPECT_TRUE(queue.pop(out));
  ASSERT_NE(nullptr, out);
  EXPECT_EQ(42, *out);

  EXPECT_TRUE(queue.pop(out));
  ASSERT_NE(nullptr, out);
  EXPECT_EQ(99, *out);

  EXPECT_FALSE(queue.pop(out));
  EXPECT_TRUE(queue.isDone());
}

TEST(NotifyQueueTest, DoneDrainsRemainingItemsThenReturnsFalse) {
  NotifyQueue<int> queue;
  queue.push(1);
  queue.push(2);
  queue.push(3);
  queue.done();

  EXPECT_TRUE(queue.isDone());
  EXPECT_FALSE(queue.isStopped());

  std::vector<int> popped;
  int val = 0;
  while (queue.pop(val)) {
    popped.push_back(val);
  }
  EXPECT_THAT(popped, ElementsAre(1, 2, 3));
  EXPECT_EQ(0U, queue.size());
  EXPECT_TRUE(queue.isDone());
  EXPECT_FALSE(queue.isStopped());
}

TEST(NotifyQueueTest, StopReturnsFalseImmediatelyEvenWithItems) {
  NotifyQueue<int> queue;
  queue.push(1);
  queue.push(2);
  queue.stop();

  EXPECT_TRUE(queue.isStopped());
  EXPECT_FALSE(queue.isDone());

  int val = -1;
  EXPECT_FALSE(queue.pop(val));
  EXPECT_EQ(-1, val);
  EXPECT_EQ(2U, queue.size());
}

TEST(NotifyQueueTest, DoneAndStopAreMutuallyExclusive) {
  NotifyQueue<int> done_first;
  done_first.done();
  done_first.stop();
  EXPECT_TRUE(done_first.isDone());
  EXPECT_FALSE(done_first.isStopped());

  NotifyQueue<int> stop_first;
  stop_first.stop();
  stop_first.done();
  EXPECT_TRUE(stop_first.isStopped());
  EXPECT_FALSE(stop_first.isDone());
}

TEST(NotifyQueueTest, ProducerConsumerAcrossThreads) {
  NotifyQueue<int> queue;
  std::vector<int> consumed;

  {
    std::jthread consumer([&queue, &consumed]() {
      int val = 0;
      while (queue.pop(val)) {
        consumed.push_back(val);
      }
    });
    std::jthread producer([&queue]() {
      for (int i = 0; i < 16; ++i) {
        int val = i;
        queue.push(std::move(val));
      }
      queue.done();
    });
  }

  ASSERT_EQ(16U, consumed.size());
  for (int i = 0; i < 16; ++i) {
    EXPECT_EQ(i, consumed[i]) << "at index " << i;
  }
  EXPECT_TRUE(queue.isDone());
}

TEST(NotifyQueueTest, StopUnblocksWaitingConsumers) {
  constexpr int kConsumers = 3;
  NotifyQueue<int> queue;
  std::latch started(kConsumers);
  std::vector<uint8_t> pop_results(kConsumers, 1);
  std::vector<uint8_t> stopped_states(kConsumers, 0);

  {
    std::vector<std::jthread> threads;
    threads.reserve(kConsumers);
    for (int i = 0; i < kConsumers; ++i) {
      threads.emplace_back(
          [&queue, &started, &pop_results, &stopped_states, i]() {
            started.count_down();
            int val = 0;
            pop_results[i] = queue.pop(val) ? 1 : 0;
            stopped_states[i] = queue.isStopped() ? 1 : 0;
          });
    }
    started.wait();
    queue.stop();
  }

  for (int i = 0; i < kConsumers; ++i) {
    EXPECT_EQ(0, pop_results[i]) << "at consumer " << i;
    EXPECT_EQ(1, stopped_states[i]) << "at consumer " << i;
  }
}

TEST(NotifyQueueTest, MultiProducerMultiConsumerStress) {
  constexpr int kProducers = 4;
  constexpr int kConsumers = 4;
  constexpr int kItemsPerProducer = 50;
  constexpr int kTotalItems = kProducers * kItemsPerProducer;

  NotifyQueue<int> queue;
  std::mutex result_mutex;  // NOLINT
  std::vector<int> consumed;
  consumed.reserve(kTotalItems);

  std::vector<std::jthread> consumers;
  consumers.reserve(kConsumers);
  for (int c = 0; c < kConsumers; ++c) {
    consumers.emplace_back([&queue, &result_mutex, &consumed]() {
      int val = 0;
      while (queue.pop(val)) {
        std::lock_guard<std::mutex> lock(result_mutex);  // NOLINT
        consumed.push_back(val);
      }
    });
  }

  {
    std::vector<std::jthread> producers;
    producers.reserve(kProducers);
    for (int p = 0; p < kProducers; ++p) {
      producers.emplace_back([&queue, p]() {
        for (int i = 0; i < kItemsPerProducer; ++i) {
          int val = p * kItemsPerProducer + i;
          queue.push(std::move(val));
        }
      });
    }
  }

  queue.done();
  consumers.clear();

  ASSERT_EQ(static_cast<std::size_t>(kTotalItems), consumed.size());
  std::ranges::sort(consumed);  // NOLINT
  for (int i = 0; i < kTotalItems; ++i) {
    EXPECT_EQ(i, consumed[i]) << "at index " << i;
  }
  EXPECT_TRUE(queue.isDone());
}

}  // namespace
}  // namespace autotest2
