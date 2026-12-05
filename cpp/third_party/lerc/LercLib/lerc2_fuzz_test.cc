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
// Fuzz tests for LercNS::Lerc2 (third_party/lerc/LercLib/Lerc2.cpp).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/types/span.h"
#include "third_party/lerc/LercLib/BitMask.h"
#include "third_party/lerc/LercLib/Defines.h"
#include "third_party/lerc/LercLib/Lerc2.h"  // IWYU pragma: associated
#include "third_party/lerc/google/util/lerc_test_util.h"

namespace lerc {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::Domain;
using ::fuzztest::ElementOf;
using ::fuzztest::InRange;
using ::fuzztest::OneOf;
using ::fuzztest::StructOf;
using ::fuzztest::VectorOf;
using ::LercNS::BitMask;
using ::LercNS::Byte;
using ::LercNS::Lerc2;

constexpr std::uint64_t kMaxDecodeElements = 65536ULL;
constexpr std::size_t kMaxMutatedBlobBytes = 16384U;

template <typename T>
std::vector<Byte> EncodeLerc2Blob(int version, int n_depth, int n_cols,
                                  int n_rows, const Byte* mask_bits,
                                  const std::vector<T>& pixels,
                                  double max_z_err, bool encode_mask = true) {
  Lerc2 encoder;
  if (!encoder.SetEncoderToOldVersion(version) ||
      !encoder.Set(n_depth, n_cols, n_rows, mask_bits)) {
    return {};
  }
  const unsigned int needed = encoder.ComputeNumBytesNeededToWrite(
      pixels.data(), max_z_err, encode_mask);
  if (needed == 0U) {
    return {};
  }
  const unsigned int alloc_bytes = needed + (version == 2 ? 4U : 0U);
  std::vector<Byte> blob(alloc_bytes, 0);
  Byte* dst = blob.data();
  if (!encoder.Encode(pixels.data(), &dst)) {
    return {};
  }
  blob.resize(static_cast<std::size_t>(dst - blob.data()));
  return blob;
}

std::vector<Byte> BuildBaseLerc2Blob(int index) {
  switch (index) {
    case 0: {
      // v2 int16 simple tiling.
      std::vector<std::int16_t> data = {-10, -5, 0, 5, 10, 15, 20, 25, 30};
      return EncodeLerc2Blob(2, 1, 3, 3, nullptr, data, 0.5);
    }
    case 1: {
      // v2 uint16 LUT tiling.
      std::vector<std::uint16_t> data(64, 10);
      data[3] = 200;
      data[19] = 450;
      return EncodeLerc2Blob(2, 1, 8, 8, nullptr, data, 0.5);
    }
    case 2: {
      // v3 int32 with bitmask.
      BitMask mask(4, 4);
      mask.SetAllValid();
      mask.SetInvalid(0, 0);
      mask.SetInvalid(3, 3);
      std::vector<int> data(16);
      for (int i = 0; i < 16; ++i) {
        data[i] = i * 100 - 400;
      }
      return EncodeLerc2Blob(3, 1, 4, 4, mask.Bits(), data, 2.0);
    }
    case 3: {
      // v4 uint8 multi-depth Huffman.
      std::vector<Byte> data(64 * 2);
      for (int i = 0; i < 64; ++i) {
        data[i * 2 + 0] = static_cast<Byte>((i % 5) * 10);
        data[i * 2 + 1] = static_cast<Byte>((i % 3) * 15);
      }
      return EncodeLerc2Blob(4, 2, 8, 8, nullptr, data, 0.5);
    }
    case 4: {
      // v4 signed char DeltaHuffman with mask.
      BitMask mask(8, 8);
      mask.SetAllValid();
      mask.SetInvalid(2, 3);
      std::vector<signed char> data(64);
      for (int i = 0; i < 64; ++i) {
        data[i] = static_cast<signed char>((i * 2) % 40 - 20);
      }
      return EncodeLerc2Blob(4, 1, 8, 8, mask.Bits(), data, 0.5);
    }
    case 5: {
      // v5 int16 multi-depth diff-slice encoding.
      std::vector<std::int16_t> data(16 * 3);
      for (int i = 0; i < 16; ++i) {
        data[i * 3 + 0] = static_cast<std::int16_t>(i * 10);
        data[i * 3 + 1] = static_cast<std::int16_t>(i * 10 + 1);
        data[i * 3 + 2] = static_cast<std::int16_t>(i * 10 + 2);
      }
      return EncodeLerc2Blob(5, 3, 4, 4, nullptr, data, 0.5);
    }
    case 6: {
      // v6 double one-sweep uncompressed high-entropy masked.
      BitMask mask(5, 5);
      mask.SetAllValid();
      mask.SetInvalid(1, 2);
      std::vector<double> data(25);
      std::uint64_t state = 0x9E3779B97F4A7C15ULL;
      for (double& val : data) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        val = static_cast<double>(state & 0xFFFFFFFFULL) * 0.00123;
      }
      return EncodeLerc2Blob(6, 1, 5, 5, mask.Bits(), data, 0.0);
    }
    case 7: {
      // v6 multi-depth constant image.
      std::vector<unsigned int> data(12 * 2, 77U);
      return EncodeLerc2Blob(6, 2, 4, 3, nullptr, data, 0.5);
    }
    case 8: {
      // v6 float lossy.
      std::vector<float> data(16);
      for (int i = 0; i < 16; ++i) {
        data[i] = static_cast<float>(i) * 1.25f - 4.0f;
      }
      return EncodeLerc2Blob(6, 1, 4, 4, nullptr, data, 0.25);
    }
    default: {
#if defined(MEMORY_SANITIZER)
      // TODO(schwehr): Upstream LERC bug (fpl_EsriHuffman.cpp:394):
      // EncodeHuffman HUFFMAN_NORMAL allocates with malloc() without zeroing
      // trailing LUT padding, tripping MSan in ComputeChecksumFletcher32.
      return {};
#else
      // v6 float lossless (IEM_DeltaDeltaHuffman).
      std::vector<float> data(16 * 16);
      for (int r = 0; r < 16; ++r) {
        for (int c = 0; c < 16; ++c) {
          data[r * 16 + c] = 50.0f + static_cast<float>(r) * 0.5f +
                             static_cast<float>(c) * 0.25f;
        }
      }
      return EncodeLerc2Blob(6, 1, 16, 16, nullptr, data, 0.0);
#endif
    }
  }
}

struct ByteMutation {
  std::uint16_t offset = 0;
  std::uint8_t value = 0;
  std::uint8_t op = 0;
};

struct Lerc2MutationSpec {
  int base_blob_index = 0;
  std::vector<ByteMutation> mutations;
  bool recompute_header_and_checksum = true;
};

Domain<Lerc2MutationSpec> Lerc2MutationSpecDomain() {
  return StructOf<Lerc2MutationSpec>(
      InRange(0, 9),
      VectorOf(StructOf<ByteMutation>(Arbitrary<std::uint16_t>(),
                                      Arbitrary<std::uint8_t>(),
                                      InRange<std::uint8_t>(0, 4)))
          .WithMaxSize(16),
      Arbitrary<bool>());
}

template <typename T>
void DecodeTypedLerc2(Lerc2& decoder, absl::Span<const Byte> blob,
                      const Lerc2::HeaderInfo& hd) {
  const std::size_t elem_count = static_cast<std::size_t>(hd.nRows) *
                                 static_cast<std::size_t>(hd.nCols) *
                                 static_cast<std::size_t>(hd.nDepth);
  std::vector<T> decoded(elem_count);
  BitMask mask(hd.nCols, hd.nRows);
  const Byte* ptr = blob.data();
  std::size_t remaining = blob.size();
  if (decoder.Decode(&ptr, remaining, decoded.data(), mask.Bits())) {
    EXPECT_LE(remaining, blob.size());
  }
}

void MutatedValidLerc2BlobDecodeDoesNotCrash(const Lerc2MutationSpec& spec) {
  std::vector<Byte> blob = BuildBaseLerc2Blob(spec.base_blob_index);
  if (blob.empty()) {
    return;
  }

  for (const ByteMutation& mutation : spec.mutations) {
    if (blob.empty()) {
      break;
    }
    const std::size_t pos =
        static_cast<std::size_t>(mutation.offset) % blob.size();
    switch (mutation.op) {
      case 0:
        blob[pos] = mutation.value;
        break;
      case 1:
        blob[pos] ^= mutation.value;
        break;
      case 2:
        if (blob.size() < kMaxMutatedBlobBytes) {
          blob.insert(blob.begin() + static_cast<std::ptrdiff_t>(pos),
                      mutation.value);
        }
        break;
      case 3:
        blob.erase(blob.begin() + static_cast<std::ptrdiff_t>(pos));
        break;
      default:
        blob.resize(std::max<std::size_t>(1U, pos));
        break;
    }
  }

  if (spec.recompute_header_and_checksum &&
      blob.size() >= kLerc2VersionOffset + sizeof(int)) {
    const int version = ReadPod<int>(blob, kLerc2VersionOffset);
    const std::size_t blob_size_offset =
        version >= 4 ? kLerc2BlobSizeOffset
                     : (version == 3 ? kLerc2BlobSizeOffset - sizeof(int)
                                     : kLerc2BlobSizeOffset - 2U * sizeof(int));
    if (blob.size() >= blob_size_offset + sizeof(int)) {
      WritePodAt(blob, blob_size_offset, static_cast<int>(blob.size()));
    }
    if (version >= 3) {
      (void)RecomputeChecksum(blob);
    }
  }

  Lerc2::HeaderInfo hd{};
  bool has_mask = false;
  if (!Lerc2::GetHeaderInfo(blob.data(), blob.size(), hd, has_mask)) {
    return;
  }

  if (hd.TryHuffmanFlt() && !spec.mutations.empty()) {
    // TODO(schwehr): Upstream LERC bugs (fpl_Lerc2Ext.cpp:778-824,
    // fpl_EsriHuffman.cpp:63,73,499,504): corrupted v6 IEM_DeltaDeltaHuffman
    // streams trigger uncaught const char* from lerc_assert, assert SIGABRT,
    // decodePackBits OOB reads, and memory leaks in Lerc2::Decode. Unmutated
    // base blob 9 and DirectOptionsRoundTrip still cover valid decoding.
    return;
  }

  EXPECT_GE(hd.version, 0);
  EXPECT_LE(hd.version, Lerc2::CurrentVersion());
  EXPECT_GT(hd.nCols, 0);
  EXPECT_GT(hd.nRows, 0);
  EXPECT_GT(hd.nDepth, 0);

  const std::uint64_t total_elements = static_cast<std::uint64_t>(hd.nRows) *
                                       static_cast<std::uint64_t>(hd.nCols) *
                                       static_cast<std::uint64_t>(hd.nDepth);
  if (total_elements > kMaxDecodeElements) {
    return;
  }

  Lerc2 decoder;
  if (hd.version >= 4 && hd.nDepth <= 64) {
    std::vector<double> mins(static_cast<std::size_t>(hd.nDepth), 0.0);
    std::vector<double> maxs(static_cast<std::size_t>(hd.nDepth), 0.0);
    (void)decoder.GetRanges(blob.data(), blob.size(), mins.data(), maxs.data());
  }

  switch (hd.dt) {
    case Lerc2::DT_Char:
      DecodeTypedLerc2<signed char>(decoder, blob, hd);
      break;
    case Lerc2::DT_Byte:
      DecodeTypedLerc2<Byte>(decoder, blob, hd);
      break;
    case Lerc2::DT_Short:
      DecodeTypedLerc2<std::int16_t>(decoder, blob, hd);
      break;
    case Lerc2::DT_UShort:
      DecodeTypedLerc2<std::uint16_t>(decoder, blob, hd);
      break;
    case Lerc2::DT_Int:
      DecodeTypedLerc2<int>(decoder, blob, hd);
      break;
    case Lerc2::DT_UInt:
      DecodeTypedLerc2<unsigned int>(decoder, blob, hd);
      break;
    case Lerc2::DT_Float:
      DecodeTypedLerc2<float>(decoder, blob, hd);
      break;
    case Lerc2::DT_Double:
      DecodeTypedLerc2<double>(decoder, blob, hd);
      break;
    default:
      break;
  }
}
FUZZ_TEST(Lerc2FuzzTest, MutatedValidLerc2BlobDecodeDoesNotCrash)
    .WithDomains(Lerc2MutationSpecDomain());

struct Lerc2DirectSpec {
  int version = 6;
  int data_type = 4;
  int n_depth = 1;
  int n_cols = 8;
  int n_rows = 8;
  bool use_mask = false;
  bool two_band_shared_mask = false;
  bool use_set_min_max = false;
  bool set_nodata_values = false;
  bool set_all_int = false;
  double max_z_err = 0.5;
  int pattern = 0;
  std::vector<std::uint8_t> raw_bytes;
};

Domain<Lerc2DirectSpec> Lerc2DirectSpecDomain() {
  return StructOf<Lerc2DirectSpec>(
      InRange(2, 6), InRange(0, 7), InRange(1, 4),
      OneOf(InRange(1, 20), InRange(72, 80)),
      OneOf(InRange(1, 20), InRange(72, 80)), Arbitrary<bool>(),
      Arbitrary<bool>(), Arbitrary<bool>(), Arbitrary<bool>(),
      Arbitrary<bool>(),
      ElementOf<double>({-0.01, 0.0, 0.0001, 0.25, 0.5, 4.0}), InRange(0, 3),
      VectorOf(Arbitrary<std::uint8_t>()).WithMaxSize(2048));
}

std::vector<std::tuple<Lerc2DirectSpec>> GetLerc2DirectSeeds() {
  std::vector<std::tuple<Lerc2DirectSpec>> seeds;
  // Trigger TryBitPlaneCompression (requires >= 5000 valid pixels and negative
  // maxZError on integer data).
  seeds.emplace_back(Lerc2DirectSpec{
      .version = 6,
      .data_type = 3,
      .n_depth = 1,
      .n_cols = 80,
      .n_rows = 80,
      .use_mask = false,
      .two_band_shared_mask = false,
      .use_set_min_max = false,
      .set_nodata_values = false,
      .set_all_int = false,
      .max_z_err = -0.01,
      .pattern = 1,
      .raw_bytes = {},
  });
  // Trigger TryRaiseMaxZError on decimal-quantized floats.
  seeds.emplace_back(Lerc2DirectSpec{
      .version = 6,
      .data_type = 6,
      .n_depth = 1,
      .n_cols = 12,
      .n_rows = 12,
      .use_mask = true,
      .two_band_shared_mask = true,
      .use_set_min_max = true,
      .set_nodata_values = false,
      .set_all_int = false,
      .max_z_err = 0.0001,
      .pattern = 2,
      .raw_bytes = {},
  });
  // Trigger SetNoDataValues + SetIsAllInt + 2-band shared mask.
  seeds.emplace_back(Lerc2DirectSpec{
      .version = 6,
      .data_type = 7,
      .n_depth = 2,
      .n_cols = 8,
      .n_rows = 8,
      .use_mask = true,
      .two_band_shared_mask = true,
      .use_set_min_max = false,
      .set_nodata_values = true,
      .set_all_int = true,
      .max_z_err = 0.5,
      .pattern = 1,
      .raw_bytes = {},
  });
  return seeds;
}

template <typename T>
std::vector<T> BuildDirectPixels(const Lerc2DirectSpec& spec) {
  const std::size_t n_pix = static_cast<std::size_t>(spec.n_cols) * spec.n_rows;
  const std::size_t count = n_pix * spec.n_depth;
  std::vector<T> pixels(count, static_cast<T>(0));
  for (std::size_t i = 0; i < count; ++i) {
    if (spec.pattern == 0) {
      pixels[i] = static_cast<T>((i % 7) + 1);
    } else if (spec.pattern == 1) {
      if constexpr (std::is_unsigned_v<T>) {
        pixels[i] = static_cast<T>((i % 64) * 2);
      } else {
        pixels[i] = static_cast<T>(static_cast<int>(i % 64) - 16);
      }
    } else if (spec.pattern == 2) {
      // Decimal multiples of 0.1 for TryRaiseMaxZError.
      pixels[i] = static_cast<T>(static_cast<double>(i % 20) * 0.1 + 1.0);
    } else if (!spec.raw_bytes.empty()) {
      T elem{};
      std::array<std::uint8_t, sizeof(T)> bytes{};
      for (std::size_t b = 0; b < sizeof(T); ++b) {
        bytes[b] = spec.raw_bytes[(i * sizeof(T) + b) % spec.raw_bytes.size()];
      }
      std::memcpy(&elem, bytes.data(), sizeof(T));
      if constexpr (std::is_floating_point_v<T>) {
        if (!std::isfinite(elem)) {
          elem = static_cast<T>(0);
        } else if (spec.max_z_err > 0.0) {
          const double limit = std::is_same_v<T, float> ? 1e4 : 1e12;
          elem = static_cast<T>(
              std::clamp(static_cast<double>(elem), -limit, limit));
        }
      } else if constexpr (std::is_same_v<T, int>) {
        if (spec.n_depth > 1) {
          // TODO(schwehr): Upstream LERC bug (Lerc2.cpp:1817,1839,1847):
          // Lerc2::ComputeDiffSliceInt casts double diffs to int before bounds
          // checks or subtracts without overflow protection when slice deltas
          // exceed int32 range.
          elem = std::clamp(elem, -(1 << 29), (1 << 29));
        }
      } else if constexpr (std::is_same_v<T, unsigned int>) {
        if (spec.n_depth > 1) {
          // TODO(schwehr): Upstream LERC bug (Lerc2.cpp:1817,1839,1847):
          // keep multi-depth unsigned int deltas within signed int32 range.
          elem &= 0x3FFFFFFFU;
        }
      }
      pixels[i] = elem;
    }
  }
  return pixels;
}

template <typename T>
void RunTypedDirectRoundTrip(const Lerc2DirectSpec& spec) {
#if defined(MEMORY_SANITIZER)
  if constexpr (std::is_floating_point_v<T>) {
    if (spec.version >= 6 && spec.max_z_err == 0.0) {
      // TODO(schwehr): Upstream LERC bug (fpl_EsriHuffman.cpp:394):
      // EncodeHuffman HUFFMAN_NORMAL allocates with malloc() without zeroing
      // trailing LUT padding, tripping MSan in ComputeChecksumFletcher32.
      return;
    }
  }
#endif
  const int n_pix = spec.n_cols * spec.n_rows;
  BitMask mask(spec.n_cols, spec.n_rows);
  mask.SetAllValid();
  if (spec.use_mask && n_pix > 1) {
    for (int i = 0; i < n_pix; ++i) {
      if (!spec.raw_bytes.empty() &&
          (spec.raw_bytes[i % spec.raw_bytes.size()] & 3U) == 0U) {
        mask.SetInvalid(i);
      }
    }
    mask.SetInvalid(0);
    // Ensure at least one valid pixel so SetMinMax tests valid min/max.
    mask.SetValid(n_pix - 1);
  }
  const Byte* mask_ptr = spec.use_mask ? mask.Bits() : nullptr;

  const std::vector<T> pixels = BuildDirectPixels<T>(spec);

  Lerc2 encoder;
  ASSERT_TRUE(encoder.SetEncoderToOldVersion(spec.version));
  if (spec.version < 4 && spec.n_depth > 1) {
    EXPECT_FALSE(encoder.Set(spec.n_depth, spec.n_cols, spec.n_rows, mask_ptr));
    return;
  }
  ASSERT_TRUE(encoder.Set(spec.n_depth, spec.n_cols, spec.n_rows, mask_ptr));

  const bool expect_v6_ok = (spec.version >= 6);
  EXPECT_EQ(expect_v6_ok,
            encoder.SetNoDataValues(spec.set_nodata_values, -99.0, -99.0));
  EXPECT_EQ(expect_v6_ok,
            encoder.SetNumBlobsMoreToCome(spec.two_band_shared_mask ? 1 : 0));
  EXPECT_EQ(expect_v6_ok, encoder.SetIsAllInt(spec.set_all_int));

  if (spec.use_set_min_max && spec.n_depth == 1) {
    double min_val = static_cast<double>(pixels[n_pix - 1]);
    double max_val = min_val;
    for (int i = 0; i < n_pix; ++i) {
      if (!spec.use_mask || mask.IsValid(i)) {
        min_val = std::min(min_val, static_cast<double>(pixels[i]));
        max_val = std::max(max_val, static_cast<double>(pixels[i]));
      }
    }
    EXPECT_TRUE(encoder.SetMinMax(1, min_val, max_val));
  } else {
    encoder.ClearMinMax();
  }

  const unsigned int needed = encoder.ComputeNumBytesNeededToWrite(
      pixels.data(), spec.max_z_err, /*encodeMask=*/true);
  if (std::is_floating_point_v<T> && spec.max_z_err < 0.0) {
    EXPECT_EQ(0U, needed);
    return;
  }
  ASSERT_GT(needed, 0U);

  const unsigned int alloc0 = needed + (spec.version == 2 ? 4U : 0U);
  std::vector<Byte> blob0(alloc0, 0);
  Byte* dst0 = blob0.data();
  ASSERT_TRUE(encoder.Encode(pixels.data(), &dst0));
  ASSERT_EQ(needed, static_cast<unsigned int>(dst0 - blob0.data()));
  blob0.resize(needed);

  std::vector<Byte> combined_blob = blob0;
  std::vector<Byte> blob1;
  if (spec.two_band_shared_mask && spec.version >= 6) {
    ASSERT_TRUE(encoder.SetNumBlobsMoreToCome(0));
    const unsigned int needed1 = encoder.ComputeNumBytesNeededToWrite(
        pixels.data(), spec.max_z_err, /*encodeMask=*/false);
    ASSERT_GT(needed1, 0U);
    blob1.assign(needed1, 0);
    Byte* dst1 = blob1.data();
    ASSERT_TRUE(encoder.Encode(pixels.data(), &dst1));
    ASSERT_EQ(needed1, static_cast<unsigned int>(dst1 - blob1.data()));
    combined_blob.insert(combined_blob.end(), blob1.begin(), blob1.end());
  }

  Lerc2::HeaderInfo hd{};
  bool has_mask = false;
  ASSERT_TRUE(Lerc2::GetHeaderInfo(blob0.data(), blob0.size(), hd, has_mask));
  EXPECT_EQ(spec.version, hd.version);
  EXPECT_EQ(spec.n_depth, hd.nDepth);
  EXPECT_EQ(spec.n_cols, hd.nCols);
  EXPECT_EQ(spec.n_rows, hd.nRows);

  Lerc2 decoder;
  if (spec.version >= 4) {
    std::vector<double> mins(spec.n_depth, 0.0);
    std::vector<double> maxs(spec.n_depth, 0.0);
    EXPECT_TRUE(decoder.GetRanges(blob0.data(), blob0.size(), mins.data(),
                                  maxs.data()));
    for (int d = 0; d < spec.n_depth; ++d) {
      EXPECT_LE(mins[d], maxs[d]);
    }
  }

  const Byte* src_ptr = combined_blob.data();
  std::size_t rem = combined_blob.size();
  const int bands_to_decode = blob1.empty() ? 1 : 2;
  for (int band = 0; band < bands_to_decode; ++band) {
    std::vector<T> decoded(pixels.size(), static_cast<T>(0));
    BitMask out_mask(spec.n_cols, spec.n_rows);
    ASSERT_TRUE(decoder.Decode(&src_ptr, rem, decoded.data(), out_mask.Bits()));

    for (int k = 0; k < n_pix; ++k) {
      const bool expected_valid = !spec.use_mask || mask.IsValid(k);
      EXPECT_EQ(expected_valid, out_mask.IsValid(k) != 0);
      if (!expected_valid) {
        continue;
      }
      for (int d = 0; d < spec.n_depth; ++d) {
        const std::size_t idx = static_cast<std::size_t>(k) * spec.n_depth + d;
        if (spec.max_z_err <= 0.0 && std::is_floating_point_v<T>) {
          EXPECT_EQ(pixels[idx], decoded[idx]);
        } else if (std::is_floating_point_v<T>) {
          const double ulp_tol =
              std::is_same_v<T, float>
                  ? 1e-4 * std::abs(static_cast<double>(pixels[idx])) + 1e-5
                  : 1e-11 * std::abs(static_cast<double>(pixels[idx])) + 1e-12;
          EXPECT_NEAR(static_cast<double>(pixels[idx]),
                      static_cast<double>(decoded[idx]),
                      spec.max_z_err * 1.05 + ulp_tol);
        } else {
          // Negative maxZError activates TryBitPlaneCompression which can
          // drop noisy LSB planes, so skip strict tolerance check when < 0.
          if (spec.max_z_err >= 0.0) {
            const double tol = std::max(0.5, std::floor(spec.max_z_err)) + 1.0;
            EXPECT_LE(std::abs(static_cast<double>(pixels[idx]) -
                               static_cast<double>(decoded[idx])),
                      tol);
          }
        }
      }
    }
  }
  EXPECT_EQ(0U, rem);
}

void DirectOptionsRoundTrip(const Lerc2DirectSpec& spec) {
  switch (spec.data_type) {
    case 0:
      RunTypedDirectRoundTrip<signed char>(spec);
      break;
    case 1:
      RunTypedDirectRoundTrip<Byte>(spec);
      break;
    case 2:
      RunTypedDirectRoundTrip<std::int16_t>(spec);
      break;
    case 3:
      RunTypedDirectRoundTrip<std::uint16_t>(spec);
      break;
    case 4:
      RunTypedDirectRoundTrip<int>(spec);
      break;
    case 5:
      RunTypedDirectRoundTrip<unsigned int>(spec);
      break;
    case 6:
      RunTypedDirectRoundTrip<float>(spec);
      break;
    default:
      RunTypedDirectRoundTrip<double>(spec);
      break;
  }
}
FUZZ_TEST(Lerc2FuzzTest, DirectOptionsRoundTrip)
    .WithDomains(Lerc2DirectSpecDomain())
    .WithSeeds(GetLerc2DirectSeeds);

}  // namespace
}  // namespace lerc
