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
// Tests g2clib complex data unpacker (comunpack.c).
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/frmts/grib/degrib/g2clib/comunpack.c
//   https://gdal.org/drivers/raster/grib.html
//   https://github.com/OSGeo/gdal/blob/master/autotest/gdrivers/grib.py

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"

extern "C" {
#include "third_party/gdal/frmts/grib/degrib/g2clib/grib2.h"
}  // extern "C"
#include "third_party/gdal/frmts/grib/degrib/g2clib/gdal_g2clib_symbol_rename.h"

namespace autotest2 {
namespace {

using ::testing::Each;
using ::testing::ElementsAre;

static_assert(sizeof(g2int) == 4,
              "comunpack_test assumes 32-bit g2int / INT_MAX == 0x7fffffff.");

TEST(ComUnpackTest, UnpacksZeroGroupConstantAndMissingFields) {
  const g2int ref_30 = static_cast<g2int>(std::bit_cast<uint32_t>(30.0f));
  const g2int miss1_bits = static_cast<g2int>(std::bit_cast<uint32_t>(-999.0f));
  std::array<unsigned char, 16> dummy{};
  std::array<g2float, 4> fld{};

  // 1. ngroups == 0 fills directly with ref (both miss_mode 0 and 1 return
  // early before inspecting idrstmpl[6]).
  std::array<g2int, 20> drs0{};
  drs0[0] = ref_30;
  drs0[2] = 1;
  drs0[6] = 0;
  drs0[9] = 0;
  EXPECT_EQ(0, comunpack(dummy.data(), 16, 16, 2, drs0.data(), 4, fld.data()));
  EXPECT_THAT(fld, ElementsAre(30.0f, 30.0f, 30.0f, 30.0f));

  drs0[6] = 1;
  drs0[7] = miss1_bits;
  EXPECT_EQ(0, comunpack(dummy.data(), 16, 16, 2, drs0.data(), 4, fld.data()));
  EXPECT_THAT(fld, ElementsAre(30.0f, 30.0f, 30.0f, 30.0f));

  // 2. Zero-width groups with miss_mode == 2: all-primary-missing (gref=255),
  // all-secondary-missing (gref=254), and constant valid group (gref=5).
  {
    std::array<g2int, 20> drs{};
    drs[3] = 8;  // nbitsgref = 8
    drs[4] = 1;  // integer missing representation
    drs[6] = 2;  // primary & secondary missing
    drs[7] = -99;
    drs[8] = -88;
    drs[9] = 3;   // 3 zero-width groups
    drs[12] = 2;  // glen ref = 2
    drs[14] = 2;  // glen last = 2
    std::array<unsigned char, 3> packed = {255, 254, 5};
    std::array<g2float, 6> out{};
    EXPECT_EQ(0, comunpack(packed.data(), 3, 3, 2, drs.data(), 6, out.data()));
    EXPECT_THAT(out, ElementsAre(-99.0f, -99.0f, -88.0f, -88.0f, 5.0f, 5.0f));
  }

  // 3. DRT 5.3 with unrecognized order == 3 does not validate idrstmpl[16]:
  // skips spatial reconstruction and returns 0 with raw scaled values.
  {
    std::array<g2int, 20> drs{};
    drs[9] = 1;
    drs[10] = 8;  // group width = 8
    drs[12] = 4;  // glen ref = 4
    drs[14] = 4;  // glen last = 4
    drs[16] = 3;  // unrecognized spatial diff order
    drs[17] = 0;  // nbitsd = 0
    std::array<unsigned char, 4> packed = {10, 20, 30, 40};
    std::array<g2float, 4> out{};
    EXPECT_EQ(0, comunpack(packed.data(), 4, 4, 3, drs.data(), 4, out.data()));
    EXPECT_THAT(out, ElementsAre(10.0f, 20.0f, 30.0f, 40.0f));
  }
}

TEST(ComUnpackTest, UnpacksComplexMissingAllMissingGroupsAndIntegerMissType) {
  constexpr g2float kMiss1 = -999.0f;
  constexpr g2float kMiss2 = -888.0f;
  // Build 80 points including pure primary-missing plateau (0..15), pure
  // secondary-missing plateau (16..31), mixed valid plateaus and ramps (32..79)
  // so group width 0 missing-only groups and non-zero width groups both run.
  std::vector<g2float> input;
  for (int i = 0; i < 80; ++i) {
    if (i < 16) {
      input.push_back(kMiss1);
    } else if (i < 32) {
      input.push_back(kMiss2);
    } else if (i < 48) {
      input.push_back(10.0f);
    } else if (i < 64) {
      input.push_back(10.0f + static_cast<g2float>(i - 48) * 1.5f);
    } else {
      input.push_back(200.0f + static_cast<g2float>(i - 64) * 5.0f);
    }
  }

  for (g2int idrsnum : {2, 3}) {
    for (g2int miss_mode : {0, 1, 2}) {
      SCOPED_TRACE(idrsnum * 10 + miss_mode);
      std::vector<g2float> src = input;
      if (miss_mode == 0) {
        for (int i = 0; i < 32; ++i) {
          src[i] = (i < 16) ? -5.0f : 3.0f * static_cast<g2float>(i - 16);
        }
      } else if (miss_mode == 1) {
        for (g2float& v : src) {
          if (v == kMiss2) {
            v = kMiss1;
          }
        }
      }

      std::array<g2int, 20> drs{};
      drs[2] = 1;
      drs[6] = miss_mode;
      drs[7] = static_cast<g2int>(std::bit_cast<uint32_t>(kMiss1));
      drs[8] = static_cast<g2int>(std::bit_cast<uint32_t>(kMiss2));
      if (idrsnum == 3) {
        drs[16] = (miss_mode == 2) ? 2 : 1;
      }

      std::vector<unsigned char> cpack(4096, 0);
      g2int lcpack = 0;
      cmplxpack(src.data(), static_cast<g2int>(src.size()), idrsnum, drs.data(),
                cpack.data(), &lcpack);
      ASSERT_GT(lcpack, 0);

      std::vector<g2float> out(src.size(), 0.0f);
      ASSERT_EQ(0, comunpack(cpack.data(), lcpack, lcpack, idrsnum, drs.data(),
                             static_cast<g2int>(src.size()), out.data()));
      for (size_t i = 0; i < src.size(); ++i) {
        EXPECT_NEAR(src[i], out[i], 0.2f);
      }

      // Exercise itype == 1 (original integer missing value representation)
      // when unpacking with missing values enabled.
      if (idrsnum == 2 && (miss_mode == 1 || miss_mode == 2)) {
        std::array<g2int, 20> drs_int = drs;
        drs_int[4] = 1;
        drs_int[7] = -999;
        drs_int[8] = -888;
        ASSERT_EQ(
            0, comunpack(cpack.data(), lcpack, lcpack, idrsnum, drs_int.data(),
                         static_cast<g2int>(src.size()), out.data()));
        EXPECT_FLOAT_EQ(-999.0f, out[0]);
        if (miss_mode == 2) {
          EXPECT_FLOAT_EQ(-888.0f, out[16]);
        }
      }
    }
  }
}

TEST(ComUnpackTest, RejectsInvalidParametersAndTruncatedStreams) {
  std::array<unsigned char, 32> short_buf{};
  std::array<g2float, 8> fld{};

  // 1. Excessive ngroups - 10 > ndpts / 2 -> -1.
  {
    std::array<g2int, 20> drs{};
    drs[9] = 20;
    EXPECT_EQ(
        -1, comunpack(short_buf.data(), 32, 32, 2, drs.data(), 8, fld.data()));
  }

  // 2. Negative group length reference -> -1.
  {
    std::array<g2int, 20> drs{};
    drs[9] = 1;
    drs[12] = -1;
    drs[14] = 8;
    EXPECT_EQ(
        -1, comunpack(short_buf.data(), 32, 32, 2, drs.data(), 8, fld.data()));
  }

  // 3. nbitsglen == 0 with inconsistent group lengths vs ndpts -> -1.
  {
    std::array<g2int, 20> drs{};
    drs[9] = 2;
    drs[12] = 3;
    drs[14] = 3;
    drs[15] = 0;
    EXPECT_EQ(
        -1, comunpack(short_buf.data(), 32, 32, 2, drs.data(), 8, fld.data()));
  }

  // 4. Truncated buffer when reading gref (nbitsgref = 8, cpack_length = 1) ->
  // -1.
  {
    std::array<g2int, 20> drs{};
    drs[3] = 8;
    drs[9] = 2;
    drs[12] = 4;
    drs[14] = 4;
    EXPECT_EQ(-1,
              comunpack(short_buf.data(), 1, 1, 2, drs.data(), 8, fld.data()));
  }

  // 5. Truncated buffer when reading gwidth (nbitsgref = 0, nbitsgwidth = 8) ->
  // -1.
  {
    std::array<g2int, 20> drs{};
    drs[9] = 2;
    drs[11] = 8;
    drs[12] = 4;
    drs[14] = 4;
    EXPECT_EQ(-1,
              comunpack(short_buf.data(), 1, 1, 2, drs.data(), 8, fld.data()));
  }

  // 6. Truncated buffer when reading glen (nbitsglen = 8, cpack_length = 1) ->
  // -1.
  {
    std::array<g2int, 20> drs{};
    drs[9] = 2;
    drs[12] = 1;
    drs[13] = 1;
    drs[14] = 4;
    drs[15] = 8;
    EXPECT_EQ(-1,
              comunpack(short_buf.data(), 1, 1, 2, drs.data(), 8, fld.data()));
  }

  // 7. DRT 5.3 with nbitsd == 0 hits zero-sd header branch and short data check
  // -> 1.
  {
    std::array<g2int, 20> drs{};
    drs[9] = 1;
    drs[10] = 8;
    drs[14] = 8;
    drs[16] = 1;
    drs[17] = 0;
    EXPECT_EQ(1,
              comunpack(short_buf.data(), 1, 1, 3, drs.data(), 8, fld.data()));
  }

  // 8. Group width overflow (-1), negative last-group length (-1),
  // group-length multiplication overflow (-1), width*len overflow (1), and
  // totBit overflow (1) checks in comunpack().
  {
    std::array<g2int, 20> drs{};
    drs[9] = 1;
    drs[10] = 0x7fffffff;
    drs[11] = 8;
    drs[14] = 4;
    std::array<unsigned char, 4> gw_bytes = {1, 0, 0, 0};
    EXPECT_EQ(-1,
              comunpack(gw_bytes.data(), 4, 32, 2, drs.data(), 4, fld.data()));

    drs = {};
    drs[9] = 1;
    drs[14] = -1;
    EXPECT_EQ(
        -1, comunpack(short_buf.data(), 32, 32, 2, drs.data(), 4, fld.data()));

    drs = {};
    drs[9] = 2;
    drs[12] = 1;
    drs[13] = 0x40000000;
    drs[14] = 2;
    drs[15] = 8;
    std::array<unsigned char, 4> len_bytes = {3, 1, 0, 0};
    EXPECT_EQ(-1,
              comunpack(len_bytes.data(), 4, 32, 2, drs.data(), 4, fld.data()));

    // glen[j] > INT_MAX / gwidth[j] -> 1.
    drs = {};
    drs[9] = 2;
    drs[10] = 0x20000000;
    drs[12] = 4;
    drs[14] = 4;
    EXPECT_EQ(
        1, comunpack(short_buf.data(), 32, 1024, 2, drs.data(), 8, fld.data()));

    // totBit > INT_MAX - width_mult_len across two 0x40000000-bit groups -> 1.
    drs = {};
    drs[9] = 2;
    drs[10] = 0x10000000;
    drs[12] = 4;
    drs[14] = 4;
    EXPECT_EQ(
        1, comunpack(short_buf.data(), 32, 1024, 2, drs.data(), 8, fld.data()));
  }

  // 9. Truncated payload inside data unpacking loop for miss_mode 0 and 1 ->
  // -1.
  for (g2int miss_mode : {0, 1}) {
    std::array<g2int, 20> drs{};
    drs[6] = miss_mode;
    drs[9] = 1;
    drs[10] = 8;
    drs[14] = 8;
    EXPECT_EQ(-1,
              comunpack(short_buf.data(), 2, 16, 2, drs.data(), 8, fld.data()));
  }
}

TEST(ComUnpackTest, ValidatesSpatialDifferencingIntOverflowBoundaries) {
  constexpr g2int kMaxPoints = 3;
  // DRT 5.3 stream layout with nbitsd=32 (drs[17]=4), ngroups=1, nbitsgwidth=0,
  // nbitsglen=0: big-endian ival1 (4B), [ival2 (4B) if order==2], 1-bit sign +
  // 31-bit minsd (4B), optional gref (4B if nbitsgref==32), then packed diffs.
  // Note: gbit() reads ival1/ival2/minsd with G2_UNKNOWN_SIZE, so the 12-byte
  // array keeps header reads in bounds even when cpack_length < 12.
  struct BoundaryCase {
    std::string_view name;
    g2int order;
    g2int miss_mode;
    g2int ndpts;
    g2int nbitsgref;
    g2int gwidth;
    g2int cpack_length;
    std::array<unsigned char, 12> reject_cpack;
    std::array<unsigned char, 12> accept_cpack;
    std::array<g2float, kMaxPoints> expected_out;
  };

  constexpr auto kCases = std::to_array<BoundaryCase>({
      // 1. 1st-order positive overflow in ifld[n] + minsd (comunpack.c:423).
      {
          .name = "order1_minsd_pos_overflow",
          .order = 1,
          .miss_mode = 0,
          .ndpts = 2,
          .nbitsgref = 0,
          .gwidth = 8,
          .cpack_length = 10,
          .reject_cpack = {0x00, 0x00, 0x00, 0x00,  // ival1 = 0
                           0x7f, 0xff, 0xff, 0xff,  // sign = 0, minsd = INT_MAX
                           0x00, 0x01},             // 8-bit diffs {0, 1}
          .accept_cpack = {0x00, 0x00, 0x00, 0x00,  // ival1 = 0
                           0x7f, 0xff, 0xff, 0xff,  // sign = 0, minsd = INT_MAX
                           0x00, 0x00},  // 8-bit diffs {0, 0} -> INT_MAX
          .expected_out = {0.0f, 2147483648.0f, 0.0f},
      },
      // 2. 1st-order negative overflow in ifld[n] + minsd (comunpack.c:424).
      // minsd's magnitude is 31 bits, so minsd >= -INT_MAX (minsd != INT_MIN
      // at comunpack.c:171 is unreachable for nbitsd <= 32). Reaching the guard
      // requires ifld[n] <= -2, achieved via nbitsgref=32 wrapping 0xfffffffe
      // to -2 (implementation-defined unsigned-to-int conversion in
      // gbits.c:62).
      {
          .name = "order1_minsd_neg_overflow",
          .order = 1,
          .miss_mode = 0,
          .ndpts = 2,
          .nbitsgref = 32,
          .gwidth = 0,
          .cpack_length = 12,
          .reject_cpack = {0x00, 0x00, 0x00, 0x00,  // ival1 = 0
                           0xff, 0xff, 0xff,
                           0xff,  // sign = 1, minsd = -INT_MAX
                           0xff, 0xff, 0xff, 0xfe},  // gref[0] = -2
          .accept_cpack = {0x00, 0x00, 0x00, 0x00,   // ival1 = 0
                           0xff, 0xff, 0xff,
                           0xff,  // sign = 1, minsd = -INT_MAX
                           0xff, 0xff, 0xff, 0xff},  // gref[0] = -1 -> INT_MIN
          .expected_out = {0.0f, -2147483648.0f, 0.0f},
      },
      // 3. 1st-order positive overflow in ifld[n] + ifld[n-1]
      // (comunpack.c:431).
      {
          .name = "order1_accum_pos_overflow",
          .order = 1,
          .miss_mode = 0,
          .ndpts = 2,
          .nbitsgref = 0,
          .gwidth = 8,
          .cpack_length = 10,
          .reject_cpack = {0x7f, 0xff, 0xff, 0xff,  // ival1 = INT_MAX
                           0x00, 0x00, 0x00, 0x00,  // sign = 0, minsd = 0
                           0x00, 0x01},  // 8-bit diffs {0, 1} -> INT_MAX + 1
          .accept_cpack = {0x7f, 0xff, 0xff, 0xff,  // ival1 = INT_MAX
                           0x00, 0x00, 0x00, 0x00,  // sign = 0, minsd = 0
                           0x00, 0x00},  // 8-bit diffs {0, 0} -> INT_MAX
          .expected_out = {2147483648.0f, 2147483648.0f, 0.0f},
      },
      // 4. 1st-order negative overflow in ifld[n] + ifld[n-1]
      // (comunpack.c:432).
      // Raw diffs {0, 0} (gwidth=0): n=1 gives ifld[1]=minsd; n=2 adds minsd
      // to ifld[1], overflowing when minsd=-INT_MAX and hitting INT_MIN when
      // minsd=-2^30.
      {
          .name = "order1_accum_neg_overflow",
          .order = 1,
          .miss_mode = 0,
          .ndpts = 3,
          .nbitsgref = 0,
          .gwidth = 0,
          .cpack_length = 8,
          .reject_cpack = {0x00, 0x00, 0x00, 0x00,  // ival1 = 0
                           0xff, 0xff, 0xff,
                           0xff},  // sign = 1, minsd = -INT_MAX
          .accept_cpack = {0x00, 0x00, 0x00, 0x00,   // ival1 = 0
                           0xc0, 0x00, 0x00, 0x00},  // minsd = -2^30 -> INT_MIN
          .expected_out = {0.0f, -1073741824.0f, -2147483648.0f},
      },
      // 5. 1st-order overflow via missing-value path (itemp = non,
      // comunpack.c:421). Point 0 is msng1 (0xff); points 1..2 unpack into
      // ifld[0..1] (non = 2).
      {
          .name = "order1_missing_mode_minsd_pos_overflow",
          .order = 1,
          .miss_mode = 1,
          .ndpts = 3,
          .nbitsgref = 0,
          .gwidth = 8,
          .cpack_length = 11,
          .reject_cpack = {0x00, 0x00, 0x00, 0x00,  // ival1 = 0
                           0x7f, 0xff, 0xff, 0xff,  // sign = 0, minsd = INT_MAX
                           0xff, 0x00, 0x01},       // {msng1, 0, 1}
          .accept_cpack = {0x00, 0x00, 0x00, 0x00,  // ival1 = 0
                           0x7f, 0xff, 0xff, 0xff,  // sign = 0, minsd = INT_MAX
                           0xff, 0x00, 0x00},       // {msng1, 0, 0} -> INT_MAX
          .expected_out = {-999.0f, 0.0f, 2147483648.0f},
      },
      // 6. 2nd-order positive overflow (tmp > INT_MAX, comunpack.c:449).
      // ival1=0, ival2=2^30, raw diff=0 -> 2*2^30 + minsd (INT_MAX+1 vs
      // INT_MAX).
      {
          .name = "order2_pos_overflow",
          .order = 2,
          .miss_mode = 0,
          .ndpts = 3,
          .nbitsgref = 0,
          .gwidth = 0,
          .cpack_length = 12,
          .reject_cpack = {0x00, 0x00, 0x00, 0x00,   // ival1 = 0
                           0x40, 0x00, 0x00, 0x00,   // ival2 = 2^30
                           0x00, 0x00, 0x00, 0x00},  // minsd = 0 -> INT_MAX + 1
          .accept_cpack = {0x00, 0x00, 0x00, 0x00,   // ival1 = 0
                           0x40, 0x00, 0x00, 0x00,   // ival2 = 2^30
                           0x80, 0x00, 0x00, 0x01},  // minsd = -1 -> INT_MAX
          .expected_out = {0.0f, 1073741824.0f, 2147483648.0f},
      },
      // 7. 2nd-order negative overflow (tmp < INT_MIN, comunpack.c:449).
      // ival1=INT_MAX, ival2=0, raw diff=0 -> -INT_MAX + minsd (INT_MIN-1 vs
      // INT_MIN).
      {
          .name = "order2_neg_overflow",
          .order = 2,
          .miss_mode = 0,
          .ndpts = 3,
          .nbitsgref = 0,
          .gwidth = 0,
          .cpack_length = 12,
          .reject_cpack = {0x7f, 0xff, 0xff, 0xff,  // ival1 = INT_MAX
                           0x00, 0x00, 0x00, 0x00,  // ival2 = 0
                           0x80, 0x00, 0x00,
                           0x02},                   // minsd = -2 -> INT_MIN - 1
          .accept_cpack = {0x7f, 0xff, 0xff, 0xff,  // ival1 = INT_MAX
                           0x00, 0x00, 0x00, 0x00,  // ival2 = 0
                           0x80, 0x00, 0x00, 0x01},  // minsd = -1 -> INT_MIN
          .expected_out = {2147483648.0f, 0.0f, -2147483648.0f},
      },
  });

  for (const BoundaryCase& tc : kCases) {
    SCOPED_TRACE(tc.name);
    ASSERT_LE(tc.ndpts, kMaxPoints);
    auto make_drs = [&tc] {
      std::array<g2int, 20> drs{};
      drs[3] = tc.nbitsgref;
      drs[4] = 1;             // integer missing value representation
      drs[6] = tc.miss_mode;  // missing value management
      drs[7] = -999;          // primary missing value (when miss_mode == 1)
      drs[9] = 1;             // ngroups = 1
      drs[10] = tc.gwidth;    // group width ref
      drs[14] = tc.ndpts;     // last-group length = ndpts
      drs[16] = tc.order;     // spatial differencing order
      drs[17] = 4;            // octets per SD value -> nbitsd = 32
      return drs;
    };

    // Overflowing input returns -1 without writing to out.
    {
      std::array<g2int, 20> drs = make_drs();
      // comunpack() takes non-const unsigned char*.
      std::array<unsigned char, 12> cpack = tc.reject_cpack;
      std::array<g2float, kMaxPoints> out{};
      EXPECT_EQ(-1, comunpack(cpack.data(), tc.cpack_length, tc.cpack_length, 3,
                              drs.data(), tc.ndpts, out.data()));
      EXPECT_THAT(out, Each(0.0f));
    }

    // Tight boundary control returns 0 and unpacks expected values.
    {
      std::array<g2int, 20> drs = make_drs();
      std::array<unsigned char, 12> cpack = tc.accept_cpack;
      std::array<g2float, kMaxPoints> out{};
      EXPECT_EQ(0, comunpack(cpack.data(), tc.cpack_length, tc.cpack_length, 3,
                             drs.data(), tc.ndpts, out.data()));
      for (g2int i = 0; i < tc.ndpts; ++i) {
        EXPECT_FLOAT_EQ(tc.expected_out[i], out[i]);
      }
    }
  }
}

}  // namespace
}  // namespace autotest2
