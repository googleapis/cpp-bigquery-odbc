// Copyright 2023 Google LLC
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

#include "google/cloud/odbc/bq_driver/odbc_diagnostics.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_conn_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_desc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_env_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include <gtest/gtest.h>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace google::cloud::odbc_bq_driver {

using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::EnvironmentHandle;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;

static StatusRecord const kRecord = {
    SQLStates::k_HY000(), "message", 11, 22, 33, "connection", "server"};

TEST(SQLGetDiagFieldInternal, InvalidHandleNull) {
  SQLSMALLINT diag_identifier = SQL_DIAG_DYNAMIC_FUNCTION;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_DBC, nullptr, 0, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLGetDiagFieldInternal, InvalidHandleEnvironmenthandle) {
  EnvironmentHandle handle;
  SQLSMALLINT diag_identifier = SQL_DIAG_DYNAMIC_FUNCTION;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_DBC, &handle, 0, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLGetDiagFieldInternal, InvalidHandleConnectionhandle) {
  ConnectionHandle handle;
  SQLSMALLINT diag_identifier = SQL_DIAG_DYNAMIC_FUNCTION;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_STMT, &handle, 0, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLGetDiagFieldInternal, InvalidHandleStatementhandle) {
  StatementHandle handle;
  SQLSMALLINT diag_identifier = SQL_DIAG_DYNAMIC_FUNCTION;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 0, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLGetDiagFieldInternal, SQLDiagDynamicFunctionSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().GetHeaderRecord().function = "test-function";
  SQLSMALLINT diag_identifier = SQL_DIAG_DYNAMIC_FUNCTION;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 0, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ("test-function", actual);
  EXPECT_EQ(13, diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagDynamicFunctionCodeSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().GetHeaderRecord().function_code = 11;
  SQLSMALLINT diag_identifier = SQL_DIAG_DYNAMIC_FUNCTION_CODE;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 0, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(11, diag_info);
  EXPECT_EQ(sizeof(SQLINTEGER), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagCursorRowCountSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().GetHeaderRecord().cursor_row_count = 22;
  SQLSMALLINT diag_identifier = SQL_DIAG_CURSOR_ROW_COUNT;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 0, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(22, diag_info);
  EXPECT_EQ(sizeof(SQLLEN), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagRowCountSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().GetHeaderRecord().row_count = 33;
  SQLSMALLINT diag_identifier = SQL_DIAG_ROW_COUNT;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 0, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(33, diag_info);
  EXPECT_EQ(sizeof(SQLLEN), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagNumberSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord({});
  SQLSMALLINT diag_identifier = SQL_DIAG_NUMBER;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 0, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(1, diag_info);
  EXPECT_EQ(sizeof(SQLINTEGER), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, FailNegativerecnumber) {
  EnvironmentHandle handle;
  SQLSMALLINT diag_identifier = SQL_DIAG_SQLSTATE;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;
  SQLSMALLINT rec_number = -5;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, rec_number, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_ERROR, status);
}

TEST(SQLGetDiagFieldInternal, FailZerorecnumber) {
  EnvironmentHandle handle;
  SQLSMALLINT diag_identifier = SQL_DIAG_SQLSTATE;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;
  SQLSMALLINT rec_number = 0;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, rec_number, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_ERROR, status);
}

TEST(SQLGetDiagFieldInternal, FailRecnumberGtSize) {
  EnvironmentHandle handle;
  SQLSMALLINT diag_identifier = SQL_DIAG_SQLSTATE;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;
  SQLSMALLINT rec_number = 100;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, rec_number, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_NO_DATA, status);
}

TEST(SQLGetDiagFieldInternal, SQLDiagSqlstateSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLSMALLINT diag_identifier = SQL_DIAG_SQLSTATE;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ(kRecord.sql_state, actual);
  EXPECT_EQ(kRecord.sql_state.size(), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagMessageTextSuccess) {
  EnvironmentHandle handle;
  std::string expected = "[Google][ODBC BigQuery Driver] " + kRecord.message;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLSMALLINT diag_identifier = SQL_DIAG_MESSAGE_TEXT;
  SQLCHAR diag_info[40];
  SQLSMALLINT diag_info_buffer_len = 40;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ(expected, actual);
  EXPECT_EQ(expected.size(), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagNativeSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLSMALLINT diag_identifier = SQL_DIAG_NATIVE;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(kRecord.native_error_code, diag_info);
  EXPECT_EQ(sizeof(SQLINTEGER), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagColumnNumberSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLSMALLINT diag_identifier = SQL_DIAG_COLUMN_NUMBER;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(kRecord.column_number, diag_info);
  EXPECT_EQ(sizeof(SQLINTEGER), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagRowNumberSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLSMALLINT diag_identifier = SQL_DIAG_ROW_NUMBER;
  SQLULEN diag_info = 0;
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, &diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(kRecord.row_number, diag_info);
  EXPECT_EQ(sizeof(SQLLEN), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagConnectionNameSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLSMALLINT diag_identifier = SQL_DIAG_CONNECTION_NAME;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ(kRecord.connection_name, actual);
  EXPECT_EQ(kRecord.connection_name.size(), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagServerNameSuccess) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLSMALLINT diag_identifier = SQL_DIAG_SERVER_NAME;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ(kRecord.server_name, actual);
  EXPECT_EQ(kRecord.server_name.size(), diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagClassOriginSuccessOdbc3) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord({SQLStates::k_IM001(), "message"});
  SQLSMALLINT diag_identifier = SQL_DIAG_CLASS_ORIGIN;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ("ODBC 3.0", actual);
  EXPECT_EQ(8, diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagClassOriginSuccessIso) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord({SQLStates::k_HY000(), "message"});
  SQLSMALLINT diag_identifier = SQL_DIAG_CLASS_ORIGIN;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ("ISO 9075", actual);
  EXPECT_EQ(8, diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagSubclassOriginSuccessOdbc3) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord({SQLStates::k_IM001(), "message"});
  SQLSMALLINT diag_identifier = SQL_DIAG_SUBCLASS_ORIGIN;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ("ODBC 3.0", actual);
  EXPECT_EQ(8, diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, SQLDiagSubclassOriginSuccessIso) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord({SQLStates::k_HY000(), "message"});
  SQLSMALLINT diag_identifier = SQL_DIAG_SUBCLASS_ORIGIN;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  std::string actual = reinterpret_cast<char*>(diag_info);
  EXPECT_EQ("ISO 9075", actual);
  EXPECT_EQ(8, diag_info_string_len);
}

TEST(SQLGetDiagFieldInternal, FailDiagidentifierInvalid) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord({SQLStates::k_HY000(), "message"});
  SQLSMALLINT diag_identifier = 111;
  SQLCHAR diag_info[15];
  SQLSMALLINT diag_info_buffer_len = 15;
  SQLSMALLINT diag_info_string_len;

  SQLRETURN status = SQLGetDiagFieldInternal(
      SQL_HANDLE_ENV, &handle, 1, diag_identifier, diag_info,
      diag_info_buffer_len, &diag_info_string_len);

  ASSERT_EQ(SQL_ERROR, status);
}

TEST(SQLGetDiagRecInternal, Success) {
  EnvironmentHandle handle;
  std::string expected = "[Google][ODBC BigQuery Driver] " + kRecord.message;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLCHAR sql_state[6];
  SQLINTEGER native_error = 0;
  SQLCHAR message_text[45];
  SQLSMALLINT message_text_buffer_len = 45;
  SQLSMALLINT message_text_len;

  SQLRETURN status = SQLGetDiagRecInternal(
      SQL_HANDLE_ENV, &handle, 1, sql_state, &native_error, message_text,
      message_text_buffer_len, &message_text_len);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(kRecord.native_error_code, native_error);
  std::string actual_sqlstate = reinterpret_cast<char*>(sql_state);
  EXPECT_EQ(kRecord.sql_state, actual_sqlstate);
  std::string actual_message = reinterpret_cast<char*>(message_text);
  EXPECT_EQ(expected, actual_message);
  EXPECT_EQ(expected.size(), message_text_len);
}

TEST(SQLGetDiagRecInternal, FailNegativerecnumber) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLCHAR sql_state[5];
  SQLINTEGER native_error = 0;
  SQLCHAR message_text[15];
  SQLSMALLINT message_text_buffer_len = 15;
  SQLSMALLINT message_text_len;
  SQLSMALLINT rec_number = -5;

  SQLRETURN status = SQLGetDiagRecInternal(
      SQL_HANDLE_ENV, &handle, rec_number, sql_state, &native_error,
      message_text, message_text_buffer_len, &message_text_len);

  ASSERT_EQ(SQL_ERROR, status);
}

TEST(SQLGetDiagRecInternal, FailZerorecnumber) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLCHAR sql_state[5];
  SQLINTEGER native_error = 0;
  SQLCHAR message_text[15];
  SQLSMALLINT message_text_buffer_len = 15;
  SQLSMALLINT message_text_len;
  SQLSMALLINT rec_number = 0;

  SQLRETURN status = SQLGetDiagRecInternal(
      SQL_HANDLE_ENV, &handle, rec_number, sql_state, &native_error,
      message_text, message_text_buffer_len, &message_text_len);

  ASSERT_EQ(SQL_ERROR, status);
}

TEST(SQLGetDiagRecInternal, FailRecnumberGtSize) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  SQLCHAR sql_state[5];
  SQLINTEGER native_error = 0;
  SQLCHAR message_text[15];
  SQLSMALLINT message_text_buffer_len = 15;
  SQLSMALLINT message_text_len;
  SQLSMALLINT rec_number = 100;

  SQLRETURN status = SQLGetDiagRecInternal(
      SQL_HANDLE_ENV, &handle, rec_number, sql_state, &native_error,
      message_text, message_text_buffer_len, &message_text_len);

  ASSERT_EQ(SQL_NO_DATA, status);
}

TEST(SQLGetDiagFieldInternal, NullBufferProbeAndZeroLengthGuard) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  std::string const expected =
      "[Google][ODBC BigQuery Driver] " + kRecord.message;

  // Null-buffer length probe succeeds and reports untruncated byte length.
  SQLSMALLINT str_len = 0;
  ASSERT_EQ(SQL_SUCCESS, SQLGetDiagFieldInternal(SQL_HANDLE_ENV, &handle, 1,
                                                 SQL_DIAG_MESSAGE_TEXT, nullptr,
                                                 128, &str_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), str_len);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Zero-length non-null buffer must not be written to (no OOB NUL write).
  std::vector<SQLCHAR> guard_buf(8, 0xA5U);
  str_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      SQLGetDiagFieldInternal(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT,
                              guard_buf.data(), 0, &str_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), str_len);
  for (SQLCHAR byte : guard_buf) {
    EXPECT_EQ(0xA5U, byte);
  }
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Negative buffer length on string field returns SQL_ERROR without posting.
  str_len = 99;
  ASSERT_EQ(SQL_ERROR, SQLGetDiagFieldInternal(
                           SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT,
                           guard_buf.data(), SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(99, str_len);
  EXPECT_EQ(0xA5U, guard_buf[0]);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Numeric field ignores SQL_IS_INTEGER (-6) buffer length.
  SQLINTEGER native_err = 0;
  str_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDiagFieldInternal(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_NATIVE,
                                    &native_err, SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(kRecord.native_error_code, native_err);
  EXPECT_EQ(static_cast<SQLSMALLINT>(sizeof(SQLINTEGER)), str_len);
}

TEST(SQLGetDiagRecInternal, TruncationPopulatesNativeErrorAndZeroLengthGuard) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  std::string const expected =
      "[Google][ODBC BigQuery Driver] " + kRecord.message;

  // Truncation still populates native_error and sql_state, NUL-terminates msg.
  SQLCHAR sql_state[6] = {};
  SQLINTEGER native_error = 0;
  std::vector<SQLCHAR> small_buf(10, 0x5AU);
  SQLSMALLINT msg_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      SQLGetDiagRecInternal(SQL_HANDLE_ENV, &handle, 1, sql_state,
                            &native_error, small_buf.data(), 8, &msg_len));
  EXPECT_EQ(kRecord.sql_state, reinterpret_cast<char*>(sql_state));
  EXPECT_EQ(kRecord.native_error_code, native_error);
  EXPECT_EQ(expected.substr(0, 7), reinterpret_cast<char*>(small_buf.data()));
  EXPECT_EQ('\0', small_buf[7]);
  EXPECT_EQ(0x5AU, small_buf[8]);
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), msg_len);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Zero-length buffer leaves guard bytes untouched and populates native_error.
  std::vector<SQLCHAR> zero_guard(4, 0xC3U);
  native_error = 0;
  msg_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      SQLGetDiagRecInternal(SQL_HANDLE_ENV, &handle, 1, sql_state,
                            &native_error, zero_guard.data(), 0, &msg_len));
  EXPECT_EQ(kRecord.native_error_code, native_error);
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), msg_len);
  for (SQLCHAR byte : zero_guard) {
    EXPECT_EQ(0xC3U, byte);
  }
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Null message buffer probe returns SQL_SUCCESS with full length.
  native_error = 0;
  msg_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDiagRecInternal(SQL_HANDLE_ENV, &handle, 1, sql_state,
                                  &native_error, nullptr, 0, &msg_len));
  EXPECT_EQ(kRecord.native_error_code, native_error);
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), msg_len);

  // Negative buffer length returns SQL_ERROR without mutating outputs.
  native_error = -77;
  msg_len = -88;
  ASSERT_EQ(SQL_ERROR, SQLGetDiagRecInternal(SQL_HANDLE_ENV, &handle, 1,
                                             sql_state, &native_error,
                                             zero_guard.data(), -1, &msg_len));
  EXPECT_EQ(-77, native_error);
  EXPECT_EQ(-88, msg_len);
  EXPECT_EQ(0xC3U, zero_guard[0]);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());
}

TEST(SQLGetDiagFieldW, NumericFieldsIgnoreBufferLengthAndNullProbe) {
  EnvironmentHandle handle;
  handle.GetDiagnostics().GetHeaderRecord().function_code = 7;
  handle.GetDiagnostics().GetHeaderRecord().cursor_row_count = 123;
  handle.GetDiagnostics().GetHeaderRecord().row_count = 456;
  handle.GetDiagnostics().AddStatusRecord(kRecord);

  // SQL_IS_INTEGER (-6) must not crash or corrupt numeric outputs.
  SQLINTEGER native_err = 0;
  SQLSMALLINT str_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_NATIVE,
                               &native_err, SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(kRecord.native_error_code, native_err);
  EXPECT_EQ(static_cast<SQLSMALLINT>(sizeof(SQLINTEGER)), str_len);

  SQLINTEGER diag_num = 0;
  str_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 0, SQL_DIAG_NUMBER,
                               &diag_num, SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(1, diag_num);
  EXPECT_EQ(static_cast<SQLSMALLINT>(sizeof(SQLINTEGER)), str_len);

  SQLINTEGER func_code = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 0,
                               SQL_DIAG_DYNAMIC_FUNCTION_CODE, &func_code,
                               SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(7, func_code);

  SQLLEN cursor_rows = 0;
  ASSERT_EQ(
      SQL_SUCCESS,
      ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 0, SQL_DIAG_CURSOR_ROW_COUNT,
                         &cursor_rows, SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(123, cursor_rows);
  EXPECT_EQ(static_cast<SQLSMALLINT>(sizeof(SQLLEN)), str_len);

  SQLLEN row_count = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 0, SQL_DIAG_ROW_COUNT,
                               &row_count, SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(456, row_count);

  SQLINTEGER col_num = 0;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1,
                                            SQL_DIAG_COLUMN_NUMBER, &col_num,
                                            SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(kRecord.column_number, col_num);

  SQLLEN row_num = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_ROW_NUMBER,
                               &row_num, SQL_IS_INTEGER, &str_len));
  EXPECT_EQ(kRecord.row_number, row_num);

  // Null-buffer probe on numeric field succeeds without crashing.
  str_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_NATIVE,
                               nullptr, 128, &str_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(sizeof(SQLINTEGER)), str_len);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());
}

TEST(SQLGetDiagFieldW, StringNullProbeNegativeAndZeroLengthGuards) {
  using google::cloud::odbc_bq_driver_internal::WireWcharSize;

  EnvironmentHandle handle;
  handle.GetDiagnostics().GetHeaderRecord().function = "SELECT";
  handle.GetDiagnostics().AddStatusRecord(kRecord);
  std::string const expected =
      "[Google][ODBC BigQuery Driver] " + kRecord.message;
  size_t const wire_sz = WireWcharSize();

  // Null-buffer probe with non-zero BufferLength must not dereference nullptr.
  SQLSMALLINT byte_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1,
                               SQL_DIAG_MESSAGE_TEXT, nullptr, 128, &byte_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size() * wire_sz), byte_len);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Header string field null-buffer probe works with recNumber == 0.
  byte_len = 0;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 0,
                                            SQL_DIAG_DYNAMIC_FUNCTION, nullptr,
                                            0, &byte_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(std::strlen("SELECT") * wire_sz),
            byte_len);

  // Negative BufferLength on string fields returns SQL_ERROR without posting.
  std::vector<SQLWCHAR> guard_buf(8, static_cast<SQLWCHAR>(0x5A));
  byte_len = 77;
  ASSERT_EQ(SQL_ERROR, ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1,
                                          SQL_DIAG_MESSAGE_TEXT,
                                          guard_buf.data(), -1, &byte_len));
  EXPECT_EQ(77, byte_len);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x5A), guard_buf[0]);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  ASSERT_EQ(
      SQL_ERROR,
      ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 0, SQL_DIAG_DYNAMIC_FUNCTION,
                         guard_buf.data(), SQL_IS_INTEGER, &byte_len));
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Zero-length buffer leaves guard bytes untouched and returns
  // SQL_SUCCESS_WITH_INFO without posting any diagnostic record.
  byte_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT,
                         guard_buf.data(), 0, &byte_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size() * wire_sz), byte_len);
  for (SQLWCHAR unit : guard_buf) {
    EXPECT_EQ(static_cast<SQLWCHAR>(0x5A), unit);
  }
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  // Sub-character byte length (1 byte when wire_sz > 1) writes nothing.
  if (wire_sz > 1U) {
    uint8_t single_canary = 0xAAU;
    byte_len = 0;
    ASSERT_EQ(
        SQL_SUCCESS_WITH_INFO,
        ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT,
                           &single_canary, 1, &byte_len));
    EXPECT_EQ(0xAAU, single_canary);
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size() * wire_sz), byte_len);
    EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());
  }
}

TEST(SQLGetDiagFieldW, TruncationMultibyteUtf8AndLargeMessage) {
  using google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString;
  using google::cloud::odbc_bq_driver_internal::WireWcharSize;

  size_t const wire_sz = WireWcharSize();

  // 1. Multi-byte UTF-8 message: full retrieval and bounded truncation.
  {
    EnvironmentHandle handle;
    // "[Google][ODBC BigQuery Driver] " (31 chars) + "abcé 東京" (7 chars)
    // = 38.
    std::string const prefix = "[Google][ODBC BigQuery Driver] ";
    std::string const utf8_msg = "abc\xC3\xA9 \xE6\x9D\xB1\xE4\xBA\xAC";
    std::string const full_utf8 = prefix + utf8_msg;
    size_t const expected_chars = prefix.size() + 7U;
    handle.GetDiagnostics().AddStatusRecord(
        {SQLStates::k_HY000(), utf8_msg, 42});

    std::vector<SQLWCHAR> full_buf(64, static_cast<SQLWCHAR>(0x7F));
    SQLSMALLINT byte_len = 0;
    ASSERT_EQ(
        SQL_SUCCESS,
        ::SQLGetDiagFieldW(
            SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT, full_buf.data(),
            static_cast<SQLSMALLINT>(full_buf.size() * wire_sz), &byte_len));
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected_chars * wire_sz), byte_len);
    EXPECT_EQ(static_cast<SQLWCHAR>(0), full_buf[expected_chars]);
    auto decoded = BqConvertSQLWCHARToString(full_buf.data(), SQL_NTS);
    ASSERT_TRUE(decoded.Ok());
    EXPECT_EQ(full_utf8, *decoded);

    // Truncate right after "abcé" (31 + 4 = 35 chars + 1 NUL = 36 code units).
    size_t const trunc_cap_chars = prefix.size() + 4U + 1U;
    std::vector<SQLWCHAR> trunc_buf(trunc_cap_chars + 2U,
                                    static_cast<SQLWCHAR>(0x5A));
    byte_len = 0;
    ASSERT_EQ(
        SQL_SUCCESS_WITH_INFO,
        ::SQLGetDiagFieldW(
            SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT, trunc_buf.data(),
            static_cast<SQLSMALLINT>(trunc_cap_chars * wire_sz), &byte_len));
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected_chars * wire_sz), byte_len);
    EXPECT_EQ(static_cast<SQLWCHAR>(0), trunc_buf[trunc_cap_chars - 1U]);
    EXPECT_EQ(static_cast<SQLWCHAR>(0x5A), trunc_buf[trunc_cap_chars]);
    auto trunc_decoded = BqConvertSQLWCHARToString(trunc_buf.data(), SQL_NTS);
    ASSERT_TRUE(trunc_decoded.Ok());
    EXPECT_EQ(prefix + "abc\xC3\xA9", *trunc_decoded);
    EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());
  }

  // 2. >4096-byte message succeeds without any 4096-byte staging cap.
  {
    EnvironmentHandle handle;
    std::string const large_payload(5000U, 'M');
    std::string const expected =
        "[Google][ODBC BigQuery Driver] " + large_payload;
    handle.GetDiagnostics().AddStatusRecord(
        {SQLStates::k_HY000(), large_payload});

    std::vector<SQLWCHAR> out_buf(expected.size() + 16U,
                                  static_cast<SQLWCHAR>(0x7F));
    SQLSMALLINT byte_len = 0;
    ASSERT_EQ(
        SQL_SUCCESS,
        ::SQLGetDiagFieldW(
            SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT, out_buf.data(),
            static_cast<SQLSMALLINT>(out_buf.size() * wire_sz), &byte_len));
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size() * wire_sz), byte_len);
    EXPECT_EQ(static_cast<SQLWCHAR>(0), out_buf[expected.size()]);
    auto decoded = BqConvertSQLWCHARToString(out_buf.data(), SQL_NTS);
    ASSERT_TRUE(decoded.Ok());
    EXPECT_EQ(expected, *decoded);
  }

  // 3. Message whose wide byte length exceeds SHRT_MAX clamps safely.
  {
    EnvironmentHandle handle;
    handle.GetDiagnostics().AddStatusRecord(
        {SQLStates::k_HY000(), std::string(20000U, 'Z')});
    SQLSMALLINT byte_len = 0;
    ASSERT_EQ(SQL_SUCCESS,
              ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1,
                                 SQL_DIAG_MESSAGE_TEXT, nullptr, 0, &byte_len));
    EXPECT_EQ(std::numeric_limits<SQLSMALLINT>::max(), byte_len);
  }
}

TEST(SQLGetDiagRecW, FullNullProbeNegativeZeroGuardTruncationAndLargeMessage) {
  using google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString;

  // 1. Multi-byte UTF-8 message: full retrieval, null probe, zero guard,
  //    truncation, and negative length rejection.
  {
    EnvironmentHandle handle;
    std::string const prefix = "[Google][ODBC BigQuery Driver] ";
    std::string const utf8_msg = "abc\xC3\xA9 \xE6\x9D\xB1\xE4\xBA\xAC";
    std::string const full_utf8 = prefix + utf8_msg;
    size_t const expected_chars = prefix.size() + 7U;
    StatusRecord rec = {SQLStates::k_42000(), utf8_msg, 403};
    handle.GetDiagnostics().AddStatusRecord(rec);

    // Full retrieval reports length in wide characters (NOT bytes).
    std::vector<SQLWCHAR> sql_state(8, static_cast<SQLWCHAR>(0x7F));
    SQLINTEGER native_err = 0;
    std::vector<SQLWCHAR> msg_buf(64, static_cast<SQLWCHAR>(0x7F));
    SQLSMALLINT msg_len = 0;
    ASSERT_EQ(
        SQL_SUCCESS,
        ::SQLGetDiagRecW(SQL_HANDLE_ENV, &handle, 1, sql_state.data(),
                         &native_err, msg_buf.data(),
                         static_cast<SQLSMALLINT>(msg_buf.size()), &msg_len));
    EXPECT_EQ(403, native_err);
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected_chars), msg_len);
    EXPECT_EQ(static_cast<SQLWCHAR>(0), sql_state[5]);
    EXPECT_EQ(static_cast<SQLWCHAR>(0x7F), sql_state[6]);
    auto decoded_state = BqConvertSQLWCHARToString(sql_state.data(), SQL_NTS);
    ASSERT_TRUE(decoded_state.Ok());
    EXPECT_EQ(SQLStates::k_42000(), *decoded_state);
    auto decoded_msg = BqConvertSQLWCHARToString(msg_buf.data(), SQL_NTS);
    ASSERT_TRUE(decoded_msg.Ok());
    EXPECT_EQ(full_utf8, *decoded_msg);

    // Null messageText length probe succeeds and populates sqlState & native.
    std::fill(sql_state.begin(), sql_state.end(), static_cast<SQLWCHAR>(0x7F));
    native_err = 0;
    msg_len = 0;
    ASSERT_EQ(SQL_SUCCESS,
              ::SQLGetDiagRecW(SQL_HANDLE_ENV, &handle, 1, sql_state.data(),
                               &native_err, nullptr, 128, &msg_len));
    EXPECT_EQ(403, native_err);
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected_chars), msg_len);
    decoded_state = BqConvertSQLWCHARToString(sql_state.data(), SQL_NTS);
    ASSERT_TRUE(decoded_state.Ok());
    EXPECT_EQ(SQLStates::k_42000(), *decoded_state);

    // Zero-length buffer leaves guard untouched and returns
    // SQL_SUCCESS_WITH_INFO without posting diagnostics.
    std::vector<SQLWCHAR> guard_buf(8, static_cast<SQLWCHAR>(0x5A));
    native_err = 0;
    msg_len = 0;
    ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
              ::SQLGetDiagRecW(SQL_HANDLE_ENV, &handle, 1, sql_state.data(),
                               &native_err, guard_buf.data(), 0, &msg_len));
    EXPECT_EQ(403, native_err);
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected_chars), msg_len);
    for (SQLWCHAR unit : guard_buf) {
      EXPECT_EQ(static_cast<SQLWCHAR>(0x5A), unit);
    }
    EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

    // Exact-size buffer (capacity == expected_chars) must still NUL-terminate
    // and return SQL_SUCCESS_WITH_INFO without posting diagnostics.
    std::vector<SQLWCHAR> exact_buf(expected_chars + 2U,
                                    static_cast<SQLWCHAR>(0x5A));
    msg_len = 0;
    ASSERT_EQ(
        SQL_SUCCESS_WITH_INFO,
        ::SQLGetDiagRecW(SQL_HANDLE_ENV, &handle, 1, sql_state.data(),
                         &native_err, exact_buf.data(),
                         static_cast<SQLSMALLINT>(expected_chars), &msg_len));
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected_chars), msg_len);
    EXPECT_EQ(static_cast<SQLWCHAR>(0), exact_buf[expected_chars - 1U]);
    EXPECT_EQ(static_cast<SQLWCHAR>(0x5A), exact_buf[expected_chars]);
    auto exact_decoded = BqConvertSQLWCHARToString(exact_buf.data(), SQL_NTS);
    ASSERT_TRUE(exact_decoded.Ok());
    EXPECT_EQ(prefix + "abc\xC3\xA9 \xE6\x9D\xB1", *exact_decoded);
    EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

    // Negative BufferLength returns SQL_ERROR upfront without touching outputs
    // or posting any diagnostic record.
    std::fill(sql_state.begin(), sql_state.end(), static_cast<SQLWCHAR>(0x33));
    std::fill(guard_buf.begin(), guard_buf.end(), static_cast<SQLWCHAR>(0x44));
    native_err = -55;
    msg_len = -66;
    ASSERT_EQ(SQL_ERROR,
              ::SQLGetDiagRecW(SQL_HANDLE_ENV, &handle, 1, sql_state.data(),
                               &native_err, guard_buf.data(), -10, &msg_len));
    EXPECT_EQ(-55, native_err);
    EXPECT_EQ(-66, msg_len);
    EXPECT_EQ(static_cast<SQLWCHAR>(0x33), sql_state[0]);
    EXPECT_EQ(static_cast<SQLWCHAR>(0x44), guard_buf[0]);
    EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());
  }

  // 2. >4096-byte message succeeds without 4096-byte cap or in-place aliasing.
  {
    EnvironmentHandle handle;
    std::string const large_payload(5000U, 'R');
    std::string const expected =
        "[Google][ODBC BigQuery Driver] " + large_payload;
    handle.GetDiagnostics().AddStatusRecord(
        {SQLStates::k_HY000(), large_payload, 500});

    std::vector<SQLWCHAR> sql_state(6, 0);
    SQLINTEGER native_err = 0;
    std::vector<SQLWCHAR> msg_buf(expected.size() + 16U,
                                  static_cast<SQLWCHAR>(0x7F));
    SQLSMALLINT msg_len = 0;
    ASSERT_EQ(
        SQL_SUCCESS,
        ::SQLGetDiagRecW(SQL_HANDLE_ENV, &handle, 1, sql_state.data(),
                         &native_err, msg_buf.data(),
                         static_cast<SQLSMALLINT>(msg_buf.size()), &msg_len));
    EXPECT_EQ(500, native_err);
    EXPECT_EQ(static_cast<SQLSMALLINT>(expected.size()), msg_len);
    EXPECT_EQ(static_cast<SQLWCHAR>(0), msg_buf[expected.size()]);
    auto decoded = BqConvertSQLWCHARToString(msg_buf.data(), SQL_NTS);
    ASSERT_TRUE(decoded.Ok());
    EXPECT_EQ(expected, *decoded);
  }
}

#ifndef _WIN32
TEST(SQLGetDiagW, Utf8WireEncodingMultibyteTruncation) {
  using google::cloud::odbc_bq_driver_internal::SetWcharEncodingFromConfig;
  using google::cloud::odbc_bq_driver_internal::TraceOptions;

  // Ensure one-time driver config loading from $GOOGLEBIGQUERYODBCINI (which
  // may contain `WcharEncoding=`) runs before overriding the wire encoding.
  TraceOptions::InitializeLogging();

  struct EncodingGuard {
    ~EncodingGuard() { SetWcharEncodingFromConfig(""); }
  } guard;
  SetWcharEncodingFromConfig("UTF-8");

  EnvironmentHandle handle;
  // Prefix is 31 ASCII bytes; "a" (1B) + "é" (2B) + "東" (3B) = 6 UTF-8 bytes.
  std::string const utf8_msg = "a\xC3\xA9\xE6\x9D\xB1";
  std::string const full_utf8 = "[Google][ODBC BigQuery Driver] " + utf8_msg;
  handle.GetDiagnostics().AddStatusRecord({SQLStates::k_HY000(), utf8_msg, 99});

  // Capacity 37 bytes -> max 36 payload bytes; "東" starts at byte 34 (3B), so
  // step-back stops after "aé" (34 bytes) + NUL at index 34.
  std::vector<unsigned char> field_buf(40, 0xCCU);
  SQLSMALLINT byte_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      ::SQLGetDiagFieldW(SQL_HANDLE_ENV, &handle, 1, SQL_DIAG_MESSAGE_TEXT,
                         field_buf.data(), 37, &byte_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(full_utf8.size()), byte_len);
  EXPECT_STREQ("[Google][ODBC BigQuery Driver] a\xC3\xA9",
               reinterpret_cast<char const*>(field_buf.data()));
  EXPECT_EQ(0xCCU, field_buf[37]);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());

  std::vector<unsigned char> state_buf(8, 0xDDU);
  std::vector<unsigned char> rec_buf(40, 0xEEU);
  SQLINTEGER native_err = 0;
  SQLSMALLINT rec_len = 0;
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetDiagRecW(
                SQL_HANDLE_ENV, &handle, 1,
                reinterpret_cast<SQLWCHAR*>(state_buf.data()), &native_err,
                reinterpret_cast<SQLWCHAR*>(rec_buf.data()), 37, &rec_len));
  EXPECT_EQ(99, native_err);
  EXPECT_STREQ("HY000", reinterpret_cast<char const*>(state_buf.data()));
  EXPECT_EQ(static_cast<SQLSMALLINT>(full_utf8.size()), rec_len);
  EXPECT_STREQ("[Google][ODBC BigQuery Driver] a\xC3\xA9",
               reinterpret_cast<char const*>(rec_buf.data()));
  EXPECT_EQ(0xEEU, rec_buf[37]);
  EXPECT_EQ(1U, handle.GetDiagnostics().GetStatusRecords().size());
}
#endif

TEST(ReportApiException, StdExceptionRecordsHY000OnDbc) {
  ConnectionHandle handle;
  SQLRETURN rc = SQL_SUCCESS;
  try {
    throw std::runtime_error("boom");
  } catch (...) {
    rc = ReportApiException(SQL_HANDLE_DBC, &handle, "SQLDriverConnect");
  }
  EXPECT_EQ(rc, SQL_ERROR);
  auto const& records = handle.GetDiagnostics().GetStatusRecords();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].sql_state, SQLStates::k_HY000());
  EXPECT_NE(records[0].message.find("SQLDriverConnect"), std::string::npos);
  EXPECT_NE(records[0].message.find("boom"), std::string::npos);
}

TEST(ReportApiException, BadAllocRecordsHY001OnStmt) {
  StatementHandle handle;
  SQLRETURN rc = SQL_SUCCESS;
  try {
    throw std::bad_alloc();
  } catch (...) {
    rc = ReportApiException(SQL_HANDLE_STMT, &handle, "SQLExecDirect");
  }
  EXPECT_EQ(rc, SQL_ERROR);
  auto const& records = handle.GetDiagnostics().GetStatusRecords();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].sql_state, SQLStates::k_HY001());
  EXPECT_NE(records[0].message.find("SQLExecDirect"), std::string::npos);
}

TEST(ReportApiException, UnknownExceptionRecordsHY000OnDesc) {
  odbc_bq_driver_internal::DescriptorHandle handle;
  SQLRETURN rc = SQL_SUCCESS;
  try {
    throw 42;
  } catch (...) {
    rc = ReportApiException(SQL_HANDLE_DESC, &handle, "SQLCopyDesc");
  }
  EXPECT_EQ(rc, SQL_ERROR);
  auto const& records = handle.GetDiagnostics().GetStatusRecords();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].sql_state, SQLStates::k_HY000());
  EXPECT_NE(records[0].message.find("SQLCopyDesc"), std::string::npos);
}

TEST(ReportApiException, RecordsOnEnvHandle) {
  EnvironmentHandle handle;
  SQLRETURN rc = SQL_SUCCESS;
  try {
    throw std::invalid_argument("bad arg");
  } catch (...) {
    rc = ReportApiException(SQL_HANDLE_ENV, &handle, "SQLSetEnvAttr");
  }
  EXPECT_EQ(rc, SQL_ERROR);
  auto const& records = handle.GetDiagnostics().GetStatusRecords();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].sql_state, SQLStates::k_HY000());
  EXPECT_NE(records[0].message.find("bad arg"), std::string::npos);
}

TEST(ReportApiException, AttachDiagnosticFalseDoesNotMutateHandle) {
  ConnectionHandle handle;
  SQLRETURN rc = SQL_SUCCESS;
  try {
    throw std::runtime_error("should only log");
  } catch (...) {
    rc = ReportApiException(SQL_HANDLE_DBC, &handle, "SQLFreeHandle",
                            /*attach_diagnostic=*/false);
  }
  EXPECT_EQ(rc, SQL_ERROR);
  EXPECT_TRUE(handle.GetDiagnostics().GetStatusRecords().empty());
}

TEST(ReportApiException, NullAndMismatchedHandlesAreSafe) {
  ConnectionHandle handle;
  try {
    throw std::runtime_error("null handle");
  } catch (...) {
    EXPECT_EQ(ReportApiException(SQL_HANDLE_DBC, nullptr, "SQLConnect"),
              SQL_ERROR);
    EXPECT_EQ(ReportApiException(SQL_HANDLE_STMT, &handle, "SQLExecute"),
              SQL_ERROR);
    EXPECT_EQ(ReportApiException(999, &handle, "SQLUnknown"), SQL_ERROR);
  }
  EXPECT_TRUE(handle.GetDiagnostics().GetStatusRecords().empty());
}

TEST(ReportApiException, WithoutActiveExceptionDoesNotTerminate) {
  ConnectionHandle handle;
  EXPECT_EQ(ReportApiException(SQL_HANDLE_DBC, &handle, "SQLConnect"),
            SQL_ERROR);
  auto const& records = handle.GetDiagnostics().GetStatusRecords();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].sql_state, SQLStates::k_HY000());
}

TEST(ReportApiException, NullApiNameFallsBackToOdbcApi) {
  ConnectionHandle handle;
  SQLRETURN rc = SQL_SUCCESS;
  try {
    throw std::runtime_error("null name");
  } catch (...) {
    rc = ReportApiException(SQL_HANDLE_DBC, &handle, nullptr);
  }
  EXPECT_EQ(rc, SQL_ERROR);
  auto const& records = handle.GetDiagnostics().GetStatusRecords();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].sql_state, SQLStates::k_HY000());
  EXPECT_NE(records[0].message.find("ODBC API"), std::string::npos);
  EXPECT_NE(records[0].message.find("null name"), std::string::npos);
}

}  // namespace google::cloud::odbc_bq_driver
