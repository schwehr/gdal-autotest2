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
// FuzzTest suite for the libaec adaptive entropy encoder
// (third_party/libaec/src/encode.c, third_party/libaec/src/encode.h).
// Note: ENABLE_RSI_PADDING is disabled in google3, so AEC_PAD_RSI is a no-op
// during encoding. Never include src/decode.h here (colliding internal_state).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>  // NOLINT
#include <tuple>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/libaec/include/libaec.h"

// clang-format off
extern "C" {
#include "third_party/libaec/src/encode.h"
}  // extern "C"
// clang-format on

namespace libaec {
namespace {

using ::testing::AnyOf;
using ::testing::Each;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr uint8_t kCanaryByte = 0xA5;
constexpr size_t kCanarySize = 16;

uint32_t BytesPerSample(unsigned int bits_per_sample, unsigned int flags) {
  if (bits_per_sample > 16) {
    if (bits_per_sample <= 24 && (flags & AEC_DATA_3BYTE) != 0) {
      return 3;
    }
    return 4;
  }
  if (bits_per_sample > 8) {
    return 2;
  }
  return 1;
}

bool IsStandardBlockSize(unsigned int block_size) {
  return block_size == 8 || block_size == 16 || block_size == 32 ||
         block_size == 64;
}

bool IsValidEncodeConfig(unsigned int bits_per_sample, unsigned int block_size,
                         unsigned int rsi, unsigned int flags) {
  if (bits_per_sample == 0 || bits_per_sample > 32 || rsi == 0 || rsi > 4096) {
    return false;
  }
  if ((flags & AEC_NOT_ENFORCE) != 0) {
    if (block_size == 0 || block_size > 256 || (block_size & 1u) != 0) {
      return false;
    }
  } else if (!IsStandardBlockSize(block_size)) {
    return false;
  }
  if ((flags & AEC_RESTRICTED) != 0 && bits_per_sample > 4 &&
      bits_per_sample <= 8) {
    return false;
  }
  return true;
}

int ComputeExpectedIdLen(unsigned int bits_per_sample, unsigned int flags) {
  if (bits_per_sample > 16) return 5;
  if (bits_per_sample > 8) return 4;
  if ((flags & AEC_RESTRICTED) != 0) {
    return bits_per_sample <= 2 ? 1 : 2;
  }
  return 3;
}

unsigned int NormalizeRoundTripFlags(unsigned int bits_per_sample,
                                     unsigned int block_size,
                                     unsigned int flags) {
  // ENABLE_RSI_PADDING is disabled on encode in google3, so clear AEC_PAD_RSI
  // when decoding the resulting stream.
  flags &= ~static_cast<unsigned int>(AEC_PAD_RSI);
  if (!IsStandardBlockSize(block_size)) {
    flags |= AEC_NOT_ENFORCE;
  }
  if ((flags & AEC_RESTRICTED) != 0 && bits_per_sample > 4 &&
      bits_per_sample <= 8) {
    flags &= ~static_cast<unsigned int>(AEC_RESTRICTED);
  }
  return flags;
}

size_t MaxEncodedBufferSize(size_t input_bytes, unsigned int bits_per_sample,
                            unsigned int block_size, unsigned int flags) {
  const uint32_t bps = BytesPerSample(bits_per_sample, flags);
  const size_t num_samples = (input_bytes + bps - 1) / bps;
  const size_t num_blocks =
      std::max<size_t>(1, (num_samples + block_size - 1) / block_size);
  const size_t max_block_bytes =
      (5 + static_cast<size_t>(block_size) * bits_per_sample) / 8 + 16;
  return std::max(input_bytes * 2 + 256, num_blocks * max_block_bytes + 256);
}

bool RsiTriggersEncodeOffsetZeroFlushBug(unsigned int bits_per_sample,
                                         unsigned int block_size,
                                         unsigned int rsi, unsigned int flags,
                                         std::span<const uint32_t> raw_samples,
                                         size_t rsi_index) {
  // Upstream encode.c:493-498 checks `ready_to_capture_rsi && blocks_avail ==
  // 0` inside m_flush_block() without checking `!state->block_nonzero`. When
  // the second-to-last block in a completed RSI is all-zero and the final block
  // is non-zero, m_encode_zero() flushes before the final block is encoded and
  // captures the bit offset one block too early.
  if (rsi < 2) {
    return false;
  }
  const size_t samples_per_rsi = static_cast<size_t>(rsi) * block_size;
  const size_t rsi_start = rsi_index * samples_per_rsi;
  if (rsi_start + samples_per_rsi > raw_samples.size()) {
    return false;
  }
  const uint32_t mask = (bits_per_sample == 32)
                            ? 0xFFFFFFFFu
                            : ((uint32_t{1} << bits_per_sample) - 1u);
  const bool pp = (flags & AEC_DATA_PREPROCESS) != 0;
  auto is_zero_block = [&](size_t block_idx) {
    const size_t block_start = block_idx * block_size;
    for (size_t i = 0; i < block_size; ++i) {
      const size_t pos = block_start + i;
      const uint32_t cur = raw_samples[rsi_start + pos] & mask;
      if (!pp) {
        if (cur != 0) {
          return false;
        }
      } else if (pos > 0) {
        const uint32_t prev = raw_samples[rsi_start + pos - 1] & mask;
        if (cur != prev) {
          return false;
        }
      }
    }
    return true;
  };
  return is_zero_block(rsi - 2) && !is_zero_block(rsi - 1);
}

void AppendPackedSample(uint32_t sample, uint32_t bytes_per_sample, bool msb,
                        std::vector<uint8_t>& out) {
  for (uint32_t b = 0; b < bytes_per_sample; ++b) {
    const uint32_t shift = (msb ? (bytes_per_sample - 1 - b) : b) * 8;
    out.push_back(static_cast<uint8_t>((sample >> shift) & 0xFFu));
  }
}

std::pair<std::vector<uint8_t>, std::vector<uint8_t>> PackAndExpectedSamples(
    unsigned int bits_per_sample, unsigned int flags,
    std::span<const uint32_t> raw_samples) {
  const uint32_t bps = BytesPerSample(bits_per_sample, flags);
  const bool msb = (flags & AEC_DATA_MSB) != 0;
  const bool sign_extend =
      (flags & AEC_DATA_SIGNED) != 0 && (flags & AEC_DATA_PREPROCESS) != 0;
  const uint32_t mask = (bits_per_sample == 32)
                            ? 0xFFFFFFFFu
                            : ((uint32_t{1} << bits_per_sample) - 1u);
  const uint32_t sign_bit = uint32_t{1} << (bits_per_sample - 1);

  std::vector<uint8_t> packed;
  std::vector<uint8_t> expected;
  packed.reserve(raw_samples.size() * bps);
  expected.reserve(raw_samples.size() * bps);
  for (uint32_t raw : raw_samples) {
    const uint32_t sample = raw & mask;
    AppendPackedSample(sample, bps, msb, packed);
    const uint32_t decoded_sample =
        sign_extend ? ((sample ^ sign_bit) - sign_bit) : sample;
    AppendPackedSample(decoded_sample, bps, msb, expected);
  }
  return {std::move(packed), std::move(expected)};
}

std::vector<uint32_t> BuildPatternSamples(
    uint8_t pattern_kind, unsigned int bits_per_sample, unsigned int block_size,
    unsigned int rsi, std::span<const uint32_t> raw_samples) {
  const uint32_t mask = (bits_per_sample == 32)
                            ? 0xFFFFFFFFu
                            : ((uint32_t{1} << bits_per_sample) - 1u);
  const uint32_t base = raw_samples.empty() ? 0u : (raw_samples[0] & mask);
  std::vector<uint32_t> out;

  switch (pattern_kind % 5) {
    case 0:
      // Direct fuzzed samples.
      out.assign(raw_samples.begin(), raw_samples.end());
      break;
    case 1: {
      // Long constant/zero runs across segment boundary (64 blocks) and ROS.
      const size_t count = std::min<size_t>(
          std::max<size_t>(raw_samples.size(),
                           static_cast<size_t>(block_size) * 4),
          static_cast<size_t>(block_size) * std::min<unsigned int>(rsi, 72u));
      out.assign(count, base);
      break;
    }
    case 2: {
      // Alternating low-entropy pairs favoring Second Extension.
      const size_t count = std::max<size_t>(raw_samples.size(), block_size);
      out.reserve(count);
      for (size_t i = 0; i < count; ++i) {
        out.push_back((i & 1u) != 0 ? (base ^ 1u) : base);
      }
      break;
    }
    case 3: {
      // Smooth ramp exercising preprocess delta branches and splitting k
      // search.
      const size_t count = std::max<size_t>(raw_samples.size(), block_size * 2);
      out.reserve(count);
      for (size_t i = 0; i < count; ++i) {
        out.push_back((base + static_cast<uint32_t>(i * 7)) & mask);
      }
      break;
    }
    default: {
      // Alternating extremes forcing splitting turnaround & uncompressed
      // blocks.
      const size_t count = std::max<size_t>(raw_samples.size(), block_size * 2);
      out.reserve(count);
      for (size_t i = 0; i < count; ++i) {
        out.push_back((i & 1u) != 0 ? mask : 0u);
      }
      break;
    }
  }
  if (out.empty()) {
    out.push_back(0u);
  }
  return out;
}

auto EncodeFlagsDomain() {
  return fuzztest::BitFlagCombinationOf<unsigned int>({
      AEC_DATA_SIGNED,
      AEC_DATA_3BYTE,
      AEC_DATA_MSB,
      AEC_DATA_PREPROCESS,
      AEC_RESTRICTED,
      AEC_PAD_RSI,
      AEC_NOT_ENFORCE,
  });
}

auto EncodeFlagsNoPadDomain() {
  return fuzztest::BitFlagCombinationOf<unsigned int>({
      AEC_DATA_SIGNED,
      AEC_DATA_3BYTE,
      AEC_DATA_MSB,
      AEC_DATA_PREPROCESS,
      AEC_RESTRICTED,
      AEC_NOT_ENFORCE,
  });
}

std::vector<std::tuple<unsigned int, unsigned int, unsigned int, unsigned int,
                       uint8_t, std::vector<uint32_t>>>
GetEncodeRoundTripSeeds() {
  return {
      // Splitting search turnaround + copy64 emitblock_fs (> 63 bits) + uncomp.
      {16u, 4u, 12u, 0u, uint8_t{3}, {10, 4, 4096, 1, 65000, 65007}},
      // 70 blocks crossing 64-block ROS segment boundary with preprocessing.
      {8u,
       4u,
       70u,
       static_cast<unsigned int>(AEC_DATA_PREPROCESS),
       uint8_t{1},
       {42}},
      // 1-bit & 4-bit restricted modes (id_len == 1 and id_len == 2).
      {1u, 4u, 2u, static_cast<unsigned int>(AEC_RESTRICTED), uint8_t{2}, {0}},
      {4u,
       4u,
       2u,
       static_cast<unsigned int>(AEC_RESTRICTED | AEC_DATA_PREPROCESS),
       uint8_t{2},
       {2}},
      // 24-bit 3-byte MSB + signed preprocess.
      {24u,
       4u,
       2u,
       static_cast<unsigned int>(AEC_DATA_3BYTE | AEC_DATA_MSB |
                                 AEC_DATA_SIGNED | AEC_DATA_PREPROCESS),
       uint8_t{0},
       {0x123456u, 0x800001u, 0x7FFFFFu, 0x000000u, 0xFFFFFFu, 0x000010u,
        0x000020u, 0x000030u}},
      // 32-bit signed MSB + preprocess.
      {32u,
       32u,
       4u,
       static_cast<unsigned int>(AEC_DATA_MSB | AEC_DATA_SIGNED |
                                 AEC_DATA_PREPROCESS),
       uint8_t{4},
       {0}},
      // Minimal non-enforced block_size = 2 and wide block_size = 158.
      {8u,
       1u,
       1u,
       static_cast<unsigned int>(AEC_NOT_ENFORCE),
       uint8_t{0},
       {2, 3}},
      {8u,
       79u,
       1u,
       static_cast<unsigned int>(AEC_NOT_ENFORCE),
       uint8_t{3},
       {1}},
  };
}

void EncodeDecodeRoundTripsAllConfigs(
    unsigned int bits_per_sample, unsigned int half_block_size,
    unsigned int rsi, unsigned int flags, uint8_t pattern_kind,
    const std::vector<uint32_t>& raw_samples) {
  const unsigned int block_size = half_block_size * 2;
  const unsigned int enc_flags =
      NormalizeRoundTripFlags(bits_per_sample, block_size, flags);
  const std::vector<uint32_t> samples = BuildPatternSamples(
      pattern_kind, bits_per_sample, block_size, rsi, raw_samples);
  const auto [packed, expected] =
      PackAndExpectedSamples(bits_per_sample, enc_flags, samples);

  const size_t enc_cap = MaxEncodedBufferSize(packed.size(), bits_per_sample,
                                              block_size, enc_flags);
  std::vector<uint8_t> encoded(enc_cap + kCanarySize, kCanaryByte);
  aec_stream enc{};
  enc.bits_per_sample = bits_per_sample;
  enc.block_size = block_size;
  enc.rsi = rsi;
  enc.flags = enc_flags;
  enc.next_in = packed.data();
  enc.avail_in = packed.size();
  enc.next_out = encoded.data();
  enc.avail_out = enc_cap;
  ASSERT_EQ(AEC_OK, aec_buffer_encode(&enc));
  EXPECT_EQ(0u, enc.avail_in);
  EXPECT_LE(enc.total_out, enc_cap);
  EXPECT_THAT(std::span<const uint8_t>(encoded).subspan(enc_cap),
              Each(kCanaryByte));

  const std::span<const uint8_t> compressed =
      std::span<const uint8_t>(encoded).first(enc.total_out);
  EXPECT_THAT(compressed, Not(IsEmpty()));

  std::vector<uint8_t> decoded(expected.size() + kCanarySize, kCanaryByte);
  aec_stream dec{};
  dec.bits_per_sample = bits_per_sample;
  dec.block_size = block_size;
  dec.rsi = rsi;
  dec.flags = enc_flags;
  dec.next_in = compressed.data();
  dec.avail_in = compressed.size();
  dec.next_out = decoded.data();
  dec.avail_out = expected.size();
  ASSERT_EQ(AEC_OK, aec_buffer_decode(&dec));
  EXPECT_EQ(expected.size(), dec.total_out);
  EXPECT_THAT(std::span<const uint8_t>(decoded).first(expected.size()),
              ElementsAreArray(expected));
  EXPECT_THAT(std::span<const uint8_t>(decoded).subspan(expected.size()),
              Each(kCanaryByte));
}
FUZZ_TEST(EncodeFuzzTest, EncodeDecodeRoundTripsAllConfigs)
    // TODO(b/593837307): Expand half_block_size upper bound from 79
    // (block_size = 158) to 128 once upstream encode.c:assess_se_option()
    // (encode.c:396-416) rejects pairs with m > SE_TABLE_SIZE (90) instead of
    // emitting blocks that decode.c:568,601 rejects with AEC_DATA_ERROR.
    .WithDomains(fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 79u),
                 fuzztest::OneOf(fuzztest::InRange(1u, 32u),
                                 fuzztest::ElementOf<unsigned int>(
                                     {64u, 65u, 70u, 128u, 256u})),
                 EncodeFlagsNoPadDomain(), fuzztest::Arbitrary<uint8_t>(),
                 fuzztest::VectorOf(fuzztest::Arbitrary<uint32_t>())
                     .WithMinSize(1)
                     .WithMaxSize(512))
    .WithSeeds(GetEncodeRoundTripSeeds);

void StreamingEncodeMatchesBufferEncode(
    unsigned int bits_per_sample, unsigned int half_block_size,
    unsigned int rsi, unsigned int flags, size_t in_chunk_bytes,
    size_t out_chunk_bytes, bool flush_with_zero_out_first,
    const std::vector<uint32_t>& raw_samples) {
  const unsigned int block_size = half_block_size * 2;
  const unsigned int enc_flags =
      NormalizeRoundTripFlags(bits_per_sample, block_size, flags);
  const auto [packed, expected] =
      PackAndExpectedSamples(bits_per_sample, enc_flags, raw_samples);

  // 1. Reference single-shot buffer encode.
  std::vector<uint8_t> buffer_encoded(
      MaxEncodedBufferSize(packed.size(), bits_per_sample, block_size,
                           enc_flags),
      kCanaryByte);
  aec_stream ref_enc{};
  ref_enc.bits_per_sample = bits_per_sample;
  ref_enc.block_size = block_size;
  ref_enc.rsi = rsi;
  ref_enc.flags = enc_flags;
  ref_enc.next_in = packed.data();
  ref_enc.avail_in = packed.size();
  ref_enc.next_out = buffer_encoded.data();
  ref_enc.avail_out = buffer_encoded.size();
  ASSERT_EQ(AEC_OK, aec_buffer_encode(&ref_enc));
  buffer_encoded.resize(ref_enc.total_out);

  // 2. Streaming encode with arbitrary byte input/output chunk sizes.
  aec_stream enc{};
  enc.bits_per_sample = bits_per_sample;
  enc.block_size = block_size;
  enc.rsi = rsi;
  enc.flags = enc_flags;
  ASSERT_EQ(AEC_OK, aec_encode_init(&enc));
  absl::Cleanup end_stream = [&enc] {
    EXPECT_EQ(AEC_OK, aec_encode_end(&enc));
  };

  std::vector<uint8_t> stream_encoded;
  std::vector<uint8_t> out_buf(out_chunk_bytes + kCanarySize, kCanaryByte);
  uint8_t dummy_in = 0;
  size_t in_pos = 0;
  size_t pending_in = in_chunk_bytes;
  int guard = 0;

  while (in_pos < packed.size() && guard < 10000) {
    ++guard;
    const size_t avail_in = std::min(pending_in, packed.size() - in_pos);
    enc.next_in = packed.data() + in_pos;
    enc.avail_in = avail_in;
    enc.next_out = out_buf.data();
    enc.avail_out = out_chunk_bytes;
    ASSERT_EQ(AEC_OK, aec_encode(&enc, AEC_NO_FLUSH));

    const size_t in_used = avail_in - enc.avail_in;
    const size_t out_written = out_chunk_bytes - enc.avail_out;
    stream_encoded.insert(stream_encoded.end(), out_buf.data(),
                          out_buf.data() + out_written);
    EXPECT_THAT(std::span<const uint8_t>(out_buf).subspan(out_chunk_bytes),
                Each(kCanaryByte));
    in_pos += in_used;

    // If a sub-sample chunk was too small to consume one sample, widen the
    // available window on the next step; otherwise keep draining any pending
    // buffered block before feeding more input.
    if (in_used == 0 && enc.avail_out > 0) {
      pending_in = avail_in + in_chunk_bytes;
    } else {
      pending_in = in_chunk_bytes;
    }
    while (enc.avail_out == 0 && guard < 10000) {
      ++guard;
      enc.next_in = &dummy_in;
      enc.avail_in = 0;
      enc.next_out = out_buf.data();
      enc.avail_out = out_chunk_bytes;
      ASSERT_EQ(AEC_OK, aec_encode(&enc, AEC_NO_FLUSH));
      stream_encoded.insert(stream_encoded.end(), out_buf.data(),
                            out_buf.data() + (out_chunk_bytes - enc.avail_out));
      EXPECT_THAT(std::span<const uint8_t>(out_buf).subspan(out_chunk_bytes),
                  Each(kCanaryByte));
    }
  }
  ASSERT_EQ(packed.size(), in_pos);

  if (flush_with_zero_out_first) {
    enc.next_in = &dummy_in;
    enc.avail_in = 0;
    enc.next_out = out_buf.data();
    enc.avail_out = 0;
    ASSERT_EQ(AEC_OK, aec_encode(&enc, AEC_FLUSH));
  }

  for (int i = 0; i < 10000 && !enc.state->flushed; ++i) {
    enc.next_in = &dummy_in;
    enc.avail_in = 0;
    enc.next_out = out_buf.data();
    enc.avail_out = out_chunk_bytes;
    ASSERT_EQ(AEC_OK, aec_encode(&enc, AEC_FLUSH));
    stream_encoded.insert(stream_encoded.end(), out_buf.data(),
                          out_buf.data() + (out_chunk_bytes - enc.avail_out));
    EXPECT_THAT(std::span<const uint8_t>(out_buf).subspan(out_chunk_bytes),
                Each(kCanaryByte));
  }
  ASSERT_TRUE(enc.state->flushed);
  EXPECT_THAT(stream_encoded, ElementsAreArray(buffer_encoded));

  // 3. Verify lossless decode of the streaming output.
  std::vector<uint8_t> decoded(expected.size() + kCanarySize, kCanaryByte);
  aec_stream dec{};
  dec.bits_per_sample = bits_per_sample;
  dec.block_size = block_size;
  dec.rsi = rsi;
  dec.flags = enc_flags;
  dec.next_in = stream_encoded.data();
  dec.avail_in = stream_encoded.size();
  dec.next_out = decoded.data();
  dec.avail_out = expected.size();
  ASSERT_EQ(AEC_OK, aec_buffer_decode(&dec));
  EXPECT_THAT(std::span<const uint8_t>(decoded).first(expected.size()),
              ElementsAreArray(expected));
  EXPECT_THAT(std::span<const uint8_t>(decoded).subspan(expected.size()),
              Each(kCanaryByte));
}
FUZZ_TEST(EncodeFuzzTest, StreamingEncodeMatchesBufferEncode)
    .WithDomains(fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 32u),
                 fuzztest::InRange(1u, 8u), EncodeFlagsNoPadDomain(),
                 fuzztest::InRange<size_t>(1, 64),
                 fuzztest::InRange<size_t>(1, 128), fuzztest::Arbitrary<bool>(),
                 fuzztest::VectorOf(fuzztest::Arbitrary<uint32_t>())
                     .WithMinSize(1)
                     .WithMaxSize(256));

void EncodeAndDecodeOffsetsMatch(unsigned int bits_per_sample,
                                 unsigned int half_block_size, unsigned int rsi,
                                 unsigned int flags,
                                 const std::vector<uint32_t>& raw_samples) {
  const unsigned int block_size = half_block_size * 2;
  const unsigned int enc_flags =
      NormalizeRoundTripFlags(bits_per_sample, block_size, flags);
  const auto [packed, expected] =
      PackAndExpectedSamples(bits_per_sample, enc_flags, raw_samples);

  std::vector<uint8_t> encoded(
      MaxEncodedBufferSize(packed.size(), bits_per_sample, block_size,
                           enc_flags),
      kCanaryByte);
  std::vector<size_t> enc_offsets;
  {
    aec_stream enc{};
    enc.bits_per_sample = bits_per_sample;
    enc.block_size = block_size;
    enc.rsi = rsi;
    enc.flags = enc_flags;
    ASSERT_EQ(AEC_OK, aec_encode_init(&enc));
    absl::Cleanup end_stream = [&enc] {
      EXPECT_EQ(AEC_OK, aec_encode_end(&enc));
    };

    size_t count = 99;
    EXPECT_EQ(AEC_RSI_OFFSETS_ERROR, aec_encode_count_offsets(&enc, &count));
    EXPECT_EQ(0u, count);
    std::array<size_t, 2> dummy_buf{};
    EXPECT_EQ(AEC_RSI_OFFSETS_ERROR,
              aec_encode_get_offsets(&enc, dummy_buf.data(), dummy_buf.size()));

    ASSERT_EQ(AEC_OK, aec_encode_enable_offsets(&enc));
    EXPECT_EQ(AEC_RSI_OFFSETS_ERROR, aec_encode_enable_offsets(&enc));

    enc.next_in = packed.data();
    enc.avail_in = packed.size();
    enc.next_out = encoded.data();
    enc.avail_out = encoded.size();
    ASSERT_EQ(AEC_OK, aec_encode(&enc, AEC_FLUSH));
    encoded.resize(enc.total_out);

    ASSERT_EQ(AEC_OK, aec_encode_count_offsets(&enc, &count));
    ASSERT_GE(count, 1u);
    if (count > 1) {
      std::array<size_t, 1> too_small{};
      EXPECT_EQ(AEC_MEM_ERROR, aec_encode_get_offsets(&enc, too_small.data(),
                                                      too_small.size()));
    }
    enc_offsets.resize(count);
    ASSERT_EQ(AEC_OK, aec_encode_get_offsets(&enc, enc_offsets.data(),
                                             enc_offsets.size()));
    EXPECT_EQ(0u, enc_offsets.front());
    for (size_t i = 1; i < enc_offsets.size(); ++i) {
      EXPECT_GT(enc_offsets[i], enc_offsets[i - 1]);
    }
  }

  std::vector<uint8_t> decoded(expected.size() + kCanarySize, kCanaryByte);
  std::vector<size_t> dec_offsets;
  {
    aec_stream dec{};
    dec.bits_per_sample = bits_per_sample;
    dec.block_size = block_size;
    dec.rsi = rsi;
    dec.flags = enc_flags;
    ASSERT_EQ(AEC_OK, aec_decode_init(&dec));
    absl::Cleanup end_stream = [&dec] {
      EXPECT_EQ(AEC_OK, aec_decode_end(&dec));
    };
    ASSERT_EQ(AEC_OK, aec_decode_enable_offsets(&dec));
    dec.next_in = encoded.data();
    dec.avail_in = encoded.size();
    dec.next_out = decoded.data();
    dec.avail_out = expected.size();
    ASSERT_EQ(AEC_OK, aec_decode(&dec, AEC_FLUSH));
    EXPECT_THAT(std::span<const uint8_t>(decoded).first(expected.size()),
                ElementsAreArray(expected));

    size_t count = 0;
    ASSERT_EQ(AEC_OK, aec_decode_count_offsets(&dec, &count));
    dec_offsets.resize(count);
    ASSERT_EQ(AEC_OK, aec_decode_get_offsets(&dec, dec_offsets.data(),
                                             dec_offsets.size()));
  }

  ASSERT_EQ(dec_offsets.size(), enc_offsets.size());
  ASSERT_FALSE(enc_offsets.empty());
  EXPECT_EQ(0u, enc_offsets[0]);
  EXPECT_EQ(0u, dec_offsets[0]);
  for (size_t r = 0; r + 1 < dec_offsets.size(); ++r) {
    if (RsiTriggersEncodeOffsetZeroFlushBug(bits_per_sample, block_size, rsi,
                                            enc_flags, raw_samples, r)) {
      // TODO(b/593837290): Expect exact equality once upstream encode.c:493-498
      // checks `!state->block_nonzero` before capturing the RSI offset.
      EXPECT_GT(enc_offsets[r + 1], enc_offsets[r]);
      EXPECT_LT(enc_offsets[r + 1], dec_offsets[r + 1]);
    } else {
      EXPECT_EQ(dec_offsets[r + 1], enc_offsets[r + 1]);
    }
  }
}
FUZZ_TEST(EncodeFuzzTest, EncodeAndDecodeOffsetsMatch)
    .WithDomains(fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 32u),
                 fuzztest::InRange(1u, 8u), EncodeFlagsNoPadDomain(),
                 fuzztest::VectorOf(fuzztest::Arbitrary<uint32_t>())
                     .WithMinSize(1)
                     .WithMaxSize(512));

void EncodeHandlesArbitraryUnmaskedBytesAndSmallOutputs(
    unsigned int bits_per_sample, unsigned int half_block_size,
    unsigned int rsi, unsigned int flags, size_t output_size,
    const std::vector<uint8_t>& raw_bytes) {
  const unsigned int block_size = half_block_size * 2;
  uint8_t dummy_in = 0;
  std::vector<uint8_t> out(output_size + kCanarySize, kCanaryByte);

  aec_stream enc{};
  enc.bits_per_sample = bits_per_sample;
  enc.block_size = block_size;
  enc.rsi = rsi;
  enc.flags = flags;
  enc.next_in = raw_bytes.empty() ? &dummy_in : raw_bytes.data();
  enc.avail_in = raw_bytes.size();
  enc.next_out = out.data();
  enc.avail_out = output_size;

  const int status = aec_buffer_encode(&enc);
  if (!IsValidEncodeConfig(bits_per_sample, block_size, rsi, flags)) {
    EXPECT_EQ(AEC_CONF_ERROR, status);
  } else {
    EXPECT_THAT(status, AnyOf(AEC_OK, AEC_STREAM_ERROR));
    EXPECT_LE(enc.total_in, raw_bytes.size());
    EXPECT_LE(enc.total_out, output_size);

    // ENABLE_RSI_PADDING is disabled in google3, so toggling AEC_PAD_RSI must
    // produce identical encoder output and status.
    std::vector<uint8_t> out_toggled(output_size + kCanarySize, kCanaryByte);
    aec_stream enc2{};
    enc2.bits_per_sample = bits_per_sample;
    enc2.block_size = block_size;
    enc2.rsi = rsi;
    enc2.flags = flags ^ static_cast<unsigned int>(AEC_PAD_RSI);
    enc2.next_in = raw_bytes.empty() ? &dummy_in : raw_bytes.data();
    enc2.avail_in = raw_bytes.size();
    enc2.next_out = out_toggled.data();
    enc2.avail_out = output_size;
    EXPECT_EQ(status, aec_buffer_encode(&enc2));
    EXPECT_EQ(enc.total_out, enc2.total_out);
    EXPECT_THAT(
        std::span<const uint8_t>(out).first(enc.total_out),
        ElementsAreArray(
            std::span<const uint8_t>(out_toggled).first(enc2.total_out)));
  }
  EXPECT_THAT(std::span<const uint8_t>(out).subspan(output_size),
              Each(kCanaryByte));
}
FUZZ_TEST(EncodeFuzzTest, EncodeHandlesArbitraryUnmaskedBytesAndSmallOutputs)
    .WithDomains(
        fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 64u),
        // TODO(b/593836514): Widen rsi domain to include >= 64 once upstream
        // encode.c:868-870 sizes cds_len for 63-block zero runs in buffered
        // mode.
        fuzztest::InRange(1u, 16u), EncodeFlagsDomain(),
        fuzztest::InRange<size_t>(0, 2048),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(2048));

void EncodeInitValidatesConfigurationParameters(unsigned int bits_per_sample,
                                                unsigned int block_size,
                                                unsigned int rsi,
                                                unsigned int flags) {
  aec_stream enc{};
  enc.bits_per_sample = bits_per_sample;
  enc.block_size = block_size;
  enc.rsi = rsi;
  enc.flags = flags;

  const int status = aec_encode_init(&enc);
  if (!IsValidEncodeConfig(bits_per_sample, block_size, rsi, flags)) {
    EXPECT_EQ(AEC_CONF_ERROR, status);
    return;
  }

  ASSERT_EQ(AEC_OK, status);
  absl::Cleanup end_stream = [&enc] {
    EXPECT_EQ(AEC_OK, aec_encode_end(&enc));
  };
  ASSERT_NE(nullptr, enc.state);
  const int expected_id_len = ComputeExpectedIdLen(bits_per_sample, flags);
  const uint32_t expected_bps = BytesPerSample(bits_per_sample, flags);
  EXPECT_EQ(expected_id_len, enc.state->id_len);
  EXPECT_EQ(expected_bps, enc.state->bytes_per_sample);
  EXPECT_EQ((1 << expected_id_len) - 3, enc.state->kmax);
  EXPECT_EQ(static_cast<uint32_t>(rsi) * block_size * expected_bps,
            enc.state->rsi_len);
}
FUZZ_TEST(EncodeFuzzTest, EncodeInitValidatesConfigurationParameters)
    .WithDomains(fuzztest::OneOf(fuzztest::InRange(0u, 34u),
                                 fuzztest::Arbitrary<unsigned int>()),
                 fuzztest::OneOf(fuzztest::InRange(0u, 260u),
                                 fuzztest::Arbitrary<unsigned int>()),
                 fuzztest::OneOf(fuzztest::InRange(0u, 4100u),
                                 fuzztest::Arbitrary<unsigned int>()),
                 EncodeFlagsDomain());

TEST(EncodeFuzzTest, KnownUpstreamSeTableOverflowOnWideBlock) {
  // Pins b/593837307 (upstream encode.c:396-416, assess_se_option): with
  // block_size = 160 and 4-bit samples {13, 0, ...}, se_len = 172 < split_k0 =
  // 173 < uncomp = 640, so encode chooses Second Extension with pair index m =
  // 91 > SE_TABLE_SIZE (90) and decode.c:568,601 returns AEC_DATA_ERROR.
  std::vector<uint8_t> input(160, 0);
  input[0] = 13;
  std::vector<uint8_t> encoded(1024, kCanaryByte);
  aec_stream enc{};
  enc.bits_per_sample = 4;
  enc.block_size = 160;
  enc.rsi = 1;
  enc.flags = AEC_NOT_ENFORCE;
  enc.next_in = input.data();
  enc.avail_in = input.size();
  enc.next_out = encoded.data();
  enc.avail_out = encoded.size();
  ASSERT_EQ(AEC_OK, aec_buffer_encode(&enc));

  std::vector<uint8_t> decoded(input.size(), kCanaryByte);
  aec_stream dec{};
  dec.bits_per_sample = 4;
  dec.block_size = 160;
  dec.rsi = 1;
  dec.flags = AEC_NOT_ENFORCE;
  dec.next_in = encoded.data();
  dec.avail_in = enc.total_out;
  dec.next_out = decoded.data();
  dec.avail_out = decoded.size();
  EXPECT_EQ(AEC_DATA_ERROR, aec_buffer_decode(&dec));
}

TEST(EncodeFuzzTest, KnownUpstreamEncodeOffsetZeroFlushBug) {
  // Pins b/593837290 (upstream encode.c:493-498, m_flush_block): with
  // block_size = 2 and rsi = 4, block 2 is {0, 0} and block 3 is {1, 1}.
  // m_flush_block() runs after flushing block 2 while blocks_avail == 0 and
  // block_nonzero == 1, recording offset 83 instead of the true RSI end offset
  // 92.
  const std::vector<uint32_t> raw_samples = {1, 1, 1, 2147483647u, 0, 0, 1, 1};
  const unsigned int flags = AEC_NOT_ENFORCE | AEC_DATA_SIGNED | AEC_DATA_MSB;
  const auto [packed, expected] =
      PackAndExpectedSamples(31, flags, raw_samples);

  std::vector<uint8_t> encoded(256, kCanaryByte);
  aec_stream enc{};
  enc.bits_per_sample = 31;
  enc.block_size = 2;
  enc.rsi = 4;
  enc.flags = flags;
  ASSERT_EQ(AEC_OK, aec_encode_init(&enc));
  absl::Cleanup end_enc = [&enc] { EXPECT_EQ(AEC_OK, aec_encode_end(&enc)); };
  ASSERT_EQ(AEC_OK, aec_encode_enable_offsets(&enc));
  enc.next_in = packed.data();
  enc.avail_in = packed.size();
  enc.next_out = encoded.data();
  enc.avail_out = encoded.size();
  ASSERT_EQ(AEC_OK, aec_encode(&enc, AEC_FLUSH));

  std::array<size_t, 2> enc_offsets{};
  ASSERT_EQ(AEC_OK, aec_encode_get_offsets(&enc, enc_offsets.data(),
                                           enc_offsets.size()));

  std::vector<uint8_t> decoded(expected.size(), kCanaryByte);
  aec_stream dec{};
  dec.bits_per_sample = 31;
  dec.block_size = 2;
  dec.rsi = 4;
  dec.flags = flags;
  ASSERT_EQ(AEC_OK, aec_decode_init(&dec));
  absl::Cleanup end_dec = [&dec] { EXPECT_EQ(AEC_OK, aec_decode_end(&dec)); };
  ASSERT_EQ(AEC_OK, aec_decode_enable_offsets(&dec));
  dec.next_in = encoded.data();
  dec.avail_in = enc.total_out;
  dec.next_out = decoded.data();
  dec.avail_out = decoded.size();
  ASSERT_EQ(AEC_OK, aec_decode(&dec, AEC_FLUSH));

  std::array<size_t, 2> dec_offsets{};
  ASSERT_EQ(AEC_OK, aec_decode_get_offsets(&dec, dec_offsets.data(),
                                           dec_offsets.size()));
  EXPECT_EQ(83u, enc_offsets[1]);
  EXPECT_EQ(92u, dec_offsets[1]);
}

}  // namespace
}  // namespace libaec
