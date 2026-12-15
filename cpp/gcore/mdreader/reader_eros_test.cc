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
// Unit tests for GDALMDReaderEROS (gcore/mdreader/reader_eros.cpp).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_eros.h
//   https://github.com/OSGeo/gdal/blob/master/gcore/mdreader/reader_eros.cpp

#include "third_party/gdal/gcore/mdreader/reader_eros.h"

#include <array>
#include <cstddef>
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

constexpr char kSuiteDir[] = "/vsimem/reader_eros_test";
constexpr std::string_view kMinimalPass = "satellite           EROS-B1\n";
constexpr std::string_view kMinimalRpc = "LINE_OFF: 1\n";

// Formats an EROS .pass line with the key padded to column 20.
std::string PassLine(std::string_view key, std::string_view value) {
  const size_t pad = key.size() < 20 ? 20 - key.size() : 1;
  return std::string(key) + std::string(pad, ' ') + std::string(value) + "\n";
}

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

struct PassFieldCase {
  std::string_view raw;
  std::string_view want;
};

class ReaderErosTest : public ::testing::Test {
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

  GDALMDReaderEROS MakeReader(std::string_view tif_name,
                              CSLConstList siblings = nullptr) const {
    return GDALMDReaderEROS(Path(tif_name).c_str(), siblings);
  }

  std::vector<std::string> FoundFiles(std::string_view tif_name,
                                      CSLConstList siblings = nullptr) const {
    const auto reader = MakeReader(tif_name, siblings);
    EXPECT_TRUE(reader.HasRequiredFiles());
    return MetadataFiles(reader);
  }

  std::vector<std::string> LoadPassImagery(std::string_view stem,
                                           std::string_view pass_content) {
    Write(std::string(stem) + ".pass", pass_content);
    auto reader = MakeReader(std::string(stem) + ".tif");
    return Domain(reader, MD_DOMAIN_IMAGERY);
  }

  template <size_t N>
  void ExpectPassFieldCases(std::string_view prefix, std::string_view pass_key,
                            std::string_view imagery_key,
                            const PassFieldCase (&cases)[N]) {
    for (size_t i = 0; i < N; ++i) {
      SCOPED_TRACE(cases[i].raw);
      EXPECT_THAT(LoadPassImagery(std::string(prefix) + "_" + std::to_string(i),
                                  PassLine(pass_key, cases[i].raw)),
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
};

constexpr RpcScalarSpec kRpcScalars[] = {
    {.key = RPC_ERR_BIAS, .text = "1.25 m", .val = 1.25},
    {.key = RPC_ERR_RAND, .text = "0.50 m", .val = 0.5},
    {.key = RPC_LINE_OFF, .text = "+3577.75 px", .val = 3577.75},
    {.key = RPC_SAMP_OFF, .text = "+5073.50 px", .val = 5073.5},
    {.key = RPC_LAT_OFF, .text = "-25.5 deg", .val = -25.5},
    {.key = RPC_LONG_OFF, .text = "+30.75 deg", .val = 30.75},
    {.key = RPC_HEIGHT_OFF, .text = "+800.25 m", .val = 800.25},
    {.key = RPC_LINE_SCALE, .text = "+3701.0 px", .val = 3701.0},
    {.key = RPC_SAMP_SCALE, .text = "+5073.25 px", .val = 5073.25},
    {.key = RPC_LAT_SCALE, .text = "+0.03125 deg", .val = 0.03125},
    {.key = RPC_LONG_SCALE, .text = "+0.0625 deg", .val = 0.0625},
    {.key = RPC_HEIGHT_SCALE, .text = "+800.0 m", .val = 800.0},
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

struct RpcFixture {
  std::string rpc_text;
  std::vector<std::string> expected_domain;
};

// Builds an EROS-style .rpc payload and the exact expected RPC metadata entries
// produced by GDALLoadRPCFile (which appends a trailing space to each 20-coeff
// value).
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
      const int n = idx + 1;
      const std::string val = std::string(idx % 2 == 0 ? "+" : "-") + "0." +
                              static_cast<char>('1' + arr) +
                              static_cast<char>('0' + n / 10) +
                              static_cast<char>('0' + n % 10);
      out.rpc_text +=
          std::string(c.key) + "_" + std::to_string(n) + ": " + val + "\n";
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

  // Order must match kRpcScalars above.
  const std::array<double, std::size(kRpcScalars)> actual = {
      info.dfERR_BIAS,   info.dfERR_RAND,   info.dfLINE_OFF,
      info.dfSAMP_OFF,   info.dfLAT_OFF,    info.dfLONG_OFF,
      info.dfHEIGHT_OFF, info.dfLINE_SCALE, info.dfSAMP_SCALE,
      info.dfLAT_SCALE,  info.dfLONG_SCALE, info.dfHEIGHT_SCALE,
  };
  for (size_t i = 0; i < actual.size(); ++i) {
    EXPECT_DOUBLE_EQ(kRpcScalars[i].val, actual[i]) << kRpcScalars[i].key;
  }
  for (int arr = 0; arr < static_cast<int>(std::size(kRpcCoeffs)); ++arr) {
    for (int idx = 0; idx < 20; ++idx) {
      const double sign = (idx % 2 == 0) ? 1.0 : -1.0;
      const double want =
          sign * (static_cast<double>((arr + 1) * 100 + (idx + 1)) / 1000.0);
      EXPECT_NEAR(want, (info.*(kRpcCoeffs[arr].field))[idx], 1e-12)
          << kRpcCoeffs[arr].key << "[" << idx << "]";
    }
  }
}

// Sidecar discovery, dotted prefixes, basename bounds, siblings, and dispatch.

TEST_F(ReaderErosTest, NoSidecarFilesPresent) {
  auto reader = MakeReader("scene.tif");
  EXPECT_FALSE(reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(reader), IsEmpty());

  // Direct metadata query still populates METADATATYPE=EROS cleanly.
  ExpectMdType(reader, "EROS");
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_RPC));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));

  GDALMDReaderManager manager;
  EXPECT_EQ(nullptr,
            manager.GetReader(Path("scene.tif").c_str(), nullptr, MDR_EROS));
}

TEST_F(ReaderErosTest, HasRequiredFilesOrderAndCasePrecedence) {
  // 1. .pass alone and .rpc alone are each sufficient.
  const std::string pass = Write("only_pass.pass", kMinimalPass);
  EXPECT_THAT(FoundFiles("only_pass.tif"), ElementsAre(pass));
  const std::string rpc = Write("only_rpc.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("only_rpc.tif"), ElementsAre(rpc));

  // 2. Uppercase .PASS/.RPC match when lowercase absent; .pass precedes .rpc.
  const std::string up_pass = Write("scene.PASS", kMinimalPass);
  const std::string up_rpc = Write("scene.RPC", kMinimalRpc);
  EXPECT_THAT(FoundFiles("scene.tif"), ElementsAre(up_pass, up_rpc));

  // 3. Lowercase .pass and .rpc take precedence over uppercase on /vsimem/.
  const std::string low_pass = Write("scene.pass", kMinimalPass);
  const std::string low_rpc = Write("scene.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("scene.tif"), ElementsAre(low_pass, low_rpc));
}

TEST_F(ReaderErosTest, DottedBasenamePrefixMatching) {
  // 1. Earliest dotted prefix wins for .pass and fixes the stem used for .rpc.
  const std::string p1 = Write("eros.pass", kMinimalPass);
  const std::string r1 = Write("eros.rpc", kMinimalRpc);
  Write("eros.bb.pass", kMinimalPass);
  Write("eros.bb.ccc.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("eros.bb.ccc.tif"), ElementsAre(p1, r1));

  // 2. Dotted-prefix .pass suppresses a full-basename .rpc if prefix .rpc
  // missing.
  const std::string pref_pass = Write("pref.pass", kMinimalPass);
  Write("pref.sub.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("pref.sub.tif"), ElementsAre(pref_pass));

  // 3. Uppercase .PASS/.RPC match at dotted prefix; lowercase .pass wins.
  const std::string up_pass = Write("up.PASS", kMinimalPass);
  const std::string up_rpc = Write("up.RPC", kMinimalRpc);
  EXPECT_THAT(FoundFiles("up.mid.end.tif"), ElementsAre(up_pass, up_rpc));
  const std::string low_pass = Write("up.pass", kMinimalPass);
  EXPECT_THAT(FoundFiles("up.mid.end.tif"), ElementsAre(low_pass, up_rpc));

  // 4. When the first dot prefix misses, the loop advances to the second dot.
  const std::string p2_pass = Write("stem.part.pass", kMinimalPass);
  const std::string p2_rpc = Write("stem.part.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("stem.part.tail.tif"), ElementsAre(p2_pass, p2_rpc));

  // 5. When all dotted prefixes miss, fallback checks the full basename.
  const std::string full_pass = Write("full.dots.pass", kMinimalPass);
  EXPECT_THAT(FoundFiles("full.dots.tif"), ElementsAre(full_pass));

  // 6. Without any .pass file, .rpc lookup uses the full basename (not prefix).
  Write("rpconly.rpc", kMinimalRpc);
  const std::string full_rpc = Write("rpconly.sub.rpc", kMinimalRpc);
  EXPECT_THAT(FoundFiles("rpconly.sub.tif"), ElementsAre(full_rpc));

  // 7. Dots in parent directory names do not affect basename prefix scanning.
  const std::string dir_pass = Write("dir.with.dots/scene.pass", kMinimalPass);
  EXPECT_THAT(FoundFiles("dir.with.dots/scene.tif"), ElementsAre(dir_pass));
}

TEST_F(ReaderErosTest, BasenameLengthBoundaryAt511Chars) {
  // 1. 511-char basename is the maximum accepted by szMetadataName[512].
  const RpcFixture rpc = BuildRpcFixture();
  const std::string stem_511(511, 'a');
  const std::string pass_511 = Write(stem_511 + ".pass", kMinimalPass);
  const std::string rpc_511 = Write(stem_511 + ".rpc", rpc.rpc_text);
  auto reader_511 = MakeReader(stem_511 + ".tif");
  EXPECT_TRUE(reader_511.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(reader_511), ElementsAre(pass_511, rpc_511));
  EXPECT_THAT(Domain(reader_511, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=EROS-B1"));
  ExpectRpcMatchesFixture(reader_511.GetMetadataDomain(MD_DOMAIN_RPC), rpc);

  // 2. 512-char basename hits the > 511 guard and returns early with no files.
  const std::string stem_512(512, 'b');
  Write(stem_512 + ".pass", kMinimalPass);
  Write(stem_512 + ".rpc", rpc.rpc_text);
  const auto reader_512 = MakeReader(stem_512 + ".tif");
  EXPECT_FALSE(reader_512.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(reader_512), IsEmpty());
}

TEST_F(ReaderErosTest, SiblingFileListControlsDiscovery) {
  Write("scene.pass", kMinimalPass);
  Write("scene.rpc", kMinimalRpc);

  // 1. Sibling list without metadata files hides files present on /vsimem/.
  constexpr const char* kOnlyTif[] = {"scene.tif", nullptr};
  const auto none_reader = MakeReader("scene.tif", kOnlyTif);
  EXPECT_FALSE(none_reader.HasRequiredFiles());
  EXPECT_THAT(MetadataFiles(none_reader), IsEmpty());

  // 2. Sibling list matches case-insensitively and preserves sibling casing.
  const std::string mp = Write("pref.PaSs", kMinimalPass);
  const std::string mr = Write("pref.RpC", kMinimalRpc);
  constexpr const char* kMixed[] = {"pref.sub.tif", "pref.PaSs", "pref.RpC",
                                    nullptr};
  EXPECT_THAT(FoundFiles("pref.sub.tif", kMixed), ElementsAre(mp, mr));
}

TEST_F(ReaderErosTest, ManagerDispatchesErosWithDefaultMask) {
  const std::string tif = Path("mgr.part.tif");
  Write("mgr.pass", PassLine("satellite", "EROS-B1") +
                        PassLine("camera", "NA50") +
                        PassLine("overall_cc", "12") +
                        PassLine("sweep_start_utc", "2013-04-22,11:35:02.507"));

  // 1. Excluded when MDR_EROS bit is cleared.
  GDALMDReaderManager excluded_mgr;
  EXPECT_EQ(nullptr,
            excluded_mgr.GetReader(tif.c_str(), nullptr, MDR_ANY & ~MDR_EROS));

  // 2. Selected under MDR_ANY for a .pass-only scene (leaves RPC null).
  GDALMDReaderManager manager;
  auto* const reader = manager.GetReader(tif.c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, reader);
  ExpectMdType(*reader, "EROS");
  EXPECT_THAT(Domain(*reader, MD_DOMAIN_IMAGERY),
              UnorderedElementsAre("SATELLITEID=EROS-B1 NA50", "CLOUDCOVER=12",
                                   "ACQUISITIONDATETIME=2013-04-22 11:35:02"));
  EXPECT_EQ(nullptr, reader->GetMetadataDomain(MD_DOMAIN_RPC));

  // 3. Selected under MDR_ANY for .rpc-only scene (Kompsat requires .txt).
  const RpcFixture rpc = BuildRpcFixture();
  Write("rpc_mgr.rpc", rpc.rpc_text);
  GDALMDReaderManager rpc_manager;
  auto* const rpc_r =
      rpc_manager.GetReader(Path("rpc_mgr.tif").c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, rpc_r);
  ExpectMdType(*rpc_r, "EROS");
  EXPECT_EQ(nullptr, rpc_r->GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, rpc_r->GetMetadataDomain(MD_DOMAIN_IMAGERY));
  ExpectRpcMatchesFixture(rpc_r->GetMetadataDomain(MD_DOMAIN_RPC), rpc);

  // 4. With .txt + .rpc + .pass, MDR_ANY picks Kompsat; MDR_EROS picks EROS.
  const std::string komp_tif = Path("komp.tif");
  Write("komp.txt", "AUX_SATELLITE_NAME\tKOMPSAT-3\n");
  Write("komp.rpc", rpc.rpc_text);
  Write("komp.pass", kMinimalPass);
  GDALMDReaderManager any_mgr;
  auto* const komp = any_mgr.GetReader(komp_tif.c_str(), nullptr, MDR_ANY);
  ASSERT_NE(nullptr, komp);
  ExpectMdType(*komp, "KARI");
  GDALMDReaderManager eros_mgr;
  auto* const eros = eros_mgr.GetReader(komp_tif.c_str(), nullptr, MDR_EROS);
  ASSERT_NE(nullptr, eros);
  ExpectMdType(*eros, "EROS");
  EXPECT_THAT(Domain(*eros, MD_DOMAIN_IMAGERY),
              ElementsAre("SATELLITEID=EROS-B1"));
}

// Metadata loading, FillMetadata, idempotency, .pass layout, and error paths.

TEST_F(ReaderErosTest, LoadsPassAndRpcSidecarsAndFillsMetadata) {
  const RpcFixture rpc = BuildRpcFixture();
  Write("scene.pass",
        PassLine("satellite", "EROS-B1") + PassLine("camera", "NA50") +
            PassLine("sweep_start_utc", "2013-04-22,11:35:02.50724") +
            PassLine("overall_cc", "15") + PassLine("detail_cc", "5"));
  Write("scene.rpc", rpc.rpc_text);

  auto reader = MakeReader("scene.tif");
  EXPECT_FALSE(reader.FillMetadata(nullptr));

  // Pre-populate unrelated metadata (matching GTiff/JP2 callers) to verify
  // FillMetadata merges rather than overwriting existing entries.
  GDALMultiDomainMetadata mdmd;
  mdmd.SetMetadataItem("AREA_OR_POINT", "Area", MD_DOMAIN_DEFAULT);
  ASSERT_TRUE(reader.FillMetadata(&mdmd));

  const auto kWantImd =
      UnorderedElementsAre("satellite=EROS-B1", "camera=NA50",
                           "sweep_start_utc=2013-04-22,11:35:02.50724",
                           "overall_cc=15", "detail_cc=5");
  const auto kWantImagery =
      UnorderedElementsAre("SATELLITEID=EROS-B1 NA50", "CLOUDCOVER=15",
                           "ACQUISITIONDATETIME=2013-04-22 11:35:02");
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_DEFAULT)),
              UnorderedElementsAre("AREA_OR_POINT=Area", "METADATATYPE=EROS"));
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMD)), kWantImd);
  EXPECT_THAT(CslToVector(mdmd.GetMetadata(MD_DOMAIN_IMAGERY)), kWantImagery);
  ExpectRpcMatchesFixture(mdmd.GetMetadata(MD_DOMAIN_RPC), rpc);

  // Subsequent domain queries hit m_bIsMetadataLoad early return cleanly.
  ExpectMdType(reader, "EROS");
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMD), kWantImd);
  EXPECT_THAT(Domain(reader, MD_DOMAIN_IMAGERY), kWantImagery);
  ExpectRpcMatchesFixture(reader.GetMetadataDomain(MD_DOMAIN_RPC), rpc);
}

TEST_F(ReaderErosTest, PassFileFixedColumnParsingEdgeCases) {
  // LoadImdTxtFile requires line length >= 21, splits the key at the first
  // space within the first 21 chars, and takes pszLine + 20 as the value.
  Write("layout.pass",
        "\n"                           // empty line (< 21): skipped
        "short_line_19_chars\n"        // 19 chars (< 21): skipped
        "exactly_20_chars_000\n"       // 20 chars (< 21): skipped
        "twenty_chars_crlf_00\r\n"     // 20 chars + CRLF (< 21): skipped
        "k                   v\n"      // 21 chars: key="k", val="v"
        "crlf_key            w\r\n"    // 21 chars + CRLF: key="crlf_key"
        "no_spaces_within_21_chars\n"  // >= 21 chars, no space: skipped
        "key_20_chars_exactly val\n"   // space at col 20: val starts with ' '
        "note                a b c\n"  // value with internal spaces
        "expr                a=b\n");  // value containing '='

  auto reader = MakeReader("layout.tif");
  ExpectMdType(reader, "EROS");
  EXPECT_THAT(
      Domain(reader, MD_DOMAIN_IMD),
      UnorderedElementsAre("k=v", "crlf_key=w", "key_20_chars_exactly= val",
                           "note=a b c", "expr=a=b"));
  EXPECT_EQ(nullptr, reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));
}

TEST_F(ReaderErosTest, EmptyUnreadablePassAndCorruptRpcFiles) {
  // 1. Empty .pass file: CSLLoad returns nullptr without error.
  Write("empty.pass", "");
  auto empty_reader = MakeReader("empty.tif");
  ExpectMdType(empty_reader, "EROS");
  EXPECT_EQ(nullptr, empty_reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, empty_reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));
  ExpectNoCplError();

  // 2. Unreadable .pass (in sibling list, absent in /vsimem/): CSLLoad fails.
  constexpr const char* kGhostSiblings[] = {"ghost.tif", "ghost.pass", nullptr};
  auto ghost_reader = MakeReader("ghost.tif", kGhostSiblings);
  EXPECT_TRUE(ghost_reader.HasRequiredFiles());
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    ExpectMdType(ghost_reader, "EROS");
  }
  ExpectAndResetFailure(CPLE_OpenFailed, "unable to open file");
  EXPECT_EQ(nullptr, ghost_reader.GetMetadataDomain(MD_DOMAIN_IMD));
  EXPECT_EQ(nullptr, ghost_reader.GetMetadataDomain(MD_DOMAIN_IMAGERY));

  // 3. Incomplete .rpc emits an error and leaves RPC null while .pass loads.
  Write("bad_rpc.pass", PassLine("satellite", "EROS-B1"));
  Write("bad_rpc.rpc", "ERR_BIAS: 1.0\n");
  auto bad_rpc = MakeReader("bad_rpc.tif");
  CPLErrorReset();
  {
    const WithQuietHandler quiet;
    EXPECT_THAT(Domain(bad_rpc, MD_DOMAIN_IMAGERY),
                ElementsAre("SATELLITEID=EROS-B1"));
  }
  ExpectAndResetFailure(CPLE_AppDefined, "LINE_OFF");
  EXPECT_EQ(nullptr, bad_rpc.GetMetadataDomain(MD_DOMAIN_RPC));
}

// IMAGERY extraction: satellite/camera, cloud cover, and acquisition time.

TEST_F(ReaderErosTest, SatelliteAndCameraCombinationsAndQuoteStripping) {
  struct SatCase {
    std::string_view sat;
    std::string_view cam;
    std::string_view want;  // empty means IMAGERY domain is null.
  };
  constexpr SatCase kCases[] = {
      {.sat = "EROS-B1", .cam = "NA50", .want = "EROS-B1 NA50"},
      {.sat = "\"EROS-A\"", .cam = "'PIC'", .want = "EROS-A PIC"},
      {.sat = "'EROS-B1'", .cam = "", .want = "EROS-B1"},
      {.sat = "", .cam = "\"NA50\"", .want = "NA50"},
      {.sat = "", .cam = "", .want = ""},
  };

  for (size_t i = 0; i < std::size(kCases); ++i) {
    const SatCase& tc = kCases[i];
    SCOPED_TRACE(std::string(tc.sat) + " / " + std::string(tc.cam));
    std::string body = PassLine("detail_cc", "0");
    if (!tc.sat.empty()) body += PassLine("satellite", tc.sat);
    if (!tc.cam.empty()) body += PassLine("camera", tc.cam);
    const std::string stem = "sat_" + std::to_string(i);
    if (tc.want.empty()) {
      Write(stem + ".pass", body);
      EXPECT_EQ(nullptr,
                MakeReader(stem + ".tif").GetMetadataDomain(MD_DOMAIN_IMAGERY));
    } else {
      EXPECT_THAT(LoadPassImagery(stem, body),
                  ElementsAre("SATELLITEID=" + std::string(tc.want)));
    }
  }
}

// overall_cc is parsed via atoi(), clamping values outside [0, 100] to
// MD_CLOUDCOVER_NA ("999") and truncating fractional suffixes. (Non-numeric
// inputs are intentionally omitted so we do not cement atoi()'s 0 fallback.)
TEST_F(ReaderErosTest, CloudCoverConversionAndBounds) {
  constexpr std::string_view kNa = MD_CLOUDCOVER_NA;
  constexpr PassFieldCase kCases[] = {
      {.raw = "-999", .want = kNa},  {.raw = "-1", .want = kNa},
      {.raw = "0", .want = "0"},     {.raw = "007", .want = "7"},
      {.raw = "+42", .want = "42"},  {.raw = "100", .want = "100"},
      {.raw = "101", .want = kNa},   {.raw = "999", .want = kNa},
      {.raw = "25.9", .want = "25"}, {.raw = "  37", .want = "37"},
  };
  ExpectPassFieldCases("cc", "overall_cc", MD_NAME_CLOUDCOVER, kCases);
}

// GetAcquisitionTimeFromString() returns 0 when sscanf fails to match 6 fields,
// which LoadMetadata() formats as Unix epoch "1970-01-01 00:00:00".
TEST_F(ReaderErosTest, AcquisitionDateTimeParsing) {
  constexpr PassFieldCase kCases[] = {
      {.raw = "2013-04-22,11:35:02.50724", .want = "2013-04-22 11:35:02"},
      {.raw = "\"2024-02-29,23:59:59.00000\"", .want = "2024-02-29 23:59:59"},
      {.raw = "'2020-01-01,00:00:00.12345'", .want = "2020-01-01 00:00:00"},
      {.raw = "2015-07-04,08:09:10", .want = "2015-07-04 08:09:10"},
      {.raw = "2013-04-22T11:35:02.50724Z", .want = "1970-01-01 00:00:00"},
      {.raw = "not-a-timestamp", .want = "1970-01-01 00:00:00"},
      {.raw = "2013-04-22,11:35", .want = "1970-01-01 00:00:00"},
  };
  ExpectPassFieldCases("dt", "sweep_start_utc", MD_NAME_ACQDATETIME, kCases);
}

// Note: GDALMDReaderEROS::GetAcquisitionTimeFromString(nullptr) is unreachable
// (final class, protected method, non-null CPLString::c_str() caller).
// TODO: b/335317901 - Add tests for remaining readers in gcore/mdreader/.

}  // namespace
}  // namespace autotest2
