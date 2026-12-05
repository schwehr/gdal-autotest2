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
// Fuzz tests for LERC bitstream primitives: BitStuffer2, Huffman, and RLE
// (third_party/lerc/LercLib/{BitStuffer2,Huffman,RLE}.cpp).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/strings/string_view.h"
#include "third_party/absl/types/span.h"
#include "third_party/lerc/LercLib/BitStuffer2.h"  // IWYU pragma: associated
#include "third_party/lerc/LercLib/Defines.h"
#include "third_party/lerc/LercLib/Huffman.h"
#include "third_party/lerc/LercLib/RLE.h"
#include "third_party/lerc/google/util/lerc_private_test_util.h"
#include "third_party/lerc/google/util/lerc_test_util.h"

namespace lerc {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::ElementOf;
using ::fuzztest::InRange;
using ::fuzztest::String;
using ::fuzztest::VectorOf;
using ::LercNS::BitStuffer2;
using ::LercNS::Byte;
using ::LercNS::Huffman;
using ::LercNS::RLE;
using ::testing::ElementsAreArray;

constexpr std::size_t kMaxRleAllocBytes = 1048576U;

std::vector<std::tuple<std::vector<std::uint8_t>>> GetRleRoundTripSeeds() {
  std::vector<std::tuple<std::vector<std::uint8_t>>> seeds;
  seeds.emplace_back(std::vector<std::uint8_t>{42});
  seeds.emplace_back(std::vector<std::uint8_t>(5, 7));
  seeds.emplace_back(std::vector<std::uint8_t>(6, 7));
  seeds.emplace_back(std::vector<std::uint8_t>(300, 0xAA));
  std::vector<std::uint8_t> mixed(64);
  for (std::size_t i = 0; i < mixed.size(); ++i) {
    mixed[i] = (i < 20) ? 0x11 : static_cast<std::uint8_t>(i);
  }
  seeds.emplace_back(std::move(mixed));
  return seeds;
}

void RleCompressDecompressRoundTrips(const std::vector<std::uint8_t>& input) {
  const RLE rle;
  const std::size_t expected_size =
      rle.computeNumBytesRLE(input.data(), input.size());
  EXPECT_GT(expected_size, 0U);

  Byte* raw_rle = nullptr;
  std::size_t rle_size = 0;
  ASSERT_TRUE(
      rle.compress(input.data(), input.size(), &raw_rle, rle_size, true));
  std::unique_ptr<Byte[]> owned_rle(raw_rle);
  ASSERT_NE(nullptr, owned_rle.get());
  EXPECT_EQ(expected_size, rle_size);

  Byte* raw_dec = nullptr;
  std::size_t dec_size = 0;
  ASSERT_TRUE(RLE::decompress(owned_rle.get(), rle_size, &raw_dec, dec_size));
  std::unique_ptr<Byte[]> owned_dec(raw_dec);
  ASSERT_NE(nullptr, owned_dec.get());
  EXPECT_EQ(input.size(), dec_size);
  EXPECT_THAT(
      std::vector<std::uint8_t>(owned_dec.get(), owned_dec.get() + dec_size),
      ElementsAreArray(input));

  std::vector<Byte> prealloc(input.size(), 0);
  ASSERT_TRUE(RLE::decompress(owned_rle.get(), rle_size, prealloc.data(),
                              prealloc.size()));
  EXPECT_THAT(prealloc, ElementsAreArray(input));

  if (rle_size > 2U) {
    Byte* bad_dec = nullptr;
    std::size_t bad_size = 0;
    EXPECT_FALSE(
        RLE::decompress(owned_rle.get(), rle_size - 1U, &bad_dec, bad_size));
    delete[] bad_dec;
  }
}
FUZZ_TEST(BitstreamCodecsFuzzTest, RleCompressDecompressRoundTrips)
    .WithDomains(
        VectorOf(Arbitrary<std::uint8_t>()).WithMinSize(1).WithMaxSize(4096))
    .WithSeeds(GetRleRoundTripSeeds);

std::vector<std::tuple<std::string, std::size_t>> GetRleRawSeeds() {
  std::vector<std::tuple<std::string, std::size_t>> seeds;
  const RLE rle;
  for (const auto& [sample] : GetRleRoundTripSeeds()) {
    Byte* raw_rle = nullptr;
    std::size_t rle_size = 0;
    if (rle.compress(sample.data(), sample.size(), &raw_rle, rle_size, false)) {
      std::unique_ptr<Byte[]> owned_rle(raw_rle);
      seeds.emplace_back(
          std::string(reinterpret_cast<const char*>(owned_rle.get()), rle_size),
          sample.size());
    }
  }
  return seeds;
}

bool CanSafelyAllocateRleOutput(absl::Span<const Byte> raw_rle) {
  if (raw_rle.size() < 2U) {
    return false;
  }
  std::size_t offset = 0;
  std::size_t rem = raw_rle.size() - 2U;
  std::uint64_t total_output_bytes = 0;

  while (offset + sizeof(std::int16_t) <= raw_rle.size()) {
    std::int16_t count = 0;
    std::memcpy(&count, raw_rle.data() + offset, sizeof(std::int16_t));
    offset += sizeof(std::int16_t);
    if (count == -32768) {
      return total_output_bytes <= kMaxRleAllocBytes;
    }
    const int signed_count = static_cast<int>(count);
    total_output_bytes += static_cast<std::uint64_t>(
        signed_count < 0 ? -signed_count : signed_count);
    if (total_output_bytes > kMaxRleAllocBytes) {
      return false;
    }
    const std::size_t run_bytes =
        signed_count > 0 ? static_cast<std::size_t>(signed_count) : 1U;
    if (rem < run_bytes + 2U) {
      return false;
    }
    offset += run_bytes;
    rem -= run_bytes + 2U;
  }
  return false;
}

void RleDecompressRawDoesNotCrash(absl::string_view raw_rle,
                                  std::size_t prealloc_size) {
  const auto* bytes = reinterpret_cast<const Byte*>(raw_rle.data());
  std::vector<Byte> prealloc(std::max<std::size_t>(1U, prealloc_size), 0);
  (void)RLE::decompress(bytes, raw_rle.size(),
                        prealloc_size > 0 ? prealloc.data() : nullptr,
                        prealloc_size);

  if (CanSafelyAllocateRleOutput(absl::MakeConstSpan(bytes, raw_rle.size()))) {
    Byte* raw_out = nullptr;
    std::size_t out_size = 0;
    if (RLE::decompress(bytes, raw_rle.size(), &raw_out, out_size)) {
      std::unique_ptr<Byte[]> owned_out(raw_out);
      EXPECT_GT(out_size, 0U);
      EXPECT_LE(out_size, kMaxRleAllocBytes);
    } else {
      delete[] raw_out;
    }
  }
}
FUZZ_TEST(BitstreamCodecsFuzzTest, RleDecompressRawDoesNotCrash)
    .WithDomains(String().WithMaxSize(4096), InRange<std::size_t>(0, 8192))
    .WithSeeds(GetRleRawSeeds);

std::vector<std::pair<unsigned int, unsigned int>> BuildSortedPairs(
    absl::Span<const unsigned int> values) {
  std::vector<std::pair<unsigned int, unsigned int>> sorted(values.size());
  for (std::size_t i = 0; i < values.size(); ++i) {
    sorted[i] = {values[i], static_cast<unsigned int>(i)};
  }
  std::sort(sorted.begin(), sorted.end(), [](const auto& lhs, const auto& rhs) {
    return lhs.first < rhs.first;
  });
  return sorted;
}

void BitStuffer2SimpleAndLutRoundTrip(const std::vector<std::uint32_t>& values,
                                      int lerc2_version, bool use_lut) {
  const BitStuffer2 bs;
  if (!use_lut) {
    if (lerc2_version < 3) {
      AlignedBitStuffer2Stream aligned_stream;
      ASSERT_TRUE(EncodeSimpleV2Aligned(values, aligned_stream));
      std::vector<unsigned int> decoded(values.size(), 0U);
      const Byte* src = aligned_stream.data();
      std::size_t rem = aligned_stream.byte_length;
      ASSERT_TRUE(bs.Decode(&src, rem, decoded, values.size(), lerc2_version));
      EXPECT_EQ(0U, rem);
      EXPECT_THAT(decoded, ElementsAreArray(values));
      return;
    }

    const unsigned int max_elem =
        *std::max_element(values.begin(), values.end());
    const unsigned int needed = BitStuffer2::ComputeNumBytesNeededSimple(
        static_cast<unsigned int>(values.size()), max_elem);
    std::vector<Byte> encoded(needed, 0);
    Byte* dst = encoded.data();
    ASSERT_TRUE(bs.EncodeSimple(&dst, values, lerc2_version));
    EXPECT_EQ(needed, static_cast<unsigned int>(dst - encoded.data()));

    std::vector<unsigned int> decoded(values.size(), 0U);
    const Byte* src = encoded.data();
    std::size_t rem = needed;
    ASSERT_TRUE(bs.Decode(&src, rem, decoded, values.size(), lerc2_version));
    EXPECT_EQ(0U, rem);
    EXPECT_THAT(decoded, ElementsAreArray(values));
    return;
  }

  // LUT mode requires sorted[0].first == 0 and 1 <= distinct non-zero <= 254.
  const unsigned int min_val = *std::min_element(values.begin(), values.end());
  std::vector<unsigned int> shifted(values.size());
  for (std::size_t i = 0; i < values.size(); ++i) {
    shifted[i] = values[i] - min_val;
  }
  const std::vector<std::pair<unsigned int, unsigned int>> sorted =
      BuildSortedPairs(shifted);
  std::size_t distinct_nonzero = 0;
  for (std::size_t i = 1; i < sorted.size(); ++i) {
    if (sorted[i].first != sorted[i - 1].first) {
      ++distinct_nonzero;
    }
  }
  if (distinct_nonzero < 1U || distinct_nonzero >= 255U) {
    return;
  }

  bool do_lut = false;
  const unsigned int needed_lut =
      BitStuffer2::ComputeNumBytesNeededLut(sorted, do_lut);
  // Reserve extra tail padding for v2 BitStuff_Before_Lerc2v3 word writes.
  const std::size_t worst_case_bytes = BitStuffer2HeaderBytes(shifted.size()) +
                                       1U + (distinct_nonzero * 4U + 8U) +
                                       (shifted.size() * 4U + 8U);
  std::vector<std::uint32_t> storage(
      std::max<std::size_t>(needed_lut, worst_case_bytes) / 4U + 8U, 0U);
  const std::size_t align_pad =
      AlignPadTo4(BitStuffer2HeaderBytes(shifted.size()) + 1U);
  Byte* base = reinterpret_cast<Byte*>(storage.data()) + align_pad;
  Byte* dst = base;
  ASSERT_TRUE(bs.EncodeLut(&dst, sorted, lerc2_version));
  const std::size_t written = static_cast<std::size_t>(dst - base);
  if (do_lut) {
    EXPECT_EQ(needed_lut, written);
  }

  std::vector<unsigned int> decoded;
  const Byte* src = base;
  std::size_t rem = written;
  ASSERT_TRUE(bs.Decode(&src, rem, decoded, shifted.size(), lerc2_version));
  EXPECT_EQ(0U, rem);
  EXPECT_THAT(decoded, ElementsAreArray(shifted));
}
FUZZ_TEST(BitstreamCodecsFuzzTest, BitStuffer2SimpleAndLutRoundTrip)
    .WithDomains(VectorOf(InRange<std::uint32_t>(0, (1U << 31) - 1U))
                     .WithMinSize(1)
                     .WithMaxSize(512),
                 ElementOf<int>({2, 3, 4, 6}), Arbitrary<bool>());

std::vector<std::tuple<std::string, std::size_t, int>>
GetBitStuffer2RawSeeds() {
  std::vector<std::tuple<std::string, std::size_t, int>> seeds;
  const BitStuffer2 bs;
  const std::vector<unsigned int> simple_vals = {0, 17, 42, 1000, 3};
  std::vector<Byte> buf(64, 0);
  Byte* dst = buf.data();
  if (bs.EncodeSimple(&dst, simple_vals, 4)) {
    seeds.emplace_back(std::string(reinterpret_cast<const char*>(buf.data()),
                                   dst - buf.data()),
                       simple_vals.size(), 4);
  }
  std::vector<unsigned int> lut_vals(40, 0U);
  for (std::size_t i = 0; i < lut_vals.size(); ++i) {
    lut_vals[i] = static_cast<unsigned int>((i % 4) * 5000U);
  }
  dst = buf.data();
  if (bs.EncodeLut(&dst, BuildSortedPairs(lut_vals), 4)) {
    seeds.emplace_back(std::string(reinterpret_cast<const char*>(buf.data()),
                                   dst - buf.data()),
                       lut_vals.size(), 4);
  }
  return seeds;
}

void BitStuffer2DecodeRawDoesNotCrash(absl::string_view raw_stream,
                                      std::size_t max_element_count,
                                      int lerc2_version) {
  const BitStuffer2 bs;
  const Byte* src = reinterpret_cast<const Byte*>(raw_stream.data());
  std::size_t rem = raw_stream.size();
  std::vector<unsigned int> decoded;
  if (bs.Decode(&src, rem, decoded, max_element_count, lerc2_version)) {
    EXPECT_LE(rem, raw_stream.size());
    EXPECT_LE(decoded.size(), max_element_count);
  }
}
FUZZ_TEST(BitstreamCodecsFuzzTest, BitStuffer2DecodeRawDoesNotCrash)
    .WithDomains(String().WithMaxSize(4096), InRange<std::size_t>(0, 4096),
                 ElementOf<int>({1, 2, 3, 4, 5, 6}))
    .WithSeeds(GetBitStuffer2RawSeeds);

void HuffmanEncodeDecodeRoundTrips(const std::vector<std::uint8_t>& symbols,
                                   int lerc2_version) {
  std::vector<int> histo(256, 0);
  for (std::uint8_t sym : symbols) {
    histo[sym]++;
  }
  int non_empty_bins = 0;
  for (int count : histo) {
    if (count > 0) {
      ++non_empty_bins;
    }
  }

  Huffman encoder;
  if (non_empty_bins < 2) {
    EXPECT_FALSE(encoder.ComputeCodes(histo));
    return;
  }
  ASSERT_TRUE(encoder.ComputeCodes(histo));

  int predicted_bytes = 0;
  double avg_bpp = 0.0;
  ASSERT_TRUE(encoder.ComputeCompressedSize(histo, predicted_bytes, avg_bpp));
  ASSERT_GT(predicted_bytes, 0);

  const auto& codes = encoder.GetCodes();
  std::vector<Byte> encoded(static_cast<std::size_t>(predicted_bytes) + 16U, 0);
  Byte* dst = encoded.data();
  ASSERT_TRUE(encoder.WriteCodeTable(&dst, lerc2_version));

  int bit_pos = 0;
  for (std::uint8_t sym : symbols) {
    const std::uint16_t code_len = codes[sym].first;
    const unsigned int code_bits = codes[sym].second;
    ASSERT_GT(code_len, 0);
    ASSERT_TRUE(Huffman::PushValue(&dst, bit_pos, code_bits, code_len));
  }
  const std::size_t trailing_words = (bit_pos > 0 ? 1U : 0U) + 1U;
  dst += trailing_words * sizeof(unsigned int);
  const std::size_t total_written =
      static_cast<std::size_t>(dst - encoded.data());
  EXPECT_LE(total_written, static_cast<std::size_t>(predicted_bytes) + 4U);

  Huffman decoder;
  const Byte* src = encoded.data();
  std::size_t rem = total_written;
  ASSERT_TRUE(decoder.ReadCodeTable(&src, rem, lerc2_version));
  int num_bits_lut = 0;
  ASSERT_TRUE(decoder.BuildTreeFromCodes(num_bits_lut));

  int read_bit_pos = 0;
  for (std::uint8_t expected_sym : symbols) {
    int decoded_sym = -1;
    ASSERT_TRUE(decoder.DecodeOneValue(&src, rem, read_bit_pos, num_bits_lut,
                                       decoded_sym));
    EXPECT_EQ(static_cast<int>(expected_sym), decoded_sym);
  }
}
FUZZ_TEST(BitstreamCodecsFuzzTest, HuffmanEncodeDecodeRoundTrips)
    .WithDomains(
        VectorOf(Arbitrary<std::uint8_t>()).WithMinSize(2).WithMaxSize(2048),
        ElementOf<int>({2, 4, 5}));

std::string EncodeHuffmanSeedFromHistogram(absl::Span<const int> histo,
                                           absl::Span<const int> syms,
                                           int lerc2_version) {
  Huffman encoder;
  std::vector<int> histo_vec(histo.begin(), histo.end());
  if (!encoder.ComputeCodes(histo_vec)) {
    return {};
  }
  int predicted_bytes = 0;
  double avg_bpp = 0.0;
  if (!encoder.ComputeCompressedSize(histo_vec, predicted_bytes, avg_bpp)) {
    return {};
  }
  std::vector<Byte> buf(static_cast<std::size_t>(predicted_bytes) + 16U, 0);
  Byte* dst = buf.data();
  if (!encoder.WriteCodeTable(&dst, lerc2_version)) {
    return {};
  }
  const auto& codes = encoder.GetCodes();
  int bit_pos = 0;
  for (int sym : syms) {
    if (!Huffman::PushValue(&dst, bit_pos, codes[sym].second,
                            codes[sym].first)) {
      return {};
    }
  }
  dst += ((bit_pos > 0 ? 1U : 0U) + 1U) * sizeof(unsigned int);
  return std::string(reinterpret_cast<const char*>(buf.data()),
                     static_cast<std::size_t>(dst - buf.data()));
}

std::vector<std::tuple<std::string, int, int>> GetHuffmanRawSeeds() {
  std::vector<std::tuple<std::string, int, int>> seeds;
  // Shallow LUT seed (version 4 wrap-around).
  std::vector<int> shallow_histo(256, 0);
  shallow_histo[0] = 50;
  shallow_histo[1] = 20;
  shallow_histo[254] = 5;
  shallow_histo[255] = 10;
  const std::string shallow = EncodeHuffmanSeedFromHistogram(
      shallow_histo, std::array<int, 4>{0, 255, 1, 254}, 4);
  if (!shallow.empty()) {
    seeds.emplace_back(shallow, 4, 4);
  }

  // Deep fallback-tree seed (> 12 bit code lengths via Fibonacci weights).
  std::vector<int> deep_histo(20, 0);
  int fib_a = 1;
  int fib_b = 1;
  for (int i = 0; i < 16; ++i) {
    deep_histo[i] = fib_a;
    const int next = fib_a + fib_b;
    fib_a = fib_b;
    fib_b = next;
  }
  const std::string deep = EncodeHuffmanSeedFromHistogram(
      deep_histo, std::array<int, 4>{0, 1, 14, 15}, 5);
  if (!deep.empty()) {
    seeds.emplace_back(deep, 5, 4);
  }
  return seeds;
}

void HuffmanReadAndDecodeRawDoesNotCrash(absl::string_view raw_stream,
                                         int lerc2_version,
                                         int num_values_to_decode) {
  Huffman decoder;
  const Byte* src = reinterpret_cast<const Byte*>(raw_stream.data());
  std::size_t rem = raw_stream.size();
  if (!decoder.ReadCodeTable(&src, rem, lerc2_version)) {
    return;
  }
  int num_bits_lut = 0;
  if (!decoder.BuildTreeFromCodes(num_bits_lut)) {
    return;
  }
  int bit_pos = 0;
  for (int i = 0; i < num_values_to_decode; ++i) {
    int decoded_value = 0;
    if (!decoder.DecodeOneValue(&src, rem, bit_pos, num_bits_lut,
                                decoded_value)) {
      break;
    }
  }
}
FUZZ_TEST(BitstreamCodecsFuzzTest, HuffmanReadAndDecodeRawDoesNotCrash)
    .WithDomains(String().WithMaxSize(4096), ElementOf<int>({2, 3, 4, 5}),
                 InRange(1, 128))
    .WithSeeds(GetHuffmanRawSeeds);

}  // namespace
}  // namespace lerc
