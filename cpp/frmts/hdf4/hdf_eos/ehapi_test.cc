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

// Unit tests for third_party/gdal/frmts/hdf4/hdf-eos/EHapi.c.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/hdf4/hdf-eos/EHapi.c
//   https://gdal.org/drivers/raster/hdf4.html

#include <array>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <numbers>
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

TEST(EhApiTest, OpenAndCloseAccessModesAndErrors) {
  // 1. Invalid access codes, missing files, and non-HDF files fail.
  ScopedTempFile non_hdf(MakeUniqueTempFilePath("eh_nonhdf"));
  {
    std::ofstream ofs(non_hdf.path(), std::ios::binary);
    ofs << "not an hdf4 file at all";
  }
  EXPECT_EQ(-1, EHopen(non_hdf.c_str(), 999));
  EXPECT_EQ(-1, EHopen("/nonexistent_hdfeos_dir/missing.hdf", DFACC_READ));
  EXPECT_EQ(-1, EHopen("/nonexistent_hdfeos_dir/missing.hdf", DFACC_RDWR));
  EXPECT_EQ(-1, EHopen("/nonexistent_hdfeos_dir/missing.hdf", DFACC_CREATE));
  EXPECT_EQ(-1, EHopen(non_hdf.c_str(), DFACC_READ));
  EXPECT_EQ(-1, EHopen(non_hdf.c_str(), DFACC_RDWR));

  // 2. DFACC_CREATE initializes HDFEOSVersion and StructMetadata.0.
  ScopedTempFile hdfeos_file(MakeUniqueTempFilePath("eh_create"));
  {
    ScopedEhFile fid(EHopen(hdfeos_file.c_str(), DFACC_CREATE));
    ASSERT_TRUE(fid);

    char version[64] = {};
    EXPECT_EQ(0, EHgetversion(fid.get(), version));
    EXPECT_THAT(version, StartsWith("HDFEOS_V"));

    // Duplicate write open on the same already-open file must fail.
    EXPECT_EQ(-1, EHopen(hdfeos_file.c_str(), DFACC_CREATE));
    EXPECT_EQ(-1, EHopen(hdfeos_file.c_str(), DFACC_RDWR));
  }

  // 3. Reopen existing HDF-EOS file with DFACC_RDWR and check conflict.
  {
    ScopedEhFile fid(EHopen(hdfeos_file.c_str(), DFACC_RDWR));
    ASSERT_TRUE(fid);
    EXPECT_EQ(-1, EHopen(hdfeos_file.c_str(), DFACC_RDWR));
  }

  // 4. Simultaneous DFACC_READ opens succeed with distinct file IDs.
  ScopedEhFile rd1(EHopen(hdfeos_file.c_str(), DFACC_READ));
  ScopedEhFile rd2(EHopen(hdfeos_file.c_str(), DFACC_READ));
  ASSERT_TRUE(rd1);
  ASSERT_TRUE(rd2);
  EXPECT_NE(rd1.get(), rd2.get());
}

TEST(EhApiTest, OpenRdwrBackfillsMissingHdfEosMetadata) {
  // 1. Plain HDF4 file created via SDstart lacks HDFEOSVersion and
  // StructMetadata.0.
  ScopedTempFile plain_hdf(MakeUniqueTempFilePath("eh_plain"));
  {
    ScopedSdHandle sd(SDstart(plain_hdf.c_str(), DFACC_CREATE));
    ASSERT_TRUE(sd);
  }

  {
    ScopedSdHandle sd(SDstart(plain_hdf.c_str(), DFACC_READ));
    ASSERT_TRUE(sd);
    EXPECT_EQ(-1, SDfindattr(sd.get(), "HDFEOSVersion"));
    EXPECT_EQ(-1, SDfindattr(sd.get(), "StructMetadata.0"));
  }
  {
    ScopedEhFile rd_fid(EHopen(plain_hdf.c_str(), DFACC_READ));
    ASSERT_TRUE(rd_fid);
    char version[64] = {};
    EXPECT_EQ(-1, EHgetversion(rd_fid.get(), version));
  }

  // 2. Opening with DFACC_RDWR backfills HDFEOSVersion and StructMetadata.0.
  {
    ScopedEhFile rw_fid(EHopen(plain_hdf.c_str(), DFACC_RDWR));
    ASSERT_TRUE(rw_fid);
  }

  // 3. Both attributes are now present and readable on DFACC_READ reopen.
  ScopedEhFile fid(EHopen(plain_hdf.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  char version[64] = {};
  EXPECT_EQ(0, EHgetversion(fid.get(), version));
  EXPECT_THAT(version, StartsWith("HDFEOS_V"));

  int32_t hdf_fid = -1;
  int32_t sd_id = -1;
  ASSERT_EQ(0, EHidinfo(fid.get(), &hdf_fid, &sd_id));
  EXPECT_NE(-1, SDfindattr(sd_id, "HDFEOSVersion"));
  EXPECT_NE(-1, SDfindattr(sd_id, "StructMetadata.0"));

  char* meta_ptrs[2] = {nullptr, nullptr};
  ScopedCMemory meta_buf(
      EHmetagroup(sd_id, "Nonexistent", "s", nullptr, meta_ptrs));
  ASSERT_NE(nullptr, meta_buf.get());
  EXPECT_EQ(nullptr, meta_ptrs[0]);
}

TEST(EhApiTest, ChkFidIdInfoAndCloseValidation) {
  ScopedTempFile f1(MakeUniqueTempFilePath("eh_fid1"));
  ScopedTempFile f2(MakeUniqueTempFilePath("eh_fid2"));
  ScopedEhFile fid1(EHopen(f1.c_str(), DFACC_CREATE));
  ScopedEhFile fid2(EHopen(f2.c_str(), DFACC_CREATE));
  ASSERT_TRUE(fid1);
  ASSERT_TRUE(fid2);

  // Out-of-range fid fails EHchkfid, EHidinfo, and EHclose.
  int32_t hdf_fid = -1;
  int32_t sd_id = -1;
  uint8_t access = 0;
  EXPECT_EQ(-1, EHchkfid(-1, "test", &hdf_fid, &sd_id, &access));
  EXPECT_EQ(-1, EHchkfid(fid2.get() + 1000, "test", &hdf_fid, &sd_id, &access));
  EXPECT_EQ(-1, EHidinfo(-1, &hdf_fid, &sd_id));
  EXPECT_EQ(-1, EHclose(-1));
  EXPECT_EQ(-1, EHclose(fid2.get() + 1000));

  // Valid fid returns both underlying HDF4 handles.
  EXPECT_EQ(0, EHchkfid(fid1.get(), "test", &hdf_fid, &sd_id, &access));
  EXPECT_NE(-1, hdf_fid);
  EXPECT_NE(-1, sd_id);
  EXPECT_EQ(0, EHidinfo(fid2.get(), &hdf_fid, &sd_id));
  EXPECT_NE(-1, hdf_fid);
  EXPECT_NE(-1, sd_id);

  // Closing fid1 while fid2 stays open tests the inactive-slot branch in
  // EHchkfid (fid1 must not be passed to EHclose a second time).
  const int32_t closed_fid = fid1.Release();
  EXPECT_EQ(0, EHclose(closed_fid));
  EXPECT_EQ(-1, EHchkfid(closed_fid, "test", &hdf_fid, &sd_id, &access));
  EXPECT_EQ(-1, EHidinfo(closed_fid, &hdf_fid, &sd_id));
}

TEST(EhApiTest, ConvAngHandlesAllModes) {
  constexpr double kPi = std::numbers::pi;

  // RAD <-> DEG
  EXPECT_NEAR(90.0, EHconvAng(kPi / 2.0, HDFE_RAD_DEG), 1e-12);
  EXPECT_NEAR(-180.0, EHconvAng(-kPi, HDFE_RAD_DEG), 1e-12);
  EXPECT_NEAR(kPi, EHconvAng(180.0, HDFE_DEG_RAD), 1e-12);

  // DMS <-> DEG (packed DDDMMMSSS.SS format)
  EXPECT_NEAR(45.5, EHconvAng(45030000.0, HDFE_DMS_DEG), 1e-12);
  EXPECT_NEAR(-120.25, EHconvAng(-120015000.0, HDFE_DMS_DEG), 1e-12);
  EXPECT_NEAR(45030000.0, EHconvAng(45.5, HDFE_DEG_DMS), 1e-7);
  EXPECT_NEAR(-120015000.0, EHconvAng(-120.25, HDFE_DEG_DMS), 1e-7);

  // Fractional degrees with non-zero minutes and seconds in DEG_DMS.
  EXPECT_NEAR(1059030.0,
              EHconvAng(1.0 + 59.0 / 60.0 + 30.0 / 3600.0, HDFE_DEG_DMS), 1e-3);

  // RAD <-> DMS
  EXPECT_NEAR(45000000.0, EHconvAng(kPi / 4.0, HDFE_RAD_DMS), 1e-5);
  EXPECT_NEAR(-45000000.0, EHconvAng(-kPi / 4.0, HDFE_RAD_DMS), 1e-5);
  EXPECT_NEAR(30000.0, EHconvAng(0.5 * (kPi / 180.0), HDFE_RAD_DMS), 1e-5);
  EXPECT_NEAR(kPi / 2.0, EHconvAng(90000000.0, HDFE_DMS_RAD), 1e-12);
  EXPECT_NEAR(-kPi / 4.0, EHconvAng(-45000000.0, HDFE_DMS_RAD), 1e-12);

  // Invalid conversion code falls into default branch and returns initial 0.0.
  EXPECT_DOUBLE_EQ(0.0, EHconvAng(10.0, 99));
}

TEST(EhApiTest, StringAndFieldListUtilities) {
  // EHparsestr with length output and nullptr length output
  char* ptrs[8] = {};
  int32_t lens[8] = {};
  EXPECT_EQ(3, EHparsestr("alpha,beta,gamma", ',', ptrs, std::size(ptrs), lens,
                          std::size(lens)));
  EXPECT_EQ(5, lens[0]);
  EXPECT_EQ("alpha", std::string(ptrs[0], lens[0]));
  EXPECT_EQ(4, lens[1]);
  EXPECT_EQ("beta", std::string(ptrs[1], lens[1]));
  EXPECT_EQ(5, lens[2]);
  EXPECT_EQ("gamma", std::string(ptrs[2], lens[2]));
  EXPECT_EQ(3, EHparsestr("alpha,beta,gamma", ',', ptrs, std::size(ptrs),
                          nullptr, 0));
  EXPECT_STREQ("gamma", ptrs[2]);

  EXPECT_EQ(
      1, EHparsestr("solo", ',', ptrs, std::size(ptrs), lens, std::size(lens)));
  EXPECT_EQ(4, lens[0]);
  EXPECT_EQ(
      3, EHparsestr("a,b,", ',', ptrs, std::size(ptrs), lens, std::size(lens)));
  EXPECT_EQ(0, lens[2]);
  EXPECT_EQ(0,
            EHparsestr("", ',', ptrs, std::size(ptrs), lens, std::size(lens)));

  // EHstrwithin(target, comma_separated_list, delim) returns 0-based index.
  EXPECT_EQ(0, EHstrwithin("one", "one,two,three", ','));
  EXPECT_EQ(1, EHstrwithin("two", "one,two,three", ','));
  EXPECT_EQ(2, EHstrwithin("three", "one,two,three", ','));
  EXPECT_EQ(-1, EHstrwithin("tw", "one,two,three", ','));
  EXPECT_EQ(-1, EHstrwithin("four", "one,two,three", ','));
  // Empty target string is safe; do not pass an empty comma list (second arg)
  // because calloc(0) overflows at EHparsestr pntr[0] write.
  EXPECT_EQ(-1, EHstrwithin("", "one,two,three", ','));

  // EHloadliststr
  char t1[] = "first";
  char t2[] = "second";
  char t3[] = "third";
  char* entries[] = {t1, t2, t3};
  char joined[64] = {};
  EHloadliststr(entries, 3, joined, ',');
  EXPECT_STREQ("first,second,third", joined);

  // nentries == 0 leaves liststr unmodified.
  char empty_joined[16] = "sentinel";
  EHloadliststr(entries, 0, empty_joined, ',');
  EXPECT_STREQ("sentinel", empty_joined);

  // EHrevflds (do not pass "" to EHrevflds: calloc(0) overflows at EHparsestr
  // pntr[0] write).
  char reversed[64] = {};
  EHrevflds("ZDim,YDim,XDim", reversed);
  EXPECT_STREQ("XDim,YDim,ZDim", reversed);
  EHrevflds("\"ZDim\",\"YDim\"", reversed);
  EXPECT_STREQ("\"YDim\",\"ZDim\"", reversed);
  EHrevflds("OnlyDim", reversed);
  EXPECT_STREQ("OnlyDim", reversed);
}

TEST(EhApiTest, NumStrMapsAllHdfNumberTypes) {
  EXPECT_EQ(DFNT_INT8, EHnumstr("DFNT_INT8"));
  EXPECT_EQ(DFNT_UINT8, EHnumstr("DFNT_UINT8"));
  EXPECT_EQ(DFNT_INT16, EHnumstr("DFNT_INT16"));
  EXPECT_EQ(DFNT_UINT16, EHnumstr("DFNT_UINT16"));
  EXPECT_EQ(DFNT_INT32, EHnumstr("DFNT_INT32"));
  EXPECT_EQ(DFNT_UINT32, EHnumstr("DFNT_UINT32"));
  EXPECT_EQ(DFNT_FLOAT32, EHnumstr("DFNT_FLOAT32"));
  EXPECT_EQ(DFNT_FLOAT64, EHnumstr("DFNT_FLOAT64"));
  EXPECT_EQ(DFNT_CHAR8, EHnumstr("DFNT_CHAR8"));
  EXPECT_EQ(DFNT_UCHAR8, EHnumstr("DFNT_UCHAR8"));
  EXPECT_EQ(DFNT_NONE, EHnumstr("DFNT_NONE"));
  EXPECT_EQ(DFNT_NONE, EHnumstr("UNKNOWN_TYPE"));
}

TEST(EhApiTest, GetMetaValueAndMetaGroupMultiChunk) {
  // 1. EHgetmetavalue: found, missing, out-of-range metaptrs[1], no newline.
  constexpr std::string_view kMeta =
      "FirstKey=10\nSecondKey=\"abc\"\nNoNewline=99";
  std::vector<char> mut_meta(kMeta.begin(), kMeta.end());
  mut_meta.push_back('\0');
  char* full_ptrs[2] = {mut_meta.data(), mut_meta.data() + kMeta.size()};
  char value[128] = {};
  EXPECT_EQ(0, EHgetmetavalue(full_ptrs, "FirstKey", value));
  EXPECT_STREQ("10", value);
  EXPECT_EQ(-1, EHgetmetavalue(full_ptrs, "MissingKey", value));
  EXPECT_EQ(-1, EHgetmetavalue(full_ptrs, "NoNewline", value));

  char* trunc_ptrs[2] = {mut_meta.data(), mut_meta.data() + 10};
  EXPECT_EQ(-1, EHgetmetavalue(trunc_ptrs, "SecondKey", value));

  // 2. EHmetagroup across StructMetadata.0 + StructMetadata.1 and all 3 types.
  ScopedTempFile hdf_file(MakeUniqueTempFilePath("eh_metagrp"));
  {
    ScopedSdHandle sd(SDstart(hdf_file.c_str(), DFACC_CREATE));
    ASSERT_TRUE(sd);
    ASSERT_TRUE(SetSdCharAttr(sd.get(), "HDFEOSVersion", "HDFEOS_V2.12"));
    ASSERT_TRUE(SetSdCharAttr(sd.get(), "StructMetadata.0",
                              "GROUP=SwathStructure\n"
                              "\tGROUP=SWATH_1\n"
                              "\t\tSwathName=\"TestSwath\"\n"
                              "\t\tGROUP=Dimension\n"
                              "\t\t\tOBJECT=Dimension_1\n"
                              "\t\t\t\tDimensionName=\"X\"\n"
                              "\t\t\t\tSize=4\n"
                              "\t\t\tEND_OBJECT=Dimension_1\n"
                              "\t\tEND_GROUP=Dimension\n"
                              "\tEND_GROUP=SWATH_1\n"
                              "\tGROUP=\"LegacySwath\"\n"
                              "\t\tGROUP=Dimension\n"
                              "\t\t\tOBJECT=Dimension_1\n"
                              "\t\t\t\tDimensionName=\"L\"\n"
                              "\t\t\t\tSize=9\n"
                              "\t\t\tEND_OBJECT=Dimension_1\n"
                              "\t\tEND_GROUP=Dimension\n"
                              "\tEND_GROUP=\"LegacySwath\"\n"
                              "END_GROUP=SwathStructure\n"));
    ASSERT_TRUE(SetSdCharAttr(sd.get(), "StructMetadata.1",
                              "GROUP=GridStructure\n"
                              "\tGROUP=GRID_1\n"
                              "\t\tGridName=\"TestGrid\"\n"
                              "\tEND_GROUP=GRID_1\n"
                              "END_GROUP=GridStructure\n"
                              "GROUP=PointStructure\n"
                              "\tGROUP=POINT_1\n"
                              "\t\tPointName=\"TestPoint\"\n"
                              "\tEND_GROUP=POINT_1\n"
                              "END_GROUP=PointStructure\n"));
  }

  ScopedEhFile fid(EHopen(hdf_file.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  int32_t hdf_fid = -1;
  int32_t sd_id = -1;
  ASSERT_EQ(0, EHidinfo(fid.get(), &hdf_fid, &sd_id));

  char* metaptrs[2] = {nullptr, nullptr};
  {
    ScopedCMemory buf(EHmetagroup(sd_id, "TestSwath", "s", nullptr, metaptrs));
    ASSERT_NE(nullptr, buf.get());
    ASSERT_NE(nullptr, metaptrs[0]);
    EXPECT_THAT(metaptrs[0], HasSubstr("SwathName=\"TestSwath\""));
  }
  {
    ScopedCMemory buf(
        EHmetagroup(sd_id, "TestSwath", "s", "Dimension", metaptrs));
    ASSERT_NE(nullptr, buf.get());
    ASSERT_NE(nullptr, metaptrs[0]);
    EXPECT_EQ(0, EHgetmetavalue(metaptrs, "Size", value));
    EXPECT_STREQ("4", value);
  }
  {
    // Old-style GROUP="LegacySwath" syntax triggers quoted-group fallback.
    ScopedCMemory buf(
        EHmetagroup(sd_id, "LegacySwath", "s", "Dimension", metaptrs));
    ASSERT_NE(nullptr, buf.get());
    ASSERT_NE(nullptr, metaptrs[0]);
    EXPECT_EQ(0, EHgetmetavalue(metaptrs, "Size", value));
    EXPECT_STREQ("9", value);
  }
  {
    ScopedCMemory buf(
        EHmetagroup(sd_id, "TestSwath", "s", "MissingGroup", metaptrs));
    ASSERT_NE(nullptr, buf.get());
    EXPECT_EQ(nullptr, metaptrs[0]);
  }
  {
    ScopedCMemory buf(
        EHmetagroup(sd_id, "MissingSwath", "s", nullptr, metaptrs));
    ASSERT_NE(nullptr, buf.get());
    EXPECT_EQ(nullptr, metaptrs[0]);
  }
  {
    ScopedCMemory buf(EHmetagroup(sd_id, "TestGrid", "g", nullptr, metaptrs));
    ASSERT_NE(nullptr, buf.get());
    EXPECT_NE(nullptr, metaptrs[0]);
  }
  {
    ScopedCMemory buf(EHmetagroup(sd_id, "TestPoint", "p", nullptr, metaptrs));
    ASSERT_NE(nullptr, buf.get());
    EXPECT_NE(nullptr, metaptrs[0]);
  }
}

TEST(EhApiTest, GetIdVgroupAndVdataLookups) {
  ScopedTempFile hdf_file(MakeUniqueTempFilePath("eh_getid"));
  int32_t root_ref = -1;
  int32_t empty_ref = -1;
  {
    ScopedEhFile eh_fid(EHopen(hdf_file.c_str(), DFACC_CREATE));
    ASSERT_TRUE(eh_fid);
    int32_t hdf_fid = -1;
    int32_t sd_id = -1;
    ASSERT_EQ(0, EHidinfo(eh_fid.get(), &hdf_fid, &sd_id));

    ScopedVgroup root_vg;
    ASSERT_TRUE(CreateNamedVgroup(hdf_fid, "RootVg", "SWATH", &root_vg));
    root_ref = VQueryref(root_vg.get());

    ScopedVgroup child_vg;
    ASSERT_TRUE(CreateNamedVgroup(hdf_fid, "ChildVg", "SWATH Vgroup", &child_vg,
                                  root_vg.get()));

    ScopedVgroup empty_vg;
    ASSERT_TRUE(CreateNamedVgroup(hdf_fid, "EmptyVg", "SWATH Vgroup", &empty_vg,
                                  root_vg.get()));
    empty_ref = VQueryref(empty_vg.get());

    int32_t val = 42;
    ASSERT_TRUE(AddVdataToVgroup(hdf_fid, root_vg.get(), "MyVdata", "Val",
                                 DFNT_INT32, 1, &val));
  }

  ScopedEhFile fid(EHopen(hdf_file.c_str(), DFACC_RDWR));
  ASSERT_TRUE(fid);
  int32_t hdf_fid = -1;
  int32_t sd_id = -1;
  ASSERT_EQ(0, EHidinfo(fid.get(), &hdf_fid, &sd_id));

  // code == 0 (Vgroup) and code == 1 (Vdata) lookups inside RootVg and EmptyVg.
  ASSERT_NE(-1, root_ref);
  ScopedVgroup root_vg(Vattach(hdf_fid, root_ref, "r"));
  ASSERT_TRUE(root_vg);

  {
    ScopedVgroup child_vg(EHgetid(hdf_fid, root_vg.get(), "ChildVg", 0, "r"));
    EXPECT_TRUE(child_vg);
  }
  EXPECT_EQ(-1, EHgetid(hdf_fid, root_vg.get(), "MissingChildVg", 0, "r"));

  // code == 1 (Vdata): skips preceding DFTAG_VG entries in RootVg.
  // Detach vdata before re-scanning RootVg: upstream HDF4 VSdetach skips
  // HAremove_atom when nattach > 0, which otherwise leaks the extra read atom.
  {
    ScopedVdata vdata(EHgetid(hdf_fid, root_vg.get(), "MyVdata", 1, "r"));
    EXPECT_TRUE(vdata);
  }
  EXPECT_EQ(-1, EHgetid(hdf_fid, root_vg.get(), "MissingVdata", 1, "r"));

  // Empty Vgroup hits nObjects == 0 for both code == 0 and code == 1.
  ScopedVgroup empty_vg(Vattach(hdf_fid, empty_ref, "r"));
  ASSERT_TRUE(empty_vg);
  EXPECT_EQ(-1, EHgetid(hdf_fid, empty_vg.get(), "Anything", 0, "r"));
  EXPECT_EQ(-1, EHgetid(hdf_fid, empty_vg.get(), "Anything", 1, "r"));
}

TEST(EhApiTest, AttrAttrInfoAttrCatAndInquire) {
  ScopedTempFile hdf_file(MakeUniqueTempFilePath("eh_attrs"));
  {
    ScopedEhFile fid(EHopen(hdf_file.c_str(), DFACC_CREATE));
    ASSERT_TRUE(fid);
    int32_t hdf_fid = -1;
    int32_t sd_id = -1;
    ASSERT_EQ(0, EHidinfo(fid.get(), &hdf_fid, &sd_id));

    ScopedVgroup swath1;
    ASSERT_TRUE(CreateNamedVgroup(hdf_fid, "SwathAlpha", "SWATH", &swath1));

    ScopedVgroup swath2;
    ASSERT_TRUE(CreateNamedVgroup(hdf_fid, "SwathBeta", "SWATH", &swath2));

    ScopedVgroup attr_vg;
    ASSERT_TRUE(CreateNamedVgroup(hdf_fid, "Swath Attributes", "SWATH Vgroup",
                                  &attr_vg, swath1.get()));

    // Write user attributes and reserved HDF-EOS internal attributes.
    // EHattr/EHattrinfo/EHattrcat take raw HDFfid (from EHidinfo).
    std::array<int32_t, 3> int_vals = {10, 20, 30};
    EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "IntAttr", DFNT_INT32, 3, "w",
                        int_vals.data()));
    // Overwrite existing attribute.
    int_vals = {11, 22, 33};
    EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "IntAttr", DFNT_INT32, 3, "w",
                        int_vals.data()));

    float64 dbl_val = 3.5;
    EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "DblAttr", DFNT_FLOAT64, 1, "w",
                        &dbl_val));

    int32_t fv = -999;
    EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "_FV_Band1", DFNT_INT32, 1, "w",
                        &fv));
    int32_t idx_val = 0;
    EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "INDXMAP:G/D", DFNT_INT32, 1,
                        "w", &idx_val));
    int32_t bsom_val = 7;
    EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "_BLKSOM:0", DFNT_INT32, 1, "w",
                        &bsom_val));

    // Invalid wrcode leaves status == 0 on an empty Vgroup without creating a
    // Vdata.
    ScopedVgroup empty_attr_vg;
    ASSERT_TRUE(CreateNamedVgroup(hdf_fid, "EmptyAttrs", "SWATH Vgroup",
                                  &empty_attr_vg, swath2.get()));
    EXPECT_EQ(0, EHattr(hdf_fid, empty_attr_vg.get(), "IntAttr", DFNT_INT32, 3,
                        "x", int_vals.data()));
    int32_t empty_bufsz = -1;
    EXPECT_EQ(0,
              EHattrcat(hdf_fid, empty_attr_vg.get(), nullptr, &empty_bufsz));
    EXPECT_EQ(0, empty_bufsz);
  }

  ScopedEhFile fid(EHopen(hdf_file.c_str(), DFACC_READ));
  ASSERT_TRUE(fid);
  int32_t hdf_fid = -1;
  int32_t sd_id = -1;
  ASSERT_EQ(0, EHidinfo(fid.get(), &hdf_fid, &sd_id));

  ScopedVgroup swath_vg(Vattach(hdf_fid, Vfind(hdf_fid, "SwathAlpha"), "r"));
  ASSERT_TRUE(swath_vg);
  ScopedVgroup attr_vg(
      EHgetid(hdf_fid, swath_vg.get(), "Swath Attributes", 0, "r"));
  ASSERT_TRUE(attr_vg);

  // EHattr read & missing.
  std::array<int32_t, 3> read_ints{};
  EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "IntAttr", 0, 0, "r",
                      read_ints.data()));
  EXPECT_EQ((std::array<int32_t, 3>{11, 22, 33}), read_ints);
  float64 read_dbl = 0.0;
  EXPECT_EQ(0, EHattr(hdf_fid, attr_vg.get(), "DblAttr", 0, 0, "r", &read_dbl));
  EXPECT_DOUBLE_EQ(3.5, read_dbl);
  EXPECT_EQ(-1, EHattr(hdf_fid, attr_vg.get(), "NoSuchAttr", 0, 0, "r",
                       read_ints.data()));

  // EHattrinfo valid & missing.
  int32_t nt = 0;
  int32_t count = 0;
  EXPECT_EQ(0, EHattrinfo(hdf_fid, attr_vg.get(), "IntAttr", &nt, &count));
  EXPECT_EQ(DFNT_INT32, nt);
  EXPECT_EQ(3 * DFKNTsize(DFNT_INT32), count);
  EXPECT_EQ(-1, EHattrinfo(hdf_fid, attr_vg.get(), "MissingAttr", &nt, &count));

  // EHattrcat filters _FV_, INDXMAP:, and _BLKSOM:.
  int32_t bufsize = 0;
  EXPECT_EQ(2, EHattrcat(hdf_fid, attr_vg.get(), nullptr, &bufsize));
  EXPECT_GT(bufsize, 0);
  std::string attr_list(bufsize + 1, '\0');
  EXPECT_EQ(2, EHattrcat(hdf_fid, attr_vg.get(), attr_list.data(), &bufsize));
  EXPECT_STREQ("IntAttr,DblAttr", attr_list.c_str());

  // EHinquire finds both SWATH Vgroups and rejects nonexistent files.
  int32_t sw_bufsize = 0;
  EXPECT_EQ(2, EHinquire(hdf_file.c_str(), "SWATH", nullptr, &sw_bufsize));
  std::string sw_list(sw_bufsize + 1, '\0');
  EXPECT_EQ(2,
            EHinquire(hdf_file.c_str(), "SWATH", sw_list.data(), &sw_bufsize));
  EXPECT_STREQ("SwathAlpha,SwathBeta", sw_list.c_str());
  EXPECT_EQ(0, EHinquire("/nonexistent_hdfeos_dir/missing.hdf", "SWATH",
                         nullptr, &sw_bufsize));
  EXPECT_EQ(0, EHinquire(hdf_file.c_str(), "GRID", nullptr, &sw_bufsize));
}

// TODO: b/335317901 - Remaining uncovered branches in EHapi.c are OOM
// allocation failures, SDstart == -1 after Hopen succeeds, Solaris NFS
// errno == 150/151 checks in EHopen, IEEE-754-unreachable sec/min == 60
// rounding-carry branches in EHconvAng, and unused file-limit utilities
// (EHreset_maxopenfiles, EHget_maxopenfiles, EHget_numfiles).

}  // namespace
}  // namespace autotest2
