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
// Unit tests for GDALMDReaderGeoEye (gcore/mdreader/reader_geo_eye.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_geo_eye.h
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_geo_eye.cpp

#include "third_party/gdal/gcore/mdreader/reader_geo_eye.h"

#include <cstddef>
#include <format>  // NOLINT
#include <iterator>
#include <span>  // NOLINT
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

constexpr char kSuiteDir[] = "/vsimem/reader_geo_eye_test";
constexpr std::string_view kMinimalMetadata =
    "===\nSource Image Metadata\nSensor: IKONOS-2\n";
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
              ElementsAre("METADATATYPE=" + std::string(md_type)));
}

void ExpectNullImdAndImagery(GDALMDReaderBase& reader) {
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));
}

void ExpectNoCplError() {
  EXPECT_STREQ("", CPLGetLastErrorMsg());
  EXPECT_EQ(CE_None, CPLGetLastErrorType());
}

void ExpectAndResetFailure(CPLErrorNum err_no, std::string_view msg_substr) {
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(err_no, CPLGetLastErrorNo());
  EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr(msg_substr));
  CPLErrorReset();
}

std::string SourceImageMetadata(std::string_view body) {
  return "===\nSource Image Metadata\n" + std::string(body);
}

struct FieldCase {
  std::string_view raw;
  std::string_view want;
};

class ReaderGeoEyeTest : public ::testing::Test {
 protected:
  static void TearDownTestSuite() { VSIRmdirRecursive(kSuiteDir); }

  void SetUp() override {
    dir_ = std::string(kSuiteDir) + "/" +
           ::testing::UnitTest::GetInstance()->current_test_info()->name();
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
    return dir_ + "/" + std::string(name);
  }

  std::string Write(std::string_view name, std::string_view data) {
    const std::string path = Path(name);
    // Erase first so any prior wrapper unlinks before the replacement is made.
    files_.erase(path);
    files_.try_emplace(path, path, std::string(data));
    return path;
  }

  GDALMDReaderGeoEye MakeReader(std::string_view tif_name,
                                CSLConstList siblings = nullptr) const {
    return GDALMDReaderGeoEye(Path(tif_name).c_str(), siblings);
  }

  std::vector<std::string> FoundFiles(std::string_view tif_name,
                                      CSLConstList siblings = nullptr) const {
    const auto reader = MakeReader(tif_name, siblings);
    EXPECT_TRUE(reader.HasRequiredFiles());
    return MetadataFiles(reader);
  }

  void ExpectFieldCases(std::string_view prefix, std::string_view md_key,
                        std::string_view imagery_key,
                        std::span<const FieldCase> cases) {
    for (std::size_t i = 0; i < cases.size(); ++i) {
      SCOPED_TRACE(cases[i].raw);
      const std::string stem = std::string(prefix) + "_" + std::to_string(i);
      Write(stem + "_metadata.txt",
            SourceImageMetadata(std::string(md_key) + ": " +
                                std::string(cases[i].raw) + "\n"));
      auto reader = MakeReader(stem + ".tif");
      EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY),
                  ElementsAre(std::string(imagery_key) + "=" +
                              std::string(cases[i].want)));
    }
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
     .text = "1.50 meters",
     .val = 1.5,
     .field = &Rpc::dfERR_BIAS},
    {.key = RPC_ERR_RAND,
     .text = "0.25 meters",
     .val = 0.25,
     .field = &Rpc::dfERR_RAND},
    {.key = RPC_LINE_OFF,
     .text = "+2048.5 pixels",
     .val = 2048.5,
     .field = &Rpc::dfLINE_OFF},
    {.key = RPC_SAMP_OFF,
     .text = "+3072.25 pixels",
     .val = 3072.25,
     .field = &Rpc::dfSAMP_OFF},
    {.key = RPC_LAT_OFF,
     .text = "+48.875 degrees",
     .val = 48.875,
     .field = &Rpc::dfLAT_OFF},
    {.key = RPC_LONG_OFF,
     .text = "+2.375 degrees",
     .val = 2.375,
     .field = &Rpc::dfLONG_OFF},
    {.key = RPC_HEIGHT_OFF,
     .text = "+125.0 meters",
     .val = 125.0,
     .field = &Rpc::dfHEIGHT_OFF},
    {.key = RPC_LINE_SCALE,
     .text = "+2049.0 pixels",
     .val = 2049.0,
     .field = &Rpc::dfLINE_SCALE},
    {.key = RPC_SAMP_SCALE,
     .text = "+3073.0 pixels",
     .val = 3073.0,
     .field = &Rpc::dfSAMP_SCALE},
    {.key = RPC_LAT_SCALE,
     .text = "+0.03125 degrees",
     .val = 0.03125,
     .field = &Rpc::dfLAT_SCALE},
    {.key = RPC_LONG_SCALE,
     .text = "+0.0625 degrees",
     .val = 0.0625,
     .field = &Rpc::dfLONG_SCALE},
    {.key = RPC_HEIGHT_SCALE,
     .text = "+500.0 meters",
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
};

// Builds a GeoEye _rpc.txt payload and the exact expected RPC metadata entries
// produced by GDALLoadRPCFile (appending a trailing space to 20-coeff values).
RpcFixture BuildRpcFixture() {
  RpcFixture out;
  for (const RpcScalarSpec& s : kRpcScalars) {
    out.rpc_text += std::string(s.key) + ": " + std::string(s.text) + "\n";
    out.expected_domain.push_back(std::string(s.key) + "=" +
                                  std::string(s.text));
  }
  for (int arr = 0; arr < static_cast<int>(std::size(kRpcCoeffs)); ++arr) {
    const RpcCoeffSpec& c = kRpcCoeffs[arr];
    std::string spaced;
    for (int idx = 0; idx < 20; ++idx) {
      const std::string val = RpcCoeffText(arr, idx);
      out.rpc_text += std::string(c.key) + "_" + std::to_string(idx + 1) +
                      ": " + val + "\n";
      spaced += val + " ";
    }
    out.expected_domain.push_back(std::string(c.key) + "=" + spaced);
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
    EXPECT_DOUBLE_EQ(s.val, info.*(s.field)) << s.key;
  }
  for (int arr = 0; arr < static_cast<int>(std::size(kRpcCoeffs)); ++arr) {
    for (int idx = 0; idx < 20; ++idx) {
      EXPECT_NEAR(RpcCoeffValue(arr, idx), (info.*(kRpcCoeffs[arr].field))[idx],
                  1e-12)
          << kRpcCoeffs[arr].key << "[" << idx << "]";
    }
  }
}

// Sidecar discovery, _rgb_/_pan_ radix splitting, siblings, and dispatch.

TEST_F(ReaderGeoEyeTest, NoSidecarFilesPresent) {
  auto reader = MakeReader("scene.tif");
  EXPECT_FALSE(reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(reader), IsEmpty());

  // Direct metadata query still populates METADATATYPE=GE cleanly.
  ExpectMdType(reader, "GE");
  ExpectNullImdAndImagery(reader);
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_RPC));

  GDALMDReaderManager manager;
  EXPECT_EQ(nullptr,
            manager.GetReader(Path("scene.tif").c_str(), nullptr, MDR_GE));
}

TEST_F(ReaderGeoEyeTest, HasRequiredFilesOrderAndCasePrecedence) {
  // 1. _metadata.txt alone and _rpc.txt alone are each sufficient.
  const std::string md = Write("only_md_metadata.txt", kMinimalMetadata);
  EXPECT_THAT(FoundFiles("only_md.tif"), ElementsAre(md));
  const std::string rpc = Write("only_rpc_rpc.txt", kMinimalRpc);
  EXPECT_THAT(FoundFiles("only_rpc.tif"), ElementsAre(rpc));

  // 2. _METADATA.txt (lowercase .txt; _METADATA.TXT rejection without siblings
  // is intentionally not pinned) and _RPC.TXT match as fallbacks; IMD precedes
  // RPC in GetMetadataFiles.
  const std::string up_md = Write("scene_METADATA.txt", kMinimalMetadata);
  const std::string up_rpc = Write("scene_RPC.TXT", kMinimalRpc);
  EXPECT_THAT(FoundFiles("scene.tif"), ElementsAre(up_md, up_rpc));

  // 3. Lowercase _metadata.txt and _rpc.txt take precedence over fallbacks.
  const std::string low_md = Write("scene_metadata.txt", kMinimalMetadata);
  const std::string low_rpc = Write("scene_rpc.txt", kMinimalRpc);
  EXPECT_THAT(FoundFiles("scene.tif"), ElementsAre(low_md, low_rpc));
}

TEST_F(ReaderGeoEyeTest, RadixSplittingOnRgbAndPan) {
  // 1. _rgb_ strips the suffix for _metadata.txt only; _rpc.txt keeps the full
  // basename (ignoring a decoy radix_rpc.txt).
  const std::string rgb_md = Write("p1_metadata.txt", kMinimalMetadata);
  Write("p1_rpc.txt", kMinimalRpc);
  const std::string rgb_rpc = Write("p1_rgb_0_rpc.txt", kMinimalRpc);
  EXPECT_THAT(FoundFiles("p1_rgb_0.tif"), ElementsAre(rgb_md, rgb_rpc));

  // 2. _pan_ strips the suffix when _rgb_ is absent; _rpc.txt keeps full name.
  const std::string pan_md = Write("p2_metadata.txt", kMinimalMetadata);
  const std::string pan_rpc = Write("p2_pan_0_rpc.txt", kMinimalRpc);
  EXPECT_THAT(FoundFiles("p2_pan_0.tif"), ElementsAre(pan_md, pan_rpc));

  // 3. _rgb_ and _pan_ detection is case-insensitive via CPLString::ifind.
  const std::string ci_rgb_md = Write("upper_metadata.txt", kMinimalMetadata);
  EXPECT_THAT(FoundFiles("upper_RGB_01.tif"), ElementsAre(ci_rgb_md));
  const std::string ci_pan_md = Write("mixed_METADATA.txt", kMinimalMetadata);
  EXPECT_THAT(FoundFiles("mixed_PaN_02.tif"), ElementsAre(ci_pan_md));

  // 4. When both _pan_ and _rgb_ occur, _rgb_ is searched first and wins.
  Write("a_metadata.txt", kMinimalMetadata);
  const std::string both_md = Write("a_pan_b_metadata.txt", kMinimalMetadata);
  EXPECT_THAT(FoundFiles("a_pan_b_rgb_c.tif"), ElementsAre(both_md));

  // 5. Leading _rgb_ produces an empty radix and looks up "_metadata.txt".
  const std::string lead_md = Write("_metadata.txt", kMinimalMetadata);
  EXPECT_THAT(FoundFiles("_rgb_001.tif"), ElementsAre(lead_md));

  // 6. _rgb_ in a parent directory name does not affect basename splitting.
  Write("dir_metadata.txt", kMinimalMetadata);
  const std::string dir_md =
      Write("dir_rgb_1/s_metadata.txt", kMinimalMetadata);
  EXPECT_THAT(FoundFiles("dir_rgb_1/s.tif"), ElementsAre(dir_md));
}

TEST_F(ReaderGeoEyeTest, SiblingFileListControlsDiscovery) {
  Write("scene_metadata.txt", kMinimalMetadata);
  Write("scene_rpc.txt", kMinimalRpc);

  // 1. Sibling list without metadata files hides files present on /vsimem/.
  constexpr const char* kOnlyTif[] = {"scene.tif", nullptr};
  const auto none_reader = MakeReader("scene.tif", kOnlyTif);
  EXPECT_FALSE(none_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(none_reader), IsEmpty());

  // 2. Sibling list matches case-insensitively and preserves sibling casing,
  // including mixed-case _MeTaDaTa.TxT and _rgb_ radix splitting.
  const std::string mixed_md = Write("po_1_MeTaDaTa.TxT", kMinimalMetadata);
  const std::string mixed_rpc = Write("po_1_rgb_0_RpC.TxT", kMinimalRpc);
  constexpr const char* kMixed[] = {"po_1_rgb_0.tif", "po_1_MeTaDaTa.TxT",
                                    "po_1_rgb_0_RpC.TxT", nullptr};
  EXPECT_THAT(FoundFiles("po_1_rgb_0.tif", kMixed),
              ElementsAre(mixed_md, mixed_rpc));
}

TEST_F(ReaderGeoEyeTest, ManagerDispatchesGeoEyeWithDefaultMask) {
  const std::string tif = Path("mgr_rgb_000.tif");
  Write("mgr_metadata.txt",
        SourceImageMetadata("Sensor: IKONOS-2\n"
                            "Percent Cloud Cover: 16\n"
                            "Acquisition Date/Time: 2012-06-01 14:00 GMT\n"));

  // 1. Excluded when MDR_GE bit is cleared.
  GDALMDReaderManager excluded_mgr;
  EXPECT_EQ(nullptr,
            excluded_mgr.GetReader(tif.c_str(), nullptr, MDR_ANY & ~MDR_GE));

  // 2. Selected under MDR_ANY for a _metadata.txt-only scene (leaves RPC null).
  GDALMDReaderManager manager;
  auto* const reader = manager.GetReader(tif.c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, reader);
  ExpectMdType(*reader, "GE");
  EXPECT_THAT(Domain(*reader, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=IKONOS-2", "CLOUDCOVER=16",
                                   "ACQUISITIONDATETIME=2012-06-01 14:00:00"));
  EXPECT_EQ(nullptr, reader->GetMetadataDomain(MD_DOMAIN_RPC));

  // 3. Selected under MDR_ANY for an _rpc.txt-only scene (OrbView requires a
  // .pvl sidecar alongside _rpc.txt).
  const RpcFixture rpc = BuildRpcFixture();
  Write("rpc_only_rpc.txt", rpc.rpc_text);
  GDALMDReaderManager rpc_manager;
  auto* const rpc_r =
      rpc_manager.GetReader(Path("rpc_only.tif").c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, rpc_r);
  ExpectMdType(*rpc_r, "GE");
  ExpectNullImdAndImagery(*rpc_r);
  ExpectRpcMatchesFixture(rpc_r->GetMetadataDomain(MD_DOMAIN_RPC), rpc);

  // 4. With .pvl + _rpc.txt + _metadata.txt, MDR_ANY picks OrbView; MDR_GE
  // selects GeoEye.
  const std::string ov_tif = Path("ov.tif");
  Write("ov.pvl",
        "BEGIN_GROUP = sensorInfo\n\tsatelliteName = \"OV-3\";\n"
        "END_GROUP = sensorInfo\nEND;\n");
  Write("ov_rpc.txt", rpc.rpc_text);
  Write("ov_metadata.txt", kMinimalMetadata);
  GDALMDReaderManager any_mgr;
  auto* const ov = any_mgr.GetReader(ov_tif.c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, ov);
  ExpectMdType(*ov, "OV");
  GDALMDReaderManager ge_mgr;
  auto* const ge = ge_mgr.GetReader(ov_tif.c_str(), nullptr, MDR_GE);
  ASSERT_NE(nullptr, ge);
  ExpectMdType(*ge, "GE");
  EXPECT_THAT(Domain(*ge, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=IKONOS-2"));
}

// Metadata loading, FillMetadata, idempotency, hierarchy parsing, and errors.

TEST_F(ReaderGeoEyeTest, LoadsMetadataAndRpcSidecarsAndFillsMetadata) {
  const RpcFixture rpc = BuildRpcFixture();
  Write("po_123_metadata.txt", R"imd(===
Version Number: 2.2
===

Product Order Metadata
File Format: GeoTIFF
   TIFF Tiled: No
===
Source Image Metadata
Sensor: GeoEye-1
Acquired Nominal GSD
   Pan Cross Scan: 0.45 meters
Acquisition Date/Time: 2012-06-01 14:00 GMT
Percent Cloud Cover: 16
---
Sensor: IKONOS-2
Acquisition Date/Time: 2015-09-10 08:30 GMT
Percent Cloud Cover: 42
)imd");
  Write("po_123_rgb_0000000_rpc.txt", rpc.rpc_text);

  auto reader = MakeReader("po_123_rgb_0000000.tif");
  EXPECT_FALSE(reader.FillMetadata(nullptr));

  // Pre-populate unrelated metadata (matching GTiff/JP2 callers) to verify
  // FillMetadata merges rather than overwriting existing entries.
  GDALMultiDomainMetadata mdmd;
  ASSERT_EQ(CE_None,
            mdmd.SetMetadataItem("AREA_OR_POINT", "Area", MD_DOMAIN_DEFAULT));
  ASSERT_TRUE(reader.FillMetadata(&mdmd));

  // Multi-image Source Image Metadata retains every IMD entry; IMAGERY picks
  // the first matching key via CSLFetchNameValue.
  const auto want_imd = UnorderedElementsAre(
      "Version Number=2.2", "Product Order Metadata.File Format=GeoTIFF",
      "Product Order Metadata.File Format.TIFF Tiled=No",
      "Source Image Metadata.Sensor=GeoEye-1",
      "Source Image Metadata.Acquired Nominal GSD.Pan Cross Scan=0.45 meters",
      "Source Image Metadata.Acquisition Date/Time=2012-06-01 14:00 GMT",
      "Source Image Metadata.Percent Cloud Cover=16",
      "Source Image Metadata.Sensor=IKONOS-2",
      "Source Image Metadata.Acquisition Date/Time=2015-09-10 08:30 GMT",
      "Source Image Metadata.Percent Cloud Cover=42");
  const auto want_imagery =
      UnorderedElementsAre("SATELLITEID=GeoEye-1", "CLOUDCOVER=16",
                           "ACQUISITIONDATETIME=2012-06-01 14:00:00");
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_DEFAULT)),
              UnorderedElementsAre("AREA_OR_POINT=Area", "METADATATYPE=GE"));
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMD)), want_imd);
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMAGERY)), want_imagery);
  ExpectRpcMatchesFixture(mdmd.GetMetadata(MD_DOMAIN_RPC), rpc);

  // Subsequent domain queries hit m_bIsMetadataLoad early return cleanly.
  ExpectMdType(reader, "GE");
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMD), want_imd);
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY), want_imagery);
  ExpectRpcMatchesFixture(reader.GetMetadataDomain(MD_DOMAIN_RPC), rpc);
}

TEST_F(ReaderGeoEyeTest, ImdParsingHierarchySectionsAndLayout) {
  // 1. All 4 indentation levels (0, 3, 6, 9 spaces) across pre-section lines,
  // key-value vs plain "===" section headers, value-bearing parents, header-
  // only parents (no ':'/'='), and empty-value key headers ("Key:").
  Write("hier_metadata.txt", R"imd(PreKey: PreVal
===
KeySec: SecVal
InKeySec: V0
InKeySec2: V1
===
PlainSec
Val0: P0
   Val1: P1
      Val2: P2
         Val3: P3
Hdr0
   Hdr1
      Hdr2
         LeafH: LH3
Col0:
)imd"
                             "   Col1:   \n"
                             R"imd(      Col2:
         LeafC: LC3
)imd");
  auto hier = MakeReader("hier.tif");
  ExpectMdType(hier, "GE");
  EXPECT_THAT(Domain(hier, MD_DOMAIN_IMD),
              UnorderedElementsAre("PreKey=PreVal", "KeySec=SecVal",
                                   "KeySec.InKeySec=V0", "KeySec.InKeySec2=V1",
                                   "PlainSec.Val0=P0", "PlainSec.Val0.Val1=P1",
                                   "PlainSec.Val0.Val1.Val2=P2",
                                   "PlainSec.Val0.Val1.Val2.Val3=P3",
                                   "PlainSec.Hdr0.Hdr1.Hdr2.LeafH=LH3",
                                   "PlainSec.Col0.Col1.Col2.LeafC=LC3"));
  EXPECT_EQ(nullptr, hier.GetMetadataDomain(MD_DOMAIN_IMAGERY));

  // 2. Skipped lines (blanks, "---" both after "===" and between parent/child
  // levels, indents not divisible by 3, and 12 spaces hitting the j < 11 cap),
  // ':' vs '=' delimiters, and CRLF endings.
  Write("layout_metadata.txt",
        "\r\n"
        "===\r\n"
        "---\r\n"
        "Sec\r\n"
        " OneSpace: skip\n"
        "  TwoSpaces: skip\n"
        "    FourSpaces: skip\n"
        "          TenSpaces: skip\n"
        "            TwelveSpaces: skip\n"
        "EqKey = EqVal\r\n"
        "---\r\n"
        "   SubEq = a:b\r\n"
        "      DeepEq: c=d\n"
        "         PlainLevel3NoDelimiter\n"
        "         KeepLeaf: ok\n");
  auto layout = MakeReader("layout.tif");
  ExpectMdType(layout, "GE");
  EXPECT_THAT(Domain(layout, MD_DOMAIN_IMD),
              UnorderedElementsAre("Sec.EqKey=EqVal", "Sec.EqKey.SubEq=a:b",
                                   "Sec.EqKey.SubEq.DeepEq=c=d",
                                   "Sec.EqKey.SubEq.DeepEq.KeepLeaf=ok"));
  EXPECT_EQ(nullptr, layout.GetMetadataDomain(MD_DOMAIN_IMAGERY));
}

TEST_F(ReaderGeoEyeTest, EmptyUnreadableMetadataAndCorruptRpcFiles) {
  // 1. Empty _metadata.txt (CSLLoad returns nullptr) and skip-only metadata
  // (only dividers, blanks, and bad indents) leave IMD and IMAGERY null.
  Write("empty_metadata.txt", "");
  auto empty_r = MakeReader("empty.tif");
  ExpectMdType(empty_r, "GE");
  ExpectNullImdAndImagery(empty_r);
  Write("skiponly_metadata.txt", "===\n---\n\n BadIndent: ignored\n");
  auto skip_r = MakeReader("skiponly.tif");
  ExpectMdType(skip_r, "GE");
  ExpectNullImdAndImagery(skip_r);
  ExpectNoCplError();

  // 2. Unreadable _metadata.txt (in sibling list, absent in /vsimem/): CSLLoad
  // fails with CPLE_OpenFailed.
  constexpr const char* kGhostSiblings[] = {"ghost.tif", "ghost_metadata.txt",
                                            nullptr};
  auto ghost_reader = MakeReader("ghost.tif", kGhostSiblings);
  EXPECT_TRUE(ghost_reader.HasRequiredFiles());
  ExpectNoCplError();
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    ExpectMdType(ghost_reader, "GE");
  }
  ExpectAndResetFailure(CPLE_OpenFailed, "unable to open file");
  ExpectNullImdAndImagery(ghost_reader);

  // 3. Incomplete _rpc.txt emits an error and leaves RPC null while metadata
  // loads normally.
  Write("bad_rpc_metadata.txt", kMinimalMetadata);
  Write("bad_rpc_rpc.txt", "ERR_BIAS: 1.0\n");
  auto bad_rpc = MakeReader("bad_rpc.tif");
  ExpectNoCplError();
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    EXPECT_THAT(Domain(bad_rpc, MD_DOMAIN_IMAGERY),
                ElementsAre("SATELLITEID=IKONOS-2"));
  }
  ExpectAndResetFailure(CPLE_AppDefined, "LINE_OFF");
  EXPECT_EQ(nullptr, bad_rpc.GetMetadataDomain(MD_DOMAIN_RPC));
}

// IMAGERY extraction: sensor quote stripping, cloud cover, and timestamps.

TEST_F(ReaderGeoEyeTest, ImageryFieldSelectionAndQuoteStripping) {
  // 1. Sensor strips outer single/double quotes; Percent Cloud Cover in
  // [0, 100] is copied without 0..1 rescaling (out-of-range/non-numeric inputs
  // are omitted so unvalidated pass-through is not pinned).
  constexpr FieldCase kSensorCases[] = {
      {.raw = "IKONOS-2", .want = "IKONOS-2"},
      {.raw = "\"GeoEye-1\"", .want = "GeoEye-1"},
      {.raw = "'OV-3'", .want = "OV-3"},
  };
  ExpectFieldCases("sat", "Sensor", MD_NAME_SATELLITE, kSensorCases);

  constexpr FieldCase kCloudCases[] = {{.raw = "0", .want = "0"},
                                       {.raw = "16", .want = "16"},
                                       {.raw = "100", .want = "100"}};
  ExpectFieldCases("cc", "Percent Cloud Cover", MD_NAME_CLOUDCOVER,
                   kCloudCases);

  // 2. Matching keys outside "Source Image Metadata" do not populate IMAGERY.
  Write("other_sec_metadata.txt",
        "===\nProduct Order Metadata\nSensor: IKONOS-2\n"
        "Percent Cloud Cover: 10\n"
        "Acquisition Date/Time: 2012-06-01 14:00 GMT\n");
  auto other_sec = MakeReader("other_sec.tif");
  EXPECT_THAT(
      Domain(other_sec, MD_DOMAIN_IMD),
      UnorderedElementsAre(
          "Product Order Metadata.Sensor=IKONOS-2",
          "Product Order Metadata.Percent Cloud Cover=10",
          "Product Order Metadata.Acquisition Date/Time=2012-06-01 14:00 GMT"));
  EXPECT_EQ(nullptr, other_sec.GetMetadataDomain(MD_DOMAIN_IMAGERY));
}

// GetAcquisitionTimeFromString() returns 0 when sscanf fails to match 5 fields,
// which LoadMetadata() formats as Unix epoch "1970-01-01 00:00:00".
TEST_F(ReaderGeoEyeTest, AcquisitionDateTimeParsing) {
  constexpr FieldCase kCases[] = {
      {.raw = "2006-03-01 11:08 GMT", .want = "2006-03-01 11:08:00"},
      {.raw = "2012-06-01 14:00 GMT", .want = "2012-06-01 14:00:00"},
      {.raw = "2024-02-29 23:59 GMT", .want = "2024-02-29 23:59:00"},
      {.raw = "1970-01-01 00:00 GMT", .want = "1970-01-01 00:00:00"},
      {.raw = "2006-03-01 11", .want = "1970-01-01 00:00:00"},
      {.raw = "not-a-timestamp", .want = "1970-01-01 00:00:00"},
  };
  ExpectFieldCases("dt", "Acquisition Date/Time", MD_NAME_ACQDATETIME, kCases);
}

// Note: GDALMDReaderGeoEye::GetAcquisitionTimeFromString(nullptr) is
// unreachable (final class, protected method, non-null LoadMetadata caller).
// TODO: b/335317901 - Add tests for remaining readers in gcore/mdreader/.

}  // namespace
}  // namespace autotest2
