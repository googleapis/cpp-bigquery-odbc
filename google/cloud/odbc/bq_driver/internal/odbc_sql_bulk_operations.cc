// Copyright 2026 Google LLC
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

#include "google/cloud/odbc/bq_driver/internal/odbc_sql_bulk_operations.h"

#include "google/cloud/odbc/bq_driver/internal/data_translation_inv.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_conn_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_internal_commons.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_execute_utils.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_type_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/bigquery/v2/minimal/internal/job.h"

#include <algorithm>
#include <chrono>
#include <regex>
#include <string>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {

namespace {

using ::google::cloud::bigquery_v2_minimal_internal::PostQueryRequest;
using ::google::cloud::bigquery_v2_minimal_internal::QueryParameter;
using ::google::cloud::bigquery_v2_minimal_internal::QueryRequest;
using ::google::cloud::odbc_internal::SQLStates;
using ::google::cloud::odbc_internal::StatusRecord;
using ::google::cloud::odbc_internal::StatusRecordOr;

std::string CleanIdentifier(std::string const& id) {
  std::string clean = id;
  clean.erase(std::remove(clean.begin(), clean.end(), '`'), clean.end());
  return clean;
}

std::string GetBqTypeFromSqlType(SQLSMALLINT sql_type) {
  switch (sql_type) {
    case SQL_CHAR:
    case SQL_VARCHAR:
    case SQL_LONGVARCHAR:
    case SQL_WCHAR:
    case SQL_WVARCHAR:
    case SQL_WLONGVARCHAR:
      return "STRING";
    case SQL_BIGINT:
    case SQL_INTEGER:
    case SQL_SMALLINT:
    case SQL_TINYINT:
      return "INT64";
    case SQL_REAL:
    case SQL_FLOAT:
    case SQL_DOUBLE:
      return "FLOAT64";
    case SQL_BIT:
      return "BOOL";
    case SQL_NUMERIC:
    case SQL_DECIMAL:
      return "NUMERIC";
    case SQL_TYPE_DATE:
    case SQL_DATE:
      return "DATE";
    case SQL_TYPE_TIME:
    case SQL_TIME:
      return "TIME";
    case SQL_TYPE_TIMESTAMP:
    case SQL_TIMESTAMP:
      return "TIMESTAMP";
    case SQL_BINARY:
    case SQL_VARBINARY:
    case SQL_LONGVARBINARY:
      return "BYTES";
    default:
      return "STRING";
  }
}

struct BoundColInfo {
  SQLUSMALLINT col_num;
  std::string col_name;
  SQLSMALLINT sql_type;
  std::string bq_type;
};

}  // namespace

void ParseTableReferenceFromQuery(std::string const& query,
                                  std::string& catalog_name,
                                  std::string& schema_name,
                                  std::string& table_name) {
  static std::regex const from_regex(R"(\bFROM\s+([`\w\.\-]+))",
                                     std::regex_constants::icase);
  std::smatch match;
  if (std::regex_search(query, match, from_regex) && match.size() > 1) {
    std::string matched_table = match[1].str();
    matched_table.erase(
        std::remove(matched_table.begin(), matched_table.end(), '`'),
        matched_table.end());

    std::vector<std::string> parts;
    std::string::size_type start = 0;
    std::string::size_type dot_pos = matched_table.find('.');
    while (dot_pos != std::string::npos) {
      parts.push_back(matched_table.substr(start, dot_pos - start));
      start = dot_pos + 1;
      dot_pos = matched_table.find('.', start);
    }
    parts.push_back(matched_table.substr(start));

    if (parts.size() == 3) {
      if (catalog_name.empty()) catalog_name = parts[0];
      if (schema_name.empty()) schema_name = parts[1];
      if (table_name.empty()) table_name = parts[2];
    } else if (parts.size() == 2) {
      if (schema_name.empty()) schema_name = parts[0];
      if (table_name.empty()) table_name = parts[1];
    } else if (parts.size() == 1) {
      if (table_name.empty()) table_name = parts[0];
    }
  }
}

SQLRETURN SQLAddInternal(StatementHandle& stmt_handle) {
  LOG(INFO) << "SQLAddInternal:: Start";

  // Precondition validations per MS ODBC spec (§HY010)
  if (stmt_handle.GetStmtState() == StmtStates::kStatementStillExecuting ||
      stmt_handle.GetStmtState() == StmtStates::kStatementAsyncExecute ||
      stmt_handle.GetStmtState() == StmtStates::kStatementAsyncPrepare ||
      stmt_handle.GetIsPartialPutdataCalled()) {
    StatusRecord sr{SQLStates::k_HY010(), "Function sequence error"};
    LOG(ERROR) << "SQLAddInternal:: " << sr.message;
    return LogAndReturnCode(stmt_handle, sr);
  }

  if (stmt_handle.GetStmtState() != StmtStates::kStatementExecutedWithRs) {
    StatusRecord sr{
        SQLStates::k_HY010(),
        "Statement must be executed with a result set prior to calling SQLBulkOperations"};
    LOG(ERROR) << "SQLAddInternal:: " << sr.message;
    return LogAndReturnCode(stmt_handle, sr);
  }

  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLSMALLINT ird_col_count = ird.GetHeaderRecord().count;
  if (ird_col_count == 0) {
    StatusRecord sr{SQLStates::k_HY010(),
                    "No result set metadata found on statement handle"};
    LOG(ERROR) << "SQLAddInternal:: " << sr.message;
    return LogAndReturnCode(stmt_handle, sr);
  }

  ConnectionHandle* conn_handle = stmt_handle.GetConnectionHandle();
  if (!conn_handle || !conn_handle->IsConnected()) {
    StatusRecord sr{SQLStates::k_08S01(),
                    "Connection to the data source is broken"};
    LOG(ERROR) << "SQLAddInternal:: " << sr.message;
    return LogAndReturnCode(stmt_handle, sr);
  }

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);

  // Validate that no bound column number exceeds the result set column count (SQLSTATE 07009)
  for (auto const& [col_num, ard_rec] : ard.GetDescriptorRecords()) {
    if (col_num == 0) continue;  // Column 0 is bookmark
    if (col_num > ird_col_count) {
      StatusRecord sr{SQLStates::k_07009(),
                      "Bound column number exceeds result set column count"};
      LOG(ERROR) << "SQLAddInternal:: " << sr.message;
      return LogAndReturnCode(stmt_handle, sr);
    }
  }

  // Derive target table, schema (dataset), and catalog (project)
  std::string catalog_name;
  std::string schema_name;
  std::string table_name;

  if (ird.HasDescriptorRecord(1)) {
    DescriptorRecord const& rec1 = ird.GetDescriptorRecord(1);
    catalog_name = rec1.catalog_name;
    schema_name = rec1.schema_name;
    table_name = !rec1.base_table_name.empty() ? rec1.base_table_name : rec1.table_name;
  }

  auto prepared_job = stmt_handle.GetPreparedJob();
  if (table_name.empty()) {
    if (prepared_job.has_value() &&
        !prepared_job->statistics.job_query_stats.referenced_tables.empty()) {
      auto const& ref =
          prepared_job->statistics.job_query_stats.referenced_tables[0];
      if (catalog_name.empty()) catalog_name = ref.project_id;
      if (schema_name.empty()) schema_name = ref.dataset_id;
      table_name = ref.table_id;
    }
  }

  if (table_name.empty()) {
    std::string query_str = stmt_handle.GetQueryString();
    ParseTableReferenceFromQuery(query_str, catalog_name, schema_name, table_name);
  }

  if (catalog_name.empty()) {
    catalog_name = conn_handle->GetDsn().catalog;
  }
  if (schema_name.empty()) {
    schema_name = conn_handle->GetDsn().default_dataset;
  }

  if (table_name.empty()) {
    StatusRecord sr{SQLStates::k_HY000(),
                    "Cannot determine target table for SQLBulkOperations(SQL_ADD)"};
    LOG(ERROR) << "SQLAddInternal:: " << sr.message;
    return LogAndReturnCode(stmt_handle, sr);
  }

  std::string clean_catalog = CleanIdentifier(catalog_name);
  std::string clean_schema = CleanIdentifier(schema_name);
  std::string clean_table = CleanIdentifier(table_name);

  std::string target_table_ref;
  if (!clean_catalog.empty() && !clean_schema.empty()) {
    target_table_ref = "`" + clean_catalog + "." + clean_schema + "." + clean_table + "`";
  } else if (!clean_schema.empty()) {
    target_table_ref = "`" + clean_schema + "." + clean_table + "`";
  } else {
    target_table_ref = "`" + clean_table + "`";
  }

  // Identify bound columns from IRD + ARD
  std::vector<BoundColInfo> bound_cols;
  for (SQLUSMALLINT col_num = 1; col_num <= ird_col_count; ++col_num) {
    if (ard.HasDescriptorRecord(col_num)) {
      DescriptorRecord const& ird_rec = ird.GetDescriptorRecord(col_num);
      std::string col_name = !ird_rec.base_column_name.empty()
                                 ? ird_rec.base_column_name
                                 : ird_rec.name;
      std::string bq_type = !ird_rec.type_name.empty()
                                ? ird_rec.type_name
                                : ird_rec.local_type_name;
      bound_cols.push_back(
          {col_num, col_name, ird_rec.concise_type, bq_type});
    }
  }

  if (bound_cols.empty()) {
    StatusRecord sr{SQLStates::k_HY000(),
                    "No columns are bound in ARD for SQLBulkOperations(SQL_ADD)"};
    LOG(ERROR) << "SQLAddInternal:: " << sr.message;
    return LogAndReturnCode(stmt_handle, sr);
  }

  // Read ARD header attributes for row count and stride
  SQLULEN row_array_size = ard.GetHeaderRecord().array_size;
  if (row_array_size == 0) {
    row_array_size = 1;
  }
  SQLINTEGER bind_type = ard.GetHeaderRecord().bind_type;
  SQLLEN* bind_offset_ptr = ard.GetHeaderRecord().bind_offset_ptr;
  SQLLEN bind_offset = bind_offset_ptr ? *bind_offset_ptr : 0;

  // Read IRD output pointers
  SQLUSMALLINT* row_status_ptr = ird.GetHeaderRecord().array_status_ptr;
  SQLULEN* rows_processed_ptr = ird.GetHeaderRecord().rows_processed_ptr;

  if (rows_processed_ptr) {
    *rows_processed_ptr = 0;
  }
  if (row_status_ptr) {
    std::fill_n(row_status_ptr, row_array_size, SQL_ROW_ERROR);
  }

  int query_timeout = 0;
  auto query_timeout_status = stmt_handle.GetAttribute(SQL_ATTR_QUERY_TIMEOUT);
  if (query_timeout_status.Ok()) {
    query_timeout = static_cast<int>(*query_timeout_status);
  }

  std::string location;
  if (prepared_job.has_value() &&
      !prepared_job->job_reference.location.empty()) {
    location = prepared_job->job_reference.location;
  } else {
    location = conn_handle->GetDsn().session_location;
  }

  bool any_success = false;
  bool has_errors = false;

  auto record_row_error = [&](SQLULEN row_idx, StatusRecord const& err) {
    if (row_status_ptr) row_status_ptr[row_idx] = SQL_ROW_ERROR;
    if (rows_processed_ptr) *rows_processed_ptr = row_idx + 1;
    stmt_handle.GetDiagnostics().AddStatusRecord(err);
    has_errors = true;
  };

  for (SQLULEN i = 0; i < row_array_size; ++i) {
    std::vector<std::string> insert_col_names;
    std::vector<QueryParameter> row_query_params;
    bool row_has_error = false;
    StatusRecord row_error;

    for (auto const& col : bound_cols) {
      DescriptorRecord const& ard_rec = ard.GetDescriptorRecord(col.col_num);

      SQLLEN elem_size = 0;
      SQLLEN elem_size_ind = 0;
      if (bind_type == SQL_BIND_BY_COLUMN) {
        elem_size = GetElemSize(ard_rec.concise_type, ard_rec.octet_length);
        elem_size_ind = sizeof(SQLLEN);
      } else {
        elem_size = bind_type;
        elem_size_ind = bind_type;
      }

      SQLLEN row_offset = i * elem_size;
      SQLLEN row_offset_ind = i * elem_size_ind;

      SQLLEN* indicator_ptr = ard_rec.indicator_ptr;
      if (indicator_ptr) {
        indicator_ptr = reinterpret_cast<SQLLEN*>(
            reinterpret_cast<char*>(indicator_ptr) + bind_offset +
            row_offset_ind);
      }
      SQLLEN* octet_length_ptr = ard_rec.octet_length_ptr;
      if (octet_length_ptr) {
        octet_length_ptr = reinterpret_cast<SQLLEN*>(
            reinterpret_cast<char*>(octet_length_ptr) + bind_offset +
            row_offset_ind);
      }

      // Check for SQL_COLUMN_IGNORE: omit column from the INSERT
      if (indicator_ptr && *indicator_ptr == SQL_COLUMN_IGNORE) {
        continue;
      }

      QueryParameter param;
      param.parameter_type.type = !col.bq_type.empty()
                                      ? col.bq_type
                                      : GetBqTypeFromSqlType(col.sql_type);

      // Check for SQL_NULL_DATA: insert NULL
      if (indicator_ptr && *indicator_ptr == SQL_NULL_DATA) {
        param.parameter_value.value = "";
        insert_col_names.push_back(col.col_name);
        row_query_params.push_back(std::move(param));
        continue;
      }

      SQLPOINTER data_ptr = ard_rec.data_ptr;
      if (!data_ptr) {
        row_has_error = true;
        row_error = StatusRecord{SQLStates::k_HY009(),
                                 "Bound parameter buffer was null"};
        break;
      }
      data_ptr = static_cast<char*>(data_ptr) + bind_offset + row_offset;

      DataBuffer data;
      data.type = ard_rec.concise_type;
      data.buf = data_ptr;
      data.buflen = ard_rec.octet_length;
      data.result_len = octet_length_ptr;

      StatusRecordOr<std::string> conv_status =
          ConvertFromBuffer(data, col.sql_type);
      if (!conv_status) {
        row_has_error = true;
        row_error = conv_status.GetStatusRecord();
        break;
      }

      std::string val_str = *conv_status;
      if (param.parameter_type.type == "INT64") {
        StatusRecord int_status = DoubleStrToInt(val_str);
        if (!int_status.ok()) {
          row_has_error = true;
          row_error = int_status;
          break;
        }
      }

      param.parameter_value.value = val_str;
      insert_col_names.push_back(col.col_name);
      row_query_params.push_back(std::move(param));
    }

    if (row_has_error) {
      record_row_error(i, row_error);
      continue;
    }

    if (insert_col_names.empty()) {
      record_row_error(
          i, StatusRecord{SQLStates::k_HY000(),
                          "All columns ignored for row in SQLBulkOperations"});
      continue;
    }

    // Build parameterized INSERT query
    std::string col_list;
    std::string val_placeholders;
    for (size_t c = 0; c < insert_col_names.size(); ++c) {
      if (c > 0) {
        col_list += ", ";
        val_placeholders += ", ";
      }
      col_list += "`" + CleanIdentifier(insert_col_names[c]) + "`";
      val_placeholders += "?";
    }
    std::string insert_query = "INSERT INTO " + target_table_ref + " (" +
                               col_list + ") VALUES (" + val_placeholders + ")";

    PostQueryRequest post_request = ConstructBasicPostQueryRequest(
        *conn_handle, insert_query, query_timeout, location);

    QueryRequest query_request = post_request.query_request();
    query_request.set_query_parameters(row_query_params);

    std::string unique_req_id =
        "odbc_bulk_add_" +
        std::to_string(
            std::chrono::system_clock::now().time_since_epoch().count()) +
        "_" + std::to_string(i);
    query_request.set_request_id(unique_req_id);
    post_request.set_query_request(query_request);

    StatusRecordOr<DSResults> ds_or =
        FetchBQData(stmt_handle, post_request, /*with_htapi=*/false);

    if (!ds_or) {
      LOG(ERROR) << "SQLAddInternal::FetchBQData error on row " << i << ": "
                 << ds_or.GetStatusRecord().message;
      record_row_error(i, ds_or.GetStatusRecord());
      continue;
    }

    // Row successfully added
    any_success = true;
    if (row_status_ptr) row_status_ptr[i] = SQL_ROW_ADDED;
    if (rows_processed_ptr) *rows_processed_ptr = i + 1;
  }

  if (!any_success && has_errors) {
    return SQL_ERROR;
  }
  if (any_success && has_errors) {
    StatusRecord sr{SQLStates::k_01S01(),
                    "Error in row during bulk add operation"};
    stmt_handle.GetDiagnostics().AddStatusRecord(sr);
    return SQL_SUCCESS_WITH_INFO;
  }
  return SQL_SUCCESS;
}

}  // namespace google::cloud::odbc_bq_driver_internal
