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
#include <cstring>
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
  EXPECT_EQ(4, str_len);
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
  EXPECT_EQ(4, str_len);
}

TEST(StringValueToOutputBufferResponse, SuccessWhenDestBufferLenIsZero) {
  std::string expected = "sample-test";
  SQLSMALLINT str_len;
  SQLSMALLINT buffer_len = 0;
  SQLCHAR dest[15];

  StatusRecord status_record = StringValueToOutputBufferResponse(
      expected.c_str(), dest, buffer_len, &str_len);

  ASSERT_TRUE(status_record.ok());
  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("", actual);
  EXPECT_EQ(0, str_len);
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
    SQLLEN const buflen = static_cast<SQLLEN>(10 * wire_sz);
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
    SQLLEN const buflen = static_cast<SQLLEN>(6 * wire_sz);  // 5 chars + NUL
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
    SQLLEN const buflen = static_cast<SQLLEN>(5 * wire_sz);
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
    SQLLEN const buflen = static_cast<SQLLEN>(wire_sz);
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
