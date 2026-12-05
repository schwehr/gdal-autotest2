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
// Fuzz tests for LERC analytical lossless floating-point compression codecs:
// fpl_UnitTypes, fpl_Predictor, fpl_EsriHuffman, fpl_Compression, and
// fpl_Lerc2Ext (LosslessFPCompression).

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <tuple>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/strings/string_view.h"
#include "third_party/lerc/LercLib/fpl_Compression.h"
#include "third_party/lerc/LercLib/fpl_EsriHuffman.h"
#include "third_party/lerc/LercLib/fpl_Lerc2Ext.h"  // IWYU pragma: associated
#include "third_party/lerc/LercLib/fpl_Predictor.h"
#include "third_party/lerc/LercLib/fpl_UnitTypes.h"
#include "third_party/lerc/google/util/lerc_test_util.h"

namespace lerc {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::InRange;
using ::fuzztest::String;
using ::fuzztest::VectorOf;
using ::LercNS::fpl_Compression;
using ::LercNS::fpl_EsriHuffman;
using ::LercNS::LosslessFPCompression;
using ::LercNS::Predictor;
using ::LercNS::UnitType;
using ::LercNS::UnitTypes;
using ::testing::ElementsAreArray;

std::vector<std::tuple<std::vector<std::uint64_t>, int, int, bool, bool, int>>
GetUnitTypesSeeds() {
  std::vector<std::tuple<std::vector<std::uint64_t>, int, int, bool, bool, int>>
      seeds;
  const std::vector<std::uint64_t> special_floats = {
      std::bit_cast<std::uint32_t>(0.0f),
      std::bit_cast<std::uint32_t>(-0.0f),
      std::bit_cast<std::uint32_t>(1.5f),
      std::bit_cast<std::uint32_t>(-42.25f),
      std::bit_cast<std::uint32_t>(1e-42f),
      std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity()),
      std::bit_cast<std::uint32_t>(-std::numeric_limits<float>::infinity()),
      std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN()),
  };
  seeds.emplace_back(special_floats, 4, 2, false, false, 1);
  seeds.emplace_back(special_floats, 4, 2, false, true, 0);
  const std::vector<std::uint64_t> special_doubles = {
      std::bit_cast<std::uint64_t>(0.0),
      std::bit_cast<std::uint64_t>(-0.0),
      std::bit_cast<std::uint64_t>(100.125),
      std::bit_cast<std::uint64_t>(-0.0625),
      std::bit_cast<std::uint64_t>(std::numeric_limits<double>::infinity()),
      std::bit_cast<std::uint64_t>(std::numeric_limits<double>::quiet_NaN()),
  };
  seeds.emplace_back(special_doubles, 3, 2, true, false, 2);
  seeds.emplace_back(special_doubles, 3, 2, true, true, 0);
  return seeds;
}

void UnitTypesTransformsRoundTripBitExact(
    const std::vector<std::uint64_t>& raw_bits, int cols, int rows,
    bool is_double, bool use_cross, int delta) {
  const std::size_t count =
      static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows);
  if (!is_double) {
    std::vector<std::uint32_t> original(count);
    for (std::size_t i = 0; i < count; ++i) {
      original[i] = static_cast<std::uint32_t>(raw_bits[i % raw_bits.size()]);
    }
    std::vector<std::uint32_t> work = original;
    UnitTypes::doFloatTransform(work.data(), work.size());
    if (use_cross) {
      UnitTypes::setCrossDerivative(UnitType::UNIT_TYPE_FLOAT, work.data(),
                                    cols, rows, /*nLevel=*/2, /*phase=*/0);
      UnitTypes::restoreCrossBytes(/*delta=*/2, work.data(), cols, rows,
                                   UnitType::UNIT_TYPE_FLOAT);
    } else {
      UnitTypes::setBlockDerivative(UnitType::UNIT_TYPE_FLOAT, work.data(),
                                    cols, rows, delta, /*start_level=*/1);
      UnitTypes::restoreBlockSequence(delta, work.data(), cols, rows,
                                      UnitType::UNIT_TYPE_FLOAT);
    }
    UnitTypes::undoFloatTransform(work.data(), work.size());
    EXPECT_THAT(work, ElementsAreArray(original));
    return;
  }

  std::vector<std::uint64_t> original(count);
  for (std::size_t i = 0; i < count; ++i) {
    original[i] = raw_bits[i % raw_bits.size()];
  }
  std::vector<std::uint64_t> work = original;
  if (use_cross) {
    UnitTypes::setCrossDerivative(UnitType::UNIT_TYPE_DOUBLE, work.data(), cols,
                                  rows, /*nLevel=*/2, /*phase=*/0);
    UnitTypes::restoreCrossBytes(/*delta=*/2, work.data(), cols, rows,
                                 UnitType::UNIT_TYPE_DOUBLE);
  } else {
    UnitTypes::setBlockDerivative(UnitType::UNIT_TYPE_DOUBLE, work.data(), cols,
                                  rows, delta, /*start_level=*/1);
    UnitTypes::restoreBlockSequence(delta, work.data(), cols, rows,
                                    UnitType::UNIT_TYPE_DOUBLE);
  }
  EXPECT_THAT(work, ElementsAreArray(original));
}
FUZZ_TEST(FplFuzzTest, UnitTypesTransformsRoundTripBitExact)
    .WithDomains(
        VectorOf(Arbitrary<std::uint64_t>()).WithMinSize(1).WithMaxSize(256),
        InRange(1, 16), InRange(1, 16), Arbitrary<bool>(), Arbitrary<bool>(),
        InRange(0, 2))
    .WithSeeds(GetUnitTypesSeeds);

std::vector<std::tuple<std::vector<std::uint8_t>, bool>>
GetEsriHuffmanRoundTripSeeds() {
  std::vector<std::tuple<std::vector<std::uint8_t>, bool>> seeds;
  // Constant -> HUFFMAN_RLE.
  seeds.emplace_back(std::vector<std::uint8_t>(64, 0x2A), true);
  // Repeating runs -> HUFFMAN_PACKBITS.
  std::vector<std::uint8_t> packbits_input(128, 0x55);
  packbits_input[0] = 0x10;
  packbits_input[63] = 0x20;
  seeds.emplace_back(std::move(packbits_input), true);
  // Diverse bytes -> HUFFMAN_NO_ENCODING.
  std::vector<std::uint8_t> incompressible(64);
  for (std::size_t i = 0; i < incompressible.size(); ++i) {
    incompressible[i] = static_cast<std::uint8_t>(i * 7 + 3);
  }
  seeds.emplace_back(std::move(incompressible), false);
  // Skewed bytes -> HUFFMAN_NORMAL.
  std::vector<std::uint8_t> skewed(512);
  for (std::size_t i = 0; i < skewed.size(); ++i) {
    skewed[i] =
        static_cast<std::uint8_t>((i % 10 == 0) ? 1 : ((i % 25 == 0) ? 2 : 0));
  }
  seeds.emplace_back(std::move(skewed), true);
  return seeds;
}

void EsriHuffmanAndCompressionRoundTrip(const std::vector<std::uint8_t>& input,
                                        bool use_rle) {
  const char* input_chars = reinterpret_cast<const char*>(input.data());
  const int est_size =
      fpl_EsriHuffman::getCompressedSize(input_chars, input.size());
  EXPECT_GE(est_size, 0);

  unsigned char* raw_encoded = nullptr;
  const int encoded_len = fpl_EsriHuffman::EncodeHuffman(
      input_chars, input.size(), &raw_encoded, use_rle);
  OwnedMallocBytes encoded(raw_encoded);
  ASSERT_GT(encoded_len, 0);
  ASSERT_NE(nullptr, encoded.get());

#if defined(MEMORY_SANITIZER)
  const bool encoded_uses_huffman_normal = (encoded.get()[0] == 0);
#else
  constexpr bool encoded_uses_huffman_normal = false;
#endif
  if (!encoded_uses_huffman_normal) {
    // TODO(schwehr): Upstream LERC bug (fpl_EsriHuffman.cpp:394):
    // HUFFMAN_NORMAL allocates with malloc() without zeroing the 4-byte
    // decode-LUT read-ahead padding, tripping MSan in Huffman::DecodeOneValue.
    unsigned char* raw_decoded = nullptr;
    ASSERT_TRUE(fpl_EsriHuffman::DecodeHuffman(
        encoded.get(), static_cast<std::size_t>(encoded_len), input.size(),
        &raw_decoded));
    OwnedMallocBytes decoded(raw_decoded);
    ASSERT_NE(nullptr, decoded.get());
    EXPECT_THAT(
        std::vector<std::uint8_t>(decoded.get(), decoded.get() + input.size()),
        ElementsAreArray(input));
  }

  const std::size_t fast_est = fpl_Compression::compress_buffer(
      input_chars, input.size(), nullptr, true);
  EXPECT_GE(fast_est, 0U);

  char* raw_comp = nullptr;
  const std::size_t comp_len =
      fpl_Compression::compress_buffer(input_chars, input.size(), &raw_comp);
  OwnedMallocChars comp(raw_comp);
  ASSERT_GT(comp_len, 0U);
  ASSERT_NE(nullptr, comp.get());

#if defined(MEMORY_SANITIZER)
  const bool comp_uses_huffman_normal =
      (static_cast<unsigned char>(comp.get()[0]) == 0U);
#else
  constexpr bool comp_uses_huffman_normal = false;
#endif
  if (!comp_uses_huffman_normal) {
    char* raw_ext = nullptr;
    const std::size_t ext_len = fpl_Compression::extract_buffer(
        comp.get(), comp_len, input.size(), &raw_ext);
    OwnedMallocChars ext(raw_ext);
    EXPECT_EQ(input.size(), ext_len);
    ASSERT_NE(nullptr, ext.get());
    const auto* ext_bytes = reinterpret_cast<const std::uint8_t*>(ext.get());
    EXPECT_THAT(std::vector<std::uint8_t>(ext_bytes, ext_bytes + input.size()),
                ElementsAreArray(input));
  }
}
FUZZ_TEST(FplFuzzTest, EsriHuffmanAndCompressionRoundTrip)
    .WithDomains(
        VectorOf(Arbitrary<std::uint8_t>()).WithMinSize(1).WithMaxSize(2048),
        Arbitrary<bool>())
    .WithSeeds(GetEsriHuffmanRoundTripSeeds);

std::vector<std::tuple<std::vector<std::uint64_t>, int, int, int, bool>>
GetLosslessFpSeeds() {
  std::vector<std::tuple<std::vector<std::uint64_t>, int, int, int, bool>>
      seeds;
  // Multi-depth special IEEE-754 float bit patterns (-0.0, NaN, Inf,
  // subnormal).
  seeds.emplace_back(
      std::vector<std::uint64_t>{
          std::bit_cast<std::uint32_t>(0.0f),
          std::bit_cast<std::uint32_t>(-0.0f),
          std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN()),
          std::bit_cast<std::uint32_t>(1e-42f),
          std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity()),
          std::bit_cast<std::uint32_t>(-std::numeric_limits<float>::infinity()),
      },
      2, 2, 3, false);
  // Smooth 2D grid favoring PREDICTOR_DELTA1 / PREDICTOR_ROWS_COLS.
  std::vector<std::uint64_t> ramp(16 * 16);
  for (int r = 0; r < 16; ++r) {
    for (int c = 0; c < 16; ++c) {
      ramp[r * 16 + c] = std::bit_cast<std::uint64_t>(
          100.0 + static_cast<double>(r) * 0.5 + static_cast<double>(c) * 0.25);
    }
  }
  seeds.emplace_back(std::move(ramp), 16, 16, 1, true);
  return seeds;
}

void LosslessFpCompressionRoundTripsBitExact(
    const std::vector<std::uint64_t>& raw_bits, int cols, int rows, int depth,
    bool is_double) {
  const std::size_t count = static_cast<std::size_t>(cols) *
                            static_cast<std::size_t>(rows) *
                            static_cast<std::size_t>(depth);
  LosslessFPCompression encoder;
  if (!is_double) {
    std::vector<std::uint32_t> input_bits(count);
    for (std::size_t i = 0; i < count; ++i) {
      input_bits[i] = static_cast<std::uint32_t>(raw_bits[i % raw_bits.size()]);
    }
    ASSERT_TRUE(encoder.ComputeHuffmanCodesFlt(input_bits.data(), false, cols,
                                               rows, depth));
    const int encoded_len = encoder.compressedLength();
    ASSERT_GT(encoded_len, 1);
    std::vector<unsigned char> blob(static_cast<std::size_t>(encoded_len), 0);
    unsigned char* dst = blob.data();
    ASSERT_TRUE(encoder.EncodeHuffmanFlt(&dst));
    EXPECT_EQ(encoded_len, static_cast<int>(dst - blob.data()));
    EXPECT_NE(LercNS::PREDICTOR_UNKNOWN, Predictor::getType(blob[0]));

#if !defined(MEMORY_SANITIZER)
    std::vector<std::uint32_t> decoded_bits(count, 0);
    const unsigned char* src = blob.data();
    std::size_t rem = blob.size();
    ASSERT_TRUE(LosslessFPCompression::DecodeHuffmanFlt(
        &src, rem, decoded_bits.data(), false, cols, rows, depth));
    EXPECT_EQ(0U, rem);
    EXPECT_THAT(decoded_bits, ElementsAreArray(input_bits));
#endif
    return;
  }

  std::vector<std::uint64_t> input_bits(count);
  for (std::size_t i = 0; i < count; ++i) {
    input_bits[i] = raw_bits[i % raw_bits.size()];
  }
  ASSERT_TRUE(encoder.ComputeHuffmanCodesFlt(input_bits.data(), true, cols,
                                             rows, depth));
  const int encoded_len = encoder.compressedLength();
  ASSERT_GT(encoded_len, 1);
  std::vector<unsigned char> blob(static_cast<std::size_t>(encoded_len), 0);
  unsigned char* dst = blob.data();
  ASSERT_TRUE(encoder.EncodeHuffmanFlt(&dst));
  EXPECT_EQ(encoded_len, static_cast<int>(dst - blob.data()));
  EXPECT_NE(LercNS::PREDICTOR_UNKNOWN, Predictor::getType(blob[0]));

#if !defined(MEMORY_SANITIZER)
  std::vector<std::uint64_t> decoded_bits(count, 0);
  const unsigned char* src = blob.data();
  std::size_t rem = blob.size();
  ASSERT_TRUE(LosslessFPCompression::DecodeHuffmanFlt(
      &src, rem, decoded_bits.data(), true, cols, rows, depth));
  EXPECT_EQ(0U, rem);
  EXPECT_THAT(decoded_bits, ElementsAreArray(input_bits));
#endif
}
FUZZ_TEST(FplFuzzTest, LosslessFpCompressionRoundTripsBitExact)
    .WithDomains(
        VectorOf(Arbitrary<std::uint64_t>()).WithMinSize(1).WithMaxSize(512),
        InRange(1, 24), InRange(1, 24), InRange(1, 4), Arbitrary<bool>())
    .WithSeeds(GetLosslessFpSeeds);

std::vector<std::tuple<std::string, int, int, int, bool, bool, std::uint16_t>>
GetFplRawSeeds() {
  std::vector<std::tuple<std::string, int, int, int, bool, bool, std::uint16_t>>
      seeds;

  // LosslessFPCompression encoded seed.
  {
    const std::vector<float> vals = {1.0f, 2.0f, 3.0f, 4.0f};
    LosslessFPCompression encoder;
    if (encoder.ComputeHuffmanCodesFlt(vals.data(), false, 2, 2, 1)) {
      std::vector<unsigned char> blob(encoder.compressedLength(), 0);
      unsigned char* dst = blob.data();
      if (encoder.EncodeHuffmanFlt(&dst)) {
        seeds.emplace_back(
            std::string(reinterpret_cast<const char*>(blob.data()),
                        blob.size()),
            2, 2, 1, false, false, 16);
      }
    }
  }

  // fpl_EsriHuffman encoded seeds.
  for (const auto& [sample, use_rle] : GetEsriHuffmanRoundTripSeeds()) {
    unsigned char* raw_enc = nullptr;
    const int enc_len = fpl_EsriHuffman::EncodeHuffman(
        reinterpret_cast<const char*>(sample.data()), sample.size(), &raw_enc,
        use_rle);
    OwnedMallocBytes enc(raw_enc);
    if (enc_len > 0 && enc != nullptr) {
#if defined(MEMORY_SANITIZER)
      if (enc.get()[0] == 0U) {
        continue;
      }
#endif
      seeds.emplace_back(
          std::string(reinterpret_cast<const char*>(enc.get()), enc_len), 4, 4,
          1, false, true, static_cast<std::uint16_t>(sample.size()));
    }
  }
  return seeds;
}

// Dry-runs DecodeHuffmanFltSlice header checks and per-plane DecodeHuffman to
// avoid upstream LERC crashes, OOB reads, and leaks on corrupted streams:
// TODO(schwehr): Upstream LERC bugs: fpl_EsriHuffman.cpp:63,73,499,504
// (HUFFMAN_PACKBITS OOB read / lerc_assert leak, and assert SIGABRT for byte0 >
// 3); fpl_Lerc2Ext.cpp:778-824 (lerc_assert throw at line 811 and
// output_buffers leaks on multi-plane errors).
[[nodiscard]] bool CanSafelyDecodeFplStream(absl::string_view raw_stream,
                                            std::size_t expected_size,
                                            bool is_double) {
  if (raw_stream.empty()) {
    return true;
  }
  const auto* ptr = reinterpret_cast<const unsigned char*>(raw_stream.data());
  std::size_t rem = raw_stream.size();
  const unsigned char pred_code = *ptr++;
  --rem;
  if (pred_code > 2) {
    return true;
  }

  const std::size_t num_planes = is_double ? 8U : 4U;
  std::vector<bool> seen(num_planes, false);
  for (std::size_t plane = 0; plane < num_planes; ++plane) {
    if (rem < 6U) {
      return plane == 0U;
    }
    const unsigned char byte_index = *ptr++;
    const unsigned char best_level = *ptr++;
    std::uint32_t compressed_size = 0;
    std::memcpy(&compressed_size, ptr, sizeof(compressed_size));
    ptr += sizeof(compressed_size);
    rem -= 6U;

    if (byte_index >= num_planes || seen[byte_index] ||
        best_level > MAX_DELTA || rem < compressed_size) {
      return plane == 0U;
    }
    seen[byte_index] = true;

    if (compressed_size == 0U || ptr[0] >= 3U) {
      return false;
    }
    unsigned char* raw_out = nullptr;
    const bool ok = fpl_EsriHuffman::DecodeHuffman(ptr, compressed_size,
                                                   expected_size, &raw_out);
    OwnedMallocBytes owned_out(raw_out);
    if (!ok) {
      return false;
    }
    ptr += compressed_size;
    rem -= compressed_size;
  }
  return true;
}

void DecodeRawStreamsDoesNotCrash(absl::string_view raw_stream, int cols,
                                  int rows, int depth, bool is_double,
                                  bool direct_esri_huffman,
                                  std::uint16_t expected_output_size) {
  const auto* bytes = reinterpret_cast<const unsigned char*>(raw_stream.data());
  if (direct_esri_huffman) {
    // TODO(schwehr): Upstream LERC bugs (fpl_EsriHuffman.cpp:63,73,499,504):
    // DecodeHuffman triggers assert(ppByte[0] == HUFFMAN_NORMAL) SIGABRT when
    // byte 0 > 3, and HUFFMAN_PACKBITS (byte 0 == 3) performs OOB reads in
    // decodePackBits and throws const char* from lerc_assert(rv) before
    // assigning *output, leaking unpacked.
    if (raw_stream.empty() || bytes[0] >= 3) {
      return;
    }
    unsigned char* raw_out = nullptr;
    const bool ok = fpl_EsriHuffman::DecodeHuffman(
        bytes, raw_stream.size(), expected_output_size, &raw_out);
    OwnedMallocBytes out(raw_out);
    (void)ok;
    return;
  }

  const std::size_t elem_count = static_cast<std::size_t>(cols) *
                                 static_cast<std::size_t>(rows) *
                                 static_cast<std::size_t>(depth);
  if (!CanSafelyDecodeFplStream(raw_stream, elem_count, is_double)) {
    return;
  }
  std::vector<std::uint64_t> out(elem_count, 0);
  const unsigned char* src = bytes;
  std::size_t rem = raw_stream.size();
  try {
    (void)LosslessFPCompression::DecodeHuffmanFlt(&src, rem, out.data(),
                                                  is_double, cols, rows, depth);
  } catch (const char*) {
    // TODO(schwehr): Upstream LERC throws const char* from lerc_assert().
  }
}
FUZZ_TEST(FplFuzzTest, DecodeRawStreamsDoesNotCrash)
    .WithDomains(String().WithMaxSize(4096), InRange(1, 16), InRange(1, 16),
                 InRange(1, 4), Arbitrary<bool>(), Arbitrary<bool>(),
                 InRange<std::uint16_t>(1, 4096))
    .WithSeeds(GetFplRawSeeds);

}  // namespace
}  // namespace lerc
