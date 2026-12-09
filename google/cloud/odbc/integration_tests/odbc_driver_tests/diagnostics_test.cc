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

#include "google/cloud/odbc/testing/odbc_utils/connection.h"
#include <gmock/gmock.h>
#include <string>
#include <vector>

namespace google::cloud::odbc_tests {

TEST(DiagnosticsTest, SQLGetDiagRec) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);

  int output;
  // Simulate error by providing wrong infoVal
  auto status = SQLGetInfo(conn->hdbc, 65535, &output, 0, nullptr);
  EXPECT_EQ(status, SQL_ERROR);

  // Get Diagnostics info
  SQLCHAR buf[kBufferLength];
  SQLCHAR sqlstate[6];
  SQLINTEGER native_error;
  SQLSMALLINT string_length_ptr;

  status = SQLGetDiagRec(SQL_HANDLE_DBC, conn->hdbc, 1, sqlstate, &native_error,
                         buf, kBufferLength, &string_length_ptr);

  EXPECT_EQ(status, SQL_SUCCESS);
  std::string actual_sqlstate = reinterpret_cast<char*>(sqlstate);
  EXPECT_EQ("HY096", actual_sqlstate);
  std::string actual_message = reinterpret_cast<char*>(buf);
  if (kIsBqDriver) {
    EXPECT_EQ(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::HasSubstr("[Google][ODBC BigQuery Driver] SQLGetInfo"));
  } else {
    EXPECT_NE(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::ContainsRegex("\\[\\w+\\]\\[ODBC\\] \\(\\w+\\) SQLGetInfo"));
  }
  EXPECT_EQ(actual_message.size(), string_length_ptr);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(DiagnosticsTest, SQLGetDiagRec_ANSI) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);

  int output;
  // Simulate error by providing wrong infoVal
  auto status = SQLGetInfoA(conn->hdbc, 65535, &output, 0, nullptr);
  EXPECT_EQ(status, SQL_ERROR);

  // Get Diagnostics info
  SQLCHAR buf[kBufferLength];
  SQLCHAR sqlstate[6];
  SQLINTEGER native_error;
  SQLSMALLINT string_length_ptr;

  status =
      SQLGetDiagRecA(SQL_HANDLE_DBC, conn->hdbc, 1, sqlstate, &native_error,
                     buf, kBufferLength, &string_length_ptr);

  EXPECT_EQ(status, SQL_SUCCESS);
  std::string actual_sqlstate = reinterpret_cast<char*>(sqlstate);
  EXPECT_EQ("HY096", actual_sqlstate);
  std::string actual_message = reinterpret_cast<char*>(buf);
  if (kIsBqDriver) {
    EXPECT_EQ(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::HasSubstr("[Google][ODBC BigQuery Driver] SQLGetInfo"));
  } else {
    EXPECT_NE(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::ContainsRegex("\\[\\w+\\]\\[ODBC\\] \\(\\w+\\) SQLGetInfo"));
  }
  EXPECT_EQ(actual_message.size(), string_length_ptr);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(DiagnosticsTest, SQLGetDiagField) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);

  int output;
  // Simulate error by providing wrong infoVal
  auto status = SQLGetInfo(conn->hdbc, 65535, &output, 0, nullptr);
  EXPECT_EQ(status, SQL_ERROR);

  // Get Diagnostics info
  SQLCHAR buf[kBufferLength];
  SQLCHAR sqlstate[6];
  SQLINTEGER native_error;
  SQLSMALLINT string_length_ptr;

  status = SQLGetDiagField(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_SQLSTATE,
                           &sqlstate, 6, &string_length_ptr);
  EXPECT_EQ(status, SQL_SUCCESS);
  status = SQLGetDiagField(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_NATIVE,
                           &native_error, 0, &string_length_ptr);
  EXPECT_EQ(status, SQL_SUCCESS);
  status = SQLGetDiagField(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_MESSAGE_TEXT,
                           &buf, kBufferLength, &string_length_ptr);
  EXPECT_EQ(status, SQL_SUCCESS);

  std::string actual_sqlstate = reinterpret_cast<char*>(sqlstate);
  EXPECT_EQ("HY096", actual_sqlstate);
  std::string actual_message = reinterpret_cast<char*>(buf);
  if (kIsBqDriver) {
    EXPECT_EQ(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::HasSubstr("[Google][ODBC BigQuery Driver] SQLGetInfo"));
  } else {
    EXPECT_NE(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::ContainsRegex("\\[\\w+\\]\\[ODBC\\] \\(\\w+\\) SQLGetInfo"));
  }
  EXPECT_EQ(actual_message.size(), string_length_ptr);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(DiagnosticsTest, SQLGetDiagFieldA) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);

  int output;
  // Simulate error by providing wrong infoVal
  auto status = SQLGetInfoA(conn->hdbc, 65535, &output, 0, nullptr);
  EXPECT_EQ(status, SQL_ERROR);

  // Get Diagnostics info
  SQLCHAR buf[kBufferLength];
  SQLCHAR sqlstate[6];
  SQLINTEGER native_error;
  SQLSMALLINT string_length_ptr;

  status = SQLGetDiagFieldA(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_SQLSTATE,
                            &sqlstate, 6, &string_length_ptr);
  EXPECT_EQ(status, SQL_SUCCESS);
  status = SQLGetDiagFieldA(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_NATIVE,
                            &native_error, 0, &string_length_ptr);
  EXPECT_EQ(status, SQL_SUCCESS);
  status =
      SQLGetDiagFieldA(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_MESSAGE_TEXT,
                       &buf, kBufferLength, &string_length_ptr);
  EXPECT_EQ(status, SQL_SUCCESS);

  std::string actual_sqlstate = reinterpret_cast<char*>(sqlstate);
  EXPECT_EQ("HY096", actual_sqlstate);
  std::string actual_message = reinterpret_cast<char*>(buf);
  if (kIsBqDriver) {
    EXPECT_EQ(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::HasSubstr("[Google][ODBC BigQuery Driver] SQLGetInfo"));
  } else {
    EXPECT_NE(0, native_error);
    EXPECT_THAT(
        actual_message,
        ::testing::ContainsRegex("\\[\\w+\\]\\[ODBC\\] \\(\\w+\\) SQLGetInfo"));
  }
  EXPECT_EQ(actual_message.size(), string_length_ptr);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

#ifdef BQ_DRIVER_INTEGRATION_TESTS
TEST(DiagnosticsTest, SQLGetDiagFieldWBoundsAndNumericFields) {
  auto conn = std::make_shared<ODBCHandles>();
  ASSERT_EQ(ConnectWithNullOutputParams(kDefaultConnectionString,
                                        Utf8ToUtf16(kDefaultConnectionString),
                                        conn, true),
            SQL_SUCCESS);

  int output = 0;
  auto status = SQLGetInfo(conn->hdbc, 65535, &output, 0, nullptr);
  EXPECT_EQ(status, SQL_ERROR);

  // Numeric field with SQL_IS_INTEGER (-6) must succeed without corrupting it.
  SQLINTEGER native_error = -1;
  SQLSMALLINT byte_len = 0;
  EXPECT_EQ(SQLGetDiagFieldW(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_NATIVE,
                             &native_error, SQL_IS_INTEGER, &byte_len),
            SQL_SUCCESS);
  EXPECT_EQ(0, native_error);

  // Null-buffer length probe with non-zero BufferLength must succeed.
  SQLSMALLINT full_byte_len = 0;
  EXPECT_EQ(
      SQLGetDiagFieldW(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_MESSAGE_TEXT,
                       nullptr, 128, &full_byte_len),
      SQL_SUCCESS);
  EXPECT_GT(full_byte_len, 0);

  // Full retrieval matches probed byte length.
  std::vector<SQLWCHAR> full_buf(kBufferLength, 0);
  SQLSMALLINT out_byte_len = 0;
  EXPECT_EQ(
      SQLGetDiagFieldW(
          SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_MESSAGE_TEXT, full_buf.data(),
          static_cast<SQLSMALLINT>(full_buf.size() * sizeof(SQLWCHAR)),
          &out_byte_len),
      SQL_SUCCESS);
  EXPECT_EQ(full_byte_len, out_byte_len);
  std::string full_msg = ConvertSQLWCHARToString(full_buf.data(), SQL_NTS);
  EXPECT_THAT(full_msg, ::testing::HasSubstr(
                            "[Google][ODBC BigQuery Driver] SQLGetInfo"));
  EXPECT_EQ(static_cast<SQLSMALLINT>(full_msg.size() * sizeof(SQLWCHAR)),
            out_byte_len);

  // Truncation NUL-terminates, preserves canary, and reports untruncated bytes.
  std::vector<SQLWCHAR> small_buf(12, static_cast<SQLWCHAR>('X'));
  SQLSMALLINT trunc_byte_len = 0;
  EXPECT_EQ(SQLGetDiagFieldW(SQL_HANDLE_DBC, conn->hdbc, 1,
                             SQL_DIAG_MESSAGE_TEXT, small_buf.data(),
                             static_cast<SQLSMALLINT>(10 * sizeof(SQLWCHAR)),
                             &trunc_byte_len),
            SQL_SUCCESS_WITH_INFO);
  EXPECT_EQ(full_byte_len, trunc_byte_len);
  EXPECT_EQ(static_cast<SQLWCHAR>(0), small_buf[9]);
  EXPECT_EQ(static_cast<SQLWCHAR>('X'), small_buf[10]);
  EXPECT_EQ(full_msg.substr(0, 9),
            ConvertSQLWCHARToString(small_buf.data(), SQL_NTS));

  // Negative BufferLength on string field returns SQL_ERROR.
  EXPECT_EQ(
      SQLGetDiagFieldW(SQL_HANDLE_DBC, conn->hdbc, 1, SQL_DIAG_MESSAGE_TEXT,
                       small_buf.data(), -1, &trunc_byte_len),
      SQL_ERROR);

  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(DiagnosticsTest, SQLGetDiagRecWBoundsAndTruncation) {
  auto conn = std::make_shared<ODBCHandles>();
  ASSERT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);

  int output = 0;
  auto status = SQLGetInfo(conn->hdbc, 65535, &output, 0, nullptr);
  EXPECT_EQ(status, SQL_ERROR);

  // Null messageText length probe succeeds and populates sqlState & native.
  SQLWCHAR sqlstate[6] = {};
  SQLINTEGER native_error = -1;
  SQLSMALLINT full_char_len = 0;
  EXPECT_EQ(SQLGetDiagRecW(SQL_HANDLE_DBC, conn->hdbc, 1, sqlstate,
                           &native_error, nullptr, 0, &full_char_len),
            SQL_SUCCESS);
  EXPECT_EQ("HY096", ConvertSQLWCHARToString(sqlstate, SQL_NTS));
  EXPECT_EQ(0, native_error);
  EXPECT_GT(full_char_len, 0);

  // Zero-length non-null buffer does not write OOB and returns
  // SQL_SUCCESS_WITH_INFO with untruncated char count.
  std::vector<SQLWCHAR> zero_guard(4, static_cast<SQLWCHAR>('Z'));
  SQLSMALLINT zero_len = 0;
  EXPECT_EQ(SQLGetDiagRecW(SQL_HANDLE_DBC, conn->hdbc, 1, sqlstate,
                           &native_error, zero_guard.data(), 0, &zero_len),
            SQL_SUCCESS_WITH_INFO);
  EXPECT_EQ(full_char_len, zero_len);
  EXPECT_EQ(static_cast<SQLWCHAR>('Z'), zero_guard[0]);

  // Full retrieval matches probed character count.
  std::vector<SQLWCHAR> full_buf(kBufferLength, 0);
  SQLSMALLINT out_char_len = 0;
  EXPECT_EQ(
      SQLGetDiagRecW(SQL_HANDLE_DBC, conn->hdbc, 1, sqlstate, &native_error,
                     full_buf.data(), static_cast<SQLSMALLINT>(full_buf.size()),
                     &out_char_len),
      SQL_SUCCESS);
  EXPECT_EQ(full_char_len, out_char_len);
  std::string full_msg = ConvertSQLWCHARToString(full_buf.data(), SQL_NTS);
  EXPECT_THAT(full_msg, ::testing::HasSubstr(
                            "[Google][ODBC BigQuery Driver] SQLGetInfo"));
  EXPECT_EQ(static_cast<SQLSMALLINT>(full_msg.size()), out_char_len);

  // Truncation writes wide NUL, preserves canary, and reports total char count.
  std::vector<SQLWCHAR> small_buf(12, static_cast<SQLWCHAR>('X'));
  SQLSMALLINT trunc_char_len = 0;
  EXPECT_EQ(
      SQLGetDiagRecW(SQL_HANDLE_DBC, conn->hdbc, 1, sqlstate, &native_error,
                     small_buf.data(), 10, &trunc_char_len),
      SQL_SUCCESS_WITH_INFO);
  EXPECT_EQ(full_char_len, trunc_char_len);
  EXPECT_EQ(static_cast<SQLWCHAR>(0), small_buf[9]);
  EXPECT_EQ(static_cast<SQLWCHAR>('X'), small_buf[10]);
  EXPECT_EQ(full_msg.substr(0, 9),
            ConvertSQLWCHARToString(small_buf.data(), SQL_NTS));

  // Negative BufferLength returns SQL_ERROR.
  EXPECT_EQ(
      SQLGetDiagRecW(SQL_HANDLE_DBC, conn->hdbc, 1, sqlstate, &native_error,
                     small_buf.data(), -1, &trunc_char_len),
      SQL_ERROR);

  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
#endif  // BQ_DRIVER_INTEGRATION_TESTS

}  // namespace google::cloud::odbc_tests
