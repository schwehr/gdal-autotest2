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
// Tests g2clib Section 7 data unpacker (g2_unpack7.c).
// Note:
//   - google3 builds GDAL with USE_PNG and USE_AEC enabled
//     (//third_party/gdal/BUILD local_defines_gdal).
//   - DRT 5.40 (JPEG2000) decodes via GDAL's JP2KAK driver and relies on
//     `CODEC=J2K`, `QUALITY=100` for lossless integer round-tripping.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/g2_unpack7.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>  // NOLINT
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/gdal/autotest2/cpp/frmts/grib/g2clib/g2clib_test_util.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/gcore/gdal.h"
#include "third_party/gdal/gcore/gdal_frmts.h"
#include "third_party/gdal/port/cpl_error.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::FloatNear;

class G2Unpack7Test : public ::testing::Test {
 protected:
  static void SetUpTestSuite() { GDALRegister_JP2KAK(); }
};

std::vector<unsigned char> BuildSection7(
    std::span<const unsigned char> payload) {
  const uint32_t len = static_cast<uint32_t>(5 + payload.size());
  std::vector<unsigned char> sec7 = {
      static_cast<unsigned char>((len >> 24) & 0xFF),
      static_cast<unsigned char>((len >> 16) & 0xFF),
      static_cast<unsigned char>((len >> 8) & 0xFF),
      static_cast<unsigned char>(len & 0xFF),
      7,
  };
  sec7.insert(sec7.end(), payload.begin(), payload.end());
  return sec7;
}

TEST_F(G2Unpack7Test, UnpacksSimpleComplexPngIeee32AndIeee64Sections) {
  std::array<g2int, 5> gdt_latlon = {};
  std::array<g2int, 40> igdstmpl{};
  // Multi-regime 64-point (8x8) field matches compack()/pack_gp() grouping.
  igdstmpl[7] = 8;
  igdstmpl[8] = 8;
  std::vector<g2float> input = MakeMultiRegimeField64();

  // 1. DRTs 0 (Simple), 2 (Complex), 3 (Complex spatial diff), 41 (PNG).
  // Tol <= 0.2f: D = 1 gives step 0.1 and max quantization error 0.05 + slack.
  for (g2int idrsnum : {0, 2, 3, 41}) {
    SCOPED_TRACE(idrsnum);
    std::vector<unsigned char> cgrib(4096, 0);
    std::array<g2int, 3> listsec0 = {0, 2, 0};
    std::array<g2int, 13> listsec1{};
    ASSERT_EQ(37, g2_create(cgrib.data(), listsec0.data(), listsec1.data()));
    ASSERT_GT(g2_addgrid(cgrib.data(), gdt_latlon.data(), igdstmpl.data(),
                         nullptr, 0),
              37);

    std::array<g2int, 40> ipdstmpl{};
    std::array<g2int, 20> idrstmpl{};
    idrstmpl[2] = 1;  // decimal scale D = 1
    if (idrsnum == 3) {
      idrstmpl[16] = 1;
    } else if (idrsnum == 41) {
      idrstmpl[3] = 8;
    }
    const g2int after_field =
        g2_addfield(cgrib.data(), 0, ipdstmpl.data(), nullptr, 0, idrsnum,
                    idrstmpl.data(), input.data(), 64, 255, nullptr);
    ASSERT_GT(after_field, 37);

    const g2int msg_len = g2_gribend(cgrib.data());
    ASSERT_GT(msg_len, after_field);

    const std::optional<size_t> pos = FindGribSectionOffset(
        std::span<const unsigned char>(cgrib.data(), msg_len), 7);
    ASSERT_TRUE(pos.has_value());

    g2int iofst = static_cast<g2int>(*pos) * 8;
    g2float* raw_fld = nullptr;
    const g2int err =
        g2_unpack7(cgrib.data(), msg_len, &iofst, 0, igdstmpl.data(), idrsnum,
                   idrstmpl.data(), 64, &raw_fld);
    std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
    ASSERT_EQ(0, err);
    for (size_t i = 0; i < input.size(); ++i) {
      EXPECT_NEAR(input[i], raw_fld[i], 0.2f);
    }
  }

  // 2. DRT 4 (Grid point IEEE floating point): precision 1 (32-bit BE float).
  {
    std::vector<unsigned char> sec7 = {0, 0, 0, 13, 7};
    AppendIeeeFloatBE(1.0f, sec7);
    AppendIeeeFloatBE(-2.5f, sec7);
    std::array<g2int, 5> drs4 = {1};
    g2int iofst = 0;
    g2float* raw_fld = nullptr;
    const g2int err =
        g2_unpack7(sec7.data(), static_cast<g2int>(sec7.size()), &iofst, 0,
                   igdstmpl.data(), 4, drs4.data(), 2, &raw_fld);
    std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
    ASSERT_EQ(0, err);
    EXPECT_THAT(std::span<const g2float>(raw_fld, 2),
                ElementsAreArray(std::array<g2float, 2>{1.0f, -2.5f}));

    // Invalid precision logs warning and returns 0 without crashing.
    drs4[0] = 3;
    iofst = 0;
    g2float* err_fld = nullptr;
    const g2int warn_err =
        g2_unpack7(sec7.data(), static_cast<g2int>(sec7.size()), &iofst, 0,
                   igdstmpl.data(), 4, drs4.data(), 2, &err_fld);
    std::unique_ptr<g2float[], FreeDeleter> err_guard(err_fld);
    EXPECT_EQ(0, warn_err);
  }

  // 3. DRT 4: precision 2 (64-bit BE double).
  {
    std::vector<unsigned char> sec7 = {0, 0, 0, 21, 7};
    for (double v : {3.25, -7.5}) {
      const uint64_t bits = std::bit_cast<uint64_t>(v);
      for (int s = 56; s >= 0; s -= 8) {
        sec7.push_back(static_cast<unsigned char>((bits >> s) & 0xFF));
      }
    }
    std::array<g2int, 5> drs4 = {2};
    g2int iofst = 0;
    g2float* raw_fld = nullptr;
    const g2int err =
        g2_unpack7(sec7.data(), static_cast<g2int>(sec7.size()), &iofst, 0,
                   igdstmpl.data(), 4, drs4.data(), 2, &raw_fld);
    std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
    ASSERT_EQ(0, err);
    EXPECT_THAT(std::span<const g2float>(raw_fld, 2),
                ElementsAreArray(std::array<g2float, 2>{3.25f, -7.5f}));
  }
}

TEST_F(G2Unpack7Test, UnpacksJpeg2000AecAndSpectralSections) {
  std::array<g2int, 40> igdstmpl{};

  // 1. DRT 40 (JPEG2000) valid codestream -> 0 and corrupt codestream -> 7.
  {
    constexpr std::array<uint8_t, 4> kPix = {1, 2, 3, 4};
    const std::vector<unsigned char> j2k_bytes = EncodeJ2kCodestream(
        2, 2, 1, GDT_Byte, kPix, "g2_unpack7_test", "g2_unpack7_j2k.jpc");
    ASSERT_FALSE(j2k_bytes.empty());

    std::vector<unsigned char> sec7 = BuildSection7(j2k_bytes);
    std::array<g2int, 7> drs40 = {0, 0, 0, 8, 0, 0, 0};
    g2int iofst = 0;
    g2float* raw_fld = nullptr;
    const g2int err =
        g2_unpack7(sec7.data(), static_cast<g2int>(sec7.size()), &iofst, 0,
                   igdstmpl.data(), 40, drs40.data(), 4, &raw_fld);
    std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
    ASSERT_EQ(0, err);
    EXPECT_THAT(std::span<const g2float>(raw_fld, 4),
                ElementsAre(1.0f, 2.0f, 3.0f, 4.0f));

    // Corrupt J2K payload emits GDALOpen failure and fails jpcunpack -> 7 with
    // *fld == nullptr.
    std::vector<unsigned char> bad_sec7 =
        BuildSection7(std::array<unsigned char, 4>{1, 2, 3, 4});
    iofst = 0;
    g2float* bad_fld = nullptr;
    {
      CPLErrorReset();
      WithQuietHandler quiet;
      EXPECT_EQ(7, g2_unpack7(bad_sec7.data(),
                              static_cast<g2int>(bad_sec7.size()), &iofst, 0,
                              igdstmpl.data(), 40, drs40.data(), 4, &bad_fld));
      EXPECT_EQ(CE_Failure, CPLGetLastErrorType());
      CPLErrorReset();
    }
    EXPECT_EQ(nullptr, bad_fld);
  }

  // 2. DRT 42 (CCSDS / AEC) with full 8-sample block matching block_size = 8.
  {
    constexpr std::array<uint32_t, 8> kSamples = {2, 4, 6, 8, 10, 12, 14, 16};
    const std::vector<unsigned char> aec = BuildUncompressedCcsdsStream(
        /*id_bits=*/3, /*sample_bits=*/8, kSamples);
    std::vector<unsigned char> sec7 = BuildSection7(aec);
    std::array<g2int, 8> drs42 = {0, 0, 0, 8, 0, 0, 8, 8};
    g2int iofst = 0;
    g2float* raw_fld = nullptr;
    const g2int err =
        g2_unpack7(sec7.data(), static_cast<g2int>(sec7.size()), &iofst, 0,
                   igdstmpl.data(), 42, drs42.data(), 8, &raw_fld);
    std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
    ASSERT_EQ(0, err);
    EXPECT_THAT(
        std::span<const g2float>(raw_fld, 8),
        ElementsAre(2.0f, 4.0f, 6.0f, 8.0f, 10.0f, 12.0f, 14.0f, 16.0f));
  }

  // 3. DRT 50 (Spectral simple) round-trip.
  {
    std::vector<unsigned char> cgrib(1024, 0);
    std::array<g2int, 3> sec0 = {0, 2, 0};
    std::array<g2int, 13> sec1{};
    ASSERT_EQ(37, g2_create(cgrib.data(), sec0.data(), sec1.data()));
    std::array<g2int, 5> sh_igds = {0, 4, 0, 0, 50};
    std::array<g2int, 40> sh_tmpl = {1, 1, 1, 1, 1};
    ASSERT_GT(
        g2_addgrid(cgrib.data(), sh_igds.data(), sh_tmpl.data(), nullptr, 0),
        37);

    std::array<g2int, 40> pds0{};
    std::array<g2int, 20> drs50 = {0, 0, 1, 8, 0};
    std::array<g2float, 4> sh_fld = {1.0f, 2.0f, 3.0f, 4.0f};
    const g2int after_field =
        g2_addfield(cgrib.data(), 0, pds0.data(), nullptr, 0, 50, drs50.data(),
                    sh_fld.data(), 4, 255, nullptr);
    ASSERT_GT(after_field, 37);
    const g2int msg_len = g2_gribend(cgrib.data());
    ASSERT_GT(msg_len, after_field);

    const std::optional<size_t> pos = FindGribSectionOffset(
        std::span<const unsigned char>(cgrib.data(), msg_len), 7);
    ASSERT_TRUE(pos.has_value());
    g2int iofst = static_cast<g2int>(*pos) * 8;
    g2float* raw_fld = nullptr;
    const g2int err = g2_unpack7(cgrib.data(), msg_len, &iofst, 50,
                                 sh_tmpl.data(), 50, drs50.data(), 4, &raw_fld);
    std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
    ASSERT_EQ(0, err);
    EXPECT_THAT(std::span<const g2float>(raw_fld, 4),
                ElementsAre(FloatNear(1.0f, 0.1f), FloatNear(2.0f, 0.1f),
                            FloatNear(3.0f, 0.1f), FloatNear(4.0f, 0.1f)));
  }

  // 4. DRT 51 (Spectral complex) with GDT 3.50 (JJ=2, KK=2, MM=2).
  {
    std::vector<g2float> tail = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
    std::array<g2int, 5> sim_drs = {0, 0, 1, 8, 0};
    std::array<unsigned char, 64> packed_tail{};
    g2int lcpack = 0;
    simpack(tail.data(), 6, sim_drs.data(), packed_tail.data(), &lcpack);
    ASSERT_GT(lcpack, 0);

    std::vector<unsigned char> payload;
    for (float v : {50.0f, 0.0f, 4.0f, -1.0f, 2.0f, 1.0f}) {
      AppendIeeeFloatBE(v, payload);
    }
    payload.insert(payload.end(), packed_tail.begin(),
                   packed_tail.begin() + lcpack);
    std::vector<unsigned char> sec7 = BuildSection7(payload);

    std::array<g2int, 5> sh_tmpl = {2, 2, 2, 1, 1};
    // idrstmpl[4]=P*1e6, [5]=Js, [6]=Ks, [7]=Ms, [8]=Ts,
    // [9]=precision(1=IEEE32).
    std::array<g2int, 10> drs51 = {
        sim_drs[0], sim_drs[1], sim_drs[2], sim_drs[3], 1000000, 1, 1, 1, 6, 1};
    g2int iofst = 0;
    g2float* raw_fld = nullptr;
    const g2int err =
        g2_unpack7(sec7.data(), static_cast<g2int>(sec7.size()), &iofst, 50,
                   sh_tmpl.data(), 51, drs51.data(), 12, &raw_fld);
    std::unique_ptr<g2float[], FreeDeleter> fld_guard(raw_fld);
    ASSERT_EQ(0, err);
    // Unpacked subset + Laplacian-scaled tail: (m=0,n=2) factor = 1/6.
    EXPECT_THAT(std::span<const g2float>(raw_fld, 6),
                ElementsAre(FloatNear(50.0f, 0.01f), FloatNear(0.0f, 0.01f),
                            FloatNear(4.0f, 0.01f), FloatNear(-1.0f, 0.01f),
                            FloatNear(1.0f / 6.0f, 0.05f),
                            FloatNear(2.0f / 6.0f, 0.05f)));
    EXPECT_THAT(std::span<const g2float>(raw_fld + 6, 6),
                ElementsAre(FloatNear(2.0f, 0.01f), FloatNear(1.0f, 0.01f),
                            FloatNear(3.0f / 6.0f, 0.05f),
                            FloatNear(4.0f / 6.0f, 0.05f),
                            FloatNear(5.0f / 6.0f, 0.05f),
                            FloatNear(6.0f / 6.0f, 0.05f)));
  }
}

TEST_F(G2Unpack7Test, RejectsInvalidSectionTemplateAndLength) {
  std::array<g2int, 40> igdstmpl{};
  std::array<g2int, 20> idrstmpl{};
  std::array<unsigned char, 16> sec7 = {0, 0, 0, 9, 7, 1, 2, 3, 4};

  // 1. Wrong section number -> 2.
  sec7[4] = 6;
  g2int iofst = 0;
  g2float* raw_fld = nullptr;
  EXPECT_EQ(2, g2_unpack7(sec7.data(), 9, &iofst, 0, igdstmpl.data(), 0,
                          idrstmpl.data(), 4, &raw_fld));
  EXPECT_EQ(nullptr, raw_fld);
  sec7[4] = 7;

  // 2. Buffer length truncated right after 5-byte section header -> 7.
  iofst = 0;
  EXPECT_EQ(7, g2_unpack7(sec7.data(), 5, &iofst, 0, igdstmpl.data(), 0,
                          idrstmpl.data(), 4, &raw_fld));
  EXPECT_EQ(nullptr, raw_fld);

  // 3. Unsupported DRT 999 -> 4 (frees *fld and sets it to nullptr).
  iofst = 0;
  raw_fld = nullptr;
  const g2int drt_err = g2_unpack7(sec7.data(), 9, &iofst, 0, igdstmpl.data(),
                                   999, idrstmpl.data(), 4, &raw_fld);
  std::unique_ptr<g2float[], FreeDeleter> g1(raw_fld);
  EXPECT_EQ(4, drt_err);
  EXPECT_EQ(nullptr, raw_fld);

  // 4. DRT 51 with non-spectral grid (igdsnum = 0) -> 5 (sets *fld to nullptr).
  iofst = 0;
  raw_fld = nullptr;
  const g2int grid_err = g2_unpack7(sec7.data(), 9, &iofst, 0, igdstmpl.data(),
                                    51, idrstmpl.data(), 4, &raw_fld);
  std::unique_ptr<g2float[], FreeDeleter> g2(raw_fld);
  EXPECT_EQ(5, grid_err);
  EXPECT_EQ(nullptr, raw_fld);

  // 5. comunpack group-length consistency failure (glen=0 != ndpts=4) -> 7
  // (leaves *fld allocated, so g3 must free it).
  std::array<g2int, 16> bad_drs2 = {};
  bad_drs2[9] = 1;
  iofst = 0;
  raw_fld = nullptr;
  const g2int com_err = g2_unpack7(sec7.data(), 6, &iofst, 0, igdstmpl.data(),
                                   2, bad_drs2.data(), 4, &raw_fld);
  std::unique_ptr<g2float[], FreeDeleter> g3(raw_fld);
  EXPECT_EQ(7, com_err);
  EXPECT_NE(nullptr, raw_fld);
}

}  // namespace
}  // namespace autotest2
