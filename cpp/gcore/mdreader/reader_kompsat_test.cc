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
// Unit tests for GDALMDReaderKompsat (gcore/mdreader/reader_kompsat.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_kompsat.h
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_kompsat.cpp

#include "third_party/gdal/gcore/mdreader/reader_kompsat.h"

#include <cstddef>
#include <format>  // NOLINT(build/c++20)
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_cstringlist.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/autotest2/cpp/util/vsimem.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_mdreader.h"
#include "third_party/gdal/gcore/gdal_multidomainmetadata.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"
#include "third_party/gdal/port/cpl_string.h"
#include "third_party/gdal/port/cpl_vsi.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;
using ::testing::UnorderedElementsAreArray;

constexpr char kSuiteDir[] = "/vsimem/reader_kompsat_test";
constexpr std::string_view kMinimalTxt = "AUX_SATELLITE_NAME\tKOMPSAT-3\n";
constexpr std::string_view kMinimalRpc = "LINE_OFF: 1\n";

std::vector<std::string> MetadataFiles(const GDALMDReaderBase& reader) {
  const CPLStringList files(reader.GetMetadataFiles(), /*bTakeOwnership=*/TRUE);
  return CslToVector(files.List());
}

std::vector<std::string> Domain(GDALMDReaderBase& reader, const char* domain) {
  return CslToVector(reader.GetMetadataDomain(domain));
}

void ExpectMdType(GDALMDReaderBase& reader, std::string_view md_type) {
  EXPECT_THAT(Domain(reader, MD_DOMAIN_DEFAULT),
              ElementsAre(std::format("METADATATYPE={}", md_type)));
}

void ExpectNullImdAndImagery(GDALMDReaderBase& reader) {
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));
}

void ExpectNoCplError() {
  EXPECT_STREQ("", CPLGetLastErrorMsg());
  EXPECT_EQ(CE_None, CPLGetLastErrorType());
  EXPECT_EQ(CPLE_None, CPLGetLastErrorNo());
  EXPECT_EQ(0u, CPLGetErrorCounter());
}

void ExpectAndResetFailure(CPLErrorNum err_no, std::string_view msg_substr) {
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(err_no, CPLGetLastErrorNo());
  EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr(msg_substr));
  EXPECT_EQ(1u, CPLGetErrorCounter());
  CPLErrorReset();
}

class ReaderKompsatTest : public ::testing::Test {
 protected:
  static void TearDownTestSuite() { VSIRmdirRecursive(kSuiteDir); }

  void SetUp() override {
    dir_ = std::format(
        "{}/{}", kSuiteDir,
        ::testing::UnitTest::GetInstance()->current_test_info()->name());
    CPLErrorReset();
  }

  void TearDown() override {
    // Enforce zero unexpected CPL errors before clearing TLS state.
    ExpectNoCplError();
    // Destroy VsiMemTempWrappers before VSIRmdirRecursive (they CHECK unlink).
    files_.clear();
    VSIRmdirRecursive(dir_.c_str());
    CPLErrorReset();
  }

  std::string Path(std::string_view name) const {
    return std::format("{}/{}", dir_, name);
  }

  std::string Write(std::string_view name, std::string_view data) {
    const std::string path = Path(name);
    // Erase first so any prior wrapper unlinks before the replacement is made.
    files_.erase(path);
    files_.try_emplace(path, path, std::string(data));
    return path;
  }

  GDALMDReaderKompsat MakeReader(std::string_view tif_name,
                                 CSLConstList siblings = nullptr) const {
    return GDALMDReaderKompsat(Path(tif_name).c_str(), siblings);
  }

  std::vector<std::string> FoundFiles(std::string_view tif_name,
                                      CSLConstList siblings = nullptr) const {
    const auto reader = MakeReader(tif_name, siblings);
    EXPECT_TRUE(reader.HasRequiredFiles()) << tif_name;
    return MetadataFiles(reader);
  }

  std::vector<std::string> LoadTxtImagery(std::string_view stem,
                                          std::string_view txt_content) {
    Write(std::format("{}.txt", stem), txt_content);
    auto reader = MakeReader(std::format("{}.tif", stem));
    return Domain(reader, MD_DOMAIN_IMAGERY);
  }

  // Each call uses a fresh GDALMDReaderManager because GetReader() overwrites
  // m_pReader without deleting a prior reader.
  void ExpectNoDispatch(std::string_view tif_name, GUInt32 mask,
                        CSLConstList siblings = nullptr) const {
    SCOPED_TRACE(std::format("{} mask={:#x}", tif_name, mask));
    GDALMDReaderManager manager;
    EXPECT_EQ(nullptr,
              manager.GetReader(Path(tif_name).c_str(), siblings, mask));
  }

  void ExpectDispatchedType(std::string_view tif_name, GUInt32 mask,
                            std::string_view md_type,
                            CSLConstList siblings = nullptr) const {
    SCOPED_TRACE(std::format("{} mask={:#x}", tif_name, mask));
    GDALMDReaderManager manager;
    auto* const reader =
        manager.GetReader(Path(tif_name).c_str(), siblings, mask);
    EXPECT_NE(nullptr, reader);
    if (reader == nullptr) return;
    ExpectMdType(*reader, md_type);
  }

 private:
  std::string dir_;
  std::unordered_map<std::string, VsiMemTempWrapper> files_;
};

using Rpc = GDALRPCInfoV2;

struct RpcScalarSpec {
  std::string_view key;
  std::string_view text;
  double val;
  double Rpc::* field;
};

constexpr RpcScalarSpec kRpcScalars[] = {
    {.key = RPC_ERR_BIAS,
     .text = "1.25 meters",
     .val = 1.25,
     .field = &Rpc::dfERR_BIAS},
    {.key = RPC_ERR_RAND,
     .text = "0.50 meters",
     .val = 0.5,
     .field = &Rpc::dfERR_RAND},
    {.key = RPC_LINE_OFF,
     .text = "1937.50 pixels",
     .val = 1937.5,
     .field = &Rpc::dfLINE_OFF},
    {.key = RPC_SAMP_OFF,
     .text = "1874.25 pixels",
     .val = 1874.25,
     .field = &Rpc::dfSAMP_OFF},
    {.key = RPC_LAT_OFF,
     .text = "37.5625 degrees",
     .val = 37.5625,
     .field = &Rpc::dfLAT_OFF},
    {.key = RPC_LONG_OFF,
     .text = "126.9375 degrees",
     .val = 126.9375,
     .field = &Rpc::dfLONG_OFF},
    {.key = RPC_HEIGHT_OFF,
     .text = "168.75 meters",
     .val = 168.75,
     .field = &Rpc::dfHEIGHT_OFF},
    {.key = RPC_LINE_SCALE,
     .text = "1938.0 pixels",
     .val = 1938.0,
     .field = &Rpc::dfLINE_SCALE},
    {.key = RPC_SAMP_SCALE,
     .text = "1875.0 pixels",
     .val = 1875.0,
     .field = &Rpc::dfSAMP_SCALE},
    {.key = RPC_LAT_SCALE,
     .text = "0.0625 degrees",
     .val = 0.0625,
     .field = &Rpc::dfLAT_SCALE},
    {.key = RPC_LONG_SCALE,
     .text = "0.125 degrees",
     .val = 0.125,
     .field = &Rpc::dfLONG_SCALE},
    {.key = RPC_HEIGHT_SCALE,
     .text = "500.0 meters",
     .val = 500.0,
     .field = &Rpc::dfHEIGHT_SCALE},
};
static_assert(std::size(kRpcScalars) == 12);

struct RpcCoeffSpec {
  std::string_view key;
  double (Rpc::*field)[20];
};

constexpr RpcCoeffSpec kRpcCoeffs[] = {
    {.key = RPC_LINE_NUM_COEFF, .field = &Rpc::adfLINE_NUM_COEFF},
    {.key = RPC_LINE_DEN_COEFF, .field = &Rpc::adfLINE_DEN_COEFF},
    {.key = RPC_SAMP_NUM_COEFF, .field = &Rpc::adfSAMP_NUM_COEFF},
    {.key = RPC_SAMP_DEN_COEFF, .field = &Rpc::adfSAMP_DEN_COEFF},
};
static_assert(std::size(kRpcCoeffs) == 4);

constexpr double RpcCoeffValue(int arr, int idx) {
  const double sign = (idx % 2 == 0) ? 1.0 : -1.0;
  return sign * (static_cast<double>((arr + 1) * 100 + (idx + 1)) / 1000.0);
}

std::string RpcCoeffText(int arr, int idx) {
  return std::format("{}0.{}{:02}", idx % 2 == 0 ? '+' : '-', arr + 1, idx + 1);
}

struct RpcFixture {
  std::string rpc_text;
  std::vector<std::string> expected_domain;
  bool include_err_fields = true;
};

// Builds a Kompsat .rpc payload (with tab+space separator after ':' as in KARI
// files) and the exact expected RPC metadata entries produced by
// GDALLoadRPCFile (which strips leading spaces/tabs and appends a trailing
// space to each 20-coeff value).
RpcFixture BuildRpcFixture(bool include_err_fields = true) {
  RpcFixture out;
  out.include_err_fields = include_err_fields;
  for (const RpcScalarSpec& s : kRpcScalars) {
    if (!include_err_fields &&
        (s.key == RPC_ERR_BIAS || s.key == RPC_ERR_RAND)) {
      continue;
    }
    out.rpc_text += std::format("{}:\t {}\n", s.key, s.text);
    out.expected_domain.push_back(std::format("{}={}", s.key, s.text));
  }
  for (int arr = 0; arr < std::ssize(kRpcCoeffs); ++arr) {
    const RpcCoeffSpec& c = kRpcCoeffs[arr];
    std::string spaced;
    for (int idx = 0; idx < 20; ++idx) {
      const std::string val = RpcCoeffText(arr, idx);
      out.rpc_text += std::format("{}_{}:\t{}\n", c.key, idx + 1, val);
      spaced += std::format("{} ", val);
    }
    out.expected_domain.push_back(std::format("{}={}", c.key, spaced));
  }
  return out;
}

void ExpectRpcMatchesFixture(CSLConstList rpc_md, const RpcFixture& rpc) {
  EXPECT_NE(nullptr, rpc_md);
  if (rpc_md == nullptr) return;
  EXPECT_THAT(CslToVector(rpc_md),
              UnorderedElementsAreArray(rpc.expected_domain));

  GDALRPCInfoV2 info{};
  const int extracted = GDALExtractRPCInfoV2(rpc_md, &info);
  EXPECT_EQ(TRUE, extracted);
  if (extracted != TRUE) return;

  for (const RpcScalarSpec& s : kRpcScalars) {
    const double want = (!rpc.include_err_fields &&
                         (s.key == RPC_ERR_BIAS || s.key == RPC_ERR_RAND))
                            ? -1.0
                            : s.val;
    EXPECT_DOUBLE_EQ(want, info.*(s.field)) << s.key;
  }
  EXPECT_DOUBLE_EQ(-180.0, info.dfMIN_LONG);
  EXPECT_DOUBLE_EQ(-90.0, info.dfMIN_LAT);
  EXPECT_DOUBLE_EQ(180.0, info.dfMAX_LONG);
  EXPECT_DOUBLE_EQ(90.0, info.dfMAX_LAT);
  for (int arr = 0; arr < std::ssize(kRpcCoeffs); ++arr) {
    for (int idx = 0; idx < 20; ++idx) {
      EXPECT_NEAR(RpcCoeffValue(arr, idx), (info.*(kRpcCoeffs[arr].field))[idx],
                  1e-12)
          << kRpcCoeffs[arr].key << "[" << idx << "]";
    }
  }
}

// Sidecar discovery, case precedence, siblings, and GDALMDReaderManager.

TEST_F(ReaderKompsatTest, NoSidecarFilesPresent) {
  auto reader = MakeReader("scene.tif");
  EXPECT_FALSE(reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(reader), IsEmpty());

  // Direct metadata query still populates METADATATYPE=KARI cleanly.
  ExpectMdType(reader, "KARI");
  ExpectNullImdAndImagery(reader);
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_RPC));

  ExpectNoDispatch("scene.tif", MDR_KOMPSAT);
}

TEST_F(ReaderKompsatTest, HasRequiredFilesOrderAndCasePrecedence) {
  // 1. .TXT alone is insufficient for HasRequiredFiles(), though
  // GetMetadataFiles and direct metadata queries still inspect it while leaving
  // RPC null.
  const std::string only_txt = Write("only_txt.TXT", kMinimalTxt);
  auto txt_reader = MakeReader("only_txt.tif");
  EXPECT_FALSE(txt_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(txt_reader), ElementsAre(only_txt));
  ExpectMdType(txt_reader, "KARI");
  EXPECT_THAT(Domain(txt_reader, MD_DOMAIN_IMD),
              ElementsAre("AUX_SATELLITE_NAME=KOMPSAT-3"));
  EXPECT_THAT(Domain(txt_reader, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=KOMPSAT-3"));
  EXPECT_EQ(nullptr, txt_reader.GetMetadataDomain(MD_DOMAIN_RPC));

  // 2. .RPC alone is insufficient for HasRequiredFiles(), though direct queries
  // still load RPC while leaving IMD and IMAGERY null.
  const RpcFixture rpc = BuildRpcFixture();
  const std::string only_rpc = Write("only_rpc.RPC", rpc.rpc_text);
  auto rpc_reader = MakeReader("only_rpc.tif");
  EXPECT_FALSE(rpc_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(rpc_reader), ElementsAre(only_rpc));
  ExpectMdType(rpc_reader, "KARI");
  ExpectNullImdAndImagery(rpc_reader);
  ExpectRpcMatchesFixture(rpc_reader.GetMetadataDomain(MD_DOMAIN_RPC), rpc);

  // 3. Lowercase .txt + .rpc match when uppercase counterparts are absent; IMD
  // precedes RPC in GetMetadataFiles.
  const std::string low_txt = Write("scene.txt", kMinimalTxt);
  const std::string low_rpc = Write("scene.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("scene.tif"), ElementsAre(low_txt, low_rpc));

  // 4. Uppercase .TXT and .RPC take precedence over lowercase on /vsimem/.
  const std::string up_txt = Write("scene.TXT", kMinimalTxt);
  const std::string up_rpc = Write("scene.RPC", kMinimalRpc);
  EXPECT_THAT(FoundFiles("scene.tif"), ElementsAre(up_txt, up_rpc));

  // 5. Mixed casing across the pair (.TXT + .rpc and .txt + .RPC) matches.
  const std::string m1_txt = Write("mix1.TXT", kMinimalTxt);
  const std::string m1_rpc = Write("mix1.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("mix1.tif"), ElementsAre(m1_txt, m1_rpc));
  const std::string m2_txt = Write("mix2.txt", kMinimalTxt);
  const std::string m2_rpc = Write("mix2.RPC", kMinimalRpc);
  EXPECT_THAT(FoundFiles("mix2.tif"), ElementsAre(m2_txt, m2_rpc));

  // 6. Multi-dot basenames and dots in parent directory names match the full
  // basename (unlike EROS's dotted-prefix search).
  const std::string md_txt = Write("scene.part.txt", kMinimalTxt);
  const std::string md_rpc = Write("scene.part.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("scene.part.tif"), ElementsAre(md_txt, md_rpc));

  const std::string dir_txt = Write("dir.with.dots/scene.txt", kMinimalTxt);
  const std::string dir_rpc = Write("dir.with.dots/scene.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("dir.with.dots/scene.tif"),
              ElementsAre(dir_txt, dir_rpc));
}

TEST_F(ReaderKompsatTest, SiblingFileListControlsDiscovery) {
  Write("scene.TXT", kMinimalTxt);
  Write("scene.RPC", kMinimalRpc);

  // 1. Sibling list without metadata files hides files present on /vsimem/.
  constexpr const char* kOnlyTif[] = {"scene.tif", nullptr};
  const auto none_reader = MakeReader("scene.tif", kOnlyTif);
  EXPECT_FALSE(none_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(none_reader), IsEmpty());

  // 2. Sibling list containing only .TXT or only .RPC leaves
  // HasRequiredFiles() false.
  constexpr const char* kOnlyTxt[] = {"scene.tif", "scene.TXT", nullptr};
  const auto partial_txt = MakeReader("scene.tif", kOnlyTxt);
  EXPECT_FALSE(partial_txt.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(partial_txt), ElementsAre(Path("scene.TXT")));

  constexpr const char* kOnlyRpc[] = {"scene.tif", "scene.RPC", nullptr};
  const auto partial_rpc = MakeReader("scene.tif", kOnlyRpc);
  EXPECT_FALSE(partial_rpc.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(partial_rpc), ElementsAre(Path("scene.RPC")));

  // 3. Sibling list matches case-insensitively, preserves sibling casing,
  // loads metadata, and dispatches through GDALMDReaderManager.
  const RpcFixture rpc = BuildRpcFixture();
  const std::string mixed_txt = Write("case.TxT", kMinimalTxt);
  const std::string mixed_rpc = Write("case.RpC", rpc.rpc_text);
  constexpr const char* kMixed[] = {"case.tif", "case.RpC", "case.TxT",
                                    nullptr};
  EXPECT_THAT(FoundFiles("case.tif", kMixed),
              ElementsAre(mixed_txt, mixed_rpc));
  auto mixed_reader = MakeReader("case.tif", kMixed);
  EXPECT_THAT(Domain(mixed_reader, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=KOMPSAT-3"));
  ExpectRpcMatchesFixture(mixed_reader.GetMetadataDomain(MD_DOMAIN_RPC), rpc);
  ExpectDispatchedType("case.tif", MDR_ANY, "KARI", kMixed);
}

TEST_F(ReaderKompsatTest, ManagerDispatchesKompsatWithDefaultMask) {
  const RpcFixture rpc = BuildRpcFixture();
  const std::string tif = Path("mgr.tif");
  Write("mgr.txt",
        "AUX_SATELLITE_NAME\tKOMPSAT2\n"
        "AUX_SATELLITE_SENSOR\tMSC\n"
        "AUX_CLOUD_STATUS\t12\n"
        "AUX_STRIP_ACQ_DATE_UT\t20070501\n"
        "AUX_STRIP_ACQ_START_UT\t070000.000000\n");
  Write("mgr.rpc", rpc.rpc_text);

  // 1. Selected under MDR_ANY when both .txt and .rpc exist.
  GDALMDReaderManager manager;
  auto* const reader = manager.GetReader(tif.c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, reader);
  ExpectMdType(*reader, "KARI");
  EXPECT_THAT(Domain(*reader, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=KOMPSAT2 MSC", "CLOUDCOVER=12",
                                   "ACQUISITIONDATETIME=2007-05-01 07:00:00"));
  ExpectRpcMatchesFixture(reader->GetMetadataDomain(MD_DOMAIN_RPC), rpc);

  // 2. Clearing MDR_KOMPSAT falls through to EROS (which accepts .rpc alone);
  // clearing both returns nullptr.
  ExpectDispatchedType("mgr.tif", MDR_ANY & ~MDR_KOMPSAT, "EROS");
  ExpectNoDispatch("mgr.tif", MDR_ANY & ~(MDR_KOMPSAT | MDR_EROS));

  // 3. With .txt + .rpc + .pass, MDR_ANY picks Kompsat ahead of EROS.
  Write("both_ke.txt", kMinimalTxt);
  Write("both_ke.rpc", rpc.rpc_text);
  Write("both_ke.pass", "satellite           EROS-B1\n");
  ExpectDispatchedType("both_ke.tif", MDR_ANY, "KARI");

  // 4. With RapidEye _metadata.xml + .txt + .rpc, MDR_ANY picks RapidEye
  // (immediate predecessor MDR_RE); explicit MDR_KOMPSAT selects Kompsat.
  Write("re_prio_metadata.xml",
        "<?xml version=\"1.0\"?><re:EarthObservation/>");
  Write("re_prio.txt", kMinimalTxt);
  Write("re_prio.rpc", rpc.rpc_text);
  ExpectDispatchedType("re_prio.tif", MDR_ANY, "RE");
  GDALMDReaderManager kari_mgr;
  auto* const kari_reader =
      kari_mgr.GetReader(Path("re_prio.tif").c_str(), nullptr, MDR_KOMPSAT);
  ASSERT_NE(nullptr, kari_reader);
  ExpectMdType(*kari_reader, "KARI");
  EXPECT_THAT(Domain(*kari_reader, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=KOMPSAT-3"));

  // 5. Partial sidecars: .txt alone matches nothing under MDR_ANY; .rpc alone
  // falls through to EROS under MDR_ANY and returns nullptr under MDR_KOMPSAT.
  Write("txt_only.txt", kMinimalTxt);
  ExpectNoDispatch("txt_only.tif", MDR_ANY);
  Write("rpc_only.rpc", rpc.rpc_text);
  ExpectNoDispatch("rpc_only.tif", MDR_KOMPSAT);
  ExpectDispatchedType("rpc_only.tif", MDR_ANY, "EROS");
}

// Metadata loading, FillMetadata, idempotency, .txt parsing, and error paths.

TEST_F(ReaderKompsatTest, LoadsTxtAndRpcSidecarsAndFillsMetadata) {
  const RpcFixture rpc = BuildRpcFixture();
  Write("scene.TXT",
        "AUX_IMAGE_LEVEL\tL1R\n"
        "AUX_SATELLITE_NAME\tKOMPSAT3A\n"
        "AUX_SATELLITE_SENSOR\tAEISS-A\n"
        "AUX_CLOUD_STATUS\t15\n"
        "AUX_STRIP_ACQ_DATE_UT\t20230515\n"
        "AUX_STRIP_ACQ_START_UT\t123456.789000\n"
        "BEGIN_IMG_BLOCK\n"
        "IMG_BAND\tPAN\n"
        "END_IMG_BLOCK\n");
  Write("scene.RPC", rpc.rpc_text);

  auto reader = MakeReader("scene.tif");
  EXPECT_FALSE(reader.FillMetadata(nullptr));

  // Pre-populate unrelated metadata (matching GTiff/JP2 callers) to verify
  // FillMetadata merges rather than overwriting existing entries.
  GDALMultiDomainMetadata mdmd;
  ASSERT_EQ(CE_None,
            mdmd.SetMetadataItem("AREA_OR_POINT", "Area", MD_DOMAIN_DEFAULT));
  ASSERT_TRUE(reader.FillMetadata(&mdmd));

  const auto want_imd = UnorderedElementsAre(
      "AUX_IMAGE_LEVEL=L1R", "AUX_SATELLITE_NAME=KOMPSAT3A",
      "AUX_SATELLITE_SENSOR=AEISS-A", "AUX_CLOUD_STATUS=15",
      "AUX_STRIP_ACQ_DATE_UT=20230515", "AUX_STRIP_ACQ_START_UT=123456.789000",
      "IMG.IMG_BAND=PAN");
  const auto want_imagery =
      UnorderedElementsAre("SATELLITEID=KOMPSAT3A AEISS-A", "CLOUDCOVER=15",
                           "ACQUISITIONDATETIME=2023-05-15 12:34:56");
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_DEFAULT)),
              UnorderedElementsAre("AREA_OR_POINT=Area", "METADATATYPE=KARI"));
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMD)), want_imd);
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMAGERY)), want_imagery);
  ExpectRpcMatchesFixture(mdmd.GetMetadata(MD_DOMAIN_RPC), rpc);

  // Subsequent domain queries hit m_bIsMetadataLoad early return cleanly.
  ExpectMdType(reader, "KARI");
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMD), want_imd);
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY), want_imagery);
  ExpectRpcMatchesFixture(reader.GetMetadataDomain(MD_DOMAIN_RPC), rpc);
}

TEST_F(ReaderKompsatTest, TxtParsingBlocksWhitespaceAndLongValues) {
  // 1. Tab separation, leading-space trimming after tab (leaving leading tabs
  // intact), internal spaces/'='/extra tabs in values, empty trimmed value,
  // CRLF endings, case-insensitive BEGIN_/END_ blocks, and non-nesting
  // replacement when a second BEGIN_ opens before END_.
  // Note: leading-tab lines inside BEGIN_*_BLOCK (reader_kompsat.cpp:221),
  // tabless lines, and bare trailing-tab lines ("KEY\t\n", where
  // j + 1 < nLineLenLimited leaves "\t" as the value) are intentionally
  // omitted because ReadTxtToList has upstream indexing quirks on those inputs.
  // ReadTxtToList uses char szName[512], CPLStrnlen(pszLine, 512), and
  // j + 1 < nLineLenLimited, so 510 is the longest key whose tab delimiter is
  // consumed (at 511 it stays on the value), and 600 checks that values are
  // not truncated at 512.
  const std::string long_val(600, 'x');
  const std::string max_key(510, 'k');
  Write("layout.txt", std::format("PLAIN\tvalue\r\n"
                                  "TRIMMED\t   spaced value\r\n"
                                  "LEADING_TAB\t\tvalue\r\n"
                                  "EXTRA\ta=b\tc d\n"
                                  "EMPTY_VAL\t   \n"
                                  "LONG_VAL\t{}\n"
                                  "{}\tv\n"
                                  "BEGIN_AUX_BLOCK\r\n"
                                  "LEVEL\tL1G\r\n"
                                  "END_AUX_BLOCK\r\n"
                                  "BEGIN_AUX_GENERAL_BLOCK\n"
                                  "GEN_KEY\tgen_val\n"
                                  "END_AUX_GENERAL_BLOCK\n"
                                  "END_UNUSED_BLOCK\n"
                                  "AFTER_END\ttop_level\n"
                                  "begin_outer_block\n"
                                  "OUTER_KEY\t  v1\n"
                                  "BEGIN_INNER_BLOCK\n"
                                  "INNER_KEY\tv2\n"
                                  "end_inner_block\n"
                                  "FINAL_TOP\tv3\n",
                                  long_val, max_key));

  auto reader = MakeReader("layout.tif");
  ExpectMdType(reader, "KARI");
  EXPECT_THAT(
      Domain(reader, MD_DOMAIN_IMD),
      UnorderedElementsAre(
          "PLAIN=value", "TRIMMED=spaced value", "LEADING_TAB=\tvalue",
          "EXTRA=a=b\tc d", "EMPTY_VAL=", std::format("LONG_VAL={}", long_val),
          std::format("{}=v", max_key), "AUX.LEVEL=L1G",
          "AUX_GENERAL.GEN_KEY=gen_val", "AFTER_END=top_level",
          "outer.OUTER_KEY=v1", "INNER.INNER_KEY=v2", "FINAL_TOP=v3"));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));

  // 2. Duplicate keys are retained in IMD (CSLAddNameValue), while IMAGERY
  // picks the first matching entry via CSLFetchNameValue.
  Write("dup.txt",
        "AUX_SATELLITE_NAME\tKOMPSAT3\n"
        "AUX_SATELLITE_NAME\tKOMPSAT3A\n"
        "AUX_CLOUD_STATUS\t10\n"
        "AUX_CLOUD_STATUS\t80\n");
  auto dup = MakeReader("dup.tif");
  EXPECT_THAT(
      Domain(dup, MD_DOMAIN_IMD),
      ElementsAre("AUX_SATELLITE_NAME=KOMPSAT3", "AUX_SATELLITE_NAME=KOMPSAT3A",
                  "AUX_CLOUD_STATUS=10", "AUX_CLOUD_STATUS=80"));
  EXPECT_THAT(Domain(dup, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=KOMPSAT3", "CLOUDCOVER=10"));
}

TEST_F(ReaderKompsatTest, EmptyUnreadableCorruptAndMinimalSidecarFiles) {
  const RpcFixture rpc = BuildRpcFixture();

  // 1. Empty .TXT and empty .RPC (CSLLoad/CSLLoad2 return nullptr without
  // error) leave their respective domains null while the valid sibling loads.
  Write("empty.TXT", "");
  Write("empty.RPC", rpc.rpc_text);
  auto empty_r = MakeReader("empty.tif");
  ExpectMdType(empty_r, "KARI");
  ExpectNullImdAndImagery(empty_r);
  ExpectRpcMatchesFixture(empty_r.GetMetadataDomain(MD_DOMAIN_RPC), rpc);
  ExpectNoCplError();

  Write("empty_rpc.TXT", kMinimalTxt);
  Write("empty_rpc.RPC", "");
  auto empty_rpc = MakeReader("empty_rpc.tif");
  ExpectMdType(empty_rpc, "KARI");
  EXPECT_THAT(Domain(empty_rpc, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=KOMPSAT-3"));
  EXPECT_EQ(nullptr, empty_rpc.GetMetadataDomain(MD_DOMAIN_RPC));
  ExpectNoCplError();

  // 2. Unreadable .TXT or .RPC (in sibling list, absent in /vsimem/):
  // CSLLoad/CSLLoad2 fail with CPLE_OpenFailed while the valid sibling loads.
  Write("ghost.RPC", rpc.rpc_text);
  constexpr const char* kGhostSiblings[] = {"ghost.tif", "ghost.TXT",
                                            "ghost.RPC", nullptr};
  auto ghost_reader = MakeReader("ghost.tif", kGhostSiblings);
  EXPECT_TRUE(ghost_reader.HasRequiredFiles());
  ExpectNoCplError();
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    ExpectMdType(ghost_reader, "KARI");
  }
  ExpectAndResetFailure(CPLE_OpenFailed, "unable to open file");
  ExpectNullImdAndImagery(ghost_reader);
  ExpectRpcMatchesFixture(ghost_reader.GetMetadataDomain(MD_DOMAIN_RPC), rpc);

  Write("ghost_rpc.TXT", kMinimalTxt);
  constexpr const char* kGhostRpcSiblings[] = {"ghost_rpc.tif", "ghost_rpc.TXT",
                                               "ghost_rpc.RPC", nullptr};
  auto ghost_rpc = MakeReader("ghost_rpc.tif", kGhostRpcSiblings);
  EXPECT_TRUE(ghost_rpc.HasRequiredFiles());
  ExpectNoCplError();
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    ExpectMdType(ghost_rpc, "KARI");
  }
  ExpectAndResetFailure(CPLE_OpenFailed, "unable to open file");
  EXPECT_THAT(Domain(ghost_rpc, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=KOMPSAT-3"));
  EXPECT_EQ(nullptr, ghost_rpc.GetMetadataDomain(MD_DOMAIN_RPC));

  // 3. Incomplete .RPC emits an error and leaves RPC null while .TXT loads.
  Write("bad_rpc.TXT", kMinimalTxt);
  Write("bad_rpc.RPC", "ERR_BIAS: 1.0\n");
  auto bad_rpc = MakeReader("bad_rpc.tif");
  ExpectNoCplError();
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    EXPECT_THAT(Domain(bad_rpc, MD_DOMAIN_IMAGERY),
                ElementsAre("SATELLITEID=KOMPSAT-3"));
  }
  ExpectAndResetFailure(CPLE_AppDefined, "LINE_OFF");
  EXPECT_EQ(nullptr, bad_rpc.GetMetadataDomain(MD_DOMAIN_RPC));

  // 4. Valid .RPC omitting optional ERR_BIAS and ERR_RAND (standard KARI
  // layout) loads cleanly and extracts default -1.0 for omitted error fields.
  const RpcFixture rpc_no_err = BuildRpcFixture(/*include_err_fields=*/false);
  Write("no_err.TXT", kMinimalTxt);
  Write("no_err.RPC", rpc_no_err.rpc_text);
  auto no_err = MakeReader("no_err.tif");
  ExpectMdType(no_err, "KARI");
  ExpectRpcMatchesFixture(no_err.GetMetadataDomain(MD_DOMAIN_RPC), rpc_no_err);
}

// IMAGERY extraction: satellite/sensor, cloud cover, and acquisition datetime.

TEST_F(ReaderKompsatTest, SatelliteAndSensorCombinationsAndQuoteStripping) {
  struct SatCase {
    std::string_view sat;
    std::string_view sensor;
    std::string_view want;  // empty means IMAGERY domain is null.
  };
  constexpr SatCase kCases[] = {
      {.sat = "KOMPSAT2", .sensor = "MSC", .want = "KOMPSAT2 MSC"},
      {.sat = "\"KOMPSAT3\"", .sensor = "'AEISS'", .want = "KOMPSAT3 AEISS"},
      {.sat = "'KOMPSAT3A'", .sensor = "", .want = "KOMPSAT3A"},
      {.sat = "", .sensor = "\"AEISS-A\"", .want = "AEISS-A"},
      {.sat = "", .sensor = "", .want = ""},
  };

  for (std::size_t i = 0; i < std::size(kCases); ++i) {
    const SatCase& tc = kCases[i];
    SCOPED_TRACE(std::format("{} / {}", tc.sat, tc.sensor));
    std::string body = "AUX_IMAGE_LEVEL\tL1R\n";
    if (!tc.sat.empty()) {
      body += std::format("AUX_SATELLITE_NAME\t{}\n", tc.sat);
    }
    if (!tc.sensor.empty()) {
      body += std::format("AUX_SATELLITE_SENSOR\t{}\n", tc.sensor);
    }
    const std::string stem = std::format("sat_{}", i);
    if (tc.want.empty()) {
      Write(std::format("{}.txt", stem), body);
      EXPECT_EQ(nullptr, MakeReader(std::format("{}.tif", stem))
                             .GetMetadataDomain(MD_DOMAIN_IMAGERY));
    } else {
      EXPECT_THAT(LoadTxtImagery(stem, body),
                  ElementsAre(std::format("SATELLITEID={}", tc.want)));
    }
  }

  // Keys scoped inside a BEGIN_*_BLOCK become GROUP.KEY and do not populate
  // top-level IMAGERY fields.
  Write("in_block.txt",
        "BEGIN_AUX_BLOCK\n"
        "AUX_SATELLITE_NAME\tKOMPSAT2\n"
        "AUX_CLOUD_STATUS\t10\n"
        "AUX_STRIP_ACQ_DATE_UT\t20070501\n"
        "END_AUX_BLOCK\n");
  auto in_block = MakeReader("in_block.tif");
  EXPECT_THAT(Domain(in_block, MD_DOMAIN_IMD),
              UnorderedElementsAre("AUX.AUX_SATELLITE_NAME=KOMPSAT2",
                                   "AUX.AUX_CLOUD_STATUS=10",
                                   "AUX.AUX_STRIP_ACQ_DATE_UT=20070501"));
  EXPECT_EQ(nullptr, in_block.GetMetadataDomain(MD_DOMAIN_IMAGERY));
}

// AUX_CLOUD_STATUS is parsed via atoi(), clamping values outside [0, 100] to
// MD_CLOUDCOVER_NA ("999") and truncating fractional suffixes. The "\t37" case
// verifies atoi() accepts a leading tab (space-only trimming in MD_DOMAIN_IMD
// is pinned in TxtParsingBlocksWhitespaceAndLongValues).
// (Non-numeric inputs are omitted so atoi()'s 0 fallback is not pinned.)
TEST_F(ReaderKompsatTest, CloudCoverConversionAndBounds) {
  struct CloudCase {
    std::string_view raw;
    std::string_view want;
  };
  constexpr std::string_view kNa = MD_CLOUDCOVER_NA;
  constexpr CloudCase kCases[] = {
      {.raw = "-999", .want = kNa},  {.raw = "-1", .want = kNa},
      {.raw = "0", .want = "0"},     {.raw = "007", .want = "7"},
      {.raw = "+42", .want = "42"},  {.raw = "100", .want = "100"},
      {.raw = "101", .want = kNa},   {.raw = "999", .want = kNa},
      {.raw = "25.9", .want = "25"}, {.raw = "\t37", .want = "37"},
  };
  for (std::size_t i = 0; i < std::size(kCases); ++i) {
    SCOPED_TRACE(kCases[i].raw);
    EXPECT_THAT(
        LoadTxtImagery(std::format("cc_{}", i),
                       std::format("AUX_CLOUD_STATUS\t{}\n", kCases[i].raw)),
        ElementsAre(std::format("{}={}", MD_NAME_CLOUDCOVER, kCases[i].want)));
  }
}

// GetAcquisitionTimeFromString() parses "%4d%2d%2dT%2d%2d%2d.%*s" (fractional
// seconds optional) and returns 0 when sscanf fails to match 6 fields, which
// LoadMetadata() formats as Unix epoch "1970-01-01 00:00:00".
TEST_F(ReaderKompsatTest, AcquisitionDateTimeParsing) {
  struct DateTimeCase {
    std::string_view date;
    std::string_view time;  // empty omits AUX_STRIP_ACQ_START_UT.
    std::string_view want;
  };
  constexpr DateTimeCase kCases[] = {
      {.date = "20070501",
       .time = "070000.000000",
       .want = "2007-05-01 07:00:00"},
      {.date = "20240229",
       .time = "235959.999999",
       .want = "2024-02-29 23:59:59"},
      {.date = "20450615",
       .time = "123456.000000",
       .want = "2045-06-15 12:34:56"},
      {.date = "19700101",
       .time = "000000.000000",
       .want = "1970-01-01 00:00:00"},
      {.date = "20150704", .time = "080910", .want = "2015-07-04 08:09:10"},
      {.date = "20231115", .time = "", .want = "2023-11-15 00:00:00"},
      {.date = "not-a-date",
       .time = "070000.000000",
       .want = "1970-01-01 00:00:00"},
      {.date = "200705",
       .time = "070000.000000",
       .want = "1970-01-01 00:00:00"},
      {.date = "20070501", .time = "0700", .want = "1970-01-01 00:00:00"},
      {.date = "20070501", .time = "badtime", .want = "1970-01-01 00:00:00"},
  };

  for (std::size_t i = 0; i < std::size(kCases); ++i) {
    const DateTimeCase& tc = kCases[i];
    SCOPED_TRACE(std::format("{} / {}", tc.date, tc.time));
    std::string body = std::format("AUX_STRIP_ACQ_DATE_UT\t{}\n", tc.date);
    if (!tc.time.empty()) {
      body += std::format("AUX_STRIP_ACQ_START_UT\t{}\n", tc.time);
    }
    EXPECT_THAT(LoadTxtImagery(std::format("dt_{}", i), body),
                ElementsAre(std::format("ACQUISITIONDATETIME={}", tc.want)));
  }

  // AUX_STRIP_ACQ_START_UT alone without AUX_STRIP_ACQ_DATE_UT omits datetime.
  Write("time_only.txt", "AUX_STRIP_ACQ_START_UT\t070000.000000\n");
  EXPECT_EQ(nullptr,
            MakeReader("time_only.tif").GetMetadataDomain(MD_DOMAIN_IMAGERY));
}

// Note: GDALMDReaderKompsat::GetAcquisitionTimeFromString(nullptr) is
// unreachable (final class, protected method, non-null CPLSPrintf caller), and
// the leading-tab-in-block branch in ReadTxtToList (reader_kompsat.cpp:221) is
// intentionally omitted due to an upstream stale-szName[0] indexing bug.
// TODO: b/335317901 - Extract shared /vsimem/ fixture, helpers, and RpcFixture
// into mdreader_test_util.h, and add tests for remaining readers in
// gcore/mdreader/.

}  // namespace
}  // namespace autotest2
