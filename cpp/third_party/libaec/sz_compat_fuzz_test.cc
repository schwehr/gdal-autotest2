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
// FuzzTest suite for the libaec SZIP compatibility layer
// (third_party/libaec/src/sz_compat.c, third_party/libaec/include/szlib.h).
// Note: SZ_BufftoBuffCompress sets strm.bits_per_sample = 8 when
// bits_per_pixel is 32 or 64, skipping the sourceLen modulus check; 32/64-bit
// compression inputs must use sourceLen divisible by 4 or 8 to keep
// interleave_buffer initialized for MSan.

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
#include "third_party/libaec/include/libaec.h"
#include "third_party/libaec/include/szlib.h"

namespace libaec {
namespace {

using ::testing::AnyOf;
using ::testing::Each;
using ::testing::ElementsAreArray;

constexpr uint8_t kCanaryByte = 0xA5;
constexpr size_t kCanarySize = 16;

int SzBitsToBytes(int bits_per_pixel) {
  if (bits_per_pixel == 64) {
    return 8;
  }
  if (bits_per_pixel > 16) {
    return 4;
  }
  if (bits_per_pixel > 8) {
    return 2;
  }
  return 1;
}

bool IsValidSzParams(int bits_per_pixel, int pixels_per_block,
                     int pixels_per_scanline) {
  if (pixels_per_scanline <= 0 || pixels_per_scanline > 4096 ||
      pixels_per_block <= 0 || pixels_per_block > 256 ||
      (pixels_per_block & 1) != 0 || bits_per_pixel <= 0 ||
      (bits_per_pixel > 32 && bits_per_pixel != 64)) {
    return false;
  }
  return true;
}

std::vector<uint8_t> PackSzSamples(int bits_per_pixel, int options_mask,
                                   std::span<const uint32_t> raw_samples) {
  const int pixel_bytes = SzBitsToBytes(bits_per_pixel);
  const bool msb = (options_mask & SZ_MSB_OPTION_MASK) != 0;
  const uint32_t mask = (bits_per_pixel >= 32)
                            ? 0xFFFFFFFFu
                            : ((uint32_t{1} << bits_per_pixel) - 1u);

  std::vector<uint8_t> out;
  out.reserve(raw_samples.size() * pixel_bytes);
  for (size_t i = 0; i < raw_samples.size(); ++i) {
    if (bits_per_pixel == 64) {
      const uint64_t v =
          (static_cast<uint64_t>(raw_samples[i]) << 32) | raw_samples[i];
      for (int b = 0; b < 8; ++b) {
        const int shift = (msb ? (7 - b) : b) * 8;
        out.push_back(static_cast<uint8_t>((v >> shift) & 0xFFu));
      }
    } else {
      const uint32_t v = raw_samples[i] & mask;
      for (int b = 0; b < pixel_bytes; ++b) {
        const int shift = (msb ? (pixel_bytes - 1 - b) : b) * 8;
        out.push_back(static_cast<uint8_t>((v >> shift) & 0xFFu));
      }
    }
  }
  return out;
}

auto SzOptionsDomain() {
  return fuzztest::BitFlagCombinationOf<int>({
      SZ_ALLOW_K13_OPTION_MASK,
      SZ_CHIP_OPTION_MASK,
      SZ_EC_OPTION_MASK,
      SZ_LSB_OPTION_MASK,
      SZ_MSB_OPTION_MASK,
      SZ_NN_OPTION_MASK,
      SZ_RAW_OPTION_MASK,
  });
}

auto SzBitsPerPixelDomain() {
  return fuzztest::OneOf(fuzztest::InRange(1, 32), fuzztest::Just(64));
}

std::vector<std::tuple<int, int, int, int, size_t, std::vector<uint32_t>>>
GetSzRoundTripSeeds() {
  return {
      // 8-bit unpadded and padded scanlines with NN & all flags.
      {8, 4, 16, 0, size_t{0}, {1, 8, 15, 22, 29, 36, 43, 50, 57, 64}},
      {8,
       4,
       10,
       SZ_NN_OPTION_MASK | SZ_MSB_OPTION_MASK,
       size_t{32},
       {200, 197, 194, 191, 188, 185, 182, 179, 176, 173,
        170, 167, 164, 161, 158, 155, 152, 149, 146, 143}},
      // 12-bit and 16-bit padded scanlines.
      {12,
       4,
       16,
       SZ_NN_OPTION_MASK,
       size_t{0},
       {0, 193, 386, 579, 772, 965, 1158, 1351}},
      {16,
       4,
       10,
       SZ_MSB_OPTION_MASK | SZ_NN_OPTION_MASK,
       size_t{16},
       {0x1200, 0x1247, 0x128E, 0x12D5, 0x131C, 0x1363, 0x13AA, 0x13F1, 0x1438,
        0x147F}},
      // 24-bit non-interleaved (pixel_size = 4) and 32/64-bit interleaved.
      {24,
       4,
       16,
       SZ_NN_OPTION_MASK,
       size_t{32},
       {0x341200, 0x341205, 0x34120A, 0x34120F}},
      {32,
       4,
       16,
       SZ_NN_OPTION_MASK,
       size_t{32},
       {0x03020100u, 0x07060504u, 0x0B0A0908u, 0x0F0E0D0Cu}},
      {64,
       4,
       16,
       SZ_NN_OPTION_MASK,
       size_t{16},
       {0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u}},
  };
}

void SzRoundTripsValidInputsAcrossWidthsAndScanlines(
    int bits_per_pixel, int half_block_size, int pixels_per_scanline,
    int options_mask, size_t extra_dest_slack,
    const std::vector<uint32_t>& raw_samples) {
  const int pixels_per_block = half_block_size * 2;
  const std::vector<uint8_t> input =
      PackSzSamples(bits_per_pixel, options_mask, raw_samples);

  SZ_com_t param{};
  param.options_mask = options_mask;
  param.bits_per_pixel = bits_per_pixel;
  param.pixels_per_block = pixels_per_block;
  param.pixels_per_scanline = pixels_per_scanline;

  const size_t rsi = static_cast<size_t>(
      (pixels_per_scanline + pixels_per_block - 1) / pixels_per_block);
  const size_t internal_pixel_bytes =
      (bits_per_pixel == 32 || bits_per_pixel == 64)
          ? 1
          : static_cast<size_t>(SzBitsToBytes(bits_per_pixel));
  const size_t scanlines =
      (input.size() / internal_pixel_bytes + pixels_per_scanline - 1) /
      pixels_per_scanline;
  const size_t padded_bytes = rsi * static_cast<size_t>(pixels_per_block) *
                              internal_pixel_bytes * scanlines;

  const size_t internal_bits = (bits_per_pixel == 32 || bits_per_pixel == 64)
                                   ? 8
                                   : static_cast<size_t>(bits_per_pixel);
  const size_t max_block_bytes =
      (5 + static_cast<size_t>(pixels_per_block) * internal_bits) / 8 + 32;
  const size_t comp_cap =
      std::max(padded_bytes * 2 + 512, scanlines * rsi * max_block_bytes + 512);
  std::vector<uint8_t> compressed(comp_cap + kCanarySize, kCanaryByte);
  size_t comp_len = comp_cap;
  ASSERT_EQ(SZ_OK, SZ_BufftoBuffCompress(compressed.data(), &comp_len,
                                         input.data(), input.size(), &param));
  ASSERT_GT(comp_len, 0u);
  ASSERT_LE(comp_len, comp_cap);
  EXPECT_THAT(std::span<const uint8_t>(compressed).subspan(comp_cap),
              Each(kCanaryByte));
  compressed.resize(comp_len);

  // When input fills complete scanlines and bps >= 8 (or NN is disabled),
  // extra_dest_slack exercises oversized *destLen clamping without hitting
  // partial-scanline padding or sub-byte trailing zero fill bits.
  const size_t scanline_bytes =
      static_cast<size_t>(pixels_per_scanline) * internal_pixel_bytes;
  const bool allow_slack =
      (input.size() % scanline_bytes == 0) &&
      (bits_per_pixel >= 8 || (options_mask & SZ_NN_OPTION_MASK) == 0);
  const size_t effective_slack = allow_slack ? extra_dest_slack : 0;

  std::vector<uint8_t> decompressed(
      input.size() + effective_slack + kCanarySize, kCanaryByte);
  const size_t decomp_cap = input.size() + effective_slack;
  size_t decomp_len = decomp_cap;
  ASSERT_EQ(SZ_OK, SZ_BufftoBuffDecompress(decompressed.data(), &decomp_len,
                                           compressed.data(), compressed.size(),
                                           &param));
  EXPECT_EQ(input.size(), decomp_len);
  EXPECT_THAT(std::span<const uint8_t>(decompressed).first(input.size()),
              ElementsAreArray(input));
  EXPECT_THAT(std::span<const uint8_t>(decompressed).subspan(input.size()),
              Each(kCanaryByte));
}
FUZZ_TEST(SzCompatFuzzTest, SzRoundTripsValidInputsAcrossWidthsAndScanlines)
    // TODO(b/593837307): Expand half_block_size upper bound from 79
    // (pixels_per_block = 158) to 128 once upstream encode.c:assess_se_option()
    // (encode.c:396-416) rejects pairs with m > SE_TABLE_SIZE (90).
    .WithDomains(SzBitsPerPixelDomain(), fuzztest::InRange(1, 79),
                 fuzztest::OneOf(fuzztest::InRange(1, 128),
                                 fuzztest::ElementOf<int>({255, 256, 1024,
                                                           4096})),
                 SzOptionsDomain(), fuzztest::InRange<size_t>(0, 64),
                 fuzztest::VectorOf(fuzztest::Arbitrary<uint32_t>())
                     .WithMinSize(1)
                     .WithMaxSize(512))
    .WithSeeds(GetSzRoundTripSeeds);

std::vector<std::tuple<int, int, int, int, size_t, std::vector<uint8_t>>>
GetSzDecompressSeeds() {
  std::vector<std::tuple<int, int, int, int, size_t, std::vector<uint8_t>>>
      seeds;

  // Truncated padded-scanline compressed stream (from check_sz_input.c).
  {
    SZ_com_t param{SZ_MSB_OPTION_MASK | SZ_NN_OPTION_MASK, 8, 8, 10};
    std::vector<uint8_t> src(200);
    for (size_t i = 0; i < src.size(); ++i) {
      src[i] = static_cast<uint8_t>((i * i) / 7);
    }
    std::vector<uint8_t> comp(src.size() * 2 + 256);
    size_t comp_len = comp.size();
    EXPECT_EQ(SZ_OK, SZ_BufftoBuffCompress(comp.data(), &comp_len, src.data(),
                                           src.size(), &param));
    comp.resize(comp_len);
    seeds.emplace_back(8, 4, 10, SZ_MSB_OPTION_MASK | SZ_NN_OPTION_MASK,
                       src.size(), comp);
    comp.resize(comp.size() / 2);
    seeds.emplace_back(8, 4, 10, SZ_MSB_OPTION_MASK | SZ_NN_OPTION_MASK,
                       src.size(), std::move(comp));
  }

  // Corrupt SE bitstream triggering AEC_DATA_ERROR inside
  // SZ_BufftoBuffDecompress.
  {
    std::vector<uint8_t> corrupt(32, 0x00);
    corrupt[0] = 0b00010000;
    corrupt[13] = 0x80;
    seeds.emplace_back(8, 4, 8, 0, size_t{16}, std::move(corrupt));
  }

  return seeds;
}

void SzDecompressHandlesArbitraryAndTruncatedBytes(
    int bits_per_pixel, int half_block_size, int pixels_per_scanline,
    int options_mask, size_t dest_len, const std::vector<uint8_t>& compressed) {
  const int pixels_per_block = half_block_size * 2;
  SZ_com_t param{};
  param.options_mask = options_mask;
  param.bits_per_pixel = bits_per_pixel;
  param.pixels_per_block = pixels_per_block;
  param.pixels_per_scanline = pixels_per_scanline;

  std::vector<uint8_t> dest(dest_len + kCanarySize, kCanaryByte);
  uint8_t dummy_in = 0;
  size_t out_len = dest_len;
  const int status = SZ_BufftoBuffDecompress(
      dest.data(), &out_len, compressed.empty() ? &dummy_in : compressed.data(),
      compressed.size(), &param);

  EXPECT_THAT(status, AnyOf(SZ_OK, AEC_DATA_ERROR, AEC_MEM_ERROR));
  if (status == SZ_OK) {
    EXPECT_LE(out_len, dest_len);
  }
  EXPECT_THAT(std::span<const uint8_t>(dest).subspan(dest_len),
              Each(kCanaryByte));
}
FUZZ_TEST(SzCompatFuzzTest, SzDecompressHandlesArbitraryAndTruncatedBytes)
    .WithDomains(
        SzBitsPerPixelDomain(), fuzztest::InRange(1, 128),
        fuzztest::InRange(1, 512), SzOptionsDomain(),
        fuzztest::InRange<size_t>(0, 4096),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(4096))
    .WithSeeds(GetSzDecompressSeeds);

void SzCompressHandlesArbitraryBytesAndSmallDest(
    int bits_per_pixel, int half_block_size, int pixels_per_scanline,
    int options_mask, size_t dest_len, const std::vector<uint8_t>& source) {
  const int pixels_per_block = half_block_size * 2;
  SZ_com_t param{};
  param.options_mask = options_mask;
  param.bits_per_pixel = bits_per_pixel;
  param.pixels_per_block = pixels_per_block;
  param.pixels_per_scanline = pixels_per_scanline;

  // TODO(b/593837703): Remove sourceLen alignment guard once upstream
  // sz_compat.c:171-189 checks word-size divisibility before
  // interleave_buffer() so 32/64-bit trailing bytes are not left uninitialized
  // (MSan).
  size_t source_len = source.size();
  const bool interleave = bits_per_pixel == 32 || bits_per_pixel == 64;
  if (interleave) {
    const size_t word_bytes = static_cast<size_t>(bits_per_pixel / 8);
    source_len = (source_len / word_bytes) * word_bytes;
  }

  std::vector<uint8_t> dest(dest_len + kCanarySize, kCanaryByte);
  uint8_t dummy_in = 0;
  size_t out_len = dest_len;
  const int status = SZ_BufftoBuffCompress(
      dest.data(), &out_len, source_len == 0 ? &dummy_in : source.data(),
      source_len, &param);

  const int pixel_size = interleave ? 1 : SzBitsToBytes(bits_per_pixel);
  if (source_len % pixel_size != 0) {
    EXPECT_EQ(SZ_PARAM_ERROR, status);
  } else {
    EXPECT_THAT(status, AnyOf(SZ_OK, SZ_OUTBUFF_FULL));
    EXPECT_LE(out_len, dest_len);
  }
  EXPECT_THAT(std::span<const uint8_t>(dest).subspan(dest_len),
              Each(kCanaryByte));
}
FUZZ_TEST(SzCompatFuzzTest, SzCompressHandlesArbitraryBytesAndSmallDest)
    .WithDomains(
        SzBitsPerPixelDomain(), fuzztest::InRange(1, 128),
        fuzztest::InRange(1, 512), SzOptionsDomain(),
        fuzztest::InRange<size_t>(0, 2048),
        fuzztest::VectorOf(fuzztest::Arbitrary<uint8_t>()).WithMaxSize(2048));

void SzRejectsInvalidParameters(int bits_per_pixel, int pixels_per_block,
                                int pixels_per_scanline, int options_mask) {
  if (IsValidSzParams(bits_per_pixel, pixels_per_block, pixels_per_scanline)) {
    return;
  }
  SZ_com_t param{};
  param.options_mask = options_mask;
  param.bits_per_pixel = bits_per_pixel;
  param.pixels_per_block = pixels_per_block;
  param.pixels_per_scanline = pixels_per_scanline;

  std::array<uint8_t, 64> src{};
  std::array<uint8_t, 256> dst{};
  size_t dst_len = dst.size();
  EXPECT_EQ(SZ_PARAM_ERROR,
            SZ_BufftoBuffCompress(dst.data(), &dst_len, src.data(), src.size(),
                                  &param));
  dst_len = dst.size();
  EXPECT_EQ(SZ_PARAM_ERROR,
            SZ_BufftoBuffDecompress(dst.data(), &dst_len, src.data(),
                                    src.size(), &param));
}
FUZZ_TEST(SzCompatFuzzTest, SzRejectsInvalidParameters)
    .WithDomains(fuzztest::OneOf(fuzztest::InRange(-10, 70),
                                 fuzztest::Arbitrary<int>()),
                 // TODO(b/593837489): Widen pixels_per_block to
                 // Arbitrary<int>() once upstream sz_compat.c:73-85 caps
                 // pixels_per_block <= 256.
                 fuzztest::InRange(-10, 512),
                 fuzztest::OneOf(fuzztest::InRange(-10, 4110),
                                 fuzztest::Arbitrary<int>()),
                 fuzztest::Arbitrary<int>());

TEST(SzCompatFuzzTest, KnownUpstreamSeTableOverflowOnWideBlock) {
  // Pins b/593837307 (upstream encode.c:396-416, assess_se_option) triggered
  // via SZ_BufftoBuffCompress() with pixels_per_block = 248 and 4-bit scanline
  // 2 ({3, 1, 4, 1, 1, 13, 1} padded with zeros). Compress succeeds, but
  // Decompress returns AEC_DATA_ERROR (-3) on m = 118 > SE_TABLE_SIZE (90).
  const std::vector<uint32_t> raw_samples = {
      1388853028, 1053858274, 3087759936, 2512279765, 513,    5,
      33,         1981513999, 5,          2419330607, 524289, 2166122903,
      606489022,  576696848,  3,          536870913,  4,      1,
      1,          674618685,  1,          1,          1,      1,
      1,          1610612735, 2147483652};
  const int options_mask = SZ_LSB_OPTION_MASK | SZ_MSB_OPTION_MASK;
  const std::vector<uint8_t> input =
      PackSzSamples(4, options_mask, raw_samples);

  SZ_com_t param{};
  param.options_mask = options_mask;
  param.bits_per_pixel = 4;
  param.pixels_per_block = 248;
  param.pixels_per_scanline = 7;

  std::vector<uint8_t> compressed(4096, kCanaryByte);
  size_t comp_len = compressed.size();
  ASSERT_EQ(SZ_OK, SZ_BufftoBuffCompress(compressed.data(), &comp_len,
                                         input.data(), input.size(), &param));

  std::vector<uint8_t> decompressed(input.size(), kCanaryByte);
  size_t decomp_len = decompressed.size();
  EXPECT_EQ(AEC_DATA_ERROR,
            SZ_BufftoBuffDecompress(decompressed.data(), &decomp_len,
                                    compressed.data(), comp_len, &param));
}

}  // namespace
}  // namespace libaec
