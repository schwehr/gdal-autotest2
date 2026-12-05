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
// Fuzz tests for legacy LERC1 decoding: BitStuffer and CntZImage
// (third_party/lerc/LercLib/Lerc1Decode/{BitStuffer,CntZImage}.cpp).

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/strings/string_view.h"
#include "third_party/absl/types/span.h"
#include "third_party/lerc/LercLib/BitMask.h"
#include "third_party/lerc/LercLib/Defines.h"
#include "third_party/lerc/LercLib/Lerc.h"
#include "third_party/lerc/LercLib/Lerc1Decode/BitStuffer.h"
#include "third_party/lerc/LercLib/Lerc1Decode/CntZImage.h"  // IWYU pragma: associated
#include "third_party/lerc/LercLib/Lerc1Decode/Image.h"
#include "third_party/lerc/LercLib/RLE.h"
#include "third_party/lerc/google/util/lerc_private_test_util.h"
#include "third_party/lerc/google/util/lerc_test_util.h"

#ifndef HAVE_LERC1_DECODE
#error "Lerc1Decode fuzz tests require HAVE_LERC1_DECODE"
#endif

namespace lerc {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::Domain;
using ::fuzztest::Finite;
using ::fuzztest::InRange;
using ::fuzztest::Just;
using ::fuzztest::OneOf;
using ::fuzztest::String;
using ::fuzztest::StructOf;
using ::fuzztest::VectorOf;
using ::LercNS::BitMask;
using ::LercNS::BitStuffer;
using ::LercNS::Byte;
using ::LercNS::CntZ;
using ::LercNS::CntZImage;
using ::LercNS::ErrCode;
using ::LercNS::Image;
using ::LercNS::Lerc;
using ::LercNS::RLE;
using ::testing::ElementsAreArray;

constexpr std::uint64_t kMaxLerc1Pixels = 65536ULL;

void BitStufferRoundTripsWithV2Encoder(
    const std::vector<std::uint32_t>& values) {
  AlignedBitStuffer2Stream encoded;
  ASSERT_TRUE(EncodeSimpleV2Aligned(values, encoded));

  const BitStuffer decoder;
  const Byte* ptr = encoded.data();
  std::size_t rem = encoded.byte_length;
  std::vector<unsigned int> decoded;
  ASSERT_TRUE(decoder.read(&ptr, rem, decoded, values.size()));
  EXPECT_EQ(encoded.data() + encoded.byte_length, ptr);
  EXPECT_EQ(0U, rem);
  EXPECT_THAT(decoded, ElementsAreArray(values));
}
FUZZ_TEST(Lerc1DecodeFuzzTest, BitStufferRoundTripsWithV2Encoder)
    .WithDomains(VectorOf(InRange<std::uint32_t>(0, (1U << 31) - 1U))
                     .WithMinSize(1)
                     .WithMaxSize(512));

std::vector<std::tuple<std::string, std::size_t>> GetLerc1BitStufferRawSeeds() {
  std::vector<std::tuple<std::string, std::size_t>> seeds;
  const std::vector<std::vector<unsigned int>> samples = {
      {0, 0, 0, 0},
      {1, 19, 3, 27},
      {0, 65535, 32768, 12345},
      {0, 0x7FFFFFFFU, 1U, 0x12345678U},
  };
  for (const auto& sample : samples) {
    AlignedBitStuffer2Stream stream;
    if (EncodeSimpleV2Aligned(sample, stream)) {
      seeds.emplace_back(
          std::string(reinterpret_cast<const char*>(stream.data()),
                      stream.byte_length),
          sample.size());
    }
  }
  return seeds;
}

void BitStufferReadRawDoesNotCrash(absl::string_view raw_stream,
                                   std::size_t max_element_count) {
  const BitStuffer decoder;
  const Byte* ptr = reinterpret_cast<const Byte*>(raw_stream.data());
  std::size_t rem = raw_stream.size();
  std::vector<unsigned int> decoded;
  if (decoder.read(&ptr, rem, decoded, max_element_count)) {
    EXPECT_LE(rem, raw_stream.size());
    EXPECT_LE(decoded.size(), max_element_count);
  }
}
FUZZ_TEST(Lerc1DecodeFuzzTest, BitStufferReadRawDoesNotCrash)
    .WithDomains(String().WithMaxSize(4096), InRange<std::size_t>(0, 4096))
    .WithSeeds(GetLerc1BitStufferRawSeeds);

struct Lerc1BlobSpec {
  int width = 4;
  int height = 4;
  int cnt_mode = 0;
  int z_mode = 0;
  int offset_bytes_choice = 2;
  int tiles_v = 1;
  int tiles_h = 1;
  bool include_second_band = false;
  bool mutate = false;
  std::uint16_t mutation_offset = 0;
  std::uint8_t mutation_xor = 1;
  std::vector<std::uint8_t> pixel_bytes;
};

Domain<Lerc1BlobSpec> Lerc1BlobSpecDomain() {
  return StructOf<Lerc1BlobSpec>(
      InRange(1, 16), InRange(1, 16), InRange(0, 6), InRange(0, 3),
      InRange(0, 2), InRange(1, 3), InRange(1, 3), Arbitrary<bool>(),
      Arbitrary<bool>(), Arbitrary<std::uint16_t>(),
      InRange<std::uint8_t>(1, 255),
      VectorOf(Arbitrary<std::uint8_t>()).WithMaxSize(256));
}

void AppendOffsetByWidth(std::vector<Byte>& out, float offset, int num_bytes) {
  if (num_bytes == 1) {
    out.push_back(static_cast<Byte>(static_cast<int>(offset)));
  } else if (num_bytes == 2) {
    AppendPod(out, static_cast<std::int16_t>(offset));
  } else {
    AppendPod(out, offset);
  }
}

Byte Bits67ForWidth(int num_bytes) {
  if (num_bytes == 1) {
    return static_cast<Byte>(2U << 6);
  }
  if (num_bytes == 2) {
    return static_cast<Byte>(1U << 6);
  }
  return 0U;
}

std::vector<Byte> BuildLerc1Blob(const Lerc1BlobSpec& spec,
                                 std::vector<float>& expected_cnt,
                                 std::vector<float>& expected_z) {
  const int width = spec.width;
  const int height = spec.height;
  const std::size_t n_pix = static_cast<std::size_t>(width) * height;
  const int tiles_v = std::min(spec.tiles_v, height);
  const int tiles_h = std::min(spec.tiles_h, width);
  constexpr double kMaxZError = 0.25;
  const int offset_num_bytes = spec.offset_bytes_choice == 0
                                   ? 1
                                   : (spec.offset_bytes_choice == 1 ? 2 : 4);
  const float offset_val = offset_num_bytes == 1 ? 12.0f : 100.0f;

  expected_cnt.assign(n_pix, 0.0f);
  expected_z.assign(n_pix * (spec.include_second_band ? 2U : 1U), 0.0f);

  std::vector<Byte> blob;
  AppendLerc1Header(blob, /*version=*/11, Image::CNT_Z, height, width,
                    kMaxZError);

  auto byte_at = [&](std::size_t idx) -> std::uint8_t {
    if (spec.pixel_bytes.empty()) {
      return static_cast<std::uint8_t>((idx * 17U + 5U) & 0xFFU);
    }
    return spec.pixel_bytes[idx % spec.pixel_bytes.size()];
  };

  // Encode Cnt part.
  if (spec.cnt_mode <= 2) {
    if (spec.cnt_mode == 0 || spec.cnt_mode == 1) {
      const float cnt_val = spec.cnt_mode == 0 ? 1.0f : 0.0f;
      std::fill(expected_cnt.begin(), expected_cnt.end(), cnt_val);
      AppendLerc1PartHeader(blob, 0, 0, 0, cnt_val);
    } else {
      BitMask mask(width, height);
      mask.SetAllValid();
      for (std::size_t k = 0; k < n_pix; ++k) {
        if ((byte_at(k) & 3U) == 0U) {
          mask.SetInvalid(k);
          expected_cnt[k] = 0.0f;
        } else {
          expected_cnt[k] = 1.0f;
        }
      }
      if (n_pix > 0) {
        mask.SetValid(0);
        expected_cnt[0] = 1.0f;
      }
      const RLE rle;
      Byte* raw_rle = nullptr;
      std::size_t rle_size = 0;
      if (!rle.compress(mask.Bits(), mask.Size(), &raw_rle, rle_size, false)) {
        return {};
      }
      std::unique_ptr<Byte[]> owned_rle(raw_rle);
      AppendLerc1PartHeader(blob, 0, 0, static_cast<int>(rle_size), 1.0f);
      blob.insert(blob.end(), owned_rle.get(), owned_rle.get() + rle_size);
    }
  } else {
    const std::size_t cnt_nb_off =
        AppendLerc1PartHeader(blob, tiles_v, tiles_h, 0, 10.0f);
    const std::size_t cnt_payload_start = blob.size();
    for (int it = 0; it <= tiles_v; ++it) {
      int tile_h = height / tiles_v;
      const int i0 = it * tile_h;
      if (it == tiles_v) {
        tile_h = height % tiles_v;
      }
      if (tile_h == 0) {
        continue;
      }
      for (int jt = 0; jt <= tiles_h; ++jt) {
        int tile_w = width / tiles_h;
        const int j0 = jt * tile_w;
        if (jt == tiles_h) {
          tile_w = width % tiles_h;
        }
        if (tile_w == 0) {
          continue;
        }
        if (spec.cnt_mode == 3) {
          blob.push_back(0);
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              const float cnt_val =
                  (byte_at(static_cast<std::size_t>(i) * width + j) & 1U)
                      ? 1.0f
                      : 0.0f;
              expected_cnt[static_cast<std::size_t>(i) * width + j] = cnt_val;
              AppendPod(blob, cnt_val);
            }
          }
        } else if (spec.cnt_mode == 4) {
          blob.push_back(2);
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              expected_cnt[static_cast<std::size_t>(i) * width + j] = 0.0f;
            }
          }
        } else if (spec.cnt_mode == 5) {
          const bool valid = ((it + jt) % 2) == 0;
          blob.push_back(valid ? 4 : 3);
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              expected_cnt[static_cast<std::size_t>(i) * width + j] =
                  valid ? 1.0f : -1.0f;
            }
          }
        } else {
          std::vector<unsigned int> tile_cnts;
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              const unsigned int v =
                  (byte_at(static_cast<std::size_t>(i) * width + j) & 1U);
              tile_cnts.push_back(v);
              expected_cnt[static_cast<std::size_t>(i) * width + j] =
                  static_cast<float>(v);
            }
          }
          const bool any_nonzero =
              std::any_of(tile_cnts.begin(), tile_cnts.end(),
                          [](unsigned int v) { return v != 0U; });
          if (!any_nonzero) {
            // TODO(schwehr): Upstream LERC bug (Lerc1Decode/BitStuffer.cpp:64):
            // BitStuffer::read calls dataVec.resize(numElements, 0) rather than
            // assign, leaving prior-tile non-zero values in reused m_tmpDataVec
            // when a subsequent tile uses comprFlag == 1 with numBits == 0.
            // Real LERC1 encoders emit comprFlag == 2 for constant-0 cnt tiles.
            blob.push_back(2);
          } else {
            blob.push_back(static_cast<Byte>(1U | Bits67ForWidth(1)));
            AppendOffsetByWidth(blob, 0.0f, 1);
            if (!AppendEncodedSimpleV2(blob, tile_cnts)) {
              return {};
            }
          }
        }
      }
    }
    PatchLerc1PartNumBytes(blob, cnt_nb_off, cnt_payload_start);
  }

  auto append_z_part = [&](int band) {
    const float max_z_in_img = 500.0f;
    const std::size_t z_nb_off =
        AppendLerc1PartHeader(blob, tiles_v, tiles_h, 0, max_z_in_img);
    const std::size_t z_payload_start = blob.size();
    for (int it = 0; it <= tiles_v; ++it) {
      int tile_h = height / tiles_v;
      const int i0 = it * tile_h;
      if (it == tiles_v) {
        tile_h = height % tiles_v;
      }
      if (tile_h == 0) {
        continue;
      }
      for (int jt = 0; jt <= tiles_h; ++jt) {
        int tile_w = width / tiles_h;
        const int j0 = jt * tile_w;
        if (jt == tiles_h) {
          tile_w = width % tiles_h;
        }
        if (tile_w == 0) {
          continue;
        }

        int valid_in_tile = 0;
        for (int i = i0; i < i0 + tile_h; ++i) {
          for (int j = j0; j < j0 + tile_w; ++j) {
            if (expected_cnt[static_cast<std::size_t>(i) * width + j] > 0.0f) {
              ++valid_in_tile;
            }
          }
        }

        const int effective_z_mode =
            (spec.z_mode == 3 && valid_in_tile == 0) ? 1 : spec.z_mode;
        if (effective_z_mode == 0) {
          blob.push_back(0);
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              const std::size_t pix = static_cast<std::size_t>(i) * width + j;
              if (expected_cnt[pix] > 0.0f) {
                const float z_val =
                    static_cast<float>(byte_at(pix + band * n_pix)) * 0.5f;
                expected_z[band * n_pix + pix] = z_val;
                AppendPod(blob, z_val);
              }
            }
          }
        } else if (effective_z_mode == 1) {
          blob.push_back(2);
        } else if (effective_z_mode == 2) {
          blob.push_back(
              static_cast<Byte>(3U | Bits67ForWidth(offset_num_bytes)));
          AppendOffsetByWidth(blob, offset_val, offset_num_bytes);
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              const std::size_t pix = static_cast<std::size_t>(i) * width + j;
              if (expected_cnt[pix] > 0.0f) {
                expected_z[band * n_pix + pix] = offset_val;
              }
            }
          }
        } else {
          std::vector<unsigned int> quants;
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              const std::size_t pix = static_cast<std::size_t>(i) * width + j;
              if (expected_cnt[pix] > 0.0f) {
                const unsigned int q = static_cast<unsigned int>(
                    byte_at(pix + band * n_pix) & 63U);
                quants.push_back(q);
                expected_z[band * n_pix + pix] = std::min(
                    static_cast<float>(offset_val + q * (2.0 * kMaxZError)),
                    max_z_in_img);
              }
            }
          }
          const bool any_nonzero =
              std::any_of(quants.begin(), quants.end(),
                          [](unsigned int q) { return q != 0U; });
          if (!any_nonzero) {
            // TODO(schwehr): Upstream LERC bug (Lerc1Decode/BitStuffer.cpp:64):
            // avoid comprFlag == 1 with numBits == 0 on constant offset tiles.
            blob.push_back(
                static_cast<Byte>(3U | Bits67ForWidth(offset_num_bytes)));
            AppendOffsetByWidth(blob, offset_val, offset_num_bytes);
          } else {
            blob.push_back(
                static_cast<Byte>(1U | Bits67ForWidth(offset_num_bytes)));
            AppendOffsetByWidth(blob, offset_val, offset_num_bytes);
            if (!AppendEncodedSimpleV2(blob, quants)) {
              return;
            }
          }
        }
      }
    }
    PatchLerc1PartNumBytes(blob, z_nb_off, z_payload_start);
  };

  append_z_part(0);
  if (spec.include_second_band) {
    AppendLerc1Header(blob, /*version=*/11, Image::CNT_Z, height, width,
                      kMaxZError);
    append_z_part(1);
  }
  return blob;
}

std::vector<std::tuple<std::string, double, bool, bool>> GetLerc1RawSeeds() {
  std::vector<std::tuple<std::string, double, bool, bool>> seeds;
  for (const int cnt_mode : {0, 2, 3, 6}) {
    for (const int z_mode : {0, 2, 3}) {
      Lerc1BlobSpec spec;
      spec.width = 4;
      spec.height = 4;
      spec.cnt_mode = cnt_mode;
      spec.z_mode = z_mode;
      spec.tiles_v = 2;
      spec.tiles_h = 2;
      std::vector<float> expected_cnt;
      std::vector<float> expected_z;
      const std::vector<Byte> blob =
          BuildLerc1Blob(spec, expected_cnt, expected_z);
      if (!blob.empty()) {
        seeds.emplace_back(
            std::string(reinterpret_cast<const char*>(blob.data()),
                        blob.size()),
            1e12, false, false);
      }
    }
  }
  return seeds;
}

// Returns true if decoding a LERC1 blob would invoke BitStuffer::read on a
// zero-element Z tile, which triggers out-of-bounds &m_tmpDataVec[0] access in
// CntZImage::readZTile (CntZImage.cpp:450).
bool Lerc1HasZeroElemZTile(absl::Span<const Byte> blob, double max_z_error,
                           bool only_z_part) {
  if (blob.size() < kLerc1HeaderBytes) {
    return false;
  }
  const int version0 = ReadPod<int>(blob, kLerc1VersionOffset);
  const int type0 = ReadPod<int>(blob, kLerc1TypeOffset);
  const int height = ReadPod<int>(blob, kLerc1HeightOffset);
  const int width = ReadPod<int>(blob, kLerc1WidthOffset);
  if (std::string_view(reinterpret_cast<const char*>(blob.data()), 10) !=
          "CntZImage " ||
      version0 != 11 || type0 != static_cast<int>(Image::CNT_Z) ||
      height <= 0 || width <= 0 || height > 40000 || width > 40000 ||
      static_cast<std::uint64_t>(height) * static_cast<std::uint64_t>(width) >
          kMaxLerc1Pixels) {
    return false;
  }

  CntZImage cnt_img;
  if (only_z_part) {
    if (!cnt_img.resizeFill0(width, height)) {
      return false;
    }
    for (int i = 0; i < height; ++i) {
      for (int j = 0; j < width; ++j) {
        cnt_img(i, j).cnt = 1.0f;
      }
    }
  }

  std::size_t band_start = 0;
  bool cur_only_z = only_z_part;
  while (band_start + kLerc1HeaderBytes <= blob.size()) {
    const absl::Span<const Byte> hdr =
        blob.subspan(band_start, kLerc1HeaderBytes);
    if (std::string_view(reinterpret_cast<const char*>(hdr.data()), 10) !=
            "CntZImage " ||
        ReadPod<int>(hdr, kLerc1VersionOffset) != 11 ||
        ReadPod<int>(hdr, kLerc1TypeOffset) != static_cast<int>(Image::CNT_Z) ||
        ReadPod<int>(hdr, kLerc1HeightOffset) != height ||
        ReadPod<int>(hdr, kLerc1WidthOffset) != width) {
      return false;
    }
    const double max_z_in_file =
        ReadPod<double>(hdr, kLerc1WidthOffset + sizeof(int));
    if (max_z_in_file > max_z_error) {
      return false;
    }

    std::size_t pos = band_start + kLerc1HeaderBytes;
    if (!cur_only_z) {
      if (pos + kLerc1PartHeaderBytes > blob.size()) {
        return false;
      }
      const int cnt_bytes = ReadPod<int>(blob, pos + 8);
      if (cnt_bytes < 0 || static_cast<std::size_t>(cnt_bytes) >
                               blob.size() - (pos + kLerc1PartHeaderBytes)) {
        return false;
      }
      const std::size_t cnt_end = pos + kLerc1PartHeaderBytes + cnt_bytes;
      std::vector<Byte> probe_buf(blob.data() + band_start,
                                  blob.data() + cnt_end);
      AppendLerc1PartHeader(probe_buf, /*tiles_v=*/1, /*tiles_h=*/1,
                            /*num_bytes=*/1, /*max_val=*/0.0f);
      probe_buf.push_back(2);
      const Byte* p = probe_buf.data();
      if (!cnt_img.read(&p, probe_buf.data() + probe_buf.size(), max_z_error,
                        /*onlyHeader=*/false, /*onlyZPart=*/false)) {
        return false;
      }
      pos = cnt_end;
    }

    if (pos + kLerc1PartHeaderBytes > blob.size()) {
      return false;
    }
    const int tv = ReadPod<int>(blob, pos);
    const int th = ReadPod<int>(blob, pos + 4);
    const int z_bytes = ReadPod<int>(blob, pos + 8);
    if (tv <= 0 || th <= 0 || tv > height || th > width || z_bytes < 0 ||
        z_bytes > (1 << 30)) {
      return false;
    }
    pos += kLerc1PartHeaderBytes;
    if (static_cast<std::size_t>(z_bytes) > blob.size() - pos) {
      return false;
    }

    std::size_t rem_tile = static_cast<std::size_t>(z_bytes);
    const int base_tile_h = height / tv;
    const int base_tile_w = width / th;
    for (int i_tile = 0; i_tile <= tv; ++i_tile) {
      const int i0 = i_tile * base_tile_h;
      const int tile_h = (i_tile == tv) ? (height % tv) : base_tile_h;
      if (tile_h == 0) {
        continue;
      }
      for (int j_tile = 0; j_tile <= th; ++j_tile) {
        const int j0 = j_tile * base_tile_w;
        const int tile_w = (j_tile == th) ? (width % th) : base_tile_w;
        if (tile_w == 0) {
          continue;
        }
        if (rem_tile == 0) {
          return false;
        }
        const Byte compr_flag_byte = blob[pos++];
        --rem_tile;
        const int bits67 = compr_flag_byte >> 6;
        const int compr_flag = compr_flag_byte & 63;
        if (compr_flag == 2) {
          continue;
        }
        if (compr_flag == 0) {
          std::size_t n_pos = 0;
          for (int i = i0; i < i0 + tile_h; ++i) {
            for (int j = j0; j < j0 + tile_w; ++j) {
              if (cnt_img(i, j).cnt > 0.0f) {
                ++n_pos;
              }
            }
          }
          const std::size_t need = n_pos * sizeof(float);
          if (rem_tile < need) {
            return false;
          }
          pos += need;
          rem_tile -= need;
          continue;
        }
        if (compr_flag != 1 && compr_flag != 3) {
          return false;
        }
        const int n = (bits67 == 0) ? 4 : 3 - bits67;
        if (n <= 0 || rem_tile < static_cast<std::size_t>(n)) {
          return false;
        }
        pos += n;
        rem_tile -= n;
        if (compr_flag == 1) {
          if (rem_tile < 1) {
            return false;
          }
          const Byte num_bits_byte = blob[pos++];
          --rem_tile;
          const int nb67 = num_bits_byte >> 6;
          const int nb = (nb67 == 0) ? 4 : 3 - nb67;
          const int num_bits = num_bits_byte & 63;
          if (nb <= 0 || num_bits >= 32 ||
              rem_tile < static_cast<std::size_t>(nb)) {
            return false;
          }
          unsigned int num_elements = 0;
          for (int k = 0; k < nb; ++k) {
            num_elements |= static_cast<unsigned int>(blob[pos + k]) << (8 * k);
          }
          pos += nb;
          rem_tile -= nb;
          if (num_elements > static_cast<unsigned int>(tile_h * tile_w)) {
            return false;
          }
          if (num_elements == 0U) {
            return true;
          }
          const std::uint64_t pack_bytes =
              (static_cast<std::uint64_t>(num_elements) * num_bits + 7) / 8;
          if (rem_tile < pack_bytes) {
            return false;
          }
          pos += static_cast<std::size_t>(pack_bytes);
          rem_tile -= static_cast<std::size_t>(pack_bytes);
        }
      }
    }
    if (rem_tile != 0) {
      return false;
    }
    if (only_z_part) {
      break;
    }
    band_start = pos;
    cur_only_z = true;
  }
  return false;
}

void CntZImageReadRawDoesNotCrash(absl::string_view raw_blob,
                                  double max_z_error, bool only_header,
                                  bool only_z_part) {
  const auto* bytes = reinterpret_cast<const Byte*>(raw_blob.data());
  const Byte* end = bytes + raw_blob.size();

  {
    CntZImage hdr_img;
    const Byte* ptr = bytes;
    (void)hdr_img.read(&ptr, end, max_z_error, /*onlyHeader=*/true,
                       only_z_part);
  }

  if (only_header || raw_blob.size() < kLerc1HeaderBytes) {
    return;
  }

  const absl::Span<const Byte> blob_span(bytes, raw_blob.size());
  const int height = ReadPod<int>(blob_span, kLerc1HeightOffset);
  const int width = ReadPod<int>(blob_span, kLerc1WidthOffset);
  if (height < 0 || width < 0 ||
      static_cast<std::uint64_t>(height) * static_cast<std::uint64_t>(width) >
          kMaxLerc1Pixels) {
    return;
  }

  CntZImage img;
  if (only_z_part) {
    if (width == 0 || height == 0 || !img.resizeFill0(width, height)) {
      return;
    }
    for (int i = 0; i < height; ++i) {
      for (int j = 0; j < width; ++j) {
        img(i, j).cnt = 1.0f;
      }
    }
  }
  // TODO(schwehr): Remove Lerc1HasZeroElemZTile guard once upstream
  // CntZImage.cpp:450 avoids indexing m_tmpDataVec[0] when empty.
  if (!Lerc1HasZeroElemZTile(blob_span, max_z_error, only_z_part)) {
    const Byte* ptr = bytes;
    if (img.read(&ptr, end, max_z_error, /*onlyHeader=*/false, only_z_part)) {
      EXPECT_LE(ptr, end);
    }
  }

  if (!Lerc1HasZeroElemZTile(blob_span, 1e12, /*only_z_part=*/false)) {
    Lerc::LercInfo info{};
    (void)Lerc::GetLercInfo(bytes, static_cast<unsigned int>(raw_blob.size()),
                            info);
  }
}
FUZZ_TEST(Lerc1DecodeFuzzTest, CntZImageReadRawDoesNotCrash)
    .WithDomains(String().WithMaxSize(8192),
                 OneOf(Just(0.0), Just(1e12), Finite<double>()),
                 Arbitrary<bool>(), Arbitrary<bool>())
    .WithSeeds(GetLerc1RawSeeds);

void StructuredCntZImageDecodesExpectedValues(const Lerc1BlobSpec& spec) {
  std::vector<float> expected_cnt;
  std::vector<float> expected_z;
  std::vector<Byte> blob = BuildLerc1Blob(spec, expected_cnt, expected_z);
  ASSERT_FALSE(blob.empty());

  if (spec.mutate) {
    const std::size_t pos =
        static_cast<std::size_t>(spec.mutation_offset) % blob.size();
    blob[pos] ^= spec.mutation_xor;
    // TODO(schwehr): Remove Lerc1HasZeroElemZTile guard once upstream
    // CntZImage.cpp:450 avoids indexing m_tmpDataVec[0] when empty.
    if (Lerc1HasZeroElemZTile(blob, 1e12, /*only_z_part=*/false)) {
      return;
    }
    CntZImage img;
    const Byte* ptr = blob.data();
    (void)img.read(&ptr, blob.data() + blob.size(), 1e12, false, false);
    return;
  }

  const std::size_t n_pix = static_cast<std::size_t>(spec.width) * spec.height;
  CntZImage img;
  const Byte* ptr = blob.data();
  const Byte* end = blob.data() + blob.size();
  ASSERT_TRUE(img.read(&ptr, end, 0.25, /*onlyHeader=*/false,
                       /*onlyZPart=*/false));
  for (int i = 0; i < spec.height; ++i) {
    for (int j = 0; j < spec.width; ++j) {
      const std::size_t pix = static_cast<std::size_t>(i) * spec.width + j;
      EXPECT_FLOAT_EQ(expected_cnt[pix], img(i, j).cnt);
      if (expected_cnt[pix] > 0.0f && !spec.include_second_band) {
        EXPECT_FLOAT_EQ(expected_z[pix], img(i, j).z);
      }
    }
  }
  const std::size_t band0_end = static_cast<std::size_t>(ptr - blob.data());
  if (spec.include_second_band) {
    ASSERT_TRUE(
        img.read(&ptr, end, 0.25, /*onlyHeader=*/false, /*onlyZPart=*/true));
    for (int i = 0; i < spec.height; ++i) {
      for (int j = 0; j < spec.width; ++j) {
        const std::size_t pix = static_cast<std::size_t>(i) * spec.width + j;
        if (expected_cnt[pix] > 0.0f) {
          EXPECT_FLOAT_EQ(expected_z[n_pix + pix], img(i, j).z);
        }
      }
    }
  }
  EXPECT_EQ(end, ptr);

  Lerc::LercInfo info{};
  const ErrCode info_err = Lerc::GetLercInfo(
      blob.data(), static_cast<unsigned int>(blob.size()), info);
  EXPECT_EQ(ErrCode::Ok, info_err);
  if (info_err == ErrCode::Ok) {
    EXPECT_EQ(spec.width, info.nCols);
    EXPECT_EQ(spec.height, info.nRows);
    const int expected_bands = spec.include_second_band ? 2 : 1;
    // Lerc::GetLercInfo checks `blobSize + headerBand1 < numBytesBlob`, so a
    // second band that is exactly 51 bytes (constant-0 1x1 tile) is skipped by
    // GetLercInfo while Lerc::Decode still decodes both bands.
    if (!spec.include_second_band ||
        blob.size() - band0_end >
            CntZImage::computeNumBytesNeededToReadHeader(true)) {
      EXPECT_EQ(expected_bands, info.nBands);
    }

    std::vector<float> decoded(n_pix * expected_bands, -99.0f);
    std::vector<Byte> decoded_masks(n_pix * expected_bands, 0);
    ASSERT_EQ(ErrCode::Ok,
              Lerc::Decode(blob.data(), static_cast<unsigned int>(blob.size()),
                           expected_bands, decoded_masks.data(), 1, spec.width,
                           spec.height, expected_bands, Lerc::DT_Float,
                           decoded.data(), nullptr, nullptr));
    for (std::size_t pix = 0; pix < n_pix; ++pix) {
      const bool expected_valid = expected_cnt[pix] > 0.0f;
      EXPECT_EQ(expected_valid, decoded_masks[pix] != 0);
      if (expected_valid) {
        EXPECT_FLOAT_EQ(expected_z[pix], decoded[pix]);
        if (spec.include_second_band) {
          EXPECT_FLOAT_EQ(expected_z[n_pix + pix], decoded[n_pix + pix]);
        }
      }
    }
  }
}
FUZZ_TEST(Lerc1DecodeFuzzTest, StructuredCntZImageDecodesExpectedValues)
    .WithDomains(Lerc1BlobSpecDomain());

}  // namespace
}  // namespace lerc
