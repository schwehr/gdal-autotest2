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
// Fuzz tests for the GDAL PNG raster driver (pngdataset.h, pngdataset.cpp,
// filter_sse2_intrinsics.c, pngdrivercore.cpp).
//
// Caveats:
//   - PNGDataset::Create() is guarded by #ifdef SUPPORT_CREATE, which is
//     commented out in pngdataset.cpp (creation is supported only via
//     CreateCopy()).
//   - PAM (.aux.xml) persistence is compiled out by default (PAM_ENABLED is
//     undefined in BUILD, and GDAL_PAM_ENABLED defaults to "NO"), though
//     runtime opt-in is exercised in isolated /vsimem/ directories.
//   - ENABLE_WHOLE_IMAGE_OPTIMIZATION is defined only when HAVE_SSE2 is
//     present (x86_64). On ARM builds (--cpu=arm), the differential oracle
//     degenerates to scanline-vs-scanline fallback.
//   - Under Google3's default -msse4.2 crosstool flags, libpng's
//     PNG_INTEL_SSE_IMPLEMENTATION is 3 (_mm_abs_epi16 / _mm_blendv_epi8), so
//     the pure-SSE2 fallbacks in filter_sse2_intrinsics.c are compiled out.
//   - Under --config=fuzztest/centipede, the build defines
//     FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION, causing PNGDataset::Open() to
//     skip PNGDriverIdentify(); therefore OpenRawPngDoesNotCrash checks
//     PNGDriverIdentify() explicitly.
//   - GDAL_PNG_WHOLE_IMAGE_OPTIM is re-read at IRasterIO() time, and
//     IsCompatibleOfSingleBlock() disables single-block mode above width/height
//     512 (fuzz domains are bounded <= 64).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/png/pngdataset.h
//   https://github.com/OSGeo/gdal/blob/master/frmts/png/pngdataset.cpp
//   https://github.com/OSGeo/gdal/blob/master/frmts/png/filter_sse2_intrinsics.c
//   https://github.com/OSGeo/gdal/blob/master/frmts/png/pngdrivercore.cpp
//   https://gdal.org/drivers/raster/png.html

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>  // NOLINT
#include <memory>
#include <optional>
#include <span>  // NOLINT
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_cstringlist.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/frmts/mem/memdataset.h"
#include "third_party/gdal/frmts/png/pngdataset.h"  // IWYU pragma: associated
#include "third_party/gdal/frmts/png/pngdrivercore.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_colortable.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_driver.h"
#include "third_party/gdal/gcore/gdal_drivermanager.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_geotransform.h"
#include "third_party/gdal/gcore/gdal_openinfo.h"
#include "third_party/gdal/gcore/gdal_rasterband.h"
#include "third_party/gdal/gcore/gdal_rasterblock.h"
#include "third_party/gdal/port/cpl_conv.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_progress.h"
#include "third_party/gdal/port/cpl_string.h"
#include "third_party/gdal/port/cpl_vsi.h"
#include "third_party/gdal/port/cpl_vsi_virtual.h"

namespace autotest2 {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::ArrayOf;
using ::fuzztest::Domain;
using ::fuzztest::ElementOf;
using ::fuzztest::InRange;
using ::fuzztest::OneOf;
using ::fuzztest::OptionalOf;
using ::fuzztest::String;
using ::fuzztest::StructOf;
using ::fuzztest::VectorOf;
using ::testing::Contains;
using ::testing::DoubleNear;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr char kVsiRootDirectory[] = "/vsimem/pngdataset_fuzz_test";

// Bounds pixel decoding on raw fuzzed PNGs so crafted IHDR dimensions up to
// libpng's 1,000,000 x 1,000,000 limit (PNGDataset never sets user limits) or
// mid-sized unbacked IDAT chunks do not trigger large worker allocations.
// TODO(schwehr): File upstream GDAL bug for trusting small-file IDAT chunk
// sizes between 1 MiB and 100 MiB in LoadWholeImage and missing
// png_set_user_limits.
constexpr int kMaxRawReadDimension = 1024;
constexpr int64_t kMaxRawReadPixels = 65536;
constexpr uint32_t kMaxRawIdatBackedChunkBytes = 1024 * 1024;
constexpr uint32_t kWholeImageSanityLimitBytes = 100 * 1024 * 1024;

constexpr std::array<uint8_t, 8> kPngSignature = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
};
static_assert(kPngSignature.size() == 8);

struct RawPngFuzzOptions {
  std::optional<std::string> worldfile_bytes;
  bool use_pgw_extension = false;
  bool use_physical_filename = false;
  std::string subdataset_name;
  bool byte_order_little_endian = false;
  bool whole_image_optim = true;
  bool single_block = true;
  bool pam_enabled = false;
  uint8_t read_mode = 0;
};

struct IhdrSpec {
  int width = 1;
  int height = 1;
  uint8_t bit_depth = 8;
  uint8_t color_type = 0;
  uint8_t compression_method = 0;
  uint8_t filter_method = 0;
  uint8_t interlace = 0;
};

struct PixelDataSpec {
  std::vector<uint8_t> row_filters;
  std::vector<uint8_t> pixel_seed;
  uint8_t idat_mode = 0;
};

struct PaletteSpec {
  bool include_plte = false;
  uint16_t palette_count = 0;
  std::vector<uint8_t> palette_bytes;
  bool include_trns = false;
  uint8_t trns_alpha_zero_count = 0;
  bool trns_bad_length = false;
  std::array<uint16_t, 3> trns_values = {0, 0, 0};
  bool include_bkgd = false;
  std::array<uint16_t, 3> bkgd_values = {0, 0, 0};
  bool bkgd_bad_length = false;
};

struct ColorProfileChunkSpec {
  bool include_phys = false;
  bool include_srgb = false;
  uint8_t srgb_intent = 0;
  bool include_gama = false;
  uint32_t gamma_scaled = 45455;
  bool include_chrm = false;
  std::array<uint32_t, 8> chrm_values = {
      31270, 32900, 64000, 33000, 30000, 60000, 15000, 6000,
  };
  bool include_iccp = false;
  bool valid_iccp = true;
};

struct TextAndMiscChunkSpec {
  bool include_text = false;
  std::string text_key;
  std::string text_value;
  bool include_ztxt = false;
  bool include_xmp_itxt = false;
  bool include_non_xmp_itxt = false;
  bool include_unknown_chunk = false;
};

struct ReadDecodeOptionsSpec {
  bool byte_order_little_endian = false;
  bool whole_image_optim = true;
  bool single_block = true;
  bool toggle_whole_image_after_open = false;
  uint8_t read_layout_mode = 0;
};

struct StructuredPngSpec {
  IhdrSpec ihdr;
  PixelDataSpec pixels;
  PaletteSpec palette;
  ColorProfileChunkSpec color_profile;
  TextAndMiscChunkSpec text_chunks;
  ReadDecodeOptionsSpec decode;
};

struct CreateCopyImageSpec {
  int width = 1;
  int height = 1;
  int bands = 1;
  GDALDataType data_type = GDT_Byte;
  bool strict = false;
  std::vector<uint8_t> pixel_pattern;
  bool has_palette = false;
  bool out_of_range_palette_index = false;
  std::vector<std::array<uint8_t, 4>> palette_entries;
  std::optional<int> source_nbits;
};

struct GeoTransformSpec {
  double origin_x = 0.0;
  double pixel_width = 1.0;
  double rotation_x = 0.0;
  double origin_y = 0.0;
  double rotation_y = 0.0;
  double pixel_height = -1.0;
};

struct CreateCopyWorldfileSpec {
  bool write_worldfile = false;
  GeoTransformSpec geotransform;
};

struct CreateCopyColorProfileSpec {
  uint8_t color_profile_mode = 0;
  double gamma = 0.45455;
  std::array<double, 8> chrm_coords = {
      0.3127, 0.3290, 0.64, 0.33, 0.30, 0.60, 0.15, 0.06,
  };
};

struct CreateCopyOptionsSpec {
  std::optional<int> option_nbits;
  std::optional<int> zlevel;
  uint8_t nodata_mode = 0;
  std::array<double, 3> nodata_values = {0.0, 0.0, 0.0};
  uint8_t background_mode = 0;
  std::array<uint16_t, 3> background_rgb = {0, 0, 0};
  bool write_metadata_as_text = false;
  std::string predefined_text_value;
  std::string custom_text_key;
  std::string custom_text_value;
  bool include_non_utf8_text = false;
  bool include_area_or_point = false;
  bool create_only_visible_at_close_time = false;
  bool open_after_copy = true;
  bool abort_progress = false;
};

struct CreateCopySpec {
  CreateCopyImageSpec image;
  CreateCopyWorldfileSpec worldfile;
  CreateCopyColorProfileSpec color_profile;
  CreateCopyOptionsSpec options;
};

struct VsiFaultSpec {
  uint8_t operation = 0;
  bool fail_open = false;
  int fail_read_on_call = 0;
  size_t short_read_bytes = 0;
  int fail_write_on_call = 0;
  bool fail_close = false;
};

struct VsiTargetPngSpec {
  bool create_only_visible_at_close_time = false;
  bool open_after_copy = true;
  int image_width = 2;
  int image_height = 2;
  int bands = 1;
  bool interlaced = false;
};

struct VsiErrorInjectionSpec {
  VsiFaultSpec fault;
  VsiTargetPngSpec target;
};

struct CreateCopyOutcome {
  bool expect_failure = false;
  int effective_nbits = 8;
  size_t clamped_palette_size = 0;
};

std::string NextUniqueVsiDir() {
  static std::atomic<uint64_t> iteration_counter{0};
  return std::format("{}/iter_{}", kVsiRootDirectory,
                     iteration_counter.fetch_add(1, std::memory_order_relaxed));
}

std::string NextUniqueHandlerPrefix() {
  static std::atomic<uint64_t> handler_counter{0};
  return std::format("/vsipngfuzz_{}/",
                     handler_counter.fetch_add(1, std::memory_order_relaxed));
}

GDALDriver* GetRegisteredPngDriver() {
  GDALRegister_PNG();
  return GetGDALDriverManager()->GetDriverByName("PNG");
}

[[nodiscard]] bool WriteVsiMemFile(const std::string& path,
                                   std::string_view content) {
  VSILFILE* file = VSIFOpenL(path.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  absl::Cleanup close_file = [file] { EXPECT_EQ(0, VSIFCloseL(file)); };
  if (content.empty()) {
    return true;
  }
  return VSIFWriteL(content.data(), 1, content.size(), file) == content.size();
}

template <std::unsigned_integral UnsignedInt>
void AppendBigEndian(std::vector<uint8_t>& output, UnsignedInt value) {
  for (size_t shift = (sizeof(UnsignedInt) - 1) * 8;; shift -= 8) {
    output.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
    if (shift == 0) {
      break;
    }
  }
}

constexpr uint32_t UpdatePngCrc32(uint32_t crc,
                                  std::span<const uint8_t> bytes) {
  for (uint8_t byte : bytes) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
  }
  return crc;
}

constexpr uint32_t ComputePngCrc32(std::span<const uint8_t> bytes) {
  return ~UpdatePngCrc32(0xFFFFFFFFU, bytes);
}

static_assert(ComputePngCrc32(std::to_array<uint8_t>({'I', 'E', 'N', 'D'})) ==
              0xAE426082U);

void AppendPngChunk(std::vector<uint8_t>& output, std::string_view chunk_type,
                    std::span<const uint8_t> payload) {
  AppendBigEndian(output, static_cast<uint32_t>(payload.size()));
  uint32_t running_crc = 0xFFFFFFFFU;
  for (char ch : chunk_type) {
    const uint8_t byte = static_cast<uint8_t>(ch);
    output.push_back(byte);
    running_crc =
        UpdatePngCrc32(running_crc, std::span<const uint8_t>(&byte, 1));
  }
  output.insert(output.end(), payload.begin(), payload.end());
  running_crc = UpdatePngCrc32(running_crc, payload);
  AppendBigEndian(output, ~running_crc);
}

std::vector<uint8_t> DeflateBytes(std::span<const uint8_t> input) {
  std::vector<uint8_t> compressed(64 + input.size() * 2);
  size_t compressed_size = 0;
  if (CPLZLibDeflate(input.data(), input.size(), /*nLevel=*/6,
                     compressed.data(), compressed.size(),
                     &compressed_size) == nullptr ||
      compressed_size == 0) {
    return {};
  }
  compressed.resize(compressed_size);
  return compressed;
}

// Builds a minimal ICC v2 profile matching the image color space ('RGB ' for
// RGB/RGBA/Palette, 'GRAY' for Gray/Gray+Alpha) and satisfying:
//   - pngwutil.c png_write_iCCP(): length >= 132, embedded size == total, % 4
//   - pngrutil.c png_icc_check_header() / png_icc_check_tag_table():
//     'acsp' signature, D50 illuminant, 'mntr', 'XYZ ', and 1 tag entry.
std::vector<uint8_t> BuildValidIccProfile(bool is_color_image) {
  constexpr size_t kProfileLength = 400;
  constexpr size_t kProfileSizeOffset = 0;
  constexpr size_t kVersionOffset = 8;
  constexpr size_t kDeviceClassOffset = 12;
  constexpr size_t kColorSpaceOffset = 16;
  constexpr size_t kPcsOffset = 20;
  constexpr size_t kSignatureOffset = 36;
  constexpr size_t kIlluminantOffset = 68;
  constexpr size_t kTagCountOffset = 128;
  constexpr size_t kTagSignatureOffset = 132;
  constexpr size_t kTagOffsetField = 136;
  constexpr size_t kTagSizeField = 140;
  constexpr size_t kPayloadOffset = 144;

  std::vector<uint8_t> icc(kProfileLength, 0);
  icc[kProfileSizeOffset + 2] = 0x01;
  icc[kProfileSizeOffset + 3] = 0x90;  // 400 in big-endian
  icc[kVersionOffset] = 0x02;
  std::memcpy(icc.data() + kDeviceClassOffset, "mntr", 4);
  std::memcpy(icc.data() + kColorSpaceOffset, is_color_image ? "RGB " : "GRAY",
              4);
  std::memcpy(icc.data() + kPcsOffset, "XYZ ", 4);
  std::memcpy(icc.data() + kSignatureOffset, "acsp", 4);

  static constexpr std::array<uint8_t, 12> kD50Illuminant = {
      0x00, 0x00, 0xF6, 0xD6, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0xD3, 0x2D,
  };
  std::memcpy(icc.data() + kIlluminantOffset, kD50Illuminant.data(),
              kD50Illuminant.size());

  icc[kTagCountOffset + 3] = 1;
  std::memcpy(icc.data() + kTagSignatureOffset, "cprt", 4);
  icc[kTagOffsetField + 3] = kPayloadOffset;
  icc[kTagSizeField + 2] = 0x01;  // 256 bytes (144 + 256 == 400)

  uint32_t state = 0x12345678U;
  for (size_t index = kPayloadOffset; index < kProfileLength; ++index) {
    state = state * 1664525U + 1013904223U;
    icc[index] = static_cast<uint8_t>(state >> 24);
  }
  return icc;
}

constexpr int ChannelsForColorType(uint8_t color_type) {
  switch (color_type) {
    case 2:
      return 3;
    case 4:
      return 2;
    case 6:
      return 4;
    default:
      return 1;
  }
}

constexpr bool IsValidPngColorTypeAndBitDepth(uint8_t color_type,
                                              uint8_t bit_depth) {
  switch (color_type) {
    case 0:
      return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 ||
             bit_depth == 8 || bit_depth == 16;
    case 2:
    case 4:
    case 6:
      return bit_depth == 8 || bit_depth == 16;
    case 3:
      return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 ||
             bit_depth == 8;
    default:
      return false;
  }
}

bool HasInvalidRowFilter(const StructuredPngSpec& spec) {
  if (spec.pixels.row_filters.empty() || spec.ihdr.height <= 0 ||
      spec.ihdr.interlace != 0) {
    return false;
  }
  for (int row = 0; row < spec.ihdr.height; ++row) {
    const uint8_t filter_type =
        spec.pixels.row_filters[row % spec.pixels.row_filters.size()];
    if (filter_type > 4) {
      return true;
    }
  }
  return false;
}

std::vector<uint8_t> BuildScanlinesFromSpec(const StructuredPngSpec& spec,
                                            int channels) {
  if (spec.ihdr.width <= 0 || spec.ihdr.height <= 0 ||
      spec.ihdr.bit_depth == 0) {
    return {};
  }
  const int bits_per_pixel = channels * static_cast<int>(spec.ihdr.bit_depth);
  std::vector<uint8_t> scanlines;
  size_t row_index = 0;
  size_t pixel_index = 0;

  auto append_rows = [&](int pass_width, int pass_height) {
    if (pass_width <= 0 || pass_height <= 0) {
      return;
    }
    const int row_bytes = std::max(1, (pass_width * bits_per_pixel + 7) / 8);
    for (int row = 0; row < pass_height; ++row) {
      const uint8_t filter_type =
          spec.pixels.row_filters.empty()
              ? 0
              : spec.pixels
                    .row_filters[row_index % spec.pixels.row_filters.size()];
      scanlines.push_back(filter_type);
      for (int byte_index = 0; byte_index < row_bytes; ++byte_index) {
        const uint8_t sample =
            spec.pixels.pixel_seed.empty()
                ? static_cast<uint8_t>((row_index * 7 + byte_index * 3) & 0xFF)
                : spec.pixels
                      .pixel_seed[pixel_index % spec.pixels.pixel_seed.size()];
        scanlines.push_back(sample);
        ++pixel_index;
      }
      ++row_index;
    }
  };

  if (spec.ihdr.interlace == 1) {
    struct Adam7Pass {
      int x_start;
      int y_start;
      int x_step;
      int y_step;
    };
    static constexpr std::array<Adam7Pass, 7> kAdam7Passes = {{
        {.x_start = 0, .y_start = 0, .x_step = 8, .y_step = 8},
        {.x_start = 4, .y_start = 0, .x_step = 8, .y_step = 8},
        {.x_start = 0, .y_start = 4, .x_step = 4, .y_step = 8},
        {.x_start = 2, .y_start = 0, .x_step = 4, .y_step = 4},
        {.x_start = 0, .y_start = 2, .x_step = 2, .y_step = 4},
        {.x_start = 1, .y_start = 0, .x_step = 2, .y_step = 2},
        {.x_start = 0, .y_start = 1, .x_step = 1, .y_step = 2},
    }};
    for (const Adam7Pass& pass : kAdam7Passes) {
      const int pass_width =
          spec.ihdr.width > pass.x_start
              ? (spec.ihdr.width - pass.x_start + pass.x_step - 1) / pass.x_step
              : 0;
      const int pass_height =
          spec.ihdr.height > pass.y_start
              ? (spec.ihdr.height - pass.y_start + pass.y_step - 1) /
                    pass.y_step
              : 0;
      append_rows(pass_width, pass_height);
    }
  } else {
    append_rows(spec.ihdr.width, spec.ihdr.height);
  }
  return scanlines;
}

// Sanitizes a metadata keyword for GDAL SetMetadataItem() -> PNG CreateCopy():
// strips '=' and ':' because CPLParseNameValue() splits on them, collapses
// spaces, and avoids GDAL's special/predefined metadata keys so inverse checks
// on Title/BACKGROUND_COLOR/NODATA_VALUES stay independent.
std::string SanitizeCreateCopyTextKey(std::string_view raw_keyword) {
  std::string result;
  result.reserve(std::min<size_t>(79, raw_keyword.size()));
  bool previous_was_space = true;
  for (char ch : raw_keyword) {
    const unsigned char unsigned_char = static_cast<unsigned char>(ch);
    if (unsigned_char < 32 || unsigned_char > 126 || ch == '=' || ch == ':') {
      continue;
    }
    if (ch == ' ') {
      if (previous_was_space) {
        continue;
      }
      previous_was_space = true;
    } else {
      previous_was_space = false;
    }
    result.push_back(ch);
    if (result.size() == 79) {
      break;
    }
  }
  while (!result.empty() && result.back() == ' ') {
    result.pop_back();
  }
  if (result.empty() || EQUAL(result.c_str(), "Title") ||
      EQUAL(result.c_str(), "BACKGROUND_COLOR") ||
      EQUAL(result.c_str(), "NODATA_VALUES") ||
      EQUAL(result.c_str(), "AREA_OR_POINT") ||
      EQUAL(result.c_str(), "Latin1Key")) {
    return "Custom Key";
  }
  return result;
}

std::string NormalizeTextKeyForRead(std::string_view raw_key) {
  std::string normalized(raw_key);
  for (char& ch : normalized) {
    if (ch == ' ' || ch == '=' || ch == ':') {
      ch = '_';
    }
  }
  return normalized;
}

void AppendIhdrChunk(std::vector<uint8_t>& png, const IhdrSpec& ihdr) {
  std::vector<uint8_t> payload;
  payload.reserve(13);
  AppendBigEndian(payload, static_cast<uint32_t>(ihdr.width));
  AppendBigEndian(payload, static_cast<uint32_t>(ihdr.height));
  payload.push_back(ihdr.bit_depth);
  payload.push_back(ihdr.color_type);
  payload.push_back(ihdr.compression_method);
  payload.push_back(ihdr.filter_method);
  payload.push_back(ihdr.interlace);
  AppendPngChunk(png, "IHDR", payload);
}

void AppendColorProfileChunks(std::vector<uint8_t>& png,
                              const ColorProfileChunkSpec& profile,
                              bool is_color_image) {
  if (profile.include_srgb) {
    const std::array<uint8_t, 1> srgb_payload = {profile.srgb_intent};
    AppendPngChunk(png, "sRGB", srgb_payload);
  }
  if (profile.include_gama) {
    std::vector<uint8_t> gama_payload;
    AppendBigEndian(gama_payload, profile.gamma_scaled);
    AppendPngChunk(png, "gAMA", gama_payload);
  }
  if (profile.include_chrm) {
    std::vector<uint8_t> chrm_payload;
    chrm_payload.reserve(32);
    for (uint32_t coordinate : profile.chrm_values) {
      AppendBigEndian(chrm_payload, coordinate);
    }
    AppendPngChunk(png, "cHRM", chrm_payload);
  }
  if (profile.include_iccp) {
    const std::vector<uint8_t> icc_raw =
        profile.valid_iccp ? BuildValidIccProfile(is_color_image)
                           : std::vector<uint8_t>(16, 0x42);
    const std::vector<uint8_t> compressed_icc = DeflateBytes(icc_raw);
    if (!compressed_icc.empty()) {
      constexpr std::string_view kProfileName = "TestICC";
      std::vector<uint8_t> iccp_payload(kProfileName.begin(),
                                        kProfileName.end());
      iccp_payload.push_back(0);
      iccp_payload.push_back(0);
      iccp_payload.insert(iccp_payload.end(), compressed_icc.begin(),
                          compressed_icc.end());
      AppendPngChunk(png, "iCCP", iccp_payload);
    }
  }
  if (profile.include_phys) {
    std::vector<uint8_t> phys_payload;
    AppendBigEndian(phys_payload, uint32_t{2835});
    AppendBigEndian(phys_payload, uint32_t{2835});
    phys_payload.push_back(1);
    AppendPngChunk(png, "pHYs", phys_payload);
  }
}

void AppendPaletteAndTransparencyChunks(std::vector<uint8_t>& png,
                                        uint8_t color_type,
                                        const PaletteSpec& palette) {
  const int palette_entries = std::clamp<int>(palette.palette_count, 0, 256);
  if (palette.include_plte) {
    std::vector<uint8_t> plte_payload;
    plte_payload.reserve(static_cast<size_t>(palette_entries) * 3);
    for (int index = 0; index < palette_entries * 3; ++index) {
      const uint8_t value =
          palette.palette_bytes.empty()
              ? static_cast<uint8_t>(index * 17)
              : palette.palette_bytes[static_cast<size_t>(index) %
                                      palette.palette_bytes.size()];
      plte_payload.push_back(value);
    }
    AppendPngChunk(png, "PLTE", plte_payload);
  }

  if (palette.include_trns) {
    std::vector<uint8_t> trns_payload;
    if (palette.trns_bad_length) {
      trns_payload = {1};
    } else if (color_type == 3 && palette.include_plte && palette_entries > 0) {
      const int alpha_count = std::max(1, std::min(palette_entries, 4));
      trns_payload.assign(alpha_count, 255);
      const int zero_count =
          std::min<int>(palette.trns_alpha_zero_count, alpha_count);
      for (int index = 0; index < zero_count; ++index) {
        trns_payload[index] = 0;
      }
    } else if (color_type == 0) {
      AppendBigEndian(trns_payload, palette.trns_values[0]);
    } else if (color_type == 2) {
      AppendBigEndian(trns_payload, palette.trns_values[0]);
      AppendBigEndian(trns_payload, palette.trns_values[1]);
      AppendBigEndian(trns_payload, palette.trns_values[2]);
    }
    if (!trns_payload.empty()) {
      AppendPngChunk(png, "tRNS", trns_payload);
    }
  }

  if (palette.include_bkgd) {
    std::vector<uint8_t> bkgd_payload;
    if (palette.bkgd_bad_length) {
      bkgd_payload = {1, 2, 3};
    } else if (color_type == 3) {
      bkgd_payload.push_back(
          static_cast<uint8_t>(palette.bkgd_values[0] & 0xFF));
    } else if (color_type == 0 || color_type == 4) {
      AppendBigEndian(bkgd_payload, palette.bkgd_values[0]);
    } else {
      AppendBigEndian(bkgd_payload, palette.bkgd_values[0]);
      AppendBigEndian(bkgd_payload, palette.bkgd_values[1]);
      AppendBigEndian(bkgd_payload, palette.bkgd_values[2]);
    }
    if (!bkgd_payload.empty()) {
      AppendPngChunk(png, "bKGD", bkgd_payload);
    }
  }
}

void AppendTextAndMiscChunks(std::vector<uint8_t>& png,
                             const TextAndMiscChunkSpec& chunks) {
  if (chunks.include_text) {
    // Pass arbitrary raw text keywords on read so CollectMetadata() sees empty,
    // leading-space, '=' / ':', and control-character keywords too.
    const std::string_view raw_key = chunks.text_key;
    const size_t key_size = std::min<size_t>(79, raw_key.size());
    std::vector<uint8_t> text_payload(raw_key.begin(),
                                      raw_key.begin() + key_size);
    text_payload.push_back(0);
    text_payload.insert(text_payload.end(), chunks.text_value.begin(),
                        chunks.text_value.end());
    AppendPngChunk(png, "tEXt", text_payload);
  }

  if (chunks.include_ztxt) {
    constexpr std::string_view kZtxtText = "Compressed metadata sample";
    const std::vector<uint8_t> ztxt_bytes(kZtxtText.begin(), kZtxtText.end());
    const std::vector<uint8_t> compressed = DeflateBytes(ztxt_bytes);
    if (!compressed.empty()) {
      constexpr std::string_view kKeyword = "ZKey:Test";
      std::vector<uint8_t> ztxt_payload(kKeyword.begin(), kKeyword.end());
      ztxt_payload.push_back(0);
      ztxt_payload.push_back(0);
      ztxt_payload.insert(ztxt_payload.end(), compressed.begin(),
                          compressed.end());
      AppendPngChunk(png, "zTXt", ztxt_payload);
    }
  }

  if (chunks.include_non_xmp_itxt) {
    static constexpr std::string_view kNonXmpPayload(
        "OtherTag\0\0\0\0\0non-xmp-value", 26);
    AppendPngChunk(
        png, "iTXt",
        std::vector<uint8_t>(kNonXmpPayload.begin(), kNonXmpPayload.end()));
  }

  if (chunks.include_xmp_itxt) {
    static constexpr std::string_view kXmpPrefix("XML:com.adobe.xmp\0\0\0\0\0",
                                                 22);
    static constexpr std::string_view kXmpBody =
        "<x:xmpmeta xmlns:x='adobe:ns:meta/'><rdf:RDF/></x:xmpmeta>";
    std::vector<uint8_t> xmp_payload;
    xmp_payload.insert(xmp_payload.end(), kXmpPrefix.begin(), kXmpPrefix.end());
    xmp_payload.insert(xmp_payload.end(), kXmpBody.begin(), kXmpBody.end());
    AppendPngChunk(png, "iTXt", xmp_payload);
  }

  if (chunks.include_unknown_chunk) {
    static constexpr std::array<uint8_t, 4> kCustomPayload = {0x01, 0x02, 0x03,
                                                              0x04};
    AppendPngChunk(png, "fUZz", kCustomPayload);
  }
}

void AppendIdatChunks(std::vector<uint8_t>& png,
                      const StructuredPngSpec& spec) {
  const int channels = ChannelsForColorType(spec.ihdr.color_type);
  const std::vector<uint8_t> scanlines = BuildScanlinesFromSpec(spec, channels);

  if (spec.pixels.idat_mode == 3) {
    static constexpr std::string_view kCorruptZlib =
        "\x78\x9C\xFF\xFF_BAD_ZLIB";
    AppendPngChunk(
        png, "IDAT",
        std::vector<uint8_t>(kCorruptZlib.begin(), kCorruptZlib.end()));
    return;
  }
  if (spec.pixels.idat_mode == 4 || scanlines.empty()) {
    return;
  }

  const std::vector<uint8_t> compressed = DeflateBytes(scanlines);
  if (compressed.empty()) {
    return;
  }
  if (spec.pixels.idat_mode == 1 && compressed.size() >= 2) {
    const size_t raw_pixel_bytes =
        static_cast<size_t>(std::max(1, spec.ihdr.width)) *
        static_cast<size_t>(std::max(1, spec.ihdr.height)) *
        static_cast<size_t>(channels);
    const size_t first_split = std::max<size_t>(
        1, std::min<size_t>(
               compressed.size() - 1,
               std::min<size_t>(raw_pixel_bytes, compressed.size() / 2)));
    AppendPngChunk(png, "IDAT",
                   std::span<const uint8_t>(compressed.data(), first_split));
    AppendPngChunk(png, "IDAT",
                   std::span<const uint8_t>(compressed.data() + first_split,
                                            compressed.size() - first_split));
  } else if (spec.pixels.idat_mode == 2 && compressed.size() >= 3) {
    const size_t third = compressed.size() / 3;
    AppendPngChunk(png, "IDAT",
                   std::span<const uint8_t>(compressed.data(), third));
    AppendPngChunk(png, "IDAT",
                   std::span<const uint8_t>(compressed.data() + third, third));
    AppendPngChunk(png, "IDAT",
                   std::span<const uint8_t>(compressed.data() + 2 * third,
                                            compressed.size() - 2 * third));
  } else {
    AppendPngChunk(png, "IDAT", compressed);
  }
}

std::string BuildStructuredPng(const StructuredPngSpec& spec) {
  std::vector<uint8_t> png(kPngSignature.begin(), kPngSignature.end());
  AppendIhdrChunk(png, spec.ihdr);
  const bool is_color_image = (spec.ihdr.color_type & 0x02) != 0;
  AppendColorProfileChunks(png, spec.color_profile, is_color_image);
  AppendPaletteAndTransparencyChunks(png, spec.ihdr.color_type, spec.palette);
  AppendTextAndMiscChunks(png, spec.text_chunks);
  AppendIdatChunks(png, spec);
  AppendPngChunk(png, "IEND", {});
  return std::string(png.begin(), png.end());
}

bool HasMidSizedUnbackedIdatChunk(std::string_view png_bytes) {
  if (png_bytes.size() < kPngSignature.size() ||
      std::memcmp(png_bytes.data(), kPngSignature.data(),
                  kPngSignature.size()) != 0) {
    return false;
  }
  size_t offset = kPngSignature.size();
  while (offset + 8 <= png_bytes.size()) {
    const uint8_t* chunk_header =
        reinterpret_cast<const uint8_t*>(png_bytes.data() + offset);
    const uint32_t chunk_size = (static_cast<uint32_t>(chunk_header[0]) << 24) |
                                (static_cast<uint32_t>(chunk_header[1]) << 16) |
                                (static_cast<uint32_t>(chunk_header[2]) << 8) |
                                static_cast<uint32_t>(chunk_header[3]);
    const std::string_view chunk_type(png_bytes.data() + offset + 4, 4);
    if (chunk_type == "IEND") {
      break;
    }
    if (chunk_type == "IDAT" && chunk_size > kMaxRawIdatBackedChunkBytes &&
        chunk_size <= kWholeImageSanityLimitBytes &&
        chunk_size > png_bytes.size() - offset - 8) {
      return true;
    }
    if (chunk_size > png_bytes.size() - offset - 8) {
      break;
    }
    offset += 8 + static_cast<size_t>(chunk_size);
    if (offset + 4 > png_bytes.size()) {
      break;
    }
    offset += 4;
  }
  return false;
}

void ExerciseMetadataAndBandAccessors(GDALDataset* dataset) {
  (void)dataset->GetMetadata("");
  const bool has_xmp = dataset->GetMetadata("xml:XMP") != nullptr;
  // Query xml:XMP twice to exercise the bHasReadXMPMetadata early return.
  (void)dataset->GetMetadata("xml:XMP");
  // Query GetMetadataItem before GetMetadata("COLOR_PROFILE") so the
  // GetMetadataItem() lazy LoadICCProfile() call executes first.
  (void)dataset->GetMetadataItem("SOURCE_ICC_PROFILE", "COLOR_PROFILE");
  const bool has_color_profile =
      dataset->GetMetadata("COLOR_PROFILE") != nullptr;
  (void)dataset->GetMetadata("IMAGE_STRUCTURE");
  (void)dataset->GetMetadataItem("BACKGROUND_COLOR");
  (void)dataset->GetMetadataItem("NODATA_VALUES");

  StringListPtr domain_list(dataset->GetMetadataDomainList(), CSLDestroy);
  if (domain_list != nullptr) {
    const std::vector<std::string> domains = CslToVector(domain_list.get());
    if (has_xmp) {
      EXPECT_THAT(domains, Contains("xml:XMP"));
    }
    if (has_color_profile) {
      EXPECT_THAT(domains, Contains("COLOR_PROFILE"));
    }
  }

  StringListPtr file_list(dataset->GetFileList(), CSLDestroy);
  EXPECT_NE(nullptr, file_list.get());
  if (file_list != nullptr) {
    EXPECT_THAT(CslToVector(file_list.get()), Not(IsEmpty()));
  }

  GDALGeoTransform geotransform;
  (void)dataset->GetGeoTransform(geotransform);

  const int band_count = dataset->GetRasterCount();
  for (int band_index = 1; band_index <= band_count; ++band_index) {
    GDALRasterBand* band = dataset->GetRasterBand(band_index);
    if (band == nullptr) {
      continue;
    }
    (void)band->GetColorInterpretation();
    (void)band->GetColorTable();
    EXPECT_EQ(GSBAP_TOP_TO_BOTTOM, band->GetSuggestedBlockAccessPattern());
    int has_nodata = FALSE;
    const double initial_nodata = band->GetNoDataValue(&has_nodata);
    if (has_nodata != FALSE) {
      EXPECT_EQ(CE_None, band->SetNoDataValue(initial_nodata));
      int verify_has_nodata = FALSE;
      EXPECT_DOUBLE_EQ(initial_nodata,
                       band->GetNoDataValue(&verify_has_nodata));
      EXPECT_EQ(TRUE, verify_has_nodata);
    }
  }
}

class ControllableVsiHandler final : public VSIFilesystemHandler {
 public:
  class Handle final : public VSIVirtualHandle {
   public:
    Handle(ControllableVsiHandler* handler, bool is_read,
           std::string* target_buffer)
        : handler_(handler), is_read_(is_read), target_buffer_(target_buffer) {}

    int Seek(vsi_l_offset offset, int whence) override {
      if (whence == SEEK_SET) {
        offset_ = static_cast<size_t>(offset);
      } else if (whence == SEEK_CUR) {
        offset_ += static_cast<size_t>(offset);
      } else if (whence == SEEK_END) {
        offset_ = target_buffer_->size() + static_cast<size_t>(offset);
      }
      return 0;
    }

    vsi_l_offset Tell() override { return offset_; }

    size_t Read(void* buffer, size_t size, size_t count) override {
      ++handler_->read_calls_;
      if (!is_read_ || offset_ >= target_buffer_->size()) {
        return 0;
      }
      const size_t total = size * count;
      const bool fail_this_read =
          handler_->fail_read_on_call_ > 0 &&
          handler_->read_calls_ == handler_->fail_read_on_call_;
      const size_t limit =
          fail_this_read ? std::min(total, handler_->short_read_bytes_) : total;
      const size_t available_bytes = target_buffer_->size() - offset_;
      const size_t to_copy = std::min(limit, available_bytes);
      if (to_copy > 0) {
        std::memcpy(buffer, target_buffer_->data() + offset_, to_copy);
        offset_ += to_copy;
      }
      return size > 0 ? to_copy / size : 0;
    }

    size_t Write(const void* buffer, size_t size, size_t count) override {
      ++handler_->write_calls_;
      if (handler_->fail_write_on_call_ > 0 &&
          handler_->write_calls_ == handler_->fail_write_on_call_) {
        return 0;
      }
      const size_t total = size * count;
      target_buffer_->append(static_cast<const char*>(buffer), total);
      offset_ += total;
      return count;
    }

    void ClearErr() override {}
    int Eof() override { return offset_ >= target_buffer_->size() ? 1 : 0; }
    int Error() override { return 0; }

    int Close() override { return handler_->fail_close_ ? -1 : 0; }

   private:
    ControllableVsiHandler* handler_;
    bool is_read_;
    std::string* target_buffer_;
    size_t offset_ = 0;
  };

  VSIVirtualHandleUniquePtr Open(const char* filename, const char* access,
                                 bool /*bSetError*/,
                                 CSLConstList /*papszOptions*/) override {
    if (fail_open_) {
      return nullptr;
    }
    const bool is_read = std::strchr(access, 'r') != nullptr &&
                         std::strchr(access, '+') == nullptr;
    if (is_read) {
      if (!has_file_ || filename == nullptr || main_path_ != filename) {
        errno = ENOENT;
        return nullptr;
      }
      return VSIVirtualHandleUniquePtr(new Handle(this, true, &buffer_));
    }
    if (filename == nullptr ||
        (filename != main_path_ && filename != tmp_path_)) {
      errno = ENOENT;
      return nullptr;
    }
    active_write_path_ = filename;
    buffer_.clear();
    return VSIVirtualHandleUniquePtr(new Handle(this, false, &buffer_));
  }

  int Stat(const char* filename, VSIStatBufL* stat_buf,
           int /*flags*/) override {
    if (filename == nullptr ||
        !((has_file_ && filename == main_path_) ||
          (!active_write_path_.empty() && filename == active_write_path_))) {
      errno = ENOENT;
      return -1;
    }
    std::memset(stat_buf, 0, sizeof(*stat_buf));
    stat_buf->st_mode = S_IFREG;
    stat_buf->st_size = buffer_.size();
    return 0;
  }

  int Unlink(const char* filename) override {
    if (filename != nullptr && filename == active_write_path_) {
      active_write_path_.clear();
      buffer_.clear();
      return 0;
    }
    if (has_file_ && filename != nullptr && filename == main_path_) {
      has_file_ = false;
      buffer_.clear();
      return 0;
    }
    errno = ENOENT;
    return -1;
  }

  int Rename(const char* oldpath, const char* newpath,
             GDALProgressFunc /*progress_func*/,
             void* /*progress_data*/) override {
    if (oldpath != nullptr && newpath != nullptr &&
        oldpath == active_write_path_ && newpath == main_path_) {
      active_write_path_.clear();
      has_file_ = true;
      return 0;
    }
    errno = ENOENT;
    return -1;
  }

  void ConfigureForRead(std::string main_path, std::string data) {
    main_path_ = std::move(main_path);
    tmp_path_ = std::format("{}.tmp", main_path_);
    active_write_path_.clear();
    has_file_ = true;
    buffer_ = std::move(data);
  }

  void ConfigureForWrite(std::string main_path) {
    main_path_ = std::move(main_path);
    tmp_path_ = std::format("{}.tmp", main_path_);
    active_write_path_.clear();
    has_file_ = false;
    buffer_.clear();
  }

  void set_fail_open(bool fail_open) { fail_open_ = fail_open; }
  void set_fail_read_on_call(int call_index) {
    fail_read_on_call_ = call_index;
  }
  void set_short_read_bytes(size_t bytes) { short_read_bytes_ = bytes; }
  void set_fail_write_on_call(int call_index) {
    fail_write_on_call_ = call_index;
  }
  void set_fail_close(bool fail_close) { fail_close_ = fail_close; }

 private:
  std::string main_path_;
  std::string tmp_path_;
  std::string active_write_path_;
  bool has_file_ = false;
  std::string buffer_;
  bool fail_open_ = false;
  int write_calls_ = 0;
  int fail_write_on_call_ = 0;
  int read_calls_ = 0;
  int fail_read_on_call_ = 0;
  size_t short_read_bytes_ = 0;
  bool fail_close_ = false;
};

int AbortProgressCallback(double /*complete*/, const char* /*message*/,
                          void* /*progress_arg*/) {
  return FALSE;
}

std::vector<std::tuple<std::string, RawPngFuzzOptions>> BuildRawPngSeeds() {
  return {
      // 1. Minimal 8-bit Gray PNG.
      {
          BuildStructuredPng({
              .ihdr = {.width = 2, .height = 2, .color_type = 0},
              .pixels = {.pixel_seed = {10, 20, 30, 40}},
          }),
          {},
      },
      // 2. 8-bit RGB with tRNS, bKGD, tEXt, and .pgw worldfile.
      {
          BuildStructuredPng({
              .ihdr = {.width = 4, .height = 2, .color_type = 2},
              .pixels = {.row_filters = {0, 1}},
              .palette = {.include_trns = true,
                          .include_bkgd = true,
                          .bkgd_values = {1, 2, 3}},
              .text_chunks = {.include_text = true,
                              .text_key = "Key=With:Space ",
                              .text_value = "MetadataValue"},
          }),
          {
              .worldfile_bytes = "2.0\n0.0\n0.0\n-2.0\n100.0\n200.0\n",
              .use_pgw_extension = true,
              .use_physical_filename = true,
              .subdataset_name = "sub1",
          },
      },
      // 3. 8-bit Palette with single alpha=0 entry, bKGD, and .wld worldfile.
      {
          BuildStructuredPng({
              .ihdr = {.width = 2, .height = 2, .color_type = 3},
              .palette = {.include_plte = true,
                          .palette_count = 4,
                          .include_trns = true,
                          .trns_alpha_zero_count = 1,
                          .include_bkgd = true,
                          .bkgd_values = {2, 0, 0}},
          }),
          {
              .worldfile_bytes = "1.0\n0.0\n0.0\n-1.0\n10.0\n20.0\n",
              .pam_enabled = true,
          },
      },
      // 4. 16-bit RGB with little-endian open option.
      {
          BuildStructuredPng({
              .ihdr =
                  {.width = 2, .height = 2, .bit_depth = 16, .color_type = 2},
          }),
          {.byte_order_little_endian = true, .read_mode = 1},
      },
      // 5. 2-bit Gray with XMP iTXt, zTXt, and iCCP.
      {
          BuildStructuredPng({
              .ihdr =
                  {.width = 4, .height = 2, .bit_depth = 2, .color_type = 0},
              .color_profile = {.include_iccp = true},
              .text_chunks = {.include_ztxt = true, .include_xmp_itxt = true},
          }),
          {},
      },
      // 6. Interlaced 2x2 Gray with backward read / FlushCache mode.
      {
          BuildStructuredPng({
              .ihdr =
                  {.width = 2, .height = 2, .color_type = 0, .interlace = 1},
          }),
          {.whole_image_optim = false, .single_block = false, .read_mode = 2},
      },
      // 7. Palette IHDR missing PLTE and IDAT (rejected during png_read_info).
      {
          BuildStructuredPng({
              .ihdr = {.width = 1, .height = 1, .color_type = 3},
              .pixels = {.idat_mode = 4},
              .palette = {.include_plte = false},
          }),
          {},
      },
      // 8. Truncated PNG with oversized >100 MiB IDAT header to hit OOM guard.
      {
          [] {
            std::string png = BuildStructuredPng({
                .ihdr = {.width = 2, .height = 2, .color_type = 0},
            });
            if (png.size() >= 12) {
              png.resize(png.size() - 12);
              png.append("\x0C\x80\x00\x00IDAT", 8);
            }
            return png;
          }(),
          {},
      },
  };
}

std::vector<std::tuple<StructuredPngSpec>> BuildStructuredPngSeeds() {
  return {
      // 1. 3-band RGB width >= 2 covering filters 0..4 (SSE2 sub3/avg3/paeth3).
      {StructuredPngSpec{
          .ihdr = {.width = 5, .height = 5, .color_type = 2},
          .pixels = {.row_filters = {0, 1, 2, 3, 4},
                     .pixel_seed = {10, 20, 30, 5, 250, 7, 13}},
          .decode = {.read_layout_mode = 0},
      }},
      // 2. 4-band RGBA width >= 2 covering filters 0..4 (SSE2
      // sub4/avg4/paeth4).
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 5, .color_type = 6},
          .pixels = {.row_filters = {0, 1, 2, 3, 4},
                     .pixel_seed = {100, 150, 200, 255, 3, 9, 27}},
          .decode = {.read_layout_mode = 1},
      }},
      // 3. 1-band Gray width=36 (>32 SSE2 Up, Paeth on row 0, and strided).
      {StructuredPngSpec{
          .ihdr = {.width = 36, .height = 5, .color_type = 0},
          .pixels = {.row_filters = {4, 2, 3, 4, 1},
                     .pixel_seed = {10, 100, 2, 255, 1, 40}},
          .decode = {.read_layout_mode = 3},
      }},
      // 4. 2-band Gray+Alpha width=4 (apabyBuffers + nBlockYSize > 1 +
      // CopyWords).
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 4, .color_type = 4},
          .pixels = {.row_filters = {4, 1, 3, 2}},
          .decode = {.read_layout_mode = 6},
      }},
      // 5. Split multi-IDAT where 1st IDAT <= W*H*C and 2nd overflows vector.
      {StructuredPngSpec{
          .ihdr = {.width = 8, .height = 4, .color_type = 2},
          .pixels = {.row_filters = {0, 1, 2, 3}, .idat_mode = 1},
          .decode = {.read_layout_mode = 1},
      }},
      // 6. Tiny 1x1 Gray multi-IDAT with tight buffer (pSingleBuffer overflow).
      {StructuredPngSpec{
          .ihdr = {.width = 1, .height = 1, .color_type = 0},
          .pixels = {.row_filters = {4}, .idat_mode = 1},
          .decode = {.read_layout_mode = 0},
      }},
      // 7. Width=1 RGB filter tail-only edge (rowbytes == 3 < 4 in SSE2
      // filters).
      {StructuredPngSpec{
          .ihdr = {.width = 1, .height = 3, .color_type = 2},
          .pixels = {.row_filters = {1, 3, 4}, .pixel_seed = {11, 22, 33}},
          .decode = {.read_layout_mode = 0},
      }},
      // 8. Corrupt IDAT on 8-bit non-interlaced PNG with whole-image optim.
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 4, .color_type = 2},
          .pixels = {.idat_mode = 3},
          .decode = {.read_layout_mode = 0},
      }},
      // 9. 3-band RGB with GDALCopyWords strided layout in LoadWholeImage.
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 4, .color_type = 2},
          .pixels = {.row_filters = {0, 1, 2, 3}},
          .decode = {.read_layout_mode = 2},
      }},
      // 10. 3-band RGB with tight band IRasterIO + ReadBlock cache warm-up.
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 4, .color_type = 2},
          .pixels = {.row_filters = {0, 1, 2, 3}},
          .decode = {.read_layout_mode = 6},
      }},
      // 11. 3-band RGB with scanline generic strided layout.
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 4, .color_type = 2},
          .pixels = {.row_filters = {0, 1, 2, 3}},
          .decode = {.whole_image_optim = false,
                     .single_block = false,
                     .read_layout_mode = 3},
      }},
      // 12. 3-band RGB corrupt IDAT in scanline band-sequential path.
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 4, .color_type = 2},
          .pixels = {.idat_mode = 3},
          .decode = {.whole_image_optim = false,
                     .single_block = false,
                     .read_layout_mode = 1},
      }},
      // 13. Invalid filter type 5 error path.
      {StructuredPngSpec{
          .ihdr = {.width = 3, .height = 2, .color_type = 0},
          .pixels = {.row_filters = {0, 5}},
      }},
      // 14. Interlaced 16-bit RGBA with FlushCache + Restart.
      {StructuredPngSpec{
          .ihdr = {.width = 4,
                   .height = 4,
                   .bit_depth = 16,
                   .color_type = 6,
                   .interlace = 1},
          .decode = {.byte_order_little_endian = true,
                     .whole_image_optim = false,
                     .single_block = false,
                     .read_layout_mode = 8},
      }},
      // 15. Palette with multi-alpha tRNS, bKGD, sRGB, XMP, and nullptr
      // bandmap.
      {StructuredPngSpec{
          .ihdr = {.width = 3, .height = 3, .color_type = 3},
          .palette = {.include_plte = true,
                      .palette_count = 4,
                      .include_trns = true,
                      .trns_alpha_zero_count = 2,
                      .include_bkgd = true},
          .color_profile = {.include_srgb = true},
          .text_chunks = {.include_xmp_itxt = true,
                          .include_non_xmp_itxt = true},
          .decode = {.read_layout_mode = 4},
      }},
      // 16. 3-band RGB with scanline pixel-interleaved strided layout.
      {StructuredPngSpec{
          .ihdr = {.width = 4, .height = 4, .color_type = 2},
          .pixels = {.row_filters = {0, 1, 2, 3}},
          .decode = {.whole_image_optim = false,
                     .single_block = false,
                     .read_layout_mode = 10},
      }},
  };
}

std::vector<std::tuple<CreateCopySpec>> BuildCreateCopySeeds() {
  return {
      // 1. 8-bit Gray with nodata, bKGD, worldfile, and text metadata.
      {CreateCopySpec{
          .image = {.width = 4, .height = 4, .bands = 1},
          .worldfile = {.write_worldfile = true},
          .options = {.nodata_mode = 1,
                      .nodata_values = {42.0, 0.0, 0.0},
                      .background_mode = 1,
                      .background_rgb = {123, 0, 0},
                      .write_metadata_as_text = true,
                      .predefined_text_value = "Sample Title",
                      .custom_text_key = "Custom Key",
                      .custom_text_value = "Caf\xC3\xA9"},
      }},
      // 2. 1-band Palette with NBITS=2 clamping, single alpha=0 nodata, ICC.
      {CreateCopySpec{
          .image = {.width = 4,
                    .height = 2,
                    .bands = 1,
                    .has_palette = true,
                    .palette_entries = {{255, 0, 0, 255},
                                        {0, 255, 0, 0},
                                        {0, 0, 255, 255},
                                        {255, 255, 0, 255},
                                        {10, 20, 30, 255}}},
          .color_profile = {.color_profile_mode = 2},
          .options = {.option_nbits = 2},
      }},
      // 3. 16-bit RGB with per-band nodata, gAMA+cHRM, and ZLEVEL=1.
      {CreateCopySpec{
          .image =
              {.width = 3, .height = 2, .bands = 3, .data_type = GDT_UInt16},
          .color_profile = {.color_profile_mode = 4},
          .options = {.zlevel = 1,
                      .nodata_mode = 1,
                      .nodata_values = {100.0, 200.0, 300.0}},
      }},
      // 4. 4-band RGBA with sRGB and @CREATE_ONLY_VISIBLE_AT_CLOSE_TIME=YES.
      {CreateCopySpec{
          .image = {.width = 2, .height = 2, .bands = 4},
          .color_profile = {.color_profile_mode = 1},
          .options = {.create_only_visible_at_close_time = true},
      }},
      // 5. GDAL_OPEN_AFTER_COPY=NO returning fake dataset.
      {CreateCopySpec{
          .image = {.width = 2, .height = 2, .bands = 1},
          .options = {.open_after_copy = false},
      }},
      // 6. 8-bit RGB with in-range NODATA_VALUES and BACKGROUND_COLOR.
      {CreateCopySpec{
          .image = {.width = 3, .height = 2, .bands = 3},
          .options = {.nodata_mode = 2,
                      .nodata_values = {1.0, 2.0, 3.0},
                      .background_mode = 1,
                      .background_rgb = {4, 5, 6}},
      }},
  };
}

std::vector<std::tuple<VsiErrorInjectionSpec>> BuildVsiErrorSeeds() {
  std::vector<std::tuple<VsiErrorInjectionSpec>> seeds;
  for (uint8_t operation = 0; operation <= 5; ++operation) {
    seeds.emplace_back(VsiErrorInjectionSpec{
        .fault = {.operation = operation,
                  .fail_read_on_call = (operation <= 3) ? 3 : 0,
                  .fail_write_on_call = (operation == 5) ? 1 : 0,
                  .fail_close = (operation == 4 || operation == 5)},
        .target = {.image_width = 4,
                   .image_height = 4,
                   .bands = (operation == 1 || operation == 2) ? 3 : 1,
                   .interlaced = (operation == 3)},
    });
  }
  // Reach GDAL_PNG_WHOLE_IMAGE_OPTIM toggled off after OpenStage2 succeeds.
  seeds.emplace_back(VsiErrorInjectionSpec{
      .fault = {.operation = 2, .fail_read_on_call = 0},
      .target = {.image_width = 4, .image_height = 4, .bands = 3},
  });
  return seeds;
}

TEST(PngDatasetFuzzTest, OpenRejectsUpdateAccess) {
  WithQuietHandler quiet;
  CPLErrorReset();
  const std::string vsi_directory = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_directory] {
    VSIRmdirRecursive(vsi_directory.c_str());
    CPLErrorReset();
  };
  const std::string png_path = std::format("{}/update.png", vsi_directory);
  const std::string png_bytes = BuildStructuredPng({
      .ihdr = {.width = 2, .height = 2, .color_type = 0},
  });
  ASSERT_TRUE(WriteVsiMemFile(png_path, png_bytes));
  GDALOpenInfo open_info(png_path.c_str(), GDAL_OF_UPDATE, nullptr);
  GDALDatasetUniquePtr dataset(PNGDataset::Open(&open_info));
  EXPECT_EQ(nullptr, dataset.get());
}

// Exercises PNGDriverIdentify, PNGDataset::Open, worldfile/metadata/band
// accessors, and bounded RasterIO/IReadBlock on arbitrary untrusted PNG bytes.
void OpenRawPngDoesNotCrash(std::string_view raw_png_bytes,
                            const RawPngFuzzOptions& options) {
  WithQuietHandler quiet;
  CPLErrorReset();
  const std::string vsi_directory = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_directory] {
    VSIRmdirRecursive(vsi_directory.c_str());
    CPLErrorReset();
  };

  const std::string png_path = std::format("{}/raw_input.png", vsi_directory);
  ASSERT_TRUE(WriteVsiMemFile(png_path, raw_png_bytes));

  if (options.worldfile_bytes.has_value()) {
    const std::string worldfile_path =
        options.use_pgw_extension
            ? std::format("{}/raw_input.pgw", vsi_directory)
            : std::format("{}/raw_input.wld", vsi_directory);
    ASSERT_TRUE(WriteVsiMemFile(worldfile_path, *options.worldfile_bytes));
  }

  const bool mid_sized_unbacked_idat =
      HasMidSizedUnbackedIdatChunk(raw_png_bytes);
  const std::string effective_whole_image =
      (options.whole_image_optim && !mid_sized_unbacked_idat) ? "YES" : "NO";
  CPLConfigOptionSetter whole_image_setter(
      "GDAL_PNG_WHOLE_IMAGE_OPTIM", effective_whole_image.c_str(), false);
  CPLConfigOptionSetter single_block_setter(
      "GDAL_PNG_SINGLE_BLOCK", options.single_block ? "YES" : "NO", false);
  CPLConfigOptionSetter pam_setter("GDAL_PAM_ENABLED",
                                   options.pam_enabled ? "YES" : "NO", false);

  CPLStringList open_options;
  if (options.use_physical_filename) {
    open_options.SetNameValue("PHYSICAL_FILENAME", png_path.c_str());
    open_options.SetNameValue("SUBDATASET_NAME",
                              options.subdataset_name.c_str());
  }
  open_options.SetNameValue("BYTE_ORDER_LITTLE_ENDIAN",
                            options.byte_order_little_endian ? "YES" : "NO");

  GDALOpenInfo open_info(png_path.c_str(), GDAL_OF_READONLY, nullptr);
  open_info.papszOpenOptions = open_options.List();

  const bool has_png_signature =
      raw_png_bytes.size() >= kPngSignature.size() &&
      std::memcmp(raw_png_bytes.data(), kPngSignature.data(),
                  kPngSignature.size()) == 0;
  EXPECT_EQ(has_png_signature ? TRUE : FALSE, PNGDriverIdentify(&open_info));

  std::unique_ptr<GDALDataset> dataset(PNGDataset::Open(&open_info));
  if (dataset == nullptr) {
    return;
  }

  const int width = dataset->GetRasterXSize();
  const int height = dataset->GetRasterYSize();
  const int bands = dataset->GetRasterCount();
  EXPECT_GT(width, 0);
  EXPECT_GT(height, 0);
  EXPECT_GE(bands, 1);
  EXPECT_LE(bands, 4);

  ExerciseMetadataAndBandAccessors(dataset.get());

  if (width <= 0 || height <= 0 || bands <= 0 || bands > 4 ||
      width > kMaxRawReadDimension || height > kMaxRawReadDimension ||
      static_cast<int64_t>(width) * height * bands > kMaxRawReadPixels) {
    return;
  }

  GDALRasterBand* first_band = dataset->GetRasterBand(1);
  ASSERT_NE(nullptr, first_band);
  const GDALDataType data_type = first_band->GetRasterDataType();
  const int word_size = GDALGetDataTypeSizeBytes(data_type);

  const uint8_t read_mode = options.read_mode % 3;
  if (read_mode == 0) {
    std::vector<uint8_t> pixel_buffer(
        static_cast<size_t>(width) * height * bands * word_size, 0);
    (void)dataset->RasterIO(
        GF_Read, 0, 0, width, height, pixel_buffer.data(), width, height,
        data_type, bands, nullptr, static_cast<GSpacing>(bands) * word_size,
        static_cast<GSpacing>(width) * bands * word_size, word_size, nullptr);
  } else if (read_mode == 1) {
    int block_x_size = 0;
    int block_y_size = 0;
    first_band->GetBlockSize(&block_x_size, &block_y_size);
    if (block_x_size > 0 && block_y_size > 0 &&
        static_cast<int64_t>(block_x_size) * block_y_size <=
            kMaxRawReadPixels) {
      std::vector<uint8_t> block_buffer(
          static_cast<size_t>(block_x_size) * block_y_size * word_size, 0);
      (void)first_band->ReadBlock(0, 0, block_buffer.data());
    }
  } else {
    std::vector<uint8_t> band_buffer(
        static_cast<size_t>(width) * height * word_size, 0);
    (void)first_band->RasterIO(GF_Read, 0, 0, width, height, band_buffer.data(),
                               width, height, data_type, word_size,
                               static_cast<GSpacing>(width) * word_size,
                               nullptr);
    (void)dataset->FlushCache(false);
    int block_x_size = 0;
    int block_y_size = 0;
    first_band->GetBlockSize(&block_x_size, &block_y_size);
    if (block_x_size > 0 && block_y_size == 1 && height > 1 &&
        block_x_size <= kMaxRawReadDimension) {
      std::vector<uint8_t> row_buffer(
          static_cast<size_t>(block_x_size) * word_size, 0);
      (void)first_band->ReadBlock(0, height - 1, row_buffer.data());
      (void)first_band->ReadBlock(0, 0, row_buffer.data());
    }
  }

  (void)dataset->Close();
}

Domain<RawPngFuzzOptions> RawPngFuzzOptionsDomain() {
  return StructOf<RawPngFuzzOptions>(
      OptionalOf(String().WithMaxSize(256)), Arbitrary<bool>(),
      Arbitrary<bool>(), String().WithMaxSize(64), Arbitrary<bool>(),
      Arbitrary<bool>(), Arbitrary<bool>(), Arbitrary<bool>(),
      InRange<uint8_t>(0, 2));
}

FUZZ_TEST(PngDatasetFuzzTest, OpenRawPngDoesNotCrash)
    .WithDomains(String(), RawPngFuzzOptionsDomain())
    .WithSeeds(BuildRawPngSeeds);

bool ExpectedStructuredOpenSuccess(const StructuredPngSpec& spec) {
  const bool valid_ihdr =
      spec.ihdr.width >= 1 && spec.ihdr.height >= 1 &&
      spec.ihdr.compression_method == 0 && spec.ihdr.filter_method == 0 &&
      spec.ihdr.interlace <= 1 &&
      IsValidPngColorTypeAndBitDepth(spec.ihdr.color_type, spec.ihdr.bit_depth);
  if (!valid_ihdr || spec.pixels.idat_mode == 4) {
    return false;
  }
  if (spec.ihdr.color_type == 3) {
    return spec.palette.include_plte && spec.palette.palette_count >= 1;
  }
  // Gray/Gray+Alpha treat PLTE as an ignored benign chunk, whereas RGB/RGBA
  // invoke png_set_PLTE(), which errors on 0-entry PLTE chunks.
  const bool is_grayscale =
      spec.ihdr.color_type == 0 || spec.ihdr.color_type == 4;
  return is_grayscale || !spec.palette.include_plte ||
         spec.palette.palette_count >= 1;
}

bool IsValid8BitNonInterlacedSpec(const StructuredPngSpec& spec) {
  // Libpng 1.6.58 treats malformed tRNS, bKGD, and iCCP chunks as benign read
  // warnings, so those images still open and decode consistently.
  return ExpectedStructuredOpenSuccess(spec) && spec.ihdr.bit_depth == 8 &&
         spec.ihdr.interlace == 0 && spec.pixels.idat_mode <= 2;
}

void VerifyStridedByteLayout(std::span<const uint8_t> actual,
                             std::span<const uint8_t> expected, int width,
                             int height, int bands, GSpacing pixel_space,
                             GSpacing line_space, GSpacing band_space) {
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      for (int band = 0; band < bands; ++band) {
        const size_t actual_index = static_cast<size_t>(
            y * line_space + x * pixel_space + band * band_space);
        const size_t expected_index =
            (static_cast<size_t>(y) * width + x) * bands + band;
        ASSERT_LT(actual_index, actual.size());
        ASSERT_LT(expected_index, expected.size());
        EXPECT_EQ(expected[expected_index], actual[actual_index]);
      }
    }
  }
}

void VerifySingleBandLayout(std::span<const uint8_t> actual,
                            std::span<const uint8_t> expected, int rows,
                            int width, int total_bands, int band_index,
                            GSpacing pixel_space, GSpacing line_space) {
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < width; ++x) {
      const size_t actual_index =
          static_cast<size_t>(y * line_space + x * pixel_space);
      const size_t expected_index =
          (static_cast<size_t>(y) * width + x) * total_bands + band_index;
      ASSERT_LT(actual_index, actual.size());
      ASSERT_LT(expected_index, expected.size());
      EXPECT_EQ(expected[expected_index], actual[actual_index]);
    }
  }
}

void ExerciseAndVerifyStructuredLayout(
    GDALDataset* dataset, const StructuredPngSpec& spec,
    const std::optional<std::vector<uint8_t>>& expected_pixels) {
  const int width = dataset->GetRasterXSize();
  const int height = dataset->GetRasterYSize();
  const int bands = dataset->GetRasterCount();
  ASSERT_GT(width, 0);
  ASSERT_GT(height, 0);
  ASSERT_GE(bands, 1);
  ASSERT_LE(bands, 4);

  GDALRasterBand* first_band = dataset->GetRasterBand(1);
  ASSERT_NE(nullptr, first_band);
  const GDALDataType data_type = first_band->GetRasterDataType();
  const int word_size = GDALGetDataTypeSizeBytes(data_type);
  const bool verify_values = expected_pixels.has_value();
  std::array<int, 4> band_map = {1, 2, 3, 4};

  switch (spec.decode.read_layout_mode % 11) {
    case 0: {
      // Tight pixel-interleaved dataset read.
      const GSpacing pixel_space = static_cast<GSpacing>(bands) * word_size;
      const GSpacing line_space = static_cast<GSpacing>(width) * pixel_space;
      const GSpacing band_space = word_size;
      std::vector<uint8_t> buffer(static_cast<size_t>(height) * line_space, 0);
      const CPLErr read_error = dataset->RasterIO(
          GF_Read, 0, 0, width, height, buffer.data(), width, height, data_type,
          bands, band_map.data(), pixel_space, line_space, band_space, nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, read_error);
        ASSERT_NO_FATAL_FAILURE(VerifyStridedByteLayout(
            buffer, *expected_pixels, width, height, bands, pixel_space,
            line_space, band_space));
      }
      break;
    }
    case 1: {
      // Tight band-sequential (deinterleave) dataset read.
      const GSpacing pixel_space = word_size;
      const GSpacing line_space = static_cast<GSpacing>(width) * word_size;
      const GSpacing plane_bytes = static_cast<GSpacing>(height) * line_space;
      std::vector<uint8_t> buffer(static_cast<size_t>(plane_bytes) * bands, 0);
      const CPLErr read_error =
          dataset->RasterIO(GF_Read, 0, 0, width, height, buffer.data(), width,
                            height, data_type, bands, band_map.data(),
                            pixel_space, line_space, plane_bytes, nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, read_error);
        ASSERT_NO_FATAL_FAILURE(VerifyStridedByteLayout(
            buffer, *expected_pixels, width, height, bands, pixel_space,
            line_space, plane_bytes));
      }
      break;
    }
    case 2: {
      // GDALCopyWords path: nPixelSpace <= nBands && nBandSpace > nBands.
      const int pixel_space = std::max(1, bands);
      const GSpacing line_space =
          static_cast<GSpacing>(width) * pixel_space + 1;
      const GSpacing band_space = static_cast<GSpacing>(height) * line_space +
                                  static_cast<GSpacing>(bands) + 1;
      std::vector<uint8_t> buffer(
          static_cast<size_t>(band_space) * bands * word_size, 0);
      const CPLErr read_error = dataset->RasterIO(
          GF_Read, 0, 0, width, height, buffer.data(), width, height, GDT_Byte,
          bands, band_map.data(), pixel_space, line_space, band_space, nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, read_error);
        ASSERT_NO_FATAL_FAILURE(VerifyStridedByteLayout(
            buffer, *expected_pixels, width, height, bands, pixel_space,
            line_space, band_space));
      }
      break;
    }
    case 3: {
      // Generic strided dataset read (nBandSpace > 1 ensures scanline path
      // skips the nBandSpace == 1 pixel-interleaved loop).
      const GSpacing band_space = static_cast<GSpacing>(word_size) + 1;
      const GSpacing pixel_space =
          std::max<GSpacing>(bands + 2, static_cast<GSpacing>(bands) * 2) *
          word_size;
      const GSpacing line_space =
          static_cast<GSpacing>(width) * pixel_space + 4;
      std::vector<uint8_t> buffer(static_cast<size_t>(height) * line_space + 16,
                                  0);
      const CPLErr read_error = dataset->RasterIO(
          GF_Read, 0, 0, width, height, buffer.data(), width, height, data_type,
          bands, band_map.data(), pixel_space, line_space, band_space, nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, read_error);
        ASSERT_NO_FATAL_FAILURE(VerifyStridedByteLayout(
            buffer, *expected_pixels, width, height, bands, pixel_space,
            line_space, band_space));
      }
      break;
    }
    case 4: {
      // Direct IRasterIO with panBandMap == nullptr must return CE_Failure.
      std::vector<uint8_t> buffer(
          static_cast<size_t>(width) * height * bands * word_size, 0);
      EXPECT_EQ(CE_Failure,
                cpl::down_cast<PNGDataset*>(dataset)->IRasterIO(
                    GF_Read, 0, 0, width, height, buffer.data(), width, height,
                    data_type, bands, nullptr,
                    static_cast<GSpacing>(bands) * word_size,
                    static_cast<GSpacing>(width) * bands * word_size, word_size,
                    nullptr));
      break;
    }
    case 5: {
      // Sub-window, upsampled, and type-converted read via GDALPamDataset.
      const int dst_width = std::min(width * 2, 128);
      const int dst_height = std::min(height * 2, 48);
      std::vector<float> buffer(
          static_cast<size_t>(dst_width) * dst_height * bands, 0.0F);
      const CPLErr read_error = dataset->RasterIO(
          GF_Read, 0, 0, std::max(1, width / 2), std::max(1, height / 2),
          buffer.data(), dst_width, dst_height, GDT_Float32, bands,
          band_map.data(), static_cast<GSpacing>(bands) * sizeof(float),
          static_cast<GSpacing>(dst_width) * bands * sizeof(float),
          sizeof(float), nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, read_error);
        for (int band = 0; band < bands; ++band) {
          EXPECT_FLOAT_EQ(static_cast<float>((*expected_pixels)[band]),
                          buffer[band]);
        }
        for (float sample : buffer) {
          EXPECT_TRUE(std::isfinite(sample));
          EXPECT_GE(sample, 0.0F);
          EXPECT_LE(sample, 255.0F);
        }
      }
      break;
    }
    case 6: {
      // Band IRasterIO tight read + block-cache warm-up via GetLockedBlockRef()
      // + second read into distinct buffer to hit bBlockAlreadyLoaded.
      std::vector<uint8_t> first_buffer(
          static_cast<size_t>(width) * height * word_size, 0);
      std::vector<uint8_t> second_buffer(
          static_cast<size_t>(width) * height * word_size, 0);
      const CPLErr first_error = first_band->RasterIO(
          GF_Read, 0, 0, width, height, first_buffer.data(), width, height,
          data_type, word_size, static_cast<GSpacing>(width) * word_size,
          nullptr);
      GDALRasterBlock* cached_block = first_band->GetLockedBlockRef(0, 0);
      if (verify_values) {
        ASSERT_NE(nullptr, cached_block);
      }
      if (cached_block != nullptr) {
        cached_block->DropLock();
      }
      const CPLErr second_error = first_band->RasterIO(
          GF_Read, 0, 0, width, height, second_buffer.data(), width, height,
          data_type, word_size, static_cast<GSpacing>(width) * word_size,
          nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, first_error);
        ASSERT_EQ(CE_None, second_error);
        EXPECT_EQ(first_buffer, second_buffer);
        ASSERT_NO_FATAL_FAILURE(VerifySingleBandLayout(
            first_buffer, *expected_pixels, height, width, bands,
            /*band_index=*/0, /*pixel_space=*/1, /*line_space=*/width));
      }
      break;
    }
    case 7: {
      // Band IRasterIO strided read (exercises bNeedToUseDefaultCase == true).
      const GSpacing pixel_space = static_cast<GSpacing>(word_size) * 2;
      const GSpacing line_space =
          static_cast<GSpacing>(width) * pixel_space + 2;
      std::vector<uint8_t> buffer(static_cast<size_t>(height) * line_space + 4,
                                  0);
      const CPLErr read_error = first_band->RasterIO(
          GF_Read, 0, 0, width, height, buffer.data(), width, height, data_type,
          pixel_space, line_space, nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, read_error);
        ASSERT_NO_FATAL_FAILURE(VerifySingleBandLayout(
            buffer, *expected_pixels, height, width, bands, /*band_index=*/0,
            pixel_space, line_space));
      }
      break;
    }
    case 8: {
      // Block reads with FlushCache(false) and backward block order ->
      // Restart().
      int block_x_size = 0;
      int block_y_size = 0;
      first_band->GetBlockSize(&block_x_size, &block_y_size);
      ASSERT_GT(block_x_size, 0);
      ASSERT_GT(block_y_size, 0);
      std::vector<uint8_t> block_buffer(
          static_cast<size_t>(block_x_size) * block_y_size * word_size, 0);
      const int y_block_count = (height + block_y_size - 1) / block_y_size;
      const CPLErr last_block_error =
          first_band->ReadBlock(0, y_block_count - 1, block_buffer.data());
      (void)dataset->FlushCache(false);
      CPLErr first_block_error =
          first_band->ReadBlock(0, 0, block_buffer.data());
      if (bands > 1) {
        first_band->FlushBlock(0, 0);
        first_block_error = first_band->ReadBlock(0, 0, block_buffer.data());
      }
      if (verify_values) {
        ASSERT_EQ(CE_None, last_block_error);
        ASSERT_EQ(CE_None, first_block_error);
        ASSERT_NO_FATAL_FAILURE(VerifySingleBandLayout(
            block_buffer, *expected_pixels, std::min(height, block_y_size),
            width, bands, /*band_index=*/0, /*pixel_space=*/1,
            /*line_space=*/block_x_size));
      }
      break;
    }
    case 10: {
      // Scanline pixel-interleaved strided read (nBandSpace == 1 &&
      // nPixelSpace != nBandCount).
      const GSpacing band_space = word_size;
      const GSpacing pixel_space = static_cast<GSpacing>(bands + 2) * word_size;
      const GSpacing line_space =
          static_cast<GSpacing>(width) * pixel_space + 4;
      std::vector<uint8_t> buffer(static_cast<size_t>(height) * line_space + 16,
                                  0);
      const CPLErr read_error = dataset->RasterIO(
          GF_Read, 0, 0, width, height, buffer.data(), width, height, data_type,
          bands, band_map.data(), pixel_space, line_space, band_space, nullptr);
      if (verify_values) {
        ASSERT_EQ(CE_None, read_error);
        ASSERT_NO_FATAL_FAILURE(VerifyStridedByteLayout(
            buffer, *expected_pixels, width, height, bands, pixel_space,
            line_space, band_space));
      }
      break;
    }
    default: {
      // Read all bands sequentially through GetRasterBand(b)->ReadBlock().
      int block_x_size = 0;
      int block_y_size = 0;
      first_band->GetBlockSize(&block_x_size, &block_y_size);
      ASSERT_GT(block_x_size, 0);
      ASSERT_GT(block_y_size, 0);
      std::vector<uint8_t> block_buffer(
          static_cast<size_t>(block_x_size) * block_y_size * word_size, 0);
      const int rows_in_block = std::min(height, block_y_size);
      for (int band_index = 1; band_index <= bands; ++band_index) {
        const CPLErr block_error = dataset->GetRasterBand(band_index)
                                       ->ReadBlock(0, 0, block_buffer.data());
        if (verify_values) {
          ASSERT_EQ(CE_None, block_error);
          ASSERT_NO_FATAL_FAILURE(VerifySingleBandLayout(
              block_buffer, *expected_pixels, rows_in_block, width, bands,
              band_index - 1, /*pixel_space=*/1,
              /*line_space=*/block_x_size));
        }
      }
      break;
    }
  }
}

// Exercises structured valid-CRC PNG chunks, differential whole-image vs
// scanline decoding, SSE2/scalar row filters, RasterIO strides, and IReadBlock.
void StructuredChunkPngMatchesScanlineAndHandlesLayouts(
    const StructuredPngSpec& spec) {
  WithQuietHandler quiet;
  CPLErrorReset();
  const std::string vsi_directory = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_directory] {
    VSIRmdirRecursive(vsi_directory.c_str());
    CPLErrorReset();
  };

  const std::string png_bytes = BuildStructuredPng(spec);
  const std::string png_path = std::format("{}/structured.png", vsi_directory);
  ASSERT_TRUE(WriteVsiMemFile(png_path, png_bytes));

  CPLStringList open_options;
  open_options.SetNameValue(
      "BYTE_ORDER_LITTLE_ENDIAN",
      spec.decode.byte_order_little_endian ? "YES" : "NO");

  const bool expect_opens = ExpectedStructuredOpenSuccess(spec);
  const bool has_invalid_filter = HasInvalidRowFilter(spec);
  std::optional<std::vector<uint8_t>> expected_pixels;

  // Differential oracle comparing LoadWholeImage (SSE2/scalar) against libpng
  // scanline decoding on 8-bit non-interlaced images (on --cpu=arm without
  // ENABLE_WHOLE_IMAGE_OPTIMIZATION, this compares scanline vs scanline).
  if (IsValid8BitNonInterlacedSpec(spec)) {
    const int expected_bands = ChannelsForColorType(spec.ihdr.color_type);
    const size_t total_bytes = static_cast<size_t>(spec.ihdr.width) *
                               spec.ihdr.height * expected_bands;

    std::vector<uint8_t> whole_image_pixels(total_bytes, 0xA5);
    CPLErr whole_image_error = CE_Failure;
    {
      CPLConfigOptionSetter optim_yes("GDAL_PNG_WHOLE_IMAGE_OPTIM", "YES",
                                      false);
      CPLConfigOptionSetter block_yes("GDAL_PNG_SINGLE_BLOCK", "YES", false);
      GDALOpenInfo whole_image_open_info(png_path.c_str(), GDAL_OF_READONLY,
                                         nullptr);
      whole_image_open_info.papszOpenOptions = open_options.List();
      std::unique_ptr<GDALDataset> whole_image_dataset(
          PNGDataset::Open(&whole_image_open_info));
      ASSERT_NE(nullptr, whole_image_dataset.get());
      whole_image_error = whole_image_dataset->RasterIO(
          GF_Read, 0, 0, spec.ihdr.width, spec.ihdr.height,
          whole_image_pixels.data(), spec.ihdr.width, spec.ihdr.height,
          GDT_Byte, expected_bands, nullptr, expected_bands,
          static_cast<GSpacing>(spec.ihdr.width) * expected_bands, 1, nullptr);
    }

    std::vector<uint8_t> scanline_pixels(total_bytes, 0x5A);
    CPLErr scanline_error = CE_Failure;
    {
      CPLConfigOptionSetter optim_no("GDAL_PNG_WHOLE_IMAGE_OPTIM", "NO", false);
      CPLConfigOptionSetter block_no("GDAL_PNG_SINGLE_BLOCK", "NO", false);
      GDALOpenInfo scanline_open_info(png_path.c_str(), GDAL_OF_READONLY,
                                      nullptr);
      scanline_open_info.papszOpenOptions = open_options.List();
      std::unique_ptr<GDALDataset> scanline_dataset(
          PNGDataset::Open(&scanline_open_info));
      ASSERT_NE(nullptr, scanline_dataset.get());
      scanline_error = scanline_dataset->RasterIO(
          GF_Read, 0, 0, spec.ihdr.width, spec.ihdr.height,
          scanline_pixels.data(), spec.ihdr.width, spec.ihdr.height, GDT_Byte,
          expected_bands, nullptr, expected_bands,
          static_cast<GSpacing>(spec.ihdr.width) * expected_bands, 1, nullptr);
    }

    if (has_invalid_filter || spec.pixels.idat_mode == 3) {
      EXPECT_EQ(CE_Failure, whole_image_error);
      EXPECT_EQ(CE_Failure, scanline_error);
    } else {
      EXPECT_EQ(CE_None, whole_image_error);
      EXPECT_EQ(CE_None, scanline_error);
      EXPECT_EQ(whole_image_pixels, scanline_pixels);
      expected_pixels = std::move(whole_image_pixels);
    }
  }

  CPLConfigOptionSetter optim_setter(
      "GDAL_PNG_WHOLE_IMAGE_OPTIM",
      spec.decode.whole_image_optim ? "YES" : "NO", false);
  CPLConfigOptionSetter block_setter(
      "GDAL_PNG_SINGLE_BLOCK", spec.decode.single_block ? "YES" : "NO", false);

  GDALOpenInfo open_info(png_path.c_str(), GDAL_OF_READONLY, nullptr);
  open_info.papszOpenOptions = open_options.List();
  std::unique_ptr<GDALDataset> dataset(PNGDataset::Open(&open_info));
  ASSERT_EQ(expect_opens, dataset != nullptr);
  if (!expect_opens) {
    return;
  }

  ExerciseMetadataAndBandAccessors(dataset.get());

  // CollectXMPMetadata() stops at any 0-length chunk (e.g., empty PLTE on
  // Gray).
  const bool has_zero_length_chunk =
      spec.palette.include_plte && spec.palette.palette_count == 0;
  if (!has_zero_length_chunk) {
    EXPECT_EQ(spec.text_chunks.include_xmp_itxt,
              dataset->GetMetadata("xml:XMP") != nullptr);
  }
  if (spec.text_chunks.include_text && !spec.text_chunks.text_key.empty() &&
      spec.text_chunks.text_key.find('\0') == std::string::npos &&
      spec.text_chunks.text_value.find('\0') == std::string::npos) {
    const std::string key_view = spec.text_chunks.text_key.substr(0, 79);
    const std::string normalized_key = NormalizeTextKeyForRead(key_view);
    if (normalized_key != "ZKey_Test" && normalized_key != "OtherTag") {
      const char* stored = dataset->GetMetadataItem(normalized_key.c_str());
      if (stored != nullptr) {
        EXPECT_EQ(std::string_view(spec.text_chunks.text_value),
                  std::string_view(stored));
      }
    }
  }

#ifdef ENABLE_WHOLE_IMAGE_OPTIMIZATION
  (void)cpl::down_cast<PNGDataset*>(dataset.get())->IsCompatibleOfSingleBlock();
#endif

  if (spec.decode.toggle_whole_image_after_open) {
    CPLSetThreadLocalConfigOption("GDAL_PNG_WHOLE_IMAGE_OPTIM",
                                  spec.decode.whole_image_optim ? "NO" : "YES");
  }

  ExerciseAndVerifyStructuredLayout(dataset.get(), spec, expected_pixels);
}

Domain<IhdrSpec> IhdrSpecDomain() {
  return StructOf<IhdrSpec>(
      /*width=*/InRange(0, 64),
      /*height=*/InRange(0, 24),
      /*bit_depth=*/ElementOf<uint8_t>({1, 2, 4, 8, 16, 0, 3, 32}),
      /*color_type=*/ElementOf<uint8_t>({0, 2, 3, 4, 6, 1, 5, 7}),
      /*compression_method=*/ElementOf<uint8_t>({0, 1}),
      /*filter_method=*/ElementOf<uint8_t>({0, 1}),
      /*interlace=*/ElementOf<uint8_t>({0, 1, 2}));
}

Domain<PixelDataSpec> PixelDataSpecDomain() {
  return StructOf<PixelDataSpec>(
      /*row_filters=*/VectorOf(ElementOf<uint8_t>({0, 1, 2, 3, 4, 5, 255}))
          .WithMaxSize(24),
      /*pixel_seed=*/VectorOf(Arbitrary<uint8_t>()).WithMaxSize(512),
      /*idat_mode=*/InRange<uint8_t>(0, 4));
}

Domain<PaletteSpec> PaletteSpecDomain() {
  return StructOf<PaletteSpec>(
      /*include_plte=*/Arbitrary<bool>(),
      /*palette_count=*/InRange<uint16_t>(0, 256),
      /*palette_bytes=*/VectorOf(Arbitrary<uint8_t>()).WithMaxSize(64),
      /*include_trns=*/Arbitrary<bool>(),
      /*trns_alpha_zero_count=*/InRange<uint8_t>(0, 3),
      /*trns_bad_length=*/Arbitrary<bool>(),
      /*trns_values=*/ArrayOf<3>(Arbitrary<uint16_t>()),
      /*include_bkgd=*/Arbitrary<bool>(),
      /*bkgd_values=*/ArrayOf<3>(Arbitrary<uint16_t>()),
      /*bkgd_bad_length=*/Arbitrary<bool>());
}

Domain<ColorProfileChunkSpec> ColorProfileChunkSpecDomain() {
  return StructOf<ColorProfileChunkSpec>(
      /*include_phys=*/Arbitrary<bool>(),
      /*include_srgb=*/Arbitrary<bool>(),
      /*srgb_intent=*/Arbitrary<uint8_t>(),
      /*include_gama=*/Arbitrary<bool>(),
      /*gamma_scaled=*/Arbitrary<uint32_t>(),
      /*include_chrm=*/Arbitrary<bool>(),
      /*chrm_values=*/ArrayOf<8>(Arbitrary<uint32_t>()),
      /*include_iccp=*/Arbitrary<bool>(),
      /*valid_iccp=*/Arbitrary<bool>());
}

Domain<TextAndMiscChunkSpec> TextAndMiscChunkSpecDomain() {
  return StructOf<TextAndMiscChunkSpec>(
      /*include_text=*/Arbitrary<bool>(),
      /*text_key=*/String().WithMaxSize(256),
      /*text_value=*/String().WithMaxSize(1024),
      /*include_ztxt=*/Arbitrary<bool>(),
      /*include_xmp_itxt=*/Arbitrary<bool>(),
      /*include_non_xmp_itxt=*/Arbitrary<bool>(),
      /*include_unknown_chunk=*/Arbitrary<bool>());
}

Domain<ReadDecodeOptionsSpec> ReadDecodeOptionsSpecDomain() {
  return StructOf<ReadDecodeOptionsSpec>(
      /*byte_order_little_endian=*/Arbitrary<bool>(),
      /*whole_image_optim=*/Arbitrary<bool>(),
      /*single_block=*/Arbitrary<bool>(),
      /*toggle_whole_image_after_open=*/Arbitrary<bool>(),
      /*read_layout_mode=*/InRange<uint8_t>(0, 10));
}

Domain<StructuredPngSpec> StructuredPngDomain() {
  return StructOf<StructuredPngSpec>(
      IhdrSpecDomain(), PixelDataSpecDomain(), PaletteSpecDomain(),
      ColorProfileChunkSpecDomain(), TextAndMiscChunkSpecDomain(),
      ReadDecodeOptionsSpecDomain());
}

FUZZ_TEST(PngDatasetFuzzTest,
          StructuredChunkPngMatchesScanlineAndHandlesLayouts)
    .WithDomains(StructuredPngDomain())
    .WithSeeds(BuildStructuredPngSeeds);

int EffectiveCreateCopyNbits(const CreateCopySpec& spec) {
  if (spec.image.data_type == GDT_UInt16) {
    return 16;
  }
  int effective_nbits = 8;
  if (spec.image.bands == 1 && spec.image.source_nbits.has_value() &&
      (*spec.image.source_nbits == 1 || *spec.image.source_nbits == 2 ||
       *spec.image.source_nbits == 4)) {
    effective_nbits = *spec.image.source_nbits;
  }
  if (spec.options.option_nbits.has_value()) {
    const int option_value = *spec.options.option_nbits;
    effective_nbits = (option_value == 1 || option_value == 2 ||
                       option_value == 4 || option_value == 8)
                          ? option_value
                          : 8;
  }
  return effective_nbits;
}

CreateCopyOutcome ComputeExpectedCreateCopyOutcome(const CreateCopySpec& spec) {
  const int effective_nbits = EffectiveCreateCopyNbits(spec);
  const size_t clamped_palette_size =
      (spec.image.bands == 1 && spec.image.has_palette)
          ? std::min<size_t>(spec.image.palette_entries.size(),
                             1U << effective_nbits)
          : 0;

  const bool invalid_band_count = spec.image.bands < 1 || spec.image.bands > 4;
  const bool invalid_strict_type = spec.image.strict &&
                                   spec.image.data_type != GDT_Byte &&
                                   spec.image.data_type != GDT_UInt16;
  const bool invalid_zlevel =
      spec.options.zlevel.has_value() &&
      (*spec.options.zlevel < 0 || *spec.options.zlevel > 9);
  const bool invalid_empty_palette = spec.image.bands == 1 &&
                                     spec.image.has_palette &&
                                     spec.image.palette_entries.empty();
  const bool invalid_palette_16bit = spec.image.bands == 1 &&
                                     spec.image.has_palette &&
                                     spec.image.data_type == GDT_UInt16;
  const bool invalid_multiband_nbits =
      spec.image.bands > 1 && effective_nbits < 8;
  // In libpng 1.6.58 png_set_iCCP() does not validate profile length, so a
  // short (<132 byte) ICC profile fails inside safe_png_write_info() via
  // png_write_iCCP().
  const bool invalid_icc = spec.color_profile.color_profile_mode == 3;
  // With PNG_WRITE_CHECK_FOR_INVALID_INDEX_SUPPORTED enabled and no benign
  // write errors, png_write_end() errors if any packed pixel >= num_palette.
  const bool invalid_palette_index =
      spec.image.bands == 1 && spec.image.has_palette &&
      !invalid_empty_palette && !invalid_palette_16bit &&
      !invalid_strict_type && spec.image.out_of_range_palette_index &&
      clamped_palette_size < (1U << effective_nbits);

  return {
      .expect_failure = invalid_band_count || invalid_strict_type ||
                        invalid_zlevel || spec.options.abort_progress ||
                        invalid_empty_palette || invalid_palette_16bit ||
                        invalid_multiband_nbits || invalid_icc ||
                        invalid_palette_index,
      .effective_nbits = effective_nbits,
      .clamped_palette_size = clamped_palette_size,
  };
}

std::unique_ptr<GDALDataset> BuildCreateCopySource(
    const CreateCopySpec& spec, const CreateCopyOutcome& outcome,
    std::vector<uint8_t>& source_bytes) {
  std::unique_ptr<GDALDataset> source_dataset(
      MEMDataset::Create("", spec.image.width, spec.image.height,
                         spec.image.bands, spec.image.data_type, nullptr));
  if (source_dataset == nullptr) {
    return nullptr;
  }

  const int source_word_size = GDALGetDataTypeSizeBytes(spec.image.data_type);
  const size_t total_pixels = static_cast<size_t>(spec.image.width) *
                              spec.image.height * std::max(1, spec.image.bands);
  source_bytes.assign(total_pixels * source_word_size, 0);

  if (spec.image.bands == 1 && spec.image.has_palette &&
      spec.image.data_type != GDT_UInt16 && outcome.clamped_palette_size > 0) {
    std::vector<uint8_t> palette_indices(total_pixels, 0);
    for (size_t index = 0; index < total_pixels; ++index) {
      const uint8_t pattern_byte =
          spec.image.pixel_pattern.empty()
              ? static_cast<uint8_t>((index * 13 + 7) & 0xFF)
              : spec.image
                    .pixel_pattern[index % spec.image.pixel_pattern.size()];
      palette_indices[index] =
          static_cast<uint8_t>(pattern_byte % outcome.clamped_palette_size);
    }
    if (spec.image.out_of_range_palette_index &&
        outcome.clamped_palette_size < (1U << outcome.effective_nbits)) {
      palette_indices[0] = static_cast<uint8_t>(outcome.clamped_palette_size);
    }
    if (spec.image.data_type == GDT_Byte) {
      source_bytes = palette_indices;
    }
    if (source_dataset->RasterIO(
            GF_Write, 0, 0, spec.image.width, spec.image.height,
            palette_indices.data(), spec.image.width, spec.image.height,
            GDT_Byte, 1, nullptr, 1, spec.image.width, 1, nullptr) != CE_None) {
      return nullptr;
    }
  } else {
    for (size_t index = 0; index < source_bytes.size(); ++index) {
      source_bytes[index] =
          spec.image.pixel_pattern.empty()
              ? static_cast<uint8_t>((index * 13 + 7) & 0xFF)
              : spec.image
                    .pixel_pattern[index % spec.image.pixel_pattern.size()];
    }
    if (spec.image.bands >= 1) {
      if (source_dataset->RasterIO(
              GF_Write, 0, 0, spec.image.width, spec.image.height,
              source_bytes.data(), spec.image.width, spec.image.height,
              spec.image.data_type, spec.image.bands, nullptr,
              static_cast<GSpacing>(spec.image.bands) * source_word_size,
              static_cast<GSpacing>(spec.image.width) * spec.image.bands *
                  source_word_size,
              source_word_size, nullptr) != CE_None) {
        return nullptr;
      }
    }
  }

  GDALColorTable color_table;
  if (spec.image.bands == 1 && spec.image.has_palette) {
    for (size_t index = 0; index < spec.image.palette_entries.size(); ++index) {
      const std::array<uint8_t, 4>& rgba = spec.image.palette_entries[index];
      GDALColorEntry entry = {
          static_cast<short>(rgba[0]),
          static_cast<short>(rgba[1]),
          static_cast<short>(rgba[2]),
          static_cast<short>(rgba[3]),
      };
      color_table.SetColorEntry(static_cast<int>(index), &entry);
    }
    if (GDALRasterBand* band = source_dataset->GetRasterBand(1);
        band != nullptr) {
      band->SetColorTable(&color_table);
    }
  }

  if (spec.image.bands >= 1 && spec.image.source_nbits.has_value()) {
    source_dataset->GetRasterBand(1)->SetMetadataItem(
        "NBITS", std::format("{}", *spec.image.source_nbits).c_str(),
        "IMAGE_STRUCTURE");
  }

  if (spec.options.nodata_mode == 1 && spec.image.bands >= 1) {
    for (int band_index = 1; band_index <= std::min(spec.image.bands, 3);
         ++band_index) {
      source_dataset->GetRasterBand(band_index)
          ->SetNoDataValue(spec.options.nodata_values[band_index - 1]);
    }
  } else if (spec.options.nodata_mode == 2) {
    const std::string nodata_string =
        std::format("{} {} {}", static_cast<int>(spec.options.nodata_values[0]),
                    static_cast<int>(spec.options.nodata_values[1]),
                    static_cast<int>(spec.options.nodata_values[2]));
    source_dataset->SetMetadataItem("NODATA_VALUES", nodata_string.c_str());
  } else if (spec.options.nodata_mode == 3 && spec.image.bands >= 1) {
    source_dataset->GetRasterBand(1)->SetNoDataValue(70000.0);
  }

  if (spec.options.background_mode == 1) {
    if (spec.image.bands <= 2) {
      source_dataset->SetMetadataItem(
          "BACKGROUND_COLOR",
          std::format("{}", spec.options.background_rgb[0]).c_str());
    } else {
      source_dataset->SetMetadataItem(
          "BACKGROUND_COLOR",
          std::format("{},{},{}", spec.options.background_rgb[0],
                      spec.options.background_rgb[1],
                      spec.options.background_rgb[2])
              .c_str());
    }
  } else if (spec.options.background_mode == 2) {
    source_dataset->SetMetadataItem("BACKGROUND_COLOR", "1,2");
  }

  if (spec.worldfile.write_worldfile) {
    GDALGeoTransform geotransform(spec.worldfile.geotransform.origin_x,
                                  spec.worldfile.geotransform.pixel_width,
                                  spec.worldfile.geotransform.rotation_x,
                                  spec.worldfile.geotransform.origin_y,
                                  spec.worldfile.geotransform.rotation_y,
                                  spec.worldfile.geotransform.pixel_height);
    source_dataset->SetGeoTransform(geotransform);
  }

  if (!spec.options.predefined_text_value.empty()) {
    source_dataset->SetMetadataItem("Title",
                                    spec.options.predefined_text_value.c_str());
  }
  const std::string clean_custom_key =
      SanitizeCreateCopyTextKey(spec.options.custom_text_key);
  if (!spec.options.custom_text_value.empty()) {
    source_dataset->SetMetadataItem(clean_custom_key.c_str(),
                                    spec.options.custom_text_value.c_str());
  }
  if (spec.options.include_non_utf8_text) {
    source_dataset->SetMetadataItem("Latin1Key", "\xE9\xE0");
  }
  if (spec.options.include_area_or_point) {
    source_dataset->SetMetadataItem("AREA_OR_POINT", "Area");
  }

  return source_dataset;
}

CPLStringList BuildCreateCopyOptions(const CreateCopySpec& spec) {
  CPLStringList creation_options;
  if (spec.options.option_nbits.has_value()) {
    creation_options.SetNameValue(
        "NBITS", std::format("{}", *spec.options.option_nbits).c_str());
  }
  if (spec.options.zlevel.has_value()) {
    creation_options.SetNameValue(
        "ZLEVEL", std::format("{}", *spec.options.zlevel).c_str());
  }
  if (spec.worldfile.write_worldfile) {
    creation_options.SetNameValue("WORLDFILE", "YES");
  }
  if (spec.options.write_metadata_as_text) {
    creation_options.SetNameValue("WRITE_METADATA_AS_TEXT", "YES");
  }
  if (spec.options.create_only_visible_at_close_time) {
    creation_options.SetNameValue("@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME", "YES");
  }

  if (spec.color_profile.color_profile_mode == 1) {
    creation_options.SetNameValue("SOURCE_ICC_PROFILE_NAME", "sRGB");
  } else if (spec.color_profile.color_profile_mode == 2 ||
             spec.color_profile.color_profile_mode == 3) {
    const bool is_color_image =
        (spec.image.bands >= 3) ||
        (spec.image.bands == 1 && spec.image.has_palette);
    const std::vector<uint8_t> icc_bytes =
        (spec.color_profile.color_profile_mode == 2)
            ? BuildValidIccProfile(is_color_image)
            : std::vector<uint8_t>(32, 0x11);
    std::unique_ptr<char, CplFreeDeleter> base64_icc(
        CPLBase64Encode(static_cast<int>(icc_bytes.size()), icc_bytes.data()));
    if (base64_icc != nullptr) {
      creation_options.SetNameValue("SOURCE_ICC_PROFILE", base64_icc.get());
    }
    creation_options.SetNameValue("SOURCE_ICC_PROFILE_NAME", "FuzzICC");
  } else if (spec.color_profile.color_profile_mode == 4 ||
             spec.color_profile.color_profile_mode == 5) {
    creation_options.SetNameValue(
        "PNG_GAMMA", std::format("{:.9f}", spec.color_profile.gamma).c_str());
    const double third_component =
        (spec.color_profile.color_profile_mode == 4) ? 1.0 : 2.0;
    creation_options.SetNameValue(
        "SOURCE_WHITEPOINT",
        std::format("{:.6f},{:.6f},{:.1f}", spec.color_profile.chrm_coords[0],
                    spec.color_profile.chrm_coords[1], third_component)
            .c_str());
    creation_options.SetNameValue(
        "SOURCE_PRIMARIES_RED",
        std::format("{:.6f},{:.6f},1.0", spec.color_profile.chrm_coords[2],
                    spec.color_profile.chrm_coords[3])
            .c_str());
    creation_options.SetNameValue(
        "SOURCE_PRIMARIES_GREEN",
        std::format("{:.6f},{:.6f},1.0", spec.color_profile.chrm_coords[4],
                    spec.color_profile.chrm_coords[5])
            .c_str());
    creation_options.SetNameValue(
        "SOURCE_PRIMARIES_BLUE",
        std::format("{:.6f},{:.6f},1.0", spec.color_profile.chrm_coords[6],
                    spec.color_profile.chrm_coords[7])
            .c_str());
  }
  return creation_options;
}

void VerifyCreateCopyFakeDataset(GDALDataset* created_dataset) {
  EXPECT_EQ(nullptr, created_dataset->GetMetadata());
  EXPECT_EQ(nullptr, created_dataset->GetMetadataItem("SOURCE_ICC_PROFILE",
                                                      "COLOR_PROFILE"));
  int block_x_size = 0;
  int block_y_size = 0;
  created_dataset->GetRasterBand(1)->GetBlockSize(&block_x_size, &block_y_size);
  if (block_x_size > 0 && block_y_size > 0) {
    std::vector<uint8_t> fake_block(
        static_cast<size_t>(block_x_size) * block_y_size *
            GDALGetDataTypeSizeBytes(
                created_dataset->GetRasterBand(1)->GetRasterDataType()),
        0xFF);
    EXPECT_EQ(CE_None, created_dataset->GetRasterBand(1)->ReadBlock(
                           0, 0, fake_block.data()));
    for (uint8_t byte : fake_block) {
      EXPECT_EQ(0, byte);
    }
  }
}

void VerifyCreateCopyReopen(GDALDataset* source_dataset,
                            const CreateCopySpec& spec,
                            const CreateCopyOutcome& outcome,
                            std::span<const uint8_t> source_bytes,
                            const std::string& vsi_directory,
                            const std::string& output_path) {
  GDALOpenInfo reopen_info(output_path.c_str(), GDAL_OF_READONLY, nullptr);
  std::unique_ptr<GDALDataset> reopened(PNGDataset::Open(&reopen_info));
  ASSERT_NE(nullptr, reopened.get());
  EXPECT_EQ(spec.image.width, reopened->GetRasterXSize());
  EXPECT_EQ(spec.image.height, reopened->GetRasterYSize());
  EXPECT_EQ(spec.image.bands, reopened->GetRasterCount());

  const GDALDataType expected_type =
      (spec.image.data_type == GDT_UInt16) ? GDT_UInt16 : GDT_Byte;
  EXPECT_EQ(expected_type, reopened->GetRasterBand(1)->GetRasterDataType());
  const int source_word_size = GDALGetDataTypeSizeBytes(spec.image.data_type);

  if (outcome.effective_nbits < 8) {
    EXPECT_STREQ(std::format("{}", outcome.effective_nbits).c_str(),
                 reopened->GetRasterBand(1)->GetMetadataItem(
                     "NBITS", "IMAGE_STRUCTURE"));
  }

  // Verify lossless pixel round-trip for native Byte/UInt16 sources.
  if (spec.image.data_type == GDT_Byte || spec.image.data_type == GDT_UInt16) {
    std::vector<uint8_t> reopened_bytes(source_bytes.size(), 0);
    ASSERT_EQ(CE_None,
              reopened->RasterIO(
                  GF_Read, 0, 0, spec.image.width, spec.image.height,
                  reopened_bytes.data(), spec.image.width, spec.image.height,
                  expected_type, spec.image.bands, nullptr,
                  static_cast<GSpacing>(spec.image.bands) * source_word_size,
                  static_cast<GSpacing>(spec.image.width) * spec.image.bands *
                      source_word_size,
                  source_word_size, nullptr));
    if (outcome.effective_nbits == 8 || outcome.effective_nbits == 16) {
      EXPECT_THAT(reopened_bytes,
                  ElementsAreArray(source_bytes.data(), source_bytes.size()));
    } else {
      for (size_t index = 0; index < source_bytes.size(); ++index) {
        uint8_t expected_pixel = source_bytes[index];
        if (outcome.effective_nbits == 1) {
          expected_pixel = (expected_pixel != 0) ? 1 : 0;
        } else if (outcome.effective_nbits == 2) {
          expected_pixel &= 0x03;
        } else if (outcome.effective_nbits == 4) {
          expected_pixel &= 0x0F;
        }
        EXPECT_EQ(expected_pixel, reopened_bytes[index]);
      }
    }
  }

  // Verify palette + nodata/tRNS semantics.
  if (spec.image.bands == 1 && spec.image.has_palette) {
    GDALColorTable* reopened_palette =
        reopened->GetRasterBand(1)->GetColorTable();
    ASSERT_NE(nullptr, reopened_palette);
    EXPECT_EQ(static_cast<int>(outcome.clamped_palette_size),
              reopened_palette->GetColorEntryCount());
    int zero_alpha_index = -1;
    for (size_t i = 0; i < outcome.clamped_palette_size; ++i) {
      uint8_t alpha = spec.image.palette_entries[i][3];
      if (spec.options.nodata_mode == 1 &&
          static_cast<int>(i) ==
              static_cast<int>(spec.options.nodata_values[0])) {
        alpha = 0;
      }
      if (alpha == 0) {
        zero_alpha_index = (zero_alpha_index == -1) ? static_cast<int>(i) : -2;
      }
    }
    int has_nodata = FALSE;
    const double nodata =
        reopened->GetRasterBand(1)->GetNoDataValue(&has_nodata);
    if (zero_alpha_index >= 0) {
      EXPECT_EQ(TRUE, has_nodata);
      EXPECT_DOUBLE_EQ(static_cast<double>(zero_alpha_index), nodata);
    } else {
      EXPECT_EQ(FALSE, has_nodata);
    }
  } else if (spec.image.bands == 1) {
    int has_nodata = FALSE;
    const double nodata =
        reopened->GetRasterBand(1)->GetNoDataValue(&has_nodata);
    const bool in_range = spec.options.nodata_mode == 1 &&
                          spec.options.nodata_values[0] >= 0.0 &&
                          spec.options.nodata_values[0] < 65536.0;
    if (in_range && static_cast<uint16_t>(spec.options.nodata_values[0]) <
                        (1U << outcome.effective_nbits)) {
      EXPECT_EQ(TRUE, has_nodata);
      EXPECT_DOUBLE_EQ(static_cast<double>(static_cast<uint16_t>(
                           spec.options.nodata_values[0])),
                       nodata);
    } else {
      EXPECT_EQ(FALSE, has_nodata);
    }
  } else if (spec.image.bands == 3) {
    const bool valid_per_band = spec.options.nodata_mode == 1 &&
                                spec.options.nodata_values[0] >= 0.0 &&
                                spec.options.nodata_values[0] < 65536.0 &&
                                spec.options.nodata_values[1] >= 0.0 &&
                                spec.options.nodata_values[1] < 65536.0 &&
                                spec.options.nodata_values[2] >= 0.0 &&
                                spec.options.nodata_values[2] < 65536.0;
    std::array<uint16_t, 3> expected_rgb = {0, 0, 0};
    if (spec.options.nodata_mode == 2) {
      for (int i = 0; i < 3; ++i) {
        expected_rgb[i] = static_cast<uint16_t>(
            static_cast<int>(spec.options.nodata_values[i]));
      }
    } else if (valid_per_band) {
      for (int i = 0; i < 3; ++i) {
        expected_rgb[i] = static_cast<uint16_t>(spec.options.nodata_values[i]);
      }
    }
    const bool fits_bit_depth =
        outcome.effective_nbits == 16 ||
        (expected_rgb[0] < 256 && expected_rgb[1] < 256 &&
         expected_rgb[2] < 256);
    if ((spec.options.nodata_mode == 2 || valid_per_band) && fits_bit_depth) {
      EXPECT_NE(nullptr, reopened->GetMetadataItem("NODATA_VALUES"));
      for (int band_index = 1; band_index <= 3; ++band_index) {
        int has_nodata = FALSE;
        const double nodata =
            reopened->GetRasterBand(band_index)->GetNoDataValue(&has_nodata);
        EXPECT_EQ(TRUE, has_nodata);
        EXPECT_DOUBLE_EQ(static_cast<double>(expected_rgb[band_index - 1]),
                         nodata);
      }
    } else {
      EXPECT_EQ(nullptr, reopened->GetMetadataItem("NODATA_VALUES"));
      int has_nodata = FALSE;
      (void)reopened->GetRasterBand(1)->GetNoDataValue(&has_nodata);
      EXPECT_EQ(FALSE, has_nodata);
    }
  }

  // Verify BACKGROUND_COLOR: when WRITE_METADATA_AS_TEXT=YES, CreateCopy also
  // emits BACKGROUND_COLOR as a tEXt chunk regardless of bKGD bounds.
  const char* reopened_background =
      reopened->GetMetadataItem("BACKGROUND_COLOR");
  if (spec.options.background_mode == 1) {
    if (spec.options.write_metadata_as_text) {
      const char* source_background =
          source_dataset->GetMetadataItem("BACKGROUND_COLOR");
      ASSERT_NE(nullptr, source_background);
      EXPECT_STREQ(source_background, reopened_background);
    } else if (spec.image.bands == 1 && spec.image.has_palette) {
      const uint8_t palette_index =
          static_cast<uint8_t>(spec.options.background_rgb[0] & 0xFF);
      if (palette_index < outcome.clamped_palette_size) {
        EXPECT_STREQ(std::format("{}", palette_index).c_str(),
                     reopened_background);
      } else {
        EXPECT_EQ(nullptr, reopened_background);
      }
    } else if (spec.image.bands <= 2) {
      if (outcome.effective_nbits == 16 ||
          spec.options.background_rgb[0] < (1U << outcome.effective_nbits)) {
        EXPECT_STREQ(std::format("{}", spec.options.background_rgb[0]).c_str(),
                     reopened_background);
      } else {
        EXPECT_EQ(nullptr, reopened_background);
      }
    } else if (outcome.effective_nbits == 16 ||
               (spec.options.background_rgb[0] < 256 &&
                spec.options.background_rgb[1] < 256 &&
                spec.options.background_rgb[2] < 256)) {
      EXPECT_STREQ(std::format("{},{},{}", spec.options.background_rgb[0],
                               spec.options.background_rgb[1],
                               spec.options.background_rgb[2])
                       .c_str(),
                   reopened_background);
    } else {
      EXPECT_EQ(nullptr, reopened_background);
    }
  }

  if (spec.options.write_metadata_as_text &&
      !spec.options.predefined_text_value.empty()) {
    const char* source_title = source_dataset->GetMetadataItem("Title");
    if (source_title != nullptr) {
      EXPECT_STREQ(source_title, reopened->GetMetadataItem("Title"));
    }
  }

  // Call GetMetadata("COLOR_PROFILE") before GetMetadataItem() on reopened so
  // PNGDataset::GetMetadata() enters LoadICCProfile() while
  // !bHasReadICCMetadata.
  (void)reopened->GetMetadata("COLOR_PROFILE");
  if (spec.color_profile.color_profile_mode == 1) {
    EXPECT_STREQ("sRGB", reopened->GetMetadataItem("SOURCE_ICC_PROFILE_NAME",
                                                   "COLOR_PROFILE"));
  } else if (spec.color_profile.color_profile_mode == 2) {
    EXPECT_STREQ("FuzzICC", reopened->GetMetadataItem("SOURCE_ICC_PROFILE_NAME",
                                                      "COLOR_PROFILE"));
    EXPECT_NE(nullptr,
              reopened->GetMetadataItem("SOURCE_ICC_PROFILE", "COLOR_PROFILE"));
  } else if (spec.color_profile.color_profile_mode == 4) {
    const char* gamma_text =
        reopened->GetMetadataItem("PNG_GAMMA", "COLOR_PROFILE");
    ASSERT_NE(nullptr, gamma_text);
    EXPECT_NEAR(spec.color_profile.gamma, CPLAtof(gamma_text), 1e-5);
    EXPECT_NE(nullptr, reopened->GetMetadataItem("SOURCE_PRIMARIES_RED",
                                                 "COLOR_PROFILE"));
    EXPECT_NE(nullptr, reopened->GetMetadataItem("SOURCE_PRIMARIES_GREEN",
                                                 "COLOR_PROFILE"));
    EXPECT_NE(nullptr, reopened->GetMetadataItem("SOURCE_PRIMARIES_BLUE",
                                                 "COLOR_PROFILE"));
    EXPECT_NE(nullptr,
              reopened->GetMetadataItem("SOURCE_WHITEPOINT", "COLOR_PROFILE"));
  } else if (spec.color_profile.color_profile_mode == 5) {
    EXPECT_NE(nullptr, reopened->GetMetadataItem("PNG_GAMMA", "COLOR_PROFILE"));
    EXPECT_EQ(nullptr, reopened->GetMetadataItem("SOURCE_PRIMARIES_RED",
                                                 "COLOR_PROFILE"));
  }

  if (spec.worldfile.write_worldfile) {
    const std::string worldfile_path =
        std::format("{}/created.wld", vsi_directory);
    VSIStatBufL stat_buf;
    EXPECT_EQ(0, VSIStatL(worldfile_path.c_str(), &stat_buf));
    GDALGeoTransform reopened_geotransform;
    ASSERT_EQ(CE_None, reopened->GetGeoTransform(reopened_geotransform));
    EXPECT_THAT(
        std::to_array({reopened_geotransform[0], reopened_geotransform[1],
                       reopened_geotransform[2], reopened_geotransform[3],
                       reopened_geotransform[4], reopened_geotransform[5]}),
        ElementsAre(
            DoubleNear(spec.worldfile.geotransform.origin_x, 1e-6),
            DoubleNear(spec.worldfile.geotransform.pixel_width, 1e-6),
            DoubleNear(spec.worldfile.geotransform.rotation_x, 1e-6),
            DoubleNear(spec.worldfile.geotransform.origin_y, 1e-6),
            DoubleNear(spec.worldfile.geotransform.rotation_y, 1e-6),
            DoubleNear(spec.worldfile.geotransform.pixel_height, 1e-6)));
    StringListPtr files(reopened->GetFileList(), CSLDestroy);
    ASSERT_NE(nullptr, files.get());
    EXPECT_THAT(CslToVector(files.get()), Contains(worldfile_path));
  }
}

// Exercises PNGDataset::CreateCopy across color types, bit depths, palettes,
// metadata, color profiles, worldfiles, and verifies round-trip invariants.
void CreateCopyRoundTripsValidImagesAndHandlesOptions(
    const CreateCopySpec& spec) {
  WithQuietHandler quiet;
  CPLErrorReset();
  const std::string vsi_directory = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_directory] {
    VSIRmdirRecursive(vsi_directory.c_str());
    CPLErrorReset();
  };

  GDALDriver* driver = GetRegisteredPngDriver();
  ASSERT_NE(nullptr, driver);

  const CreateCopyOutcome outcome = ComputeExpectedCreateCopyOutcome(spec);
  std::vector<uint8_t> source_bytes;
  std::unique_ptr<GDALDataset> source_dataset =
      BuildCreateCopySource(spec, outcome, source_bytes);
  ASSERT_NE(nullptr, source_dataset.get());

  const CPLStringList creation_options = BuildCreateCopyOptions(spec);
  CPLConfigOptionSetter open_after_copy_setter(
      "GDAL_OPEN_AFTER_COPY", spec.options.open_after_copy ? "YES" : "NO",
      false);

  const std::string output_path = std::format("{}/created.png", vsi_directory);
  GDALProgressFunc progress_callback =
      spec.options.abort_progress ? AbortProgressCallback : GDALDummyProgress;
  GDALDatasetUniquePtr created_dataset(
      driver->CreateCopy(output_path.c_str(), source_dataset.get(),
                         spec.image.strict ? TRUE : FALSE,
                         creation_options.List(), progress_callback, nullptr));

  if (outcome.expect_failure) {
    EXPECT_EQ(nullptr, created_dataset.get());
    return;
  }

  ASSERT_NE(nullptr, created_dataset.get()) << CPLGetLastErrorMsg();
  EXPECT_EQ(spec.image.width, created_dataset->GetRasterXSize());
  EXPECT_EQ(spec.image.height, created_dataset->GetRasterYSize());
  EXPECT_EQ(spec.image.bands, created_dataset->GetRasterCount());

  if (!spec.options.open_after_copy) {
    VerifyCreateCopyFakeDataset(created_dataset.get());
  }

  created_dataset.reset();
  VerifyCreateCopyReopen(source_dataset.get(), spec, outcome, source_bytes,
                         vsi_directory, output_path);
}

Domain<CreateCopyImageSpec> CreateCopyImageSpecDomain() {
  return StructOf<CreateCopyImageSpec>(
      /*width=*/InRange(1, 32),
      /*height=*/InRange(1, 32),
      /*bands=*/InRange(0, 5),
      /*data_type=*/
      ElementOf<GDALDataType>({GDT_Byte, GDT_UInt16, GDT_Int16, GDT_Float32}),
      /*strict=*/Arbitrary<bool>(),
      /*pixel_pattern=*/VectorOf(Arbitrary<uint8_t>()).WithMaxSize(256),
      /*has_palette=*/Arbitrary<bool>(),
      /*out_of_range_palette_index=*/Arbitrary<bool>(),
      /*palette_entries=*/
      VectorOf(ArrayOf<4>(Arbitrary<uint8_t>())).WithMaxSize(260),
      /*source_nbits=*/OptionalOf(ElementOf<int>({1, 2, 4, 7, 8})));
}

Domain<GeoTransformSpec> GeoTransformSpecDomain() {
  // Non-zero pixel sizes guarantee non-degenerate worldfiles so
  // GDALLoadWorldFile() round-trips reliably.
  return StructOf<GeoTransformSpec>(
      /*origin_x=*/InRange(-10000.0, 10000.0),
      /*pixel_width=*/InRange(0.1, 100.0),
      /*rotation_x=*/InRange(-10.0, 10.0),
      /*origin_y=*/InRange(-10000.0, 10000.0),
      /*rotation_y=*/InRange(-10.0, 10.0),
      /*pixel_height=*/InRange(-100.0, -0.1));
}

Domain<CreateCopyWorldfileSpec> CreateCopyWorldfileSpecDomain() {
  return StructOf<CreateCopyWorldfileSpec>(
      /*write_worldfile=*/Arbitrary<bool>(),
      /*geotransform=*/GeoTransformSpecDomain());
}

Domain<CreateCopyColorProfileSpec> CreateCopyColorProfileSpecDomain() {
  // Bounding gamma to [0.01, 20.0] and cHRM to [0.0, 1.0] avoids png_fixed()
  // overflow errors because png_set_gAMA()/png_set_cHRM() in CreateCopy are
  // not wrapped with setjmp().
  return StructOf<CreateCopyColorProfileSpec>(
      /*color_profile_mode=*/InRange<uint8_t>(0, 5),
      /*gamma=*/InRange<double>(0.01, 20.0),
      /*chrm_coords=*/ArrayOf<8>(InRange<double>(0.0, 1.0)));
}

Domain<CreateCopyOptionsSpec> CreateCopyOptionsSpecDomain() {
  return StructOf<CreateCopyOptionsSpec>(
      /*option_nbits=*/OptionalOf(ElementOf<int>({1, 2, 4, 7, 8})),
      /*zlevel=*/OptionalOf(InRange(-2, 11)),
      /*nodata_mode=*/InRange<uint8_t>(0, 3),
      /*nodata_values=*/
      ArrayOf<3>(OneOf(InRange(-10.0, 300.0), InRange(-10.0, 65540.0))),
      /*background_mode=*/InRange<uint8_t>(0, 2),
      /*background_rgb=*/
      ArrayOf<3>(OneOf(InRange<uint16_t>(0, 300), Arbitrary<uint16_t>())),
      /*write_metadata_as_text=*/Arbitrary<bool>(),
      /*predefined_text_value=*/String().WithMaxSize(1024),
      /*custom_text_key=*/String().WithMaxSize(256),
      /*custom_text_value=*/String().WithMaxSize(1024),
      /*include_non_utf8_text=*/Arbitrary<bool>(),
      /*include_area_or_point=*/Arbitrary<bool>(),
      /*create_only_visible_at_close_time=*/Arbitrary<bool>(),
      /*open_after_copy=*/Arbitrary<bool>(),
      /*abort_progress=*/Arbitrary<bool>());
}

Domain<CreateCopySpec> CreateCopySpecDomain() {
  return StructOf<CreateCopySpec>(
      CreateCopyImageSpecDomain(), CreateCopyWorldfileSpecDomain(),
      CreateCopyColorProfileSpecDomain(), CreateCopyOptionsSpecDomain());
}

FUZZ_TEST(PngDatasetFuzzTest, CreateCopyRoundTripsValidImagesAndHandlesOptions)
    .WithDomains(CreateCopySpecDomain())
    .WithSeeds(BuildCreateCopySeeds);

// Exercises scoped VSI read/write/close error-injection and tricky branches
// (CollectXMPMetadata I/O errors, Restart on interlaced backward reads, and
// post-open config toggles).
void VsiIoErrorsAreHandledCleanly(const VsiErrorInjectionSpec& spec) {
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_prefix = NextUniqueHandlerPrefix();
  ControllableVsiHandler vsi_handler;
  VSIFileManager::InstallHandler(vsi_prefix, &vsi_handler);
  absl::Cleanup remove_handler = [&vsi_prefix] {
    VSIFileManager::RemoveHandler(vsi_prefix);
    CPLErrorReset();
  };

  const StructuredPngSpec png_spec{
      .ihdr = {.width = spec.target.image_width,
               .height = spec.target.image_height,
               .color_type =
                   static_cast<uint8_t>(spec.target.bands == 3 ? 2 : 0),
               .interlace =
                   static_cast<uint8_t>(spec.target.interlaced ? 1 : 0)},
      .text_chunks = {.include_xmp_itxt = true},
  };
  const std::string valid_png = BuildStructuredPng(png_spec);

  const std::string vsi_path = std::format("{}io_test.png", vsi_prefix);
  vsi_handler.set_short_read_bytes(spec.fault.short_read_bytes);

  const uint8_t operation = spec.fault.operation % 6;
  if (operation == 5) {
    GDALDriver* driver = GetRegisteredPngDriver();
    ASSERT_NE(nullptr, driver);

    vsi_handler.ConfigureForWrite(vsi_path);
    vsi_handler.set_fail_open(spec.fault.fail_open);
    vsi_handler.set_fail_write_on_call(spec.fault.fail_write_on_call);
    vsi_handler.set_fail_close(spec.fault.fail_close);

    std::unique_ptr<GDALDataset> source_dataset(MEMDataset::Create(
        "", spec.target.image_width, spec.target.image_height,
        spec.target.bands, GDT_Byte, nullptr));
    ASSERT_NE(nullptr, source_dataset.get());

    CPLConfigOptionSetter open_after_copy_setter(
        "GDAL_OPEN_AFTER_COPY", spec.target.open_after_copy ? "YES" : "NO",
        false);
    CPLStringList options;
    if (spec.target.create_only_visible_at_close_time) {
      options.SetNameValue("@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME", "YES");
    }

    GDALDatasetUniquePtr created_dataset(
        driver->CreateCopy(vsi_path.c_str(), source_dataset.get(), FALSE,
                           options.List(), GDALDummyProgress, nullptr));
    if (spec.fault.fail_open || spec.fault.fail_close) {
      EXPECT_EQ(nullptr, created_dataset.get());
    } else if (spec.fault.fail_write_on_call == 0) {
      EXPECT_NE(nullptr, created_dataset.get());
    }
    return;
  }

  vsi_handler.ConfigureForRead(vsi_path, valid_png);
  vsi_handler.set_fail_read_on_call(spec.fault.fail_read_on_call);

  const bool use_whole_image = (operation == 1 || operation == 2);
  CPLConfigOptionSetter whole_image_setter(
      "GDAL_PNG_WHOLE_IMAGE_OPTIM", use_whole_image ? "YES" : "NO", false);
  CPLConfigOptionSetter single_block_setter(
      "GDAL_PNG_SINGLE_BLOCK", use_whole_image ? "YES" : "NO", false);

  GDALOpenInfo open_info(vsi_path.c_str(), GDAL_OF_READONLY, nullptr);
  std::unique_ptr<GDALDataset> dataset(PNGDataset::Open(&open_info));
  if (spec.fault.fail_read_on_call == 0) {
    ASSERT_NE(nullptr, dataset.get());
  } else if (dataset == nullptr) {
    return;
  }

  if (operation == 0) {
    const char* const* xmp = dataset->GetMetadata("xml:XMP");
    if (spec.fault.fail_read_on_call == 0) {
      EXPECT_NE(nullptr, xmp);
    }
    return;
  }

  if (operation == 2) {
    // Flip GDAL_PNG_WHOLE_IMAGE_OPTIM after Open() when
    // IsCompatibleOfSingleBlock was true so PNGDataset::IRasterIO hits the
    // nBlockYSize > 1 fallthrough.
    CPLSetThreadLocalConfigOption("GDAL_PNG_WHOLE_IMAGE_OPTIM", "NO");
  }

  std::vector<uint8_t> pixel_buffer(
      static_cast<size_t>(spec.target.image_width) * spec.target.image_height *
          spec.target.bands,
      0);
  if (operation == 1 || operation == 2) {
    const CPLErr read_error = dataset->RasterIO(
        GF_Read, 0, 0, spec.target.image_width, spec.target.image_height,
        pixel_buffer.data(), spec.target.image_width, spec.target.image_height,
        GDT_Byte, spec.target.bands, nullptr, spec.target.bands,
        static_cast<GSpacing>(spec.target.image_width) * spec.target.bands, 1,
        nullptr);
    if (spec.fault.fail_read_on_call == 0) {
      EXPECT_EQ(CE_None, read_error);
    }
  }

  if (operation == 2 || operation == 3) {
    GDALRasterBand* band = dataset->GetRasterBand(1);
    ASSERT_NE(nullptr, band);
    std::vector<uint8_t> row_buffer(
        static_cast<size_t>(spec.target.image_width) * spec.target.image_height,
        0);
    int block_x_size = 0;
    int block_y_size = 0;
    band->GetBlockSize(&block_x_size, &block_y_size);
    if (block_y_size == 1 && spec.target.image_height >= 2) {
      const CPLErr last_block_error =
          band->ReadBlock(0, spec.target.image_height - 1, row_buffer.data());
      (void)dataset->FlushCache(false);
      const CPLErr first_block_error = band->ReadBlock(0, 0, row_buffer.data());
      if (spec.fault.fail_read_on_call == 0) {
        EXPECT_EQ(CE_None, last_block_error);
        EXPECT_EQ(CE_None, first_block_error);
      }
    }
  }

  if (operation == 4) {
    vsi_handler.set_fail_close(spec.fault.fail_close);
    const CPLErr close_error = dataset->Close();
    EXPECT_EQ(spec.fault.fail_close ? CE_Failure : CE_None, close_error);
  }
}

Domain<VsiFaultSpec> VsiFaultSpecDomain() {
  return StructOf<VsiFaultSpec>(
      /*operation=*/InRange<uint8_t>(0, 5),
      /*fail_open=*/Arbitrary<bool>(),
      /*fail_read_on_call=*/InRange(0, 20),
      /*short_read_bytes=*/InRange<size_t>(0, 16),
      /*fail_write_on_call=*/InRange(0, 20),
      /*fail_close=*/Arbitrary<bool>());
}

Domain<VsiTargetPngSpec> VsiTargetPngSpecDomain() {
  // image_height >= 2 guarantees nBlockYSize > 1 in single-block mode and
  // allows multi-row backward ReadBlock() -> Restart() exercises.
  return StructOf<VsiTargetPngSpec>(
      /*create_only_visible_at_close_time=*/Arbitrary<bool>(),
      /*open_after_copy=*/Arbitrary<bool>(),
      /*image_width=*/InRange(1, 8),
      /*image_height=*/InRange(2, 8),
      /*bands=*/ElementOf<int>({1, 3}),
      /*interlaced=*/Arbitrary<bool>());
}

Domain<VsiErrorInjectionSpec> VsiErrorInjectionDomain() {
  return StructOf<VsiErrorInjectionSpec>(VsiFaultSpecDomain(),
                                         VsiTargetPngSpecDomain());
}

FUZZ_TEST(PngDatasetFuzzTest, VsiIoErrorsAreHandledCleanly)
    .WithDomains(VsiErrorInjectionDomain())
    .WithSeeds(BuildVsiErrorSeeds);

// TODO(schwehr): Remaining uncovered lines in
// third_party/gdal/frmts/png/pngdataset.cpp:
// - LoadInterlacedChunk >100 MB dummy_row chunking threshold (line 1441).
// - OOM / allocation failure guards (lines 210, 485-488, 519-524, 559, 1246,
//   1410, 1643, 1859-1866).
// - Unreachable paths under libpng 1.6.58 / Google3 build configuration (lines
//   259, 1610, 1905, 1910-1911, 1931, 2981-2984 png_vsi_flush).
// - safe_png_set_* setjmp failure branches in CreateCopy (29 lines, including
//   safe_png_set_iCCP at 2592-2595 because png_write_iCCP() performs
//   validation).
// - longjmp / empty-branch LLVM counter artifacts (lines 1084, 1173, 1214,
//   2961, 2975, 3001).

}  // namespace
}  // namespace autotest2
