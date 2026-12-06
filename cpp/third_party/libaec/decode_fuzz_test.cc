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
// FuzzTest suite for the libaec adaptive entropy decoder, seeking, and range
// decoding (third_party/libaec/src/decode.c, third_party/libaec/src/decode.h).
// Never include src/encode.h here (colliding struct internal_state).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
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
#include "third_party/libaec/src/decode.h"
}  // extern "C"
// clang-format on

namespace libaec {
namespace {

using ::testing::AnyOf;
using ::testing::Each;
using ::testing::ElementsAreArray;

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

bool IsValidCommonConfig(unsigned int bits_per_sample, unsigned int block_size,
                         unsigned int rsi, unsigned int flags) {
  if (bits_per_sample == 0 || bits_per_sample > 32 || rsi == 0 || rsi > 4096 ||
      block_size == 0 || block_size > 256 || (block_size & 1u) != 0) {
    return false;
  }
  if ((flags & AEC_RESTRICTED) != 0 && bits_per_sample > 4 &&
      bits_per_sample <= 8) {
    return false;
  }
  return true;
}

bool IsStandardBlockSize(unsigned int block_size) {
  return block_size == 8 || block_size == 16 || block_size == 32 ||
         block_size == 64;
}

unsigned int NormalizeEncodeFlags(unsigned int bits_per_sample,
                                  unsigned int block_size, unsigned int flags) {
  // ENABLE_RSI_PADDING is disabled on encode in google3, so clear AEC_PAD_RSI
  // when encoding valid reference streams for decoder round-trips.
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

// MSB-first bit writer for synthesizing exact CCSDS 121.0-B-3 bitstreams.
class BitWriter {
 public:
  void WriteBits(uint32_t value, int bit_count) {
    for (int i = bit_count - 1; i >= 0; --i) {
      current_ = static_cast<uint8_t>((current_ << 1) | ((value >> i) & 1u));
      if (++bits_in_current_ == 8) {
        bytes_.push_back(current_);
        current_ = 0;
        bits_in_current_ = 0;
      }
    }
  }

  void WriteZeroes(size_t count) {
    for (size_t i = 0; i < count; ++i) {
      WriteBits(0, 1);
    }
  }

  void PadToByte() {
    if (bits_in_current_ > 0) {
      current_ = static_cast<uint8_t>(current_ << (8 - bits_in_current_));
      bytes_.push_back(current_);
      current_ = 0;
      bits_in_current_ = 0;
    }
  }

  std::vector<uint8_t> Finish() {
    PadToByte();
    return bytes_;
  }

 private:
  std::vector<uint8_t> bytes_;
  uint8_t current_ = 0;
  int bits_in_current_ = 0;
};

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

std::vector<uint8_t> EncodeForSeed(unsigned int bits_per_sample,
                                   unsigned int block_size, unsigned int rsi,
                                   unsigned int flags,
                                   std::span<const uint8_t> input) {
  std::vector<uint8_t> encoded(
      MaxEncodedBufferSize(input.size(), bits_per_sample, block_size, flags),
      kCanaryByte);
  uint8_t dummy_in = 0;
  aec_stream enc{};
  enc.bits_per_sample = bits_per_sample;
  enc.block_size = block_size;
  enc.rsi = rsi;
  enc.flags = flags;
  enc.next_in = input.empty() ? &dummy_in : input.data();
  enc.avail_in = input.size();
  enc.next_out = encoded.data();
  enc.avail_out = encoded.size();
  EXPECT_EQ(AEC_OK, aec_buffer_encode(&enc));
  encoded.resize(enc.total_out);
  return encoded;
}

auto AecFlagsDomain() {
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

auto RsiDomain() {
  return fuzztest::OneOf(
      fuzztest::InRange(1u, 32u),
      fuzztest::ElementOf<unsigned int>({64u, 65u, 128u, 4096u}));
}

std::vector<std::tuple<unsigned int, unsigned int, unsigned int, unsigned int,
                       size_t, std::vector<uint8_t>>>
GetDecodeBufferSeeds() {
  std::vector<std::tuple<unsigned int, unsigned int, unsigned int, unsigned int,
                         size_t, std::vector<uint8_t>>>
      seeds;

  // 1. Multi-mode 16-bit encoded stream (zero blocks, SE, split k=0 & k>0,
  // uncompressed, ROS).
  {
    std::vector<uint8_t> raw16;
    auto push16 = [&raw16](uint16_t v) {
      raw16.push_back(static_cast<uint8_t>(v & 0xFFu));
      raw16.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    };
    for (int i = 0; i < 16; ++i) push16(0);
    for (int i = 0; i < 8; ++i) push16(static_cast<uint16_t>(i & 1));
    for (int i = 0; i < 48; ++i) push16(0);
    push16(400);
    for (int i = 1; i < 8; ++i) push16(1);
    for (int i = 0; i < 8; ++i) push16(static_cast<uint16_t>(i * 7919u));
    for (int i = 0; i < 40; ++i) push16(0);
    seeds.emplace_back(16u, 4u, 16u, static_cast<unsigned int>(0), raw16.size(),
                       EncodeForSeed(16u, 8u, 16u, 0u, raw16));
    seeds.emplace_back(
        16u, 4u, 16u, static_cast<unsigned int>(AEC_DATA_PREPROCESS),
        raw16.size(), EncodeForSeed(16u, 8u, 16u, AEC_DATA_PREPROCESS, raw16));
    // Partial avail_out (< bytes_per_sample) triggering AEC_MEM_ERROR flush.
    seeds.emplace_back(
        16u, 4u, 16u, static_cast<unsigned int>(AEC_DATA_PREPROCESS), size_t{1},
        EncodeForSeed(16u, 8u, 16u, AEC_DATA_PREPROCESS, raw16));
  }

  // 2. 2-bit restricted, 24-bit 3-byte MSB, 32-bit signed preprocessed.
  {
    const std::vector<uint8_t> raw2 = {0, 1, 0, 1, 0, 1, 0, 1,
                                       2, 3, 2, 3, 2, 3, 2, 3};
    seeds.emplace_back(2u, 4u, 2u, static_cast<unsigned int>(AEC_RESTRICTED),
                       raw2.size(),
                       EncodeForSeed(2u, 8u, 2u, AEC_RESTRICTED, raw2));

    std::vector<uint8_t> raw24(16 * 3, 0x22);
    seeds.emplace_back(
        24u, 4u, 2u,
        static_cast<unsigned int>(AEC_DATA_3BYTE | AEC_DATA_MSB |
                                  AEC_DATA_PREPROCESS),
        raw24.size(),
        EncodeForSeed(24u, 8u, 2u,
                      AEC_DATA_3BYTE | AEC_DATA_MSB | AEC_DATA_PREPROCESS,
                      raw24));

    std::vector<uint8_t> raw32(16 * 4, 0x80);
    seeds.emplace_back(
        32u, 4u, 2u,
        static_cast<unsigned int>(AEC_DATA_SIGNED | AEC_DATA_PREPROCESS),
        raw32.size(),
        EncodeForSeed(32u, 8u, 2u, AEC_DATA_SIGNED | AEC_DATA_PREPROCESS,
                      raw32));
  }

  // 3. Synthesized AEC_PAD_RSI two-RSI stream.
  {
    BitWriter writer;
    for (int rsi_idx = 0; rsi_idx < 2; ++rsi_idx) {
      writer.WriteBits(0b111, 3);
      for (int s = 0; s < 8; ++s) {
        writer.WriteBits(static_cast<uint32_t>((rsi_idx * 16 + s) & 0xFF), 8);
      }
      writer.PadToByte();
    }
    seeds.emplace_back(8u, 4u, 1u, static_cast<unsigned int>(AEC_PAD_RSI),
                       size_t{16}, writer.Finish());
  }

  // 4. Corrupt Second Extension (> SE_TABLE_SIZE), truncated split binary
  // part, and zero-block count overflowing RSI.
  {
    BitWriter bad_se;
    bad_se.WriteBits(0b000, 3);
    bad_se.WriteBits(1, 1);
    bad_se.WriteZeroes(SE_TABLE_SIZE + 5);
    bad_se.WriteBits(1, 1);
    std::vector<uint8_t> bad_se_bytes = bad_se.Finish();
    bad_se_bytes.resize(64, 0x00);
    seeds.emplace_back(8u, 4u, 1u, 0u, size_t{64}, std::move(bad_se_bytes));

    BitWriter short_split;
    short_split.WriteBits(14, 4);
    std::vector<uint8_t> short_split_bytes = short_split.Finish();
    short_split_bytes.resize(96, 0x00);
    seeds.emplace_back(9u, 32u, 1u, 0u, size_t{128},
                       std::move(short_split_bytes));

    BitWriter bad_zero;
    bad_zero.WriteBits(0b000, 3);
    bad_zero.WriteBits(0, 1);
    bad_zero.WriteZeroes(6);
    bad_zero.WriteBits(1, 1);
    seeds.emplace_back(8u, 4u, 2u, 0u, size_t{16}, bad_zero.Finish());
  }

  return seeds;
}

void DecodeBufferHandlesArbitraryBytes(unsigned int bits_per_sample,
                                       unsigned int half_block_size,
                                       unsigned int rsi, unsigned int flags,
                                       size_t output_size,
                                       const std::vector<uint8_t>& input) {
  const unsigned int block_size = half_block_size * 2;
  const uint32_t bps = BytesPerSample(bits_per_sample, flags);

  std::vector<uint8_t> output(output_size + kCanarySize, kCanaryByte);
  uint8_t dummy_in = 0;

  aec_stream dec{};
  dec.bits_per_sample = bits_per_sample;
  dec.block_size = block_size;
  dec.rsi = rsi;
  dec.flags = flags;
  dec.next_in = input.empty() ? &dummy_in : input.data();
  dec.avail_in = input.size();
  dec.next_out = output.data();
  dec.avail_out = output_size;

  const int status = aec_buffer_decode(&dec);
  if (!IsValidCommonConfig(bits_per_sample, block_size, rsi, flags)) {
    EXPECT_EQ(AEC_CONF_ERROR, status);
  } else {
    EXPECT_THAT(status, AnyOf(AEC_OK, AEC_DATA_ERROR, AEC_MEM_ERROR));
    EXPECT_LE(dec.total_in, input.size());
    EXPECT_LE(dec.total_out, output_size);
    if (status == AEC_OK) {
      EXPECT_EQ(0u, dec.total_out % bps);
    } else if (status == AEC_MEM_ERROR && output_size > 0) {
      EXPECT_GT(dec.avail_out, 0u);
      EXPECT_LT(dec.avail_out, bps);
    }
  }
  EXPECT_THAT(std::span<const uint8_t>(output).subspan(output_size),
              Each(kCanaryByte));
}
FUZZ_TEST(DecodeFuzzTest, DecodeBufferHandlesArbitraryBytes)
    .WithDomains(
        fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 128u), RsiDomain(),
        AecFlagsDomain(), fuzztest::InRange<size_t>(0, 4096),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(4096))
    .WithSeeds(GetDecodeBufferSeeds);

std::vector<std::tuple<unsigned int, unsigned int, unsigned int, unsigned int,
                       size_t, size_t, size_t, bool, std::vector<uint8_t>>>
GetStreamingDecodeSeeds() {
  std::vector<std::tuple<unsigned int, unsigned int, unsigned int, unsigned int,
                         size_t, size_t, size_t, bool, std::vector<uint8_t>>>
      seeds;

  // 1-byte-in / 1-sample-out over a valid multi-mode 16-bit stream with
  // offsets.
  std::vector<uint8_t> raw16(16 * 2, 0x05);
  seeds.emplace_back(16u, 4u, 2u,
                     static_cast<unsigned int>(AEC_DATA_PREPROCESS), size_t{1},
                     size_t{2}, raw16.size(), true,
                     EncodeForSeed(16u, 8u, 2u, AEC_DATA_PREPROCESS, raw16));

  // Corrupt SE stream forcing sticky m_error across subsequent aec_decode
  // calls.
  BitWriter bad_se;
  bad_se.WriteBits(0b000, 3);
  bad_se.WriteBits(1, 1);
  bad_se.WriteZeroes(SE_TABLE_SIZE + 5);
  bad_se.WriteBits(1, 1);
  std::vector<uint8_t> bad_bytes = bad_se.Finish();
  bad_bytes.resize(64, 0x00);
  seeds.emplace_back(8u, 4u, 1u, 0u, size_t{1}, size_t{8}, size_t{64}, false,
                     std::move(bad_bytes));

  return seeds;
}

void StreamingDecodeArbitraryBytesNeverCrashesAndErrorIsSticky(
    unsigned int bits_per_sample, unsigned int half_block_size,
    unsigned int rsi, unsigned int flags, size_t in_chunk_size,
    size_t out_chunk_size, size_t total_out_limit, bool enable_offsets,
    const std::vector<uint8_t>& input) {
  const unsigned int block_size = half_block_size * 2;
  aec_stream dec{};
  dec.bits_per_sample = bits_per_sample;
  dec.block_size = block_size;
  dec.rsi = rsi;
  dec.flags = flags;

  const int init_status = aec_decode_init(&dec);
  if (!IsValidCommonConfig(bits_per_sample, block_size, rsi, flags)) {
    EXPECT_EQ(AEC_CONF_ERROR, init_status);
    return;
  }
  ASSERT_EQ(AEC_OK, init_status);
  absl::Cleanup end_stream = [&dec] {
    EXPECT_EQ(AEC_OK, aec_decode_end(&dec));
  };

  size_t count = 99;
  std::array<size_t, 4> unused_offsets{};
  if (!enable_offsets) {
    EXPECT_EQ(AEC_RSI_OFFSETS_ERROR, aec_decode_count_offsets(&dec, &count));
    EXPECT_EQ(0u, count);
    EXPECT_EQ(AEC_RSI_OFFSETS_ERROR,
              aec_decode_get_offsets(&dec, unused_offsets.data(),
                                     unused_offsets.size()));
  } else {
    ASSERT_EQ(AEC_OK, aec_decode_enable_offsets(&dec));
    EXPECT_EQ(AEC_RSI_OFFSETS_ERROR, aec_decode_enable_offsets(&dec));
  }

  std::vector<uint8_t> output(total_out_limit + kCanarySize, kCanaryByte);
  uint8_t dummy_byte = 0;
  size_t in_pos = 0;
  size_t out_pos = 0;
  int idle_steps = 0;
  int last_status = AEC_OK;

  while (out_pos < total_out_limit && idle_steps < 8) {
    const size_t avail_in = std::min(in_chunk_size, input.size() - in_pos);
    const size_t avail_out =
        std::min(out_chunk_size, total_out_limit - out_pos);
    dec.next_in = (avail_in == 0) ? &dummy_byte : (input.data() + in_pos);
    dec.avail_in = avail_in;
    dec.next_out = output.data() + out_pos;
    dec.avail_out = avail_out;

    last_status = aec_decode(&dec, AEC_NO_FLUSH);
    if (last_status == AEC_DATA_ERROR) {
      // Sticky error state must reject subsequent decode attempts rather than
      // overrunning rsi_buffer.
      dec.next_in = &dummy_byte;
      dec.avail_in = 1;
      dec.next_out = output.data() + out_pos;
      dec.avail_out = avail_out;
      EXPECT_EQ(AEC_DATA_ERROR, aec_decode(&dec, AEC_FLUSH));
      break;
    }
    EXPECT_THAT(last_status, AnyOf(AEC_OK, AEC_MEM_ERROR));

    const size_t in_used = avail_in - dec.avail_in;
    const size_t out_written = avail_out - dec.avail_out;
    in_pos += in_used;
    out_pos += out_written;
    if (last_status == AEC_MEM_ERROR) {
      break;
    }
    idle_steps = (in_used == 0 && out_written == 0) ? (idle_steps + 1) : 0;
  }

  if (enable_offsets) {
    ASSERT_EQ(AEC_OK, aec_decode_count_offsets(&dec, &count));
    ASSERT_GE(count, 1u);
    if (count > 1) {
      std::array<size_t, 1> tiny_offsets{};
      EXPECT_EQ(AEC_MEM_ERROR, aec_decode_get_offsets(&dec, tiny_offsets.data(),
                                                      tiny_offsets.size()));
    }
    std::vector<size_t> offsets(count);
    ASSERT_EQ(AEC_OK,
              aec_decode_get_offsets(&dec, offsets.data(), offsets.size()));
    EXPECT_EQ(0u, offsets[0]);
  }
  EXPECT_THAT(std::span<const uint8_t>(output).subspan(total_out_limit),
              Each(kCanaryByte));
}
FUZZ_TEST(DecodeFuzzTest,
          StreamingDecodeArbitraryBytesNeverCrashesAndErrorIsSticky)
    .WithDomains(
        fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 128u), RsiDomain(),
        AecFlagsDomain(), fuzztest::InRange<size_t>(1, 64),
        fuzztest::InRange<size_t>(1, 128), fuzztest::InRange<size_t>(0, 4096),
        fuzztest::Arbitrary<bool>(),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(4096))
    .WithSeeds(GetStreamingDecodeSeeds);

void DecodeSeekAndRangeMatchFullDecode(unsigned int bits_per_sample,
                                       unsigned int half_block_size,
                                       unsigned int rsi, unsigned int flags,
                                       const std::vector<uint32_t>& raw_samples,
                                       size_t in_chunk_size,
                                       size_t out_chunk_samples,
                                       size_t seek_rsi_index, size_t range_pos,
                                       size_t range_size) {
  const unsigned int block_size = half_block_size * 2;
  const unsigned int enc_flags =
      NormalizeEncodeFlags(bits_per_sample, block_size, flags);
  const uint32_t bps = BytesPerSample(bits_per_sample, enc_flags);

  const auto [packed, expected] =
      PackAndExpectedSamples(bits_per_sample, enc_flags, raw_samples);
  const std::vector<uint8_t> encoded =
      EncodeForSeed(bits_per_sample, block_size, rsi, enc_flags, packed);

  // 1. Full decode with RSI offsets enabled.
  std::vector<uint8_t> full_decoded(expected.size() + kCanarySize, kCanaryByte);
  std::vector<size_t> offsets;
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
    dec.next_out = full_decoded.data();
    dec.avail_out = expected.size();
    ASSERT_EQ(AEC_OK, aec_decode(&dec, AEC_FLUSH));
    EXPECT_EQ(expected.size(), dec.total_out);
    EXPECT_THAT(std::span<const uint8_t>(full_decoded).first(expected.size()),
                ElementsAreArray(expected));
    EXPECT_THAT(std::span<const uint8_t>(full_decoded).subspan(expected.size()),
                Each(kCanaryByte));

    size_t count = 0;
    ASSERT_EQ(AEC_OK, aec_decode_count_offsets(&dec, &count));
    ASSERT_GE(count, 1u);
    offsets.resize(count);
    ASSERT_EQ(AEC_OK,
              aec_decode_get_offsets(&dec, offsets.data(), offsets.size()));
    EXPECT_EQ(0u, offsets[0]);
    for (size_t i = 1; i < offsets.size(); ++i) {
      EXPECT_GT(offsets[i], offsets[i - 1]);
    }
  }

  // 2. Chunked streaming decode must match full decode byte-for-byte.
  {
    aec_stream slow{};
    slow.bits_per_sample = bits_per_sample;
    slow.block_size = block_size;
    slow.rsi = rsi;
    slow.flags = enc_flags;
    ASSERT_EQ(AEC_OK, aec_decode_init(&slow));
    absl::Cleanup end_slow = [&slow] {
      EXPECT_EQ(AEC_OK, aec_decode_end(&slow));
    };
    std::vector<uint8_t> slow_out(expected.size() + kCanarySize, kCanaryByte);
    const size_t out_chunk_bytes = out_chunk_samples * bps;
    size_t in_pos = 0;
    size_t out_pos = 0;
    int idle_steps = 0;
    uint8_t dummy = 0;
    while (out_pos < expected.size() && idle_steps < 16) {
      const size_t in_chunk = std::min(in_chunk_size, encoded.size() - in_pos);
      const size_t out_chunk =
          std::min(out_chunk_bytes, expected.size() - out_pos);
      slow.next_in = (in_chunk == 0) ? &dummy : (encoded.data() + in_pos);
      slow.avail_in = in_chunk;
      slow.next_out = slow_out.data() + out_pos;
      slow.avail_out = out_chunk;
      ASSERT_EQ(AEC_OK, aec_decode(&slow, AEC_NO_FLUSH));
      const size_t in_used = in_chunk - slow.avail_in;
      const size_t out_written = out_chunk - slow.avail_out;
      in_pos += in_used;
      out_pos += out_written;
      idle_steps = (in_used == 0 && out_written == 0) ? (idle_steps + 1) : 0;
    }
    EXPECT_EQ(expected.size(), out_pos);
    EXPECT_THAT(std::span<const uint8_t>(slow_out).first(expected.size()),
                ElementsAreArray(expected));
    EXPECT_THAT(std::span<const uint8_t>(slow_out).subspan(expected.size()),
                Each(kCanaryByte));
  }

  // 3. Seek to a valid RSI offset and decode the exact suffix.
  const size_t rsi_bytes = static_cast<size_t>(rsi) * block_size * bps;
  const size_t max_valid_rsi = (expected.size() - 1) / rsi_bytes;
  const size_t target_rsi =
      seek_rsi_index % std::min(offsets.size(), max_valid_rsi + 1);
  {
    const size_t start_byte = target_rsi * rsi_bytes;
    const size_t tail_len = expected.size() - start_byte;
    std::vector<uint8_t> tail(tail_len + kCanarySize, kCanaryByte);
    aec_stream seek_dec{};
    seek_dec.bits_per_sample = bits_per_sample;
    seek_dec.block_size = block_size;
    seek_dec.rsi = rsi;
    seek_dec.flags = enc_flags;
    ASSERT_EQ(AEC_OK, aec_decode_init(&seek_dec));
    absl::Cleanup end_seek = [&seek_dec] {
      EXPECT_EQ(AEC_OK, aec_decode_end(&seek_dec));
    };
    seek_dec.next_in = encoded.data();
    seek_dec.avail_in = encoded.size();
    seek_dec.next_out = tail.data();
    seek_dec.avail_out = tail_len;
    ASSERT_EQ(AEC_OK, aec_buffer_seek(&seek_dec, offsets[target_rsi]));
    ASSERT_EQ(AEC_OK, aec_decode(&seek_dec, AEC_FLUSH));
    EXPECT_EQ(tail_len, seek_dec.total_out);
    EXPECT_THAT(std::span<const uint8_t>(tail).first(tail_len),
                ElementsAreArray(std::span<const uint8_t>(expected).subspan(
                    start_byte, tail_len)));
    EXPECT_THAT(std::span<const uint8_t>(tail).subspan(tail_len),
                Each(kCanaryByte));
  }

  // 4. Range decode an arbitrary sub-slice inside [0, expected.size()).
  {
    const size_t pos = range_pos % expected.size();
    const size_t len = range_size % (expected.size() - pos + 1);
    std::vector<uint8_t> slice(len + kCanarySize, kCanaryByte);
    aec_stream range_dec{};
    range_dec.bits_per_sample = bits_per_sample;
    range_dec.block_size = block_size;
    range_dec.rsi = rsi;
    range_dec.flags = enc_flags;
    ASSERT_EQ(AEC_OK, aec_decode_init(&range_dec));
    absl::Cleanup end_range = [&range_dec] {
      EXPECT_EQ(AEC_OK, aec_decode_end(&range_dec));
    };
    range_dec.next_in = encoded.data();
    range_dec.avail_in = encoded.size();
    range_dec.next_out = slice.data();
    range_dec.avail_out = len;
    ASSERT_EQ(AEC_OK, aec_decode_range(&range_dec, offsets.data(),
                                       offsets.size(), pos, len));
    EXPECT_EQ(len, range_dec.total_out);
    EXPECT_THAT(
        std::span<const uint8_t>(slice).first(len),
        ElementsAreArray(std::span<const uint8_t>(expected).subspan(pos, len)));
    EXPECT_THAT(std::span<const uint8_t>(slice).subspan(len),
                Each(kCanaryByte));
  }
}
FUZZ_TEST(DecodeFuzzTest, DecodeSeekAndRangeMatchFullDecode)
    .WithDomains(fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 64u),
                 fuzztest::InRange(1u, 8u), AecFlagsDomain(),
                 fuzztest::VectorOf(fuzztest::Arbitrary<uint32_t>())
                     .WithMinSize(1)
                     .WithMaxSize(512),
                 fuzztest::InRange<size_t>(1, 64),
                 fuzztest::InRange<size_t>(1, 32),
                 fuzztest::Arbitrary<size_t>(), fuzztest::Arbitrary<size_t>(),
                 fuzztest::Arbitrary<size_t>());

void DecodeRangeAndSeekHandleArbitraryOffsetsAndBytes(
    unsigned int bits_per_sample, unsigned int half_block_size,
    unsigned int rsi, unsigned int flags, const std::vector<uint8_t>& input,
    const std::vector<size_t>& rsi_offsets, size_t pos, size_t req_size,
    size_t out_cap, size_t seek_offset, bool test_overflow) {
  const unsigned int block_size = half_block_size * 2;
  if (!IsValidCommonConfig(bits_per_sample, block_size, rsi, flags)) {
    return;
  }
  uint8_t dummy_in = 0;
  std::vector<uint8_t> out(out_cap + kCanarySize, kCanaryByte);

  // 1. Arbitrary seek + decode.
  {
    aec_stream seek_dec{};
    seek_dec.bits_per_sample = bits_per_sample;
    seek_dec.block_size = block_size;
    seek_dec.rsi = rsi;
    seek_dec.flags = flags;
    ASSERT_EQ(AEC_OK, aec_decode_init(&seek_dec));
    absl::Cleanup end_seek = [&seek_dec] {
      EXPECT_EQ(AEC_OK, aec_decode_end(&seek_dec));
    };
    seek_dec.next_in = input.empty() ? &dummy_in : input.data();
    seek_dec.avail_in = input.size();
    seek_dec.next_out = out.data();
    seek_dec.avail_out = out_cap;

    const int seek_status = aec_buffer_seek(&seek_dec, seek_offset);
    EXPECT_THAT(seek_status, AnyOf(AEC_OK, AEC_MEM_ERROR));
    if (seek_status == AEC_OK) {
      EXPECT_THAT(aec_decode(&seek_dec, AEC_FLUSH),
                  AnyOf(AEC_OK, AEC_DATA_ERROR, AEC_MEM_ERROR));
    }
    EXPECT_THAT(std::span<const uint8_t>(out).subspan(out_cap),
                Each(kCanaryByte));
  }

  // 2. Arbitrary range decode (and overflow guard).
  std::fill(out.begin(), out.end(), kCanaryByte);
  {
    aec_stream range_dec{};
    range_dec.bits_per_sample = bits_per_sample;
    range_dec.block_size = block_size;
    range_dec.rsi = rsi;
    range_dec.flags = flags;
    ASSERT_EQ(AEC_OK, aec_decode_init(&range_dec));
    absl::Cleanup end_range = [&range_dec] {
      EXPECT_EQ(AEC_OK, aec_decode_end(&range_dec));
    };
    range_dec.next_in = input.empty() ? &dummy_in : input.data();
    range_dec.avail_in = input.size();
    range_dec.next_out = out.data();
    size_t dummy_offset = 0;
    const size_t* offsets_ptr =
        rsi_offsets.empty() ? &dummy_offset : rsi_offsets.data();

    if (test_overflow) {
      range_dec.avail_out = std::numeric_limits<size_t>::max();
      EXPECT_EQ(AEC_DATA_ERROR,
                aec_decode_range(&range_dec, offsets_ptr, rsi_offsets.size(), 0,
                                 std::numeric_limits<size_t>::max()));
    } else {
      range_dec.avail_out = out_cap;
      EXPECT_THAT(aec_decode_range(&range_dec, offsets_ptr, rsi_offsets.size(),
                                   pos, req_size),
                  AnyOf(AEC_OK, AEC_DATA_ERROR, AEC_MEM_ERROR));
    }
    EXPECT_THAT(std::span<const uint8_t>(out).subspan(out_cap),
                Each(kCanaryByte));
  }
}
FUZZ_TEST(DecodeFuzzTest, DecodeRangeAndSeekHandleArbitraryOffsetsAndBytes)
    .WithDomains(
        fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 32u),
        fuzztest::InRange(1u, 8u), AecFlagsDomain(),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(2048),
        fuzztest::VectorOf(fuzztest::OneOf(fuzztest::InRange<size_t>(0, 16384),
                                           fuzztest::Arbitrary<size_t>()))
            .WithMaxSize(16),
        fuzztest::OneOf(fuzztest::InRange<size_t>(0, 2048),
                        fuzztest::Arbitrary<size_t>()),
        fuzztest::InRange<size_t>(0, 2048), fuzztest::InRange<size_t>(0, 2048),
        fuzztest::OneOf(fuzztest::InRange<size_t>(0, 16384),
                        fuzztest::Arbitrary<size_t>()),
        fuzztest::Arbitrary<bool>());

struct SynthBlock {
  uint8_t kind = 0;
  uint8_t k_hint = 0;
  uint8_t zero_fs = 0;
  std::vector<uint8_t> se_fs;
  std::vector<uint8_t> split_fs;
  std::vector<uint32_t> raw_samples;
  bool pad_to_byte = false;
};

int ComputeIdLen(unsigned int bits_per_sample, unsigned int flags) {
  if (bits_per_sample > 16) return 5;
  if (bits_per_sample > 8) return 4;
  if ((flags & AEC_RESTRICTED) != 0) {
    return bits_per_sample <= 2 ? 1 : 2;
  }
  return 3;
}

std::vector<uint8_t> SerializeSynthBlocks(unsigned int bits_per_sample,
                                          unsigned int block_size,
                                          unsigned int flags,
                                          std::span<const SynthBlock> blocks) {
  const int id_len = ComputeIdLen(bits_per_sample, flags);
  const uint32_t max_id = (uint32_t{1} << id_len) - 1u;
  const bool pp = (flags & AEC_DATA_PREPROCESS) != 0;
  BitWriter writer;

  for (size_t idx = 0; idx < blocks.size(); ++idx) {
    const SynthBlock& blk = blocks[idx];
    const uint8_t kind = blk.kind % 4;
    const bool has_ref = pp && (idx == 0);
    const size_t encoded_count = has_ref ? (block_size - 1) : block_size;
    const uint32_t ref_sample =
        blk.raw_samples.empty() ? 0u : blk.raw_samples[0];

    if (kind == 0) {
      writer.WriteBits(0, id_len + 1);
      if (has_ref) {
        writer.WriteBits(ref_sample, static_cast<int>(bits_per_sample));
      }
      writer.WriteZeroes(blk.zero_fs % 80);
      writer.WriteBits(1, 1);
    } else if (kind == 1) {
      writer.WriteBits(1, id_len + 1);
      if (has_ref) {
        writer.WriteBits(ref_sample, static_cast<int>(bits_per_sample));
      }
      const size_t num_pairs = (encoded_count + 1) / 2;
      for (size_t p = 0; p < num_pairs; ++p) {
        const uint8_t fs =
            blk.se_fs.empty() ? 0 : (blk.se_fs[p % blk.se_fs.size()] % 96);
        writer.WriteZeroes(fs);
        writer.WriteBits(1, 1);
      }
    } else if (kind == 2 && max_id > 2) {
      const uint32_t k = blk.k_hint % (max_id - 1);
      writer.WriteBits(k + 1, id_len);
      if (has_ref) {
        writer.WriteBits(ref_sample, static_cast<int>(bits_per_sample));
      }
      for (size_t s = 0; s < encoded_count; ++s) {
        const uint8_t fs = blk.split_fs.empty()
                               ? 0
                               : (blk.split_fs[s % blk.split_fs.size()] % 80);
        writer.WriteZeroes(fs);
        writer.WriteBits(1, 1);
      }
      if (k > 0) {
        for (size_t s = 0; s < encoded_count; ++s) {
          const uint32_t val =
              blk.raw_samples.empty()
                  ? 0u
                  : blk.raw_samples[s % blk.raw_samples.size()];
          writer.WriteBits(val, static_cast<int>(k));
        }
      }
    } else {
      writer.WriteBits(max_id, id_len);
      for (size_t s = 0; s < block_size; ++s) {
        const uint32_t val = blk.raw_samples.empty()
                                 ? 0u
                                 : blk.raw_samples[s % blk.raw_samples.size()];
        writer.WriteBits(val, static_cast<int>(bits_per_sample));
      }
    }

    if (blk.pad_to_byte) {
      writer.PadToByte();
    }
  }
  return writer.Finish();
}

void DecodeSynthesizedBitstreamsAndPadRsiNeverCrash(
    unsigned int bits_per_sample, unsigned int half_block_size,
    unsigned int rsi, unsigned int flags, const std::vector<SynthBlock>& blocks,
    size_t flip_bit_index, size_t truncate_bytes, size_t output_size) {
  const unsigned int block_size = half_block_size * 2;
  if (!IsValidCommonConfig(bits_per_sample, block_size, rsi, flags)) {
    return;
  }

  std::vector<uint8_t> bitstream =
      SerializeSynthBlocks(bits_per_sample, block_size, flags, blocks);
  if (!bitstream.empty()) {
    if (flip_bit_index < bitstream.size() * 8) {
      bitstream[flip_bit_index / 8] ^=
          static_cast<uint8_t>(1u << (flip_bit_index % 8));
    }
    const size_t trim = truncate_bytes % (bitstream.size() + 1);
    bitstream.resize(bitstream.size() - trim);
  }

  std::vector<uint8_t> out(output_size + kCanarySize, kCanaryByte);
  uint8_t dummy_in = 0;
  aec_stream dec{};
  dec.bits_per_sample = bits_per_sample;
  dec.block_size = block_size;
  dec.rsi = rsi;
  dec.flags = flags;
  dec.next_in = bitstream.empty() ? &dummy_in : bitstream.data();
  dec.avail_in = bitstream.size();
  dec.next_out = out.data();
  dec.avail_out = output_size;

  EXPECT_THAT(aec_buffer_decode(&dec),
              AnyOf(AEC_OK, AEC_DATA_ERROR, AEC_MEM_ERROR));
  EXPECT_THAT(std::span<const uint8_t>(out).subspan(output_size),
              Each(kCanaryByte));
}
FUZZ_TEST(DecodeFuzzTest, DecodeSynthesizedBitstreamsAndPadRsiNeverCrash)
    .WithDomains(fuzztest::InRange(1u, 32u), fuzztest::InRange(1u, 16u),
                 fuzztest::InRange(1u, 16u), AecFlagsDomain(),
                 fuzztest::VectorOf(
                     fuzztest::StructOf<SynthBlock>(
                         fuzztest::Arbitrary<uint8_t>(),
                         fuzztest::Arbitrary<uint8_t>(),
                         fuzztest::Arbitrary<uint8_t>(),
                         fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>())
                             .WithMaxSize(32),
                         fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>())
                             .WithMaxSize(32),
                         fuzztest::VectorOf(fuzztest::Arbitrary<uint32_t>())
                             .WithMaxSize(32),
                         fuzztest::Arbitrary<bool>()))
                     .WithMaxSize(16),
                 fuzztest::Arbitrary<size_t>(), fuzztest::Arbitrary<size_t>(),
                 fuzztest::InRange<size_t>(0, 2048));

void DecodeInitValidatesConfigurationParameters(unsigned int bits_per_sample,
                                                unsigned int block_size,
                                                unsigned int rsi,
                                                unsigned int flags) {
  aec_stream dec{};
  dec.bits_per_sample = bits_per_sample;
  dec.block_size = block_size;
  dec.rsi = rsi;
  dec.flags = flags;

  const int status = aec_decode_init(&dec);
  if (!IsValidCommonConfig(bits_per_sample, block_size, rsi, flags)) {
    EXPECT_EQ(AEC_CONF_ERROR, status);
    return;
  }

  ASSERT_EQ(AEC_OK, status);
  absl::Cleanup end_stream = [&dec] {
    EXPECT_EQ(AEC_OK, aec_decode_end(&dec));
  };
  ASSERT_NE(nullptr, dec.state);
  EXPECT_EQ(BytesPerSample(bits_per_sample, flags),
            dec.state->bytes_per_sample);
  EXPECT_EQ(ComputeIdLen(bits_per_sample, flags), dec.state->id_len);
  EXPECT_EQ(static_cast<size_t>(rsi) * block_size, dec.state->rsi_size);
}
FUZZ_TEST(DecodeFuzzTest, DecodeInitValidatesConfigurationParameters)
    .WithDomains(fuzztest::OneOf(fuzztest::InRange(0u, 34u),
                                 fuzztest::Arbitrary<unsigned int>()),
                 fuzztest::OneOf(fuzztest::InRange(0u, 260u),
                                 fuzztest::Arbitrary<unsigned int>()),
                 fuzztest::OneOf(fuzztest::InRange(0u, 4100u),
                                 fuzztest::Arbitrary<unsigned int>()),
                 AecFlagsDomain());

}  // namespace
}  // namespace libaec
