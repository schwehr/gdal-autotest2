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

// Unit tests for third_party/gdal/frmts/hdf4/hdf-eos/SWapi.c.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/hdf4/hdf-eos/SWapi.c
//   https://gdal.org/drivers/raster/hdf4.html

#include <array>
#include <cstdint>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/hdf4/hdf_eos/hdfeos_test_util.h"

// clang-format off
#pragma push_macro("FAIL")
#pragma push_macro("SUCCEED")
#undef FAIL
#undef SUCCEED
#include "third_party/hdf4/hdf/src/hdf.h"
#include "third_party/hdf4/hdf/src/hntdefs.h"
#include "third_party/hdf4/hdf/src/hproto.h"
#include "third_party/hdf4/hdf/src/htags.h"
#include "third_party/hdf4/mfhdf/src/mfhdf.h"
#include "third_party/gdal/frmts/hdf4/hdf-eos/HdfEosDef.h"
#undef FAIL
#undef SUCCEED
#pragma pop_macro("SUCCEED")
#pragma pop_macro("FAIL")
// clang-format on

namespace autotest2 {
namespace {

using ::testing::HasSubstr;
using ::testing::StartsWith;

testing::AssertionResult CreateRichSwathFile(const std::string& path) {
  {
    ScopedEhFile fid(EHopen(path.c_str(), DFACC_CREATE));
    if (!fid) {
      return testing::AssertionFailure() << "EHopen failed for " << path;
    }
    int32_t hdf_fid = -1;
    int32_t sd_id = -1;
    if (EHidinfo(fid.get(), &hdf_fid, &sd_id) != 0) {
      return testing::AssertionFailure() << "EHidinfo failed";
    }

    // SwathMain Vgroup hierarchy.
    ScopedVgroup sw1;
    ScopedVgroup sw1_geo;
    ScopedVgroup sw1_data;
    ScopedVgroup sw1_attr;
    if (auto res = CreateNamedVgroup(hdf_fid, "SwathMain", "SWATH", &sw1);
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Geolocation Fields",
                                     "SWATH Vgroup", &sw1_geo, sw1.get());
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Data Fields", "SWATH Vgroup",
                                     &sw1_data, sw1.get());
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Swath Attributes",
                                     "SWATH Vgroup", &sw1_attr, sw1.get());
        !res) {
      return res;
    }

    // GeoField SDS: Latitude [4 x 6]
    std::array<float32, 24> lat_vals{};
    for (int i = 0; i < 24; ++i) {
      lat_vals[i] = 30.0f + 0.5f * static_cast<float>(i);
    }
    int32_t geo_dims[2] = {4, 6};
    float32 lat_fv = -999.0f;
    if (auto res =
            AddSdsToVgroup(sd_id, sw1_geo.get(), "Latitude", DFNT_FLOAT32, 2,
                           geo_dims, lat_vals.data(), &lat_fv);
        !res) {
      return res;
    }
    if (EHattr(hdf_fid, sw1_attr.get(), "_FV_Latitude", DFNT_FLOAT32, 1, "w",
               &lat_fv) != 0) {
      return testing::AssertionFailure() << "EHattr(_FV_Latitude) failed";
    }

    // 1D Vdata in Geolocation Fields: Lon1D [4] (no _FV_ attribute)
    std::array<float32, 4> lon_vals = {-120.0f, -119.5f, -119.0f, -118.5f};
    if (auto res = AddVdataToVgroup(hdf_fid, sw1_geo.get(), "Lon1D", "Lon1D",
                                    DFNT_FLOAT32, 4, lon_vals.data());
        !res) {
      return res;
    }

    // DataField SDS: TempRle [8 x 6] (metadata lists HDFE_COMP_RLE for
    // SWcompinfo coverage; fill value attached).
    std::array<int32_t, 2> data_dims = {8, 6};
    std::array<int16_t, 48> temp_vals{};
    std::iota(temp_vals.begin(), temp_vals.end(), static_cast<int16_t>(100));
    int16_t temp_fv = -32768;
    if (auto res =
            AddSdsToVgroup(sd_id, sw1_data.get(), "TempRle", DFNT_INT16, 2,
                           data_dims.data(), temp_vals.data(), &temp_fv);
        !res) {
      return res;
    }

    // 1D Vdata in Data Fields: Vec1D [4] + _FV_Vec1D attribute
    std::array<int32_t, 4> vec1d = {10, 20, 30, 40};
    if (auto res = AddVdataToVgroup(hdf_fid, sw1_data.get(), "Vec1D", "Vec1D",
                                    DFNT_INT32, 4, vec1d.data());
        !res) {
      return res;
    }
    int32_t vec1d_fv = -111;
    if (EHattr(hdf_fid, sw1_attr.get(), "_FV_Vec1D", DFNT_INT32, 1, "w",
               &vec1d_fv) != 0) {
      return testing::AssertionFailure() << "EHattr(_FV_Vec1D) failed";
    }

    // Appendable unlimited 2D SDS: AppendSds [3 x 6] with SD_UNLIMITED dim0.
    {
      int32_t unlim_dims[2] = {SD_UNLIMITED, 6};
      ScopedSds sds(SDcreate(sd_id, "AppendSds", DFNT_INT16, 2, unlim_dims));
      if (!sds) {
        return testing::AssertionFailure() << "SDcreate(AppendSds) failed";
      }
      std::array<int16_t, 18> app_vals{};
      std::iota(app_vals.begin(), app_vals.end(), static_cast<int16_t>(1));
      int32_t start[2] = {0, 0};
      int32_t edges[2] = {3, 6};
      if (SDwritedata(sds.get(), start, nullptr, edges, app_vals.data()) ==
          -1) {
        return testing::AssertionFailure() << "SDwritedata(AppendSds) failed";
      }
      const int32_t ref = SDidtoref(sds.get());
      if (ref == -1 || Vaddtagref(sw1_data.get(), DFTAG_NDG, ref) == -1) {
        return testing::AssertionFailure() << "Attaching AppendSds failed";
      }
    }

    // Appendable 1D Vdata: 3 valid records vs 1-record -1 (0xFFFFFFFF) dummy.
    {
      std::array<int32_t, 3> app_vdata = {77, 88, 99};
      if (auto res =
              AddVdataToVgroup(hdf_fid, sw1_data.get(), "AppendVdata",
                               "AppendVdata", DFNT_INT32, 3, app_vdata.data());
          !res) {
        return res;
      }
      constexpr int32_t kInitSentinel = -1;
      if (auto res = AddVdataToVgroup(hdf_fid, sw1_data.get(),
                                      "DummyAppendVdata", "DummyAppendVdata",
                                      DFNT_INT32, 1, &kInitSentinel);
          !res) {
        return res;
      }
    }

    // Index mapping Vdata inside Swath Attributes: 1 record of order 3.
    std::array<int32_t, 3> idx_map = {0, 2, 4};
    if (auto res =
            AddVdataToVgroup(hdf_fid, sw1_attr.get(), "INDXMAP:IdxGeo/IdxData",
                             "Index", DFNT_INT32, 1, idx_map.data(), 3);
        !res) {
      return res;
    }

    // Merged SDS: MRGFLD_Combo [4 x 4 x 6] storing Band2D [4x6] (1 slice at
    // offset 0) + Band3D [3x4x6] (3 slices at offset 1).
    {
      int32_t mrg_dims[3] = {4, 4, 6};
      std::array<int16_t, 4 * 4 * 6> mrg_vals{};
      for (int i = 0; i < 4 * 6; ++i) {
        mrg_vals[i] = static_cast<int16_t>(1000 + i);
      }
      for (int i = 0; i < 3 * 4 * 6; ++i) {
        mrg_vals[4 * 6 + i] = static_cast<int16_t>(2000 + i);
      }
      if (auto res = AddMergedSdsToVgroup(sd_id, sw1_data.get(), "MRGFLD_Combo",
                                          DFNT_INT16, 3, mrg_dims,
                                          mrg_vals.data(), {0, 1}, {1, 3});
          !res) {
        return res;
      }
    }

    // Swath user attribute.
    std::array<float32, 2> sw_attr = {1.5f, 2.5f};
    if (EHattr(hdf_fid, sw1_attr.get(), "SwathScale", DFNT_FLOAT32, 2, "w",
               sw_attr.data()) != 0) {
      return testing::AssertionFailure() << "EHattr(SwathScale) failed";
    }

    // Additional empty swath so SWinqswath lists 2 swaths.
    ScopedVgroup sw2;
    if (auto res = CreateNamedVgroup(hdf_fid, "SwathEmpty", "SWATH", &sw2);
        !res) {
      return res;
    }

    // Put DimensionMap_4 (missing Offset) LAST in DimensionMap so no later
    // Offset= line masks its missing Offset= key during EHgetmetavalue.
    constexpr std::string_view kStructMeta =
        "GROUP=SwathStructure\n"
        "\tGROUP=SWATH_1\n"
        "\t\tSwathName=\"SwathMain\"\n"
        "\t\tGROUP=Dimension\n"
        "\t\t\tOBJECT=Dimension_1\n"
        "\t\t\t\tDimensionName=\"GeoTrack\"\n"
        "\t\t\t\tSize=4\n"
        "\t\t\tEND_OBJECT=Dimension_1\n"
        "\t\t\tOBJECT=Dimension_2\n"
        "\t\t\t\tDimensionName=\"GeoXtrack\"\n"
        "\t\t\t\tSize=6\n"
        "\t\t\tEND_OBJECT=Dimension_2\n"
        "\t\t\tOBJECT=Dimension_3\n"
        "\t\t\t\tDimensionName=\"DataTrack\"\n"
        "\t\t\t\tSize=8\n"
        "\t\t\tEND_OBJECT=Dimension_3\n"
        "\t\t\tOBJECT=Dimension_4\n"
        "\t\t\t\tDimensionName=\"DataXtrack\"\n"
        "\t\t\t\tSize=6\n"
        "\t\t\tEND_OBJECT=Dimension_4\n"
        "\t\t\tOBJECT=Dimension_5\n"
        "\t\t\t\tDimensionName=\"IdxGeo\"\n"
        "\t\t\t\tSize=3\n"
        "\t\t\tEND_OBJECT=Dimension_5\n"
        "\t\t\tOBJECT=Dimension_6\n"
        "\t\t\t\tDimensionName=\"IdxData\"\n"
        "\t\t\t\tSize=5\n"
        "\t\t\tEND_OBJECT=Dimension_6\n"
        "\t\t\tOBJECT=Dimension_7\n"
        "\t\t\t\tDimensionName=\"AppendDim\"\n"
        "\t\t\t\tSize=0\n"
        "\t\t\tEND_OBJECT=Dimension_7\n"
        "\t\t\tOBJECT=Dimension_8\n"
        "\t\t\t\tDimensionName=\"BothGeo\"\n"
        "\t\t\t\tSize=3\n"
        "\t\t\tEND_OBJECT=Dimension_8\n"
        "\t\t\tOBJECT=Dimension_9\n"
        "\t\t\t\tDimensionName=\"NoSizeDim\"\n"
        "\t\t\tEND_OBJECT=Dimension_9\n"
        "\t\tEND_GROUP=Dimension\n"
        "\t\tGROUP=DimensionMap\n"
        "\t\t\tOBJECT=DimensionMap_1\n"
        "\t\t\t\tGeoDimension=\"GeoTrack\"\n"
        "\t\t\t\tDataDimension=\"DataTrack\"\n"
        "\t\t\t\tOffset=0\n"
        "\t\t\t\tIncrement=2\n"
        "\t\t\tEND_OBJECT=DimensionMap_1\n"
        "\t\t\tOBJECT=DimensionMap_2\n"
        "\t\t\t\tGeoDimension=\"BothGeo\"\n"
        "\t\t\t\tDataDimension=\"DataTrack\"\n"
        "\t\t\t\tOffset=1\n"
        "\t\t\t\tIncrement=1\n"
        "\t\t\tEND_OBJECT=DimensionMap_2\n"
        "\t\t\tOBJECT=DimensionMap_3\n"
        "\t\t\t\tGeoDimension=\"NoIncGeo\"\n"
        "\t\t\t\tDataDimension=\"NoIncData\"\n"
        "\t\t\t\tOffset=0\n"
        "\t\t\tEND_OBJECT=DimensionMap_3\n"
        "\t\t\tOBJECT=DimensionMap_4\n"
        "\t\t\t\tGeoDimension=\"NoOffsetGeo\"\n"
        "\t\t\t\tDataDimension=\"NoOffsetData\"\n"
        "\t\t\tEND_OBJECT=DimensionMap_4\n"
        "\t\tEND_GROUP=DimensionMap\n"
        "\t\tGROUP=IndexDimensionMap\n"
        "\t\t\tOBJECT=IndexDimensionMap_1\n"
        "\t\t\t\tGeoDimension=\"IdxGeo\"\n"
        "\t\t\t\tDataDimension=\"IdxData\"\n"
        "\t\t\tEND_OBJECT=IndexDimensionMap_1\n"
        "\t\t\tOBJECT=IndexDimensionMap_2\n"
        "\t\t\t\tGeoDimension=\"BothGeo\"\n"
        "\t\t\t\tDataDimension=\"IdxData\"\n"
        "\t\t\tEND_OBJECT=IndexDimensionMap_2\n"
        "\t\t\tOBJECT=IndexDimensionMap_3\n"
        "\t\t\t\tGeoDimension=\"MissingIdxGeo\"\n"
        "\t\t\t\tDataDimension=\"MissingIdxData\"\n"
        "\t\t\tEND_OBJECT=IndexDimensionMap_3\n"
        "\t\tEND_GROUP=IndexDimensionMap\n"
        "\t\tGROUP=GeoField\n"
        "\t\t\tOBJECT=GeoField_1\n"
        "\t\t\t\tGeoFieldName=\"Latitude\"\n"
        "\t\t\t\tDataType=DFNT_FLOAT32\n"
        "\t\t\t\tDimList=(\"GeoTrack\",\"GeoXtrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_NONE\n"
        "\t\t\tEND_OBJECT=GeoField_1\n"
        "\t\t\tOBJECT=GeoField_2\n"
        "\t\t\t\tGeoFieldName=\"Lon1D\"\n"
        "\t\t\t\tDataType=DFNT_FLOAT32\n"
        "\t\t\t\tDimList=(\"GeoTrack\")\n"
        "\t\t\tEND_OBJECT=GeoField_2\n"
        "\t\tEND_GROUP=GeoField\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=DataField_1\n"
        "\t\t\t\tDataFieldName=\"TempRle\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"DataTrack\",\"DataXtrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_RLE\n"
        "\t\t\tEND_OBJECT=DataField_1\n"
        "\t\t\tOBJECT=DataField_2\n"
        "\t\t\t\tDataFieldName=\"RadNbit\"\n"
        "\t\t\t\tDataType=DFNT_INT32\n"
        "\t\t\t\tDimList=(\"DataTrack\",\"DataXtrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_NBIT\n"
        "\t\t\t\tCompressionParams=(0,0,0,16)\n"
        "\t\t\tEND_OBJECT=DataField_2\n"
        "\t\t\tOBJECT=DataField_3\n"
        "\t\t\t\tDataFieldName=\"RadSkp\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"DataTrack\",\"DataXtrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_SKPHUFF\n"
        "\t\t\t\tCompressionParams=(2)\n"
        "\t\t\tEND_OBJECT=DataField_3\n"
        "\t\t\tOBJECT=DataField_4\n"
        "\t\t\t\tDataFieldName=\"RadDeflate\"\n"
        "\t\t\t\tDataType=DFNT_FLOAT32\n"
        "\t\t\t\tDimList=(\"DataTrack\",\"DataXtrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_DEFLATE\n"
        "\t\t\t\tDeflateLevel=5\n"
        "\t\t\tEND_OBJECT=DataField_4\n"
        "\t\t\tOBJECT=DataField_5\n"
        "\t\t\t\tDataFieldName=\"CompBadNbit\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"DataTrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_NBIT\n"
        "\t\t\tEND_OBJECT=DataField_5\n"
        "\t\t\tOBJECT=DataField_6\n"
        "\t\t\t\tDataFieldName=\"CompBadSkp\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"DataTrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_SKPHUFF\n"
        "\t\t\tEND_OBJECT=DataField_6\n"
        "\t\t\tOBJECT=DataField_7\n"
        "\t\t\t\tDataFieldName=\"CompBadDef\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"DataTrack\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_DEFLATE\n"
        "\t\t\tEND_OBJECT=DataField_7\n"
        "\t\t\tOBJECT=DataField_8\n"
        "\t\t\t\tDataFieldName=\"AppendSds\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"AppendDim\",\"GeoXtrack\")\n"
        "\t\t\tEND_OBJECT=DataField_8\n"
        "\t\t\tOBJECT=DataField_9\n"
        "\t\t\t\tDataFieldName=\"AppendVdata\"\n"
        "\t\t\t\tDataType=DFNT_INT32\n"
        "\t\t\t\tDimList=(\"AppendDim\")\n"
        "\t\t\tEND_OBJECT=DataField_9\n"
        "\t\t\tOBJECT=DataField_10\n"
        "\t\t\t\tDataFieldName=\"DummyAppendVdata\"\n"
        "\t\t\t\tDataType=DFNT_INT32\n"
        "\t\t\t\tDimList=(\"AppendDim\")\n"
        "\t\t\tEND_OBJECT=DataField_10\n"
        "\t\t\tOBJECT=DataField_11\n"
        "\t\t\t\tDataFieldName=\"Vec1D\"\n"
        "\t\t\t\tDataType=DFNT_INT32\n"
        "\t\t\t\tDimList=(\"GeoTrack\")\n"
        "\t\t\tEND_OBJECT=DataField_11\n"
        "\t\t\tOBJECT=DataField_12\n"
        "\t\t\t\tDataFieldName=\"Band2D\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"GeoTrack\",\"GeoXtrack\")\n"
        "\t\t\tEND_OBJECT=DataField_12\n"
        "\t\t\tOBJECT=DataField_13\n"
        "\t\t\t\tDataFieldName=\"Band3D\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"IdxGeo\",\"GeoTrack\",\"GeoXtrack\")\n"
        "\t\t\tEND_OBJECT=DataField_13\n"
        "\t\tEND_GROUP=DataField\n"
        "\t\tGROUP=MergedFields\n"
        "\t\t\tOBJECT=MergedFields_1\n"
        "\t\t\t\tMergedFieldName=\"MRGFLD_Combo\"\n"
        "\t\t\t\tFieldList=(\"Band2D\",\"Band3D\")\n"
        "\t\t\tEND_OBJECT=MergedFields_1\n"
        "\t\tEND_GROUP=MergedFields\n"
        "\tEND_GROUP=SWATH_1\n"
        "\tGROUP=SWATH_2\n"
        "\t\tSwathName=\"SwathEmpty\"\n"
        "\tEND_GROUP=SWATH_2\n"
        "END_GROUP=SwathStructure\n"
        "GROUP=GridStructure\nEND_GROUP=GridStructure\n"
        "GROUP=PointStructure\nEND_GROUP=PointStructure\n";

    if (!SetSdCharAttr(sd_id, "StructMetadata.0", kStructMeta)) {
      return testing::AssertionFailure()
             << "SetSdCharAttr(StructMetadata.0) failed";
    }
  }
  if (!ShortenCdfVgroupName(path)) {
    return testing::AssertionFailure() << "ShortenCdfVgroupName failed";
  }
  return testing::AssertionSuccess();
}

testing::AssertionResult CreateQuotedSwathFile(const std::string& path) {
  {
    ScopedEhFile fid(EHopen(path.c_str(), DFACC_CREATE));
    if (!fid) {
      return testing::AssertionFailure() << "EHopen failed for " << path;
    }
    int32_t hdf_fid = -1;
    int32_t sd_id = -1;
    if (EHidinfo(fid.get(), &hdf_fid, &sd_id) != 0) {
      return testing::AssertionFailure() << "EHidinfo failed";
    }

    ScopedVgroup sw;
    ScopedVgroup q_geo;
    ScopedVgroup q_data;
    ScopedVgroup q_attr;
    if (auto res = CreateNamedVgroup(hdf_fid, "SwathQuoted", "SWATH", &sw);
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Geolocation Fields",
                                     "SWATH Vgroup", &q_geo, sw.get());
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Data Fields", "SWATH Vgroup",
                                     &q_data, sw.get());
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Swath Attributes",
                                     "SWATH Vgroup", &q_attr, sw.get());
        !res) {
      return res;
    }

    // Old-style MRGFLD SDS using OBJECT="MRGFLD_Quoted" inside MergedFields.
    int32_t mdims[2] = {2, 2};
    std::array<int16_t, 4> mvals = {11, 22, 33, 44};
    if (auto res =
            AddMergedSdsToVgroup(sd_id, q_data.get(), "MRGFLD_Quoted",
                                 DFNT_INT16, 2, mdims, mvals.data(), {0}, {2});
        !res) {
      return res;
    }

    constexpr std::string_view kStructMeta =
        "GROUP=SwathStructure\n"
        "\tGROUP=\"SwathQuoted\"\n"
        "\t\tGROUP=Dimension\n"
        "\t\t\tOBJECT=\"Dimension_1\"\n"
        "\t\t\t\tDimensionName=\"QDim\"\n"
        "\t\t\t\tSize=2\n"
        "\t\t\tEND_OBJECT=\"Dimension_1\"\n"
        "\t\tEND_GROUP=Dimension\n"
        "\t\tGROUP=DimensionMap\n"
        "\t\t\tOBJECT=\"DimensionMap_1\"\n"
        "\t\t\t\tGeoDimension=\"QGeo\"\n"
        "\t\t\t\tDataDimension=\"QData\"\n"
        "\t\t\t\tOffset=0\n"
        "\t\t\t\tIncrement=1\n"
        "\t\t\tEND_OBJECT=\"DimensionMap_1\"\n"
        "\t\tEND_GROUP=DimensionMap\n"
        "\t\tGROUP=IndexDimensionMap\n"
        "\t\t\tOBJECT=\"IndexDimensionMap_1\"\n"
        "\t\t\t\tGeoDimension=\"QIdxG\"\n"
        "\t\t\t\tDataDimension=\"QIdxD\"\n"
        "\t\t\tEND_OBJECT=\"IndexDimensionMap_1\"\n"
        "\t\tEND_GROUP=IndexDimensionMap\n"
        "\t\tGROUP=GeoField\n"
        "\t\t\tOBJECT=\"GeoField_1\"\n"
        "\t\t\t\tGeoFieldName=\"QGeoFld\"\n"
        "\t\t\t\tDataType=DFNT_FLOAT32\n"
        "\t\t\t\tDimList=(\"QDim\")\n"
        "\t\t\tEND_OBJECT=\"GeoField_1\"\n"
        "\t\tEND_GROUP=GeoField\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=\"DataField_1\"\n"
        "\t\t\t\tDataFieldName=\"QDataFld\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"QDim\",\"QDim\")\n"
        "\t\t\tEND_OBJECT=\"DataField_1\"\n"
        "\t\tEND_GROUP=DataField\n"
        "\t\tGROUP=MergedFields\n"
        "\t\t\tOBJECT=\"MRGFLD_Quoted\"\n"
        "\t\t\t\tFieldList=(\"QDataFld\")\n"
        "\t\t\tEND_OBJECT=\"MRGFLD_Quoted\"\n"
        "\t\tEND_GROUP=MergedFields\n"
        "\tEND_GROUP=\"SwathQuoted\"\n"
        "END_GROUP=SwathStructure\n"
        "GROUP=GridStructure\nEND_GROUP=GridStructure\n"
        "GROUP=PointStructure\nEND_GROUP=PointStructure\n";

    if (!SetSdCharAttr(sd_id, "StructMetadata.0", kStructMeta)) {
      return testing::AssertionFailure()
             << "SetSdCharAttr(StructMetadata.0) failed";
    }
  }
  if (!ShortenCdfVgroupName(path)) {
    return testing::AssertionFailure() << "ShortenCdfVgroupName failed";
  }
  return testing::AssertionSuccess();
}

testing::AssertionResult CreateBadFieldSwathFile(const std::string& path) {
  {
    ScopedEhFile fid(EHopen(path.c_str(), DFACC_CREATE));
    if (!fid) {
      return testing::AssertionFailure() << "EHopen failed for " << path;
    }
    int32_t hdf_fid = -1;
    int32_t sd_id = -1;
    if (EHidinfo(fid.get(), &hdf_fid, &sd_id) != 0) {
      return testing::AssertionFailure() << "EHidinfo failed";
    }

    for (const char* sname : {"SwNoType", "SwNoDim"}) {
      ScopedVgroup sw;
      ScopedVgroup gf;
      ScopedVgroup df;
      ScopedVgroup af;
      if (auto res = CreateNamedVgroup(hdf_fid, sname, "SWATH", &sw); !res) {
        return res;
      }
      if (auto res = CreateNamedVgroup(hdf_fid, "Geolocation Fields",
                                       "SWATH Vgroup", &gf, sw.get());
          !res) {
        return res;
      }
      if (auto res = CreateNamedVgroup(hdf_fid, "Data Fields", "SWATH Vgroup",
                                       &df, sw.get());
          !res) {
        return res;
      }
      if (auto res = CreateNamedVgroup(hdf_fid, "Swath Attributes",
                                       "SWATH Vgroup", &af, sw.get());
          !res) {
        return res;
      }
      std::array<int16_t, 4> vals{};
      int32_t dims[1] = {4};
      if (auto res = AddSdsToVgroup(sd_id, df.get(), "BadFld", DFNT_INT16, 1,
                                    dims, vals.data());
          !res) {
        return res;
      }
    }

    constexpr std::string_view kMeta =
        "GROUP=SwathStructure\n"
        "\tGROUP=SWATH_1\n"
        "\t\tSwathName=\"SwNoType\"\n"
        "\t\tGROUP=Dimension\n"
        "\t\t\tOBJECT=Dimension_1\n"
        "\t\t\t\tDimensionName=\"Track\"\n"
        "\t\t\t\tSize=4\n"
        "\t\t\tEND_OBJECT=Dimension_1\n"
        "\t\tEND_GROUP=Dimension\n"
        "\t\tGROUP=GeoField\n"
        "\t\tEND_GROUP=GeoField\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=DataField_1\n"
        "\t\t\t\tDataFieldName=\"BadFld\"\n"
        "\t\t\t\tDimList=(\"Track\")\n"
        "\t\t\tEND_OBJECT=DataField_1\n"
        "\t\tEND_GROUP=DataField\n"
        "\tEND_GROUP=SWATH_1\n"
        "\tGROUP=SWATH_2\n"
        "\t\tSwathName=\"SwNoDim\"\n"
        "\t\tGROUP=GeoField\n"
        "\t\tEND_GROUP=GeoField\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=DataField_1\n"
        "\t\t\t\tDataFieldName=\"BadFld\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\tEND_OBJECT=DataField_1\n"
        "\t\tEND_GROUP=DataField\n"
        "\tEND_GROUP=SWATH_2\n"
        "END_GROUP=SwathStructure\n"
        "GROUP=GridStructure\nEND_GROUP=GridStructure\n"
        "GROUP=PointStructure\nEND_GROUP=PointStructure\n";
    if (!SetSdCharAttr(sd_id, "StructMetadata.0", kMeta)) {
      return testing::AssertionFailure()
             << "SetSdCharAttr(StructMetadata.0) failed";
    }
  }
  if (!ShortenCdfVgroupName(path)) {
    return testing::AssertionFailure() << "ShortenCdfVgroupName failed";
  }
  return testing::AssertionSuccess();
}

TEST(SwApiTest, OpenAttachDetachAndMaxSwaths) {
  ScopedTempFile path(MakeUniqueTempFilePath("sw_attach"));
  ASSERT_TRUE(CreateRichSwathFile(path.path()));

  int32_t sw_bufsize = 0;
  EXPECT_EQ(2, SWinqswath(path.c_str(), nullptr, &sw_bufsize));
  std::string sw_names(sw_bufsize + 1, '\0');
  EXPECT_EQ(2, SWinqswath(path.c_str(), sw_names.data(), &sw_bufsize));
  EXPECT_STREQ("SwathMain,SwathEmpty", sw_names.c_str());
  EXPECT_EQ(0, SWinqswath("/nonexistent_hdfeos_dir/missing.hdf", nullptr,
                          &sw_bufsize));

  // Verify DFACC_RDWR open/attach in addition to DFACC_READ.
  {
    ScopedSwFile rw_fid(SWopen(path.c_str(), DFACC_RDWR));
    ASSERT_TRUE(rw_fid);
    ScopedSwath rw_sw(SWattach(rw_fid.get(), "SwathMain"));
    ASSERT_TRUE(rw_sw);
    EXPECT_EQ(4, SWdiminfo(rw_sw.get(), "GeoTrack"));
  }

  ScopedSwFile fid(SWopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);

  // Missing swath fails.
  EXPECT_EQ(-1, SWattach(fid.get(), "NoSuchSwath"));

  // Invalid swathID handling across inquiry/detach helpers.
  EXPECT_EQ(-1, SWdiminfo(-1, "GeoTrack"));
  EXPECT_EQ(-1, SWdetach(-1));

  // Attach NSWATH = 200 swaths, verify 201st fails, then detach via RAII.
  {
    std::vector<ScopedSwath> handles;
    handles.reserve(200);
    for (int i = 0; i < 200; ++i) {
      handles.emplace_back(SWattach(fid.get(), "SwathMain"));
      ASSERT_TRUE(handles.back()) << "Failed at attach index " << i;
    }
    EXPECT_EQ(-1, SWattach(fid.get(), "SwathMain"));
  }

  // After detaching one slot, inactive swathID fails SWdiminfo cleanly while
  // another attached handle stays active.
  ScopedSwath active(SWattach(fid.get(), "SwathMain"));
  ScopedSwath temp(SWattach(fid.get(), "SwathMain"));
  ASSERT_TRUE(active);
  ASSERT_TRUE(temp);
  const int32_t detached_id = temp.Release();
  EXPECT_EQ(0, SWdetach(detached_id));
  EXPECT_EQ(-1, SWdiminfo(detached_id, "GeoTrack"));
  EXPECT_EQ(4, SWdiminfo(active.get(), "GeoTrack"));
}

TEST(SwApiTest, DimensionsMapsCompAndGeoMapInfo) {
  ScopedTempFile path(MakeUniqueTempFilePath("sw_dimmap"));
  ASSERT_TRUE(CreateRichSwathFile(path.path()));

  ScopedSwFile fid(SWopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedSwath sw(SWattach(fid.get(), "SwathMain"));
  ASSERT_TRUE(sw);

  // SWdiminfo
  EXPECT_EQ(4, SWdiminfo(sw.get(), "GeoTrack"));
  EXPECT_EQ(-1, SWdiminfo(sw.get(), "NoSizeDim"));
  EXPECT_EQ(-1, SWdiminfo(sw.get(), "MissingDim"));

  // SWmapinfo (including genuinely missing Offset and missing Increment)
  int32_t off = -1;
  int32_t inc = -1;
  EXPECT_EQ(0, SWmapinfo(sw.get(), "GeoTrack", "DataTrack", &off, &inc));
  EXPECT_EQ(0, off);
  EXPECT_EQ(2, inc);
  EXPECT_EQ(-1, SWmapinfo(sw.get(), "NoOffsetGeo", "NoOffsetData", &off, &inc));
  EXPECT_EQ(-1, SWmapinfo(sw.get(), "NoIncGeo", "NoIncData", &off, &inc));
  EXPECT_EQ(-1, SWmapinfo(sw.get(), "MissingG", "MissingD", &off, &inc));

  // SWidxmapinfo
  std::array<int32_t, 3> idx_buf{};
  EXPECT_EQ(3, SWidxmapinfo(sw.get(), "IdxGeo", "IdxData", idx_buf.data()));
  EXPECT_EQ((std::array<int32_t, 3>{0, 2, 4}), idx_buf);
  EXPECT_EQ(-1, SWidxmapinfo(sw.get(), "MissingIdxGeo", "MissingIdxData",
                             idx_buf.data()));
  EXPECT_EQ(-1, SWidxmapinfo(sw.get(), "NoSuchG", "NoSuchD", idx_buf.data()));

  // SWgeomapinfo
  EXPECT_EQ(0, SWgeomapinfo(sw.get(), "GeoXtrack"));
  EXPECT_EQ(1, SWgeomapinfo(sw.get(), "GeoTrack"));
  EXPECT_EQ(2, SWgeomapinfo(sw.get(), "IdxGeo"));
  EXPECT_EQ(3, SWgeomapinfo(sw.get(), "BothGeo"));
  EXPECT_EQ(-1, SWgeomapinfo(-1, "GeoTrack"));

  // SWcompinfo across all compression types + error cases
  int32_t compcode = -1;
  std::array<intn, 5> compparm{};
  EXPECT_EQ(0, SWcompinfo(sw.get(), "Latitude", &compcode, compparm.data()));
  EXPECT_EQ(HDFE_COMP_NONE, compcode);
  EXPECT_EQ(0, SWcompinfo(sw.get(), "TempRle", &compcode, compparm.data()));
  EXPECT_EQ(HDFE_COMP_RLE, compcode);
  EXPECT_EQ(0, SWcompinfo(sw.get(), "RadNbit", &compcode, compparm.data()));
  EXPECT_EQ(HDFE_COMP_NBIT, compcode);
  EXPECT_EQ(16, compparm[3]);
  EXPECT_EQ(0, SWcompinfo(sw.get(), "RadSkp", &compcode, compparm.data()));
  EXPECT_EQ(HDFE_COMP_SKPHUFF, compcode);
  EXPECT_EQ(0, SWcompinfo(sw.get(), "RadDeflate", &compcode, compparm.data()));
  EXPECT_EQ(HDFE_COMP_DEFLATE, compcode);
  EXPECT_EQ(5, compparm[0]);
  EXPECT_EQ(-1,
            SWcompinfo(sw.get(), "CompBadNbit", &compcode, compparm.data()));
  EXPECT_EQ(0, SWcompinfo(sw.get(), "CompBadSkp", &compcode, compparm.data()));
  EXPECT_EQ(HDFE_COMP_SKPHUFF, compcode);
  EXPECT_EQ(-1, SWcompinfo(sw.get(), "CompBadDef", &compcode, compparm.data()));
  EXPECT_EQ(0,
            SWcompinfo(sw.get(), "MissingField", &compcode, compparm.data()));
  EXPECT_EQ(0, SWcompinfo(sw.get(), "RadDeflate", nullptr, nullptr));
}

TEST(SwApiTest, InquiriesAndNentries) {
  ScopedTempFile path(MakeUniqueTempFilePath("sw_inq"));
  ASSERT_TRUE(CreateRichSwathFile(path.path()));

  ScopedSwFile fid(SWopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedSwath sw(SWattach(fid.get(), "SwathMain"));
  ASSERT_TRUE(sw);

  // SWnentries for all entry codes + invalid entry code + invalid swathID.
  int32_t strbufsize = 0;
  EXPECT_EQ(9, SWnentries(sw.get(), HDFE_NENTDIM, &strbufsize));
  EXPECT_GT(strbufsize, 0);
  EXPECT_EQ(4, SWnentries(sw.get(), HDFE_NENTMAP, &strbufsize));
  EXPECT_EQ(3, SWnentries(sw.get(), HDFE_NENTIMAP, &strbufsize));
  EXPECT_EQ(2, SWnentries(sw.get(), HDFE_NENTGFLD, &strbufsize));
  EXPECT_EQ(13, SWnentries(sw.get(), HDFE_NENTDFLD, &strbufsize));
  EXPECT_EQ(0, SWnentries(sw.get(), 99, &strbufsize));
  EXPECT_EQ(-1, SWnentries(-1, HDFE_NENTDIM, &strbufsize));

  // SWinqdims (SWinqdims(nullptr, dims) loops infinitely upstream).
  std::array<int32_t, 16> dims{};
  std::string dimnames(256, '\0');
  EXPECT_EQ(9, SWinqdims(sw.get(), dimnames.data(), dims.data()));
  EXPECT_STREQ(
      "GeoTrack,GeoXtrack,DataTrack,DataXtrack,IdxGeo,IdxData,AppendDim,"
      "BothGeo,NoSizeDim",
      dimnames.c_str());
  EXPECT_EQ(4, dims[0]);
  EXPECT_EQ(6, dims[1]);
  EXPECT_EQ(0, dims[6]);
  // Missing Size= leaves dims[8] untouched at its initialized 0 value.
  EXPECT_EQ(0, dims[8]);
  EXPECT_EQ(9, SWinqdims(sw.get(), dimnames.data(), nullptr));
  EXPECT_EQ(0, SWinqdims(sw.get(), nullptr, nullptr));
  EXPECT_EQ(-1, SWinqdims(-1, dimnames.data(), dims.data()));

  // SWinqmaps increments nmaps even when Offset/Increment are omitted in an
  // entry, so it returns 4 here. Do not call SWinqmaps(nullptr, offs, incs)
  // when the last DimensionMap omits both Offset= and Increment=, as
  // metaptrs[0] fails to advance and loops infinitely upstream; that
  // dimmap == nullptr path is tested cleanly in QuotedOdlSwath.
  std::string maps(256, '\0');
  std::array<int32_t, 8> offs{};
  std::array<int32_t, 8> incs{};
  EXPECT_EQ(4, SWinqmaps(sw.get(), maps.data(), offs.data(), incs.data()));
  EXPECT_STREQ(
      "GeoTrack/DataTrack,BothGeo/DataTrack,NoIncGeo/NoIncData,"
      "NoOffsetGeo/NoOffsetData",
      maps.c_str());
  EXPECT_EQ(0, offs[0]);
  EXPECT_EQ(2, incs[0]);
  EXPECT_EQ(1, offs[1]);
  EXPECT_EQ(1, incs[1]);
  EXPECT_EQ(0, offs[2]);
  EXPECT_EQ(0, incs[2]);
  EXPECT_EQ(0, SWinqmaps(sw.get(), nullptr, nullptr, nullptr));
  EXPECT_EQ(-1, SWinqmaps(-1, maps.data(), offs.data(), incs.data()));

  // SWinqidxmaps (SWinqidxmaps(nullptr, idxsizes) loops infinitely upstream).
  // BothGeo has size 3 in Dimension metadata, while MissingIdxGeo has no
  // Dimension entry (-1).
  std::string idxmaps(256, '\0');
  std::array<int32_t, 8> idxsizes{};
  EXPECT_EQ(3, SWinqidxmaps(sw.get(), idxmaps.data(), idxsizes.data()));
  EXPECT_STREQ("IdxGeo/IdxData,BothGeo/IdxData,MissingIdxGeo/MissingIdxData",
               idxmaps.c_str());
  EXPECT_EQ(3, idxsizes[0]);
  EXPECT_EQ(3, idxsizes[1]);
  EXPECT_EQ(-1, idxsizes[2]);
  EXPECT_EQ(3, SWinqidxmaps(sw.get(), idxmaps.data(), nullptr));
  EXPECT_EQ(0, SWinqidxmaps(sw.get(), nullptr, nullptr));
  EXPECT_EQ(-1, SWinqidxmaps(-1, idxmaps.data(), idxsizes.data()));

  // SWinqgeofields
  std::string geolist(256, '\0');
  std::array<int32_t, 16> ranks{};
  std::array<int32_t, 16> nts{};
  EXPECT_EQ(2,
            SWinqgeofields(sw.get(), geolist.data(), ranks.data(), nts.data()));
  EXPECT_STREQ("Latitude,Lon1D", geolist.c_str());
  EXPECT_EQ(2, ranks[0]);
  EXPECT_EQ(DFNT_FLOAT32, nts[0]);
  EXPECT_EQ(1, ranks[1]);
  EXPECT_EQ(DFNT_FLOAT32, nts[1]);
  EXPECT_EQ(2, SWinqgeofields(sw.get(), nullptr, ranks.data(), nullptr));
  EXPECT_EQ(0, SWinqgeofields(sw.get(), nullptr, nullptr, nullptr));
  EXPECT_EQ(-1, SWinqgeofields(-1, geolist.data(), ranks.data(), nts.data()));

  // SWinqdatafields
  std::string datalist(512, '\0');
  EXPECT_EQ(
      13, SWinqdatafields(sw.get(), datalist.data(), ranks.data(), nts.data()));
  EXPECT_THAT(datalist.c_str(), StartsWith("TempRle,RadNbit,"));
  EXPECT_THAT(datalist.c_str(), HasSubstr(",Band2D,Band3D"));
  EXPECT_EQ(2, ranks[0]);
  EXPECT_EQ(DFNT_INT16, nts[0]);
  EXPECT_EQ(3, ranks[12]);
  EXPECT_EQ(DFNT_INT16, nts[12]);
  EXPECT_EQ(13, SWinqdatafields(sw.get(), nullptr, ranks.data(), nullptr));
  EXPECT_EQ(0, SWinqdatafields(sw.get(), nullptr, nullptr, nullptr));
  EXPECT_EQ(-1, SWinqdatafields(-1, datalist.data(), ranks.data(), nts.data()));
}

TEST(SwApiTest, QuotedOdlSwath) {
  ScopedTempFile q_path(MakeUniqueTempFilePath("sw_quoted"));
  ASSERT_TRUE(CreateQuotedSwathFile(q_path.path()));

  ScopedSwFile q_fid(SWopen(q_path.c_str(), DFACC_READ));
  ASSERT_TRUE(q_fid);
  ScopedSwath sw(SWattach(q_fid.get(), "SwathQuoted"));
  ASSERT_TRUE(sw);

  int32_t strbufsize = 0;
  EXPECT_EQ(1, SWnentries(sw.get(), HDFE_NENTDIM, &strbufsize));
  EXPECT_EQ(1, SWnentries(sw.get(), HDFE_NENTMAP, &strbufsize));
  EXPECT_EQ(1, SWnentries(sw.get(), HDFE_NENTIMAP, &strbufsize));
  EXPECT_EQ(1, SWnentries(sw.get(), HDFE_NENTGFLD, &strbufsize));
  EXPECT_EQ(1, SWnentries(sw.get(), HDFE_NENTDFLD, &strbufsize));

  // Quoted ODL swath: GROUP="SwathQuoted" sets metaflag, so SWinqdims,
  // SWinqgeofields, and SWinqdatafields return the OBJECT names.
  std::string buf(128, '\0');
  std::array<int32_t, 4> dims{};
  EXPECT_EQ(1, SWinqdims(sw.get(), buf.data(), dims.data()));
  EXPECT_STREQ("Dimension_1", buf.c_str());
  EXPECT_EQ(2, dims[0]);

  std::array<int32_t, 4> offs{};
  std::array<int32_t, 4> incs{};
  EXPECT_EQ(1, SWinqmaps(sw.get(), buf.data(), offs.data(), incs.data()));
  EXPECT_STREQ("QGeo/QData", buf.c_str());
  EXPECT_EQ(0, offs[0]);
  EXPECT_EQ(1, incs[0]);
  // Test dimmap == nullptr with non-NULL offset/increment arrays safely here.
  offs.fill(-1);
  incs.fill(-1);
  EXPECT_EQ(1, SWinqmaps(sw.get(), nullptr, offs.data(), incs.data()));
  EXPECT_EQ(0, offs[0]);
  EXPECT_EQ(1, incs[0]);

  EXPECT_EQ(1, SWinqidxmaps(sw.get(), buf.data(), dims.data()));
  EXPECT_STREQ("QIdxG/QIdxD", buf.c_str());

  std::array<int32_t, 4> ranks{};
  std::array<int32_t, 4> nts{};
  EXPECT_EQ(1, SWinqgeofields(sw.get(), buf.data(), ranks.data(), nts.data()));
  EXPECT_STREQ("GeoField_1", buf.c_str());
  EXPECT_EQ(1, ranks[0]);
  EXPECT_EQ(DFNT_FLOAT32, nts[0]);

  EXPECT_EQ(1, SWinqdatafields(sw.get(), buf.data(), ranks.data(), nts.data()));
  EXPECT_STREQ("DataField_1", buf.c_str());
  EXPECT_EQ(2, ranks[0]);
  EXPECT_EQ(DFNT_INT16, nts[0]);

  // TODO: b/335317901 - Upstream 3e04c03856 (backported in cl/1032768076)
  // checks FieldList for outer '"' instead of '('...')' in SWSDfldsrch(),
  // breaking MergedFields lookup. Restore positive read ({11, 22, 33, 44})
  // once SWapi.c is fixed.
  std::array<int16_t, 4> qmrg{};
  EXPECT_EQ(-1, SWreadfield(sw.get(), "QDataFld", nullptr, nullptr, nullptr,
                            qmrg.data()));
}

TEST(SwApiTest, FieldInfoAndReadField) {
  ScopedTempFile path(MakeUniqueTempFilePath("sw_read"));
  ASSERT_TRUE(CreateRichSwathFile(path.path()));

  ScopedSwFile fid(SWopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedSwath sw(SWattach(fid.get(), "SwathMain"));
  ASSERT_TRUE(sw);

  // SWfieldinfo on GeoField, DataField, error fields, and appendable dims.
  int32_t rank = 0;
  std::array<int32_t, 8> dims{};
  int32_t nt = 0;
  char dimlist[128] = {};
  EXPECT_EQ(0, SWfieldinfo(sw.get(), "Latitude", &rank, dims.data(), &nt,
                           dimlist, sizeof(dimlist)));
  EXPECT_EQ(2, rank);
  EXPECT_EQ(4, dims[0]);
  EXPECT_EQ(6, dims[1]);
  EXPECT_EQ(DFNT_FLOAT32, nt);
  EXPECT_STREQ("GeoTrack,GeoXtrack", dimlist);

  EXPECT_EQ(-1, SWfieldinfo(sw.get(), "MissingField", &rank, dims.data(), &nt,
                            dimlist, sizeof(dimlist)));

  EXPECT_EQ(0, SWfieldinfo(sw.get(), "AppendSds", &rank, dims.data(), &nt,
                           dimlist, sizeof(dimlist)));
  EXPECT_EQ(2, rank);
  EXPECT_EQ(3, dims[0]);
  EXPECT_EQ(6, dims[1]);
  EXPECT_STREQ("AppendDim,GeoXtrack", dimlist);

  EXPECT_EQ(0, SWfieldinfo(sw.get(), "AppendVdata", &rank, dims.data(), &nt,
                           dimlist, sizeof(dimlist)));
  EXPECT_EQ(1, rank);
  EXPECT_EQ(3, dims[0]);
  EXPECT_STREQ("AppendDim", dimlist);

  EXPECT_EQ(0, SWfieldinfo(sw.get(), "DummyAppendVdata", &rank, dims.data(),
                           &nt, dimlist, sizeof(dimlist)));
  EXPECT_EQ(1, rank);
  EXPECT_EQ(0, dims[0]);

  // SWreadfield: SDS GeoField (full NULL start/stride/edge and subsetted).
  std::array<float32, 24> lat_full{};
  EXPECT_EQ(0, SWreadfield(sw.get(), "Latitude", nullptr, nullptr, nullptr,
                           lat_full.data()));
  EXPECT_FLOAT_EQ(30.0f, lat_full[0]);
  EXPECT_FLOAT_EQ(30.0f + 0.5f * 23.0f, lat_full[23]);

  std::array<int32_t, 2> start = {1, 0};
  std::array<int32_t, 2> stride = {2, 2};
  std::array<int32_t, 2> edge = {2, 3};
  std::array<float32, 6> lat_sub{};
  EXPECT_EQ(0, SWreadfield(sw.get(), "Latitude", start.data(), stride.data(),
                           edge.data(), lat_sub.data()));
  EXPECT_EQ((std::array<float32, 6>{33.0f, 34.0f, 35.0f, 39.0f, 40.0f, 41.0f}),
            lat_sub);

  // SWreadfield: 1D Vdata in Geolocation Fields and Data Fields (full &
  // subset).
  std::array<float32, 4> lon_buf{};
  EXPECT_EQ(0, SWreadfield(sw.get(), "Lon1D", nullptr, nullptr, nullptr,
                           lon_buf.data()));
  EXPECT_EQ((std::array<float32, 4>{-120.0f, -119.5f, -119.0f, -118.5f}),
            lon_buf);

  std::array<int32_t, 4> vec_buf{};
  EXPECT_EQ(0, SWreadfield(sw.get(), "Vec1D", nullptr, nullptr, nullptr,
                           vec_buf.data()));
  EXPECT_EQ((std::array<int32_t, 4>{10, 20, 30, 40}), vec_buf);
  int32_t s1 = 0;
  int32_t st1 = 2;
  int32_t e1 = 2;
  std::array<int32_t, 2> vec_sub{};
  EXPECT_EQ(0, SWreadfield(sw.get(), "Vec1D", &s1, &st1, &e1, vec_sub.data()));
  EXPECT_EQ((std::array<int32_t, 2>{10, 30}), vec_sub);

  s1 = 1;
  st1 = 1;
  e1 = 2;
  EXPECT_EQ(0, SWreadfield(sw.get(), "Vec1D", &s1, &st1, &e1, vec_sub.data()));
  EXPECT_EQ((std::array<int32_t, 2>{20, 30}), vec_sub);
  EXPECT_EQ(0,
            SWreadfield(sw.get(), "Vec1D", &s1, nullptr, &e1, vec_sub.data()));
  EXPECT_EQ((std::array<int32_t, 2>{20, 30}), vec_sub);

  // SWreadfield on appendable SDS and appendable Vdata.
  std::array<int16_t, 18> app_sds_buf{};
  EXPECT_EQ(0, SWreadfield(sw.get(), "AppendSds", nullptr, nullptr, nullptr,
                           app_sds_buf.data()));
  EXPECT_EQ(1, app_sds_buf[0]);
  EXPECT_EQ(18, app_sds_buf[17]);

  std::array<int32_t, 3> app_vd_buf{};
  EXPECT_EQ(0, SWreadfield(sw.get(), "AppendVdata", nullptr, nullptr, nullptr,
                           app_vd_buf.data()));
  EXPECT_EQ((std::array<int32_t, 3>{77, 88, 99}), app_vd_buf);

  // TODO: b/335317901 - Restore positive SWreadfield checks for merged fields
  // Band2D ({1000..1023} / {1006, 1008, 1010, 1018, 1020, 1022}) and Band3D
  // ({2000..2071} / {2030, 2033, 2042, 2045, 2054, 2057, 2066, 2069}) once
  // SWSDfldsrch() FieldList '('...')' stripping is fixed in SWapi.c.
  std::array<int16_t, 24> band2d{};
  EXPECT_EQ(-1, SWreadfield(sw.get(), "Band2D", nullptr, nullptr, nullptr,
                            band2d.data()));

  std::array<int16_t, 6> band2d_sub{};
  EXPECT_EQ(-1, SWreadfield(sw.get(), "Band2D", start.data(), stride.data(),
                            edge.data(), band2d_sub.data()));

  std::array<int16_t, 3 * 4 * 6> band3d{};
  EXPECT_EQ(-1, SWreadfield(sw.get(), "Band3D", nullptr, nullptr, nullptr,
                            band3d.data()));

  std::array<int32_t, 3> start3 = {1, 1, 0};
  std::array<int32_t, 3> stride3 = {1, 2, 3};
  std::array<int32_t, 3> edge3 = {2, 2, 2};
  std::array<int16_t, 8> band3d_sub{};
  EXPECT_EQ(-1, SWreadfield(sw.get(), "Band3D", start3.data(), stride3.data(),
                            edge3.data(), band3d_sub.data()));

  EXPECT_EQ(-1, SWreadfield(sw.get(), "NoSuchField", nullptr, nullptr, nullptr,
                            band2d.data()));
}

TEST(SwApiTest, AttributesFillValueAndSdid) {
  ScopedTempFile path(MakeUniqueTempFilePath("sw_attr"));
  ASSERT_TRUE(CreateRichSwathFile(path.path()));

  ScopedSwFile fid(SWopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedSwath sw(SWattach(fid.get(), "SwathMain"));
  ASSERT_TRUE(sw);

  // SWgetfillvalue on SDS, 1D Vdata, fields with no fill value, and missing.
  float32 lat_fv = 0.0f;
  EXPECT_EQ(0, SWgetfillvalue(sw.get(), "Latitude", &lat_fv));
  EXPECT_FLOAT_EQ(-999.0f, lat_fv);
  int32_t vec_fv = 0;
  EXPECT_EQ(0, SWgetfillvalue(sw.get(), "Vec1D", &vec_fv));
  EXPECT_EQ(-111, vec_fv);
  float32 lon_fv = 0.0f;
  EXPECT_EQ(-1, SWgetfillvalue(sw.get(), "Lon1D", &lon_fv));
  int16_t band_fv = 0;
  EXPECT_EQ(-1, SWgetfillvalue(sw.get(), "Band2D", &band_fv));
  EXPECT_EQ(-1, SWgetfillvalue(sw.get(), "NoSuchField", &vec_fv));

  // Attributes: SWattrinfo, SWreadattr, SWinqattrs
  int32_t attr_nt = 0;
  int32_t attr_cnt = 0;
  EXPECT_EQ(0, SWattrinfo(sw.get(), "SwathScale", &attr_nt, &attr_cnt));
  EXPECT_EQ(DFNT_FLOAT32, attr_nt);
  EXPECT_EQ(2 * DFKNTsize(DFNT_FLOAT32), attr_cnt);
  EXPECT_EQ(-1, SWattrinfo(sw.get(), "MissingAttr", &attr_nt, &attr_cnt));

  std::array<float32, 2> attr_vals{};
  EXPECT_EQ(0, SWreadattr(sw.get(), "SwathScale", attr_vals.data()));
  EXPECT_FLOAT_EQ(1.5f, attr_vals[0]);
  EXPECT_FLOAT_EQ(2.5f, attr_vals[1]);
  EXPECT_EQ(-1, SWreadattr(sw.get(), "MissingAttr", attr_vals.data()));

  int32_t attr_bufsz = 0;
  EXPECT_EQ(1, SWinqattrs(sw.get(), nullptr, &attr_bufsz));
  std::string attr_names(attr_bufsz + 1, '\0');
  EXPECT_EQ(1, SWinqattrs(sw.get(), attr_names.data(), &attr_bufsz));
  EXPECT_STREQ("SwathScale", attr_names.c_str());

  // SWsdid: valid SDS, missing field, and invalid swath ID.
  int32_t sds_id = -1;
  EXPECT_EQ(0, SWsdid(sw.get(), "TempRle", &sds_id));
  EXPECT_NE(-1, sds_id);
  EXPECT_EQ(-1, SWsdid(sw.get(), "NoSuchField", &sds_id));
  EXPECT_EQ(-1, SWsdid(-1, "TempRle", &sds_id));
}

TEST(SwApiTest, FieldInfoFailsWhenDataTypeOrDimListMissing) {
  ScopedTempFile path(MakeUniqueTempFilePath("sw_badfld"));
  ASSERT_TRUE(CreateBadFieldSwathFile(path.path()));

  ScopedSwFile fid(SWopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedSwath sw_notype(SWattach(fid.get(), "SwNoType"));
  ScopedSwath sw_nodim(SWattach(fid.get(), "SwNoDim"));
  ASSERT_TRUE(sw_notype);
  ASSERT_TRUE(sw_nodim);

  int32_t rank = -1;
  std::array<int32_t, 8> dims{};
  int32_t nt = -1;
  char dimlist[64] = {};
  EXPECT_EQ(-1, SWfieldinfo(sw_notype.get(), "BadFld", &rank, dims.data(), &nt,
                            dimlist, sizeof(dimlist)));
  EXPECT_EQ(-1, SWfieldinfo(sw_nodim.get(), "BadFld", &rank, dims.data(), &nt,
                            dimlist, sizeof(dimlist)));
}

// TODO: b/335317901 - Remaining uncovered branches in SWapi.c are swath
// creation, write, and subsetting APIs not used by GDAL's HDF4 reader
// (SWcreate, SWdefdim, SWdefdimmap, SWdefidxmap, SWdefgeofield, SWdefdatafield,
// SWdefcomp, SWwritefield, SWwrrdfield, SWdefboxregion, SWregioninfo,
// SWextractregion, SWX1dcomb), OOM paths, and upstream infinite-loop bugs when
// SWinqdims/SWinqidxmaps are called with NULL names and non-NULL size arrays.

}  // namespace
}  // namespace autotest2
