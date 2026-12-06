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
// FuzzTest suite for the libaec internal dynamic size_t vector
// (third_party/libaec/src/vector.c, third_party/libaec/src/vector.h).

#include <cstddef>
#include <memory>
#include <span>  // NOLINT
#include <tuple>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"

// clang-format off
extern "C" {
#include "third_party/libaec/src/vector.h"
}  // extern "C"
// clang-format on

namespace libaec {
namespace {

using ::testing::ElementsAreArray;

using VectorPtr =
    std::unique_ptr<vector_t, decltype([](vector_t* v) { vector_destroy(v); })>;

std::vector<std::tuple<std::vector<size_t>>> GetVectorModelSeeds() {
  std::vector<std::tuple<std::vector<size_t>>> seeds;
  for (size_t count : {size_t{0}, size_t{1}, size_t{127}, size_t{128},
                       size_t{129}, size_t{256}, size_t{257}}) {
    std::vector<size_t> values(count);
    for (size_t i = 0; i < count; ++i) {
      values[i] = i * 17 + 3;
    }
    seeds.emplace_back(std::move(values));
  }
  return seeds;
}

void VectorMatchesStdVectorModel(const std::vector<size_t>& values) {
  VectorPtr vec(vector_create());
  ASSERT_NE(nullptr, vec);
  EXPECT_EQ(0u, vector_size(vec.get()));
  EXPECT_NE(nullptr, vector_data(vec.get()));

  for (size_t i = 0; i < values.size(); ++i) {
    vector_push_back(vec.get(), values[i]);
    EXPECT_EQ(i + 1, vector_size(vec.get()));
    EXPECT_EQ(values[i], vector_at(vec.get(), i));
  }

  ASSERT_EQ(values.size(), vector_size(vec.get()));
  for (size_t i = 0; i < values.size(); ++i) {
    EXPECT_EQ(values[i], vector_at(vec.get(), i));
  }
  EXPECT_THAT(
      std::span<const size_t>(vector_data(vec.get()), vector_size(vec.get())),
      ElementsAreArray(values));
}
FUZZ_TEST(VectorFuzzTest, VectorMatchesStdVectorModel)
    .WithDomains(
        fuzztest::VectorOf(fuzztest::Arbitrary<size_t>()).WithMaxSize(600))
    .WithSeeds(GetVectorModelSeeds);

void VectorEqualMatchesStdVectorEquality(const std::vector<size_t>& lhs,
                                         const std::vector<size_t>& rhs,
                                         bool copy_lhs_to_rhs,
                                         size_t mutate_index,
                                         size_t mutate_delta) {
  std::vector<size_t> expected_rhs = copy_lhs_to_rhs ? lhs : rhs;
  if (copy_lhs_to_rhs && !expected_rhs.empty() && mutate_delta != 0) {
    expected_rhs[mutate_index % expected_rhs.size()] += mutate_delta;
  }

  VectorPtr a(vector_create());
  VectorPtr b(vector_create());
  ASSERT_NE(nullptr, a);
  ASSERT_NE(nullptr, b);
  for (size_t v : lhs) {
    vector_push_back(a.get(), v);
  }
  for (size_t v : expected_rhs) {
    vector_push_back(b.get(), v);
  }

  EXPECT_EQ(1, vector_equal(a.get(), a.get()));
  EXPECT_EQ(1, vector_equal(b.get(), b.get()));
  const int ab = vector_equal(a.get(), b.get());
  EXPECT_EQ(ab, vector_equal(b.get(), a.get()));
  EXPECT_EQ(lhs == expected_rhs ? 1 : 0, ab);
}
FUZZ_TEST(VectorFuzzTest, VectorEqualMatchesStdVectorEquality)
    .WithDomains(
        fuzztest::VectorOf(fuzztest::Arbitrary<size_t>()).WithMaxSize(300),
        fuzztest::VectorOf(fuzztest::Arbitrary<size_t>()).WithMaxSize(300),
        fuzztest::Arbitrary<bool>(), fuzztest::Arbitrary<size_t>(),
        fuzztest::Arbitrary<size_t>());

}  // namespace
}  // namespace libaec
