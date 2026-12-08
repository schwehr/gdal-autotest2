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
// Shared in-memory raster, spatial reference, and progress callback helpers for
// viewshed unit tests.

#ifndef THIRD_PARTY_GDAL_AUTOTEST2_CPP_ALG_VIEWSHED_VIEWSHED_TEST_UTIL_H_
#define THIRD_PARTY_GDAL_AUTOTEST2_CPP_ALG_VIEWSHED_VIEWSHED_TEST_UTIL_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>  // NOLINT
#include <string>
#include <vector>

#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_driver.h"
#include "third_party/gdal/gcore/gdal_drivermanager.h"
#include "third_party/gdal/gcore/gdal_rasterband.h"
#include "third_party/gdal/ogr/ogr_spatialref.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"

namespace autotest2 {

// Creates an in-memory single-band raster. If `values` is empty, the raster is
// left zero-initialized (useful for destination bands).
inline GDALDatasetUniquePtr CreateMemRaster(
    int width, int height, GDALDataType type, std::span<const double> values,
    std::optional<std::array<double, 6>> gt = std::nullopt,
    const OGRSpatialReference* srs = nullptr,
    std::optional<double> nodata = std::nullopt) {
  const std::size_t expected_size =
      static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
  if (width <= 0 || height <= 0 ||
      (!values.empty() && values.size() != expected_size)) {
    return nullptr;
  }
  GDALDriver* mem_driver = GetGDALDriverManager()->GetDriverByName("MEM");
  if (mem_driver == nullptr) {
    return nullptr;
  }
  GDALDatasetUniquePtr ds(
      mem_driver->Create("", width, height, 1, type, nullptr));
  if (ds == nullptr) {
    return nullptr;
  }
  std::array<double, 6> geotransform = gt.value_or(std::array<double, 6>{
      0.0, 1.0, 0.0, static_cast<double>(height), 0.0, -1.0});
  if (ds->SetGeoTransform(geotransform.data()) != CE_None) {
    return nullptr;
  }
  if (srs != nullptr && ds->SetSpatialRef(srs) != CE_None) {
    return nullptr;
  }
  GDALRasterBand* band = ds->GetRasterBand(1);
  if (band == nullptr) {
    return nullptr;
  }
  if (nodata.has_value() && band->SetNoDataValue(*nodata) != CE_None) {
    return nullptr;
  }
  if (!values.empty() &&
      band->RasterIO(GF_Write, 0, 0, width, height,
                     const_cast<double*>(values.data()), width, height,
                     GDT_Float64, 0, 0, nullptr) != CE_None) {
    return nullptr;
  }
  return ds;
}

// Creates an in-memory GDT_Byte single-band raster populated from `values`,
// returned as std::unique_ptr<GDALDataset> (gdal::viewshed::DatasetPtr) so
// Combiner can access the underlying "MEMORY1" buffer directly.
inline std::unique_ptr<GDALDataset> CreateMemByteRaster(
    int width, int height, std::span<const uint8_t> values) {
  if (width <= 0 || height <= 0 ||
      values.size() !=
          static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
    return nullptr;
  }
  GDALDriver* mem_driver = GetGDALDriverManager()->GetDriverByName("MEM");
  if (mem_driver == nullptr) {
    return nullptr;
  }
  std::unique_ptr<GDALDataset> ds(
      mem_driver->Create("", width, height, 1, GDT_Byte, nullptr));
  if (ds == nullptr) {
    return nullptr;
  }
  GDALRasterBand* band = ds->GetRasterBand(1);
  if (band == nullptr) {
    return nullptr;
  }
  if (band->RasterIO(GF_Write, 0, 0, width, height,
                     const_cast<uint8_t*>(values.data()), width, height,
                     GDT_Byte, 0, 0, nullptr) != CE_None) {
    return nullptr;
  }
  return ds;
}

// Creates and flushes a Float64 GeoTIFF in /vsimem/.
inline bool CreateVsiTiffRaster(const char* path, int width, int height,
                                std::span<const double> values,
                                std::array<double, 6> gt,
                                const OGRSpatialReference* srs = nullptr,
                                std::optional<double> nodata = std::nullopt) {
  if (width <= 0 || height <= 0 ||
      values.size() !=
          static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
    return false;
  }
  GDALDriver* gtiff_driver = GetGDALDriverManager()->GetDriverByName("GTiff");
  if (gtiff_driver == nullptr) {
    return false;
  }
  GDALDatasetUniquePtr ds(
      gtiff_driver->Create(path, width, height, 1, GDT_Float64, nullptr));
  if (ds == nullptr) {
    return false;
  }
  if (ds->SetGeoTransform(gt.data()) != CE_None) {
    return false;
  }
  if (srs != nullptr && ds->SetSpatialRef(srs) != CE_None) {
    return false;
  }
  GDALRasterBand* band = ds->GetRasterBand(1);
  if (band == nullptr) {
    return false;
  }
  if (nodata.has_value() && band->SetNoDataValue(*nodata) != CE_None) {
    return false;
  }
  return band->RasterIO(GF_Write, 0, 0, width, height,
                        const_cast<double*>(values.data()), width, height,
                        GDT_Float64, 0, 0, nullptr) == CE_None &&
         ds->Close() == CE_None;
}

// Reads all pixels of a raster band as bytes.
inline std::optional<std::vector<uint8_t>> ReadBandAsBytes(
    GDALRasterBand* band) {
  if (band == nullptr) {
    return std::nullopt;
  }
  const int width = band->GetXSize();
  const int height = band->GetYSize();
  if (width <= 0 || height <= 0) {
    return std::nullopt;
  }
  std::vector<uint8_t> pixels(
      static_cast<std::size_t>(width) * static_cast<std::size_t>(height),
      uint8_t{0xAA});
  if (band->RasterIO(GF_Read, 0, 0, width, height, pixels.data(), width, height,
                     GDT_Byte, 0, 0, nullptr) != CE_None) {
    return std::nullopt;
  }
  return pixels;
}

// Reads all pixels of a raster band as doubles.
inline std::optional<std::vector<double>> ReadBandAsDoubles(
    GDALRasterBand* band) {
  if (band == nullptr) {
    return std::nullopt;
  }
  const int width = band->GetXSize();
  const int height = band->GetYSize();
  if (width <= 0 || height <= 0) {
    return std::nullopt;
  }
  std::vector<double> pixels(
      static_cast<std::size_t>(width) * static_cast<std::size_t>(height),
      std::numeric_limits<double>::quiet_NaN());
  if (band->RasterIO(GF_Read, 0, 0, width, height, pixels.data(), width, height,
                     GDT_Float64, 0, 0, nullptr) != CE_None) {
    return std::nullopt;
  }
  return pixels;
}

// Builds a standard projected WGS84 UTM Zone 10N spatial reference.
inline OGRSpatialReference MakeUtmSrs() {
  OGRSpatialReference srs;
  srs.SetWellKnownGeogCS("WGS84");
  srs.SetUTM(10, TRUE);
  return srs;
}

// Builds a projected spherical transverse Mercator spatial reference.
inline OGRSpatialReference MakeSphereSrs(const char* name, double semi_major) {
  OGRSpatialReference srs;
  srs.SetGeogCS(name, name, name, semi_major, 0.0);
  srs.SetTM(0.0, 0.0, 1.0, 0.0, 0.0);
  return srs;
}

// Records progress callbacks and optionally cancels after N invocations.
struct ProgressRecorder {
  struct Entry {
    double fraction;
    std::string message;
  };

  std::vector<Entry> entries{};
  int cancel_after_calls = -1;

  static int CPL_STDCALL Callback(double complete, const char* message,
                                  void* progress_arg) {
    auto* self = static_cast<ProgressRecorder*>(progress_arg);
    if (self == nullptr) {
      return TRUE;
    }
    self->entries.push_back(
        {.fraction = complete, .message = message != nullptr ? message : ""});
    if (self->cancel_after_calls >= 0 &&
        static_cast<int>(self->entries.size()) >= self->cancel_after_calls) {
      return FALSE;
    }
    return TRUE;
  }
};

}  // namespace autotest2

#endif  // THIRD_PARTY_GDAL_AUTOTEST2_CPP_ALG_VIEWSHED_VIEWSHED_TEST_UTIL_H_
