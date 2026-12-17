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

#include "google/cloud/odbc/bq_driver/odbc_sql_results.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_internal_commons.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_commons.h"
#include "google/cloud/odbc/bq_driver/odbc_descriptor.h"
#include "google/cloud/odbc/bq_driver/odbc_diagnostics.h"
#include "google/cloud/odbc/bq_driver/odbc_statement.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace google::cloud::odbc_bq_driver {

using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorRecord;
using google::cloud::odbc_bq_driver_internal::DescriptorType;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::StmtStates;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_testing_bq_driver_utils::CreateConnectionHandle;
using google::cloud::odbc_testing_bq_driver_utils::
    CreateDescRecordWithRandomValues;
using google::cloud::odbc_testing_bq_driver_utils::CreateStatementHandle;
using google::cloud::odbc_testing_bq_driver_utils::CreateStmtHandleWithState;
using ::testing::HasSubstr;

inline SQLUSMALLINT GetDescCount(SQLPOINTER ard) {
  SQLUSMALLINT out_desc_count;
  SQLRETURN status = SQLGetDescFieldInternal(ard, 0, SQL_DESC_COUNT,
                                             &out_desc_count, 0, nullptr);
  EXPECT_EQ(SQL_SUCCESS, status);
  return out_desc_count;
}

TEST(SQLBindColInternal, Basic) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status =
      SQLBindColInternal(&handle, 1, SQL_C_FLOAT, buf, 20, &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER ard = nullptr;
  status =
      SQLGetStmtAttrInternal(&handle, SQL_ATTR_APP_ROW_DESC, &ard, 0, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER out_buf;
  SQLINTEGER str_len = 0;
  status =
      SQLGetDescFieldInternal(ard, 1, SQL_DESC_DATA_PTR, &out_buf, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(buf, out_buf);

  SQLSMALLINT out_c_type;
  status =
      SQLGetDescFieldInternal(ard, 1, SQL_DESC_TYPE, &out_c_type, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_C_FLOAT, out_c_type);

  SQLSMALLINT out_concise_c_type;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_CONCISE_TYPE,
                                   &out_concise_c_type, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_C_FLOAT, out_concise_c_type);

  SQLLEN out_octet_length;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_OCTET_LENGTH,
                                   &out_octet_length, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(20, out_octet_length);

  SQLPOINTER out_desc_ind_ptr;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_INDICATOR_PTR,
                                   &out_desc_ind_ptr, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(&target_str_len, out_desc_ind_ptr);

  SQLPOINTER out_octet_length_ptr;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_OCTET_LENGTH_PTR,
                                   &out_octet_length_ptr, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(&target_str_len, out_octet_length_ptr);
}

TEST(SQLBindColInternal, TypeSqlCTypeDate) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status =
      SQLBindColInternal(&handle, 1, SQL_C_TYPE_DATE, buf, 20, &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER ard = nullptr;
  status =
      SQLGetStmtAttrInternal(&handle, SQL_ATTR_APP_ROW_DESC, &ard, 0, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER out_buf;
  SQLINTEGER str_len = 0;
  status =
      SQLGetDescFieldInternal(ard, 1, SQL_DESC_DATA_PTR, &out_buf, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(buf, out_buf);

  SQLSMALLINT out_c_type;
  status =
      SQLGetDescFieldInternal(ard, 1, SQL_DESC_TYPE, &out_c_type, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_DATETIME, out_c_type);

  SQLSMALLINT out_concise_c_type;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_CONCISE_TYPE,
                                   &out_concise_c_type, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_C_TYPE_DATE, out_concise_c_type);

  SQLSMALLINT out_datetime_interval_code;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_DATETIME_INTERVAL_CODE,
                                   &out_datetime_interval_code, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_CODE_DATE, out_datetime_interval_code);

  SQLLEN out_octet_length;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_OCTET_LENGTH,
                                   &out_octet_length, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(20, out_octet_length);

  SQLPOINTER out_desc_ind_ptr;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_INDICATOR_PTR,
                                   &out_desc_ind_ptr, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(&target_str_len, out_desc_ind_ptr);

  SQLPOINTER out_octet_length_ptr;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_OCTET_LENGTH_PTR,
                                   &out_octet_length_ptr, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(&target_str_len, out_octet_length_ptr);
}

TEST(SQLBindColInternal, TypeSqlCIntervalMonth) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status = SQLBindColInternal(&handle, 1, SQL_C_INTERVAL_MONTH, buf,
                                        20, &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER ard = nullptr;
  status =
      SQLGetStmtAttrInternal(&handle, SQL_ATTR_APP_ROW_DESC, &ard, 0, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER out_buf;
  SQLINTEGER str_len = 0;
  status =
      SQLGetDescFieldInternal(ard, 1, SQL_DESC_DATA_PTR, &out_buf, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(buf, out_buf);

  SQLSMALLINT out_c_type;
  status =
      SQLGetDescFieldInternal(ard, 1, SQL_DESC_TYPE, &out_c_type, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_INTERVAL, out_c_type);

  SQLSMALLINT out_concise_c_type;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_CONCISE_TYPE,
                                   &out_concise_c_type, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_C_INTERVAL_MONTH, out_concise_c_type);

  SQLSMALLINT out_datetime_interval_code;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_DATETIME_INTERVAL_CODE,
                                   &out_datetime_interval_code, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_CODE_MONTH, out_datetime_interval_code);

  SQLLEN out_octet_length;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_OCTET_LENGTH,
                                   &out_octet_length, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(20, out_octet_length);

  SQLPOINTER out_desc_ind_ptr;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_INDICATOR_PTR,
                                   &out_desc_ind_ptr, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(&target_str_len, out_desc_ind_ptr);

  SQLPOINTER out_octet_length_ptr;
  status = SQLGetDescFieldInternal(ard, 1, SQL_DESC_OCTET_LENGTH_PTR,
                                   &out_octet_length_ptr, 0, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(&target_str_len, out_octet_length_ptr);
}

TEST(SQLBindColInternal, UnBindindingBasic) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;

  // Binding a column
  SQLRETURN status = SQLBindColInternal(&handle, 1, SQL_C_INTERVAL_MONTH, buf,
                                        20, &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER ard = nullptr;
  status =
      SQLGetStmtAttrInternal(&handle, SQL_ATTR_APP_ROW_DESC, &ard, 0, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  EXPECT_EQ(1, GetDescCount(ard));

  // Unbinding a column
  status = SQLBindColInternal(&handle, 1, SQL_C_INTERVAL_MONTH, nullptr, 20,
                              &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(0, GetDescCount(ard));
}

// This test binds multiple columns, unbinds the highest col number,
// and verifies if SQL_DESC_COUNT is correct
TEST(SQLBindColInternal, UnBindindingComplex) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status;

  // Binding 2 columns
  status = SQLBindColInternal(&handle, 5, SQL_C_INTERVAL_MONTH, buf, 20,
                              &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);
  status = SQLBindColInternal(&handle, 2, SQL_C_INTERVAL_MONTH, buf, 20,
                              &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);

  SQLPOINTER ard = nullptr;
  status =
      SQLGetStmtAttrInternal(&handle, SQL_ATTR_APP_ROW_DESC, &ard, 0, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  EXPECT_EQ(5, GetDescCount(ard));

  // Unbinding the column with highest index
  status = SQLBindColInternal(&handle, 5, SQL_C_INTERVAL_MONTH, nullptr, 20,
                              &target_str_len);
  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(2, GetDescCount(ard));
}

TEST(SQLBindColInternal, InvalidColNumber) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status = SQLBindColInternal(&handle, 0, SQL_C_INTERVAL_MONTH,
                                        nullptr, 20, &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);
}

TEST(SQLBindColInternal, InvalidBufLen) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status = SQLBindColInternal(&handle, 0, SQL_C_INTERVAL_MONTH, buf,
                                        -1, &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);
}

TEST(SQLBindColInternal, InvalidCType) {
  StatementHandle handle = CreateStatementHandle();
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status = SQLBindColInternal(&handle, 2, SQL_UNKNOWN_TYPE, buf, 20,
                                        &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);

  SQLPOINTER ard = nullptr;
  status =
      SQLGetStmtAttrInternal(&handle, SQL_ATTR_APP_ROW_DESC, &ard, 0, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  // If SQLBindColInternal has failed, SQL_DESC_COUNT should remain unchanged
  EXPECT_EQ(0, GetDescCount(ard));
}

TEST(SQLNumResultColsInternal, InvalidHandle) {
  StatementHandle* stmt_handle = nullptr;
  SQLSMALLINT column_count;

  SQLRETURN ret = SQLNumResultColsInternal(stmt_handle, &column_count);

  EXPECT_EQ(ret, SQL_INVALID_HANDLE);
}

TEST(SQLNumResultColsInternal, NullColumnCountPtr) {
  StatementHandle handle = CreateStatementHandle();
  SQLRETURN ret = SQLNumResultColsInternal(&handle, nullptr);

  ASSERT_EQ(ret, SQL_ERROR);
  EXPECT_EQ(SQLStates::k_HY001(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLNumResultColsInternal, StateCheck) {
  StatementHandle handle = CreateStatementHandle();

  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);

  SQLSMALLINT column_count;
  SQLRETURN ret = SQLNumResultColsInternal(&handle, &column_count);

  EXPECT_EQ(ret, SQL_SUCCESS);
  EXPECT_EQ(column_count, 0);
}
void AssertDescribeColumnResults(
    SQLRETURN status, DescriptorRecord const& record, SQLCHAR column_name[15],
    SQLSMALLINT column_name_Le, SQLSMALLINT data_type, SQLULEN column_size,
    SQLSMALLINT decimal_digits, SQLSMALLINT nullable) {
  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(record.concise_type, data_type);
  switch (data_type) {
    case SQL_NUMERIC:
    case SQL_DECIMAL:
    case SQL_INTEGER:
    case SQL_SMALLINT:
    case SQL_TINYINT:
    case SQL_BIGINT:
      EXPECT_EQ(record.precision, column_size);
      break;
    default:
      EXPECT_EQ(record.length, column_size);
  }
  switch (data_type) {
    case SQL_TYPE_DATE:
    case SQL_TYPE_TIME:
    case SQL_TYPE_TIMESTAMP:
    case SQL_INTERVAL_SECOND:
    case SQL_INTERVAL_DAY_TO_SECOND:
    case SQL_INTERVAL_HOUR_TO_SECOND:
    case SQL_INTERVAL_MINUTE_TO_SECOND:
      EXPECT_EQ(record.precision, decimal_digits);
      break;
    case SQL_DECIMAL:
    case SQL_NUMERIC:
    case SQL_SMALLINT:
    case SQL_INTEGER:
    case SQL_BIGINT:
      EXPECT_EQ(record.scale, decimal_digits);
      break;
    default:
      EXPECT_EQ(0, decimal_digits);
  }

  EXPECT_EQ(record.nullable, nullable);
  EXPECT_EQ(record.name, std::string(reinterpret_cast<char*>(column_name)));
  EXPECT_EQ(record.name.size(), column_name_Le);
}

TEST(SQLDescribeColumn, FailInvalidhandle) {
  SQLSMALLINT data_type = 0;
  SQLULEN column_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLCHAR column_name[15];
  SQLSMALLINT column_name_le = 0;

  SQLRETURN status = SQLDescribeColInternal(
      nullptr, 1, column_name, 20, &column_name_le, &data_type, &column_size,
      &decimal_digits, &nullable);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLDescribeColumn, FailColumnnumberiszero) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  SQLSMALLINT data_type = 0;
  SQLULEN column_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLCHAR column_name[15];
  SQLSMALLINT column_name_le = 0;

  SQLRETURN status = SQLDescribeColInternal(
      &stmt_handle, 0, column_name, 20, &column_name_le, &data_type,
      &column_size, &decimal_digits, &nullable);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07006(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDescribeColumn, FailInvalidcolumnnumber) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  SQLSMALLINT data_type = 0;
  SQLULEN column_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLCHAR column_name[15];
  SQLSMALLINT column_name_le = 0;

  SQLRETURN status = SQLDescribeColInternal(
      &stmt_handle, 10, column_name, 20, &column_name_le, &data_type,
      &column_size, &decimal_digits, &nullable);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDescribeColumn, FailStatementisnotprepared) {
  StatementHandle stmt_handle = CreateStatementHandle();
  DescriptorRecord record;
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLUSMALLINT column_number = 1;
  ird.BindNewDescriptorRecord(column_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN column_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLCHAR column_name[15];
  SQLSMALLINT column_name_le = 0;
  SQLRETURN status = SQLDescribeColInternal(
      &stmt_handle, column_number, column_name, 20, &column_name_le, &data_type,
      &column_size, &decimal_digits, &nullable);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY010(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDescribeColumn, DescribeSqlNumeric) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_NUMERIC);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLUSMALLINT column_number = 1;
  ird.BindNewDescriptorRecord(column_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN column_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLCHAR column_name[15];
  SQLSMALLINT column_name_le = 0;
  SQLRETURN status = SQLDescribeColInternal(
      &stmt_handle, column_number, column_name, 20, &column_name_le, &data_type,
      &column_size, &decimal_digits, &nullable);

  AssertDescribeColumnResults(status, record, column_name, column_name_le,
                              data_type, column_size, decimal_digits, nullable);
}

TEST(SQLDescribeColumn, DescribeSqlChar) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_CHAR);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLUSMALLINT column_number = 1;
  ird.BindNewDescriptorRecord(column_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN column_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLCHAR column_name[15];
  SQLSMALLINT column_name_le = 0;
  SQLRETURN status = SQLDescribeColInternal(
      &stmt_handle, column_number, column_name, 20, &column_name_le, &data_type,
      &column_size, &decimal_digits, &nullable);

  AssertDescribeColumnResults(status, record, column_name, column_name_le,
                              data_type, column_size, decimal_digits, nullable);
}

TEST(SQLDescribeColumn, DescribeSqlDate) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_TYPE_DATE);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLUSMALLINT column_number = 1;
  ird.BindNewDescriptorRecord(column_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN column_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLCHAR column_name[15];
  SQLSMALLINT column_name_le = 0;
  SQLRETURN status = SQLDescribeColInternal(
      &stmt_handle, column_number, column_name, 20, &column_name_le, &data_type,
      &column_size, &decimal_digits, &nullable);

  AssertDescribeColumnResults(status, record, column_name, column_name_le,
                              data_type, column_size, decimal_digits, nullable);
}

TEST(SQLColAttributeInternal, FailInvalidhandle) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);

  SQLRETURN status =
      SQLColAttributeInternal(&conn_handle, 0, 0, nullptr, 0, nullptr, nullptr);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLColAttributeInternal, FailInvalidfieldidentifier) {
  StatementHandle stmt_handle = CreateStatementHandle();

  SQLRETURN status = SQLColAttributeInternal(&stmt_handle, 1, 111, nullptr, 0,
                                             nullptr, nullptr);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY091(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLCloseCursorInternal, FailInvalidhandle) {
  SQLRETURN status = SQLCloseCursorInternal(nullptr);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLCloseCursorInternal, FailCursorisnotopen) {
  StatementHandle stmt_handle = CreateStatementHandle();

  SQLRETURN status = SQLCloseCursorInternal(&stmt_handle);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_24000(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLCloseCursorInternal, CloseCursorAftersqlexecute) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  stmt_handle.SetStatementPrepared();

  SQLRETURN status = SQLCloseCursorInternal(&stmt_handle);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(StmtStates::kStatementPrepared, stmt_handle.GetStmtState());
  EXPECT_FALSE(stmt_handle.IsCursorOpen());
}

TEST(SQLCloseCursorInternal, CloseCursorAftersqlexecdirect) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);

  SQLRETURN status = SQLCloseCursorInternal(&stmt_handle);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(StmtStates::kStatementNotPrepared, stmt_handle.GetStmtState());
  EXPECT_FALSE(stmt_handle.IsCursorOpen());
}

TEST(SQLRowCountInternal, NullStatementHandle) {
  SQLLEN row_count = 0;
  SQLRETURN result = SQLRowCountInternal(nullptr, &row_count);

  EXPECT_EQ(result, SQL_INVALID_HANDLE);
}

TEST(SQLRowCountInternal, NullRowCountPointer) {
  StatementHandle handle = CreateStatementHandle();

  SQLRETURN result = SQLRowCountInternal(&handle, nullptr);
  ASSERT_EQ(result, SQL_ERROR);
  EXPECT_EQ(SQLStates::k_HY001(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLRowCountInternal, WrongState) {
  StatementHandle handle = CreateStatementHandle();
  handle.SetStmtState(StmtStates::kStatementNotPrepared);
  SQLLEN* row_count = nullptr;
  SQLRETURN ret = SQLRowCountInternal(&handle, row_count);

  ASSERT_EQ(ret, SQL_ERROR);
  EXPECT_EQ(SQLStates::k_HY001(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetData, InvalidColumnBookmark) {
  StatementHandle handle = CreateStatementHandle();
  handle.SetStmtState(StmtStates::kStatementPrepared);
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status =
      SQLGetDataInternal(&handle, 0, SQL_CHAR, buf, 1024, &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Invalid descriptor index"));
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetData, FailNullTargetvalue) {
  StatementHandle handle = CreateStatementHandle();
  handle.SetStmtState(StmtStates::kStatementPrepared);
  SQLLEN target_str_len;
  SQLRETURN status =
      SQLGetDataInternal(&handle, 1, SQL_CHAR, nullptr, 1024, &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Invalid use of null pointer"));
  EXPECT_EQ(SQLStates::k_HY009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetData, InvalidBufferLength) {
  StatementHandle handle = CreateStatementHandle();
  handle.SetStmtState(StmtStates::kStatementPrepared);
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status =
      SQLGetDataInternal(&handle, 1, SQL_CHAR, buf, -20, &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Invalid string or buffer length"));
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetData, InvalidColumnNumber) {
  StatementHandle handle = CreateStatementHandle();
  handle.SetStmtState(StmtStates::kStatementPrepared);
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status =
      SQLGetDataInternal(&handle, 10, SQL_CHAR, buf, 1024, &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Invalid Column In Result Set"));
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetData, InvalidTargetType) {
  StatementHandle handle = CreateStatementHandle();
  handle.SetStmtState(StmtStates::kStatementPrepared);
  SQLCHAR buf[20];
  SQLLEN target_str_len;
  SQLRETURN status =
      SQLGetDataInternal(&handle, 1, SQL_C_DATE, buf, 1024, &target_str_len);
  ASSERT_EQ(SQL_ERROR, status);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Program type out of range"));
  EXPECT_EQ(SQLStates::k_HY003(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDescribeColumn, NullDecimalDigitsPtrDoesNotCrash) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_VARCHAR);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.BindNewDescriptorRecord(1, record);

  SQLSMALLINT name_len = 0;
  SQLRETURN status =
      SQLDescribeColInternal(&stmt_handle, 1, nullptr, 0, &name_len, nullptr,
                             nullptr, nullptr, nullptr);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(static_cast<SQLSMALLINT>(record.name.size()), name_len);
}

TEST(SQLDescribeColW, LargeNameNullProbeAndTruncation) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_VARCHAR);
  record.name = std::string(5000, 'C');
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.BindNewDescriptorRecord(1, record);

  // 1. NULL output-buffer length probe (and NULL metadata pointers)
  SQLSMALLINT name_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLDescribeColW(&stmt_handle, 1, nullptr, 0, &name_len, nullptr,
                              nullptr, nullptr, nullptr));
  EXPECT_EQ(5000, name_len);

  // 2. >4096-byte column name without overflowing stack staging
  std::vector<SQLWCHAR> large_buf(8192, static_cast<SQLWCHAR>(0x7F));
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLDescribeColW(&stmt_handle, 1, large_buf.data(),
                              static_cast<SQLSMALLINT>(large_buf.size()),
                              &name_len, nullptr, nullptr, nullptr, nullptr));
  EXPECT_EQ(5000, name_len);
  EXPECT_EQ(std::wstring(5000, L'C'),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                large_buf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), large_buf[5000]);

  // 3. Truncation NUL-terminates, reports untruncated wide length, and logs
  // 01004
  std::vector<SQLWCHAR> small_buf(6, static_cast<SQLWCHAR>(0x7F));
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLDescribeColW(&stmt_handle, 1, small_buf.data(), 5, &name_len,
                              nullptr, nullptr, nullptr, nullptr));
  EXPECT_EQ(5000, name_len);
  EXPECT_EQ(std::wstring(4, L'C'),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                small_buf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), small_buf[4]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x7F), small_buf[5]);
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_01004(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // 4. Negative BufferLength returns HY090
  EXPECT_EQ(SQL_ERROR,
            ::SQLDescribeColW(&stmt_handle, 1, small_buf.data(), -1, &name_len,
                              nullptr, nullptr, nullptr, nullptr));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLNativeSqlW, LargeSqlTruncationAndNullGuards) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);

  std::wstring long_wsql = L"SELECT '" + std::wstring(5000, L'A') + L"'";
  std::vector<SQLWCHAR> in_wbuf(long_wsql.size() + 1, 0);
  google::cloud::odbc_bq_driver_internal::WriteWideToWireBuffer(
      long_wsql, in_wbuf.data(), long_wsql.size(), /*null_terminate=*/true);

  // 1. >4096-byte SQL succeeds without stack overflow
  std::vector<SQLWCHAR> out_wbuf(8192, static_cast<SQLWCHAR>(0x5A));
  SQLINTEGER out_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS,
      ::SQLNativeSqlW(&conn_handle, in_wbuf.data(), SQL_NTS, out_wbuf.data(),
                      static_cast<SQLINTEGER>(out_wbuf.size()), &out_len));
  EXPECT_EQ(static_cast<SQLINTEGER>(long_wsql.size()), out_len);
  EXPECT_EQ(long_wsql,
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                out_wbuf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), out_wbuf[long_wsql.size()]);

  // 2. Truncation writes NUL-terminated prefix and returns 01004
  std::vector<SQLWCHAR> trunc_buf(11, static_cast<SQLWCHAR>(0x5A));
  out_len = 0;
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLNativeSqlW(&conn_handle, in_wbuf.data(), SQL_NTS,
                            trunc_buf.data(), 10, &out_len));
  EXPECT_EQ(static_cast<SQLINTEGER>(long_wsql.size()), out_len);
  EXPECT_EQ(long_wsql.substr(0, 9),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                trunc_buf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), trunc_buf[9]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x5A), trunc_buf[10]);
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_01004(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // 3. NULL output buffer with positive BufferLength probes length with
  // SQL_SUCCESS
  out_len = 0;
  EXPECT_EQ(SQL_SUCCESS, ::SQLNativeSqlW(&conn_handle, in_wbuf.data(), SQL_NTS,
                                         nullptr, 64, &out_len));
  EXPECT_EQ(static_cast<SQLINTEGER>(long_wsql.size()), out_len);

  // 4. BufferLength == 0 returns 01004 without touching output buffer
  auto canary = static_cast<SQLWCHAR>(0x33);
  out_len = 0;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLNativeSqlW(&conn_handle, in_wbuf.data(), SQL_NTS, &canary, 0,
                            &out_len));
  EXPECT_EQ(static_cast<SQLWCHAR>(0x33), canary);
  EXPECT_EQ(static_cast<SQLINTEGER>(long_wsql.size()), out_len);

  // 5. Negative lengths return HY090
  EXPECT_EQ(SQL_ERROR, ::SQLNativeSqlW(&conn_handle, in_wbuf.data(), SQL_NTS,
                                       out_wbuf.data(), -1, &out_len));
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(SQL_ERROR, ::SQLNativeSqlW(&conn_handle, in_wbuf.data(), -5,
                                       out_wbuf.data(), 16, &out_len));
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLColAttributeInternal, AllNumericAttributesOverwriteFullSqllen) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

  DescriptorRecord record1;
  record1.auto_unique_value = SQL_TRUE;
  record1.case_sensitive = SQL_FALSE;
  record1.concise_type = SQL_BIGINT;  // negative (-5) tests sign extension
  record1.datetime_interval_code = SQL_CODE_TIMESTAMP;
  record1.datetime_interval_precision = 6;
  record1.display_size = 20;
  record1.fixed_prec_scale = SQL_TRUE;
  record1.length = 19;
  record1.nullable = SQL_NULLABLE;
  record1.num_prec_radix = 10;
  record1.octet_length = 8;
  record1.precision = 19;
  record1.scale = 2;
  record1.searchable = SQL_PRED_BASIC;
  record1.type = SQL_BIGINT;
  record1.unnamed = SQL_NAMED;
  record1.sql_desc_unsigned = SQL_FALSE;
  record1.updatable = SQL_ATTR_READONLY;
  ird.BindNewDescriptorRecord(1, record1);

  DescriptorRecord record2;
  record2.type = SQL_NUMERIC;
  record2.concise_type = SQL_NUMERIC;
  record2.nullable = SQL_NO_NULLS;
  record2.precision = 38;
  record2.scale = 9;
  ird.BindNewDescriptorRecord(2, record2);

  constexpr std::array<SQLLEN, 2> kSentinels = {
      static_cast<SQLLEN>(0xDEADBEEFCAFEBABEULL),
      static_cast<SQLLEN>(-1),
  };

  // Header numeric fields queried with column_number == 0.
  std::vector<std::pair<SQLUSMALLINT, SQLLEN>> const header_cases = {
      {SQL_DESC_ALLOC_TYPE, SQL_DESC_ALLOC_AUTO},
      {SQL_DESC_COUNT, 2},
  };
  for (SQLLEN sentinel : kSentinels) {
    for (auto const& [field_id, expected] : header_cases) {
      SQLLEN out_val = sentinel;
      SQLRETURN status = SQLColAttributeInternal(&stmt_handle, 0, field_id,
                                                 nullptr, 0, nullptr, &out_val);
      EXPECT_EQ(SQL_SUCCESS, status) << "field_id=" << field_id;
      EXPECT_EQ(expected, out_val) << "field_id=" << field_id;
    }
  }

  // All 18 numeric IRD record fields on column 1.
  std::vector<std::pair<SQLUSMALLINT, SQLLEN>> const record1_cases = {
      {SQL_DESC_AUTO_UNIQUE_VALUE, SQL_TRUE},
      {SQL_DESC_CASE_SENSITIVE, SQL_FALSE},
      {SQL_DESC_CONCISE_TYPE, SQL_BIGINT},
      {SQL_DESC_DATETIME_INTERVAL_CODE, SQL_CODE_TIMESTAMP},
      {SQL_DESC_DATETIME_INTERVAL_PRECISION, 6},
      {SQL_DESC_DISPLAY_SIZE, 20},
      {SQL_DESC_FIXED_PREC_SCALE, SQL_TRUE},
      {SQL_DESC_LENGTH, 19},
      {SQL_DESC_NULLABLE, SQL_NULLABLE},
      {SQL_DESC_NUM_PREC_RADIX, 10},
      {SQL_DESC_OCTET_LENGTH, 8},
      {SQL_DESC_PRECISION, 19},
      {SQL_DESC_SCALE, 2},
      {SQL_DESC_SEARCHABLE, SQL_PRED_BASIC},
      {SQL_DESC_TYPE, SQL_BIGINT},
      {SQL_DESC_UNNAMED, SQL_NAMED},
      {SQL_DESC_UNSIGNED, SQL_FALSE},
      {SQL_DESC_UPDATABLE, SQL_ATTR_READONLY},
  };
  for (SQLLEN sentinel : kSentinels) {
    for (auto const& [field_id, expected] : record1_cases) {
      SQLLEN out_val = sentinel;
      SQLRETURN status = SQLColAttributeInternal(&stmt_handle, 1, field_id,
                                                 nullptr, 0, nullptr, &out_val);
      EXPECT_EQ(SQL_SUCCESS, status) << "field_id=" << field_id;
      EXPECT_EQ(expected, out_val) << "field_id=" << field_id;
    }
  }

  // Positive SQL_DESC_TYPE / SQL_DESC_CONCISE_TYPE on column 2.
  for (SQLLEN sentinel : kSentinels) {
    SQLLEN out_val = sentinel;
    EXPECT_EQ(SQL_SUCCESS,
              SQLColAttributeInternal(&stmt_handle, 2, SQL_DESC_TYPE, nullptr,
                                      0, nullptr, &out_val));
    EXPECT_EQ(SQL_NUMERIC, out_val);

    out_val = sentinel;
    EXPECT_EQ(SQL_SUCCESS,
              SQLColAttributeInternal(&stmt_handle, 2, SQL_DESC_CONCISE_TYPE,
                                      nullptr, 0, nullptr, &out_val));
    EXPECT_EQ(SQL_NUMERIC, out_val);
  }

  // Public SQLColAttribute entry point on SQL_DESC_COUNT.
  auto col_count = static_cast<SQLLEN>(0xDEADBEEFCAFE0000ULL);
  ASSERT_EQ(SQL_SUCCESS, ::SQLColAttribute(&stmt_handle, 0, SQL_DESC_COUNT,
                                           nullptr, 0, nullptr, &col_count));
  EXPECT_EQ(2, col_count);
}

TEST(SQLColAttributeInternal,
     StringAttributeWritesOnlySmallIntLengthAndAcceptsNullPtr) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

  DescriptorRecord record;
  record.name = "col_name";
  record.label = "col_label";
  ird.BindNewDescriptorRecord(1, record);

  constexpr SQLSMALLINT kGuard = 0x5A5A;
  std::array<SQLSMALLINT, 2> str_len = {0x7FFF, kGuard};
  char buf[32] = {};
  ASSERT_EQ(SQL_SUCCESS,
            SQLColAttributeInternal(&stmt_handle, 1, SQL_DESC_NAME, buf,
                                    static_cast<SQLSMALLINT>(sizeof(buf)),
                                    str_len.data(), nullptr));
  EXPECT_EQ("col_name", std::string(buf));
  EXPECT_EQ(8, str_len[0]);
  EXPECT_EQ(kGuard, str_len[1]);

  // Null StringLengthPtr is accepted.
  std::array<char, 32> label_buf = {};
  ASSERT_EQ(SQL_SUCCESS,
            SQLColAttributeInternal(
                &stmt_handle, 1, SQL_DESC_LABEL, label_buf.data(),
                static_cast<SQLSMALLINT>(label_buf.size()), nullptr, nullptr));
  EXPECT_EQ("col_label", std::string(label_buf.data()));

  // Negative BufferLength returns HY090 and leaves buffer untouched.
  std::vector<char> guarded_buf(16, 'Z');
  SQLSMALLINT err_len = 0;
  EXPECT_EQ(SQL_ERROR,
            SQLColAttributeInternal(&stmt_handle, 1, SQL_DESC_NAME,
                                    guarded_buf.data(), -1, &err_len, nullptr));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(std::string(16, 'Z'),
            std::string(guarded_buf.data(), guarded_buf.size()));
}

TEST(SQLColAttributeW, NullZeroNegativeEmptyAndNumericAttributes) {
  using google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString;
  using google::cloud::odbc_bq_driver_internal::WireWcharSize;

  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

  DescriptorRecord record;
  record.name = "column_name_example";
  record.schema_name = "";
  record.type = SQL_VARCHAR;
  ird.BindNewDescriptorRecord(1, record);

  size_t const wire_sz = WireWcharSize();
  auto const expected_name_bytes =
      static_cast<SQLSMALLINT>(record.name.size() * wire_sz);

  std::vector<uint32_t> storage(32);
  auto* bytes = reinterpret_cast<uint8_t*>(storage.data());
  auto* wbuf = reinterpret_cast<SQLWCHAR*>(storage.data());

  // Empty string attribute with nullptr and non-null 0-byte buffer must report
  // 0 (not the legacy "Not Set" sentinel length 7 / 14).
  SQLSMALLINT str_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_SCHEMA_NAME, nullptr,
                               0, &str_len, nullptr));
  EXPECT_EQ(SQLSMALLINT{0}, str_len);

  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_SCHEMA_NAME, wbuf, 0,
                               &str_len, nullptr));
  EXPECT_EQ(SQLSMALLINT{0}, str_len);
  EXPECT_TRUE(std::all_of(bytes, bytes + (storage.size() * sizeof(uint32_t)),
                          [](uint8_t b) { return b == 0xAA; }));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_01004(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_TRUE(ird.GetDiagnostics().GetStatusRecords().empty());

  // 1-code-unit buffer fits empty string NUL terminator.
  str_len = -1;
  EXPECT_EQ(
      SQL_SUCCESS,
      ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_SCHEMA_NAME, wbuf,
                         static_cast<SQLSMALLINT>(wire_sz), &str_len, nullptr));
  EXPECT_EQ(SQLSMALLINT{0}, str_len);
  for (size_t i = 0; i < wire_sz; ++i) {
    EXPECT_EQ(0, bytes[i]);
  }
  EXPECT_EQ(0xAA, bytes[wire_sz]);

  // Non-empty string attribute: nullptr probes (0 and > 0) report full byte
  // length and succeed.
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS, ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_NAME,
                                            nullptr, 0, &str_len, nullptr));
  EXPECT_EQ(expected_name_bytes, str_len);

  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS, ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_NAME,
                                            nullptr, 64, &str_len, nullptr));
  EXPECT_EQ(expected_name_bytes, str_len);

  // Non-empty string attribute with non-null 0-byte (and sub-wchar) buffer
  // returns 01004 with full byte length and leaves buffer untouched.
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_NAME, wbuf, 0,
                               &str_len, nullptr));
  EXPECT_EQ(expected_name_bytes, str_len);
  EXPECT_TRUE(std::all_of(bytes, bytes + (storage.size() * sizeof(uint32_t)),
                          [](uint8_t b) { return b == 0xAA; }));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_01004(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  if (wire_sz > 1) {
    str_len = -1;
    EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
              ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_NAME, wbuf, 1,
                                 &str_len, nullptr));
    EXPECT_EQ(expected_name_bytes, str_len);
    EXPECT_EQ(0xAA, bytes[0]);
  }

  // Truncation (4 code units in bytes) writes "col\0" and reports full bytes.
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_NAME, wbuf,
                               static_cast<SQLSMALLINT>(4 * wire_sz), &str_len,
                               nullptr));
  EXPECT_EQ(expected_name_bytes, str_len);
  auto decoded = BqConvertSQLWCHARToString(wbuf, SQL_NTS);
  ASSERT_TRUE(decoded.Ok());
  EXPECT_EQ("col", *decoded);
  EXPECT_EQ(0xAA, bytes[4 * wire_sz]);

  // Exact fit (including NUL) succeeds and writes full string.
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  str_len = -1;
  auto const fit_bytes =
      static_cast<SQLSMALLINT>((record.name.size() + 1) * wire_sz);
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_NAME, wbuf, fit_bytes,
                               &str_len, nullptr));
  EXPECT_EQ(expected_name_bytes, str_len);
  decoded = BqConvertSQLWCHARToString(wbuf, SQL_NTS);
  ASSERT_TRUE(decoded.Ok());
  EXPECT_EQ(record.name, *decoded);
  EXPECT_EQ(0xAA, bytes[fit_bytes]);

  // Negative BufferLength on string field returns HY090 on statement handle
  // without touching buffer.
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  EXPECT_EQ(SQL_ERROR, ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_NAME, wbuf,
                                          -1, &str_len, nullptr));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(0xAA, bytes[0]);

  // Out-of-range column returns SQL_NO_DATA with 07009 on statement handle.
  EXPECT_EQ(SQL_NO_DATA, ::SQLColAttributeW(&stmt_handle, 2, SQL_DESC_NAME,
                                            nullptr, 0, &str_len, nullptr));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_07009(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_TRUE(ird.GetDiagnostics().GetStatusRecords().empty());

  // Numeric attributes do not touch characterAttribute and ignore negative
  // BufferLength values.
  SQLLEN num_val = -1;
  EXPECT_EQ(SQL_SUCCESS, ::SQLColAttributeW(&stmt_handle, 1, SQL_DESC_TYPE,
                                            nullptr, 0, nullptr, &num_val));
  EXPECT_EQ(SQLLEN{SQL_VARCHAR}, num_val);

  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  num_val = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLColAttributeW(&stmt_handle, 0, SQL_DESC_COUNT, wbuf,
                               SQL_IS_INTEGER, nullptr, &num_val));
  EXPECT_EQ(SQLLEN{1}, num_val);
  EXPECT_EQ(0xAA, bytes[0]);

  // > 4096-byte column name succeeds without fixed stack buffer overflow.
  DescriptorRecord long_record;
  long_record.name = std::string(5000, 'C');
  ird.BindNewDescriptorRecord(2, long_record);
  auto const expected_long_bytes =
      static_cast<SQLSMALLINT>(long_record.name.size() * wire_sz);
  std::vector<uint32_t> large_storage(5002);
  auto* large_wbuf = reinterpret_cast<SQLWCHAR*>(large_storage.data());
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLColAttributeW(&stmt_handle, 2, SQL_DESC_NAME, large_wbuf,
                               static_cast<SQLSMALLINT>(5001 * wire_sz),
                               &str_len, nullptr));
  EXPECT_EQ(expected_long_bytes, str_len);
  decoded = BqConvertSQLWCHARToString(large_wbuf, SQL_NTS);
  ASSERT_TRUE(decoded.Ok());
  EXPECT_EQ(long_record.name, *decoded);
}

namespace {

using google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString;
using google::cloud::odbc_bq_driver_internal::BQDataType;
using google::cloud::odbc_bq_driver_internal::DSRow;
using google::cloud::odbc_bq_driver_internal::DSValue;
using google::cloud::odbc_bq_driver_internal::kNullValue;
using google::cloud::odbc_bq_driver_internal::ResultSet;
using google::cloud::odbc_bq_driver_internal::StringToDSValue;
using google::cloud::odbc_bq_driver_internal::WireWcharSize;

DSValue MakeDSValue(std::string const& s) {
  DSValue v;
  StringToDSValue(s, v);
  return v;
}

StatementHandle MakeSingleRowHandle(
    std::vector<std::pair<BQDataType, DSValue>> const& columns) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  ResultSet result_set;
  DSRow row;
  for (size_t i = 0; i < columns.size(); ++i) {
    result_set.row_schema.push_back(
        {static_cast<int>(i), columns[i].first, false});
    row.push_back(columns[i].second);
  }
  result_set.rows.push_back(std::move(row));
  result_set.cursor = 0;
  handle.SetResultSet(result_set);
  return handle;
}

}  // namespace

TEST(SQLGetData, FixedLengthCTypesOnStringColumnWithZeroAndSmallBuffer) {
  StatementHandle handle = MakeSingleRowHandle({
      {BQDataType::kString, MakeDSValue("12345")},
      {BQDataType::kString, MakeDSValue("3.14159")},
      {BQDataType::kString, MakeDSValue("42")},
  });

  // SQL_C_SBIGINT with BufferLength = 0 and BufferLength < ds_val.size()
  int64_t out_i64 = 0;
  SQLLEN ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_SBIGINT, &out_i64, 0, &ind));
  EXPECT_EQ(12345, out_i64);
  EXPECT_EQ(static_cast<SQLLEN>(sizeof(int64_t)), ind);

  out_i64 = 0;
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_SBIGINT, &out_i64, 4, &ind));
  EXPECT_EQ(12345, out_i64);
  EXPECT_EQ(static_cast<SQLLEN>(sizeof(int64_t)), ind);

  // Repeated call must not attempt piecewise staging or OOB reads.
  out_i64 = 0;
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_SBIGINT, &out_i64, 4, &ind));
  EXPECT_EQ(12345, out_i64);

  // SQL_C_DOUBLE with BufferLength = 0 and BufferLength < ds_val.size()
  SQLDOUBLE out_double = 0.0;
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 2, SQL_C_DOUBLE, &out_double, 0, &ind));
  EXPECT_DOUBLE_EQ(3.14159, out_double);
  EXPECT_EQ(static_cast<SQLLEN>(sizeof(SQLDOUBLE)), ind);

  out_double = 0.0;
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 2, SQL_C_DOUBLE, &out_double, 2, &ind));
  EXPECT_DOUBLE_EQ(3.14159, out_double);

  // SQL_C_INTERVAL_YEAR with BufferLength = 0 and BufferLength = 1
  SQL_INTERVAL_STRUCT out_interval = {};
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS, SQLGetDataInternal(&handle, 3, SQL_C_INTERVAL_YEAR,
                                            &out_interval, 0, &ind));
  EXPECT_EQ(42U, out_interval.intval.year_month.year);
  EXPECT_EQ(static_cast<SQLLEN>(sizeof(SQL_INTERVAL_STRUCT)), ind);

  out_interval = {};
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS, SQLGetDataInternal(&handle, 3, SQL_C_INTERVAL_YEAR,
                                            &out_interval, 1, &ind));
  EXPECT_EQ(42U, out_interval.intval.year_month.year);
}

TEST(SQLGetData, SubWcharAndZeroBufferLengthsDoNotUnderflowOrWrite) {
  StatementHandle handle = MakeSingleRowHandle({
      {BQDataType::kString, MakeDSValue("hello")},
      {BQDataType::kString, MakeDSValue("")},
  });
  size_t const wire_sz = WireWcharSize();

  // SQL_C_CHAR with BufferLength = 0 leaves guard bytes untouched and returns
  // 01004 with full byte length.
  constexpr uint8_t kGuard = 0xA5U;
  std::vector<uint8_t> guard_buf(16, kGuard);
  SQLLEN ind = -1;
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      SQLGetDataInternal(&handle, 1, SQL_C_CHAR, guard_buf.data(), 0, &ind));
  EXPECT_EQ(5, ind);
  EXPECT_EQ(std::vector<uint8_t>(16, kGuard), guard_buf);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_01004(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Follow-up full read after length probe succeeds cleanly.
  std::vector<char> char_buf(8, '\x7F');
  ASSERT_EQ(SQL_SUCCESS, SQLGetDataInternal(&handle, 1, SQL_C_CHAR,
                                            char_buf.data(), 6, &ind));
  EXPECT_EQ(5, ind);
  EXPECT_STREQ("hello", char_buf.data());

  // SQL_C_CHAR with BufferLength = 1 writes only NUL terminator.
  std::fill(guard_buf.begin(), guard_buf.end(), kGuard);
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      SQLGetDataInternal(&handle, 1, SQL_C_CHAR, guard_buf.data(), 1, &ind));
  EXPECT_EQ(5, ind);
  EXPECT_EQ(0U, guard_buf[0]);
  EXPECT_EQ(kGuard, guard_buf[1]);

  // SQL_C_WCHAR with every sub-wchar BufferLength in [0, WireWcharSize() - 1]
  // writes nothing and returns 01004 with full wide byte length.
  for (size_t buf_len = 0; buf_len < wire_sz; ++buf_len) {
    std::fill(guard_buf.begin(), guard_buf.end(), kGuard);
    ind = -1;
    ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
              SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, guard_buf.data(),
                                 static_cast<SQLLEN>(buf_len), &ind))
        << "buf_len=" << buf_len;
    EXPECT_EQ(static_cast<SQLLEN>(5U * wire_sz), ind);
    EXPECT_EQ(std::vector<uint8_t>(16, kGuard), guard_buf);
    ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(SQLStates::k_01004(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }

  // SQL_C_WCHAR with BufferLength == WireWcharSize() writes a single full wide
  // NUL and leaves trailing guard bytes untouched.
  std::fill(guard_buf.begin(), guard_buf.end(), kGuard);
  ind = -1;
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, guard_buf.data(),
                               static_cast<SQLLEN>(wire_sz), &ind));
  EXPECT_EQ(static_cast<SQLLEN>(5U * wire_sz), ind);
  for (size_t i = 0; i < wire_sz; ++i) {
    EXPECT_EQ(0U, guard_buf[i]);
  }
  EXPECT_EQ(kGuard, guard_buf[wire_sz]);

  // Empty string with BufferLength = 0 (CHAR) and sub-wchar (WCHAR) does not
  // write out of bounds.
  std::fill(guard_buf.begin(), guard_buf.end(), kGuard);
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      SQLGetDataInternal(&handle, 2, SQL_C_CHAR, guard_buf.data(), 0, &ind));
  EXPECT_EQ(0, ind);
  EXPECT_EQ(std::vector<uint8_t>(16, kGuard), guard_buf);

  if (wire_sz > 1U) {
    std::fill(guard_buf.begin(), guard_buf.end(), kGuard);
    ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
              SQLGetDataInternal(&handle, 2, SQL_C_WCHAR, guard_buf.data(),
                                 static_cast<SQLLEN>(wire_sz - 1U), &ind));
    EXPECT_EQ(0, ind);
    EXPECT_EQ(std::vector<uint8_t>(16, kGuard), guard_buf);
  }
}

TEST(SQLGetData, PiecewiseCharAndBinaryReportRemainingLengthAndGuardBounds) {
  StatementHandle handle = MakeSingleRowHandle({
      {BQDataType::kString, MakeDSValue("abcdefghij")},
      {BQDataType::kString, MakeDSValue("hello")},
      {BQDataType::kString, MakeDSValue("0123456789")},
  });

  // Piecewise SQL_C_CHAR with pre-filled non-zero buffer.
  constexpr uint8_t kFill = 0xCCU;
  std::vector<uint8_t> buf(8, kFill);
  SQLLEN ind = 0;
  std::string assembled;

  std::vector<SQLLEN> const expected_remaining = {10, 7, 4, 1};
  std::vector<std::string> const expected_chunks = {"abc", "def", "ghi", "j"};
  for (size_t i = 0; i < expected_chunks.size(); ++i) {
    std::fill(buf.begin(), buf.end(), kFill);
    SQLRETURN const rc =
        SQLGetDataInternal(&handle, 1, SQL_C_CHAR, buf.data(), 4, &ind);
    bool const is_last = (i + 1 == expected_chunks.size());
    ASSERT_EQ(is_last ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO, rc);
    EXPECT_EQ(expected_remaining[i], ind);
    EXPECT_STREQ(expected_chunks[i].c_str(),
                 reinterpret_cast<char const*>(buf.data()));
    EXPECT_EQ(kFill, buf[4]);
    if (is_last) {
      EXPECT_TRUE(handle.GetDiagnostics().GetStatusRecords().empty());
    } else {
      ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
      EXPECT_EQ(SQLStates::k_01004(),
                handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    }
    assembled.append(reinterpret_cast<char const*>(buf.data()));
  }
  EXPECT_EQ("abcdefghij", assembled);

  // BufferLength == ds_val.size() (no room for NUL) stages and splits cleanly.
  std::fill(buf.begin(), buf.end(), kFill);
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            SQLGetDataInternal(&handle, 2, SQL_C_CHAR, buf.data(), 5, &ind));
  EXPECT_EQ(5, ind);
  EXPECT_STREQ("hell", reinterpret_cast<char const*>(buf.data()));
  EXPECT_EQ(kFill, buf[5]);

  std::fill(buf.begin(), buf.end(), kFill);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 2, SQL_C_CHAR, buf.data(), 5, &ind));
  EXPECT_EQ(1, ind);
  EXPECT_STREQ("o", reinterpret_cast<char const*>(buf.data()));
  EXPECT_EQ(kFill, buf[5]);

  // Piecewise SQL_C_BINARY writes no NUL terminator and respects guard bytes.
  std::fill(buf.begin(), buf.end(), kFill);
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            SQLGetDataInternal(&handle, 3, SQL_C_BINARY, buf.data(), 0, &ind));
  EXPECT_EQ(10, ind);
  EXPECT_EQ(kFill, buf[0]);

  std::string bin_assembled;
  std::vector<SQLLEN> const expected_bin_rem = {10, 6, 2};
  std::vector<size_t> const expected_bin_copy = {4, 4, 2};
  for (size_t i = 0; i < expected_bin_rem.size(); ++i) {
    std::fill(buf.begin(), buf.end(), kFill);
    SQLRETURN const rc =
        SQLGetDataInternal(&handle, 3, SQL_C_BINARY, buf.data(), 4, &ind);
    bool const is_last = (i + 1 == expected_bin_rem.size());
    ASSERT_EQ(is_last ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO, rc);
    EXPECT_EQ(expected_bin_rem[i], ind);
    EXPECT_EQ(kFill, buf[expected_bin_copy[i]]);
    bin_assembled.append(reinterpret_cast<char const*>(buf.data()),
                         expected_bin_copy[i]);
  }
  EXPECT_EQ("0123456789", bin_assembled);
}

TEST(SQLGetData, PiecewiseWcharUnalignedBufferAndFullWideNulOnFinalChunk) {
  // 6 Unicode code points: "aébcde" (non-ASCII + ASCII).
  std::string const input =
      "a\xC3\xA9"
      "bcde";
  StatementHandle handle =
      MakeSingleRowHandle({{BQDataType::kString, MakeDSValue(input)}});
  size_t const wire_sz = WireWcharSize();

  // Room for 2 wide chars + 1 wide NUL + 1 unaligned trailing byte.
  size_t const unaligned_len = (3U * wire_sz) + 1U;
  constexpr uint8_t kFill = 0xEEU;
  std::vector<uint8_t> buf(unaligned_len + 8U, kFill);
  SQLLEN ind = 0;
  std::string assembled;

  std::vector<size_t> const expected_rem_chars = {6U, 4U, 2U};
  for (size_t i = 0; i < expected_rem_chars.size(); ++i) {
    std::fill(buf.begin(), buf.end(), kFill);
    SQLRETURN const rc =
        SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(),
                           static_cast<SQLLEN>(unaligned_len), &ind);
    bool const is_last = (i + 1 == expected_rem_chars.size());
    ASSERT_EQ(is_last ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO, rc);
    EXPECT_EQ(static_cast<SQLLEN>(expected_rem_chars[i] * wire_sz), ind);

    // Every chunk (especially the final chunk over 0xEE-filled storage) must
    // have a complete WireWcharSize()-byte NUL terminator immediately after
    // the 2 copied wide characters, leaving the unaligned trailing byte and
    // guard bytes untouched.
    size_t const payload_bytes = 2U * wire_sz;
    for (size_t b = 0; b < wire_sz; ++b) {
      EXPECT_EQ(0U, buf[payload_bytes + b])
          << "chunk=" << i << " nul_byte=" << b;
    }
    EXPECT_EQ(kFill, buf[3U * wire_sz]);
    EXPECT_EQ(kFill, buf[unaligned_len]);

    auto decoded = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(decoded.Ok());
    assembled.append(*decoded);
  }
  EXPECT_EQ(input, assembled);
}

#ifndef _WIN32
TEST(SQLGetData, PiecewiseWcharRespectsConfiguredWcharEncodings) {
  struct EncodingGuard {
    ~EncodingGuard() {
      google::cloud::odbc_bq_driver_internal::SetWcharEncodingFromConfig("");
    }
  } guard;

  // 1. UTF-16LE (WireWcharSize() == 2 even when sizeof(SQLWCHAR) == 4):
  // Ensure wide NUL is written at byte offset 6..7 (not index 3 * 4 = 12).
  google::cloud::odbc_bq_driver_internal::SetWcharEncodingFromConfig(
      "UTF-16LE");
  ASSERT_EQ(2U, WireWcharSize());
  {
    StatementHandle handle =
        MakeSingleRowHandle({{BQDataType::kString, MakeDSValue("abcdef")}});
    constexpr uint8_t kFill = 0xEEU;
    std::vector<uint8_t> buf(24, kFill);
    SQLLEN ind = 0;

    // Sub-wchar BufferLength = 1 writes nothing.
    ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
              SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(), 1, &ind));
    EXPECT_EQ(12, ind);
    EXPECT_EQ(std::vector<uint8_t>(24, kFill), buf);

    // BufferLength = 8 (3 UTF-16LE chars + 2-byte NUL).
    ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
              SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(), 8, &ind));
    EXPECT_EQ(12, ind);
    EXPECT_EQ(0U, buf[6]);
    EXPECT_EQ(0U, buf[7]);
    for (size_t i = 8; i < buf.size(); ++i) {
      EXPECT_EQ(kFill, buf[i]) << "OOB write at byte " << i;
    }
    auto part1 = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(part1.Ok());
    EXPECT_EQ("abc", *part1);

    std::fill(buf.begin(), buf.end(), kFill);
    ASSERT_EQ(SQL_SUCCESS,
              SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(), 8, &ind));
    EXPECT_EQ(6, ind);
    EXPECT_EQ(0U, buf[6]);
    EXPECT_EQ(0U, buf[7]);
    EXPECT_EQ(kFill, buf[8]);
    auto part2 = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(part2.Ok());
    EXPECT_EQ("def", *part2);
  }

  // 2. UTF-8 (WireWcharSize() == 1) with non-ASCII input.
  google::cloud::odbc_bq_driver_internal::SetWcharEncodingFromConfig("UTF-8");
  ASSERT_EQ(1U, WireWcharSize());
  {
    std::string const input = "a\xC3\xA9z";  // 4 UTF-8 bytes
    StatementHandle handle =
        MakeSingleRowHandle({{BQDataType::kString, MakeDSValue(input)}});
    constexpr uint8_t kFill = 0xEEU;
    std::vector<uint8_t> buf(8, kFill);
    SQLLEN ind = 0;

    ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
              SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(), 3, &ind));
    EXPECT_EQ(4, ind);
    EXPECT_EQ(0U, buf[2]);
    EXPECT_EQ(kFill, buf[3]);
    std::string assembled(reinterpret_cast<char const*>(buf.data()));

    std::fill(buf.begin(), buf.end(), kFill);
    ASSERT_EQ(SQL_SUCCESS,
              SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(), 3, &ind));
    EXPECT_EQ(2, ind);
    EXPECT_EQ(0U, buf[2]);
    EXPECT_EQ(kFill, buf[3]);
    assembled.append(reinterpret_cast<char const*>(buf.data()));
    EXPECT_EQ(input, assembled);
  }
}
#endif

TEST(SQLGetData, StructColumnFullAndPiecewiseCharAndWchar) {
  std::string const raw_struct = R"({"f":[{"v":"x"}]})";
  std::string const expected_wrapped = R"({"v":{"f":[{"v":"x"}]}})";
  std::string const float_struct = R"({"a":1e9,"b":1e9})";
  std::string const expected_float_wrapped =
      R"({"v":{"a":1000000000.0,"b":1000000000.0}})";
  StatementHandle handle = MakeSingleRowHandle({
      {BQDataType::kStruct, MakeDSValue(raw_struct)},
      {BQDataType::kStruct, MakeDSValue(float_struct)},
  });
  size_t const wire_sz = WireWcharSize();

  // Full read as SQL_C_CHAR (even when buffer >= raw_struct.size(), wrapped
  // JSON +6 bytes must not be truncated).
  std::vector<char> char_buf(64, '\x5A');
  SQLLEN ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_CHAR, char_buf.data(),
                               static_cast<SQLLEN>(char_buf.size()), &ind));
  EXPECT_EQ(static_cast<SQLLEN>(expected_wrapped.size()), ind);
  EXPECT_STREQ(expected_wrapped.c_str(), char_buf.data());

  // Full read as SQL_C_WCHAR.
  std::vector<uint8_t> wbuf((expected_wrapped.size() + 4U) * wire_sz, 0x5AU);
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, wbuf.data(),
                               static_cast<SQLLEN>(wbuf.size()), &ind));
  EXPECT_EQ(static_cast<SQLLEN>(expected_wrapped.size() * wire_sz), ind);
  for (size_t b = 0; b < wire_sz; ++b) {
    EXPECT_EQ(0U, wbuf[(expected_wrapped.size() * wire_sz) + b]);
  }
  auto decoded_full = BqConvertSQLWCHARToString(
      reinterpret_cast<SQLWCHAR const*>(wbuf.data()), SQL_NTS);
  ASSERT_TRUE(decoded_full.Ok());
  EXPECT_EQ(expected_wrapped, *decoded_full);

  // Piecewise read of STRUCT as SQL_C_WCHAR.
  size_t const chunk_buf_bytes = 6U * wire_sz;  // 5 chars + 1 wide NUL
  std::vector<uint8_t> chunk_buf(chunk_buf_bytes + 4U, 0x5AU);
  std::string assembled;
  for (int iter = 0; iter < 16; ++iter) {
    std::fill(chunk_buf.begin(), chunk_buf.end(), 0x5AU);
    SQLRETURN const rc =
        SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, chunk_buf.data(),
                           static_cast<SQLLEN>(chunk_buf_bytes), &ind);
    ASSERT_TRUE(rc == SQL_SUCCESS || rc == SQL_SUCCESS_WITH_INFO);
    auto part = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(chunk_buf.data()), SQL_NTS);
    ASSERT_TRUE(part.Ok());
    assembled.append(*part);
    if (rc == SQL_SUCCESS) {
      break;
    }
  }
  EXPECT_EQ(expected_wrapped, assembled);

  // STRUCT whose JSON re-serialization expands beyond +6 bytes succeeds in full
  // for both SQL_C_CHAR and SQL_C_WCHAR.
  std::fill(char_buf.begin(), char_buf.end(), '\x5A');
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 2, SQL_C_CHAR, char_buf.data(),
                               static_cast<SQLLEN>(char_buf.size()), &ind));
  EXPECT_EQ(static_cast<SQLLEN>(expected_float_wrapped.size()), ind);
  EXPECT_STREQ(expected_float_wrapped.c_str(), char_buf.data());

  std::vector<uint8_t> float_wbuf(
      (expected_float_wrapped.size() + 4U) * wire_sz, 0x5AU);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 2, SQL_C_WCHAR, float_wbuf.data(),
                               static_cast<SQLLEN>(float_wbuf.size()), &ind));
  EXPECT_EQ(static_cast<SQLLEN>(expected_float_wrapped.size() * wire_sz), ind);
  auto decoded_float = BqConvertSQLWCHARToString(
      reinterpret_cast<SQLWCHAR const*>(float_wbuf.data()), SQL_NTS);
  ASSERT_TRUE(decoded_float.Ok());
  EXPECT_EQ(expected_float_wrapped, *decoded_float);
}

#ifndef _WIN32
TEST(SQLGetData, FailedStagedConversionReturnsErrorWithoutStaleData) {
  std::string const prior_secret =
      "PRIOR_COLUMN_CONTENT_SHOULD_NEVER_LEAK_0123456789";
  DSValue const invalid_utf8_bytes = {'\xFF', '\xFE', '\xFD',
                                      '\xFC', '\xFB', '\xFA'};
  StatementHandle handle = MakeSingleRowHandle({
      {BQDataType::kString, MakeDSValue(prior_secret)},
      {BQDataType::kBytes, invalid_utf8_bytes},
      {BQDataType::kString, invalid_utf8_bytes},
  });
  size_t const wire_sz = WireWcharSize();

  // Populate ResultSet::translated_data with a partial SQL_C_WCHAR fetch of
  // column 1.
  std::vector<uint8_t> wbuf(4U * wire_sz, 0xABU);
  SQLLEN ind = 0;
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, wbuf.data(),
                               static_cast<SQLLEN>(wbuf.size()), &ind));
  ASSERT_FALSE(handle.GetResultSet().translated_data.data.empty());

  // Column 2 (invalid-UTF-8 BYTES) fails conversion; must return SQL_ERROR,
  // clear staged buffer, and leave caller buffer untouched.
  std::fill(wbuf.begin(), wbuf.end(), 0xABU);
  ASSERT_EQ(SQL_ERROR,
            SQLGetDataInternal(&handle, 2, SQL_C_WCHAR, wbuf.data(),
                               static_cast<SQLLEN>(2U * wire_sz), &ind));
  EXPECT_EQ(std::vector<uint8_t>(4U * wire_sz, 0xABU), wbuf);
  EXPECT_TRUE(handle.GetResultSet().translated_data.data.empty());
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Repeat with column 3 (invalid-UTF-8 STRING) after re-populating staged
  // buffer from column 1.
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, wbuf.data(),
                               static_cast<SQLLEN>(wbuf.size()), &ind));
  std::fill(wbuf.begin(), wbuf.end(), 0xABU);
  ASSERT_EQ(SQL_ERROR,
            SQLGetDataInternal(&handle, 3, SQL_C_WCHAR, wbuf.data(),
                               static_cast<SQLLEN>(2U * wire_sz), &ind));
  EXPECT_EQ(std::vector<uint8_t>(4U * wire_sz, 0xABU), wbuf);
  EXPECT_TRUE(handle.GetResultSet().translated_data.data.empty());
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Also verify across rows when advancing with SQLFetchInternal.
  StatementHandle multi_row =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  ResultSet multi_rs;
  multi_rs.row_schema.push_back({0, BQDataType::kString, false});
  multi_rs.rows.push_back({MakeDSValue(prior_secret)});
  multi_rs.rows.push_back({invalid_utf8_bytes});
  multi_rs.cursor = 0;
  multi_row.SetResultSet(multi_rs);

  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            SQLGetDataInternal(&multi_row, 1, SQL_C_WCHAR, wbuf.data(),
                               static_cast<SQLLEN>(wbuf.size()), &ind));
  ASSERT_EQ(SQL_SUCCESS, SQLFetchInternal(&multi_row));
  std::fill(wbuf.begin(), wbuf.end(), 0xABU);
  ASSERT_EQ(SQL_ERROR,
            SQLGetDataInternal(&multi_row, 1, SQL_C_WCHAR, wbuf.data(),
                               static_cast<SQLLEN>(2U * wire_sz), &ind));
  EXPECT_EQ(std::vector<uint8_t>(4U * wire_sz, 0xABU), wbuf);
  EXPECT_TRUE(multi_row.GetResultSet().translated_data.data.empty());
}
#endif

TEST(SQLGetData, NullValuesWithSmallBuffersAndTypeChangeBetweenCalls) {
  StatementHandle handle = MakeSingleRowHandle({
      {BQDataType::kString, kNullValue},
      {BQDataType::kString, MakeDSValue("abcdefgh")},
  });
  constexpr uint8_t kGuard = 0x55U;
  std::vector<uint8_t> buf(16, kGuard);
  SQLLEN ind = 0;

  // NULL values with zero/small buffers across variable and fixed C types.
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_CHAR, buf.data(), 0, &ind));
  EXPECT_EQ(SQL_NULL_DATA, ind);
  EXPECT_EQ(std::vector<uint8_t>(16, kGuard), buf);

  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(), 0, &ind));
  EXPECT_EQ(SQL_NULL_DATA, ind);
  EXPECT_EQ(std::vector<uint8_t>(16, kGuard), buf);

  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_WCHAR, buf.data(), 1, &ind));
  EXPECT_EQ(SQL_NULL_DATA, ind);
  EXPECT_EQ(std::vector<uint8_t>(16, kGuard), buf);

  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_BINARY, buf.data(), 0, &ind));
  EXPECT_EQ(SQL_NULL_DATA, ind);
  EXPECT_EQ(std::vector<uint8_t>(16, kGuard), buf);

  int64_t out_i64 = 777;
  ind = 0;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDataInternal(&handle, 1, SQL_C_SBIGINT, &out_i64, 0, &ind));
  EXPECT_EQ(SQL_NULL_DATA, ind);
  EXPECT_EQ(777, out_i64);

  // NULL value without indicator pointer returns 22002.
  ASSERT_EQ(SQL_ERROR,
            SQLGetDataInternal(&handle, 1, SQL_C_CHAR, buf.data(), 0, nullptr));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_22002(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Changing target C type between multipart calls on the same column fails
  // with HY000.
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            SQLGetDataInternal(&handle, 2, SQL_C_CHAR, buf.data(), 4, &ind));
  EXPECT_STREQ("abc", reinterpret_cast<char const*>(buf.data()));

  ASSERT_EQ(SQL_ERROR,
            SQLGetDataInternal(&handle, 2, SQL_C_WCHAR, buf.data(), 8, &ind));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Changing types between multipart SQLGetData() calls "
                        "is not supported"));

  ASSERT_EQ(SQL_ERROR,
            SQLGetDataInternal(&handle, 2, SQL_C_SBIGINT, &out_i64, 0, &ind));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}
}  // namespace google::cloud::odbc_bq_driver
