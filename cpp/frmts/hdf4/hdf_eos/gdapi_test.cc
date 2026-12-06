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

// Unit tests for third_party/gdal/frmts/hdf4/hdf-eos/GDapi.c.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/hdf4/hdf-eos/GDapi.c
//   https://gdal.org/drivers/raster/hdf4.html

#include <array>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/debugging/leak_check.h"
#include "third_party/gdal/autotest2/cpp/frmts/hdf4/hdf_eos/hdfeos_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/port/cpl_error.h"

// clang-format off
#pragma push_macro("FAIL")
#pragma push_macro("SUCCEED")
#undef FAIL
#undef SUCCEED
#include "third_party/hdf4/hdf/src/hdf.h"
#include "third_party/hdf4/hdf/src/hcomp.h"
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

testing::AssertionResult CreateRichGridFile(const std::string& path) {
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

    // Primary GridMain Vgroup hierarchy.
    ScopedVgroup gd1;
    ScopedVgroup gd1_data;
    ScopedVgroup gd1_attr;
    if (auto res = CreateNamedVgroup(hdf_fid, "GridMain", "GRID", &gd1); !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Data Fields", "GRID Vgroup",
                                     &gd1_data, gd1.get());
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Grid Attributes", "GRID Vgroup",
                                     &gd1_attr, gd1.get());
        !res) {
      return res;
    }

    // Helper Vgroups for extra test grids.
    static constexpr auto kExtraGridNames = std::to_array<const char*>({
        "GridUtm",         "GridSpcs",     "GridAlbers",
        "GridDefCorners",  "GridDateline", "GridUr",
        "GridLl",          "GridLr",       "GridUrCorner",
        "GridLlCorner",    "GridLrCorner", "GridPsNorth",
        "GridPsSouth",     "GridPsPosLon", "GridLamazNorth",
        "GridLamazSouth",  "GridLamazEq",  "GridLamazPosLon",
        "GridBceaDef",     "GridCea",      "GridGood",
        "GridIsinus",      "GridIsinus1",  "GridIsinusPosLon",
        "GridBadNoProj",   "GridBadNoX",   "GridBadNoY",
        "GridBadNoUl",     "GridBadNoLr",  "GridBadUtmZone",
        "GridBadProjParm", "GridEmpty",
    });
    for (const char* gname : kExtraGridNames) {
      ScopedVgroup vg;
      ScopedVgroup df_vg;
      ScopedVgroup at_vg;
      if (auto res = CreateNamedVgroup(hdf_fid, gname, "GRID", &vg); !res) {
        return res;
      }
      if (auto res = CreateNamedVgroup(hdf_fid, "Data Fields", "GRID Vgroup",
                                       &df_vg, vg.get());
          !res) {
        return res;
      }
      const std::string_view gname_sv(gname);
      if (gname_sv == "GridUr" || gname_sv == "GridLl" ||
          gname_sv == "GridLr") {
        int32_t pdims[2] = {10, 10};
        std::array<int16_t, 100> pvals{};
        std::iota(pvals.begin(), pvals.end(), static_cast<int16_t>(1));
        if (auto res = AddSdsToVgroup(sd_id, df_vg.get(), "Pix", DFNT_INT16, 2,
                                      pdims, pvals.data());
            !res) {
          return res;
        }
      }
      if (auto res = CreateNamedVgroup(hdf_fid, "Grid Attributes",
                                       "GRID Vgroup", &at_vg, vg.get());
          !res) {
        return res;
      }
    }

    // 2D Untiled SDS [4 x 6] with fill value (_FV_Elev attribute in Grid
    // Attributes)
    int32_t dims2d[2] = {4, 6};
    std::array<int16_t, 24> grid2d{};
    std::iota(grid2d.begin(), grid2d.end(), static_cast<int16_t>(10));
    int16_t fv = -9999;
    if (auto res = AddSdsToVgroup(sd_id, gd1_data.get(), "Elev", DFNT_INT16, 2,
                                  dims2d, grid2d.data(), &fv);
        !res) {
      return res;
    }
    if (EHattr(hdf_fid, gd1_attr.get(), "_FV_Elev", DFNT_INT16, 1, "w", &fv) !=
        0) {
      return testing::AssertionFailure() << "EHattr(_FV_Elev) failed";
    }

    // 3D Untiled SDS [2 x 4 x 6] (no fill value attached)
    {
      int32_t dims3d[3] = {2, 4, 6};
      std::array<int16_t, 48> grid3d{};
      std::iota(grid3d.begin(), grid3d.end(), static_cast<int16_t>(100));
      if (auto res = AddSdsToVgroup(sd_id, gd1_data.get(), "Stack3D",
                                    DFNT_INT16, 3, dims3d, grid3d.data());
          !res) {
        return res;
      }
    }

    // Appendable SDS [3 x 6] with SD_UNLIMITED
    {
      int32_t unlim_dims[2] = {SD_UNLIMITED, 6};
      ScopedSds sds(SDcreate(sd_id, "AppendGrid", DFNT_INT16, 2, unlim_dims));
      if (!sds) {
        return testing::AssertionFailure() << "SDcreate(AppendGrid) failed";
      }
      std::array<int16_t, 18> app{};
      std::iota(app.begin(), app.end(), static_cast<int16_t>(5));
      int32_t start[2] = {0, 0};
      int32_t edges[2] = {3, 6};
      if (SDwritedata(sds.get(), start, nullptr, edges, app.data()) == -1) {
        return testing::AssertionFailure() << "SDwritedata(AppendGrid) failed";
      }
      const int32_t ref = SDidtoref(sds.get());
      if (ref == -1 || Vaddtagref(gd1_data.get(), DFTAG_NDG, ref) == -1) {
        return testing::AssertionFailure() << "Attaching AppendGrid failed";
      }
    }

    // Tiled SDS [4 x 6] with 2x3 chunks (HDF_CHUNK)
    {
      ScopedSds sds(SDcreate(sd_id, "TiledPlain", DFNT_INT32, 2, dims2d));
      if (!sds) {
        return testing::AssertionFailure() << "SDcreate(TiledPlain) failed";
      }
      HDF_CHUNK_DEF cdef{};
      cdef.chunk_lengths[0] = 2;
      cdef.chunk_lengths[1] = 3;
      if (SDsetchunk(sds.get(), cdef, HDF_CHUNK) == -1) {
        return testing::AssertionFailure() << "SDsetchunk(TiledPlain) failed";
      }
      std::array<int32_t, 6> tile00 = {1, 2, 3, 4, 5, 6};
      std::array<int32_t, 6> tile11 = {10, 20, 30, 40, 50, 60};
      int32_t origin00[2] = {0, 0};
      int32_t origin11[2] = {1, 1};
      if (SDwritechunk(sds.get(), origin00, tile00.data()) == -1 ||
          SDwritechunk(sds.get(), origin11, tile11.data()) == -1) {
        return testing::AssertionFailure() << "SDwritechunk(TiledPlain) failed";
      }
      const int32_t ref = SDidtoref(sds.get());
      if (ref == -1 || Vaddtagref(gd1_data.get(), DFTAG_NDG, ref) == -1) {
        return testing::AssertionFailure() << "Attaching TiledPlain failed";
      }
    }

    // Tiled + compressed SDS [4 x 6] with 2x3 chunks (HDF_CHUNK | HDF_COMP)
    {
      ScopedSds sds(SDcreate(sd_id, "TiledComp", DFNT_INT16, 2, dims2d));
      if (!sds) {
        return testing::AssertionFailure() << "SDcreate(TiledComp) failed";
      }
      HDF_CHUNK_DEF cdef{};
      cdef.comp.chunk_lengths[0] = 2;
      cdef.comp.chunk_lengths[1] = 3;
      cdef.comp.comp_type = COMP_CODE_DEFLATE;
      cdef.comp.cinfo.deflate_setting.level = 5;
      if (SDsetchunk(sds.get(), cdef, HDF_CHUNK | HDF_COMP) == -1) {
        return testing::AssertionFailure() << "SDsetchunk(TiledComp) failed";
      }
      std::array<int16_t, 6> tile01 = {7, 8, 9, 10, 11, 12};
      int32_t origin01[2] = {0, 1};
      if (SDwritechunk(sds.get(), origin01, tile01.data()) == -1) {
        return testing::AssertionFailure() << "SDwritechunk(TiledComp) failed";
      }
      const int32_t ref = SDidtoref(sds.get());
      if (ref == -1 || Vaddtagref(gd1_data.get(), DFTAG_NDG, ref) == -1) {
        return testing::AssertionFailure() << "Attaching TiledComp failed";
      }
    }

    // Merged SDS MRGFLD_Grid [3 x 4 x 6] storing Mrg2D (1 slice at offset 0)
    // and Mrg3D (2 slices at offset 1).
    {
      int32_t mdims[3] = {3, 4, 6};
      std::array<int16_t, 3 * 4 * 6> mvals{};
      for (int i = 0; i < 4 * 6; ++i) {
        mvals[i] = static_cast<int16_t>(500 + i);
      }
      for (int i = 0; i < 2 * 4 * 6; ++i) {
        mvals[4 * 6 + i] = static_cast<int16_t>(700 + i);
      }
      if (auto res = AddMergedSdsToVgroup(sd_id, gd1_data.get(), "MRGFLD_Grid",
                                          DFNT_INT16, 3, mdims, mvals.data(),
                                          {0, 1}, {1, 2});
          !res) {
        return res;
      }
    }

    // Grid attribute (EHattr takes raw HDFfid from EHidinfo).
    std::array<int32_t, 2> gattr = {42, 84};
    if (EHattr(hdf_fid, gd1_attr.get(), "GridAttr", DFNT_INT32, 2, "w",
               gattr.data()) != 0) {
      return testing::AssertionFailure() << "EHattr(GridAttr) failed";
    }

    constexpr std::string_view kStructMeta =
        "GROUP=SwathStructure\nEND_GROUP=SwathStructure\n"
        "GROUP=GridStructure\n"
        "\tGROUP=GRID_1\n"
        "\t\tGridName=\"GridMain\"\n"
        "\t\tXDim=6\n"
        "\t\tYDim=4\n"
        "\t\tUpperLeftPointMtrs=(-120000000.0,45000000.0)\n"
        "\t\tLowerRightMtrs=(-114000000.0,41000000.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\t\tGridOrigin=HDFE_GD_UL\n"
        "\t\tPixelRegistration=HDFE_CORNER\n"
        "\t\tGROUP=Dimension\n"
        "\t\t\tOBJECT=Dimension_1\n"
        "\t\t\t\tDimensionName=\"ZDim\"\n"
        "\t\t\t\tSize=2\n"
        "\t\t\tEND_OBJECT=Dimension_1\n"
        "\t\t\tOBJECT=Dimension_2\n"
        "\t\t\t\tDimensionName=\"AppendDim\"\n"
        "\t\t\t\tSize=0\n"
        "\t\t\tEND_OBJECT=Dimension_2\n"
        "\t\t\tOBJECT=Dimension_3\n"
        "\t\t\t\tDimensionName=\"NoSizeDim\"\n"
        "\t\t\tEND_OBJECT=Dimension_3\n"
        "\t\tEND_GROUP=Dimension\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=DataField_1\n"
        "\t\t\t\tDataFieldName=\"Elev\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_NONE\n"
        "\t\t\t\tTileCode=HDFE_NOTILE\n"
        "\t\t\tEND_OBJECT=DataField_1\n"
        "\t\t\tOBJECT=DataField_2\n"
        "\t\t\t\tDataFieldName=\"Stack3D\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"ZDim\",\"YDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_2\n"
        "\t\t\tOBJECT=DataField_3\n"
        "\t\t\t\tDataFieldName=\"AppendGrid\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"AppendDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_3\n"
        "\t\t\tOBJECT=DataField_4\n"
        "\t\t\t\tDataFieldName=\"TiledPlain\"\n"
        "\t\t\t\tDataType=DFNT_INT32\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tTileCode=HDFE_TILE\n"
        "\t\t\t\tTileDims=(2,3)\n"
        "\t\t\tEND_OBJECT=DataField_4\n"
        "\t\t\tOBJECT=DataField_5\n"
        "\t\t\t\tDataFieldName=\"TiledComp\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_DEFLATE\n"
        "\t\t\t\tDeflateLevel=5\n"
        "\t\t\t\tTileCode=HDFE_TILE\n"
        "\t\t\t\tTileDims=(2,3)\n"
        "\t\t\tEND_OBJECT=DataField_5\n"
        "\t\t\tOBJECT=DataField_6\n"
        "\t\t\t\tDataFieldName=\"CompRle\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_RLE\n"
        "\t\t\tEND_OBJECT=DataField_6\n"
        "\t\t\tOBJECT=DataField_7\n"
        "\t\t\t\tDataFieldName=\"CompNbit\"\n"
        "\t\t\t\tDataType=DFNT_INT32\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_NBIT\n"
        "\t\t\t\tCompressionParams=(0,0,0,12)\n"
        "\t\t\tEND_OBJECT=DataField_7\n"
        "\t\t\tOBJECT=DataField_8\n"
        "\t\t\t\tDataFieldName=\"CompSkp\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_SKPHUFF\n"
        "\t\t\t\tCompressionParams=(2)\n"
        "\t\t\tEND_OBJECT=DataField_8\n"
        "\t\t\tOBJECT=DataField_9\n"
        "\t\t\t\tDataFieldName=\"BadNbit\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_NBIT\n"
        "\t\t\tEND_OBJECT=DataField_9\n"
        "\t\t\tOBJECT=DataField_10\n"
        "\t\t\t\tDataFieldName=\"BadSkp\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_SKPHUFF\n"
        "\t\t\tEND_OBJECT=DataField_10\n"
        "\t\t\tOBJECT=DataField_11\n"
        "\t\t\t\tDataFieldName=\"BadDef\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\t\tCompressionType=HDFE_COMP_DEFLATE\n"
        "\t\t\tEND_OBJECT=DataField_11\n"
        "\t\t\tOBJECT=DataField_12\n"
        "\t\t\t\tDataFieldName=\"NoType\"\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_12\n"
        "\t\t\tOBJECT=DataField_13\n"
        "\t\t\t\tDataFieldName=\"NoDim\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\tEND_OBJECT=DataField_13\n"
        "\t\t\tOBJECT=DataField_14\n"
        "\t\t\t\tDataFieldName=\"Mrg2D\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_14\n"
        "\t\t\tOBJECT=DataField_15\n"
        "\t\t\t\tDataFieldName=\"Mrg3D\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"ZDim\",\"YDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_15\n"
        "\t\tEND_GROUP=DataField\n"
        "\t\tGROUP=MergedFields\n"
        "\t\t\tOBJECT=MergedFields_1\n"
        "\t\t\t\tMergedFieldName=\"MRGFLD_Grid\"\n"
        "\t\t\t\tFieldList=(\"Mrg2D\",\"Mrg3D\")\n"
        "\t\t\tEND_OBJECT=MergedFields_1\n"
        "\t\tEND_GROUP=MergedFields\n"
        "\tEND_GROUP=GRID_1\n"
        "\tGROUP=GRID_2\n"
        "\t\tGridName=\"GridUtm\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(500000.0,4200000.0)\n"
        "\t\tLowerRightMtrs=(510000.0,4190000.0)\n"
        "\t\tProjection=GCTP_UTM\n"
        "\t\tZoneCode=10\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_2\n"
        "\tGROUP=GRID_3\n"
        "\t\tGridName=\"GridSpcs\"\n"
        "\t\tXDim=4\n"
        "\t\tYDim=4\n"
        "\t\tUpperLeftPointMtrs=(0.0,1000.0)\n"
        "\t\tLowerRightMtrs=(1000.0,0.0)\n"
        "\t\tProjection=GCTP_SPCS\n"
        "\t\tZoneCode=403\n"
        "\tEND_GROUP=GRID_3\n"
        "\tGROUP=GRID_4\n"
        "\t\tGridName=\"GridAlbers\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(-1000000.0,1000000.0)\n"
        "\t\tLowerRightMtrs=(1000000.0,-1000000.0)\n"
        "\t\tProjection=GCTP_ALBERS\n"
        "\t\tProjParams=(0,0,29030000.0,45030000.0,-96000000.0,23000000.0,"
        "0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_4\n"
        "\tGROUP=GRID_5\n"
        "\t\tGridName=\"GridDefCorners\"\n"
        "\t\tXDim=36\n"
        "\t\tYDim=18\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_GEO\n"
        "\tEND_GROUP=GRID_5\n"
        "\tGROUP=GRID_6\n"
        "\t\tGridName=\"GridDateline\"\n"
        "\t\tXDim=20\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(170000000.0,10000000.0)\n"
        "\t\tLowerRightMtrs=(-170000000.0,-10000000.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\tEND_GROUP=GRID_6\n"
        "\tGROUP=GRID_7\n"
        "\t\tGridName=\"GridUr\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(0.0,10000000.0)\n"
        "\t\tLowerRightMtrs=(10000000.0,0.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\t\tGridOrigin=HDFE_GD_UR\n"
        "\t\tPixelRegistration=HDFE_CENTER\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=DataField_1\n"
        "\t\t\t\tDataFieldName=\"Pix\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_1\n"
        "\t\tEND_GROUP=DataField\n"
        "\tEND_GROUP=GRID_7\n"
        "\tGROUP=GRID_8\n"
        "\t\tGridName=\"GridLl\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(0.0,10000000.0)\n"
        "\t\tLowerRightMtrs=(10000000.0,0.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\t\tGridOrigin=HDFE_GD_LL\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=DataField_1\n"
        "\t\t\t\tDataFieldName=\"Pix\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_1\n"
        "\t\tEND_GROUP=DataField\n"
        "\tEND_GROUP=GRID_8\n"
        "\tGROUP=GRID_9\n"
        "\t\tGridName=\"GridLr\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(0.0,10000000.0)\n"
        "\t\tLowerRightMtrs=(10000000.0,0.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\t\tGridOrigin=HDFE_GD_LR\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=DataField_1\n"
        "\t\t\t\tDataFieldName=\"Pix\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"YDim\",\"XDim\")\n"
        "\t\t\tEND_OBJECT=DataField_1\n"
        "\t\tEND_GROUP=DataField\n"
        "\tEND_GROUP=GRID_9\n"
        "\tGROUP=GRID_10\n"
        "\t\tGridName=\"GridPsNorth\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_PS\n"
        "\t\tProjParams=(0,0,0,0,-45000000.0,70000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_10\n"
        "\tGROUP=GRID_11\n"
        "\t\tGridName=\"GridPsSouth\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_PS\n"
        "\t\tProjParams=(0,0,0,0,0,-70000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_11\n"
        "\tGROUP=GRID_12\n"
        "\t\tGridName=\"GridLamazNorth\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_LAMAZ\n"
        "\t\tProjParams=(0,0,0,0,0,90000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_12\n"
        "\tGROUP=GRID_13\n"
        "\t\tGridName=\"GridLamazSouth\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_LAMAZ\n"
        "\t\tProjParams=(0,0,0,0,0,-90000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_13\n"
        "\tGROUP=GRID_14\n"
        "\t\tGridName=\"GridLamazEq\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_LAMAZ\n"
        "\t\tProjParams=(0,0,0,0,0,0.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_14\n"
        "\tGROUP=GRID_15\n"
        "\t\tGridName=\"GridBceaDef\"\n"
        "\t\tXDim=1383\n"
        "\t\tYDim=586\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_BCEA\n"
        "\t\tProjParams=(0,0,0,0,0,30000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_15\n"
        "\tGROUP=GRID_16\n"
        "\t\tGridName=\"GridCea\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_CEA\n"
        "\t\tProjParams=(0,0,0,0,0,30000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_16\n"
        "\tGROUP=GRID_17\n"
        "\t\tGridName=\"GridGood\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_GOOD\n"
        "\t\tProjParams=(0,0,0,0,0,0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_17\n"
        "\tGROUP=GRID_18\n"
        "\t\tGridName=\"GridIsinus\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_ISINUS\n"
        "\t\tProjParams=(0,0,0,0,0,0,0,0,21600,0,1,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_18\n"
        "\tGROUP=GRID_19\n"
        "\t\tGridName=\"GridIsinus1\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_ISINUS1\n"
        "\t\tProjParams=(0,0,0,0,0,0,0,0,21600,0,1,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_19\n"
        "\tGROUP=GRID_20\n"
        "\t\tGridName=\"GridBadNoProj\"\n"
        "\t\tXDim=4\n"
        "\t\tYDim=4\n"
        "\tEND_GROUP=GRID_20\n"
        "\tGROUP=GRID_21\n"
        "\t\tGridName=\"GridBadNoX\"\n"
        "\t\tYDim=4\n"
        "\tEND_GROUP=GRID_21\n"
        "\tGROUP=GRID_22\n"
        "\t\tGridName=\"GridBadNoY\"\n"
        "\t\tXDim=4\n"
        "\tEND_GROUP=GRID_22\n"
        "\tGROUP=GRID_23\n"
        "\t\tGridName=\"GridBadNoUl\"\n"
        "\t\tXDim=4\n"
        "\t\tYDim=4\n"
        "\tEND_GROUP=GRID_23\n"
        "\tGROUP=GRID_24\n"
        "\t\tGridName=\"GridBadNoLr\"\n"
        "\t\tXDim=4\n"
        "\t\tYDim=4\n"
        "\t\tUpperLeftPointMtrs=(0.0,10.0)\n"
        "\tEND_GROUP=GRID_24\n"
        "\tGROUP=GRID_25\n"
        "\t\tGridName=\"GridBadUtmZone\"\n"
        "\t\tProjection=GCTP_UTM\n"
        "\tEND_GROUP=GRID_25\n"
        "\tGROUP=GRID_26\n"
        "\t\tGridName=\"GridBadProjParm\"\n"
        "\t\tProjection=GCTP_ALBERS\n"
        "\tEND_GROUP=GRID_26\n"
        "\tGROUP=GRID_27\n"
        "\t\tGridName=\"GridEmpty\"\n"
        "\tEND_GROUP=GRID_27\n"
        "\tGROUP=GRID_28\n"
        "\t\tGridName=\"GridUrCorner\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(0.0,10000000.0)\n"
        "\t\tLowerRightMtrs=(10000000.0,0.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\t\tGridOrigin=HDFE_GD_UR\n"
        "\t\tPixelRegistration=HDFE_CORNER\n"
        "\tEND_GROUP=GRID_28\n"
        "\tGROUP=GRID_29\n"
        "\t\tGridName=\"GridLlCorner\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(0.0,10000000.0)\n"
        "\t\tLowerRightMtrs=(10000000.0,0.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\t\tGridOrigin=HDFE_GD_LL\n"
        "\t\tPixelRegistration=HDFE_CORNER\n"
        "\tEND_GROUP=GRID_29\n"
        "\tGROUP=GRID_30\n"
        "\t\tGridName=\"GridLrCorner\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=(0.0,10000000.0)\n"
        "\t\tLowerRightMtrs=(10000000.0,0.0)\n"
        "\t\tProjection=GCTP_GEO\n"
        "\t\tGridOrigin=HDFE_GD_LR\n"
        "\t\tPixelRegistration=HDFE_CORNER\n"
        "\tEND_GROUP=GRID_30\n"
        "\tGROUP=GRID_31\n"
        "\t\tGridName=\"GridPsPosLon\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_PS\n"
        "\t\tProjParams=(0,0,0,0,150000000.0,70000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_31\n"
        "\tGROUP=GRID_32\n"
        "\t\tGridName=\"GridLamazPosLon\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_LAMAZ\n"
        "\t\tProjParams=(0,0,0,0,150000000.0,90000000.0,0,0,0,0,0,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_32\n"
        "\tGROUP=GRID_33\n"
        "\t\tGridName=\"GridIsinusPosLon\"\n"
        "\t\tXDim=10\n"
        "\t\tYDim=10\n"
        "\t\tUpperLeftPointMtrs=DEFAULT\n"
        "\t\tLowerRightMtrs=DEFAULT\n"
        "\t\tProjection=GCTP_ISINUS\n"
        "\t\tProjParams=(0,0,0,0,150000000.0,0,0,0,21600,0,1,0,0)\n"
        "\t\tSphereCode=12\n"
        "\tEND_GROUP=GRID_33\n"
        "END_GROUP=GridStructure\n"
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

testing::AssertionResult CreateQuotedGridFile(const std::string& path) {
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

    ScopedVgroup gd;
    ScopedVgroup df;
    ScopedVgroup at;
    if (auto res = CreateNamedVgroup(hdf_fid, "GridQuoted", "GRID", &gd);
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Data Fields", "GRID Vgroup", &df,
                                     gd.get());
        !res) {
      return res;
    }
    if (auto res = CreateNamedVgroup(hdf_fid, "Grid Attributes", "GRID Vgroup",
                                     &at, gd.get());
        !res) {
      return res;
    }

    constexpr std::string_view kStructMeta =
        "GROUP=SwathStructure\nEND_GROUP=SwathStructure\n"
        "GROUP=GridStructure\n"
        "\tGROUP=\"GridQuoted\"\n"
        "\t\tXDim=2\n"
        "\t\tYDim=2\n"
        "\t\tGROUP=Dimension\n"
        "\t\t\tOBJECT=\"Dimension_1\"\n"
        "\t\t\t\tDimensionName=\"QDim\"\n"
        "\t\t\t\tSize=2\n"
        "\t\t\tEND_OBJECT=\"Dimension_1\"\n"
        "\t\tEND_GROUP=Dimension\n"
        "\t\tGROUP=DataField\n"
        "\t\t\tOBJECT=\"DataField_1\"\n"
        "\t\t\t\tDataFieldName=\"QFld\"\n"
        "\t\t\t\tDataType=DFNT_INT16\n"
        "\t\t\t\tDimList=(\"QDim\")\n"
        "\t\t\tEND_OBJECT=\"DataField_1\"\n"
        "\t\tEND_GROUP=DataField\n"
        "\tEND_GROUP=\"GridQuoted\"\n"
        "END_GROUP=GridStructure\n"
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

TEST(GdApiTest, AttachDetachAndMaxGrids) {
  ScopedTempFile path(MakeUniqueTempFilePath("gd_attach"));
  ASSERT_TRUE(CreateRichGridFile(path.path()));

  int32_t gd_bufsize = 0;
  EXPECT_EQ(33, GDinqgrid(path.c_str(), nullptr, &gd_bufsize));
  std::string grid_names(gd_bufsize + 1, '\0');
  EXPECT_EQ(33, GDinqgrid(path.c_str(), grid_names.data(), &gd_bufsize));
  EXPECT_THAT(grid_names.c_str(), StartsWith("GridMain,GridUtm,"));
  EXPECT_EQ(0, GDinqgrid("/nonexistent_hdfeos_dir/missing.hdf", nullptr,
                         &gd_bufsize));

  // Verify DFACC_RDWR open/attach in addition to DFACC_READ.
  {
    ScopedGdFile rw_fid(GDopen(path.c_str(), DFACC_RDWR));
    ASSERT_TRUE(rw_fid);
    ScopedGrid rw_gd(GDattach(rw_fid.get(), "GridMain"));
    ASSERT_TRUE(rw_gd);
    EXPECT_EQ(2, GDdiminfo(rw_gd.get(), "ZDim"));
  }

  ScopedGdFile fid(GDopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  EXPECT_EQ(-1, GDattach(fid.get(), "NoSuchGrid"));
  EXPECT_EQ(-1, GDdetach(-1));
  EXPECT_EQ(-1, GDdiminfo(-1, "ZDim"));

  {
    std::vector<ScopedGrid> handles;
    handles.reserve(200);
    for (int i = 0; i < 200; ++i) {
      handles.emplace_back(GDattach(fid.get(), "GridMain"));
      ASSERT_TRUE(handles.back()) << "Failed at attach index " << i;
    }
    EXPECT_EQ(-1, GDattach(fid.get(), "GridMain"));
  }

  // Detach one gridID while another stays active to hit GDchkgdid's
  // inactive-slot branch.
  ScopedGrid active(GDattach(fid.get(), "GridMain"));
  ScopedGrid temp(GDattach(fid.get(), "GridMain"));
  ASSERT_TRUE(active);
  ASSERT_TRUE(temp);
  const int32_t detached_id = temp.Release();
  EXPECT_EQ(0, GDdetach(detached_id));
  EXPECT_EQ(-1, GDdiminfo(detached_id, "ZDim"));
  EXPECT_EQ(2, GDdiminfo(active.get(), "ZDim"));
}

TEST(GdApiTest, GridProjOriginAndPixRegInfo) {
  ScopedTempFile path(MakeUniqueTempFilePath("gd_proj"));
  ASSERT_TRUE(CreateRichGridFile(path.path()));

  ScopedGdFile fid(GDopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);

  // GDgridinfo valid, DEFAULT corners, and error cases.
  {
    ScopedGrid gd(GDattach(fid.get(), "GridMain"));
    ASSERT_TRUE(gd);
    int32_t xdim = 0;
    int32_t ydim = 0;
    std::array<float64, 2> ul{};
    std::array<float64, 2> lr{};
    EXPECT_EQ(0, GDgridinfo(gd.get(), &xdim, &ydim, ul.data(), lr.data()));
    EXPECT_EQ(6, xdim);
    EXPECT_EQ(4, ydim);
    EXPECT_DOUBLE_EQ(-120000000.0, ul[0]);
    EXPECT_DOUBLE_EQ(45000000.0, ul[1]);
    EXPECT_DOUBLE_EQ(-114000000.0, lr[0]);
    EXPECT_DOUBLE_EQ(41000000.0, lr[1]);

    ScopedGrid gd_def(GDattach(fid.get(), "GridDefCorners"));
    ASSERT_TRUE(gd_def);
    EXPECT_EQ(0, GDgridinfo(gd_def.get(), &xdim, &ydim, ul.data(), lr.data()));
    EXPECT_DOUBLE_EQ(0.0, ul[0]);
    EXPECT_DOUBLE_EQ(0.0, ul[1]);
    EXPECT_DOUBLE_EQ(0.0, lr[0]);
    EXPECT_DOUBLE_EQ(0.0, lr[1]);

    for (const char* bad_grid :
         {"GridBadNoX", "GridBadNoY", "GridBadNoUl", "GridBadNoLr"}) {
      ScopedGrid bad(GDattach(fid.get(), bad_grid));
      ASSERT_TRUE(bad) << bad_grid;
      EXPECT_EQ(-1, GDgridinfo(bad.get(), &xdim, &ydim, ul.data(), lr.data()))
          << bad_grid;
    }
  }

  // GDprojinfo across GEO, UTM, SPCS, ALBERS, and error grids.
  {
    int32_t proj = -1;
    int32_t zone = -1;
    int32_t sphere = -1;
    std::array<float64, 15> params{};

    ScopedGrid gd_geo(GDattach(fid.get(), "GridMain"));
    ASSERT_TRUE(gd_geo);
    EXPECT_EQ(0,
              GDprojinfo(gd_geo.get(), &proj, &zone, &sphere, params.data()));
    EXPECT_EQ(GCTP_GEO, proj);
    EXPECT_EQ(-1, zone);

    ScopedGrid gd_utm(GDattach(fid.get(), "GridUtm"));
    ASSERT_TRUE(gd_utm);
    EXPECT_EQ(0,
              GDprojinfo(gd_utm.get(), &proj, &zone, &sphere, params.data()));
    EXPECT_EQ(GCTP_UTM, proj);
    EXPECT_EQ(10, zone);
    EXPECT_EQ(12, sphere);

    ScopedGrid gd_spcs(GDattach(fid.get(), "GridSpcs"));
    ASSERT_TRUE(gd_spcs);
    EXPECT_EQ(0,
              GDprojinfo(gd_spcs.get(), &proj, &zone, &sphere, params.data()));
    EXPECT_EQ(GCTP_SPCS, proj);
    EXPECT_EQ(403, zone);

    ScopedGrid gd_alb(GDattach(fid.get(), "GridAlbers"));
    ASSERT_TRUE(gd_alb);
    EXPECT_EQ(0,
              GDprojinfo(gd_alb.get(), &proj, &zone, &sphere, params.data()));
    EXPECT_EQ(GCTP_ALBERS, proj);
    EXPECT_DOUBLE_EQ(29030000.0, params[2]);

    for (const char* bad :
         {"GridBadNoProj", "GridBadUtmZone", "GridBadProjParm"}) {
      ScopedGrid gd_bad(GDattach(fid.get(), bad));
      ASSERT_TRUE(gd_bad) << bad;
      EXPECT_EQ(-1,
                GDprojinfo(gd_bad.get(), &proj, &zone, &sphere, params.data()))
          << bad;
    }
  }

  // GDorigininfo & GDpixreginfo
  {
    int32_t origin = -1;
    int32_t pixreg = -1;
    ScopedGrid gd_main(GDattach(fid.get(), "GridMain"));
    ASSERT_TRUE(gd_main);
    EXPECT_EQ(0, GDorigininfo(gd_main.get(), &origin));
    EXPECT_EQ(HDFE_GD_UL, origin);
    EXPECT_EQ(0, GDpixreginfo(gd_main.get(), &pixreg));
    EXPECT_EQ(HDFE_CORNER, pixreg);

    // Default when omitted -> HDFE_GD_UL and HDFE_CENTER.
    ScopedGrid gd_utm(GDattach(fid.get(), "GridUtm"));
    ASSERT_TRUE(gd_utm);
    EXPECT_EQ(0, GDorigininfo(gd_utm.get(), &origin));
    EXPECT_EQ(HDFE_GD_UL, origin);
    EXPECT_EQ(0, GDpixreginfo(gd_utm.get(), &pixreg));
    EXPECT_EQ(HDFE_CENTER, pixreg);

    ScopedGrid gd_ur(GDattach(fid.get(), "GridUr"));
    ASSERT_TRUE(gd_ur);
    EXPECT_EQ(0, GDorigininfo(gd_ur.get(), &origin));
    EXPECT_EQ(HDFE_GD_UR, origin);
    EXPECT_EQ(0, GDpixreginfo(gd_ur.get(), &pixreg));
    EXPECT_EQ(HDFE_CENTER, pixreg);

    ScopedGrid gd_ll(GDattach(fid.get(), "GridLl"));
    ASSERT_TRUE(gd_ll);
    EXPECT_EQ(0, GDorigininfo(gd_ll.get(), &origin));
    EXPECT_EQ(HDFE_GD_LL, origin);

    ScopedGrid gd_lr(GDattach(fid.get(), "GridLr"));
    ASSERT_TRUE(gd_lr);
    EXPECT_EQ(0, GDorigininfo(gd_lr.get(), &origin));
    EXPECT_EQ(HDFE_GD_LR, origin);
  }
}

TEST(GdApiTest, DimCompFieldInfoAndInquiries) {
  ScopedTempFile path(MakeUniqueTempFilePath("gd_inq"));
  ASSERT_TRUE(CreateRichGridFile(path.path()));
  ScopedTempFile q_path(MakeUniqueTempFilePath("gd_quoted"));
  ASSERT_TRUE(CreateQuotedGridFile(q_path.path()));

  ScopedGdFile fid(GDopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedGdFile q_fid(GDopen(q_path.c_str(), DFACC_READ));
  ASSERT_TRUE(q_fid);

  ScopedGrid gd(GDattach(fid.get(), "GridMain"));
  ScopedGrid gd_q(GDattach(q_fid.get(), "GridQuoted"));
  ASSERT_TRUE(gd);
  ASSERT_TRUE(gd_q);

  EXPECT_EQ(2, GDdiminfo(gd.get(), "ZDim"));
  EXPECT_EQ(-1, GDdiminfo(gd.get(), "NoSizeDim"));
  EXPECT_EQ(-1, GDdiminfo(gd.get(), "MissingDim"));

  int32_t compcode = -1;
  std::array<intn, 5> cparams{};
  EXPECT_EQ(0, GDcompinfo(gd.get(), "Elev", &compcode, cparams.data()));
  EXPECT_EQ(HDFE_COMP_NONE, compcode);
  EXPECT_EQ(0, GDcompinfo(gd.get(), "CompRle", &compcode, cparams.data()));
  EXPECT_EQ(HDFE_COMP_RLE, compcode);
  EXPECT_EQ(0, GDcompinfo(gd.get(), "CompNbit", &compcode, cparams.data()));
  EXPECT_EQ(HDFE_COMP_NBIT, compcode);
  EXPECT_EQ(12, cparams[3]);
  EXPECT_EQ(0, GDcompinfo(gd.get(), "CompSkp", &compcode, cparams.data()));
  EXPECT_EQ(HDFE_COMP_SKPHUFF, compcode);
  EXPECT_EQ(0, GDcompinfo(gd.get(), "TiledComp", &compcode, cparams.data()));
  EXPECT_EQ(HDFE_COMP_DEFLATE, compcode);
  EXPECT_EQ(5, cparams[0]);
  EXPECT_EQ(-1, GDcompinfo(gd.get(), "BadNbit", &compcode, cparams.data()));
  EXPECT_EQ(0, GDcompinfo(gd.get(), "BadSkp", &compcode, cparams.data()));
  EXPECT_EQ(HDFE_COMP_SKPHUFF, compcode);
  EXPECT_EQ(-1, GDcompinfo(gd.get(), "BadDef", &compcode, cparams.data()));
  EXPECT_EQ(0, GDcompinfo(gd.get(), "Missing", &compcode, cparams.data()));
  EXPECT_EQ(0, GDcompinfo(gd.get(), "TiledComp", nullptr, nullptr));

  int32_t rank = 0;
  std::array<int32_t, 8> dims{};
  int32_t nt = 0;
  char dimlist[128] = {};
  EXPECT_EQ(
      0, GDfieldinfo(gd.get(), "AppendGrid", &rank, dims.data(), &nt, dimlist));
  EXPECT_EQ(2, rank);
  EXPECT_EQ(3, dims[0]);
  EXPECT_EQ(6, dims[1]);
  EXPECT_EQ(DFNT_INT16, nt);
  EXPECT_STREQ("AppendDim,XDim", dimlist);
  EXPECT_EQ(-1,
            GDfieldinfo(gd.get(), "NoType", &rank, dims.data(), &nt, dimlist));
  EXPECT_EQ(-1,
            GDfieldinfo(gd.get(), "NoDim", &rank, dims.data(), &nt, dimlist));
  EXPECT_EQ(-1,
            GDfieldinfo(gd.get(), "Missing", &rank, dims.data(), &nt, dimlist));

  int32_t bufsz = 0;
  EXPECT_EQ(3, GDnentries(gd.get(), HDFE_NENTDIM, &bufsz));
  EXPECT_GT(bufsz, 0);
  EXPECT_EQ(15, GDnentries(gd.get(), HDFE_NENTDFLD, &bufsz));
  EXPECT_EQ(-1, GDnentries(gd.get(), 99, &bufsz));
  EXPECT_EQ(-1, GDnentries(-1, HDFE_NENTDIM, &bufsz));

  // GDinqdims(nullptr, dims) loops infinitely upstream, so pass
  // list_buf.data().
  std::string list_buf(512, '\0');
  EXPECT_EQ(3, GDinqdims(gd.get(), list_buf.data(), dims.data()));
  EXPECT_STREQ("ZDim,AppendDim,NoSizeDim", list_buf.c_str());
  EXPECT_EQ(2, dims[0]);
  EXPECT_EQ(0, dims[1]);
  // Missing Size= leaves dims[2] untouched at its initialized 0 value.
  EXPECT_EQ(0, dims[2]);
  EXPECT_EQ(3, GDinqdims(gd.get(), list_buf.data(), nullptr));
  EXPECT_EQ(0, GDinqdims(gd.get(), nullptr, nullptr));
  EXPECT_EQ(-1, GDinqdims(-1, list_buf.data(), dims.data()));

  // Upstream quirk: when fieldlist != nullptr and DataField contains malformed
  // objects (NoType, NoDim), skipping NoType leaves metaptrs[0] un-advanced
  // so NoDim's DataType= satisfies it and GDinqfields returns 13 instead of 14;
  // when fieldlist == nullptr, metaptrs[0] is not checked/desynced and returns
  // 14 (15 total minus the 1 field skipped after NoType/NoDim).
  std::array<int32_t, 16> ranks{};
  std::array<int32_t, 16> nts{};
  EXPECT_EQ(13,
            GDinqfields(gd.get(), list_buf.data(), ranks.data(), nts.data()));
  EXPECT_THAT(list_buf.c_str(), StartsWith("Elev,Stack3D,"));
  EXPECT_EQ(2, ranks[0]);
  EXPECT_EQ(DFNT_INT16, nts[0]);
  EXPECT_EQ(3, ranks[1]);
  EXPECT_EQ(DFNT_INT16, nts[1]);
  EXPECT_EQ(14, GDinqfields(gd.get(), nullptr, ranks.data(), nullptr));
  EXPECT_EQ(0, GDinqfields(gd.get(), nullptr, nullptr, nullptr));
  EXPECT_EQ(-1, GDinqfields(-1, list_buf.data(), ranks.data(), nts.data()));

  // Quoted ODL grid: GROUP="GridQuoted" sets metaflag, so GDinqdims and
  // GDinqfields return the OBJECT names (Dimension_1 / DataField_1).
  EXPECT_EQ(1, GDinqdims(gd_q.get(), list_buf.data(), dims.data()));
  EXPECT_STREQ("Dimension_1", list_buf.c_str());
  EXPECT_EQ(2, dims[0]);
  EXPECT_EQ(1,
            GDinqfields(gd_q.get(), list_buf.data(), ranks.data(), nts.data()));
  EXPECT_STREQ("DataField_1", list_buf.c_str());
  EXPECT_EQ(1, ranks[0]);
  EXPECT_EQ(DFNT_INT16, nts[0]);
  EXPECT_EQ(1, GDnentries(gd_q.get(), HDFE_NENTDIM, &bufsz));
  EXPECT_EQ(1, GDnentries(gd_q.get(), HDFE_NENTDFLD, &bufsz));
}

TEST(GdApiTest, ReadFieldTilesAttributesFillValueAndSdid) {
  ScopedTempFile path(MakeUniqueTempFilePath("gd_tiles"));
  ASSERT_TRUE(CreateRichGridFile(path.path()));

  ScopedGdFile fid(GDopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedGrid gd(GDattach(fid.get(), "GridMain"));
  ASSERT_TRUE(gd);

  // GDreadfield: normal, strided, merged 2D & 3D, Stack3D, AppendGrid, missing.
  std::array<int16_t, 24> elev{};
  EXPECT_EQ(
      0, GDreadfield(gd.get(), "Elev", nullptr, nullptr, nullptr, elev.data()));
  EXPECT_EQ(10, elev[0]);
  EXPECT_EQ(33, elev[23]);

  std::array<int32_t, 2> start = {1, 1};
  std::array<int32_t, 2> stride = {2, 2};
  std::array<int32_t, 2> edge = {2, 2};
  std::array<int16_t, 4> elev_sub{};
  EXPECT_EQ(0, GDreadfield(gd.get(), "Elev", start.data(), stride.data(),
                           edge.data(), elev_sub.data()));
  EXPECT_EQ((std::array<int16_t, 4>{17, 19, 29, 31}), elev_sub);

  std::array<int16_t, 48> stack3d{};
  EXPECT_EQ(0, GDreadfield(gd.get(), "Stack3D", nullptr, nullptr, nullptr,
                           stack3d.data()));
  EXPECT_EQ(100, stack3d[0]);
  EXPECT_EQ(147, stack3d[47]);

  std::array<int16_t, 18> app_grid{};
  EXPECT_EQ(0, GDreadfield(gd.get(), "AppendGrid", nullptr, nullptr, nullptr,
                           app_grid.data()));
  EXPECT_EQ(5, app_grid[0]);
  EXPECT_EQ(22, app_grid[17]);

  // TODO: b/335317901 - Upstream 3e04c03856 (backported in cl/1032768076)
  // checks FieldList for outer '"' instead of '('...')' in GDSDfldsrch(),
  // breaking MergedFields lookup. Restore positive reads ({500..523} /
  // {507, 509, 519, 521} for Mrg2D and {700..747} / {731, 733, 743, 745} for
  // Mrg3D) once GDapi.c is fixed.
  std::array<int16_t, 24> m2d{};
  EXPECT_EQ(-1, GDreadfield(gd.get(), "Mrg2D", nullptr, nullptr, nullptr,
                            m2d.data()));

  std::array<int16_t, 4> m2d_sub{};
  EXPECT_EQ(-1, GDreadfield(gd.get(), "Mrg2D", start.data(), stride.data(),
                            edge.data(), m2d_sub.data()));

  std::array<int16_t, 48> m3d{};
  EXPECT_EQ(-1, GDreadfield(gd.get(), "Mrg3D", nullptr, nullptr, nullptr,
                            m3d.data()));

  std::array<int32_t, 3> start3 = {1, 1, 1};
  std::array<int32_t, 3> stride3 = {1, 2, 2};
  std::array<int32_t, 3> edge3 = {1, 2, 2};
  std::array<int16_t, 4> m3d_sub{};
  EXPECT_EQ(-1, GDreadfield(gd.get(), "Mrg3D", start3.data(), stride3.data(),
                            edge3.data(), m3d_sub.data()));

  EXPECT_EQ(-1, GDreadfield(gd.get(), "Missing", nullptr, nullptr, nullptr,
                            elev.data()));

  // GDtileinfo and GDreadtile
  int32_t tilecode = -1;
  int32_t tilerank = -1;
  std::array<int32_t, 8> tiledims{};
  EXPECT_EQ(
      0, GDtileinfo(gd.get(), "Elev", &tilecode, &tilerank, tiledims.data()));
  EXPECT_EQ(HDFE_NOTILE, tilecode);

  EXPECT_EQ(0, GDtileinfo(gd.get(), "TiledPlain", &tilecode, &tilerank,
                          tiledims.data()));
  EXPECT_EQ(HDFE_TILE, tilecode);
  EXPECT_EQ(2, tilerank);
  EXPECT_EQ(2, tiledims[0]);
  EXPECT_EQ(3, tiledims[1]);

  EXPECT_EQ(0, GDtileinfo(gd.get(), "TiledComp", &tilecode, &tilerank,
                          tiledims.data()));
  EXPECT_EQ(HDFE_TILE, tilecode);
  EXPECT_EQ(2, tilerank);
  EXPECT_EQ(2, tiledims[0]);
  EXPECT_EQ(3, tiledims[1]);

  EXPECT_EQ(-1, GDtileinfo(gd.get(), "Missing", &tilecode, &tilerank,
                           tiledims.data()));

  std::array<int32_t, 2> coords00 = {0, 0};
  std::array<int32_t, 2> coords11 = {1, 1};
  std::array<int32_t, 6> tile_buf{};
  EXPECT_EQ(
      0, GDreadtile(gd.get(), "TiledPlain", coords00.data(), tile_buf.data()));
  EXPECT_EQ((std::array<int32_t, 6>{1, 2, 3, 4, 5, 6}), tile_buf);
  EXPECT_EQ(
      0, GDreadtile(gd.get(), "TiledPlain", coords11.data(), tile_buf.data()));
  EXPECT_EQ((std::array<int32_t, 6>{10, 20, 30, 40, 50, 60}), tile_buf);

  std::array<int32_t, 2> coords01 = {0, 1};
  std::array<int16_t, 6> comp_tile_buf{};
  EXPECT_EQ(0, GDreadtile(gd.get(), "TiledComp", coords01.data(),
                          comp_tile_buf.data()));
  EXPECT_EQ((std::array<int16_t, 6>{7, 8, 9, 10, 11, 12}), comp_tile_buf);

  std::array<int32_t, 2> neg_coords = {-1, 0};
  std::array<int32_t, 2> oob_coords = {2, 0};
  EXPECT_EQ(-1, GDreadtile(gd.get(), "Elev", coords00.data(), tile_buf.data()));
  EXPECT_EQ(-1, GDreadtile(gd.get(), "TiledPlain", neg_coords.data(),
                           tile_buf.data()));
  EXPECT_EQ(-1, GDreadtile(gd.get(), "TiledPlain", oob_coords.data(),
                           tile_buf.data()));
  EXPECT_EQ(-1,
            GDreadtile(gd.get(), "Missing", coords00.data(), tile_buf.data()));

  // Attributes, fill value, and GDsdid (pass only valid gridID to GDattrinfo;
  // GDattrinfo does not abort on GDchkgdid failure in upstream GDapi.c).
  int32_t ant = 0;
  int32_t acnt = 0;
  EXPECT_EQ(0, GDattrinfo(gd.get(), "GridAttr", &ant, &acnt));
  EXPECT_EQ(DFNT_INT32, ant);
  EXPECT_EQ(2 * DFKNTsize(DFNT_INT32), acnt);
  EXPECT_EQ(-1, GDattrinfo(gd.get(), "MissingAttr", &ant, &acnt));

  std::array<int32_t, 2> gattr{};
  EXPECT_EQ(0, GDreadattr(gd.get(), "GridAttr", gattr.data()));
  EXPECT_EQ((std::array<int32_t, 2>{42, 84}), gattr);
  EXPECT_EQ(-1, GDreadattr(gd.get(), "MissingAttr", gattr.data()));

  int32_t abufsz = 0;
  EXPECT_EQ(1, GDinqattrs(gd.get(), nullptr, &abufsz));
  std::string anames(abufsz + 1, '\0');
  EXPECT_EQ(1, GDinqattrs(gd.get(), anames.data(), &abufsz));
  EXPECT_STREQ("GridAttr", anames.c_str());

  int16_t fv = 0;
  EXPECT_EQ(0, GDgetfillvalue(gd.get(), "Elev", &fv));
  EXPECT_EQ(-9999, fv);
  EXPECT_EQ(-1, GDgetfillvalue(gd.get(), "Stack3D", &fv));
  EXPECT_EQ(-1, GDgetfillvalue(gd.get(), "Missing", &fv));

  int32_t sds_id = -1;
  EXPECT_EQ(0, GDsdid(gd.get(), "Elev", &sds_id));
  EXPECT_NE(-1, sds_id);
  EXPECT_EQ(-1, GDsdid(gd.get(), "Missing", &sds_id));
  EXPECT_EQ(-1, GDsdid(-1, "Elev", &sds_id));
}

TEST(GdApiTest, GetPixelsAcrossProjectionsAndOrigins) {
  ScopedTempFile path(MakeUniqueTempFilePath("gd_pix"));
  ASSERT_TRUE(CreateRichGridFile(path.path()));

  ScopedGdFile fid(GDopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);

  CPLErrorReset();
  CPLErrorStateBackuper error_state_guard;

  // Every GDgetpixels call invokes GDgetdefaults -> gctp_wrap for_init (and
  // non-GCTP_GEO calls invoke for_init again in GDll2ij) without freeing static
  // hForCT. Scope LeakCheckDisabler tightly to the GDgetpixels calls so
  // GDattach and test setup remain leak-checked.
  auto get_pixels = [](int32_t grid_id, int32_t count, float64* lon,
                       float64* lat, int32_t* rows, int32_t* cols) {
    absl::LeakCheckDisabler disabler;
    return GDgetpixels(grid_id, count, lon, lat, rows, cols);
  };

  // 1. GCTP_GEO explicit corners + HDFE_CORNER + out-of-bounds (-1).
  // Under HDFE_CORNER pixel registration, pixel cell boundaries sit at
  // (col + 0.5, row + 0.5) (GDgetpixels rounds up when > 0.5), so
  // (-119.8, 44.8) maps to (0, 0) and (-114.8, 41.8) maps to (3, 5).
  {
    ScopedGrid gd(GDattach(fid.get(), "GridMain"));
    ASSERT_TRUE(gd);
    std::array<float64, 3> lon = {-119.8, -114.8, 0.0};
    std::array<float64, 3> lat = {44.8, 41.8, 0.0};
    std::array<int32_t, 3> rows{};
    std::array<int32_t, 3> cols{};
    EXPECT_EQ(0, get_pixels(gd.get(), 3, lon.data(), lat.data(), rows.data(),
                            cols.data()));
    EXPECT_EQ((std::array<int32_t, 3>{0, 3, -1}), rows);
    EXPECT_EQ((std::array<int32_t, 3>{0, 5, -1}), cols);
  }

  // 2. GCTP_GEO dateline wrap and UR/LL/LR origins (skip GCTP_GEO + DEFAULT
  // in GDgetpixels because GDgetdefaults leaves corners 0,0 causing 0/0).
  {
    ScopedGrid gd_dl(GDattach(fid.get(), "GridDateline"));
    ASSERT_TRUE(gd_dl);
    std::array<float64, 2> lon = {175.0, -175.0};
    std::array<float64, 2> lat = {5.0, -5.0};
    std::array<int32_t, 2> rows{};
    std::array<int32_t, 2> cols{};
    EXPECT_EQ(0, get_pixels(gd_dl.get(), 2, lon.data(), lat.data(), rows.data(),
                            cols.data()));
    // GridDateline has lr[0] < ul[0] without 360-degree unwrapping (xScale =
    // (-170 - 170) / 20 = -17 deg/px): (175, 5) maps to (2, 0), while
    // (-175, -5) yields xVal > XDim and becomes out-of-bounds (-1, -1).
    EXPECT_EQ((std::array<int32_t, 2>{2, -1}), rows);
    EXPECT_EQ((std::array<int32_t, 2>{0, -1}), cols);
  }

  {
    // Under HDFE_CENTER, pixel mapping ignores GridOrigin differences relative
    // to UL->LR bounds; under HDFE_CORNER, GDgetpixels shifts pixel bounds by
    // half a pixel per GridOrigin, pushing 0.2 or 9.8 out-of-bounds (-1).
    struct OriginExpected {
      const char* name;
      std::array<int32_t, 4> rows;
      std::array<int32_t, 4> cols;
    };
    static constexpr std::array<OriginExpected, 6> kOriginCases = {{
        {.name = "GridUr", .rows = {9, 4, 1, 0}, .cols = {0, 5, 8, 9}},
        {.name = "GridLl", .rows = {9, 4, 1, 0}, .cols = {0, 5, 8, 9}},
        {.name = "GridLr", .rows = {9, 4, 1, 0}, .cols = {0, 5, 8, 9}},
        {.name = "GridUrCorner", .rows = {-1, 5, 1, 0}, .cols = {-1, 4, 8, 9}},
        {.name = "GridLlCorner", .rows = {9, 4, 0, -1}, .cols = {0, 5, 9, -1}},
        {.name = "GridLrCorner",
         .rows = {-1, 4, 0, -1},
         .cols = {-1, 4, 8, -1}},
    }};
    for (const auto& tc : kOriginCases) {
      ScopedGrid ogd(GDattach(fid.get(), tc.name));
      ASSERT_TRUE(ogd) << tc.name;
      std::array<float64, 4> olon = {0.2, 5.2, 8.8, 9.8};
      std::array<float64, 4> olat = {0.2, 5.2, 8.8, 9.8};
      std::array<int32_t, 4> orows{};
      std::array<int32_t, 4> ocols{};
      EXPECT_EQ(0, get_pixels(ogd.get(), 4, olon.data(), olat.data(),
                              orows.data(), ocols.data()))
          << tc.name;
      EXPECT_EQ(tc.rows, orows) << tc.name;
      EXPECT_EQ(tc.cols, ocols) << tc.name;
    }
  }

  // 3. Supported USGS projections: GCTP_UTM and GCTP_ALBERS.
  {
    ScopedGrid gd_utm(GDattach(fid.get(), "GridUtm"));
    ASSERT_TRUE(gd_utm);
    std::array<float64, 1> lon = {-122.94};
    std::array<float64, 1> lat = {37.9};
    std::array<int32_t, 1> rows{};
    std::array<int32_t, 1> cols{};
    EXPECT_EQ(0, get_pixels(gd_utm.get(), 1, lon.data(), lat.data(),
                            rows.data(), cols.data()));
    EXPECT_EQ(5, rows[0]);
    EXPECT_EQ(5, cols[0]);

    ScopedGrid gd_alb(GDattach(fid.get(), "GridAlbers"));
    ASSERT_TRUE(gd_alb);
    lon[0] = -95.3;
    lat[0] = 28.2;
    EXPECT_EQ(0, get_pixels(gd_alb.get(), 1, lon.data(), lat.data(),
                            rows.data(), cols.data()));
    EXPECT_EQ(2, rows[0]);
    EXPECT_EQ(5, cols[0]);
  }

  EXPECT_EQ(CE_None, CPLGetLastErrorType());
  EXPECT_STREQ("", CPLGetLastErrorMsg());

  // 4. Polar / azimuthal / EASE / global projections DEFAULT handling.
  // Exercises GDgetdefaults + GDll2ij projection/hemisphere branches, computed
  // pixel coordinates, and GDAL error behavior. Supported polar/azimuthal
  // projections (PS/LAMAZ) succeed without GDAL errors, whereas projections
  // unsupported in ogr_srs_usgs.cpp (BCEA/CEA/GOOD/ISINUS*) leave hForCT ==
  // NULL and log CE_Failure in OCTNewCoordinateTransformation and
  // OCTTransform(NULL) while GDgetpixels still returns 0.
  struct DefaultProjCase {
    const char* name;
    bool expect_cpl_failure;
    std::optional<std::array<int32_t, 4>> expected_rows = std::nullopt;
    std::optional<std::array<int32_t, 4>> expected_cols = std::nullopt;
  };
  static constexpr DefaultProjCase kDefaultProjCases[] = {
      {.name = "GridPsNorth",
       .expect_cpl_failure = false,
       .expected_rows = std::array<int32_t, 4>{5, -1, 1, 3},
       .expected_cols = std::array<int32_t, 4>{4, -1, 8, 3}},
      {.name = "GridPsSouth",
       .expect_cpl_failure = false,
       .expected_rows = std::array<int32_t, 4>{-1, 4, -1, -1},
       .expected_cols = std::array<int32_t, 4>{-1, 5, -1, -1}},
      {.name = "GridPsPosLon",
       .expect_cpl_failure = false,
       .expected_rows = std::array<int32_t, 4>{5, -1, 7, 6},
       .expected_cols = std::array<int32_t, 4>{5, -1, 0, 6}},
      {.name = "GridLamazNorth",
       .expect_cpl_failure = false,
       .expected_rows = std::array<int32_t, 4>{4, -1, -1, 2},
       .expected_cols = std::array<int32_t, 4>{4, -1, -1, 5}},
      {.name = "GridLamazSouth",
       .expect_cpl_failure = false,
       .expected_rows = std::array<int32_t, 4>{-1, 4, -1, -1},
       .expected_cols = std::array<int32_t, 4>{-1, 5, -1, -1}},
      {.name = "GridLamazEq",
       .expect_cpl_failure = false,
       .expected_rows = std::array<int32_t, 4>{0, 9, -1, -1},
       .expected_cols = std::array<int32_t, 4>{4, 5, -1, -1}},
      {.name = "GridLamazPosLon",
       .expect_cpl_failure = false,
       .expected_rows = std::array<int32_t, 4>{5, -1, 7, 7},
       .expected_cols = std::array<int32_t, 4>{5, -1, 0, 6}},
      {.name = "GridBceaDef", .expect_cpl_failure = true},
      {.name = "GridCea", .expect_cpl_failure = true},
      {.name = "GridGood", .expect_cpl_failure = true},
      {.name = "GridIsinus", .expect_cpl_failure = true},
      {.name = "GridIsinus1", .expect_cpl_failure = true},
      {.name = "GridIsinusPosLon", .expect_cpl_failure = true},
  };
  for (const auto& tc : kDefaultProjCases) {
    ScopedGrid gd(GDattach(fid.get(), tc.name));
    ASSERT_TRUE(gd) << tc.name;
    std::array<float64, 4> lon = {-120.0, 0.0, 90.0, 180.0};
    std::array<float64, 4> lat = {80.0, -80.0, 0.0, 45.0};
    std::array<int32_t, 4> rows{};
    std::array<int32_t, 4> cols{};

    CPLErrorReset();
    intn status = -1;
    {
      std::optional<WithQuietHandler> quiet_errors;
      if (tc.expect_cpl_failure) {
        quiet_errors.emplace();
      }
      status = get_pixels(gd.get(), 4, lon.data(), lat.data(), rows.data(),
                          cols.data());
    }
    EXPECT_EQ(0, status) << tc.name;
    if (tc.expect_cpl_failure) {
      EXPECT_EQ(CE_Failure, CPLGetLastErrorType()) << tc.name;
      EXPECT_EQ(CPLE_ObjectNull, CPLGetLastErrorNo()) << tc.name;
      EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("OCTTransform")) << tc.name;
      CPLErrorReset();
    } else {
      EXPECT_EQ(CE_None, CPLGetLastErrorType()) << tc.name;
      EXPECT_STREQ("", CPLGetLastErrorMsg()) << tc.name;
      ASSERT_TRUE(tc.expected_rows.has_value()) << tc.name;
      ASSERT_TRUE(tc.expected_cols.has_value()) << tc.name;
      EXPECT_EQ(*tc.expected_rows, rows) << tc.name;
      EXPECT_EQ(*tc.expected_cols, cols) << tc.name;
    }
  }
}

TEST(GdApiTest, GetPixValuesBufferSizeAndOrigins) {
  ScopedTempFile path(MakeUniqueTempFilePath("gd_pixval"));
  ASSERT_TRUE(CreateRichGridFile(path.path()));
  ScopedTempFile q_path(MakeUniqueTempFilePath("gd_pixval_quoted"));
  ASSERT_TRUE(CreateQuotedGridFile(q_path.path()));

  ScopedGdFile fid(GDopen(path.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  ScopedGrid gd(GDattach(fid.get(), "GridMain"));
  ASSERT_TRUE(gd);

  // Buffer == NULL returns required buffer size in bytes.
  std::array<int32_t, 3> rows = {0, 3, -1};
  std::array<int32_t, 3> cols = {0, 5, -1};
  EXPECT_EQ(6, GDgetpixvalues(gd.get(), 3, rows.data(), cols.data(), "Elev",
                              nullptr));
  EXPECT_EQ(12, GDgetpixvalues(gd.get(), 3, rows.data(), cols.data(), "Stack3D",
                               nullptr));

  // Actual pixel reads (skipping -1 entry cleanly).
  std::array<int16_t, 3> vals = {-1, -1, -123};
  EXPECT_EQ(6, GDgetpixvalues(gd.get(), 3, rows.data(), cols.data(), "Elev",
                              vals.data()));
  EXPECT_EQ(10, vals[0]);
  EXPECT_EQ(33, vals[1]);
  EXPECT_EQ(-123, vals[2]);

  // TODO: b/335317901 - Restore GDgetpixvalues == 4 ({500, 523}) once
  // GDSDfldsrch() FieldList '('...')' stripping is fixed in GDapi.c.
  // Guarded under MSan because GDgetpixvalues does not check GDSDfldsrch()'s
  // -1 return and subsequently reads uninitialized edge[2] when rankSDS (3) >
  // GDfieldinfo's rank (2).
#if !defined(MEMORY_SANITIZER)
  std::array<int16_t, 4> mrg2d_vals{};
  EXPECT_EQ(-1, GDgetpixvalues(gd.get(), 2, rows.data(), cols.data(), "Mrg2D",
                               mrg2d_vals.data()));
#endif

  std::array<int16_t, 4> vals3d{};
  EXPECT_EQ(8, GDgetpixvalues(gd.get(), 2, rows.data(), cols.data(), "Stack3D",
                              vals3d.data()));
  // Stack3D [2 x 4 x 6] returns all z-levels for pixel 0 then pixel 1.
  EXPECT_EQ((std::array<int16_t, 4>{100, 124, 123, 147}), vals3d);

  // Error cases: missing field, field missing YDim, field missing XDim & YDim.
  EXPECT_EQ(-1, GDgetpixvalues(gd.get(), 2, rows.data(), cols.data(), "Missing",
                               vals.data()));
  EXPECT_EQ(-1, GDgetpixvalues(gd.get(), 2, rows.data(), cols.data(),
                               "AppendGrid", vals.data()));
  {
    ScopedGdFile q_fid(GDopen(q_path.c_str(), DFACC_READ));
    ASSERT_TRUE(q_fid);
    ScopedGrid gd_q(GDattach(q_fid.get(), "GridQuoted"));
    ASSERT_TRUE(gd_q);
    EXPECT_EQ(-1, GDgetpixvalues(gd_q.get(), 2, rows.data(), cols.data(),
                                 "QFld", vals.data()));
  }

  // Non-UL origins on GDgetpixvalues flip logical row/col into 10x10 array.
  ScopedGrid gd_ur(GDattach(fid.get(), "GridUr"));
  ScopedGrid gd_ll(GDattach(fid.get(), "GridLl"));
  ScopedGrid gd_lr(GDattach(fid.get(), "GridLr"));
  ASSERT_TRUE(gd_ur);
  ASSERT_TRUE(gd_ll);
  ASSERT_TRUE(gd_lr);

  std::array<int16_t, 2> pix_vals{};
  EXPECT_EQ(4, GDgetpixvalues(gd_ur.get(), 2, rows.data(), cols.data(), "Pix",
                              pix_vals.data()));
  EXPECT_EQ((std::array<int16_t, 2>{10, 35}), pix_vals);

  EXPECT_EQ(4, GDgetpixvalues(gd_ll.get(), 2, rows.data(), cols.data(), "Pix",
                              pix_vals.data()));
  EXPECT_EQ((std::array<int16_t, 2>{91, 66}), pix_vals);

  EXPECT_EQ(4, GDgetpixvalues(gd_lr.get(), 2, rows.data(), cols.data(), "Pix",
                              pix_vals.data()));
  EXPECT_EQ((std::array<int16_t, 2>{100, 65}), pix_vals);
}

// TODO: b/335317901 - Remaining uncovered branches in GDapi.c are grid
// creation, write, and subsetting APIs not used by GDAL's HDF4 reader
// (GDcreate, GDdefdim, GDdefproj, GDdeforigin, GDdefpixreg, GDdefcomp,
// GDdeftile, GDdeffield, GDwritefield, GDwrrdfield, GDwritetile, GDwrrdtile,
// GDdefboxregion, GDregioninfo, GDextractregion, GDdefvrtregion,
// GDgetpixels/GCTP_GEO+DEFAULT), OOM paths, GDgetdefaults/GDll2ij GCTP error
// paths unreachable under gctp_wrap.c, and GDattrinfo invalid-ID access (which
// indexes GDXGrid without aborting).

}  // namespace
}  // namespace autotest2
