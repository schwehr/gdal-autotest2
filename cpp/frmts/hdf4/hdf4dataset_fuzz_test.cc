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
// FuzzTest suite for the GDAL HDF4 raster/multidim driver (`hdf4dataset.h`,
// `hdf4drivercore.h`, `HDF4Image`, and `OpenMultiDim()`).
//
// libhdf4 requires real POSIX files on disk (GDAL's `/vsimem/` VFS cannot back
// Hopen()/SDstart()/SWopen()/GDopen()), so file-backed fuzz tests write unique
// temporary files under `::testing::TempDir()`.
//
// Coverage of `third_party/gdal/frmts/hdf4/hdf4dataset.h`:
// - All public, protected (`ReadGlobalAttributes` via `TestableHDF4Dataset`),
//   and private (`HDF4EOSTokenizeAttrs` / `HDF4EOSGetObject` via
//   `TranslateHDF4EOSAttributes`, `OpenMultiDim` via `GDAL_OF_MULTIDIM_RASTER`)
//   methods are exercised.
//
// Known upstream / GDAL bug guards (all tagged TODO(schwehr) inline):
// 1. `TriggersHtpStartBug`: skips libhdf4 `HTPstart()` uninitialized `ddlist`
//    free (`third_party/hdf4/hdf/src/hfiledd.c:152`), signed `int32`
//    `dd_offset + dd_length` overflow (`hfiledd.c:250`), and DD-block
//    `nextoffset` cycle hang/OOM (`hfiledd.c:259-270`).
// 2. `IsEosOdlAttributePrefix`: coerces ODL-prefixed attributes in FuzzTest 3
//    to `DFNT_CHAR8` because `ReadGlobalAttributes()`
//    (`third_party/gdal/frmts/hdf4/hdf4dataset.cpp:629-644`) lacks a type
//    check before `TranslateHDF4EOSAttributes()` allocates `nValues + 1` bytes.
//    Note: FuzzTest 5 / multidim raw-byte mutations remain exposed if they
//    encode an ODL-prefixed global attribute with a non-char DFNT type.
// 3. `HDF4_SDS:SEAWIFS_L3:` in FuzzTest 4b & required SeaWiFS L3 attrs in
//    FuzzTest 6: `HDF4ImageDataset::Open()`
//    (`third_party/gdal/frmts/hdf4/hdf4imagedataset.cpp:3624-3646`) passes
//    unchecked `CSLFetchNameValue()` results to `SetDescription()`/`EQUAL()`/
//    `CPLAtof()`. Note: FuzzTest 5 raw-byte mutations remain exposed if they
//    set `Title = "SeaWiFS Level-3 Standard Mapped Image"` without metadata.
// 4. 5-part `HDF4_EOS:` Open in FuzzTest 4b: `HDF4ImageDataset::Open()`
//    (`third_party/gdal/frmts/hdf4/hdf4imagedataset.cpp:2775`) leaks
//    `papszSubdatasetName` on 4-part `HDF4_EOS:` descriptors.
// 5. `CreateAndReopenRoundTripsPixelsAndMetadata`: omits `GDT_Int64`/
//    `GDT_UInt64` from the domain because `SDcreate()`
//    (`third_party/hdf4/mfhdf/src/mfsd.c:1092,1126,1197`) leaks `dims` before
//    `done:` on `hdf_unmap_type()` failure.
//
// See also:
//   https://gdal.org/drivers/raster/hdf4.html
//   third_party/gdal/frmts/hdf4/hdf4dataset.h
//   third_party/gdal/autotest2/cpp/frmts/hdf4/hdf4dataset_test.cc

#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <span>  // NOLINT
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/absl/strings/match.h"
#include "third_party/absl/strings/str_cat.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/frmts/hdf4/hdf4dataset.h"
#include "third_party/gdal/frmts/hdf4/hdf4drivercore.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_driver.h"
#include "third_party/gdal/gcore/gdal_drivermanager.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/gcore/gdal_geotransform.h"
#include "third_party/gdal/gcore/gdal_multidim.h"
#include "third_party/gdal/gcore/gdal_openinfo.h"
#include "third_party/gdal/gcore/gdal_rasterband.h"
#include "third_party/gdal/gcore/gdalsubdatasetinfo.h"
#include "third_party/gdal/ogr/ogr_core.h"
#include "third_party/gdal/ogr/ogr_spatialref.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_string.h"
#include "third_party/hdf4/mfhdf/src/mfhdf.h"

namespace autotest2 {
namespace {

using CplCharPtr = std::unique_ptr<char, CplFreeDeleter>;

struct CslDestroyer {
  void operator()(char** list) const { CSLDestroy(list); }
};
using CslListPtr = std::unique_ptr<char*, CslDestroyer>;

constexpr std::string_view kHdf4MagicHeader("\x0e\x03\x13\x01", 4);
constexpr std::string_view kTruncatedHdf4StubHeader(
    "\x0e\x03\x13\x01\x00\x01\x00\x00\x00\x00", 10);
constexpr size_t kStructMetadataPaddedBytes = 32000;
constexpr int kMaxDdBlocksToWalk = 64;
constexpr size_t kMaxAttributesPerGroup = 8;
constexpr size_t kMaxArraysPerGroup = 4;
constexpr size_t kMaxSubgroupsPerGroup = 4;
constexpr int kMaxGroupDepth = 2;
constexpr size_t kMaxDimensions = 6;
constexpr uint64_t kMaxDimensionExtent = 1000000;
constexpr uint64_t kMaxMultidimElements = 16;
constexpr int kMaxRasterBandsToRead = 2;
constexpr int kMaxRasterColsToRead = 4;
constexpr int64_t kMaxRasterBlockPixels = 65536;
constexpr int kMaxSubdatasetsToOpen = 2;
constexpr double kExpectedGeoTransform[6] = {100.0, 2.5, 0.0, 200.0, 0.0, -2.5};

constexpr const char* const kAllowedDrivers[] = {
    HDF4_DRIVER_NAME, HDF4_IMAGE_DRIVER_NAME, nullptr};

struct DfntTypeInfo {
  int32_t code;
  std::string_view symbolic_name;
};

constexpr auto kSupportedDfntTypes = std::to_array<DfntTypeInfo>({
    {DFNT_INT8, "DFNT_INT8"},
    {DFNT_UINT8, "DFNT_UINT8"},
    {DFNT_INT16, "DFNT_INT16"},
    {DFNT_UINT16, "DFNT_UINT16"},
    {DFNT_INT32, "DFNT_INT32"},
    {DFNT_UINT32, "DFNT_UINT32"},
    {DFNT_FLOAT32, "DFNT_FLOAT32"},
    {DFNT_FLOAT64, "DFNT_FLOAT64"},
});

constexpr auto kAllKnownDfntTypes = std::to_array<int32_t>({
    DFNT_NONE,
    DFNT_CHAR8,
    DFNT_UCHAR8,
    DFNT_INT8,
    DFNT_UINT8,
    DFNT_INT16,
    DFNT_UINT16,
    DFNT_INT32,
    DFNT_UINT32,
    DFNT_INT64,
    DFNT_UINT64,
    DFNT_FLOAT32,
    DFNT_FLOAT64,
    DFNT_NATIVE,
    DFNT_LITEND,
});

constexpr auto kSupportedWriteDataTypes = std::to_array<GDALDataType>({
    GDT_Byte,
    GDT_Int8,
    GDT_Int16,
    GDT_UInt16,
    GDT_Int32,
    GDT_UInt32,
    GDT_Float32,
    GDT_Float64,
});

constexpr auto kSubdatasetPrefixes = std::to_array<std::string_view>({
    "HDF4_SDS:UNKNOWN:",
    "HDF4_SDS:SEAWIFS_L1A:",
    "HDF4_SDS:SEAWIFS_L2:",
    "HDF4_SDS:SEAWIFS_L3:",
    "HDF4_SDS:HYPERION_L1:",
    "HDF4_GR:UNKNOWN:",
    "HDF4_EOS:EOS_SWATH:",
    "HDF4_EOS:EOS_GRID:",
    "HDF4_EOS:EOS_SWATH_GEOL:",
});

void EnsureHdf4DriversRegistered() {
  [[maybe_unused]] static const bool kRegistered = []() {
    GDALRegister_HDF4();
    GDALRegister_HDF4Image();
    return true;
  }();
}

// libhdf4 maintains process-global linked-list directory state allocated by
// internal external-element lookups; HXsetdir(nullptr) frees it so LSan does
// not report false leaks after HDF4/HDF4Image reads (see
// hdf4imagedataset_test.cc).
void ResetHdf4ExternalDirState() { HXsetdir(nullptr); }

class ScopedTempHdfFile {
 public:
  explicit ScopedTempHdfFile(std::string dir = ::testing::TempDir(),
                             std::string_view suffix = ".hdf")
      : path_(BuildUniquePath(dir, suffix)) {}

  ~ScopedTempHdfFile() { std::remove(path_.c_str()); }

  ScopedTempHdfFile(const ScopedTempHdfFile&) = delete;
  ScopedTempHdfFile& operator=(const ScopedTempHdfFile&) = delete;

  const char* path() const { return path_.c_str(); }

  bool WriteBytes(std::string_view data) const {
    std::FILE* file = std::fopen(path_.c_str(), "wb");
    if (file == nullptr) {
      return false;
    }
    const bool write_ok =
        data.empty() ||
        std::fwrite(data.data(), 1, data.size(), file) == data.size();
    const bool close_ok = std::fclose(file) == 0;
    return write_ok && close_ok;
  }

  std::string ReadAllBytes() const {
    std::FILE* file = std::fopen(path_.c_str(), "rb");
    if (file == nullptr) {
      return {};
    }
    absl::Cleanup close_file = [file]() { std::fclose(file); };
    std::string output;
    std::array<char, 4096> chunk{};
    while (true) {
      const size_t bytes_read = std::fread(chunk.data(), 1, chunk.size(), file);
      if (bytes_read > 0) {
        output.append(chunk.data(), bytes_read);
      }
      if (bytes_read < chunk.size()) {
        break;
      }
    }
    return output;
  }

 private:
  static std::string BuildUniquePath(std::string_view dir,
                                     std::string_view suffix) {
    static std::atomic<uint64_t> sequence_id{0};
    const uint64_t unique_id =
        sequence_id.fetch_add(1, std::memory_order_relaxed);
    return absl::StrCat(dir, "/hdf4_fuzz_", static_cast<uint64_t>(getpid()),
                        "_", unique_id, suffix);
  }

  std::string path_;
};

bool WriteCharAttr(int32_t obj_id, const char* name, std::string_view value) {
  return SDsetattr(obj_id, name, DFNT_CHAR8, static_cast<int32_t>(value.size()),
                   const_cast<char*>(value.data())) == 0;
}

template <std::invocable<int32_t> Fn>
void WithVgroupInterface(const char* path, Fn&& callback) {
  const int32_t hdf_id = Hopen(path, DFACC_RDWR, 0);
  if (hdf_id == FAIL) {
    return;
  }
  absl::Cleanup close_hdf = [hdf_id]() { Hclose(hdf_id); };
  if (Vstart(hdf_id) != 0) {
    return;
  }
  absl::Cleanup end_vgroup = [hdf_id]() { Vend(hdf_id); };
  callback(hdf_id);
}

// libhdf4's SDend() names the root CDF0.0 Vgroup after the full file path,
// while HDF-EOS Vgetname() copies Vgroup names into fixed-size stack buffers.
// Shortening CDF0.0's name avoids stack overflows under deep TEST_TMPDIR paths.
void ShortenCdfVgroupName(const char* path) {
  WithVgroupInterface(path, [](int32_t hdf_id) {
    const int32_t cdf_ref = Vfindclass(hdf_id, "CDF0.0");
    if (cdf_ref == FAIL) {
      return;
    }
    const int32_t vgroup_cdf = Vattach(hdf_id, cdf_ref, "w");
    if (vgroup_cdf != FAIL) {
      Vsetname(vgroup_cdf, "cdf");
      Vdetach(vgroup_cdf);
    }
  });
}

struct EosVgroupChild {
  const char* name;
  const char* vgroup_class;
  std::span<const int32_t> sds_refs;
};

// Attaches and inserts all child Vgroups expected by HDF-EOS SWattach()/
// GDattach() (which unconditionally read 3 Swath or 2 Grid child Vgroup
// tagrefs).
void PopulateEosVgroups(const char* path, const char* root_name,
                        const char* root_class,
                        std::span<const EosVgroupChild> children) {
  WithVgroupInterface(path, [&](int32_t hdf_id) {
    const int32_t root_vgroup = Vattach(hdf_id, -1, "w");
    absl::Cleanup detach_root = [root_vgroup]() {
      if (root_vgroup != FAIL) {
        Vdetach(root_vgroup);
      }
    };
    if (root_vgroup == FAIL) {
      return;
    }
    Vsetname(root_vgroup, root_name);
    Vsetclass(root_vgroup, root_class);

    std::vector<int32_t> child_handles;
    child_handles.reserve(children.size());
    absl::Cleanup detach_children = [&]() {
      for (int32_t handle : child_handles) {
        if (handle != FAIL) {
          Vdetach(handle);
        }
      }
    };

    for (const EosVgroupChild& child : children) {
      const int32_t child_vgroup = Vattach(hdf_id, -1, "w");
      child_handles.push_back(child_vgroup);
      if (child_vgroup == FAIL) {
        return;
      }
      Vsetname(child_vgroup, child.name);
      Vsetclass(child_vgroup, child.vgroup_class);
      for (const int32_t ref : child.sds_refs) {
        if (ref != FAIL) {
          Vaddtagref(child_vgroup, DFTAG_NDG, ref);
        }
      }
    }
    for (const int32_t child_vgroup : child_handles) {
      Vinsert(root_vgroup, child_vgroup);
    }
  });
}

class TestableHDF4Dataset final : public HDF4Dataset {
 public:
  void AdoptSdHandle(int32_t sd_id) {
    if (sd_id > 0) {
      hSD = sd_id;
    }
  }

  CPLErr CallReadGlobalAttributes(int32_t handler) {
    return ReadGlobalAttributes(handler);
  }

  int32_t sd_handle() const { return hSD; }
  HDF4SubdatasetType subdataset_type() const { return iSubdatasetType; }
  const char* subdataset_type_name() const { return pszSubdatasetType; }
  char** global_metadata() const { return papszGlobalMetadata; }
};

void ExerciseGroup(const std::shared_ptr<GDALGroup>& group, int depth) {
  if (group == nullptr || depth > kMaxGroupDepth) {
    return;
  }

  const std::vector<std::shared_ptr<GDALAttribute>> attributes =
      group->GetAttributes();
  for (size_t i = 0; i < attributes.size() && i < kMaxAttributesPerGroup; ++i) {
    if (attributes[i] != nullptr) {
      attributes[i]->ReadAsString();
      attributes[i]->ReadAsDouble();
    }
  }

  const std::vector<std::string> array_names = group->GetMDArrayNames();
  for (size_t i = 0; i < array_names.size() && i < kMaxArraysPerGroup; ++i) {
    const std::shared_ptr<GDALMDArray> md_array =
        group->OpenMDArray(array_names[i]);
    if (md_array == nullptr) {
      continue;
    }
    const std::vector<std::shared_ptr<GDALAttribute>> array_attributes =
        md_array->GetAttributes();
    for (size_t a = 0; a < array_attributes.size() && a < 4; ++a) {
      if (array_attributes[a] != nullptr) {
        array_attributes[a]->ReadAsString();
      }
    }
    const std::vector<std::shared_ptr<GDALDimension>> dimensions =
        md_array->GetDimensions();
    if (dimensions.empty() || dimensions.size() > kMaxDimensions) {
      continue;
    }
    uint64_t total_elements = 1;
    bool valid_dims = true;
    std::vector<GUInt64> start(dimensions.size(), 0);
    std::vector<size_t> count(dimensions.size(), 1);
    for (size_t d = 0; d < dimensions.size(); ++d) {
      const uint64_t extent = dimensions[d]->GetSize();
      if (extent == 0 || extent > kMaxDimensionExtent) {
        valid_dims = false;
        break;
      }
      count[d] = static_cast<size_t>(std::min<uint64_t>(extent, 2));
      total_elements *= count[d];
    }
    if (valid_dims && total_elements <= kMaxMultidimElements) {
      std::vector<double> out_values(static_cast<size_t>(total_elements), 0.0);
      md_array->Read(start.data(), count.data(), nullptr, nullptr,
                     GDALExtendedDataType::Create(GDT_Float64),
                     out_values.data());
      ResetHdf4ExternalDirState();
    }
  }

  const std::vector<std::string> subgroup_names = group->GetGroupNames();
  for (size_t i = 0; i < subgroup_names.size() && i < kMaxSubgroupsPerGroup;
       ++i) {
    ExerciseGroup(group->OpenGroup(subgroup_names[i]), depth + 1);
  }
}

void ExerciseOpenedDataset(GDALDataset* dataset, bool read_subdatasets) {
  if (dataset == nullptr) {
    return;
  }

  CslListPtr domains(dataset->GetMetadataDomainList());
  dataset->GetMetadata("");
  dataset->GetMetadata("DERIVED_SUBDATASETS");
  dataset->GetMetadata(nullptr);
  char** subdatasets = dataset->GetMetadata("SUBDATASETS");
  CslListPtr file_list(dataset->GetFileList());

  GDALGeoTransform geotransform;
  dataset->GetGeoTransform(geotransform);
  dataset->GetSpatialRef();
  dataset->GetGCPCount();
  dataset->GetGCPs();
  dataset->GetGCPSpatialRef();

  if (dataset->GetRasterCount() > 0 && dataset->GetRasterXSize() > 0 &&
      dataset->GetRasterYSize() > 0) {
    const int bands_to_read =
        std::min(dataset->GetRasterCount(), kMaxRasterBandsToRead);
    for (int b = 1; b <= bands_to_read; ++b) {
      GDALRasterBand* band = dataset->GetRasterBand(b);
      if (band == nullptr) {
        continue;
      }
      int has_nodata = 0;
      band->GetNoDataValue(&has_nodata);
      int has_scale = 0;
      band->GetScale(&has_scale);
      int has_offset = 0;
      band->GetOffset(&has_offset);
      band->GetColorTable();
      band->GetColorInterpretation();
      band->GetMetadata("");

      int block_width = 0;
      int block_height = 0;
      band->GetBlockSize(&block_width, &block_height);
      if (block_width > 0 && block_height > 0 &&
          static_cast<int64_t>(block_width) * block_height <=
              kMaxRasterBlockPixels) {
        // Read only within a single block row and reset libhdf4 hxdir state
        // immediately so IReadBlock() does not accumulate leaked dir nodes.
        const int row_width = std::min(
            {dataset->GetRasterXSize(), block_width, kMaxRasterColsToRead});
        std::vector<double> row_buffer(static_cast<size_t>(row_width), 0.0);
        (void)band->RasterIO(GF_Read, 0, 0, row_width, 1, row_buffer.data(),
                             row_width, 1, GDT_Float64, 0, 0, nullptr);
        ResetHdf4ExternalDirState();
      }
    }
  }

  ExerciseGroup(dataset->GetRootGroup(), 0);
  ResetHdf4ExternalDirState();

  if (read_subdatasets && subdatasets != nullptr) {
    int opened = 0;
    for (int i = 0; subdatasets[i] != nullptr && opened < kMaxSubdatasetsToOpen;
         ++i) {
      std::string_view entry(subdatasets[i]);
      if (!absl::StrContains(entry, "_NAME=")) {
        continue;
      }
      const std::string subdataset_name(entry.substr(entry.find('=') + 1));
      if (!subdataset_name.starts_with("HDF4_")) {
        continue;
      }
      if (GDALSubdatasetInfo* info =
              GDALGetSubdatasetInfo(subdataset_name.c_str())) {
        GDALDestroySubdatasetInfo(info);
      }
      GDALDatasetUniquePtr sub_dataset(GDALDataset::Open(
          subdataset_name.c_str(), GDAL_OF_RASTER | GDAL_OF_READONLY,
          kAllowedDrivers, nullptr, nullptr));
      ExerciseOpenedDataset(sub_dataset.get(), /*read_subdatasets=*/false);
      ++opened;
    }
  }
}

enum class ProductMode {
  kGenericSds,
  kSeaWifsL1A,
  kSeaWifsL2,
  kSeaWifsL3,
  kHyperionL1,
  kEosSwath,
  kEosGridGeo,
  kEosGridUtm,
};

struct StructuredHdf4Spec {
  ProductMode mode;
  int rank;
  int dim0;
  int dim1;
  int dim2;
  int num_sds;
  int32_t dfnt_type;
  int num_gr;
  bool gr_with_palette;
  int32_t gr_interlace;
  bool add_scale_offset;
  bool add_fill_value;
  bool open_multidim;
  bool list_sds;
  uint8_t pixel_seed;
};

bool IsEosMode(ProductMode mode) {
  return mode == ProductMode::kEosSwath || mode == ProductMode::kEosGridGeo ||
         mode == ProductMode::kEosGridUtm;
}

int EffectiveSdsRank(const StructuredHdf4Spec& spec) {
  if (spec.mode == ProductMode::kSeaWifsL1A) {
    return 2;
  }
  if (spec.mode == ProductMode::kHyperionL1) {
    // Hyperion L1 indexes at least 2 dimensions in aiDimSizes[0..1]
    // (hdf4imagedataset.cpp:3518-3529).
    return std::max(2, spec.rank);
  }
  return spec.rank;
}

int ExpectedListedSdsCount(const StructuredHdf4Spec& spec) {
  if (!spec.list_sds || EffectiveSdsRank(spec) < 2) {
    return 0;
  }
  if (spec.mode == ProductMode::kSeaWifsL1A) {
    return std::min(spec.num_sds, 1);
  }
  return spec.num_sds;
}

std::string_view ProductSubdatasetPrefix(ProductMode mode) {
  switch (mode) {
    case ProductMode::kGenericSds:
      return "HDF4_SDS:UNKNOWN:";
    case ProductMode::kSeaWifsL1A:
      return "HDF4_SDS:SEAWIFS_L1A:";
    case ProductMode::kSeaWifsL2:
      return "HDF4_SDS:SEAWIFS_L2:";
    case ProductMode::kSeaWifsL3:
      return "HDF4_SDS:SEAWIFS_L3:";
    case ProductMode::kHyperionL1:
      return "HDF4_SDS:HYPERION_L1:";
    case ProductMode::kEosSwath:
      return "HDF4_EOS:EOS_SWATH:";
    case ProductMode::kEosGridGeo:
    case ProductMode::kEosGridUtm:
      return "HDF4_EOS:EOS_GRID:";
  }
}

std::string_view DfntSymbolicName(int32_t dfnt_type) {
  for (const DfntTypeInfo& info : kSupportedDfntTypes) {
    if (info.code == dfnt_type) {
      return info.symbolic_name;
    }
  }
  ADD_FAILURE() << "Unexpected DFNT type: " << dfnt_type;
  return "";
}

std::string BuildStructMetadataForSpec(const StructuredHdf4Spec& spec) {
  std::string metadata;
  switch (spec.mode) {
    case ProductMode::kEosSwath:
      metadata = absl::StrCat(
          "GROUP=SwathStructure\n"
          "\tGROUP=SWATH_1\n"
          "\t\tSwathName=\"Swath1\"\n"
          "\t\tGROUP=Dimension\n"
          "\t\t\tOBJECT=Dimension_1\n"
          "\t\t\t\tDimensionName=\"YDim\"\n"
          "\t\t\t\tSize=",
          spec.dim0,
          "\n"
          "\t\t\tEND_OBJECT=Dimension_1\n"
          "\t\t\tOBJECT=Dimension_2\n"
          "\t\t\t\tDimensionName=\"XDim\"\n"
          "\t\t\t\tSize=",
          spec.dim1,
          "\n"
          "\t\t\tEND_OBJECT=Dimension_2\n"
          "\t\tEND_GROUP=Dimension\n"
          "\t\tGROUP=GeoField\n"
          "\t\t\tOBJECT=GeoField_1\n"
          "\t\t\t\tGeoFieldName=\"Latitude\"\n"
          "\t\t\t\tDataType=DFNT_FLOAT32\n"
          "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
          "\t\t\tEND_OBJECT=GeoField_1\n"
          "\t\t\tOBJECT=GeoField_2\n"
          "\t\t\t\tGeoFieldName=\"Longitude\"\n"
          "\t\t\t\tDataType=DFNT_FLOAT32\n"
          "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
          "\t\t\tEND_OBJECT=GeoField_2\n"
          "\t\tEND_GROUP=GeoField\n"
          "\t\tGROUP=DimensionMap\n"
          "\t\tEND_GROUP=DimensionMap\n"
          "\t\tGROUP=IndexDimensionMap\n"
          "\t\tEND_GROUP=IndexDimensionMap\n"
          "\t\tGROUP=DataField\n"
          "\t\t\tOBJECT=DataField_1\n"
          "\t\t\t\tDataFieldName=\"DataField\"\n"
          "\t\t\t\tDataType=",
          DfntSymbolicName(spec.dfnt_type),
          "\n"
          "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
          "\t\t\tEND_OBJECT=DataField_1\n"
          "\t\tEND_GROUP=DataField\n"
          "\t\tGROUP=MergedFields\n"
          "\t\tEND_GROUP=MergedFields\n"
          "\tEND_GROUP=SWATH_1\n"
          "END_GROUP=SwathStructure\n"
          "GROUP=GridStructure\n"
          "END_GROUP=GridStructure\n"
          "END\n");
      break;
    case ProductMode::kEosGridGeo:
    case ProductMode::kEosGridUtm: {
      const bool is_geo = spec.mode == ProductMode::kEosGridGeo;
      const char* grid_name = is_geo ? "GeoGrid" : "UTMGrid";
      const char* proj = is_geo ? "GCTP_GEO" : "GCTP_UTM";
      const char* upper_left = is_geo ? "(-10000000.000000, 20000000.000000)"
                                      : "(500000.000000, 4500000.000000)";
      const char* lower_right = is_geo ? "(-9000000.000000, 19000000.000000)"
                                       : "(501000.000000, 4499000.000000)";
      metadata = absl::StrCat(
          "GROUP=SwathStructure\nEND_GROUP=SwathStructure\n"
          "GROUP=GridStructure\n"
          "\tGROUP=GRID_1\n"
          "\t\tGridName=\"",
          grid_name,
          "\"\n"
          "\t\tXDim=",
          spec.dim1,
          "\n"
          "\t\tYDim=",
          spec.dim0,
          "\n"
          "\t\tUpperLeftPointMtrs=",
          upper_left,
          "\n"
          "\t\tLowerRightMtrs=",
          lower_right,
          "\n"
          "\t\tProjection=",
          proj, "\n", is_geo ? "" : "\t\tZoneCode=16\n",
          "\t\tSphereCode=12\n"
          "\t\tGridOrigin=HDFE_GD_UL\n"
          "\t\tGROUP=Dimension\n"
          "\t\tEND_GROUP=Dimension\n"
          "\t\tGROUP=DataField\n"
          "\t\t\tOBJECT=DataField_1\n"
          "\t\t\t\tDataFieldName=\"GridField\"\n"
          "\t\t\t\tDataType=",
          DfntSymbolicName(spec.dfnt_type),
          "\n"
          "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
          "\t\t\tEND_OBJECT=DataField_1\n"
          "\t\tEND_GROUP=DataField\n"
          "\t\tGROUP=MergedFields\n"
          "\t\tEND_GROUP=MergedFields\n"
          "\tEND_GROUP=GRID_1\n"
          "END_GROUP=GridStructure\n"
          "END\n");
      break;
    }
    default:
      break;
  }
  metadata.resize(kStructMetadataPaddedBytes, '\0');
  return metadata;
}

bool WriteTypedPattern(int32_t sds_id, int32_t dfnt_type,
                       std::span<const int32_t> dims, uint8_t pixel_seed) {
  size_t total = 1;
  std::vector<int32_t> edge(dims.begin(), dims.end());
  for (const int32_t dim : edge) {
    total *= static_cast<size_t>(dim);
  }
  std::vector<int32_t> start(edge.size(), 0);
  const int elem_size = std::max(1, HDF4Dataset::GetDataTypeSize(dfnt_type));
  std::vector<uint8_t> buffer(total * elem_size, 0);
  for (size_t i = 0; i < total; ++i) {
    // Keep byte 0 populated with pixel_seed for UINT8 verification and valid
    // small values across integer types.
    buffer[i * elem_size] = pixel_seed;
  }
  return SDwritedata(sds_id, start.data(), nullptr, edge.data(),
                     buffer.data()) == 0;
}

bool WriteStructuredHdf4File(const char* path, const StructuredHdf4Spec& spec) {
  const int32_t sd_id = SDstart(path, DFACC_CREATE);
  if (sd_id == FAIL) {
    return false;
  }
  bool ok = true;
  int32_t sds_refs[3] = {FAIL, FAIL, FAIL};
  {
    absl::Cleanup close_sd = [sd_id]() { SDend(sd_id); };

    switch (spec.mode) {
      case ProductMode::kSeaWifsL1A:
        ok = ok && WriteCharAttr(sd_id, "Title", "SeaWiFS Level-1A Data");
        break;
      case ProductMode::kSeaWifsL2:
        ok = ok && WriteCharAttr(sd_id, "Title", "SeaWiFS Level-2 Data");
        break;
      case ProductMode::kSeaWifsL3:
        // TODO(schwehr): Remove these required SeaWiFS L3 attributes once
        // HDF4ImageDataset::Open() checks CSLFetchNameValue() results for
        // nullptr before calling SetDescription()/EQUAL()/CPLAtof()
        // (third_party/gdal/frmts/hdf4/hdf4imagedataset.cpp:3624-3646).
        ok = ok && WriteCharAttr(sd_id, "Title",
                                 "SeaWiFS Level-3 Standard Mapped Image");
        ok = ok && WriteCharAttr(sd_id, "Parameter", "Chlorophyll a");
        ok = ok &&
             WriteCharAttr(sd_id, "Map Projection", "Equidistant Cylindrical");
        ok = ok && WriteCharAttr(sd_id, "Westernmost Longitude", "-10.0");
        ok = ok && WriteCharAttr(sd_id, "Easternmost Longitude", "10.0");
        ok = ok && WriteCharAttr(sd_id, "Northernmost Latitude", "20.0");
        ok = ok && WriteCharAttr(sd_id, "Southernmost Latitude", "-20.0");
        ok = ok && WriteCharAttr(sd_id, "Units", "mg/m^3");
        ok = ok && WriteCharAttr(sd_id, "Latitude Step", "0.5");
        ok = ok && WriteCharAttr(sd_id, "Longitude Step", "0.5");
        ok = ok && WriteCharAttr(sd_id, "SW Point Latitude", "-90.0");
        ok = ok && WriteCharAttr(sd_id, "SW Point Longitude", "-180.0");
        break;
      case ProductMode::kHyperionL1:
        ok = ok &&
             WriteCharAttr(sd_id, "L1 File Generated By", "HYP version 1.0");
        break;
      case ProductMode::kEosSwath:
      case ProductMode::kEosGridGeo:
      case ProductMode::kEosGridUtm: {
        std::string metadata = BuildStructMetadataForSpec(spec);
        ok = ok && WriteCharAttr(sd_id, "StructMetadata.0", metadata);
        ok = ok && WriteCharAttr(sd_id, "coremetadata.0",
                                 "GROUP=INVENTORYMETADATA\n"
                                 "  OBJECT=SHORTNAME\n"
                                 "    VALUE=\"SEED\"\n"
                                 "  END_OBJECT=SHORTNAME\n"
                                 "END_GROUP=INVENTORYMETADATA\n"
                                 "END\n");
        break;
      }
      case ProductMode::kGenericSds:
        ok = ok && WriteCharAttr(sd_id, "Title", "Generic Fuzz HDF4");
        break;
    }

    if (spec.mode == ProductMode::kEosSwath) {
      int32_t dims[2] = {spec.dim0, spec.dim1};
      int32_t start[2] = {0, 0};
      for (int i = 0; i < 2; ++i) {
        const char* name = i == 0 ? "Latitude" : "Longitude";
        const int32_t sds = SDcreate(sd_id, name, DFNT_FLOAT32, 2, dims);
        if (sds == FAIL) {
          return false;
        }
        absl::Cleanup end_sds = [sds]() { SDendaccess(sds); };
        std::vector<float> vals(static_cast<size_t>(spec.dim0) * spec.dim1);
        for (size_t k = 0; k < vals.size(); ++k) {
          vals[k] = (i == 0 ? 10.0f : -40.0f) + 0.1f * static_cast<float>(k);
        }
        ok = ok && (SDwritedata(sds, start, nullptr, dims, vals.data()) == 0);
        sds_refs[i] = SDidtoref(sds);
      }
      const int32_t sds = SDcreate(sd_id, "DataField", spec.dfnt_type, 2, dims);
      if (sds == FAIL) {
        return false;
      }
      absl::Cleanup end_data = [sds]() { SDendaccess(sds); };
      ok = ok && WriteTypedPattern(sds, spec.dfnt_type, dims, spec.pixel_seed);
      sds_refs[2] = SDidtoref(sds);
    } else if (IsEosMode(spec.mode)) {
      int32_t dims[2] = {spec.dim0, spec.dim1};
      const int32_t sds = SDcreate(sd_id, "GridField", spec.dfnt_type, 2, dims);
      if (sds == FAIL) {
        return false;
      }
      absl::Cleanup end_sds = [sds]() { SDendaccess(sds); };
      ok = ok && WriteTypedPattern(sds, spec.dfnt_type, dims, spec.pixel_seed);
      sds_refs[0] = SDidtoref(sds);
    } else {
      int32_t dims[3] = {spec.dim0, spec.dim1, spec.dim2};
      const int effective_rank = EffectiveSdsRank(spec);
      const std::span<const int32_t> dim_span(
          dims, static_cast<size_t>(effective_rank));
      for (int i = 0; i < spec.num_sds; ++i) {
        const std::string name =
            (spec.mode == ProductMode::kSeaWifsL1A && i == 0)
                ? "l1a_data"
                : absl::StrCat("sds_", i);
        const int32_t sds =
            SDcreate(sd_id, name.c_str(), spec.dfnt_type, effective_rank, dims);
        if (sds == FAIL) {
          return false;
        }
        absl::Cleanup end_sds = [sds]() { SDendaccess(sds); };
        ok = ok && WriteTypedPattern(sds, spec.dfnt_type, dim_span,
                                     static_cast<uint8_t>(spec.pixel_seed + i));
        if (spec.add_fill_value) {
          const int32_t fill_value = 99;
          ok = ok &&
               (SDsetattr(sds, "_FillValue", DFNT_INT32, 1, &fill_value) == 0);
        }
        if (spec.add_scale_offset) {
          const double scale = 2.0;
          const double offset = 1.5;
          ok = ok &&
               (SDsetattr(sds, "scale_factor", DFNT_FLOAT64, 1, &scale) == 0);
          ok = ok &&
               (SDsetattr(sds, "add_offset", DFNT_FLOAT64, 1, &offset) == 0);
        }
      }
    }
  }
  if (!ok) {
    return false;
  }

  if (spec.mode == ProductMode::kEosSwath) {
    const std::array<int32_t, 2> geo_refs = {sds_refs[0], sds_refs[1]};
    const std::array<int32_t, 1> data_refs = {sds_refs[2]};
    const std::array<EosVgroupChild, 3> children = {{
        {"Geolocation Fields", "SWATH Vgroup", geo_refs},
        {"Data Fields", "SWATH Vgroup", data_refs},
        {"Swath Attributes", "SWATH Vgroup", {}},
    }};
    PopulateEosVgroups(path, "Swath1", "SWATH", children);
  } else if (IsEosMode(spec.mode)) {
    const char* grid_name =
        spec.mode == ProductMode::kEosGridGeo ? "GeoGrid" : "UTMGrid";
    const std::array<int32_t, 1> data_refs = {sds_refs[0]};
    const std::array<EosVgroupChild, 2> children = {{
        {"Data Fields", "GRID Vgroup", data_refs},
        {"Grid Attributes", "GRID Vgroup", {}},
    }};
    PopulateEosVgroups(path, grid_name, "GRID", children);
  } else if (spec.num_gr > 0) {
    const int32_t hdf_id = Hopen(path, DFACC_RDWR, 0);
    if (hdf_id == FAIL) {
      return false;
    }
    absl::Cleanup close_hdf = [hdf_id]() { Hclose(hdf_id); };
    const int32_t gr_id = GRstart(hdf_id);
    if (gr_id == FAIL) {
      return false;
    }
    absl::Cleanup end_gr = [gr_id]() { GRend(gr_id); };
    int32_t gr_dims[2] = {spec.dim1, spec.dim0};
    const int num_components = spec.gr_with_palette ? 1 : 3;
    for (int g = 0; g < spec.num_gr; ++g) {
      const std::string gr_name = absl::StrCat("gr_img_", g);
      const int32_t ri_id = GRcreate(gr_id, gr_name.c_str(), num_components,
                                     DFNT_UINT8, spec.gr_interlace, gr_dims);
      if (ri_id == FAIL) {
        return false;
      }
      absl::Cleanup end_ri = [ri_id]() { GRendaccess(ri_id); };
      std::vector<uint8_t> gr_data(
          static_cast<size_t>(spec.dim0) * spec.dim1 * num_components,
          static_cast<uint8_t>(spec.pixel_seed + g));
      int32_t start[2] = {0, 0};
      if (GRwriteimage(ri_id, start, nullptr, gr_dims, gr_data.data()) != 0) {
        return false;
      }
      if (spec.gr_with_palette) {
        const int32_t lut_id = GRgetlutid(ri_id, 0);
        if (lut_id != FAIL) {
          std::array<uint8_t, 256 * 3> palette{};
          GRwritelut(lut_id, 3, DFNT_UINT8, MFGR_INTERLACE_PIXEL, 256,
                     palette.data());
        }
      }
    }
  }
  ShortenCdfVgroupName(path);
  return ok;
}

template <std::invocable<const char*> Fn>
std::string BuildSeedBytes(Fn&& writer) {
  ScopedTempHdfFile temp_file;
  writer(temp_file.path());
  ShortenCdfVgroupName(temp_file.path());
  return temp_file.ReadAllBytes();
}

enum class OpenMode {
  kDirectHdf4Open,
  kRasterAuto,
  kRasterListSds,
  kMultiDim,
};

struct OpenFileSeed {
  std::string file_bytes;
  OpenMode mode;
  bool read_subdatasets;
  bool test_update_mode;
};

auto BuildOpenFileSeeds() {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;
  std::vector<OpenFileSeed> seeds;

  // 1. Minimal 2D SDS + Global attributes.
  seeds.push_back(OpenFileSeed{
      .file_bytes = BuildSeedBytes([](const char* path) {
        WriteStructuredHdf4File(path, StructuredHdf4Spec{
                                          .mode = ProductMode::kGenericSds,
                                          .rank = 2,
                                          .dim0 = 4,
                                          .dim1 = 4,
                                          .dim2 = 1,
                                          .num_sds = 1,
                                          .dfnt_type = DFNT_INT16,
                                          .num_gr = 0,
                                          .gr_with_palette = false,
                                          .gr_interlace = MFGR_INTERLACE_PIXEL,
                                          .add_scale_offset = true,
                                          .add_fill_value = true,
                                          .open_multidim = false,
                                          .list_sds = true,
                                          .pixel_seed = 1,
                                      });
      }),
      .mode = OpenMode::kDirectHdf4Open,
      .read_subdatasets = true,
      .test_update_mode = false,
  });

  // 2. GR raster with 256-entry RGB palette + 2D SDS.
  seeds.push_back(OpenFileSeed{
      .file_bytes = BuildSeedBytes([](const char* path) {
        WriteStructuredHdf4File(path, StructuredHdf4Spec{
                                          .mode = ProductMode::kGenericSds,
                                          .rank = 2,
                                          .dim0 = 4,
                                          .dim1 = 4,
                                          .dim2 = 1,
                                          .num_sds = 1,
                                          .dfnt_type = DFNT_UINT8,
                                          .num_gr = 1,
                                          .gr_with_palette = true,
                                          .gr_interlace = MFGR_INTERLACE_PIXEL,
                                          .add_scale_offset = false,
                                          .add_fill_value = false,
                                          .open_multidim = false,
                                          .list_sds = true,
                                          .pixel_seed = 7,
                                      });
      }),
      .mode = OpenMode::kRasterAuto,
      .read_subdatasets = true,
      .test_update_mode = true,
  });

  // 3. Minimal HDF-EOS Swath seed with StructMetadata.0 + Swath Vgroups.
  seeds.push_back(OpenFileSeed{
      .file_bytes = BuildSeedBytes([](const char* path) {
        WriteStructuredHdf4File(path, StructuredHdf4Spec{
                                          .mode = ProductMode::kEosSwath,
                                          .rank = 2,
                                          .dim0 = 4,
                                          .dim1 = 4,
                                          .dim2 = 1,
                                          .num_sds = 1,
                                          .dfnt_type = DFNT_INT16,
                                          .num_gr = 0,
                                          .gr_with_palette = false,
                                          .gr_interlace = MFGR_INTERLACE_PIXEL,
                                          .add_scale_offset = false,
                                          .add_fill_value = false,
                                          .open_multidim = false,
                                          .list_sds = true,
                                          .pixel_seed = 3,
                                      });
      }),
      .mode = OpenMode::kMultiDim,
      .read_subdatasets = true,
      .test_update_mode = false,
  });

  // 4. GDAL-created HDF4Image seed (RANK=2 + georeferencing).
  seeds.push_back(OpenFileSeed{
      .file_bytes = BuildSeedBytes([](const char* path) {
        GDALDriver* driver =
            GetGDALDriverManager()->GetDriverByName(HDF4_IMAGE_DRIVER_NAME);
        if (driver == nullptr) {
          return;
        }
        const char* opts[] = {"RANK=2", nullptr};
        GDALDatasetUniquePtr ds(
            driver->Create(path, 4, 3, 1, GDT_Byte, const_cast<char**>(opts)));
        if (ds != nullptr) {
          const GDALGeoTransform gt(10.0, 0.5, 0.0, 20.0, 0.0, -0.5);
          ds->SetGeoTransform(gt);
        }
      }),
      .mode = OpenMode::kRasterListSds,
      .read_subdatasets = false,
      .test_update_mode = false,
  });

  // 5. Truncated HDF4 magic + ndds=1 header (avoids libhdf4 HTPstart
  // uninitialized ddhead->ddlist free on <10-byte or ndds<=0 headers).
  seeds.push_back(OpenFileSeed{
      .file_bytes = std::string(kTruncatedHdf4StubHeader),
      .mode = OpenMode::kDirectHdf4Open,
      .read_subdatasets = false,
      .test_update_mode = true,
  });

  std::vector<std::tuple<std::string, OpenMode, bool, bool>> tuple_seeds;
  tuple_seeds.reserve(seeds.size());
  for (OpenFileSeed& seed : seeds) {
    tuple_seeds.emplace_back(std::move(seed.file_bytes), seed.mode,
                             seed.read_subdatasets, seed.test_update_mode);
  }
  return tuple_seeds;
}

int16_t ReadBeI16(std::string_view bytes, size_t offset) {
  const uint16_t value =
      (static_cast<uint16_t>(static_cast<uint8_t>(bytes[offset])) << 8) |
      static_cast<uint16_t>(static_cast<uint8_t>(bytes[offset + 1]));
  return static_cast<int16_t>(value);
}

int32_t ReadBeI32(std::string_view bytes, size_t offset) {
  const uint32_t value =
      (static_cast<uint32_t>(static_cast<uint8_t>(bytes[offset])) << 24) |
      (static_cast<uint32_t>(static_cast<uint8_t>(bytes[offset + 1])) << 16) |
      (static_cast<uint32_t>(static_cast<uint8_t>(bytes[offset + 2])) << 8) |
      static_cast<uint32_t>(static_cast<uint8_t>(bytes[offset + 3]));
  return static_cast<int32_t>(value);
}

// TODO(schwehr): Remove once libhdf4 fixes HTPstart() in
// third_party/hdf4/hdf/src/hfiledd.c:
// 1. Line 152: file_rec->ddhead->ddlist is left uninitialized before HP_read()
//    and ndds <= 0 error jumps to HTPmemory_cleanup() (free of garbage ptr).
// 2. Line 250: dd_offset + dd_length signed-integer overflows int32 when
//    dd_length < 0 (e.g. both offset and length deeply negative).
// 3. Lines 259-270: nextoffset links are walked without a visited/cycle check,
//    causing infinite malloc loops (e.g. ndds=1, next=4, DFTAG_NULL).
bool TriggersHtpStartBug(std::string_view bytes) {
  if (!bytes.starts_with(kHdf4MagicHeader)) {
    return false;
  }
  std::vector<int32_t> visited_offsets;
  visited_offsets.reserve(kMaxDdBlocksToWalk);
  int32_t current_offset = 4;
  for (int block = 0; block < kMaxDdBlocksToWalk; ++block) {
    if (std::ranges::find(visited_offsets, current_offset) !=
        visited_offsets.end()) {
      return true;
    }
    visited_offsets.push_back(current_offset);

    const size_t offset = static_cast<size_t>(current_offset);
    if (offset > bytes.size() || bytes.size() - offset < 6) {
      return block == 0;
    }
    const int16_t ndds = ReadBeI16(bytes, offset);
    const int32_t next_offset = ReadBeI32(bytes, offset + 2);
    if (ndds <= 0) {
      return block == 0;
    }
    const size_t records_offset = offset + 6;
    const size_t dd_count = static_cast<size_t>(ndds);
    for (size_t i = 0; i < dd_count; ++i) {
      const size_t record_offset = records_offset + i * 12;
      if (record_offset > bytes.size() || bytes.size() - record_offset < 12) {
        return false;
      }
      const int64_t dd_offset = ReadBeI32(bytes, record_offset + 4);
      const int64_t dd_length = ReadBeI32(bytes, record_offset + 8);
      if (dd_length < 0) {
        const int64_t sum = dd_offset + dd_length;
        if (sum < std::numeric_limits<int32_t>::min() ||
            sum > std::numeric_limits<int32_t>::max()) {
          return true;
        }
      }
    }
    if (next_offset <= 0) {
      return false;
    }
    current_offset = next_offset;
  }
  return true;
}

// Mirrors HDF4Dataset::ReadGlobalAttributes() ODL attribute prefix list
// (third_party/gdal/frmts/hdf4/hdf4dataset.cpp:629-641; must stay in sync).
bool IsEosOdlAttributePrefix(std::string_view name) {
  static constexpr std::string_view kOdlPrefixes[] = {
      "coremetadata",        "archivemetadata.", "productmetadata.",
      "badpixelinformation", "product_summary",  "dem_specific",
      "bts_specific",        "etse_specific",    "dst_specific",
      "acv_specific",        "act_specific",     "etst_specific",
      "level_1_carryover",
  };
  for (std::string_view prefix : kOdlPrefixes) {
    if (absl::StartsWithIgnoreCase(name, prefix)) {
      return true;
    }
  }
  return false;
}

template <typename T>
double ReadScalarAsDouble(const uint8_t* ptr) {
  T val{};
  std::memcpy(&val, ptr, sizeof(T));
  return static_cast<double>(val);
}

// -----------------------------------------------------------------------------
// Unit tests for guards, seeds, and unopened defaults
// -----------------------------------------------------------------------------
TEST(Hdf4DatasetFuzzTest, UnopenedDatasetDefaultsAreEmpty) {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;
  TestableHDF4Dataset empty_ds;
  CslListPtr domains(empty_ds.GetMetadataDomainList());
  EXPECT_EQ(nullptr, empty_ds.GetMetadata(""));
  EXPECT_EQ(nullptr, empty_ds.GetMetadata("SUBDATASETS"));
  EXPECT_EQ(nullptr, empty_ds.GetRootGroup());
  EXPECT_EQ(H4ST_UNKNOWN, empty_ds.subdataset_type());
  EXPECT_EQ(nullptr, empty_ds.subdataset_type_name());
  EXPECT_EQ(nullptr, empty_ds.global_metadata());
}

TEST(Hdf4DatasetFuzzTest,
     TriggersHtpStartBugHandlesTruncatedOverflowCycleAndValid) {
  EXPECT_FALSE(TriggersHtpStartBug("not_hdf4"));
  EXPECT_TRUE(TriggersHtpStartBug(kHdf4MagicHeader));
  EXPECT_TRUE(TriggersHtpStartBug(
      std::string("\x0e\x03\x13\x01\x00\x00\x00\x00\x00\x00", 10)));
  // Negative int32 overflow in dd_offset + dd_length (both -0x40000001).
  EXPECT_TRUE(TriggersHtpStartBug(
      std::string("\x0e\x03\x13\x01"
                  "\x00\x01\x00\x00\x00\x00"
                  "\x00\x64\x00\x01\xbf\xff\xff\xff\xbf\xff\xff\xff",
                  22)));
  // DD-block nextoffset self-cycle at offset 4.
  EXPECT_TRUE(TriggersHtpStartBug(
      std::string("\x0e\x03\x13\x01"
                  "\x00\x01\x00\x00\x00\x04"
                  "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00",
                  22)));

  const auto seeds = BuildOpenFileSeeds();
  ASSERT_FALSE(seeds.empty());
  EXPECT_FALSE(TriggersHtpStartBug(std::get<0>(seeds.front())));
}

TEST(Hdf4DatasetFuzzTest, SeedFilesAreNonEmptyAndValid) {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;
  const auto seeds = BuildOpenFileSeeds();
  ASSERT_EQ(5U, seeds.size());
  for (size_t i = 0; i < seeds.size(); ++i) {
    const std::string& bytes = std::get<0>(seeds[i]);
    ASSERT_FALSE(bytes.empty()) << "Seed " << i << " failed to generate";
    EXPECT_FALSE(TriggersHtpStartBug(bytes)) << "Seed " << i;
    ScopedTempHdfFile temp_file;
    ASSERT_TRUE(temp_file.WriteBytes(bytes));
    GDALDatasetUniquePtr dataset(
        GDALDataset::Open(temp_file.path(), GDAL_OF_RASTER | GDAL_OF_READONLY,
                          kAllowedDrivers, nullptr, nullptr));
    if (i + 1 < seeds.size()) {
      EXPECT_NE(nullptr, dataset) << "Seed " << i;
    } else {
      EXPECT_EQ(nullptr, dataset) << "Seed " << i;
    }
    ResetHdf4ExternalDirState();
  }
}

// -----------------------------------------------------------------------------
// Fuzz Test 1: Static DFNT_* type conversion helpers in HDF4Dataset
// -----------------------------------------------------------------------------
void DataTypeHelpersMaintainConsistentContracts(
    int32_t dfnt_type, std::array<uint8_t, 8> raw_bytes) {
  WithQuietHandler quiet;
  const GDALDataType gdal_type = HDF4Dataset::GetDataType(dfnt_type);
  const char* type_name = HDF4Dataset::GetDataTypeName(dfnt_type);
  const int type_size = HDF4Dataset::GetDataTypeSize(dfnt_type);

  EXPECT_GE(static_cast<int>(gdal_type), static_cast<int>(GDT_Unknown));
  EXPECT_LT(static_cast<int>(gdal_type), static_cast<int>(GDT_TypeCount));
  ASSERT_NE(nullptr, type_name);
  EXPECT_GE(type_size, 0);
  if (gdal_type != GDT_Unknown) {
    EXPECT_EQ(GDALGetDataTypeSizeBytes(gdal_type), type_size);
  }

  alignas(double) std::array<uint8_t, 8> aligned = raw_bytes;
  const double value = HDF4Dataset::AnyTypeToDouble(dfnt_type, aligned.data());
  if (dfnt_type == DFNT_CHAR8 || dfnt_type == DFNT_UCHAR8 ||
      gdal_type == GDT_Unknown) {
    EXPECT_DOUBLE_EQ(0.0, value);
    return;
  }

  double expected = 0.0;
  switch (dfnt_type) {
    case DFNT_INT8:
      expected = ReadScalarAsDouble<signed char>(aligned.data());
      break;
    case DFNT_UINT8:
      expected = ReadScalarAsDouble<uint8_t>(aligned.data());
      break;
    case DFNT_INT16:
      expected = ReadScalarAsDouble<int16_t>(aligned.data());
      break;
    case DFNT_UINT16:
      expected = ReadScalarAsDouble<uint16_t>(aligned.data());
      break;
    case DFNT_INT32:
      expected = ReadScalarAsDouble<int32_t>(aligned.data());
      break;
    case DFNT_UINT32:
      expected = ReadScalarAsDouble<uint32_t>(aligned.data());
      break;
    case DFNT_INT64:
      expected = ReadScalarAsDouble<int64_t>(aligned.data());
      break;
    case DFNT_UINT64:
      expected = ReadScalarAsDouble<uint64_t>(aligned.data());
      break;
    case DFNT_FLOAT32:
      expected = ReadScalarAsDouble<float>(aligned.data());
      break;
    case DFNT_FLOAT64:
      expected = ReadScalarAsDouble<double>(aligned.data());
      break;
    default:
      return;
  }
  if (std::isnan(expected)) {
    EXPECT_TRUE(std::isnan(value));
  } else {
    EXPECT_DOUBLE_EQ(expected, value);
  }
}

FUZZ_TEST(Hdf4DatasetFuzzTest, DataTypeHelpersMaintainConsistentContracts)
    .WithDomains(fuzztest::OneOf(fuzztest::Arbitrary<int32_t>(),
                                 fuzztest::ElementOf(kAllKnownDfntTypes)),
                 fuzztest::Arbitrary<std::array<uint8_t, 8>>());

// -----------------------------------------------------------------------------
// Fuzz Test 2: SPrintArray free function from hdf4dataset.h
// -----------------------------------------------------------------------------
size_t SPrintArrayElementBytes(GDALDataType dtype) {
  switch (dtype) {
    case GDT_Byte:
    case GDT_Int8:
      return 1;
    case GDT_UInt16:
    case GDT_Int16:
      return sizeof(GInt16);
    case GDT_UInt32:
    case GDT_Int32:
    case GDT_Float32:
      return 4;
    case GDT_Float64:
      return sizeof(double);
    default:
      // SPrintArray's default branch falls through to case GDT_Int16 and reads
      // GInt16 elements (hdf4dataset.cpp:134-140).
      return sizeof(GInt16);
  }
}

// `delimiter` stays `const std::string&` because `SPrintArray()` requires a
// NUL-terminated `const char*`.
void SPrintArrayFormatsAlignedValuesWithoutCrashing(
    GDALDataType dtype, int num_values, const std::vector<uint8_t>& raw_bytes,
    const std::string& delimiter) {
  WithQuietHandler quiet;
  const size_t elem_bytes = SPrintArrayElementBytes(dtype);
  const size_t required_bytes =
      std::max<size_t>(1, static_cast<size_t>(num_values)) * elem_bytes;

  // Allocate exact required bytes (with no trailing slack) so ASan catches any
  // over-read inside SPrintArray().
  std::vector<uint8_t> aligned_buffer(required_bytes, 0);
  if (!raw_bytes.empty()) {
    std::memcpy(aligned_buffer.data(), raw_bytes.data(),
                std::min(raw_bytes.size(), required_bytes));
  }

  CplCharPtr formatted(
      SPrintArray(dtype, aligned_buffer.data(), num_values, delimiter.c_str()));
  ASSERT_NE(nullptr, formatted);
  if (num_values == 0) {
    EXPECT_STREQ("", formatted.get());
  } else {
    EXPECT_STRNE("", formatted.get());
  }
}

FUZZ_TEST(Hdf4DatasetFuzzTest, SPrintArrayFormatsAlignedValuesWithoutCrashing)
    .WithDomains(fuzztest::ElementOf<GDALDataType>(
                     {GDT_Unknown, GDT_Byte, GDT_UInt16, GDT_Int16, GDT_UInt32,
                      GDT_Int32, GDT_Float32, GDT_Float64, GDT_CInt16,
                      GDT_CInt32, GDT_CFloat32, GDT_CFloat64, GDT_UInt64,
                      GDT_Int64, GDT_Int8, GDT_Float16, GDT_CFloat16}),
                 fuzztest::InRange(0, 32),
                 fuzztest::Arbitrary<std::vector<uint8_t>>().WithMaxSize(512),
                 fuzztest::Arbitrary<std::string>().WithMaxSize(8));

// -----------------------------------------------------------------------------
// Fuzz Test 3: TranslateHDF4Attributes, TranslateHDF4EOSAttributes (+ private
// ODL tokenizers), ReadGlobalAttributes (protected), ctor/dtor, GetMetadata*
// -----------------------------------------------------------------------------
struct GlobalAttrEntry {
  std::string name;
  int32_t dfnt_type;
  std::vector<uint8_t> payload;
};

void AttributeTranslatorsAndReadGlobalAttributesHandleArbitraryMetadata(
    const std::vector<GlobalAttrEntry>& attrs) {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;

  ScopedTempHdfFile temp_file;
  const int32_t create_id = SDstart(temp_file.path(), DFACC_CREATE);
  if (create_id == FAIL) {
    return;
  }

  for (const GlobalAttrEntry& entry : attrs) {
    // TODO(schwehr): Remove once HDF4Dataset::ReadGlobalAttributes() validates
    // DFNT_CHAR8/UCHAR8 before calling TranslateHDF4EOSAttributes()
    // (third_party/gdal/frmts/hdf4/hdf4dataset.cpp:629-644), which otherwise
    // allocates nValues + 1 bytes while SDreadattr() writes nValues * elem_size
    // bytes (heap-buffer-overflow).
    const int32_t attr_type =
        IsEosOdlAttributePrefix(entry.name) ? DFNT_CHAR8 : entry.dfnt_type;
    const int32_t elem_size =
        std::max(1, HDF4Dataset::GetDataTypeSize(attr_type));
    const int32_t count = std::max<int32_t>(
        1, static_cast<int32_t>(entry.payload.size()) / elem_size);
    const size_t byte_len =
        static_cast<size_t>(count) * static_cast<size_t>(elem_size);
    std::vector<uint8_t> aligned_buffer(byte_len, 0);
    std::memcpy(aligned_buffer.data(), entry.payload.data(),
                std::min(aligned_buffer.size(), entry.payload.size()));
    SDsetattr(create_id, entry.name.c_str(), attr_type, count,
              aligned_buffer.data());
  }
  SDend(create_id);

  int32_t sd_id = SDstart(temp_file.path(), DFACC_READ);
  if (sd_id == FAIL) {
    return;
  }
  absl::Cleanup close_sd = [&sd_id]() {
    if (sd_id != FAIL) {
      SDend(sd_id);
    }
  };

  int32_t n_datasets = 0;
  int32_t n_global_attrs = 0;
  if (SDfileinfo(sd_id, &n_datasets, &n_global_attrs) != 0) {
    return;
  }

  char** translated_attrs = nullptr;
  char** translated_eos_attrs = nullptr;
  absl::Cleanup destroy_lists = [&]() {
    CSLDestroy(translated_attrs);
    CSLDestroy(translated_eos_attrs);
  };

  for (int32_t i = 0; i < n_global_attrs; ++i) {
    std::array<char, H4_MAX_NC_NAME + 1> attr_name{};
    int32_t data_type = 0;
    int32_t n_values = 0;
    if (SDattrinfo(sd_id, i, attr_name.data(), &data_type, &n_values) != 0) {
      continue;
    }
    translated_attrs = HDF4Dataset::TranslateHDF4Attributes(
        sd_id, i, attr_name.data(), data_type, n_values, translated_attrs);
    if (data_type == DFNT_CHAR8 && n_values > 0) {
      translated_eos_attrs = HDF4Dataset::TranslateHDF4EOSAttributes(
          sd_id, i, n_values, translated_eos_attrs);
    }
  }

  TestableHDF4Dataset dataset;
  dataset.AdoptSdHandle(sd_id);
  sd_id = FAIL;  // Owned by TestableHDF4Dataset destructor.

  EXPECT_EQ(CE_None, dataset.CallReadGlobalAttributes(dataset.sd_handle()));
  CslListPtr domains(dataset.GetMetadataDomainList());
  dataset.GetMetadata("");
  dataset.GetMetadata("SUBDATASETS");
  dataset.GetMetadata(nullptr);
  EXPECT_EQ(nullptr, dataset.GetRootGroup());
}

auto GlobalAttrEntryDomain() {
  return fuzztest::StructOf<GlobalAttrEntry>(
      fuzztest::OneOf(
          fuzztest::PrintableAsciiString().WithMinSize(1).WithMaxSize(48),
          fuzztest::ElementOf<std::string>(
              {"coremetadata.0", "archivemetadata.0", "productmetadata.0",
               "StructMetadata.0", "badpixelinformation", "product_summary",
               "dem_specific", "bts_specific", "etse_specific", "dst_specific",
               "acv_specific", "act_specific", "etst_specific",
               "level_1_carryover", "Title", "mapProjectionSystem", "Units"})),
      fuzztest::ElementOf<int32_t>({DFNT_CHAR8, DFNT_UCHAR8, DFNT_INT8,
                                    DFNT_UINT8, DFNT_INT16, DFNT_UINT16,
                                    DFNT_INT32, DFNT_UINT32, DFNT_INT64,
                                    DFNT_UINT64, DFNT_FLOAT32, DFNT_FLOAT64}),
      fuzztest::Arbitrary<std::vector<uint8_t>>().WithMinSize(1).WithMaxSize(
          4096));
}

std::vector<std::tuple<std::vector<GlobalAttrEntry>>> AttributeFuzzSeeds() {
  auto to_bytes = [](std::string_view text) {
    return std::vector<uint8_t>(text.begin(), text.end());
  };
  constexpr auto kFloatOneLe = std::bit_cast<std::array<uint8_t, 8>>(1.0);
  return {{{
      GlobalAttrEntry{
          .name = "coremetadata.0",
          .dfnt_type = DFNT_CHAR8,
          .payload = to_bytes("GROUP = INVENTORYMETADATA\n"
                              "  GROUPTYPE = MASTERGROUP\n"
                              "  OBJECT = SHORTNAME\n"
                              "    NUM_VAL = 1\n"
                              "    VALUE = \"MOD021KM\"\n"
                              "  END_OBJECT = SHORTNAME\n"
                              "  OBJECT = PRODUCTIONDATETIME\n"
                              "    VALUE = (\"2026-01-01\", \"2026-01-02\")\n"
                              "  END_OBJECT = PRODUCTIONDATETIME\n"
                              "END_GROUP = INVENTORYMETADATA\n"
                              "END\n"),
      },
      GlobalAttrEntry{
          .name = "archivemetadata.0",
          .dfnt_type = DFNT_CHAR8,
          .payload = to_bytes("GROUP=ARCHIVEDMETADATA\n"
                              "  OBJECT=DESCRREVISION\n"
                              "    VALUE=\"6.1\"\n"
                              "  END_OBJECT=DESCRREVISION\n"
                              "END_GROUP=ARCHIVEDMETADATA\n"
                              "END\n"),
      },
      GlobalAttrEntry{
          .name = "StructMetadata.0",
          .dfnt_type = DFNT_CHAR8,
          .payload = to_bytes("GROUP=SwathStructure\nEND\n"),
      },
      GlobalAttrEntry{
          .name = "Title",
          .dfnt_type = DFNT_CHAR8,
          .payload = to_bytes("SeaWiFS Level-3 Standard Mapped Image"),
      },
      GlobalAttrEntry{
          .name = "scale_factor",
          .dfnt_type = DFNT_FLOAT64,
          .payload =
              std::vector<uint8_t>(kFloatOneLe.begin(), kFloatOneLe.end()),
      },
  }}};
}

FUZZ_TEST(Hdf4DatasetFuzzTest,
          AttributeTranslatorsAndReadGlobalAttributesHandleArbitraryMetadata)
    .WithDomains(fuzztest::VectorOf(GlobalAttrEntryDomain())
                     .WithMinSize(1)
                     .WithMaxSize(12))
    .WithSeeds(AttributeFuzzSeeds);

// -----------------------------------------------------------------------------
// Fuzz Test 4a: SubdatasetInfo parsing on arbitrary strings
// -----------------------------------------------------------------------------
// `raw_descriptor` stays `const std::string&` because `GetSubdatasetInfo()`
// requires a NUL-terminated `const char*`.
void DriverCoreGetSubdatasetInfoParsesArbitraryStrings(
    const std::string& raw_descriptor) {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;

  GDALDriver* hdf4_driver =
      GetGDALDriverManager()->GetDriverByName(HDF4_DRIVER_NAME);
  ASSERT_NE(nullptr, hdf4_driver);
  ASSERT_NE(nullptr, hdf4_driver->pfnGetSubdatasetInfoFunc);

  GDALSubdatasetInfo* driver_info =
      hdf4_driver->pfnGetSubdatasetInfoFunc(raw_descriptor.c_str());
  GDALSubdatasetInfo* global_info =
      GDALGetSubdatasetInfo(raw_descriptor.c_str());
  absl::Cleanup destroy_info = [&]() {
    if (driver_info != nullptr) {
      GDALDestroySubdatasetInfo(driver_info);
    }
    if (global_info != nullptr) {
      GDALDestroySubdatasetInfo(global_info);
    }
  };

  if (driver_info == nullptr) {
    EXPECT_EQ(nullptr, global_info);
  } else {
    ASSERT_NE(nullptr, global_info);
    EXPECT_EQ(driver_info->GetPathComponent(), global_info->GetPathComponent());
    EXPECT_EQ(driver_info->GetSubdatasetComponent(),
              global_info->GetSubdatasetComponent());
  }
}

FUZZ_TEST(Hdf4DatasetFuzzTest,
          DriverCoreGetSubdatasetInfoParsesArbitraryStrings)
    .WithDomains(fuzztest::Arbitrary<std::string>().WithMaxSize(256))
    .WithSeeds({{"HDF4_EOS:EOS_SWATH:\"/tmp/a.hdf\":Swath1:Radiance"},
                {"HDF4_SDS:SEAWIFS_L1A:\"file.hdf\":0"},
                {"HDF4_GR:UNKNOWN:\"file.hdf\":0"},
                {"HDF4_EOS:EOS_GRID:foo.hdf:Grid1:Field1"},
                {"HDF4_SDS:UNKNOWN:\"C:\\dir\\a.hdf\":0"},
                {"not_an_hdf4_subdataset:foo.hdf:0"}});

// -----------------------------------------------------------------------------
// Fuzz Test 4b: hdf4drivercore Identify and prefixed Subdataset Open
// -----------------------------------------------------------------------------
void DriverCoreIdentifyAndSubdatasetOpenHandleArbitraryFiles(
    std::string_view header_bytes, std::string_view prefix,
    int subdataset_index) {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;

  ScopedTempHdfFile temp_file;
  if (!temp_file.WriteBytes(header_bytes)) {
    return;
  }

  {
    GDALOpenInfo open_info(temp_file.path(), GA_ReadOnly);
    const int expected_identify =
        header_bytes.starts_with(kHdf4MagicHeader) ? TRUE : FALSE;
    EXPECT_EQ(expected_identify, HDF4DatasetIdentify(&open_info));
    EXPECT_EQ(FALSE, HDF4ImageDatasetIdentify(&open_info));
  }

  const std::string four_part =
      absl::StrCat(prefix, "\"", temp_file.path(), "\":", subdataset_index);
  if (GDALSubdatasetInfo* info = GDALGetSubdatasetInfo(four_part.c_str())) {
    EXPECT_NE("HDF4_GR:UNKNOWN:", prefix);
    EXPECT_TRUE(absl::StrContains(info->GetPathComponent(), temp_file.path()))
        << info->GetPathComponent();
    GDALDestroySubdatasetInfo(info);
  } else {
    EXPECT_EQ("HDF4_GR:UNKNOWN:", prefix);
  }

  GDALOpenInfo sub_info(four_part.c_str(), GA_ReadOnly);
  EXPECT_EQ(FALSE, HDF4DatasetIdentify(&sub_info));
  EXPECT_EQ(TRUE, HDF4ImageDatasetIdentify(&sub_info));

  // TODO(schwehr): Remove `prefix != "HDF4_SDS:SEAWIFS_L3:"` once
  // HDF4ImageDataset::Open() checks CSLFetchNameValue() results for nullptr
  // (third_party/gdal/frmts/hdf4/hdf4imagedataset.cpp:3624-3646).
  if (!TriggersHtpStartBug(header_bytes) && prefix != "HDF4_SDS:SEAWIFS_L3:") {
    // TODO(schwehr): HDF4ImageDataset::Open() leaks papszSubdatasetName on
    // 4-part HDF4_EOS descriptors when papszSubdatasetName[4] == nullptr
    // (third_party/gdal/frmts/hdf4/hdf4imagedataset.cpp:2775). Keep 4-part
    // coverage in Identify()/GetSubdatasetInfo() above and pass 5-part EOS
    // syntax to GDALDataset::Open().
    const std::string open_desc =
        prefix.starts_with("HDF4_EOS:")
            ? absl::StrCat(prefix, "\"", temp_file.path(), "\":Sub",
                           subdataset_index, ":Field0")
            : four_part;
    GDALDatasetUniquePtr dataset(
        GDALDataset::Open(open_desc.c_str(), GDAL_OF_RASTER | GDAL_OF_READONLY,
                          kAllowedDrivers, nullptr, nullptr));
    ResetHdf4ExternalDirState();
  }
}

auto BuildDriverCoreOpenSeeds() {
  const auto file_seeds = BuildOpenFileSeeds();
  std::vector<std::tuple<std::string, std::string_view, int>> seeds;
  for (size_t i = 0; i < file_seeds.size(); ++i) {
    seeds.emplace_back(std::get<0>(file_seeds[i]),
                       kSubdatasetPrefixes[i % kSubdatasetPrefixes.size()],
                       static_cast<int>(i % 4));
  }
  return seeds;
}

FUZZ_TEST(Hdf4DatasetFuzzTest,
          DriverCoreIdentifyAndSubdatasetOpenHandleArbitraryFiles)
    .WithDomains(fuzztest::Arbitrary<std::string>().WithMaxSize(65536),
                 fuzztest::ElementOf(kSubdatasetPrefixes),
                 fuzztest::InRange(0, 3))
    .WithSeeds(BuildDriverCoreOpenSeeds);

// -----------------------------------------------------------------------------
// Fuzz Test 5: HDF4Dataset::Open and OpenMultiDim on arbitrary byte streams
// -----------------------------------------------------------------------------
void OpenArbitraryFileBytesHandlesMalformedInputs(std::string_view file_bytes,
                                                  OpenMode open_mode,
                                                  bool read_subdatasets,
                                                  bool test_update_mode) {
  if (TriggersHtpStartBug(file_bytes)) {
    return;
  }
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;

  ScopedTempHdfFile temp_file;
  if (!temp_file.WriteBytes(file_bytes)) {
    return;
  }

  // Exercise update mode after read-only checks below so a writable open cannot
  // alter the bytes observed by the read-only paths.
  if (open_mode == OpenMode::kDirectHdf4Open) {
    GDALOpenInfo open_info(temp_file.path(), GA_ReadOnly);
    HDF4DatasetIdentify(&open_info);
    GDALDatasetUniquePtr dataset(HDF4Dataset::Open(&open_info));
    ExerciseOpenedDataset(dataset.get(), read_subdatasets);
  } else {
    const char* open_opts[] = {
        open_mode == OpenMode::kRasterListSds ? "LIST_SDS=YES" : "LIST_SDS=NO",
        nullptr};
    const char** opts_ptr =
        open_mode == OpenMode::kRasterAuto ? nullptr : open_opts;
    const unsigned int flags =
        GDAL_OF_READONLY |
        (open_mode == OpenMode::kMultiDim ? GDAL_OF_MULTIDIM_RASTER
                                          : GDAL_OF_RASTER);
    GDALDatasetUniquePtr dataset(GDALDataset::Open(
        temp_file.path(), flags, kAllowedDrivers, opts_ptr, nullptr));
    ExerciseOpenedDataset(dataset.get(), read_subdatasets);
  }

  if (test_update_mode) {
    GDALOpenInfo update_info(temp_file.path(), GA_Update);
    GDALDatasetUniquePtr update_dataset(HDF4Dataset::Open(&update_info));
    // Single-subdataset files delegate to HDF4Image (which supports GA_Update),
    // whereas container HDF4Dataset instances reject GA_Update and return null.
    if (update_dataset != nullptr && update_dataset->GetDriver() != nullptr) {
      EXPECT_STREQ(HDF4_IMAGE_DRIVER_NAME, update_dataset->GetDriverName());
    }
    ResetHdf4ExternalDirState();
  }
}

FUZZ_TEST(Hdf4DatasetFuzzTest, OpenArbitraryFileBytesHandlesMalformedInputs)
    .WithDomains(
        fuzztest::Arbitrary<std::string>().WithMaxSize(65536),
        fuzztest::ElementOf({OpenMode::kDirectHdf4Open, OpenMode::kRasterAuto,
                             OpenMode::kRasterListSds, OpenMode::kMultiDim}),
        fuzztest::Arbitrary<bool>(), fuzztest::Arbitrary<bool>())
    .WithSeeds(BuildOpenFileSeeds);

// -----------------------------------------------------------------------------
// Fuzz Test 6: Structure-aware valid HDF4 / GR / Product / HDF-EOS fuzzing
// -----------------------------------------------------------------------------
void OpenStructuredHdf4DatasetVerifiesProductsAndPixels(
    const StructuredHdf4Spec& spec) {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;

  ScopedTempHdfFile temp_file;
  ASSERT_TRUE(WriteStructuredHdf4File(temp_file.path(), spec));

  const char* open_opts[] = {spec.list_sds ? "LIST_SDS=YES" : "LIST_SDS=NO",
                             nullptr};
  const unsigned int flags =
      GDAL_OF_READONLY |
      (spec.open_multidim ? GDAL_OF_MULTIDIM_RASTER : GDAL_OF_RASTER);
  GDALDatasetUniquePtr dataset(GDALDataset::Open(
      temp_file.path(), flags, kAllowedDrivers, open_opts, nullptr));

  const bool is_eos = IsEosMode(spec.mode);
  const int listed_sds = ExpectedListedSdsCount(spec);
  if (!is_eos && spec.num_sds == 0 && spec.num_gr == 0) {
    ExerciseOpenedDataset(dataset.get(), /*read_subdatasets=*/true);
    return;
  }

  ASSERT_NE(nullptr, dataset);
  if (spec.open_multidim) {
    EXPECT_NE(nullptr, dataset->GetRootGroup());
  } else {
    const int eos_subdatasets = is_eos ? 1 : 0;
    const int eos_underlying_sds =
        (spec.mode == ProductMode::kEosSwath) ? 3 : (is_eos ? 1 : 0);
    const int sds_subdatasets =
        is_eos ? (spec.list_sds ? eos_underlying_sds : 0) : listed_sds;
    const int gr_subdatasets = is_eos ? 0 : spec.num_gr;
    const int expected_subdatasets =
        eos_subdatasets + sds_subdatasets + gr_subdatasets;
    if (expected_subdatasets != 1) {
      EXPECT_STREQ(HDF4_DRIVER_NAME, dataset->GetDriverName());
      if (expected_subdatasets >= 2) {
        char** subdatasets = dataset->GetMetadata("SUBDATASETS");
        ASSERT_NE(nullptr, subdatasets);
        EXPECT_EQ(2 * expected_subdatasets, CSLCount(subdatasets));
        const char* first_name =
            CSLFetchNameValue(subdatasets, "SUBDATASET_1_NAME");
        ASSERT_NE(nullptr, first_name);
        if (is_eos || listed_sds > 0) {
          EXPECT_TRUE(std::string_view(first_name)
                          .starts_with(ProductSubdatasetPrefix(spec.mode)))
              << first_name;
        }
      }
    } else {
      EXPECT_STREQ(HDF4_IMAGE_DRIVER_NAME, dataset->GetDriverName());
      EXPECT_GT(dataset->GetRasterCount(), 0);
      if (spec.mode == ProductMode::kGenericSds && listed_sds == 1 &&
          spec.num_gr == 0 && spec.dfnt_type == DFNT_UINT8 &&
          !spec.add_scale_offset && !spec.add_fill_value) {
        double first_pixel = -1.0;
        ASSERT_EQ(CE_None, dataset->GetRasterBand(1)->RasterIO(
                               GF_Read, 0, 0, 1, 1, &first_pixel, 1, 1,
                               GDT_Float64, 0, 0, nullptr));
        EXPECT_DOUBLE_EQ(static_cast<double>(spec.pixel_seed), first_pixel);
        ResetHdf4ExternalDirState();
      }
    }
  }
  ExerciseOpenedDataset(dataset.get(), /*read_subdatasets=*/true);
}

auto StructuredHdf4SpecDomain() {
  return fuzztest::StructOf<StructuredHdf4Spec>(
      fuzztest::ElementOf({ProductMode::kGenericSds, ProductMode::kSeaWifsL1A,
                           ProductMode::kSeaWifsL2, ProductMode::kSeaWifsL3,
                           ProductMode::kHyperionL1, ProductMode::kEosSwath,
                           ProductMode::kEosGridGeo,
                           ProductMode::kEosGridUtm}),  // mode
      fuzztest::InRange(1, 3),                          // rank
      fuzztest::InRange(2, 6),                          // dim0
      fuzztest::InRange(2, 6),                          // dim1
      fuzztest::InRange(1, 3),                          // dim2
      fuzztest::InRange(0, 2),                          // num_sds
      fuzztest::ElementOf<int32_t>({DFNT_INT8, DFNT_UINT8, DFNT_INT16,
                                    DFNT_UINT16, DFNT_INT32, DFNT_UINT32,
                                    DFNT_FLOAT32, DFNT_FLOAT64}),  // dfnt_type
      fuzztest::InRange(0, 2),                                     // num_gr
      fuzztest::Arbitrary<bool>(),  // gr_with_palette
      fuzztest::ElementOf<int32_t>({MFGR_INTERLACE_PIXEL, MFGR_INTERLACE_LINE,
                                    MFGR_INTERLACE_COMPONENT}),  // gr_interlace
      fuzztest::Arbitrary<bool>(),      // add_scale_offset
      fuzztest::Arbitrary<bool>(),      // add_fill_value
      fuzztest::Arbitrary<bool>(),      // open_multidim
      fuzztest::Arbitrary<bool>(),      // list_sds
      fuzztest::Arbitrary<uint8_t>());  // pixel_seed
}

FUZZ_TEST(Hdf4DatasetFuzzTest,
          OpenStructuredHdf4DatasetVerifiesProductsAndPixels)
    .WithDomains(StructuredHdf4SpecDomain());

// -----------------------------------------------------------------------------
// Fuzz Test 7: HDF4ImageDataset Create -> Write -> Reopen round-trip oracle
// -----------------------------------------------------------------------------
enum class SrsKind {
  kNone,
  kWgs84,
  kUtm16N,
};

struct CreateRoundTripSpec {
  int width;
  int height;
  int bands;
  GDALDataType data_type;
  bool force_rank_2;
  SrsKind srs_kind;
  double nodata;
  uint8_t pixel_seed;
};

double ExpectedPixel(uint8_t pixel_seed, int band_num, size_t index) {
  return static_cast<double>((pixel_seed + band_num + index) % 100);
}

void VerifyBandPixels(GDALRasterBand* band, int width, int height, int band_num,
                      uint8_t pixel_seed, GDALDataType expected_dtype,
                      bool is_supported) {
  ASSERT_NE(nullptr, band);
  EXPECT_EQ(is_supported ? expected_dtype : GDT_Byte,
            band->GetRasterDataType());
  std::vector<double> row_buffer(static_cast<size_t>(width), -1.0);
  for (int row = 0; row < height; ++row) {
    ASSERT_EQ(CE_None,
              band->RasterIO(GF_Read, 0, row, width, 1, row_buffer.data(),
                             width, 1, GDT_Float64, 0, 0, nullptr));
    ResetHdf4ExternalDirState();
    if (is_supported) {
      for (int col = 0; col < width; ++col) {
        const size_t index =
            static_cast<size_t>(row) * static_cast<size_t>(width) + col;
        EXPECT_DOUBLE_EQ(ExpectedPixel(pixel_seed, band_num, index),
                         row_buffer[col]);
      }
    }
  }
}

void CreateAndReopenRoundTripsPixelsAndMetadata(
    const CreateRoundTripSpec& spec) {
  EnsureHdf4DriversRegistered();
  WithQuietHandler quiet;

  GDALDriver* image_driver =
      GetGDALDriverManager()->GetDriverByName(HDF4_IMAGE_DRIVER_NAME);
  ASSERT_NE(nullptr, image_driver);
  const bool is_supported =
      std::ranges::find(kSupportedWriteDataTypes, spec.data_type) !=
      kSupportedWriteDataTypes.end();

  ScopedTempHdfFile temp_file;
  const char* create_opts[] = {spec.force_rank_2 ? "RANK=2" : nullptr, nullptr};

  {
    GDALDatasetUniquePtr created(image_driver->Create(
        temp_file.path(), spec.width, spec.height, spec.bands, spec.data_type,
        const_cast<char**>(create_opts)));
    if (created == nullptr) {
      EXPECT_FALSE(is_supported);
      return;
    }

    const GDALGeoTransform gt(
        kExpectedGeoTransform[0], kExpectedGeoTransform[1],
        kExpectedGeoTransform[2], kExpectedGeoTransform[3],
        kExpectedGeoTransform[4], kExpectedGeoTransform[5]);
    ASSERT_EQ(CE_None, created->SetGeoTransform(gt));

    if (spec.srs_kind != SrsKind::kNone) {
      OGRSpatialReference srs;
      if (spec.srs_kind == SrsKind::kUtm16N) {
        ASSERT_EQ(OGRERR_NONE, srs.SetUTM(16, TRUE));
      }
      ASSERT_EQ(OGRERR_NONE, srs.SetWellKnownGeogCS("WGS84"));
      ASSERT_EQ(CE_None, created->SetSpatialRef(&srs));
    }

    ASSERT_EQ(CE_None, created->SetMetadataItem("FUZZ_KEY", "FUZZ_VAL"));

    const size_t num_pixels = static_cast<size_t>(spec.width) * spec.height;
    for (int b = 1; b <= spec.bands; ++b) {
      GDALRasterBand* band = created->GetRasterBand(b);
      ASSERT_NE(nullptr, band);
      band->SetDescription(absl::StrCat("Band", b).c_str());
      ASSERT_EQ(CE_None, band->SetNoDataValue(spec.nodata));

      std::vector<double> values(num_pixels);
      for (size_t i = 0; i < num_pixels; ++i) {
        values[i] = ExpectedPixel(spec.pixel_seed, b, i);
      }
      ASSERT_EQ(CE_None, band->RasterIO(GF_Write, 0, 0, spec.width, spec.height,
                                        values.data(), spec.width, spec.height,
                                        GDT_Float64, 0, 0, nullptr));
    }
    created->FlushCache();
  }

  // Reopen via HDF4Dataset::Open directly (raster path).
  {
    GDALOpenInfo open_info(temp_file.path(), GA_ReadOnly);
    EXPECT_EQ(TRUE, HDF4DatasetIdentify(&open_info));
    GDALDatasetUniquePtr reopened(HDF4Dataset::Open(&open_info));
    ASSERT_NE(nullptr, reopened);

    if (spec.force_rank_2 && spec.bands > 1) {
      // Multi-band RANK=2 files contain one 2D SDS subdataset per band.
      EXPECT_EQ(0, reopened->GetRasterCount());
      char** subdatasets = reopened->GetMetadata("SUBDATASETS");
      ASSERT_NE(nullptr, subdatasets);
      for (int b = 1; b <= spec.bands; ++b) {
        const char* sub_name = CSLFetchNameValue(
            subdatasets, absl::StrCat("SUBDATASET_", b, "_NAME").c_str());
        ASSERT_NE(nullptr, sub_name);
        GDALDatasetUniquePtr sub_dataset(
            GDALDataset::Open(sub_name, GDAL_OF_RASTER | GDAL_OF_READONLY,
                              kAllowedDrivers, nullptr, nullptr));
        ASSERT_NE(nullptr, sub_dataset);
        EXPECT_EQ(spec.width, sub_dataset->GetRasterXSize());
        EXPECT_EQ(spec.height, sub_dataset->GetRasterYSize());
        EXPECT_EQ(1, sub_dataset->GetRasterCount());
        ASSERT_NO_FATAL_FAILURE(VerifyBandPixels(
            sub_dataset->GetRasterBand(1), spec.width, spec.height, b,
            spec.pixel_seed, spec.data_type, is_supported));
      }
    } else if (spec.bands > 1 &&
               (spec.width <= spec.bands || spec.height <= spec.bands)) {
      // GDAL's HDF4 axis-inference heuristic guesses the smallest dimension as
      // the band axis when spatial dimensions are <= band count; verify total
      // element count and safe reading.
      EXPECT_EQ(spec.width * spec.height * spec.bands,
                reopened->GetRasterXSize() * reopened->GetRasterYSize() *
                    reopened->GetRasterCount());
      ExerciseOpenedDataset(reopened.get(), /*read_subdatasets=*/false);
    } else {
      EXPECT_EQ(spec.width, reopened->GetRasterXSize());
      EXPECT_EQ(spec.height, reopened->GetRasterYSize());
      EXPECT_EQ(spec.bands, reopened->GetRasterCount());
      EXPECT_STREQ("FUZZ_VAL", reopened->GetMetadataItem("FUZZ_KEY"));

      GDALGeoTransform actual_gt;
      ASSERT_EQ(CE_None, reopened->GetGeoTransform(actual_gt));
      for (int i = 0; i < 6; ++i) {
        EXPECT_DOUBLE_EQ(kExpectedGeoTransform[i], actual_gt[i]);
      }
      if (spec.srs_kind != SrsKind::kNone) {
        OGRSpatialReference expected_srs;
        if (spec.srs_kind == SrsKind::kUtm16N) {
          ASSERT_EQ(OGRERR_NONE, expected_srs.SetUTM(16, TRUE));
        }
        ASSERT_EQ(OGRERR_NONE, expected_srs.SetWellKnownGeogCS("WGS84"));
        ASSERT_NE(nullptr, reopened->GetSpatialRef());
      } else {
        EXPECT_EQ(nullptr, reopened->GetSpatialRef());
      }

      for (int b = 1; b <= spec.bands; ++b) {
        GDALRasterBand* band = reopened->GetRasterBand(b);
        ASSERT_NE(nullptr, band);
        EXPECT_STREQ(absl::StrCat("Band", b).c_str(), band->GetDescription());
        int has_nodata = FALSE;
        EXPECT_DOUBLE_EQ(spec.nodata, band->GetNoDataValue(&has_nodata));
        EXPECT_EQ(TRUE, has_nodata);
        ASSERT_NO_FATAL_FAILURE(VerifyBandPixels(band, spec.width, spec.height,
                                                 b, spec.pixel_seed,
                                                 spec.data_type, is_supported));
      }
    }
  }

  // Reopen in multidim mode (OpenMultiDim + GetRootGroup).
  {
    GDALDatasetUniquePtr multidim_dataset(GDALDataset::Open(
        temp_file.path(), GDAL_OF_MULTIDIM_RASTER | GDAL_OF_READONLY,
        kAllowedDrivers, nullptr, nullptr));
    ASSERT_NE(nullptr, multidim_dataset);
    const std::shared_ptr<GDALGroup> root = multidim_dataset->GetRootGroup();
    ASSERT_NE(nullptr, root);
    EXPECT_FALSE(root->GetMDArrayNames().empty());
    ExerciseGroup(root, 0);
    ResetHdf4ExternalDirState();
  }
}

auto CreateRoundTripSpecDomain() {
  // TODO(schwehr): Add GDT_Int64 and GDT_UInt64 once libhdf4 SDcreate() frees
  // `dims` in `done:` on hdf_unmap_type failure
  // (third_party/hdf4/mfhdf/src/mfsd.c:1092,1126,1197).
  return fuzztest::StructOf<CreateRoundTripSpec>(
      fuzztest::InRange(1, 8),  // width
      fuzztest::InRange(1, 8),  // height
      fuzztest::InRange(1, 3),  // bands
      fuzztest::ElementOf<GDALDataType>(
          {GDT_Unknown, GDT_Byte, GDT_UInt16, GDT_Int16, GDT_UInt32, GDT_Int32,
           GDT_Float32, GDT_Float64, GDT_CInt16, GDT_CInt32, GDT_CFloat32,
           GDT_CFloat64, GDT_Int8, GDT_Float16, GDT_CFloat16}),  // data_type
      fuzztest::Arbitrary<bool>(),                               // force_rank_2
      fuzztest::ElementOf(
          {SrsKind::kNone, SrsKind::kWgs84, SrsKind::kUtm16N}),  // srs_kind
      fuzztest::ElementOf<double>({0.0, 255.0, -9999.0}),        // nodata
      fuzztest::Arbitrary<uint8_t>());                           // pixel_seed
}

FUZZ_TEST(Hdf4DatasetFuzzTest, CreateAndReopenRoundTripsPixelsAndMetadata)
    .WithDomains(CreateRoundTripSpecDomain());

}  // namespace
}  // namespace autotest2
