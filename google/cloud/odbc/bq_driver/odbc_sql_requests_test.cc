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

#include "google/cloud/odbc/bq_driver/odbc_sql_requests.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_desc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_execute_utils.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_type_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/internal/diagnostic_records.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <future>
#include <stdexcept>
#include <string>
#include <vector>

namespace google::cloud::odbc_bq_driver {

using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorRecord;
using google::cloud::odbc_bq_driver_internal::DescriptorType;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::StmtStates;
using google::cloud::odbc_bq_driver_internal::ToSqlPointer;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_testing_bq_driver_utils::CreateConnectionHandle;
using google::cloud::odbc_testing_bq_driver_utils::
    CreateDescRecordWithRandomValues;
using google::cloud::odbc_testing_bq_driver_utils::CreateStatementHandle;
using google::cloud::odbc_testing_bq_driver_utils::CreateStmtHandleWithState;
using ::testing::HasSubstr;

TEST(SQLBindParameterInternal, FailInvalidhandle) {
  DescriptorHandle desc_handle;
  SQLUSMALLINT param_number = 1;
  SQLSMALLINT in_out_type = SQL_PARAM_INPUT;
  SQLSMALLINT value_type = SQL_C_CHAR;
  SQLSMALLINT param_type = SQL_CHAR;
  SQLULEN col_size = 10;
  SQLSMALLINT decimal_digits = 20;
  SQLINTEGER param_val = 30;
  SQLLEN buff_len = 40;
  SQLLEN str_len = 50;

  SQLRETURN status = SQLBindParameterInternal(
      &desc_handle, param_number, in_out_type, value_type, param_type, col_size,
      decimal_digits, &param_val, buff_len, &str_len);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLBindParameterInternal, FailParameternumberiszero) {
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLUSMALLINT param_number = 0;
  SQLSMALLINT in_out_type = SQL_PARAM_INPUT;
  SQLSMALLINT value_type = SQL_C_CHAR;
  SQLSMALLINT param_type = SQL_CHAR;
  SQLULEN col_size = 10;
  SQLSMALLINT decimal_digits = 20;
  SQLINTEGER param_val = 30;
  SQLLEN buff_len = 40;
  SQLLEN str_len = 50;

  SQLRETURN status = SQLBindParameterInternal(
      &stmt_handle, param_number, in_out_type, value_type, param_type, col_size,
      decimal_digits, &param_val, buff_len, &str_len);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_FALSE(stmt_handle.GetStmtState() == StmtStates::kNeedsParams);
}

TEST(SQLBindParameterInternal, FailBufferlengthiznegative) {
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLUSMALLINT param_number = 1;
  SQLSMALLINT in_out_type = SQL_PARAM_INPUT;
  SQLSMALLINT value_type = SQL_C_CHAR;
  SQLSMALLINT param_type = SQL_CHAR;
  SQLULEN col_size = 10;
  SQLSMALLINT decimal_digits = 20;
  SQLINTEGER param_val = 30;
  SQLLEN buff_len = -40;
  SQLLEN str_len = 50;

  SQLRETURN status = SQLBindParameterInternal(
      &stmt_handle, param_number, in_out_type, value_type, param_type, col_size,
      decimal_digits, &param_val, buff_len, &str_len);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_FALSE(stmt_handle.GetStmtState() == StmtStates::kNeedsParams);
}

TEST(SQLBindParameterInternal, DataAtExecutionParameters) {
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLUSMALLINT param_number = 1;
  SQLSMALLINT in_out_type = SQL_PARAM_INPUT;
  SQLSMALLINT value_type = SQL_C_CHAR;
  SQLSMALLINT param_type = SQL_CHAR;
  SQLULEN col_size = 10;
  SQLSMALLINT decimal_digits = 0;
  SQLLEN buff_len = col_size;
  SQLLEN str_len = SQL_LEN_DATA_AT_EXEC(buff_len);

  intptr_t const k_data_at_exec = SQL_DATA_AT_EXEC;
  auto* data_ptr = ToSqlPointer(k_data_at_exec);

  SQLBindParameterInternal(&stmt_handle, param_number, in_out_type, value_type,
                           param_type, col_size, decimal_digits, data_ptr,
                           buff_len, &str_len);

  EXPECT_TRUE(stmt_handle.GetStmtState() == StmtStates::kNeedsParams);
}

TEST(SQLBindParameterInternal,
     FailToSetInvalidTypeSqlDescCountIsnotupdatedApd) {
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLUSMALLINT param_number = 1;
  SQLSMALLINT in_out_type = SQL_PARAM_INPUT;
  SQLSMALLINT value_type = 11111;
  SQLSMALLINT param_type = SQL_CHAR;
  SQLULEN col_size = 10;
  SQLSMALLINT decimal_digits = 20;
  SQLINTEGER param_val = 30;
  SQLLEN buff_len = 40;
  SQLLEN str_len = 50;

  SQLRETURN status = SQLBindParameterInternal(
      &stmt_handle, param_number, in_out_type, value_type, param_type, col_size,
      decimal_digits, &param_val, buff_len, &str_len);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY021(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(0, stmt_handle.GetDescriptorHandle(DescriptorType::kAPD)
                   .GetHeaderRecord()
                   .count);
  EXPECT_FALSE(stmt_handle.GetStmtState() == StmtStates::kNeedsParams);
}

TEST(SQLBindParameterInternal,
     FailToSetInvalidTypeSqlDescCountIsnotupdatedIpd) {
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLUSMALLINT param_number = 1;
  SQLSMALLINT in_out_type = SQL_PARAM_INPUT;
  SQLSMALLINT value_type = SQL_C_CHAR;
  SQLSMALLINT param_type = 11111;
  SQLULEN col_size = 10;
  SQLSMALLINT decimal_digits = 20;
  SQLINTEGER param_val = 30;
  SQLLEN buff_len = 40;
  SQLLEN str_len = 50;

  SQLRETURN status = SQLBindParameterInternal(
      &stmt_handle, param_number, in_out_type, value_type, param_type, col_size,
      decimal_digits, &param_val, buff_len, &str_len);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY021(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(0, stmt_handle.GetDescriptorHandle(DescriptorType::kIPD)
                   .GetHeaderRecord()
                   .count);
  EXPECT_FALSE(stmt_handle.GetStmtState() == StmtStates::kNeedsParams);
}

void AssertDescribeParamResults(SQLRETURN status,
                                DescriptorRecord const& record,
                                SQLSMALLINT data_type, SQLULEN param_size,
                                SQLSMALLINT decimal_digits,
                                SQLSMALLINT nullable) {
  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(record.concise_type, data_type);
  switch (data_type) {
    case SQL_NUMERIC:
    case SQL_DECIMAL:
    case SQL_INTEGER:
    case SQL_SMALLINT:
    case SQL_TINYINT:
    case SQL_BIGINT:
      EXPECT_EQ(record.precision, param_size);
      break;
    default:
      EXPECT_EQ(record.length, param_size);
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
}

TEST(SQLDescribeParam, FailInvalidhandle) {
  SQLSMALLINT data_type = 0;
  SQLULEN param_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;

  SQLRETURN status = SQLDescribeParamInternal(
      nullptr, 1, &data_type, &param_size, &decimal_digits, &nullable);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLDescribeParam, FailParameternumberiszero) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  SQLSMALLINT data_type = 0;
  SQLULEN param_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;

  SQLRETURN status = SQLDescribeParamInternal(
      &stmt_handle, 0, &data_type, &param_size, &decimal_digits, &nullable);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDescribeParam, FailInvalidparameternumber) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  SQLSMALLINT data_type = 0;
  SQLULEN param_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;

  SQLRETURN status = SQLDescribeParamInternal(
      &stmt_handle, 10, &data_type, &param_size, &decimal_digits, &nullable);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDescribeParam, FailStatementisnotprepared) {
  StatementHandle stmt_handle = CreateStatementHandle();
  DescriptorRecord record;
  DescriptorHandle& ipd = stmt_handle.GetDescriptorHandle(DescriptorType::kIPD);
  SQLUSMALLINT param_number = 1;
  ipd.BindNewDescriptorRecord(param_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN param_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLRETURN status =
      SQLDescribeParamInternal(&stmt_handle, param_number, &data_type,
                               &param_size, &decimal_digits, &nullable);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY010(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDescribeParam, DescribeSqlNumeric) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_NUMERIC);
  DescriptorHandle& ipd = stmt_handle.GetDescriptorHandle(DescriptorType::kIPD);
  SQLUSMALLINT param_number = 1;
  ipd.BindNewDescriptorRecord(param_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN param_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLRETURN status =
      SQLDescribeParamInternal(&stmt_handle, param_number, &data_type,
                               &param_size, &decimal_digits, &nullable);

  AssertDescribeParamResults(status, record, data_type, param_size,
                             decimal_digits, nullable);
}

TEST(SQLDescribeParam, DescribeSqlChar) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_CHAR);
  DescriptorHandle& ipd = stmt_handle.GetDescriptorHandle(DescriptorType::kIPD);
  SQLUSMALLINT param_number = 1;
  ipd.BindNewDescriptorRecord(param_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN param_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLRETURN status =
      SQLDescribeParamInternal(&stmt_handle, param_number, &data_type,
                               &param_size, &decimal_digits, &nullable);

  AssertDescribeParamResults(status, record, data_type, param_size,
                             decimal_digits, nullable);
}

TEST(SQLDescribeParam, DescribeSqlDate) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  DescriptorRecord record = CreateDescRecordWithRandomValues(SQL_TYPE_DATE);
  DescriptorHandle& ipd = stmt_handle.GetDescriptorHandle(DescriptorType::kIPD);
  SQLUSMALLINT param_number = 1;
  ipd.BindNewDescriptorRecord(param_number, record);

  SQLSMALLINT data_type = 0;
  SQLULEN param_size = 0;
  SQLSMALLINT decimal_digits = 0;
  SQLSMALLINT nullable = 0;
  SQLRETURN status =
      SQLDescribeParamInternal(&stmt_handle, param_number, &data_type,
                               &param_size, &decimal_digits, &nullable);

  AssertDescribeParamResults(status, record, data_type, param_size,
                             decimal_digits, nullable);
}

TEST(SQLNumParamsInternal, FailsInvalidhandle) {
  SQLSMALLINT num_param = 0;

  SQLRETURN status = SQLNumParamsInternal(nullptr, &num_param);

  ASSERT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLNumParamsInternal, FailStatementisnotprepared) {
  StatementHandle handle = CreateStatementHandle();
  SQLSMALLINT num_param = 0;

  SQLRETURN status = SQLNumParamsInternal(&handle, &num_param);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY010(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLNumParamsInternal, ReturnsParamCount) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  ::google::cloud::bigquery_v2_minimal_internal::QueryParameter
      query_parameter = {"min_age", {"INTEGER"}, {"30"}};
  handle.SetQueryParameters({query_parameter});
  SQLSMALLINT num_param = 0;

  SQLRETURN status = SQLNumParamsInternal(&handle, &num_param);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(1, num_param);
}

TEST(SQLPrepareInternal, FailInvalidhandle) {
  StatementHandle* stmt_handle = nullptr;
  std::string query_str = "Select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));

  SQLINTEGER len = query_str.length();

  SQLRETURN status = SQLPrepareInternal(stmt_handle, query, len);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLPrepareInternal, InvalidQueryLength) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementNotPrepared);
  std::string query_str = "select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));

  SQLINTEGER len = 0;

  SQLRETURN status = SQLPrepareInternal(&handle, query, len);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Invalid query length"));
}

TEST(SQLPrepareInternal, NullQueryText) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementNotPrepared);

  SQLRETURN status = SQLPrepareInternal(&handle, nullptr, SQL_NTS);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Query text is null or empty"));
}

TEST(SQLPrepareInternal, EmptyQueryText) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementNotPrepared);
  std::string query_str;
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));

  SQLRETURN status = SQLPrepareInternal(&handle, query, SQL_NTS);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Query text is null or empty"));
}

TEST(SQLPrepareInternal, DisableCancellationPreviouslycompletedoperation) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  handle.EnableCancellation();
  std::string query_str = "Select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));

  SQLINTEGER len = query_str.length();

  SQLRETURN status = SQLPrepareInternal(&handle, query, len);

  ASSERT_EQ(SQL_SUCCESS, status);
  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
}

TEST(SQLPrepareInternal, PreviouslyOngoingAsyncOperationCanceled) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
  handle.EnableCancellation();
  std::string query_str = "Select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));

  SQLINTEGER len = query_str.length();

  SQLRETURN status = SQLPrepareInternal(&handle, query, len);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY008(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Operation canceled"));
}

TEST(SQLPrepareInternal, PreviouslyOngoingAsyncOperationNotcanceled) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  handle.DisableCancellation();
  std::string query_str = "Select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));

  SQLINTEGER len = query_str.length();

  SQLRETURN status = SQLPrepareInternal(&handle, query, len);

  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("cannot prepare query asynchronously"));
}

TEST(SQLExecuteInternal, PreviouslyOngoingAsyncOperationCanceled) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementAsyncExecute);
  handle.EnableCancellation();

  SQLRETURN status = SQLExecuteInternal(&handle);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);

  EXPECT_EQ(SQLStates::k_HY008(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Operation canceled"));
}

TEST(SQLExecuteInternal, PreviouslyOngoingAsyncOperationNotcanceled) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementAsyncExecute);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  handle.DisableCancellation();

  SQLRETURN status = SQLExecuteInternal(&handle);

  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);

  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("cannot execute query asynchronously"));
}

TEST(SQLExecuteInternal, FailNullhandle) {
  SQLRETURN status = SQLExecuteInternal(nullptr);
  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLExecuteInternal, FailInvalidhandle) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  SQLRETURN status = SQLExecuteInternal(&conn_handle);
  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLExecuteInternal, FailUnpreparedhandle) {
  StatementHandle stmt_handle = CreateStatementHandle();

  SQLRETURN status = SQLExecuteInternal(&stmt_handle);
  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_HY010(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Function sequence error - statement is not prepared",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLExecuteInternal, FailExecutioninprogress) {
  StatementHandle stmt_handle = CreateStatementHandle();
  stmt_handle.SetStmtState(StmtStates::kStatementStillExecuting);

  SQLRETURN status = SQLExecuteInternal(&stmt_handle);
  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_HY010(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Function sequence error - statement is still executing",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLExecuteInternal, CancellationOfOngoingExecuteOperation) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
  handle.EnableCancellation();

  SQLRETURN status = SQLExecuteInternal(&handle);

  ASSERT_EQ(SQL_SUCCESS, status);
  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);
}

TEST(SQLExecDirectInternal, FailInvalidhandle) {
  StatementHandle* stmt_handle = nullptr;
  std::string query_str = "Select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));
  SQLINTEGER len = query_str.length();

  SQLRETURN status = SQLExecDirectInternal(stmt_handle, query, len);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLExecDirectInternal, InvalidQueryLength) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementNotPrepared);
  std::string query_str = "select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));
  SQLINTEGER len = 0;

  SQLRETURN status = SQLExecDirectInternal(&handle, query, len);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Invalid query length"));
}

TEST(SQLExecDirectInternal, NullQueryText) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementNotPrepared);

  SQLRETURN status = SQLExecDirectInternal(&handle, nullptr, SQL_NTS);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Query text is null or empty"));
}

TEST(SQLExecDirectInternal, EmptyQueryText) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementNotPrepared);
  std::string query_str;
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));
  SQLRETURN status = SQLExecDirectInternal(&handle, query, SQL_NTS);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Query text is null or empty"));
}

TEST(SQLExecDirectInternal, CancellationBetweenExecutions) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  handle.EnableCancellation();
  std::string query_str = "Select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));
  SQLINTEGER len = query_str.length();

  SQLRETURN status = SQLExecDirectInternal(&handle, query, len);
  ASSERT_EQ(SQL_ERROR, status);
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithRs);
}

TEST(SQLExecDirectInternal, PreviouslyOngoingAsyncOperationCanceled) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
  std::future<StatusRecord> fut_query =
      std::async(std::launch::async, []() { return StatusRecord::Ok(); });
  handle.SetFutureExecDirectQuery(std::move(fut_query));

  handle.EnableCancellation();
  std::string query_str = "Select 1";
  auto* query =
      const_cast<SQLCHAR*>(reinterpret_cast<const SQLCHAR*>(query_str.c_str()));
  SQLINTEGER len = query_str.length();

  SQLRETURN status = SQLExecDirectInternal(&handle, query, len);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY008(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Operation canceled"));
}

TEST(SQLSetCursorNameInternal, FailNullhandle) {
  SQLRETURN status = SQLSetCursorNameInternal(nullptr, nullptr, 0);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLSetCursorNameInternal, FailInvalidnameSqlcur) {
  StatementHandle stmt_handle = CreateStatementHandle();
  std::string cursor_name = "SQLCUR_1";

  SQLRETURN status = SQLSetCursorNameInternal(
      &stmt_handle, ToSqlChar(cursor_name.c_str()), SQL_NTS);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_34000(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Invalid cursor name",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLSetCursorNameInternal, FailInvalidnameSqlCur) {
  StatementHandle stmt_handle = CreateStatementHandle();
  std::string cursor_name = "SQL_CUR_1";

  SQLRETURN status = SQLSetCursorNameInternal(
      &stmt_handle, ToSqlChar(cursor_name.c_str()), SQL_NTS);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_34000(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Invalid cursor name",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLSetCursorNameInternal, FailInvalidlength) {
  StatementHandle stmt_handle = CreateStatementHandle();
  std::string cursor_name = "name_1";

  SQLRETURN status = SQLSetCursorNameInternal(
      &stmt_handle, ToSqlChar(cursor_name.c_str()), -2);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Invalid string length",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLSetCursorNameInternal, FailInvalidstate) {
  StatementHandle stmt_handle = CreateStatementHandle();
  stmt_handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  std::string cursor_name = "name_1";

  SQLRETURN status = SQLSetCursorNameInternal(
      &stmt_handle, ToSqlChar(cursor_name.c_str()), SQL_NTS);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_24000(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Invalid cursor state",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLSetCursorNameInternal, SetCursorName) {
  StatementHandle stmt_handle = CreateStatementHandle();
  std::string cursor_name = "name_1";

  SQLRETURN status = SQLSetCursorNameInternal(
      &stmt_handle, ToSqlChar(cursor_name.c_str()), SQL_NTS);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(cursor_name, stmt_handle.GetCursorName());
}

TEST(SQLSetCursorNameInternal, HonorsExplicitLengthAndValidatesBeforeReading) {
  StatementHandle stmt_handle = CreateStatementHandle();

  // Non-NUL-terminated buffer with explicit length slices cleanly and does not
  // read trailing bytes.
  std::vector<SQLCHAR> slice = {'m', 'y', '_', 'c', 'u', 'r',
                                'S', 'E', 'C', 'R', 'E', 'T'};
  ASSERT_EQ(SQL_SUCCESS,
            SQLSetCursorNameInternal(&stmt_handle, slice.data(), 6));
  EXPECT_EQ("my_cur", stmt_handle.GetCursorName());

  SQLCHAR out_buf[32] = {0};
  SQLSMALLINT out_len = 0;
  ASSERT_EQ(SQL_SUCCESS, SQLGetCursorNameInternal(&stmt_handle, out_buf,
                                                  sizeof(out_buf), &out_len));
  EXPECT_STREQ("my_cur", reinterpret_cast<char const*>(out_buf));
  EXPECT_EQ(6, out_len);

  // Embedded NUL stops within name_len.
  SQLCHAR const embedded[] = {'c', 'u', 'r', '\0', 'x', 'y'};
  ASSERT_EQ(SQL_SUCCESS, SQLSetCursorNameInternal(&stmt_handle, embedded, 6));
  EXPECT_EQ("cur", stmt_handle.GetCursorName());

  // Negative length is rejected with HY090 even when buffer begins with
  // "SQLCUR" (length validation must run before reading the buffer).
  std::vector<SQLCHAR> reserved_prefix = {'S', 'Q', 'L', 'C', 'U', 'R'};
  EXPECT_EQ(SQL_ERROR,
            SQLSetCursorNameInternal(&stmt_handle, reserved_prefix.data(), -2));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetCursorNameInternal, FailNullhandle) {
  SQLRETURN status = SQLGetCursorNameInternal(nullptr, nullptr, 0, nullptr);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLGSetCursorNameInternal, GetCursorName) {
  StatementHandle stmt_handle = CreateStatementHandle();
  std::string cursor_name = "name_1";
  stmt_handle.SetCursorName(cursor_name);

  SQLCHAR buf[20];
  SQLRETURN status = SQLGetCursorNameInternal(&stmt_handle, buf, 20, nullptr);

  std::string actual = reinterpret_cast<char*>(buf);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(cursor_name, actual);
}

TEST(SQLGSetCursorNameInternal, GetCursorNameTruncated) {
  StatementHandle stmt_handle = CreateStatementHandle();
  std::string cursor_name = "name_1";
  stmt_handle.SetCursorName(cursor_name);

  SQLCHAR buf[20];
  SQLRETURN status = SQLGetCursorNameInternal(&stmt_handle, buf, 5, nullptr);

  std::string actual = reinterpret_cast<char*>(buf);
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO, status);
  EXPECT_EQ("name", actual);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_01004(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("String data, right truncated",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLGetCursorNameW, NullZeroNegativeEmptyAndTruncation) {
  using google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString;
  using google::cloud::odbc_bq_driver_internal::WireWcharSize;

  StatementHandle stmt_handle = CreateStatementHandle();
  std::string cursor_name = "my_cursor";
  stmt_handle.SetCursorName(cursor_name);
  size_t const wire_sz = WireWcharSize();

  // NULL buffer length probes (both 0 and > 0 BufferLength) succeed without
  // dereferencing nullptr.
  SQLSMALLINT name_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetCursorNameW(&stmt_handle, nullptr, 0, &name_len));
  EXPECT_EQ(SQLSMALLINT{9}, name_len);
  EXPECT_TRUE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());

  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetCursorNameW(&stmt_handle, nullptr, 32, &name_len));
  EXPECT_EQ(SQLSMALLINT{9}, name_len);

  // Non-null buffer with BufferLength == 0 returns 01004 without touching
  // memory.
  std::vector<uint32_t> storage(16);
  auto* bytes = reinterpret_cast<uint8_t*>(storage.data());
  auto* wbuf = reinterpret_cast<SQLWCHAR*>(storage.data());
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetCursorNameW(&stmt_handle, wbuf, 0, &name_len));
  EXPECT_EQ(SQLSMALLINT{9}, name_len);
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_01004(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_TRUE(std::all_of(bytes, bytes + (storage.size() * sizeof(uint32_t)),
                          [](uint8_t b) { return b == 0xAA; }));

  // Negative BufferLength returns HY090 without touching memory (for both
  // non-null and null buffers).
  name_len = 77;
  EXPECT_EQ(SQL_ERROR, ::SQLGetCursorNameW(&stmt_handle, wbuf, -1, &name_len));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(0xAA, bytes[0]);

  EXPECT_EQ(SQL_ERROR,
            ::SQLGetCursorNameW(&stmt_handle, nullptr, -1, &name_len));
  ASSERT_FALSE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // 1-character buffer writes only a wire NUL and returns 01004 for non-empty.
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetCursorNameW(&stmt_handle, wbuf, 1, &name_len));
  EXPECT_EQ(SQLSMALLINT{9}, name_len);
  for (size_t i = 0; i < wire_sz; ++i) {
    EXPECT_EQ(0, bytes[i]);
  }
  EXPECT_EQ(0xAA, bytes[wire_sz]);

  // Truncation (5 characters) writes 4 chars + wire NUL and reports full
  // length.
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetCursorNameW(&stmt_handle, wbuf, 5, &name_len));
  EXPECT_EQ(SQLSMALLINT{9}, name_len);
  auto decoded = BqConvertSQLWCHARToString(wbuf, SQL_NTS);
  ASSERT_TRUE(decoded.Ok());
  EXPECT_EQ("my_c", *decoded);
  EXPECT_EQ(0xAA, bytes[5 * wire_sz]);

  // Exact fit (10 characters) succeeds and clears prior diagnostics.
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetCursorNameW(&stmt_handle, wbuf, 10, &name_len));
  EXPECT_EQ(SQLSMALLINT{9}, name_len);
  decoded = BqConvertSQLWCHARToString(wbuf, SQL_NTS);
  ASSERT_TRUE(decoded.Ok());
  EXPECT_EQ("my_cursor", *decoded);
  EXPECT_EQ(0xAA, bytes[10 * wire_sz]);
  EXPECT_TRUE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());

  // Multi-byte UTF-8 cursor name reports wide character count accurately.
  std::string mb_name = "tea\xC3\xA9";
  stmt_handle.SetCursorName(mb_name);
  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  SQLSMALLINT const expected_mb_chars = (wire_sz == 1) ? 5 : 4;
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS, ::SQLGetCursorNameW(&stmt_handle, wbuf, 16, nullptr));
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetCursorNameW(&stmt_handle, nullptr, 0, &name_len));
  EXPECT_EQ(expected_mb_chars, name_len);

  // Empty cursor name: nullptr probe and 1-char buffer succeed with length 0;
  // non-null 0-char buffer cannot hold NUL and returns 01004 untouched.
  std::string empty_name;
  stmt_handle.SetCursorName(empty_name);
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetCursorNameW(&stmt_handle, nullptr, 0, &name_len));
  EXPECT_EQ(SQLSMALLINT{0}, name_len);

  std::memset(bytes, 0xAA, storage.size() * sizeof(uint32_t));
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetCursorNameW(&stmt_handle, wbuf, 0, &name_len));
  EXPECT_EQ(SQLSMALLINT{0}, name_len);
  EXPECT_EQ(0xAA, bytes[0]);

  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS, ::SQLGetCursorNameW(&stmt_handle, wbuf, 1, &name_len));
  EXPECT_EQ(SQLSMALLINT{0}, name_len);
  for (size_t i = 0; i < wire_sz; ++i) {
    EXPECT_EQ(0, bytes[i]);
  }
  EXPECT_EQ(0xAA, bytes[wire_sz]);

  // > 4096-character cursor name does not overflow a fixed staging buffer.
  std::string long_name(5000, 'K');
  stmt_handle.SetCursorName(long_name);
  std::vector<uint32_t> large_storage(5002);
  auto* large_wbuf = reinterpret_cast<SQLWCHAR*>(large_storage.data());
  name_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetCursorNameW(&stmt_handle, large_wbuf, 5001, &name_len));
  EXPECT_EQ(SQLSMALLINT{5000}, name_len);
  decoded = BqConvertSQLWCHARToString(large_wbuf, SQL_NTS);
  ASSERT_TRUE(decoded.Ok());
  EXPECT_EQ(long_name, *decoded);
}

TEST(SQLMoreResultsInternal, FailNullhandle) {
  SQLRETURN status = SQLMoreResultsInternal(nullptr);
  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLMoreResultsInternal, FailInvalidhandle) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  SQLRETURN status = SQLMoreResultsInternal(&conn_handle);
  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLMoreResultsInternal, FailStatementcanceled) {
  StatementHandle stmt_handle = CreateStatementHandle();
  stmt_handle.EnableCancellation();
  SQLRETURN status = SQLMoreResultsInternal(&stmt_handle);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(1, stmt_handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_HY008(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Operation canceled",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLMoreResultsInternal, AsyncSuccess) {
  StatementHandle stmt_handle = CreateStatementHandle();
  stmt_handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);

  std::promise<StatusRecord> promise;
  std::future<StatusRecord> future = promise.get_future();
  stmt_handle.SetFutureMoreResultsQuery(std::move(future));

  // Unfulfilled future must report SQL_STILL_EXECUTING across repeated polls
  // without moving/invalidating the stored future or recording diagnostics.
  EXPECT_EQ(SQL_STILL_EXECUTING, SQLMoreResultsInternal(&stmt_handle));
  EXPECT_TRUE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQL_STILL_EXECUTING, SQLMoreResultsInternal(&stmt_handle));
  EXPECT_TRUE(stmt_handle.GetDiagnostics().GetStatusRecords().empty());
  ASSERT_TRUE(stmt_handle.GetPossibleFutureMoreResults().has_value());
  EXPECT_TRUE(stmt_handle.GetPossibleFutureMoreResults()->valid());

  promise.set_value(StatusRecord::Ok());
  EXPECT_EQ(SQL_SUCCESS, SQLMoreResultsInternal(&stmt_handle));
  EXPECT_FALSE(stmt_handle.GetPossibleFutureMoreResults().has_value());

  // Subsequent call with no remaining job data must return SQL_NO_DATA rather
  // than looping on SQL_SUCCESS.
  EXPECT_EQ(SQL_NO_DATA, SQLMoreResultsInternal(&stmt_handle));
}

TEST(SQLMoreResultsInternal, NoMoreJobData) {
  StatementHandle stmt_handle = CreateStatementHandle();
  // stmt_handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_OFF);

  // Simulate some job data that gets deleted
  stmt_handle.SetJobData("job_id", "SELECT");
  stmt_handle.DeleteNextJobData();  // Should remove the only job

  ASSERT_FALSE(stmt_handle.HasJobData());  // Make sure no jobs left

  SQLRETURN status = SQLMoreResultsInternal(&stmt_handle);

  EXPECT_EQ(SQL_NO_DATA, status);
}

TEST(SQLMoreResultsInternal, PreviouslyOngoingAsyncOperationCanceled) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
  std::future<StatusRecord> fut_query =
      std::async(std::launch::async, []() { return StatusRecord::Ok(); });
  handle.SetFutureMoreResultsQuery(std::move(fut_query));
  handle.EnableCancellation();

  SQLRETURN status = SQLMoreResultsInternal(&handle);

  ASSERT_FALSE(handle.IsOperationCanceled());
  ASSERT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);

  EXPECT_EQ(SQLStates::k_HY008(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_THAT(handle.GetDiagnostics().GetStatusRecords()[0].message,
              HasSubstr("Operation canceled"));
}

TEST(SQLPutDataInternal, InvalidStatementState) {
  StatementHandle stmt_handle = CreateStatementHandle();
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);

  char const* test_data = "test_data";
  SQLLEN data_length = strlen(test_data);

  SQLRETURN status = SQLPutDataInternal(
      &stmt_handle, const_cast<SQLPOINTER>(static_cast<void const*>(test_data)),
      data_length);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(stmt_handle.GetDiagnostics().GetStatusRecords().size(), 1);
  EXPECT_EQ(SQLStates::k_HY010(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Function sequence error: Incorrect statement state.",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLPutDataInternal, NoParameterExpectingData) {
  StatementHandle stmt_handle = CreateStatementHandle();
  stmt_handle.SetStmtState(StmtStates::kNeedsPutData);

  char const* test_data = "test_data";
  SQLLEN data_length = strlen(test_data);

  // Simulate a case where no parameter is expecting data
  stmt_handle.SetCurrentParamIndex(1);

  SQLRETURN status = SQLPutDataInternal(
      &stmt_handle, const_cast<SQLPOINTER>(static_cast<void const*>(test_data)),
      data_length);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(stmt_handle.GetDiagnostics().GetStatusRecords().size(), 1);
  EXPECT_EQ(SQLStates::k_HY000(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("No parameter currently expecting data.",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLPutDataInternal, NoDescriptorRecordForParameter) {
  StatementHandle stmt_handle = CreateStatementHandle();
  stmt_handle.SetStmtState(StmtStates::kNeedsPutData);

  char const* test_data = "test_data";
  SQLLEN data_length = strlen(test_data);
  google::cloud::bigquery_v2_minimal_internal::QueryParameter query_parameters;
  query_parameters.parameter_value.value = "";
  // Simulate no descriptor record for the
  // current parameter
  stmt_handle.SetCurrentParamIndex(1);
  stmt_handle.SetQueryParameters({query_parameters});

  SQLRETURN status = SQLPutDataInternal(
      &stmt_handle, const_cast<SQLPOINTER>(static_cast<void const*>(test_data)),
      data_length);

  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_EQ(stmt_handle.GetDiagnostics().GetStatusRecords().size(), 1);
  EXPECT_EQ(SQLStates::k_07002(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Descriptor record does not exist for parameter.",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLParamDataInternal, FailInvalidstatementstate) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kNeedsPutData);
  SQLPOINTER param_or_target_value = nullptr;
  SQLRETURN status = SQLParamDataInternal(&stmt_handle, &param_or_target_value);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY010(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Function sequence error: Incorrect statement state",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLParamDataInternal, FailParameteroutofbounds) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kNeedsParams);

  stmt_handle.SetCurrentParamIndex(1);
  SQLPOINTER param_or_target_value = nullptr;
  SQLRETURN status = SQLParamDataInternal(&stmt_handle, &param_or_target_value);
  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY000(),
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Parameter out of bounds",
            stmt_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLParamDataInternal, SuccessHandlesdataatexec) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kNeedsParams);

  DescriptorRecord param_record;
  SQLLEN indicator_value = SQL_DATA_AT_EXEC;
  param_record.indicator_ptr = &indicator_value;
  param_record.data_ptr = nullptr;

  std::vector<google::cloud::bigquery_v2_minimal_internal::QueryParameter>
      query_parameters = {{"test_col1", {"string"}, {"test_val1"}},
                          {"test_col2", {"string"}, {"test_val2"}}};

  stmt_handle.GetDescriptorHandle(DescriptorType::kAPD)
      .BindNewDescriptorRecord(1, param_record);
  stmt_handle.SetQueryParameters(query_parameters);

  SQLPOINTER param_or_target_value = nullptr;
  SQLRETURN status = SQLParamDataInternal(&stmt_handle, &param_or_target_value);

  EXPECT_EQ(SQL_NEED_DATA, status);
  EXPECT_EQ(stmt_handle.GetStmtState(), StmtStates::kNeedsPutData);
}

TEST(SQLParamDataInternal,
     SkipsNonDaeAndMissingRecordsClearsBufferAndResetsWhenDone) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  DescriptorHandle ard(DescriptorType::kARD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle apd(DescriptorType::kAPD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle ird(DescriptorType::kIRD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle ipd(DescriptorType::kIPD, SQL_DESC_ALLOC_AUTO);
  StatementHandle stmt_handle(&conn_handle, {ard, apd, ird, ipd});
  stmt_handle.SetStmtState(StmtStates::kNeedsParams);

  std::vector<google::cloud::bigquery_v2_minimal_internal::QueryParameter>
      query_parameters = {{"col1", {"string"}, {""}},
                          {"col2", {"string"}, {""}},
                          {"col3", {"string"}, {""}},
                          {"col4", {"string"}, {""}}};
  stmt_handle.SetQueryParameters(query_parameters);

  DescriptorHandle& stmt_apd =
      stmt_handle.GetDescriptorHandle(DescriptorType::kAPD);

  // Param 1: SQL_NULL_DATA (not DAE) -> should be skipped.
  SQLLEN ind_null = SQL_NULL_DATA;
  DescriptorRecord rec1;
  rec1.indicator_ptr = &ind_null;
  rec1.data_ptr = reinterpret_cast<SQLPOINTER>(0x1001);
  stmt_apd.BindNewDescriptorRecord(1, rec1);

  // Param 2: explicit length (not DAE) -> should be skipped.
  SQLLEN ind_len = 5;
  DescriptorRecord rec2;
  rec2.indicator_ptr = &ind_len;
  rec2.data_ptr = reinterpret_cast<SQLPOINTER>(0x1002);
  stmt_apd.BindNewDescriptorRecord(2, rec2);

  // Param 3: missing from APD -> should be skipped cleanly.

  // Param 4: SQL_DATA_AT_EXEC with stale data_buffer -> should be selected and
  // its stale data_buffer cleared.
  int token4 = 42;
  SQLLEN ind_dae = SQL_DATA_AT_EXEC;
  DescriptorRecord rec4;
  rec4.indicator_ptr = &ind_dae;
  rec4.data_ptr = &token4;
  rec4.data_buffer = {'s', 't', 'a', 'l', 'e'};
  stmt_apd.BindNewDescriptorRecord(4, rec4);

  SQLPOINTER param_or_target_value = nullptr;
  SQLRETURN status = SQLParamDataInternal(&stmt_handle, &param_or_target_value);
  EXPECT_EQ(SQL_NEED_DATA, status);
  EXPECT_EQ(&token4, param_or_target_value);
  EXPECT_EQ(4, stmt_handle.GetCurrentParamIndex());
  EXPECT_EQ(StmtStates::kNeedsPutData, stmt_handle.GetStmtState());
  EXPECT_FALSE(stmt_handle.GetIsPartialPutdataCalled());
  EXPECT_TRUE(stmt_apd.GetDescriptorRecord(4).data_buffer.empty());

  // Also verify SQL_LEN_DATA_AT_EXEC(20) on param 2 and index reset after all
  // DAE parameters have been processed.
  stmt_handle.SetCurrentParamIndex(0);
  stmt_handle.SetStmtState(StmtStates::kNeedsParams);

  SQLLEN ind_len_dae = SQL_LEN_DATA_AT_EXEC(20);
  int token2 = 24;
  stmt_apd.GetDescriptorRecord(2).indicator_ptr = &ind_len_dae;
  stmt_apd.GetDescriptorRecord(2).data_ptr = &token2;
  stmt_apd.GetDescriptorRecord(2).data_buffer = {'o', 'l', 'd'};
  // Make param 4 non-DAE so param 2 is the only remaining DAE parameter.
  SQLLEN ind_4_done = 3;
  stmt_apd.GetDescriptorRecord(4).indicator_ptr = &ind_4_done;

  param_or_target_value = nullptr;
  status = SQLParamDataInternal(&stmt_handle, &param_or_target_value);
  EXPECT_EQ(SQL_NEED_DATA, status);
  EXPECT_EQ(&token2, param_or_target_value);
  EXPECT_EQ(2, stmt_handle.GetCurrentParamIndex());
  EXPECT_EQ(StmtStates::kNeedsPutData, stmt_handle.GetStmtState());
  EXPECT_TRUE(stmt_apd.GetDescriptorRecord(2).data_buffer.empty());

  // Supply partial put data and transition back to kNeedsParams to finish.
  stmt_handle.SetIsPartialPutdataCalled(true);
  stmt_handle.SetStmtState(StmtStates::kNeedsParams);
  SQLParamDataInternal(&stmt_handle, &param_or_target_value);
  EXPECT_EQ(0, stmt_handle.GetCurrentParamIndex());
  EXPECT_FALSE(stmt_handle.GetIsPartialPutdataCalled());
}

TEST(SQLPutDataInternal, NullApdIndicatorPtrHandledSafely) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kNeedsPutData);

  google::cloud::bigquery_v2_minimal_internal::QueryParameter query_param;
  query_param.parameter_value.value = "";
  stmt_handle.SetQueryParameters({query_param});
  stmt_handle.SetCurrentParamIndex(1);

  DescriptorRecord apd_rec;
  apd_rec.indicator_ptr = nullptr;
  stmt_handle.GetDescriptorHandle(DescriptorType::kAPD)
      .BindNewDescriptorRecord(1, apd_rec);
  DescriptorRecord ipd_rec;
  stmt_handle.GetDescriptorHandle(DescriptorType::kIPD)
      .BindNewDescriptorRecord(1, ipd_rec);

  char const* test_data = "abc";
  SQLRETURN status = SQLPutDataInternal(
      &stmt_handle, const_cast<SQLPOINTER>(static_cast<void const*>(test_data)),
      3);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(stmt_handle.GetIsPartialPutdataCalled());
  auto const& buf = stmt_handle.GetDescriptorHandle(DescriptorType::kAPD)
                        .GetDescriptorRecord(1)
                        .data_buffer;
  EXPECT_EQ(std::string(buf.begin(), buf.end()), "abc");
}

StatementHandle CreateDaeStatementHandle(SQLSMALLINT c_type,
                                         SQLSMALLINT sql_type,
                                         std::string const& bq_type,
                                         SQLLEN& indicator) {
  StatementHandle stmt_handle =
      CreateStmtHandleWithState(StmtStates::kNeedsPutData);
  EXPECT_EQ(SQLBindParameterInternal(
                &stmt_handle, 1, SQL_PARAM_INPUT, c_type, sql_type, 0, 0,
                reinterpret_cast<SQLPOINTER>(1), 0, &indicator),
            SQL_SUCCESS);
  google::cloud::bigquery_v2_minimal_internal::QueryParameter param;
  param.parameter_type.type = bq_type;
  stmt_handle.SetQueryParameters({param});
  stmt_handle.SetCurrentParamIndex(1);
  return stmt_handle;
}

std::string ResolveDaeParamValue(StatementHandle& stmt_handle) {
  DescriptorHandle& apd = stmt_handle.GetDescriptorHandle(DescriptorType::kAPD);
  DescriptorHandle& ipd = stmt_handle.GetDescriptorHandle(DescriptorType::kIPD);
  auto params = stmt_handle.GetQueryParameters();
  StatusRecord status =
      google::cloud::odbc_bq_driver_internal::ConstructPositionalQueryParams(
          apd, ipd, params, /*is_data_buff_req=*/true);
  EXPECT_TRUE(status.ok()) << status.message;
  return params[0].parameter_value.value;
}

TEST(SQLPutDataInternal, NullDataForWideFixedSizeTypes) {
  struct TypePair {
    SQLSMALLINT c_type;
    SQLSMALLINT sql_type;
    std::string bq_type;
  };
  std::vector<TypePair> const types = {
      {SQL_C_SBIGINT, SQL_BIGINT, "INT64"},
      {SQL_C_DOUBLE, SQL_DOUBLE, "FLOAT64"},
      {SQL_C_NUMERIC, SQL_NUMERIC, "NUMERIC"},
      {SQL_C_TYPE_DATE, SQL_TYPE_DATE, "DATE"},
      {SQL_C_TYPE_TIME, SQL_TYPE_TIME, "TIME"},
      {SQL_C_TYPE_TIMESTAMP, SQL_TYPE_TIMESTAMP, "TIMESTAMP"},
      {SQL_C_INTERVAL_DAY_TO_SECOND, SQL_INTERVAL_DAY_TO_SECOND, "INTERVAL"},
      {SQL_C_GUID, SQL_GUID, "STRING"},
  };

  for (auto const& type_info : types) {
    SCOPED_TRACE(type_info.c_type);
    SQLLEN ind = SQL_DATA_AT_EXEC;
    StatementHandle stmt_handle = CreateDaeStatementHandle(
        type_info.c_type, type_info.sql_type, type_info.bq_type, ind);
    ASSERT_EQ(SQLPutDataInternal(&stmt_handle, nullptr, SQL_NULL_DATA),
              SQL_SUCCESS);
    EXPECT_EQ(ResolveDaeParamValue(stmt_handle), "");
  }
}

TEST(SQLPutDataInternal, NonNullDataAfterNullClearsNullState) {
  SQLLEN ind = SQL_DATA_AT_EXEC;
  StatementHandle stmt_handle =
      CreateDaeStatementHandle(SQL_C_SBIGINT, SQL_BIGINT, "INT64", ind);

  ASSERT_EQ(SQLPutDataInternal(&stmt_handle, nullptr, SQL_NULL_DATA),
            SQL_SUCCESS);
  SQLBIGINT val = 42;
  ASSERT_EQ(SQLPutDataInternal(&stmt_handle, &val, sizeof(val)), SQL_SUCCESS);
  EXPECT_EQ(ResolveDaeParamValue(stmt_handle), "42");
}

TEST(SQLPutDataInternal, ZeroLengthDataProducesEmptyWithoutPadding) {
  struct Case {
    SQLSMALLINT c_type;
    SQLSMALLINT sql_type;
    std::string bq_type;
  };
  std::vector<Case> const cases = {
      {SQL_C_BINARY, SQL_VARBINARY, "BYTES"},
      {SQL_C_CHAR, SQL_VARCHAR, "STRING"},
      {SQL_C_WCHAR, SQL_WCHAR, "STRING"},
  };

  for (auto const& c : cases) {
    SQLLEN ind = SQL_DATA_AT_EXEC;
    StatementHandle stmt_handle =
        CreateDaeStatementHandle(c.c_type, c.sql_type, c.bq_type, ind);

    char dummy = '\0';
    ASSERT_EQ(SQLPutDataInternal(&stmt_handle, &dummy, 0), SQL_SUCCESS);

    DescriptorHandle& apd =
        stmt_handle.GetDescriptorHandle(DescriptorType::kAPD);
    EXPECT_TRUE(apd.GetDescriptorRecord(1).data_buffer.empty());
    EXPECT_EQ(ResolveDaeParamValue(stmt_handle), "");

    // Passing (nullptr, 0) after SQL_NULL_DATA also clears is_data_null.
    ASSERT_EQ(SQLPutDataInternal(&stmt_handle, nullptr, SQL_NULL_DATA),
              SQL_SUCCESS);
    EXPECT_TRUE(apd.GetDescriptorRecord(1).is_data_null);
    ASSERT_EQ(SQLPutDataInternal(&stmt_handle, nullptr, 0), SQL_SUCCESS);
    EXPECT_FALSE(apd.GetDescriptorRecord(1).is_data_null);
  }
}

TEST(SQLPutDataInternal, ParamDataAndRebindClearNullState) {
  SQLLEN ind = SQL_DATA_AT_EXEC;
  StatementHandle stmt_handle =
      CreateDaeStatementHandle(SQL_C_SBIGINT, SQL_BIGINT, "INT64", ind);
  ASSERT_EQ(SQLPutDataInternal(&stmt_handle, nullptr, SQL_NULL_DATA),
            SQL_SUCCESS);

  DescriptorHandle& apd = stmt_handle.GetDescriptorHandle(DescriptorType::kAPD);
  ASSERT_TRUE(apd.GetDescriptorRecord(1).is_data_null);

  // Re-entering SQLParamDataInternal for parameter 1 clears stale is_data_null.
  stmt_handle.SetCurrentParamIndex(0);
  stmt_handle.SetStmtState(StmtStates::kNeedsParams);
  SQLPOINTER target = nullptr;
  ASSERT_EQ(SQLParamDataInternal(&stmt_handle, &target), SQL_NEED_DATA);
  EXPECT_FALSE(apd.GetDescriptorRecord(1).is_data_null);

  // Re-binding via SQLBindParameterInternal also clears is_data_null.
  ASSERT_EQ(SQLPutDataInternal(&stmt_handle, nullptr, SQL_NULL_DATA),
            SQL_SUCCESS);
  ASSERT_TRUE(apd.GetDescriptorRecord(1).is_data_null);
  ASSERT_EQ(SQLBindParameterInternal(&stmt_handle, 1, SQL_PARAM_INPUT,
                                     SQL_C_SBIGINT, SQL_BIGINT, 0, 0,
                                     reinterpret_cast<SQLPOINTER>(1), 0, &ind),
            SQL_SUCCESS);
  EXPECT_FALSE(apd.GetDescriptorRecord(1).is_data_null);
}

TEST(SQLPrepareInternal, AsyncMultiPollLifecycleAndCompletion) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  std::promise<StatusRecord> promise;
  handle.SetFuturePrepareQuery(promise.get_future());

  std::string query_str = "SELECT 1";
  auto* query = ToSqlChar(query_str.c_str());
  auto len = static_cast<SQLINTEGER>(query_str.length());

  EXPECT_EQ(SQL_STILL_EXECUTING, SQLPrepareInternal(&handle, query, len));
  EXPECT_EQ(SQL_STILL_EXECUTING, SQLPrepareInternal(&handle, query, len));
  ASSERT_TRUE(handle.GetPossibleFuturePrepareQuery().has_value());
  EXPECT_TRUE(handle.GetPossibleFuturePrepareQuery()->valid());

  promise.set_value(StatusRecord::Ok());
  EXPECT_EQ(SQL_SUCCESS, SQLPrepareInternal(&handle, query, len));
  EXPECT_FALSE(handle.GetPossibleFuturePrepareQuery().has_value());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);
  EXPECT_TRUE(handle.StatementPrepared());
}

TEST(SQLPrepareInternal, AsyncErrorPropagationAndStateReset) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  std::promise<StatusRecord> promise;
  handle.SetFuturePrepareQuery(promise.get_future());
  promise.set_value(StatusRecord{SQLStates::k_42000(), "Syntax error"});

  std::string query_str = "SELECT 1";
  auto* query = ToSqlChar(query_str.c_str());
  auto len = static_cast<SQLINTEGER>(query_str.length());

  EXPECT_EQ(SQL_ERROR, SQLPrepareInternal(&handle, query, len));
  EXPECT_FALSE(handle.GetPossibleFuturePrepareQuery().has_value());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  EXPECT_FALSE(handle.StatementPrepared());
  ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_42000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLPrepareInternal, AsyncCancelWaitsForWorkerBeforeReturningHY008) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  std::promise<StatusRecord> promise;
  handle.SetFuturePrepareQuery(promise.get_future());
  handle.EnableCancellation();

  std::string query_str = "SELECT 1";
  auto* query = ToSqlChar(query_str.c_str());
  auto len = static_cast<SQLINTEGER>(query_str.length());

  // While the worker is still running, report SQL_STILL_EXECUTING.
  EXPECT_EQ(SQL_STILL_EXECUTING, SQLPrepareInternal(&handle, query, len));
  EXPECT_TRUE(handle.IsOperationCanceled());
  EXPECT_TRUE(handle.GetPossibleFuturePrepareQuery().has_value());

  promise.set_value(StatusRecord::Ok());
  EXPECT_EQ(SQL_ERROR, SQLPrepareInternal(&handle, query, len));
  EXPECT_FALSE(handle.IsOperationCanceled());
  EXPECT_FALSE(handle.GetPossibleFuturePrepareQuery().has_value());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_HY008(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLExecuteInternal, AsyncMultiPollDispatchesByStoredFuture) {
  // Simulate the worker transitioning stmt_state_ away from
  // kStatementAsyncExecute while the future is still owned by StatementHandle.
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  std::promise<StatusRecord> promise;
  handle.SetFutureExecuteQuery(promise.get_future());

  EXPECT_EQ(SQL_STILL_EXECUTING, SQLExecuteInternal(&handle));
  EXPECT_EQ(SQL_STILL_EXECUTING, SQLExecuteInternal(&handle));
  ASSERT_TRUE(handle.GetPossibleFutureExecuteQuery().has_value());
  EXPECT_TRUE(handle.GetPossibleFutureExecuteQuery()->valid());

  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  promise.set_value(StatusRecord::Ok());
  EXPECT_EQ(SQL_SUCCESS, SQLExecuteInternal(&handle));
  EXPECT_FALSE(handle.GetPossibleFutureExecuteQuery().has_value());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithRs);
}

TEST(SQLExecuteInternal, AsyncErrorPropagationAndCancelLifecycle) {
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecuteQuery(promise.get_future());
    promise.set_value(StatusRecord{SQLStates::k_42000(), "Execution failed"});

    EXPECT_EQ(SQL_ERROR, SQLExecuteInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureExecuteQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_42000(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementAsyncExecute);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecuteQuery(promise.get_future());
    handle.EnableCancellation();

    EXPECT_EQ(SQL_STILL_EXECUTING, SQLExecuteInternal(&handle));
    EXPECT_TRUE(handle.IsOperationCanceled());
    EXPECT_TRUE(handle.GetPossibleFutureExecuteQuery().has_value());

    promise.set_value(StatusRecord::Ok());
    EXPECT_EQ(SQL_ERROR, SQLExecuteInternal(&handle));
    EXPECT_FALSE(handle.IsOperationCanceled());
    EXPECT_FALSE(handle.GetPossibleFutureExecuteQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_HY008(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
}

TEST(SQLExecuteInternal, AsyncNonErrorStatusesPreserveExecutedState) {
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementExecutedWithoutRs);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecuteQuery(promise.get_future());
    promise.set_value(
        StatusRecord{SQLStates::k_SQL_NO_DATA(), "No data found"});

    EXPECT_EQ(SQL_NO_DATA, SQLExecuteInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureExecuteQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithoutRs);
    EXPECT_TRUE(handle.GetDiagnostics().GetStatusRecords().empty());
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecuteQuery(promise.get_future());
    promise.set_value(StatusRecord{SQLStates::k_01S01(), "Error in row"});

    EXPECT_EQ(SQL_SUCCESS_WITH_INFO, SQLExecuteInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureExecuteQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithRs);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_01S01(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
}

TEST(SQLExecDirectInternal, AsyncMultiPollDoesNotRewriteQueryOrDropError) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  std::string initial_query = "SELECT 1";
  handle.SetQueryString(initial_query);

  std::promise<StatusRecord> promise;
  handle.SetFutureExecDirectQuery(promise.get_future());

  std::string poll_query = "SELECT 2";
  auto* query = ToSqlChar(poll_query.c_str());
  auto len = static_cast<SQLINTEGER>(poll_query.length());

  EXPECT_EQ(SQL_STILL_EXECUTING, SQLExecDirectInternal(&handle, query, len));
  EXPECT_EQ(initial_query, handle.GetQueryString());

  // Even if the worker transitions stmt_state_ to kStatementExecutedWithRs,
  // polling must collect the stored future rather than failing with 24000.
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  EXPECT_EQ(SQL_STILL_EXECUTING, SQLExecDirectInternal(&handle, query, len));

  promise.set_value(StatusRecord{SQLStates::k_42000(), "ExecDirect failed"});
  EXPECT_EQ(SQL_ERROR, SQLExecDirectInternal(&handle, query, len));
  EXPECT_FALSE(handle.GetPossibleFutureExecDirectQuery().has_value());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_42000(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLExecDirectInternal, AsyncNonErrorStatusesPreserveExecutedState) {
  std::string query_str = "SELECT 1";
  auto* query = ToSqlChar(query_str.c_str());
  auto len = static_cast<SQLINTEGER>(query_str.length());
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementExecutedWithoutRs);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecDirectQuery(promise.get_future());
    promise.set_value(
        StatusRecord{SQLStates::k_SQL_NO_DATA(), "No data found"});

    EXPECT_EQ(SQL_NO_DATA, SQLExecDirectInternal(&handle, query, len));
    EXPECT_FALSE(handle.GetPossibleFutureExecDirectQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithoutRs);
    EXPECT_TRUE(handle.GetDiagnostics().GetStatusRecords().empty());
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecDirectQuery(promise.get_future());
    promise.set_value(StatusRecord{SQLStates::k_01S01(), "Error in row"});

    EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
              SQLExecDirectInternal(&handle, query, len));
    EXPECT_FALSE(handle.GetPossibleFutureExecDirectQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithRs);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_01S01(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
}

TEST(SQLExecDirectInternal, AsyncCancelWaitsForWorkerBeforeReturningHY008) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
  handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
  std::promise<StatusRecord> promise;
  handle.SetFutureExecDirectQuery(promise.get_future());
  handle.EnableCancellation();

  std::string query_str = "SELECT 1";
  auto* query = ToSqlChar(query_str.c_str());
  auto len = static_cast<SQLINTEGER>(query_str.length());

  EXPECT_EQ(SQL_STILL_EXECUTING, SQLExecDirectInternal(&handle, query, len));
  EXPECT_TRUE(handle.IsOperationCanceled());
  EXPECT_TRUE(handle.GetPossibleFutureExecDirectQuery().has_value());

  promise.set_value(StatusRecord::Ok());
  EXPECT_EQ(SQL_ERROR, SQLExecDirectInternal(&handle, query, len));
  EXPECT_FALSE(handle.IsOperationCanceled());
  EXPECT_FALSE(handle.GetPossibleFutureExecDirectQuery().has_value());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
  EXPECT_EQ(SQLStates::k_HY008(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLMoreResultsInternal, AsyncErrorAndCancelWaitsForWorker) {
  {
    StatementHandle handle = CreateStatementHandle();
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureMoreResultsQuery(promise.get_future());
    promise.set_value(StatusRecord{SQLStates::k_HY000(), "Fetch failed"});

    EXPECT_EQ(SQL_ERROR, SQLMoreResultsInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureMoreResults().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_HY000(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureMoreResultsQuery(promise.get_future());
    handle.EnableCancellation();

    EXPECT_EQ(SQL_STILL_EXECUTING, SQLMoreResultsInternal(&handle));
    EXPECT_TRUE(handle.IsOperationCanceled());
    EXPECT_TRUE(handle.GetPossibleFutureMoreResults().has_value());

    promise.set_value(StatusRecord::Ok());
    EXPECT_EQ(SQL_ERROR, SQLMoreResultsInternal(&handle));
    EXPECT_FALSE(handle.IsOperationCanceled());
    EXPECT_FALSE(handle.GetPossibleFutureMoreResults().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_HY008(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
}

TEST(AsyncFutures, EngagedInvalidFutureReturnsHY000AndClearsState) {
  std::string query_str = "SELECT 1";
  auto* query = ToSqlChar(query_str.c_str());
  auto len = static_cast<SQLINTEGER>(query_str.length());

  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    handle.SetFuturePrepareQuery(std::future<StatusRecord>{});

    EXPECT_EQ(SQL_ERROR, SQLPrepareInternal(&handle, query, len));
    EXPECT_FALSE(handle.GetPossibleFuturePrepareQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_HY000(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementAsyncExecute);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    handle.SetFutureExecuteQuery(std::future<StatusRecord>{});

    EXPECT_EQ(SQL_ERROR, SQLExecuteInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureExecuteQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_HY000(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    handle.SetFutureExecDirectQuery(std::future<StatusRecord>{});

    EXPECT_EQ(SQL_ERROR, SQLExecDirectInternal(&handle, query, len));
    EXPECT_FALSE(handle.GetPossibleFutureExecDirectQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_HY000(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    handle.SetFutureMoreResultsQuery(std::future<StatusRecord>{});

    EXPECT_EQ(SQL_ERROR, SQLMoreResultsInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureMoreResults().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_HY000(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
}

TEST(AsyncFutures, WarningStatusPreservesPreparedAndExecutedState) {
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFuturePrepareQuery(promise.get_future());
    promise.set_value(StatusRecord{SQLStates::k_01S01(), "Prepare warning"});

    std::string query_str = "SELECT 1";
    auto* query = ToSqlChar(query_str.c_str());
    auto len = static_cast<SQLINTEGER>(query_str.length());

    EXPECT_EQ(SQL_SUCCESS_WITH_INFO, SQLPrepareInternal(&handle, query, len));
    EXPECT_FALSE(handle.GetPossibleFuturePrepareQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);
    EXPECT_TRUE(handle.StatementPrepared());
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_01S01(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureMoreResultsQuery(promise.get_future());
    promise.set_value(StatusRecord{SQLStates::k_01S01(), "Result warning"});

    EXPECT_EQ(SQL_SUCCESS_WITH_INFO, SQLMoreResultsInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureMoreResults().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithRs);
    ASSERT_EQ(1, handle.GetDiagnostics().GetStatusRecords().size());
    EXPECT_EQ(SQLStates::k_01S01(),
              handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementExecutedWithoutRs);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureMoreResultsQuery(promise.get_future());
    promise.set_value(
        StatusRecord{SQLStates::k_SQL_NO_DATA(), "No more results"});

    EXPECT_EQ(SQL_NO_DATA, SQLMoreResultsInternal(&handle));
    EXPECT_FALSE(handle.GetPossibleFutureMoreResults().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithoutRs);
    EXPECT_TRUE(handle.GetDiagnostics().GetStatusRecords().empty());
  }
}

TEST(AsyncFutures, ThrowingWorkerClearsFutureAndResetsState) {
  std::string query_str = "SELECT 1";
  auto* query = ToSqlChar(query_str.c_str());
  auto len = static_cast<SQLINTEGER>(query_str.length());

  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFuturePrepareQuery(promise.get_future());
    promise.set_exception(
        std::make_exception_ptr(std::runtime_error("prepare boom")));

    EXPECT_THROW(SQLPrepareInternal(&handle, query, len), std::runtime_error);
    EXPECT_FALSE(handle.GetPossibleFuturePrepareQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
    EXPECT_FALSE(handle.StatementPrepared());
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecDirectQuery(promise.get_future());
    promise.set_exception(
        std::make_exception_ptr(std::runtime_error("exec direct boom")));

    EXPECT_THROW(SQLExecDirectInternal(&handle, query, len),
                 std::runtime_error);
    EXPECT_FALSE(handle.GetPossibleFutureExecDirectQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementAsyncExecute);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecuteQuery(promise.get_future());
    promise.set_exception(
        std::make_exception_ptr(std::runtime_error("execute boom")));

    EXPECT_THROW(SQLExecuteInternal(&handle), std::runtime_error);
    EXPECT_FALSE(handle.GetPossibleFutureExecuteQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementPrepared);
  }
  {
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);
    std::promise<StatusRecord> promise;
    handle.SetFutureMoreResultsQuery(promise.get_future());
    promise.set_exception(
        std::make_exception_ptr(std::runtime_error("more results boom")));

    EXPECT_THROW(SQLMoreResultsInternal(&handle), std::runtime_error);
    EXPECT_FALSE(handle.GetPossibleFutureMoreResults().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  }
  {
    // Synchronous drain path when SQL_ATTR_ASYNC_ENABLE is switched to OFF
    // after launching an async ExecDirect request.
    StatementHandle handle =
        CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
    handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_OFF);
    std::promise<StatusRecord> promise;
    handle.SetFutureExecDirectQuery(promise.get_future());
    promise.set_exception(
        std::make_exception_ptr(std::runtime_error("sync drain boom")));

    EXPECT_THROW(SQLExecDirectInternal(&handle, query, len),
                 std::runtime_error);
    EXPECT_FALSE(handle.GetPossibleFutureExecDirectQuery().has_value());
    EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  }
}

}  // namespace google::cloud::odbc_bq_driver
