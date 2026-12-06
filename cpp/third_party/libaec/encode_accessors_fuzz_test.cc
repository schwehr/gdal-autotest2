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
// FuzzTest suite for libaec sample and RSI input accessors
// (third_party/libaec/src/encode_accessors.c,
// third_party/libaec/src/encode_accessors.h).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>  // NOLINT
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/libaec/include/libaec.h"

// clang-format off
extern "C" {
#include "third_party/libaec/src/encode.h"
#include "third_party/libaec/src/encode_accessors.h"
}  // extern "C"
// clang-format on

namespace libaec {
namespace {

using ::testing::ElementsAreArray;

uint32_t ReferenceDecodeSample(std::span<const uint8_t> bytes, bool msb) {
  uint32_t value = 0;
  for (size_t i = 0; i < bytes.size(); ++i) {
    const size_t shift = (msb ? (bytes.size() - 1 - i) : i) * 8;
    value |= static_cast<uint32_t>(bytes[i]) << shift;
  }
  return value;
}

void SingleSampleAccessorsMatchReferenceDecode(
    size_t accessor_index, const std::vector<uint8_t>& input) {
  struct SingleAccessorSpec {
    uint32_t (*fn)(struct aec_stream*);
    size_t bytes_per_sample;
    bool msb;
  };
  constexpr auto kSpecs = std::to_array<SingleAccessorSpec>({
      {aec_get_8, 1, false},
      {aec_get_lsb_16, 2, false},
      {aec_get_msb_16, 2, true},
      {aec_get_lsb_24, 3, false},
      {aec_get_msb_24, 3, true},
      {aec_get_lsb_32, 4, false},
      {aec_get_msb_32, 4, true},
  });
  const SingleAccessorSpec& spec = kSpecs[accessor_index];

  uint8_t dummy_in = 0;
  const uint8_t* base = input.empty() ? &dummy_in : input.data();
  aec_stream strm{};
  strm.next_in = base;
  strm.avail_in = input.size();

  size_t offset = 0;
  while (strm.avail_in >= spec.bytes_per_sample) {
    const uint32_t expected = ReferenceDecodeSample(
        std::span<const uint8_t>(input).subspan(offset, spec.bytes_per_sample),
        spec.msb);
    const size_t before_avail = strm.avail_in;
    const unsigned char* before_ptr = strm.next_in;

    EXPECT_EQ(expected, spec.fn(&strm));
    EXPECT_EQ(before_avail - spec.bytes_per_sample, strm.avail_in);
    EXPECT_EQ(before_ptr + spec.bytes_per_sample, strm.next_in);
    offset += spec.bytes_per_sample;
  }

  EXPECT_EQ(input.size() % spec.bytes_per_sample, strm.avail_in);
  EXPECT_EQ(base + offset, strm.next_in);
}
FUZZ_TEST(EncodeAccessorsFuzzTest, SingleSampleAccessorsMatchReferenceDecode)
    .WithDomains(
        fuzztest::InRange<size_t>(0, 6),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(512));

void RsiAccessorsMatchReferenceDecode(size_t accessor_index,
                                      unsigned int half_block_size,
                                      unsigned int rsi,
                                      const std::vector<uint8_t>& payload,
                                      size_t trailing_bytes) {
  struct RsiAccessorSpec {
    void (*fn)(struct aec_stream*);
    unsigned int bits_per_sample;
    size_t bytes_per_sample;
    unsigned int flags;
    bool msb;
  };
  constexpr auto kSpecs = std::to_array<RsiAccessorSpec>({
      {aec_get_rsi_8, 8, 1, AEC_NOT_ENFORCE | AEC_DATA_PREPROCESS, false},
      {aec_get_rsi_lsb_16, 16, 2, AEC_NOT_ENFORCE | AEC_DATA_PREPROCESS, false},
      {aec_get_rsi_msb_16, 16, 2,
       AEC_NOT_ENFORCE | AEC_DATA_PREPROCESS | AEC_DATA_MSB, true},
      {aec_get_rsi_lsb_24, 24, 3,
       AEC_NOT_ENFORCE | AEC_DATA_PREPROCESS | AEC_DATA_3BYTE, false},
      {aec_get_rsi_msb_24, 24, 3,
       AEC_NOT_ENFORCE | AEC_DATA_PREPROCESS | AEC_DATA_3BYTE | AEC_DATA_MSB,
       true},
      {aec_get_rsi_lsb_32, 32, 4, AEC_NOT_ENFORCE | AEC_DATA_PREPROCESS, false},
      {aec_get_rsi_msb_32, 32, 4,
       AEC_NOT_ENFORCE | AEC_DATA_PREPROCESS | AEC_DATA_MSB, true},
  });
  const RsiAccessorSpec& spec = kSpecs[accessor_index];
  const unsigned int block_size = half_block_size * 2;
  const size_t total_samples = static_cast<size_t>(rsi) * block_size;
  const size_t consumed_bytes = total_samples * spec.bytes_per_sample;

  std::vector<uint8_t> input(consumed_bytes + trailing_bytes, 0xEE);
  if (!payload.empty()) {
    for (size_t i = 0; i < consumed_bytes; ++i) {
      input[i] = payload[i % payload.size()];
    }
  } else {
    std::fill_n(input.begin(), consumed_bytes, 0u);
  }

  std::vector<uint32_t> expected(total_samples);
  for (size_t i = 0; i < total_samples; ++i) {
    expected[i] = ReferenceDecodeSample(
        std::span<const uint8_t>(input).subspan(i * spec.bytes_per_sample,
                                                spec.bytes_per_sample),
        spec.msb);
  }

  aec_stream enc{};
  enc.bits_per_sample = spec.bits_per_sample;
  enc.block_size = block_size;
  enc.rsi = rsi;
  enc.flags = spec.flags;
  ASSERT_EQ(AEC_OK, aec_encode_init(&enc));
  absl::Cleanup end_stream = [&enc] {
    EXPECT_EQ(AEC_OK, aec_encode_end(&enc));
  };

  enc.next_in = input.data();
  enc.avail_in = input.size();
  spec.fn(&enc);

  EXPECT_EQ(input.data() + consumed_bytes, enc.next_in);
  EXPECT_EQ(trailing_bytes, enc.avail_in);
  EXPECT_THAT(std::span<const uint32_t>(enc.state->data_raw, total_samples),
              ElementsAreArray(expected));
}
FUZZ_TEST(EncodeAccessorsFuzzTest, RsiAccessorsMatchReferenceDecode)
    .WithDomains(
        fuzztest::InRange<size_t>(0, 6), fuzztest::InRange(1u, 64u),
        fuzztest::InRange(1u, 16u),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(1024),
        fuzztest::InRange<size_t>(0, 16));

}  // namespace
}  // namespace libaec
