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
// Tests degrib grib2api.c and grib2api.h.
// Note: unpk_grib2 and C_pkGrib2 are compiled out under #ifdef
// unused_by_GDAL, and pk_g2ncep is compiled out under #ifdef PKNCEP.
// Note: Under //third_party/gdal/BUILD, USE_AEC and USE_PNG are defined
// (g2_unpack7 calls GDAL's jpcunpack unconditionally; g2_addfield does not
// support encoding DRT 5.42).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/degrib/grib2api.c
//   https://www.weather.gov/mdl/degrib_home
//   https://gdal.org/drivers/raster/grib.html

#include "third_party/gdal/frmts/grib/degrib/degrib/grib2api.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>  // NOLINT
#include <string>
#include <vector>

#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/degrib/degrib_test_util.h"
#include "third_party/gdal/frmts/grib/degrib/degrib/type.h"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}

namespace autotest2 {
namespace {

struct UnpackBuffers {
  static constexpr sInt4 kNd2x3 = 64;
  static constexpr sInt4 kNs0 = 16;
  static constexpr sInt4 kNs1 = 21;
  static constexpr sInt4 kNs2 = 128;
  static constexpr sInt4 kNs3 = 256;
  static constexpr sInt4 kNs4 = 128;
  static constexpr sInt4 kNs5 = 64;
  static constexpr sInt4 kNs6 = 16;
  static constexpr sInt4 kNs7 = 16;
  static constexpr sInt4 kNdJer = 15;
  static constexpr float kInitMissp = -7777.0f;
  static constexpr float kInitMisss = -8888.0f;

  std::array<float, kNd2x3> ain = {};
  std::array<sInt4, kNd2x3> iain = {};
  std::vector<sInt4> idat = std::vector<sInt4>(64, 0);
  std::vector<float> rdat = std::vector<float>(64, 0.0f);
  std::array<sInt4, kNs0> is0 = {};
  std::array<sInt4, kNs1> is1 = {};
  std::array<sInt4, kNs2> is2 = {};
  std::array<sInt4, kNs3> is3 = {};
  std::array<sInt4, kNs4> is4 = {};
  std::array<sInt4, kNs5> is5 = {};
  std::array<sInt4, kNs6> is6 = {};
  std::array<sInt4, kNs7> is7 = {};
  std::array<sInt4, kNd2x3> ib = {};
  std::array<sInt4, 2 * kNdJer> jer = {};

  sInt4 kfildo = 6;
  sInt4 nd2x3 = kNd2x3;
  sInt4 nidat = 64;
  sInt4 nrdat = 64;
  sInt4 ns0 = kNs0;
  sInt4 ns1 = kNs1;
  sInt4 ns2 = kNs2;
  sInt4 ns3 = kNs3;
  sInt4 ns4 = kNs4;
  sInt4 ns5 = kNs5;
  sInt4 ns6 = kNs6;
  sInt4 ns7 = kNs7;
  sInt4 ibitmap = 0;
  float xmissp = kInitMissp;
  float xmisss = kInitMisss;
  sInt4 inew = 1;
  sInt4 iclean = 1;
  sInt4 l3264b = 32;
  sInt4 iendpk = 0;
  sInt4 ndjer = kNdJer;
  sInt4 kjer = 0;

  void CallUnpack(std::vector<unsigned char>& msg, bool pass_float = true,
                  bool pass_int = true) {
    // Ensure ND5 buffer size matches 4-byte padded word count.
    while (msg.size() % 4 != 0) {
      msg.push_back(0);
    }
    sInt4 nd5 = static_cast<sInt4>(msg.size() / 4);
    unpk_g2ncep(&kfildo, pass_float ? ain.data() : nullptr,
                pass_int ? iain.data() : nullptr, &nd2x3, idat.data(), &nidat,
                rdat.data(), &nrdat, is0.data(), &ns0, is1.data(), &ns1,
                is2.data(), &ns2, is3.data(), &ns3, is4.data(), &ns4,
                is5.data(), &ns5, is6.data(), &ns6, is7.data(), &ns7, ib.data(),
                &ibitmap, msg.data(), &nd5, &xmissp, &xmisss, &inew, &iclean,
                &l3264b, &iendpk, jer.data(), &ndjer, &kjer);
  }
};

bool HasFatalError(const UnpackBuffers& u) {
  for (sInt4 i = 0; i < u.kjer; ++i) {
    if (u.jer[u.ndjer + i] == 2) {
      return true;
    }
  }
  return false;
}

// Sets Section 5 octet 21 (offset 20, original field type) to 1 (integer) so
// unpk_g2ncep invokes TransferInt. g2clib encoders (simpack/compack/misspack)
// unconditionally overwrite idrstmpl[4] to 0 when packing.
void SetSect5FieldTypeInt(std::vector<unsigned char>& msg) {
  const std::size_t off = FindGrib2Section(msg, 5);
  ASSERT_NE(kGrib2SectionNotFound, off);
  ASSERT_LT(off + 20, msg.size());
  msg[off + 20] = 1;
}

// Encodes a single-block uncompressed 8-bit CCSDS/AEC stream (3-bit all-1s
// uncompressed ID for nbits <= 8, N 8-bit samples with N <= block_size, and
// 5 trailing zero pad bits).
template <std::size_t N>
consteval std::array<std::uint8_t, N + 1> MakeUncompressedCcsds8BitBlock(
    const std::array<std::uint8_t, N>& samples) {
  static_assert(N > 0);
  std::array<std::uint8_t, N + 1> out{};
  unsigned int acc = 0b111u;
  std::size_t idx = 0;
  for (std::uint8_t s : samples) {
    acc = (acc << 8) | s;
    out[idx++] = static_cast<std::uint8_t>((acc >> 3) & 0xffu);
  }
  out[idx] = static_cast<std::uint8_t>((acc << 5) & 0xffu);
  return out;
}

std::vector<unsigned char> BuildG2Msg(uShort2 grid_tmpl = 0,
                                      uChar scan_flag = 64, sInt4 nx = 3,
                                      sInt4 ny = 2, uShort2 drs_tmpl = 0,
                                      sInt4 ibmap = 255,
                                      std::span<const unsigned char> sect2 = {},
                                      bool two_subgrids = false,
                                      uChar f_miss = 0, sInt4 fore_time = 6) {
  std::vector<unsigned char> buf(8192, 0);
  sInt4 sec0[2] = {0, 2};
  sInt4 sec1[13] = {7, 0, 2, 1, 1, 2024, 3, 5, 12, 0, 0, 0, 1};
  EXPECT_GT(g2_create(buf.data(), sec0, sec1), 0);

  if (!sect2.empty()) {
    EXPECT_GT(g2_addlocal(buf.data(), const_cast<unsigned char*>(sect2.data()),
                          static_cast<g2int>(sect2.size())),
              0);
  }

  std::array<g2int, 5> igds = {0, nx * ny, 0, 0, grid_tmpl};
  std::vector<g2int> igdstmpl(30, 0);
  igdstmpl[0] = 6;
  igdstmpl[7] = nx;
  igdstmpl[8] = ny;
  if (grid_tmpl == 0) {
    igdstmpl[18] = scan_flag;
  } else if (grid_tmpl == 10) {
    igdstmpl[15] = scan_flag;
  } else if (grid_tmpl == 20 || grid_tmpl == 30 || grid_tmpl == 31) {
    igdstmpl[17] = scan_flag;
  } else if (grid_tmpl == 90) {
    igdstmpl[16] = scan_flag;
  } else if (grid_tmpl == 110) {
    igdstmpl[15] = scan_flag;
  }
  EXPECT_GT(g2_addgrid(buf.data(), igds.data(), igdstmpl.data(), nullptr, 0),
            0);

  std::vector<float> fld(static_cast<std::size_t>(nx * ny));
  std::vector<g2int> bmap(static_cast<std::size_t>(nx * ny), 1);
  for (std::size_t i = 0; i < fld.size(); ++i) {
    if (drs_tmpl == 2 || drs_tmpl == 3) {
      // Distinct group lengths avoid pack_gp/reduce ier=714 (*kbit < 2).
      if (i < 10) {
        fld[i] = 270.0f;
      } else if (i < 24) {
        fld[i] = 275.0f + static_cast<float>((i - 10) * 3);
      } else {
        fld[i] = 320.0f;
      }
    } else {
      fld[i] = static_cast<float>(273.0 + i * 2.0);
    }
  }
  if ((drs_tmpl == 2 || drs_tmpl == 3) && f_miss >= 1 && fld.size() >= 14) {
    fld[10] = 9999.0f;
    if (f_miss == 2) {
      fld[11] = 9998.0f;
    }
  }
  if (ibmap == 0 && !bmap.empty()) {
    bmap[0] = 0;
    fld[0] = 9999.0f;
  }

  std::array<g2int, 15> ipds = {0,         0, 2, 0, 1,   0, 0, 1,
                                fore_time, 1, 0, 0, 255, 0, 0};
  std::vector<g2int> idrs(20, 0);
  idrs[3] = (drs_tmpl == 0) ? 16 : 0;
  idrs[4] = 0;
  if (drs_tmpl == 2 || drs_tmpl == 3) {
    idrs[5] = 1;  // general group splitting
    idrs[6] = f_miss;
    idrs[7] = std::bit_cast<g2int>(9999.0f);
    idrs[8] = std::bit_cast<g2int>(9998.0f);
    if (drs_tmpl == 3) {
      idrs[16] = 1;
      idrs[17] = 1;
    }
  }
  EXPECT_GT(g2_addfield(buf.data(), 0, ipds.data(), nullptr, 0, drs_tmpl,
                        idrs.data(), fld.data(), nx * ny, ibmap, bmap.data()),
            0);

  if (two_subgrids) {
    EXPECT_GT(
        g2_addfield(buf.data(), 0, ipds.data(), nullptr, 0, 0, idrs.data(),
                    fld.data(), nx * ny, ibmap == 0 ? 254 : 255, bmap.data()),
        0);
  }

  const g2int total_len = g2_gribend(buf.data());
  EXPECT_GT(total_len, 0);
  if (total_len <= 0) {
    return {};
  }
  buf.resize(static_cast<std::size_t>(total_len));
  return buf;
}

TEST(Grib2ApiTest, FloatAndIntSimpleScanBitmapAndMultiSubgrid) {
  // Scan == 64 and Scan == 0 (-y), float, bitmap + no bitmap, iclean 0/1.
  for (const uChar scan : {static_cast<uChar>(64), static_cast<uChar>(0)}) {
    for (const sInt4 ibmap : {255, 0}) {
      for (const sInt4 iclean : {0, 1}) {
        auto msg = BuildG2Msg(0, scan, 3, 2, 0, ibmap);
        UnpackBuffers u;
        u.iclean = iclean;
        u.CallUnpack(msg);
        EXPECT_FALSE(HasFatalError(u));
        EXPECT_EQ(8, u.kjer);
        EXPECT_EQ(ibmap == 0 ? 1 : 0, u.ibitmap);
        EXPECT_EQ(1, u.iendpk);
        EXPECT_EQ(64, u.is3[71] & 0xf0);
        if (ibmap == 255) {
          if (scan == 64) {
            EXPECT_NEAR(273.0f, u.ain[0], 0.01f);
            EXPECT_NEAR(283.0f, u.ain[5], 0.01f);
          } else {
            // scan == 0 swaps bottom and top 3-element rows to normalized +y.
            EXPECT_NEAR(279.0f, u.ain[0], 0.01f);
            EXPECT_NEAR(277.0f, u.ain[5], 0.01f);
          }
        } else if (scan == 64) {
          EXPECT_EQ(0, u.ib[0]);
          EXPECT_EQ(1, u.ib[1]);
          if (iclean == 1) {
            EXPECT_FLOAT_EQ(UnpackBuffers::kInitMissp, u.ain[0]);
          } else {
            EXPECT_FLOAT_EQ(0.0f, u.ain[0]);
          }
        }
      }
    }
  }

  // Multiple subgrids in one message: inew = 1 then inew = 0, plus error
  // requesting past numfields.
  {
    auto msg = BuildG2Msg(0, 64, 3, 2, 0, 0, {}, true);
    UnpackBuffers u;
    u.inew = 1;
    u.CallUnpack(msg);
    EXPECT_FALSE(HasFatalError(u));
    EXPECT_EQ(8, u.kjer);
    EXPECT_EQ(0, u.iendpk);
    EXPECT_EQ(1, u.ibitmap);

    u.inew = 0;
    u.CallUnpack(msg);
    EXPECT_FALSE(HasFatalError(u));
    EXPECT_EQ(8, u.kjer);
    EXPECT_EQ(1, u.iendpk);
    EXPECT_EQ(1, u.ibitmap);  // ibmap 254 (reuse previous bitmap)

    // Requesting a 3rd field fails cleanly with jer[0 + ndjer] == 2.
    u.inew = 0;
    u.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(u));
    EXPECT_EQ(1, u.kjer);
  }
}

TEST(Grib2ApiTest, ProjectionsDrsTemplatesAndTransferIntPaths) {
  // Exercise GDS template index switch (10, 12, 20, 30, 31, 90, 110, 50) &
  // metadata-only (ain == nullptr && iain == nullptr).
  for (const uShort2 gtmpl : {10, 12, 20, 30, 31, 90, 110, 50}) {
    auto msg = BuildG2Msg(gtmpl, 0, 3, 2);
    UnpackBuffers u;
    u.CallUnpack(msg, false, false);
    EXPECT_FALSE(HasFatalError(u)) << "gtmpl=" << gtmpl;
    EXPECT_EQ(8, u.kjer);
  }

  // DRS template 5.2 (float w/ missing) and 5.3 (spatial diff).
  {
    auto msg2f = BuildG2Msg(0, 64, 6, 6, 2, 255, {}, false, 2);
    UnpackBuffers u;
    u.CallUnpack(msg2f);
    EXPECT_FALSE(HasFatalError(u));
    EXPECT_EQ(8, u.kjer);
    EXPECT_EQ(2, u.is5[9]);
    EXPECT_FLOAT_EQ(9999.0f, u.xmissp);
    EXPECT_FLOAT_EQ(9998.0f, u.xmisss);

    // DRS 5.3 with patched is5[20] = 1 converts missing values via i5.
    auto msg3 = BuildG2Msg(0, 64, 6, 6, 3, 255, {}, false, 0);
    ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(msg3));
    UnpackBuffers u3;
    u3.CallUnpack(msg3);
    EXPECT_FALSE(HasFatalError(u3));
    EXPECT_EQ(8, u3.kjer);
    EXPECT_EQ(3, u3.is5[9]);
    EXPECT_EQ(1, u3.is5[20]);
    EXPECT_FLOAT_EQ(0.0f, u3.xmissp);
  }

  // Patch Section 5 field_type byte (offset 20) to 1 to exercise TransferInt
  // across scan = 64/0, ibmap = 255/0, iclean = 0/1, and Spectral (50).
  for (const uChar scan : {static_cast<uChar>(64), static_cast<uChar>(0)}) {
    for (const int ibmap : {255, 0}) {
      for (const int iclean : {0, 1}) {
        auto msg = BuildG2Msg(0, scan, 3, 2, 0, ibmap);
        ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(msg));
        UnpackBuffers u;
        u.iclean = iclean;
        u.CallUnpack(msg);
        EXPECT_FALSE(HasFatalError(u));
        EXPECT_EQ(8, u.kjer);
        EXPECT_EQ(1, u.is5[20]);
        if (ibmap == 255 && scan == 64) {
          EXPECT_EQ(273, u.iain[0]);
          EXPECT_EQ(283, u.iain[5]);
        }
      }
    }
  }
  for (const uChar scan : {static_cast<uChar>(32), static_cast<uChar>(128),
                           static_cast<uChar>(192), static_cast<uChar>(16)}) {
    auto msg_f = BuildG2Msg(0, scan, 3, 2, 0, 0);
    UnpackBuffers u_f;
    u_f.CallUnpack(msg_f);
    EXPECT_FALSE(HasFatalError(u_f));
    EXPECT_EQ(8, u_f.kjer);

    auto msg_i = BuildG2Msg(0, scan, 3, 2, 0, 0);
    ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(msg_i));
    UnpackBuffers u_i;
    u_i.CallUnpack(msg_i);
    EXPECT_FALSE(HasFatalError(u_i));
    EXPECT_EQ(8, u_i.kjer);
    EXPECT_EQ(1, u_i.is5[20]);
  }
  {
    auto msg_spec = BuildG2Msg(50, 0, 3, 2);
    UnpackBuffers u;
    u.CallUnpack(msg_spec);
    EXPECT_FALSE(HasFatalError(u));
    EXPECT_EQ(8, u.kjer);

    ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(msg_spec));
    UnpackBuffers ui;
    ui.CallUnpack(msg_spec);
    EXPECT_FALSE(HasFatalError(ui));
    EXPECT_EQ(8, ui.kjer);
    EXPECT_EQ(1, ui.is5[20]);
  }

  // NCEP 2s-complement negative forecast time fix (< -0x3fffffff) in is4[18].
  {
    auto msg = BuildG2Msg(0, 64, 3, 2, 0, 255, {}, false, 0, 6);
    const std::size_t off = FindGrib2Section(msg, 4);
    ASSERT_NE(kGrib2SectionNotFound, off);
    msg[off + 18] = 0xC0;
    msg[off + 19] = 0x00;
    msg[off + 20] = 0x00;
    msg[off + 21] = 0x05;
    UnpackBuffers u;
    u.CallUnpack(msg);
    EXPECT_FALSE(HasFatalError(u));
    EXPECT_EQ(8, u.kjer);
    EXPECT_EQ(-0x3FFFFFFB, u.is4[18]);
  }
}

TEST(Grib2ApiTest, Section2LocalUseUnpackAndErrors) {
  // 1. Raw (non-MDL) Section 2 where octet 6 != 1.
  {
    const std::array<unsigned char, 4> raw_s2 = {0x02, 0x11, 0x22, 0x33};
    auto msg = BuildG2Msg(0, 64, 2, 2, 0, 255, raw_s2);
    UnpackBuffers u;
    u.CallUnpack(msg);
    EXPECT_FALSE(HasFatalError(u));
    EXPECT_EQ(8, u.kjer);
    EXPECT_EQ(0x02, u.is2[5]);
    EXPECT_EQ(0x33, u.is2[8]);
  }

  // 2. Valid MDL-packed Section 2 float group & int group.
  auto make_mdl_group = [](std::uint16_t num_grp, uChar data_type,
                           uChar num_bits, std::uint16_t scale,
                           bool second_mixed = false) {
    std::vector<unsigned char> s2 = {
        1, static_cast<unsigned char>(num_grp >> 8),
        static_cast<unsigned char>(num_grp & 0xff)};
    for (std::uint16_t g = 0; g < num_grp; ++g) {
      AppendU32BE(s2, 2);  // numVal = 2
      AppendF32BE(s2, 10.0f);
      AppendU16BE(s2, scale);
      s2.push_back(num_bits);
      s2.push_back(second_mixed && g == 1 ? (data_type ^ 1) : data_type);
      s2.push_back(0x01);
      s2.push_back(0x02);
    }
    return s2;
  };

  {
    auto msg_f = BuildG2Msg(0, 64, 2, 2, 0, 255, make_mdl_group(1, 0, 8, 0));
    UnpackBuffers u_f;
    u_f.CallUnpack(msg_f);
    EXPECT_FALSE(HasFatalError(u_f));
    EXPECT_EQ(8, u_f.kjer);
    EXPECT_FLOAT_EQ(2.0f, u_f.rdat[0]);
    EXPECT_FLOAT_EQ(0.0f, u_f.rdat[1]);
    EXPECT_FLOAT_EQ(11.0f, u_f.rdat[2]);
    EXPECT_FLOAT_EQ(12.0f, u_f.rdat[3]);
    EXPECT_FLOAT_EQ(0.0f, u_f.rdat[4]);

    auto msg_i = BuildG2Msg(0, 64, 2, 2, 0, 255, make_mdl_group(1, 1, 8, 0));
    UnpackBuffers u_i;
    u_i.CallUnpack(msg_i);
    EXPECT_FALSE(HasFatalError(u_i));
    EXPECT_EQ(8, u_i.kjer);
    EXPECT_EQ(2, u_i.idat[0]);
    EXPECT_EQ(0, u_i.idat[1]);
    EXPECT_EQ(11, u_i.idat[2]);
    EXPECT_EQ(12, u_i.idat[3]);
    EXPECT_EQ(0, u_i.idat[4]);
  }

  // Error cases inside mdl_LocalUnpack (unpk_g2ncep ignores mdl_LocalUnpack's
  // return value and still unpacks the field cleanly).
  {
    for (const auto& bad_s2 : std::vector<std::vector<unsigned char>>{
             {1, 0},                            // locallen < 3
             {1, 0, 1, 0, 0},                   // locallen < 15
             make_mdl_group(1, 0, 32, 0),       // numBits >= 32
             make_mdl_group(2, 0, 8, 0, true),  // mixed types
         }) {
      auto msg = BuildG2Msg(0, 64, 2, 2, 0, 255, bad_s2);
      UnpackBuffers u;
      u.CallUnpack(msg);
      EXPECT_FALSE(HasFatalError(u));
      EXPECT_EQ(8, u.kjer);
    }

    auto msg_f = BuildG2Msg(0, 64, 2, 2, 0, 255, make_mdl_group(1, 0, 8, 0));
    UnpackBuffers u_f;
    u_f.nrdat = 3;  // < 2 + 3
    u_f.CallUnpack(msg_f);
    EXPECT_EQ(8, u_f.kjer);

    auto msg_i = BuildG2Msg(0, 64, 2, 2, 0, 255, make_mdl_group(1, 1, 8, 0));
    UnpackBuffers u_i;
    u_i.nidat = 3;  // < 2 + 3
    u_i.CallUnpack(msg_i);
    EXPECT_EQ(8, u_i.kjer);

    auto trunc_2grp = make_mdl_group(2, 0, 8, 0);
    trunc_2grp.pop_back();
    auto msg_trunc = BuildG2Msg(0, 64, 2, 2, 0, 255, trunc_2grp);
    UnpackBuffers u_trunc;
    u_trunc.CallUnpack(msg_trunc);
    EXPECT_EQ(8, u_trunc.kjer);
  }
}

TEST(Grib2ApiTest, InfoAndGetFldErrorMappings) {
  // g2_info errors.
  {
    std::vector<unsigned char> not_grib(104, 0);
    not_grib[0] = 'N';
    not_grib[1] = 'O';
    not_grib[2] = 'P';
    not_grib[3] = 'E';
    not_grib[7] = 2;
    UnpackBuffers u_not_grib;
    u_not_grib.CallUnpack(not_grib);
    EXPECT_TRUE(HasFatalError(u_not_grib));
    EXPECT_EQ(1, u_not_grib.kjer);

    auto bad_ed = BuildG2Msg();
    bad_ed[7] = 1;  // Edition 1 instead of 2
    UnpackBuffers u_ed;
    u_ed.CallUnpack(bad_ed);
    EXPECT_TRUE(HasFatalError(u_ed));
    EXPECT_EQ(1, u_ed.kjer);

    auto bad_s1 = BuildG2Msg();
    bad_s1[20] = 9;
    UnpackBuffers u_s1;
    u_s1.CallUnpack(bad_s1);
    EXPECT_TRUE(HasFatalError(u_s1));

    auto bad_7777 = BuildG2Msg();
    bad_7777[bad_7777.size() - 4] = 'B';
    UnpackBuffers u_7777;
    u_7777.CallUnpack(bad_7777);
    EXPECT_TRUE(HasFatalError(u_7777));
    EXPECT_EQ(1, u_7777.kjer);
  }

  // g2_getfld & TransferFloat/TransferInt dimension/overflow error mappings.
  {
    auto msg = BuildG2Msg(0, 64, 3, 2);
    UnpackBuffers u;
    u.nd2x3 = 2;  // < 6
    u.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(u));
    EXPECT_EQ(2001, u.jer[8]);
  }
  {
    const std::array<unsigned char, 4> dummy_s2 = {0, 0, 0, 0};
    auto msg = BuildG2Msg(0, 64, 3, 2, 0, 255, dummy_s2);
    const std::size_t off = FindGrib2Section(msg, 5);
    ASSERT_NE(kGrib2SectionNotFound, off);
    msg[off + 9] = 0;
    msg[off + 10] = 99;  // unimplemented DRS template
    UnpackBuffers u;
    u.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(u));
    EXPECT_EQ(6, u.kjer);
  }
  {
    auto msg = BuildG2Msg(0, 64, 3, 2);
    UnpackBuffers u10;
    u10.ns3 = 10;
    u10.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(u10));
    EXPECT_EQ(2003, u10.jer[8]);

    UnpackBuffers u16;
    u16.ns3 = 16;
    u16.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(u16));
    EXPECT_EQ(2003, u16.jer[8]);
  }
  {
    // nx=4, ny=1, ngrdpts=7, nd2x3=7 with boustrophedon scan=80 passes
    // ny == ngrdpts / nx and hits curIndex >= nd2x3 inside TransferFloat
    // and TransferInt (-> kjer == 1).
    auto msg = BuildG2Msg(0, 80, 7, 1);
    const std::size_t s3 = FindGrib2Section(msg, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    msg[s3 + 33] = 4;  // nx = 4
    msg[s3 + 37] = 1;  // ny = 1 (7 / 4 == 1)
    UnpackBuffers u;
    u.nd2x3 = 7;
    u.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(u));
    EXPECT_EQ(1, u.kjer);

    ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(msg));
    UnpackBuffers ui;
    ui.nd2x3 = 7;
    ui.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(ui));
    EXPECT_EQ(1, ui.kjer);
  }
  {
    // nx * ny != ngrdpts -> TransferFloat & TransferInt return 2 -> kjer = 6.
    auto msg = BuildG2Msg(0, 0, 3, 2);
    const std::size_t s3 = FindGrib2Section(msg, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    msg[s3 + 37] = 5;  // ny = 5 while ngrdpts = 6
    UnpackBuffers u;
    u.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(u));
    EXPECT_EQ(6, u.kjer);

    ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(msg));
    UnpackBuffers ui;
    ui.CallUnpack(msg);
    EXPECT_TRUE(HasFatalError(ui));
    EXPECT_EQ(6, ui.kjer);
  }

  // g2_getfld ierr = 10, 12, 14, 17, plus PDS 999 (ignored by g2_getfld ->
  // kjer == 8).
  {
    auto m10 = BuildG2Msg();
    const std::size_t s3 = FindGrib2Section(m10, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    m10[s3 + 12] = 0x03;
    m10[s3 + 13] = 0xE7;  // template 3.999 -> ierr=10 -> kjer=4
    UnpackBuffers u10;
    u10.CallUnpack(m10);
    EXPECT_TRUE(HasFatalError(u10));
    EXPECT_EQ(4, u10.kjer);
    EXPECT_EQ(2, u10.jer[3 + u10.ndjer]);

    auto m11 = BuildG2Msg();
    const std::size_t s4 = FindGrib2Section(m11, 4);
    ASSERT_NE(kGrib2SectionNotFound, s4);
    m11[s4 + 7] = 0x03;
    m11[s4 + 8] = 0xE7;  // template 4.999 -> jerr=5 ignored in g2_getfld
    UnpackBuffers u11;
    u11.CallUnpack(m11);
    EXPECT_FALSE(HasFatalError(u11));
    EXPECT_EQ(8, u11.kjer);
    EXPECT_EQ(999, u11.is4[7]);

    auto m12 = BuildG2Msg();
    std::size_t s5 = FindGrib2Section(m12, 5);
    ASSERT_NE(kGrib2SectionNotFound, s5);
    m12[s5 + 9] = 0x03;
    m12[s5 + 10] = 0xE7;  // template 5.999 -> ierr=9/12 -> kjer=6
    UnpackBuffers u12;
    u12.CallUnpack(m12);
    EXPECT_TRUE(HasFatalError(u12));
    EXPECT_EQ(6, u12.kjer);

    auto m14 = BuildG2Msg();
    s5 = FindGrib2Section(m14, 5);
    ASSERT_NE(kGrib2SectionNotFound, s5);
    m14[s5 + 8] = 9;  // ndpts=9 > ngrdpts=6 -> ierr=14 -> kjer=8
    UnpackBuffers u14;
    u14.CallUnpack(m14);
    EXPECT_TRUE(HasFatalError(u14));
    EXPECT_EQ(8, u14.kjer);
    EXPECT_EQ(2, u14.jer[7 + u14.ndjer]);

    auto m17 = BuildG2Msg();
    const std::size_t s6 = FindGrib2Section(m17, 6);
    ASSERT_NE(kGrib2SectionNotFound, s6);
    m17[s6 + 5] = 254;  // prev bitmap on field 1 -> ierr=17 (default -> kjer=9)
    UnpackBuffers u17;
    u17.CallUnpack(m17);
    EXPECT_TRUE(HasFatalError(u17));
    EXPECT_EQ(9, u17.kjer);
    EXPECT_EQ(9999, u17.jer[8]);
  }
}

TEST(Grib2ApiTest, MetadataExtensionsQuasiRegularAecIeeeAndZeroNy) {
  sInt4 sec0[2] = {0, 2};
  sInt4 sec1[13] = {7, 0, 2, 1, 1, 2024, 3, 5, 12, 0, 0, 0, 1};
  std::array<g2int, 5> igds = {0, 6, 0, 0, 0};
  std::vector<g2int> igdstmpl(19, 0);
  igdstmpl[0] = 6;
  igdstmpl[7] = 3;
  igdstmpl[8] = 2;
  igdstmpl[18] = 64;
  std::vector<g2int> idrs0(5, 0);
  idrs0[3] = 16;
  std::array<float, 6> fld = {1, 2, 3, 4, 5, 6};

  // Template 3.1, 5.4 (meta), 4.20 (meta), and 4.8 small ns4 -> jer[8]=2004.
  {
    auto msg_gds1 = BuildG2Msg(1, 0, 3, 2);
    UnpackBuffers u_gds1;
    u_gds1.CallUnpack(msg_gds1, false, false);
    EXPECT_EQ(1, u_gds1.is3[12]);

    auto msg_drs4 = BuildG2Msg();
    const std::size_t s5 = FindGrib2Section(msg_drs4, 5);
    ASSERT_NE(kGrib2SectionNotFound, s5);
    msg_drs4[s5 + 10] = 4;  // DRS 5.4 (IEEE float)
    UnpackBuffers u_drs4;
    u_drs4.CallUnpack(msg_drs4, false, false);
    EXPECT_EQ(4, u_drs4.is5[9]);

    std::vector<unsigned char> msg_pds20(8192, 0);
    ASSERT_GT(g2_create(msg_pds20.data(), sec0, sec1), 0);
    ASSERT_GT(
        g2_addgrid(msg_pds20.data(), igds.data(), igdstmpl.data(), nullptr, 0),
        0);
    std::vector<g2int> ipds(20, 0);
    ASSERT_GT(g2_addfield(msg_pds20.data(), 20, ipds.data(), nullptr, 0, 0,
                          idrs0.data(), fld.data(), 6, 255, nullptr),
              0);
    const g2int tlen = g2_gribend(msg_pds20.data());
    ASSERT_GT(tlen, 0);
    msg_pds20.resize(static_cast<std::size_t>(tlen));
    UnpackBuffers u_pds20;
    u_pds20.CallUnpack(msg_pds20, false, false);
    EXPECT_EQ(20, u_pds20.is4[7]);

    std::vector<unsigned char> msg_pds8(8192, 0);
    ASSERT_GT(g2_create(msg_pds8.data(), sec0, sec1), 0);
    ASSERT_GT(
        g2_addgrid(msg_pds8.data(), igds.data(), igdstmpl.data(), nullptr, 0),
        0);
    std::vector<g2int> ipds8(29, 0);
    ipds8[15] = 2024;
    ipds8[16] = 3;
    ipds8[17] = 5;
    ipds8[18] = 18;
    ipds8[21] = 1;  // numInterval = 1 -> extended 4.8 entries
    ipds8[25] = 1;
    ipds8[26] = 6;
    ASSERT_GT(g2_addfield(msg_pds8.data(), 8, ipds8.data(), nullptr, 0, 0,
                          idrs0.data(), fld.data(), 6, 255, nullptr),
              0);
    const g2int tlen8 = g2_gribend(msg_pds8.data());
    ASSERT_GT(tlen8, 0);
    msg_pds8.resize(static_cast<std::size_t>(tlen8));
    // Short ns4 breaks out of the is4 copy loop without fatal error (kjer==8);
    // jer[8]==2004 triggers below when ipdtlen > MAXPDSMAPLEN (30).
    UnpackBuffers u_pds8_40;
    u_pds8_40.ns4 = 40;
    u_pds8_40.CallUnpack(msg_pds8, false, false);
    EXPECT_FALSE(HasFatalError(u_pds8_40));
    EXPECT_EQ(8, u_pds8_40.kjer);
    EXPECT_EQ(8, u_pds8_40.is4[7]);

    UnpackBuffers u_pds8_50;
    u_pds8_50.ns4 = 50;
    u_pds8_50.CallUnpack(msg_pds8, false, false);
    EXPECT_FALSE(HasFatalError(u_pds8_50));
    EXPECT_EQ(8, u_pds8_50.kjer);

    UnpackBuffers u_pds8_10;
    u_pds8_10.ns4 = 10;
    u_pds8_10.CallUnpack(msg_pds8, false, false);
    EXPECT_FALSE(HasFatalError(u_pds8_10));
    EXPECT_EQ(8, u_pds8_10.kjer);
  }

  // Bad Sect 0 header, 0-field GRIB2 (g2_getfld ierr=6 -> kjer=1), and
  // quasi-regular list_opt grid.
  {
    auto bad_hdr = BuildG2Msg();
    bad_hdr.resize(std::max<std::size_t>(bad_hdr.size(), 104), 0);
    bad_hdr[0] = 'X';
    UnpackBuffers u_bad_hdr;
    u_bad_hdr.CallUnpack(bad_hdr);
    EXPECT_TRUE(HasFatalError(u_bad_hdr));

    auto empty_msg = BuildG2Msg();
    const std::size_t es3 = FindGrib2Section(empty_msg, 3);
    ASSERT_NE(kGrib2SectionNotFound, es3);
    empty_msg.resize(es3);
    empty_msg.insert(empty_msg.end(), {'7', '7', '7', '7'});
    PatchGrib2Length(empty_msg);
    UnpackBuffers u_empty;
    u_empty.CallUnpack(empty_msg);
    EXPECT_TRUE(HasFatalError(u_empty));
    EXPECT_EQ(1, u_empty.kjer);
    EXPECT_EQ(2, u_empty.jer[u_empty.ndjer]);

    std::vector<unsigned char> qmsg(8192, 0);
    ASSERT_GT(g2_create(qmsg.data(), sec0, sec1), 0);
    std::array<g2int, 5> igds_opt = {0, 6, 1, 0, 0};
    std::array<g2int, 2> list_opt = {3, 3};
    ASSERT_GT(g2_addgrid(qmsg.data(), igds_opt.data(), igdstmpl.data(),
                         list_opt.data(), 2),
              0);
    std::vector<g2int> ipds0(15, 0);
    std::vector<g2int> drs8(5, 0);
    drs8[3] = 8;
    ASSERT_GT(g2_addfield(qmsg.data(), 0, ipds0.data(), nullptr, 0, 0,
                          drs8.data(), fld.data(), 6, 255, nullptr),
              0);
    const g2int qlen = g2_gribend(qmsg.data());
    ASSERT_GT(qlen, 0);
    qmsg.resize(static_cast<std::size_t>(qlen));
    UnpackBuffers u_q;
    u_q.CallUnpack(qmsg, false, false);
    EXPECT_FALSE(HasFatalError(u_q));
    EXPECT_EQ(8, u_q.kjer);
    EXPECT_EQ(1, u_q.is3[10]);
  }

  // Template 3.120 with needext=1, Template 4.8 with 31 intervals (> ns4=128),
  // pre-defined bitmap (ibmap=1), DRS 5.4 / 5.42 / 5.2 (47 B), and ny == 0.
  {
    auto m_120 = BuildG2Msg();
    const std::size_t s3 = FindGrib2Section(m_120, 3);
    const std::size_t s4 = FindGrib2Section(m_120, 4);
    ASSERT_NE(kGrib2SectionNotFound, s3);
    ASSERT_NE(kGrib2SectionNotFound, s4);
    std::vector<unsigned char> s3_120(43, 0);
    s3_120[3] = 43;
    s3_120[4] = 3;
    s3_120[9] = 6;
    s3_120[12] = 0;
    s3_120[13] = 120;
    s3_120[17] = 6;  // list[0]
    s3_120[21] = 1;  // list[1] = 1 -> extlen = 2 (4 bytes)
    std::vector<unsigned char> built_120;
    built_120.insert(built_120.end(), m_120.begin(), m_120.begin() + s3);
    built_120.insert(built_120.end(), s3_120.begin(), s3_120.end());
    built_120.insert(built_120.end(), m_120.begin() + s4, m_120.end());
    PatchGrib2Length(built_120);
    UnpackBuffers u120;
    u120.CallUnpack(built_120, false, false);
    EXPECT_EQ(9, u120.kjer);
    EXPECT_EQ(2003, u120.jer[8]);

    std::vector<unsigned char> msg_pds8(8192, 0);
    ASSERT_GT(g2_create(msg_pds8.data(), sec0, sec1), 0);
    ASSERT_GT(
        g2_addgrid(msg_pds8.data(), igds.data(), igdstmpl.data(), nullptr, 0),
        0);
    std::vector<g2int> ipds8(29, 0);
    ipds8[15] = 2024;
    ipds8[16] = 3;
    ipds8[17] = 5;
    ipds8[18] = 18;
    ipds8[21] = 1;
    ipds8[25] = 1;
    ipds8[26] = 6;
    std::vector<g2int> drs8(5, 0);
    drs8[3] = 8;
    ASSERT_GT(g2_addfield(msg_pds8.data(), 8, ipds8.data(), nullptr, 0, 0,
                          drs8.data(), fld.data(), 6, 255, nullptr),
              0);
    const g2int len8 = g2_gribend(msg_pds8.data());
    ASSERT_GT(len8, 0);
    msg_pds8.resize(static_cast<std::size_t>(len8));
    const std::size_t p8_s4 = FindGrib2Section(msg_pds8, 4);
    const std::size_t p8_s5 = FindGrib2Section(msg_pds8, 5);
    ASSERT_NE(kGrib2SectionNotFound, p8_s4);
    ASSERT_NE(kGrib2SectionNotFound, p8_s5);
    ASSERT_EQ(58U, p8_s5 - p8_s4);
    msg_pds8[p8_s4 + 41] = 31;  // 31 intervals -> ext overflows kNs4 (128)
    PatchU32BE(msg_pds8, p8_s4, 58U + 360U);
    msg_pds8.insert(msg_pds8.begin() + p8_s5, 360, 0);
    PatchGrib2Length(msg_pds8);
    UnpackBuffers u8;
    u8.ns4 = UnpackBuffers::kNs4;
    u8.CallUnpack(msg_pds8, false, false);
    EXPECT_EQ(9, u8.kjer);
    EXPECT_EQ(2004, u8.jer[8]);

    // Pre-defined bitmap (ibmap=1): expanded=1 when ngpts == ndpts.
    auto m_predef_bmap = BuildG2Msg();
    const std::size_t pb_s6 = FindGrib2Section(m_predef_bmap, 6);
    ASSERT_NE(kGrib2SectionNotFound, pb_s6);
    m_predef_bmap[pb_s6 + 5] = 1;
    UnpackBuffers upb;
    upb.CallUnpack(m_predef_bmap, true, false);
    EXPECT_FALSE(HasFatalError(upb));
    EXPECT_EQ(8, upb.kjer);

    // DRS 5.4 (IEEE float) with invalid precision=3 in idrstmpl[0]: g2_unpack7
    // logs to stderr and returns 0, so unpk_g2ncep reports kjer == 8.
    auto m_drs4_unp = BuildG2Msg();
    const std::size_t d4_s5 = FindGrib2Section(m_drs4_unp, 5);
    ASSERT_NE(kGrib2SectionNotFound, d4_s5);
    m_drs4_unp[d4_s5 + 10] = 4;
    m_drs4_unp[d4_s5 + 11] =
        3;  // invalid precision (valid: 1=IEEE32, 2=IEEE64)
    UnpackBuffers ud4;
    ud4.CallUnpack(m_drs4_unp, true, false);
    EXPECT_FALSE(HasFatalError(ud4));
    EXPECT_EQ(8, ud4.kjer);
    EXPECT_EQ(4, ud4.is5[9]);

    // DRS 5.42 (CCSDS/AEC): unpack a valid 4x2 8-bit uncompressed CCSDS stream
    // (ref=10.0, bscale=0, dscale=0, nbits=8, flags=0, block_size=8, rsi=1).
    auto base_42 = BuildG2Msg(0, 64, 4, 2);
    const std::size_t s5_42 = FindGrib2Section(base_42, 5);
    const std::size_t s6_42 = FindGrib2Section(base_42, 6);
    const std::size_t s7_42 = FindGrib2Section(base_42, 7);
    ASSERT_NE(kGrib2SectionNotFound, s5_42);
    ASSERT_NE(kGrib2SectionNotFound, s6_42);
    ASSERT_NE(kGrib2SectionNotFound, s7_42);
    std::vector<std::uint8_t> s5_body_42;
    AppendU32BE(s5_body_42, 8);      // ndpts
    AppendU16BE(s5_body_42, 42);     // template 5.42
    AppendF32BE(s5_body_42, 10.0f);  // reference value
    AppendU16BE(s5_body_42, 0);      // binary scale factor
    AppendU16BE(s5_body_42, 0);      // decimal scale factor
    s5_body_42.push_back(8);         // nbits
    s5_body_42.push_back(0);         // origType = float
    s5_body_42.push_back(0);         // CCSDS flags
    s5_body_42.push_back(8);         // block_size
    AppendU16BE(s5_body_42, 1);      // rsi
    const auto sec5_42 = MakeGrib2Section(5, s5_body_42);
    constexpr auto kAecSamples =
        std::to_array<std::uint8_t>({0, 1, 2, 5, 10, 50, 100, 255});
    constexpr auto kAecPayload = MakeUncompressedCcsds8BitBlock(kAecSamples);
    const auto sec7_42 = MakeGrib2Section(7, kAecPayload);
    std::vector<std::uint8_t> m_drs42;
    m_drs42.insert(m_drs42.end(), base_42.begin(), base_42.begin() + s5_42);
    m_drs42.insert(m_drs42.end(), sec5_42.begin(), sec5_42.end());
    m_drs42.insert(m_drs42.end(), base_42.begin() + s6_42,
                   base_42.begin() + s7_42);
    m_drs42.insert(m_drs42.end(), sec7_42.begin(), sec7_42.end());
    m_drs42.insert(m_drs42.end(), {'7', '7', '7', '7'});
    PatchGrib2Length(m_drs42);
    UnpackBuffers ud42;
    ud42.CallUnpack(m_drs42, true, false);
    EXPECT_FALSE(HasFatalError(ud42));
    EXPECT_EQ(8, ud42.kjer);
    EXPECT_EQ(1, ud42.iendpk);
    EXPECT_EQ(0, ud42.ibitmap);
    EXPECT_EQ(42, ud42.is5[9]);   // DRT 5.42
    EXPECT_EQ(10, ud42.is5[11]);  // clamped refV
    EXPECT_EQ(8, ud42.is5[19]);   // nbits
    EXPECT_EQ(8, ud42.is5[22]);   // block_size
    EXPECT_EQ(1, ud42.is5[23]);   // rsi
    for (std::size_t i = 0; i < kAecSamples.size(); ++i) {
      EXPECT_FLOAT_EQ(10.0f + static_cast<float>(kAecSamples[i]), ud42.ain[i]);
    }

    // DRS 5.2 (47 B Sect 5 = 11 B hdr + 36 B tmpl) with is5[20]=1 meta-only.
    auto m_drs2_int = BuildG2Msg();
    const std::size_t d2_s5 = FindGrib2Section(m_drs2_int, 5);
    const std::size_t d2_s6 = FindGrib2Section(m_drs2_int, 6);
    ASSERT_NE(kGrib2SectionNotFound, d2_s5);
    ASSERT_NE(kGrib2SectionNotFound, d2_s6);
    m_drs2_int[d2_s5 + 3] = 47;  // 21 + 26
    m_drs2_int[d2_s5 + 10] = 2;  // DRS 5.2
    m_drs2_int[d2_s5 + 20] = 1;  // origType = int
    m_drs2_int.insert(m_drs2_int.begin() + d2_s6, 26, 0);
    PatchGrib2Length(m_drs2_int);
    UnpackBuffers ud2;
    ud2.CallUnpack(m_drs2_int, false, false);
    EXPECT_FALSE(HasFatalError(ud2));
    EXPECT_EQ(8, ud2.kjer);
    EXPECT_EQ(2, ud2.is5[9]);
    EXPECT_EQ(1, ud2.is5[20]);
    EXPECT_FLOAT_EQ(0.0f, ud2.xmissp);

    // ny == 0 with scan == 0 returns 1 (mapped to kjer == 1) in TransferFloat
    // and TransferInt.
    auto m_ny0 = BuildG2Msg(0, 0, 3, 2);
    const std::size_t s3_ny0 = FindGrib2Section(m_ny0, 3);
    ASSERT_NE(kGrib2SectionNotFound, s3_ny0);
    m_ny0[s3_ny0 + 37] = 0;  // ny = 0
    UnpackBuffers uf0;
    uf0.CallUnpack(m_ny0, true, false);
    EXPECT_TRUE(HasFatalError(uf0));
    EXPECT_EQ(1, uf0.kjer);

    ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(m_ny0));
    UnpackBuffers ui0;
    ui0.CallUnpack(m_ny0, false, true);
    EXPECT_TRUE(HasFatalError(ui0));
    EXPECT_EQ(1, ui0.kjer);

    // TransferInt with scan=64 and ibitmap=0 (BuildG2Msg fills 273 + i * 2).
    auto m_ti = BuildG2Msg(0, 64, 3, 2);
    ASSERT_NO_FATAL_FAILURE(SetSect5FieldTypeInt(m_ti));
    UnpackBuffers u_ti;
    u_ti.CallUnpack(m_ti, false, true);
    EXPECT_FALSE(HasFatalError(u_ti));
    EXPECT_EQ(8, u_ti.kjer);
    EXPECT_EQ(0, u_ti.ibitmap);
    EXPECT_EQ(273, u_ti.iain[0]);
    EXPECT_EQ(283, u_ti.iain[5]);
  }
}

// Note: unpk_grib2 / C_pkGrib2 (#ifdef unused_by_GDAL) and pk_g2ncep (#ifdef
// PKNCEP) are excluded from GDAL builds.
// TODO(b/335317901): Cover remaining grib2api.c edge branches (e.g., PNG
// unpacking errors and additional g2_getfld error mappings).

}  // namespace
}  // namespace autotest2
