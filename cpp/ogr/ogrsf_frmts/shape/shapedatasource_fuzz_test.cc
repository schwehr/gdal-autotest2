// Copyright 2026 Google LLC
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// Fuzz tests for ESRI Shapefile dataset, layer, geometry field definition, and
// shape2ogr helpers.
//
// See also:
//   http://google3/third_party/gdal/ogr/ogrsf_frmts/shape/ogrshape.h
//   http://google3/third_party/gdal/ogr/ogrsf_frmts/shape/shape2ogr.cpp

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>  // NOLINT
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "testing/base/public/gunit.h"
#include "testing/fuzzing/fuzztest.h"
#include "third_party/absl/base/call_once.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_dataset.h"
#include "third_party/gdal/gcore/gdal_drivermanager.h"
#include "third_party/gdal/gcore/gdal_openinfo.h"
#include "third_party/gdal/google/gdal_init.h"
#include "third_party/gdal/ogr/ogr_core.h"
#include "third_party/gdal/ogr/ogr_feature.h"
#include "third_party/gdal/ogr/ogr_geometry.h"
#include "third_party/gdal/ogr/ogr_recordbatch.h"
#include "third_party/gdal/ogr/ogr_spatialref.h"
#include "third_party/gdal/ogr/ogrsf_frmts/generic/ogrlayerarrow.h"
#include "third_party/gdal/ogr/ogrsf_frmts/ogrsf_frmts.h"
#include "third_party/gdal/ogr/ogrsf_frmts/shape/ogrshape.h"
#include "third_party/gdal/ogr/ogrsf_frmts/shape/shapelib/shapefil.h"
#include "third_party/gdal/ogr/ogrsf_frmts/shape/shp_vsi.h"
#include "third_party/gdal/port/cpl_conv.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_string.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

using ::fuzztest::Arbitrary;
using ::fuzztest::ArrayOf;
using ::fuzztest::ElementOf;
using ::fuzztest::InRange;
using ::fuzztest::OneOf;
using ::fuzztest::OptionalOf;
using ::fuzztest::StructOf;
using ::fuzztest::VectorOf;

constexpr std::string_view kFuzzVsiDir = "/vsimem/shape_fuzz_test";
constexpr std::string_view kSeedVsiDir = "/vsimem/shape_fuzz_seed";
constexpr std::string_view kPointTestDataSubdir =
    "google3/third_party/gdal/autotest2/cpp/ogr/ogrsf_frmts/shape/testdata/"
    "point";
constexpr size_t kMaxFileBytes = 65536;
constexpr int kMaxFeaturesToRead = 32;
constexpr int kMaxArrowBatchesToRead = 16;

constexpr std::array<const char*, 3> kAdjustGeomTypes = {
    "NONE",
    "FIRST_SHAPE",
    "ALL_SHAPES",
};

constexpr std::array<const char*, 4> kRestoreShxModes = {
    "",
    "YES",
    "NO",
    "ONLY_DBF",
};

constexpr std::array<int, 14> kShapelibTypes = {
    SHPT_NULL,        SHPT_POINT,      SHPT_ARC,  SHPT_POLYGON,
    SHPT_MULTIPOINT,  SHPT_POINTZ,     SHPT_ARCZ, SHPT_POLYGONZ,
    SHPT_MULTIPOINTZ, SHPT_POINTM,     SHPT_ARCM, SHPT_POLYGONM,
    SHPT_MULTIPOINTM, SHPT_MULTIPATCH,
};

constexpr std::array<int, 6> kMultiPatchPartTypes = {
    SHPP_TRISTRIP,  SHPP_TRIFAN,    SHPP_OUTERRING,
    SHPP_INNERRING, SHPP_FIRSTRING, SHPP_RING,
};

constexpr std::array<const char*, 18> kLayerCreationShptTypes = {
    "NONE",      "POINT",        "ARC",         "POLYGON",     "MULTIPOINT",
    "POINTZ",    "ARCZ",         "POLYGONZ",    "MULTIPOINTZ", "POINTM",
    "ARCM",      "POLYGONM",     "MULTIPOINTM", "POINTZM",     "ARCZM",
    "POLYGONZM", "MULTIPOINTZM", "MULTIPATCH",
};

constexpr std::array<OGRwkbGeometryType, 8> kLayerGeometryTypes = {
    wkbNone,     wkbPoint,      wkbLineString,        wkbPolygon,
    wkbPoint25D, wkbPolygon25D, wkbPolyhedralSurface, wkbUnknown,
};

constexpr std::array<OGRFieldType, 6> kFieldTypes = {
    OFTInteger, OFTInteger64, OFTReal, OFTString, OFTDate, OFTDateTime,
};

void EnsureShapeDriverRegistered() {
  static absl::once_flag once;
  absl::call_once(once, []() {
    RegisterOGRShape();
    gdal::GoogleGdalInitSupportFiles();
  });
}

OGRLayer* GetMutableLayer(OGRShapeDataSource* datasource, int index) {
  return static_cast<GDALDataset*>(datasource)->GetLayer(index);
}

bool WriteVsiFile(const std::string& path, std::string_view contents) {
  VSILFILE* file = VSIFOpenL(path.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  const bool wrote_all =
      contents.empty() ||
      VSIFWriteL(contents.data(), contents.size(), 1, file) == 1;
  const bool closed_ok = VSIFCloseL(file) == 0;
  return wrote_all && closed_ok;
}

std::optional<std::string> ReadFileBytes(const std::string& path) {
  GByte* data = nullptr;
  vsi_l_offset data_size = 0;
  if (!VSIIngestFile(nullptr, path.c_str(), &data, &data_size,
                     static_cast<GIntBig>(kMaxFileBytes * 4))) {
    VSIFree(data);
    return std::nullopt;
  }
  absl::Cleanup free_data = [data]() { VSIFree(data); };
  if (data == nullptr && data_size > 0) {
    return std::nullopt;
  }
  return std::string(reinterpret_cast<const char*>(data),
                     static_cast<size_t>(data_size));
}

std::string MakeSafeLayerToken(std::string_view raw_token,
                               std::string_view fallback) {
  std::string token;
  token.reserve(16);
  for (unsigned char ch : raw_token) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') || ch == '_') {
      token.push_back(static_cast<char>(ch));
      if (token.size() == 16) {
        break;
      }
    }
  }
  if (token.empty() || (token[0] >= '0' && token[0] <= '9')) {
    return std::string(fallback);
  }
  return token;
}

class ScopedFuzzEnv {
 public:
  explicit ScopedFuzzEnv(std::string_view root_dir)
      : root_(root_dir),
        lock_delay_("OGR_SHAPE_LOCK_DELAY", "0.01", false),
        vsimem_temp_("OGR_SHAPE_USE_VSIMEM_FOR_TEMP", "YES", false) {
    EnsureShapeDriverRegistered();
    VSIRmdirRecursive(root_.c_str());
    VSIMkdir(root_.c_str(), 0755);
  }

  ~ScopedFuzzEnv() {
    VSIRmdirRecursive(root_.c_str());
    CPLErrorReset();
  }

  ScopedFuzzEnv(const ScopedFuzzEnv&) = delete;
  ScopedFuzzEnv& operator=(const ScopedFuzzEnv&) = delete;

  const char* root_cstr() const { return root_.c_str(); }

 private:
  std::string root_;
  WithQuietHandler quiet_handler_;
  CPLConfigOptionSetter lock_delay_;
  CPLConfigOptionSetter vsimem_temp_;
};

struct RawShapefileFiles {
  std::optional<std::string> shp;
  std::optional<std::string> shx;
  std::optional<std::string> dbf;
  std::optional<std::string> cpg;
  std::optional<std::string> prj;
  std::optional<std::string> qix;
  std::optional<std::string> sbn;
  std::optional<std::string> sbx;
  std::optional<std::string> idm;
  std::optional<std::string> ind;
};

struct RawOpenSettings {
  bool update;
  bool force_single_file;
  bool uppercase_extensions;
  bool adjust_type;
  int adjust_geom_type_idx;
  std::string encoding;
  int restore_shx_idx;
  bool limit_2gb;
  bool use_osr_find_matches;
  bool auto_repack;
  bool dbf_eof_char;
  int dbf_date_mode;
};

struct RawQuerySettings {
  int spatial_filter_mode;
  std::array<double, 4> filter_rect;
  std::string attribute_filter;
  int64_t next_index;
  int64_t fetch_fid;
  bool read_arrow;
  bool probe_geom_field_defn;
};

struct RawShapefileFuzzInput {
  RawShapefileFiles files;
  RawOpenSettings open;
  RawQuerySettings query;
};

auto BoundedOptionalBytesDomain() {
  return OptionalOf(Arbitrary<std::string>().WithSoftMaxSize(kMaxFileBytes));
}

auto RawShapefileFilesDomain() {
  return StructOf<RawShapefileFiles>(
      BoundedOptionalBytesDomain(), BoundedOptionalBytesDomain(),
      BoundedOptionalBytesDomain(), BoundedOptionalBytesDomain(),
      BoundedOptionalBytesDomain(), BoundedOptionalBytesDomain(),
      BoundedOptionalBytesDomain(), BoundedOptionalBytesDomain(),
      BoundedOptionalBytesDomain(), BoundedOptionalBytesDomain());
}

auto EncodingDomain() {
  return OneOf(ElementOf<std::string>({"", "UTF-8", "ISO-8859-1", "CP1252",
                                       "LDID/87", "LATIN1", "ASCII"}),
               Arbitrary<std::string>().WithSoftMaxSize(64));
}

auto RawOpenSettingsDomain() {
  return StructOf<RawOpenSettings>(
      Arbitrary<bool>(), Arbitrary<bool>(), Arbitrary<bool>(),
      Arbitrary<bool>(),
      InRange(0, static_cast<int>(kAdjustGeomTypes.size()) - 1),
      EncodingDomain(),
      InRange(0, static_cast<int>(kRestoreShxModes.size()) - 1),
      Arbitrary<bool>(), Arbitrary<bool>(), Arbitrary<bool>(),
      Arbitrary<bool>(), InRange(0, 2));
}

auto RawQuerySettingsDomain() {
  return StructOf<RawQuerySettings>(
      InRange(0, 2),
      ArrayOf<4>(OneOf(InRange(-180.0, 180.0), Arbitrary<double>())),
      OneOf(ElementOf<std::string>(
                {"", "FID >= 0", "ID = 1", "NAME LIKE 'a%'", "invalid = ("}),
            Arbitrary<std::string>().WithSoftMaxSize(128)),
      InRange<int64_t>(-1, 64), InRange<int64_t>(-1, 64), Arbitrary<bool>(),
      Arbitrary<bool>());
}

auto RawShapefileDomain() {
  return StructOf<RawShapefileFuzzInput>(RawShapefileFilesDomain(),
                                         RawOpenSettingsDomain(),
                                         RawQuerySettingsDomain());
}

RawShapefileFiles ReadShapefileTupleFromVsi(const char* dir, const char* stem) {
  RawShapefileFiles files;
  files.shp = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "shp"));
  files.shx = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "shx"));
  files.dbf = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "dbf"));
  files.cpg = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "cpg"));
  files.prj = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "prj"));
  files.qix = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "qix"));
  files.sbn = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "sbn"));
  files.sbx = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "sbx"));
  files.idm = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "idm"));
  files.ind = ReadFileBytes(CPLFormFilenameSafe(dir, stem, "ind"));
  return files;
}

std::vector<std::tuple<RawShapefileFuzzInput>> BuildRawShapefileSeeds() {
  EnsureShapeDriverRegistered();
  std::vector<std::tuple<RawShapefileFuzzInput>> seeds;

  RawOpenSettings default_open{
      /*update=*/false,
      /*force_single_file=*/false,
      /*uppercase_extensions=*/false,
      /*adjust_type=*/true,
      /*adjust_geom_type_idx=*/2,
      /*encoding=*/"UTF-8",
      /*restore_shx_idx=*/0,
      /*limit_2gb=*/false,
      /*use_osr_find_matches=*/false,
      /*auto_repack=*/false,
      /*dbf_eof_char=*/true,
      /*dbf_date_mode=*/0,
  };
  RawQuerySettings default_query{
      /*spatial_filter_mode=*/1,
      /*filter_rect=*/{-180.0, -90.0, 180.0, 90.0},
      /*attribute_filter=*/"FID >= 0",
      /*next_index=*/0,
      /*fetch_fid=*/0,
      /*read_arrow=*/true,
      /*probe_geom_field_defn=*/true,
  };

  // Seed 1: Real point shapefile from autotest2 testdata.
  {
    const std::string point_dir = CPLFormFilenameSafe(
        testing::SrcDir().c_str(), kPointTestDataSubdir.data(), nullptr);
    RawShapefileFiles point_files =
        ReadShapefileTupleFromVsi(point_dir.c_str(), "point");
    if (point_files.shp.has_value()) {
      seeds.emplace_back(
          RawShapefileFuzzInput{point_files, default_open, default_query});
    }
  }

  // Programmatic seeds built via OGRShapeDataSource inside /vsimem/.
  ScopedFuzzEnv seed_env(kSeedVsiDir);
  GDALDriver* driver =
      GetGDALDriverManager()->GetDriverByName("ESRI Shapefile");
  if (driver == nullptr) {
    return seeds;
  }

  // Seed 2: PolygonZ with hole, multiple DBF field types, spatial + attr index,
  // UTF-8 BOM PRJ with AXIS nodes, and CPG.
  {
    const std::string ds_dir =
        CPLFormFilenameSafe(seed_env.root_cstr(), "polyz_ds", nullptr);
    VSIMkdir(ds_dir.c_str(), 0755);
    GDALDatasetUniquePtr dataset(
        driver->Create(ds_dir.c_str(), 0, 0, 0, GDT_Unknown, nullptr));
    auto* shape_ds = dynamic_cast<OGRShapeDataSource*>(dataset.get());
    if (shape_ds != nullptr) {
      CPLStringList options;
      options.SetNameValue("ENCODING", "UTF-8");
      OGRLayer* layer = shape_ds->CreateLayer("polyz", nullptr, wkbPolygon25D,
                                              options.List());
      bool seed_built = layer != nullptr;
      if (seed_built) {
        OGRFieldDefn id_field("ID", OFTInteger);
        OGRFieldDefn big_field("BIG", OFTInteger64);
        OGRFieldDefn ratio_field("RATIO", OFTReal);
        ratio_field.SetWidth(12);
        ratio_field.SetPrecision(4);
        OGRFieldDefn name_field("NAME", OFTString);
        name_field.SetWidth(32);
        OGRFieldDefn date_field("DAY", OFTDate);
        seed_built = layer->CreateField(&id_field) == OGRERR_NONE &&
                     layer->CreateField(&big_field) == OGRERR_NONE &&
                     layer->CreateField(&ratio_field) == OGRERR_NONE &&
                     layer->CreateField(&name_field) == OGRERR_NONE &&
                     layer->CreateField(&date_field) == OGRERR_NONE;
      }
      if (seed_built) {
        OGRPolygon polygon;
        OGRLinearRing outer;
        outer.addPoint(0.0, 0.0, 1.0);
        outer.addPoint(0.0, 10.0, 2.0);
        outer.addPoint(10.0, 10.0, 3.0);
        outer.addPoint(10.0, 0.0, 4.0);
        outer.addPoint(0.0, 0.0, 1.0);
        OGRLinearRing inner;
        inner.addPoint(2.0, 2.0, 0.5);
        inner.addPoint(4.0, 2.0, 0.5);
        inner.addPoint(4.0, 4.0, 0.5);
        inner.addPoint(2.0, 4.0, 0.5);
        inner.addPoint(2.0, 2.0, 0.5);
        polygon.addRing(&outer);
        polygon.addRing(&inner);

        OGRFeatureUniquePtr feature(
            OGRFeature::CreateFeature(layer->GetLayerDefn()));
        feature->SetField("ID", 1);
        feature->SetField("BIG", static_cast<GIntBig>(100000000000LL));
        feature->SetField("RATIO", 3.1415);
        feature->SetField("NAME", "alpha");
        feature->SetField("DAY", 2026, 1, 15, 0, 0, 0, 0);
        feature->SetGeometry(&polygon);
        seed_built = layer->CreateFeature(feature.get()) == OGRERR_NONE;

        if (auto* shape_layer = dynamic_cast<OGRShapeLayer*>(layer)) {
          (void)shape_layer->CreateSpatialIndex(4);
        }
        if (OGRLayer* sql_res = dataset->ExecuteSQL(
                "CREATE INDEX ON polyz USING ID", nullptr, nullptr)) {
          dataset->ReleaseResultSet(sql_res);
        }
      }
      dataset.reset();

      if (seed_built) {
        RawShapefileFiles files =
            ReadShapefileTupleFromVsi(ds_dir.c_str(), "polyz");
        files.prj =
            "\xEF\xBB\xBF"
            "GEOGCS[\"GCS_WGS_1984\",DATUM[\"D_WGS_1984\",SPHEROID[\"WGS_"
            "1984\",6378137.0,298.257223563]],PRIMEM[\"Greenwich\",0.0],"
            "UNIT[\"Degree\",0.0174532925199433],AXIS[\"Lon\",EAST],"
            "AXIS[\"Lat\",NORTH]]";
        RawOpenSettings open = default_open;
        open.use_osr_find_matches = true;
        RawQuerySettings query = default_query;
        query.spatial_filter_mode = 2;
        query.filter_rect = {1.0, 1.0, 9.0, 9.0};
        query.attribute_filter = "ID = 1";
        seeds.emplace_back(RawShapefileFuzzInput{files, open, query});
      }
    }
  }

  // Seed 3: DBF-only table (missing shp/shx) + ONLY_DBF mode.
  {
    const std::string dbf_dir =
        CPLFormFilenameSafe(seed_env.root_cstr(), "dbfonly_ds", nullptr);
    VSIMkdir(dbf_dir.c_str(), 0755);
    GDALDatasetUniquePtr dataset(
        driver->Create(dbf_dir.c_str(), 0, 0, 0, GDT_Unknown, nullptr));
    if (dataset != nullptr) {
      OGRLayer* layer = dataset->CreateLayer("tbl", nullptr, wkbNone, nullptr);
      bool seed_built = layer != nullptr;
      if (seed_built) {
        OGRFieldDefn name_field("LABEL", OFTString);
        seed_built = layer->CreateField(&name_field) == OGRERR_NONE;
      }
      if (seed_built) {
        OGRFeatureUniquePtr feature(
            OGRFeature::CreateFeature(layer->GetLayerDefn()));
        feature->SetField("LABEL", "row0");
        seed_built = layer->CreateFeature(feature.get()) == OGRERR_NONE;
      }
      dataset.reset();
      if (seed_built) {
        RawShapefileFiles files =
            ReadShapefileTupleFromVsi(dbf_dir.c_str(), "tbl");
        RawOpenSettings open = default_open;
        open.restore_shx_idx = 3;  // ONLY_DBF
        open.force_single_file = true;
        seeds.emplace_back(RawShapefileFuzzInput{files, open, default_query});
      }
    }
  }

  return seeds;
}

void ExerciseArrowStream(OGRShapeLayer* layer) {
  OGRArrowArrayStream stream;
  if (!layer->GetArrowStream(stream.get(), nullptr)) {
    return;
  }
  struct ArrowSchema schema{};
  absl::Cleanup release_schema = [&schema]() {
    if (schema.release != nullptr) {
      schema.release(&schema);
    }
  };
  if (stream.get_schema(&schema) != 0) {
    return;
  }

  for (int batch = 0; batch < kMaxArrowBatchesToRead; ++batch) {
    struct ArrowArray array{};
    absl::Cleanup release_array = [&array]() {
      if (array.release != nullptr) {
        array.release(&array);
      }
    };
    if (stream.get_next(&array) != 0 || array.release == nullptr) {
      break;
    }
    EXPECT_GE(array.length, 0);
  }
  const char* optimized_item = layer->GetMetadataItem(
      "LAST_GET_NEXT_ARROW_ARRAY_USED_OPTIMIZED_CODE_PATH", "__DEBUG__");
  if (optimized_item != nullptr) {
    EXPECT_TRUE(std::string_view(optimized_item) == "YES" ||
                std::string_view(optimized_item) == "NO");
  }
}

// Guards against upstream GDAL bug in SHPReadOGRFeatureDefn
// (shape2ogr.cpp:1185): when bAdjustType is enabled and DBFReadStringAttribute
// returns nullptr on a truncated/corrupt DBF record, strlen(pszValue)
// segfaults.
bool HasUnreadableDbfRecord(DBFHandle dbf) {
  if (dbf == nullptr) {
    return false;
  }
  const int row_count = DBFGetRecordCount(dbf);
  const int field_count = DBFGetFieldCount(dbf);
  if (field_count <= 0 || row_count <= 0) {
    return false;
  }
  if (row_count > static_cast<int>(kMaxFileBytes * 4)) {
    return true;
  }
  if (DBFReadStringAttribute(dbf, row_count - 1, 0) == nullptr) {
    return true;
  }
  for (int row = 0; row < row_count - 1; ++row) {
    if (DBFReadStringAttribute(dbf, row, 0) == nullptr) {
      return true;
    }
  }
  return false;
}

// Guards against upstream GDAL bug in SHPTreeCompareInts (shptree.c:565):
// `return *a - *b;` overflows signed 32-bit int under UBSan when qsort sorts
// negative or huge shape IDs from a corrupt .qix spatial index, or when a bogus
// node skip offset seeks into arbitrary file bytes.
bool QixMayTriggerCompareOverflow(std::string_view qix_bytes) {
  if (qix_bytes.size() < 16 || qix_bytes.substr(0, 3) != "SQT") {
    return false;
  }
#if defined(SHP_BIG_ENDIAN)
  const bool need_swap = static_cast<unsigned char>(qix_bytes[3]) != 2;
#else
  const bool need_swap = static_cast<unsigned char>(qix_bytes[3]) != 1;
#endif
  const auto read_u32 = [&](size_t pos) -> uint32_t {
    uint32_t v = 0;
    std::memcpy(&v, qix_bytes.data() + pos, sizeof(v));
    if (need_swap) {
      v = ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
          ((v & 0x00FF0000u) >> 8) | ((v & 0xFF000000u) >> 24);
    }
    return v;
  };

  size_t pos = 16;
  auto walk_node = [&](auto& self, int depth) -> bool {
    if (depth > 32 || pos + 4 + 32 + 4 > qix_bytes.size()) {
      return true;
    }
    const uint32_t skip_offset = read_u32(pos);
    pos += 4 + 32;  // offset + 4 doubles (bbox)
    const uint32_t num_shapes = read_u32(pos);
    pos += 4;
    if (skip_offset >
        static_cast<uint32_t>(std::numeric_limits<int>::max()) - sizeof(int)) {
      return true;
    }
    if (num_shapes > (qix_bytes.size() - pos) / sizeof(int32_t)) {
      return true;
    }
    for (uint32_t i = 0; i < num_shapes; ++i) {
      const int32_t shape_id = static_cast<int32_t>(read_u32(pos));
      pos += sizeof(int32_t);
      if (shape_id < 0 || shape_id > 0x3fffffff) {
        return true;
      }
    }
    if (pos + sizeof(uint32_t) > qix_bytes.size()) {
      return true;
    }
    const uint32_t num_subnodes = read_u32(pos);
    pos += sizeof(uint32_t);
    const size_t subnodes_start = pos;
    if (num_subnodes > 0 && depth == 32) {
      return true;
    }
    for (uint32_t i = 0; i < num_subnodes; ++i) {
      if (self(self, depth + 1)) {
        return true;
      }
    }
    // Reject bogus node skip offsets that could seek to arbitrary file offsets
    // when a bounding box does not overlap.
    if (pos - subnodes_start != skip_offset) {
      return true;
    }
    return false;
  };

  return walk_node(walk_node, 0);
}

// Guards against upstream GDAL bug in
// OGRShapeLayer::GetFeatureCountWithSpatialFilterOnly (ogrshapelayer.cpp:1431):
// accesses m_hSHP->panRecOffset[iShape] before checking 0 <= iShape <
// m_hSHP->nRecords, causing heap-buffer-overflow / SIGSEGV when .qix/.sbn
// returns out-of-range shape IDs.
bool SpatialFilterCountHasInvalidShapeIds(const std::string& qix_path,
                                          const std::string& sbn_path,
                                          const OGREnvelope& filter_env,
                                          GIntBig shp_record_count,
                                          bool limit_2gb) {
  const SAHooks* hooks = VSI_SHP_GetHook(limit_2gb);
  double bounds_min[4] = {filter_env.MinX, filter_env.MinY, 0.0, 0.0};
  double bounds_max[4] = {filter_env.MaxX, filter_env.MaxY, 0.0, 0.0};
  const auto has_bad_id = [shp_record_count](const int* ids, int count) {
    if (ids == nullptr || count <= 0) {
      return false;
    }
    for (int i = 0; i < count; ++i) {
      if (ids[i] < 0 || static_cast<GIntBig>(ids[i]) >= shp_record_count) {
        return true;
      }
    }
    return false;
  };

  if (SHPTreeDiskHandle qix = SHPOpenDiskTree(qix_path.c_str(), hooks)) {
    int count = 0;
    int* ids = SHPSearchDiskTreeEx(qix, bounds_min, bounds_max, &count);
    const bool bad = has_bad_id(ids, count);
    std::free(ids);
    SHPCloseDiskTree(qix);
    if (bad) {
      return true;
    }
  }
  if (SBNSearchHandle sbn = SBNOpenDiskTree(sbn_path.c_str(), hooks)) {
    int count = 0;
    int* ids = SBNSearchDiskTree(sbn, bounds_min, bounds_max, &count);
    const bool bad = has_bad_id(ids, count);
    SBNSearchFreeIds(ids);
    SBNCloseDiskTree(sbn);
    if (bad) {
      return true;
    }
  }
  return false;
}

void InspectOpenedShapeLayer(OGRShapeDataSource* datasource,
                             OGRShapeLayer* layer,
                             const RawQuerySettings& query,
                             const char* fuzz_root, const std::string& qix_path,
                             const std::string& sbn_path, bool limit_2gb) {
  EXPECT_EQ(layer->GetDataset(), datasource);
  EXPECT_EQ(datasource->GetLayerByName(layer->GetName()), layer);
  const char* full_name = layer->GetFullName();
  EXPECT_NE(full_name, nullptr);
  if (full_name != nullptr) {
    EXPECT_FALSE(std::string_view(full_name).empty());
  }

  CPLStringList layer_files;
  layer->AddToFileList(layer_files);

  OGRFeatureDefn* defn = layer->GetLayerDefn();
  if (defn == nullptr) {
    return;
  }
  EXPECT_GE(defn->GetFieldCount(), 0);

  if (defn->GetGeomFieldCount() > 0) {
    if (auto* geom_field =
            dynamic_cast<OGRShapeGeomFieldDefn*>(defn->GetGeomFieldDefn(0))) {
      const std::string& prj_filename = geom_field->GetPrjFilename();
      if (const OGRSpatialReference* srs = geom_field->GetSpatialRef()) {
        char* wkt = nullptr;
        if (srs->exportToWkt(&wkt) == OGRERR_NONE) {
          CPLFree(wkt);
        }
      }
      if (query.probe_geom_field_defn) {
        const std::string standalone_prj =
            CPLFormFilenameSafe(fuzz_root, "probe", "prj");
        OGRShapeGeomFieldDefn standalone(full_name != nullptr ? full_name : "",
                                         geom_field->GetType(), FALSE, nullptr);
        standalone.SetPrjFilename(prj_filename.empty() ? standalone_prj
                                                       : prj_filename);
        EXPECT_EQ(standalone.GetPrjFilename(),
                  prj_filename.empty() ? standalone_prj : prj_filename);
        const OGRSpatialReference* srs = standalone.GetSpatialRef();
        EXPECT_EQ(standalone.GetSpatialRef(), srs);
        OGRShapeGeomFieldDefn preset_srs(full_name != nullptr ? full_name : "",
                                         geom_field->GetType(), FALSE, nullptr);
        preset_srs.SetSRSSet();
        EXPECT_EQ(preset_srs.GetSpatialRef(), nullptr);
      }
    }
  }

  for (const char* cap :
       {OLCRandomRead, OLCSequentialWrite, OLCRandomWrite, OLCStringsAsUTF8,
        OLCFastFeatureCount, OLCFastGetExtent, OLCFastSpatialFilter,
        OLCFastSetNextByIndex, OLCCreateField, OLCDeleteField, OLCReorderFields,
        OLCAlterFieldDefn, OLCAlterGeomFieldDefn, OLCDeleteFeature, OLCRename,
        OLCFastGetArrowStream, OLCCreateGeomField}) {
    (void)layer->TestCapability(cap);
  }

  const GIntBig fast_count = layer->GetFeatureCount(/*bForce=*/false);
  const GIntBig force_count = layer->GetFeatureCount(/*bForce=*/true);
  EXPECT_GE(force_count, -1);
  if (fast_count >= 0 && force_count >= 0) {
    EXPECT_EQ(fast_count, force_count);
  }

  OGREnvelope extent2d;
  (void)layer->IGetExtent(0, &extent2d, /*bForce=*/false);
  OGREnvelope3D extent3d;
  (void)layer->IGetExtent3D(0, &extent3d, /*bForce=*/true);

  if (query.read_arrow) {
    ExerciseArrowStream(layer);
  }

  layer->ResetReading();
  (void)layer->SetNextByIndex(query.next_index);
  for (int i = 0; i < kMaxFeaturesToRead; ++i) {
    OGRFeatureUniquePtr feature(layer->GetNextFeature());
    if (feature == nullptr) {
      break;
    }
    EXPECT_EQ(feature->GetDefnRef(), defn);
  }

  if (query.fetch_fid >= 0) {
    OGRFeatureUniquePtr by_get(layer->GetFeature(query.fetch_fid));
    OGRFeatureUniquePtr by_fetch(
        layer->FetchShape(static_cast<int>(query.fetch_fid)));
    if (by_get != nullptr) {
      EXPECT_EQ(by_get->GetDefnRef(), defn);
    }
  }

  // Apply spatial & attribute filters, then exercise filtered read and Arrow
  // fallback paths.
  if (query.spatial_filter_mode == 1) {
    layer->SetSpatialFilterRect(query.filter_rect[0], query.filter_rect[1],
                                query.filter_rect[2], query.filter_rect[3]);
  } else if (query.spatial_filter_mode == 2) {
    OGRPolygon filter_poly;
    OGRLinearRing ring;
    const double min_x = std::min(query.filter_rect[0], query.filter_rect[2]);
    const double max_x = std::max(query.filter_rect[0], query.filter_rect[2]);
    const double min_y = std::min(query.filter_rect[1], query.filter_rect[3]);
    const double max_y = std::max(query.filter_rect[1], query.filter_rect[3]);
    if (std::isfinite(min_x) && std::isfinite(max_x) && std::isfinite(min_y) &&
        std::isfinite(max_y)) {
      ring.addPoint(min_x, min_y);
      ring.addPoint(min_x, max_y);
      ring.addPoint(max_x, max_y);
      ring.addPoint(max_x, min_y);
      ring.addPoint(min_x, min_y);
      filter_poly.addRing(&ring);
      layer->ISetSpatialFilter(0, &filter_poly);
    }
  }
  bool spatial_count_safe = true;
  if (layer->GetSpatialFilter() != nullptr) {
    OGREnvelope filter_env;
    layer->GetSpatialFilter()->getEnvelope(&filter_env);
    if (fast_count >= 0 &&
        SpatialFilterCountHasInvalidShapeIds(qix_path, sbn_path, filter_env,
                                             fast_count, limit_2gb)) {
      spatial_count_safe = false;
    }
  }
  if (spatial_count_safe) {
    (void)layer->GetFeatureCount(/*bForce=*/true);
    if (layer->GetSpatialFilter() != nullptr &&
        layer->GetGeomType() != wkbNone) {
      EXPECT_GE(layer->GetFeatureCountWithSpatialFilterOnly(), -1);
    }
  }
  (void)layer->SetAttributeFilter(query.attribute_filter.empty()
                                      ? nullptr
                                      : query.attribute_filter.c_str());
  layer->ResetReading();
  for (int i = 0; i < 8; ++i) {
    OGRFeatureUniquePtr feature(layer->GetNextFeature());
    if (feature == nullptr) {
      break;
    }
  }
  if (query.read_arrow) {
    ExerciseArrowStream(layer);
  }
  layer->SetSpatialFilter(nullptr);
  (void)layer->SetAttributeFilter(nullptr);
}

void OpenRawShapefileFilesDoesNotCrash(const RawShapefileFuzzInput& input) {
  ScopedFuzzEnv env(kFuzzVsiDir);
  CPLConfigOptionSetter restore_shx_setter(
      "SHAPE_RESTORE_SHX",
      input.open.restore_shx_idx == 0
          ? nullptr
          : kRestoreShxModes[input.open.restore_shx_idx],
      false);
  CPLConfigOptionSetter limit_2gb_setter(
      "SHAPE_2GB_LIMIT", input.open.limit_2gb ? "YES" : "NO", false);
  // Always disable USE_OSR_FIND_MATCHES during fuzzing: PROJ proj_identify
  // scans proj.db and exceeds 10s under ASan+SanCov on fuzzed .prj files, while
  // AutoIdentifyEPSG still exercises .prj parsing.
  CPLConfigOptionSetter osr_matches_setter("USE_OSR_FIND_MATCHES", "NO", false);
  CPLConfigOptionSetter auto_repack_setter(
      "SHAPE_AUTO_REPACK", input.open.auto_repack ? "YES" : "NO", false);

  const auto format_ext = [&](const char* lower) -> std::string {
    return input.open.uppercase_extensions ? CPLString(lower).toupper()
                                           : std::string(lower);
  };

  const std::string shp_ext = format_ext("shp");
  const std::string dbf_ext = format_ext("dbf");
  const std::string qix_ext = format_ext("qix");
  const std::string sbn_ext = format_ext("sbn");
  const std::string shp_path =
      CPLFormFilenameSafe(env.root_cstr(), "dataset", shp_ext.c_str());
  const std::string dbf_path =
      CPLFormFilenameSafe(env.root_cstr(), "dataset", dbf_ext.c_str());
  const std::string qix_path =
      CPLFormFilenameSafe(env.root_cstr(), "dataset", qix_ext.c_str());
  const std::string sbn_path =
      CPLFormFilenameSafe(env.root_cstr(), "dataset", sbn_ext.c_str());

  const std::array<std::pair<const char*, const std::optional<std::string>*>,
                   10>
      file_entries = {{
          {"shp", &input.files.shp},
          {"shx", &input.files.shx},
          {"dbf", &input.files.dbf},
          {"cpg", &input.files.cpg},
          {"prj", &input.files.prj},
          {"qix", &input.files.qix},
          {"sbn", &input.files.sbn},
          {"sbx", &input.files.sbx},
          {"idm", &input.files.idm},
          {"ind", &input.files.ind},
      }};
  for (const auto& [suffix, maybe_contents] : file_entries) {
    if (maybe_contents->has_value()) {
      if (std::string_view(suffix) == "qix" &&
          QixMayTriggerCompareOverflow(**maybe_contents)) {
        continue;
      }
      const std::string actual_ext = format_ext(suffix);
      WriteVsiFile(
          CPLFormFilenameSafe(env.root_cstr(), "dataset", actual_ext.c_str()),
          **maybe_contents);
    }
  }

  bool dbf_has_unreadable_record = false;
  if (input.open.adjust_type && input.files.dbf.has_value()) {
    OGRShapeDataSource probe_ds;
    if (DBFHandle probe_dbf = probe_ds.DS_DBFOpen(dbf_path.c_str(), "rb")) {
      dbf_has_unreadable_record = HasUnreadableDbfRecord(probe_dbf);
      DBFClose(probe_dbf);
    }
  }
  const bool effective_adjust_type =
      input.open.adjust_type && !dbf_has_unreadable_record;

  CPLStringList open_options;
  open_options.SetNameValue("ADJUST_TYPE",
                            effective_adjust_type ? "YES" : "NO");
  open_options.SetNameValue("ADJUST_GEOM_TYPE",
                            kAdjustGeomTypes[input.open.adjust_geom_type_idx]);
  if (!input.open.encoding.empty()) {
    open_options.SetNameValue("ENCODING", input.open.encoding.c_str());
  }
  open_options.SetNameValue("AUTO_REPACK",
                            input.open.auto_repack ? "YES" : "NO");
  open_options.SetNameValue("DBF_EOF_CHAR",
                            input.open.dbf_eof_char ? "YES" : "NO");
  if (input.open.dbf_date_mode == 1) {
    open_options.SetNameValue("DBF_DATE_LAST_UPDATE", "2026-03-14");
  } else if (input.open.dbf_date_mode == 2) {
    open_options.SetNameValue("DBF_DATE_LAST_UPDATE", "9999-99-99");
  }

  const std::string target_path =
      input.files.shp.has_value()
          ? shp_path
          : (input.files.dbf.has_value() ? dbf_path : env.root_cstr());

  {
    OGRShapeDataSource datasource;
    GDALOpenInfo open_info(target_path.c_str(),
                           input.open.update ? GA_Update : GA_ReadOnly,
                           open_options.List());
    if (datasource.Open(&open_info, /*bTestOpen=*/false,
                        input.open.force_single_file)) {
      EXPECT_EQ(datasource.GetLayer(-1), nullptr);
      const int layer_count = datasource.GetLayerCount();
      EXPECT_GE(layer_count, 0);
      EXPECT_EQ(datasource.GetLayer(layer_count), nullptr);

      char** file_list = datasource.GetFileList();
      CSLDestroy(file_list);
      (void)datasource.TestCapability(ODsCCreateLayer);
      (void)datasource.TestCapability(ODsCDeleteLayer);
      (void)datasource.GetOpenOptions();

      const int inspected_layers = std::min(layer_count, 4);
      for (int i = 0; i < inspected_layers; ++i) {
        OGRLayer* base_layer = GetMutableLayer(&datasource, i);
        EXPECT_NE(base_layer, nullptr);
        if (auto* shape_layer = dynamic_cast<OGRShapeLayer*>(base_layer)) {
          InspectOpenedShapeLayer(&datasource, shape_layer, input.query,
                                  env.root_cstr(), qix_path, sbn_path,
                                  input.open.limit_2gb);
        }
      }
      EXPECT_EQ(datasource.Close(), CE_None);
    }
  }

  // Also test raw DS_SHPOpen / DS_DBFOpen read handles on a separate helper
  // instance.
  OGRShapeDataSource raw_ds;
  SHPHandle shp_handle = raw_ds.DS_SHPOpen(shp_path.c_str(), "rb");
  absl::Cleanup close_shp = [&shp_handle]() {
    if (shp_handle != nullptr) {
      SHPClose(shp_handle);
    }
  };
  DBFHandle dbf_handle = raw_ds.DS_DBFOpen(dbf_path.c_str(), "rb");
  absl::Cleanup close_dbf = [&dbf_handle]() {
    if (dbf_handle != nullptr) {
      DBFClose(dbf_handle);
    }
  };
  if (shp_handle != nullptr || dbf_handle != nullptr) {
    const bool raw_adjust_type =
        effective_adjust_type && !HasUnreadableDbfRecord(dbf_handle);
    OGRFeatureDefn* raw_defn = SHPReadOGRFeatureDefn(
        "raw", shp_handle, dbf_handle, input.open.encoding.c_str(),
        raw_adjust_type ? 1 : 0);
    if (raw_defn != nullptr) {
      raw_defn->Release();
    }
  }
}

FUZZ_TEST(ShapeDataSourceFuzzTest, OpenRawShapefileFilesDoesNotCrash)
    .WithDomains(RawShapefileDomain())
    .WithSeeds(BuildRawShapefileSeeds);

struct ContainerEntry {
  std::string stem;
  int extension_idx;
  std::string contents;
};

struct ContainerAndSqlFuzzInput {
  std::optional<std::string> raw_zip_bytes;
  bool use_shz_extension;
  std::vector<ContainerEntry> dir_entries;
  bool update_directory;
  int sql_command_kind;
  int spatial_index_depth;
  std::string custom_sql;
  bool create_dbf_zip;
};

constexpr std::array<const char*, 12> kContainerExtensions = {
    ".shp", ".shx", ".dbf", ".prj", ".cpg", ".qix",
    ".sbn", ".sbx", ".idm", ".ind", ".tab", "",
};

std::vector<std::tuple<ContainerAndSqlFuzzInput>> BuildContainerAndSqlSeeds() {
  EnsureShapeDriverRegistered();
  std::vector<std::tuple<ContainerAndSqlFuzzInput>> seeds;

  ScopedFuzzEnv seed_env(kSeedVsiDir);
  GDALDriver* driver =
      GetGDALDriverManager()->GetDriverByName("ESRI Shapefile");
  if (driver == nullptr) {
    return seeds;
  }

  const std::string src_dir =
      CPLFormFilenameSafe(seed_env.root_cstr(), "zip_src", nullptr);
  VSIMkdir(src_dir.c_str(), 0755);
  GDALDatasetUniquePtr dataset(
      driver->Create(src_dir.c_str(), 0, 0, 0, GDT_Unknown, nullptr));
  if (dataset != nullptr) {
    OGRLayer* layer = dataset->CreateLayer("pts", nullptr, wkbPoint, nullptr);
    bool seed_built = layer != nullptr;
    if (seed_built) {
      OGRFieldDefn id_field("ID", OFTInteger);
      seed_built = layer->CreateField(&id_field) == OGRERR_NONE;
    }
    if (seed_built) {
      OGRFeatureUniquePtr feature(
          OGRFeature::CreateFeature(layer->GetLayerDefn()));
      feature->SetField("ID", 42);
      OGRPoint pt(1.5, 2.5);
      feature->SetGeometry(&pt);
      seed_built = layer->CreateFeature(feature.get()) == OGRERR_NONE;
    }
    dataset.reset();
    if (!seed_built) {
      return seeds;
    }

    const std::string zip_path =
        CPLFormFilenameSafe(seed_env.root_cstr(), "seed.shp.zip", nullptr);
    void* zip_handle = CPLCreateZip(zip_path.c_str(), nullptr);
    if (zip_handle != nullptr) {
      for (const char* ext : {".shp", ".shx", ".dbf"}) {
        const std::string entry_name = std::string("pts") + ext;
        if (std::optional<std::string> bytes =
                ReadFileBytes(CPLFormFilenameSafe(
                    src_dir.c_str(), entry_name.c_str(), nullptr))) {
          if (CPLCreateFileInZip(zip_handle, entry_name.c_str(), nullptr) ==
              CE_None) {
            CPLWriteFileInZip(zip_handle, bytes->data(),
                              static_cast<int>(bytes->size()));
            CPLCloseFileInZip(zip_handle);
          }
        }
      }
      CPLCloseZip(zip_handle);
    }

    ContainerAndSqlFuzzInput seed;
    seed.raw_zip_bytes = ReadFileBytes(zip_path);
    seed.use_shz_extension = false;
    if (std::optional<std::string> shp =
            ReadFileBytes(CPLFormFilenameSafe(src_dir.c_str(), "pts", "shp"))) {
      seed.dir_entries.push_back({"pts", 0, *shp});
    }
    if (std::optional<std::string> shx =
            ReadFileBytes(CPLFormFilenameSafe(src_dir.c_str(), "pts", "shx"))) {
      seed.dir_entries.push_back({"pts", 1, *shx});
    }
    if (std::optional<std::string> dbf =
            ReadFileBytes(CPLFormFilenameSafe(src_dir.c_str(), "pts", "dbf"))) {
      seed.dir_entries.push_back({"pts", 2, *dbf});
    }
    seed.update_directory = true;
    seed.sql_command_kind = 4;
    seed.spatial_index_depth = 2;
    seed.custom_sql = "SELECT * FROM pts";
    seed.create_dbf_zip = true;
    seeds.emplace_back(std::move(seed));
  }

  return seeds;
}

auto ContainerAndSqlDomain() {
  auto entry_domain = StructOf<ContainerEntry>(
      Arbitrary<std::string>().WithSoftMaxSize(24),
      InRange(0, static_cast<int>(kContainerExtensions.size()) - 1),
      Arbitrary<std::string>().WithSoftMaxSize(kMaxFileBytes));
  return StructOf<ContainerAndSqlFuzzInput>(
      BoundedOptionalBytesDomain(), Arbitrary<bool>(),
      VectorOf(entry_domain).WithSoftMaxSize(8), Arbitrary<bool>(),
      InRange(0, 8), InRange(-2, 16),
      OneOf(
          ElementOf<std::string>(
              {"", "REPACK pts", "RESIZE pts", "RECOMPUTE EXTENT ON pts",
               "CREATE SPATIAL INDEX ON pts DEPTH 2",
               "DROP SPATIAL INDEX ON pts", "UNCOMPRESS", "SELECT * FROM pts"}),
          Arbitrary<std::string>().WithSoftMaxSize(256)),
      Arbitrary<bool>());
}

// Guards against upstream GDAL bug in GDALDataset::ProcessSQLCreateIndex
// (gdaldataset.cpp:6473): checks `i >= GetFieldCount()` but omits `i < 0`,
// passing `-1` to OGRMILayerAttrIndex::CreateIndex(-1) -> SIGILL at
// ogr_miattrind.cpp:462. Omit `layer->GetIndex() == nullptr` here because
// OGRShapeDataSource::ExecuteSQL lazily initializes index support before
// delegating to GDALDataset::ExecuteSQL.
bool IsUnsafeCreateIndexSql(GDALDataset* datasource, const std::string& sql) {
  char** tokens = CSLTokenizeString(sql.c_str());
  absl::Cleanup free_tokens = [tokens]() { CSLDestroy(tokens); };
  if (CSLCount(tokens) != 6 || !EQUAL(tokens[0], "CREATE") ||
      !EQUAL(tokens[1], "INDEX") || !EQUAL(tokens[2], "ON") ||
      !EQUAL(tokens[4], "USING")) {
    return false;
  }
  OGRLayer* layer = datasource->GetLayerByName(tokens[3]);
  if (layer == nullptr || layer->GetLayerDefn() == nullptr) {
    return false;
  }
  return layer->GetLayerDefn()->GetFieldIndex(tokens[5]) < 0;
}

// Guards against upstream GDAL DoS timeout in OGRShapeLayer::ResizeDBF
// (ogrshapelayer.cpp:3402) and Repack on corrupt DBFs with huge/unreadable
// `nRecords`, and against the fatal `assert` in SHPWriteObject (shpopen.c:1400)
// during OGRShapeLayer::Repack (ogrshapelayer.cpp:3074) when a record's
// per-record `nSHPType` mismatches the header `nShapeType` and is not
// SHPT_NULL.
bool IsUnsafeResizeOrRepackSql(OGRShapeDataSource* datasource,
                               const std::string& sql) {
  const bool is_repack = STARTS_WITH_CI(sql.c_str(), "REPACK ");
  if (!is_repack && !STARTS_WITH_CI(sql.c_str(), "RESIZE ")) {
    return false;
  }
  auto* layer =
      dynamic_cast<OGRShapeLayer*>(datasource->GetLayerByName(sql.c_str() + 7));
  if (layer == nullptr || layer->GetFullName() == nullptr) {
    return false;
  }
  OGRShapeDataSource probe_ds;
  if (DBFHandle probe_dbf = probe_ds.DS_DBFOpen(layer->GetFullName(), "rb")) {
    absl::Cleanup close_dbf = [probe_dbf]() { DBFClose(probe_dbf); };
    if (DBFGetRecordCount(probe_dbf) > 16384 ||
        HasUnreadableDbfRecord(probe_dbf)) {
      return true;
    }
  }
  if (is_repack) {
    if (SHPHandle probe_shp = probe_ds.DS_SHPOpen(layer->GetFullName(), "rb")) {
      absl::Cleanup close_shp = [probe_shp]() { SHPClose(probe_shp); };
      if (probe_shp->nRecords > 16384) {
        return true;
      }
      for (int i = 0; i < probe_shp->nRecords; ++i) {
        SHPObject* obj = SHPReadObject(probe_shp, i);
        if (obj != nullptr) {
          const bool mismatch = obj->nSHPType != probe_shp->nShapeType &&
                                obj->nSHPType != SHPT_NULL;
          SHPDestroyObject(obj);
          if (mismatch) {
            return true;
          }
        }
      }
    }
  }
  return false;
}

// Guards against upstream GDAL bug in VSIArchiveFilesystemHandler::Stat
// (cpl_vsil_abstract_archive.cpp:681): calls `osFileName.back()` without
// checking `!osFileName.empty()`, aborting under libc++ hardening when the
// first ZIP entry has an empty or malformed filename.
bool IsZipSafeForVsiStat(std::string_view zip_bytes,
                         const std::string& vsizip_path) {
  const size_t cd_pos = zip_bytes.find("PK\x01\x02");
  if (cd_pos != std::string_view::npos && cd_pos + 46 <= zip_bytes.size()) {
    const auto u16 = [&](size_t off) -> uint16_t {
      return static_cast<uint16_t>(static_cast<unsigned char>(zip_bytes[off])) |
             (static_cast<uint16_t>(
                  static_cast<unsigned char>(zip_bytes[off + 1]))
              << 8);
    };
    const uint16_t fn_len = u16(cd_pos + 28);
    const uint16_t ex_len = u16(cd_pos + 30);
    const uint16_t cm_len = u16(cd_pos + 32);
    if (fn_len == 0 ||
        cd_pos + 46 + fn_len + ex_len + cm_len > zip_bytes.size() ||
        zip_bytes[cd_pos + 46] == '\0') {
      return false;
    }
  }
  char** entries = VSIReadDir(vsizip_path.c_str());
  const int entry_count = CSLCount(entries);
  CSLDestroy(entries);
  return entry_count > 0 || cd_pos == std::string_view::npos;
}

void ExerciseSqlCommands(OGRShapeDataSource* datasource,
                         const ContainerAndSqlFuzzInput& input) {
  std::string target_layer = "pts";
  std::string index_field;
  if (datasource->GetLayerCount() > 0) {
    if (OGRLayer* first_layer = GetMutableLayer(datasource, 0)) {
      target_layer = first_layer->GetName();
      if (first_layer->GetLayerDefn() != nullptr &&
          first_layer->GetLayerDefn()->GetFieldCount() > 0) {
        index_field =
            first_layer->GetLayerDefn()->GetFieldDefn(0)->GetNameRef();
      }
    }
  }

  std::string sql;
  switch (input.sql_command_kind) {
    case 0:
      sql = "REPACK " + target_layer;
      break;
    case 1:
      sql = "RESIZE " + target_layer;
      break;
    case 2:
      sql = "RECOMPUTE EXTENT ON " + target_layer;
      break;
    case 3:
      sql = "CREATE SPATIAL INDEX ON " + target_layer + " DEPTH " +
            std::to_string(input.spatial_index_depth);
      break;
    case 4:
      sql = "DROP SPATIAL INDEX ON " + target_layer;
      break;
    case 5:
      if (!index_field.empty()) {
        sql = "CREATE INDEX ON " + target_layer + " USING " + index_field;
      }
      break;
    case 6:
      sql = "DROP INDEX ON " + target_layer;
      break;
    case 7:
      sql = "SELECT * FROM " + target_layer;
      break;
    default:
      sql = input.custom_sql;
      break;
  }

  for (const std::string& stmt : {sql, input.custom_sql}) {
    if (stmt.empty() || IsUnsafeCreateIndexSql(datasource, stmt) ||
        IsUnsafeResizeOrRepackSql(datasource, stmt)) {
      continue;
    }
    if (OGRLayer* sql_layer =
            datasource->ExecuteSQL(stmt.c_str(), nullptr, nullptr)) {
      sql_layer->ResetReading();
      for (int i = 0; i < 8; ++i) {
        OGRFeatureUniquePtr feature(sql_layer->GetNextFeature());
        if (feature == nullptr) {
          break;
        }
      }
      datasource->ReleaseResultSet(sql_layer);
    }
  }
}

void OpenDirectoryAndZipContainersAndExecuteSqlDoNotCrash(
    const ContainerAndSqlFuzzInput& input) {
  ScopedFuzzEnv env(kFuzzVsiDir);
  CPLConfigOptionSetter pack_in_place("OGR_SHAPE_PACK_IN_PLACE", "YES", false);

  // 1. Test raw zip/shz container open in GA_ReadOnly via /vsizip/{...}.
  if (input.raw_zip_bytes.has_value()) {
    const std::string zip_path = CPLFormFilenameSafe(
        env.root_cstr(),
        input.use_shz_extension ? "archive.shz" : "archive.shp.zip", nullptr);
    WriteVsiFile(zip_path, *input.raw_zip_bytes);

    OGRShapeDataSource zip_ds;
    const std::string vsizip_path = std::string("/vsizip/{") + zip_path + "}";
    if (IsZipSafeForVsiStat(*input.raw_zip_bytes, vsizip_path)) {
      GDALOpenInfo zip_info(vsizip_path.c_str(), GA_ReadOnly);
      zip_ds.SetDescription(zip_path.c_str());
      if (zip_ds.OpenZip(&zip_info, zip_path.c_str())) {
        EXPECT_TRUE(zip_ds.IsZip());
        EXPECT_EQ(zip_ds.GetVSIZipPrefixeDir(), vsizip_path);
        (void)zip_ds.GetTemporaryUnzipDir();
        const int layer_count = zip_ds.GetLayerCount();
        for (int i = 0; i < std::min(layer_count, 4); ++i) {
          if (OGRLayer* layer = GetMutableLayer(&zip_ds, i)) {
            OGRFeatureUniquePtr feature(layer->GetNextFeature());
          }
        }
        ExerciseSqlCommands(&zip_ds, input);
        (void)zip_ds.Close();
      }
    }
  }

  // 2. Test writable single-table DBF CreateZip / UncompressIfNeeded /
  // CopyInPlace. SetDescription is required so RecompressIfNeeded cleanly
  // updates the archive and removes its temporary /vsimem/shapedriver_* files.
  if (input.create_dbf_zip) {
    const std::string created_zip =
        CPLFormFilenameSafe(env.root_cstr(), "created.dbf.zip", nullptr);
    OGRShapeDataSource created_zip_ds;
    if (created_zip_ds.CreateZip(created_zip.c_str())) {
      created_zip_ds.SetDescription(created_zip.c_str());
      OGRLayer* layer =
          created_zip_ds.CreateLayer("tbl", nullptr, wkbNone, nullptr);
      if (layer != nullptr) {
        OGRFieldDefn col("COL", OFTString);
        if (layer->CreateField(&col) == OGRERR_NONE) {
          OGRFeatureUniquePtr feature(
              OGRFeature::CreateFeature(layer->GetLayerDefn()));
          feature->SetField("COL", "val");
          (void)layer->CreateFeature(feature.get());
        }
      }
      EXPECT_TRUE(created_zip_ds.IsZip());
      EXPECT_TRUE(created_zip_ds.UncompressIfNeeded());
      EXPECT_FALSE(created_zip_ds.GetTemporaryUnzipDir().empty());
      EXPECT_EQ(created_zip_ds.Close(), CE_None);
    }
  }

  // 3. Test multi-file directory scanning, LayerPool, SQL, and DeleteLayer.
  const std::string dir_path =
      CPLFormFilenameSafe(env.root_cstr(), "dir", nullptr);
  VSIMkdir(dir_path.c_str(), 0755);
  for (size_t i = 0; i < input.dir_entries.size(); ++i) {
    const ContainerEntry& entry = input.dir_entries[i];
    std::string filename =
        MakeSafeLayerToken(entry.stem, "layer_" + std::to_string(i));
    if (entry.stem != "ARC") {
      filename.append(kContainerExtensions[entry.extension_idx]);
    }
    WriteVsiFile(
        CPLFormFilenameSafe(dir_path.c_str(), filename.c_str(), nullptr),
        entry.contents);
  }

  OGRShapeDataSource dir_ds;
  GDALOpenInfo dir_info(dir_path.c_str(),
                        input.update_directory ? GA_Update : GA_ReadOnly);
  if (dir_ds.Open(&dir_info, /*bTestOpen=*/false, false)) {
    const int layer_count = dir_ds.GetLayerCount();
    for (int i = 0; i < std::min(layer_count, 4); ++i) {
      if (auto* layer =
              dynamic_cast<OGRShapeLayer*>(GetMutableLayer(&dir_ds, i))) {
        dir_ds.SetLastUsedLayer(layer);
        OGRFeatureUniquePtr feature(layer->GetNextFeature());
      }
    }
    ExerciseSqlCommands(&dir_ds, input);
    if (input.update_directory && dir_ds.GetLayerCount() > 0) {
      (void)dir_ds.DeleteLayer(dir_ds.GetLayerCount() - 1);
    }
    (void)dir_ds.Close();
  }
}

FUZZ_TEST(ShapeDataSourceFuzzTest,
          OpenDirectoryAndZipContainersAndExecuteSqlDoNotCrash)
    .WithDomains(ContainerAndSqlDomain())
    .WithSeeds(BuildContainerAndSqlSeeds);

struct SyntheticShapeObjectInput {
  int shp_type_idx;
  int shape_id;
  std::vector<int> part_starts;
  std::vector<int> part_types_idx;
  std::vector<double> xs;
  std::vector<double> ys;
  std::vector<double> zs;
  std::vector<double> ms;
  bool include_zm;
};

struct Shape2OgrFieldValue {
  int field_type_idx;
  int int_val;
  int64_t int64_val;
  double double_val;
  std::string str_val;
  int year;
  int month;
  int day;
};

struct Shape2OgrFuzzInput {
  std::optional<std::string> raw_shp;
  std::optional<std::string> raw_shx;
  std::optional<std::string> raw_dbf;
  std::string encoding;
  bool adjust_type;
  SyntheticShapeObjectInput raw_object;
  int write_shp_type_idx;
  bool rewind_rings;
  std::vector<Shape2OgrFieldValue> fields;
};

std::vector<std::tuple<Shape2OgrFuzzInput>> BuildShape2OgrSeeds() {
  EnsureShapeDriverRegistered();
  std::vector<std::tuple<Shape2OgrFuzzInput>> seeds;

  const std::string point_dir = CPLFormFilenameSafe(
      testing::SrcDir().c_str(), kPointTestDataSubdir.data(), nullptr);
  Shape2OgrFuzzInput multipatch_seed;
  multipatch_seed.raw_shp =
      ReadFileBytes(CPLFormFilenameSafe(point_dir.c_str(), "point", "shp"));
  multipatch_seed.raw_shx =
      ReadFileBytes(CPLFormFilenameSafe(point_dir.c_str(), "point", "shx"));
  multipatch_seed.raw_dbf =
      ReadFileBytes(CPLFormFilenameSafe(point_dir.c_str(), "point", "dbf"));
  multipatch_seed.encoding = "UTF-8";
  multipatch_seed.adjust_type = true;
  multipatch_seed.raw_object = SyntheticShapeObjectInput{
      /*shp_type_idx=*/13,  // SHPT_MULTIPATCH
      /*shape_id=*/0,
      /*part_starts=*/{0, 4},
      /*part_types_idx=*/{0, 5},  // SHPP_TRISTRIP, SHPP_RING
      /*xs=*/{0.0, 1.0, 0.0, 1.0, 2.0, 3.0, 3.0, 2.0, 2.0},
      /*ys=*/{0.0, 0.0, 1.0, 1.0, 0.0, 0.0, 1.0, 1.0, 0.0},
      /*zs=*/{0.0, 0.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0},
      /*ms=*/{1.0, 2.0, 3.0, 4.0, 0.0, 0.0, 0.0, 0.0, 0.0},
      /*include_zm=*/true,
  };
  multipatch_seed.write_shp_type_idx = 7;  // SHPT_POLYGONZ
  multipatch_seed.rewind_rings = true;
  multipatch_seed.fields = {
      {0, 42, 0, 0.0, "", 2026, 1, 1},
      {1, 0, 9876543210LL, 0.0, "", 2026, 1, 1},
      {2, 0, 0, 12.5, "", 2026, 1, 1},
      {3, 0, 0, 0.0, "hello shapefile", 2026, 1, 1},
      {4, 0, 0, 0.0, "", 2026, 5, 20},
  };
  seeds.emplace_back(std::move(multipatch_seed));
  return seeds;
}

auto Shape2OgrDomain() {
  auto coord_vec =
      VectorOf(OneOf(InRange(-1000.0, 1000.0), Arbitrary<double>()))
          .WithSoftMaxSize(32);
  auto obj_domain = StructOf<SyntheticShapeObjectInput>(
      InRange(0, static_cast<int>(kShapelibTypes.size()) - 1), InRange(-1, 100),
      VectorOf(InRange(0, 64)).WithSoftMaxSize(8),
      VectorOf(InRange(0, static_cast<int>(kMultiPatchPartTypes.size()) - 1))
          .WithSoftMaxSize(8),
      coord_vec, coord_vec, coord_vec, coord_vec, Arbitrary<bool>());
  auto field_domain = StructOf<Shape2OgrFieldValue>(
      InRange(0, static_cast<int>(kFieldTypes.size()) - 1), Arbitrary<int>(),
      Arbitrary<int64_t>(), OneOf(InRange(-1e6, 1e6), Arbitrary<double>()),
      Arbitrary<std::string>().WithSoftMaxSize(128), InRange(1900, 2100),
      InRange(1, 12), InRange(1, 28));
  return StructOf<Shape2OgrFuzzInput>(
      BoundedOptionalBytesDomain(), BoundedOptionalBytesDomain(),
      BoundedOptionalBytesDomain(), EncodingDomain(), Arbitrary<bool>(),
      obj_domain, InRange(0, static_cast<int>(kShapelibTypes.size()) - 1),
      Arbitrary<bool>(), VectorOf(field_domain).WithSoftMaxSize(8));
}

std::unique_ptr<OGRGeometry> BuildGeometryForShpType(
    int shp_type, std::span<const double> xs, std::span<const double> ys,
    std::span<const double> zs, std::span<const double> ms) {
  const auto finite_or = [](double val, double fallback) {
    return std::isfinite(val) ? val : fallback;
  };
  const double x0 = xs.empty() ? 0.0 : finite_or(xs[0], 0.0);
  const double y0 = ys.empty() ? 0.0 : finite_or(ys[0], 0.0);
  const double z0 = zs.empty() ? 0.0 : finite_or(zs[0], 0.0);
  const double m0 = ms.empty() ? 0.0 : finite_or(ms[0], 0.0);

  switch (shp_type) {
    case SHPT_POINT:
      return std::make_unique<OGRPoint>(x0, y0);
    case SHPT_POINTZ:
      return std::make_unique<OGRPoint>(x0, y0, z0, m0);
    case SHPT_POINTM: {
      auto pt = std::make_unique<OGRPoint>(x0, y0);
      pt->setM(m0);
      return pt;
    }
    case SHPT_ARC:
    case SHPT_ARCZ:
    case SHPT_ARCM: {
      auto line = std::make_unique<OGRLineString>();
      line->addPoint(x0, y0, z0, m0);
      line->addPoint(x0 + 1.0, y0 + 2.0, z0 + 0.5, m0 + 1.0);
      if (shp_type == SHPT_ARC) {
        line->flattenTo2D();
      } else if (shp_type == SHPT_ARCM) {
        line->set3D(FALSE);
      }
      return line;
    }
    case SHPT_POLYGON:
    case SHPT_POLYGONZ:
    case SHPT_POLYGONM: {
      auto poly = std::make_unique<OGRPolygon>();
      OGRLinearRing ring;
      ring.addPoint(x0, y0, z0, m0);
      ring.addPoint(x0, y0 + 4.0, z0, m0);
      ring.addPoint(x0 + 4.0, y0 + 4.0, z0, m0);
      ring.addPoint(x0 + 4.0, y0, z0, m0);
      ring.addPoint(x0, y0, z0, m0);
      poly->addRing(&ring);
      if (shp_type == SHPT_POLYGON) {
        poly->flattenTo2D();
      } else if (shp_type == SHPT_POLYGONM) {
        poly->set3D(FALSE);
      }
      return poly;
    }
    case SHPT_MULTIPOINT:
    case SHPT_MULTIPOINTZ:
    case SHPT_MULTIPOINTM: {
      auto mp = std::make_unique<OGRMultiPoint>();
      OGRPoint p1(x0, y0, z0, m0);
      OGRPoint p2(x0 + 2.0, y0 + 3.0, z0, m0);
      mp->addGeometry(&p1);
      mp->addGeometry(&p2);
      if (shp_type == SHPT_MULTIPOINT) {
        mp->flattenTo2D();
      } else if (shp_type == SHPT_MULTIPOINTM) {
        mp->set3D(FALSE);
      }
      return mp;
    }
    case SHPT_MULTIPATCH: {
      auto ps = std::make_unique<OGRPolyhedralSurface>();
      OGRPolygon face;
      OGRLinearRing ring;
      ring.addPoint(x0, y0, z0);
      ring.addPoint(x0 + 1.0, y0, z0 + 1.0);
      ring.addPoint(x0 + 1.0, y0 + 1.0, z0);
      ring.addPoint(x0, y0, z0);
      face.addRing(&ring);
      ps->addGeometry(&face);
      return ps;
    }
    default:
      return nullptr;
  }
}

void TestSyntheticShapeObject(const SyntheticShapeObjectInput& obj,
                              const char* fuzz_root, SAHooks* hooks) {
  const int shp_type = kShapelibTypes[obj.shp_type_idx];
  const bool is_point_type = shp_type == SHPT_POINT ||
                             shp_type == SHPT_POINTZ || shp_type == SHPT_POINTM;
  const bool is_part_type =
      shp_type == SHPT_ARC || shp_type == SHPT_ARCZ || shp_type == SHPT_ARCM ||
      shp_type == SHPT_POLYGON || shp_type == SHPT_POLYGONZ ||
      shp_type == SHPT_POLYGONM || shp_type == SHPT_MULTIPATCH;

  size_t n_vertices = std::min(obj.xs.size(), obj.ys.size());
  std::vector<double> xs(obj.xs.begin(), obj.xs.begin() + n_vertices);
  std::vector<double> ys(obj.ys.begin(), obj.ys.begin() + n_vertices);
  if ((is_point_type || is_part_type) && n_vertices == 0) {
    xs.push_back(!obj.xs.empty() ? obj.xs[0] : 0.0);
    ys.push_back(!obj.ys.empty() ? obj.ys[0] : 0.0);
    n_vertices = 1;
  }
  std::vector<double> zs(n_vertices, 0.0);
  std::vector<double> ms(n_vertices, 0.0);
  for (size_t i = 0; i < n_vertices; ++i) {
    if (i < obj.zs.size()) {
      zs[i] = obj.zs[i];
    }
    if (i < obj.ms.size()) {
      ms[i] = obj.ms[i];
    }
  }

  std::vector<int> part_starts;
  std::vector<int> part_types;
  if (is_part_type) {
    part_starts = obj.part_starts;
    if (part_starts.empty()) {
      part_starts.push_back(0);
    }
    part_starts[0] = 0;
    for (size_t i = 1; i < part_starts.size(); ++i) {
      part_starts[i] =
          std::clamp(part_starts[i], 0, static_cast<int>(n_vertices) - 1);
    }
    std::sort(part_starts.begin(), part_starts.end());
    part_starts.erase(std::unique(part_starts.begin(), part_starts.end()),
                      part_starts.end());
    part_types.resize(part_starts.size(), SHPP_RING);
    for (size_t i = 0; i < part_starts.size(); ++i) {
      if (i < obj.part_types_idx.size()) {
        part_types[i] = kMultiPatchPartTypes[obj.part_types_idx[i]];
      }
    }
  }

  // Provide a non-null dummy SHPHandle so SHPReadOGRObject winding-order
  // warnings can read VSI_SHP_GetFilename(hSHP->fpSHP) safely.
  SHPHandle context_shp =
      SHPCreateLL(CPLFormFilenameSafe(fuzz_root, "obj_ctx", "shp").c_str(),
                  SHPT_POLYGON, hooks);
  absl::Cleanup close_context_shp = [&context_shp]() {
    if (context_shp != nullptr) {
      SHPClose(context_shp);
    }
  };
  if (context_shp == nullptr) {
    return;
  }

  SHPObject* shape_obj = SHPCreateObject(
      shp_type, obj.shape_id, static_cast<int>(part_starts.size()),
      part_starts.empty() ? nullptr : part_starts.data(),
      part_types.empty() ? nullptr : part_types.data(),
      static_cast<int>(n_vertices), xs.empty() ? nullptr : xs.data(),
      ys.empty() ? nullptr : ys.data(),
      obj.include_zm && !zs.empty() ? zs.data() : nullptr,
      obj.include_zm && !ms.empty() ? ms.data() : nullptr);
  if (shape_obj == nullptr) {
    return;
  }
  bool warned = false;
  std::unique_ptr<OGRGeometry> geom(
      SHPReadOGRObject(context_shp, obj.shape_id, shape_obj, warned));
}

void TestRawShape2OgrRead(const Shape2OgrFuzzInput& input,
                          const char* fuzz_root, SAHooks* hooks) {
  const std::string raw_base =
      CPLFormFilenameSafe(fuzz_root, "raw_helpers", nullptr);
  if (input.raw_shp.has_value()) {
    WriteVsiFile(raw_base + ".shp", *input.raw_shp);
  }
  if (input.raw_shx.has_value()) {
    WriteVsiFile(raw_base + ".shx", *input.raw_shx);
  }
  if (input.raw_dbf.has_value()) {
    WriteVsiFile(raw_base + ".dbf", *input.raw_dbf);
  }

  SHPHandle raw_shp =
      input.raw_shp.has_value()
          ? SHPOpenLLEx((raw_base + ".shp").c_str(), "rb", hooks, FALSE)
          : nullptr;
  absl::Cleanup close_raw_shp = [&raw_shp]() {
    if (raw_shp != nullptr) {
      SHPClose(raw_shp);
    }
  };
  DBFHandle raw_dbf = input.raw_dbf.has_value()
                          ? DBFOpenLL((raw_base + ".dbf").c_str(), "rb", hooks)
                          : nullptr;
  absl::Cleanup close_raw_dbf = [&raw_dbf]() {
    if (raw_dbf != nullptr) {
      DBFClose(raw_dbf);
    }
  };
  if (raw_shp == nullptr && raw_dbf == nullptr) {
    return;
  }

  const bool effective_adjust_type =
      input.adjust_type && !HasUnreadableDbfRecord(raw_dbf);
  OGRFeatureDefn* defn = SHPReadOGRFeatureDefn("raw_helpers", raw_shp, raw_dbf,
                                               input.encoding.c_str(),
                                               effective_adjust_type ? 1 : 0);
  if (defn == nullptr) {
    return;
  }
  absl::Cleanup release_defn = [defn]() { defn->Release(); };
  bool warned = false;
  for (int i = 0; i < 4; ++i) {
    OGRFeatureUniquePtr feat(SHPReadOGRFeature(
        raw_shp, raw_dbf, defn, i, nullptr, input.encoding.c_str(), warned));
    if (feat == nullptr) {
      break;
    }
  }
}

void TestShape2OgrWriteRoundTrip(const Shape2OgrFuzzInput& input,
                                 const char* fuzz_root, SAHooks* hooks) {
  const int write_shp_type = kShapelibTypes[input.write_shp_type_idx];
  const std::string rw_base =
      CPLFormFilenameSafe(fuzz_root, "rw_helpers", nullptr);
  SHPHandle out_shp =
      SHPCreateLL((rw_base + ".shp").c_str(), write_shp_type, hooks);
  DBFHandle out_dbf = DBFCreateLL((rw_base + ".dbf").c_str(), nullptr, hooks);
  if (out_shp == nullptr || out_dbf == nullptr) {
    if (out_shp != nullptr) {
      SHPClose(out_shp);
    }
    if (out_dbf != nullptr) {
      DBFClose(out_dbf);
    }
    return;
  }

  auto* defn = new OGRFeatureDefn("rw");
  defn->Reference();
  absl::Cleanup release_rw_defn = [defn]() { defn->Release(); };

  int field_index = 0;
  for (const Shape2OgrFieldValue& fv : input.fields) {
    const std::string field_name = "F" + std::to_string(field_index++);
    const OGRFieldType field_type = kFieldTypes[fv.field_type_idx];
    if (field_type == OFTDateTime) {
      continue;
    }
    OGRFieldDefn field_defn(field_name.c_str(), field_type);
    if (field_type == OFTReal) {
      field_defn.SetWidth(18);
      field_defn.SetPrecision(6);
    } else if (field_type == OFTString) {
      field_defn.SetWidth(64);
    }
    int dbf_err = -1;
    switch (field_type) {
      case OFTInteger:
        dbf_err = DBFAddField(out_dbf, field_name.c_str(), FTInteger, 10, 0);
        break;
      case OFTInteger64:
        dbf_err = DBFAddField(out_dbf, field_name.c_str(), FTInteger, 18, 0);
        break;
      case OFTReal:
        dbf_err = DBFAddField(out_dbf, field_name.c_str(), FTDouble, 18, 6);
        break;
      case OFTString:
        dbf_err = DBFAddField(out_dbf, field_name.c_str(), FTString, 64, 0);
        break;
      case OFTDate:
        dbf_err = DBFAddField(out_dbf, field_name.c_str(), FTDate, 8, 0);
        break;
      default:
        break;
    }
    if (dbf_err >= 0) {
      defn->AddFieldDefn(&field_defn);
    }
  }

  OGRFeatureUniquePtr write_feat(OGRFeature::CreateFeature(defn));
  int added_idx = 0;
  for (const Shape2OgrFieldValue& fv : input.fields) {
    const OGRFieldType field_type = kFieldTypes[fv.field_type_idx];
    if (field_type == OFTDateTime || added_idx >= defn->GetFieldCount()) {
      continue;
    }
    switch (field_type) {
      case OFTInteger:
        write_feat->SetField(added_idx, fv.int_val);
        break;
      case OFTInteger64:
        write_feat->SetField(added_idx, static_cast<GIntBig>(fv.int64_val));
        break;
      case OFTReal:
        write_feat->SetField(added_idx, fv.double_val);
        break;
      case OFTString:
        write_feat->SetField(added_idx, fv.str_val.c_str());
        break;
      case OFTDate:
        write_feat->SetField(added_idx, fv.year, fv.month, fv.day, 0, 0, 0, 0);
        break;
      default:
        break;
    }
    ++added_idx;
  }

  std::unique_ptr<OGRGeometry> geom = BuildGeometryForShpType(
      write_shp_type, input.raw_object.xs, input.raw_object.ys,
      input.raw_object.zs, input.raw_object.ms);
  if (geom != nullptr) {
    write_feat->SetGeometry(geom.get());
  }
  bool truncation_warned = false;
  const OGRErr write_err = SHPWriteOGRFeature(
      out_shp, out_dbf, defn, write_feat.get(), input.encoding.c_str(),
      &truncation_warned, input.rewind_rings);
  SHPClose(out_shp);
  DBFClose(out_dbf);

  if (write_err != OGRERR_NONE) {
    return;
  }

  SHPHandle re_shp =
      SHPOpenLLEx((rw_base + ".shp").c_str(), "rb", hooks, FALSE);
  DBFHandle re_dbf = DBFOpenLL((rw_base + ".dbf").c_str(), "rb", hooks);
  absl::Cleanup close_re = [&re_shp, &re_dbf]() {
    if (re_shp != nullptr) {
      SHPClose(re_shp);
    }
    if (re_dbf != nullptr) {
      DBFClose(re_dbf);
    }
  };
  if (re_shp == nullptr || re_dbf == nullptr) {
    return;
  }

  OGRFeatureDefn* re_defn = SHPReadOGRFeatureDefn(
      "rw", re_shp, re_dbf, input.encoding.c_str(), FALSE);
  if (re_defn == nullptr) {
    return;
  }
  absl::Cleanup release_re_defn = [re_defn]() { re_defn->Release(); };
  bool warned = false;
  OGRFeatureUniquePtr read_back(SHPReadOGRFeature(
      re_shp, re_dbf, re_defn, 0, nullptr, input.encoding.c_str(), warned));
  EXPECT_NE(read_back, nullptr);
  if (read_back != nullptr) {
    const int expected_field_count =
        defn->GetFieldCount() == 0 ? 1 : defn->GetFieldCount();
    EXPECT_EQ(read_back->GetFieldCount(), expected_field_count);
  }
}

void Shape2OgrHelpersDoNotCrash(const Shape2OgrFuzzInput& input) {
  ScopedFuzzEnv env(kFuzzVsiDir);
  auto* hooks = const_cast<SAHooks*>(VSI_SHP_GetHook(/*b2GBLimit=*/0));
  TestSyntheticShapeObject(input.raw_object, env.root_cstr(), hooks);
  TestRawShape2OgrRead(input, env.root_cstr(), hooks);
  TestShape2OgrWriteRoundTrip(input, env.root_cstr(), hooks);
}

FUZZ_TEST(ShapeDataSourceFuzzTest, Shape2OgrHelpersDoNotCrash)
    .WithDomains(Shape2OgrDomain())
    .WithSeeds(BuildShape2OgrSeeds);

enum class LayerMutateOpKind : int {
  kCreateFeature = 0,
  kSetFeature = 1,
  kDeleteFeature = 2,
  kCreateField = 3,
  kAlterFieldDefn = 4,
  kReorderFields = 5,
  kDeleteField = 6,
  kCreateSpatialIndex = 7,
  kDropSpatialIndex = 8,
  kRepack = 9,
  kResizeDbf = 10,
  kRecomputeExtent = 11,
  kSyncToDisk = 12,
  kAlterGeomField = 13,
  kRenameLayer = 14,
  kConfigureCloseFlags = 15,
};

// Represents one mutation step on an OGRShapeLayer. Fields are interpreted by
// `kind`:
// - Feature ops (`kCreateFeature`, `kSetFeature`, `kDeleteFeature`):
//   `target_slot`, `geom_variant`, `x/y/z/m`, `int_val`, `real_val`,
//   `text_val`.
// - Field ops (`kCreateField`, `kAlterFieldDefn`, `kReorderFields`,
//   `kDeleteField`): `target_slot`, `field_type_idx`, `field_width`,
//   `field_precision`, `text_val`, `flag` (`bApproxOK`).
// - Index/lifecycle ops (`kCreateSpatialIndex`, `kRenameLayer`,
//   `kConfigureCloseFlags`): `index_depth`, `text_val` (layer name /
//   modification date), `flag` (resize-at-close & auto-repack toggle).
struct LayerMutateOp {
  LayerMutateOpKind kind;
  int target_slot;
  int geom_variant;
  double x;
  double y;
  double z;
  double m;
  int field_type_idx;
  int field_width;
  int field_precision;
  int int_val;
  double real_val;
  std::string text_val;
  int index_depth;
  bool flag;
};

struct LifecycleFuzzInput {
  int geom_type_idx;
  int shpt_override_idx;
  bool set_srs;
  std::string encoding;
  bool auto_repack;
  bool dbf_eof_char;
  bool limit_2gb;
  std::vector<LayerMutateOp> ops;
};

std::vector<std::tuple<LifecycleFuzzInput>> BuildLifecycleSeeds() {
  EnsureShapeDriverRegistered();
  std::vector<std::tuple<LifecycleFuzzInput>> seeds;

  LifecycleFuzzInput polygon_lifecycle{
      /*geom_type_idx=*/3,  // wkbPolygon
      /*shpt_override_idx=*/-1,
      /*set_srs=*/true,
      /*encoding=*/"UTF-8",
      /*auto_repack=*/false,
      /*dbf_eof_char=*/true,
      /*limit_2gb=*/false,
      {
          {LayerMutateOpKind::kCreateField, 0, 0, 0, 0, 0, 0, 0, 8, 0, 0, 0,
           "SCORE", 0, true},
          {LayerMutateOpKind::kCreateField, 0, 0, 0, 0, 0, 0, 3, 24, 0, 0, 0,
           "LABEL", 0, true},
          {LayerMutateOpKind::kCreateFeature, 0, 0, 1.0, 2.0, 0, 0, 0, 0, 0, 10,
           1.5, "one", 0, false},
          {LayerMutateOpKind::kCreateFeature, 0, 0, 5.0, 6.0, 0, 0, 0, 0, 0, 20,
           2.5, "two", 0, false},
          {LayerMutateOpKind::kSetFeature, 0, 0, 8.0, 9.0, 0, 0, 0, 0, 0, 99,
           3.5, "updated", 0, false},
          {LayerMutateOpKind::kAlterFieldDefn, 1, 0, 0, 0, 0, 0, 3, 40, 0, 0, 0,
           "TITLE", 0, true},
          {LayerMutateOpKind::kReorderFields, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
           "", 0, true},
          {LayerMutateOpKind::kCreateSpatialIndex, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
           0, "", 3, false},
          {LayerMutateOpKind::kDeleteFeature, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
           "", 0, false},
          {LayerMutateOpKind::kRepack, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "", 0,
           false},
          {LayerMutateOpKind::kResizeDbf, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "",
           0, false},
          {LayerMutateOpKind::kRecomputeExtent, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
           "", 0, false},
          {LayerMutateOpKind::kRenameLayer, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
           "renamed_layer", 0, false},
          {LayerMutateOpKind::kConfigureCloseFlags, 0, 0, 0, 0, 0, 0, 0, 0, 0,
           0, 0, "2026-03-14", 2, true},
          {LayerMutateOpKind::kSyncToDisk, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "",
           0, false},
      },
  };
  seeds.emplace_back(std::move(polygon_lifecycle));
  return seeds;
}

auto LifecycleDomain() {
  auto op_kind_domain = ElementOf<LayerMutateOpKind>({
      LayerMutateOpKind::kCreateFeature,
      LayerMutateOpKind::kSetFeature,
      LayerMutateOpKind::kDeleteFeature,
      LayerMutateOpKind::kCreateField,
      LayerMutateOpKind::kAlterFieldDefn,
      LayerMutateOpKind::kReorderFields,
      LayerMutateOpKind::kDeleteField,
      LayerMutateOpKind::kCreateSpatialIndex,
      LayerMutateOpKind::kDropSpatialIndex,
      LayerMutateOpKind::kRepack,
      LayerMutateOpKind::kResizeDbf,
      LayerMutateOpKind::kRecomputeExtent,
      LayerMutateOpKind::kSyncToDisk,
      LayerMutateOpKind::kAlterGeomField,
      LayerMutateOpKind::kRenameLayer,
      LayerMutateOpKind::kConfigureCloseFlags,
  });
  auto op_domain = StructOf<LayerMutateOp>(
      op_kind_domain, InRange(-1, 32), InRange(0, 6), InRange(-1000.0, 1000.0),
      InRange(-1000.0, 1000.0), InRange(-100.0, 100.0), InRange(-100.0, 100.0),
      InRange(0, static_cast<int>(kFieldTypes.size()) - 1), InRange(0, 128),
      InRange(0, 8), Arbitrary<int>(), InRange(-1e4, 1e4),
      Arbitrary<std::string>().WithSoftMaxSize(48), InRange(-1, 10),
      Arbitrary<bool>());
  return StructOf<LifecycleFuzzInput>(
      InRange(0, static_cast<int>(kLayerGeometryTypes.size()) - 1),
      InRange(-1, static_cast<int>(kLayerCreationShptTypes.size()) - 1),
      Arbitrary<bool>(), EncodingDomain(), Arbitrary<bool>(), Arbitrary<bool>(),
      Arbitrary<bool>(), VectorOf(op_domain).WithSoftMaxSize(24));
}

std::unique_ptr<OGRGeometry> BuildFeatureGeometry(OGRwkbGeometryType layer_type,
                                                  const LayerMutateOp& op) {
  const OGRwkbGeometryType flat = wkbFlatten(layer_type);
  const bool has_z = wkbHasZ(layer_type);
  if (op.geom_variant == 6 || flat == wkbNone) {
    return nullptr;
  }
  OGRwkbGeometryType choice = flat;
  if (choice == wkbUnknown) {
    static constexpr std::array<OGRwkbGeometryType, 4> kChoices = {
        wkbPoint,
        wkbLineString,
        wkbPolygon,
        wkbMultiPoint,
    };
    choice = kChoices[op.geom_variant % kChoices.size()];
  }
  switch (choice) {
    case wkbPoint: {
      if (has_z) {
        return std::make_unique<OGRPoint>(op.x, op.y, op.z);
      }
      return std::make_unique<OGRPoint>(op.x, op.y);
    }
    case wkbLineString: {
      auto line = std::make_unique<OGRLineString>();
      line->addPoint(op.x, op.y, has_z ? op.z : 0.0);
      line->addPoint(op.x + 1.0, op.y + 1.0, has_z ? op.z + 1.0 : 0.0);
      if (!has_z) {
        line->flattenTo2D();
      }
      return line;
    }
    case wkbPolygon: {
      auto poly = std::make_unique<OGRPolygon>();
      OGRLinearRing ring;
      ring.addPoint(op.x, op.y, has_z ? op.z : 0.0);
      ring.addPoint(op.x, op.y + 2.0, has_z ? op.z : 0.0);
      ring.addPoint(op.x + 2.0, op.y + 2.0, has_z ? op.z : 0.0);
      ring.addPoint(op.x + 2.0, op.y, has_z ? op.z : 0.0);
      ring.addPoint(op.x, op.y, has_z ? op.z : 0.0);
      poly->addRing(&ring);
      if (!has_z) {
        poly->flattenTo2D();
      }
      return poly;
    }
    case wkbPolyhedralSurface: {
      auto surface = std::make_unique<OGRPolyhedralSurface>();
      OGRPolygon patch;
      OGRLinearRing ring;
      ring.addPoint(op.x, op.y, op.z);
      ring.addPoint(op.x + 1.0, op.y, op.z + 1.0);
      ring.addPoint(op.x + 1.0, op.y + 1.0, op.z);
      ring.addPoint(op.x, op.y, op.z);
      patch.addRing(&ring);
      surface->addGeometry(&patch);
      return surface;
    }
    default: {
      auto mp = std::make_unique<OGRMultiPoint>();
      OGRPoint pt(op.x, op.y);
      mp->addGeometry(&pt);
      return mp;
    }
  }
}

void PopulateFeatureFields(OGRFeature* feature, OGRFeatureDefn* defn,
                           const LayerMutateOp& op) {
  for (int f = 0; f < defn->GetFieldCount(); ++f) {
    OGRFieldDefn* fdefn = defn->GetFieldDefn(f);
    switch (fdefn->GetType()) {
      case OFTInteger:
        feature->SetField(f, op.int_val);
        break;
      case OFTInteger64:
        feature->SetField(f, static_cast<GIntBig>(op.int_val) * 1000000LL);
        break;
      case OFTReal:
        feature->SetField(f, op.real_val);
        break;
      case OFTString:
        feature->SetField(f, op.text_val.c_str());
        break;
      case OFTDate:
        feature->SetField(f, 2026, 4, 15, 0, 0, 0, 0);
        break;
      case OFTDateTime:
        feature->SetField(f, 2026, 4, 15, 12, 30, 0.0f, 0);
        break;
      default:
        break;
    }
  }
}

struct LifecycleModel {
  std::string layer_name = "fuzz_layer";
  std::vector<GIntBig> active_fids;
  bool has_unrepacked_deletes = false;
  bool auto_repack_enabled = false;
  int expected_field_count = 0;
  int field_seq = 0;
};

void ApplyLayerMutateOp(OGRShapeDataSource* shape_ds, OGRShapeLayer* layer,
                        const LayerMutateOp& op, size_t op_idx,
                        LifecycleModel* model) {
  OGRFeatureDefn* defn = layer->GetLayerDefn();
  if (defn == nullptr) {
    return;
  }

  switch (op.kind) {
    case LayerMutateOpKind::kCreateFeature: {
      OGRFeatureUniquePtr feature(OGRFeature::CreateFeature(defn));
      PopulateFeatureFields(feature.get(), defn, op);
      std::unique_ptr<OGRGeometry> geom =
          BuildFeatureGeometry(layer->GetGeomType(), op);
      if (geom != nullptr) {
        feature->SetGeometry(geom.get());
      }
      if (layer->ICreateFeature(feature.get()) == OGRERR_NONE) {
        model->active_fids.push_back(feature->GetFID());
      }
      break;
    }
    case LayerMutateOpKind::kSetFeature: {
      if (model->active_fids.empty() && op.target_slot >= 0) {
        break;
      }
      const GIntBig fid =
          (op.target_slot >= 0 && !model->active_fids.empty())
              ? model->active_fids[static_cast<size_t>(op.target_slot) %
                                   model->active_fids.size()]
              : op.target_slot;
      OGRFeatureUniquePtr feature(OGRFeature::CreateFeature(defn));
      feature->SetFID(fid);
      PopulateFeatureFields(feature.get(), defn, op);
      std::unique_ptr<OGRGeometry> geom =
          BuildFeatureGeometry(layer->GetGeomType(), op);
      if (geom != nullptr) {
        feature->SetGeometry(geom.get());
      }
      (void)layer->ISetFeature(feature.get());
      break;
    }
    case LayerMutateOpKind::kDeleteFeature: {
      if (model->active_fids.empty()) {
        EXPECT_NE(layer->DeleteFeature(0), OGRERR_NONE);
        break;
      }
      const size_t idx = static_cast<size_t>(std::max(0, op.target_slot)) %
                         model->active_fids.size();
      const GIntBig fid = model->active_fids[idx];
      if (layer->DeleteFeature(fid) == OGRERR_NONE) {
        model->active_fids.erase(model->active_fids.begin() +
                                 static_cast<std::ptrdiff_t>(idx));
        model->has_unrepacked_deletes = true;
      }
      break;
    }
    case LayerMutateOpKind::kCreateField: {
      if (defn->GetFieldCount() >= 12) {
        break;
      }
      std::string fname = MakeSafeLayerToken(
          op.text_val, "F" + std::to_string(model->field_seq++));
      if (fname.size() > 10) {
        fname.resize(10);
      }
      OGRFieldDefn new_field(fname.c_str(), kFieldTypes[op.field_type_idx]);
      new_field.SetWidth(op.field_width);
      new_field.SetPrecision(op.field_precision);
      (void)layer->CreateField(&new_field, op.flag ? TRUE : FALSE);
      break;
    }
    case LayerMutateOpKind::kAlterFieldDefn: {
      // Guards against upstream GDAL bug: DBFAlterFieldDefn (dbfopen.c:2212)
      // returns -1 when nWidth < 1, which OGRShapeLayer::AlterFieldDefn
      // (ogrshapelayer.cpp:2297) treats as truthy, updating OGRFieldDefn's type
      // without changing the DBF native field type and causing a heap-buffer-
      // overflow read in DBFWriteAttribute (dbfopen.c:1453).
      if (op.field_width < 1) {
        break;
      }
      const int count = defn->GetFieldCount();
      if (count == 0) {
        break;
      }
      const int field_idx =
          static_cast<int>(static_cast<unsigned int>(op.target_slot) %
                           static_cast<unsigned int>(count));
      std::string new_name = MakeSafeLayerToken(
          op.text_val, "A" + std::to_string(model->field_seq++));
      if (new_name.size() > 10) {
        new_name.resize(10);
      }
      OGRFieldDefn altered(new_name.c_str(), kFieldTypes[op.field_type_idx]);
      altered.SetWidth(op.field_width);
      altered.SetPrecision(op.field_precision);
      (void)layer->AlterFieldDefn(
          field_idx, &altered,
          ALTER_NAME_FLAG | ALTER_TYPE_FLAG | ALTER_WIDTH_PRECISION_FLAG);
      break;
    }
    case LayerMutateOpKind::kReorderFields: {
      const int count = defn->GetFieldCount();
      if (count <= 1) {
        break;
      }
      std::vector<int> perm(count);
      const int shift =
          static_cast<int>(static_cast<unsigned int>(op.target_slot) %
                           static_cast<unsigned int>(count));
      for (int i = 0; i < count; ++i) {
        perm[i] = (i + shift) % count;
      }
      (void)layer->ReorderFields(perm.data());
      break;
    }
    case LayerMutateOpKind::kDeleteField: {
      const int count = defn->GetFieldCount();
      if (count == 0) {
        break;
      }
      const int field_idx =
          static_cast<int>(static_cast<unsigned int>(op.target_slot) %
                           static_cast<unsigned int>(count));
      (void)layer->DeleteField(field_idx);
      break;
    }
    case LayerMutateOpKind::kCreateSpatialIndex:
      (void)layer->CreateSpatialIndex(op.index_depth);
      break;
    case LayerMutateOpKind::kDropSpatialIndex:
      (void)layer->DropSpatialIndex();
      break;
    case LayerMutateOpKind::kRepack:
      if (layer->Repack() == OGRERR_NONE) {
        for (size_t i = 0; i < model->active_fids.size(); ++i) {
          model->active_fids[i] = static_cast<GIntBig>(i);
        }
        model->has_unrepacked_deletes = false;
      }
      break;
    case LayerMutateOpKind::kResizeDbf:
      (void)layer->ResizeDBF();
      break;
    case LayerMutateOpKind::kRecomputeExtent:
      (void)layer->RecomputeExtent();
      break;
    case LayerMutateOpKind::kSyncToDisk:
      if (layer->SyncToDisk() == OGRERR_NONE && model->auto_repack_enabled) {
        model->has_unrepacked_deletes = false;
      }
      break;
    case LayerMutateOpKind::kAlterGeomField: {
      if (defn->GetGeomFieldCount() > 0) {
        OGRGeomFieldDefn geom_alt(defn->GetGeomFieldDefn(0));
        (void)layer->AlterGeomFieldDefn(0, &geom_alt, ALTER_ALL_FLAG);
      }
      break;
    }
    case LayerMutateOpKind::kRenameLayer: {
      const std::string new_name =
          MakeSafeLayerToken(op.text_val, "layer_" + std::to_string(op_idx));
      if (shape_ds->GetLayerByName(new_name.c_str()) == nullptr &&
          layer->Rename(new_name.c_str()) == OGRERR_NONE) {
        model->layer_name = new_name;
      }
      break;
    }
    case LayerMutateOpKind::kConfigureCloseFlags:
      layer->SetResizeAtClose(op.flag);
      layer->CreateSpatialIndexAtClose(op.flag ? 1 : 0);
      layer->SetModificationDate(op.text_val.c_str());
      layer->SetAutoRepack(op.flag);
      model->auto_repack_enabled = op.flag;
      layer->SetWriteDBFEOFChar(!op.flag);
      break;
  }
}

void VerifyReopenedLayer(const std::string& ds_dir,
                         const LifecycleModel& model) {
  OGRShapeDataSource reopened;
  GDALOpenInfo reopen_info(ds_dir.c_str(), GA_ReadOnly);
  ASSERT_TRUE(reopened.Open(&reopen_info, /*bTestOpen=*/false, false));

  OGRLayer* reopened_base = reopened.GetLayerByName(model.layer_name.c_str());
  ASSERT_NE(reopened_base, nullptr);
  EXPECT_STREQ(reopened_base->GetName(), model.layer_name.c_str());
  if (model.expected_field_count > 0) {
    EXPECT_EQ(reopened_base->GetLayerDefn()->GetFieldCount(),
              model.expected_field_count);
  }

  if (!model.has_unrepacked_deletes || model.auto_repack_enabled) {
    EXPECT_EQ(reopened_base->GetFeatureCount(/*bForce=*/true),
              static_cast<GIntBig>(model.active_fids.size()));
  } else {
    EXPECT_GE(reopened_base->GetFeatureCount(/*bForce=*/true),
              static_cast<GIntBig>(model.active_fids.size()));
  }

  reopened_base->ResetReading();
  size_t seen = 0;
  OGREnvelope observed_bounds;
  bool have_bounds = false;
  while (OGRFeatureUniquePtr feature{reopened_base->GetNextFeature()}) {
    ++seen;
    if (const OGRGeometry* geom = feature->GetGeometryRef()) {
      if (!geom->IsEmpty()) {
        OGREnvelope feat_env;
        geom->getEnvelope(&feat_env);
        if (!have_bounds) {
          observed_bounds = feat_env;
          have_bounds = true;
        } else {
          observed_bounds.Merge(feat_env);
        }
      }
    }
  }
  EXPECT_EQ(seen, model.active_fids.size());

  if (have_bounds) {
    OGREnvelope layer_extent;
    if (reopened_base->GetExtent(&layer_extent, /*bForce=*/true) ==
        OGRERR_NONE) {
      EXPECT_LE(layer_extent.MinX, observed_bounds.MinX + 1e-6);
      EXPECT_GE(layer_extent.MaxX, observed_bounds.MaxX - 1e-6);
      EXPECT_LE(layer_extent.MinY, observed_bounds.MinY + 1e-6);
      EXPECT_GE(layer_extent.MaxY, observed_bounds.MaxY - 1e-6);
    }
  }
}

void CreateMutateAndReopenLayerRoundTrips(const LifecycleFuzzInput& input) {
  ScopedFuzzEnv env(kFuzzVsiDir);
  const std::string ds_dir =
      CPLFormFilenameSafe(env.root_cstr(), "lifecycle", nullptr);
  VSIMkdir(ds_dir.c_str(), 0755);

  GDALDriver* driver =
      GetGDALDriverManager()->GetDriverByName("ESRI Shapefile");
  ASSERT_NE(driver, nullptr);

  LifecycleModel model;
  model.auto_repack_enabled = input.auto_repack;

  {
    GDALDatasetUniquePtr dataset(
        driver->Create(ds_dir.c_str(), 0, 0, 0, GDT_Unknown, nullptr));
    ASSERT_NE(dataset, nullptr);
    auto* shape_ds = dynamic_cast<OGRShapeDataSource*>(dataset.get());
    ASSERT_NE(shape_ds, nullptr);

    OGRSpatialReference srs;
    if (input.set_srs) {
      EXPECT_EQ(srs.importFromEPSG(4326), OGRERR_NONE);
    }

    CPLStringList create_options;
    if (input.shpt_override_idx >= 0) {
      create_options.SetNameValue(
          "SHPT", kLayerCreationShptTypes[input.shpt_override_idx]);
    }
    if (!input.encoding.empty()) {
      create_options.SetNameValue("ENCODING", input.encoding.c_str());
    }
    create_options.SetNameValue("2GB_LIMIT", input.limit_2gb ? "YES" : "NO");
    create_options.SetNameValue("AUTO_REPACK",
                                input.auto_repack ? "YES" : "NO");
    create_options.SetNameValue("DBF_EOF_CHAR",
                                input.dbf_eof_char ? "YES" : "NO");

    const OGRwkbGeometryType geom_type =
        kLayerGeometryTypes[input.geom_type_idx];
    OGRGeomFieldDefn geom_field("geom", geom_type);
    if (input.set_srs) {
      geom_field.SetSpatialRef(&srs);
    }
    OGRLayer* base_layer = shape_ds->ICreateLayer(
        model.layer_name.c_str(), &geom_field, create_options.List());
    if (base_layer == nullptr) {
      return;
    }
    auto* layer = dynamic_cast<OGRShapeLayer*>(base_layer);
    ASSERT_NE(layer, nullptr);

    for (size_t op_idx = 0; op_idx < input.ops.size(); ++op_idx) {
      ApplyLayerMutateOp(shape_ds, layer, input.ops[op_idx], op_idx, &model);
    }

    // Track pre-close field count; GDAL creates a placeholder "FID" field on
    // reopen if 0 user fields remain.
    model.expected_field_count = layer->GetLayerDefn()->GetFieldCount();
    // Invalid ENCODING values (e.g. arbitrary LDID strings) or failed flush ops
    // legitimately cause Close() to return CE_Failure without crashing.
    if (shape_ds->Close() != CE_None) {
      return;
    }
  }

  VerifyReopenedLayer(ds_dir, model);
}

FUZZ_TEST(ShapeDataSourceFuzzTest, CreateMutateAndReopenLayerRoundTrips)
    .WithDomains(LifecycleDomain())
    .WithSeeds(BuildLifecycleSeeds);

}  // namespace
}  // namespace autotest2
