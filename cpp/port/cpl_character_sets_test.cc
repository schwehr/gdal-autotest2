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
// Tests for cpl_character_sets.c and cpl_character_sets.h.
// Note: In google3, port/cpl_character_sets.c is listed in textual_hdrs of
// //third_party/gdal:port_lib and compiled with C++ linkage by #include inside
// port/cpl_recode_stub.cpp. Also, google3 builds GDAL without iconv, and
// CPLRecode() unconditionally dispatches table-backed encodings to
// CPLRecodeStub() before any iconv path.
//
// See also:
//   https://github.com/OSGeo/gdal/blob/master/port/cpl_character_sets.h
//   https://github.com/OSGeo/gdal/blob/master/port/cpl_character_sets.c
//   https://github.com/OSGeo/gdal/blob/master/port/cpl_recode_stub.cpp

#include "third_party/gdal/port/cpl_character_sets.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>

#include "testing/base/public/gmock.h"
#include "testing/base/public/gunit.h"
#include "third_party/absl/cleanup/cleanup.h"
#include "third_party/gdal/autotest2/cpp/util/cpl_memory.h"
#include "third_party/gdal/autotest2/cpp/util/error_handler.h"
#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_string.h"

namespace autotest2 {
namespace {

using ::testing::HasSubstr;

// Pin the generated table typedef shape expected by CPLRecodeStub indexing
// (convTable[nChar - 128][0..2]).
static_assert(std::is_same_v<CPLCodePageConvTable, unsigned char[128][3]>);
static_assert(sizeof(CPLCodePageConvTable) == 128 * 3);

// const char* is intentional for NUL-terminated C API parameters.
struct EncodingTableSummaryCase {
  const char* encoding;
  const char* lowercase_encoding;
  std::string_view expected_unmapped_bytes;
  int expected_two_byte;
  int expected_three_byte;
};

constexpr EncodingTableSummaryCase kEncodingTableSummaries[] = {
    {.encoding = "CP437",
     .lowercase_encoding = "cp437",
     .expected_unmapped_bytes = "",
     .expected_two_byte = 66,
     .expected_three_byte = 62},
    {.encoding = "CP1250",
     .lowercase_encoding = "cp1250",
     .expected_unmapped_bytes = "\x81\x83\x88\x90\x98",
     .expected_two_byte = 106,
     .expected_three_byte = 17},
    {.encoding = "CP1251",
     .lowercase_encoding = "cp1251",
     .expected_unmapped_bytes = "\x98",
     .expected_two_byte = 109,
     .expected_three_byte = 18},
    {.encoding = "CP1252",
     .lowercase_encoding = "cp1252",
     .expected_unmapped_bytes = "\x81\x8D\x8F\x90\x9D",
     .expected_two_byte = 106,
     .expected_three_byte = 17},
    {.encoding = "ISO-8859-2",
     .lowercase_encoding = "iso-8859-2",
     .expected_unmapped_bytes = "",
     .expected_two_byte = 128,
     .expected_three_byte = 0},
    {.encoding = "ISO-8859-15",
     .lowercase_encoding = "iso-8859-15",
     .expected_unmapped_bytes = "",
     .expected_two_byte = 127,
     .expected_three_byte = 1},
};

// Pins the closed set of 6 table-backed encodings in cpl_character_sets.c.
// Note: CPLGetConversionTableToUTF8 uses EQUAL() (strcasecmp) without a null
// check, so pszEncoding must be non-null.
TEST(CplCharacterSetsTest, UnsupportedEncodingsReturnNull) {
  constexpr const char* kUnsupportedEncodings[] = {
      "",           "ASCII",      "UTF-8",  "ISO-8859-1", "ISO-8859-3",
      "ISO-8859-5", "ISO_8859_2", "CP850",  "CP1253",     "KOI8-R",
      "UCS-2",      "UTF-16",     "CP4370", " CP437",
  };
  for (const char* encoding : kUnsupportedEncodings) {
    SCOPED_TRACE(encoding);
    EXPECT_EQ(nullptr, CPLGetConversionTableToUTF8(encoding));
  }
}

TEST(CplCharacterSetsTest, SupportedEncodingsStructureAndUtf8Validity) {
  std::set<const CPLCodePageConvTable*> distinct_tables;

  for (const EncodingTableSummaryCase& tc : kEncodingTableSummaries) {
    SCOPED_TRACE(tc.encoding);
    const CPLCodePageConvTable* table =
        CPLGetConversionTableToUTF8(tc.encoding);
    ASSERT_NE(nullptr, table);
    EXPECT_EQ(table, CPLGetConversionTableToUTF8(tc.lowercase_encoding));
    distinct_tables.insert(table);

    std::string actual_unmapped;
    std::set<std::array<unsigned char, 3>> unique_mapped_entries;
    int two_byte_count = 0;
    int three_byte_count = 0;

    for (int i = 0; i < 128; ++i) {
      SCOPED_TRACE(i);
      const unsigned char b0 = (*table)[i][0];
      const unsigned char b1 = (*table)[i][1];
      const unsigned char b2 = (*table)[i][2];

      if (b0 == 0) {
        EXPECT_EQ(0, b1);
        EXPECT_EQ(0, b2);
        actual_unmapped.push_back(static_cast<char>(0x80 + i));
      } else if (b2 == 0) {
        // Pins the CPLAssert(convTable[nShiftedChar][1]) invariant in
        // CPLRecodeStub (port/cpl_recode_stub.cpp:194).
        EXPECT_NE(0, b1);
        const char utf8_seq[3] = {static_cast<char>(b0), static_cast<char>(b1),
                                  '\0'};
        // Structural UTF-8 validation via CPLIsUTF8 (utf8test in
        // cpl_recode_stub.cpp).
        EXPECT_EQ(TRUE, CPLIsUTF8(utf8_seq, 2));
        unique_mapped_entries.insert({b0, b1, b2});
        ++two_byte_count;
      } else {
        EXPECT_NE(0, b1);
        const char utf8_seq[4] = {static_cast<char>(b0), static_cast<char>(b1),
                                  static_cast<char>(b2), '\0'};
        EXPECT_EQ(TRUE, CPLIsUTF8(utf8_seq, 3));
        unique_mapped_entries.insert({b0, b1, b2});
        ++three_byte_count;
      }
    }

    EXPECT_EQ(tc.expected_unmapped_bytes, actual_unmapped);
    EXPECT_EQ(tc.expected_two_byte, two_byte_count);
    EXPECT_EQ(tc.expected_three_byte, three_byte_count);
    // Every mapped byte in a single-byte codepage maps to a distinct UTF-8
    // character sequence.
    EXPECT_EQ(tc.expected_two_byte + tc.expected_three_byte,
              static_cast<int>(unique_mapped_entries.size()));
  }

  EXPECT_EQ(std::size(kEncodingTableSummaries), distinct_tables.size());
}

struct EntryCheckCase {
  const char* encoding;
  uint8_t byte_val;
  std::array<unsigned char, 3> expected_utf8;
};

constexpr EntryCheckCase kKnownEntryCases[] = {
    // CP437: 0x80 -> U+00C7 ('Ç'), 0x9E -> U+20A7 ('₧'), 0xFF -> U+00A0 (NBSP).
    {.encoding = "CP437",
     .byte_val = 0x80,
     .expected_utf8 = {0xC3, 0x87, 0x00}},
    {.encoding = "CP437",
     .byte_val = 0x9E,
     .expected_utf8 = {0xE2, 0x82, 0xA7}},
    {.encoding = "CP437",
     .byte_val = 0xFF,
     .expected_utf8 = {0xC2, 0xA0, 0x00}},
    // CP1250: 0x80 -> U+20AC ('€'), 0x81 -> unmapped, 0x8A -> U+0160 ('Š'),
    // 0xFF -> U+02D9 ('˙').
    {.encoding = "CP1250",
     .byte_val = 0x80,
     .expected_utf8 = {0xE2, 0x82, 0xAC}},
    {.encoding = "CP1250",
     .byte_val = 0x81,
     .expected_utf8 = {0x00, 0x00, 0x00}},
    {.encoding = "CP1250",
     .byte_val = 0x8A,
     .expected_utf8 = {0xC5, 0xA0, 0x00}},
    {.encoding = "CP1250",
     .byte_val = 0xFF,
     .expected_utf8 = {0xCB, 0x99, 0x00}},
    // CP1251: 0x80 -> U+0402 ('Ђ'), 0x82 -> U+201A ('‚'), 0x98 -> unmapped,
    // 0xFF -> U+044F ('я').
    {.encoding = "CP1251",
     .byte_val = 0x80,
     .expected_utf8 = {0xD0, 0x82, 0x00}},
    {.encoding = "CP1251",
     .byte_val = 0x82,
     .expected_utf8 = {0xE2, 0x80, 0x9A}},
    {.encoding = "CP1251",
     .byte_val = 0x98,
     .expected_utf8 = {0x00, 0x00, 0x00}},
    {.encoding = "CP1251",
     .byte_val = 0xFF,
     .expected_utf8 = {0xD1, 0x8F, 0x00}},
    // CP1252: 0x80 -> U+20AC ('€'), 0x81 -> unmapped, 0x83 -> U+0192 ('ƒ'),
    // 0xFF -> U+00FF ('ÿ').
    {.encoding = "CP1252",
     .byte_val = 0x80,
     .expected_utf8 = {0xE2, 0x82, 0xAC}},
    {.encoding = "CP1252",
     .byte_val = 0x81,
     .expected_utf8 = {0x00, 0x00, 0x00}},
    {.encoding = "CP1252",
     .byte_val = 0x83,
     .expected_utf8 = {0xC6, 0x92, 0x00}},
    {.encoding = "CP1252",
     .byte_val = 0xFF,
     .expected_utf8 = {0xC3, 0xBF, 0x00}},
    // ISO-8859-2: 0x80 -> U+0080, 0xA1 -> U+0104 ('Ą'), 0xFF -> U+02D9 ('˙').
    {.encoding = "ISO-8859-2",
     .byte_val = 0x80,
     .expected_utf8 = {0xC2, 0x80, 0x00}},
    {.encoding = "ISO-8859-2",
     .byte_val = 0xA1,
     .expected_utf8 = {0xC4, 0x84, 0x00}},
    {.encoding = "ISO-8859-2",
     .byte_val = 0xFF,
     .expected_utf8 = {0xCB, 0x99, 0x00}},
    // ISO-8859-15: 0x80 -> U+0080, 0xA4 -> U+20AC ('€'), 0xFF -> U+00FF ('ÿ').
    {.encoding = "ISO-8859-15",
     .byte_val = 0x80,
     .expected_utf8 = {0xC2, 0x80, 0x00}},
    {.encoding = "ISO-8859-15",
     .byte_val = 0xA4,
     .expected_utf8 = {0xE2, 0x82, 0xAC}},
    {.encoding = "ISO-8859-15",
     .byte_val = 0xFF,
     .expected_utf8 = {0xC3, 0xBF, 0x00}},
};

static_assert(
    std::all_of(std::begin(kKnownEntryCases), std::end(kKnownEntryCases),
                [](const EntryCheckCase& c) { return c.byte_val >= 0x80; }));

TEST(CplCharacterSetsTest, KnownTableEntriesMatchExpectedUtf8Bytes) {
  for (const EntryCheckCase& tc : kKnownEntryCases) {
    SCOPED_TRACE(tc.encoding);
    SCOPED_TRACE(static_cast<int>(tc.byte_val));
    const CPLCodePageConvTable* table =
        CPLGetConversionTableToUTF8(tc.encoding);
    ASSERT_NE(nullptr, table);
    const size_t idx = tc.byte_val - 0x80;
    const std::array<unsigned char, 3> actual = {
        (*table)[idx][0], (*table)[idx][1], (*table)[idx][2]};
    EXPECT_EQ(tc.expected_utf8, actual);
  }
}

TEST(CplCharacterSetsTest, EndToEndRecodeSkipsUnmappedBytesWithWarning) {
  WithQuietHandler quiet_handler;
  CPLErrorReset();
  CPLClearRecodeWarningFlags();
  absl::Cleanup reset_error_state = [] {
    CPLErrorReset();
    CPLClearRecodeWarningFlags();
  };

  // 1) Mapped-only input in CP1252: 'A' (0x41), 0x80 ('€' -> E2 82 AC),
  // 0xFF ('ÿ' -> C3 BF) succeeds with no warning.
  {
    std::unique_ptr<char, CplFreeDeleter> recoded(
        CPLRecode("A\x80\xFF", "CP1252", CPL_ENC_UTF8));
    ASSERT_NE(nullptr, recoded);
    EXPECT_STREQ("A\xE2\x82\xAC\xC3\xBF", recoded.get());
    EXPECT_EQ(CE_None, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_None, CPLGetLastErrorNo());
    EXPECT_STREQ("", CPLGetLastErrorMsg());
  }

  // 2) Input with unmapped byte 0x81 in CP1252 skips 0x81 and emits the
  // one-shot bHaveWarned2 warning.
  {
    std::unique_ptr<char, CplFreeDeleter> recoded(
        CPLRecode("A\x80\x81\xFF", "CP1252", CPL_ENC_UTF8));
    ASSERT_NE(nullptr, recoded);
    EXPECT_STREQ("A\xE2\x82\xAC\xC3\xBF", recoded.get());
    EXPECT_EQ(CE_Warning, CPLGetLastErrorType());
    EXPECT_EQ(CPLE_AppDefined, CPLGetLastErrorNo());
    EXPECT_THAT(CPLGetLastErrorMsg(),
                HasSubstr("couldn't be converted correctly from CP1252 to "
                          "UTF-8"));
  }

  // 3) Subsequent unmapped byte conversion does not re-emit the warning until
  // CPLClearRecodeWarningFlags() is called.
  CPLErrorReset();
  {
    std::unique_ptr<char, CplFreeDeleter> recoded(
        CPLRecode("A\x81", "CP1252", CPL_ENC_UTF8));
    ASSERT_NE(nullptr, recoded);
    EXPECT_STREQ("A", recoded.get());
    EXPECT_EQ(CE_None, CPLGetLastErrorType());
    EXPECT_STREQ("", CPLGetLastErrorMsg());
  }
}

}  // namespace
}  // namespace autotest2
