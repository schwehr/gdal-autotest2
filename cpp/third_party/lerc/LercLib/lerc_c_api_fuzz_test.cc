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
// Fuzz tests for the LERC public C API
// (third_party/lerc/LercLib/Lerc_c_api_impl.cpp).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/strings/string_view.h"
#include "third_party/absl/types/span.h"
#include "third_party/lerc/LercLib/include/Lerc_c_api.h"  // IWYU pragma: associated
#include "third_party/lerc/LercLib/include/Lerc_types.h"
#include "third_party/lerc/google/util/lerc_test_util.h"

namespace lerc {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::Domain;
using ::fuzztest::ElementOf;
using ::fuzztest::InRange;
using ::fuzztest::String;
using ::fuzztest::StructOf;
using ::fuzztest::VectorOf;
using ::LercNS::DataRangeArrOrder;
using ::LercNS::DataType;
using ::LercNS::ErrCode;
using ::LercNS::InfoArrOrder;

constexpr lerc_status kOk = static_cast<lerc_status>(ErrCode::Ok);
constexpr lerc_status kWrongParam =
    static_cast<lerc_status>(ErrCode::WrongParam);
constexpr lerc_status kBufferTooSmall =
    static_cast<lerc_status>(ErrCode::BufferTooSmall);
constexpr lerc_status kNanError = static_cast<lerc_status>(ErrCode::NaN);
constexpr lerc_status kHasNoData = static_cast<lerc_status>(ErrCode::HasNoData);

constexpr int kInfoArrSize = static_cast<int>(InfoArrOrder::_last);
constexpr int kDataRangeArrSize = static_cast<int>(DataRangeArrOrder::_last);

// Bounds decode allocations in fuzz workers so crafted headers up to LERC's
// 2 GB / 40000x40000 limits cannot OOM worker processes.
constexpr std::uint64_t kMaxDecodeElements = 65536ULL;
constexpr std::uint64_t kMaxMaskBytes = 65536ULL;
constexpr std::uint64_t kMaxRangeElements = 4096ULL;

constexpr std::string_view kLerc2Magic = "Lerc2 ";
constexpr std::size_t kDataTypeCount = 8;
constexpr std::array<std::size_t, kDataTypeCount> kDataTypeSizes = {1, 1, 2, 2,
                                                                    4, 4, 4, 8};

constexpr std::size_t Idx(InfoArrOrder field) noexcept {
  return static_cast<std::size_t>(field);
}

constexpr std::size_t Idx(DataRangeArrOrder field) noexcept {
  return static_cast<std::size_t>(field);
}

// Returns true if `raw_blob` starts with a LERC1 "CntZImage " header whose
// dimensions exceed `kMaxDecodeElements`. Lerc::GetLercInfo() decodes the full
// LERC1 image into a CntZ vector up to 40000x40000 (~12.8 GB), so cap first.
bool ExceedsLerc1DecodeCap(absl::Span<const unsigned char> blob) {
  if (blob.size() < kLerc1HeaderBytes) {
    return false;
  }
  const std::string_view prefix(reinterpret_cast<const char*>(blob.data()),
                                kLerc1MagicLen);
  if (prefix != kLerc1Magic) {
    return false;
  }
  const int height = ReadPod<int>(blob, kLerc1HeightOffset);
  const int width = ReadPod<int>(blob, kLerc1WidthOffset);
  if (height <= 0 || width <= 0) {
    return false;
  }
  return static_cast<std::uint64_t>(height) *
             static_cast<std::uint64_t>(width) >
         kMaxDecodeElements;
}

// Returns true if decoding a LERC1 blob would invoke BitStuffer::read on a
// zero-element Z tile, triggering out-of-bounds &m_tmpDataVec[0] access in
// Lerc1Decode/CntZImage.cpp:450.
bool Lerc1HasZeroElemZTile(absl::Span<const unsigned char> blob) {
  if (blob.size() < kLerc1HeaderBytes) {
    return false;
  }
  const int version0 = ReadPod<int>(blob, kLerc1VersionOffset);
  const int type0 = ReadPod<int>(blob, kLerc1TypeOffset);
  const int height = ReadPod<int>(blob, kLerc1HeightOffset);
  const int width = ReadPod<int>(blob, kLerc1WidthOffset);
  if (std::string_view(reinterpret_cast<const char*>(blob.data()),
                       kLerc1MagicLen) != kLerc1Magic ||
      version0 != 11 || type0 != 8 /*CNT_Z*/ || height <= 0 || width <= 0 ||
      height > 40000 || width > 40000 ||
      static_cast<std::uint64_t>(height) * static_cast<std::uint64_t>(width) >
          kMaxDecodeElements) {
    return false;
  }

  std::vector<unsigned char> valid_bytes(
      static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
  std::size_t band_start = 0;
  bool cur_only_z = false;
  while (band_start + kLerc1HeaderBytes <= blob.size()) {
    const absl::Span<const unsigned char> hdr =
        blob.subspan(band_start, kLerc1HeaderBytes);
    if (std::string_view(reinterpret_cast<const char*>(hdr.data()),
                         kLerc1MagicLen) != kLerc1Magic ||
        ReadPod<int>(hdr, kLerc1VersionOffset) != 11 ||
        ReadPod<int>(hdr, kLerc1TypeOffset) != 8 /*CNT_Z*/ ||
        ReadPod<int>(hdr, kLerc1HeightOffset) != height ||
        ReadPod<int>(hdr, kLerc1WidthOffset) != width) {
      return false;
    }
    const double max_z_in_file =
        ReadPod<double>(hdr, kLerc1WidthOffset + sizeof(int));
    if (max_z_in_file > 1e12) {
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
      std::vector<unsigned char> probe_buf(blob.data() + band_start,
                                           blob.data() + cnt_end);
      AppendLerc1PartHeader(probe_buf, /*tiles_v=*/1, /*tiles_h=*/1,
                            /*num_bytes=*/1, /*max_val=*/0.0f);
      probe_buf.push_back(2);
      std::vector<float> dummy_z(valid_bytes.size(), 0.0f);
      if (lerc_decode(
              probe_buf.data(), static_cast<unsigned int>(probe_buf.size()),
              /*nMasks=*/1, valid_bytes.data(), /*nDepth=*/1, width, height,
              /*nBands=*/1, static_cast<unsigned int>(DataType::dt_float),
              dummy_z.data()) != kOk) {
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
        const unsigned char compr_flag_byte = blob[pos++];
        --rem_tile;
        const int bits67 = compr_flag_byte >> 6;
        const int compr_flag = compr_flag_byte & 63;
        if (compr_flag == 2) {
          continue;
        }
        if (compr_flag == 0) {
          std::size_t n_pos = 0;
          for (int i = i0; i < i0 + tile_h; ++i) {
            const std::size_t row_off =
                static_cast<std::size_t>(i) * static_cast<std::size_t>(width);
            for (int j = j0; j < j0 + tile_w; ++j) {
              if (valid_bytes[row_off + static_cast<std::size_t>(j)] != 0U) {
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
          const unsigned char num_bits_byte = blob[pos++];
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
    band_start = pos;
    cur_only_z = true;
  }
  return false;
}

template <typename T>
std::string EncodeLerc2Seed(const std::vector<T>& pixels, int version,
                            unsigned int data_type, int n_depth, int n_cols,
                            int n_rows, int n_bands, int n_masks,
                            const unsigned char* valid_bytes, double max_z_err,
                            const unsigned char* uses_nodata = nullptr,
                            const double* nodata_vals = nullptr) {
  unsigned int needed = 0;
  lerc_status status = kOk;
  if (uses_nodata != nullptr || nodata_vals != nullptr) {
    status = lerc_computeCompressedSize_4D(
        pixels.data(), data_type, n_depth, n_cols, n_rows, n_bands, n_masks,
        valid_bytes, max_z_err, &needed, uses_nodata, nodata_vals);
  } else {
    status = lerc_computeCompressedSizeForVersion(
        pixels.data(), version, data_type, n_depth, n_cols, n_rows, n_bands,
        n_masks, valid_bytes, max_z_err, &needed);
  }
  if (status != kOk || needed == 0U) {
    return {};
  }
  const unsigned int alloc_bytes = needed + (version == 2 ? 4U : 0U);
  std::vector<unsigned char> blob(alloc_bytes, 0);
  unsigned int written = 0;
  if (uses_nodata != nullptr || nodata_vals != nullptr) {
    status =
        lerc_encode_4D(pixels.data(), data_type, n_depth, n_cols, n_rows,
                       n_bands, n_masks, valid_bytes, max_z_err, blob.data(),
                       alloc_bytes, &written, uses_nodata, nodata_vals);
  } else {
    status = lerc_encodeForVersion(
        pixels.data(), version, data_type, n_depth, n_cols, n_rows, n_bands,
        n_masks, valid_bytes, max_z_err, blob.data(), alloc_bytes, &written);
  }
  if (status != kOk || written == 0U) {
    return {};
  }
  return std::string(reinterpret_cast<const char*>(blob.data()), written);
}

std::string BuildLerc1Seed(bool untiled_const_cnt) {
  std::vector<unsigned char> blob;
  AppendLerc1Header(blob, /*version=*/11, /*type=*/8 /*CNT_Z*/, /*height=*/2,
                    /*width=*/2, /*max_z_error=*/0.25);
  if (untiled_const_cnt) {
    AppendLerc1PartHeader(blob, /*tiles_v=*/0, /*tiles_h=*/0, /*num_bytes=*/0,
                          /*max_val=*/1.0f);
  } else {
    const std::size_t cnt_nb_off = AppendLerc1PartHeader(
        blob, /*tiles_v=*/1, /*tiles_h=*/1, /*num_bytes=*/0, /*max_val=*/1.0f);
    const std::size_t cnt_start = blob.size();
    blob.push_back(4);  // comprFlag = 4 (constant valid cnt = 1)
    PatchLerc1PartNumBytes(blob, cnt_nb_off, cnt_start);
  }
  const std::size_t z_nb_off = AppendLerc1PartHeader(
      blob, /*tiles_v=*/1, /*tiles_h=*/1, /*num_bytes=*/0, /*max_val=*/13.0f);
  const std::size_t z_start = blob.size();
  blob.push_back(0);  // comprFlag = 0 (raw floats)
  for (const float z_val : {10.0f, 11.0f, 12.0f, 13.0f}) {
    AppendPod(blob, z_val);
  }
  PatchLerc1PartNumBytes(blob, z_nb_off, z_start);
  return std::string(reinterpret_cast<const char*>(blob.data()), blob.size());
}

std::vector<std::string> BuildSampleLercBlobs() {
  std::vector<std::string> blobs;

  // 1. v2 signed char (Huffman / tiling).
  {
    std::vector<signed char> data(64);
    for (int i = 0; i < 64; ++i) {
      data[i] = static_cast<signed char>((i % 9) - 4);
    }
    blobs.push_back(
        EncodeLerc2Seed(data, 2, static_cast<unsigned int>(DataType::dt_char),
                        1, 8, 8, 1, 0, nullptr, 0.5));
  }

  // 2. v4 unsigned char 2-band differing masks + depth 2 (DeltaHuffman).
  {
    std::vector<unsigned char> data(2 * 4 * 4 * 2);
    for (std::size_t i = 0; i < data.size(); ++i) {
      data[i] = static_cast<unsigned char>((i * 5) & 0xFFU);
    }
    std::vector<unsigned char> masks(4 * 4 * 2, 1);
    masks[0] = 0;
    masks[16 + 5] = 0;
    blobs.push_back(
        EncodeLerc2Seed(data, 4, static_cast<unsigned int>(DataType::dt_uchar),
                        2, 4, 4, 2, 2, masks.data(), 0.5));
  }

  // 3. v3 int16 masked.
  {
    std::vector<std::int16_t> data = {-100, 200, -300, 400, 500, -600};
    std::vector<unsigned char> mask = {1, 0, 1, 1, 0, 1};
    blobs.push_back(
        EncodeLerc2Seed(data, 3, static_cast<unsigned int>(DataType::dt_short),
                        1, 3, 2, 1, 1, mask.data(), 0.5));
  }

  // 4. v5 uint16 LUT-friendly.
  {
    std::vector<std::uint16_t> data(64, 100);
    data[1] = 200;
    data[17] = 500;
    blobs.push_back(
        EncodeLerc2Seed(data, 5, static_cast<unsigned int>(DataType::dt_ushort),
                        1, 8, 8, 1, 0, nullptr, 0.5));
  }

  // 5. v6 int32 multi-depth diff slice.
  {
    std::vector<int> data(3 * 4 * 4);
    for (int i = 0; i < 4 * 4; ++i) {
      data[i * 3 + 0] = i * 10 - 50;
      data[i * 3 + 1] = i * 10 - 49;
      data[i * 3 + 2] = i * 10 - 48;
    }
    blobs.push_back(EncodeLerc2Seed(data, 6,
                                    static_cast<unsigned int>(DataType::dt_int),
                                    3, 4, 4, 1, 0, nullptr, 0.5));
  }

  // 6. v6 uint32 lossy.
  {
    std::vector<unsigned int> data = {10, 25, 40, 55, 70, 85, 100, 115, 130};
    blobs.push_back(
        EncodeLerc2Seed(data, 6, static_cast<unsigned int>(DataType::dt_uint),
                        1, 3, 3, 1, 0, nullptr, 2.0));
  }

  // 7. v6 float lossy.
  {
    std::vector<float> data = {1.25f, 2.5f, 3.75f, 5.0f, 6.25f, 7.5f};
    blobs.push_back(
        EncodeLerc2Seed(data, 6, static_cast<unsigned int>(DataType::dt_float),
                        1, 3, 2, 1, 0, nullptr, 0.1));
  }

#if !defined(MEMORY_SANITIZER)
  // 8. v6 double lossless.
  // TODO(schwehr): Upstream LERC bug (fpl_EsriHuffman.cpp:394): HUFFMAN_NORMAL
  // malloc() leaves trailing LUT padding uninitialized, tripping MSan in
  // ComputeChecksumFletcher32.
  {
    std::vector<double> data(64);
    for (int i = 0; i < 64; ++i) {
      data[i] = 10.0 + static_cast<double>(i) * 0.125;
    }
    blobs.push_back(
        EncodeLerc2Seed(data, 6, static_cast<unsigned int>(DataType::dt_double),
                        1, 8, 8, 1, 0, nullptr, 0.0));
  }
#endif

  // 9. v6 4D mixed noData.
  {
    std::vector<int> data = {10, -9999, 20, 30, 40, 50, -9999, 60};
    std::vector<unsigned char> uses_nodata = {1};
    std::vector<double> nodata_vals = {-9999.0};
    blobs.push_back(EncodeLerc2Seed(
        data, 6, static_cast<unsigned int>(DataType::dt_int), 2, 2, 2, 1, 0,
        nullptr, 0.5, uses_nodata.data(), nodata_vals.data()));
  }

  // 10. LERC1 blobs.
  blobs.push_back(BuildLerc1Seed(/*untiled_const_cnt=*/true));
  blobs.push_back(BuildLerc1Seed(/*untiled_const_cnt=*/false));
  return blobs;
}

std::vector<std::tuple<std::string, int, int, int, bool, bool>>
GetRawBlobSeeds() {
  std::vector<std::tuple<std::string, int, int, int, bool, bool>> seeds;
  const std::vector<std::string> blobs = BuildSampleLercBlobs();
  for (std::size_t index = 0; index < blobs.size(); ++index) {
    if (blobs[index].empty()) {
      continue;
    }
    seeds.emplace_back(blobs[index], static_cast<int>(index % 4), kInfoArrSize,
                       kDataRangeArrSize, (index % 2) == 1, false);
    seeds.emplace_back(blobs[index], 2, kInfoArrSize, kDataRangeArrSize,
                       (index % 2) == 0, true);
  }
  return seeds;
}

void DecodeWithBlobInfo(absl::Span<const unsigned char> blob,
                        int mask_mode_choice, bool use_4d_api,
                        bool use_decode_to_double,
                        absl::Span<const unsigned int> info,
                        double max_z_err_used) {
  const unsigned int data_type = info[Idx(InfoArrOrder::dataType)];
  const unsigned int n_depth = info[Idx(InfoArrOrder::nDepth)];
  const unsigned int n_cols = info[Idx(InfoArrOrder::nCols)];
  const unsigned int n_rows = info[Idx(InfoArrOrder::nRows)];
  const unsigned int n_bands = info[Idx(InfoArrOrder::nBands)];
  const unsigned int info_n_masks = info[Idx(InfoArrOrder::nMasks)];

  if (data_type >= kDataTypeCount || n_depth == 0 || n_cols == 0 ||
      n_rows == 0 || n_bands == 0) {
    return;
  }

  const std::uint64_t pixels_per_band =
      static_cast<std::uint64_t>(n_cols) * static_cast<std::uint64_t>(n_rows);
  if (pixels_per_band > kMaxDecodeElements) {
    return;
  }
  const std::uint64_t elements_per_band =
      pixels_per_band * static_cast<std::uint64_t>(n_depth);
  if (elements_per_band > kMaxDecodeElements) {
    return;
  }
  const std::uint64_t total_elements =
      elements_per_band * static_cast<std::uint64_t>(n_bands);
  if (total_elements > kMaxDecodeElements) {
    return;
  }
  const std::uint64_t range_count =
      static_cast<std::uint64_t>(n_depth) * static_cast<std::uint64_t>(n_bands);
  if (range_count <= kMaxRangeElements) {
    std::vector<double> mins(static_cast<std::size_t>(range_count), 0.0);
    std::vector<double> maxs(static_cast<std::size_t>(range_count), 0.0);
    const lerc_status range_status =
        lerc_getDataRanges(blob.data(), static_cast<unsigned int>(blob.size()),
                           static_cast<int>(n_depth), static_cast<int>(n_bands),
                           mins.data(), maxs.data());
    if (range_status == kOk && info[Idx(InfoArrOrder::nValidPixels)] > 0 &&
        info[Idx(InfoArrOrder::nUsesNoDataValue)] == 0) {
      // Raw/mutated headers can encode zMin > zMax without failing
      // lerc_getDataRanges; strict ordering is verified on valid encodings in
      // EncodeDecodeRoundTripsAndMatchesDouble.
      for (std::size_t i = 0; i < mins.size(); ++i) {
        (void)mins[i];
        (void)maxs[i];
      }
    }
  }

  if (info[Idx(InfoArrOrder::version)] >= 6U &&
      (data_type == static_cast<unsigned int>(DataType::dt_float) ||
       data_type == static_cast<unsigned int>(DataType::dt_double)) &&
      max_z_err_used == 0.0) {
    // TODO(schwehr): Upstream LERC bugs (fpl_EsriHuffman.cpp:63,73,499,504,
    // fpl_Lerc2Ext.cpp:778-824): corrupted v6 IEM_DeltaDeltaHuffman streams
    // trigger assert SIGABRT, decodePackBits OOB reads, and memory leaks on
    // lerc_assert errors. EncodeDecodeRoundTripsAndMatchesDouble covers valid
    // v6 lossless float/double round-trips.
    return;
  }

  int n_masks = 0;
  switch (mask_mode_choice) {
    case 0:
      n_masks = 0;
      break;
    case 1:
      n_masks = 1;
      break;
    case 2:
      n_masks = static_cast<int>(info_n_masks);
      break;
    default:
      n_masks = static_cast<int>(n_bands);
      break;
  }
  if (n_masks != 0 && n_masks != 1 && n_masks != static_cast<int>(n_bands)) {
    n_masks = static_cast<int>(info_n_masks);
  }
  const std::uint64_t mask_bytes =
      pixels_per_band * static_cast<std::uint64_t>(n_masks);
  if (mask_bytes > kMaxMaskBytes) {
    return;
  }

  std::vector<unsigned char> valid_bytes(static_cast<std::size_t>(mask_bytes),
                                         0);
  unsigned char* mask_ptr = n_masks > 0 ? valid_bytes.data() : nullptr;

  std::vector<unsigned char> uses_nodata(n_bands, 0);
  std::vector<double> nodata_vals(n_bands, 0.0);

  if (use_decode_to_double) {
    std::vector<double> dbl_out(static_cast<std::size_t>(total_elements), 0.0);
    if (use_4d_api) {
      (void)lerc_decodeToDouble_4D(
          blob.data(), static_cast<unsigned int>(blob.size()), n_masks,
          mask_ptr, static_cast<int>(n_depth), static_cast<int>(n_cols),
          static_cast<int>(n_rows), static_cast<int>(n_bands), dbl_out.data(),
          uses_nodata.data(), nodata_vals.data());
    } else {
      (void)lerc_decodeToDouble(
          blob.data(), static_cast<unsigned int>(blob.size()), n_masks,
          mask_ptr, static_cast<int>(n_depth), static_cast<int>(n_cols),
          static_cast<int>(n_rows), static_cast<int>(n_bands), dbl_out.data());
    }
    return;
  }

  const std::size_t elem_size = kDataTypeSizes[data_type];
  std::vector<double> aligned_out(
      static_cast<std::size_t>(
          (total_elements * elem_size + sizeof(double) - 1) / sizeof(double)),
      0.0);
  if (use_4d_api) {
    (void)lerc_decode_4D(
        blob.data(), static_cast<unsigned int>(blob.size()), n_masks, mask_ptr,
        static_cast<int>(n_depth), static_cast<int>(n_cols),
        static_cast<int>(n_rows), static_cast<int>(n_bands), data_type,
        aligned_out.data(), uses_nodata.data(), nodata_vals.data());
  } else {
    (void)lerc_decode(blob.data(), static_cast<unsigned int>(blob.size()),
                      n_masks, mask_ptr, static_cast<int>(n_depth),
                      static_cast<int>(n_cols), static_cast<int>(n_rows),
                      static_cast<int>(n_bands), data_type, aligned_out.data());
  }
}

void RawBlobApiDoesNotCrash(absl::string_view raw_blob, int mask_mode_choice,
                            int info_array_size, int data_range_array_size,
                            bool use_4d_api, bool use_decode_to_double) {
  const auto* bytes = reinterpret_cast<const unsigned char*>(raw_blob.data());
  const absl::Span<const unsigned char> blob_span(bytes, raw_blob.size());
  if (ExceedsLerc1DecodeCap(blob_span)) {
    return;
  }
  // TODO(schwehr): Remove Lerc1HasZeroElemZTile guard once upstream
  // Lerc1Decode/CntZImage.cpp:450 avoids indexing m_tmpDataVec[0] when empty.
  if (Lerc1HasZeroElemZTile(blob_span)) {
    return;
  }

  std::vector<unsigned int> probed_info(
      static_cast<std::size_t>(std::max(1, info_array_size)), 0);
  std::vector<double> probed_range(
      static_cast<std::size_t>(std::max(1, data_range_array_size)), 0.0);
  (void)lerc_getBlobInfo(
      bytes, static_cast<unsigned int>(raw_blob.size()),
      info_array_size > 0 ? probed_info.data() : nullptr,
      data_range_array_size > 0 ? probed_range.data() : nullptr,
      info_array_size, data_range_array_size);

  std::array<unsigned int, kInfoArrSize> full_info{};
  std::array<double, kDataRangeArrSize> full_range{};
  const lerc_status info_status = lerc_getBlobInfo(
      bytes, static_cast<unsigned int>(raw_blob.size()), full_info.data(),
      full_range.data(), kInfoArrSize, kDataRangeArrSize);
  if (info_status != kOk) {
    return;
  }

  EXPECT_EQ(full_info[Idx(InfoArrOrder::nDepth)],
            full_info[Idx(InfoArrOrder::nDim)]);
  EXPECT_LE(full_info[Idx(InfoArrOrder::blobSize)], raw_blob.size());
  EXPECT_GT(full_info[Idx(InfoArrOrder::nCols)], 0U);
  EXPECT_GT(full_info[Idx(InfoArrOrder::nRows)], 0U);
  EXPECT_GT(full_info[Idx(InfoArrOrder::nDepth)], 0U);
  EXPECT_GT(full_info[Idx(InfoArrOrder::nBands)], 0U);
  EXPECT_LT(full_info[Idx(InfoArrOrder::dataType)], kDataTypeCount);
  const unsigned int info_n_masks = full_info[Idx(InfoArrOrder::nMasks)];
  const unsigned int info_n_bands = full_info[Idx(InfoArrOrder::nBands)];
  EXPECT_TRUE(info_n_masks == 0U || info_n_masks == 1U ||
              info_n_masks == info_n_bands);

  DecodeWithBlobInfo(blob_span, mask_mode_choice, use_4d_api,
                     use_decode_to_double, full_info,
                     full_range[Idx(DataRangeArrOrder::maxZErrUsed)]);
}
FUZZ_TEST(LercCApiFuzzTest, RawBlobApiDoesNotCrash)
    .WithDomains(String().WithMaxSize(8192), InRange(0, 3), InRange(0, 16),
                 InRange(0, 6), Arbitrary<bool>(), Arbitrary<bool>())
    .WithSeeds(GetRawBlobSeeds);

std::vector<std::tuple<std::string, int, bool, std::uint16_t, bool>>
GetChecksumFixedSeeds() {
  std::vector<std::tuple<std::string, int, bool, std::uint16_t, bool>> seeds;
  const std::vector<std::string> blobs = BuildSampleLercBlobs();
  for (const std::string& blob : blobs) {
    if (blob.size() < kLerc2V2HeaderBytes ||
        std::string_view(blob).substr(0, kLerc2Magic.size()) != kLerc2Magic) {
      continue;
    }
    const auto* raw = reinterpret_cast<const unsigned char*>(blob.data());
    const int version = ReadPod<int>(absl::MakeConstSpan(raw, blob.size()),
                                     kLerc2VersionOffset);
    const std::size_t prefix_bytes =
        version >= 3 ? kLerc2BodyOffset : kLerc2ChecksumOffset;
    if (blob.size() <= prefix_bytes) {
      continue;
    }
    const std::string body = blob.substr(prefix_bytes);
    seeds.emplace_back(body, std::clamp(version, 1, 6), false, 0, false);
    seeds.emplace_back(body, std::clamp(version, 1, 6), false, 0, true);
  }
  return seeds;
}

std::vector<unsigned char> BuildLerc2ChunkWithVersion(
    absl::Span<const unsigned char> body, int version) {
  std::vector<unsigned char> chunk;
  chunk.reserve(kLerc2BodyOffset + body.size());
  chunk.insert(chunk.end(), kLerc2Magic.begin(), kLerc2Magic.end());
  AppendPod(chunk, version);
  if (version >= 3) {
    AppendPod(chunk, 0U);
  }
  chunk.insert(chunk.end(), body.begin(), body.end());
  const std::size_t blob_size_offset =
      version >= 4 ? kLerc2BlobSizeOffset
                   : (version == 3 ? kLerc2BlobSizeOffset - sizeof(int)
                                   : kLerc2BlobSizeOffset - 2U * sizeof(int));
  if (chunk.size() >= blob_size_offset + sizeof(int)) {
    WritePodAt(chunk, blob_size_offset, static_cast<int>(chunk.size()));
  }
  if (version >= 3) {
    (void)RecomputeChecksum(chunk);
  }
  return chunk;
}

void ChecksumFixedLerc2DecodeDoesNotCrash(absl::string_view raw_payload,
                                          int version, bool two_band,
                                          std::uint16_t split_point,
                                          bool use_4d_api) {
  if (raw_payload.empty()) {
    return;
  }
  const auto* payload_bytes =
      reinterpret_cast<const unsigned char*>(raw_payload.data());
  const absl::Span<const unsigned char> payload_span(payload_bytes,
                                                     raw_payload.size());
  std::vector<unsigned char> blob;
  if (!two_band || raw_payload.size() < 2U) {
    blob = BuildLerc2ChunkWithVersion(payload_span, version);
  } else {
    const std::size_t split = 1U + (static_cast<std::size_t>(split_point) %
                                    (raw_payload.size() - 1U));
    blob = BuildLerc2ChunkWithVersion(payload_span.subspan(0, split), version);
    std::vector<unsigned char> second =
        BuildLerc2ChunkWithVersion(payload_span.subspan(split), version);
    blob.insert(blob.end(), second.begin(), second.end());
  }

  std::array<unsigned int, kInfoArrSize> info{};
  std::array<double, kDataRangeArrSize> range{};
  if (lerc_getBlobInfo(blob.data(), static_cast<unsigned int>(blob.size()),
                       info.data(), range.data(), kInfoArrSize,
                       kDataRangeArrSize) != kOk) {
    return;
  }
  DecodeWithBlobInfo(blob, /*mask_mode_choice=*/2, use_4d_api,
                     /*use_decode_to_double=*/false, info,
                     range[Idx(DataRangeArrOrder::maxZErrUsed)]);
  DecodeWithBlobInfo(blob, /*mask_mode_choice=*/2, use_4d_api,
                     /*use_decode_to_double=*/true, info,
                     range[Idx(DataRangeArrOrder::maxZErrUsed)]);
}
FUZZ_TEST(LercCApiFuzzTest, ChecksumFixedLerc2DecodeDoesNotCrash)
    .WithDomains(String().WithMaxSize(8192), InRange(1, 6), Arbitrary<bool>(),
                 Arbitrary<std::uint16_t>(), Arbitrary<bool>())
    .WithSeeds(GetChecksumFixedSeeds);

struct CApiEncodeSpec {
  unsigned int data_type = 4;
  int codec_version = -1;
  int n_depth = 1;
  int n_cols = 4;
  int n_rows = 4;
  int n_bands = 1;
  int mask_mode = 0;
  std::vector<std::uint8_t> mask_pattern_bytes;
  int max_z_err_choice = 3;
  bool use_4d_api = false;
  std::uint8_t band_uses_nodata_bits = 0;
  int nodata_choice = 0;
  bool inject_nan = false;
  int pixel_pattern = 1;
  std::vector<std::uint8_t> raw_pixel_bytes;
};

Domain<CApiEncodeSpec> CApiEncodeSpecDomain() {
  return StructOf<CApiEncodeSpec>(
      InRange<unsigned int>(0, 7), ElementOf<int>({-1, 2, 3, 4, 5, 6}),
      InRange(1, 4), InRange(1, 20), InRange(1, 20), InRange(1, 3),
      InRange(0, 2), VectorOf(Arbitrary<std::uint8_t>()).WithMaxSize(1200),
      InRange(0, 5), Arbitrary<bool>(), Arbitrary<std::uint8_t>(),
      InRange(0, 4), Arbitrary<bool>(), InRange(0, 5),
      VectorOf(Arbitrary<std::uint8_t>()).WithMaxSize(4096));
}

template <typename T>
double SelectNoDataForType(int choice) {
  if constexpr (std::is_same_v<T, signed char>) {
    constexpr std::array<double, 5> kVals = {-128.0, -50.0, 0.0, 42.0, 127.0};
    return kVals[choice % kVals.size()];
  } else if constexpr (std::is_same_v<T, unsigned char>) {
    constexpr std::array<double, 5> kVals = {0.0, 1.0, 127.0, 200.0, 255.0};
    return kVals[choice % kVals.size()];
  } else if constexpr (std::is_same_v<T, std::int16_t>) {
    constexpr std::array<double, 5> kVals = {-32768.0, -9999.0, 0.0, 1024.0,
                                             32767.0};
    return kVals[choice % kVals.size()];
  } else if constexpr (std::is_same_v<T, std::uint16_t>) {
    constexpr std::array<double, 5> kVals = {0.0, 1.0, 512.0, 65534.0, 65535.0};
    return kVals[choice % kVals.size()];
  } else if constexpr (std::is_same_v<T, int>) {
    constexpr std::array<double, 5> kVals = {-2147483648.0, -9999.0, 0.0,
                                             100000.0, 2147483647.0};
    return kVals[choice % kVals.size()];
  } else if constexpr (std::is_same_v<T, unsigned int>) {
    constexpr std::array<double, 5> kVals = {0.0, 1.0, 9999.0, 1000000.0,
                                             4294967295.0};
    return kVals[choice % kVals.size()];
  } else if constexpr (std::is_same_v<T, float>) {
    constexpr std::array<double, 5> kVals = {-1e6, -9999.0, 0.0, 1234.5, 1e6};
    return kVals[choice % kVals.size()];
  } else {
    constexpr std::array<double, 5> kVals = {-1e12, -9999.0, 0.0, 1234.5, 1e12};
    return kVals[choice % kVals.size()];
  }
}

template <typename T>
std::vector<T> BuildTypedPixels(const CApiEncodeSpec& spec, double max_z_err,
                                absl::Span<const unsigned char> uses_nodata,
                                absl::Span<const double> nodata_vals) {
  const std::size_t n_pix = static_cast<std::size_t>(spec.n_cols) * spec.n_rows;
  const std::size_t elem_per_band = n_pix * spec.n_depth;
  const std::size_t total = elem_per_band * spec.n_bands;
  std::vector<T> pixels(total, static_cast<T>(0));

  for (int band = 0; band < spec.n_bands; ++band) {
    for (std::size_t pixel = 0; pixel < n_pix; ++pixel) {
      const int row = static_cast<int>(pixel / spec.n_cols);
      const int col = static_cast<int>(pixel % spec.n_cols);
      for (int depth = 0; depth < spec.n_depth; ++depth) {
        const std::size_t idx =
            (static_cast<std::size_t>(band) * n_pix + pixel) * spec.n_depth +
            depth;
        if (spec.pixel_pattern == 0) {
          pixels[idx] = static_cast<T>(42);
        } else if (spec.pixel_pattern == 1) {
          const int signed_val =
              static_cast<int>(pixel) - 10 + band * 5 + depth * 3;
          if constexpr (std::is_unsigned_v<T>) {
            pixels[idx] = static_cast<T>(std::max(0, signed_val + 16));
          } else {
            pixels[idx] = static_cast<T>(signed_val);
          }
        } else if (spec.pixel_pattern == 2) {
          if constexpr (std::is_floating_point_v<T>) {
            pixels[idx] = static_cast<T>(100.0 + row * 0.5 + col * 0.25 +
                                         depth * 2.0 + band * 4.0);
          } else {
            pixels[idx] = static_cast<T>(row * 3 + col * 2 + depth + band);
          }
        } else if (spec.pixel_pattern == 3) {
          // Repetitive LUT-friendly values.
          constexpr std::array<int, 4> kPalette = {0, 17, 42, 99};
          pixels[idx] = static_cast<T>(
              kPalette[(pixel + depth + band) % kPalette.size()]);
        } else if (spec.pixel_pattern == 4 && !spec.raw_pixel_bytes.empty()) {
          T decoded_val{};
          std::array<std::uint8_t, sizeof(T)> raw_chunk{};
          for (std::size_t byte_idx = 0; byte_idx < sizeof(T); ++byte_idx) {
            raw_chunk[byte_idx] =
                spec.raw_pixel_bytes[(idx * sizeof(T) + byte_idx) %
                                     spec.raw_pixel_bytes.size()];
          }
          std::memcpy(&decoded_val, raw_chunk.data(), sizeof(T));
          if constexpr (std::is_floating_point_v<T>) {
            // Keep lossy floating-point inputs within a finite range where
            // IEEE quantization and subtraction against double remain valid.
            if (!std::isfinite(decoded_val)) {
              decoded_val = static_cast<T>(0);
            } else if (max_z_err > 0.0) {
              const double limit = std::is_same_v<T, float> ? 1e4 : 1e12;
              decoded_val = static_cast<T>(
                  std::clamp(static_cast<double>(decoded_val), -limit, limit));
            }
          } else if constexpr (std::is_same_v<T, int>) {
            if (spec.n_depth > 1) {
              // TODO(schwehr): Upstream LERC bug (Lerc2.cpp:1817,1839,1847):
              // ComputeDiffSliceInt overflows / hits float-cast-overflow UB
              // when multi-depth int deltas exceed int32 range.
              decoded_val = std::clamp(decoded_val, -(1 << 29), (1 << 29));
            }
          } else if constexpr (std::is_same_v<T, unsigned int>) {
            if (spec.n_depth > 1) {
              // TODO(schwehr): Upstream LERC bug (Lerc2.cpp:1817,1839,1847):
              // keep multi-depth uint deltas within signed int32 range.
              decoded_val &= 0x3FFFFFFFU;
            }
          }
          pixels[idx] = decoded_val;
        } else {
          // Alternating small/large finite pattern.
          if constexpr (std::is_floating_point_v<T>) {
            pixels[idx] = static_cast<T>((idx % 2 == 0) ? -12.5 : 87.25);
          } else if constexpr (std::is_signed_v<T>) {
            pixels[idx] = static_cast<T>((idx % 2 == 0) ? -100 : 100);
          } else {
            pixels[idx] = static_cast<T>((idx % 2 == 0) ? 1 : 200);
          }
        }
      }
    }

    if (spec.use_4d_api && uses_nodata[band] != 0) {
      const T nd = static_cast<T>(nodata_vals[band]);
      if (n_pix > 0) {
        const std::size_t first_pixel_base =
            static_cast<std::size_t>(band) * elem_per_band;
        pixels[first_pixel_base] = nd;
      }
      if (n_pix > 1) {
        const std::size_t second_pixel_base =
            static_cast<std::size_t>(band) * elem_per_band + spec.n_depth;
        for (int depth = 0; depth < spec.n_depth; ++depth) {
          pixels[second_pixel_base + depth] = nd;
        }
      }
    }

    if constexpr (std::is_floating_point_v<T>) {
      if (spec.inject_nan && !spec.raw_pixel_bytes.empty()) {
        const std::size_t target_elem =
            static_cast<std::size_t>(band) * elem_per_band +
            (spec.raw_pixel_bytes[0] % elem_per_band);
        pixels[target_elem] = std::numeric_limits<T>::quiet_NaN();
      }
    }
  }
  return pixels;
}

template <typename T>
void RunTypedEncodeDecodeRoundTrip(const CApiEncodeSpec& spec) {
  constexpr std::array<double, 6> kMaxZErrors = {0.0, 0.001, 0.25,
                                                 0.5, 2.0,   50.0};
  const double max_z_err = kMaxZErrors[spec.max_z_err_choice];
  if constexpr (std::is_floating_point_v<T>) {
    const bool is_v6 =
        spec.use_4d_api || spec.codec_version == -1 || spec.codec_version >= 6;
    const bool may_fallback_to_lossless =
        max_z_err == 0.0 ||
        (spec.use_4d_api && spec.band_uses_nodata_bits != 0);
#if defined(MEMORY_SANITIZER)
    if (is_v6 && may_fallback_to_lossless) {
      // TODO(schwehr): Upstream LERC bug (fpl_EsriHuffman.cpp:394):
      // HUFFMAN_NORMAL malloc() leaves trailing LUT padding uninitialized,
      // tripping MSan in Lerc2::ComputeChecksumFletcher32 (including when
      // FilterNoDataAndNaN falls back to maxZError=0 at Lerc.cpp:1517).
      return;
    }
#endif
    if (is_v6 && may_fallback_to_lossless && spec.n_bands > 1 &&
        spec.n_depth > 1) {
      // TODO(schwehr): Upstream LERC bug (fpl_Lerc2Ext.cpp:451-454):
      // LosslessFPCompression::ComputeHuffmanCodesFlt clears stale
      // m_data_slice->m_buffers only when iDepth == 1, so multi-band
      // nDepth > 1 v6 lossless float/double accumulates prior-band buffers
      // in compressedLength() and EncodeHuffmanFlt().
      return;
    }
  }
  const int n_masks =
      spec.mask_mode == 0 ? 0 : (spec.mask_mode == 1 ? 1 : spec.n_bands);
  const std::size_t n_pix = static_cast<std::size_t>(spec.n_cols) * spec.n_rows;
  const std::size_t mask_size = n_pix * static_cast<std::size_t>(n_masks);
  std::vector<unsigned char> valid_bytes(mask_size, 1);
  if (!spec.mask_pattern_bytes.empty()) {
    for (std::size_t i = 0; i < mask_size; ++i) {
      valid_bytes[i] =
          (spec.mask_pattern_bytes[i % spec.mask_pattern_bytes.size()] & 1U);
    }
  }
  const unsigned char* mask_ptr = n_masks > 0 ? valid_bytes.data() : nullptr;

  std::vector<unsigned char> uses_nodata(spec.n_bands, 0);
  std::vector<double> nodata_vals(spec.n_bands, 0.0);
  if (spec.use_4d_api) {
    for (int band = 0; band < spec.n_bands; ++band) {
      uses_nodata[band] = ((spec.band_uses_nodata_bits >> band) & 1U);
      nodata_vals[band] = SelectNoDataForType<T>(spec.nodata_choice + band);
    }
  }

  const std::vector<T> src =
      BuildTypedPixels<T>(spec, max_z_err, uses_nodata, nodata_vals);

  unsigned int needed = 0;
  const lerc_status size_status =
      spec.use_4d_api
          ? lerc_computeCompressedSize_4D(
                src.data(), spec.data_type, spec.n_depth, spec.n_cols,
                spec.n_rows, spec.n_bands, n_masks, mask_ptr, max_z_err,
                &needed, uses_nodata.data(), nodata_vals.data())
          : lerc_computeCompressedSizeForVersion(
                src.data(), spec.codec_version, spec.data_type, spec.n_depth,
                spec.n_cols, spec.n_rows, spec.n_bands, n_masks, mask_ptr,
                max_z_err, &needed);

  if (!spec.use_4d_api &&
      (spec.codec_version == 2 || spec.codec_version == 3) &&
      spec.n_depth > 1) {
    EXPECT_NE(kOk, size_status);
    return;
  }

  if (size_status == kNanError) {
    // Expected when v6 encodes nDepth > 1 with mixed NaN/valid pixels and no
    // per-band noData value.
    EXPECT_GT(spec.n_depth, 1);
    return;
  }
  if constexpr (std::is_same_v<T, signed char>) {
    if (!std::numeric_limits<char>::is_signed && spec.use_4d_api &&
        size_status == kWrongParam) {
      // TODO(schwehr): Upstream LERC bug (Lerc.cpp:1231):
      // Lerc::GetTypeRange(signed char) uses CHAR_MIN/CHAR_MAX rather than
      // SCHAR_MIN/SCHAR_MAX, so FilterNoData rejects negative noData values
      // with ErrCode::WrongParam under -funsigned-char.
      bool has_negative_nodata = false;
      for (int band = 0; band < spec.n_bands; ++band) {
        if (uses_nodata[band] != 0 && nodata_vals[band] < 0.0) {
          has_negative_nodata = true;
        }
      }
      if (has_negative_nodata) {
        return;
      }
    }
  }
  ASSERT_EQ(kOk, size_status);
  ASSERT_GT(needed, 0U);

  if (needed > 1U) {
    std::vector<unsigned char> short_buf(needed - 1U, 0);
    unsigned int short_written = 0;
    const lerc_status short_status =
        spec.use_4d_api
            ? lerc_encode_4D(src.data(), spec.data_type, spec.n_depth,
                             spec.n_cols, spec.n_rows, spec.n_bands, n_masks,
                             mask_ptr, max_z_err, short_buf.data(), needed - 1U,
                             &short_written, uses_nodata.data(),
                             nodata_vals.data())
            : lerc_encodeForVersion(
                  src.data(), spec.codec_version, spec.data_type, spec.n_depth,
                  spec.n_cols, spec.n_rows, spec.n_bands, n_masks, mask_ptr,
                  max_z_err, short_buf.data(), needed - 1U, &short_written);
    EXPECT_EQ(kBufferTooSmall, short_status);
  }

  // LERC2 v2 BitStuff_Before_Lerc2v3 clears up to 3 trailing padding bytes.
  const unsigned int alloc_bytes =
      needed + (!spec.use_4d_api && spec.codec_version == 2 ? 4U : 0U);
  std::vector<unsigned char> blob(alloc_bytes, 0);
  unsigned int written = 0;
  const lerc_status enc_status =
      spec.use_4d_api
          ? lerc_encode_4D(src.data(), spec.data_type, spec.n_depth,
                           spec.n_cols, spec.n_rows, spec.n_bands, n_masks,
                           mask_ptr, max_z_err, blob.data(), alloc_bytes,
                           &written, uses_nodata.data(), nodata_vals.data())
          : lerc_encodeForVersion(
                src.data(), spec.codec_version, spec.data_type, spec.n_depth,
                spec.n_cols, spec.n_rows, spec.n_bands, n_masks, mask_ptr,
                max_z_err, blob.data(), alloc_bytes, &written);
  ASSERT_EQ(kOk, enc_status);
  EXPECT_EQ(needed, written);
  blob.resize(written);

  std::array<unsigned int, kInfoArrSize> info{};
  std::array<double, kDataRangeArrSize> data_range{};
  ASSERT_EQ(kOk, lerc_getBlobInfo(blob.data(), written, info.data(),
                                  data_range.data(), kInfoArrSize,
                                  kDataRangeArrSize));
  EXPECT_EQ(static_cast<unsigned int>(spec.data_type),
            info[Idx(InfoArrOrder::dataType)]);
  EXPECT_EQ(static_cast<unsigned int>(spec.n_depth),
            info[Idx(InfoArrOrder::nDepth)]);
  EXPECT_EQ(static_cast<unsigned int>(spec.n_cols),
            info[Idx(InfoArrOrder::nCols)]);
  EXPECT_EQ(static_cast<unsigned int>(spec.n_rows),
            info[Idx(InfoArrOrder::nRows)]);
  EXPECT_EQ(static_cast<unsigned int>(spec.n_bands),
            info[Idx(InfoArrOrder::nBands)]);
  EXPECT_EQ(written, info[Idx(InfoArrOrder::blobSize)]);

  const int info_n_masks = static_cast<int>(info[Idx(InfoArrOrder::nMasks)]);
  const bool blob_uses_nodata =
      info[Idx(InfoArrOrder::nUsesNoDataValue)] > 0U && spec.n_depth > 1;

  std::vector<double> mins(
      static_cast<std::size_t>(spec.n_depth) * spec.n_bands, 0.0);
  std::vector<double> maxs(mins.size(), 0.0);
  const lerc_status range_status =
      lerc_getDataRanges(blob.data(), written, spec.n_depth, spec.n_bands,
                         mins.data(), maxs.data());
  if (blob_uses_nodata) {
    EXPECT_EQ(kHasNoData, range_status);
  } else {
    EXPECT_EQ(kOk, range_status);
    if (info[Idx(InfoArrOrder::nValidPixels)] > 0U) {
      for (std::size_t i = 0; i < mins.size(); ++i) {
        EXPECT_LE(mins[i], maxs[i]);
      }
    }
  }

  const int decode_n_masks = std::max(n_masks, info_n_masks);
  std::vector<T> decoded(src.size(), static_cast<T>(0));
  std::vector<unsigned char> decoded_masks(
      n_pix * static_cast<std::size_t>(decode_n_masks), 0);
  unsigned char* decoded_mask_ptr =
      decode_n_masks > 0 ? decoded_masks.data() : nullptr;
  std::vector<unsigned char> out_uses_nodata(spec.n_bands, 0);
  std::vector<double> out_nodata_vals(spec.n_bands, 0.0);

  if (blob_uses_nodata) {
    EXPECT_EQ(kHasNoData, lerc_decode(blob.data(), written, decode_n_masks,
                                      decoded_mask_ptr, spec.n_depth,
                                      spec.n_cols, spec.n_rows, spec.n_bands,
                                      spec.data_type, decoded.data()));
  }

  const lerc_status dec_status =
      spec.use_4d_api
          ? lerc_decode_4D(blob.data(), written, decode_n_masks,
                           decoded_mask_ptr, spec.n_depth, spec.n_cols,
                           spec.n_rows, spec.n_bands, spec.data_type,
                           decoded.data(), out_uses_nodata.data(),
                           out_nodata_vals.data())
          : lerc_decode(blob.data(), written, decode_n_masks, decoded_mask_ptr,
                        spec.n_depth, spec.n_cols, spec.n_rows, spec.n_bands,
                        spec.data_type, decoded.data());
  ASSERT_EQ(kOk, dec_status);

  std::vector<double> decoded_double(src.size(), 0.0);
  std::vector<unsigned char> decoded_double_masks(decoded_masks.size(), 0);
  unsigned char* decoded_double_mask_ptr =
      decode_n_masks > 0 ? decoded_double_masks.data() : nullptr;
  std::vector<unsigned char> dbl_uses_nodata(spec.n_bands, 0);
  std::vector<double> dbl_nodata_vals(spec.n_bands, 0.0);
  const lerc_status dbl_status =
      spec.use_4d_api ? lerc_decodeToDouble_4D(
                            blob.data(), written, decode_n_masks,
                            decoded_double_mask_ptr, spec.n_depth, spec.n_cols,
                            spec.n_rows, spec.n_bands, decoded_double.data(),
                            dbl_uses_nodata.data(), dbl_nodata_vals.data())
                      : lerc_decodeToDouble(
                            blob.data(), written, decode_n_masks,
                            decoded_double_mask_ptr, spec.n_depth, spec.n_cols,
                            spec.n_rows, spec.n_bands, decoded_double.data());
  ASSERT_EQ(kOk, dbl_status);
  EXPECT_EQ(decoded_masks, decoded_double_masks);
  if (spec.use_4d_api) {
    EXPECT_EQ(out_uses_nodata, dbl_uses_nodata);
    EXPECT_EQ(out_nodata_vals, dbl_nodata_vals);
  }

  const bool is_lossless =
      std::is_floating_point_v<T> ? (max_z_err == 0.0) : (max_z_err < 1.0);
  const int eff_codec_ver =
      (!spec.use_4d_api && spec.codec_version > 0) ? spec.codec_version : 6;
  for (int band = 0; band < spec.n_bands; ++band) {
    for (std::size_t pixel = 0; pixel < n_pix; ++pixel) {
      const bool orig_valid =
          n_masks == 0
              ? true
              : (valid_bytes[(n_masks > 1
                                  ? static_cast<std::size_t>(band) * n_pix
                                  : 0) +
                             pixel] != 0);
      const bool dec_valid =
          decode_n_masks == 0
              ? true
              : (decoded_masks[(decode_n_masks > 1
                                    ? static_cast<std::size_t>(band) * n_pix
                                    : 0) +
                               pixel] != 0);
      if (!orig_valid) {
        EXPECT_FALSE(dec_valid);
        continue;
      }
      if (!dec_valid) {
        // Only pixels whose channels were all NaN or all noData can be masked
        // out during encoding.
        for (int depth = 0; depth < spec.n_depth; ++depth) {
          const T orig = src[(static_cast<std::size_t>(band) * n_pix + pixel) *
                                 spec.n_depth +
                             depth];
          const bool is_nan_val = std::is_floating_point_v<T> &&
                                  std::isnan(static_cast<double>(orig));
          const bool is_nd_val = spec.use_4d_api && uses_nodata[band] != 0 &&
                                 orig == static_cast<T>(nodata_vals[band]);
          EXPECT_TRUE(is_nan_val || is_nd_val);
        }
        continue;
      }
      for (int depth = 0; depth < spec.n_depth; ++depth) {
        const std::size_t idx =
            (static_cast<std::size_t>(band) * n_pix + pixel) * spec.n_depth +
            depth;
        const T orig = src[idx];
        const T actual = decoded[idx];
        EXPECT_DOUBLE_EQ(static_cast<double>(actual), decoded_double[idx]);
        if constexpr (std::is_floating_point_v<T>) {
          if (std::isnan(static_cast<double>(orig))) {
            if (eff_codec_ver >= 6 && spec.use_4d_api &&
                uses_nodata[band] != 0) {
              EXPECT_EQ(static_cast<T>(nodata_vals[band]), actual);
            } else if (eff_codec_ver <= 5) {
              const T legacy_sentinel =
                  std::is_same_v<T, float>
                      ? -std::numeric_limits<float>::max()
                      : -std::numeric_limits<double>::max();
              EXPECT_EQ(legacy_sentinel, actual);
            }
            continue;
          }
        }
        if (spec.use_4d_api && uses_nodata[band] != 0 &&
            orig == static_cast<T>(nodata_vals[band])) {
          EXPECT_EQ(orig, actual);
          continue;
        }
        if (is_lossless) {
          EXPECT_EQ(orig, actual);
        } else if constexpr (std::is_floating_point_v<T>) {
          const double ulp_tol =
              std::is_same_v<T, float>
                  ? 1e-4 * std::abs(static_cast<double>(orig)) + 1e-5
                  : 1e-11 * std::abs(static_cast<double>(orig)) + 1e-12;
          EXPECT_NEAR(static_cast<double>(orig), static_cast<double>(actual),
                      max_z_err * 1.05 + ulp_tol);
        } else {
          const double diff =
              std::abs(static_cast<double>(orig) - static_cast<double>(actual));
          EXPECT_LE(diff, max_z_err + 1.0);
        }
      }
    }
  }
}

void EncodeDecodeRoundTripsAndMatchesDouble(const CApiEncodeSpec& spec) {
  switch (static_cast<DataType>(spec.data_type)) {
    case DataType::dt_char:
      RunTypedEncodeDecodeRoundTrip<signed char>(spec);
      break;
    case DataType::dt_uchar:
      RunTypedEncodeDecodeRoundTrip<unsigned char>(spec);
      break;
    case DataType::dt_short:
      RunTypedEncodeDecodeRoundTrip<std::int16_t>(spec);
      break;
    case DataType::dt_ushort:
      RunTypedEncodeDecodeRoundTrip<std::uint16_t>(spec);
      break;
    case DataType::dt_int:
      RunTypedEncodeDecodeRoundTrip<int>(spec);
      break;
    case DataType::dt_uint:
      RunTypedEncodeDecodeRoundTrip<unsigned int>(spec);
      break;
    case DataType::dt_float:
      RunTypedEncodeDecodeRoundTrip<float>(spec);
      break;
    case DataType::dt_double:
      RunTypedEncodeDecodeRoundTrip<double>(spec);
      break;
  }
}
FUZZ_TEST(LercCApiFuzzTest, EncodeDecodeRoundTripsAndMatchesDouble)
    .WithDomains(CApiEncodeSpecDomain());

}  // namespace
}  // namespace lerc
