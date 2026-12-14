// Copyright 2024 Google LLC
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "google/cloud/odbc/bq_driver/internal/odbc_type_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/internal/diagnostic_records.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {

using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;

TEST(StringValueToOutputBufferResponse,
     SuccessWhenDestBufferLenGreaterThanSrcLen) {
  std::string expected = "sample-test";
  SQLSMALLINT str_len;
  SQLSMALLINT buffer_len = 15;
  SQLCHAR dest[15];

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_TRUE(status_record.ok());
  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("sample-test", actual);
  EXPECT_EQ(11, str_len);
}

TEST(StringValueToOutputBufferResponse,
     SuccessWhenDestBufferLenGreaterThanSrcLenWithSqlIntegerOutputExplicit) {
  std::string expected = "sample-test";
  SQLINTEGER str_len;
  SQLINTEGER buffer_len = 15;
  SQLCHAR dest[15];

  StatusRecord status_record = StringValueToOutputBufferResponse<SQLINTEGER>(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_TRUE(status_record.ok());
  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("sample-test", actual);
  EXPECT_EQ(11, str_len);
}

TEST(StringValueToOutputBufferResponse,
     SuccessWhenDestBufferLenGreaterThanSrcLenWithSqlIntegerOutputImplicit) {
  std::string expected = "sample-test";
  SQLINTEGER str_len;
  SQLINTEGER buffer_len = 15;
  SQLCHAR dest[15];

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_TRUE(status_record.ok());
  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("sample-test", actual);
  EXPECT_EQ(11, str_len);
}

TEST(StringValueToOutputBufferResponse,
     SuccessWithInfoWhenDestBufferLenLessThanSrcLen) {
  std::string expected = "sample-test";
  SQLSMALLINT str_len;
  SQLSMALLINT buffer_len = 5;
  SQLCHAR dest[5];

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01004(), status_record.sql_state);
  EXPECT_EQ("String data, right truncated", status_record.message);
  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("samp", actual);
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), str_len);
}

TEST(StringValueToOutputBufferResponse,
     SuccessWithInfoWhenDestBufferLenEqualsSrcLen) {
  std::string expected = "sampl";
  SQLSMALLINT str_len;
  SQLSMALLINT buffer_len = 5;
  SQLCHAR dest[5];

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01004(), status_record.sql_state);
  EXPECT_EQ("String data, right truncated", status_record.message);
  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("samp", actual);
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), str_len);
}

TEST(StringValueToOutputBufferResponse,
     TruncationWithoutWriteWhenDestBufferLenIsZero) {
  std::string expected = "sample-test";
  SQLSMALLINT str_len = 0;
  SQLSMALLINT buffer_len = 0;
  std::vector<SQLCHAR> dest(15, 0xABU);

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected, dest.data(), buffer_len, &str_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01004(), status_record.sql_state);
  EXPECT_EQ("String data, right truncated", status_record.message);
  EXPECT_EQ(11, str_len);
  for (SQLCHAR byte : dest) {
    EXPECT_EQ(0xABU, byte);
  }
}

TEST(StringValueToOutputBufferResponse,
     SuccessWithoutWriteWhenSrcAndBufferLenAreZero) {
  std::string expected;
  SQLSMALLINT str_len = -1;
  SQLSMALLINT buffer_len = 0;
  std::vector<SQLCHAR> dest(4, 0xCDU);

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected, dest.data(), buffer_len, &str_len);

  ASSERT_TRUE(status_record.ok());
  EXPECT_EQ(0, str_len);
  for (SQLCHAR byte : dest) {
    EXPECT_EQ(0xCDU, byte);
  }
}

TEST(StringValueToOutputBufferResponse, NullBufferLengthProbe) {
  std::string expected = "sample-test";
  SQLSMALLINT str_len = 0;

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected, nullptr, SQLSMALLINT{0}, &str_len);

  ASSERT_TRUE(status_record.ok());
  EXPECT_EQ(11, str_len);
}

TEST(StringValueToOutputBufferResponse, SingleByteBufferWritesOnlyNul) {
  std::string expected = "sample-test";
  SQLSMALLINT str_len = -1;
  SQLSMALLINT buffer_len = 1;
  std::vector<SQLCHAR> dest(4, 0xEFU);

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected, dest.data(), buffer_len, &str_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01004(), status_record.sql_state);
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), str_len);
  EXPECT_EQ('\0', dest[0]);
  EXPECT_EQ(0xEFU, dest[1]);
}

TEST(StringValueToOutputBufferResponse, ClampsLengthToTargetIntegerMax) {
  std::string large(40000U, 'x');
  SQLSMALLINT str_len = 0;

  StatusRecord null_status = StringValueToOutputBufferResponse(
      large, nullptr, SQLSMALLINT{0}, &str_len);
  ASSERT_TRUE(null_status.ok());
  EXPECT_EQ(std::numeric_limits<SQLSMALLINT>::max(), str_len);

  SQLCHAR canary = 0x5AU;
  str_len = 0;
  StatusRecord zero_status = StringValueToOutputBufferResponse(
      large, &canary, SQLSMALLINT{0}, &str_len);
  ASSERT_FALSE(zero_status.ok());
  EXPECT_EQ(SQLStates::k_01004(), zero_status.sql_state);
  EXPECT_EQ(std::numeric_limits<SQLSMALLINT>::max(), str_len);
  EXPECT_EQ(0x5AU, canary);
}

TEST(StringValueToOutputBufferResponse, SuccessWhenStcLenLenIsZero) {
  std::string expected;
  SQLSMALLINT str_len;
  SQLSMALLINT buffer_len = 15;
  SQLCHAR dest[15];

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_TRUE(status_record.ok());
  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("", actual);
  EXPECT_EQ(0, str_len);
}

TEST(StringValueToOutputBufferResponse, FailureWhenBufferLenIsNegative) {
  std::string expected = "sample-test";
  SQLSMALLINT str_len;
  SQLSMALLINT buffer_len = -15;
  SQLCHAR dest[15];

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_HY090(), status_record.sql_state);
  EXPECT_EQ("Buffer length is negative", status_record.message);
  EXPECT_EQ(11, str_len);
}

TEST(IntValueToOutputBufferResponse, SuccessWithSqlInteger) {
  int expected = 42;
  SQLSMALLINT str_len;
  SQLINTEGER dest[15];

  SQLRETURN return_code =
      IntValueToOutputBufferResponse<SQLINTEGER>(expected, dest, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(42, *dest);
  EXPECT_EQ(sizeof(SQLINTEGER), str_len);
}

TEST(IntValueToOutputBufferResponse, SuccessWhenDestIsNull) {
  int expected = 42;
  SQLSMALLINT str_len;

  SQLRETURN return_code =
      IntValueToOutputBufferResponse<SQLINTEGER>(expected, nullptr, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(sizeof(SQLINTEGER), str_len);
}

TEST(IntValueToOutputBufferResponse, SuccessWithSqlLen) {
  int expected = 42;
  SQLSMALLINT str_len;
  SQLLEN dest[15];

  SQLRETURN return_code =
      IntValueToOutputBufferResponse<SQLLEN>(expected, dest, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(42, *dest);
  EXPECT_EQ(sizeof(SQLLEN), str_len);
}

TEST(IntValueToOutputBufferResponse, SuccessWithSqlLenOutputSqlInteger) {
  int expected = 42;
  SQLINTEGER str_len;
  SQLLEN dest[15];

  SQLRETURN return_code = IntValueToOutputBufferResponse<SQLLEN, SQLINTEGER>(
      expected, dest, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(42, *dest);
  EXPECT_EQ(sizeof(SQLLEN), str_len);
}

TEST(IntValueToOutputBufferResponse, SuccessWithImplicitSqlLen) {
  SQLLEN expected = 42;
  SQLSMALLINT str_len;
  SQLLEN dest[15];

  SQLRETURN return_code =
      IntValueToOutputBufferResponse(expected, dest, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(42, *dest);
  EXPECT_EQ(sizeof(SQLLEN), str_len);
}

TEST(IntValueToOutputBufferResponse,
     SuccessWithImplicitSqlLenOutputSqlInteger) {
  SQLLEN expected = 42;
  SQLINTEGER str_len;
  SQLLEN dest[15];

  SQLRETURN return_code =
      IntValueToOutputBufferResponse(expected, dest, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(42, *dest);
  EXPECT_EQ(sizeof(SQLLEN), str_len);
}

TEST(AddressToPointer, SetPointer) {
  SQLSMALLINT ptr[] = {1, 2, 3};
  SQLSMALLINT* out_buf = nullptr;
  SQLINTEGER str_len = 0;

  SQLRETURN return_code = AddressToPointer(ptr, &out_buf, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(ptr, out_buf);
  EXPECT_EQ(1, out_buf[0]);
  EXPECT_EQ(2, out_buf[1]);
  EXPECT_EQ(3, out_buf[2]);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(AddressToPointer, SetPointerToNull) {
  SQLSMALLINT* out_buf = nullptr;
  SQLINTEGER str_len = 0;

  SQLRETURN return_code = AddressToPointer(nullptr, &out_buf, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(nullptr, out_buf);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(AddressToPointer, SetPointerToNullWhenWasNotNull) {
  SQLSMALLINT value = 5;
  SQLSMALLINT* out_buf = &value;
  SQLINTEGER str_len = 0;

  SQLRETURN return_code = AddressToPointer(nullptr, &out_buf, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(nullptr, out_buf);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(AddressToPointer, DoNotSetPointerToNull) {
  SQLSMALLINT ptr[] = {1, 2, 3};
  SQLINTEGER str_len = 0;

  SQLRETURN return_code = AddressToPointer(ptr, nullptr, &str_len);

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(AddressToPointer, SetPointerNullStrLen) {
  SQLSMALLINT ptr[] = {1, 2, 3};
  SQLSMALLINT* out_buf = nullptr;

  SQLRETURN return_code =
      AddressToPointer(ptr, &out_buf, static_cast<SQLSMALLINT*>(nullptr));

  ASSERT_EQ(SQL_SUCCESS, return_code);
  EXPECT_EQ(ptr, out_buf);
  EXPECT_EQ(1, out_buf[0]);
  EXPECT_EQ(2, out_buf[1]);
  EXPECT_EQ(3, out_buf[2]);
}

TEST(WStrToOutputBufferResponse, SuccessWhenDestBufferLenGreaterThanSrcLen) {
  std::wstring expected = L"sample-test";
  SQLSMALLINT buffer_len = 15;
  SQLWCHAR dest[15];
  SQLLEN res_len = 0;

  StatusRecord status_record = WStrToOutputBufferResponse(
      expected, dest, buffer_len, expected.size(), 0, &res_len);

  ASSERT_TRUE(status_record.ok());
  std::wstring actual = SQLWcharToWstring(dest);
  EXPECT_EQ(L"sample-test", actual);
  EXPECT_EQ(res_len, expected.size() * sizeof(SQLWCHAR));
}

TEST(WStrToOutputBufferResponse,
     SuccessWithInfoWhenDestBufferLenLessThanSrcLen) {
  std::wstring expected = L"sample-test";
  SQLSMALLINT buffer_len = 5;
  SQLWCHAR dest[5];
  SQLLEN res_len = 0;

  StatusRecord status_record = WStrToOutputBufferResponse(
      expected, dest, buffer_len, expected.size(), 0, &res_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01004(), status_record.sql_state);
  EXPECT_EQ("Data truncated", status_record.message);
  std::wstring actual = SQLWcharToWstring(dest);
  EXPECT_EQ(L"samp", actual);
  EXPECT_EQ(res_len, (buffer_len * sizeof(SQLWCHAR)));
}

TEST(WStrToOutputBufferResponse, SuccessWithInfoWhenDestBufferLenEqualsSrcLen) {
  std::wstring expected = L"sampl";
  SQLSMALLINT buffer_len = 5;
  SQLWCHAR dest[5];
  SQLLEN res_len = 0;

  StatusRecord status_record = WStrToOutputBufferResponse(
      expected, dest, buffer_len, expected.size(), 0, &res_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01004(), status_record.sql_state);
  EXPECT_EQ("Data truncated", status_record.message);
  std::wstring actual = SQLWcharToWstring(dest);
  EXPECT_EQ(L"samp", actual);
  EXPECT_EQ(res_len, (buffer_len * sizeof(SQLWCHAR)));
}

TEST(WStrToOutputBufferResponse, SuccessWhenStcLenLenIsZero) {
  std::wstring expected;
  SQLSMALLINT buffer_len = 15;
  SQLWCHAR dest[15];
  SQLLEN res_len = 0;

  StatusRecord status_record = WStrToOutputBufferResponse(
      expected, dest, buffer_len, expected.size(), 0, &res_len);

  ASSERT_TRUE(status_record.ok());
  std::wstring actual = SQLWcharToWstring(dest);
  EXPECT_EQ(L"", actual);
  EXPECT_EQ(0, res_len);
}

TEST(WStrToOutputBufferResponse, FailureWhenBufferLenIsNegative) {
  std::wstring expected = L"sample-test";
  SQLSMALLINT buffer_len = -15;
  SQLWCHAR dest[15];
  SQLLEN res_len = 0;

  StatusRecord status_record = WStrToOutputBufferResponse(
      expected, dest, buffer_len, expected.size(), 0, &res_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Buffer length is insufficient", status_record.message);
}

TEST(WStrToOutputBufferResponse, FailureWhenBufferLenIsZeroNoWrite) {
  std::wstring expected = L"sample-test";
  std::vector<uint8_t> dest(16, 0xCC);
  SQLLEN res_len = -1;

  StatusRecord status_record = WStrToOutputBufferResponse(
      expected, dest.data(), 0, expected.size(), 0, &res_len);

  ASSERT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Buffer length is insufficient", status_record.message);
  EXPECT_EQ(std::vector<uint8_t>(16, 0xCC), dest);
}

TEST(WriteWideToWireBufferTruncating, FitsWithNulTermination) {
  std::wstring src = L"BigQuery";
  std::vector<SQLWCHAR> dest(16, static_cast<SQLWCHAR>(0x7F7F));

  size_t required_bytes = 0;
  StatusRecord status = WriteWideToWireBufferTruncating(
      src, OutputBuffer{dest.data(), dest.size() * sizeof(SQLWCHAR)},
      &required_bytes);

  ASSERT_TRUE(status.ok());
  EXPECT_EQ(WireCharsToBytes(src.size()), required_bytes);
  EXPECT_EQ(src, SQLWcharToWstring(dest.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), dest[src.size()]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x7F7F), dest[src.size() + 1]);
}

TEST(WriteWideToWireBufferTruncating,
     TruncatesAndNulTerminatesWhenEqualOrSmall) {
  std::wstring src = L"sample";
  std::vector<SQLWCHAR> dest(7, static_cast<SQLWCHAR>(0x5A5A));

  // Capacity == src.size() code units (6) leaves room for 5 chars + NUL;
  // index 6 is canary.
  size_t required_bytes = 0;
  StatusRecord status = WriteWideToWireBufferTruncating(
      src, OutputBuffer{dest.data(), WireCharsToBytes(6)}, &required_bytes);

  ASSERT_FALSE(status.ok());
  EXPECT_EQ(SQLStates::k_01004(), status.sql_state);
  EXPECT_EQ(WireCharsToBytes(src.size()), required_bytes);
  EXPECT_EQ(L"sampl", SQLWcharToWstring(dest.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), dest[5]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x5A5A), dest[6]);
}

TEST(WriteWideToWireBufferTruncating, NullAndZeroCapacityGuards) {
  std::wstring src = L"sample";
  size_t required_bytes = 0;
  EXPECT_TRUE(WriteWideToWireBufferTruncating(src, OutputBuffer{nullptr, 0},
                                              &required_bytes)
                  .ok());
  EXPECT_EQ(WireCharsToBytes(src.size()), required_bytes);
  EXPECT_TRUE(
      WriteWideToWireBufferTruncating(src, OutputBuffer{nullptr, 10}).ok());

  auto canary = static_cast<SQLWCHAR>(0x1234);
  StatusRecord zero_cap =
      WriteWideToWireBufferTruncating(src, OutputBuffer{&canary, 0});
  ASSERT_FALSE(zero_cap.ok());
  EXPECT_EQ(SQLStates::k_01004(), zero_cap.sql_state);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x1234), canary);

  // Byte capacity smaller than a single wire code unit must not write a
  // partial NUL terminator.
  if (WireWcharSize() > 1) {
    StatusRecord sub_unit =
        WriteWideToWireBufferTruncating(src, OutputBuffer{&canary, 1});
    ASSERT_FALSE(sub_unit.ok());
    EXPECT_EQ(SQLStates::k_01004(), sub_unit.sql_state);
    EXPECT_EQ(static_cast<SQLWCHAR>(0x1234), canary);
  }

  std::vector<SQLWCHAR> one_cap(2, static_cast<SQLWCHAR>(0x1234));
  StatusRecord empty_ok = WriteWideToWireBufferTruncating(
      L"", OutputBuffer{one_cap.data(), WireCharsToBytes(1)});
  EXPECT_TRUE(empty_ok.ok());
  EXPECT_EQ(static_cast<SQLWCHAR>(0), one_cap[0]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x1234), one_cap[1]);
}

#ifndef _WIN32
TEST(WriteWideToWireBufferTruncating, Utf8WireEncodingRespectsMultibyteBounds) {
  struct EncodingGuard {
    ~EncodingGuard() { SetWcharEncodingFromConfig(""); }
  } guard;
  SetWcharEncodingFromConfig("UTF-8");

  // "a" (1B) + "é" (2B) + "東" (3B) = 6 UTF-8 bytes
  auto wstr_or = Utf8ToUtf16("a\xC3\xA9\xE6\x9D\xB1");
  ASSERT_TRUE(wstr_or.Ok());
  EXPECT_EQ(6U, WireCharCount(*wstr_or));

  // Capacity 5 bytes -> max 4 payload bytes; "東" starts at byte 3 (3B), so
  // step-back must stop after "aé" (3 bytes) + NUL at index 3, leaving canary
  // at index 5 untouched.
  std::vector<unsigned char> buf(8, 0xCC);
  size_t required_bytes = 0;
  StatusRecord status = WriteWideToWireBufferTruncating(
      *wstr_or, OutputBuffer{buf.data(), 5}, &required_bytes);
  ASSERT_FALSE(status.ok());
  EXPECT_EQ(SQLStates::k_01004(), status.sql_state);
  EXPECT_EQ(6U, required_bytes);
  EXPECT_STREQ("a\xC3\xA9", reinterpret_cast<char const*>(buf.data()));
  EXPECT_EQ(0xCCU, buf[5]);
}

TEST(WriteWideToWireBufferTruncating, Utf16WireEncodingTruncatesAndTerminates) {
  struct EncodingGuard {
    ~EncodingGuard() { SetWcharEncodingFromConfig(""); }
  } guard;
  SetWcharEncodingFromConfig("UTF-16LE");

  std::wstring src = L"hello";
  EXPECT_EQ(5U, WireCharCount(src));
  std::vector<uint16_t> buf(5, 0xBEEF);
  size_t required_bytes = 0;
  StatusRecord status = WriteWideToWireBufferTruncating(
      src, OutputBuffer{buf.data(), 8}, &required_bytes);
  ASSERT_FALSE(status.ok());
  EXPECT_EQ(SQLStates::k_01004(), status.sql_state);
  EXPECT_EQ(10U, required_bytes);
  EXPECT_EQ(static_cast<uint16_t>('h'), buf[0]);
  EXPECT_EQ(static_cast<uint16_t>('e'), buf[1]);
  EXPECT_EQ(static_cast<uint16_t>('l'), buf[2]);
  EXPECT_EQ(0U, buf[3]);
  EXPECT_EQ(0xBEEFU, buf[4]);
}

TEST(WriteWideToWireBufferTruncating, Utf16WireEncodingHandlesOddByteCapacity) {
  struct EncodingGuard {
    ~EncodingGuard() { SetWcharEncodingFromConfig(""); }
  } guard;
  SetWcharEncodingFromConfig("UTF-16LE");

  std::wstring src = L"hello";
  // 5 bytes holds 2 UTF-16LE code units (1 char + NUL = 4 bytes); byte 4 must
  // remain untouched.
  std::vector<unsigned char> buf(6, 0xAA);
  size_t required_bytes = 0;
  StatusRecord status = WriteWideToWireBufferTruncating(
      src, OutputBuffer{buf.data(), 5}, &required_bytes);
  ASSERT_FALSE(status.ok());
  EXPECT_EQ(SQLStates::k_01004(), status.sql_state);
  EXPECT_EQ(10U, required_bytes);
  EXPECT_EQ('h', buf[0]);
  EXPECT_EQ(0U, buf[1]);
  EXPECT_EQ(0U, buf[2]);
  EXPECT_EQ(0U, buf[3]);
  EXPECT_EQ(0xAAU, buf[4]);
  EXPECT_EQ(0xAAU, buf[5]);
}

TEST(WStrToOutputBufferResponse, Utf8WireEncodingUsesUtf8ByteLength) {
  struct EncodingGuard {
    ~EncodingGuard() { SetWcharEncodingFromConfig(""); }
  } guard;
  SetWcharEncodingFromConfig("UTF-8");

  // "aé" -> 2 wide chars, 3 UTF-8 bytes
  auto wstr_or = Utf8ToUtf16("a\xC3\xA9");
  ASSERT_TRUE(wstr_or.Ok());
  auto const src_len = static_cast<SQLINTEGER>(wstr_or->size());

  // Buffer of 4 bytes fits 3 UTF-8 bytes + NUL without overflow.
  std::vector<unsigned char> buf(6, 0xCCU);
  SQLLEN res_len = 0;
  StatusRecord ok_status = WStrToOutputBufferResponse(
      *wstr_or, buf.data(), 4, src_len, src_len + 1, &res_len);
  EXPECT_TRUE(ok_status.ok());
  EXPECT_EQ(3, res_len);
  EXPECT_STREQ("a\xC3\xA9", reinterpret_cast<char const*>(buf.data()));
  EXPECT_EQ(0xCCU, buf[4]);

  // Buffer of 3 bytes cannot fit 3 UTF-8 bytes + NUL -> returns 22003 without
  // writing past buffer bounds.
  std::fill(buf.begin(), buf.end(), 0xCCU);
  res_len = -1;
  StatusRecord small_status = WStrToOutputBufferResponse(
      *wstr_or, buf.data(), 3, src_len, src_len + 1, &res_len);
  EXPECT_FALSE(small_status.ok());
  EXPECT_EQ(SQLStates::k_22003(), small_status.sql_state);
  EXPECT_EQ(std::vector<unsigned char>(6, 0xCCU), buf);
}
#endif

TEST(BoundedCopyToDataBuffer, CharFit) {
  std::string const src = "hello";
  SQLLEN const buflen = 10;
  std::vector<char> buf(buflen + 4, '\xAA');
  SQLLEN res_len = -1;
  DataBuffer dest{SQL_C_CHAR, buf.data(), buflen, &res_len};

  StatusRecord status =
      BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/true);

  EXPECT_TRUE(status.ok());
  EXPECT_EQ(res_len, 5);
  EXPECT_STREQ(buf.data(), "hello");
  for (size_t i = buflen; i < buf.size(); ++i) {
    EXPECT_EQ(buf[i], '\xAA');
  }
}

TEST(BoundedCopyToDataBuffer, CharExactFit) {
  std::string const src = "hello";
  SQLLEN const buflen = 6;  // 5 chars + NUL
  std::vector<char> buf(buflen + 4, '\xAA');
  SQLLEN res_len = -1;
  DataBuffer dest{SQL_C_CHAR, buf.data(), buflen, &res_len};

  StatusRecord status =
      BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/true);

  EXPECT_TRUE(status.ok());
  EXPECT_EQ(res_len, 5);
  EXPECT_STREQ(buf.data(), "hello");
  for (size_t i = buflen; i < buf.size(); ++i) {
    EXPECT_EQ(buf[i], '\xAA');
  }
}

TEST(BoundedCopyToDataBuffer, CharTruncation) {
  std::string const src = "hello";
  SQLLEN const buflen = 5;  // Equal to src.size(), room for 4 chars + NUL
  std::vector<char> buf(buflen + 4, '\xAA');
  SQLLEN res_len = -1;
  DataBuffer dest{SQL_C_CHAR, buf.data(), buflen, &res_len};

  StatusRecord status =
      BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/true);

  EXPECT_EQ(status.sql_state, SQLStates::k_01004());
  EXPECT_EQ(status.message, "String data, right truncated");
  EXPECT_EQ(res_len, 5);
  EXPECT_STREQ(buf.data(), "hell");
  for (size_t i = buflen; i < buf.size(); ++i) {
    EXPECT_EQ(buf[i], '\xAA');
  }
}

TEST(BoundedCopyToDataBuffer, CharBuflenZero) {
  std::string const src = "hello";
  std::vector<char> buf(4, '\xAA');
  SQLLEN res_len = -1;
  DataBuffer dest{SQL_C_CHAR, buf.data(), 0, &res_len};

  StatusRecord status =
      BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/true);

  EXPECT_EQ(status.sql_state, SQLStates::k_01004());
  EXPECT_EQ(res_len, 5);
  for (char c : buf) {
    EXPECT_EQ(c, '\xAA');
  }
}

TEST(BoundedCopyToDataBuffer, BinaryFitAndExactFit) {
  std::string const src = "abcde";
  {
    SQLLEN const buflen = 8;
    std::vector<char> buf(buflen + 4, '\xBB');
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_BINARY, buf.data(), buflen, &res_len};

    StatusRecord status =
        BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/false);

    EXPECT_TRUE(status.ok());
    EXPECT_EQ(res_len, 5);
    EXPECT_EQ(std::string(buf.data(), 5), "abcde");
    EXPECT_EQ(buf[5], '\xBB');  // No NUL terminator written for SQL_C_BINARY
  }
  {
    SQLLEN const buflen = 5;  // Exact fit
    std::vector<char> buf(buflen + 4, '\xBB');
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_BINARY, buf.data(), buflen, &res_len};

    StatusRecord status =
        BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/false);

    EXPECT_TRUE(status.ok());
    EXPECT_EQ(res_len, 5);
    EXPECT_EQ(std::string(buf.data(), 5), "abcde");
    for (size_t i = buflen; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], '\xBB');
    }
  }
}

TEST(BoundedCopyToDataBuffer, BinaryTruncationAndZeroBuflen) {
  std::string const src = "abcdefgh";
  {
    SQLLEN const buflen = 4;
    std::vector<char> buf(buflen + 4, '\xCC');
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_BINARY, buf.data(), buflen, &res_len};

    StatusRecord status =
        BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/false);

    EXPECT_EQ(status.sql_state, SQLStates::k_01004());
    EXPECT_EQ(status.message, "Binary data, right truncated");
    EXPECT_EQ(res_len, 8);
    EXPECT_EQ(std::string(buf.data(), buflen), "abcd");
    for (size_t i = buflen; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], '\xCC');
    }
  }
  {
    std::vector<char> buf(4, '\xCC');
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_BINARY, buf.data(), 0, &res_len};

    StatusRecord status =
        BoundedCopyToDataBuffer(src, dest, /*null_terminate=*/false);

    EXPECT_EQ(status.sql_state, SQLStates::k_01004());
    EXPECT_EQ(res_len, 8);
    for (char c : buf) {
      EXPECT_EQ(c, '\xCC');
    }
  }
}

TEST(BoundedCopyToDataBuffer, NegativeBuflenAndNullBuffer) {
  char buf[8] = {'\xDD'};
  SQLLEN res_len = 99;
  DataBuffer neg_dest{SQL_C_CHAR, buf, -1, &res_len};
  StatusRecord neg_status =
      BoundedCopyToDataBuffer("abc", neg_dest, /*null_terminate=*/true);
  EXPECT_EQ(neg_status.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(neg_status.message, "Buffer length is negative");
  EXPECT_EQ(res_len, 99);

  DataBuffer null_dest{SQL_C_BINARY, nullptr, 8, &res_len};
  StatusRecord null_status =
      BoundedCopyToDataBuffer("abc", null_dest, /*null_terminate=*/false);
  EXPECT_EQ(null_status.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(null_status.message, "Destination buffer is null");
  EXPECT_EQ(res_len, 99);
}

TEST(BoundedWideCopyToDataBuffer, FitAndExactFit) {
  std::wstring const src = L"hello";
  size_t const wire_sz = WireWcharSize();

  {
    auto const buflen = static_cast<SQLLEN>(10 * wire_sz);
    std::vector<uint8_t> buf(buflen + 8, 0xAA);
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_WCHAR, buf.data(), buflen, &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_TRUE(status.ok());
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    auto converted = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(converted.Ok());
    EXPECT_EQ(*converted, "hello");
    for (size_t i = buflen; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], 0xAA);
    }
  }
  {
    auto const buflen = static_cast<SQLLEN>(6 * wire_sz);  // 5 chars + NUL
    std::vector<uint8_t> buf(buflen + 8, 0xAA);
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_WCHAR, buf.data(), buflen, &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_TRUE(status.ok());
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    auto converted = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(converted.Ok());
    EXPECT_EQ(*converted, "hello");
    for (size_t i = buflen; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], 0xAA);
    }
  }
}

TEST(BoundedWideCopyToDataBuffer, TruncationAndUnalignedBuflen) {
  std::wstring const src = L"hello";
  size_t const wire_sz = WireWcharSize();

  // Exact unit_capacity == src.size() (no room for NUL) -> truncates to 4 + NUL
  {
    auto const buflen = static_cast<SQLLEN>(5 * wire_sz);
    std::vector<uint8_t> buf(buflen + 8, 0xBB);
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_WCHAR, buf.data(), buflen, &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_EQ(status.sql_state, SQLStates::k_01004());
    EXPECT_EQ(status.message, "String data, right truncated");
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    auto converted = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(converted.Ok());
    EXPECT_EQ(*converted, "hell");
    for (size_t i = buflen; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], 0xBB);
    }
  }

  // unit_capacity == 1 -> writes only NUL
  {
    auto const buflen = static_cast<SQLLEN>(wire_sz);
    std::vector<uint8_t> buf(buflen + 8, 0xBB);
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_WCHAR, buf.data(), buflen, &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_EQ(status.sql_state, SQLStates::k_01004());
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    auto converted = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(converted.Ok());
    EXPECT_EQ(*converted, "");
    for (size_t i = buflen; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], 0xBB);
    }
  }
}

TEST(BoundedWideCopyToDataBuffer, BuflenZeroSubWcharNegativeAndNull) {
  std::wstring const src = L"hello";
  size_t const wire_sz = WireWcharSize();

  // buflen == 0
  {
    std::vector<uint8_t> buf(8, 0xCC);
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_WCHAR, buf.data(), 0, &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_EQ(status.sql_state, SQLStates::k_01004());
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    for (uint8_t b : buf) {
      EXPECT_EQ(b, 0xCC);
    }
  }

  // Sub-wchar buflen (e.g. 1 byte when wire_sz >= 2)
  if (wire_sz > 1) {
    std::vector<uint8_t> buf(8, 0xCC);
    SQLLEN res_len = -1;
    DataBuffer dest{SQL_C_WCHAR, buf.data(), static_cast<SQLLEN>(wire_sz - 1),
                    &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_EQ(status.sql_state, SQLStates::k_01004());
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    for (uint8_t b : buf) {
      EXPECT_EQ(b, 0xCC);
    }
  }

  // Negative buflen
  {
    std::vector<uint8_t> buf(8, 0xCC);
    SQLLEN res_len = 42;
    DataBuffer dest{SQL_C_WCHAR, buf.data(), -4, &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_EQ(status.sql_state, SQLStates::k_HY090());
    EXPECT_EQ(status.message, "Buffer length is negative");
    EXPECT_EQ(res_len, 42);
  }

  // Null buffer
  {
    SQLLEN res_len = 42;
    DataBuffer dest{SQL_C_WCHAR, nullptr, 16, &res_len};

    StatusRecord status = BoundedWideCopyToDataBuffer(src, dest);
    EXPECT_EQ(status.sql_state, SQLStates::k_HY090());
    EXPECT_EQ(status.message, "Destination buffer is null");
    EXPECT_EQ(res_len, 42);
  }
}

}  // namespace google::cloud::odbc_bq_driver_internal
