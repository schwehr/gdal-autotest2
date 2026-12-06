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
// Tests degrib degrib2.cpp and degrib2.h.
// Note: ReadGrib2RecordFast is compiled out under #if 0, and `lwlf`/`uprt`
// subgrid parameters are CPL_UNUSED.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/degrib2.cpp
//   https://www.weather.gov/mdl/degrib_home
//   https://gdal.org/drivers/raster/grib.html

#include "third_party/gdal/frmts/grib/degrib/degrib/degrib2.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
// clang-format off
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"
#include "third_party/gdal/port/cpl_vsi.h"  // IWYU pragma: keep
// clang-format on

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}

namespace autotest2 {
namespace {

using ::testing::DoubleEq;
using ::testing::Each;
using ::testing::HasSubstr;
using UniqueCString = std::unique_ptr<char, FreeDeleter>;

std::vector<std::uint8_t> MakeGdsLatLonSect3(std::uint32_t nx = 3,
                                             std::uint32_t ny = 2) {
  std::vector<std::uint8_t> b(67, 0);
  // numPts at octets 7..10 -> body[1..4]
  b[1] = static_cast<std::uint8_t>((nx * ny >> 24) & 0xff);
  b[2] = static_cast<std::uint8_t>((nx * ny >> 16) & 0xff);
  b[3] = static_cast<std::uint8_t>((nx * ny >> 8) & 0xff);
  b[4] = static_cast<std::uint8_t>((nx * ny) & 0xff);
  b[9] = 6;  // shape = 6 (sphere)
  b[28] = static_cast<std::uint8_t>(nx);
  b[32] = static_cast<std::uint8_t>(ny);
  // lat1 = 30.0 deg (30000000)
  b[41] = 0x01;
  b[42] = 0xC9;
  b[43] = 0xC3;
  b[44] = 0x80;
  // lon1 = 260.0 deg (260000000)
  b[45] = 0x0F;
  b[46] = 0x7F;
  b[47] = 0x49;
  b[48] = 0x00;
  // lat2 = 31.0 deg (31000000)
  b[50] = 0x01;
  b[51] = 0xD9;
  b[52] = 0x05;
  b[53] = 0xC0;
  // lon2 = 262.0 deg (262000000)
  b[54] = 0x0F;
  b[55] = 0x9D;
  b[56] = 0xCD;
  b[57] = 0x80;
  // dx = 1 deg, dy = 1 deg
  b[59] = 0x0F;
  b[60] = 0x42;
  b[61] = 0x40;
  b[63] = 0x0F;
  b[64] = 0x42;
  b[65] = 0x40;
  b[66] = 64;  // scan = +x, +y
  return MakeGrib2Section(3, b);
}

std::vector<std::uint8_t> BuildValidG2ViaApi(
    bool two_subgrids = false, uShort2 drs_tmpl = 0, bool include_wx = false,
    bool include_wwa = false, sInt4 fore_time = 6, sInt4 ibmap = 255) {
  std::vector<unsigned char> buf(8192, 0);
  sInt4 sec0[2] = {0, 2};
  sInt4 sec1[13] = {static_cast<sInt4>((include_wx || include_wwa) ? 8 : 7),
                    0,
                    2,
                    1,
                    1,
                    2024,
                    3,
                    5,
                    12,
                    0,
                    0,
                    0,
                    1};
  EXPECT_GT(g2_create(buf.data(), sec0, sec1), 0);

  if (include_wx || include_wwa) {
    // MDL local use section 2 (1 int group; float group absent so rdat[0] ==
    // 0).
    auto append_str_s2 = [](std::vector<unsigned char>& s2,
                            std::span<const std::string_view> items) {
      std::string joined;
      for (const std::string_view item : items) {
        joined += item;
        joined.push_back('\0');
      }
      s2.push_back(1);     // MDL signature
      AppendU16BE(s2, 1);  // numGroups = 1
      AppendU32BE(s2, static_cast<std::uint32_t>(joined.size()));
      AppendF32BE(s2, 0.0f);
      AppendU16BE(s2, 0);
      s2.push_back(8);
      s2.push_back(1);  // int chars
      for (const unsigned char c : joined) {
        s2.push_back(c);
      }
    };
    std::vector<unsigned char> s2;
    if (include_wx) {
      constexpr std::string_view kWx[] = {
          "<NoCov>:<NoWx>:<NoInten>:<NoVis>:", "Sct:R:-:<NoVis>:", "Sct:BadWx"};
      append_str_s2(s2, kWx);
    } else {
      constexpr std::string_view kWwa[] = {"<None>", "FF.W", "."};
      append_str_s2(s2, kWwa);
    }
    EXPECT_GT(g2_addlocal(buf.data(), s2.data(), static_cast<g2int>(s2.size())),
              0);
  }

  const sInt4 nx = (drs_tmpl == 2 || drs_tmpl == 3) ? 6 : 3;
  const sInt4 ny = (drs_tmpl == 2 || drs_tmpl == 3) ? 6 : 2;
  std::array<g2int, 5> igds = {0, nx * ny, 0, 0, 0};
  std::vector<g2int> igdstmpl(19, 0);
  igdstmpl[0] = 6;
  igdstmpl[7] = nx;
  igdstmpl[8] = ny;
  igdstmpl[11] = 30000000;
  igdstmpl[12] = 260000000;
  igdstmpl[14] = 30000000 + (ny - 1) * 1000000;
  igdstmpl[15] = 260000000 + (nx - 1) * 1000000;
  igdstmpl[16] = 1000000;
  igdstmpl[17] = 1000000;
  igdstmpl[18] = 64;
  EXPECT_GT(g2_addgrid(buf.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            0);

  std::vector<float> fld(static_cast<std::size_t>(nx * ny));
  std::vector<g2int> bmap(static_cast<std::size_t>(nx * ny), 1);
  if (include_wx || include_wwa) {
    // 0 (valid), 1 (valid), 2 (invalid table entry -> validIndex=3), 5 (oob)
    fld = {0.0f, 1.0f, 2.0f, 0.0f, 1.0f, 5.0f};
  } else if (drs_tmpl == 2 || drs_tmpl == 3) {
    for (std::size_t i = 0; i < fld.size(); ++i) {
      fld[i] =
          (i < 10) ? 270.0f : ((i < 24) ? 275.0f + (i - 10) * 3.0f : 320.0f);
    }
  } else {
    for (std::size_t i = 0; i < fld.size(); ++i) {
      fld[i] = static_cast<float>(273.0 + i * 1.5);
    }
  }
  if (ibmap == 0) {
    bmap[0] = 0;
  }

  std::array<g2int, 15> ipds = {include_wx ? CAT_MOIST : (include_wwa ? 19 : 0),
                                include_wx ? 192 : (include_wwa ? 217 : 0),
                                2,
                                0,
                                1,
                                0,
                                0,
                                1,
                                fore_time,
                                1,
                                0,
                                0,
                                255,
                                0,
                                0};
  std::vector<g2int> idrs(20, 0);
  idrs[3] = (drs_tmpl == 0) ? 16 : 0;
  if (drs_tmpl == 2 || drs_tmpl == 3) {
    idrs[5] = 1;
    idrs[6] = 0;
    if (drs_tmpl == 3) {
      idrs[16] = 1;
      idrs[17] = 1;
    }
  }
  EXPECT_GT(g2_addfield(buf.data(), 0, ipds.data(), nullptr, 0, drs_tmpl,
                        idrs.data(), fld.data(), nx * ny, ibmap, bmap.data()),
            0);

  if (two_subgrids) {
    ipds[8] = fore_time + 6;
    EXPECT_GT(g2_addfield(buf.data(), 0, ipds.data(), nullptr, 0, 0,
                          idrs.data(), fld.data(), nx * ny, 255, bmap.data()),
              0);
  }
  const g2int total_len = g2_gribend(buf.data());
  EXPECT_GT(total_len, 0);
  if (total_len <= 0) {
    return {};
  }
  return std::vector<std::uint8_t>(buf.begin(), buf.begin() + total_len);
}

int CallReadGrib2(VSILFILE* fp, sChar f_unit, bool alloc_data, int subg,
                  double maj, double min, sInt4* f_end, grib_MetaData* meta_out,
                  IS_dataType* is, std::vector<double>* data_out = nullptr,
                  std::string* err_out = nullptr) {
  double* data = nullptr;
  uInt4 data_len = 0;
  LatLon lwlf = {-100.0, -100.0};
  LatLon uprt = {-100.0, -100.0};
  const int rc =
      ReadGrib2Record(fp, f_unit, alloc_data ? &data : nullptr, &data_len,
                      meta_out, is, subg, maj, min, 4, 1, f_end, &lwlf, &uprt);
  if (data_out != nullptr && data != nullptr) {
    data_out->assign(data, data + data_len);
  }
  std::free(data);
  UniqueCString err(errSprintf(nullptr));
  if (err_out != nullptr) {
    *err_out = (err != nullptr) ? err.get() : "";
  }
  return rc;
}

TEST(Degrib2Test, InitFreeReadSect0AndFindGribMsg) {
  IS_dataType is = {};
  IS_Init(&is);
  constexpr std::array<sInt4, 8> kExpectedNs = {16, 21, 7, 96, 130, 49, 6, 8};
  for (int i = 0; i < 8; ++i) {
    EXPECT_EQ(kExpectedNs[i], is.ns[i]);
    EXPECT_NE(nullptr, is.is[i]);
  }
  IS_Free(&is);
  for (int i = 0; i < 8; ++i) {
    EXPECT_EQ(0, is.ns[i]);
    EXPECT_EQ(nullptr, is.is[i]);
  }
  EXPECT_EQ(nullptr, is.ipack);
  EXPECT_EQ(nullptr, is.iain);
  EXPECT_EQ(nullptr, is.ib);
  EXPECT_EQ(nullptr, is.idat);
  EXPECT_EQ(nullptr, is.rdat);

  IS_Init(&is);
  absl::Cleanup free_is = [&is]() { IS_Free(&is); };

  // Valid GRIB2 after leading WMO junk (limit = 100 and limit = -1), plus
  // second GRIB1 message found via FindGRIBMsg.
  const auto g2 = BuildValidG2ViaApi(false, 0);
  std::vector<std::uint8_t> two_with_wmo = {'H', 'E', 'A', 'D',
                                            'E', 'R', 13,  10};
  two_with_wmo.insert(two_with_wmo.end(), g2.begin(), g2.end());
  two_with_wmo.insert(two_with_wmo.end(), {'G', 'A', 'P'});
  const auto g1 = MakeMinimalGrib1();
  const std::size_t expected_g1_off = two_with_wmo.size();
  two_with_wmo.insert(two_with_wmo.end(), g1.begin(), g1.end());

  ScopedVsiFile file("/vsimem/degrib2_test/two.grb", two_with_wmo);
  ASSERT_TRUE(file.ok());

  char* buff = nullptr;
  uInt4 buff_len = 0;
  absl::Cleanup free_buff = [&buff]() { std::free(buff); };
  sInt4 sect0[SECT0LEN_WORD] = {};
  uInt4 grib_len = 0;
  int version = 0;

  VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
  ASSERT_NE(nullptr, fp);
  absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
  EXPECT_EQ(0,
            ReadSECT0(fp, &buff, &buff_len, 100, sect0, &grib_len, &version));
  UniqueCString s0_ok_err(errSprintf(nullptr));
  EXPECT_EQ(2, version);
  EXPECT_EQ(g2.size(), grib_len);
  EXPECT_EQ(8U, buff_len);
  ASSERT_NE(nullptr, buff);
  EXPECT_EQ(0, std::memcmp(buff, "HEADER\r\n", 8));

  // FindGRIBMsg jumping to msg=1, msg=2, and msg=5 (-2 beyond EOF).
  // FindGRIBMsg leaves `*offset` at the scan start before any inter-message
  // header ("HEADER\r\n" for msg 1, "GAP" for msg 2) for ReadSECT0 to scan.
  sInt4 offset = 0;
  int cur_msg = 0;
  VSIFSeekL(fp, 0, SEEK_SET);
  EXPECT_EQ(0, FindGRIBMsg(fp, 1, &offset, &cur_msg));
  EXPECT_EQ(1, cur_msg);
  EXPECT_EQ(0, offset);

  VSIFSeekL(fp, 0, SEEK_SET);
  cur_msg = 0;
  offset = 0;
  EXPECT_EQ(0, FindGRIBMsg(fp, 2, &offset, &cur_msg));
  EXPECT_EQ(2, cur_msg);
  EXPECT_EQ(static_cast<sInt4>(expected_g1_off - 3), offset);
  EXPECT_EQ(0, ReadSECT0(fp, &buff, &buff_len, -1, sect0, &grib_len, &version));
  UniqueCString s0_g1_err(errSprintf(nullptr));
  EXPECT_EQ(1, version);
  EXPECT_EQ(g1.size(), grib_len);

  VSIFSeekL(fp, 0, SEEK_SET);
  cur_msg = 0;
  offset = 0;
  EXPECT_EQ(-2, FindGRIBMsg(fp, 5, &offset, &cur_msg));
  UniqueCString find_err(errSprintf(nullptr));

  // ReadSECT0 error cases: -1 (not found within limit / -1 limit / edition 3
  // ignored by scanner), -2 (truncated sect0), -4 (GRIB2 high length non-zero),
  // -5 (GRIB1 gribLen < 52).
  auto check_bad_sect0 = [&](const std::string& name,
                             std::span<const std::uint8_t> bytes, sInt4 limit,
                             int expected) {
    ScopedVsiFile f("/vsimem/degrib2_test/" + name, bytes);
    if (!f.ok()) {
      ADD_FAILURE() << name;
      return;
    }
    VSILFILE* h = VSIFOpenL(f.c_str(), "rb");
    if (h == nullptr) {
      ADD_FAILURE() << name;
      return;
    }
    absl::Cleanup close_h = [h]() { EXPECT_EQ(0, VSIFCloseL(h)); };
    EXPECT_EQ(expected,
              ReadSECT0(h, &buff, &buff_len, limit, sect0, &grib_len, &version))
        << name;
    UniqueCString e(errSprintf(nullptr));
    EXPECT_NE(nullptr, e) << name;
  };
  const std::vector<std::uint8_t> non_grib(20, 'X');
  check_bad_sect0("no_grib_lim.bin", non_grib, 10, -1);
  check_bad_sect0("no_grib_inf.bin", non_grib, -1, -1);
  const std::array<std::uint8_t, 6> trunc_g1 = {'G', 'R', 'I', 'B', 0, 0};
  check_bad_sect0("trunc_g1.bin", trunc_g1, -1, -1);
  const std::array<std::uint8_t, 12> trunc_g2 = {'G', 'R', 'I', 'B', 0, 0,
                                                 0,   2,   0,   0,   0, 0};
  check_bad_sect0("trunc_g2.bin", trunc_g2, -1, -2);
  std::vector<std::uint8_t> ed3(64, 0);
  ed3[0] = 'G';
  ed3[1] = 'R';
  ed3[2] = 'I';
  ed3[3] = 'B';
  ed3[6] = 64;
  ed3[7] = 3;
  check_bad_sect0("ed3_ignored.bin", ed3, -1, -1);
  const std::array<std::uint8_t, 16> g2_hi = {'G', 'R', 'I', 'B', 0, 0, 0, 2,
                                              0,   0,   0,   1,   0, 0, 0, 40};
  check_bad_sect0("bad_g2_len_hi.bin", g2_hi, -1, -4);
  const std::array<std::uint8_t, 8> short_g1 = {'G', 'R', 'I', 'B',
                                                0,   0,   40,  1};
  check_bad_sect0("short_g1.bin", short_g1, -1, -5);

  // FindGRIBMsg on message index past truncated trailer returns -1.
  {
    auto bad_m = MakeMinimalGrib1();
    bad_m.insert(bad_m.end(), {'G', 'R', 'I', 'B', 0, 0, 0, 2, 0, 0});
    ScopedVsiFile f("/vsimem/degrib2_test/find_bad.bin", bad_m);
    ASSERT_TRUE(f.ok());
    VSILFILE* h = VSIFOpenL(f.c_str(), "rb");
    ASSERT_NE(nullptr, h);
    absl::Cleanup close_h = [h]() { EXPECT_EQ(0, VSIFCloseL(h)); };
    sInt4 off = 0;
    int cm = 0;
    EXPECT_EQ(-1, FindGRIBMsg(h, 3, &off, &cm));
    UniqueCString e(errSprintf(nullptr));
  }
}

TEST(Degrib2Test, ReadGrib2RecordMultiSubgridAndEarthOverrides) {
  // Multi-subgrid GRIB2: read subgNum=0 (sets f_endMsg=0), subgNum=1 (reuses
  // IS->ipack), and subgNum=2 (-3 not found).
  {
    ScopedVsiFile file("/vsimem/degrib2_test/multi.grib2",
                       BuildValidG2ViaApi(true, 0));
    ASSERT_TRUE(file.ok());
    IS_dataType is = {};
    IS_Init(&is);
    absl::Cleanup free_is = [&is]() { IS_Free(&is); };
    sInt4 f_end = 1;
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    ASSERT_NE(nullptr, fp);
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
    {
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      std::vector<double> data;
      EXPECT_EQ(0, CallReadGrib2(fp, 0, true, 0, 6371.229, 6356.0, &f_end,
                                 &meta, &is, &data));
      EXPECT_EQ(0, f_end);
      EXPECT_EQ(0, meta.gds.f_sphere);
      EXPECT_NEAR(6371.229, meta.gds.majEarth, 1e-6);
      EXPECT_NEAR(6356.0, meta.gds.minEarth, 1e-6);
      ASSERT_EQ(6U, data.size());
      for (std::size_t i = 0; i < data.size(); ++i) {
        EXPECT_NEAR(273.0 + i * 1.5, data[i], 0.01);
      }
    }
    {
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      std::vector<double> data;
      // f_unit=2 (metric, K -> C).
      EXPECT_EQ(0, CallReadGrib2(fp, 2, true, 1, 0.0, 0.0, &f_end, &meta, &is,
                                 &data));
      EXPECT_EQ(1, f_end);
      ASSERT_EQ(6U, data.size());
      EXPECT_NEAR(273.0 - 273.15, data[0], 0.02);
    }
    {
      f_end = 0;
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      EXPECT_EQ(-3,
                CallReadGrib2(fp, 1, true, 2, 0.0, 0.0, &f_end, &meta, &is));
    }
  }

  // Multi-subgrid GRIB2 repeating Section 2 and Section 3 before subgrid 1,
  // tested both sequentially (subgrid 0 then 1) and via direct jump to
  // subgNum=1 with majEarth-only sphere override.
  {
    std::vector<unsigned char> buf(16384, 0);
    sInt4 sec0[2] = {0, 2};
    sInt4 sec1[13] = {7, 0, 2, 1, 1, 2024, 3, 5, 12, 0, 0, 0, 1};
    ASSERT_GT(g2_create(buf.data(), sec0, sec1), 0);
    std::vector<unsigned char> raw_s2 = {2, 10, 20};
    std::array<g2int, 5> igds = {0, 6, 0, 0, 0};
    std::vector<g2int> igdstmpl(19, 0);
    igdstmpl[0] = 6;
    igdstmpl[7] = 3;
    igdstmpl[8] = 2;
    igdstmpl[18] = 64;
    std::array<g2int, 15> ipds = {0, 0, 2, 0, 1,   0, 0, 1,
                                  6, 1, 0, 0, 255, 0, 0};
    std::vector<g2int> idrs(5, 0);
    idrs[3] = 16;
    std::array<float, 6> fld = {270, 271, 272, 273, 274, 275};
    ASSERT_GT(g2_addlocal(buf.data(), raw_s2.data(), raw_s2.size()), 0);
    ASSERT_GT(g2_addgrid(buf.data(), igds.data(), igdstmpl.data(), nullptr, 0),
              0);
    ASSERT_GT(g2_addfield(buf.data(), 0, ipds.data(), nullptr, 0, 0,
                          idrs.data(), fld.data(), 6, 255, nullptr),
              0);
    ASSERT_GT(g2_addlocal(buf.data(), raw_s2.data(), raw_s2.size()), 0);
    ASSERT_GT(g2_addgrid(buf.data(), igds.data(), igdstmpl.data(), nullptr, 0),
              0);
    ipds[8] = 12;
    ASSERT_GT(g2_addfield(buf.data(), 0, ipds.data(), nullptr, 0, 0,
                          idrs.data(), fld.data(), 6, 255, nullptr),
              0);
    const g2int total_len = g2_gribend(buf.data());
    ASSERT_GT(total_len, 0);
    std::vector<std::uint8_t> m2(buf.begin(), buf.begin() + total_len);
    ScopedVsiFile file("/vsimem/degrib2_test/repeat_s2_s3.grib2", m2);
    ASSERT_TRUE(file.ok());

    // Sequential subgrid 0 -> 1.
    {
      VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
      ASSERT_NE(nullptr, fp);
      absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
      IS_dataType is = {};
      IS_Init(&is);
      absl::Cleanup free_is = [&is]() { IS_Free(&is); };
      sInt4 f_end = 1;
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      EXPECT_EQ(0, CallReadGrib2(fp, 0, true, 0, 0.0, 0.0, &f_end, &meta, &is));
      EXPECT_EQ(0, f_end);
      MetaFree(&meta);
      MetaInit(&meta);
      EXPECT_EQ(0, CallReadGrib2(fp, 0, true, 1, 0.0, 0.0, &f_end, &meta, &is));
      EXPECT_EQ(1, f_end);
    }

    // Direct jump to subgNum=1 with initial f_endMsg=1 + majEarth-only sphere.
    {
      VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
      ASSERT_NE(nullptr, fp);
      absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
      IS_dataType is = {};
      IS_Init(&is);
      absl::Cleanup free_is = [&is]() { IS_Free(&is); };
      sInt4 f_end = 1;
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      EXPECT_EQ(
          0, CallReadGrib2(fp, 1, true, 1, 6371.229, 0.0, &f_end, &meta, &is));
      EXPECT_EQ(1, f_end);
      EXPECT_EQ(1, meta.gds.f_sphere);
      EXPECT_NEAR(6371.229, meta.gds.majEarth, 1e-6);
      EXPECT_NEAR(6371.229, meta.gds.minEarth, 1e-6);
    }
  }
}

TEST(Degrib2Test, ComplexPackingBitmapsWxWwaAndGrib1) {
  // Complex secondary packing (GS5_CMPLXSEC), bitmap metadata-only & full
  // data read, and non-bitmap metadata-only.
  {
    ScopedVsiFile f_cmplx("/vsimem/degrib2_test/cmplx.grib2",
                          BuildValidG2ViaApi(false, 3, false, false, 6));
    ScopedVsiFile f_bmap("/vsimem/degrib2_test/bmap.grib2",
                         BuildValidG2ViaApi(false, 0, false, false, 6, 0));
    ScopedVsiFile f_nobmap("/vsimem/degrib2_test/nobmap.grib2",
                           BuildValidG2ViaApi(false, 0));
    ASSERT_TRUE(f_cmplx.ok());
    ASSERT_TRUE(f_bmap.ok());
    ASSERT_TRUE(f_nobmap.ok());

    auto open_rb = [](const char* p) { return VSIFOpenL(p, "rb"); };
    IS_dataType is = {};
    IS_Init(&is);
    absl::Cleanup free_is = [&is]() { IS_Free(&is); };
    sInt4 f_end = 1;
    {
      // Use a dedicated IS for the metadata-only call because ReadGrib2Record
      // sets IS->nd2x3 without allocating IS->iain when Grib_Data == nullptr.
      IS_dataType meta_is = {};
      IS_Init(&meta_is);
      absl::Cleanup free_meta_is = [&meta_is]() { IS_Free(&meta_is); };
      VSILFILE* fp = open_rb(f_bmap.c_str());
      ASSERT_NE(nullptr, fp);
      absl::Cleanup cfp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      EXPECT_EQ(
          0, CallReadGrib2(fp, 1, false, 0, 0.0, 0.0, &f_end, &meta, &meta_is));
      EXPECT_EQ(1, meta.gridAttrib.f_miss);
      EXPECT_DOUBLE_EQ(9999.0, meta.gridAttrib.missPri);
    }
    {
      VSILFILE* fp = open_rb(f_bmap.c_str());
      ASSERT_NE(nullptr, fp);
      absl::Cleanup cfp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      std::vector<double> data;
      EXPECT_EQ(0, CallReadGrib2(fp, 0, true, 0, 0.0, 0.0, &f_end, &meta, &is,
                                 &data));
      ASSERT_EQ(6U, data.size());
      EXPECT_DOUBLE_EQ(9999.0, data[0]);
      EXPECT_NEAR(274.5, data[1], 0.01);
    }
    {
      VSILFILE* fp = open_rb(f_cmplx.c_str());
      ASSERT_NE(nullptr, fp);
      absl::Cleanup cfp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      std::vector<double> data;
      EXPECT_EQ(0, CallReadGrib2(fp, 1, true, 0, 0.0, 0.0, &f_end, &meta, &is,
                                 &data));
      EXPECT_EQ(36U, data.size());
    }
    {
      VSILFILE* fp = open_rb(f_nobmap.c_str());
      ASSERT_NE(nullptr, fp);
      absl::Cleanup cfp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
      grib_MetaData meta = {};
      MetaInit(&meta);
      absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
      EXPECT_EQ(0,
                CallReadGrib2(fp, 0, false, 0, 0.0, 0.0, &f_end, &meta, &is));
      EXPECT_EQ(0, meta.gridAttrib.f_miss);
    }
  }

  // Wx & WWA grids with compact validIndex handling (valid, invalid -> 3,
  // out-of-bounds -> missPri).
  for (const bool is_wx : {true, false}) {
    ScopedVsiFile file(is_wx ? "/vsimem/degrib2_test/wx.grib2"
                             : "/vsimem/degrib2_test/wwa.grib2",
                       BuildValidG2ViaApi(false, 0, is_wx, !is_wx));
    ASSERT_TRUE(file.ok());
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    ASSERT_NE(nullptr, fp);
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
    IS_dataType is = {};
    IS_Init(&is);
    absl::Cleanup free_is = [&is]() { IS_Free(&is); };
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    sInt4 f_end = 1;
    std::vector<double> data;
    EXPECT_EQ(
        0, CallReadGrib2(fp, 0, true, 0, 0.0, 0.0, &f_end, &meta, &is, &data));
    ASSERT_EQ(6U, data.size());
    if (is_wx) {
      EXPECT_STREQ("Wx", meta.element);
      EXPECT_EQ(GS2_WXTYPE, meta.pds2.sect2.ptrType);
      EXPECT_EQ(3U, meta.pds2.sect2.wx.dataLen);
      ASSERT_NE(nullptr, meta.pds2.sect2.wx.f_valid);
      EXPECT_EQ(2, meta.pds2.sect2.wx.f_valid[0]);
      // Invalid entry "Sct:BadWx" is reset back from 3 to 0 by ReadGrib2Record.
      EXPECT_EQ(0, meta.pds2.sect2.wx.f_valid[2]);
      ASSERT_NE(nullptr, meta.pds2.sect2.wx.ugly);
      EXPECT_EQ(2, meta.pds2.sect2.wx.ugly[2].validIndex);
    } else {
      EXPECT_STREQ("WWA", meta.element);
      EXPECT_EQ(GS2_HAZARD, meta.pds2.sect2.ptrType);
      EXPECT_EQ(3U, meta.pds2.sect2.hazard.dataLen);
      ASSERT_NE(nullptr, meta.pds2.sect2.hazard.haz);
      EXPECT_EQ(1, meta.pds2.sect2.hazard.haz[1].validIndex);
    }
    EXPECT_DOUBLE_EQ(0.0, data[0]);
    EXPECT_DOUBLE_EQ(1.0, data[1]);
    EXPECT_DOUBLE_EQ(2.0, data[2]);
    // Without a missing value / bitmap, out-of-range code 5 stays raw in data.
    EXPECT_EQ(0, meta.gridAttrib.f_miss);
    EXPECT_DOUBLE_EQ(5.0, data[5]);
  }

  // GRIB1 delegation through ReadGrib2Record.
  {
    ScopedVsiFile file("/vsimem/degrib2_test/g1.grb", MakeMinimalGrib1());
    ASSERT_TRUE(file.ok());
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    ASSERT_NE(nullptr, fp);
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
    IS_dataType is = {};
    IS_Init(&is);
    absl::Cleanup free_is = [&is]() { IS_Free(&is); };
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    sInt4 f_end = 1;
    EXPECT_EQ(0, CallReadGrib2(fp, 0, true, 0, 0.0, 0.0, &f_end, &meta, &is));
    EXPECT_EQ(1, meta.GribVersion);
  }
}

TEST(Degrib2Test, ConstantFieldIpackRealloc) {
  // 30x30 constant-field GRIB2 (nd2x3=900 > nd5) exercises ipack realloc.
  std::vector<unsigned char> cbuf(8192, 0);
  sInt4 sec0[2] = {0, 2};
  sInt4 sec1[13] = {7, 0, 2, 1, 1, 2024, 3, 5, 12, 0, 0, 0, 1};
  ASSERT_GT(g2_create(cbuf.data(), sec0, sec1), 0);
  std::array<g2int, 5> igds = {0, 900, 0, 0, 0};
  std::vector<g2int> igdstmpl(19, 0);
  igdstmpl[0] = 6;
  igdstmpl[7] = 30;
  igdstmpl[8] = 30;
  igdstmpl[11] = 30000000;
  igdstmpl[12] = -100000000;
  igdstmpl[14] = 32000000;
  igdstmpl[15] = -98000000;
  igdstmpl[16] = 100000;
  igdstmpl[17] = 100000;
  igdstmpl[18] = 64;
  ASSERT_GT(g2_addgrid(cbuf.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            0);
  std::vector<g2int> ipds0(15, 0);
  std::vector<g2int> idrs0(5, 0);
  idrs0[3] = 0;  // constant field
  std::vector<float> fld900(900, 1.0f);
  ASSERT_GT(g2_addfield(cbuf.data(), 0, ipds0.data(), nullptr, 0, 0,
                        idrs0.data(), fld900.data(), 900, 255, nullptr),
            0);
  const g2int clen = g2_gribend(cbuf.data());
  ASSERT_GT(clen, 0);
  const std::vector<std::uint8_t> cmsg(cbuf.begin(), cbuf.begin() + clen);

  ScopedVsiFile file("/vsimem/degrib2_test/const_30x30.grib2", cmsg);
  ASSERT_TRUE(file.ok());
  VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
  ASSERT_NE(nullptr, fp);
  absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
  IS_dataType is = {};
  IS_Init(&is);
  absl::Cleanup free_is = [&is]() { IS_Free(&is); };
  grib_MetaData meta = {};
  MetaInit(&meta);
  absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
  sInt4 f_end = 1;
  std::vector<double> data;
  ASSERT_EQ(0,
            CallReadGrib2(fp, 0, true, 0, 0.0, 0.0, &f_end, &meta, &is, &data));
  EXPECT_EQ(1, f_end);
  EXPECT_EQ(30U, meta.gds.Nx);
  EXPECT_EQ(30U, meta.gds.Ny);
  EXPECT_GE(is.ipackLen, 900);
  EXPECT_EQ(900, is.nd5);
  ASSERT_EQ(900U, data.size());
  EXPECT_THAT(data, Each(DoubleEq(1.0)));
}

TEST(Degrib2Test, CorruptSectionsAndOverflowErrors) {
  const auto valid = BuildValidG2ViaApi(false, 0);

  auto run_bad = [&](const std::string& name, std::span<const std::uint8_t> msg,
                     std::string* err_out = nullptr) -> int {
    ScopedVsiFile file("/vsimem/degrib2_test/" + name, msg);
    EXPECT_TRUE(file.ok());
    if (!file.ok()) {
      return -99;
    }
    VSILFILE* fp = VSIFOpenL(file.c_str(), "rb");
    EXPECT_NE(nullptr, fp);
    if (fp == nullptr) {
      return -99;
    }
    absl::Cleanup close_fp = [fp]() { EXPECT_EQ(0, VSIFCloseL(fp)); };
    IS_dataType is = {};
    IS_Init(&is);
    absl::Cleanup free_is = [&is]() { IS_Free(&is); };
    grib_MetaData meta = {};
    MetaInit(&meta);
    absl::Cleanup fm = [&meta]() { MetaFree(&meta); };
    sInt4 f_end = 1;
    return CallReadGrib2(fp, 0, true, 0, 0.0, 0.0, &f_end, &meta, &is, nullptr,
                         err_out);
  };

  // Truncated / mislabeled / overflow Sect 1 & Sect 3..7. PatchGrib2Length
  // ensures ReadSECT0 accepts the shortened message so FindSectLen runs.
  {
    auto m = valid;
    m.resize(18);
    PatchGrib2Length(m);
    std::string err;
    EXPECT_EQ(-2, run_bad("trunc_s1_hdr.grib2", m, &err));
    EXPECT_THAT(err, HasSubstr("Section 1"));
  }
  {
    auto m = valid;
    m[19] = 3;  // Section 1 length = 3 (< 5 -> next section mislabeled)
    EXPECT_EQ(-2, run_bad("tiny_s1.grib2", m));
  }
  {
    auto m = valid;
    m[20] = 9;  // mislabeled Sect 1
    EXPECT_EQ(-2, run_bad("mis_s1.grib2", m));
  }
  {
    auto m = valid;
    m[16] = 0x10;  // Sect 1 overflow past gribLen
    EXPECT_EQ(-2, run_bad("ovf_s1.grib2", m));
  }
  {
    auto m = valid;
    const std::size_t s3 = FindGrib2Section(m, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    m.resize(s3 + 3);
    PatchGrib2Length(m);
    EXPECT_EQ(-2, run_bad("trunc_s3.grib2", m));
  }
  {
    auto m = valid;
    const std::size_t s3 = FindGrib2Section(m, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    m[s3 + 4] = 9;  // mislabeled Sect 3
    EXPECT_EQ(-2, run_bad("mis_s3.grib2", m));
  }
  {
    auto m = valid;
    const std::size_t s3 = FindGrib2Section(m, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    m[s3] = 0x80;  // Sect 3 negative length
    EXPECT_EQ(-2, run_bad("ovf_s3.grib2", m));
  }
  {
    auto m = valid;
    const std::size_t s7 = FindGrib2Section(m, 7);
    ASSERT_NE(kGrib2SectionNotFound, s7);
    m.resize(s7 + 5);  // missing '7777' and truncated Sect 7
    PatchGrib2Length(m);
    EXPECT_EQ(-2, run_bad("trunc_s7.grib2", m));
  }
  {
    auto m = valid;
    const std::size_t s5 = FindGrib2Section(m, 5);
    ASSERT_NE(kGrib2SectionNotFound, s5);
    m[s5 + 10] = 99;  // invalid DRS -> unpk -3
    EXPECT_EQ(-3, run_bad("bad_drs.grib2", m));
  }
  {
    auto m = valid;
    const std::size_t s3 = FindGrib2Section(m, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    m[s3 + 33] = 0;  // Nx == 0 -> -3
    EXPECT_EQ(-3, run_bad("zero_nx.grib2", m));
  }
  {
    // Huge fore_time overflowing INT_MAX deltTime hits ReadGrib2Record's -4
    // range guard (`deltTime over range`).
    const auto m = BuildValidG2ViaApi(false, 0, false, false, 1000000000);
    EXPECT_EQ(-4, run_bad("delt_ovf.grib2", m));
  }
  {
    // Assembled GRIB2 with truncated Sect 5 -> unpk_g2ncep returns -3.
    const auto s1 = MakeGrib2Sect1({.sig_ref_time = 1});
    const auto s3 = MakeGdsLatLonSect3();
    const auto s4 = MakeGrib2Section(4, std::vector<std::uint8_t>(30, 0));
    const auto s5 = MakeGrib2Section(5, std::vector<std::uint8_t>(16, 0));
    const auto s6 = MakeGrib2Section(6, {255});
    const auto s7 = MakeGrib2Section(7, {0, 0});
    const auto bad_m = AssembleGrib2(0, {s1, s3, s4, s5, s6, s7});
    EXPECT_EQ(-3, run_bad("raw_sect4.grib2", bad_m));
  }
  // MetaParse failure (-4) via MDL Sect 2 Wx with a float group (rdat[0] != 0
  // -> ParseSect2_Wx returns -2 -> ReadGrib2Record returns -4).
  {
    std::vector<std::uint8_t> s2_bad_wx;
    s2_bad_wx.push_back(1);     // MDL signature
    AppendU16BE(s2_bad_wx, 1);  // numGroups = 1
    AppendU32BE(s2_bad_wx, 1);  // 1 value
    AppendF32BE(s2_bad_wx, 0.0f);
    AppendU16BE(s2_bad_wx, 0);
    s2_bad_wx.push_back(8);  // 8 bits
    s2_bad_wx.push_back(0);  // dataType = 0 (float group -> rdat[0] == 1)
    s2_bad_wx.push_back(1);
    const auto s1 = MakeGrib2Sect1({.center = 8, .sig_ref_time = 1});
    const auto s2 = MakeGrib2Section(2, s2_bad_wx);
    const auto s3 = MakeGdsLatLonSect3(3, 2);
    std::vector<std::uint8_t> s4_body(29, 0);
    s4_body[4] = CAT_MOIST;
    s4_body[5] = 192;
    const auto s4 = MakeGrib2Section(4, s4_body);
    std::vector<std::uint8_t> s5_body(16, 0);
    s5_body[3] = 6;  // 6 grid points, bitsPerVal = 0 (const)
    const auto s5 = MakeGrib2Section(5, s5_body);
    const auto s6 = MakeGrib2Section(6, {255});
    const auto s7 = MakeGrib2Section(7, {0});
    const auto m_bad_wx = AssembleGrib2(0, {s1, s2, s3, s4, s5, s6, s7});
    EXPECT_EQ(-4, run_bad("bad_wx_s2.grib2", m_bad_wx));
  }

  for (const std::uint8_t sect : {4, 5, 6}) {
    auto m_mis = valid;
    const std::size_t off = FindGrib2Section(m_mis, sect);
    ASSERT_NE(kGrib2SectionNotFound, off);
    m_mis[off + 4] = 9;
    EXPECT_EQ(-2, run_bad("mis_s" + std::to_string(sect) + ".grib2", m_mis));

    auto m_ovf = valid;
    m_ovf[off] = 0x80;  // sectLen < 0
    EXPECT_EQ(-2, run_bad("ovf_s" + std::to_string(sect) + ".grib2", m_ovf));

    auto m_short = valid;
    m_short[off + 3] = 2;  // secLen < 5
    EXPECT_EQ(-2, run_bad("tiny_s" + std::to_string(sect) + ".grib2", m_short));

    auto m_eof = valid;
    m_eof.resize(off + 3);
    PatchGrib2Length(m_eof);
    EXPECT_EQ(-2, run_bad("eof_s" + std::to_string(sect) + ".grib2", m_eof));
  }

  // Section 2 present + overflow / truncated Sect 3, tiny Sect 1, trailer
  // errors, large Sect 2, and nd2x3 / gribLen guards.
  {
    const auto s1 = MakeGrib2Sect1({.sig_ref_time = 1});
    const auto s2 = MakeGrib2Section(2, {1, 2});
    const auto s3 = MakeGdsLatLonSect3();
    const auto m_s2 = AssembleGrib2(0, {s1, s2, s3});
    const std::size_t s2_off = FindGrib2Section(m_s2, 2);
    const std::size_t s3_off = FindGrib2Section(m_s2, 3);
    ASSERT_NE(kGrib2SectionNotFound, s2_off);
    ASSERT_NE(kGrib2SectionNotFound, s3_off);

    auto m_s2_ovf = m_s2;
    m_s2_ovf[s2_off] = 0x80;
    EXPECT_EQ(-2, run_bad("ovf_s2.grib2", m_s2_ovf));

    auto m_s2_t3 = m_s2;
    m_s2_t3.resize(s3_off + 6);
    PatchGrib2Length(m_s2_t3);
    EXPECT_EQ(-2, run_bad("trunc_s2_s3.grib2", m_s2_t3));

    auto m_tiny_s1 = valid;
    m_tiny_s1.resize(19);
    PatchGrib2Length(m_tiny_s1);
    EXPECT_EQ(-2, run_bad("tiny_s1.grib2", m_tiny_s1));

    auto m_trunc_end = valid;
    m_trunc_end.resize(m_trunc_end.size() - 2);
    PatchGrib2Length(m_trunc_end);
    EXPECT_EQ(-2, run_bad("trunc_7777.grib2", m_trunc_end));

    auto m_bad_end_exact = valid;
    m_bad_end_exact[m_bad_end_exact.size() - 4] = 'X';
    EXPECT_EQ(-2, run_bad("bad_7777_exact.grib2", m_bad_end_exact));

    auto m_bad_end_extra = m_bad_end_exact;
    m_bad_end_extra.push_back(9);  // invalid repeating sectNum == 9
    PatchGrib2Length(m_bad_end_extra);
    EXPECT_EQ(-2, run_bad("bad_7777_extra.grib2", m_bad_end_extra));

    // Large Section 2 (>32B) triggering 32*local_ns[2] > SECT2_INIT_SIZE.
    {
      const auto ls2 = MakeGrib2Section(2, std::vector<std::uint8_t>(200, 0));
      const auto ls4 = MakeGrib2Section(4, std::vector<std::uint8_t>(29, 0));
      const auto ls5 = MakeGrib2Section(5, std::vector<std::uint8_t>(16, 0));
      const auto ls6 = MakeGrib2Section(6, {255});
      const auto ls7 = MakeGrib2Section(7, {0});
      const auto m_big_s2 = AssembleGrib2(0, {s1, ls2, s3, ls4, ls5, ls6, ls7});
      EXPECT_EQ(-3, run_bad("big_s2.grib2", m_big_s2));
    }

    // nd2x3 > INT_MAX/4 and nd2x3 > 100M (short file) guards.
    {
      auto m_huge_i = valid;
      const std::size_t off3 = FindGrib2Section(m_huge_i, 3);
      ASSERT_NE(kGrib2SectionNotFound, off3);
      m_huge_i[off3 + 6] = 0x40;  // 0x40000000 > INT_MAX / 4
      EXPECT_EQ(-2, run_bad("nd2x3_ovf.grib2", m_huge_i));

      auto m_huge_s = valid;
      m_huge_s[off3 + 6] = 0x09;  // ~150M > 100M, > fileSize * 1000
      EXPECT_EQ(-2, run_bad("nd2x3_short.grib2", m_huge_s));
    }

    // gribLen > 100MB guard, MetaParse invalid month, non-GRIB & bad-GRIB1
    // through ReadGrib2Record.
    {
      auto m_huge_len = valid;
      m_huge_len[12] = 0x09;  // ~150MB declared in Sect 0 on small file
      EXPECT_EQ(-1, run_bad("huge_len.grib2", m_huge_len));

      std::vector<unsigned char> bm_buf(4096, 0);
      sInt4 s0_bm[2] = {0, 2};
      sInt4 s1_bm[13] = {7, 0, 2, 1, 1, 2024, 13, 0, 12, 0, 0, 0, 1};
      ASSERT_GT(g2_create(bm_buf.data(), s0_bm, s1_bm), 0);
      std::array<g2int, 5> igds_bm = {0, 4, 0, 0, 0};
      std::vector<g2int> tmpl_bm(19, 0);
      tmpl_bm[0] = 6;
      tmpl_bm[7] = 2;
      tmpl_bm[8] = 2;
      tmpl_bm[18] = 64;
      ASSERT_GT(
          g2_addgrid(bm_buf.data(), igds_bm.data(), tmpl_bm.data(), nullptr, 0),
          0);
      std::vector<g2int> pds_bm(15, 0);
      std::vector<g2int> drs_bm(5, 0);
      drs_bm[3] = 8;
      std::array<float, 4> fld_bm = {1, 2, 3, 4};
      ASSERT_GT(g2_addfield(bm_buf.data(), 0, pds_bm.data(), nullptr, 0, 0,
                            drs_bm.data(), fld_bm.data(), 4, 255, nullptr),
                0);
      const g2int bmlen = g2_gribend(bm_buf.data());
      ASSERT_GT(bmlen, 0);
      const std::vector<std::uint8_t> m_bad_mon(bm_buf.begin(),
                                                bm_buf.begin() + bmlen);
      // MetaParse logs ParseSect1 failures but comments out `return ierr;`,
      // so ReadGrib2Record still returns 0.
      EXPECT_EQ(0, run_bad("bad_mon.grib2", m_bad_mon));

      EXPECT_EQ(-1, run_bad("nongrib.bin", std::vector<std::uint8_t>(32, 'Z')));

      std::vector<std::uint8_t> bad_g1(64, 0);
      bad_g1[0] = 'G';
      bad_g1[1] = 'R';
      bad_g1[2] = 'I';
      bad_g1[3] = 'B';
      bad_g1[6] = 64;
      bad_g1[7] = 1;  // edition 1 with invalid zero PDS/BDS
      EXPECT_EQ(-1, run_bad("bad_g1.grb", bad_g1));
    }
  }
}

// Note: ReadGrib2RecordFast in degrib2.cpp is compiled out under #if 0 for
// GDAL builds.
// TODO(b/335317901): Exercise remaining 21 uncovered lines in degrib2.cpp
// (e.g. non-scan-64 subgrid conversion and additional ReadSECT0 edge cases).

}  // namespace
}  // namespace autotest2
