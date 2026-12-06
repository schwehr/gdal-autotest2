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
// Fuzz tests for the GDAL JPEG JFIF raster driver (jpgdataset.h,
// jpgdataset.cpp, jpegdrivercore.cpp, vsidataio.cpp).
//
// Caveats:
//   - Built in 8-bit single-mode (JPEG_DUAL_MODE_8_12,
//     HAVE_JPEGTURBO_DUAL_MODE_8_12, JPEG_LIB_MK1, and LIBJPEG_12_PATH are
//     undefined), so 12-bit decompression/compression delegation and
//     CreateCopyStage2's 12-bit clamp are compiled out or unreachable.
//   - libjpeg-turbo 3.2.1 defines JPEG_LIB_VERSION == 62 (no
//     JPEG_LIB_VERSION_MAJOR), so BLOCK and COLOR_TRANSFORM options are
//     compiled out while C_ARITH_CODING_SUPPORTED, D_ARITH_CODING_SUPPORTED,
//     C_LOSSLESS_SUPPORTED, and D_LOSSLESS_SUPPORTED are enabled.
//   - HAVE_TIFF, HAVE_LIBZ, and HAVE_EXPAT are enabled in
//     //third_party/gdal/BUILD (covering TIFF EXIF/FLIR parsing, zlib
//     compressed masks, and Expat XMP SRS parsing).
//   - PAM_ENABLED and IPPJ_HUFF are undefined, and WITHOUT_CPLDEBUG is defined.
//   - Under --config=fuzztest/centipede,
//     FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION causes JPGDatasetCommon::Open()
//     to skip JPEGDriverIdentify(); OpenRawJpegDoesNotCrash invokes
//     JPEGDriverIdentify() and JPEGDatasetIsJPEGLS() explicitly.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/jpeg/jpgdataset.h
//   https://github.com/OSGeo/gdal/blob/master/frmts/jpeg/jpgdataset.cpp
//   https://github.com/OSGeo/gdal/blob/master/frmts/jpeg/jpegdrivercore.cpp
//   https://github.com/OSGeo/gdal/blob/master/frmts/jpeg/vsidataio.cpp
//   https://gdal.org/drivers/raster/jpeg.html

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <cerrno>
#include <csetjmp>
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
#include "third_party/gdal/autotest2/cpp/util/matchers.h"
#include "third_party/gdal/frmts/jpeg/jpegdrivercore.h"
#include "third_party/gdal/frmts/jpeg/jpgdataset.h"  // IWYU pragma: associated
#include "third_party/gdal/frmts/jpeg/vsidataio.h"
#include "third_party/gdal/frmts/mem/memdataset.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_driver.h"
#include "third_party/gdal/gcore/gdal_drivermanager.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_geotransform.h"
#include "third_party/gdal/gcore/gdal_openinfo.h"
#include "third_party/gdal/gcore/gdal_rasterband.h"
#include "third_party/gdal/gcore/gdalexif.h"
#include "third_party/gdal/ogr/ogr_spatialref.h"
#include "third_party/gdal/ogr/ogr_srs_api.h"
#include "third_party/gdal/port/cpl_conv.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_progress.h"
#include "third_party/gdal/port/cpl_string.h"
#include "third_party/gdal/port/cpl_vsi.h"
#include "third_party/gdal/port/cpl_vsi_virtual.h"

CPL_C_START
#include "third_party/libjpeg_turbo/src/jerror.h"
#include "third_party/libjpeg_turbo/src/jpeglib.h"
CPL_C_END

namespace autotest2 {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::Domain;
using ::fuzztest::ElementOf;
using ::fuzztest::InRange;
using ::fuzztest::OptionalOf;
using ::fuzztest::String;
using ::fuzztest::StructOf;
using ::fuzztest::VectorOf;
using ::testing::DoubleNear;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::HasSubstr;

constexpr char kVsiRootDirectory[] = "/vsimem/jpgdataset_fuzz_test";

// Bounds pixel/mask/overview reads on raw fuzzed JPEGs so crafted SOF
// dimensions up to 65500 x 65500 do not trigger ~511 MB DecompressMask or
// RasterIO allocations inside fuzzer workers.
constexpr int kMaxRawReadDimension = 1024;
constexpr int64_t kMaxRawReadPixels = 65536;
constexpr int kMaxOverviewBuildDimension = 64;

// Minimal valid 1x1 black grayscale baseline JPEG (SOF0, explicit DQT and DHT).
constexpr std::string_view kBaselineOnePixelJpeg(
    "\xff\xd8\xff\xe0\x00\x10\x4a\x46\x49\x46\x00\x01\x01\x01\x00\x48\x00\x48"
    "\x00\x00\xff\xdb\x00\x43\x00\x08\x06\x06\x07\x06\x05\x08\x07\x07\x07\x09"
    "\x09\x08\x0a\x0c\x14\x0d\x0c\x0b\x0b\x0c\x19\x12\x13\x0f\x14\x1d\x1a\x1f"
    "\x1e\x1d\x1a\x1c\x1c\x20\x24\x2e\x27\x20\x22\x2c\x23\x1c\x1c\x28\x37\x29"
    "\x2c\x30\x31\x34\x34\x34\x1f\x27\x39\x3d\x38\x32\x3c\x2e\x33\x34\x32\xff"
    "\xc0\x00\x0b\x08\x00\x01\x00\x01\x01\x01\x11\x00\xff\xc4\x00\x14\x00\x01"
    "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x08\xff\xc4"
    "\x00\x14\x10\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
    "\x00\x00\xff\xda\x00\x08\x01\x01\x00\x00\x3f\x00\x3f\xbf\xff\xd9",
    160);

struct RawJpegFuzzOptions {
  uint8_t open_mode = 0;
  uint8_t subfile_q_level = 1;
  uint16_t subfile_offset = 0;
  std::optional<std::string> sidecar_bytes;
  uint8_t sidecar_kind = 0;
  bool use_internal_overviews = true;
  bool apply_orientation = false;
  bool jpeg_to_rgb = true;
  uint8_t warning_error_mode = 0;
  bool force_internal_overviews = false;
  bool read_mask = true;
  uint8_t mask_bit_order = 0;
  uint8_t max_scans_mode = 0;
  bool pam_enabled = false;
  uint8_t read_mode = 0;
};

struct StructuredJpegSpec {
  // Frame encoding mode:
  //   0: Baseline SOF0 Gray (1 band)
  //   1: Baseline SOF0 YCbCr (3 bands)
  //   2: Baseline SOF0 RGB (3 bands)
  //   3: Progressive SOF2 (1 or 3 bands)
  //   4: Arithmetic SOF9 (1 or 3 bands)
  //   5: Arithmetic Progressive SOF10 (1 or 3 bands)
  //   6: Lossless SOF3 (1 or 3 RGB bands, exact pixel round-trip)
  //   7: 4-band CMYK
  //   8: 4-band YCCK (Adobe APP14 transform=2)
  //   9: Abbreviated NITF SOF0 opened via JPEG_SUBFILE:Q<n>
  //  10: Unknown 2-component colorspace (JCS_UNKNOWN rejection)
  //  11: 12-bit or 16-bit SOF precision (error handling)
  uint8_t frame_mode = 0;
  uint8_t width = 4;
  uint8_t height = 4;
  bool wide_for_overview = false;
  bool three_bands_when_flexible = false;
  uint8_t quality = 85;
  uint8_t lossless_predictor = 1;
  uint8_t q_level = 1;
  uint8_t bit_precision = 12;
  std::vector<uint8_t> pixel_pattern;

  // Marker segment injections:
  bool inject_jfif_v2 = false;
  bool inject_empty_comment = false;
  std::string comment_text;
  bool inject_rst0 = false;

  // EXIF APP1 options:
  uint8_t exif_mode = 0;  // 0=none, 1=LE, 2=BE, 3=Pix4D dedup, 4=bad magic,
                          // 5=bad version, 6=IFD1 thumb, 7=bad IFD1/IFD0
  bool duplicate_exif = false;
  uint8_t orientation = 1;
  uint8_t bad_exif_subtype = 0;

  // XMP APP1 options:
  uint8_t xmp_mode = 0;  // 0=none, 1=2D EPSG:4326, 2=3D ellipsoidal,
                         // 3=compound EPSG:5773, 4=empty, 5=invalid HorizCS

  // APP2 ICC options:
  uint8_t icc_mode = 0;  // 0=none, 1=single valid, 2=multi-chunk (>65519B),
                         // 3=bad len (<16), 4=mismatch max, 5=zero id,
                         // 6=id>max, 7=dup id, 8=missing chunk

  // Thermal metadata options:
  uint8_t thermal_mode = 0;  // 0=none, 1=FLIR BE raw, 2=FLIR LE PNG,
                             // 3=FLIR corrupt/short, 4=DJI match, 5=DJI M4T,
                             // 6=DJI mismatch/overbuf/oversize
  bool flir_humidity_pct = false;
  bool flir_negative_tz = false;
  bool open_thermal_subdataset = false;

  // Appended zlib mask trailer:
  uint8_t mask_mode = 0;  // 0=none, 1=LSB valid, 2=MSB auto-detect valid,
                          // 3=MSB byte-boundary/non-heuristic, 4=corrupt zlib
  uint8_t mask_order_config = 0;  // 0=AUTO, 1=LSB, 2=MSB
  bool read_mask = true;

  // Sidecar georeferencing:
  uint8_t sidecar_mode = 0;  // 0=none, 1=.jpw, 2=.tab affine, 3=.tab GCP

  // Open & read options:
  uint8_t scale_factor_index = 0;  // maps to {1, 2, 4, 8}
  bool use_internal_overviews = true;
  bool apply_orientation = false;
  bool jpeg_to_rgb = true;
  uint8_t warning_error_mode = 0;
  uint8_t read_layout_mode = 0;
  bool test_memory_limit_or_scans = false;
};

struct CreateCopySpec {
  bool source_is_jpeg = false;
  bool wrap_source_in_vrt = false;
  uint8_t width = 8;
  uint8_t height = 8;
  uint8_t bands = 3;
  uint8_t data_type_mode = 0;  // 0=Byte, 1=UInt16, 2=Float32
  bool strict = false;
  bool has_color_table = false;
  bool four_band_cmyk_interp = true;
  bool four_band_alpha_interp = false;
  bool has_per_dataset_mask = false;
  bool uniform_pixels = false;
  std::vector<uint8_t> pixel_pattern;

  // Creation options:
  int quality = 85;
  bool specify_quality = true;
  bool progressive = false;
  bool arithmetic = false;
  uint8_t lossless_copy_mode = 0;  // 0=AUTO, 1=YES, 2=NO
  bool worldfile = false;
  bool internal_mask = true;
  bool exif_thumbnail = false;
  int thumbnail_width = 0;
  int thumbnail_height = 0;
  bool write_exif_metadata = true;
  bool write_xmp = true;
  std::optional<std::string> comment;
  uint8_t icc_mode = 0;  // 0=none, 1=via option, 2=via source metadata
  bool create_only_visible_at_close_time = false;

  // Config & metadata inputs:
  bool open_after_copy = true;
  bool write_rgb = false;
  bool write_mask_msb = false;
  bool include_exif_tags = false;
  bool include_non_exif_metadata = false;
  bool include_xmp_metadata = false;
  uint8_t progress_mode = 0;  // 0=normal, 1=abort@0, 2=abort@0.2
  bool wide_for_exif_overview = false;
};

struct DirectHelpersSpec {
  uint8_t helper_mode = 0;  // 0=JPGAddICCProfile, 1=JPGAddEXIF,
                            // 2=JPGAppendMask, 3=JPGCreateBand
  std::vector<uint8_t> icc_bytes;
  std::string raw_icc_base64;
  bool use_raw_icc_string = false;
  std::string exif_make;
  std::string exif_model;
  uint8_t exif_orientation = 1;
  bool write_exif_metadata = true;
  bool exif_thumbnail = false;
  uint8_t thumb_width = 32;
  uint8_t thumb_height = 32;
  uint8_t width = 8;
  uint8_t height = 8;
  std::vector<uint8_t> mask_bits;
  bool mask_msb = false;
  bool abort_mask_progress = false;
  bool missing_mask_target = false;
};

struct VsiIoFuzzSpec {
  uint8_t mode = 0;  // 0=direct compress, 1=direct decompress,
                     // 2=JPGDataset Open/Read faults,
                     // 3=JPGDataset CreateCopy write/close faults
  bool reuse_jpeg_struct = false;
  bool large_payload = false;
  bool truncate_input = false;
  bool empty_input = false;
  int32_t skip_bytes = 0;
  bool fail_open = false;
  int fail_read_on_call = 0;
  size_t short_read_bytes = 0;
  int fail_write_on_call = 0;
  bool fail_flush = false;
  bool fail_close = false;
  bool create_only_visible_at_close_time = false;
};

std::string NextUniqueVsiDir() {
  static std::atomic<uint64_t> iteration_counter{0};
  return std::format("{}/iter_{}", kVsiRootDirectory,
                     iteration_counter.fetch_add(1, std::memory_order_relaxed));
}

std::string NextUniqueHandlerPrefix() {
  static std::atomic<uint64_t> handler_counter{0};
  return std::format("/vsijpegfuzz_{}/",
                     handler_counter.fetch_add(1, std::memory_order_relaxed));
}

// Register only JPEG and the three helper drivers required by the suite
// (MEM for synthetic datasets, PNG for FLIR raw thermal PNG subdatasets, and
// VRT for ReadCompressedData/LOSSLESS_COPY forwarding).
void RegisterJpegAndSupportingDrivers() {
  GDALRegister_JPEG();
  GDALRegister_MEM();
  GDALRegister_PNG();
  GDALRegister_VRT();
}

GDALDriver* GetRegisteredJpegDriver() {
  RegisterJpegAndSupportingDrivers();
  return GetGDALDriverManager()->GetDriverByName("JPEG");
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

[[nodiscard]] bool WriteVsiMemBytes(const std::string& path,
                                    std::span<const uint8_t> bytes) {
  return WriteVsiMemFile(
      path, std::string_view(reinterpret_cast<const char*>(bytes.data()),
                             bytes.size()));
}

std::vector<uint8_t> ReadVsiMemBytes(const std::string& path) {
  vsi_l_offset file_size = 0;
  const GByte* raw_buffer =
      VSIGetMemFileBuffer(path.c_str(), &file_size, /*bUnlinkAndSeize=*/FALSE);
  if (raw_buffer == nullptr || file_size == 0) {
    return {};
  }
  return std::vector<uint8_t>(raw_buffer, raw_buffer + file_size);
}

template <typename UnsignedInt>
void WriteUIntToSpan(std::span<uint8_t> output, size_t offset,
                     UnsignedInt value, bool little_endian) {
  for (size_t byte_idx = 0; byte_idx < sizeof(UnsignedInt); ++byte_idx) {
    const size_t shift =
        8 * (little_endian ? byte_idx : (sizeof(UnsignedInt) - 1 - byte_idx));
    output[offset + byte_idx] = static_cast<uint8_t>((value >> shift) & 0xFF);
  }
}

template <typename UnsignedInt>
void AppendUInt(std::vector<uint8_t>& output, UnsignedInt value,
                bool little_endian) {
  const size_t offset = output.size();
  output.resize(offset + sizeof(UnsignedInt));
  WriteUIntToSpan(output, offset, value, little_endian);
}

void AppendBigEndian16(std::vector<uint8_t>& output, uint16_t value) {
  AppendUInt(output, value, /*little_endian=*/false);
}

void AppendLittleEndian32(std::vector<uint8_t>& output, uint32_t value) {
  AppendUInt(output, value, /*little_endian=*/true);
}

std::vector<uint8_t> MakeMarkerSegment(uint8_t marker,
                                       std::span<const uint8_t> payload) {
  std::vector<uint8_t> segment;
  segment.reserve(4 + payload.size());
  segment.push_back(0xFF);
  segment.push_back(marker);
  AppendBigEndian16(segment, static_cast<uint16_t>(payload.size() + 2));
  segment.insert(segment.end(), payload.begin(), payload.end());
  return segment;
}

std::vector<uint8_t> InjectAfterSoi(std::span<const uint8_t> jpeg,
                                    std::span<const uint8_t> extra) {
  if (jpeg.size() < 2) {
    return std::vector<uint8_t>(jpeg.begin(), jpeg.end());
  }
  std::vector<uint8_t> output;
  output.reserve(jpeg.size() + extra.size());
  output.insert(output.end(), jpeg.begin(), jpeg.begin() + 2);
  output.insert(output.end(), extra.begin(), extra.end());
  output.insert(output.end(), jpeg.begin() + 2, jpeg.end());
  return output;
}

// POD-only error manager and setjmp wrappers so longjmp never bypasses
// non-trivial C++ destructors.
struct JpegTestErrorManager {
  struct jpeg_error_mgr pub;
  std::jmp_buf setjmp_buffer;
  int last_error_code;
  int warning_count;
  bool saw_eof_warning;
};

void JpegTestErrorExit(j_common_ptr cinfo) {
  auto* error_mgr = reinterpret_cast<JpegTestErrorManager*>(cinfo->err);
  error_mgr->last_error_code = cinfo->err->msg_code;
  std::longjmp(error_mgr->setjmp_buffer, 1);
}

void JpegTestEmitMessage(j_common_ptr cinfo, int msg_level) {
  auto* error_mgr = reinterpret_cast<JpegTestErrorManager*>(cinfo->err);
  if (msg_level < 0) {
    ++error_mgr->warning_count;
    if (cinfo->err->msg_code == JWRN_JPEG_EOF) {
      error_mgr->saw_eof_warning = true;
    }
  }
}

void InitJpegTestErrorManager(JpegTestErrorManager* error_mgr) {
  std::memset(error_mgr, 0, sizeof(*error_mgr));
  jpeg_std_error(&error_mgr->pub);
  error_mgr->pub.error_exit = JpegTestErrorExit;
  error_mgr->pub.emit_message = JpegTestEmitMessage;
}

bool RunVsiCompressPod(j_compress_ptr cinfo, JpegTestErrorManager* error_mgr,
                       VSILFILE* outfile, int width, int height, int components,
                       J_COLOR_SPACE in_color_space,
                       J_COLOR_SPACE jpeg_color_space, int quality,
                       bool progressive, bool arithmetic, bool lossless,
                       int predictor, const uint8_t* pixels) {
  if (setjmp(error_mgr->setjmp_buffer) != 0) {
    jpeg_abort_compress(cinfo);
    return false;
  }
  jpeg_vsiio_dest(cinfo, outfile);
  cinfo->image_width = static_cast<JDIMENSION>(width);
  cinfo->image_height = static_cast<JDIMENSION>(height);
  cinfo->input_components = components;
  cinfo->in_color_space = in_color_space;
  jpeg_set_defaults(cinfo);
  if (jpeg_color_space != in_color_space) {
    jpeg_set_colorspace(cinfo, jpeg_color_space);
  }
  if (lossless) {
    jpeg_enable_lossless(cinfo, predictor, /*point_transform=*/0);
  } else {
    jpeg_set_quality(cinfo, quality, TRUE);
  }
  if (arithmetic) {
    cinfo->arith_code = TRUE;
  }
  if (progressive) {
    jpeg_simple_progression(cinfo);
  }
  jpeg_start_compress(cinfo, TRUE);

  const int row_stride = width * components;
  while (cinfo->next_scanline < cinfo->image_height) {
    JSAMPROW row =
        const_cast<JSAMPROW>(pixels + cinfo->next_scanline * row_stride);
    jpeg_write_scanlines(cinfo, &row, 1);
  }
  jpeg_finish_compress(cinfo);
  return true;
}

bool RunVsiDecompressPod(j_decompress_ptr dinfo,
                         JpegTestErrorManager* error_mgr, VSILFILE* infile,
                         int32_t skip_bytes, uint8_t* row_buffer,
                         size_t row_buffer_capacity, int* out_width,
                         int* out_height, int* out_components) {
  if (setjmp(error_mgr->setjmp_buffer) != 0) {
    jpeg_abort_decompress(dinfo);
    return false;
  }
  jpeg_vsiio_src(dinfo, infile);
  if (jpeg_read_header(dinfo, TRUE) != JPEG_HEADER_OK) {
    return false;
  }
  if (dinfo->src != nullptr && dinfo->src->skip_input_data != nullptr &&
      skip_bytes != 0) {
    dinfo->src->skip_input_data(dinfo, skip_bytes);
  }
  jpeg_start_decompress(dinfo);
  *out_width = static_cast<int>(dinfo->output_width);
  *out_height = static_cast<int>(dinfo->output_height);
  *out_components = dinfo->output_components;

  const size_t needed_row_bytes = static_cast<size_t>(dinfo->output_width) *
                                  static_cast<size_t>(dinfo->output_components);
  if (needed_row_bytes > row_buffer_capacity) {
    jpeg_abort_decompress(dinfo);
    return false;
  }
  while (dinfo->output_scanline < dinfo->output_height) {
    JSAMPROW row = row_buffer;
    jpeg_read_scanlines(dinfo, &row, 1);
  }
  jpeg_finish_decompress(dinfo);
  return true;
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
      const bool inject_read_fault =
          handler_->fail_read_on_call_ > 0 &&
          handler_->read_calls_ == handler_->fail_read_on_call_;
      const size_t limit = inject_read_fault
                               ? std::min(total, handler_->short_read_bytes_)
                               : total;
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
      if (offset_ > target_buffer_->size()) {
        target_buffer_->resize(offset_, '\0');
      }
      if (offset_ + total > target_buffer_->size()) {
        target_buffer_->resize(offset_ + total, '\0');
      }
      if (total > 0) {
        std::memcpy(target_buffer_->data() + offset_, buffer, total);
        offset_ += total;
      }
      return count;
    }

    void ClearErr() override {}
    int Eof() override { return offset_ >= target_buffer_->size() ? 1 : 0; }
    int Error() override { return 0; }
    int Flush() override { return handler_->fail_flush_ ? -1 : 0; }
    int Close() override {
      if (handler_->fail_close_) {
        return -1;
      }
      if (!is_read_ && handler_->active_write_path_ == handler_->main_path_) {
        handler_->active_write_path_.clear();
        handler_->has_file_ = true;
      }
      return 0;
    }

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
    if (std::strchr(access, 'w') != nullptr) {
      buffer_.clear();
    }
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

  const std::string& buffer() const { return buffer_; }
  int read_calls() const { return read_calls_; }

  void set_fail_open(bool fail_open) { fail_open_ = fail_open; }
  void set_fail_read_on_call(int call_index) {
    fail_read_on_call_ = call_index;
  }
  void set_short_read_bytes(size_t bytes) { short_read_bytes_ = bytes; }
  void set_fail_write_on_call(int call_index) {
    fail_write_on_call_ = call_index;
  }
  void set_fail_flush(bool fail_flush) { fail_flush_ = fail_flush; }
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
  bool fail_flush_ = false;
  bool fail_close_ = false;
};

std::vector<uint8_t> MakePixels(int width, int height, int components,
                                std::span<const uint8_t> pattern) {
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * components,
                              0);
  for (size_t idx = 0; idx < pixels.size(); ++idx) {
    pixels[idx] = pattern.empty() ? static_cast<uint8_t>((idx * 37 + 13) & 0xFF)
                                  : pattern[idx % pattern.size()];
  }
  return pixels;
}

std::vector<uint8_t> EncodeJpegInMemory(int width, int height, int components,
                                        J_COLOR_SPACE in_color_space,
                                        J_COLOR_SPACE jpeg_color_space,
                                        int quality, bool progressive,
                                        bool arithmetic, bool lossless,
                                        int predictor,
                                        std::span<const uint8_t> pixels) {
  const std::string vsi_prefix = NextUniqueHandlerPrefix();
  ControllableVsiHandler vsi_handler;
  VSIFileManager::InstallHandler(vsi_prefix, &vsi_handler);
  absl::Cleanup remove_handler = [&vsi_prefix] {
    VSIFileManager::RemoveHandler(vsi_prefix);
  };
  const std::string vsi_path = std::format("{}encoded.jpg", vsi_prefix);
  vsi_handler.ConfigureForWrite(vsi_path);

  VSILFILE* outfile = VSIFOpenL(vsi_path.c_str(), "wb");
  if (outfile == nullptr) {
    return {};
  }

  JpegTestErrorManager error_mgr;
  InitJpegTestErrorManager(&error_mgr);
  struct jpeg_compress_struct cinfo = {};
  cinfo.err = &error_mgr.pub;
  jpeg_create_compress(&cinfo);
  absl::Cleanup destroy_cinfo = [&cinfo] { jpeg_destroy_compress(&cinfo); };

  const bool ok =
      RunVsiCompressPod(&cinfo, &error_mgr, outfile, width, height, components,
                        in_color_space, jpeg_color_space, quality, progressive,
                        arithmetic, lossless, predictor, pixels.data());
  EXPECT_EQ(0, VSIFCloseL(outfile));
  if (!ok) {
    return {};
  }
  const std::string& encoded = vsi_handler.buffer();
  return std::vector<uint8_t>(encoded.begin(), encoded.end());
}

std::vector<uint8_t> BuildAbbreviatedSof0Jpeg() {
  std::vector<uint8_t> jpeg = {0xFF, 0xD8};
  const std::array<uint8_t, 9> sof0 = {0x08, 0x00, 0x01, 0x00, 0x01,
                                       0x01, 0x01, 0x11, 0x00};
  const std::vector<uint8_t> sof0_seg = MakeMarkerSegment(0xC0, sof0);
  jpeg.insert(jpeg.end(), sof0_seg.begin(), sof0_seg.end());
  const std::array<uint8_t, 6> sos = {0x01, 0x01, 0x00, 0x00, 0x3F, 0x00};
  const std::vector<uint8_t> sos_seg = MakeMarkerSegment(0xDA, sos);
  jpeg.insert(jpeg.end(), sos_seg.begin(), sos_seg.end());
  jpeg.push_back(0x2B);
  jpeg.push_back(0xFF);
  jpeg.push_back(0xD9);
  return jpeg;
}

std::vector<uint8_t> BuildSofPrecisionJpeg(uint8_t marker, uint8_t precision) {
  std::vector<uint8_t> jpeg = {0xFF, 0xD8};
  const std::array<uint8_t, 9> sof = {precision, 0x00, 0x01, 0x00, 0x01,
                                      0x01,      0x01, 0x11, 0x00};
  const std::vector<uint8_t> sof_seg = MakeMarkerSegment(marker, sof);
  jpeg.insert(jpeg.end(), sof_seg.begin(), sof_seg.end());
  const std::array<uint8_t, 18> dht = {0x00, 0x01, 0, 0, 0, 0, 0, 0, 0,
                                       0,    0x00, 0, 0, 0, 0, 0, 0, 0x00};
  const std::vector<uint8_t> dht_seg = MakeMarkerSegment(0xC4, dht);
  jpeg.insert(jpeg.end(), dht_seg.begin(), dht_seg.end());
  const std::array<uint8_t, 6> sos = {0x01, 0x01, 0x00, 0x01, 0x00, 0x00};
  const std::vector<uint8_t> sos_seg = MakeMarkerSegment(0xDA, sos);
  jpeg.insert(jpeg.end(), sos_seg.begin(), sos_seg.end());
  jpeg.push_back(0x7F);
  jpeg.push_back(0xFF);
  jpeg.push_back(0xD9);
  return jpeg;
}

std::vector<uint8_t> BuildUnknownTwoComponentJpeg() {
  std::vector<uint8_t> jpeg = {0xFF, 0xD8};
  std::vector<uint8_t> dqt(65, 1);
  dqt[0] = 0x00;
  const std::vector<uint8_t> dqt_seg = MakeMarkerSegment(0xDB, dqt);
  jpeg.insert(jpeg.end(), dqt_seg.begin(), dqt_seg.end());
  const std::array<uint8_t, 12> sof0 = {0x08, 0x00, 0x01, 0x00, 0x01, 0x02,
                                        0x01, 0x11, 0x00, 0x02, 0x11, 0x00};
  const std::vector<uint8_t> sof0_seg = MakeMarkerSegment(0xC0, sof0);
  jpeg.insert(jpeg.end(), sof0_seg.begin(), sof0_seg.end());
  const std::array<uint8_t, 8> sos = {0x02, 0x01, 0x00, 0x02,
                                      0x00, 0x00, 0x3F, 0x00};
  const std::vector<uint8_t> sos_seg = MakeMarkerSegment(0xDA, sos);
  jpeg.insert(jpeg.end(), sos_seg.begin(), sos_seg.end());
  jpeg.push_back(0xFF);
  jpeg.push_back(0xD9);
  return jpeg;
}

std::vector<uint8_t> BuildExifSegmentFromMode(uint8_t exif_mode,
                                              uint8_t orientation,
                                              uint8_t bad_exif_subtype,
                                              std::span<const uint8_t> thumb) {
  auto wrap_exif_app1 = [](std::span<const uint8_t> tiff_bytes) {
    std::vector<uint8_t> payload = {'E', 'x', 'i', 'f', '\0', '\0'};
    payload.insert(payload.end(), tiff_bytes.begin(), tiff_bytes.end());
    return MakeMarkerSegment(0xE1, payload);
  };

  if (exif_mode == 4) {
    const std::array<uint8_t, 8> bad_magic = {0x12, 0x34, 0x2A, 0x00,
                                              0x08, 0x00, 0x00, 0x00};
    return wrap_exif_app1(bad_magic);
  }
  if (exif_mode == 5) {
    const std::array<uint8_t, 8> bad_version = {'I',  'I',  0x63, 0x00,
                                                0x08, 0x00, 0x00, 0x00};
    return wrap_exif_app1(bad_version);
  }
  if (exif_mode == 7) {
    std::vector<uint8_t> tiff = {'I', 'I', 42, 0};
    switch (bad_exif_subtype % 5) {
      case 0:
        AppendUInt<uint32_t>(tiff, 9999, true);  // IFD0 past EOF.
        break;
      case 1:
        AppendUInt<uint32_t>(tiff, 8, true);
        AppendUInt<uint16_t>(tiff, 200, true);  // IFD0 entry count > 125.
        break;
      case 2:
        AppendUInt<uint32_t>(tiff, 8, true);
        AppendUInt<uint16_t>(tiff, 0, true);
        AppendUInt<uint32_t>(tiff, 9999, true);  // IFD1 offset past EOF.
        break;
      case 3:
        AppendUInt<uint32_t>(tiff, 8, true);
        AppendUInt<uint16_t>(tiff, 0, true);
        AppendUInt<uint32_t>(tiff, 14, true);
        AppendUInt<uint16_t>(tiff, 200, true);  // IFD1 entry count > 125.
        break;
      default:
        AppendUInt<uint32_t>(tiff, 8, true);
        AppendUInt<uint16_t>(tiff, 0, true);
        AppendUInt<uint32_t>(tiff, 14, true);
        AppendUInt<uint16_t>(tiff, 2, true);
        tiff.insert(tiff.end(), 12, 0);  // Truncated IFD1 entry.
        break;
    }
    return wrap_exif_app1(tiff);
  }

  const bool little_endian = (exif_mode != 2);
  std::vector<uint8_t> tiff;
  tiff.push_back(little_endian ? 'I' : 'M');
  tiff.push_back(little_endian ? 'I' : 'M');
  AppendUInt<uint16_t>(tiff, 42, little_endian);
  AppendUInt<uint32_t>(tiff, 8, little_endian);

  auto add_entry = [&](uint16_t tag, uint16_t type, uint32_t count,
                       uint32_t val_or_off) {
    AppendUInt<uint16_t>(tiff, tag, little_endian);
    AppendUInt<uint16_t>(tiff, type, little_endian);
    AppendUInt<uint32_t>(tiff, count, little_endian);
    AppendUInt<uint32_t>(tiff, val_or_off, little_endian);
  };

  if (exif_mode == 6) {
    // IFD0 with 1 Orientation tag -> IFD1 pointing to embedded JPEG thumbnail.
    const uint32_t ifd1_off = 8 + 2 + 12 + 4;
    const uint32_t thumb_off = ifd1_off + 2 + 5 * 12 + 4;
    AppendUInt<uint16_t>(tiff, 1, little_endian);
    add_entry(0x0112, TIFF_SHORT, 1,
              little_endian ? static_cast<uint32_t>(orientation)
                            : (static_cast<uint32_t>(orientation) << 16));
    AppendUInt<uint32_t>(tiff, ifd1_off, little_endian);
    AppendUInt<uint16_t>(tiff, 5, little_endian);
    add_entry(0x0100, TIFF_LONG, 1, 8);
    add_entry(0x0101, TIFF_LONG, 1, 8);
    add_entry(0x0103, TIFF_LONG, 1, 6);
    add_entry(0x0201, TIFF_LONG, 1, thumb_off);
    add_entry(0x0202, TIFF_LONG, 1, static_cast<uint32_t>(thumb.size()));
    AppendUInt<uint32_t>(tiff, 0, little_endian);
    tiff.insert(tiff.end(), thumb.begin(), thumb.end());
    return wrap_exif_app1(tiff);
  }

  constexpr std::string_view kModel = "PixCam";
  constexpr std::string_view kSerialDiff = "SN-999";
  constexpr std::string_view kSerialSame = "SN-001";
  constexpr std::string_view kXmlPacket =
      "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF "
      "xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
      "<rdf:Description xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
      "dc:title=\"FromExif\"/></rdf:RDF></x:xmpmeta>";

  // IFD0 has 7 entries -> ends at 8 + 2 + 7*12 + 4 = 98.
  const uint32_t exif_ifd_off = 98;    // 2 entries -> ends at 128.
  const uint32_t inter_ifd_off = 128;  // 1 entry -> ends at 146.
  const uint32_t gps_ifd_off = 146;    // 1 entry -> ends at 164.
  const uint32_t model_off = 164;      // 7 bytes -> 171 (pad to 172).
  const uint32_t serial_off = 172;     // 7 bytes -> 179 (pad to 180).
  const uint32_t body_sn_off = 180;    // 7 bytes -> 187 (pad to 188).
  const uint32_t xml_off = 188;

  AppendUInt<uint16_t>(tiff, 7, little_endian);
  add_entry(0x0110, TIFF_ASCII, 7, model_off);
  add_entry(0x0112, TIFF_SHORT, 1,
            little_endian ? static_cast<uint32_t>(orientation)
                          : (static_cast<uint32_t>(orientation) << 16));
  add_entry(0x02BC, TIFF_ASCII, static_cast<uint32_t>(kXmlPacket.size() + 1),
            xml_off);
  add_entry(0x8769, TIFF_LONG, 1, exif_ifd_off);
  add_entry(0x8825, TIFF_LONG, 1, gps_ifd_off);
  add_entry(0xC614, TIFF_ASCII, 7, model_off);
  add_entry(0xC62F, TIFF_ASCII, 7, exif_mode == 3 ? body_sn_off : serial_off);
  AppendUInt<uint32_t>(tiff, 0, little_endian);

  AppendUInt<uint16_t>(tiff, 2, little_endian);
  add_entry(0xA005, TIFF_LONG, 1, inter_ifd_off);
  add_entry(0xA431, TIFF_ASCII, 7, body_sn_off);
  AppendUInt<uint32_t>(tiff, 0, little_endian);

  AppendUInt<uint16_t>(tiff, 1, little_endian);
  AppendUInt<uint16_t>(tiff, 0x0001, little_endian);
  AppendUInt<uint16_t>(tiff, TIFF_ASCII, little_endian);
  AppendUInt<uint32_t>(tiff, 4, little_endian);
  tiff.insert(tiff.end(), {'R', '9', '8', '\0'});
  AppendUInt<uint32_t>(tiff, 0, little_endian);

  AppendUInt<uint16_t>(tiff, 1, little_endian);
  AppendUInt<uint16_t>(tiff, 0x0001, little_endian);
  AppendUInt<uint16_t>(tiff, TIFF_ASCII, little_endian);
  AppendUInt<uint32_t>(tiff, 2, little_endian);
  tiff.insert(tiff.end(), {'N', '\0', 0, 0});
  AppendUInt<uint32_t>(tiff, 0, little_endian);

  tiff.insert(tiff.end(), kModel.begin(), kModel.end());
  tiff.push_back('\0');
  tiff.push_back('\0');
  tiff.insert(tiff.end(), kSerialDiff.begin(), kSerialDiff.end());
  tiff.push_back('\0');
  tiff.push_back('\0');
  tiff.insert(tiff.end(), kSerialSame.begin(), kSerialSame.end());
  tiff.push_back('\0');
  tiff.push_back('\0');
  tiff.insert(tiff.end(), kXmlPacket.begin(), kXmlPacket.end());
  tiff.push_back('\0');

  return wrap_exif_app1(tiff);
}

std::vector<uint8_t> BuildXmpSegmentFromMode(uint8_t xmp_mode) {
  static constexpr std::string_view kXmpSignature =
      "http://ns.adobe.com/xap/1.0/";
  std::vector<uint8_t> payload(kXmpSignature.begin(), kXmpSignature.end());
  payload.push_back('\0');
  std::string_view attrs;
  switch (xmp_mode) {
    case 1:
      attrs = "Camera:HorizCS=\"EPSG:4326\"";
      break;
    case 2:
      attrs = "Camera:HorizCS=\"EPSG:32632\" Camera:VertCS=\"ellipsoidal\"";
      break;
    case 3:
      attrs = "Camera:HorizCS=\"EPSG:32632\" Camera:VertCS=\"EPSG:5773\"";
      break;
    case 4:
      return MakeMarkerSegment(0xE1, payload);
    default:
      attrs = "Camera:HorizCS=\"NOT_A_CRS\"";
      break;
  }
  const std::string xml = std::format(
      "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"
      "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
      "<rdf:Description xmlns:Camera=\"http://pix4d.com/camera/1.0/\" {}/>"
      "</rdf:RDF></x:xmpmeta>",
      attrs);
  payload.insert(payload.end(), xml.begin(), xml.end());
  return MakeMarkerSegment(0xE1, payload);
}

std::vector<uint8_t> MakeApp2IccSegment(uint8_t chunk_id, uint8_t max_id,
                                        std::span<const uint8_t> body) {
  static constexpr std::string_view kIccHeader = "ICC_PROFILE";
  std::vector<uint8_t> payload(kIccHeader.begin(), kIccHeader.end());
  payload.push_back('\0');
  payload.push_back(chunk_id);
  payload.push_back(max_id);
  payload.insert(payload.end(), body.begin(), body.end());
  return MakeMarkerSegment(0xE2, payload);
}

std::vector<uint8_t> BuildIccSegmentsFromMode(uint8_t icc_mode,
                                              std::vector<uint8_t>& raw_icc) {
  raw_icc.clear();
  if (icc_mode == 1) {
    raw_icc = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    return MakeApp2IccSegment(1, 1, raw_icc);
  }
  if (icc_mode == 2) {
    raw_icc.resize(66000);
    for (size_t idx = 0; idx < raw_icc.size(); ++idx) {
      raw_icc[idx] = static_cast<uint8_t>((idx * 17 + 3) & 0xFF);
    }
    const std::span<const uint8_t> first_half(raw_icc.data(), 65519);
    const std::span<const uint8_t> second_half(raw_icc.data() + 65519,
                                               raw_icc.size() - 65519);
    std::vector<uint8_t> combined = MakeApp2IccSegment(1, 2, first_half);
    const std::vector<uint8_t> second_seg =
        MakeApp2IccSegment(2, 2, second_half);
    combined.insert(combined.end(), second_seg.begin(), second_seg.end());
    return combined;
  }
  if (icc_mode == 3) {
    // nChunkLength < 16 -> nICCChunkLength < 0 error.
    static constexpr std::string_view kIccHeader = "ICC_PROFILE";
    std::vector<uint8_t> payload(kIccHeader.begin(), kIccHeader.end());
    payload.push_back('\0');
    return MakeMarkerSegment(0xE2, payload);
  }
  const std::array<uint8_t, 4> small_body = {0x11, 0x22, 0x33, 0x44};
  if (icc_mode == 4) {
    std::vector<uint8_t> first = MakeApp2IccSegment(1, 2, small_body);
    const std::vector<uint8_t> second = MakeApp2IccSegment(2, 3, small_body);
    first.insert(first.end(), second.begin(), second.end());
    return first;
  }
  if (icc_mode == 5) {
    return MakeApp2IccSegment(0, 1, small_body);
  }
  if (icc_mode == 6) {
    return MakeApp2IccSegment(2, 1, small_body);
  }
  if (icc_mode == 7) {
    std::vector<uint8_t> first = MakeApp2IccSegment(1, 2, small_body);
    const std::vector<uint8_t> second = MakeApp2IccSegment(1, 2, small_body);
    first.insert(first.end(), second.begin(), second.end());
    return first;
  }
  return MakeApp2IccSegment(1, 2, small_body);
}

std::vector<uint8_t> BuildFlirSegments(bool little_endian, bool byte_swap_512,
                                       bool humidity_pct, bool negative_tz,
                                       bool as_png,
                                       std::span<const uint8_t> raw_pixels) {
  std::vector<uint8_t> flir(1664, 0);
  std::memcpy(flir.data(), "FFF\0FuzzCreator\0", 16);

  WriteUIntToSpan<uint32_t>(flir, 20, 100, little_endian);
  WriteUIntToSpan<uint32_t>(flir, 24, 64, little_endian);
  WriteUIntToSpan<uint32_t>(flir, 28, 7, little_endian);

  auto set_dir = [&](int idx, uint16_t type, uint32_t off, uint32_t len) {
    const size_t base = 64 + static_cast<size_t>(idx) * 32;
    WriteUIntToSpan<uint16_t>(flir, base + 0, type, little_endian);
    WriteUIntToSpan<uint32_t>(flir, base + 12, off, little_endian);
    WriteUIntToSpan<uint32_t>(flir, base + 16, len, little_endian);
  };
  set_dir(0, 0, 0, 0);
  set_dir(1, 32, 9999999, 100);
  set_dir(2, 99, 64, 4);

  const uint16_t rec_byte_order = byte_swap_512 ? 512 : 2;
  const bool rec_le = byte_swap_512 ? !little_endian : little_endian;

  const size_t cam = 288;
  set_dir(3, 32, cam, 1126);
  WriteUIntToSpan<uint16_t>(flir, cam, rec_byte_order, little_endian);
  WriteUIntToSpan<uint32_t>(flir, cam + 32, std::bit_cast<uint32_t>(0.95F),
                            rec_le);
  WriteUIntToSpan<uint32_t>(flir, cam + 36, std::bit_cast<uint32_t>(2.0F),
                            rec_le);
  WriteUIntToSpan<uint32_t>(flir, cam + 40, std::bit_cast<uint32_t>(293.15F),
                            rec_le);
  WriteUIntToSpan<uint32_t>(
      flir, cam + 60, std::bit_cast<uint32_t>(humidity_pct ? 65.0F : 0.5F),
      rec_le);
  std::memcpy(flir.data() + cam + 212, "FLIR_A65\0", 9);
  WriteUIntToSpan<uint16_t>(
      flir, cam + 908, static_cast<uint16_t>(negative_tz ? -60 : 120), rec_le);

  const size_t pal = 1424;
  set_dir(4, 34, pal, 118);
  flir[pal] = 2;
  std::memcpy(flir.data() + pal + 80, "Iron\0", 5);
  flir[pal + 112] = 10;
  flir[pal + 113] = 20;
  flir[pal + 114] = 30;
  flir[pal + 115] = 40;
  flir[pal + 116] = 50;
  flir[pal + 117] = 60;

  const size_t gps = 1552;
  set_dir(5, 43, gps, 104);
  WriteUIntToSpan<uint32_t>(flir, gps, 0x01000000U, little_endian);
  std::memcpy(flir.data() + gps + 4, "0220", 4);
  flir[gps + 8] = 'N';
  flir[gps + 10] = 'W';
  WriteUIntToSpan<uint64_t>(flir, gps + 16, std::bit_cast<uint64_t>(37.42),
                            !little_endian);
  WriteUIntToSpan<uint64_t>(flir, gps + 24, std::bit_cast<uint64_t>(-122.08),
                            !little_endian);

  const size_t raw = 1664;
  if (as_png) {
    GDALRegister_PNG();
    GDALDriver* png_driver = GetGDALDriverManager()->GetDriverByName("PNG");
    std::vector<uint8_t> png_bytes;
    if (png_driver != nullptr) {
      auto mem_ds = std::unique_ptr<GDALDataset>(
          MEMDataset::Create("", 2, 2, 1, GDT_UInt16, nullptr));
      std::array<uint16_t, 4> values = {1000, 2000, 3000, 4000};
      if (mem_ds != nullptr && mem_ds->GetRasterBand(1)->RasterIO(
                                   GF_Write, 0, 0, 2, 2, values.data(), 2, 2,
                                   GDT_UInt16, 0, 0, nullptr) == CE_None) {
        const std::string tmp_png =
            VSIMemGenerateHiddenFilename("flir_thermal.png");
        absl::Cleanup unlink_tmp = [&tmp_png] { VSIUnlink(tmp_png.c_str()); };
        GDALDatasetUniquePtr created(png_driver->CreateCopy(
            tmp_png.c_str(), mem_ds.get(), FALSE, nullptr, nullptr, nullptr));
        created.reset();
        png_bytes = ReadVsiMemBytes(tmp_png);
      }
    }
    const size_t raw_rec_len = 32 + png_bytes.size();
    flir.resize(raw + raw_rec_len, 0);
    set_dir(6, 1, raw, static_cast<uint32_t>(raw_rec_len));
    WriteUIntToSpan<uint16_t>(flir, raw, rec_byte_order, little_endian);
    WriteUIntToSpan<uint16_t>(flir, raw + 2, 2, rec_le);
    WriteUIntToSpan<uint16_t>(flir, raw + 4, 2, rec_le);
    if (!png_bytes.empty()) {
      std::memcpy(flir.data() + raw + 32, png_bytes.data(), png_bytes.size());
    }
  } else {
    const size_t raw_rec_len = 32 + raw_pixels.size();
    flir.resize(raw + raw_rec_len, 0);
    set_dir(6, 1, raw, static_cast<uint32_t>(raw_rec_len));
    WriteUIntToSpan<uint16_t>(flir, raw, rec_byte_order, little_endian);
    WriteUIntToSpan<uint16_t>(flir, raw + 2, 4, rec_le);
    WriteUIntToSpan<uint16_t>(flir, raw + 4, 2, rec_le);
    for (size_t idx = 0; idx + 1 < raw_pixels.size(); idx += 2) {
      const uint16_t sample = static_cast<uint16_t>(raw_pixels[idx]) |
                              (static_cast<uint16_t>(raw_pixels[idx + 1]) << 8);
      WriteUIntToSpan<uint16_t>(flir, raw + 32 + idx, sample, rec_le);
    }
  }

  const size_t split = flir.size() / 2;
  auto make_flir_seg = [](int chunk_idx, std::span<const uint8_t> part) {
    std::vector<uint8_t> payload = {
        'F', 'L', 'I', 'R', '\0', 0x01, static_cast<uint8_t>(chunk_idx), 0x02};
    payload.insert(payload.end(), part.begin(), part.end());
    return MakeMarkerSegment(0xE1, payload);
  };
  std::vector<uint8_t> segments =
      make_flir_seg(0, std::span<const uint8_t>(flir.data(), split));
  const std::vector<uint8_t> second = make_flir_seg(
      1, std::span<const uint8_t>(flir.data() + split, flir.size() - split));
  segments.insert(segments.end(), second.begin(), second.end());
  return segments;
}

std::vector<uint8_t> BuildDjiExifSegment() {
  std::vector<uint8_t> tiff = {'I', 'I', 42, 0, 8, 0, 0, 0};
  AppendUInt<uint16_t>(tiff, 1, true);
  AppendUInt<uint16_t>(tiff, 0x010F, true);
  AppendUInt<uint16_t>(tiff, TIFF_ASCII, true);
  AppendUInt<uint32_t>(tiff, 4, true);
  tiff.insert(tiff.end(), {'D', 'J', 'I', '\0'});
  AppendUInt<uint32_t>(tiff, 0, true);
  std::vector<uint8_t> payload = {'E', 'x', 'i', 'f', '\0', '\0'};
  payload.insert(payload.end(), tiff.begin(), tiff.end());
  return MakeMarkerSegment(0xE1, payload);
}

std::vector<uint8_t> AppendMaskTrailer(std::span<const uint8_t> jpeg, int width,
                                       int height, bool msb_order,
                                       bool split_mid_byte, bool same_rows) {
  const size_t row_bits = static_cast<size_t>(width);
  const size_t total_bits = row_bits * static_cast<size_t>(height);
  const size_t bit_buf_size = static_cast<size_t>(height) * ((width + 7) / 8);
  std::vector<uint8_t> packed(bit_buf_size, 0);
  const int split_x =
      split_mid_byte ? std::min(3, std::max(1, width - 1)) : std::min(8, width);
  for (int y = 0; y < height; ++y) {
    const int row_split = same_rows ? split_x : std::min(width, split_x + 2);
    for (int x = 0; x < width; ++x) {
      const bool valid = (x < row_split);
      if (!valid) {
        continue;
      }
      const size_t bit_index = static_cast<size_t>(y) * row_bits + x;
      if (bit_index >= total_bits) {
        continue;
      }
      if (msb_order) {
        packed[bit_index >> 3] |=
            static_cast<uint8_t>(0x1 << (7 - (bit_index & 7)));
      } else {
        packed[bit_index >> 3] |= static_cast<uint8_t>(0x1 << (bit_index & 7));
      }
    }
  }
  std::vector<uint8_t> compressed(std::max<size_t>(64, packed.size() + 64));
  size_t comp_size = 0;
  if (CPLZLibDeflate(packed.data(), packed.size(), -1, compressed.data(),
                     compressed.size(), &comp_size) == nullptr) {
    return std::vector<uint8_t>(jpeg.begin(), jpeg.end());
  }
  compressed.resize(comp_size);
  std::vector<uint8_t> output(jpeg.begin(), jpeg.end());
  output.insert(output.end(), compressed.begin(), compressed.end());
  AppendLittleEndian32(output, static_cast<uint32_t>(jpeg.size()));
  return output;
}

void ExerciseMetadataAndGeoAccessors(GDALDataset* dataset) {
  (void)dataset->GetMetadataItem("JPEG_QUALITY", "IMAGE_STRUCTURE");
  (void)dataset->GetMetadataItem("INTERLEAVE", "IMAGE_STRUCTURE");
  (void)dataset->GetMetadata("IMAGE_STRUCTURE");
  (void)dataset->GetMetadata("");
  // Second call hits bHasReadEXIFMetadata / bHasReadImageStructureMetadata
  // cache.
  (void)dataset->GetMetadata("");
  (void)dataset->GetMetadata("EXIF");
  (void)dataset->GetMetadata("xml:XMP");
  (void)dataset->GetMetadata("xml:XMP");
  (void)dataset->GetMetadata("COLOR_PROFILE");
  (void)dataset->GetMetadata("SUBDATASETS");
  (void)dataset->GetMetadata("DERIVED_SUBDATASETS");
  (void)dataset->GetMetadata("FLIR");
  (void)dataset->GetMetadata("DJI");

  StringListPtr domains(dataset->GetMetadataDomainList(), CSLDestroy);
  StringListPtr file_list(dataset->GetFileList(), CSLDestroy);

  GDALGeoTransform geotransform;
  (void)dataset->GetGeoTransform(geotransform);
  (void)dataset->GetGCPCount();
  (void)dataset->GetGCPSpatialRef();
  (void)dataset->GetGCPs();
  (void)dataset->GetSpatialRef();
  (void)dataset->GetSpatialRef();

  const int band_count = dataset->GetRasterCount();
  for (int band_idx = 1; band_idx <= band_count; ++band_idx) {
    GDALRasterBand* band = dataset->GetRasterBand(band_idx);
    if (band == nullptr) {
      continue;
    }
    (void)band->GetColorInterpretation();
    const GDALSuggestedBlockAccessPattern pattern =
        band->GetSuggestedBlockAccessPattern();
    EXPECT_TRUE(pattern == GSBAP_TOP_TO_BOTTOM || pattern == GSBAP_UNKNOWN);
  }
}

bool IsLosslessDatasetOrBytes(GDALDataset* dataset,
                              std::string_view raw_bytes = {}) {
  if (dataset != nullptr) {
    const char* rev = dataset->GetMetadataItem("COMPRESSION_REVERSIBILITY",
                                               "IMAGE_STRUCTURE");
    if (rev != nullptr && EQUAL(rev, "LOSSLESS")) {
      return true;
    }
  }
  for (size_t idx = 0; idx + 1 < raw_bytes.size(); ++idx) {
    if (static_cast<uint8_t>(raw_bytes[idx]) == 0xFF) {
      const uint8_t marker = static_cast<uint8_t>(raw_bytes[idx + 1]);
      if (marker == 0xC3 || marker == 0xC7 || marker == 0xCB ||
          marker == 0xCF || marker == 0xF7 || marker == 0xF8) {
        return true;
      }
    }
  }
  return false;
}

void ExerciseBoundedReadModes(GDALDataset* dataset, uint8_t read_mode,
                              bool skip_overview_reads = false,
                              bool allow_build_overviews = true) {
  const int width = dataset->GetRasterXSize();
  const int height = dataset->GetRasterYSize();
  const int bands = dataset->GetRasterCount();
  if (width <= 0 || height <= 0 || bands <= 0 || bands > 4 ||
      width > kMaxRawReadDimension || height > kMaxRawReadDimension ||
      static_cast<int64_t>(width) * height * bands > kMaxRawReadPixels) {
    return;
  }

  GDALRasterBand* first_band = dataset->GetRasterBand(1);
  if (first_band == nullptr) {
    return;
  }
  const GDALDataType data_type = first_band->GetRasterDataType();
  const int word_size = GDALGetDataTypeSizeBytes(data_type);

  // Bounded mask band check (only when image dimensions are within limits so
  // DecompressMask cannot allocate > 8 KB).
  (void)first_band->GetMaskFlags();
  GDALRasterBand* mask_band = first_band->GetMaskBand();
  if (mask_band != nullptr &&
      static_cast<int64_t>(width) * height <= kMaxRawReadPixels) {
    std::vector<uint8_t> mask_buffer(static_cast<size_t>(width) * height, 0);
    (void)mask_band->RasterIO(GF_Read, 0, 0, width, height, mask_buffer.data(),
                              width, height, GDT_Byte, 0, 0, nullptr);
  }

  // Bounded overview check.
  // TODO(schwehr): Upstream JPGDatasetCommon::InitInternalOverviews
  // (jpgdataset.cpp:2033-2131) opens scaled overviews (nScaleFactor >= 2)
  // even on lossless SOF3/JPEG-LS streams where libjpeg ignores scale_denom,
  // overflowing m_pabyScanline (jpgdataset.cpp:2360, 3294-3296). Skip overview
  // reads when lossless until upstream disables scaled overviews for lossless.
  const int overview_count = first_band->GetOverviewCount();
  EXPECT_EQ(nullptr, first_band->GetOverview(-1));
  EXPECT_EQ(nullptr, first_band->GetOverview(overview_count));
  if (overview_count > 0 && !skip_overview_reads) {
    GDALRasterBand* overview_band = first_band->GetOverview(0);
    if (overview_band != nullptr) {
      const int ovr_w = overview_band->GetXSize();
      const int ovr_h = overview_band->GetYSize();
      if (ovr_w > 0 && ovr_h > 0 &&
          static_cast<int64_t>(ovr_w) * ovr_h <= kMaxRawReadPixels) {
        std::vector<uint8_t> ovr_buffer(
            static_cast<size_t>(ovr_w) * ovr_h * word_size, 0);
        (void)overview_band->RasterIO(GF_Read, 0, 0, ovr_w, ovr_h,
                                      ovr_buffer.data(), ovr_w, ovr_h,
                                      data_type, 0, 0, nullptr);
      }
    }
  }

  switch (read_mode % 5) {
    case 0: {
      std::vector<uint8_t> pixel_buffer(
          static_cast<size_t>(width) * height * bands * word_size, 0);
      (void)dataset->RasterIO(
          GF_Read, 0, 0, width, height, pixel_buffer.data(), width, height,
          data_type, bands, nullptr, static_cast<GSpacing>(bands) * word_size,
          static_cast<GSpacing>(width) * bands * word_size, word_size, nullptr);
      break;
    }
    case 1: {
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
      break;
    }
    case 2: {
      int block_x_size = 0;
      int block_y_size = 0;
      first_band->GetBlockSize(&block_x_size, &block_y_size);
      if (block_x_size > 0 && block_y_size == 1 && block_x_size == width &&
          height >= 1) {
        std::vector<uint8_t> row_buffer(
            static_cast<size_t>(block_x_size) * word_size, 0);
        if (height > 1) {
          (void)first_band->ReadBlock(0, height - 1, row_buffer.data());
        }
        (void)dataset->FlushCache(false);
        (void)first_band->ReadBlock(0, 0, row_buffer.data());
      }
      break;
    }
    case 3: {
      std::vector<int> band_map(bands);
      for (int idx = 0; idx < bands; ++idx) {
        band_map[idx] = idx + 1;
      }
      (void)dataset->GetCompressionFormats(0, 0, width, height, bands,
                                           band_map.data());
      void* compressed_buf = nullptr;
      size_t compressed_size = 0;
      char* detailed_format = nullptr;
      if (dataset->ReadCompressedData(
              "JPEG", 0, 0, width, height, bands, band_map.data(),
              &compressed_buf, &compressed_size, &detailed_format) == CE_None) {
        VSIFree(compressed_buf);
      }
      VSIFree(detailed_format);
      break;
    }
    default: {
      if (allow_build_overviews && width <= kMaxOverviewBuildDimension &&
          height <= kMaxOverviewBuildDimension) {
        int level = 2;
        (void)dataset->BuildOverviews("NEAREST", 1, &level, 0, nullptr, nullptr,
                                      nullptr);
      }
      break;
    }
  }
}

bool ExpectedIdentifyContract(std::string_view connection,
                              std::string_view raw_bytes) {
  if (connection.size() >= 13 &&
      EQUALN(connection.data(), "JPEG_SUBFILE:", 13)) {
    return true;
  }
  if (connection.starts_with("JPEG:")) {
    return true;
  }
  if (raw_bytes.size() < 10) {
    return false;
  }
  const uint8_t b0 = static_cast<uint8_t>(raw_bytes[0]);
  const uint8_t b1 = static_cast<uint8_t>(raw_bytes[1]);
  const uint8_t b2 = static_cast<uint8_t>(raw_bytes[2]);
  if (b0 != 0xFF || b1 != 0xD8 || b2 != 0xFF) {
    return false;
  }
  std::string lower(connection);
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char ch) { return std::tolower(ch); });
  if (lower.ends_with(".hgt") || lower.ends_with(".hgt.gz") ||
      lower.ends_with(".hgt.zip")) {
    return false;
  }
  return true;
}

std::string_view StripLeadingSpacesAndTabs(std::string_view value) {
  while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
    value.remove_prefix(1);
  }
  return value;
}

TEST(JpgDatasetFuzzTest, DriverMetadataAndOpenRejections) {
  RegisterJpegAndSupportingDrivers();
  GDALRegister_JPEG();  // Idempotent second call.

  GDALDriver* driver = GetGDALDriverManager()->GetDriverByName("JPEG");
  ASSERT_NE(nullptr, driver);
  EXPECT_STREQ("JPEG JFIF", driver->GetMetadataItem(GDAL_DMD_LONGNAME));
  const char* creation_options =
      driver->GetMetadataItem(GDAL_DMD_CREATIONOPTIONLIST);
  ASSERT_NE(nullptr, creation_options);
  EXPECT_THAT(creation_options, HasSubstr("LOSSLESS_COPY"));
  EXPECT_NE(nullptr, driver->GetMetadata());

  GDALDriver standalone_driver;
  JPEGDriverSetCommonMetadata(&standalone_driver);
  EXPECT_STREQ("JPEG", standalone_driver.GetDescription());
  EXPECT_STREQ("YES", standalone_driver.GetMetadataItem(
                          "LOSSLESS_JPEG_SUPPORTED", "JPEG"));

  WithQuietHandler quiet;
  CPLErrorReset();
  GDALOpenInfo update_info("JPEG_SUBFILE:0,10,/vsimem/does_not_exist.jpg",
                           GDAL_OF_UPDATE, nullptr);
  EXPECT_EQ(nullptr, JPGDatasetCommon::Open(&update_info));
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());

  // Exercise JPEGDatasetIsJPEGLS markers and JPEGDriverIdentify .hgt rejects.
  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_dir = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  constexpr std::array<uint8_t, 12> kBadMarkerHeader = {
      0xFF, 0xD8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  const std::string bad_marker_path = std::format("{}/non_marker.jpg", vsi_dir);
  ASSERT_TRUE(WriteVsiMemBytes(bad_marker_path, kBadMarkerHeader));
  GDALOpenInfo bad_marker_info(bad_marker_path.c_str(), GDAL_OF_READONLY);
  EXPECT_FALSE(JPEGDatasetIsJPEGLS(&bad_marker_info));

  for (uint8_t marker :
       std::to_array<uint8_t>({0xF7, 0xF8, 0xC3, 0xC7, 0xCB, 0xCF})) {
    const std::array<uint8_t, 12> ls_hdr = {0xFF, 0xD8, 0xFF, marker,
                                            0x00, 0x06, 0x08, 0x00,
                                            0x01, 0x00, 0x01, 0x01};
    const std::string ls_path =
        std::format("{}/jpegls_probe_{:02x}.jpg", vsi_dir, marker);
    ASSERT_TRUE(WriteVsiMemBytes(ls_path, ls_hdr));
    GDALOpenInfo ls_info(ls_path.c_str(), GDAL_OF_READONLY);
    EXPECT_TRUE(JPEGDatasetIsJPEGLS(&ls_info));
  }

  constexpr std::array<uint8_t, 10> kJpegHdr = {0xFF, 0xD8, 0xFF, 0xE0, 0x00,
                                                0x08, 0x00, 0x00, 0x00, 0x00};
  for (std::string_view hgt_name :
       {"tile.hgt", "tile.hgt.gz", "tile.hgt.zip"}) {
    const std::string hgt_path = std::format("{}/{}", vsi_dir, hgt_name);
    ASSERT_TRUE(WriteVsiMemBytes(hgt_path, kJpegHdr));
    GDALOpenInfo hgt_info(hgt_path.c_str(), GDAL_OF_READONLY);
    EXPECT_EQ(FALSE, JPEGDriverIdentify(&hgt_info));
  }

  // Exercise corrupt JPEG_SUBFILE and JPEG: subdataset error paths.
  for (const char* bad_conn : {
           "JPEG_SUBFILE:Q1",
           "JPEG_SUBFILE:10",
           "JPEG_SUBFILE:0,10",
           "JPEG_SUBFILE:Q1,0,10",
           "JPEG:bad_subdataset",
           "JPEG:\"/vsimem/does_not_exist.jpg\":FLIR_RAW_THERMAL_IMAGE",
       }) {
    GDALOpenInfo bad_info(bad_conn, GDAL_OF_READONLY, nullptr);
    EXPECT_EQ(nullptr, JPGDatasetCommon::Open(&bad_info));
  }
}

TEST(JpgDatasetFuzzTest, ReadCompressedDataPamGcpSrsAndWorldfile) {
  RegisterJpegAndSupportingDrivers();
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_dir = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  const std::string plain_path = std::format("{}/plain.jpg", vsi_dir);
  ASSERT_TRUE(WriteVsiMemFile(plain_path, kBaselineOnePixelJpeg));
  ASSERT_TRUE(WriteVsiMemFile(std::format("{}/plain.wld", vsi_dir),
                              "1.0\n0.0\n0.0\n-1.0\n0.0\n0.0\n"));
  {
    const std::string bad_flir =
        std::format("JPEG:\"{}\":FLIR_RAW_THERMAL_IMAGE", plain_path);
    GDALOpenInfo bad_flir_info(bad_flir.c_str(), GDAL_OF_READONLY, nullptr);
    EXPECT_EQ(nullptr, JPGDatasetCommon::Open(&bad_flir_info));

    const std::string bad_dji =
        std::format("JPEG:\"{}\":DJI_RAW_THERMAL_IMAGE", plain_path);
    GDALOpenInfo bad_dji_info(bad_dji.c_str(), GDAL_OF_READONLY, nullptr);
    EXPECT_EQ(nullptr, JPGDatasetCommon::Open(&bad_dji_info));

    CPLStringList no_ovr_opts;
    no_ovr_opts.SetNameValue("USE_INTERNAL_OVERVIEWS", "NO");
    GDALOpenInfo no_ovr_info(plain_path.c_str(), GDAL_OF_READONLY, nullptr);
    no_ovr_info.papszOpenOptions = no_ovr_opts.List();
    GDALDatasetUniquePtr no_ovr_ds(JPGDatasetCommon::Open(&no_ovr_info));
    ASSERT_NE(nullptr, no_ovr_ds.get());
    EXPECT_EQ(0, no_ovr_ds->GetRasterBand(1)->GetOverviewCount());
    EXPECT_EQ(nullptr, no_ovr_ds->GetRasterBand(1)->GetOverview(0));
  }
  {
    CPLConfigOptionSetter pam_setter("GDAL_PAM_ENABLED", "YES", false);
    GDALOpenInfo plain_info(plain_path.c_str(), GDAL_OF_READONLY, nullptr);
    GDALDatasetUniquePtr plain_ds(JPGDatasetCommon::Open(&plain_info));
    ASSERT_NE(nullptr, plain_ds.get());
    StringListPtr file_list(plain_ds->GetFileList(), CSLDestroy);
    EXPECT_GE(file_list.get() ? CSLCount(file_list.get()) : 0, 2);

    int band_map = 1;
    void* compressed_buffer = nullptr;
    size_t compressed_size = 0;
    EXPECT_EQ(CE_Failure, plain_ds->ReadCompressedData(
                              "JPEG;extra", 0, 0, 1, 1, 1, &band_map,
                              &compressed_buffer, &compressed_size, nullptr));
    std::array<uint8_t, 8> tiny_buffer{};
    void* preallocated_tiny = tiny_buffer.data();
    size_t tiny_size = tiny_buffer.size();
    EXPECT_EQ(CE_Failure, plain_ds->ReadCompressedData(
                              "JPEG", 0, 0, 1, 1, 1, &band_map,
                              &preallocated_tiny, nullptr, nullptr));
    EXPECT_EQ(CE_Failure, plain_ds->ReadCompressedData(
                              "JPEG", 0, 0, 1, 1, 1, &band_map,
                              &preallocated_tiny, &tiny_size, nullptr));
    std::vector<uint8_t> large_buffer(4096, 0);
    void* preallocated_large = large_buffer.data();
    size_t large_size = large_buffer.size();
    EXPECT_EQ(CE_None, plain_ds->ReadCompressedData(
                           "JPEG", 0, 0, 1, 1, 1, &band_map,
                           &preallocated_large, &large_size, nullptr));

    // PAM GCP + SRS round-trip to cover PAM branches in JPGDatasetCommon.
    std::array<GDAL_GCP, 2> gcps{};
    GDALInitGCPs(2, gcps.data());
    gcps[0].dfGCPX = 1.0;
    gcps[0].dfGCPY = 2.0;
    gcps[1].dfGCPPixel = 1.0;
    gcps[1].dfGCPX = 3.0;
    gcps[1].dfGCPY = 4.0;
    OGRSpatialReference gcp_srs;
    gcp_srs.importFromEPSG(4326);
    plain_ds->SetGCPs(2, gcps.data(), &gcp_srs);
    GDALDeinitGCPs(2, gcps.data());
    plain_ds.reset();

    GDALOpenInfo pam_info(plain_path.c_str(), GDAL_OF_READONLY, nullptr);
    GDALDatasetUniquePtr pam_ds(JPGDatasetCommon::Open(&pam_info));
    if (pam_ds != nullptr) {
      EXPECT_EQ(2, pam_ds->GetGCPCount());
      EXPECT_NE(nullptr, pam_ds->GetGCPSpatialRef());
      EXPECT_NE(nullptr, pam_ds->GetGCPs());
      EXPECT_EQ(nullptr, pam_ds->GetSpatialRef());
    }

    const std::string pam_srs_path = std::format("{}/pam_srs.jpg", vsi_dir);
    ASSERT_TRUE(WriteVsiMemFile(pam_srs_path, kBaselineOnePixelJpeg));
    {
      GDALOpenInfo srs_write_info(pam_srs_path.c_str(), GDAL_OF_READONLY,
                                  nullptr);
      GDALDatasetUniquePtr srs_write_ds(
          JPGDatasetCommon::Open(&srs_write_info));
      if (srs_write_ds != nullptr) {
        srs_write_ds->SetSpatialRef(&gcp_srs);
      }
    }
    GDALOpenInfo srs_read_info(pam_srs_path.c_str(), GDAL_OF_READONLY, nullptr);
    GDALDatasetUniquePtr srs_read_ds(JPGDatasetCommon::Open(&srs_read_info));
    if (srs_read_ds != nullptr) {
      EXPECT_NE(nullptr, srs_read_ds->GetSpatialRef());
    }
  }
}

TEST(JpgDatasetFuzzTest, LosslessCopyStripsExifXmpAndAppendsAlphaMask) {
  GDALDriver* driver = GetRegisteredJpegDriver();
  ASSERT_NE(nullptr, driver);
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_dir = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  class StubCompressedJpegDataset final : public GDALDataset {
   public:
    explicit StubCompressedJpegDataset(std::vector<uint8_t> blob)
        : blob_(std::move(blob)) {
      nRasterXSize = 4;
      nRasterYSize = 4;
      for (int band_idx = 1; band_idx <= 4; ++band_idx) {
        SetBand(band_idx, new StubAlphaBand(band_idx));
      }
      SetMetadataItem("EXIF_Make", "StubCam");
      SetMetadataItem(
          "xml:XMP",
          "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF "
          "xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\"/>"
          "</x:xmpmeta>",
          "xml:XMP");
    }

    CPLErr ReadCompressedData(const char* pszFormat, int /*nXOff*/,
                              int /*nYOff*/, int /*nXSize*/, int /*nYSize*/,
                              int /*nBandCount*/, const int* /*panBandList*/,
                              void** ppBuffer, size_t* pnBufferSize,
                              char** /*ppszDetailedFormat*/) override {
      if (!EQUAL(pszFormat, "JPEG")) {
        return CE_Failure;
      }
      if (ppBuffer != nullptr) {
        *ppBuffer = VSIMalloc(blob_.size());
        std::memcpy(*ppBuffer, blob_.data(), blob_.size());
      }
      if (pnBufferSize != nullptr) {
        *pnBufferSize = blob_.size();
      }
      return CE_None;
    }

   private:
    class StubAlphaBand final : public GDALRasterBand {
     public:
      explicit StubAlphaBand(int band_idx) {
        nBand = band_idx;
        eDataType = GDT_Byte;
        nRasterXSize = 4;
        nRasterYSize = 4;
        nBlockXSize = 4;
        nBlockYSize = 1;
      }
      GDALColorInterp GetColorInterpretation() override {
        return (nBand == 4) ? GCI_AlphaBand : GCI_GrayIndex;
      }

     protected:
      CPLErr IReadBlock(int /*nBlockXOff*/, int /*nBlockYOff*/,
                        void* pImage) override {
        std::memset(pImage, 200, 4);
        return CE_None;
      }
    };

    std::vector<uint8_t> blob_;
  };

  std::vector<uint8_t> blob =
      EncodeJpegInMemory(4, 4, 3, JCS_RGB, JCS_YCbCr, 85, false, false, false,
                         1, MakePixels(4, 4, 3, {}));
  blob = InjectAfterSoi(blob, BuildExifSegmentFromMode(1, 1, 0, {}));
  blob = InjectAfterSoi(blob, BuildXmpSegmentFromMode(1));
  StubCompressedJpegDataset stub_src(std::move(blob));
  const std::string lossless_out = std::format("{}/stub_lossless.jpg", vsi_dir);
  CPLStringList opts;
  opts.SetNameValue("LOSSLESS_COPY", "YES");
  GDALDatasetUniquePtr copied(driver->CreateCopy(
      lossless_out.c_str(), &stub_src, FALSE, opts.List(), nullptr, nullptr));
  ASSERT_NE(nullptr, copied.get());
  EXPECT_EQ(3, copied->GetRasterCount());
  EXPECT_EQ(GMF_PER_DATASET, copied->GetRasterBand(1)->GetMaskFlags());
  EXPECT_STREQ("StubCam", copied->GetMetadataItem("EXIF_Make"));
  EXPECT_NE(nullptr, copied->GetMetadata("xml:XMP"));
}

TEST(JpgDatasetFuzzTest, ProgressiveMemoryLimitExceedsThreshold) {
  RegisterJpegAndSupportingDrivers();
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_dir = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  // Unset JPEGMEM config option so GDAL enforces its 500 MB threshold, and
  // patch SOF2 (0xFF 0xC2) dimensions to 24576 x 24576 (~1.21 GB required).
  CPLConfigOptionSetter jpegmem_cfg("JPEGMEM", nullptr, false);
  std::vector<uint8_t> huge_prog = EncodeJpegInMemory(
      32, 32, 1, JCS_GRAYSCALE, JCS_GRAYSCALE, 75, /*progressive=*/true, false,
      false, 1, std::vector<uint8_t>(32 * 32, 64));
  for (size_t idx = 0; idx + 8 < huge_prog.size(); ++idx) {
    if (huge_prog[idx] == 0xFF && huge_prog[idx + 1] == 0xC2) {
      huge_prog[idx + 5] = 0x60;
      huge_prog[idx + 6] = 0x00;
      huge_prog[idx + 7] = 0x60;
      huge_prog[idx + 8] = 0x00;
      break;
    }
  }
  const std::string prog_path = std::format("{}/huge_prog.jpg", vsi_dir);
  ASSERT_TRUE(WriteVsiMemBytes(prog_path, huge_prog));
  GDALOpenInfo prog_info(prog_path.c_str(), GDAL_OF_READONLY, nullptr);
  GDALDatasetUniquePtr prog_ds(JPGDatasetCommon::Open(&prog_info));
  ASSERT_NE(nullptr, prog_ds.get());
  std::vector<uint8_t> row_buffer(24576, 0);
  EXPECT_EQ(CE_Failure, prog_ds->GetRasterBand(1)->RasterIO(
                            GF_Read, 0, 0, 24576, 1, row_buffer.data(), 24576,
                            1, GDT_Byte, 0, 0, nullptr));
  EXPECT_THAT(CPLGetLastErrorMsg(),
              HasSubstr("GDAL_ALLOW_LARGE_LIBJPEG_MEM_ALLOC"));
}

TEST(JpgDatasetFuzzTest, ThumbnailDimensionClampAndDjiThermalHeuristics) {
  GDALDriver* driver = GetRegisteredJpegDriver();
  ASSERT_NE(nullptr, driver);
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_dir = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  // Exercise EXIF_THUMBNAIL degenerate 1-pixel scaling clamp (nOvrWidth/Height
  // == 0 -> 1).
  for (const auto& [width, height, tw_opt, th_opt] :
       std::to_array<std::tuple<int, int, const char*, const char*>>(
           {{48, 1, "THUMBNAIL_WIDTH=4", nullptr},
            {1, 48, "THUMBNAIL_HEIGHT=4", nullptr}})) {
    std::unique_ptr<GDALDataset> thin(
        MEMDataset::Create("", width, height, 3, GDT_Byte, nullptr));
    ASSERT_NE(nullptr, thin.get());
    CPLStringList opts;
    opts.SetNameValue("EXIF_THUMBNAIL", "YES");
    opts.AddString(tw_opt);
    if (th_opt != nullptr) {
      opts.AddString(th_opt);
    }
    const std::string output_path =
        std::format("{}/thin_{}x{}.jpg", vsi_dir, width, height);
    GDALDatasetUniquePtr created(driver->CreateCopy(
        output_path.c_str(), thin.get(), FALSE, opts.List(), nullptr, nullptr));
    EXPECT_NE(nullptr, created.get());
  }

  // DJI 640x512x2 M4T heuristic: patch SOF0 dimensions to 1280x1024 on a tiny
  // JPEG and assemble 20 APP3 segments in O(N).
  {
    std::vector<uint8_t> m4t_img(kBaselineOnePixelJpeg.begin(),
                                 kBaselineOnePixelJpeg.end());
    for (size_t idx = 2; idx + 8 < m4t_img.size(); ++idx) {
      if (m4t_img[idx] == 0xFF && m4t_img[idx + 1] == 0xC0) {
        m4t_img[idx + 5] = 0x04;
        m4t_img[idx + 6] = 0x00;  // height = 1024
        m4t_img[idx + 7] = 0x05;
        m4t_img[idx + 8] = 0x00;  // width = 1280
        break;
      }
    }
    const std::vector<uint8_t> dji_exif = BuildDjiExifSegment();
    const std::vector<uint8_t> app3_chunk(32768, 0x22);
    const std::vector<uint8_t> app3_seg = MakeMarkerSegment(0xE3, app3_chunk);
    std::vector<uint8_t> assembled;
    assembled.reserve(m4t_img.size() + dji_exif.size() + 20 * app3_seg.size());
    assembled.insert(assembled.end(), m4t_img.begin(), m4t_img.begin() + 2);
    assembled.insert(assembled.end(), dji_exif.begin(), dji_exif.end());
    for (int chunk_idx = 0; chunk_idx < 20; ++chunk_idx) {
      assembled.insert(assembled.end(), app3_seg.begin(), app3_seg.end());
    }
    assembled.insert(assembled.end(), m4t_img.begin() + 2, m4t_img.end());

    const std::string m4t_path = std::format("{}/dji_m4t.jpg", vsi_dir);
    ASSERT_TRUE(WriteVsiMemBytes(m4t_path, assembled));
    GDALOpenInfo m4t_info(m4t_path.c_str(), GDAL_OF_READONLY, nullptr);
    GDALDatasetUniquePtr m4t_ds(JPGDatasetCommon::Open(&m4t_info));
    ASSERT_NE(nullptr, m4t_ds.get());
    EXPECT_STREQ("640", m4t_ds->GetMetadataItem("RawThermalImageWidth", "DJI"));
    EXPECT_STREQ("512",
                 m4t_ds->GetMetadataItem("RawThermalImageHeight", "DJI"));

    // Oversized dimensions (> 10000*10000*2) triggering DJI safety reject.
    std::vector<uint8_t> huge_hdr =
        BuildSofPrecisionJpeg(/*marker=*/0xC0, /*precision=*/8);
    // Patch SOF0 width/height to 12000 x 12000 (skip SOF marker + len + prec).
    for (size_t idx = 2; idx + 8 < huge_hdr.size(); ++idx) {
      if (huge_hdr[idx] == 0xFF && huge_hdr[idx + 1] == 0xC0) {
        huge_hdr[idx + 5] = (12000 >> 8) & 0xFF;
        huge_hdr[idx + 6] = 12000 & 0xFF;
        huge_hdr[idx + 7] = (12000 >> 8) & 0xFF;
        huge_hdr[idx + 8] = 12000 & 0xFF;
        break;
      }
    }
    const std::array<uint8_t, 4> small_e3 = {1, 2, 3, 4};
    huge_hdr = InjectAfterSoi(huge_hdr, MakeMarkerSegment(0xE3, small_e3));
    huge_hdr = InjectAfterSoi(huge_hdr, dji_exif);
    const std::string huge_path = std::format("{}/dji_huge.jpg", vsi_dir);
    ASSERT_TRUE(WriteVsiMemBytes(huge_path, huge_hdr));
    GDALOpenInfo huge_info(huge_path.c_str(), GDAL_OF_READONLY, nullptr);
    GDALDatasetUniquePtr huge_ds(JPGDatasetCommon::Open(&huge_info));
    if (huge_ds != nullptr) {
      EXPECT_EQ(nullptr, huge_ds->GetMetadata("DJI"));
    }
  }
}

void OpenRawJpegDoesNotCrash(std::string_view raw_jpeg_bytes,
                             const RawJpegFuzzOptions& options) {
  RegisterJpegAndSupportingDrivers();
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  // Cap libjpeg progressive coefficient memory to 8 MB so crafted progressive
  // streams cannot allocate 500 MB per worker iteration.
  CPLConfigOptionSetter jpegmem_setter("JPEGMEM", "8M", false);
  CPLConfigOptionSetter to_rgb_setter(
      "GDAL_JPEG_TO_RGB", options.jpeg_to_rgb ? "YES" : "NO", false);
  const char* warning_mode_val = nullptr;
  if (options.warning_error_mode % 3 == 1) {
    warning_mode_val = "TRUE";
  } else if (options.warning_error_mode % 3 == 2) {
    warning_mode_val = "FALSE";
  }
  CPLConfigOptionSetter warn_err_setter("GDAL_ERROR_ON_LIBJPEG_WARNING",
                                        warning_mode_val, false);
  CPLConfigOptionSetter force_ovr_setter(
      "JPEG_FORCE_INTERNAL_OVERVIEWS",
      options.force_internal_overviews ? "YES" : "NO", false);
  CPLConfigOptionSetter read_mask_setter(
      "JPEG_READ_MASK", options.read_mask ? "YES" : "NO", false);
  static constexpr std::array<const char*, 3> kMaskOrders = {"AUTO", "LSB",
                                                             "MSB"};
  CPLConfigOptionSetter mask_order_setter(
      "JPEG_MASK_BIT_ORDER", kMaskOrders[options.mask_bit_order % 3], false);
  const char* max_scans_val = nullptr;
  if (options.max_scans_mode % 3 == 1) {
    max_scans_val = "1";
  } else if (options.max_scans_mode % 3 == 2) {
    max_scans_val = "8";
  }
  CPLConfigOptionSetter max_scans_setter("GDAL_JPEG_MAX_ALLOWED_SCAN_NUMBER",
                                         max_scans_val, false);
  CPLConfigOptionSetter pam_setter("GDAL_PAM_ENABLED",
                                   options.pam_enabled ? "YES" : "NO", false);

  std::string file_path = std::format("{}/input.jpg", vsi_dir);
  if (options.open_mode % 8 == 1) {
    file_path = std::format("{}/tiros3.wld", vsi_dir);
  } else if (options.open_mode % 8 == 2) {
    file_path = std::format("{}/_gdal_http_test.jpg", vsi_dir);
  }
  if (!WriteVsiMemFile(file_path, raw_jpeg_bytes)) {
    ADD_FAILURE() << "Failed writing /vsimem/ input file";
    return;
  }

  if (options.sidecar_bytes.has_value()) {
    static constexpr std::array<std::string_view, 5> kSidecarSuffixes = {
        ".jgw", ".jpw", ".wld", ".tab", ".aux.xml"};
    const std::string_view suffix = kSidecarSuffixes[options.sidecar_kind % 5];
    const size_t dot_pos = file_path.rfind('.');
    const std::string stem = (dot_pos == std::string::npos)
                                 ? file_path
                                 : file_path.substr(0, dot_pos);
    const std::string base_path =
        (options.sidecar_kind % 5 == 4) ? file_path : stem;
    const std::string sidecar_path = std::format("{}{}", base_path, suffix);
    if (sidecar_path != file_path &&
        !WriteVsiMemFile(sidecar_path, *options.sidecar_bytes)) {
      ADD_FAILURE() << "Failed writing sidecar file";
      return;
    }
  }

  std::string connection = file_path;
  const uint64_t clamped_offset =
      raw_jpeg_bytes.empty() ? 0
                             : (static_cast<uint64_t>(options.subfile_offset) %
                                raw_jpeg_bytes.size());
  const uint64_t clamped_size = raw_jpeg_bytes.size() - clamped_offset;
  const uint8_t open_mode = options.open_mode % 8;
  switch (open_mode) {
    case 3:
      connection = std::format("JPEG_SUBFILE:{},{},{}", clamped_offset,
                               clamped_size, file_path);
      break;
    case 4:
      connection =
          std::format("JPEG_SUBFILE:Q{},{},{},{}", options.subfile_q_level % 10,
                      clamped_offset, clamped_size, file_path);
      break;
    case 5:
      connection = std::format("JPEG:\"{}\":FLIR_RAW_THERMAL_IMAGE", file_path);
      break;
    case 6:
      connection = std::format("JPEG:\"{}\":DJI_RAW_THERMAL_IMAGE", file_path);
      break;
    case 7:
      connection = std::format("JPEG:\"{}\":UNKNOWN_SUB", file_path);
      break;
    default:
      break;
  }

  CPLStringList open_options;
  open_options.SetNameValue("USE_INTERNAL_OVERVIEWS",
                            options.use_internal_overviews ? "YES" : "NO");
  open_options.SetNameValue("APPLY_ORIENTATION",
                            options.apply_orientation ? "YES" : "NO");

  GDALOpenInfo open_info(connection.c_str(), GDAL_OF_READONLY, nullptr);
  open_info.papszOpenOptions = open_options.List();

  (void)JPEGDatasetIsJPEGLS(&open_info);
  EXPECT_EQ(ExpectedIdentifyContract(connection, raw_jpeg_bytes) ? TRUE : FALSE,
            JPEGDriverIdentify(&open_info));

  std::unique_ptr<GDALDataset> dataset(JPGDatasetCommon::Open(&open_info));
  if (dataset == nullptr) {
    return;
  }

  EXPECT_GT(dataset->GetRasterXSize(), 0);
  EXPECT_GT(dataset->GetRasterYSize(), 0);
  EXPECT_GE(dataset->GetRasterCount(), 1);
  EXPECT_LE(dataset->GetRasterCount(), 4);

  ExerciseMetadataAndGeoAccessors(dataset.get());
  // Only allow BuildOverviews on direct /vsimem/ files (not JPEG_SUBFILE: or
  // JPEG: thermal subdatasets, whose oOvManager targets paths outside vsi_dir).
  const bool allow_build_overviews = (open_mode <= 2);
  ExerciseBoundedReadModes(
      dataset.get(), options.read_mode,
      IsLosslessDatasetOrBytes(dataset.get(), raw_jpeg_bytes),
      allow_build_overviews);
  (void)dataset->Close();
}

Domain<RawJpegFuzzOptions> RawJpegFuzzOptionsDomain() {
  return StructOf<RawJpegFuzzOptions>(
      /*open_mode=*/InRange<uint8_t>(0, 7),
      /*subfile_q_level=*/InRange<uint8_t>(0, 9),
      /*subfile_offset=*/Arbitrary<uint16_t>(),
      /*sidecar_bytes=*/OptionalOf(String().WithMaxSize(512)),
      /*sidecar_kind=*/InRange<uint8_t>(0, 4),
      /*use_internal_overviews=*/Arbitrary<bool>(),
      /*apply_orientation=*/Arbitrary<bool>(),
      /*jpeg_to_rgb=*/Arbitrary<bool>(),
      /*warning_error_mode=*/InRange<uint8_t>(0, 2),
      /*force_internal_overviews=*/Arbitrary<bool>(),
      /*read_mask=*/Arbitrary<bool>(),
      /*mask_bit_order=*/InRange<uint8_t>(0, 2),
      /*max_scans_mode=*/InRange<uint8_t>(0, 2),
      /*pam_enabled=*/Arbitrary<bool>(),
      /*read_mode=*/InRange<uint8_t>(0, 4));
}

std::vector<std::tuple<std::string, RawJpegFuzzOptions>> BuildRawJpegSeeds() {
  std::vector<std::tuple<std::string, RawJpegFuzzOptions>> seeds;
  const std::string base(kBaselineOnePixelJpeg);

  seeds.emplace_back(base, RawJpegFuzzOptions{});
  seeds.emplace_back(base,
                     RawJpegFuzzOptions{
                         .open_mode = 1,
                         .sidecar_bytes = "2.5\n0.0\n0.0\n-2.5\n100.0\n200.0\n",
                         .sidecar_kind = 1,
                         .force_internal_overviews = true,
                     });
  seeds.emplace_back(
      base,
      RawJpegFuzzOptions{
          .open_mode = 2,
          .sidecar_bytes = "!table\n!version 300\nDefinition Table\n"
                           "  File \"_gdal_http_test.jpg\"\n  Type \"RASTER\"\n"
                           "  (10.0, 50.0) (0, 0) Label \"P1\",\n"
                           "  (20.0, 50.0) (100, 0) Label \"P2\",\n"
                           "  (20.0, 40.0) (100, 100) Label \"P3\",\n"
                           "  (10.0, 40.0) (0, 100) Label \"P4\"\n"
                           "  CoordSys Earth Projection 1, 104\n",
          .sidecar_kind = 3,
          .force_internal_overviews = true,
      });
  // Abbreviated NITF Q1 subfile.
  const std::vector<uint8_t> abbrev = BuildAbbreviatedSof0Jpeg();
  seeds.emplace_back(std::string(abbrev.begin(), abbrev.end()),
                     RawJpegFuzzOptions{.open_mode = 4, .subfile_q_level = 1});
  // Truncated JPEG triggering JWRN_JPEG_EOF across warning modes.
  seeds.emplace_back(
      base.substr(0, base.size() - 10),
      RawJpegFuzzOptions{.warning_error_mode = 2, .read_mode = 2});
  // Corrupt ICC profile from b/64482898.
  constexpr std::string_view kCorruptIcc(
      "\xff\xd8\xff\xc1\x00\x14\x08\x6a\x70\x67\x04\x04\x04\x34\x00\x00\x14\x00"
      "\x00\x21\x00\xc1\x14\x00\xff\xda\x00\x0e\x04\x04\x28\x00\x00\x00\x00\xc1"
      "\xda\xff\xff\xff\xff\xe2\x00\x0f\x49\x43\x43\x5f\x50\x52\x4f\x46\x49\x4c"
      "\x45\x00\x01\x01\x2f\x00",
      60);
  seeds.emplace_back(std::string(kCorruptIcc), RawJpegFuzzOptions{});
  // Compressed mask trailer seed.
  const std::vector<uint8_t> masked = AppendMaskTrailer(
      std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(base.data()),
                               base.size()),
      1, 1, /*msb_order=*/false, /*split_mid_byte=*/false, /*same_rows=*/true);
  seeds.emplace_back(std::string(masked.begin(), masked.end()),
                     RawJpegFuzzOptions{.read_mode = 3});
  seeds.emplace_back(base,
                     RawJpegFuzzOptions{.pam_enabled = true, .read_mode = 4});
  // EXIF + XMP seed for raw metadata marker mutations.
  const std::span<const uint8_t> base_span(
      reinterpret_cast<const uint8_t*>(base.data()), base.size());
  std::vector<uint8_t> exif_xmp =
      InjectAfterSoi(base_span, BuildExifSegmentFromMode(1, 6, 0, {}));
  exif_xmp = InjectAfterSoi(exif_xmp, BuildXmpSegmentFromMode(1));
  seeds.emplace_back(std::string(exif_xmp.begin(), exif_xmp.end()),
                     RawJpegFuzzOptions{.apply_orientation = true});
  // FLIR APP1 seed for FLIR FFF directory mutations and raw thermal subdataset.
  const std::vector<uint8_t> flir_raw = {0xF4, 0x01, 0xF5, 0x01, 0xF6, 0x01,
                                         0xF7, 0x01, 0xF8, 0x01, 0xF9, 0x01,
                                         0xFA, 0x01, 0xFB, 0x01};
  std::vector<uint8_t> flir_jpg = InjectAfterSoi(
      base_span,
      BuildFlirSegments(/*little_endian=*/true, /*byte_swap_512=*/false,
                        /*humidity_pct=*/true, /*negative_tz=*/false,
                        /*as_png=*/false, flir_raw));
  seeds.emplace_back(std::string(flir_jpg.begin(), flir_jpg.end()),
                     RawJpegFuzzOptions{.open_mode = 5});
  // DJI EXIF + APP3 thermal chunk seed.
  std::vector<uint8_t> dji_jpg = InjectAfterSoi(
      base_span, MakeMarkerSegment(0xE3, std::to_array<uint8_t>({0x33, 0x44})));
  dji_jpg = InjectAfterSoi(dji_jpg, BuildDjiExifSegment());
  seeds.emplace_back(std::string(dji_jpg.begin(), dji_jpg.end()),
                     RawJpegFuzzOptions{.open_mode = 6});
  // Progressive SOF2 seed.
  const std::vector<uint8_t> sof2_jpg =
      EncodeJpegInMemory(4, 4, 3, JCS_RGB, JCS_YCbCr, 75, /*progressive=*/true,
                         false, false, 1, MakePixels(4, 4, 3, {}));
  seeds.emplace_back(std::string(sof2_jpg.begin(), sof2_jpg.end()),
                     RawJpegFuzzOptions{.max_scans_mode = 1});
  // Lossless SOF3 seed (exercising IsLosslessDatasetOrBytes).
  const std::vector<uint8_t> sof3_jpg =
      EncodeJpegInMemory(4, 4, 1, JCS_GRAYSCALE, JCS_GRAYSCALE, 85, false,
                         false, /*lossless=*/true, 1, MakePixels(4, 4, 1, {}));
  seeds.emplace_back(std::string(sof3_jpg.begin(), sof3_jpg.end()),
                     RawJpegFuzzOptions{.force_internal_overviews = true});
  // 4-band YCCK seed.
  const std::vector<uint8_t> ycck_jpg =
      EncodeJpegInMemory(4, 4, 4, JCS_CMYK, JCS_YCCK, 80, false, false, false,
                         1, MakePixels(4, 4, 4, {}));
  seeds.emplace_back(std::string(ycck_jpg.begin(), ycck_jpg.end()),
                     RawJpegFuzzOptions{.jpeg_to_rgb = false});
  return seeds;
}

FUZZ_TEST(JpgDatasetFuzzTest, OpenRawJpegDoesNotCrash)
    .WithDomains(String(), RawJpegFuzzOptionsDomain())
    .WithSeeds(BuildRawJpegSeeds);

struct SynthesizedStructuredJpeg {
  int width = 0;
  int height = 0;
  uint8_t mode = 0;
  int expected_source_bands = 1;
  bool expect_open_success = true;
  bool expect_lossless_pixels = false;
  uint8_t effective_xmp_mode = 0;
  uint8_t effective_exif_mode = 0;
  uint8_t orientation = 1;
  uint8_t effective_thermal_mode = 0;
  uint8_t effective_mask_mode = 0;
  uint8_t effective_sidecar = 0;
  std::string expected_comment;
  std::vector<uint8_t> expected_icc_bytes;
  std::vector<uint8_t> source_pixels;
  std::vector<uint8_t> jpeg_bytes;
  std::string jpeg_path;
};

bool SynthesizeStructuredJpeg(const StructuredJpegSpec& spec,
                              const std::string& vsi_dir,
                              SynthesizedStructuredJpeg& out) {
  out.width = spec.wide_for_overview ? 520 : std::clamp<int>(spec.width, 1, 32);
  out.height =
      spec.wide_for_overview ? 16 : std::clamp<int>(spec.height, 1, 32);
  out.mode = spec.frame_mode % 12;

  switch (out.mode) {
    case 0:  // Baseline Gray
    case 3:  // Progressive
    case 4:  // Arithmetic
    case 5:  // Arithmetic Progressive
    case 6:  // Lossless SOF3
    {
      const bool three_bands =
          (out.mode != 0) && spec.three_bands_when_flexible;
      out.expected_source_bands = three_bands ? 3 : 1;
      out.source_pixels = MakePixels(
          out.width, out.height, out.expected_source_bands, spec.pixel_pattern);
      const J_COLOR_SPACE in_cs = three_bands ? JCS_RGB : JCS_GRAYSCALE;
      const J_COLOR_SPACE out_cs =
          (out.mode == 6 && three_bands) ? JCS_RGB : in_cs;
      out.jpeg_bytes = EncodeJpegInMemory(
          out.width, out.height, out.expected_source_bands, in_cs, out_cs,
          spec.quality,
          /*progressive=*/(out.mode == 3 || out.mode == 5),
          /*arithmetic=*/(out.mode == 4 || out.mode == 5),
          /*lossless=*/(out.mode == 6),
          std::clamp<int>(spec.lossless_predictor, 1, 7), out.source_pixels);
      out.expect_lossless_pixels = (out.mode == 6);
      break;
    }
    case 1:  // Baseline YCbCr
    case 2:  // Baseline RGB
      out.expected_source_bands = 3;
      out.source_pixels =
          MakePixels(out.width, out.height, 3, spec.pixel_pattern);
      out.jpeg_bytes =
          EncodeJpegInMemory(out.width, out.height, 3, JCS_RGB,
                             out.mode == 2 ? JCS_RGB : JCS_YCbCr, spec.quality,
                             false, false, false, 1, out.source_pixels);
      break;
    case 7:  // 4-band CMYK
    case 8:  // 4-band YCCK
      out.expected_source_bands = 4;
      out.source_pixels =
          MakePixels(out.width, out.height, 4, spec.pixel_pattern);
      out.jpeg_bytes =
          EncodeJpegInMemory(out.width, out.height, 4, JCS_CMYK,
                             out.mode == 8 ? JCS_YCCK : JCS_CMYK, spec.quality,
                             false, false, false, 1, out.source_pixels);
      break;
    case 9:  // Abbreviated NITF SOF0
      out.expected_source_bands = 1;
      out.jpeg_bytes = BuildAbbreviatedSof0Jpeg();
      break;
    case 10:  // Unknown 2-component colorspace
      out.expect_open_success = false;
      out.jpeg_bytes = BuildUnknownTwoComponentJpeg();
      break;
    default: {  // 12-bit or 16-bit SOF precision
      const uint8_t prec = (spec.bit_precision == 12) ? 12 : 16;
      out.expect_open_success = (prec == 12);
      out.jpeg_bytes = BuildSofPrecisionJpeg(0xC3, prec);
      break;
    }
  }

  if (out.jpeg_bytes.empty()) {
    ADD_FAILURE() << "Failed to synthesize structured JPEG";
    return false;
  }

  // Apply marker segment injections before computing mask trailer offset.
  if (spec.inject_rst0) {
    out.jpeg_bytes =
        InjectAfterSoi(out.jpeg_bytes, std::to_array<uint8_t>({0xFF, 0xD0}));
  }
  if (spec.inject_jfif_v2) {
    static constexpr std::array<uint8_t, 14> kJfifV2 = {
        'J',  'F',  'I',  'F',  0x00, 0x02, 0x01,
        0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00};
    out.jpeg_bytes =
        InjectAfterSoi(out.jpeg_bytes, MakeMarkerSegment(0xE0, kJfifV2));
  }
  if (spec.inject_empty_comment) {
    out.jpeg_bytes =
        InjectAfterSoi(out.jpeg_bytes, MakeMarkerSegment(0xFE, {}));
  } else if (!spec.comment_text.empty() &&
             spec.comment_text.find('\0') == std::string::npos) {
    const size_t len = std::min<size_t>(spec.comment_text.size(), 256);
    out.expected_comment = spec.comment_text.substr(0, len);
    out.jpeg_bytes = InjectAfterSoi(
        out.jpeg_bytes,
        MakeMarkerSegment(
            0xFE, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(
                                               out.expected_comment.data()),
                                           out.expected_comment.size())));
  }

  if (spec.icc_mode > 0) {
    const std::vector<uint8_t> icc_seg =
        BuildIccSegmentsFromMode(spec.icc_mode % 9, out.expected_icc_bytes);
    out.jpeg_bytes = InjectAfterSoi(out.jpeg_bytes, icc_seg);
  }

  out.effective_xmp_mode = spec.xmp_mode % 6;
  if (out.effective_xmp_mode > 0) {
    out.jpeg_bytes = InjectAfterSoi(
        out.jpeg_bytes, BuildXmpSegmentFromMode(out.effective_xmp_mode));
  }

  out.effective_exif_mode = spec.exif_mode % 8;
  out.orientation = std::clamp<uint8_t>(spec.orientation, 1, 8);
  if (out.effective_exif_mode > 0) {
    std::vector<uint8_t> thumb_bytes;
    if (out.effective_exif_mode == 6) {
      const int thumb_bands =
          (out.mode == 2 && spec.duplicate_exif)
              ? 1
              : (out.expected_source_bands == 4 ? 3
                                                : out.expected_source_bands);
      const std::vector<uint8_t> thumb_px = MakePixels(8, 8, thumb_bands, {});
      thumb_bytes = EncodeJpegInMemory(
          8, 8, thumb_bands, thumb_bands == 1 ? JCS_GRAYSCALE : JCS_RGB,
          thumb_bands == 1 ? JCS_GRAYSCALE : JCS_YCbCr, 75, false, false, false,
          1, thumb_px);
    }
    const std::vector<uint8_t> exif_seg =
        BuildExifSegmentFromMode(out.effective_exif_mode, out.orientation,
                                 spec.bad_exif_subtype, thumb_bytes);
    out.jpeg_bytes = InjectAfterSoi(out.jpeg_bytes, exif_seg);
    if (spec.duplicate_exif) {
      out.jpeg_bytes = InjectAfterSoi(out.jpeg_bytes, exif_seg);
    }
  }

  out.effective_thermal_mode = spec.thermal_mode % 7;
  if (out.effective_thermal_mode >= 1 && out.effective_thermal_mode <= 3) {
    if (out.effective_thermal_mode == 3) {
      static constexpr std::array<uint8_t, 6> kShortFlir = {'F', 'L',  'I',
                                                            'R', '\0', 0x01};
      out.jpeg_bytes =
          InjectAfterSoi(out.jpeg_bytes, MakeMarkerSegment(0xE1, kShortFlir));
    } else {
      std::vector<uint8_t> thermal_raw_bytes(4 * 2 * 2, 0);
      for (size_t idx = 0; idx < 8; ++idx) {
        const uint16_t sample = static_cast<uint16_t>(500 + idx);
        thermal_raw_bytes[2 * idx] = static_cast<uint8_t>(sample & 0xFF);
        thermal_raw_bytes[2 * idx + 1] =
            static_cast<uint8_t>((sample >> 8) & 0xFF);
      }
      const bool flir_le = (out.effective_thermal_mode == 2);
      const std::vector<uint8_t> flir_segs = BuildFlirSegments(
          flir_le, /*byte_swap_512=*/(out.effective_thermal_mode == 1),
          spec.flir_humidity_pct, spec.flir_negative_tz,
          /*as_png=*/(out.effective_thermal_mode == 2), thermal_raw_bytes);
      out.jpeg_bytes = InjectAfterSoi(out.jpeg_bytes, flir_segs);
    }
  } else if (out.effective_thermal_mode >= 4 && out.mode != 10 &&
             out.mode != 11 && out.effective_exif_mode == 0) {
    // Only inject DJI EXIF when no EXIF segment was already injected (EXIFInit
    // takes the first Exif APP1).
    const int dji_w = (out.mode == 9) ? 1 : out.width;
    const int dji_h = (out.mode == 9) ? 1 : out.height;
    const int raw_bytes_count =
        (out.effective_thermal_mode == 4)
            ? dji_w * dji_h * 2
            : (out.effective_thermal_mode == 5 ? dji_w * dji_h * 2 + 4 : 1);
    std::vector<uint8_t> thermal_raw_bytes(raw_bytes_count, 0x33);
    for (size_t off = 0; off < thermal_raw_bytes.size(); off += 32768) {
      const size_t chunk_len =
          std::min<size_t>(32768, thermal_raw_bytes.size() - off);
      out.jpeg_bytes = InjectAfterSoi(
          out.jpeg_bytes,
          MakeMarkerSegment(
              0xE3, std::span<const uint8_t>(thermal_raw_bytes.data() + off,
                                             chunk_len)));
    }
    out.jpeg_bytes = InjectAfterSoi(out.jpeg_bytes, BuildDjiExifSegment());
  }

  out.effective_mask_mode = spec.mask_mode % 5;
  if (out.effective_mask_mode == 4) {
    const uint32_t orig_size = static_cast<uint32_t>(out.jpeg_bytes.size());
    const std::array<uint8_t, 6> bad_zlib = {0x00, 0x01, 0x02,
                                             0x03, 0x04, 0x05};
    out.jpeg_bytes.insert(out.jpeg_bytes.end(), bad_zlib.begin(),
                          bad_zlib.end());
    AppendLittleEndian32(out.jpeg_bytes, orig_size);
  } else if (out.effective_mask_mode >= 1 && out.mode != 9 && out.mode != 10 &&
             out.mode != 11) {
    const bool msb =
        (out.effective_mask_mode == 2 || out.effective_mask_mode == 3);
    const bool split_mid_byte = (out.effective_mask_mode != 3);
    const bool same_rows = (out.effective_mask_mode != 3);
    out.jpeg_bytes = AppendMaskTrailer(out.jpeg_bytes, out.width, out.height,
                                       msb, split_mid_byte, same_rows);
  }

  out.jpeg_path = std::format("{}/structured.jpg", vsi_dir);
  if (!WriteVsiMemBytes(out.jpeg_path, out.jpeg_bytes)) {
    ADD_FAILURE() << "Failed writing structured JPEG";
    return false;
  }

  out.effective_sidecar = spec.sidecar_mode % 4;
  if (out.effective_sidecar == 1) {
    if (!WriteVsiMemFile(std::format("{}/structured.jpw", vsi_dir),
                         "2.5\n0.0\n0.0\n-2.5\n100.0\n200.0\n")) {
      ADD_FAILURE() << "Failed writing .jpw";
      return false;
    }
  } else if (out.effective_sidecar == 2 || out.effective_sidecar == 3) {
    const std::string tab =
        (out.effective_sidecar == 2)
            ? "!table\n!version 300\nDefinition Table\n"
              "  File \"structured.jpg\"\n  Type \"RASTER\"\n"
              "  (10.0, 50.0) (0, 0) Label \"P1\",\n"
              "  (20.0, 50.0) (100, 0) Label \"P2\",\n"
              "  (20.0, 40.0) (100, 100) Label \"P3\",\n"
              "  (10.0, 40.0) (0, 100) Label \"P4\"\n"
              "  CoordSys Earth Projection 1, 104\n  Units \"degree\"\n"
            : "!table\n!version 300\nDefinition Table\n"
              "  File \"structured.jpg\"\n  Type \"RASTER\"\n"
              "  (10.0, 50.0) (0, 0) Label \"P1\",\n"
              "  (20.0, 51.0) (100, 0) Label \"P2\",\n"
              "  (20.0, 40.0) (100, 100) Label \"P3\",\n"
              "  (10.0, 40.0) (0, 100) Label \"P4\"\n"
              "  CoordSys Earth Projection 1, 104\n  Units \"degree\"\n";
    if (!WriteVsiMemFile(std::format("{}/structured.tab", vsi_dir), tab)) {
      ADD_FAILURE() << "Failed writing .tab";
      return false;
    }
  }
  return true;
}

void VerifyStructuredJpegMetadata(GDALDataset* dataset,
                                  const StructuredJpegSpec& spec,
                                  const SynthesizedStructuredJpeg& syn,
                                  bool expect_oriented_rotation) {
  if (!expect_oriented_rotation) {
    if (!syn.expected_comment.empty()) {
      // ReadEXIFMetadata merges extracted EXIF tags with PAM metadata via
      // CSLMerge -> CPLParseNameValue (cpl_string.cpp:261-274), which strips
      // leading spaces/tabs from COMMENT only when papszMetadata != nullptr.
      const bool has_extracted_exif_tags =
          (syn.effective_exif_mode == 1 || syn.effective_exif_mode == 2 ||
           syn.effective_exif_mode == 3 || syn.effective_exif_mode == 6) ||
          (syn.effective_thermal_mode >= 4 && syn.mode != 10 &&
           syn.mode != 11 && syn.effective_exif_mode == 0);
      const std::string_view expected_comment =
          has_extracted_exif_tags
              ? StripLeadingSpacesAndTabs(syn.expected_comment)
              : std::string_view(syn.expected_comment);
      EXPECT_STREQ(std::string(expected_comment).c_str(),
                   dataset->GetMetadataItem("COMMENT"));
    }
    if (syn.effective_exif_mode == 1 || syn.effective_exif_mode == 2 ||
        syn.effective_exif_mode == 3 || syn.effective_exif_mode == 6) {
      EXPECT_STREQ(std::format("{}", syn.orientation).c_str(),
                   dataset->GetMetadataItem("EXIF_Orientation"));
    }
    if (syn.effective_exif_mode == 1 || syn.effective_exif_mode == 2 ||
        syn.effective_exif_mode == 3) {
      EXPECT_STREQ("PixCam", dataset->GetMetadataItem("EXIF_Model"));
      EXPECT_EQ(nullptr, dataset->GetMetadataItem("DNG_UniqueCameraModel"));
      if (syn.effective_exif_mode == 3) {
        EXPECT_EQ(nullptr, dataset->GetMetadataItem("DNG_CameraSerialNumber"));
      } else {
        EXPECT_STREQ("SN-999",
                     dataset->GetMetadataItem("DNG_CameraSerialNumber"));
      }
      EXPECT_NE(nullptr, dataset->GetMetadata("xml:XMP"));
    }
    if ((spec.icc_mode % 9) == 1 || (spec.icc_mode % 9) == 2) {
      const char* got_icc =
          dataset->GetMetadataItem("SOURCE_ICC_PROFILE", "COLOR_PROFILE");
      EXPECT_NE(nullptr, got_icc);
      if (got_icc != nullptr) {
        std::unique_ptr<char, CplFreeDeleter> decoded_icc(CPLStrdup(got_icc));
        const int decoded_len =
            CPLBase64DecodeInPlace(reinterpret_cast<GByte*>(decoded_icc.get()));
        EXPECT_EQ(static_cast<int>(syn.expected_icc_bytes.size()), decoded_len);
        if (decoded_len == static_cast<int>(syn.expected_icc_bytes.size()) &&
            decoded_len > 0) {
          EXPECT_EQ(0, std::memcmp(decoded_icc.get(),
                                   syn.expected_icc_bytes.data(), decoded_len));
        }
      }
    } else if ((spec.icc_mode % 9) >= 3) {
      EXPECT_EQ(nullptr, dataset->GetMetadata("COLOR_PROFILE"));
    }

    if (syn.mode == 9) {
      GDALGeoTransform gt;
      EXPECT_NE(CE_None, dataset->GetGeoTransform(gt));
      EXPECT_EQ(0, dataset->GetGCPCount());
    } else if (syn.effective_sidecar == 1) {
      GDALGeoTransform gt;
      EXPECT_EQ(CE_None, dataset->GetGeoTransform(gt));
      EXPECT_DOUBLE_EQ(2.5, gt[1]);
    } else if (syn.effective_sidecar == 2) {
      GDALGeoTransform gt;
      EXPECT_EQ(CE_None, dataset->GetGeoTransform(gt));
      EXPECT_EQ(0, dataset->GetGCPCount());
    } else if (syn.effective_sidecar == 3) {
      EXPECT_EQ(4, dataset->GetGCPCount());
      EXPECT_NE(nullptr, dataset->GetGCPSpatialRef());
      EXPECT_NE(nullptr, dataset->GetGCPs());
    } else if (syn.effective_xmp_mode >= 1 && syn.effective_xmp_mode <= 3) {
      const OGRSpatialReference* srs = dataset->GetSpatialRef();
      EXPECT_NE(nullptr, srs);
      if (srs != nullptr && syn.effective_xmp_mode == 1) {
        OGRSpatialReference expected_srs;
        expected_srs.importFromEPSG(4326);
        expected_srs.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
        EXPECT_THAT(*srs, IsSameAs(expected_srs));
      } else if (srs != nullptr && syn.effective_xmp_mode == 3) {
        EXPECT_TRUE(srs->IsCompound());
      }
    }

    if (syn.effective_thermal_mode == 1 || syn.effective_thermal_mode == 2) {
      EXPECT_NE(nullptr, dataset->GetMetadata("FLIR"));
      if (spec.open_thermal_subdataset) {
        const std::string sub_conn =
            std::format("JPEG:\"{}\":FLIR_RAW_THERMAL_IMAGE", syn.jpeg_path);
        GDALOpenInfo sub_info(sub_conn.c_str(), GDAL_OF_READONLY, nullptr);
        std::unique_ptr<GDALDataset> thermal_ds(
            JPGDatasetCommon::Open(&sub_info));
        EXPECT_NE(nullptr, thermal_ds.get());
        if (thermal_ds != nullptr && syn.effective_thermal_mode == 1) {
          uint16_t px = 0;
          EXPECT_EQ(CE_None, thermal_ds->GetRasterBand(1)->RasterIO(
                                 GF_Read, 1, 0, 1, 1, &px, 1, 1, GDT_UInt16, 0,
                                 0, nullptr));
          EXPECT_EQ(501, px);
        }
      }
    } else if (syn.effective_thermal_mode == 4 &&
               syn.effective_exif_mode == 0 && syn.mode != 9 &&
               syn.mode != 10 && syn.mode != 11) {
      EXPECT_STREQ(std::format("{}", syn.width).c_str(),
                   dataset->GetMetadataItem("RawThermalImageWidth", "DJI"));
      if (spec.open_thermal_subdataset) {
        const std::string sub_conn =
            std::format("JPEG:\"{}\":DJI_RAW_THERMAL_IMAGE", syn.jpeg_path);
        GDALOpenInfo sub_info(sub_conn.c_str(), GDAL_OF_READONLY, nullptr);
        std::unique_ptr<GDALDataset> thermal_ds(
            JPGDatasetCommon::Open(&sub_info));
        EXPECT_NE(nullptr, thermal_ds.get());
      }
    }

    // Check internal mask round-trip if valid mask trailer was appended.
    if (syn.effective_mask_mode >= 1 && syn.effective_mask_mode <= 3 &&
        syn.mode != 9 && syn.mode != 11 && spec.read_mask) {
      EXPECT_EQ(GMF_PER_DATASET, dataset->GetRasterBand(1)->GetMaskFlags());
      GDALRasterBand* mask_band = dataset->GetRasterBand(1)->GetMaskBand();
      if (mask_band != nullptr) {
        std::vector<uint8_t> got_mask(
            static_cast<size_t>(syn.width) * syn.height, 0);
        EXPECT_EQ(CE_None,
                  mask_band->RasterIO(GF_Read, 0, 0, syn.width, syn.height,
                                      got_mask.data(), syn.width, syn.height,
                                      GDT_Byte, 0, 0, nullptr));
        const uint8_t mask_order_cfg = spec.mask_order_config % 3;
        const bool bit_order_matches =
            (syn.effective_mask_mode == 1 &&
             (mask_order_cfg == 1 ||
              (mask_order_cfg == 0 && (syn.width <= 8 || syn.height <= 1)))) ||
            ((syn.effective_mask_mode == 2 || syn.effective_mask_mode == 3) &&
             mask_order_cfg == 2) ||
            (syn.effective_mask_mode == 2 && mask_order_cfg == 0 &&
             syn.width > 8 && syn.height > 1);
        if (bit_order_matches) {
          const int split_x = (syn.effective_mask_mode != 3)
                                  ? std::min(3, std::max(1, syn.width - 1))
                                  : std::min(8, syn.width);
          for (int y = 0; y < syn.height; ++y) {
            const int row_split = (syn.effective_mask_mode != 3)
                                      ? split_x
                                      : std::min(syn.width, split_x + 2);
            for (int x = 0; x < syn.width; ++x) {
              EXPECT_EQ(x < row_split ? 255 : 0,
                        got_mask[static_cast<size_t>(y) * syn.width + x]);
            }
          }
        }
      }
    } else if (syn.effective_mask_mode == 4 && syn.mode != 9 &&
               spec.read_mask) {
      GDALRasterBand* mask_band = dataset->GetRasterBand(1)->GetMaskBand();
      if (mask_band != nullptr) {
        uint8_t px = 0;
        EXPECT_EQ(CE_Failure, mask_band->RasterIO(GF_Read, 0, 0, 1, 1, &px, 1,
                                                  1, GDT_Byte, 0, 0, nullptr));
      }
    }
  }

  if (syn.mode == 11) {
    EXPECT_EQ(GDT_UInt16, dataset->GetRasterBand(1)->GetRasterDataType());
    if (!expect_oriented_rotation) {
      EXPECT_STREQ("12", dataset->GetRasterBand(1)->GetMetadataItem(
                             "NBITS", "IMAGE_STRUCTURE"));
    }
  }
}

void VerifyStructuredJpegPixels(GDALDataset* dataset,
                                const StructuredJpegSpec& spec,
                                const SynthesizedStructuredJpeg& syn,
                                int expected_bands,
                                bool expect_oriented_rotation,
                                const std::string& vsi_dir) {
  const bool aborted_by_warning =
      (spec.warning_error_mode % 3 == 1) && spec.inject_jfif_v2;
  const bool aborted_by_scan_limit = spec.test_memory_limit_or_scans &&
                                     (syn.mode == 3 || syn.mode == 5) &&
                                     !spec.wide_for_overview;
  const bool aborted_by_lossless_jfif =
      (syn.mode == 6 && expected_bands == 3 && spec.inject_jfif_v2 &&
       spec.jpeg_to_rgb);
  const bool aborted_by_bad_q =
      (syn.mode == 9) && (spec.q_level % 10 < 1 || spec.q_level % 10 > 5);

  if (syn.mode <= 8 && !aborted_by_warning && !aborted_by_scan_limit &&
      !aborted_by_lossless_jfif && !expect_oriented_rotation) {
    // Differential oracle: dataset pixel-interleaved RasterIO vs BSQ RasterIO
    // vs band-by-band ReadBlock.
    std::vector<uint8_t> bip_pixels(
        static_cast<size_t>(syn.width) * syn.height * expected_bands, 0);
    std::vector<uint8_t> bsq_pixels(
        static_cast<size_t>(syn.width) * syn.height * expected_bands, 0);
    std::vector<int> band_map(expected_bands);
    for (int idx = 0; idx < expected_bands; ++idx) {
      band_map[idx] = idx + 1;
    }
    ASSERT_EQ(CE_None, dataset->RasterIO(
                           GF_Read, 0, 0, syn.width, syn.height,
                           bip_pixels.data(), syn.width, syn.height, GDT_Byte,
                           expected_bands, band_map.data(), expected_bands,
                           static_cast<GSpacing>(syn.width) * expected_bands, 1,
                           nullptr))
        << CPLGetLastErrorMsg();
    ASSERT_EQ(
        CE_None,
        dataset->RasterIO(
            GF_Read, 0, 0, syn.width, syn.height, bsq_pixels.data(), syn.width,
            syn.height, GDT_Byte, expected_bands, band_map.data(), 1, syn.width,
            static_cast<GSpacing>(syn.width) * syn.height, nullptr))
        << CPLGetLastErrorMsg();
    for (int band_idx = 0; band_idx < expected_bands; ++band_idx) {
      for (int y = 0; y < syn.height; ++y) {
        for (int x = 0; x < syn.width; ++x) {
          EXPECT_EQ(bip_pixels[(static_cast<size_t>(y) * syn.width + x) *
                                   expected_bands +
                               band_idx],
                    bsq_pixels[static_cast<size_t>(band_idx) * syn.width *
                                   syn.height +
                               static_cast<size_t>(y) * syn.width + x]);
        }
      }
    }

    if (expected_bands == 3) {
      std::vector<uint8_t> rgba_buf(
          static_cast<size_t>(syn.width) * syn.height * 4, 0xAA);
      EXPECT_EQ(CE_None,
                dataset->RasterIO(
                    GF_Read, 0, 0, syn.width, syn.height, rgba_buf.data(),
                    syn.width, syn.height, GDT_Byte, 3, band_map.data(), 4,
                    static_cast<GSpacing>(syn.width) * 4, 1, nullptr));
      for (int y = 0; y < syn.height; ++y) {
        for (int x = 0; x < syn.width; ++x) {
          const size_t rgb_idx = (static_cast<size_t>(y) * syn.width + x) * 3;
          const size_t rgba_idx = (static_cast<size_t>(y) * syn.width + x) * 4;
          EXPECT_EQ(bip_pixels[rgb_idx + 0], rgba_buf[rgba_idx + 0]);
          EXPECT_EQ(bip_pixels[rgb_idx + 1], rgba_buf[rgba_idx + 1]);
          EXPECT_EQ(bip_pixels[rgb_idx + 2], rgba_buf[rgba_idx + 2]);
          EXPECT_EQ(0xAA, rgba_buf[rgba_idx + 3]);
        }
      }
    }

    if (syn.expect_lossless_pixels) {
      EXPECT_THAT(bip_pixels, ElementsAreArray(syn.source_pixels));
    }

    // FlushCache + reverse scanline read must reproduce scanline 0 exactly.
    (void)dataset->FlushCache(false);
    std::vector<uint8_t> row0_pixels(syn.width, 0);
    if (syn.height > 1) {
      std::vector<uint8_t> last_row(syn.width, 0);
      EXPECT_EQ(CE_None, dataset->GetRasterBand(1)->ReadBlock(0, syn.height - 1,
                                                              last_row.data()));
    }
    EXPECT_EQ(CE_None,
              dataset->GetRasterBand(1)->ReadBlock(0, 0, row0_pixels.data()));
    for (int x = 0; x < syn.width; ++x) {
      EXPECT_EQ(bip_pixels[static_cast<size_t>(x) * expected_bands],
                row0_pixels[x]);
    }

    // Exercise ReadCompressedData stripping EXIF/XMP/mask and re-opening.
    if (syn.mode <= 6) {
      void* raw_comp = nullptr;
      size_t raw_comp_size = 0;
      if (dataset->ReadCompressedData(
              "JPEG", 0, 0, syn.width, syn.height, expected_bands,
              band_map.data(), &raw_comp, &raw_comp_size, nullptr) == CE_None &&
          raw_comp != nullptr) {
        absl::Cleanup free_comp = [raw_comp] { VSIFree(raw_comp); };
        const std::string stripped_path =
            std::format("{}/stripped.jpg", vsi_dir);
        if (WriteVsiMemBytes(
                stripped_path,
                std::span<const uint8_t>(static_cast<const uint8_t*>(raw_comp),
                                         raw_comp_size))) {
          GDALOpenInfo stripped_info(stripped_path.c_str(), GDAL_OF_READONLY,
                                     nullptr);
          std::unique_ptr<GDALDataset> stripped_ds(
              JPGDatasetCommon::Open(&stripped_info));
          EXPECT_NE(nullptr, stripped_ds.get());
          if (stripped_ds != nullptr) {
            EXPECT_EQ(nullptr, stripped_ds->GetMetadata("xml:XMP"));
          }
        }
      }
    }

    const bool skip_lossless_ovr =
        (syn.mode == 6 || syn.mode == 11) || IsLosslessDatasetOrBytes(dataset);
    ExerciseBoundedReadModes(dataset, spec.read_layout_mode, skip_lossless_ovr,
                             /*allow_build_overviews=*/(syn.mode != 9));

    const int ovr_count = dataset->GetRasterBand(1)->GetOverviewCount();
    if (!skip_lossless_ovr) {
      for (int ovr_idx = 0; ovr_idx < ovr_count; ++ovr_idx) {
        GDALRasterBand* ovr_band =
            dataset->GetRasterBand(1)->GetOverview(ovr_idx);
        if (ovr_band != nullptr && ovr_band->GetXSize() > 0 &&
            ovr_band->GetYSize() > 0 &&
            static_cast<int64_t>(ovr_band->GetXSize()) * ovr_band->GetYSize() <=
                kMaxRawReadPixels) {
          std::vector<uint8_t> ovr_px(
              static_cast<size_t>(ovr_band->GetXSize()) * ovr_band->GetYSize(),
              0);
          (void)ovr_band->RasterIO(GF_Read, 0, 0, ovr_band->GetXSize(),
                                   ovr_band->GetYSize(), ovr_px.data(),
                                   ovr_band->GetXSize(), ovr_band->GetYSize(),
                                   GDT_Byte, 0, 0, nullptr);
        }
      }
    }
    (void)dataset->FlushCache(false);
  } else if (aborted_by_scan_limit || aborted_by_lossless_jfif) {
    uint8_t dummy = 0;
    EXPECT_EQ(CE_Failure,
              dataset->GetRasterBand(1)->RasterIO(
                  GF_Read, 0, 0, 1, 1, &dummy, 1, 1, GDT_Byte, 0, 0, nullptr));
  } else if (aborted_by_warning) {
    uint8_t dummy = 0;
    (void)dataset->GetRasterBand(1)->RasterIO(GF_Read, 0, 0, 1, 1, &dummy, 1, 1,
                                              GDT_Byte, 0, 0, nullptr);
  } else if (aborted_by_bad_q || expect_oriented_rotation) {
    ExerciseBoundedReadModes(
        dataset, spec.read_layout_mode,
        (syn.mode == 6 || syn.mode == 11) || IsLosslessDatasetOrBytes(dataset),
        /*allow_build_overviews=*/(syn.mode != 9));
  }
}

void StructuredJpegDecodesAndMatchesOracle(const StructuredJpegSpec& spec) {
  RegisterJpegAndSupportingDrivers();
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  SynthesizedStructuredJpeg syn;
  if (!SynthesizeStructuredJpeg(spec, vsi_dir, syn)) {
    return;
  }

  // Exercise JPEGMEM config handling and max-scan limit on compact progressive.
  const bool progressive_limit =
      spec.test_memory_limit_or_scans && (syn.mode == 3 || syn.mode == 5);
  CPLConfigOptionSetter jpegmem_setter(
      "JPEGMEM", (progressive_limit && spec.wide_for_overview) ? "1M" : nullptr,
      false);
  CPLConfigOptionSetter max_scans_setter(
      "GDAL_JPEG_MAX_ALLOWED_SCAN_NUMBER",
      (progressive_limit && !spec.wide_for_overview) ? "1" : nullptr, false);
  CPLConfigOptionSetter to_rgb_setter("GDAL_JPEG_TO_RGB",
                                      spec.jpeg_to_rgb ? "YES" : "NO", false);
  const char* warning_mode_val = nullptr;
  if (spec.warning_error_mode % 3 == 1) {
    warning_mode_val = "TRUE";
  } else if (spec.warning_error_mode % 3 == 2) {
    warning_mode_val = "FALSE";
  }
  CPLConfigOptionSetter warn_err_setter("GDAL_ERROR_ON_LIBJPEG_WARNING",
                                        warning_mode_val, false);
  static constexpr std::array<const char*, 3> kMaskOrders = {"AUTO", "LSB",
                                                             "MSB"};
  CPLConfigOptionSetter mask_order_setter(
      "JPEG_MASK_BIT_ORDER", kMaskOrders[spec.mask_order_config % 3], false);
  CPLConfigOptionSetter read_mask_setter("JPEG_READ_MASK",
                                         spec.read_mask ? "YES" : "NO", false);

  std::string connection = syn.jpeg_path;
  if (syn.mode == 9) {
    connection = std::format("JPEG_SUBFILE:Q{},{},{},{}", spec.q_level % 10, 0,
                             syn.jpeg_bytes.size(), syn.jpeg_path);
  }

  CPLStringList open_options;
  open_options.SetNameValue("USE_INTERNAL_OVERVIEWS",
                            spec.use_internal_overviews ? "YES" : "NO");
  open_options.SetNameValue("APPLY_ORIENTATION",
                            spec.apply_orientation ? "YES" : "NO");

  GDALOpenInfo open_info(connection.c_str(), GDAL_OF_READONLY, nullptr);
  open_info.papszOpenOptions = open_options.List();
  std::unique_ptr<GDALDataset> dataset(JPGDatasetCommon::Open(&open_info));

  if (!syn.expect_open_success) {
    EXPECT_EQ(nullptr, dataset.get());
    return;
  }
  if (dataset == nullptr) {
    ADD_FAILURE() << "Expected structured JPEG to open: "
                  << CPLGetLastErrorMsg();
    return;
  }

  static constexpr std::array<int, 4> kScaleFactors = {1, 2, 4, 8};
  const int scale_factor = kScaleFactors[spec.scale_factor_index % 4];
  if (scale_factor > 1 && syn.mode <= 2) {
    JPGDatasetOpenArgs scaled_args;
    scaled_args.pszFilename = connection.c_str();
    scaled_args.nScaleFactor = scale_factor;
    scaled_args.bUseInternalOverviews = spec.use_internal_overviews;
    std::unique_ptr<GDALDataset> scaled_ds(JPGDataset::Open(&scaled_args));
    if (scaled_ds != nullptr) {
      EXPECT_EQ((syn.width + scale_factor - 1) / scale_factor,
                scaled_ds->GetRasterXSize());
      EXPECT_EQ((syn.height + scale_factor - 1) / scale_factor,
                scaled_ds->GetRasterYSize());
      EXPECT_EQ(GMF_ALL_VALID, scaled_ds->GetRasterBand(1)->GetMaskFlags());
    }
  }

  const bool expect_oriented_rotation =
      spec.apply_orientation &&
      (syn.effective_exif_mode == 1 || syn.effective_exif_mode == 2 ||
       syn.effective_exif_mode == 3 || syn.effective_exif_mode == 6) &&
      syn.orientation >= 2 && syn.orientation <= 8;
  const bool swaps_axes = expect_oriented_rotation && syn.orientation >= 5;
  const int base_w = (syn.mode == 9 || syn.mode == 11) ? 1 : syn.width;
  const int base_h = (syn.mode == 9 || syn.mode == 11) ? 1 : syn.height;
  EXPECT_EQ(swaps_axes ? base_h : base_w, dataset->GetRasterXSize());
  EXPECT_EQ(swaps_axes ? base_w : base_h, dataset->GetRasterYSize());

  const int expected_bands =
      (syn.expected_source_bands == 4 && spec.jpeg_to_rgb)
          ? 3
          : syn.expected_source_bands;
  EXPECT_EQ(expected_bands, dataset->GetRasterCount());

  ExerciseMetadataAndGeoAccessors(dataset.get());
  VerifyStructuredJpegMetadata(dataset.get(), spec, syn,
                               expect_oriented_rotation);
  ASSERT_NO_FATAL_FAILURE(
      VerifyStructuredJpegPixels(dataset.get(), spec, syn, expected_bands,
                                 expect_oriented_rotation, vsi_dir));
}

Domain<StructuredJpegSpec> StructuredJpegSpecDomain() {
  return StructOf<StructuredJpegSpec>(
      /*frame_mode=*/InRange<uint8_t>(0, 11),
      /*width=*/InRange<uint8_t>(1, 32),
      /*height=*/InRange<uint8_t>(1, 32),
      /*wide_for_overview=*/Arbitrary<bool>(),
      /*three_bands_when_flexible=*/Arbitrary<bool>(),
      /*quality=*/ElementOf<uint8_t>({50, 75, 85, 90, 100}),
      /*lossless_predictor=*/InRange<uint8_t>(1, 7),
      /*q_level=*/InRange<uint8_t>(0, 9),
      /*bit_precision=*/ElementOf<uint8_t>({12, 16}),
      /*pixel_pattern=*/VectorOf(Arbitrary<uint8_t>()).WithMaxSize(256),
      /*inject_jfif_v2=*/Arbitrary<bool>(),
      /*inject_empty_comment=*/Arbitrary<bool>(),
      /*comment_text=*/String().WithMaxSize(128),
      /*inject_rst0=*/Arbitrary<bool>(),
      /*exif_mode=*/InRange<uint8_t>(0, 7),
      /*duplicate_exif=*/Arbitrary<bool>(),
      /*orientation=*/InRange<uint8_t>(1, 8),
      /*bad_exif_subtype=*/InRange<uint8_t>(0, 4),
      /*xmp_mode=*/InRange<uint8_t>(0, 5),
      /*icc_mode=*/InRange<uint8_t>(0, 8),
      /*thermal_mode=*/InRange<uint8_t>(0, 6),
      /*flir_humidity_pct=*/Arbitrary<bool>(),
      /*flir_negative_tz=*/Arbitrary<bool>(),
      /*open_thermal_subdataset=*/Arbitrary<bool>(),
      /*mask_mode=*/InRange<uint8_t>(0, 4),
      /*mask_order_config=*/InRange<uint8_t>(0, 2),
      /*read_mask=*/Arbitrary<bool>(),
      /*sidecar_mode=*/InRange<uint8_t>(0, 3),
      /*scale_factor_index=*/InRange<uint8_t>(0, 3),
      /*use_internal_overviews=*/Arbitrary<bool>(),
      /*apply_orientation=*/Arbitrary<bool>(),
      /*jpeg_to_rgb=*/Arbitrary<bool>(),
      /*warning_error_mode=*/InRange<uint8_t>(0, 2),
      /*read_layout_mode=*/InRange<uint8_t>(0, 4),
      /*test_memory_limit_or_scans=*/Arbitrary<bool>());
}

std::vector<std::tuple<StructuredJpegSpec>> BuildStructuredJpegSeeds() {
  return {
      // 1. Baseline 8x8 YCbCr with scale factors and worldfile.
      {StructuredJpegSpec{.frame_mode = 1,
                          .width = 8,
                          .height = 8,
                          .sidecar_mode = 1,
                          .scale_factor_index = 1}},
      // 2. Wide 520x8 RGB triggering InitInternalOverviews + InitEXIFOverview.
      {StructuredJpegSpec{.frame_mode = 2,
                          .wide_for_overview = true,
                          .exif_mode = 6,
                          .xmp_mode = 1}},
      // 3. Progressive SOF2 + multi-chunk ICC + RST0 + comment.
      {StructuredJpegSpec{.frame_mode = 3,
                          .width = 8,
                          .height = 8,
                          .three_bands_when_flexible = true,
                          .comment_text = "ProgComment",
                          .inject_rst0 = true,
                          .icc_mode = 2}},
      // 4. Arithmetic progressive SOF10.
      {StructuredJpegSpec{.frame_mode = 5,
                          .width = 8,
                          .height = 8,
                          .three_bands_when_flexible = true}},
      // 5. Lossless SOF3 exact round-trip (Gray and RGB).
      {StructuredJpegSpec{.frame_mode = 6,
                          .width = 8,
                          .height = 8,
                          .three_bands_when_flexible = true,
                          .lossless_predictor = 1}},
      // 6. CMYK & YCCK with GDAL_JPEG_TO_RGB=YES and =NO.
      {StructuredJpegSpec{
          .frame_mode = 7, .width = 8, .height = 8, .jpeg_to_rgb = true}},
      {StructuredJpegSpec{
          .frame_mode = 8, .width = 8, .height = 8, .jpeg_to_rgb = false}},
      // 7. Big-endian EXIF + Pix4D DNG dedup + Compound XMP + orientation 6.
      {StructuredJpegSpec{.frame_mode = 1,
                          .width = 8,
                          .height = 4,
                          .exif_mode = 2,
                          .duplicate_exif = true,
                          .orientation = 6,
                          .xmp_mode = 3,
                          .apply_orientation = true}},
      // 8. FLIR BE raw + FLIR LE PNG thermal subdatasets.
      {StructuredJpegSpec{.frame_mode = 0,
                          .width = 4,
                          .height = 4,
                          .thermal_mode = 1,
                          .flir_humidity_pct = true,
                          .flir_negative_tz = true,
                          .open_thermal_subdataset = true}},
      {StructuredJpegSpec{.frame_mode = 0,
                          .width = 4,
                          .height = 4,
                          .thermal_mode = 2,
                          .open_thermal_subdataset = true}},
      // 9. DJI thermal subdataset + MSB mask auto-detect + MapInfo .tab GCPs.
      {StructuredJpegSpec{.frame_mode = 0,
                          .width = 12,
                          .height = 4,
                          .thermal_mode = 4,
                          .open_thermal_subdataset = true,
                          .mask_mode = 2,
                          .sidecar_mode = 3}},
      // 10. YCbCr raw (GDAL_JPEG_TO_RGB=NO) + wide EXIF overview + BuildOvr.
      {StructuredJpegSpec{.frame_mode = 1,
                          .wide_for_overview = true,
                          .exif_mode = 6,
                          .jpeg_to_rgb = false,
                          .read_layout_mode = 4}},
      // 11. Wide EXIF thumbnail band mismatch + bad IFD0/IFD1 error branches.
      {StructuredJpegSpec{.frame_mode = 2,
                          .wide_for_overview = true,
                          .exif_mode = 6,
                          .duplicate_exif = true}},
      {StructuredJpegSpec{.frame_mode = 1,
                          .wide_for_overview = true,
                          .exif_mode = 7,
                          .bad_exif_subtype = 1}},
      {StructuredJpegSpec{.frame_mode = 1,
                          .wide_for_overview = true,
                          .exif_mode = 7,
                          .bad_exif_subtype = 4}},
      // 12. Progressive scan limit abort + 12-bit SOF3 + corrupt FLIR/DJI/mask.
      {StructuredJpegSpec{.frame_mode = 3,
                          .width = 8,
                          .height = 8,
                          .three_bands_when_flexible = true,
                          .test_memory_limit_or_scans = true}},
      {StructuredJpegSpec{
          .frame_mode = 11, .bit_precision = 12, .apply_orientation = false}},
      {StructuredJpegSpec{
          .frame_mode = 0, .width = 4, .height = 4, .thermal_mode = 5}},
      {StructuredJpegSpec{.frame_mode = 0,
                          .width = 4,
                          .height = 4,
                          .icc_mode = 8,
                          .thermal_mode = 6,
                          .mask_mode = 4}},
      // 13. Regression seed: wide lossless SOF3 triggering lossless-overview
      // guard.
      {StructuredJpegSpec{.frame_mode = 6,
                          .wide_for_overview = true,
                          .three_bands_when_flexible = true,
                          .pixel_pattern = {0xFC, 0xC8},
                          .read_layout_mode = 3}},
      // 14. YCCK->RGB conversion + wide progressive JPEGMEM=1M parsing
      // (520x16x3 stays below 1M; abort is covered by
      // ProgressiveMemoryLimitExceedsThreshold).
      {StructuredJpegSpec{
          .frame_mode = 8, .width = 8, .height = 8, .jpeg_to_rgb = true}},
      {StructuredJpegSpec{.frame_mode = 3,
                          .wide_for_overview = true,
                          .three_bands_when_flexible = true,
                          .test_memory_limit_or_scans = true}},
  };
}

FUZZ_TEST(JpgDatasetFuzzTest, StructuredJpegDecodesAndMatchesOracle)
    .WithDomains(StructuredJpegSpecDomain())
    .WithSeeds(BuildStructuredJpegSeeds);

int AbortAtZeroProgress(double /*complete*/, const char* /*msg*/,
                        void* /*arg*/) {
  return FALSE;
}

int AbortMidLoopProgress(double complete, const char* /*msg*/, void* /*arg*/) {
  return complete < 0.2 ? TRUE : FALSE;
}

void CreateCopyRoundTripsImagesAndOptions(const CreateCopySpec& spec) {
  GDALDriver* jpeg_driver = GetRegisteredJpegDriver();
  ASSERT_NE(nullptr, jpeg_driver);

  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  const int thumb_w = spec.thumbnail_width;
  const int thumb_h = spec.thumbnail_height;
  int width = std::clamp<int>(spec.width, 1, 32);
  int height = std::clamp<int>(spec.height, 1, 32);
  const bool force_wide_thumbnail = spec.wide_for_exif_overview &&
                                    spec.exif_thumbnail && !spec.source_is_jpeg;
  if (spec.exif_thumbnail && !spec.source_is_jpeg) {
    const int eff_tw = (thumb_w > 0) ? std::clamp(thumb_w, 32, 1024) : 128;
    const int eff_th = (thumb_h > 0) ? std::clamp(thumb_h, 32, 1024) : 128;
    if (force_wide_thumbnail) {
      width = 520;
      height = std::max(height, std::min(eff_th + 8, 64));
    } else if (eff_tw <= 40 && eff_th <= 40) {
      width = std::max(width, eff_tw + 4);
      height = std::max(height, eff_th + 4);
    }
  }
  const int bands = std::clamp<int>(spec.bands, 0, 5);
  static constexpr std::array<GDALDataType, 3> kDataTypes = {
      GDT_Byte, GDT_UInt16, GDT_Float32};
  const GDALDataType data_type = kDataTypes[spec.data_type_mode % 3];

  GDALDatasetUniquePtr owning_jpeg_for_vrt;
  GDALDatasetUniquePtr source_ds;
  if (spec.source_is_jpeg) {
    const int jpg_bands = (bands == 1) ? 1 : 3;
    const std::vector<uint8_t> pixels =
        MakePixels(width, height, jpg_bands, spec.pixel_pattern);
    std::vector<uint8_t> src_jpg = EncodeJpegInMemory(
        width, height, jpg_bands, jpg_bands == 1 ? JCS_GRAYSCALE : JCS_RGB,
        jpg_bands == 1 ? JCS_GRAYSCALE : JCS_YCbCr, 90, false, false, false, 1,
        pixels);
    if (spec.include_exif_tags) {
      src_jpg = InjectAfterSoi(src_jpg, BuildExifSegmentFromMode(1, 1, 0, {}));
    }
    if (spec.include_xmp_metadata) {
      src_jpg = InjectAfterSoi(src_jpg, BuildXmpSegmentFromMode(1));
    }
    if (spec.has_per_dataset_mask) {
      src_jpg = AppendMaskTrailer(src_jpg, width, height, false, false, true);
    }
    const std::string src_path = std::format("{}/copy_src.jpg", vsi_dir);
    if (!WriteVsiMemBytes(src_path, src_jpg)) {
      ADD_FAILURE() << "Failed writing copy source JPEG";
      return;
    }
    GDALOpenInfo src_info(src_path.c_str(), GDAL_OF_READONLY, nullptr);
    GDALDatasetUniquePtr opened_src(JPGDatasetCommon::Open(&src_info));
    if (opened_src == nullptr) {
      ADD_FAILURE() << "Failed opening synthesized source JPEG";
      return;
    }
    if (spec.wrap_source_in_vrt) {
      GDALDriver* vrt_driver = GetGDALDriverManager()->GetDriverByName("VRT");
      if (vrt_driver != nullptr) {
        GDALDatasetUniquePtr vrt_ds(vrt_driver->CreateCopy(
            "", opened_src.get(), FALSE, nullptr, nullptr, nullptr));
        if (vrt_ds != nullptr) {
          vrt_ds->SetMetadata(nullptr, "EXIF");
          owning_jpeg_for_vrt = std::move(opened_src);
          source_ds = std::move(vrt_ds);
        }
      }
    }
    if (source_ds == nullptr) {
      source_ds = std::move(opened_src);
    }
  } else {
    source_ds.reset(
        MEMDataset::Create("", width, height, bands, data_type, nullptr));
    if (source_ds == nullptr) {
      ADD_FAILURE() << "MEMDataset::Create failed";
      return;
    }
    for (int band_idx = 1; band_idx <= bands; ++band_idx) {
      GDALRasterBand* band = source_ds->GetRasterBand(band_idx);
      if (bands == 4 && spec.four_band_cmyk_interp) {
        band->SetColorInterpretation(
            static_cast<GDALColorInterp>(GCI_CyanBand + band_idx - 1));
      } else if (bands == 4 && band_idx == 4 && spec.four_band_alpha_interp) {
        band->SetColorInterpretation(GCI_AlphaBand);
      }
      if (spec.uniform_pixels) {
        const uint8_t value =
            spec.pixel_pattern.empty() ? 120 : spec.pixel_pattern[0];
        std::vector<uint8_t> fill(static_cast<size_t>(width) * height, value);
        (void)band->RasterIO(GF_Write, 0, 0, width, height, fill.data(), width,
                             height, GDT_Byte, 0, 0, nullptr);
      } else {
        std::vector<uint8_t> data =
            MakePixels(width, height, 1, spec.pixel_pattern);
        (void)band->RasterIO(GF_Write, 0, 0, width, height, data.data(), width,
                             height, GDT_Byte, 0, 0, nullptr);
      }
    }
    if (bands == 1 && spec.has_color_table) {
      GDALColorTable color_table;
      GDALColorEntry entry = {10, 20, 30, 255};
      color_table.SetColorEntry(0, &entry);
      source_ds->GetRasterBand(1)->SetColorTable(&color_table);
    }
    if (bands >= 1 && spec.has_per_dataset_mask) {
      if (source_ds->CreateMaskBand(GMF_PER_DATASET) == CE_None) {
        std::vector<uint8_t> mask_vals(static_cast<size_t>(width) * height, 0);
        for (size_t idx = 0; idx < mask_vals.size(); ++idx) {
          mask_vals[idx] = (idx % 3 == 0) ? 255 : 0;
        }
        (void)source_ds->GetRasterBand(1)->GetMaskBand()->RasterIO(
            GF_Write, 0, 0, width, height, mask_vals.data(), width, height,
            GDT_Byte, 0, 0, nullptr);
      }
    }
    if (spec.include_exif_tags) {
      source_ds->SetMetadataItem("EXIF_Make", "FuzzCam");
      source_ds->SetMetadataItem("EXIF_Orientation", "6");
    }
    if (spec.include_non_exif_metadata) {
      source_ds->SetMetadataItem("CUSTOM_KEY", "CUSTOM_VAL");
    }
  }

  if (spec.worldfile) {
    GDALGeoTransform gt(100.0, 2.0, 0.0, 200.0, 0.0, -2.0);
    source_ds->SetGeoTransform(gt);
  }
  const std::vector<uint8_t> icc_raw = {0x01, 0x02, 0x03, 0x04,
                                        0x05, 0x06, 0x07, 0x08};
  std::unique_ptr<char, CplFreeDeleter> icc_b64(
      CPLBase64Encode(static_cast<int>(icc_raw.size()), icc_raw.data()));
  if (spec.icc_mode % 3 == 2 && icc_b64 != nullptr) {
    source_ds->SetMetadataItem("SOURCE_ICC_PROFILE", icc_b64.get(),
                               "COLOR_PROFILE");
  }

  CPLConfigOptionSetter open_after_copy_setter(
      "GDAL_OPEN_AFTER_COPY", spec.open_after_copy ? "YES" : "NO", false);
  CPLConfigOptionSetter write_rgb_setter("JPEG_WRITE_RGB",
                                         spec.write_rgb ? "YES" : "NO", false);
  CPLConfigOptionSetter mask_write_order_setter(
      "JPEG_WRITE_MASK_BIT_ORDER", spec.write_mask_msb ? "MSB" : "LSB", false);

  CPLStringList options;
  static constexpr std::array<const char*, 3> kLosslessModes = {"AUTO", "YES",
                                                                "NO"};
  const char* lossless_mode = kLosslessModes[spec.lossless_copy_mode % 3];
  options.SetNameValue("LOSSLESS_COPY", lossless_mode);
  if (spec.specify_quality) {
    options.SetNameValue("QUALITY", std::format("{}", spec.quality).c_str());
  }
  if (spec.progressive) {
    options.SetNameValue("PROGRESSIVE", "YES");
  }
  if (spec.arithmetic) {
    options.SetNameValue("ARITHMETIC", "YES");
  }
  if (spec.worldfile) {
    options.SetNameValue("WORLDFILE", "YES");
  }
  options.SetNameValue("INTERNAL_MASK", spec.internal_mask ? "YES" : "NO");
  if (spec.exif_thumbnail) {
    options.SetNameValue("EXIF_THUMBNAIL", "YES");
  }
  if (thumb_w > 0) {
    options.SetNameValue("THUMBNAIL_WIDTH", std::format("{}", thumb_w).c_str());
  }
  if (thumb_h > 0) {
    options.SetNameValue("THUMBNAIL_HEIGHT",
                         std::format("{}", thumb_h).c_str());
  }
  options.SetNameValue("WRITE_EXIF_METADATA",
                       spec.write_exif_metadata ? "YES" : "NO");
  options.SetNameValue("WRITE_XMP", spec.write_xmp ? "YES" : "NO");
  if (spec.comment.has_value() &&
      spec.comment->find('\0') == std::string::npos) {
    options.SetNameValue("COMMENT", spec.comment->c_str());
  }
  if (spec.icc_mode % 3 == 1 && icc_b64 != nullptr) {
    options.SetNameValue("SOURCE_ICC_PROFILE", icc_b64.get());
  }
  if (spec.create_only_visible_at_close_time) {
    options.SetNameValue("@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME", "YES");
  }

  // TODO(schwehr): Upstream CreateCopy LOSSLESS_COPY at
  // jpgdataset.cpp:4330-4331 returns early without freeing pJPEGContent when
  // pfnProgress(0.0) returns FALSE (including through VRTDataset forwarding).
  // Guard abort-at-0 away from the LOSSLESS_COPY path so ASan/LSan stays clean.
  const bool expect_lossless_branch =
      spec.source_is_jpeg && (spec.lossless_copy_mode % 3 != 2);
  GDALProgressFunc progress_func = GDALDummyProgress;
  if (spec.progress_mode % 3 == 1 && !expect_lossless_branch) {
    progress_func = AbortAtZeroProgress;
  } else if (spec.progress_mode % 3 == 2 && !expect_lossless_branch) {
    progress_func = AbortMidLoopProgress;
  }

  const int effective_bands = source_ds->GetRasterCount();
  const bool invalid_lossless_req =
      !spec.source_is_jpeg && (spec.lossless_copy_mode % 3 == 1);
  const bool invalid_band_count =
      !expect_lossless_branch &&
      (effective_bands != 1 && effective_bands != 3 && effective_bands != 4);
  const bool invalid_strict_ct = !expect_lossless_branch && spec.strict &&
                                 !spec.source_is_jpeg && effective_bands == 1 &&
                                 spec.has_color_table;
  const bool invalid_strict_dt = !expect_lossless_branch && spec.strict &&
                                 !spec.source_is_jpeg && data_type != GDT_Byte;
  const bool invalid_quality = !expect_lossless_branch &&
                               spec.specify_quality &&
                               (spec.quality < 1 || spec.quality > 100);
  const bool aborted_progress =
      (progress_func != GDALDummyProgress) &&
      (spec.progress_mode % 3 == 1 ||
       (spec.progress_mode % 3 == 2 && height >= 1 && !expect_lossless_branch));

  const std::string output_path = std::format("{}/created.jpg", vsi_dir);
  GDALDatasetUniquePtr created(jpeg_driver->CreateCopy(
      output_path.c_str(), source_ds.get(), spec.strict ? TRUE : FALSE,
      options.List(), progress_func, nullptr));

  if (invalid_lossless_req || invalid_band_count || invalid_strict_ct ||
      invalid_strict_dt || invalid_quality ||
      (progress_func == AbortAtZeroProgress)) {
    EXPECT_EQ(nullptr, created.get());
    return;
  }
  if (aborted_progress) {
    EXPECT_EQ(nullptr, created.get());
    return;
  }
  if (created == nullptr) {
    ADD_FAILURE() << "CreateCopy failed unexpectedly: "
                  << CPLGetLastErrorMsg();
    return;
  }

  EXPECT_EQ(width, created->GetRasterXSize());
  EXPECT_EQ(height, created->GetRasterYSize());

  if (!spec.open_after_copy) {
    // Stub dataset returned when GDAL_OPEN_AFTER_COPY=NO has m_fpImage ==
    // nullptr; IReadBlock fills output buffer with zeros.
    int block_x_size = 0;
    int block_y_size = 0;
    created->GetRasterBand(1)->GetBlockSize(&block_x_size, &block_y_size);
    if (block_x_size > 0 && block_y_size > 0) {
      std::vector<uint8_t> zeros(
          static_cast<size_t>(block_x_size) * block_y_size, 0xFF);
      EXPECT_EQ(CE_None,
                created->GetRasterBand(1)->ReadBlock(0, 0, zeros.data()));
      for (uint8_t byte : zeros) {
        EXPECT_EQ(0, byte);
      }
    }
  }

  created.reset();

  // Reopen created JPEG and verify persisted properties.
  CPLConfigOptionSetter read_mask_order_setter(
      "JPEG_MASK_BIT_ORDER", spec.write_mask_msb ? "MSB" : "LSB", false);
  GDALOpenInfo reopen_info(output_path.c_str(), GDAL_OF_READONLY, nullptr);
  GDALDatasetUniquePtr reopened(JPGDatasetCommon::Open(&reopen_info));
  ASSERT_NE(nullptr, reopened.get()) << CPLGetLastErrorMsg();
  EXPECT_EQ(width, reopened->GetRasterXSize());
  EXPECT_EQ(height, reopened->GetRasterYSize());
  const int expected_reopened_bands =
      (effective_bands == 4 && !expect_lossless_branch) ? 3 : effective_bands;
  EXPECT_EQ(expected_reopened_bands, reopened->GetRasterCount());

  const int eff_thumb_w =
      (thumb_w > 0)
          ? std::clamp(thumb_w, 32, 1024)
          : ((thumb_h > 0)
                 ? std::max(1, static_cast<int>(static_cast<int64_t>(std::clamp(
                                                    thumb_h, 32, 1024)) *
                                                width / height))
                 : (width >= height
                        ? 128
                        : std::max(1,
                                   static_cast<int>(128LL * width / height))));
  const int eff_thumb_h =
      (thumb_h > 0)
          ? std::clamp(thumb_h, 32, 1024)
          : ((thumb_w > 0)
                 ? std::max(1, static_cast<int>(static_cast<int64_t>(std::clamp(
                                                    thumb_w, 32, 1024)) *
                                                height / width))
                 : (width >= height
                        ? std::max(1, static_cast<int>(128LL * height / width))
                        : 128));
  const bool has_exif_thumbnail = !expect_lossless_branch &&
                                  spec.exif_thumbnail &&
                                  (width > eff_thumb_w && height > eff_thumb_h);
  // Upstream JPGAddEXIF (jpgdataset.cpp:4232-4259) creates a GDT_Byte
  // thumbnail MEMDataset even when poSrcDS has a non-Byte data type, so
  // multi-band inputs fail overview.cpp:5635 and skip EXIFCreate altogether.
  const bool exif_skipped_by_thumb_dtype =
      has_exif_thumbnail && !spec.source_is_jpeg && data_type != GDT_Byte &&
      effective_bands > 1;
  if (has_exif_thumbnail && !exif_skipped_by_thumb_dtype &&
      (width > 512 || height > 512)) {
    const int ovr_count = reopened->GetRasterBand(1)->GetOverviewCount();
    EXPECT_GE(ovr_count, 1);
    if (ovr_count >= 1 && effective_bands != 4) {
      GDALRasterBand* exif_ovr =
          reopened->GetRasterBand(1)->GetOverview(ovr_count - 1);
      ASSERT_NE(nullptr, exif_ovr);
      EXPECT_EQ(eff_thumb_w, exif_ovr->GetXSize());
      EXPECT_EQ(eff_thumb_h, exif_ovr->GetYSize());
    }
  }

  if (spec.worldfile) {
    GDALGeoTransform gt;
    EXPECT_EQ(CE_None, reopened->GetGeoTransform(gt));
    EXPECT_THAT(std::to_array({gt[0], gt[1], gt[2], gt[3], gt[4], gt[5]}),
                ElementsAre(DoubleNear(100.0, 1e-6), DoubleNear(2.0, 1e-6),
                            DoubleNear(0.0, 1e-6), DoubleNear(200.0, 1e-6),
                            DoubleNear(0.0, 1e-6), DoubleNear(-2.0, 1e-6)));
  }

  if (!expect_lossless_branch && !spec.source_is_jpeg &&
      spec.include_exif_tags) {
    if (spec.write_exif_metadata && !exif_skipped_by_thumb_dtype) {
      EXPECT_STREQ("FuzzCam", reopened->GetMetadataItem("EXIF_Make"));
      EXPECT_STREQ("6", reopened->GetMetadataItem("EXIF_Orientation"));
    } else {
      EXPECT_EQ(nullptr, reopened->GetMetadataItem("EXIF_Make"));
    }
  } else if (expect_lossless_branch && spec.source_is_jpeg &&
             !spec.wrap_source_in_vrt && spec.include_exif_tags) {
    if (spec.write_exif_metadata) {
      EXPECT_STREQ("PixCam", reopened->GetMetadataItem("EXIF_Model"));
    } else {
      EXPECT_EQ(nullptr, reopened->GetMetadataItem("EXIF_Model"));
    }
  }

  if (expect_lossless_branch && spec.source_is_jpeg &&
      !spec.wrap_source_in_vrt && spec.include_xmp_metadata) {
    if (spec.write_xmp) {
      EXPECT_NE(nullptr, reopened->GetMetadata("xml:XMP"));
    } else {
      EXPECT_EQ(nullptr, reopened->GetMetadata("xml:XMP"));
    }
  }

  if (!expect_lossless_branch && spec.comment.has_value() &&
      !spec.comment->empty() && spec.comment->find('\0') == std::string::npos) {
    // Only non-empty extracted EXIF metadata causes CSLMerge (cpl_string.cpp:
    // 261-274) to strip leading spaces/tabs from COMMENT; an IFD1-only
    // thumbnail leaves papszMetadata == nullptr.
    const bool has_extracted_exif_tags = !exif_skipped_by_thumb_dtype &&
                                         spec.write_exif_metadata &&
                                         spec.include_exif_tags;
    const std::string_view expected_comment =
        has_extracted_exif_tags ? StripLeadingSpacesAndTabs(*spec.comment)
                                : std::string_view(*spec.comment);
    EXPECT_STREQ(std::string(expected_comment).c_str(),
                 reopened->GetMetadataItem("COMMENT"));
  }

  if (!expect_lossless_branch &&
      (spec.icc_mode % 3 == 1 || spec.icc_mode % 3 == 2) &&
      icc_b64 != nullptr) {
    EXPECT_STREQ(icc_b64.get(), reopened->GetMetadataItem("SOURCE_ICC_PROFILE",
                                                          "COLOR_PROFILE"));
  }

  if (expect_lossless_branch) {
    std::vector<uint8_t> src_pixels(
        static_cast<size_t>(width) * height * effective_bands, 0);
    std::vector<uint8_t> got_pixels(
        static_cast<size_t>(width) * height * effective_bands, 0);
    ASSERT_EQ(CE_None,
              source_ds->RasterIO(
                  GF_Read, 0, 0, width, height, src_pixels.data(), width,
                  height, GDT_Byte, effective_bands, nullptr, effective_bands,
                  static_cast<GSpacing>(width) * effective_bands, 1, nullptr));
    ASSERT_EQ(CE_None,
              reopened->RasterIO(
                  GF_Read, 0, 0, width, height, got_pixels.data(), width,
                  height, GDT_Byte, effective_bands, nullptr, effective_bands,
                  static_cast<GSpacing>(width) * effective_bands, 1, nullptr));
    EXPECT_THAT(got_pixels, ElementsAreArray(src_pixels));

    void* src_comp = nullptr;
    size_t src_comp_size = 0;
    void* dst_comp = nullptr;
    size_t dst_comp_size = 0;
    EXPECT_EQ(CE_None, source_ds->ReadCompressedData(
                           "JPEG", 0, 0, width, height, effective_bands,
                           nullptr, &src_comp, &src_comp_size, nullptr));
    EXPECT_EQ(CE_None, reopened->ReadCompressedData(
                           "JPEG", 0, 0, width, height, effective_bands,
                           nullptr, &dst_comp, &dst_comp_size, nullptr));
    absl::Cleanup free_comp = [src_comp, dst_comp] {
      VSIFree(src_comp);
      VSIFree(dst_comp);
    };
    EXPECT_EQ(src_comp_size, dst_comp_size);
    if (src_comp != nullptr && dst_comp != nullptr &&
        src_comp_size == dst_comp_size) {
      EXPECT_EQ(0, std::memcmp(src_comp, dst_comp, src_comp_size));
    }
  } else if (!spec.source_is_jpeg && spec.uniform_pixels &&
             effective_bands != 4) {
    const uint8_t uniform_val =
        spec.pixel_pattern.empty() ? 120 : spec.pixel_pattern[0];
    const int eff_quality = spec.specify_quality ? spec.quality : 75;
    const int tolerance = (eff_quality >= 75) ? 4 : 20;
    std::vector<uint8_t> got_pixels(
        static_cast<size_t>(width) * height * effective_bands, 0);
    ASSERT_EQ(CE_None,
              reopened->RasterIO(
                  GF_Read, 0, 0, width, height, got_pixels.data(), width,
                  height, GDT_Byte, effective_bands, nullptr, effective_bands,
                  static_cast<GSpacing>(width) * effective_bands, 1, nullptr));
    for (uint8_t px : got_pixels) {
      EXPECT_NEAR(uniform_val, px, tolerance);
    }
  }

  if (spec.has_per_dataset_mask && spec.internal_mask &&
      !(expect_lossless_branch && effective_bands != 4)) {
    EXPECT_EQ(GMF_PER_DATASET, reopened->GetRasterBand(1)->GetMaskFlags());
    GDALRasterBand* mask_band = reopened->GetRasterBand(1)->GetMaskBand();
    if (mask_band != nullptr) {
      std::vector<uint8_t> got_mask(static_cast<size_t>(width) * height, 0);
      EXPECT_EQ(CE_None, mask_band->RasterIO(GF_Read, 0, 0, width, height,
                                             got_mask.data(), width, height,
                                             GDT_Byte, 0, 0, nullptr));
      const size_t split_x = static_cast<size_t>(std::min(8, width));
      for (size_t idx = 0; idx < got_mask.size(); ++idx) {
        const uint8_t expected_mask =
            spec.source_is_jpeg
                ? (((idx % static_cast<size_t>(width)) < split_x) ? 255 : 0)
                : ((idx % 3 == 0) ? 255 : 0);
        EXPECT_EQ(expected_mask, got_mask[idx]);
      }
    }
  }
}

Domain<CreateCopySpec> CreateCopySpecDomain() {
  return StructOf<CreateCopySpec>(
      /*source_is_jpeg=*/Arbitrary<bool>(),
      /*wrap_source_in_vrt=*/Arbitrary<bool>(),
      /*width=*/InRange<uint8_t>(1, 48),
      /*height=*/InRange<uint8_t>(1, 48),
      /*bands=*/InRange<uint8_t>(0, 5),
      /*data_type_mode=*/InRange<uint8_t>(0, 2),
      /*strict=*/Arbitrary<bool>(),
      /*has_color_table=*/Arbitrary<bool>(),
      /*four_band_cmyk_interp=*/Arbitrary<bool>(),
      /*four_band_alpha_interp=*/Arbitrary<bool>(),
      /*has_per_dataset_mask=*/Arbitrary<bool>(),
      /*uniform_pixels=*/Arbitrary<bool>(),
      /*pixel_pattern=*/VectorOf(Arbitrary<uint8_t>()).WithMaxSize(64),
      /*quality=*/InRange<int>(-5, 105),
      /*specify_quality=*/Arbitrary<bool>(),
      /*progressive=*/Arbitrary<bool>(),
      /*arithmetic=*/Arbitrary<bool>(),
      /*lossless_copy_mode=*/InRange<uint8_t>(0, 2),
      /*worldfile=*/Arbitrary<bool>(),
      /*internal_mask=*/Arbitrary<bool>(),
      /*exif_thumbnail=*/Arbitrary<bool>(),
      /*thumbnail_width=*/ElementOf<int>({0, 10, 32, 64, 1500}),
      /*thumbnail_height=*/ElementOf<int>({0, 10, 32, 64, 1500}),
      /*write_exif_metadata=*/Arbitrary<bool>(),
      /*write_xmp=*/Arbitrary<bool>(),
      /*comment=*/OptionalOf(String().WithMaxSize(128)),
      /*icc_mode=*/InRange<uint8_t>(0, 2),
      /*create_only_visible_at_close_time=*/Arbitrary<bool>(),
      /*open_after_copy=*/Arbitrary<bool>(),
      /*write_rgb=*/Arbitrary<bool>(),
      /*write_mask_msb=*/Arbitrary<bool>(),
      /*include_exif_tags=*/Arbitrary<bool>(),
      /*include_non_exif_metadata=*/Arbitrary<bool>(),
      /*include_xmp_metadata=*/Arbitrary<bool>(),
      /*progress_mode=*/InRange<uint8_t>(0, 2),
      /*wide_for_exif_overview=*/Arbitrary<bool>());
}

std::vector<std::tuple<CreateCopySpec>> BuildCreateCopySeeds() {
  return {
      // 1. 3-band MEM with WORLDFILE, COMMENT, ICC, EXIF_THUMBNAIL, non-EXIF
      // MD.
      {CreateCopySpec{.width = 40,
                      .height = 40,
                      .bands = 3,
                      .quality = 85,
                      .worldfile = true,
                      .exif_thumbnail = true,
                      .thumbnail_width = 32,
                      .thumbnail_height = 32,
                      .comment = "SeedComment",
                      .icc_mode = 1,
                      .include_exif_tags = true,
                      .include_non_exif_metadata = true}},
      // 2. Lossless copy from JPEG with EXIF, XMP, mask, and VRT wrap.
      {CreateCopySpec{.source_is_jpeg = true,
                      .wrap_source_in_vrt = true,
                      .width = 16,
                      .height = 16,
                      .bands = 3,
                      .has_per_dataset_mask = true,
                      .lossless_copy_mode = 1,
                      .worldfile = true,
                      .create_only_visible_at_close_time = true,
                      .include_exif_tags = true,
                      .include_xmp_metadata = true}},
      // 3. Arithmetic + progressive + mask MSB + 1-band.
      {CreateCopySpec{.width = 12,
                      .height = 8,
                      .bands = 1,
                      .has_per_dataset_mask = true,
                      .progressive = true,
                      .arithmetic = true,
                      .write_mask_msb = true}},
      // 4. GDAL_OPEN_AFTER_COPY=NO stub check + JPEG_WRITE_RGB=YES.
      {CreateCopySpec{.width = 8,
                      .height = 8,
                      .bands = 3,
                      .open_after_copy = false,
                      .write_rgb = true}},
      // 5. 4-band CMYK + alpha/strict rejections.
      {CreateCopySpec{
          .width = 8, .height = 8, .bands = 4, .four_band_cmyk_interp = false}},
      // 6. Wide 3-band MEM exercising EXIF_THUMBNAIL InitEXIFOverview + uniform
      // pixels.
      {CreateCopySpec{.width = 40,
                      .height = 40,
                      .bands = 3,
                      .uniform_pixels = true,
                      .quality = 85,
                      .exif_thumbnail = true,
                      .thumbnail_width = 32,
                      .thumbnail_height = 32,
                      .include_exif_tags = true,
                      .wide_for_exif_overview = true}},
  };
}

FUZZ_TEST(JpgDatasetFuzzTest, CreateCopyRoundTripsImagesAndOptions)
    .WithDomains(CreateCopySpecDomain())
    .WithSeeds(BuildCreateCopySeeds);

struct RecordedMarker {
  int marker = 0;
  unsigned int expected_len = 0;
  std::vector<uint8_t> bytes;
};

struct MarkerRecorder {
  std::vector<RecordedMarker> markers;

  static void WriteHeader(void* ctx, int marker, unsigned int datalen) {
    auto* self = static_cast<MarkerRecorder*>(ctx);
    self->markers.push_back(
        {.marker = marker, .expected_len = datalen, .bytes = {}});
  }

  static void WriteByte(void* ctx, int val) {
    auto* self = static_cast<MarkerRecorder*>(ctx);
    if (!self->markers.empty()) {
      self->markers.back().bytes.push_back(static_cast<uint8_t>(val));
    }
  }
};

void DirectJpgHelpersMatchContracts(const DirectHelpersSpec& spec) {
  RegisterJpegAndSupportingDrivers();
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_dir = NextUniqueVsiDir();
  absl::Cleanup cleanup_iteration = [&vsi_dir] {
    VSIRmdirRecursive(vsi_dir.c_str());
    CPLErrorReset();
  };

  switch (spec.helper_mode % 4) {
    case 0: {
      // JPGAddICCProfile: verify APP2 chunk framing, IDs 1..N, and exact
      // reassembly against CPLBase64DecodeInPlace.
      std::string b64_input;
      std::unique_ptr<char, CplFreeDeleter> encoded_owner;
      if (spec.use_raw_icc_string) {
        if (spec.raw_icc_base64.find('\0') != std::string::npos) {
          return;
        }
        b64_input = spec.raw_icc_base64;
      } else {
        encoded_owner.reset(CPLBase64Encode(
            static_cast<int>(spec.icc_bytes.size()), spec.icc_bytes.data()));
        if (encoded_owner == nullptr) {
          return;
        }
        b64_input = encoded_owner.get();
      }

      std::unique_ptr<char, CplFreeDeleter> decoded_copy(
          CPLStrdup(b64_input.c_str()));
      const int expected_decoded_len =
          CPLBase64DecodeInPlace(reinterpret_cast<GByte*>(decoded_copy.get()));

      MarkerRecorder recorder;
      JPGAddICCProfile(&recorder, b64_input.c_str(),
                       MarkerRecorder::WriteHeader, MarkerRecorder::WriteByte);

      std::vector<uint8_t> reassembled;
      const int expected_segments = (expected_decoded_len + 65518) / 65519;
      EXPECT_EQ(expected_segments, static_cast<int>(recorder.markers.size()));
      for (size_t idx = 0; idx < recorder.markers.size(); ++idx) {
        const RecordedMarker& seg = recorder.markers[idx];
        EXPECT_EQ(JPEG_APP0 + 2, seg.marker);
        EXPECT_EQ(seg.expected_len, seg.bytes.size());
        ASSERT_GE(seg.bytes.size(), 14U);
        EXPECT_EQ(0, std::memcmp(seg.bytes.data(), "ICC_PROFILE\0", 12));
        EXPECT_EQ(static_cast<uint8_t>((idx + 1) & 0xFF), seg.bytes[12]);
        EXPECT_EQ(static_cast<uint8_t>(expected_segments & 0xFF),
                  seg.bytes[13]);
        reassembled.insert(reassembled.end(), seg.bytes.begin() + 14,
                           seg.bytes.end());
      }
      EXPECT_EQ(expected_decoded_len, static_cast<int>(reassembled.size()));
      if (!spec.use_raw_icc_string) {
        EXPECT_THAT(reassembled, ElementsAreArray(spec.icc_bytes));
      } else if (expected_decoded_len > 0) {
        EXPECT_EQ(0, std::memcmp(reassembled.data(), decoded_copy.get(),
                                 expected_decoded_len));
      }
      break;
    }
    case 1: {
      // JPGAddEXIF: verify EXIF APP1 emission and round-trip via
      // EXIFExtractMetadata (and InitEXIFOverview when thumbnail present).
      const int width = std::clamp<int>(spec.width, 1, 64);
      const int height = std::clamp<int>(spec.height, 1, 64);
      auto src_ds = std::unique_ptr<GDALDataset>(
          MEMDataset::Create("", width, height, 3, GDT_Byte, nullptr));
      ASSERT_NE(nullptr, src_ds.get());
      const bool set_make = !spec.exif_make.empty() &&
                            spec.exif_make.find('\0') == std::string::npos;
      if (set_make) {
        src_ds->SetMetadataItem("EXIF_Make", spec.exif_make.c_str());
      }
      const bool set_model = !spec.exif_model.empty() &&
                             spec.exif_model.find('\0') == std::string::npos;
      if (set_model) {
        src_ds->SetMetadataItem("EXIF_Model", spec.exif_model.c_str());
      }
      const int orientation = std::clamp<int>(spec.exif_orientation, 1, 8);
      src_ds->SetMetadataItem("EXIF_Orientation",
                              std::format("{}", orientation).c_str());

      const int eff_thumb_w = std::clamp<int>(spec.thumb_width, 32, 64);
      const int eff_thumb_h = std::clamp<int>(spec.thumb_height, 32, 64);
      CPLStringList options;
      options.SetNameValue("WRITE_EXIF_METADATA",
                           spec.write_exif_metadata ? "YES" : "NO");
      if (spec.exif_thumbnail) {
        options.SetNameValue("EXIF_THUMBNAIL", "YES");
        options.SetNameValue("THUMBNAIL_WIDTH",
                             std::format("{}", eff_thumb_w).c_str());
        options.SetNameValue("THUMBNAIL_HEIGHT",
                             std::format("{}", eff_thumb_h).c_str());
      }

      MarkerRecorder recorder;
      JPGAddEXIF(GDT_Byte, src_ds.get(), options.List(), &recorder,
                 MarkerRecorder::WriteHeader, MarkerRecorder::WriteByte,
                 JPGDataset::CreateCopy);
      const bool expect_thumb =
          spec.exif_thumbnail && (width > eff_thumb_w && height > eff_thumb_h);
      const bool expect_marker = spec.write_exif_metadata || expect_thumb;
      EXPECT_EQ(expect_marker ? 1U : 0U, recorder.markers.size());
      for (const RecordedMarker& seg : recorder.markers) {
        EXPECT_EQ(JPEG_APP0 + 1, seg.marker);
        EXPECT_EQ(seg.expected_len, seg.bytes.size());
        EXPECT_GE(seg.bytes.size(), 14U);
        if (seg.bytes.size() >= 14) {
          EXPECT_EQ(0, std::memcmp(seg.bytes.data(), "Exif\0\0", 6));
        }
      }
      if (!recorder.markers.empty()) {
        // Re-inject emitted APP1 markers into a JPEG and verify GDAL reopens
        // EXIF tags (and the IFD1 thumbnail overview when width > 512).
        std::vector<uint8_t> carrier =
            expect_thumb
                ? EncodeJpegInMemory(
                      520, eff_thumb_h + 8, 3, JCS_RGB, JCS_YCbCr, 75, false,
                      false, false, 1,
                      std::vector<uint8_t>(520ULL * (eff_thumb_h + 8) * 3, 128))
                : std::vector<uint8_t>(kBaselineOnePixelJpeg.begin(),
                                       kBaselineOnePixelJpeg.end());
        for (const RecordedMarker& seg : recorder.markers) {
          carrier = InjectAfterSoi(carrier,
                                   MakeMarkerSegment(JPEG_APP0 + 1, seg.bytes));
        }
        const std::string exif_path =
            std::format("{}/helper_exif.jpg", vsi_dir);
        ASSERT_TRUE(WriteVsiMemBytes(exif_path, carrier));
        GDALOpenInfo open_info(exif_path.c_str(), GDAL_OF_READONLY, nullptr);
        GDALDatasetUniquePtr reopened(JPGDatasetCommon::Open(&open_info));
        ASSERT_NE(nullptr, reopened.get());
        if (spec.write_exif_metadata) {
          EXPECT_NE(nullptr, reopened->GetMetadata(""));
          EXPECT_STREQ(std::format("{}", orientation).c_str(),
                       reopened->GetMetadataItem("EXIF_Orientation"));
          if (set_make) {
            EXPECT_NE(nullptr, reopened->GetMetadataItem("EXIF_Make"));
          }
          if (set_model) {
            EXPECT_NE(nullptr, reopened->GetMetadataItem("EXIF_Model"));
          }
        }
        if (expect_thumb) {
          const int ovr_count = reopened->GetRasterBand(1)->GetOverviewCount();
          EXPECT_GE(ovr_count, 1);
          if (ovr_count >= 1) {
            GDALRasterBand* exif_ovr =
                reopened->GetRasterBand(1)->GetOverview(ovr_count - 1);
            ASSERT_NE(nullptr, exif_ovr);
            EXPECT_EQ(eff_thumb_w, exif_ovr->GetXSize());
            EXPECT_EQ(eff_thumb_h, exif_ovr->GetYSize());
          }
        }
      }
      break;
    }
    case 2: {
      // JPGAppendMask: verify bit packing and mask band round-trip.
      const int w = std::clamp<int>(spec.width, 1, 64);
      const int h = std::clamp<int>(spec.height, 1, 64);
      auto mask_ds = std::unique_ptr<GDALDataset>(
          MEMDataset::Create("", w, h, 1, GDT_Byte, nullptr));
      ASSERT_NE(nullptr, mask_ds.get());
      std::vector<uint8_t> mask_pixels(static_cast<size_t>(w) * h, 0);
      for (size_t idx = 0; idx < mask_pixels.size(); ++idx) {
        mask_pixels[idx] = spec.mask_bits.empty()
                               ? static_cast<uint8_t>((idx % 2 == 0) ? 255 : 0)
                               : spec.mask_bits[idx % spec.mask_bits.size()];
      }
      ASSERT_EQ(CE_None, mask_ds->GetRasterBand(1)->RasterIO(
                             GF_Write, 0, 0, w, h, mask_pixels.data(), w, h,
                             GDT_Byte, 0, 0, nullptr));

      const std::vector<uint8_t> base_jpg = EncodeJpegInMemory(
          w, h, 1, JCS_GRAYSCALE, JCS_GRAYSCALE, 80, false, false, false, 1,
          std::vector<uint8_t>(static_cast<size_t>(w) * h, 128));
      const std::string jpg_path = std::format("{}/append_mask.jpg", vsi_dir);
      ASSERT_TRUE(WriteVsiMemBytes(jpg_path, base_jpg));

      CPLConfigOptionSetter write_order_setter(
          "JPEG_WRITE_MASK_BIT_ORDER", spec.mask_msb ? "MSB" : "LSB", false);
      const std::string target_path =
          spec.missing_mask_target ? "/vsimem/nonexistent_dir_zz/missing.jpg"
                                   : jpg_path;
      GDALProgressFunc progress_func =
          spec.abort_mask_progress ? AbortAtZeroProgress : GDALDummyProgress;
      const CPLErr err =
          JPGAppendMask(target_path.c_str(), mask_ds->GetRasterBand(1),
                        progress_func, nullptr);
      if (spec.missing_mask_target || spec.abort_mask_progress) {
        EXPECT_EQ(CE_Failure, err);
        return;
      }
      ASSERT_EQ(CE_None, err);

      CPLConfigOptionSetter read_order_setter(
          "JPEG_MASK_BIT_ORDER", spec.mask_msb ? "MSB" : "LSB", false);
      GDALOpenInfo reopen_info(jpg_path.c_str(), GDAL_OF_READONLY, nullptr);
      std::unique_ptr<GDALDataset> ds(JPGDatasetCommon::Open(&reopen_info));
      ASSERT_NE(nullptr, ds.get());
      EXPECT_EQ(GMF_PER_DATASET, ds->GetRasterBand(1)->GetMaskFlags());
      GDALRasterBand* mask_band = ds->GetRasterBand(1)->GetMaskBand();
      ASSERT_NE(nullptr, mask_band);
      std::vector<uint8_t> got_mask(static_cast<size_t>(w) * h, 0);
      ASSERT_EQ(CE_None,
                mask_band->RasterIO(GF_Read, 0, 0, w, h, got_mask.data(), w, h,
                                    GDT_Byte, 0, 0, nullptr));
      for (size_t idx = 0; idx < got_mask.size(); ++idx) {
        EXPECT_EQ(mask_pixels[idx] != 0 ? 255 : 0, got_mask[idx]);
      }
      break;
    }
    default: {
      // JPGCreateBand: verify default metadata and null-file guards.
      auto stub_ds = std::make_unique<JPGDataset>();
      std::unique_ptr<GDALRasterBand> band(JPGCreateBand(stub_ds.get(), 1));
      ASSERT_NE(nullptr, band);
      EXPECT_STREQ("JPEG",
                   band->GetMetadataItem("COMPRESSION", "IMAGE_STRUCTURE"));
      EXPECT_EQ(nullptr, band->GetMaskBand());
      EXPECT_EQ(0, band->GetMaskFlags());
      EXPECT_EQ(nullptr, stub_ds->GetMetadata("COLOR_PROFILE"));
      MarkerRecorder null_icc_recorder;
      JPGAddICCProfile(&null_icc_recorder, nullptr, MarkerRecorder::WriteHeader,
                       MarkerRecorder::WriteByte);
      EXPECT_TRUE(null_icc_recorder.markers.empty());
      break;
    }
  }
}

Domain<DirectHelpersSpec> DirectHelpersSpecDomain() {
  return StructOf<DirectHelpersSpec>(
      /*helper_mode=*/InRange<uint8_t>(0, 3),
      /*icc_bytes=*/VectorOf(Arbitrary<uint8_t>()).WithMaxSize(70000),
      /*raw_icc_base64=*/String().WithMaxSize(256),
      /*use_raw_icc_string=*/Arbitrary<bool>(),
      /*exif_make=*/String().WithMaxSize(64),
      /*exif_model=*/String().WithMaxSize(64),
      /*exif_orientation=*/InRange<uint8_t>(1, 8),
      /*write_exif_metadata=*/Arbitrary<bool>(),
      /*exif_thumbnail=*/Arbitrary<bool>(),
      /*thumb_width=*/InRange<uint8_t>(32, 64),
      /*thumb_height=*/InRange<uint8_t>(32, 64),
      /*width=*/InRange<uint8_t>(1, 64),
      /*height=*/InRange<uint8_t>(1, 64),
      /*mask_bits=*/VectorOf(Arbitrary<uint8_t>()).WithMaxSize(128),
      /*mask_msb=*/Arbitrary<bool>(),
      /*abort_mask_progress=*/Arbitrary<bool>(),
      /*missing_mask_target=*/Arbitrary<bool>());
}

std::vector<std::tuple<DirectHelpersSpec>> BuildDirectHelpersSeeds() {
  return {
      // Multi-chunk ICC (> 65519 bytes).
      {DirectHelpersSpec{.helper_mode = 0,
                         .icc_bytes = std::vector<uint8_t>(66000, 0x5A)}},
      // JPGAddEXIF with thumbnail (width/height > thumb size).
      {DirectHelpersSpec{.helper_mode = 1,
                         .exif_make = "TestMake",
                         .exif_model = "TestModel",
                         .exif_thumbnail = true,
                         .thumb_width = 32,
                         .thumb_height = 32,
                         .width = 40,
                         .height = 40}},
      // JPGAppendMask LSB & MSB.
      {DirectHelpersSpec{.helper_mode = 2,
                         .width = 16,
                         .height = 4,
                         .mask_bits = {255, 0, 128, 0},
                         .mask_msb = false}},
      {DirectHelpersSpec{.helper_mode = 2,
                         .width = 16,
                         .height = 4,
                         .mask_bits = {255, 0, 128, 0},
                         .mask_msb = true}},
      // JPGCreateBand.
      {DirectHelpersSpec{.helper_mode = 3}},
  };
}

FUZZ_TEST(JpgDatasetFuzzTest, DirectJpgHelpersMatchContracts)
    .WithDomains(DirectHelpersSpecDomain())
    .WithSeeds(BuildDirectHelpersSeeds);

void VsiDataIoHandlesIoFaultsCleanly(const VsiIoFuzzSpec& spec) {
  RegisterJpegAndSupportingDrivers();
  WithQuietHandler quiet;
  CPLErrorReset();

  const std::string vsi_prefix = NextUniqueHandlerPrefix();
  ControllableVsiHandler vsi_handler;
  VSIFileManager::InstallHandler(vsi_prefix, &vsi_handler);
  absl::Cleanup remove_handler = [&vsi_prefix] {
    VSIFileManager::RemoveHandler(vsi_prefix);
    CPLErrorReset();
  };

  const std::string vsi_path = std::format("{}io_test.jpg", vsi_prefix);
  const uint8_t mode = spec.mode % 4;

  if (mode == 0) {
    // Direct jpeg_vsiio_dest compress with write/flush error injection and
    // cinfo.dest reuse.
    JpegTestErrorManager error_mgr;
    InitJpegTestErrorManager(&error_mgr);
    struct jpeg_compress_struct cinfo = {};
    cinfo.err = &error_mgr.pub;
    jpeg_create_compress(&cinfo);
    absl::Cleanup destroy_cinfo = [&cinfo] { jpeg_destroy_compress(&cinfo); };

    if (spec.reuse_jpeg_struct) {
      const std::string warmup_path = std::format("{}warmup.jpg", vsi_prefix);
      vsi_handler.ConfigureForWrite(warmup_path);
      VSILFILE* warmup_file = VSIFOpenL(warmup_path.c_str(), "wb");
      if (warmup_file != nullptr) {
        std::vector<uint8_t> small_pixels(4 * 4, 128);
        (void)RunVsiCompressPod(&cinfo, &error_mgr, warmup_file, 4, 4, 1,
                                JCS_GRAYSCALE, JCS_GRAYSCALE, 80, false, false,
                                false, 1, small_pixels.data());
        EXPECT_EQ(0, VSIFCloseL(warmup_file));
      }
    }

    const int width = spec.large_payload ? 96 : 8;
    const int height = spec.large_payload ? 96 : 8;
    const int components = spec.large_payload ? 3 : 1;
    std::vector<uint8_t> pixels(
        static_cast<size_t>(width) * height * components, 0);
    uint32_t rng_state = 0x12345678U;
    for (size_t idx = 0; idx < pixels.size(); ++idx) {
      rng_state = rng_state * 1664525U + 1013904223U;
      pixels[idx] = static_cast<uint8_t>(rng_state >> 24);
    }

    vsi_handler.ConfigureForWrite(vsi_path);
    vsi_handler.set_fail_write_on_call(spec.fail_write_on_call);
    vsi_handler.set_fail_flush(spec.fail_flush);

    VSILFILE* outfile = VSIFOpenL(vsi_path.c_str(), "wb");
    ASSERT_NE(nullptr, outfile);
    absl::Cleanup close_outfile = [outfile] {
      EXPECT_EQ(0, VSIFCloseL(outfile));
    };

    error_mgr.last_error_code = 0;
    const bool ok =
        RunVsiCompressPod(&cinfo, &error_mgr, outfile, width, height,
                          components, components == 1 ? JCS_GRAYSCALE : JCS_RGB,
                          components == 1 ? JCS_GRAYSCALE : JCS_YCbCr, 95,
                          false, false, false, 1, pixels.data());
    if (spec.fail_write_on_call == 0 && !spec.fail_flush) {
      ASSERT_TRUE(ok);
    }
    if (!ok) {
      EXPECT_EQ(JERR_FILE_WRITE, error_mgr.last_error_code);
    } else {
      const std::string& encoded_buffer = vsi_handler.buffer();
      ASSERT_GE(encoded_buffer.size(), 4U);
      EXPECT_EQ('\xFF', encoded_buffer[0]);
      EXPECT_EQ('\xD8', encoded_buffer[1]);
      EXPECT_EQ('\xFF', encoded_buffer[encoded_buffer.size() - 2]);
      EXPECT_EQ('\xD9', encoded_buffer[encoded_buffer.size() - 1]);

      if (spec.fail_write_on_call == 0 && !spec.fail_flush) {
        const std::string verify_path =
            std::format("{}roundtrip_verify.jpg", vsi_prefix);
        vsi_handler.ConfigureForRead(verify_path, encoded_buffer);
        vsi_handler.set_fail_read_on_call(0);
        vsi_handler.set_fail_close(false);
        VSILFILE* verify_file = VSIFOpenL(verify_path.c_str(), "rb");
        ASSERT_NE(nullptr, verify_file);
        absl::Cleanup close_verify = [verify_file] {
          EXPECT_EQ(0, VSIFCloseL(verify_file));
        };
        JpegTestErrorManager dec_err;
        InitJpegTestErrorManager(&dec_err);
        struct jpeg_decompress_struct dinfo = {};
        dinfo.err = &dec_err.pub;
        jpeg_create_decompress(&dinfo);
        absl::Cleanup destroy_dinfo = [&dinfo] {
          jpeg_destroy_decompress(&dinfo);
        };
        std::vector<uint8_t> row_buf(static_cast<size_t>(width) * components,
                                     0);
        int dec_w = 0;
        int dec_h = 0;
        int dec_c = 0;
        EXPECT_TRUE(RunVsiDecompressPod(&dinfo, &dec_err, verify_file, 0,
                                        row_buf.data(), row_buf.size(), &dec_w,
                                        &dec_h, &dec_c));
        EXPECT_EQ(width, dec_w);
        EXPECT_EQ(height, dec_h);
        EXPECT_EQ(components, dec_c);
      }
    }
    return;
  }

  if (mode == 1) {
    // Direct jpeg_vsiio_src decompress with multi-buffer APPn skips,
    // truncation, empty stream, and read faults.
    const std::vector<uint8_t> src_pixels = MakePixels(32, 32, 3, {});
    std::vector<uint8_t> raw_jpeg = EncodeJpegInMemory(
        32, 32, 3, JCS_RGB, JCS_YCbCr, 90, false, false, false, 1, src_pixels);
    if (spec.large_payload) {
      std::vector<uint8_t> big_app5(9500, 0x55);
      raw_jpeg = InjectAfterSoi(raw_jpeg, MakeMarkerSegment(0xE5, big_app5));
    }
    if (spec.empty_input) {
      raw_jpeg.clear();
    } else if (spec.truncate_input && raw_jpeg.size() > 64) {
      raw_jpeg.resize(raw_jpeg.size() - 64);
    }

    JpegTestErrorManager error_mgr;
    InitJpegTestErrorManager(&error_mgr);
    struct jpeg_decompress_struct dinfo = {};
    dinfo.err = &error_mgr.pub;
    jpeg_create_decompress(&dinfo);
    absl::Cleanup destroy_dinfo = [&dinfo] { jpeg_destroy_decompress(&dinfo); };

    std::vector<uint8_t> row_buffer(32 * 3, 0);
    int out_w = 0;
    int out_h = 0;
    int out_c = 0;

    if (spec.reuse_jpeg_struct) {
      const std::string warmup_path =
          std::format("{}dec_warmup.jpg", vsi_prefix);
      vsi_handler.ConfigureForRead(warmup_path,
                                   std::string(kBaselineOnePixelJpeg));
      VSILFILE* warmup_file = VSIFOpenL(warmup_path.c_str(), "rb");
      if (warmup_file != nullptr) {
        (void)RunVsiDecompressPod(&dinfo, &error_mgr, warmup_file, 0,
                                  row_buffer.data(), row_buffer.size(), &out_w,
                                  &out_h, &out_c);
        EXPECT_EQ(0, VSIFCloseL(warmup_file));
      }
    }

    vsi_handler.ConfigureForRead(vsi_path,
                                 std::string(raw_jpeg.begin(), raw_jpeg.end()));
    vsi_handler.set_fail_read_on_call(spec.fail_read_on_call);
    vsi_handler.set_short_read_bytes(spec.short_read_bytes);

    VSILFILE* infile = VSIFOpenL(vsi_path.c_str(), "rb");
    ASSERT_NE(nullptr, infile);
    absl::Cleanup close_infile = [infile] { EXPECT_EQ(0, VSIFCloseL(infile)); };

    error_mgr.last_error_code = 0;
    error_mgr.saw_eof_warning = false;
    const bool ok = RunVsiDecompressPod(
        &dinfo, &error_mgr, infile, spec.skip_bytes, row_buffer.data(),
        row_buffer.size(), &out_w, &out_h, &out_c);
    if (spec.empty_input) {
      EXPECT_FALSE(ok);
      EXPECT_EQ(JERR_INPUT_EMPTY, error_mgr.last_error_code);
    } else if (!spec.truncate_input && spec.fail_read_on_call == 0 &&
               spec.skip_bytes <= 0) {
      EXPECT_TRUE(ok);
      EXPECT_EQ(32, out_w);
      EXPECT_EQ(32, out_h);
      EXPECT_EQ(3, out_c);
    } else if (spec.truncate_input && spec.fail_read_on_call == 0 &&
               spec.skip_bytes == 0) {
      EXPECT_TRUE(error_mgr.saw_eof_warning);
    }
    return;
  }

  if (mode == 2) {
    // JPGDataset read/metadata/ReadCompressedData/Close fault injection.
    const std::vector<uint8_t> src_pixels = MakePixels(16, 16, 3, {});
    const std::vector<uint8_t> jpeg = EncodeJpegInMemory(
        16, 16, 3, JCS_RGB, JCS_YCbCr, 85, false, false, false, 1, src_pixels);
    vsi_handler.ConfigureForRead(vsi_path,
                                 std::string(jpeg.begin(), jpeg.end()));
    vsi_handler.set_fail_open(spec.fail_open);
    vsi_handler.set_fail_read_on_call(spec.fail_read_on_call);
    vsi_handler.set_short_read_bytes(spec.short_read_bytes);
    vsi_handler.set_fail_close(spec.fail_close);

    GDALOpenInfo open_info(vsi_path.c_str(), GDAL_OF_READONLY, nullptr);
    std::unique_ptr<GDALDataset> dataset(JPGDatasetCommon::Open(&open_info));
    if (dataset == nullptr) {
      return;
    }
    (void)dataset->GetMetadata("EXIF");
    (void)dataset->GetMetadata("xml:XMP");
    (void)dataset->GetMetadata("COLOR_PROFILE");
    std::vector<uint8_t> pixel_buffer(16 * 16 * 3, 0);
    (void)dataset->RasterIO(GF_Read, 0, 0, 16, 16, pixel_buffer.data(), 16, 16,
                            GDT_Byte, 3, nullptr, 3, 16 * 3, 1, nullptr);
    void* compressed_buffer = nullptr;
    size_t compressed_size = 0;
    if (dataset->ReadCompressedData("JPEG", 0, 0, 16, 16, 3, nullptr,
                                    &compressed_buffer, &compressed_size,
                                    nullptr) == CE_None) {
      VSIFree(compressed_buffer);
    }
    const CPLErr close_err = dataset->Close();
    EXPECT_EQ(spec.fail_close ? CE_Failure : CE_None, close_err);
    return;
  }

  // TODO(schwehr): Upstream JPGDataset::CreateCopyStage2 + helpers
  // (jpgdataset.cpp:3981, 4269, 4286, 4780) can leak marker buffers on libjpeg
  // longjmp unwinding during VSI write faults. Disable EXIF/ICC here until
  // upstream frees marker buffers on setjmp error paths.
  GDALDriver* jpeg_driver = GetRegisteredJpegDriver();
  ASSERT_NE(nullptr, jpeg_driver);
  vsi_handler.ConfigureForWrite(vsi_path);
  vsi_handler.set_fail_open(spec.fail_open);
  vsi_handler.set_fail_write_on_call(spec.fail_write_on_call);
  vsi_handler.set_fail_close(spec.fail_close);

  auto src_ds = std::unique_ptr<GDALDataset>(
      MEMDataset::Create("", 64, 64, 3, GDT_Byte, nullptr));
  ASSERT_NE(nullptr, src_ds.get());
  std::vector<uint8_t> entropy_pixels(64 * 64 * 3, 0);
  uint32_t rng_state = 0xCAFEBABEU;
  for (size_t idx = 0; idx < entropy_pixels.size(); ++idx) {
    rng_state = rng_state * 1664525U + 1013904223U;
    entropy_pixels[idx] = static_cast<uint8_t>(rng_state >> 24);
  }
  (void)src_ds->RasterIO(GF_Write, 0, 0, 64, 64, entropy_pixels.data(), 64, 64,
                         GDT_Byte, 3, nullptr, 3, 64 * 3, 1, nullptr);

  CPLStringList options;
  options.SetNameValue("WRITE_EXIF_METADATA", "NO");
  if (spec.create_only_visible_at_close_time) {
    options.SetNameValue("@CREATE_ONLY_VISIBLE_AT_CLOSE_TIME", "YES");
  }
  GDALDatasetUniquePtr created(
      jpeg_driver->CreateCopy(vsi_path.c_str(), src_ds.get(), FALSE,
                              options.List(), GDALDummyProgress, nullptr));
  if (spec.fail_open || spec.fail_close) {
    EXPECT_EQ(nullptr, created.get());
  } else if (spec.fail_write_on_call == 0) {
    ASSERT_NE(nullptr, created.get());
    EXPECT_GT(vsi_handler.read_calls(), 0);
    EXPECT_EQ(64, created->GetRasterXSize());
    EXPECT_EQ(64, created->GetRasterYSize());
    EXPECT_EQ(3, created->GetRasterCount());
  }
}

Domain<VsiIoFuzzSpec> VsiIoFuzzSpecDomain() {
  return StructOf<VsiIoFuzzSpec>(
      /*mode=*/InRange<uint8_t>(0, 3),
      /*reuse_jpeg_struct=*/Arbitrary<bool>(),
      /*large_payload=*/Arbitrary<bool>(),
      /*truncate_input=*/Arbitrary<bool>(),
      /*empty_input=*/Arbitrary<bool>(),
      /*skip_bytes=*/InRange<int32_t>(-16, 65536),
      /*fail_open=*/Arbitrary<bool>(),
      /*fail_read_on_call=*/InRange(0, 12),
      /*short_read_bytes=*/InRange<size_t>(0, 16),
      /*fail_write_on_call=*/InRange(0, 12),
      /*fail_flush=*/Arbitrary<bool>(),
      /*fail_close=*/Arbitrary<bool>(),
      /*create_only_visible_at_close_time=*/Arbitrary<bool>());
}

std::vector<std::tuple<VsiIoFuzzSpec>> BuildVsiIoSeeds() {
  return {
      // Compress reuse + multi-buffer + write/flush errors.
      {VsiIoFuzzSpec{
          .mode = 0, .reuse_jpeg_struct = true, .large_payload = true}},
      {VsiIoFuzzSpec{
          .mode = 0, .large_payload = true, .fail_write_on_call = 1}},
      {VsiIoFuzzSpec{.mode = 0, .fail_write_on_call = 1}},
      {VsiIoFuzzSpec{.mode = 0, .fail_flush = true}},
      // Decompress reuse + multi-buffer skip + empty + truncated.
      {VsiIoFuzzSpec{.mode = 1,
                     .reuse_jpeg_struct = true,
                     .large_payload = true,
                     .skip_bytes = 5000}},
      {VsiIoFuzzSpec{.mode = 1, .skip_bytes = -4}},
      {VsiIoFuzzSpec{.mode = 1, .empty_input = true}},
      {VsiIoFuzzSpec{.mode = 1, .truncate_input = true}},
      // Driver read and CreateCopy fault injection.
      {VsiIoFuzzSpec{.mode = 2, .fail_close = true}},
      {VsiIoFuzzSpec{.mode = 3}},
      {VsiIoFuzzSpec{.mode = 3,
                     .fail_write_on_call = 1,
                     .create_only_visible_at_close_time = true}},
      {VsiIoFuzzSpec{.mode = 3, .fail_close = true}},
  };
}

FUZZ_TEST(JpgDatasetFuzzTest, VsiDataIoHandlesIoFaultsCleanly)
    .WithDomains(VsiIoFuzzSpecDomain())
    .WithSeeds(BuildVsiIoSeeds);

}  // namespace
}  // namespace autotest2
