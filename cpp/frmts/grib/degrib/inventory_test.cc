// Copyright 2017 Google Inc. All Rights Reserved.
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
// Tests degrib inventory.cpp and inventory.h within the GRIB raster driver.
// Note: TDLP_Inventory is compiled out (#if 0) in //third_party/gdal.
//
// See also:
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/inventory.cpp

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>  // NOLINT
#include <initializer_list>
#include <memory>
#include <span>  // NOLINT
#include <string>
#include <string_view>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/degrib/degrib_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/meta.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/myerror.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"
#include "third_party/gdal/frmts/grib/gribdataset.h"
// inventory.h relies on VSILFILE/vsi_l_offset from cpl_vsi.h.
// clang-format off
#include "third_party/gdal/port/cpl_vsi.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/inventory.h"
// clang-format on

namespace autotest2 {
namespace {

using ::testing::HasSubstr;
using UniqueCString = std::unique_ptr<char, FreeDeleter>;

const std::filesystem::path kTestDataPath(
    "google3/third_party/gdal/autotest2/cpp/frmts/grib/degrib/testdata");

std::filesystem::path GetTestFilePath(const std::string_view filename) {
  return std::filesystem::path(::testing::SrcDir()) / kTestDataPath / filename;
}

// Code taken from gribdataset.cpp that made this private.
class InventoryWrapperGrib : public gdal::grib::InventoryWrapper {
 public:
  explicit InventoryWrapperGrib(VSILFILE* fp) : gdal::grib::InventoryWrapper() {
    result_ = GRIB2Inventory(fp, &inv_, &inv_len_, 0 /* all messages */,
                             &num_messages_);
  }

  ~InventoryWrapperGrib() override {
    if (inv_ == nullptr) {
      return;
    }
    for (uInt4 i = 0; i < inv_len_; i++) {
      GRIB2InventoryFree(inv_ + i);
    }
    std::free(inv_);
  }
};

struct ScopedInventory {
  inventoryType* inv = nullptr;
  uInt4 len = 0;

  ~ScopedInventory() {
    if (inv == nullptr) {
      return;
    }
    for (uInt4 i = 0; i < len; ++i) {
      GRIB2InventoryFree(inv + i);
    }
    std::free(inv);
  }
};

std::vector<std::uint8_t> MakeMinimalSect3() {
  return MakeGrib2Section(3, std::vector<std::uint8_t>(9, 0));
}

std::vector<std::uint8_t> MakeMinimalSect5() {
  return MakeGrib2Section(5, std::vector<std::uint8_t>(16, 0));
}

std::vector<std::uint8_t> MakeMinimalSect6() {
  return MakeGrib2Section(6, {255});
}

std::vector<std::uint8_t> MakeMinimalSect7() {
  return MakeGrib2Section(7, {0});
}

std::vector<std::uint8_t> MakeSect4(
    std::uint16_t tmpl, std::uint8_t fore_unit = 1, std::uint32_t fore_time = 6,
    std::uint8_t time_range_unit = 1, std::uint32_t len_time = 12,
    std::uint8_t snd_surf_type = 255, std::uint16_t end_year = 2024,
    std::size_t body_len = 0, std::uint8_t fst_surf_type = 100) {
  if (body_len == 0) {
    if (tmpl == 9) {
      body_len = 70;
    } else if (tmpl == 48 || tmpl == 5 || tmpl == 8 || tmpl == 10 ||
               tmpl == 11 || tmpl == 12) {
      body_len = 60;
    } else {
      body_len = 36;
    }
  }
  std::vector<std::uint8_t> body(body_len, 0);
  auto put_u16 = [&](std::size_t octet, std::uint16_t v) {
    const std::size_t idx = octet - 6;
    if (idx + 1 < body.size()) {
      body[idx] = static_cast<std::uint8_t>((v >> 8) & 0xff);
      body[idx + 1] = static_cast<std::uint8_t>(v & 0xff);
    }
  };
  auto put_u32 = [&](std::size_t octet, std::uint32_t v) {
    const std::size_t idx = octet - 6;
    if (idx + 3 < body.size()) {
      body[idx] = static_cast<std::uint8_t>((v >> 24) & 0xff);
      body[idx + 1] = static_cast<std::uint8_t>((v >> 16) & 0xff);
      body[idx + 2] = static_cast<std::uint8_t>((v >> 8) & 0xff);
      body[idx + 3] = static_cast<std::uint8_t>(v & 0xff);
    }
  };
  auto put_u8 = [&](std::size_t octet, std::uint8_t v) {
    const std::size_t idx = octet - 6;
    if (idx < body.size()) {
      body[idx] = v;
    }
  };
  auto put_date = [&](std::size_t octet, std::uint16_t y) {
    put_u16(octet, y);
    put_u8(octet + 2, 3);
    put_u8(octet + 3, 5);
    put_u8(octet + 4, 18);
    put_u8(octet + 5, 0);
    put_u8(octet + 6, 0);
  };

  put_u16(6, 0);     // numCoord = 0
  put_u16(8, tmpl);  // templat
  if (body.size() >= 6) {
    body[10 - 6] = 0;  // cat = TEMP
    body[11 - 6] = 0;  // subcat = TMP
  }
  const std::size_t off = (tmpl == 40) ? 2 : (tmpl == 48 ? 24 : 0);
  put_u8(off + 12, 2);  // genProcess = Forecast
  put_u8(off + 14, 1);  // genID
  put_u8(off + 18, fore_unit);
  put_u32(off + 19, fore_time);
  put_u8(off + 23, fst_surf_type);
  put_u8(off + 24, 0);
  put_u32(off + 25, 50000);
  put_u8(off + 29, snd_surf_type);
  put_u8(off + 30, 0);
  put_u32(off + 31, 25000);

  if (tmpl == 2 || tmpl == 12) {
    put_u8(35, 0);
  }
  if (tmpl == 5 || tmpl == 9) {
    put_u8(37, 2);  // probType
    put_u8(38, 0);
    put_u32(39, 270);
    put_u8(43, 0);
    put_u32(44, 280);
  }
  if (tmpl == 6 || tmpl == 10) {
    put_u8(35, 50);
  }
  if (tmpl == 8) {
    put_date(35, end_year);
    put_u8(47, 1);
    put_u8(48, 2);
    put_u8(49, time_range_unit);
    put_u32(50, len_time);
  } else if (tmpl == 9) {
    put_date(48, end_year);
    put_u8(61, 2);
    put_u8(62, time_range_unit);
    put_u32(63, len_time);
  } else if (tmpl == 10) {
    put_date(36, end_year);
    put_u8(49, 2);
    put_u8(50, time_range_unit);
    put_u32(51, len_time);
  } else if (tmpl == 11) {
    put_date(38, end_year);
    put_u8(51, 2);
    put_u8(52, time_range_unit);
    put_u32(53, len_time);
  } else if (tmpl == 12) {
    put_date(37, end_year);
    put_u8(50, 2);
    put_u8(51, time_range_unit);
    put_u32(52, len_time);
  }
  return MakeGrib2Section(4, body);
}

std::vector<std::uint8_t> BuildValidGrib2Msg(std::uint16_t year = 2024,
                                             std::uint16_t tmpl = 0,
                                             std::uint8_t time_range_unit = 1,
                                             std::uint32_t len_time = 12,
                                             bool append_7777 = true) {
  auto s1 = MakeGrib2Sect1({.sig_ref_time = 1, .year = year});
  auto s3 = MakeMinimalSect3();
  auto s4 = MakeSect4(tmpl, 1, 6, time_range_unit, len_time);
  auto s5 = MakeMinimalSect5();
  auto s6 = MakeMinimalSect6();
  auto s7 = MakeMinimalSect7();
  auto msg = AssembleGrib2(0, {s1, s3, s4, s5, s6, s7});
  if (!append_7777) {
    msg.resize(msg.size() - 4);
    PatchGrib2Length(msg);
  }
  return msg;
}

std::vector<std::uint8_t> AssembleRawGrib2(
    std::initializer_list<std::span<const std::uint8_t>> sections,
    bool append_7777 = true) {
  auto msg = AssembleGrib2(0, sections);
  if (!append_7777) {
    msg.resize(msg.size() - 4);
    PatchGrib2Length(msg);
  }
  return msg;
}

int RunInventoryOnBytes(std::span<const std::uint8_t> bytes, int num_msg,
                        ScopedInventory& inv_out, int* msg_num,
                        const std::string& path,
                        std::string* err_out = nullptr) {
  ScopedVsiFile file(path, bytes);
  EXPECT_TRUE(file.ok());
  if (!file.ok()) {
    return -999;
  }
  VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
  EXPECT_NE(nullptr, fp);
  if (fp == nullptr) {
    return -999;
  }
  absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
  const int rc =
      GRIB2Inventory(fp, &inv_out.inv, &inv_out.len, num_msg, msg_num);
  UniqueCString err(errSprintf(nullptr));
  if (err_out != nullptr) {
    *err_out = (err != nullptr) ? err.get() : "";
  }
  return rc;
}

TEST(InventoryTest, RequestOnlyOneMessage) {
  const auto filepath = GetTestFilePath("constant_field.grib2");
  auto grib = VSIFOpenL(filepath.c_str(), "r");
  ASSERT_NE(nullptr, grib);
  auto done = absl::MakeCleanup([grib] { EXPECT_EQ(0, VSIFCloseL(grib)); });

  ScopedInventory scoped_inv;
  int num_messages = 0;

  EXPECT_EQ(1, GRIB2Inventory(grib, &scoped_inv.inv, &scoped_inv.len, 1,
                              &num_messages));
  ASSERT_NE(nullptr, scoped_inv.inv);
  ASSERT_EQ(1U, scoped_inv.len);
  ASSERT_EQ(1, num_messages);

  const inventoryType* inv = scoped_inv.inv;
  EXPECT_EQ(2, inv->GribVersion);
  EXPECT_EQ(0, inv->start);
  EXPECT_EQ(1, inv->msgNum);
  EXPECT_EQ(0, inv->subgNum);
  EXPECT_DOUBLE_EQ(1165320000.0, inv->refTime);
  EXPECT_DOUBLE_EQ(1165341600.0, inv->validTime);
  EXPECT_STREQ("SPFH", inv->element);
  EXPECT_STREQ("Specific humidity [kg/kg]", inv->comment);
  EXPECT_STREQ("[kg/kg]", inv->unitName);
  EXPECT_DOUBLE_EQ(21600.0, inv->foreSec);
  EXPECT_STREQ("1-HYBL", inv->shortFstLevel);
  EXPECT_STREQ("1[-] HYBL=\"Hybrid level\"", inv->longFstLevel);
}

TEST(InventoryTest, AllWithOnlyOne) {
  const auto filepath = GetTestFilePath("constant_field.grib2");
  auto file = VSIFOpenL(filepath.c_str(), "r");
  ASSERT_NE(nullptr, file);
  auto done = absl::MakeCleanup([file] { EXPECT_EQ(0, VSIFCloseL(file)); });
  InventoryWrapperGrib inventories(file);
  ASSERT_EQ(1U, inventories.length());
  ASSERT_EQ(1, inventories.num_messages());
}

TEST(InventoryTest, AllWith2By2) {
  const auto filepath = GetTestFilePath("test_uuid.grib2");
  auto file = VSIFOpenL(filepath.c_str(), "r");
  ASSERT_NE(nullptr, file);
  auto done = absl::MakeCleanup([file] { EXPECT_EQ(0, VSIFCloseL(file)); });
  InventoryWrapperGrib inventories(file);
  ASSERT_EQ(2U, inventories.length());
  ASSERT_EQ(2, inventories.num_messages());
}

TEST(InventoryTest, AllWith21By1) {
  const auto filepath = GetTestFilePath("multi_created.grib2");
  auto file = VSIFOpenL(filepath.c_str(), "r");
  ASSERT_NE(nullptr, file);
  auto done = absl::MakeCleanup([file] { EXPECT_EQ(0, VSIFCloseL(file)); });
  InventoryWrapperGrib inventories(file);
  ASSERT_EQ(21U, inventories.length());
  ASSERT_EQ(1, inventories.num_messages());
}

TEST(InventoryTest, RefTime) {
  const auto filepath = GetTestFilePath("constant_field.grib2");
  double ref_time = 0.0;
  EXPECT_EQ(0, GRIB2RefTime(filepath.c_str(), &ref_time));
  EXPECT_DOUBLE_EQ(1165320000.0, ref_time);
}

TEST(GRIB2SectToBuffer, BadLargeSectionLength) {
  const auto filepath =
      GetTestFilePath("oom-95dd3e1fee6828f1eb40a8b15c178b7fb7e769ca");
  auto file = VSIFOpenL(filepath.c_str(), "r");
  ASSERT_NE(nullptr, file);
  auto done = absl::MakeCleanup([file] { EXPECT_EQ(0, VSIFCloseL(file)); });
  InventoryWrapperGrib inventories(file);
  EXPECT_EQ(-4, inventories.result());
  UniqueCString err(errSprintf(nullptr));
}

TEST(InventoryTest, TemplatesAndTimeUnits) {
  const auto s1 = MakeGrib2Sect1({.sig_ref_time = 1});
  const auto s2 = MakeGrib2Section(2, {'X'});
  const auto s3 = MakeMinimalSect3();
  const auto s5 = MakeMinimalSect5();
  const auto s6 = MakeMinimalSect6();
  const auto s7 = MakeMinimalSect7();

  // Supported Section 4 templates plus optional Section 2 and two surfaces.
  constexpr std::uint16_t kSupportedTemplates[] = {
      0, 1, 2, 5, 6, 7, 8, 9, 10, 11, 12, 15, 20, 30, 32, 40, 48};
  for (const std::uint16_t tmpl : kSupportedTemplates) {
    auto s4 = MakeSect4(tmpl, 1, 6, 1, 12, 100);
    auto msg = AssembleRawGrib2({s1, s2, s3, s4, s5, s6, s7});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                     "/vsimem/inventory_test/tmpl_" +
                                         std::to_string(tmpl) + ".grib2"))
        << "tmpl=" << tmpl;
    ASSERT_EQ(1U, inv.len);
    EXPECT_NE(nullptr, inv.inv[0].element);
    // GS4_RADAR (20) and GS4_SATELLITE (30) zero out foreSec -> validTime ==
    // refTime.
    const double expected_dt =
        (tmpl == GS4_RADAR || tmpl == GS4_SATELLITE) ? 0.0 : 21600.0;
    EXPECT_DOUBLE_EQ(expected_dt, inv.inv[0].validTime - inv.inv[0].refTime);
  }

  for (const std::uint8_t tru : {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13}) {
    auto msg = BuildValidGrib2Msg(2024, 8, tru, 6);
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                     "/vsimem/inventory_test/tru_" +
                                         std::to_string(tru) + ".grib2"))
        << "tru=" << static_cast<int>(tru);
    ASSERT_EQ(1U, inv.len);
    EXPECT_NE(nullptr, inv.inv[0].element);
    EXPECT_DOUBLE_EQ(21600.0, inv.inv[0].validTime - inv.inv[0].refTime);
  }

  // timeRangeUnit=255 invokes DoubleToSInt4Clamp in positive and negative
  // regimes (note GRIB2 unsigned fore_time stores large magnitudes via unit=2).
  for (const std::uint32_t fore_t :
       {std::uint32_t{1000000000U}, std::uint32_t{0xFFFFFFFFU - 1000000000U}}) {
    auto s4 = MakeSect4(8, 2, fore_t, 255, 0);
    auto msg = AssembleRawGrib2({s1, s3, s4, s5, s6, s7});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                     "/vsimem/inventory_test/clamp_" +
                                         std::to_string(fore_t) + ".grib2"));
    ASSERT_EQ(1U, inv.len);
    EXPECT_NE(nullptr, inv.inv[0].element);
  }
  {
    auto msg = AssembleRawGrib2(
        {s1, s3,
         MakeSect4(8, 1, 6, 1, static_cast<std::uint32_t>(GRIB2MISSING_s4)), s5,
         s6, s7});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                     "/vsimem/inventory_test/m.grib2"));
    ASSERT_EQ(1U, inv.len);
  }

  // Unsupported template (999) populates "unknown" and jumps sect 5/6/7.
  {
    auto msg = BuildValidGrib2Msg(2024, 999);
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1,
              RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                  "/vsimem/inventory_test/unsupported.grib2"));
    ASSERT_EQ(1U, inv.len);
    EXPECT_STREQ("unknown", inv.inv[0].element);
  }

  // Missing first surface (255) sets shortFstLevel to "0-MISSING".
  {
    auto msg = AssembleRawGrib2(
        {s1, s3, MakeSect4(0, 1, 6, 1, 12, 255, 2024, 0, 255), s5, s6, s7});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1,
              RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                  "/vsimem/inventory_test/undef_surf.grib2"));
    ASSERT_EQ(1U, inv.len);
    EXPECT_STREQ("0-MISSING", inv.inv[0].shortFstLevel);
  }

  // Bad interval endTime (month=13 via InventoryParseTime on end_year=1800)
  // triggers fallback warning and uses refTime + foreSec.
  for (const std::uint16_t tmpl : {8, 9, 10, 11, 12}) {
    auto msg = AssembleRawGrib2(
        {s1, s3, MakeSect4(tmpl, 1, 6, 1, 1, 255, 1800), s5, s6, s7});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                     "/vsimem/inventory_test/warn_" +
                                         std::to_string(tmpl) + ".grib2"));
    ASSERT_EQ(1U, inv.len);
    const char* expected_elem =
        (tmpl == 9) ? "ProbTMP01" : ((tmpl == 10) ? "TMP50" : "TMP");
    EXPECT_STREQ(expected_elem, inv.inv[0].element);
    EXPECT_DOUBLE_EQ(21600.0, inv.inv[0].validTime - inv.inv[0].refTime);
  }

  // Multiple subgrids inside a single GRIB2 message (Sect 4..7 and 3..7
  // repeat).
  {
    const auto s4_0 = MakeSect4(0);
    const auto s4_8 = MakeSect4(8);
    const auto s4_2 = MakeSect4(2);
    auto msg = AssembleRawGrib2(
        {s1, s3, s4_0, s5, s6, s7, s4_8, s5, s6, s7, s3, s4_2, s5, s6, s7});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(msg, 0, inv, &msg_num,
                                     "/vsimem/inventory_test/subgrids.grib2"));
    EXPECT_EQ(3U, inv.len);
  }

  // Print with null comment vs non-null comment.
  inventoryType sample_inv[2] = {};
  sample_inv[0].msgNum = 1;
  sample_inv[0].GribVersion = 2;
  sample_inv[0].element = const_cast<char*>("TMP");
  sample_inv[0].shortFstLevel = const_cast<char*>("0-SFC");
  sample_inv[0].comment = nullptr;
  sample_inv[1].msgNum = 2;
  sample_inv[1].GribVersion = 2;
  sample_inv[1].element = const_cast<char*>("TMP");
  sample_inv[1].shortFstLevel = const_cast<char*>("0-SFC");
  sample_inv[1].comment = const_cast<char*>("Temperature");
  GRIB2InventoryPrint(sample_inv, 2);
}

TEST(InventoryTest, MultiMessageGrib1TrailingBytesAndErrors) {
  {
    ScopedInventory inv;
    int msg_num = 0;
    const std::array<std::uint8_t, 8> bad = {'N', 'O', 'T', 'G',
                                             'R', 'I', 'B', 0};
    std::string err;
    EXPECT_EQ(-2, RunInventoryOnBytes(bad, 0, inv, &msg_num,
                                      "/vsimem/inventory_test/bad.bin", &err));
    EXPECT_THAT(err, HasSubstr("SECT0"));
  }
  {
    auto two = BuildValidGrib2Msg(2024);
    auto m2 = BuildValidGrib2Msg(2020);
    two.insert(two.end(), m2.begin(), m2.end());
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(two, 1, inv, &msg_num,
                                     "/vsimem/inventory_test/two.grib2"));
    EXPECT_EQ(1U, inv.len);
  }
  {
    auto trail = BuildValidGrib2Msg(2024);
    trail.insert(trail.end(), {'J', 'U', 'N', 'K'});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(1, RunInventoryOnBytes(trail, 0, inv, &msg_num,
                                     "/vsimem/inventory_test/trail.grib2"));
    EXPECT_EQ(1U, inv.len);
  }
  {
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(
        1, RunInventoryOnBytes(MakeMinimalGrib1({.include_gds = false}), 0, inv,
                               &msg_num, "/vsimem/inventory_test/g1.grb"));
    ASSERT_EQ(1U, inv.len);
    EXPECT_DOUBLE_EQ(1709640000.0, inv.inv[0].refTime);
  }
  {
    ScopedInventory inv;
    int msg_num = 0;
    std::string err;
    EXPECT_EQ(
        -12, RunInventoryOnBytes(
                 MakeMinimalGrib1({.include_gds = false, .truncated = true}), 0,
                 inv, &msg_num, "/vsimem/inventory_test/g1bad.grb", &err));
    EXPECT_THAT(err, HasSubstr("Inside GRIB2Inventory"));
  }

  // Exact error return codes and errSprintf checks across sections 1..8.
  struct BadGrib2Case {
    const char* name;
    std::vector<std::uint8_t> msg;
    int expected_rc;
    const char* err_substr;  // empty when upstream returns without errSprintf
  };
  const auto s1 = MakeGrib2Sect1({.sig_ref_time = 1});
  const auto s2 = MakeGrib2Section(2, {0});
  const auto s3 = MakeMinimalSect3();
  const auto s4_0 = MakeSect4(0);
  const auto s4_999 = MakeSect4(999);
  const auto s5 = MakeMinimalSect5();
  const auto s6 = MakeMinimalSect6();
  const auto s7 = MakeMinimalSect7();
  const auto s1_bad = MakeGrib2Section(1, {0, 7});
  const auto s1_mon13 = MakeGrib2Sect1({.year = 2024, .month = 13});
  const auto s1_1800 = MakeGrib2Sect1({.year = 1800});
  const auto s4_short = MakeGrib2Section(4, {0, 0});
  const auto s4_raw_tag = MakeGrib2Section(4, {0});
  const auto s6_zero = MakeGrib2Section(6, {0});
  const auto s9_zero = MakeGrib2Section(9, {0});
  const std::array<std::uint8_t, 2> kTruncHdr = {0, 0};
  auto with_trunc = [&](std::vector<std::uint8_t> base) {
    base.insert(base.end(), kTruncHdr.begin(), kTruncHdr.end());
    PatchGrib2Length(base);
    return base;
  };

  const std::vector<BadGrib2Case> kBadCases = {
      {"short_s1", AssembleRawGrib2({s1_bad}), -4, "section 1"},
      {"s1_1800", AssembleRawGrib2({s1_1800}), -4, "invalid refTime"},
      {"s1_mon13", AssembleRawGrib2({s1_mon13}), -4, "section 1"},
      {"s1_only", AssembleRawGrib2({s1}, false), -6, "section 2 || 3"},
      {"mis_s23", AssembleRawGrib2({s1, s4_raw_tag}), -5, "mislabeled"},
      {"mis_s3_after_s2", AssembleRawGrib2({s1, s2, s4_raw_tag}), -6,
       "section 3"},
      {"eof_after_s2", AssembleRawGrib2({s1, s2}, false), -6,
       "Problems Jumping past section 2 || 3"},
      {"trunc_s3_after_s2", with_trunc(AssembleRawGrib2({s1, s2}, false)), -6,
       "section 3"},
      {"eof_after_s3", AssembleRawGrib2({s1, s3}, false), -6,
       "Problems Jumping past section 2 || 3"},
      {"trunc_s4", with_trunc(AssembleRawGrib2({s1, s3}, false)), -7,
       "section 4"},
      {"short_s4", AssembleRawGrib2({s1, s3, s4_short}), -8, ""},
      {"short_s4_48",
       AssembleRawGrib2({s1, s3, MakeSect4(48, 1, 6, 1, 1, 255, 2024, 10)}), -8,
       ""},
      {"bad_fore_unit", AssembleRawGrib2({s1, s3, MakeSect4(0, 99, 6)}), -8,
       "unable to convert TimeUnit: 99"},
      {"short_s4_5",
       AssembleRawGrib2({s1, s3, MakeSect4(5, 1, 6, 1, 1, 255, 2024, 32)}), -8,
       ""},
      {"short_s4_6",
       AssembleRawGrib2({s1, s3, MakeSect4(6, 1, 6, 1, 1, 255, 2024, 25)}), -8,
       ""},
      {"short_s4_8",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 1, 1, 255, 2024, 32)}), -8,
       ""},
      {"short_s4_9",
       AssembleRawGrib2({s1, s3, MakeSect4(9, 1, 6, 1, 1, 255, 2024, 32)}), -8,
       ""},
      {"short_s4_10",
       AssembleRawGrib2({s1, s3, MakeSect4(10, 1, 6, 1, 1, 255, 2024, 32)}), -8,
       ""},
      {"short_s4_11",
       AssembleRawGrib2({s1, s3, MakeSect4(11, 1, 6, 1, 1, 255, 2024, 32)}), -8,
       ""},
      {"short_s4_12",
       AssembleRawGrib2({s1, s3, MakeSect4(12, 1, 6, 1, 1, 255, 2024, 32)}), -8,
       ""},
      {"repeat_s9", AssembleRawGrib2({s1, s3, s4_0, s5, s6, s7, s9_zero}), -4,
       "end of message"},
      {"tru_ovf_2",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 2, 2000000000)}), -8, ""},
      {"tru_ovf_5",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 5, 2000000000)}), -8, ""},
      {"tru_ovf_6",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 6, 2000000000)}), -8, ""},
      {"tru_ovf_7",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 7, 2000000000)}), -8, ""},
      {"tru_ovf_10",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 10, 2000000000)}), -8, ""},
      {"tru_ovf_11",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 11, 2000000000)}), -8, ""},
      {"tru_ovf_12",
       AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 12, 2000000000)}), -8, ""},
      {"tru_unsupported", AssembleRawGrib2({s1, s3, MakeSect4(8, 1, 6, 99, 1)}),
       -8, ""},
      {"trunc_s5", AssembleRawGrib2({s1, s3, s4_0}, false), -9, "section 5"},
      {"eof_after_s5", AssembleRawGrib2({s1, s3, s4_0, s5}, false), -9,
       "Problems Jumping past section 5"},
      {"trunc_s6", with_trunc(AssembleRawGrib2({s1, s3, s4_0, s5}, false)), -10,
       "section 6"},
      {"eof_after_s6", AssembleRawGrib2({s1, s3, s4_0, s5, s6}, false), -10,
       "Problems Jumping past section 6"},
      {"trunc_s7", with_trunc(AssembleRawGrib2({s1, s3, s4_0, s5, s6}, false)),
       -11, "section 7"},
      {"trunc_s5_999", AssembleRawGrib2({s1, s3, s4_999}, false), -9,
       "section 5"},
      {"eof_after_s5_999", AssembleRawGrib2({s1, s3, s4_999, s5}, false), -9,
       "Problems Jumping past section 5"},
      {"trunc_s6_999",
       with_trunc(AssembleRawGrib2({s1, s3, s4_999, s5}, false)), -10,
       "section 6"},
      {"eof_after_s6_999", AssembleRawGrib2({s1, s3, s4_999, s5, s6}, false),
       -10, "Problems Jumping past section 6"},
      {"trunc_s7_999",
       with_trunc(AssembleRawGrib2({s1, s3, s4_999, s5, s6}, false)), -11,
       "section 7"},
      {"mis_s5", AssembleRawGrib2({s1, s3, s4_0, s6_zero}), -9, "section 5"},
      {"eof_after_s7", AssembleRawGrib2({s1, s3, s4_0, s5, s6, s7}, false), -11,
       "Problems Jumping past section 7"},
      {"missing_s8",
       with_trunc(AssembleRawGrib2({s1, s3, s4_0, s5, s6, s7}, false)), -4,
       "Sect 8"},
      {"bad_s8", AssembleRawGrib2({s1, s3, s4_0, s5, s6, s7, s9_zero}, false),
       -4, "end of message"},
  };

  for (const auto& tc : kBadCases) {
    ScopedInventory inv;
    int msg_num = 0;
    std::string err;
    EXPECT_EQ(
        tc.expected_rc,
        RunInventoryOnBytes(
            tc.msg, 0, inv, &msg_num,
            std::string("/vsimem/inventory_test/") + tc.name + ".grib2", &err))
        << tc.name;
    if (tc.err_substr[0] != '\0') {
      EXPECT_THAT(err, HasSubstr(tc.err_substr)) << tc.name;
    } else {
      EXPECT_EQ("", err) << tc.name;
    }
  }

  // Truncated Sect 8 right after 4-byte length word, short Sect 4 before
  // surfaces, and section jump past EOF.
  {
    auto m = AssembleRawGrib2({s1, s3, s4_0, s5, s6, s7}, false);
    m.insert(m.end(), {'1', '2', '3', '4'});
    PatchGrib2Length(m);
    ScopedInventory inv;
    int msg_num = 0;
    std::string err;
    EXPECT_EQ(-4, RunInventoryOnBytes(m, 0, inv, &msg_num,
                                      "/vsimem/inventory_test/e8.grib2", &err));
    EXPECT_THAT(err, HasSubstr("subMessage"));
  }
  {
    auto short_s4 = MakeGrib2Section(4, std::vector<std::uint8_t>(22, 0));
    auto m = AssembleRawGrib2({s1, s3, short_s4});
    ScopedInventory inv;
    int msg_num = 0;
    EXPECT_EQ(-8, RunInventoryOnBytes(m, 0, inv, &msg_num,
                                      "/vsimem/inventory_test/s4.grib2"));
  }
  {
    auto bad_s3 = MakeMinimalSect3();
    bad_s3[0] = 0x01;  // claim section 3 length > file size
    auto m = AssembleRawGrib2({s1, bad_s3});
    ScopedInventory inv;
    int msg_num = 0;
    std::string err;
    EXPECT_EQ(-6,
              RunInventoryOnBytes(m, 0, inv, &msg_num,
                                  "/vsimem/inventory_test/s3jump.grib2", &err));
    EXPECT_THAT(err, HasSubstr("section 2 || 3"));
  }
}

TEST(InventoryTest, RefTimeMultiMsgGrib1TarAndErrors) {
  double ref_time = -1.0;
  EXPECT_EQ(-1,
            GRIB2RefTime("/vsimem/inventory_test/missing.grib2", &ref_time));
  UniqueCString missing_err(errSprintf(nullptr));

  // .tar offset up to 5000 bytes before first GRIB.
  {
    std::vector<std::uint8_t> tar_data(2000, 'A');
    auto msg = BuildValidGrib2Msg(2024);
    tar_data.insert(tar_data.end(), msg.begin(), msg.end());
    ScopedVsiFile f("/vsimem/inventory_test/archive.tar", tar_data);
    ASSERT_TRUE(f.ok());
    EXPECT_EQ(0, GRIB2RefTime(f.c_str(), &ref_time));
    EXPECT_DOUBLE_EQ(1709640000.0, ref_time);
  }

  // Non-GRIB file returns -2; valid msg + trailing junk returns msgNum (2).
  {
    const std::array<std::uint8_t, 4> bad = {1, 2, 3, 4};
    ScopedVsiFile f("/vsimem/inventory_test/bad.bin", bad);
    ASSERT_TRUE(f.ok());
    EXPECT_EQ(-2, GRIB2RefTime(f.c_str(), &ref_time));
    UniqueCString err(errSprintf(nullptr));

    auto trail = BuildValidGrib2Msg(2024);
    trail.insert(trail.end(), {'J', 'U', 'N', 'K'});
    ScopedVsiFile ft("/vsimem/inventory_test/trail.grib2", trail);
    ASSERT_TRUE(ft.ok());
    EXPECT_EQ(2, GRIB2RefTime(ft.c_str(), &ref_time));
    UniqueCString err_trail(errSprintf(nullptr));
  }

  // Multi-message selects minimum refTime across messages.
  {
    auto two = BuildValidGrib2Msg(2024);
    auto earlier = BuildValidGrib2Msg(2020);
    two.insert(two.end(), earlier.begin(), earlier.end());
    ScopedVsiFile ftwo("/vsimem/inventory_test/two.grib2", two);
    ScopedVsiFile fearly("/vsimem/inventory_test/early.grib2", earlier);
    ASSERT_TRUE(ftwo.ok());
    ASSERT_TRUE(fearly.ok());
    double earlier_only = 0.0;
    EXPECT_EQ(0, GRIB2RefTime(fearly.c_str(), &earlier_only));
    EXPECT_EQ(0, GRIB2RefTime(ftwo.c_str(), &ref_time));
    EXPECT_DOUBLE_EQ(earlier_only, ref_time);
  }

  // GRIB1 valid (assert exact epoch) and truncated, plus Sect 1 year=1800 in
  // GRIB2RefTime (GRIB2RefTime passes Sect 1 header check when year=1800 and
  // sets ref_time=0.0).
  {
    ScopedVsiFile fg1("/vsimem/inventory_test/g1.grb",
                      MakeMinimalGrib1({.include_gds = false}));
    ASSERT_TRUE(fg1.ok());
    EXPECT_EQ(0, GRIB2RefTime(fg1.c_str(), &ref_time));
    EXPECT_DOUBLE_EQ(1709640000.0, ref_time);

    ScopedVsiFile fg1b(
        "/vsimem/inventory_test/g1bad.grb",
        MakeMinimalGrib1({.include_gds = false, .truncated = true}));
    ASSERT_TRUE(fg1b.ok());
    EXPECT_EQ(-12, GRIB2RefTime(fg1b.c_str(), &ref_time));
    UniqueCString g1_err(errSprintf(nullptr));

    const auto s1_1800 = MakeGrib2Sect1({.year = 1800});
    ScopedVsiFile ftb("/vsimem/inventory_test/tbad.grib2",
                      AssembleRawGrib2({s1_1800}));
    ASSERT_TRUE(ftb.ok());
    EXPECT_EQ(0, GRIB2RefTime(ftb.c_str(), &ref_time));
    EXPECT_DOUBLE_EQ(0.0, ref_time);
  }
}

// TODO(b/335317901): Exercise remaining GRIB2Inventory branches (e.g.
// additional Sect 4 templates and TDLP-era error codes if re-enabled).

}  // namespace
}  // namespace autotest2
