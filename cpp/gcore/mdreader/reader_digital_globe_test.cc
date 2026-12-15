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
// Unit tests for GDALMDReaderDigitalGlobe
// (gcore/mdreader/reader_digital_globe.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_digital_globe.h
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_digital_globe.cpp

#include "third_party/gdal/gcore/mdreader/reader_digital_globe.h"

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

constexpr char kSuiteDir[] = "/vsimem/reader_digital_globe_test";
constexpr std::string_view kMinimalImd = "version = \"R\";\nEND;\n";
constexpr std::string_view kMinimalRpb = "END;\n";
// reader_digital_globe.cpp skips the XML prolog via psNode->psNext, so
// positive XML fixtures include an <?xml ...?> declaration.
constexpr std::string_view kMinimalIsdXml =
    "<?xml version=\"1.0\"?><isd></isd>";

class ReaderDigitalGlobeTest : public ::testing::Test {
 protected:
  static void TearDownTestSuite() { VSIRmdirRecursive(kSuiteDir); }

  void SetUp() override {
    dir_ = std::string(kSuiteDir) + "/" +
           ::testing::UnitTest::GetInstance()->current_test_info()->name();
    CPLErrorReset();
  }

  void TearDown() override {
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

  GDALMDReaderDigitalGlobe MakeReader(std::string_view tif_name,
                                      CSLConstList siblings = nullptr) const {
    return GDALMDReaderDigitalGlobe(Path(tif_name).c_str(), siblings);
  }

 private:
  std::string dir_;
  std::unordered_map<std::string, VsiMemTempWrapper> files_;
};

std::vector<std::string> MetadataFiles(const GDALMDReaderBase& reader) {
  const CPLStringList files(reader.GetMetadataFiles(), /*bTakeOwnership=*/TRUE);
  return CslToVector(files.List());
}

std::vector<std::string> Domain(GDALMDReaderBase& reader, const char* domain) {
  return CslToVector(reader.GetMetadataDomain(domain));
}

std::string AsciiUpper(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char ch : s) {
    out.push_back(ch >= 'a' && ch <= 'z' ? static_cast<char>(ch - 'a' + 'A')
                                         : ch);
  }
  return out;
}

using Rpc = GDALRPCInfoV2;

struct RpcScalarSpec {
  std::string_view md;
  std::string_view rpb;
  std::string_view text;
  double val;
  double Rpc::* field;
};

constexpr RpcScalarSpec kRpcScalars[] = {
    {.md = RPC_ERR_BIAS,
     .rpb = "errBias",
     .text = "1.25",
     .val = 1.25,
     .field = &Rpc::dfERR_BIAS},
    {.md = RPC_ERR_RAND,
     .rpb = "errRand",
     .text = "0.5",
     .val = 0.5,
     .field = &Rpc::dfERR_RAND},
    {.md = RPC_LINE_OFF,
     .rpb = "lineOffset",
     .text = "812",
     .val = 812.0,
     .field = &Rpc::dfLINE_OFF},
    {.md = RPC_SAMP_OFF,
     .rpb = "sampOffset",
     .text = "850",
     .val = 850.0,
     .field = &Rpc::dfSAMP_OFF},
    {.md = RPC_LAT_OFF,
     .rpb = "latOffset",
     .text = "41.875",
     .val = 41.875,
     .field = &Rpc::dfLAT_OFF},
    {.md = RPC_LONG_OFF,
     .rpb = "longOffset",
     .text = "-122.25",
     .val = -122.25,
     .field = &Rpc::dfLONG_OFF},
    {.md = RPC_HEIGHT_OFF,
     .rpb = "heightOffset",
     .text = "95",
     .val = 95.0,
     .field = &Rpc::dfHEIGHT_OFF},
    {.md = RPC_LINE_SCALE,
     .rpb = "lineScale",
     .text = "938",
     .val = 938.0,
     .field = &Rpc::dfLINE_SCALE},
    {.md = RPC_SAMP_SCALE,
     .rpb = "sampScale",
     .text = "1152",
     .val = 1152.0,
     .field = &Rpc::dfSAMP_SCALE},
    {.md = RPC_LAT_SCALE,
     .rpb = "latScale",
     .text = "0.015625",
     .val = 0.015625,
     .field = &Rpc::dfLAT_SCALE},
    {.md = RPC_LONG_SCALE,
     .rpb = "longScale",
     .text = "0.03125",
     .val = 0.03125,
     .field = &Rpc::dfLONG_SCALE},
    {.md = RPC_HEIGHT_SCALE,
     .rpb = "heightScale",
     .text = "501",
     .val = 501.0,
     .field = &Rpc::dfHEIGHT_SCALE},
};

struct RpcCoeffSpec {
  std::string_view md;
  std::string_view rpb;
  double (Rpc::*field)[20];
};

constexpr RpcCoeffSpec kRpcCoeffs[] = {
    {.md = RPC_LINE_NUM_COEFF,
     .rpb = "lineNumCoef",
     .field = &Rpc::adfLINE_NUM_COEFF},
    {.md = RPC_LINE_DEN_COEFF,
     .rpb = "lineDenCoef",
     .field = &Rpc::adfLINE_DEN_COEFF},
    {.md = RPC_SAMP_NUM_COEFF,
     .rpb = "sampNumCoef",
     .field = &Rpc::adfSAMP_NUM_COEFF},
    {.md = RPC_SAMP_DEN_COEFF,
     .rpb = "sampDenCoef",
     .field = &Rpc::adfSAMP_DEN_COEFF},
};

constexpr double RpcCoeffValue(int arr, int idx) {
  const double sign = (idx % 2 == 0) ? 1.0 : -1.0;
  return sign * (static_cast<double>((arr + 1) * 100 + (idx + 1)) / 1000.0);
}

std::string RpcCoeffText(int arr, int idx) {
  const int n = idx + 1;
  return std::string(idx % 2 == 0 ? "" : "-") + "0." +
         static_cast<char>('1' + arr) + static_cast<char>('0' + n / 10) +
         static_cast<char>('0' + n % 10);
}

struct RpcFixture {
  std::string rpb_text;
  std::string xml_rpb_element;
  std::vector<std::string> expected_domain;
};

// Builds matching DigitalGlobe .RPB (PVL) and .XML (<RPB>) payloads along with
// the exact expected RPC domain entries.
RpcFixture BuildRpcFixture() {
  RpcFixture out;
  out.rpb_text =
      "satId = \"WV03\";\nbandId = \"Multi\";\nSpecId = \"RPC00B\";\n"
      "BEGIN_GROUP = IMAGE\n";
  out.xml_rpb_element =
      "<RPB><SATID>WV03</SATID><BANDID>Multi</BANDID><SPECID>RPC00B</SPECID>"
      "<IMAGE>";
  for (const RpcScalarSpec& s : kRpcScalars) {
    const std::string tag = AsciiUpper(s.rpb);
    out.rpb_text +=
        "\t" + std::string(s.rpb) + " = " + std::string(s.text) + ";\n";
    out.xml_rpb_element +=
        "<" + tag + ">" + std::string(s.text) + "</" + tag + ">";
    out.expected_domain.push_back(std::string(s.md) + "=" +
                                  std::string(s.text));
  }
  for (int arr = 0; arr < static_cast<int>(std::size(kRpcCoeffs)); ++arr) {
    const RpcCoeffSpec& c = kRpcCoeffs[arr];
    const std::string item_tag = AsciiUpper(c.rpb);
    const std::string list_tag = item_tag + "LIST";
    std::string spaced;
    std::string comma_sep;
    for (int idx = 0; idx < 20; ++idx) {
      const std::string val = RpcCoeffText(arr, idx);
      if (idx > 0) {
        spaced += ' ';
        comma_sep += ',';
      }
      spaced += val;
      comma_sep += val;
    }
    out.rpb_text += "\t" + std::string(c.rpb) + " = (" + comma_sep + ");\n";
    out.xml_rpb_element += "<" + list_tag + "><" + item_tag + ">" + spaced +
                           "</" + item_tag + "></" + list_tag + ">";
    out.expected_domain.push_back(std::string(c.md) + "=" + spaced);
  }
  out.rpb_text += "END_GROUP = IMAGE\nEND;\n";
  out.xml_rpb_element += "</IMAGE></RPB>";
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
    EXPECT_DOUBLE_EQ(s.val, info.*(s.field)) << s.md;
  }
  for (int arr = 0; arr < static_cast<int>(std::size(kRpcCoeffs)); ++arr) {
    for (int idx = 0; idx < 20; ++idx) {
      EXPECT_NEAR(RpcCoeffValue(arr, idx), (info.*(kRpcCoeffs[arr].field))[idx],
                  1e-12)
          << kRpcCoeffs[arr].md << "[" << idx << "]";
    }
  }
}

// Sidecar discovery, HasRequiredFiles, GetMetadataFiles, and Manager dispatch.

TEST_F(ReaderDigitalGlobeTest, NoSidecarFilesPresent) {
  const auto reader = MakeReader("scene.tif");
  EXPECT_FALSE(reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(reader), IsEmpty());

  GDALMDReaderManager manager;
  EXPECT_EQ(nullptr,
            manager.GetReader(Path("scene.tif").c_str(), nullptr, MDR_DG));
}

TEST_F(ReaderDigitalGlobeTest, HasRequiredFilesBySidecarType) {
  // 1. IMD alone is sufficient.
  const std::string imd = Write("only_imd.IMD", kMinimalImd);
  const auto imd_reader = MakeReader("only_imd.tif");
  EXPECT_TRUE(imd_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(imd_reader), ElementsAre(imd));

  // 2. RPB alone is sufficient (filename-only check).
  const std::string rpb = Write("only_rpb.RPB", kMinimalRpb);
  const auto rpb_reader = MakeReader("only_rpb.tif");
  EXPECT_TRUE(rpb_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(rpb_reader), ElementsAre(rpb));

  // 3. XML containing "<isd>" is sufficient.
  const std::string xml = Write("isd_xml.XML", kMinimalIsdXml);
  const auto xml_reader = MakeReader("isd_xml.tif");
  EXPECT_TRUE(xml_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(xml_reader), ElementsAre(xml));

  // 4. Non-DigitalGlobe XML and empty XML are rejected.
  const std::string other_xml =
      Write("other.XML", "<?xml version=\"1.0\"?><other/>");
  const auto other_reader = MakeReader("other.tif");
  EXPECT_FALSE(other_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(other_reader), ElementsAre(other_xml));

  Write("empty.XML", "");
  EXPECT_FALSE(MakeReader("empty.tif").HasRequiredFiles());
}

TEST_F(ReaderDigitalGlobeTest, SidecarDiscoveryCaseAndFileOrder) {
  // 1. Lowercase extensions are found when uppercase counterparts are absent.
  const std::string low_imd = Write("scene.imd", kMinimalImd);
  const std::string low_rpb = Write("scene.rpb", kMinimalRpb);
  const std::string low_xml = Write("scene.xml", kMinimalIsdXml);
  const auto low_reader = MakeReader("scene.tif");
  EXPECT_TRUE(low_reader.HasRequiredFiles());
  // GetMetadataFiles returns IMD, then RPB, then XML.
  EXPECT_THAT(MetadataFiles(low_reader),
              ElementsAre(low_imd, low_rpb, low_xml));

  // 2. Uppercase extensions take precedence over lowercase on /vsimem/.
  const std::string up_imd = Write("scene.IMD", kMinimalImd);
  const std::string up_rpb = Write("scene.RPB", kMinimalRpb);
  const std::string up_xml = Write("scene.XML", kMinimalIsdXml);
  EXPECT_THAT(MetadataFiles(MakeReader("scene.tif")),
              ElementsAre(up_imd, up_rpb, up_xml));
}

TEST_F(ReaderDigitalGlobeTest, SiblingFileListControlsDiscovery) {
  Write("scene.IMD", kMinimalImd);
  const std::string rpb = Write("scene.rpb", kMinimalRpb);
  const std::string xml = Write("scene.XML", kMinimalIsdXml);

  // 1. Sibling list without metadata files hides files present on /vsimem/.
  constexpr const char* kOnlyTif[] = {"scene.tif", nullptr};
  const auto none_reader = MakeReader("scene.tif", kOnlyTif);
  EXPECT_FALSE(none_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(none_reader), IsEmpty());

  // 2. Sibling list matches case-insensitively and preserves sibling casing.
  constexpr const char* kSubset[] = {"scene.tif", "scene.rpb", "scene.XML",
                                     nullptr};
  const auto subset_reader = MakeReader("scene.tif", kSubset);
  EXPECT_TRUE(subset_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(subset_reader), ElementsAre(rpb, xml));
}

TEST_F(ReaderDigitalGlobeTest, ManagerDispatchesDigitalGlobeWithDefaultMask) {
  const std::string tif = Path("mgr.tif");
  Write("mgr.XML", R"xml(<?xml version="1.0" encoding="UTF-8"?>
<isd><IMD><IMAGE><SATID>WV03</SATID></IMAGE></IMD></isd>)xml");

  // 1. Excluded when MDR_DG bit is cleared.
  GDALMDReaderManager excluded_mgr;
  EXPECT_EQ(nullptr,
            excluded_mgr.GetReader(tif.c_str(), nullptr, MDR_ANY & ~MDR_DG));

  // 2. Selected under default MDR_ANY mask.
  GDALMDReaderManager manager;
  GDALMDReaderBase* const reader =
      manager.GetReader(tif.c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, reader);
  EXPECT_THAT(Domain(*reader, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_THAT(Domain(*reader, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=WV03"));
}

// Sidecar IMD + RPB loading, FillMetadata, idempotency, and RPB-only scene.

TEST_F(ReaderDigitalGlobeTest, LoadsImdAndRpbSidecarsAndFillsMetadata) {
  const RpcFixture rpc = BuildRpcFixture();
  Write("scene.IMD", R"imd(version = "R";
BEGIN_GROUP = IMAGE_1
	satId = "WV03";
	cloudCover = 0.25;
	firstLineTime = 2023-05-15T12:34:56.789000Z;
END_GROUP = IMAGE_1
END;
)imd");
  Write("scene.RPB", rpc.rpb_text);

  auto reader = MakeReader("scene.tif");
  GDALMultiDomainMetadata mdmd;
  ASSERT_TRUE(reader.FillMetadata(&mdmd));
  EXPECT_STREQ("", CPLGetLastErrorMsg());
  EXPECT_EQ(CE_None, CPLGetLastErrorType());

  const auto kWantImagery =
      UnorderedElementsAre("SATELLITEID=WV03", "CLOUDCOVER=25",
                           "ACQUISITIONDATETIME=2023-05-15 12:34:56");
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_DEFAULT)),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_THAT(
      CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMD)),
      UnorderedElementsAre(
          "version=\"R\"", "IMAGE_1.satId=\"WV03\"", "IMAGE_1.cloudCover=0.25",
          "IMAGE_1.firstLineTime=2023-05-15T12:34:56.789000Z"));
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMAGERY)), kWantImagery);
  ExpectRpcMatchesFixture(mdmd.GetMetadata(MD_DOMAIN_RPC), rpc);

  // Second load hits m_bIsMetadataLoad early return without duplicating items.
  EXPECT_THAT(Domain(reader, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY), kWantImagery);
}

TEST_F(ReaderDigitalGlobeTest, RpbOnlySceneLeavesImdAndImageryNull) {
  const RpcFixture rpc = BuildRpcFixture();
  Write("rpb_only.RPB", rpc.rpb_text);

  auto reader = MakeReader("rpb_only.tif");
  EXPECT_THAT(Domain(reader, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));
  EXPECT_THAT(Domain(reader, MD_DOMAIN_RPC),
              UnorderedElementsAreArray(rpc.expected_domain));
  EXPECT_STREQ("", CPLGetLastErrorMsg());
  EXPECT_EQ(CE_None, CPLGetLastErrorType());
}

// XML loading (<isd>, <IMD>, <RPB>), precedence, fallback, and error paths.

TEST_F(ReaderDigitalGlobeTest, LoadsImdAndRpbFromXml) {
  const RpcFixture rpc = BuildRpcFixture();
  Write("xml_full.XML",
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<isd><IMD><VERSION>24.06</VERSION><IMAGE>"
        "<SATID>WV02</SATID><CLOUDCOVER>0.5</CLOUDCOVER>"
        "<FIRSTLINETIME>2022-08-20T09:15:30.123456Z</FIRSTLINETIME>"
        "</IMAGE></IMD>" +
            rpc.xml_rpb_element + "</isd>");

  auto reader = MakeReader("xml_full.tif");
  EXPECT_THAT(Domain(reader, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMD),
              UnorderedElementsAre(
                  "VERSION=24.06", "IMAGE.SATID=WV02", "IMAGE.CLOUDCOVER=0.5",
                  "IMAGE.FIRSTLINETIME=2022-08-20T09:15:30.123456Z"));
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=WV02", "CLOUDCOVER=50",
                                   "ACQUISITIONDATETIME=2022-08-20 09:15:30"));
  ExpectRpcMatchesFixture(reader.GetMetadataDomain(MD_DOMAIN_RPC), rpc);
  EXPECT_STREQ("", CPLGetLastErrorMsg());
  EXPECT_EQ(CE_None, CPLGetLastErrorType());
}

TEST_F(ReaderDigitalGlobeTest, XmlImage1ElementLoadsImageryMetadata) {
  Write("xml_image1.XML", R"xml(<?xml version="1.0" encoding="UTF-8"?>
<isd><IMD><IMAGE_1><SATID>QB02</SATID><CLOUDCOVER>0.75</CLOUDCOVER>
<FIRSTLINETIME>2020-01-02T03:04:05.000000Z</FIRSTLINETIME>
</IMAGE_1></IMD></isd>)xml");

  auto reader = MakeReader("xml_image1.tif");
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=QB02", "CLOUDCOVER=75",
                                   "ACQUISITIONDATETIME=2020-01-02 03:04:05"));
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMD),
              UnorderedElementsAre(
                  "IMAGE_1.SATID=QB02", "IMAGE_1.CLOUDCOVER=0.75",
                  "IMAGE_1.FIRSTLINETIME=2020-01-02T03:04:05.000000Z"));
}

TEST_F(ReaderDigitalGlobeTest, XmlMissingEmptyAndPartialNodes) {
  // 1. XML with <IMD> only: LoadRPBXmlNode(nullptr) returns nullptr.
  Write("imd_only.XML",
        "<?xml version=\"1.0\"?><isd><IMD><VERSION>R</VERSION></IMD></isd>");
  auto imd_only = MakeReader("imd_only.tif");
  EXPECT_THAT(Domain(imd_only, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_THAT(Domain(imd_only, MD_DOMAIN_IMD), ElementsAre("VERSION=R"));
  EXPECT_EQ(nullptr, imd_only.GetMetadataDomain(MD_DOMAIN_IMAGERY));
  EXPECT_EQ(nullptr, imd_only.GetMetadataDomain(MD_DOMAIN_RPC));

  // 2. XML with <RPB> only (partial fields): LoadIMDXmlNode(nullptr) returns
  // nullptr, and LoadRPBXmlNode omits missing RPC keys.
  Write("rpb_partial.XML",
        "<?xml version=\"1.0\"?><isd><RPB><IMAGE>"
        "<LINEOFFSET>42</LINEOFFSET><SAMPOFFSET>84</SAMPOFFSET>"
        "</IMAGE></RPB></isd>");
  auto rpb_only = MakeReader("rpb_partial.tif");
  EXPECT_EQ(nullptr, rpb_only.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, rpb_only.GetMetadataDomain(MD_DOMAIN_IMAGERY));
  EXPECT_THAT(Domain(rpb_only, MD_DOMAIN_RPC),
              UnorderedElementsAre("LINE_OFF=42", "SAMP_OFF=84"));

  // 3. Empty <IMD/> and <RPB/> elements return nullptr from XML list loading.
  Write("empty_nodes.XML", "<?xml version=\"1.0\"?><isd><IMD/><RPB/></isd>");
  auto empty_nodes = MakeReader("empty_nodes.tif");
  EXPECT_THAT(Domain(empty_nodes, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_EQ(nullptr, empty_nodes.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, empty_nodes.GetMetadataDomain(MD_DOMAIN_RPC));

  // 4. <RPB> with only non-RPC elements produces a non-null XML list whose
  // RPC lookups all miss, returning nullptr without leaking.
  Write("rpb_non_rpc.XML",
        "<?xml version=\"1.0\"?><isd><RPB>"
        "<SATID>WV03</SATID><IMAGE><UNRELATED>1</UNRELATED></IMAGE>"
        "</RPB></isd>");
  auto rpb_non_rpc = MakeReader("rpb_non_rpc.tif");
  EXPECT_THAT(Domain(rpb_non_rpc, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_EQ(nullptr, rpb_non_rpc.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, rpb_non_rpc.GetMetadataDomain(MD_DOMAIN_RPC));
  EXPECT_EQ(CE_None, CPLGetLastErrorType());
}

TEST_F(ReaderDigitalGlobeTest, XmlDeclarationOnlyAndMalformedXml) {
  // 1. Declaration-only XML (psNext == nullptr) + RPB leaves IMD null cleanly.
  const RpcFixture rpc = BuildRpcFixture();
  Write("prolog_only.RPB", rpc.rpb_text);
  Write("prolog_only.XML", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
  auto prolog_reader = MakeReader("prolog_only.tif");
  EXPECT_THAT(Domain(prolog_reader, MD_DOMAIN_DEFAULT),
              ElementsAre("METADATATYPE=DG"));
  EXPECT_EQ(nullptr, prolog_reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_THAT(Domain(prolog_reader, MD_DOMAIN_RPC),
              UnorderedElementsAreArray(rpc.expected_domain));
  EXPECT_EQ(CE_None, CPLGetLastErrorType());

  // 2. Malformed XML (CPLParseXMLFile returns nullptr) leaves IMD and RPC null.
  Write("malformed.XML", "<?xml version=\"1.0\"?><isd><IMD>");
  auto bad_reader = MakeReader("malformed.tif");
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    EXPECT_THAT(Domain(bad_reader, MD_DOMAIN_DEFAULT),
                ElementsAre("METADATATYPE=DG"));
  }
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
  EXPECT_THAT(CPLGetLastErrorMsg(),
              HasSubstr("not all elements have been closed"));
  CPLErrorReset();
  EXPECT_EQ(nullptr, bad_reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, bad_reader.GetMetadataDomain(MD_DOMAIN_RPC));
  EXPECT_EQ(CE_None, CPLGetLastErrorType());
}

TEST_F(ReaderDigitalGlobeTest, SidecarsTakePrecedenceAndFallBackToXml) {
  const RpcFixture rpc = BuildRpcFixture();
  const std::string valid_xml =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
      "<isd><IMD><IMAGE><SATID>XML_SAT</SATID></IMAGE></IMD>" +
      rpc.xml_rpb_element + "</isd>";
  constexpr std::string_view kImdSat =
      "BEGIN_GROUP = IMAGE_1\n\tsatId = \"IMD_SAT\";\n"
      "END_GROUP = IMAGE_1\nEND;\n";

  // 1. When both .IMD and .RPB load, .XML is not parsed (even if malformed).
  Write("both.IMD", kImdSat);
  Write("both.RPB", rpc.rpb_text);
  Write("both.XML", "<?xml version=\"1.0\"?><isd><unclosed>");
  auto both_reader = MakeReader("both.tif");
  EXPECT_THAT(Domain(both_reader, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=IMD_SAT"));
  EXPECT_THAT(Domain(both_reader, MD_DOMAIN_RPC),
              UnorderedElementsAreArray(rpc.expected_domain));
  EXPECT_EQ(CE_None, CPLGetLastErrorType());

  // 2. Valid .IMD + .XML (no .RPB): IMD comes from .IMD, RPC from .XML.
  Write("imd_xml.IMD", kImdSat);
  Write("imd_xml.XML", valid_xml);
  auto imd_xml = MakeReader("imd_xml.tif");
  EXPECT_THAT(Domain(imd_xml, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=IMD_SAT"));
  EXPECT_THAT(Domain(imd_xml, MD_DOMAIN_RPC),
              UnorderedElementsAreArray(rpc.expected_domain));

  // 3. Valid .RPB + .XML (no .IMD): RPC comes from .RPB, IMD from .XML.
  Write("rpb_xml.RPB", rpc.rpb_text);
  Write("rpb_xml.XML", R"xml(<?xml version="1.0"?><isd>
<IMD><IMAGE><SATID>XML_SAT</SATID></IMAGE></IMD>
<RPB><IMAGE><LINEOFFSET>9999</LINEOFFSET></IMAGE></RPB></isd>)xml");
  auto rpb_xml = MakeReader("rpb_xml.tif");
  EXPECT_THAT(Domain(rpb_xml, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=XML_SAT"));
  EXPECT_THAT(Domain(rpb_xml, MD_DOMAIN_RPC),
              UnorderedElementsAreArray(rpc.expected_domain));

  // 4. Corrupt .IMD and incomplete .RPB fall back to .XML.
  Write("corrupt.IMD", "BEGIN_GROUP = IMAGE_1\n");
  Write("corrupt.RPB",
        "BEGIN_GROUP = IMAGE\n\terrBias = 1.0;\nEND_GROUP = IMAGE\nEND;\n");
  Write("corrupt.XML", valid_xml);
  auto corrupt_reader = MakeReader("corrupt.tif");
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    EXPECT_THAT(Domain(corrupt_reader, MD_DOMAIN_IMAGERY),
                ElementsAre("SATELLITEID=XML_SAT"));
  }
  EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
  EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
  EXPECT_THAT(CPLGetLastErrorMsg(), HasSubstr("IMAGE.lineOffset"));
  CPLErrorReset();
  EXPECT_THAT(Domain(corrupt_reader, MD_DOMAIN_RPC),
              UnorderedElementsAreArray(rpc.expected_domain));
  EXPECT_EQ(CE_None, CPLGetLastErrorType());
}

// IMAGERY extraction: precedence, quote stripping, cloud cover, and timestamps.

TEST_F(ReaderDigitalGlobeTest, ImageryPrecedenceAndQuoteStripping) {
  // 1. IMAGE.* takes precedence over IMAGE_1.* when both groups exist.
  Write("prec.IMD", R"imd(BEGIN_GROUP = IMAGE
	SATID = "IMG_SAT";
	CLOUDCOVER = 0.25;
	FIRSTLINETIME = 2024-02-29T23:59:59.000000Z;
END_GROUP = IMAGE
BEGIN_GROUP = IMAGE_1
	satId = "IMG1_SAT";
	cloudCover = 0.75;
	firstLineTime = 2020-01-01T00:00:00.000000Z;
END_GROUP = IMAGE_1
END;
)imd");
  auto prec = MakeReader("prec.tif");
  EXPECT_THAT(Domain(prec, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=IMG_SAT", "CLOUDCOVER=25",
                                   "ACQUISITIONDATETIME=2024-02-29 23:59:59"));

  // 2. Missing fields in IMAGE fall back to IMAGE_1 independently per field.
  Write("mixed.IMD", R"imd(BEGIN_GROUP = IMAGE
	CLOUDCOVER = 0.25;
END_GROUP = IMAGE
BEGIN_GROUP = IMAGE_1
	satId = "IMG1_SAT";
	cloudCover = 0.75;
	firstLineTime = 2021-06-07T08:09:10.000000Z;
END_GROUP = IMAGE_1
END;
)imd");
  auto mixed = MakeReader("mixed.tif");
  EXPECT_THAT(Domain(mixed, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=IMG1_SAT", "CLOUDCOVER=25",
                                   "ACQUISITIONDATETIME=2021-06-07 08:09:10"));

  // 3. Single-quoted SATID is stripped cleanly.
  Write(
      "quote.IMD",
      "BEGIN_GROUP = IMAGE_1\n\tsatId = 'GE01';\nEND_GROUP = IMAGE_1\nEND;\n");
  auto quote = MakeReader("quote.tif");
  EXPECT_THAT(Domain(quote, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=GE01"));
}

// Cloud cover scales via int(fCC * 100) (truncating toward zero) and negative
// values map to MD_CLOUDCOVER_NA ("999").
TEST_F(ReaderDigitalGlobeTest, CloudCoverConversionForImageAndImage1) {
  struct CloudCoverCase {
    std::string_view id;
    std::string_view grp;
    std::string_view raw;
    std::string_view want;
  };
  constexpr std::string_view kNa = MD_CLOUDCOVER_NA;
  constexpr CloudCoverCase kCases[] = {
      {.id = "i_na", .grp = "IMAGE", .raw = "-999", .want = kNa},
      {.id = "i_neg", .grp = "IMAGE", .raw = "-0.01", .want = kNa},
      {.id = "i_zero", .grp = "IMAGE", .raw = "0.0", .want = "0"},
      {.id = "i_trunc", .grp = "IMAGE", .raw = "0.129", .want = "12"},
      {.id = "i_comma", .grp = "IMAGE", .raw = "0,25", .want = "25"},
      {.id = "i_full", .grp = "IMAGE", .raw = "1.0", .want = "100"},
      {.id = "i1_na", .grp = "IMAGE_1", .raw = "-999", .want = kNa},
      {.id = "i1_neg", .grp = "IMAGE_1", .raw = "-0.5", .want = kNa},
      {.id = "i1_zero", .grp = "IMAGE_1", .raw = "0", .want = "0"},
      {.id = "i1_sci", .grp = "IMAGE_1", .raw = "2.7e-02", .want = "2"},
      {.id = "i1_full", .grp = "IMAGE_1", .raw = "1.0", .want = "100"},
  };

  for (const CloudCoverCase& tc : kCases) {
    SCOPED_TRACE(std::string(tc.id));
    Write(std::string(tc.id) + ".IMD",
          "BEGIN_GROUP = " + std::string(tc.grp) +
              "\n\tcloudCover = " + std::string(tc.raw) +
              ";\nEND_GROUP = " + std::string(tc.grp) + "\nEND;\n");
    auto reader = MakeReader(std::string(tc.id) + ".tif");
    EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY),
                ElementsAre("CLOUDCOVER=" + std::string(tc.want)));
  }
}

// TODO: b/335317901 - Add dedicated unit tests for the remaining satellite
// metadata readers in gcore/mdreader/.

}  // namespace
}  // namespace autotest2
