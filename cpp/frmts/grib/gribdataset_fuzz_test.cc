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
// Fuzz tests for the GDAL GRIB raster and multidimensional driver
// (gribdataset.h, gribdataset.cpp, gribcreatecopy.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/gribdataset.h
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/gribdataset.cpp
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/gribcreatecopy.cpp
//   https://gdal.org/drivers/raster/grib.html

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>  // NOLINT
#include <format>      // NOLINT
#include <memory>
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
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/autotest2/cpp/util/vsimem.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"
#include "third_party/gdal/frmts/grib/gribdataset.h"  // IWYU pragma: associated
#include "third_party/gdal/frmts/grib/gribdrivercore.h"
#include "third_party/gdal/frmts/mem/memdataset.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_geotransform.h"
#include "third_party/gdal/gcore/gdal_multidim.h"
#include "third_party/gdal/gcore/gdal_openinfo.h"
#include "third_party/gdal/ogr/ogr_core.h"
#include "third_party/gdal/ogr/ogr_spatialref.h"
#include "third_party/gdal/port/cpl_conv.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_progress.h"
#include "third_party/gdal/port/cpl_string.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

using ::testing::AnyOf;

constexpr char kVsiDir[] = "/vsimem/gribdataset_fuzz_test";
constexpr std::string_view kTestDataPath =
    "google3/third_party/gdal/autotest2/cpp/frmts/grib/testdata";

// Bounds pixel-reading and CreateCopy fuzz allocations so malformed dimensions
// cannot cause multi-gigabyte OOMs inside a fuzzing worker process.
constexpr int kMaxRasterDimension = 65536;
constexpr int kMaxRasterPixels = 1024 * 1024;
constexpr int kMaxFullReadPixels = 65536;
constexpr int kMaxBandsExercised = 4;
constexpr int kMaxMultiDimArraysExercised = 8;
constexpr size_t kMaxMultiDimSliceExtent = 8;

constexpr std::array<const char*, 5> kSubgridCreateOptions = {
    "WRITE_SUBGRIDS=YES", "BAND_1_PDS_PDTN=0",
    "BAND_1_PDS_TEMPLATE_ASSEMBLED_VALUES=0 0 2 0 81 0 0 1 0 103 0 2 255 0 0",
    "BAND_2_PDS_PDTN=0",
    "BAND_2_PDS_TEMPLATE_ASSEMBLED_VALUES="
    "1 1 2 0 81 0 0 1 6 103 0 2 255 0 0"};

struct RasterOpenConfig {
  bool write_sidecar_idx = false;
  bool open_option_use_idx = true;
  bool normalize_units = true;
  bool pds_all_bands = true;
  bool zero_cache_max = false;
  bool adjust_longitude_range = true;
  bool use_default_spheroid = false;
  bool use_vsisubfile = false;
  uint8_t subfile_prefix_len = 0;
};

enum class DataTypeChoice {
  kByte,
  kInt16,
  kUInt16,
  kInt32,
  kUInt32,
  kFloat32,
  kFloat64,
};

enum class DataEncodingChoice {
  kAuto,
  kSimplePacking,
  kComplexPacking,
  kIeeeFloatingPoint,
  kPng,
  kJpeg2000,
};

enum class SrsChoice {
  kWgs84,
  kGrs80,
  kSphere,
  kRotatedGrib,
  kRotatedCf,
  kMercator1Sp,
  kMercator2Sp,
  kTransverseMercator,
  kPolarStereographic,
  kLambertConformal1Sp,
  kLambertConformal2Sp,
  kAlbersEqualArea,
  kLambertAzimuthal,
};

struct CreateCopySpec {
  int width = 4;
  int height = 2;
  int band_count = 1;
  DataTypeChoice data_type = DataTypeChoice::kFloat32;
  DataEncodingChoice data_encoding = DataEncodingChoice::kAuto;
  SrsChoice srs_choice = SrsChoice::kWgs84;
  std::vector<double> pixel_values = {273.15, 274.15, 275.15, 276.15,
                                      277.15, 278.15, 279.15, 280.15};
  bool has_nodata = false;
  double nodata_value = -9999.0;
  bool write_subgrids = false;
  bool adjust_longitude_range = true;
  bool global_wrap_360 = false;
  int nbits = 0;
  int decimal_scale_factor = 0;
  int spatial_differencing_order = 0;
  int compression_ratio = 1;
  int discipline = 0;
  bool use_kelvin_input_unit = false;
};

void RegisterGribDrivers() {
  // Register JP2KAK and PNG in addition to GRIB (intentional exception to
  // autotest2/cpp/AGENTS.md section 8) because GRIBDataset::CreateCopy()
  // invokes those drivers for JPEG2000 and PNG data encodings.
  static const bool kRegistered = []() {
    GDALRegister_JP2KAK();
    GDALRegister_PNG();
    GDALRegister_GRIB();
    return true;
  }();
  (void)kRegistered;
}

constexpr uint16_t ReadU16BE(const char* data) {
  return static_cast<uint16_t>(
      (static_cast<uint16_t>(static_cast<uint8_t>(data[0])) << 8) |
      static_cast<uint16_t>(static_cast<uint8_t>(data[1])));
}

constexpr uint32_t ReadU24BE(const char* data) {
  return (static_cast<uint32_t>(static_cast<uint8_t>(data[0])) << 16) |
         (static_cast<uint32_t>(static_cast<uint8_t>(data[1])) << 8) |
         static_cast<uint32_t>(static_cast<uint8_t>(data[2]));
}

constexpr uint32_t ReadU32BE(const char* data) {
  return (static_cast<uint32_t>(static_cast<uint8_t>(data[0])) << 24) |
         (static_cast<uint32_t>(static_cast<uint8_t>(data[1])) << 16) |
         (static_cast<uint32_t>(static_cast<uint8_t>(data[2])) << 8) |
         static_cast<uint32_t>(static_cast<uint8_t>(data[3]));
}

template <typename Fn>
bool AnyGrib2MessageMatches(std::string_view data, Fn&& predicate) {
  size_t pos = 0;
  while ((pos = data.find("GRIB", pos)) != std::string_view::npos) {
    if (pos + 16 <= data.size() && static_cast<uint8_t>(data[pos + 7]) == 2 &&
        ReadU32BE(&data[pos + 8]) == 0) {
      const uint32_t grib_len = ReadU32BE(&data[pos + 12]);
      if (predicate(data, pos, grib_len)) {
        return true;
      }
    }
    ++pos;
  }
  return false;
}

// TODO(schwehr): Remove once upstream degrib2.cpp ReadSECT0() rejects GRIB2
// messages with gribLen < SECT0LEN_WORD * 4 (16 bytes) (NULL deref / heap
// buffer overflow at degrib2.cpp:1021,1023).
bool HasUndersizedGrib2Section0(std::string_view data) {
  return AnyGrib2MessageMatches(
      data, [](std::string_view /*bytes*/, size_t /*pos*/, uint32_t grib_len) {
        return grib_len < 16;
      });
}

// TODO(schwehr): Remove once upstream degrib2.cpp FindSectLen() validates
// Section 1 length (16 + ns[1] signed overflow / negative curTot OOB read at
// degrib2.cpp:611-612).
bool HasOverflowingGrib2Section1Length(std::string_view data) {
  return AnyGrib2MessageMatches(data, [](std::string_view bytes, size_t pos,
                                         uint32_t grib_len) {
    if (grib_len < 16) {
      return false;
    }
    const size_t msg_end =
        pos + std::min(static_cast<size_t>(grib_len), bytes.size() - pos);
    return pos + 21 <= msg_end && static_cast<uint8_t>(bytes[pos + 20]) == 1 &&
           ReadU32BE(&bytes[pos + 16]) > 0x7FFFFFEFU;
  });
}

// TODO(schwehr): Remove once upstream g2clib comunpack.c:150-169 uses bounded
// gbit2() for DRS Template 5.3 spatial differencing descriptors.
bool HasTruncatedGrib2Drs53Descriptors(std::string_view data) {
  return AnyGrib2MessageMatches(
      data, [](std::string_view bytes, size_t pos, uint32_t grib_len) {
        if (grib_len < 16) {
          return false;
        }
        const size_t msg_end =
            pos + std::min(static_cast<size_t>(grib_len), bytes.size() - pos);
        size_t sec_pos = pos + 16;
        uint32_t pending_drs53_bytes = 0;
        while (sec_pos + 4 <= msg_end) {
          if (bytes.substr(sec_pos, 4) == "7777" || sec_pos + 5 > msg_end) {
            break;
          }
          const uint32_t sec_len = ReadU32BE(&bytes[sec_pos]);
          const uint8_t sec_num = static_cast<uint8_t>(bytes[sec_pos + 4]);
          if (sec_len == 0 || sec_len >= 0x80000000U ||
              sec_len > msg_end - sec_pos) {
            break;
          }
          if (sec_num == 5 && sec_len >= 49) {
            const uint16_t drtn = ReadU16BE(&bytes[sec_pos + 9]);
            if (drtn == 3) {
              const uint8_t order = static_cast<uint8_t>(bytes[sec_pos + 47]);
              const uint32_t octets = static_cast<uint8_t>(bytes[sec_pos + 48]);
              if (octets > 4) {
                return true;
              }
              pending_drs53_bytes = ((order == 2) ? 3u : 2u) * octets;
            }
          } else if (sec_num == 7 && pending_drs53_bytes > 0) {
            if (sec_len < 5 || sec_len - 5 < pending_drs53_bytes) {
              return true;
            }
            pending_drs53_bytes = 0;
          }
          sec_pos += sec_len;
        }
        return false;
      });
}

bool HasKnownUpstreamGrib2Bug(std::string_view data) {
  return HasUndersizedGrib2Section0(data) ||
         HasOverflowingGrib2Section1Length(data) ||
         HasTruncatedGrib2Drs53Descriptors(data);
}

// Guards fuzz workers against multi-gigabyte allocations inside ReadGrib2Record
// / degrib2 (which allows up to 100M grid points, ~2 GB total across buffers)
// and degrib1 before unpacking starts.
bool HasOversizedGribGrid(std::string_view data) {
  const bool oversized_grib2 = AnyGrib2MessageMatches(
      data, [](std::string_view bytes, size_t pos, uint32_t grib_len) {
        if (grib_len < 16) {
          return false;
        }
        const size_t msg_end =
            pos + std::min(static_cast<size_t>(grib_len), bytes.size() - pos);
        size_t sec_pos = pos + 16;
        while (sec_pos + 5 <= msg_end && bytes.substr(sec_pos, 4) != "7777") {
          const uint32_t sec_len = ReadU32BE(&bytes[sec_pos]);
          const uint8_t sec_num = static_cast<uint8_t>(bytes[sec_pos + 4]);
          if (sec_len == 0 || sec_len >= 0x80000000U ||
              sec_len > msg_end - sec_pos) {
            break;
          }
          if (sec_num == 3 && sec_len >= 10 &&
              ReadU32BE(&bytes[sec_pos + 6]) >
                  static_cast<uint32_t>(kMaxRasterPixels)) {
            return true;
          }
          sec_pos += sec_len;
        }
        return false;
      });
  if (oversized_grib2) {
    return true;
  }

  size_t pos = 0;
  while ((pos = data.find("GRIB", pos)) != std::string_view::npos) {
    if (pos + 16 <= data.size() && static_cast<uint8_t>(data[pos + 7]) == 1) {
      const uint32_t pds_len = ReadU24BE(&data[pos + 8]);
      if (pds_len >= 8 && pos + 8 + pds_len <= data.size()) {
        const uint8_t flags = static_cast<uint8_t>(data[pos + 8 + 7]);
        const size_t gds_pos = pos + 8 + pds_len;
        if ((flags & 0x80) != 0 && gds_pos + 10 <= data.size()) {
          const uint64_t nx = ReadU16BE(&data[gds_pos + 6]);
          const uint64_t ny = ReadU16BE(&data[gds_pos + 8]);
          if (nx * ny > static_cast<uint64_t>(kMaxRasterPixels)) {
            return true;
          }
        }
      }
    }
    ++pos;
  }
  return false;
}

// Matches GDAL/C atoi() prefix parsing for integer option magnitude checks.
// TODO(schwehr): Remove callers once upstream g2clib gdal_compack()
// (compack.c:147) and gribcreatecopy.cpp validate or widen integer arithmetic
// against signed int32 overflow under DECIMAL_SCALE_FACTOR / NBITS, and once
// GetScaledData() (gribcreatecopy.cpp:1544,1568) accounts for floor() rounding
// in m_dfMinScaled before casting uint16 pixels.
int64_t ParseClampedIntMagnitude(std::string_view value) {
  size_t i = 0;
  while (i < value.size() &&
         std::isspace(static_cast<unsigned char>(value[i]))) {
    ++i;
  }
  if (i < value.size() && (value[i] == '-' || value[i] == '+')) {
    ++i;
  }
  int64_t magnitude = 0;
  while (i < value.size() &&
         std::isdigit(static_cast<unsigned char>(value[i]))) {
    magnitude = magnitude * 10 + (value[i] - '0');
    if (magnitude > 100) {
      return magnitude;
    }
    ++i;
  }
  return magnitude;
}

bool IsUnsafeDecimalScaleFactor(std::string_view value) {
  return ParseClampedIntMagnitude(value) > 4;
}

bool IsNonZeroIntOption(std::string_view value) {
  return ParseClampedIntMagnitude(value) > 0;
}

bool EqualsIgnoreCase(std::string_view lhs, std::string_view rhs) {
  return std::ranges::equal(lhs, rhs, [](unsigned char a, unsigned char b) {
    return std::tolower(a) == std::tolower(b);
  });
}

bool UsesUint16PixelScaling(std::string_view data_encoding,
                            std::string_view j2k_driver) {
  return EqualsIgnoreCase(data_encoding, "PNG") ||
         EqualsIgnoreCase(data_encoding, "JPEG2000") ||
         ((data_encoding.empty() || EqualsIgnoreCase(data_encoding, "AUTO")) &&
          !j2k_driver.empty());
}

// TODO(schwehr): Remove range guards once upstream GRIB2Section3Writer
// WriteScaled() (gribcreatecopy.cpp:276) and WriteEllipsoidAndRasterSize()
// (lines 246,260,262) guard against int32/uint32 float-cast-overflow.
bool HasSafeSourceForCreateCopy(GDALDataset* dataset,
                                bool allow_nonzero_drs_scale,
                                bool uses_spatial_diff, bool has_explicit_nbits,
                                bool has_nonzero_decimal_scale) {
  const OGRSpatialReference* spatial_ref = dataset->GetSpatialRef();
  if (spatial_ref != nullptr) {
    const double semi_major = spatial_ref->GetSemiMajor();
    const double semi_minor = spatial_ref->GetSemiMinor();
    if (!std::isfinite(semi_major) || !std::isfinite(semi_minor) ||
        semi_major <= 0.0 || semi_minor <= 0.0 || semi_major > 2e7 ||
        semi_minor > 2e7) {
      return false;
    }
  }

  GDALGeoTransform geo_transform;
  if (dataset->GetGeoTransform(geo_transform) == CE_None) {
    const bool is_projected =
        spatial_ref != nullptr && spatial_ref->IsProjected();
    const double coord_limit = is_projected ? 1e6 : 360.0;
    const double step_limit = is_projected ? 1e4 : 180.0;
    const int xsize = dataset->GetRasterXSize();
    const int ysize = dataset->GetRasterYSize();
    const double max_x =
        geo_transform[0] + geo_transform[1] * xsize + geo_transform[2] * ysize;
    const double max_y =
        geo_transform[3] + geo_transform[4] * xsize + geo_transform[5] * ysize;
    for (int i = 0; i < 6; ++i) {
      if (!std::isfinite(geo_transform[i])) {
        return false;
      }
    }
    if (!std::isfinite(max_x) || !std::isfinite(max_y) ||
        std::abs(geo_transform[0]) > coord_limit ||
        std::abs(geo_transform[3]) > coord_limit ||
        std::abs(max_x) > coord_limit || std::abs(max_y) > coord_limit ||
        std::abs(geo_transform[1]) > step_limit ||
        std::abs(geo_transform[5]) > step_limit) {
      return false;
    }
  }

  const int band_count = dataset->GetRasterCount();
  for (int band_index = 1; band_index <= band_count; ++band_index) {
    GDALRasterBand* band = dataset->GetRasterBand(band_index);
    if (band == nullptr) {
      return false;
    }
    const char* drs_scale =
        band->GetMetadataItem("DRS_DECIMAL_SCALE_FACTOR", "GRIB");
    const bool nonzero_drs_scale =
        drs_scale != nullptr && IsNonZeroIntOption(drs_scale);
    if (drs_scale != nullptr &&
        (IsUnsafeDecimalScaleFactor(drs_scale) ||
         (!allow_nonzero_drs_scale && nonzero_drs_scale))) {
      return false;
    }
    if (uses_spatial_diff && !has_explicit_nbits) {
      const char* drs_nbits = band->GetMetadataItem("DRS_NBITS", "GRIB");
      if (drs_nbits != nullptr && ParseClampedIntMagnitude(drs_nbits) > 20) {
        return false;
      }
    }
    const double max_pixel_mag =
        (has_nonzero_decimal_scale || nonzero_drs_scale) ? 1e4 : 1e6;
    double min_max[2] = {0.0, 0.0};
    if (band->ComputeRasterMinMax(FALSE, min_max) == CE_None &&
        (!std::isfinite(min_max[0]) || !std::isfinite(min_max[1]) ||
         std::abs(min_max[0]) > max_pixel_mag ||
         std::abs(min_max[1]) > max_pixel_mag)) {
      return false;
    }
  }
  return true;
}

constexpr void WriteU16BE(GByte* destination, uint16_t value) {
  destination[0] = static_cast<GByte>((value >> 8) & 0xFF);
  destination[1] = static_cast<GByte>(value & 0xFF);
}

constexpr void WriteS24BE(GByte* destination, int32_t value) {
  const uint32_t magnitude = value < 0
                                 ? static_cast<uint32_t>(-value) | 0x800000U
                                 : static_cast<uint32_t>(value);
  destination[0] = static_cast<GByte>((magnitude >> 16) & 0xFF);
  destination[1] = static_cast<GByte>((magnitude >> 8) & 0xFF);
  destination[2] = static_cast<GByte>(magnitude & 0xFF);
}

// Builds a minimal valid 87-byte GRIB1 message for seeding GRIB1 code paths.
std::string MakeGrib1SeedMessage(uint8_t forecast_hours) {
  std::string message;
  message.reserve(87);
  // Section 0 (Indicator Section, 8 bytes): magic "GRIB", total length = 87,
  // edition = 1.
  message.append({'G', 'R', 'I', 'B', 0x00, 0x00, 0x57, 0x01});

  // Section 1 (Product Definition Section, 28 bytes).
  std::array<GByte, 28> pds{};
  pds[2] = 28;               // Octets 1-3: section length (28).
  pds[3] = 2;                // Octet 4: parameter table version (2).
  pds[4] = 7;                // Octet 5: center ID (NCEP = 7).
  pds[5] = 81;               // Octet 6: generating process ID.
  pds[6] = 255;              // Octet 7: grid identification (non-catalogued).
  pds[7] = 0x80;             // Octet 8: GDS included, no BMS.
  pds[8] = 11;               // Octet 9: indicator of parameter (TMP).
  pds[9] = 105;              // Octet 10: height above ground (105).
  WriteU16BE(&pds[10], 2);   // Octets 11-12: 2 m.
  pds[12] = 25;              // Octet 13: year of century (2025).
  pds[13] = 1;               // Octet 14: month.
  pds[14] = 1;               // Octet 15: day.
  pds[15] = 0;               // Octet 16: hour.
  pds[16] = 0;               // Octet 17: minute.
  pds[17] = 1;               // Octet 18: forecast time unit (hour).
  pds[18] = forecast_hours;  // Octet 19: P1 forecast period.
  pds[19] = 0;               // Octet 20: P2.
  pds[20] = 0;               // Octet 21: time range indicator.
  pds[24] = 21;              // Octet 25: century.
  pds[25] = 0;               // Octet 26: subcenter.
  message.append(reinterpret_cast<const char*>(pds.data()), pds.size());

  // Section 2 (Grid Description Section, 32 bytes, lat/lon 2x2 grid).
  std::array<GByte, 32> gds{};
  gds[2] = 32;                  // Octets 1-3: section length (32).
  gds[3] = 0;                   // Octet 4: NV (no vertical coordinates).
  gds[4] = 255;                 // Octet 5: PV/PL omitted.
  gds[5] = 0;                   // Octet 6: data representation type (lat/lon).
  WriteU16BE(&gds[6], 2);       // Octets 7-8: Ni = 2.
  WriteU16BE(&gds[8], 2);       // Octets 9-10: Nj = 2.
  WriteS24BE(&gds[10], 10000);  // Octets 11-13: La1 = +10.0 deg.
  WriteS24BE(&gds[13], 0);      // Octets 14-16: Lo1 = 0.0 deg.
  gds[16] = 0x80;               // Octet 17: resolution/component flags.
  WriteS24BE(&gds[17], 11000);  // Octets 18-20: La2 = +11.0 deg.
  WriteS24BE(&gds[20], 1000);   // Octets 21-23: Lo2 = +1.0 deg.
  WriteU16BE(&gds[23], 1000);   // Octets 24-25: Di = 1.0 deg.
  WriteU16BE(&gds[25], 1000);   // Octets 26-27: Dj = 1.0 deg.
  gds[27] = 0x40;               // Octet 28: scan mode (+i, +j).
  message.append(reinterpret_cast<const char*>(gds.data()), gds.size());

  // Section 4 (Binary Data Section, 15 bytes): 4 uint8 samples.
  std::array<GByte, 15> bds{};
  bds[2] = 15;  // Octets 1-3: section length (15).
  bds[3] = 0;   // Octet 4: simple grid point packing, unused bits = 0.
  bds[10] = 8;  // Octet 11: bits per value (8).
  bds[11] = 200;
  bds[12] = 210;
  bds[13] = 220;
  bds[14] = 230;
  message.append(reinterpret_cast<const char*>(bds.data()), bds.size());

  // Section 5 (End Section, 4 bytes).
  message.append({'7', '7', '7', '7'});
  return message;
}

std::string ReadVsiString(const char* path) {
  vsi_l_offset length = 0;
  GByte* buffer = VSIGetMemFileBuffer(path, &length, FALSE);
  if (buffer == nullptr || length == 0) {
    return {};
  }
  return std::string(reinterpret_cast<const char*>(buffer), length);
}

bool WriteVsiFileDirect(const std::string& path, std::string_view content) {
  VSILFILE* file = VSIFOpenL(path.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  const size_t written =
      content.empty() ? 0 : VSIFWriteL(content.data(), 1, content.size(), file);
  const int close_status = VSIFCloseL(file);
  return written == content.size() && close_status == 0;
}

GDALGeoTransform MakeRegionalWgs84GeoTransform() {
  return GDALGeoTransform(0.0, 1.0, 0.0, 10.0, 0.0, -1.0);
}

std::string MakeGrib2SeedMessage(int width, int height, int band_count,
                                 const GDALGeoTransform& geo_transform,
                                 const OGRSpatialReference* spatial_ref,
                                 std::span<const std::string> options,
                                 bool set_nodata) {
  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  std::unique_ptr<MEMDataset> mem_dataset(
      MEMDataset::Create("", width, height, band_count, GDT_Float32, nullptr));
  if (mem_dataset == nullptr) {
    return {};
  }
  if (spatial_ref != nullptr) {
    mem_dataset->SetSpatialRef(spatial_ref);
  }
  mem_dataset->SetGeoTransform(geo_transform);

  std::vector<float> pixels(static_cast<size_t>(width) * height);
  for (int band_index = 1; band_index <= band_count; ++band_index) {
    GDALRasterBand* band = mem_dataset->GetRasterBand(band_index);
    if (set_nodata) {
      band->SetNoDataValue(-9999.0);
    }
    for (size_t i = 0; i < pixels.size(); ++i) {
      pixels[i] = static_cast<float>((i * 7 + band_index) % 100) + 273.15f;
    }
    if (set_nodata && !pixels.empty()) {
      pixels[0] = -9999.0f;
    }
    if (band->RasterIO(GF_Write, 0, 0, width, height, pixels.data(), width,
                       height, GDT_Float32, 0, 0, nullptr) != CE_None) {
      return {};
    }
  }

  CPLStringList option_list;
  for (const std::string& option : options) {
    option_list.AddString(option.c_str());
  }

  const std::string output_path = std::format("{}/seed_create.grb2", kVsiDir);
  GDALDatasetUniquePtr created(
      GRIBDataset::CreateCopy(output_path.c_str(), mem_dataset.get(), FALSE,
                              option_list.List(), nullptr, nullptr));
  if (created == nullptr) {
    return {};
  }
  created.reset();
  return ReadVsiString(output_path.c_str());
}

struct CanonicalPayloadsBundle {
  std::vector<std::string> all_payloads;
  std::string subgrid_payload;
};

CanonicalPayloadsBundle BuildCanonicalGribPayloads() {
  CanonicalPayloadsBundle bundle;
  for (const std::tuple<std::string>& file_seed :
       fuzztest::ReadFilesFromDirectory(
           (std::filesystem::path(::testing::SrcDir()) / kTestDataPath)
               .string())) {
    bundle.all_payloads.push_back(std::get<0>(file_seed));
  }
  bundle.all_payloads.push_back(MakeGrib1SeedMessage(0));

  OGRSpatialReference wgs84;
  wgs84.SetWellKnownGeogCS("WGS84");
  const GDALGeoTransform regional_gt = MakeRegionalWgs84GeoTransform();

  const std::array<std::string, 4> simple_opts = {
      "DATA_ENCODING=SIMPLE_PACKING",
      "IDS=CENTER=7 SUBCENTER=1 SIGNF_REF_TIME=1 REF_TIME=2025-01-01T00:00:00Z",
      "PDS_PDTN=0",
      "PDS_TEMPLATE_ASSEMBLED_VALUES=0 0 2 0 81 0 0 1 0 103 0 2 255 0 0"};
  bundle.all_payloads.push_back(
      MakeGrib2SeedMessage(4, 2, 1, regional_gt, &wgs84, simple_opts, false));

  const std::array<std::string, 2> complex_opts = {
      "DATA_ENCODING=COMPLEX_PACKING", "SPATIAL_DIFFERENCING_ORDER=2"};
  bundle.all_payloads.push_back(
      MakeGrib2SeedMessage(8, 8, 1, regional_gt, &wgs84, complex_opts, true));

  const std::array<std::string, 1> ieee_opts = {
      "DATA_ENCODING=IEEE_FLOATING_POINT"};
  bundle.all_payloads.push_back(
      MakeGrib2SeedMessage(4, 2, 1, regional_gt, &wgs84, ieee_opts, false));

  const std::array<std::string, 1> png_opts = {"DATA_ENCODING=PNG"};
  bundle.all_payloads.push_back(
      MakeGrib2SeedMessage(4, 2, 1, regional_gt, &wgs84, png_opts, false));

  const std::array<std::string, 2> jpeg2000_opts = {"DATA_ENCODING=JPEG2000",
                                                    "JPEG2000_DRIVER=JP2KAK"};
  bundle.all_payloads.push_back(
      MakeGrib2SeedMessage(4, 2, 1, regional_gt, &wgs84, jpeg2000_opts, false));

  std::vector<std::string> subgrid_opts(kSubgridCreateOptions.begin(),
                                        kSubgridCreateOptions.end());
  bundle.subgrid_payload =
      MakeGrib2SeedMessage(4, 2, 2, regional_gt, &wgs84, subgrid_opts, false);
  bundle.all_payloads.push_back(bundle.subgrid_payload);

  // Global 0..360 wrap seed for antimeridian split-and-swap coverage.
  const GDALGeoTransform global_gt(-5.0, 10.0, 0.0, 15.0, 0.0, -10.0);
  bundle.all_payloads.push_back(
      MakeGrib2SeedMessage(36, 2, 1, global_gt, &wgs84, {}, false));

  // Projected LCC seed.
  OGRSpatialReference lcc;
  lcc.SetLCC(30.0, 60.0, 40.0, -95.0, 0.0, 0.0);
  lcc.SetWellKnownGeogCS("WGS84");
  const GDALGeoTransform proj_gt(0.0, 10000.0, 0.0, 100000.0, 0.0, -10000.0);
  bundle.all_payloads.push_back(
      MakeGrib2SeedMessage(4, 2, 1, proj_gt, &lcc, {}, false));

  // Multi-timestep 3D seed for OpenMultiDim.
  const std::array<std::string, 4> forecast_hour_0 = {
      "INPUT_UNIT=K", "IDS_REF_TIME=2025-01-01T00:00:00Z", "PDS_PDTN=0",
      "PDS_TEMPLATE_ASSEMBLED_VALUES=0 0 2 0 81 0 0 1 0 103 0 2 255 0 0"};
  const std::array<std::string, 4> forecast_hour_6 = {
      "INPUT_UNIT=K", "IDS_REF_TIME=2025-01-01T00:00:00Z", "PDS_PDTN=0",
      "PDS_TEMPLATE_ASSEMBLED_VALUES=0 0 2 0 81 0 0 1 6 103 0 2 255 0 0"};
  std::string multidim_series = MakeGrib2SeedMessage(
      4, 2, 1, regional_gt, &wgs84, forecast_hour_0, false);
  multidim_series += MakeGrib2SeedMessage(4, 2, 1, regional_gt, &wgs84,
                                          forecast_hour_6, false);
  bundle.all_payloads.push_back(multidim_series);

  return bundle;
}

const CanonicalPayloadsBundle& CanonicalPayloads() {
  static const auto* const kBundle =
      new CanonicalPayloadsBundle(BuildCanonicalGribPayloads());
  return *kBundle;
}

std::vector<std::tuple<std::string, std::string, RasterOpenConfig>>
GetRasterOpenSeeds() {
  const CanonicalPayloadsBundle& bundle = CanonicalPayloads();
  std::vector<std::tuple<std::string, std::string, RasterOpenConfig>> seeds;
  for (const std::string& payload : bundle.all_payloads) {
    if (!payload.empty()) {
      seeds.emplace_back(payload, "", RasterOpenConfig{});
    }
  }
  const std::string grib1_pair =
      std::format("{}{}", MakeGrib1SeedMessage(0), MakeGrib1SeedMessage(6));
  const std::string grib1_idx = std::format(
      "1:0:d=2025010100:TMP:2 m:anl\n2:{}:d=2025010100:TMP:2 m:6 hour fcst\n",
      MakeGrib1SeedMessage(0).size());
  seeds.emplace_back(
      grib1_pair, grib1_idx,
      RasterOpenConfig{.write_sidecar_idx = true, .zero_cache_max = true});

  if (!bundle.subgrid_payload.empty()) {
    seeds.emplace_back(bundle.subgrid_payload,
                       "1:16:d=2025010100:TMP:2 m above ground:anl\n"
                       "1.2:16:d=2025010100:RH:2 m above ground:6 hour fcst\n",
                       RasterOpenConfig{.write_sidecar_idx = true,
                                        .use_vsisubfile = true,
                                        .subfile_prefix_len = 16});
  }
  return seeds;
}

std::vector<std::tuple<std::string, bool>> GetMultiDimSeeds() {
  std::vector<std::tuple<std::string, bool>> seeds;
  for (const std::string& payload : CanonicalPayloads().all_payloads) {
    if (!payload.empty()) {
      seeds.emplace_back(payload, true);
    }
  }
  return seeds;
}

std::vector<std::tuple<CreateCopySpec>> GetCreateCopyValidSeeds() {
  std::vector<std::tuple<CreateCopySpec>> seeds;
  seeds.emplace_back(
      CreateCopySpec{.width = 4,
                     .height = 2,
                     .band_count = 1,
                     .data_type = DataTypeChoice::kFloat64,
                     .data_encoding = DataEncodingChoice::kIeeeFloatingPoint,
                     .srs_choice = SrsChoice::kWgs84});
  seeds.emplace_back(
      CreateCopySpec{.width = 4,
                     .height = 4,
                     .band_count = 1,
                     .data_type = DataTypeChoice::kUInt16,
                     .data_encoding = DataEncodingChoice::kComplexPacking,
                     .srs_choice = SrsChoice::kLambertConformal2Sp,
                     .has_nodata = true,
                     .nodata_value = -9999.0,
                     .spatial_differencing_order = 2});
  seeds.emplace_back(
      CreateCopySpec{.width = 4,
                     .height = 2,
                     .band_count = 1,
                     .data_type = DataTypeChoice::kFloat32,
                     .data_encoding = DataEncodingChoice::kJpeg2000,
                     .srs_choice = SrsChoice::kWgs84});
  seeds.emplace_back(CreateCopySpec{.width = 36,
                                    .height = 2,
                                    .band_count = 1,
                                    .data_type = DataTypeChoice::kFloat32,
                                    .data_encoding = DataEncodingChoice::kAuto,
                                    .srs_choice = SrsChoice::kWgs84,
                                    .global_wrap_360 = true});
  return seeds;
}

std::vector<std::tuple<std::string, uint32_t, uint16_t, bool, bool>>
GetReadGribDataSeeds() {
  std::vector<std::tuple<std::string, uint32_t, uint16_t, bool, bool>> seeds;
  for (const std::string& payload : CanonicalPayloads().all_payloads) {
    if (!payload.empty()) {
      seeds.emplace_back(payload, 0, 0, true, true);
    }
  }
  return seeds;
}

std::vector<std::tuple<std::string, std::string, std::string, std::string,
                       std::string, std::string, std::string, std::string,
                       std::string, std::string, std::string, bool>>
GetCreateCopyOptionsSeeds() {
  std::vector<std::tuple<std::string, std::string, std::string, std::string,
                         std::string, std::string, std::string, std::string,
                         std::string, std::string, std::string, bool>>
      seeds;
  for (const std::string& payload : CanonicalPayloads().all_payloads) {
    if (!payload.empty()) {
      seeds.emplace_back(payload, "SIMPLE_PACKING",
                         "CENTER=7 SUBCENTER=1 MASTER_TABLE=2 SIGNF_REF_TIME=1 "
                         "REF_TIME=2025-01-01T00:00:00Z PROD_STATUS=0 TYPE=1",
                         "0", "", "0 0 2 0 81 0 0 1 0 103 0 2 255 0 0", "", "K",
                         "0", "0", "0", false);
    }
  }
  seeds.emplace_back("", "PNG", "CENTER=7", "0",
                     "0 0 2 0 96 0 0 0 1 0 0 0 14 100 0 0 0 0 2 255 0 0 0 0 0",
                     "", "", "C", "8", "0", "0", false);
  seeds.emplace_back(
      "", "COMPLEX_PACKING", "CENTER=7", "8", "",
      "0 5 2 0 0 255 255 1 19 1 0 0 255 -1 -2147483647 2008 2 22 12 0 0 1 0 "
      "3 255 1 12 1 0",
      "", "C", "0", "0", "2", false);
  seeds.emplace_back("", "JPEG2000", "CENTER=7", "0", "",
                     "0 0 2 0 81 0 0 1 0 103 0 2 255 0 0", "JP2KAK", "C", "0",
                     "0", "0", false);
  seeds.emplace_back("", "IEEE_FLOATING_POINT", "CENTER=7", "0", "",
                     "0 0 2 0 81 0 0 1 0 103 0 2 255 0 0", "", "K", "0", "0",
                     "0", false);
  const std::vector<std::string>& all = CanonicalPayloads().all_payloads;
  if (!all.empty() && !all.back().empty()) {
    seeds.emplace_back(all.back(), "AUTO", "CENTER=7", "0", "",
                       "0 0 2 0 81 0 0 1 0 103 0 2 255 0 0", "", "C", "0", "1",
                       "", true);
  }
  return seeds;
}

void ExerciseRasterBand(GRIBRasterBand* grib_band, int xsize, int ysize) {
  EXPECT_NE(nullptr, grib_band->GetDescription());

  // Query metadata before GetNoDataValue() so FindPDSTemplateGRIB2() ->
  // FindNoDataGrib2(false) runs on bands 2..N before m_bHasLookedForNoData
  // latches.
  grib_band->GetMetadata(nullptr);
  grib_band->GetMetadata("");
  grib_band->GetMetadata("GRIB");
  grib_band->GetMetadataItem("STATISTICS_MINIMUM", "");
  grib_band->GetMetadataItem("GRIB_IDS", "");
  grib_band->GetMetadataItem("GRIB_PDS_TEMPLATE_ASSEMBLED_VALUES", "");
  grib_band->GetMetadataItem("DRS_DRTN", "GRIB");

  int has_nodata = -1;
  grib_band->GetNoDataValue(&has_nodata);
  EXPECT_THAT(has_nodata, AnyOf(FALSE, TRUE));
  int has_nodata_cached = -1;
  grib_band->GetNoDataValue(&has_nodata_cached);
  EXPECT_EQ(has_nodata, has_nodata_cached);

  EXPECT_EQ(GDT_Float64, grib_band->GetRasterDataType());
  int block_xsize = 0;
  int block_ysize = 0;
  grib_band->GetBlockSize(&block_xsize, &block_ysize);
  if (xsize > 0 && ysize > 0) {
    EXPECT_EQ(xsize, block_xsize);
    EXPECT_EQ(1, block_ysize);
  }
  EXPECT_GE(grib_band->GetOverviewCount(), 0);

  if (xsize <= 0 || ysize <= 0 || xsize > kMaxRasterDimension ||
      ysize > kMaxRasterPixels / xsize) {
    return;
  }

  std::vector<double> block_buffer(static_cast<size_t>(xsize), 0.0);
  const CPLErr first_block_err =
      grib_band->ReadBlock(0, 0, block_buffer.data());
  if (ysize > 1) {
    (void)grib_band->ReadBlock(0, ysize - 1, block_buffer.data());
  }
  if (xsize <= kMaxFullReadPixels / ysize) {
    std::vector<double> full_buffer(static_cast<size_t>(xsize) * ysize, 0.0);
    (void)grib_band->RasterIO(GF_Read, 0, 0, xsize, ysize, full_buffer.data(),
                              xsize, ysize, GDT_Float64, 0, 0, nullptr);
  }

  // Exercise UncacheData() and a subsequent re-read.
  grib_band->UncacheData();
  if (first_block_err == CE_None) {
    std::vector<double> reread_buffer(static_cast<size_t>(xsize), 0.0);
    EXPECT_EQ(CE_None, grib_band->ReadBlock(0, 0, reread_buffer.data()));
  }
}

void OpenRasterDatasetDoesNotCrash(std::string_view grib_bytes,
                                   std::string_view sidecar_idx_bytes,
                                   const RasterOpenConfig& open_config) {
  if (HasKnownUpstreamGrib2Bug(grib_bytes) ||
      HasOversizedGribGrid(grib_bytes)) {
    return;
  }
  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  const std::string file_path = std::format("{}/raster.grb2", kVsiDir);
  const size_t prefix_len =
      open_config.use_vsisubfile
          ? static_cast<size_t>(open_config.subfile_prefix_len)
          : 0;
  std::string file_payload;
  if (prefix_len > 0) {
    file_payload.assign(prefix_len, 'P');
  }
  file_payload.append(grib_bytes.data(), grib_bytes.size());

  VsiMemTempWrapper grib_file(file_path, file_payload);
  const std::string idx_path = std::format("{}.idx", file_path);
  VsiMemMaybeTempWrapper idx_file(
      idx_path, std::string(sidecar_idx_bytes),
      open_config.write_sidecar_idx && !sidecar_idx_bytes.empty());

  CPLConfigOptionSetter normalize_units(
      "GRIB_NORMALIZE_UNITS", open_config.normalize_units ? "YES" : "NO",
      false);
  CPLConfigOptionSetter pds_all_bands(
      "GRIB_PDS_ALL_BANDS", open_config.pds_all_bands ? "YES" : "NO", false);
  CPLConfigOptionSetter cache_max(
      "GRIB_CACHEMAX", open_config.zero_cache_max ? "0" : "100", false);
  CPLConfigOptionSetter adjust_lon(
      "GRIB_ADJUST_LONGITUDE_RANGE",
      open_config.adjust_longitude_range ? "YES" : "NO", false);
  CPLConfigOptionSetter default_spheroid(
      "GRIB_USE_DEFAULT_SPHEROID",
      open_config.use_default_spheroid ? "YES" : "NO", false);

  std::string open_path = file_path;
  if (open_config.use_vsisubfile) {
    open_path = std::format("/vsisubfile/{}_{},{}", prefix_len,
                            grib_bytes.size(), file_path);
  }

  CPLStringList open_options;
  open_options.SetNameValue("USE_IDX",
                            open_config.open_option_use_idx ? "YES" : "NO");
  GDALOpenInfo open_info(open_path.c_str(), GDAL_OF_READONLY);
  open_info.papszOpenOptions = open_options.List();

  const int identify_result = GRIBDriverIdentify(&open_info);
  EXPECT_THAT(identify_result, AnyOf(FALSE, TRUE));

  std::unique_ptr<GDALDataset> dataset(GRIBDataset::Open(&open_info));
  if (dataset == nullptr) {
    return;
  }

  const int xsize = dataset->GetRasterXSize();
  const int ysize = dataset->GetRasterYSize();
  const int band_count = dataset->GetRasterCount();
  // Malformed GRIB headers with Nx/Ny > INT_MAX can yield <= 0 signed sizes;
  // ExerciseRasterBand() guards against negative/oversized dimensions.
  EXPECT_GE(band_count, 0);

  GDALGeoTransform geo_transform;
  EXPECT_EQ(CE_None, dataset->GetGeoTransform(geo_transform));

  const OGRSpatialReference* spatial_ref = dataset->GetSpatialRef();
  if (spatial_ref != nullptr) {
    char* wkt_raw = nullptr;
    if (spatial_ref->exportToWkt(&wkt_raw) == OGRERR_NONE) {
      std::unique_ptr<char, CplFreeDeleter> wkt_guard(wkt_raw);
      EXPECT_NE(nullptr, wkt_guard.get());
    }
    (void)spatial_ref->Validate();
  }

  char** raw_file_list = dataset->GetFileList();
  absl::Cleanup free_file_list = [raw_file_list] { CSLDestroy(raw_file_list); };
  EXPECT_GE(CSLCount(raw_file_list), 1);

  EXPECT_GE(dataset->GetGCPCount(), 0);
  (void)dataset->GetGCPs();
  EXPECT_NE(nullptr, dataset->GetGCPProjection());

  char** raw_domain_list = dataset->GetMetadataDomainList();
  absl::Cleanup free_domain_list = [raw_domain_list] {
    CSLDestroy(raw_domain_list);
  };
  (void)dataset->GetMetadata();

  const int bands_to_check = std::min(band_count, kMaxBandsExercised);
  for (int band_index = 1; band_index <= bands_to_check; ++band_index) {
    GDALRasterBand* band = dataset->GetRasterBand(band_index);
    ASSERT_NE(nullptr, band);
    ExerciseRasterBand(cpl::down_cast<GRIBRasterBand*>(band), xsize, ysize);
  }
  if (band_count > bands_to_check) {
    GDALRasterBand* last_band = dataset->GetRasterBand(band_count);
    ASSERT_NE(nullptr, last_band);
    ExerciseRasterBand(cpl::down_cast<GRIBRasterBand*>(last_band), xsize,
                       ysize);
  }
}
FUZZ_TEST(GribDatasetFuzzTest, OpenRasterDatasetDoesNotCrash)
    .WithDomains(fuzztest::String(), fuzztest::String(),
                 fuzztest::Arbitrary<RasterOpenConfig>())
    .WithSeeds(GetRasterOpenSeeds);

void OpenMultiDimDatasetDoesNotCrash(std::string_view grib_bytes,
                                     bool normalize_units) {
  if (HasKnownUpstreamGrib2Bug(grib_bytes) ||
      HasOversizedGribGrid(grib_bytes)) {
    return;
  }
  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  const std::string file_path = std::format("{}/multidim.grb2", kVsiDir);
  VsiMemTempWrapper grib_file(file_path, std::string(grib_bytes));

  CPLConfigOptionSetter units_setter("GRIB_NORMALIZE_UNITS",
                                     normalize_units ? "YES" : "NO", false);

  GDALOpenInfo open_info(file_path.c_str(),
                         GDAL_OF_READONLY | GDAL_OF_MULTIDIM_RASTER);
  std::unique_ptr<GDALDataset> dataset(GRIBDataset::Open(&open_info));
  if (dataset == nullptr) {
    return;
  }

  std::shared_ptr<GDALGroup> root_group = dataset->GetRootGroup();
  ASSERT_NE(nullptr, root_group);
  (void)root_group->GetDimensions(nullptr);
  EXPECT_EQ(nullptr, root_group->OpenMDArray("NONEXISTENT_ARRAY", nullptr));

  const std::vector<std::string> array_names =
      root_group->GetMDArrayNames(nullptr);
  const size_t arrays_to_check = std::min(
      array_names.size(), static_cast<size_t>(kMaxMultiDimArraysExercised));
  for (size_t i = 0; i < arrays_to_check; ++i) {
    std::shared_ptr<GDALMDArray> array =
        root_group->OpenMDArray(array_names[i], nullptr);
    ASSERT_NE(nullptr, array);
    EXPECT_FALSE(array->GetName().empty());
    if (!array->GetFilename().empty()) {
      EXPECT_FALSE(array->IsWritable());
    }
    (void)array->GetDataType();
    (void)array->GetSpatialRef();
    (void)array->GetAttributes(nullptr);
    (void)array->GetUnit();
    (void)array->GetRawNoDataValue();

    const std::vector<std::shared_ptr<GDALDimension>>& dims =
        array->GetDimensions();
    if (dims.empty()) {
      continue;
    }
    bool valid_dims = true;
    size_t slice_elements = 1;
    std::vector<GUInt64> start(dims.size(), 0);
    std::vector<size_t> count(dims.size(), 1);
    std::vector<GInt64> step(dims.size(), 1);
    std::vector<GPtrDiff_t> stride(dims.size(), 1);
    for (size_t d = 0; d < dims.size(); ++d) {
      const GUInt64 dim_size = dims[d]->GetSize();
      if (dim_size == 0 || dim_size > kMaxRasterDimension) {
        valid_dims = false;
        break;
      }
      count[d] =
          std::min(static_cast<size_t>(dim_size), kMaxMultiDimSliceExtent);
      slice_elements *= count[d];
    }
    if (!valid_dims || slice_elements == 0 ||
        slice_elements > kMaxFullReadPixels) {
      continue;
    }
    GPtrDiff_t current_stride = 1;
    for (size_t d = dims.size(); d > 0; --d) {
      stride[d - 1] = current_stride;
      current_stride *= static_cast<GPtrDiff_t>(count[d - 1]);
    }
    // Check total grid point count before triggering full-message unpacking.
    if (dims.size() >= 2) {
      const GUInt64 ny = dims[dims.size() - 2]->GetSize();
      const GUInt64 nx = dims[dims.size() - 1]->GetSize();
      if (nx == 0 || ny > static_cast<GUInt64>(kMaxRasterPixels) / nx) {
        continue;
      }
    }

    std::vector<double> double_buffer(slice_elements, 0.0);
    const GDALExtendedDataType float64_type =
        GDALExtendedDataType::Create(GDT_Float64);
    (void)array->Read(start.data(), count.data(), step.data(), stride.data(),
                      float64_type, double_buffer.data());
    // Second read exercises GRIBSharedResource::LoadData caching.
    (void)array->Read(start.data(), count.data(), step.data(), stride.data(),
                      float64_type, double_buffer.data());

    std::vector<float> float_buffer(slice_elements, 0.0f);
    (void)array->Read(start.data(), count.data(), step.data(), stride.data(),
                      GDALExtendedDataType::Create(GDT_Float32),
                      float_buffer.data());
  }
}
FUZZ_TEST(GribDatasetFuzzTest, OpenMultiDimDatasetDoesNotCrash)
    .WithDomains(fuzztest::String(), fuzztest::Arbitrary<bool>())
    .WithSeeds(GetMultiDimSeeds);

GDALDataType ToGdalDataType(DataTypeChoice choice) {
  switch (choice) {
    case DataTypeChoice::kByte:
      return GDT_Byte;
    case DataTypeChoice::kInt16:
      return GDT_Int16;
    case DataTypeChoice::kUInt16:
      return GDT_UInt16;
    case DataTypeChoice::kInt32:
      return GDT_Int32;
    case DataTypeChoice::kUInt32:
      return GDT_UInt32;
    case DataTypeChoice::kFloat32:
      return GDT_Float32;
    case DataTypeChoice::kFloat64:
      return GDT_Float64;
  }
  return GDT_Float32;
}

const char* ToDataEncodingString(DataEncodingChoice choice) {
  switch (choice) {
    case DataEncodingChoice::kAuto:
      return "AUTO";
    case DataEncodingChoice::kSimplePacking:
      return "SIMPLE_PACKING";
    case DataEncodingChoice::kComplexPacking:
      return "COMPLEX_PACKING";
    case DataEncodingChoice::kIeeeFloatingPoint:
      return "IEEE_FLOATING_POINT";
    case DataEncodingChoice::kPng:
      return "PNG";
    case DataEncodingChoice::kJpeg2000:
      return "JPEG2000";
  }
  return "AUTO";
}

void ConfigureSpatialRef(SrsChoice choice, OGRSpatialReference& spatial_ref,
                         GDALGeoTransform& geo_transform,
                         bool global_wrap_360) {
  spatial_ref.SetWellKnownGeogCS("WGS84");
  switch (choice) {
    case SrsChoice::kWgs84:
      geo_transform = global_wrap_360
                          ? GDALGeoTransform(-5.0, 10.0, 0.0, 15.0, 0.0, -10.0)
                          : GDALGeoTransform(-10.0, 1.0, 0.0, 20.0, 0.0, -1.0);
      return;
    case SrsChoice::kGrs80:
      spatial_ref.SetWellKnownGeogCS("NAD83");
      geo_transform = MakeRegionalWgs84GeoTransform();
      return;
    case SrsChoice::kSphere:
      spatial_ref.SetGeogCS("Sphere", nullptr, "Sphere", 6371229.0, 0.0);
      geo_transform = MakeRegionalWgs84GeoTransform();
      return;
    case SrsChoice::kRotatedGrib:
      spatial_ref.SetDerivedGeogCRSWithPoleRotationGRIBConvention(
          "Rotated", -30.0, -15.0, 0.0);
      geo_transform = GDALGeoTransform(-2.0, 1.0, 0.0, 10.0, 0.0, -1.0);
      return;
    case SrsChoice::kRotatedCf:
      spatial_ref.SetDerivedGeogCRSWithPoleRotationNetCDFCFConvention(
          "Rotated CF", 30.0, -195.0, 0.0);
      geo_transform = MakeRegionalWgs84GeoTransform();
      return;
    case SrsChoice::kMercator1Sp:
      spatial_ref.SetMercator(0.0, 0.0, 1.0, 0.0, 0.0);
      geo_transform =
          GDALGeoTransform(0.0, 10000.0, 0.0, 100000.0, 0.0, -10000.0);
      return;
    case SrsChoice::kMercator2Sp:
      spatial_ref.SetMercator2SP(20.0, 0.0, 0.0, 0.0, 0.0);
      geo_transform =
          GDALGeoTransform(0.0, 10000.0, 0.0, 100000.0, 0.0, -10000.0);
      return;
    case SrsChoice::kTransverseMercator:
      spatial_ref.SetTM(0.0, -75.0, 0.9996, 500000.0, 0.0);
      geo_transform =
          GDALGeoTransform(400000.0, 1000.0, 0.0, 4500000.0, 0.0, -1000.0);
      return;
    case SrsChoice::kPolarStereographic:
      spatial_ref.SetPS(60.0, -90.0, 1.0, 0.0, 0.0);
      geo_transform =
          GDALGeoTransform(100000.0, 1000.0, 0.0, 200000.0, 0.0, -1000.0);
      return;
    case SrsChoice::kLambertConformal1Sp:
      spatial_ref.SetLCC1SP(45.0, -90.0, 1.0, 0.0, 0.0);
      geo_transform =
          GDALGeoTransform(100000.0, 1000.0, 0.0, 200000.0, 0.0, -1000.0);
      return;
    case SrsChoice::kLambertConformal2Sp:
      spatial_ref.SetLCC(30.0, 60.0, 40.0, -95.0, 0.0, 0.0);
      geo_transform =
          GDALGeoTransform(100000.0, 1000.0, 0.0, 200000.0, 0.0, -1000.0);
      return;
    case SrsChoice::kAlbersEqualArea:
      spatial_ref.SetACEA(29.5, 45.5, 23.0, -96.0, 0.0, 0.0);
      geo_transform =
          GDALGeoTransform(100000.0, 1000.0, 0.0, 200000.0, 0.0, -1000.0);
      return;
    case SrsChoice::kLambertAzimuthal:
      spatial_ref.SetLAEA(45.0, -100.0, 0.0, 0.0);
      geo_transform =
          GDALGeoTransform(100000.0, 1000.0, 0.0, 200000.0, 0.0, -1000.0);
      return;
  }
}

void CreateCopyRoundTripsValidRaster(const CreateCopySpec& spec) {
  // TODO(schwehr): Remove once upstream gribcreatecopy.cpp GetScaledData()
  // (lines 1544, 1568) accounts for floor() rounding in m_dfMinScaled before
  // casting PNG/JPEG2000 uint16 pixels under nonzero DECIMAL_SCALE_FACTOR.
  if ((spec.data_encoding == DataEncodingChoice::kPng ||
       spec.data_encoding == DataEncodingChoice::kJpeg2000) &&
      spec.decimal_scale_factor != 0) {
    return;
  }
  const bool uses_wgs84_wrap =
      spec.srs_choice == SrsChoice::kWgs84 && spec.global_wrap_360;
  const int width = uses_wgs84_wrap ? 36 : spec.width;
  const int height = uses_wgs84_wrap ? std::min(spec.height, 10) : spec.height;
  const bool uses_complex_packing =
      spec.data_encoding == DataEncodingChoice::kComplexPacking ||
      (spec.data_encoding == DataEncodingChoice::kAuto &&
       (spec.has_nodata || spec.spatial_differencing_order > 0));
  // TODO(schwehr): Remove once upstream g2clib misspack.c:246 and
  // compack.c:155 check nonmiss/ndpts > isd before indexing jfld/ifld, and
  // guard signed int32 overflow in 2 * jfld[j-1] / 2 * ifld[j-1].
  if (uses_complex_packing && spec.spatial_differencing_order > 0 &&
      (width * height <= spec.spatial_differencing_order || spec.nbits > 20)) {
    return;
  }

  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  const GDALDataType data_type = ToGdalDataType(spec.data_type);
  OGRSpatialReference spatial_ref;
  GDALGeoTransform geo_transform;
  ConfigureSpatialRef(spec.srs_choice, spatial_ref, geo_transform,
                      spec.global_wrap_360);

  std::unique_ptr<MEMDataset> source_dataset(MEMDataset::Create(
      "", width, height, spec.band_count, data_type, nullptr));
  ASSERT_NE(nullptr, source_dataset);
  source_dataset->SetSpatialRef(&spatial_ref);
  source_dataset->SetGeoTransform(geo_transform);

  const size_t pixel_count = static_cast<size_t>(width) * height;
  std::vector<std::vector<double>> expected_pixels(
      spec.band_count, std::vector<double>(pixel_count, 0.0));
  for (int band_index = 1; band_index <= spec.band_count; ++band_index) {
    GDALRasterBand* band = source_dataset->GetRasterBand(band_index);
    ASSERT_NE(nullptr, band);
    if (spec.has_nodata) {
      band->SetNoDataValue(spec.nodata_value);
    }
    std::vector<double>& band_pixels = expected_pixels[band_index - 1];
    if (!spec.pixel_values.empty()) {
      for (size_t i = 0; i < pixel_count; ++i) {
        band_pixels[i] =
            spec.pixel_values[(i + band_index) % spec.pixel_values.size()];
      }
    }
    ASSERT_EQ(CE_None,
              band->RasterIO(GF_Write, 0, 0, width, height, band_pixels.data(),
                             width, height, GDT_Float64, 0, 0, nullptr));
    // Re-read from MEMDataset so integer types reflect exact dtype clamping.
    ASSERT_EQ(CE_None,
              band->RasterIO(GF_Read, 0, 0, width, height, band_pixels.data(),
                             width, height, GDT_Float64, 0, 0, nullptr));
  }

  CPLConfigOptionSetter adjust_lon("GRIB_ADJUST_LONGITUDE_RANGE",
                                   spec.adjust_longitude_range ? "YES" : "NO",
                                   false);

  CPLStringList options;
  options.SetNameValue("DATA_ENCODING",
                       ToDataEncodingString(spec.data_encoding));
  options.SetNameValue("NBITS", std::to_string(spec.nbits).c_str());
  options.SetNameValue("DECIMAL_SCALE_FACTOR",
                       std::to_string(spec.decimal_scale_factor).c_str());
  // Only set SPATIAL_DIFFERENCING_ORDER when nonzero or explicitly complex
  // packed so DATA_ENCODING=AUTO still exercises IEEE and simple packing.
  if (spec.spatial_differencing_order > 0 ||
      spec.data_encoding == DataEncodingChoice::kComplexPacking) {
    options.SetNameValue(
        "SPATIAL_DIFFERENCING_ORDER",
        std::to_string(spec.spatial_differencing_order).c_str());
  }
  options.SetNameValue("COMPRESSION_RATIO",
                       std::to_string(spec.compression_ratio).c_str());
  options.SetNameValue("WRITE_SUBGRIDS", spec.write_subgrids ? "YES" : "NO");
  options.SetNameValue("DISCIPLINE", std::to_string(spec.discipline).c_str());
  options.SetNameValue("PDS_PDTN", "0");
  if (spec.use_kelvin_input_unit) {
    options.SetNameValue("INPUT_UNIT", "K");
  }

  const std::string output_path = std::format("{}/created.grb2", kVsiDir);
  GDALDatasetUniquePtr created_dataset(
      GRIBDataset::CreateCopy(output_path.c_str(), source_dataset.get(), FALSE,
                              options.List(), GDALDummyProgress, nullptr));
  if (created_dataset == nullptr) {
    return;
  }

  EXPECT_EQ(width, created_dataset->GetRasterXSize());
  EXPECT_EQ(height, created_dataset->GetRasterYSize());
  EXPECT_EQ(spec.band_count, created_dataset->GetRasterCount());
  GDALGeoTransform created_gt;
  EXPECT_EQ(CE_None, created_dataset->GetGeoTransform(created_gt));
  created_dataset.reset();

  GDALOpenInfo reopen_info(output_path.c_str(), GDAL_OF_READONLY);
  std::unique_ptr<GDALDataset> reopened(GRIBDataset::Open(&reopen_info));
  ASSERT_NE(nullptr, reopened);
  EXPECT_EQ(width, reopened->GetRasterXSize());
  EXPECT_EQ(height, reopened->GetRasterYSize());
  EXPECT_EQ(spec.band_count, reopened->GetRasterCount());
  EXPECT_NE(nullptr, reopened->GetSpatialRef());

  GDALGeoTransform reopened_gt;
  EXPECT_EQ(CE_None, reopened->GetGeoTransform(reopened_gt));
  for (int i = 0; i < 6; ++i) {
    EXPECT_NEAR(created_gt[i], reopened_gt[i], 1e-9);
  }

  const bool is_ieee =
      spec.data_encoding == DataEncodingChoice::kIeeeFloatingPoint ||
      (spec.data_encoding == DataEncodingChoice::kAuto && !spec.has_nodata &&
       spec.spatial_differencing_order == 0 &&
       (data_type == GDT_Float32 || data_type == GDT_Float64));
  const bool verify_pixel_values =
      !uses_wgs84_wrap && !spec.use_kelvin_input_unit && !spec.has_nodata;
  const bool expect_exact_ieee = verify_pixel_values && is_ieee;
  const bool expect_bounded_packed = verify_pixel_values && !is_ieee &&
                                     spec.decimal_scale_factor >= 0 &&
                                     (spec.nbits == 0 || spec.nbits >= 8);

  std::vector<double> read_back(pixel_count, 0.0);
  for (int band_index = 1; band_index <= spec.band_count; ++band_index) {
    GDALRasterBand* band = reopened->GetRasterBand(band_index);
    ASSERT_NE(nullptr, band);
    ASSERT_EQ(CE_None,
              band->RasterIO(GF_Read, 0, 0, width, height, read_back.data(),
                             width, height, GDT_Float64, 0, 0, nullptr));
    const std::vector<double>& source_pixels = expected_pixels[band_index - 1];
    const auto [min_it, max_it] =
        std::minmax_element(source_pixels.begin(), source_pixels.end());
    const double packed_tolerance = std::max(5.0, (*max_it - *min_it) * 0.02);
    for (size_t i = 0; i < pixel_count; ++i) {
      EXPECT_TRUE(std::isfinite(read_back[i]));
      if (expect_exact_ieee) {
        // g2_unpack7.c:152 downgrades IEEE754 double records to float on read.
        EXPECT_FLOAT_EQ(static_cast<float>(source_pixels[i]),
                        static_cast<float>(read_back[i]));
      } else if (expect_bounded_packed) {
        EXPECT_NEAR(source_pixels[i], read_back[i], packed_tolerance);
      }
    }
  }
}
FUZZ_TEST(GribDatasetFuzzTest, CreateCopyRoundTripsValidRaster)
    .WithDomains(fuzztest::StructOf<CreateCopySpec>(
        /*width=*/fuzztest::InRange(1, 32),
        /*height=*/fuzztest::InRange(1, 32),
        /*band_count=*/fuzztest::InRange(1, 3),
        /*data_type=*/fuzztest::Arbitrary<DataTypeChoice>(),
        /*data_encoding=*/fuzztest::Arbitrary<DataEncodingChoice>(),
        /*srs_choice=*/fuzztest::Arbitrary<SrsChoice>(),
        // TODO(schwehr): Widen once g2clib compack.c:147 guards int32
        // overflow under decimal scaling + 2nd-order spatial differencing.
        /*pixel_values=*/
        fuzztest::VectorOf(fuzztest::InRange(-1000.0, 1000.0)).WithMaxSize(64),
        /*has_nodata=*/fuzztest::Arbitrary<bool>(),
        // TODO(schwehr): Widen once gribcreatecopy.cpp:945,1150,1185 validates
        // m_dfNoData fits in float before static_cast<float>(m_dfNoData).
        /*nodata_value=*/
        fuzztest::Map([](float v) { return static_cast<double>(v); },
                      fuzztest::Finite<float>()),
        /*write_subgrids=*/fuzztest::Arbitrary<bool>(),
        /*adjust_longitude_range=*/fuzztest::Arbitrary<bool>(),
        /*global_wrap_360=*/fuzztest::Arbitrary<bool>(),
        /*nbits=*/fuzztest::InRange(0, 32),
        /*decimal_scale_factor=*/fuzztest::InRange(-3, 4),
        /*spatial_differencing_order=*/fuzztest::InRange(0, 2),
        /*compression_ratio=*/fuzztest::InRange(1, 20),
        /*discipline=*/fuzztest::InRange(0, 11),
        /*use_kelvin_input_unit=*/fuzztest::Arbitrary<bool>()))
    .WithSeeds(GetCreateCopyValidSeeds);

void CreateCopyWithArbitraryOptionsDoesNotCrash(
    std::string_view source_grib_bytes, std::string_view data_encoding,
    std::string_view ids_option, std::string_view pds_pdtn,
    std::string_view pds_template_numbers,
    std::string_view pds_template_assembled, std::string_view j2k_driver,
    std::string_view input_unit, std::string_view nbits,
    std::string_view decimal_scale_factor,
    std::string_view spatial_differencing_order, bool append_subdataset) {
  const bool uses_uint16_scaling =
      UsesUint16PixelScaling(data_encoding, j2k_driver);
  const bool uses_spatial_diff = IsNonZeroIntOption(spatial_differencing_order);
  if (HasKnownUpstreamGrib2Bug(source_grib_bytes) ||
      HasOversizedGribGrid(source_grib_bytes) ||
      IsUnsafeDecimalScaleFactor(decimal_scale_factor) ||
      (uses_uint16_scaling && IsNonZeroIntOption(decimal_scale_factor)) ||
      (uses_spatial_diff && ParseClampedIntMagnitude(nbits) > 20)) {
    return;
  }
  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  const std::string input_path = std::format("{}/source.grb2", kVsiDir);
  const std::string output_path = std::format("{}/output.grb2", kVsiDir);

  std::unique_ptr<VsiMemTempWrapper> source_vsi_file;
  std::unique_ptr<GDALDataset> source_holder;
  if (!source_grib_bytes.empty()) {
    source_vsi_file = std::make_unique<VsiMemTempWrapper>(
        input_path, std::string(source_grib_bytes));
    GDALOpenInfo open_info(input_path.c_str(), GDAL_OF_READONLY);
    source_holder.reset(GRIBDataset::Open(&open_info));
  }
  const bool has_nonzero_decimal_scale =
      IsNonZeroIntOption(decimal_scale_factor);
  if (source_holder != nullptr) {
    const int xsize = source_holder->GetRasterXSize();
    const int ysize = source_holder->GetRasterYSize();
    const int bands = source_holder->GetRasterCount();
    if (xsize <= 0 || ysize <= 0 || bands <= 0 || bands > 8 ||
        xsize > kMaxRasterDimension || ysize > kMaxFullReadPixels / xsize ||
        (uses_spatial_diff && xsize * ysize <= 2) ||
        !HasSafeSourceForCreateCopy(source_holder.get(), !uses_uint16_scaling,
                                    uses_spatial_diff, !nbits.empty(),
                                    has_nonzero_decimal_scale)) {
      source_holder.reset();
    }
  }
  if (source_holder == nullptr) {
    OGRSpatialReference wgs84;
    wgs84.SetWellKnownGeogCS("WGS84");
    std::unique_ptr<MEMDataset> mem_dataset(
        MEMDataset::Create("", 4, 2, 1, GDT_Float32, nullptr));
    ASSERT_NE(nullptr, mem_dataset);
    mem_dataset->SetSpatialRef(&wgs84);
    mem_dataset->SetGeoTransform(MakeRegionalWgs84GeoTransform());
    std::array<float, 8> pixels = {1.0f, 2.0f, 3.0f, 4.0f,
                                   5.0f, 6.0f, 7.0f, 8.0f};
    ASSERT_EQ(CE_None, mem_dataset->GetRasterBand(1)->RasterIO(
                           GF_Write, 0, 0, 4, 2, pixels.data(), 4, 2,
                           GDT_Float32, 0, 0, nullptr));
    source_holder = std::move(mem_dataset);
  }

  if (append_subdataset && !source_grib_bytes.empty()) {
    ASSERT_TRUE(WriteVsiFileDirect(output_path, source_grib_bytes));
  }

  CPLStringList options;
  if (!data_encoding.empty()) {
    options.SetNameValue("DATA_ENCODING", std::string(data_encoding).c_str());
  }
  if (!ids_option.empty()) {
    options.SetNameValue("IDS", std::string(ids_option).c_str());
  }
  if (!pds_pdtn.empty()) {
    options.SetNameValue("PDS_PDTN", std::string(pds_pdtn).c_str());
  }
  if (!pds_template_numbers.empty()) {
    options.SetNameValue("PDS_TEMPLATE_NUMBERS",
                         std::string(pds_template_numbers).c_str());
  }
  if (!pds_template_assembled.empty()) {
    options.SetNameValue("PDS_TEMPLATE_ASSEMBLED_VALUES",
                         std::string(pds_template_assembled).c_str());
  }
  if (!j2k_driver.empty()) {
    options.SetNameValue("JPEG2000_DRIVER", std::string(j2k_driver).c_str());
  }
  if (!input_unit.empty()) {
    options.SetNameValue("INPUT_UNIT", std::string(input_unit).c_str());
  }
  if (!nbits.empty()) {
    options.SetNameValue("NBITS", std::string(nbits).c_str());
  }
  if (!decimal_scale_factor.empty()) {
    options.SetNameValue("DECIMAL_SCALE_FACTOR",
                         std::string(decimal_scale_factor).c_str());
  }
  if (!spatial_differencing_order.empty()) {
    options.SetNameValue("SPATIAL_DIFFERENCING_ORDER",
                         std::string(spatial_differencing_order).c_str());
  }
  options.SetNameValue("APPEND_SUBDATASET", append_subdataset ? "YES" : "NO");

  GDALDatasetUniquePtr created_dataset(
      GRIBDataset::CreateCopy(output_path.c_str(), source_holder.get(), FALSE,
                              options.List(), nullptr, nullptr));
  if (created_dataset != nullptr) {
    EXPECT_GT(created_dataset->GetRasterXSize(), 0);
    EXPECT_GT(created_dataset->GetRasterYSize(), 0);
  }
}
FUZZ_TEST(GribDatasetFuzzTest, CreateCopyWithArbitraryOptionsDoesNotCrash)
    .WithDomains(fuzztest::String(), fuzztest::String(), fuzztest::String(),
                 fuzztest::String(), fuzztest::String(), fuzztest::String(),
                 fuzztest::String(), fuzztest::String(), fuzztest::String(),
                 fuzztest::String(), fuzztest::String(),
                 fuzztest::Arbitrary<bool>())
    .WithSeeds(GetCreateCopyOptionsSeeds);

void ReadGribDataDoesNotCrash(std::string_view grib_bytes,
                              uint32_t start_offset, uint16_t subgrid_index,
                              bool read_pixels, bool normalize_units) {
  if (HasKnownUpstreamGrib2Bug(grib_bytes) ||
      HasOversizedGribGrid(grib_bytes)) {
    return;
  }
  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  const std::string file_path = std::format("{}/direct_read.grb2", kVsiDir);
  VsiMemTempWrapper grib_file(file_path, std::string(grib_bytes));

  VSILFILE* vsi_file = VSIFOpenL(file_path.c_str(), "rb");
  ASSERT_NE(nullptr, vsi_file);
  absl::Cleanup close_vsi_file = [vsi_file] {
    EXPECT_EQ(0, VSIFCloseL(vsi_file));
  };

  CPLConfigOptionSetter units_setter("GRIB_NORMALIZE_UNITS",
                                     normalize_units ? "YES" : "NO", false);

  double* pixel_buffer = nullptr;
  grib_MetaData* metadata = nullptr;
  absl::Cleanup free_outputs = [&pixel_buffer, &metadata] {
    std::free(pixel_buffer);
    if (metadata != nullptr) {
      MetaFree(metadata);
      delete metadata;
    }
  };

  const vsi_l_offset offset = static_cast<vsi_l_offset>(start_offset);
  GRIBRasterBand::ReadGribData(vsi_file, offset, subgrid_index,
                               read_pixels ? &pixel_buffer : nullptr,
                               &metadata);
  if (pixel_buffer != nullptr && metadata != nullptr) {
    EXPECT_GT(metadata->gds.Nx, 0);
    EXPECT_GT(metadata->gds.Ny, 0);
    EXPECT_THAT(metadata->GribVersion, AnyOf(1, 2));
  }
}
FUZZ_TEST(GribDatasetFuzzTest, ReadGribDataDoesNotCrash)
    .WithDomains(fuzztest::String(),
                 fuzztest::OneOf(fuzztest::InRange<uint32_t>(0, 256),
                                 fuzztest::Arbitrary<uint32_t>()),
                 fuzztest::OneOf(fuzztest::InRange<uint16_t>(0, 8),
                                 fuzztest::Arbitrary<uint16_t>()),
                 fuzztest::Arbitrary<bool>(), fuzztest::Arbitrary<bool>())
    .WithSeeds(GetReadGribDataSeeds);

// Deterministic unit checks ensuring canonical seeds never rot silently and
// covering unsupported input paths outside the valid-roundtrip fuzz domain.
TEST(GribDatasetFuzzTest, CanonicalSeedsOpenCleanly) {
  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  const std::vector<std::string>& payloads = CanonicalPayloads().all_payloads;
  ASSERT_GE(payloads.size(), 9);
  for (size_t i = 0; i < payloads.size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_FALSE(payloads[i].empty());
    EXPECT_FALSE(HasKnownUpstreamGrib2Bug(payloads[i]));
    EXPECT_FALSE(HasOversizedGribGrid(payloads[i]));

    const std::string path = std::format("{}/seed_{}.grb2", kVsiDir, i);
    VsiMemTempWrapper seed_file(path, payloads[i]);
    GDALOpenInfo open_info(path.c_str(), GDAL_OF_READONLY);
    EXPECT_EQ(TRUE, GRIBDriverIdentify(&open_info));
    std::unique_ptr<GDALDataset> dataset(GRIBDataset::Open(&open_info));
    ASSERT_NE(nullptr, dataset);
    EXPECT_GT(dataset->GetRasterXSize(), 0);
    EXPECT_GT(dataset->GetRasterYSize(), 0);
    EXPECT_GT(dataset->GetRasterCount(), 0);
  }
}

TEST(GribDatasetFuzzTest, RejectsUnsupportedModesAndParameters) {
  RegisterGribDrivers();
  WithQuietHandler quiet;
  absl::Cleanup reset_error = [] { CPLErrorReset(); };
  absl::Cleanup cleanup_dir = [] { VSIRmdirRecursive(kVsiDir); };

  const std::vector<std::string>& payloads = CanonicalPayloads().all_payloads;
  ASSERT_FALSE(payloads.empty());
  const std::string open_path = std::format("{}/update_check.grb2", kVsiDir);
  VsiMemTempWrapper grib_file(open_path, payloads[0]);
  GDALOpenInfo update_info(open_path.c_str(), GDAL_OF_UPDATE);
  EXPECT_EQ(nullptr, GRIBDataset::Open(&update_info));

  OGRSpatialReference wgs84;
  wgs84.SetWellKnownGeogCS("WGS84");
  const GDALGeoTransform valid_gt = MakeRegionalWgs84GeoTransform();
  const std::string out_path = std::format("{}/rejected_copy.grb2", kVsiDir);

  // Unsupported complex float pixel type.
  std::unique_ptr<MEMDataset> complex_ds(
      MEMDataset::Create("", 2, 2, 1, GDT_CFloat32, nullptr));
  ASSERT_NE(nullptr, complex_ds);
  complex_ds->SetSpatialRef(&wgs84);
  complex_ds->SetGeoTransform(valid_gt);
  EXPECT_EQ(nullptr, GRIBDataset::CreateCopy(out_path.c_str(), complex_ds.get(),
                                             FALSE, nullptr, nullptr, nullptr));

  // Missing SRS, unsupported Sinusoidal SRS, and rotated GeoTransform.
  std::unique_ptr<MEMDataset> invalid_ds(
      MEMDataset::Create("", 2, 2, 1, GDT_Float32, nullptr));
  ASSERT_NE(nullptr, invalid_ds);
  invalid_ds->SetGeoTransform(valid_gt);
  EXPECT_EQ(nullptr, GRIBDataset::CreateCopy(out_path.c_str(), invalid_ds.get(),
                                             FALSE, nullptr, nullptr, nullptr));

  OGRSpatialReference sinusoidal;
  sinusoidal.SetSinusoidal(0.0, 0.0, 0.0);
  invalid_ds->SetSpatialRef(&sinusoidal);
  EXPECT_EQ(nullptr, GRIBDataset::CreateCopy(out_path.c_str(), invalid_ds.get(),
                                             FALSE, nullptr, nullptr, nullptr));

  invalid_ds->SetSpatialRef(&wgs84);
  invalid_ds->SetGeoTransform(GDALGeoTransform(0.0, 1.0, 0.1, 10.0, 0.0, -1.0));
  EXPECT_EQ(nullptr, GRIBDataset::CreateCopy(out_path.c_str(), invalid_ds.get(),
                                             FALSE, nullptr, nullptr, nullptr));

  // Unsupported SPATIAL_DIFFERENCING_ORDER=3 and cancelled progress callback.
  invalid_ds->SetGeoTransform(valid_gt);
  CPLStringList bad_order_opts;
  bad_order_opts.SetNameValue("DATA_ENCODING", "COMPLEX_PACKING");
  bad_order_opts.SetNameValue("SPATIAL_DIFFERENCING_ORDER", "3");
  EXPECT_EQ(nullptr,
            GRIBDataset::CreateCopy(out_path.c_str(), invalid_ds.get(), FALSE,
                                    bad_order_opts.List(), nullptr, nullptr));

  auto cancel_progress = [](double, const char*, void*) -> int {
    return FALSE;
  };
  EXPECT_EQ(nullptr,
            GRIBDataset::CreateCopy(out_path.c_str(), invalid_ds.get(), FALSE,
                                    nullptr, cancel_progress, nullptr));
}

TEST(GribDatasetFuzzTest, UpstreamGuardPredicatesMatchKnownTriggers) {
  // Undersized Section 0 gribLen < 16.
  const std::string short_sec0(
      "GRIB\x00\x00\x00\x02\x00\x00\x00\x00\x00\x00\x00\x03", 16);
  EXPECT_TRUE(HasUndersizedGrib2Section0(short_sec0));

  // Overflowing Section 1 signed length (> 0x7FFFFFEFU).
  std::string overflow_sec1(21, '\0');
  overflow_sec1.replace(0, 8, "GRIB\x00\x00\x00\x02", 8);
  overflow_sec1[15] = 21;
  overflow_sec1[16] = static_cast<char>(0x7F);
  overflow_sec1[17] = static_cast<char>(0xFF);
  overflow_sec1[18] = static_cast<char>(0xFF);
  overflow_sec1[19] = static_cast<char>(0xF0);
  overflow_sec1[20] = 1;
  EXPECT_TRUE(HasOverflowingGrib2Section1Length(overflow_sec1));

  // Oversized Section 3 grid point count.
  std::string oversized_sec3(26, '\0');
  oversized_sec3.replace(0, 8, "GRIB\x00\x00\x00\x02", 8);
  oversized_sec3[15] = 26;
  oversized_sec3[19] = 10;
  oversized_sec3[20] = 3;
  oversized_sec3[22] = 0x10;  // numPts = 0x10000000 > kMaxRasterPixels.
  EXPECT_TRUE(HasOversizedGribGrid(oversized_sec3));

  // Truncated Section 7 payload relative to DRS Template 5.3 descriptors.
  std::string drs53(74, '\0');
  drs53.replace(0, 8, "GRIB\x00\x00\x00\x02", 8);
  drs53[15] = 74;
  drs53[19] = 49;
  drs53[20] = 5;  // Section 5
  drs53[26] = 3;  // DRTN = 5.3
  drs53[63] = 2;  // order = 2 -> 3 extra values
  drs53[64] = 4;  // 4 octets each -> 12 bytes required in Section 7
  drs53[68] = 9;  // Section 7 total length = 9 (payload = 4 < 12)
  drs53[69] = 7;  // Section 7
  EXPECT_TRUE(HasTruncatedGrib2Drs53Descriptors(drs53));

  // Section 7 total length in 1..4 must not underflow (sec_len - 5).
  drs53[68] = 4;
  EXPECT_TRUE(HasTruncatedGrib2Drs53Descriptors(drs53));
}

}  // namespace
}  // namespace autotest2
