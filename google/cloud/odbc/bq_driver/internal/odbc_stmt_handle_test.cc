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

#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include "google/cloud/odbc/testing/bq_driver_utils/status_utils.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#if (!defined(_WIN32) || defined(_WIN64)) && !defined(NO_ARROW)
#include "google/cloud/mocks/mock_stream_range.h"
#include <arrow/type.h>
#endif  // (!defined(_WIN32) || defined(_WIN64)) && !defined(NO_ARROW)
#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>

namespace google::cloud::odbc_bq_driver_internal {

using ::google::cloud::bigquery_v2_minimal_internal::JobQueryStatistics;
using ::google::cloud::bigquery_v2_minimal_internal::JobStatistics;
using ::google::cloud::bigquery_v2_minimal_internal::PostQueryResults;
using ::google::cloud::bigquery_v2_minimal_internal::QueryParameter;
using ::google::cloud::bigquery_v2_minimal_internal::TableFieldSchema;
using ::google::cloud::bigquery_v2_minimal_internal::TableSchema;
using ::google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;
using google::cloud::odbc_testing_bq_driver_utils::CreateConnectionHandle;
using google::cloud::odbc_testing_bq_driver_utils::CreateExplicitDescriptor;
using google::cloud::odbc_testing_bq_driver_utils::CreateStatementHandle;
using google::cloud::odbc_testing_bq_driver_utils::CreateStmtHandleWithState;

TableSchema CreateTableSchema() {
  TableSchema schema;
  TableFieldSchema f1;
  TableFieldSchema f2;
  TableFieldSchema f3;

  f1.type = "STRING";
  f2.type = "INTEGER";
  f3.type = "STRING";

  f1.precision = 16384;
  f2.precision = 19;
  f3.precision = 16384;

  f1.max_length = 16384;
  f2.max_length = 19;
  f3.max_length = 16384;

  f1.mode = "NULLABLE";
  f2.mode = "NULLABLE";
  f3.mode = "NOTNull";

  f1.name = "Name";
  f2.name = "Id";
  f3.name = "Address";

  schema.fields.emplace_back(f1);
  schema.fields.emplace_back(f2);
  schema.fields.emplace_back(f3);

  return schema;
}

PostQueryResults CreatePostQueryResults() {
  PostQueryResults results;
  results.job_complete = true;
  results.schema = CreateTableSchema();
  return results;
}

TEST(GetDescriptorHandle, GetARDImpl) {
  DescriptorHandle ard(DescriptorType::kARD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle apd;
  DescriptorHandle ird;
  DescriptorHandle ipd;
  StatementHandle handle(nullptr, {ard, apd, ird, ipd});

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kARD);
  EXPECT_EQ(DescriptorType::kARD, desc_handle.GetType());
}

TEST(GetDescriptorHandle, GetAPDImpl) {
  DescriptorHandle ard;
  DescriptorHandle apd(DescriptorType::kAPD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle ird;
  DescriptorHandle ipd;
  StatementHandle handle(nullptr, {ard, apd, ird, ipd});

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kAPD);

  EXPECT_EQ(DescriptorType::kAPD, desc_handle.GetType());
}

TEST(GetDescriptorHandle, GetIRDImpl) {
  DescriptorHandle ard;
  DescriptorHandle apd;
  DescriptorHandle ird(DescriptorType::kIRD, SQL_DESC_ALLOC_AUTO);

  DescriptorHandle ipd;
  StatementHandle handle(nullptr, {ard, apd, ird, ipd});

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kIRD);

  EXPECT_EQ(DescriptorType::kIRD, desc_handle.GetType());
}

TEST(GetDescriptorHandle, GetIPDImpl) {
  DescriptorHandle ard;
  DescriptorHandle apd;
  DescriptorHandle ird;
  DescriptorHandle ipd(DescriptorType::kIPD, SQL_DESC_ALLOC_AUTO);

  StatementHandle handle(nullptr, {ard, apd, ird, ipd});

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kIPD);

  EXPECT_EQ(DescriptorType::kIPD, desc_handle.GetType());
}

TEST(SetDescriptorHandle, SetAndGetARD) {
  DescriptorHandle desc_impl;
  StatementHandle handle(nullptr, {desc_impl, desc_impl, desc_impl, desc_impl});
  DescriptorHandle desc = CreateExplicitDescriptor();

  StatusRecord status_record =
      handle.SetDescriptorHandle(DescriptorType::kARD, &desc);

  EXPECT_TRUE(status_record.ok());

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kARD);

  EXPECT_EQ(desc.GetType(), desc_handle.GetType());
}

TEST(SetDescriptorHandle, SetAndGetAPD) {
  DescriptorHandle desc_impl;
  StatementHandle handle(nullptr, {desc_impl, desc_impl, desc_impl, desc_impl});
  DescriptorHandle desc = CreateExplicitDescriptor();

  StatusRecord status_record =
      handle.SetDescriptorHandle(DescriptorType::kAPD, &desc);

  EXPECT_TRUE(status_record.ok());

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kAPD);

  EXPECT_EQ(desc.GetType(), desc_handle.GetType());
}

TEST(SetDescriptorHandle, FailsInvalidtypeIrd) {
  StatementHandle handle;
  DescriptorHandle desc = CreateExplicitDescriptor();

  StatusRecord status_record =
      handle.SetDescriptorHandle(DescriptorType::kIRD, &desc);

  EXPECT_EQ(SQLStates::k_HY017(), status_record.sql_state);
}

TEST(SetDescriptorHandle, FailsInvalidtypeIpd) {
  StatementHandle handle;
  DescriptorHandle desc = CreateExplicitDescriptor();

  StatusRecord status_record =
      handle.SetDescriptorHandle(DescriptorType::kIPD, &desc);

  EXPECT_EQ(SQLStates::k_HY017(), status_record.sql_state);
}

TEST(SetDescriptorHandle, SetExplicitDescAndThenSetNull) {
  DescriptorHandle desc_impl;
  StatementHandle handle(nullptr, {desc_impl, desc_impl, desc_impl, desc_impl});
  DescriptorHandle desc = CreateExplicitDescriptor();

  StatusRecord status_record =
      handle.SetDescriptorHandle(DescriptorType::kAPD, &desc);

  EXPECT_TRUE(status_record.ok());
  auto pair = *desc.GetAssociatedStatementHandles().begin();
  EXPECT_EQ(&handle, pair.first);
  EXPECT_EQ(DescriptorType::kAPD, pair.second);

  DescriptorHandle& get_desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kAPD);

  EXPECT_EQ(desc.GetHeaderRecord().GetAllocType(),
            get_desc_handle.GetHeaderRecord().GetAllocType());

  status_record = handle.SetDescriptorHandle(DescriptorType::kAPD, nullptr);

  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(0, desc.GetAssociatedStatementHandles().size());

  DescriptorHandle& get_desc_handle_new =
      handle.GetDescriptorHandle(DescriptorType::kAPD);

  EXPECT_EQ(desc_impl.GetHeaderRecord().GetAllocType(),
            get_desc_handle_new.GetHeaderRecord().GetAllocType());
  EXPECT_NE(desc.GetHeaderRecord().GetAllocType(),
            get_desc_handle_new.GetHeaderRecord().GetAllocType());
}

TEST(SetAttribute, FailsInvalidattribute) {
  StatementHandle handle;

  StatusRecord status_record = handle.SetAttribute(1111, 1111);

  EXPECT_EQ(SQLStates::k_HY092(), status_record.sql_state);
}

TEST(SetAttribute, FailsInvalidattributevalue) {
  StatementHandle handle;

  StatusRecord status_record = handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, 1111);

  EXPECT_EQ(SQLStates::k_HY024(), status_record.sql_state);
}

TEST(SetAttribute, SetAttributeSqlAttrAsyncEnable) {
  StatementHandle handle;

  StatusRecord status_record =
      handle.SetAttribute(SQL_ATTR_ASYNC_ENABLE, SQL_ASYNC_ENABLE_ON);

  EXPECT_TRUE(status_record.ok());

  StatusRecordOr<SQLULEN> val = handle.GetAttribute(SQL_ATTR_ASYNC_ENABLE);

  EXPECT_EQ(SQL_ASYNC_ENABLE_ON, *val);
}

TEST(SetAttribute, SetAttributeSqlAttrRowNumber) {
  StatementHandle handle;

  StatusRecord status_record = handle.SetAttribute(SQL_ATTR_ROW_NUMBER, 1111);

  EXPECT_EQ(SQLStates::k_HY092(), status_record.sql_state);
}

TEST(GetAttribute, GetDefaultAttribute) {
  StatementHandle handle;

  StatusRecordOr<SQLULEN> val = handle.GetAttribute(SQL_ATTR_ASYNC_ENABLE);

  EXPECT_EQ(SQL_ASYNC_ENABLE_OFF, *val);
}

TEST(PopulatIrdDescriptor, InvalidDescriptorHandle) {
  StatementHandle handle = CreateStatementHandle();

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kIPD);

  PostQueryResults post_results = CreatePostQueryResults();

  TableReference table_schema;
  StatusRecord ird_response = StatementHandle::PopulateIrd(
      desc_handle, post_results.schema, table_schema);
  EXPECT_TRUE(!ird_response.ok());
  EXPECT_EQ(ird_response.sql_state, SQLStates::k_HY024());
}

TEST(PopulatIrdDescriptor, PopulateIrdDescriptorHandle) {
  StatementHandle handle = CreateStatementHandle();
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kIRD);
  desc_handle.SetConnectionHandle(&conn_handle);
  PostQueryResults post_results = CreatePostQueryResults();

  TableReference table_schema;
  StatusRecord ird_response = StatementHandle::PopulateIrd(
      desc_handle, post_results.schema, table_schema);
  EXPECT_TRUE(ird_response.ok());

  DescriptorRecord descriptor_record;
  for (int i = 0; i < post_results.schema.fields.size(); ++i) {
    auto const& res = post_results.schema.fields[i];

    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).name, res.name);
    StatusRecordOr<SQLSMALLINT> type_status_record = GetSQLDataType(res.type);
    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).concise_type,
              *type_status_record);
    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).length, res.max_length);
    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).precision, res.precision);
    SQLSMALLINT nullable = res.mode == "NULLABLE" ? SQL_NULLABLE : SQL_NO_NULLS;
    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).nullable, nullable);
  }
}

TEST(PopulateIpd, InvalidDescHandle) {
  StatementHandle handle = CreateStatementHandle();

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kARD);

  JobStatistics job_statistics;
  StatusRecord ipd_res =
      StatementHandle::PopulateIpd(desc_handle, job_statistics);
  EXPECT_TRUE(!ipd_res.ok());
  EXPECT_EQ(ipd_res.sql_state, SQLStates::k_HY024());
}

TEST(PopulateIpd, CheckPopulateIpdDescHandle) {
  google::cloud::odbc_bq_driver_internal::StatementHandle handle =
      CreateStatementHandle();

  DescriptorHandle& desc_handle =
      handle.GetDescriptorHandle(DescriptorType::kIPD);

  JobStatistics job_statistics;
  JobQueryStatistics job_qry_statistics;
  std::vector<QueryParameter> query_params;
  TableFieldSchema f1;
  f1.type = "STRING";
  f1.precision = 20;
  f1.name = "param-name-1";
  f1.mode = "NULLABLE";

  std::map<std::string, std::string> named_query_params;
  named_query_params.insert({"param-name-1", "param-val-1"});
  auto status_record_or = ConstructStringQueryParameters(named_query_params);

  query_params = *status_record_or;

  job_qry_statistics.undeclared_query_parameters = query_params;
  job_statistics.job_query_stats = job_qry_statistics;

  StatusRecord ipd_res =
      StatementHandle::PopulateIpd(desc_handle, job_statistics);
  EXPECT_TRUE(ipd_res.ok());

  auto stmt_params = job_statistics.job_query_stats.undeclared_query_parameters;
  for (int i = 0; i < stmt_params.size(); i++) {
    auto const& res = stmt_params[i];
    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).type_name,
              res.parameter_type.type);
    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).name, res.name);

    StatusRecordOr<SQLSMALLINT> type_status_record =
        GetSQLDataType(res.parameter_type.type);
    EXPECT_EQ(desc_handle.GetDescriptorRecord(i + 1).concise_type,
              *type_status_record);
  }
}

TEST(CloseCursor, DoNothingCursorisnotopen) {
  StatementHandle handle = CreateStatementHandle();

  handle.CloseCursor();

  EXPECT_EQ(StmtStates::kStatementNotPrepared, handle.GetStmtState());
  EXPECT_FALSE(handle.IsCursorOpen());
}

TEST(CloseCursor, CloseCursorAftersqlexecute) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  handle.SetStatementPrepared();

  handle.CloseCursor();

  EXPECT_EQ(StmtStates::kStatementPrepared, handle.GetStmtState());
  EXPECT_FALSE(handle.IsCursorOpen());
}

TEST(CloseCursor, CloseCursorAftersqlexecdirect) {
  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);

  handle.CloseCursor();

  EXPECT_EQ(StmtStates::kStatementNotPrepared, handle.GetStmtState());
  EXPECT_FALSE(handle.IsCursorOpen());
}

#if (!defined(_WIN32) || defined(_WIN64)) && !defined(NO_ARROW)
TEST(CloseCursor, ClearsHtapiReadStream) {
  using ::google::cloud::bigquery::storage::v1::ReadRowsResponse;

  StatementHandle handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  auto schema = arrow::schema({arrow::field("col1", arrow::int64())});
  handle.SetArrowSchema(schema);
  handle.SetReadRowsStream(
      google::cloud::mocks::MakeStreamRange<ReadRowsResponse>(
          {ReadRowsResponse{}}));
  handle.SetReadRowsIterator(handle.GetReadRowsStream()->begin());
  ASSERT_TRUE(handle.WasHtapiEnabled());
  ASSERT_TRUE(handle.GetReadRowsIterator().has_value());

  handle.CloseCursor();

  EXPECT_FALSE(handle.WasHtapiEnabled());
  EXPECT_FALSE(handle.GetReadRowsIterator().has_value());
  EXPECT_EQ(handle.GetArrowSchema(), nullptr);
}

TEST(SetResultSet, KeepsHtapiReadStreamForArrowResultSet) {
  using ::google::cloud::bigquery::storage::v1::ReadRowsResponse;

  StatementHandle handle = CreateStatementHandle();
  auto schema = arrow::schema({arrow::field("col1", arrow::int64())});
  handle.SetReadRowsStream(
      google::cloud::mocks::MakeStreamRange<ReadRowsResponse>(
          {ReadRowsResponse{}}));
  handle.SetReadRowsIterator(handle.GetReadRowsStream()->begin());

  ResultSet arrow_rs;
  arrow_rs.arrow_schema = schema;
  handle.SetResultSet(arrow_rs);

  EXPECT_TRUE(handle.WasHtapiEnabled());
  EXPECT_TRUE(handle.GetReadRowsIterator().has_value());
  EXPECT_EQ(handle.GetArrowSchema(), schema);
}

TEST(SetResultSet, ClearsHtapiReadStreamForNonArrowResultSet) {
  using ::google::cloud::bigquery::storage::v1::ReadRowsResponse;

  StatementHandle handle = CreateStatementHandle();
  auto schema = arrow::schema({arrow::field("col1", arrow::int64())});
  handle.SetArrowSchema(schema);
  handle.SetReadRowsStream(
      google::cloud::mocks::MakeStreamRange<ReadRowsResponse>(
          {ReadRowsResponse{}}));
  handle.SetReadRowsIterator(handle.GetReadRowsStream()->begin());
  ASSERT_TRUE(handle.WasHtapiEnabled());
  ASSERT_TRUE(handle.GetReadRowsIterator().has_value());

  ResultSet non_arrow_rs;
  handle.SetResultSet(non_arrow_rs);

  EXPECT_FALSE(handle.WasHtapiEnabled());
  EXPECT_FALSE(handle.GetReadRowsIterator().has_value());
  EXPECT_EQ(handle.GetArrowSchema(), nullptr);
}

TEST(SetReadRowsStream, ResetsReadRowsIterator) {
  using ::google::cloud::bigquery::storage::v1::ReadRowsResponse;

  StatementHandle handle = CreateStatementHandle();
  handle.SetReadRowsStream(
      google::cloud::mocks::MakeStreamRange<ReadRowsResponse>(
          {ReadRowsResponse{}}));
  handle.SetReadRowsIterator(handle.GetReadRowsStream()->begin());
  ASSERT_TRUE(handle.GetReadRowsIterator().has_value());

  handle.SetReadRowsStream(
      google::cloud::mocks::MakeStreamRange<ReadRowsResponse>(
          {ReadRowsResponse{}}));

  EXPECT_TRUE(handle.WasHtapiEnabled());
  EXPECT_FALSE(handle.GetReadRowsIterator().has_value());
}
#endif  // (!defined(_WIN32) || defined(_WIN64)) && !defined(NO_ARROW)

TEST(CancelOperation, Default) {
  StatementHandle handle;
  EXPECT_FALSE(handle.IsOperationCanceled());
}

TEST(CancelOperation, EnableCancellation) {
  StatementHandle handle;
  handle.EnableCancellation();
  EXPECT_TRUE(handle.IsOperationCanceled());
}

TEST(CancelOperation, DisableCancellation) {
  StatementHandle handle;
  handle.DisableCancellation();
  EXPECT_FALSE(handle.IsOperationCanceled());
}

TEST(BuildPrepareJobRequest, CreatesSessionWhenEnabledAndNotStarted) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["ENABLESESSION"] = "1";
  dsn_section["SESSIONLOCATION"] = "US";
  conn_handle.SetUp(dsn_section, "TestDSN");

  auto req = StatementHandle::BuildPrepareJobRequest(conn_handle, "SELECT 1");

  EXPECT_TRUE(req.configuration.query.create_session);
  EXPECT_EQ(req.job_reference.location, "US");
  EXPECT_TRUE(req.configuration.query.connection_properties.empty());
}

TEST(BuildPrepareJobRequest, AttachesSessionIdWhenEnabledAndStarted) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["ENABLESESSION"] = "1";
  conn_handle.SetUp(dsn_section, "TestDSN");
  conn_handle.SetSessionId("active-session-id");

  auto req = StatementHandle::BuildPrepareJobRequest(conn_handle, "SELECT 1");

  EXPECT_FALSE(req.configuration.query.create_session);
  ASSERT_EQ(req.configuration.query.connection_properties.size(), 1);
  EXPECT_EQ(req.configuration.query.connection_properties[0].key, "session_id");
  EXPECT_EQ(req.configuration.query.connection_properties[0].value,
            "active-session-id");
}

TEST(BuildPrepareJobRequest, DoesNotAttachSessionIdWhenSessionsDisabled) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["ENABLESESSION"] = "0";
  conn_handle.SetUp(dsn_section, "TestDSN");
  conn_handle.SetSessionId("stale-session-id");

  auto req = StatementHandle::BuildPrepareJobRequest(conn_handle, "SELECT 1");

  EXPECT_FALSE(req.configuration.query.create_session);
  EXPECT_TRUE(req.configuration.query.connection_properties.empty());
}

TEST(AsyncFutures, GettersReturnReferencesWithoutMoving) {
  StatementHandle handle;
  std::promise<StatusRecord> prepare_promise;
  std::promise<StatusRecord> execute_promise;
  std::promise<StatusRecord> exec_direct_promise;
  std::promise<StatusRecord> more_results_promise;

  handle.SetFuturePrepareQuery(prepare_promise.get_future());
  handle.SetFutureExecuteQuery(execute_promise.get_future());
  handle.SetFutureExecDirectQuery(exec_direct_promise.get_future());
  handle.SetFutureMoreResultsQuery(more_results_promise.get_future());

  EXPECT_EQ(&handle.GetPossibleFuturePrepareQuery(),
            &handle.GetPossibleFuturePrepareQuery());
  EXPECT_EQ(&handle.GetPossibleFutureExecuteQuery(),
            &handle.GetPossibleFutureExecuteQuery());
  EXPECT_EQ(&handle.GetPossibleFutureExecDirectQuery(),
            &handle.GetPossibleFutureExecDirectQuery());
  EXPECT_EQ(&handle.GetPossibleFutureMoreResults(),
            &handle.GetPossibleFutureMoreResults());

  ASSERT_TRUE(handle.GetPossibleFuturePrepareQuery().has_value());
  EXPECT_TRUE(handle.GetPossibleFuturePrepareQuery()->valid());
  ASSERT_TRUE(handle.GetPossibleFutureExecuteQuery().has_value());
  EXPECT_TRUE(handle.GetPossibleFutureExecuteQuery()->valid());
  ASSERT_TRUE(handle.GetPossibleFutureExecDirectQuery().has_value());
  EXPECT_TRUE(handle.GetPossibleFutureExecDirectQuery()->valid());
  ASSERT_TRUE(handle.GetPossibleFutureMoreResults().has_value());
  EXPECT_TRUE(handle.GetPossibleFutureMoreResults()->valid());
}

TEST(AsyncFutures, DestructorJoinsInFlightTaskBeforeDestroyingOtherMembers) {
  std::atomic<bool> worker_observed_intact_members{false};
  std::promise<void> worker_started;
  std::promise<void> allow_worker_finish;
  std::shared_future<void> finish_gate =
      allow_worker_finish.get_future().share();

  std::thread releaser;
  {
    auto handle = std::make_unique<StatementHandle>();
    handle->SetJobData("job-123", "SELECT");
    handle->GetPagingInfo().job_id = "job-123";
    handle->GetPagingInfo().page_token = "page-token-1";

    StatementHandle* raw_handle = handle.get();
    handle->SetFutureExecDirectQuery(std::async(
        std::launch::async, [&worker_started, &finish_gate,
                             &worker_observed_intact_members, raw_handle]() {
          worker_started.set_value();
          finish_gate.wait();
          auto job_data = raw_handle->GetNextJobData();
          bool intact =
              job_data.Ok() && job_data.GetValue().first == "job-123" &&
              raw_handle->GetPagingInfo().job_id == "job-123" &&
              raw_handle->GetPagingInfo().page_token == "page-token-1";
          worker_observed_intact_members.store(intact);
          return StatusRecord::Ok();
        }));

    worker_started.get_future().wait();
    // Unblock the worker shortly after ~StatementHandle() begins destroying
    // members; the futures must be destroyed first so they join before
    // job_data_ and paging_info_ are destroyed.
    releaser = std::thread([&allow_worker_finish]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      allow_worker_finish.set_value();
    });
  }
  releaser.join();
  EXPECT_TRUE(worker_observed_intact_members.load());
}

}  // namespace google::cloud::odbc_bq_driver_internal
