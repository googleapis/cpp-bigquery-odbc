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

#include "google/cloud/odbc/bq_driver/odbc_sql_requests.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_desc_attr.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_desc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_internal_commons.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_bulk_operations.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_execute_utils.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_transactions.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_type_utils.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_descriptor.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include <chrono>
#include <future>

namespace google::cloud::odbc_bq_driver {

using ::google::cloud::bigquery_v2_minimal_internal::Job;
using ::google::cloud::bigquery_v2_minimal_internal::PostQueryRequest;
using ::google::cloud::bigquery_v2_minimal_internal::QueryParameter;
using ::google::cloud::bigquery_v2_minimal_internal::QueryRequest;
using google::cloud::bigquery_v2_minimal_internal::TableReference;
using google::cloud::odbc_bq_driver::ToCharStr;
using google::cloud::odbc_bq_driver_internal::BeginTransactionIfNeeded;
using google::cloud::odbc_bq_driver_internal::CancelBQJob;
using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::ConstructBasicPostQueryRequest;
using google::cloud::odbc_bq_driver_internal::ConstructPositionalQueryParams;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorRecord;
using google::cloud::odbc_bq_driver_internal::DescriptorType;
using google::cloud::odbc_bq_driver_internal::DSResults;
using google::cloud::odbc_bq_driver_internal::ExecuteScript;
using google::cloud::odbc_bq_driver_internal::FetchBQData;
using google::cloud::odbc_bq_driver_internal::IntValueToOutputBufferResponse;
using google::cloud::odbc_bq_driver_internal::IsValidStringLength;
using google::cloud::odbc_bq_driver_internal::LogAndReturnCode;
using google::cloud::odbc_bq_driver_internal::PopulateScriptChildJobs;
using google::cloud::odbc_bq_driver_internal::ResultSet;
using google::cloud::odbc_bq_driver_internal::SQLAddInternal;
using google::cloud::odbc_bq_driver_internal::SqlCharToString;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::StmtStates;
using google::cloud::odbc_bq_driver_internal::StringValueToOutputBufferResponse;
using google::cloud::odbc_bq_driver_internal::TranslateOdbcEscapeSequences;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;

namespace {

bool IsAsyncFutureRunning(
    std::optional<std::future<StatusRecord>> const& future_query) {
  return future_query.has_value() && future_query->valid() &&
         future_query->wait_for(std::chrono::seconds(0)) !=
             std::future_status::ready;
}

// Check if previous prepare operation is still executing, if so do the
// following: 1) If the operation wasn't canceled then
//    a) Complete the execution of the prepare future.
//    b) Return the result from future.
// 2) If the operation was canceled then return the cancel state.
SQLRETURN HandleAsyncPrepare(StatementHandle& handle_ref) {
  // Just a precautionary check so we don't rely on the caller.
  if (handle_ref.GetStmtState() != StmtStates::kStatementAsyncPrepare) {
    // Nothing to do.
    return SQL_SUCCESS;
  }
  auto& future_query = handle_ref.GetPossibleFuturePrepareQuery();
  if (!handle_ref.IsOperationCanceled()) {
    if (future_query.has_value() && future_query->valid()) {
      std::future_status fut_status =
          future_query->wait_for(std::chrono::seconds(0));
      if (fut_status == std::future_status::ready) {
        auto status = future_query->get();
        // Once the prepare future is executed, reset it regardless of status so
        // we don't try to run it again.
        handle_ref.SetNullFuturePrepareQuery();
        if (status.ok()) {
          handle_ref.SetStmtState(StmtStates::kStatementPrepared);
          // The states set through `SetStmtState` can be updated.
          // SetStatementPrepared() persists the info that the stmt was
          // prepared.
          handle_ref.SetStatementPrepared();
        } else {
          // Reset the state to not prepared so it can be executed again.
          handle_ref.SetStmtState(StmtStates::kStatementNotPrepared);
        }
        return LogAndReturnCode(handle_ref, status);
      }
      // return that we are still executing
      return SQL_STILL_EXECUTING;
    }
    // If for any reason we don't have a valid future and we have async
    // execution enabled then this is an error. We also reset the statement
    // prepare state.
    handle_ref.SetNullFuturePrepareQuery();
    handle_ref.SetStmtState(StmtStates::kStatementNotPrepared);
    auto status_record =
        StatusRecord{SQLStates::k_HY000(),
                     "Internal error: cannot prepare query asynchronously"};
    LOG(ERROR) << "HandleAsyncPrepare::" << status_record.message;
    return LogAndReturnCode(handle_ref, status_record);
  }
  // User has requested cancellation of an ongoing prepare operation.
  // Keep reporting SQL_STILL_EXECUTING until the worker finishes so we do not
  // mutate statement state or allow teardown while the worker is active.
  if (IsAsyncFutureRunning(future_query)) {
    return SQL_STILL_EXECUTING;
  }
  handle_ref.SetNullFuturePrepareQuery();
  // We disable cancellation and reset the statement prepare state so
  // subsequent prepare requests can be processed.
  handle_ref.DisableCancellation();
  handle_ref.SetStmtState(StmtStates::kStatementNotPrepared);
  // For current prepare request, return operation canceled.
  auto status_record = StatusRecord{SQLStates::k_HY008(), "Operation canceled"};
  LOG(ERROR) << "HandleAsyncPrepare::" << status_record.message;
  return LogAndReturnCode(handle_ref, status_record);
}

// Handles async execution assuming that the operation wasn't cancelled.
// Note that we are handling both SQL_ASYNC_ENABLE_ON and SQL_ASYNC_ENABLE_OFF
// because SQL_ATTR_ASYNC_ENABLE can be updated after the first call to
// SQLExecDirect
SQLRETURN HandleAsyncExecDirect(StatementHandle& stmt_handle,
                                SQLULEN async_enable) {
  auto& future_query = stmt_handle.GetPossibleFutureExecDirectQuery();
  // If for any reason we don't have a valid future here, reset the statement
  // state to `kStatementNotPrepared` so subsequent execute operations can be
  // processed again.
  if (!future_query.has_value() || !future_query->valid()) {
    stmt_handle.SetNullFutureExecDirectQuery();
    stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);
    auto status_record =
        StatusRecord{SQLStates::k_HY000(),
                     "Internal error: cannot execute query asynchronously"};
    LOG(ERROR) << "HandleAsyncExecDirect::" << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }
  if (async_enable == SQL_ASYNC_ENABLE_ON &&
      IsAsyncFutureRunning(future_query)) {
    // return that we are still executing
    return SQL_STILL_EXECUTING;
  }
  // Future is ready (or SQL_ASYNC_ENABLE_OFF was set after launching async, so
  // wait synchronously for completion).
  StatusRecord execute_status = future_query->get();
  stmt_handle.SetNullFutureExecDirectQuery();
  SQLRETURN rc = LogAndReturnCode(stmt_handle, execute_status);
  if (rc == SQL_ERROR) {
    // Reset the state to not prepared so it can be executed again.
    stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);
  }
  return rc;
}

// Check if previous execute operation is still executing, if so do the
// following: 1) If the operation wasn't canceled then
//    a) Complete the execution of the execute future.
//    b) Return the result from future.
// 2) If the operation was canceled then return the cancel state.
SQLRETURN HandleAsyncExecute(StatementHandle& handle_ref) {
  auto& future_query = handle_ref.GetPossibleFutureExecuteQuery();
  // Just a precautionary validation so we don't rely on the callers
  // good behavior.
  if (!future_query.has_value() &&
      handle_ref.GetStmtState() != StmtStates::kStatementAsyncExecute) {
    // Nothing to do.
    return SQL_SUCCESS;
  }
  if (!handle_ref.IsOperationCanceled()) {
    if (future_query.has_value() && future_query->valid()) {
      std::future_status fut_status =
          future_query->wait_for(std::chrono::seconds(0));
      if (fut_status == std::future_status::ready) {
        auto status = future_query->get();
        // Once the execute future is executed, reset it regardless of status so
        // we don't try to execute it again.
        handle_ref.SetNullFutureExecuteQuery();
        SQLRETURN rc = LogAndReturnCode(handle_ref, status);
        if (rc == SQL_ERROR) {
          // Reset the state to prepared so it can be executed again in future
          // requests synchronously or asynchronously.
          handle_ref.SetStmtState(StmtStates::kStatementPrepared);
        }
        return rc;
      }
      // return that we are still executing
      return SQL_STILL_EXECUTING;
    }
    // If for any reason we don't have a valid future and we have async
    // execution enabled then this is an error. We also reset the statement
    // execute state to be prepared so subsequent execute operations
    // can be processed again.
    handle_ref.SetNullFutureExecuteQuery();
    handle_ref.SetStmtState(StmtStates::kStatementPrepared);
    auto status_record =
        StatusRecord{SQLStates::k_HY000(),
                     "Internal error: cannot execute query asynchronously"};
    LOG(ERROR) << "HandleAsyncExecute::" << status_record.message;
    return LogAndReturnCode(handle_ref, status_record);
  }
  // User has requested cancellation of an ongoing execute operation.
  // Keep reporting SQL_STILL_EXECUTING until the worker finishes so we do not
  // mutate statement state or allow teardown while the worker is active.
  if (IsAsyncFutureRunning(future_query)) {
    return SQL_STILL_EXECUTING;
  }
  handle_ref.SetNullFutureExecuteQuery();
  // We disable cancellation and reset the statement execute state so
  // subsequent execute requests can be processed.
  handle_ref.DisableCancellation();
  handle_ref.SetStmtState(StmtStates::kStatementPrepared);
  // For current execute request, return operation canceled.
  auto status_record = StatusRecord{SQLStates::k_HY008(), "Operation canceled"};
  LOG(ERROR) << "HandleAsyncExecute::" << status_record.message;
  return LogAndReturnCode(handle_ref, status_record);
}

// Helper function to process DSResults and apply SQL_ATTR_MAX_ROWS truncation.
StatusRecordOr<ResultSet> ProcessQueryResultsWithMaxRows(
    StatementHandle& stmt_handle, DSResults const& query_results) {
  auto rs_status_record_or = ProcessQueryResults(query_results);
  if (!rs_status_record_or) {
    return rs_status_record_or.GetStatusRecord();
  }
  auto max_rows_status = stmt_handle.GetAttribute(SQL_ATTR_MAX_ROWS);
  if (!max_rows_status) {
    return max_rows_status.GetStatusRecord();
  }
  SQLULEN max_rows = *max_rows_status;
  ResultSet result_set = std::move(*rs_status_record_or);
  if (max_rows > 0 && max_rows < result_set.rows.size()) {
    result_set.rows.erase(result_set.rows.begin() + max_rows,
                          result_set.rows.end());
  }
  return result_set;
}

// @brief This function synchronously processes current execute requests
// assuming PrepareQuery was called
// @param stmt_handle The statement handle
// @param failure_state The state which should be set if there is any failure.
StatusRecord ActuallyProcessExecute(StatementHandle& stmt_handle,
                                    StmtStates failure_state,
                                    bool is_data_buff_req = false) {
  stmt_handle.SetStmtState(StmtStates::kStatementStillExecuting);

  ConnectionHandle& conn_handle = *(stmt_handle.GetConnectionHandle());
  std::string query_str = stmt_handle.GetQueryString();

  // Retrieve query timeout
  auto query_timeout_status = stmt_handle.GetAttribute(SQL_ATTR_QUERY_TIMEOUT);
  if (!query_timeout_status) {
    LOG(ERROR) << "ActuallyProcessExecute::GetAttribute::"
               << query_timeout_status.GetStatusRecord().message;
    return query_timeout_status.GetStatusRecord();
  }
  int query_timeout = *query_timeout_status;

  std::string location;
  std::string statement_type;
  auto prepared_job = stmt_handle.GetPreparedJob();
  if (prepared_job.has_value()) {
    location = prepared_job->job_reference.location;
    statement_type = prepared_job->statistics.job_query_stats.statement_type;
  } else {
    location = conn_handle.GetDsn().session_location;
  }

  // We assume that the dry run job would detect the `location` properly.
  // The execution utils `FetchBQData` and others will use it through the
  // `PostQueryRequest`. `SetPostQueryRequest` called subsequently caches it in
  // the statement_handle, so it will can be used for next pages as well.
  std::vector<QueryParameter> basic_query_params =
      stmt_handle.GetQueryParameters();
  DescriptorHandle& apd = stmt_handle.GetDescriptorHandle(DescriptorType::kAPD);
  DescriptorHandle& ipd = stmt_handle.GetDescriptorHandle(DescriptorType::kIPD);

  SQLULEN array_size =
      basic_query_params.empty() ? 1 : apd.GetHeaderRecord().array_size;
  if (array_size == 0) array_size = 1;
  SQLULEN* rows_processed_ptr = ipd.GetHeaderRecord().rows_processed_ptr;
  SQLUSMALLINT* param_status_ptr = ipd.GetHeaderRecord().array_status_ptr;
  if (rows_processed_ptr) *rows_processed_ptr = 0;

  std::string sub_statement_type;
  StatusRecordOr<DSResults> ds_status_record_or;
  std::int64_t total_dml_affected_rows = 0;

  bool has_errors = false;
  bool any_success = false;
  StatusRecord last_error;
  DSResults combined_ds_results;
  PostQueryRequest post_request;

  for (SQLULEN i = 0; i < array_size; i++) {
    // We assume that the dry run job would detect the `location` properly.
    // The execution utils `FetchBQData` and others will use it through the
    // `PostQueryRequest`. `SetPostQueryRequest` called subsequently caches it
    // in the statement_handle, so it will can be used for next pages as well.
    post_request = ConstructBasicPostQueryRequest(conn_handle, query_str,
                                                  query_timeout, location);
    std::vector<QueryParameter> query_params = basic_query_params;
    if (!query_params.empty()) {
      StatusRecord status = ConstructPositionalQueryParams(
          apd, ipd, query_params, is_data_buff_req, i);
      if (!status.ok()) {
        LOG(ERROR) << "ActuallyProcessExecute::ConstructPositionalQueryParams::"
                   << status.message;
        if (param_status_ptr) param_status_ptr[i] = SQL_PARAM_ERROR;
        if (rows_processed_ptr) *rows_processed_ptr = i + 1;
        has_errors = true;
        last_error = status;
        continue;
      }

      QueryRequest query_request = post_request.query_request();
      query_request.set_query_parameters(query_params);

      // Generate a unique requestId to bypass BigQuery's job deduplication
      // when executing the exact same query with different parameters in a
      // tight loop.
      std::string unique_req_id =
          "odbc_batch_" +
          std::to_string(
              std::chrono::system_clock::now().time_since_epoch().count()) +
          "_" + std::to_string(i);
      query_request.set_request_id(unique_req_id);

      post_request.set_query_request(query_request);
    }
    stmt_handle.SetPostQueryRequest(post_request);

    // Execute the script or fetch data based on statement type
    if (statement_type == "SCRIPT") {
      ds_status_record_or = ExecuteScript(stmt_handle, post_request);
    } else if (!prepared_job.has_value() || statement_type == "SELECT") {
      // It doesn't make sense to read from HTAPI if it is not a select
      // statement. We get an error otherwise:
      // "Cannot set destination table in jobs with DDL statements"
      ds_status_record_or = FetchBQData(stmt_handle, post_request, true);
    } else {
      ds_status_record_or = FetchBQData(stmt_handle, post_request);
    }

    if (!ds_status_record_or) {
      LOG(ERROR) << "ActuallyProcessExecute::FetchBQData:: "
                 << ds_status_record_or.GetStatusRecord().message;
      if (param_status_ptr) param_status_ptr[i] = SQL_PARAM_ERROR;
      if (rows_processed_ptr) *rows_processed_ptr = i + 1;
      has_errors = true;
      last_error = ds_status_record_or.GetStatusRecord();
      continue;
    }

    any_success = true;
    combined_ds_results = *ds_status_record_or;
    if (param_status_ptr) param_status_ptr[i] = SQL_PARAM_SUCCESS;
    if (rows_processed_ptr) *rows_processed_ptr = i + 1;
    total_dml_affected_rows += ds_status_record_or->num_dml_affected_rows;
  }

  if (!any_success && has_errors) {
    stmt_handle.SetStmtState(failure_state);
    return last_error;
  }

  combined_ds_results.num_dml_affected_rows = total_dml_affected_rows;
  stmt_handle.SetDSResults(combined_ds_results);

  if (statement_type.empty() && stmt_handle.GetPreparedJob().has_value()) {
    statement_type =
        stmt_handle.GetPreparedJob()->statistics.job_query_stats.statement_type;
  }

  if (statement_type == "SCRIPT" && !stmt_handle.HasJobData()) {
    StatusRecord script_status =
        PopulateScriptChildJobs(stmt_handle, combined_ds_results, post_request);
    if (!script_status.ok()) {
      stmt_handle.SetStmtState(failure_state);
      LOG(ERROR) << "ActuallyProcessExecute::PopulateScriptChildJobs:: "
                 << script_status.message;
      return script_status;
    }
  }

  // If the statement was a script, retrieve sub-statement type
  if (statement_type == "SCRIPT" && stmt_handle.HasJobData()) {
    auto job_status = stmt_handle.GetNextJobData();
    if (!job_status.Ok()) {
      LOG(ERROR) << "ActuallyProcessExecute:: "
                 << job_status.GetStatusRecord().message;
      return job_status.GetStatusRecord();
    }
    sub_statement_type = job_status.GetValue().second;
  }

  // Process DSResults into a ResultSet with MAX_ROWS applied
  auto rs_status_record_or =
      ProcessQueryResultsWithMaxRows(stmt_handle, combined_ds_results);
  if (!rs_status_record_or) {
    stmt_handle.SetStmtState(failure_state);
    LOG(ERROR) << "ActuallyProcessExecute::ProcessQueryResultsWithMaxRows::"
               << rs_status_record_or.GetStatusRecord().message;
    return rs_status_record_or.GetStatusRecord();
  }
  ResultSet& result_set = *rs_status_record_or;

  // Determine execution state based on statement type
  if (statement_type == "SELECT" ||
      (statement_type == "SCRIPT" && sub_statement_type == "SELECT")) {
    stmt_handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
    stmt_handle.SetResultSet(result_set);
  } else {
    stmt_handle.GetDescriptorHandle(DescriptorType::kIRD)
        .UnbindAllDescriptorRecordsFrom(0);
    if ((statement_type == "UPDATE" || statement_type == "INSERT" ||
         statement_type == "DELETE" || statement_type == "MERGE") &&
        combined_ds_results.num_dml_affected_rows == 0) {
      stmt_handle.SetStmtState(StmtStates::kStatementExecutedWithoutRs);
      // Note: The message is not supposed to be propagated to the application
      // in case of SQL_NO_DATA
      LOG(WARNING) << "ActuallyProcessExecute::No data found";
      return StatusRecord{SQLStates::k_SQL_NO_DATA(), "No data found"};
    }
    stmt_handle.SetStmtState(StmtStates::kStatementExecutedWithoutRs);
  }

  if (has_errors) {
    return StatusRecord{SQLStates::k_01S01(), "Error in row"};
  }
  return StatusRecord::Ok();
}

// This function synchronously processes current SQLExecDirect requests.
StatusRecord ActuallyProcessExecDirect(StatementHandle& stmt_handle) {
  stmt_handle.SetStmtState(StmtStates::kStatementStillExecuting);

  std::string query_str = stmt_handle.GetQueryString();
  auto noscan_attr = stmt_handle.GetAttribute(SQL_ATTR_NOSCAN);
  if (!noscan_attr || *noscan_attr != SQL_NOSCAN_ON) {
    query_str = TranslateOdbcEscapeSequences(query_str);
    stmt_handle.SetQueryString(query_str);
  }
  ConnectionHandle& conn_handle = *(stmt_handle.GetConnectionHandle());

  // For queries without bound positional parameters, bypass the PrepareQuery
  // dry run to save an extra round-trip to BigQuery. We start an explicit
  // transaction if needed, clear any prior prepared state and descriptors, and
  // execute directly via FetchBQData (which populates the statement handle on
  // completion). For parameterized queries, PrepareQuery is still required to
  // resolve parameter types and descriptors from the dry run.
  bool has_bound_params = stmt_handle.GetDescriptorHandle(DescriptorType::kAPD)
                              .HasDescriptorRecord(1);

  if (!has_bound_params) {
    StatusRecord transaction_status = BeginTransactionIfNeeded(conn_handle);
    if (!transaction_status.ok()) {
      LOG(ERROR) << "ActuallyProcessExecDirect::BeginTransactionIfNeeded:: "
                 << transaction_status.message;
      return transaction_status;
    }
    stmt_handle.SetNullPreparedJob();
    stmt_handle.SetQueryParameters({});
    stmt_handle.GetDescriptorHandle(DescriptorType::kIPD)
        .ClearDescriptorRecordsMap();
    stmt_handle.GetDescriptorHandle(DescriptorType::kIRD)
        .UnbindAllDescriptorRecordsFrom(0);
  } else {
    StatusRecord prepare_status = stmt_handle.PrepareQuery(query_str);
    if (!prepare_status.ok()) {
      LOG(ERROR) << "ActuallyProcessExecDirect::PrepareQuery:: "
                 << prepare_status.message;
      return prepare_status;
    }
  }

  return ActuallyProcessExecute(stmt_handle, StmtStates::kStatementNotPrepared);
}

SQLRETURN HandleAsyncGetResults(StatementHandle& stmt_handle,
                                SQLULEN async_enable) {
  auto& future_query = stmt_handle.GetPossibleFutureMoreResults();
  // If for any reason we don't have a valid future here, reset the statement
  // state so subsequent fetch operations can proceed.
  if (!future_query.has_value() || !future_query->valid()) {
    stmt_handle.SetNullFutureMoreResultsQuery();
    stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);
    auto status_record =
        StatusRecord{SQLStates::k_HY000(),
                     "Internal error: cannot execute query asynchronously"};
    LOG(ERROR) << "HandleAsyncGetResults:: " << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }
  if (async_enable == SQL_ASYNC_ENABLE_ON &&
      IsAsyncFutureRunning(future_query)) {
    // return that we are still executing
    return SQL_STILL_EXECUTING;
  }
  // Future is ready (or SQL_ASYNC_ENABLE_OFF was set after launching async, so
  // wait synchronously for completion).
  StatusRecord execute_status = future_query->get();

  stmt_handle.SetNullFutureMoreResultsQuery();  // Clean up after execution
  if (!execute_status.ok()) {
    // Reset the state to not prepared so it can be executed again.
    LOG(ERROR) << "HandleAsyncGetResults::GetPossibleFutureMoreResults:: "
               << execute_status.message;
    stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);
  }
  return LogAndReturnCode(stmt_handle, execute_status);
}

StatusRecord ActuallyGetMoreResults(StatementHandle& stmt_handle) {
  stmt_handle.SetStmtState(StmtStates::kStatementStillExecuting);

  // Get connection handle.
  ConnectionHandle& conn_handle = *(stmt_handle.GetConnectionHandle());

  if (!stmt_handle.HasJobData()) {
    stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);
    LOG(ERROR) << "ActuallyGetMoreResults:: No more result sets available";
    return StatusRecord{SQLStates::k_HY000(), "No more result sets available"};
  }

  // Retrieve job data (job ID and statement type).
  auto job_status = stmt_handle.GetNextJobData();
  if (!job_status.Ok()) {
    return job_status.GetStatusRecord();
  }
  auto [job_id, statement_type] = job_status.GetValue();

  // Fetch query results from BigQuery.
  Options options;
  std::chrono::milliseconds job_timeout(100000);
  auto ds_status_record_or = conn_handle.GetClient()->GetAllQueryResults(
      conn_handle.GetDsn().catalog, job_id, "", job_timeout, options);

  if (!ds_status_record_or) {
    LOG(ERROR) << "ActuallyGetMoreResults:: No more result sets available";
    return ds_status_record_or.GetStatusRecord();
  }

  // Prepare results.
  DSResults results;
  results.data_source_results = *ds_status_record_or;

  // Assign affected row count based on statement type.
  if (statement_type == "INSERT" || statement_type == "UPDATE" ||
      statement_type == "DELETE") {
    results.num_dml_affected_rows = ds_status_record_or->num_dml_affected_rows;
  }

  stmt_handle.SetDSResults(results);

  // Process query results into a result set with MAX_ROWS applied.
  auto rs_status_record_or =
      ProcessQueryResultsWithMaxRows(stmt_handle, results);
  if (!rs_status_record_or || statement_type != "SELECT") {
    stmt_handle.SetStmtState(StmtStates::kStatementExecutedWithoutRs);
  } else {
    stmt_handle.SetResultSet(std::move(*rs_status_record_or));
    stmt_handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  }

  // Unbind previous descriptor records and populate IRD.
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.UnbindAllDescriptorRecordsFrom(0);

  // TODO(b/413273776): Handle PopulateIrd call in SQLMoreResults
  TableReference table_fields;
  StatementHandle::PopulateIrd(ird, ds_status_record_or->schema, table_fields);

  return StatusRecord::Ok();
}

}  // namespace

SQLSMALLINT GetLengthForSeconds(SQLSMALLINT parameter_type,
                                SQLSMALLINT decimal_digits) {
  switch (parameter_type) {
    case SQL_TYPE_TIME:
    case SQL_INTERVAL_HOUR_TO_SECOND:
      return (decimal_digits == 0) ? 8 : 9 + decimal_digits;
    case SQL_TYPE_TIMESTAMP:
      return (decimal_digits == 0) ? 19 : 20 + decimal_digits;
    case SQL_INTERVAL_SECOND:
      return (decimal_digits == 0) ? 2 : 3 + decimal_digits;
    case SQL_INTERVAL_DAY_TO_SECOND:
      return (decimal_digits == 0) ? 11 : 12 + decimal_digits;
    case SQL_INTERVAL_MINUTE_TO_SECOND:
      return (decimal_digits == 0) ? 5 : 6 + decimal_digits;
    default:
      return 0;
  }
}

StatusRecord ConfigureIpdRecord(DescriptorRecord& record,
                                SQLSMALLINT parameter_type, SQLULEN column_size,
                                SQLSMALLINT decimal_digits) {
  auto status_record = StatusRecord::Ok();
  switch (parameter_type) {
    case SQL_CHAR:
    case SQL_VARCHAR:
    case SQL_BINARY:
    case SQL_VARBINARY:
    case SQL_LONGVARBINARY: {
      record.precision = 0;
      record.length = column_size;
      record.datetime_interval_precision = 0;
      break;
    }

    case SQL_LONGVARCHAR:
    case SQL_WVARCHAR:
    case SQL_WLONGVARCHAR:
    case SQL_WCHAR: {
      record.precision = kPrecisionUnchanged;
      record.datetime_interval_precision = 0;
      record.length = column_size;
      break;
    }
    case SQL_DECIMAL:
    case SQL_NUMERIC: {
      record.precision = column_size;
      record.scale = decimal_digits;
      record.length = column_size;
      record.datetime_interval_precision = 0;
      break;
    }
    case SQL_BIT:
    case SQL_TINYINT:
    case SQL_SMALLINT:
    case SQL_INTEGER:
    case SQL_BIGINT: {
      record.precision = kPrecisionUnchanged;
      record.datetime_interval_precision = 0;
      break;
    }
    case SQL_TYPE_DATE: {
      record.datetime_interval_precision = 0;
      break;
    }

    case SQL_TYPE_TIME:
    case SQL_TYPE_TIMESTAMP: {
      record.precision = decimal_digits;
      record.scale = 0;
      record.datetime_interval_precision = 0;
      record.length = GetLengthForSeconds(parameter_type, decimal_digits);
      break;
    }
    case SQL_INTERVAL_SECOND:
    case SQL_INTERVAL_DAY_TO_SECOND:
    case SQL_INTERVAL_HOUR_TO_SECOND:
    case SQL_INTERVAL_MINUTE_TO_SECOND: {
      record.precision = decimal_digits;
      record.scale = kScaleUnchanged;
      record.length = GetLengthForSeconds(parameter_type, decimal_digits);
      break;
    }

    case SQL_INTERVAL_MONTH:
    case SQL_INTERVAL_HOUR:
    case SQL_INTERVAL_YEAR:
    case SQL_INTERVAL_YEAR_TO_MONTH:
    case SQL_INTERVAL_DAY:
    case SQL_INTERVAL_MINUTE:
    case SQL_INTERVAL_DAY_TO_HOUR:
    case SQL_INTERVAL_DAY_TO_MINUTE:
    case SQL_INTERVAL_HOUR_TO_MINUTE: {
      record.scale = kScaleUnchanged;
      break;
    }
    default:
      break;
  }
  return status_record;
}

SQLRETURN SQLBindParameterInternal(
    SQLHSTMT statement_handle, SQLUSMALLINT parameter_number,
    SQLSMALLINT input_output_type, SQLSMALLINT value_type,
    SQLSMALLINT parameter_type, SQLULEN column_size, SQLSMALLINT decimal_digits,
    SQLPOINTER parameter_value_ptr, SQLLEN buffer_length,
    SQLLEN* str_len_or_ind_ptr) {
  LOG(INFO) << "SQLBindParameterInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLBindParameter::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle* handle = *handle_result;

  if (parameter_number < 1) {
    StatusRecord status_record = {SQLStates::k_07009(),
                                  "Invalid descriptor index"};
    LOG(ERROR) << "SQLBindParameter:: " << status_record.message;
    return LogAndReturnCode(*handle, status_record);
  }

  if (buffer_length < 0) {
    StatusRecord status_record = {SQLStates::k_HY090(),
                                  "Invalid buffer length"};
    LOG(ERROR) << "SQLBindParameter:: " << status_record.message;
    return LogAndReturnCode(*handle, status_record);
  }

  // Before proceeding with further processing,
  // change the statement states if we have a data-at-execution
  // parameter. Here we only change the statement states so we can execute
  // any cancel operation properly. This state change should
  // ideally be done by SQLParamData but its not
  // implemented yet. The implementation of those functions would take care of
  // any changes to SQLBindParameter based on these states.
  //
  // TODO(b/308656307, b/308655631): Move this to SQLParamData and SQLPutData
  // when they are implemented and replace the statement here with calls to
  // SQLParamData and SQLPutData where applicable.
  if (parameter_value_ptr) {
    auto param_value = reinterpret_cast<size_t>(parameter_value_ptr);
    auto data_at_exec = static_cast<SQLINTEGER>(param_value);
    if (data_at_exec == SQL_DATA_AT_EXEC) {
      handle->SetStmtState(StmtStates::kNeedsParams);
    }
  }

  DescriptorHandle& apd = handle->GetDescriptorHandle(DescriptorType::kAPD);
  DescriptorHandle& ipd = handle->GetDescriptorHandle(DescriptorType::kIPD);

  // Using temporary descriptor records to guard against partially update
  // descriptor record
  DescriptorRecord temp_apd_record;
  if (apd.HasDescriptorRecord(parameter_number)) {
    temp_apd_record = apd.GetDescriptorRecord(parameter_number);
  }
  DescriptorRecord temp_ipd_record;
  if (apd.HasDescriptorRecord(parameter_number)) {
    temp_ipd_record = ipd.GetDescriptorRecord(parameter_number);
  }

  StatusRecord status_record =
      temp_ipd_record.SetParameterType(input_output_type);
  if (!status_record.ok()) {
    return LogAndReturnCode(*handle, status_record);
  }

  status_record = temp_apd_record.SetConciseType(value_type, apd.GetType());
  if (!status_record.ok()) {
    return LogAndReturnCode(*handle, status_record);
  }

  status_record = temp_ipd_record.SetConciseType(parameter_type, ipd.GetType());
  if (!status_record.ok()) {
    return LogAndReturnCode(*handle, status_record);
  }

  auto ipd_rec_status = ConfigureIpdRecord(temp_ipd_record, parameter_type,
                                           column_size, decimal_digits);
  if (!ipd_rec_status.ok()) {
    LOG(ERROR) << "SQLBindParameter::ConfigureIpdRecord: IPD descriptor setup "
                  "failed (invalid or unsupported SQL type)";
    return LogAndReturnCode(*handle, ipd_rec_status);
  }

  temp_apd_record.data_ptr = parameter_value_ptr;
  temp_apd_record.octet_length = buffer_length;
  temp_apd_record.octet_length_ptr = str_len_or_ind_ptr;
  temp_apd_record.indicator_ptr = str_len_or_ind_ptr;
  temp_apd_record.is_data_null = false;

  apd.BindNewDescriptorRecord(parameter_number, temp_apd_record);
  ipd.BindNewDescriptorRecord(parameter_number, temp_ipd_record);

  return SQL_SUCCESS;
}

SQLRETURN SQLDescribeParamInternal(SQLHSTMT statement_handle,
                                   SQLUSMALLINT parameter_number,
                                   SQLSMALLINT* data_type_ptr,
                                   SQLULEN* parameter_size_ptr,
                                   SQLSMALLINT* decimal_digits_ptr,
                                   SQLSMALLINT* nullable_ptr) {
  LOG(INFO) << "SQLDescribeParamInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLDescribeParam::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  if (handle.GetStmtState() == StmtStates::kStatementNotPrepared) {
    StatusRecord status_record = {
        SQLStates::k_HY010(),
        "Function sequence error - statement is not prepared"};
    LOG(ERROR) << "SQLDescribeParam:: " << status_record.message;
    return LogAndReturnCode(handle, status_record);
  }

  if (parameter_number < 1) {
    StatusRecord status_record = {SQLStates::k_07009(),
                                  "Invalid descriptor index"};
    LOG(ERROR) << "SQLDescribeParam:: " << status_record.message;
    handle.GetDiagnostics().AddStatusRecord(status_record);
    return status_record.CalculateReturnCode();
  }

  DescriptorHandle& ipd = handle.GetDescriptorHandle(DescriptorType::kIPD);
  if (!ipd.HasDescriptorRecord(parameter_number)) {
    StatusRecord status_record = {
        SQLStates::k_07009(),
        "Invalid descriptor index - no parameter for such value"};
    LOG(ERROR) << "SQLDescribeParam:: " << status_record.message;
    return LogAndReturnCode(handle, status_record);
  }

  DescriptorRecord& desc_record = ipd.GetDescriptorRecord(parameter_number);

  IntValueToOutputBufferResponse<SQLSMALLINT, SQLSMALLINT>(
      desc_record.concise_type, data_type_ptr, nullptr);
  switch (desc_record.concise_type) {
    case SQL_NUMERIC:
    case SQL_DECIMAL:
    case SQL_INTEGER:
    case SQL_SMALLINT:
    case SQL_TINYINT:
    case SQL_BIGINT:
      IntValueToOutputBufferResponse<SQLSMALLINT, SQLSMALLINT>(
          desc_record.precision, parameter_size_ptr, nullptr);
      break;
    default:
      IntValueToOutputBufferResponse<SQLULEN, SQLSMALLINT>(
          desc_record.length, parameter_size_ptr, nullptr);
  }
  switch (desc_record.concise_type) {
    case SQL_TYPE_DATE:
    case SQL_TYPE_TIME:
    case SQL_TYPE_TIMESTAMP:
    case SQL_INTERVAL_SECOND:
    case SQL_INTERVAL_DAY_TO_SECOND:
    case SQL_INTERVAL_HOUR_TO_SECOND:
    case SQL_INTERVAL_MINUTE_TO_SECOND:
      IntValueToOutputBufferResponse<SQLSMALLINT, SQLSMALLINT>(
          desc_record.precision, decimal_digits_ptr, nullptr);
      break;
    case SQL_DECIMAL:
    case SQL_NUMERIC:
    case SQL_SMALLINT:
    case SQL_INTEGER:
    case SQL_BIGINT:
      IntValueToOutputBufferResponse<SQLSMALLINT, SQLSMALLINT>(
          desc_record.scale, decimal_digits_ptr, nullptr);
      break;
    default:
      *decimal_digits_ptr = 0;
  }
  IntValueToOutputBufferResponse<SQLSMALLINT, SQLSMALLINT>(
      desc_record.nullable, nullable_ptr, nullptr);

  return SQL_SUCCESS;
}

SQLRETURN SQLNumParamsInternal(SQLHSTMT statement_handle,
                               SQLSMALLINT* param_count) {
  LOG(INFO) << "SQLNumParamsInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLNumParams:ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  if (handle.GetStmtState() == StmtStates::kStatementNotPrepared) {
    StatusRecord status_record = {
        SQLStates::k_HY010(),
        "Function sequence error - statement is not prepared"};
    LOG(ERROR) << "SQLNumParams:: " << status_record.message;
    return LogAndReturnCode(handle, status_record);
  }

  return IntValueToOutputBufferResponse<SQLSMALLINT, SQLSMALLINT>(
      handle.GetParamCount(), param_count, nullptr);
}

SQLRETURN SQLPrepareInternal(SQLHSTMT statement_handle,
                             SQLCHAR* in_statement_text,
                             SQLINTEGER in_text_length) {
  LOG(INFO) << "SQLPrepareInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLPrepare::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  StatementHandle& handle_ref = *(*handle_result);

  if ((in_text_length < 1) && (in_text_length != SQL_NTS)) {
    StatusRecord status_record = {SQLStates::k_HY090(), "Invalid query length"};
    LOG(ERROR) << "SQLPrepare:: " << status_record.message;
    return LogAndReturnCode(handle_ref, status_record);
  }

  std::string query_str = ToCharStr(in_statement_text);
  if (query_str.empty()) {
    auto status_record =
        StatusRecord{SQLStates::k_HY000(), "Query text is null or empty"};
    LOG(ERROR) << "SQLPrepare:: " << status_record.message;
    return LogAndReturnCode(handle_ref, status_record);
  }

  StatusRecordOr<SQLULEN> async_enable_status =
      handle_ref.GetAttribute(SQL_ATTR_ASYNC_ENABLE);
  if (!async_enable_status) {
    LOG(ERROR) << "SQLPrepare::GetAttribute:: "
               << async_enable_status.GetStatusRecord().message;
    return LogAndReturnCode(handle_ref, async_enable_status.GetStatusRecord());
  }

  if (handle_ref.GetStmtState() == StmtStates::kStatementAsyncPrepare) {
    return HandleAsyncPrepare(handle_ref);
  }

  // Check if we have canceled a prepare operation that is completed,
  // If so do the following for any future prepare requests:
  //   1) Disable Cancellation
  //   2) Put the statement state to be not prepared.
  // For the the current prepare request
  //   1) Return success without preparing the query because user has
  // requested cancellation.
  // For more details please see the cancel design:
  // http://goto.google.com/odbc-sql-cancel-design
  if (handle_ref.IsOperationCanceled() &&
      handle_ref.GetStmtState() == StmtStates::kStatementPrepared) {
    // For any future prepare requests.
    handle_ref.DisableCancellation();
    handle_ref.SetStmtState(StmtStates::kStatementNotPrepared);
    // For current prepare request.
    return SQL_SUCCESS;
  }

  // Make this an asynchronous operation if the user has requested it
  // to be async.
  // TODO(b/400632420): Validate and compare SQLPrepare return status
  if (*async_enable_status == SQL_ASYNC_ENABLE_ON) {
    // Set statement state before launching worker to avoid racing on
    // stmt_state_. The worker only runs PrepareQuery; completion transitions
    // happen on the calling thread in HandleAsyncPrepare.
    handle_ref.SetStmtState(StmtStates::kStatementAsyncPrepare);
    std::future<StatusRecord> fut_prepare_query = std::async(
        std::launch::async,
        [&handle_ref](std::string const& query_str) {
          return handle_ref.PrepareQuery(query_str);
        },
        query_str);
    // Store the fut_prepare_query in statement handle.
    handle_ref.SetFuturePrepareQuery(std::move(fut_prepare_query));
    return SQL_STILL_EXECUTING;
  }

  StatusRecord status = handle_ref.PrepareQuery(query_str);
  handle_ref.SetStmtState(StmtStates::kStatementPrepared);
  // The states set through `SetStmtState` can be updated.
  // SetStatementPrepared() persists the info that the stmt was prepared.
  handle_ref.SetStatementPrepared();
  return LogAndReturnCode(handle_ref, status);
}

SQLRETURN SQLExecuteInternal(SQLHSTMT statement_handle) {
  LOG(INFO) << "SQLExecuteInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLExecute::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& stmt_handle = *(*handle_result);

  // Check if prepare is still executing from a previous async call,
  // if so first complete that.
  StatusRecordOr<SQLULEN> async_enable_status =
      stmt_handle.GetAttribute(SQL_ATTR_ASYNC_ENABLE);
  if (!async_enable_status) {
    LOG(ERROR) << "SQLExecute::GetAttribute:: "
               << async_enable_status.GetStatusRecord().message;
    return LogAndReturnCode(stmt_handle, async_enable_status.GetStatusRecord());
  }

  // Dispatch pending async execute polls by the stored future before reading
  // stmt_state_, since the worker updates stmt_state_ during execution.
  if (stmt_handle.GetPossibleFutureExecuteQuery().has_value()) {
    return HandleAsyncExecute(stmt_handle);
  }

  // Handle any asynchronous prepare request from previous operation.
  if (stmt_handle.GetStmtState() == StmtStates::kStatementAsyncPrepare) {
    SQLRETURN status = HandleAsyncPrepare(stmt_handle);
    // Only proceed to execute if prepare successfully executed.
    if (!SQL_SUCCEEDED(status)) {
      return status;
    }
  }

  // At this point, statement should be prepared regardless of sync or async
  // nature.
  if (stmt_handle.GetStmtState() == StmtStates::kStatementNotPrepared) {
    StatusRecord status_record = {
        SQLStates::k_HY010(),
        "Function sequence error - statement is not prepared"};
    LOG(ERROR) << "SQLExecute::GetAttribute:: " << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }

  // Now handle any asynchronous execute requests from previous operations
  // without an active future (e.g., error or cancellation cleanup).
  if (stmt_handle.GetStmtState() == StmtStates::kStatementAsyncExecute) {
    return HandleAsyncExecute(stmt_handle);
  }

  // At this point we are handling new  request for execute. It could sync or
  // async based on statement attribute SQL_ATTR_SYNC_ENABLE.
  if (!stmt_handle.IsOperationCanceled() &&
      stmt_handle.GetStmtState() == StmtStates::kStatementStillExecuting) {
    StatusRecord status_record = {
        SQLStates::k_HY010(),
        "Function sequence error - statement is still executing"};
    LOG(ERROR) << "SQLExecute:: " << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }

  if (stmt_handle.GetStmtState() == StmtStates::kStatementExecutedWithRs) {
    StatusRecord status_record = {
        SQLStates::k_HY010(),
        "Function sequence error - statement has already executed"};
    LOG(ERROR) << "SQLExecute:: " << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }

  // Check if we have previously canceled an onngoing execute operation request,
  // If so do the following for any future execute requests:
  //   1) Disable Cancellation
  //   2) Put the statement state to be in prepared state so any future requests
  //   can be executed.
  // For the the current execute request
  //   1) Return success without executing the query because user has
  //      requested cancellation.
  // For more details please see the cancel design:
  // http://goto.google.com/odbc-sql-cancel-design
  if (stmt_handle.IsOperationCanceled() &&
      stmt_handle.GetStmtState() == StmtStates::kStatementStillExecuting) {
    // For any future execute requests.
    stmt_handle.DisableCancellation();
    stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
    // For current execution, return without executing the request since
    // user has cancelled it. Additionally, check if there is any jobs we need
    // to cancel on the server.
    if (stmt_handle.GetPreparedJob().has_value()) {
      std::string job_status =
          stmt_handle.GetPreparedJob().value().status.state;
      // We can only cancel running or pending jobs on the server.
      StatusRecordOr<Job> server_cancel_status = StatusRecord::Ok();
      if (job_status != "DONE") {
        // 1) We have a ongoing job to cancel.
        std::string prepared_job_id =
            stmt_handle.GetPreparedJob().value().job_reference.job_id;
        ConnectionHandle& conn_handle = *(stmt_handle.GetConnectionHandle());
        // 2) Cancel the BQ Job on the server.
        server_cancel_status = CancelBQJob(conn_handle, prepared_job_id);
      }
      // 3) Since we canceled the job set the prepared job to null. This is
      // done regardless of whether cancel is complete or not. User has
      // requested cancellation of this job. This should never be run again.
      stmt_handle.SetNullPreparedJob();
      return LogAndReturnCode(stmt_handle,
                              server_cancel_status.GetStatusRecord());
    }
    // Nothing to do if there is no associated Job.
    return SQL_SUCCESS;
  }

  // Make this an asynchronous operation if the user has requested it
  // to be async.
  if (*async_enable_status == SQL_ASYNC_ENABLE_ON) {
    // Set statement state before launching worker to avoid racing with it.
    stmt_handle.SetStmtState(StmtStates::kStatementAsyncExecute);
    std::future<StatusRecord> fut_execute_query =
        std::async(std::launch::async, [&stmt_handle]() {
          return ActuallyProcessExecute(stmt_handle,
                                        StmtStates::kStatementPrepared);
        });
    // Store the fut_execute_query in statement handle.
    stmt_handle.SetFutureExecuteQuery(std::move(fut_execute_query));
    return SQL_STILL_EXECUTING;
  }

  StatusRecord execute_status =
      ActuallyProcessExecute(stmt_handle, StmtStates::kStatementPrepared);
  if (execute_status.sql_state == SQLStates::k_SQL_NEED_DATA()) {
    stmt_handle.SetCurrentParamIndex(0);
    stmt_handle.SetIsPartialPutdataCalled(false);
    stmt_handle.SetStmtState(StmtStates::kNeedsParams);
    return SQL_NEED_DATA;
  }
  return LogAndReturnCode(stmt_handle, execute_status);
}

SQLRETURN SQLExecDirectInternal(SQLHSTMT statement_handle,
                                SQLCHAR* in_statement_text,
                                SQLINTEGER in_text_length) {
  LOG(INFO) << "SQLExecDirectInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLExecDirect::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& stmt_handle = *(*handle_result);

  // Boolean to tell us if an ExecDirect query was launched asynchronously and
  // has not yet been collected. Check this before validating cursor state or
  // mutating query_str_ so polls do not race with the worker or fail with
  // 24000 once the worker transitions to kStatementExecutedWithRs.
  auto& future_query = stmt_handle.GetPossibleFutureExecDirectQuery();
  bool was_async_requested = future_query.has_value();

  if (!was_async_requested) {
    if ((in_text_length < 1) && (in_text_length != SQL_NTS)) {
      StatusRecord status_record = {SQLStates::k_HY090(),
                                    "Invalid query length"};
      LOG(ERROR) << "SQLExecDirect:: " << status_record.message;
      return LogAndReturnCode(stmt_handle, status_record);
    }

    // We need to throw SQL_ERROR if a statement was already executed with a
    // result set.
    // Note: Following cases for SQLExecDirect call are allowed by the
    // existing driver:
    // 1) StmtStates::kStatementPrepared: A statement was prepared.
    // 2) StmtStates::kStatementExecutedWithoutRs: Previous executions
    // didn't return a result set
    if (stmt_handle.GetStmtState() == StmtStates::kStatementExecutedWithRs) {
      auto status_record =
          StatusRecord{SQLStates::k_24000(), "Invalid cursor state."};
      LOG(ERROR) << "SQLExecDirect:: " << status_record.message;
      return LogAndReturnCode(stmt_handle, status_record);
    }

    std::string query_str = ToCharStr(in_statement_text);
    if (query_str.empty()) {
      auto status_record =
          StatusRecord{SQLStates::k_HY000(), "Query text is null or empty"};
      LOG(ERROR) << "SQLExecDirect:: " << status_record.message;
      return LogAndReturnCode(stmt_handle, status_record);
    }
    stmt_handle.SetQueryString(query_str);
  }

  StatusRecordOr<SQLULEN> async_enable_status =
      stmt_handle.GetAttribute(SQL_ATTR_ASYNC_ENABLE);
  if (!async_enable_status) {
    LOG(ERROR) << "SQLExecDirect::GetAttribute:: "
               << async_enable_status.GetStatusRecord().message;
    return LogAndReturnCode(stmt_handle, async_enable_status.GetStatusRecord());
  }

  // *****************************************************************
  // STEP 1: Handle cancellation
  // *****************************************************************

  // Check if we have canceled a ExecDirect operation that is completed,
  // If so do the following for any future ExecDirect requests:
  //   1) Disable Cancellation
  //   2) Put the statement state to be not prepared.
  // For the the current ExecDirect request
  //  1) If the query was supposed to be async last time, CancelBQJob
  //  2) Otherwise, return success without executing the query because user has
  //  requested cancellation.
  if (stmt_handle.IsOperationCanceled()) {
    if (was_async_requested) {
      if (*async_enable_status == SQL_ASYNC_ENABLE_ON &&
          IsAsyncFutureRunning(future_query)) {
        return SQL_STILL_EXECUTING;
      }
      // Join/clear the future before resetting statement state or mutating
      // DSResults so the worker cannot race with cleanup.
      stmt_handle.SetNullFutureExecDirectQuery();
      stmt_handle.DisableCancellation();
      stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);
      DSResults& ds_results = stmt_handle.GetDSResults();
      // For current ExecDirect request, return without executing the request
      // since user has cancelled it. Additionally, check if there is any job
      // we need to cancel on the server.
      if (ds_results.job_ref.has_value()) {
        ConnectionHandle& conn_handle = *(stmt_handle.GetConnectionHandle());
        // 2) Cancel the BQ Job on the server.
        StatusRecordOr<Job> server_cancel_status =
            CancelBQJob(conn_handle, ds_results.job_ref.value().job_id);
        // 3) Since we canceled the job set the prepared job to null. This is
        // done regardless of whether cancel is complete or not. User has
        // requested cancellation of this job. This should never be run again.
        ds_results.job_ref = std::nullopt;
        // We don't need to return SQL_ERROR if it failed.
        // Log the error in cancellation.
        if (!server_cancel_status) {
          LOG(ERROR) << "SQLExecDirect:: "
                     << server_cancel_status.GetStatusRecord().message;
        }
      }
      // For current ExecDirect request, return operation canceled.
      auto status_record =
          StatusRecord{SQLStates::k_HY008(), "Operation canceled"};
      LOG(ERROR) << "SQLExecDirect:: " << status_record.message;
      return LogAndReturnCode(stmt_handle, status_record);
    }
    // For any future ExecDirect requests.
    stmt_handle.DisableCancellation();
    stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);
    // For current ExecDirect request.
    return SQL_SUCCESS;
  }

  // *****************************************************************
  // STEP 2: Handle still executing std::future
  // *****************************************************************

  if (was_async_requested) {
    return HandleAsyncExecDirect(stmt_handle, *async_enable_status);
  }

  // *****************************************************************
  // STEP 3: Handle creation of `std::future` if `SQL_ASYNC_ENABLE_ON`
  // *****************************************************************

  // Make this an asynchronous operation if the user has requested it
  // to be async.
  if (*async_enable_status == SQL_ASYNC_ENABLE_ON) {
    // Set statement state before launching worker to avoid racing with it.
    stmt_handle.SetStmtState(StmtStates::kStatementStillExecuting);
    std::future<StatusRecord> fut_exec_direct_query = std::async(
        std::launch::async,
        [&stmt_handle]() { return ActuallyProcessExecDirect(stmt_handle); });
    // Store the fut_execute_query in statement handle.
    stmt_handle.SetFutureExecDirectQuery(std::move(fut_exec_direct_query));
    return SQL_STILL_EXECUTING;
  }

  // *****************************************************************
  // STEP 4: Synchronous execution
  // *****************************************************************
  StatusRecord execute_status = ActuallyProcessExecDirect(stmt_handle);
  if (execute_status.sql_state == SQLStates::k_SQL_NEED_DATA()) {
    stmt_handle.SetCurrentParamIndex(0);
    stmt_handle.SetIsPartialPutdataCalled(false);
    stmt_handle.SetStmtState(StmtStates::kNeedsParams);
    return SQL_NEED_DATA;
  }
  return LogAndReturnCode(stmt_handle, execute_status);
}

SQLRETURN SQLSetCursorNameInternal(SQLHSTMT statement_handle,
                                   SQLCHAR const* cursor_name,
                                   SQLSMALLINT name_len) {
  LOG(INFO) << "SQLSetCursorNameInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLSetCursorName::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& stmt_handle = *(*handle_result);

  if (!IsValidStringLength(name_len)) {
    StatusRecord status_record = {SQLStates::k_HY090(),
                                  "Invalid string length"};
    LOG(ERROR) << "SQLSetCursorName:: " << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }

  std::string name = SqlCharToString(cursor_name, name_len);

  if (absl::StartsWith(name, "SQLCUR") || absl::StartsWith(name, "SQL_CUR")) {
    StatusRecord status_record = {SQLStates::k_34000(), "Invalid cursor name"};
    LOG(ERROR) << "SQLSetCursorName:: " << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }
  if (stmt_handle.GetStmtState() != StmtStates::kStatementNotPrepared &&
      stmt_handle.GetStmtState() != StmtStates::kStatementPrepared) {
    StatusRecord status_record = {SQLStates::k_24000(), "Invalid cursor state"};
    LOG(ERROR) << "SQLSetCursorName:: " << status_record.message;
    return LogAndReturnCode(stmt_handle, status_record);
  }

  stmt_handle.SetCursorName(name);

  return SQL_SUCCESS;
}

SQLRETURN SQLGetCursorNameInternal(SQLHSTMT statement_handle,
                                   SQLCHAR* cursor_name, SQLSMALLINT buffer_len,
                                   SQLSMALLINT* name_string_len) {
  LOG(INFO) << "SQLGetCursorNameInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLGetCursorName::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& stmt_handle = *(*handle_result);

  StatusRecord status = StringValueToOutputBufferResponse(
      stmt_handle.GetCursorName().c_str(), cursor_name, buffer_len,
      name_string_len);
  LOG(ERROR) << "SQLGetCursorName::StringValueToOutputBufferResponse:: "
             << status.message;
  return LogAndReturnCode(stmt_handle, status);
}

SQLRETURN SQLMoreResultsInternal(SQLHSTMT statement_handle) {
  LOG(INFO) << "SQLMoreResultsInternal:: Start";
  // Validate the statement handle
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLGetCursorName::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  StatementHandle& stmt_handle = *(*handle_result);

  // Get async execution attribute
  StatusRecordOr<SQLULEN> async_enable_status =
      stmt_handle.GetAttribute(SQL_ATTR_ASYNC_ENABLE);
  if (!async_enable_status.Ok()) {
    LOG(ERROR) << "SQLGetCursorName::GetAttribute:: "
               << async_enable_status.GetStatusRecord().message;
    return LogAndReturnCode(stmt_handle, async_enable_status.GetStatusRecord());
  }

  SQLULEN async_enable = *async_enable_status;
  auto& future_opt = stmt_handle.GetPossibleFutureMoreResults();

  // Handle statement cancellation
  if (stmt_handle.IsOperationCanceled()) {
    if (async_enable == SQL_ASYNC_ENABLE_ON &&
        IsAsyncFutureRunning(future_opt)) {
      return SQL_STILL_EXECUTING;
    }
    // Join/clear any pending future before resetting statement state or
    // mutating DSResults so the worker cannot race with cleanup.
    stmt_handle.SetNullFutureMoreResultsQuery();
    stmt_handle.DisableCancellation();
    stmt_handle.SetStmtState(StmtStates::kStatementNotPrepared);

    DSResults& ds_results = stmt_handle.GetDSResults();
    if (ds_results.job_ref.has_value()) {
      ConnectionHandle& conn_handle = *(stmt_handle.GetConnectionHandle());

      StatusRecordOr<Job> server_cancel_status =
          CancelBQJob(conn_handle, ds_results.job_ref.value().job_id);
      ds_results.job_ref = std::nullopt;

      if (!server_cancel_status) {
        LOG(ERROR) << "SQLGetCursorName::ValidateStatementHandle:: "
                   << server_cancel_status.GetStatusRecord().message;
      }
    }

    return LogAndReturnCode(stmt_handle,
                            {SQLStates::k_HY008(), "Operation canceled"});
  }

  // Handle pending async future if already set
  if (future_opt.has_value()) {
    return HandleAsyncGetResults(stmt_handle, async_enable);
  }

  // Prepare for next result set: discard previous job data
  stmt_handle.DeleteNextJobData();

  // If no more job data exists, return SQL_NO_DATA
  if (!stmt_handle.HasJobData()) {
    stmt_handle.SetStmtState(StmtStates::kStatementExecutedWithoutRs);
    return SQL_NO_DATA;
  }

  // If async is enabled, launch new future to fetch next result set
  if (async_enable == SQL_ASYNC_ENABLE_ON) {
    // Set statement state before launching worker to avoid racing with it.
    stmt_handle.SetStmtState(StmtStates::kStatementStillExecuting);
    std::future<StatusRecord> fut_get_more_results = std::async(
        std::launch::async,
        [&stmt_handle]() { return ActuallyGetMoreResults(stmt_handle); });

    stmt_handle.SetFutureMoreResultsQuery(std::move(fut_get_more_results));
    return SQL_STILL_EXECUTING;
  }

  // Synchronous path: fetch next result set immediately
  StatusRecord fetch_status = ActuallyGetMoreResults(stmt_handle);
  stmt_handle.SetNullFutureMoreResultsQuery();  // Always reset future

  if (!fetch_status.ok()) {
    LOG(ERROR) << "SQLGetCursorName::ActuallyGetMoreResults:: "
               << fetch_status.message;
    return LogAndReturnCode(stmt_handle, fetch_status);
  }

  return SQL_SUCCESS;
}

SQLRETURN SQLPutDataInternal(SQLHSTMT statement_handle, SQLPOINTER data,
                             SQLLEN str_len_or_ind_ptr) {
  LOG(INFO) << "SQLPutDataInternal:: Start";
  // Validate statement handle
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLPutData::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& stmt_handle = *(*handle_result);

  if (data == nullptr && str_len_or_ind_ptr > 0) {
    LOG(ERROR) << "SQLPutData:: Invalid use of null pointer.";
    return LogAndReturnCode(
        stmt_handle, {SQLStates::k_HY009(), "Invalid use of null pointer."});
  }

  // Ensure statement is in kNeedsPutData state
  if (stmt_handle.GetStmtState() != StmtStates::kNeedsPutData) {
    LOG(ERROR)
        << "SQLPutData:: Function sequence error: Incorrect statement state.";
    return LogAndReturnCode(
        stmt_handle, {SQLStates::k_HY010(),
                      "Function sequence error: Incorrect statement state."});
  }

  SQLUSMALLINT param_index = stmt_handle.GetCurrentParamIndex();
  if (param_index > stmt_handle.GetParamCount()) {
    LOG(ERROR)
        << "SQLPutData:: Function sequence error: Incorrect statement state.";
    return LogAndReturnCode(
        stmt_handle,
        {SQLStates::k_HY000(), "No parameter currently expecting data."});
  }

  // Get the parameter descriptor handles
  DescriptorHandle& apd = stmt_handle.GetDescriptorHandle(DescriptorType::kAPD);
  DescriptorHandle& ipd = stmt_handle.GetDescriptorHandle(DescriptorType::kIPD);

  if (!apd.HasDescriptorRecord(param_index)) {
    LOG(ERROR)
        << "SQLPutData:: Descriptor record does not exist for parameter.";
    return LogAndReturnCode(
        stmt_handle, {SQLStates::k_07002(),
                      "Descriptor record does not exist for parameter."});
  }

  DescriptorRecord& apd_rec = apd.GetDescriptorRecord(param_index);
  DescriptorRecord& ipd_rec = ipd.GetDescriptorRecord(param_index);

  // Validate string/buffer length
  if ((data != nullptr && str_len_or_ind_ptr < 0) &&
      str_len_or_ind_ptr != SQL_NTS && str_len_or_ind_ptr != SQL_NULL_DATA) {
    LOG(ERROR) << "SQLPutData:: Invalid string or buffer length.";
    return LogAndReturnCode(stmt_handle, {SQLStates::k_HY090(),
                                          "Invalid string or buffer length."});
  }

  // Handle NULL or zero-length data
  if (str_len_or_ind_ptr == SQL_NULL_DATA || str_len_or_ind_ptr == 0) {
    apd_rec.is_data_null = (str_len_or_ind_ptr == SQL_NULL_DATA);
    if (apd_rec.is_data_null) {
      apd_rec.data_buffer.clear();
    }
    // Mark SQLPutData called at least once
    stmt_handle.SetIsPartialPutdataCalled(true);
    return SQL_SUCCESS;
  }

  // Handling SQL_DATA_AT_EXEC and SQL_LEN_DATA_AT_EXEC(size)
  SQLLEN column_size = -1;
  if (apd_rec.indicator_ptr != nullptr) {
    if (*apd_rec.indicator_ptr <= SQL_LEN_DATA_AT_EXEC_OFFSET) {
      // Calculate the column size from SQL_LEN_DATA_AT_EXEC(size)
      column_size = -(*apd_rec.indicator_ptr - SQL_LEN_DATA_AT_EXEC_OFFSET);
    } else if (*apd_rec.indicator_ptr == SQL_DATA_AT_EXEC &&
               ipd_rec.length > 0) {
      // Use the column size if provided in SQLBindParameter
      column_size = ipd_rec.length;
    }
  }

  // Data Length Mismatch Handling
  if (column_size != -1) {
    SQLLEN buffered_data_len = apd_rec.data_buffer.size() + str_len_or_ind_ptr;

    // Only check length mismatch if the column size is defined
    if (buffered_data_len > column_size) {
      LOG(ERROR) << "SQLPutData:: String data, length mismatch.";
      return LogAndReturnCode(
          stmt_handle, {SQLStates::k_22001(), "String data, length mismatch."});
    }
    if (buffered_data_len == column_size) {
      stmt_handle.SetStmtState(StmtStates::kNeedsParams);
    }
  }

  // Handle data insertion if valid
  if (data && str_len_or_ind_ptr > 0) {
    apd_rec.is_data_null = false;
    char const* char_data = static_cast<char const*>(data);
    apd_rec.data_buffer.insert(apd_rec.data_buffer.end(), char_data,
                               char_data + str_len_or_ind_ptr);
  }

  // Mark SQLPutData called at lease once
  stmt_handle.SetIsPartialPutdataCalled(true);

  return SQL_SUCCESS;
}

SQLRETURN SQLParamDataInternal(SQLHSTMT statement_handle,
                               SQLPOINTER* param_or_target_value) {
  LOG(INFO) << "SQLParamDataInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLParamData::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  StatementHandle* handle = *handle_result;
  if (handle->GetStmtState() != StmtStates::kNeedsParams &&
      !handle->GetIsPartialPutdataCalled()) {
    LOG(ERROR)
        << "SQLParamData:: Function sequence error: Incorrect statement state";
    return LogAndReturnCode(
        *handle, {SQLStates::k_HY010(),
                  "Function sequence error: Incorrect statement state"});
  }

  auto param_num = handle->GetCurrentParamIndex();
  if (param_num > handle->GetParamCount()) {
    LOG(ERROR) << "SQLParamData:: Parameter out of bounds";
    return LogAndReturnCode(*handle,
                            {SQLStates::k_HY000(), "Parameter out of bounds"});
  }

  DescriptorHandle& apd = handle->GetDescriptorHandle(DescriptorType::kAPD);
  for (++param_num; param_num <= handle->GetParamCount(); ++param_num) {
    if (!apd.HasDescriptorRecord(param_num)) {
      continue;
    }
    DescriptorRecord& param = apd.GetDescriptorRecord(param_num);
    if (param.indicator_ptr == nullptr) {
      continue;
    }

    SQLLEN const indicator = *param.indicator_ptr;
    if (indicator == SQL_DATA_AT_EXEC ||
        indicator <= SQL_LEN_DATA_AT_EXEC_OFFSET) {
      param.data_buffer.clear();
      param.is_data_null = false;
      if (param_or_target_value != nullptr) {
        *param_or_target_value = param.data_ptr;
      }
      handle->SetCurrentParamIndex(param_num);
      handle->SetStmtState(StmtStates::kNeedsPutData);
      handle->SetIsPartialPutdataCalled(false);
      return SQL_NEED_DATA;
    }
  }

  handle->SetCurrentParamIndex(0);
  handle->SetIsPartialPutdataCalled(false);
  StatusRecord execute_status =
      ActuallyProcessExecute(*handle, StmtStates::kStatementPrepared, true);
  if (!execute_status.ok()) {
    LOG(ERROR) << "SQLParamData::ActuallyProcessExecute:: "
               << execute_status.message;
    return LogAndReturnCode(*handle, execute_status);
  }
  return SQL_SUCCESS;
}

SQLRETURN SQLBulkOperationsInternal(SQLHSTMT statement_handle,
                                    SQLSMALLINT operation) {
  LOG(INFO) << "SQLBulkOperationsInternal:: Start, operation=" << operation;

  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(statement_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLBulkOperationsInternal::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& stmt_handle = *(*handle_result);

  switch (operation) {
    case SQL_ADD:
      return SQLAddInternal(stmt_handle);

    case SQL_UPDATE_BY_BOOKMARK:
    case SQL_DELETE_BY_BOOKMARK:
    case SQL_FETCH_BY_BOOKMARK: {
      StatusRecord sr{SQLStates::k_HYC00(),
                      "SQLBulkOperations: bookmark-based operations are not "
                      "supported by this driver"};
      LOG(ERROR) << "SQLBulkOperationsInternal:: " << sr.message;
      return LogAndReturnCode(stmt_handle, sr);
    }

    default: {
      StatusRecord sr{SQLStates::k_HY092(),
                      "SQLBulkOperations: invalid Operation value"};
      LOG(ERROR) << "SQLBulkOperationsInternal:: " << sr.message;
      return LogAndReturnCode(stmt_handle, sr);
    }
  }
}

}  // namespace google::cloud::odbc_bq_driver
