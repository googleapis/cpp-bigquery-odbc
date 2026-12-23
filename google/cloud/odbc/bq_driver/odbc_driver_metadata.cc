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

#include "google/cloud/odbc/bq_driver/odbc_driver_metadata.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_procedure_utils.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_columns.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_columns_utils.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_fns.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_foreign_keys.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_info.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_primary_keys.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_special_columns.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_statistics.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_tables.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include <algorithm>
#include <map>
#include <new>
#include <string>

namespace google::cloud::odbc_bq_driver {

using google::cloud::bigquery_v2_minimal_internal::TableReference;
using google::cloud::odbc_bigquery_client_interface::ODBCBQClient;
using google::cloud::odbc_bq_driver_internal::BuildTableSchemaFromRowSchema;
using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::CreateResultSetForTableTypes;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorType;
using google::cloud::odbc_bq_driver_internal::DSResults;
using google::cloud::odbc_bq_driver_internal::EscapeOdbcPattern;
using google::cloud::odbc_bq_driver_internal::FetchBQSQLProceduresData;
using google::cloud::odbc_bq_driver_internal::FetchBQTablesData;
using google::cloud::odbc_bq_driver_internal::FetchForeignKeysFromDataSource;
using google::cloud::odbc_bq_driver_internal::FetchStatisticsResultSet;
using google::cloud::odbc_bq_driver_internal::GetResultSetForDatasets;
using google::cloud::odbc_bq_driver_internal::GetResultSetForProjects;
using google::cloud::odbc_bq_driver_internal::GetResultSetForTables;
using google::cloud::odbc_bq_driver_internal::IsFunctionIdOdbc2;
using google::cloud::odbc_bq_driver_internal::IsFunctionIdOdbc3;
using google::cloud::odbc_bq_driver_internal::IsValidStringLength;
using google::cloud::odbc_bq_driver_internal::kDriverOdbcVer;
using google::cloud::odbc_bq_driver_internal::kForeignKeysMap;
using google::cloud::odbc_bq_driver_internal::kMatchAll;
using google::cloud::odbc_bq_driver_internal::kODBCColumnsMap;
using google::cloud::odbc_bq_driver_internal::kPrimaryKeysMap;
using google::cloud::odbc_bq_driver_internal::kSchema;
using google::cloud::odbc_bq_driver_internal::kSqlApiAllFuncsSize;
using google::cloud::odbc_bq_driver_internal::kStatisticsMap;
using google::cloud::odbc_bq_driver_internal::LogAndReturnCode;
using google::cloud::odbc_bq_driver_internal::PopulateSupportedODBC2Functions;
using google::cloud::odbc_bq_driver_internal::PopulateSupportedODBC3Functions;
using google::cloud::odbc_bq_driver_internal::ProcessProcedures;
using google::cloud::odbc_bq_driver_internal::ProcessQueryResults;
using google::cloud::odbc_bq_driver_internal::ProcessTableResults;
using google::cloud::odbc_bq_driver_internal::ResultSet;
using google::cloud::odbc_bq_driver_internal::SanitizeIdentifierArgument;
using google::cloud::odbc_bq_driver_internal::SqlCharToString;
using google::cloud::odbc_bq_driver_internal::SQLGetInfoBitmask;
using google::cloud::odbc_bq_driver_internal::SQLGetInfoSqlChar;
using google::cloud::odbc_bq_driver_internal::SQLGetInfoSqlUInt;
using google::cloud::odbc_bq_driver_internal::SQLGetInfoSqlUSmallInt;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::StmtStates;
using google::cloud::odbc_bq_driver_internal::SupportedInfoType;
using google::cloud::odbc_bq_driver_internal::TableReference;
using google::cloud::odbc_bq_driver_internal::UnSupportedInfoType;
using google::cloud::odbc_bq_driver_internal::ValidateColumnParameters;
using google::cloud::odbc_bq_driver_internal::ValidateInputParameters;
using google::cloud::odbc_bq_driver_internal::ValidateProcedureColumnParameters;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;

// Internal helper functions.
namespace {

std::string GetCurrentCatalog(ConnectionHandle& conn_handle) {
  SQLINTEGER catalog_len = 0;
  SQLCHAR current_catalog[256] = {0};
  StatusRecord status =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, current_catalog,
                               sizeof(current_catalog), &catalog_len);
  if ((!status.ok() && status.sql_state != SQLStates::k_01004()) ||
      catalog_len <= 0) {
    return {};
  }
  SQLINTEGER const copy_len = std::min<SQLINTEGER>(
      catalog_len, static_cast<SQLINTEGER>(sizeof(current_catalog) - 1));
  return SqlCharToString(current_catalog, copy_len);
}

StatusRecord InvalidType(char const* mesg, SQLUSMALLINT info_type) {
  std::string message = mesg;
  message.append(std::to_string(info_type));
  return StatusRecord{SQLStates::k_HY096(), message};
}

SQLRETURN HandleConnectionInformationTypes(
    SQLHDBC connection_handle, SQLUSMALLINT info_type,
    SQLPOINTER info_value_ptr, SQLSMALLINT in_buffer_len,
    SQLSMALLINT* str_len_ptr, bool check_is_connection_done = true) {
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(connection_handle, check_is_connection_done);
  if (!handle_result) {
    LOG(ERROR)
        << "HandleConnectionInformationTypes::ValidateConnectionHandle:: "
        << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  auto* handle = *handle_result;

  SQLGetInfoSqlChar info_val_char;
  std::string info_type_value;
  switch (info_type) {
    case SQL_DATA_SOURCE_NAME: {
      info_type_value = handle->GetDsn().dsn_name;
      break;
    }
    case SQL_DATABASE_NAME: {
      info_type_value = handle->GetDsn().catalog;
      break;
    }
    case SQL_DRIVER_ODBC_VER: {
      info_type_value = kDriverOdbcVer;
      break;
    }
    default: {
      auto status_record = InvalidType(
          "HandleConnectionInformationTypes - Invalid infoType: ", info_type);
      LOG(ERROR) << "HandleConnectionInformationTypes::InvalidType:: "
                 << status_record.message;
      return LogAndReturnCode(*handle, status_record);
    }
  }

  info_val_char.info_val = const_cast<SQLCHAR*>(
      reinterpret_cast<SQLCHAR const*>(info_type_value.c_str()));

  return info_val_char.InfoValToResponse(handle, info_value_ptr, in_buffer_len,
                                         str_len_ptr);
}

}  // namespace

SQLRETURN SQLGetFunctionsInternal(SQLHDBC connection_handle,
                                  SQLUSMALLINT function_id,
                                  SQLUSMALLINT* supported_fn) {
  LOG(INFO) << "SQLGetFunctionsInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(connection_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLGetFunctions::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  ConnectionHandle* handle = *handle_result;
  if (!supported_fn) {
    auto status_record = StatusRecord{SQLStates::k_HY024(),
                                      "Argument supported_fn cannot be null"};
    LOG(ERROR) << "SQLGetFunctions:: " << status_record.message;
    return LogAndReturnCode(*handle, status_record);
  }

  switch (function_id) {
    case SQL_API_ODBC3_ALL_FUNCTIONS: {
      StatusRecord status_record =
          PopulateSupportedODBC3Functions(supported_fn);
      if (!status_record.ok()) {
        LOG(ERROR) << "SQLGetFunctions::PopulateSupportedODBC3Functions:: "
                   << status_record.message;
      }
      return LogAndReturnCode(*handle, status_record);
    }
    case SQL_API_ALL_FUNCTIONS: {
      StatusRecord status_record =
          PopulateSupportedODBC2Functions(supported_fn);
      if (!status_record.ok()) {
        LOG(ERROR) << "SQLGetFunctions::PopulateSupportedODBC2Functions:: "
                   << status_record.message;
      }
      return LogAndReturnCode(*handle, status_record);
    }
    default:
      break;
  }
  if (IsFunctionIdOdbc3(function_id)) {
    SQLUSMALLINT odbc3_fns[SQL_API_ODBC3_ALL_FUNCTIONS_SIZE];
    StatusRecord status_record = PopulateSupportedODBC3Functions(odbc3_fns);
    if (!status_record.ok()) {
      LOG(ERROR) << "SQLGetFunctions::PopulateSupportedODBC3Functions:: "
                 << status_record.message;
      return LogAndReturnCode(*handle, status_record);
    }
    *supported_fn = SQL_FUNC_EXISTS(odbc3_fns, function_id);
  } else if (IsFunctionIdOdbc2(function_id)) {
    SQLUSMALLINT odbc2_fns[kSqlApiAllFuncsSize];
    StatusRecord status_record = PopulateSupportedODBC2Functions(odbc2_fns);
    if (!status_record.ok()) {
      LOG(ERROR) << "SQLGetFunctions::PopulateSupportedODBC2Functions:: "
                 << status_record.message;
      return LogAndReturnCode(*handle, status_record);
    }
    *supported_fn = odbc2_fns[function_id];
  }
  return SQL_SUCCESS;
}

SQLRETURN SQLGetInfoInternal(SQLHDBC connection_handle, SQLUSMALLINT info_type,
                             SQLPOINTER info_value_ptr,
                             SQLSMALLINT in_buffer_len,
                             SQLSMALLINT* str_len_ptr) {
  LOG(INFO) << "SQLGetInfoInternal:: Start";
  // for SQL_DRIVER_ODBC_VER should go through even when connection is not
  // established
  StatusRecordOr<ConnectionHandle*> handle_result = ValidateConnectionHandle(
      connection_handle, info_type != SQL_DRIVER_ODBC_VER);

  if (!handle_result) {
    LOG(ERROR) << "SQLGetInfo::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  ConnectionHandle* handle = *handle_result;

  if (in_buffer_len < 0) {
    std::string mesg = "Invalid Input BufferLength";
    auto status_record = StatusRecord{SQLStates::k_HY090(), mesg};
    LOG(ERROR) << "SQLGetInfo:: " << mesg;
    return LogAndReturnCode(*handle, status_record);
  }

  // Handle information types dependent on connection handle.
  // SQL_DRIVER_ODBC_VER should be returned when connection is not even made
  if (info_type == SQL_DATA_SOURCE_NAME || info_type == SQL_DATABASE_NAME ||
      info_type == SQL_DRIVER_ODBC_VER) {
    return HandleConnectionInformationTypes(
        connection_handle, info_type, info_value_ptr, in_buffer_len,
        str_len_ptr, info_type != SQL_DRIVER_ODBC_VER);
  }
  // Handle rest of the information types not dependent on the connection
  // handle.
  if (auto r = SupportedInfoType<SQLGetInfoSqlChar>(info_type); r.Ok()) {
    return r->InfoValToResponse(handle, info_value_ptr, in_buffer_len,
                                str_len_ptr);
  }
  if (auto r = UnSupportedInfoType<SQLGetInfoSqlChar>(info_type); r.Ok()) {
    return r->InfoValToResponse(handle, info_value_ptr, in_buffer_len,
                                str_len_ptr);
  }
  if (auto r = SupportedInfoType<SQLGetInfoSqlUInt>(info_type); r.Ok()) {
    return r->InfoValToResponse(info_value_ptr, str_len_ptr);
  }
  if (auto r = UnSupportedInfoType<SQLGetInfoSqlUInt>(info_type); r.Ok()) {
    return r->InfoValToResponse(info_value_ptr, str_len_ptr);
  }
  if (auto r = SupportedInfoType<SQLGetInfoSqlUSmallInt>(info_type); r.Ok()) {
    return r->InfoValToResponse(info_value_ptr, str_len_ptr);
  }
  if (auto r = UnSupportedInfoType<SQLGetInfoSqlUSmallInt>(info_type); r.Ok()) {
    return r->InfoValToResponse(info_value_ptr, str_len_ptr);
  }
  if (auto r = SupportedInfoType<SQLGetInfoBitmask>(info_type); r.Ok()) {
    return r->InfoValToResponse(info_value_ptr, str_len_ptr);
  }
  if (auto r = UnSupportedInfoType<SQLGetInfoBitmask>(info_type); r.Ok()) {
    return r->InfoValToResponse(info_value_ptr, str_len_ptr);
  }

  auto status_record =
      InvalidType("SQLGetInfoInternal - Invalid infoType: ", info_type);
  LOG(ERROR) << "SQLGetInfo::InvalidType:: " << status_record.message;
  return LogAndReturnCode(*handle, status_record);
}

SQLRETURN SQLGetInfoStringInternal(SQLHDBC connection_handle,
                                   SQLUSMALLINT info_type,
                                   SQLSMALLINT in_buffer_len,
                                   std::string* out_value) {
  LOG(INFO) << "SQLGetInfoStringInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result = ValidateConnectionHandle(
      connection_handle, info_type != SQL_DRIVER_ODBC_VER);
  if (!handle_result) {
    LOG(ERROR) << "SQLGetInfo::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  ConnectionHandle* handle = *handle_result;

  if (in_buffer_len < 0) {
    std::string mesg = "Invalid Input BufferLength";
    auto status_record = StatusRecord{SQLStates::k_HY090(), mesg};
    LOG(ERROR) << "SQLGetInfo:: " << mesg;
    return LogAndReturnCode(*handle, status_record);
  }

  switch (info_type) {
    case SQL_DATA_SOURCE_NAME:
      if (out_value) *out_value = handle->GetDsn().dsn_name;
      return SQL_SUCCESS;
    case SQL_DATABASE_NAME:
      if (out_value) *out_value = handle->GetDsn().catalog;
      return SQL_SUCCESS;
    case SQL_DRIVER_ODBC_VER:
      if (out_value) *out_value = kDriverOdbcVer;
      return SQL_SUCCESS;
    default:
      break;
  }

  if (auto r = SupportedInfoType<SQLGetInfoSqlChar>(info_type); r.Ok()) {
    if (out_value) {
      *out_value =
          r->info_val ? reinterpret_cast<char const*>(r->info_val) : "";
    }
    return SQL_SUCCESS;
  }
  if (auto r = UnSupportedInfoType<SQLGetInfoSqlChar>(info_type); r.Ok()) {
    if (out_value) {
      *out_value =
          r->info_val ? reinterpret_cast<char const*>(r->info_val) : "";
    }
    return SQL_SUCCESS;
  }

  auto status_record =
      InvalidType("SQLGetInfoInternal - Invalid infoType: ", info_type);
  LOG(ERROR) << "SQLGetInfo::InvalidType:: " << status_record.message;
  return LogAndReturnCode(*handle, status_record);
}

SQLRETURN SQLPrimaryKeysInternal(SQLHSTMT stmt_handle,
                                 SQLCHAR const* catalog_name,
                                 SQLSMALLINT catalog_name_len,
                                 SQLCHAR const* schema_name,
                                 SQLSMALLINT schema_name_len,
                                 SQLCHAR const* table_name,
                                 SQLSMALLINT table_name_len) {
  LOG(INFO) << "SQLPrimaryKeysInternal:: Start";
  SQLRETURN rc = SQL_SUCCESS;
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLPrimaryKeys::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  StatementHandle& handle = *(*handle_result);

  if (!IsValidStringLength(catalog_name_len) ||
      !IsValidStringLength(schema_name_len) ||
      !IsValidStringLength(table_name_len)) {
    LOG(ERROR) << "SQLPrimaryKeys:: Invalid string or buffer length";
    return LogAndReturnCode(
        handle,
        StatusRecord{SQLStates::k_HY090(), "Invalid string or buffer length"});
  }

  std::string catalog_str;
  if (catalog_name == nullptr || catalog_name_len == 0) {
    if (handle.GetConnectionHandle() != nullptr) {
      catalog_str = GetCurrentCatalog(*handle.GetConnectionHandle());
      catalog_name = reinterpret_cast<SQLCHAR const*>(catalog_str.data());
      catalog_name_len = static_cast<SQLSMALLINT>(catalog_str.size());
    }
  }

  StatusRecordOr<ResultSet> rs_status_record_or =
      FetchPKResultSetFromTableMetaData(
          handle, SqlCharToString(catalog_name, catalog_name_len),
          catalog_name_len, SqlCharToString(schema_name, schema_name_len),
          schema_name_len, SqlCharToString(table_name, table_name_len),
          table_name_len);
  if (!rs_status_record_or) {
    LOG(ERROR) << "SQLPrimaryKeys::FetchResultSetFromTableMetaData:: "
               << rs_status_record_or.GetStatusRecord().message;
    return LogAndReturnCode(handle, rs_status_record_or);
  }
  auto max_rows_status = handle.GetAttribute(SQL_ATTR_MAX_ROWS);
  if (!max_rows_status) {
    LOG(ERROR) << "SQLPrimaryKeys::GetAttribute:: "
               << max_rows_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, max_rows_status);
  }
  SQLULEN max_rows = *max_rows_status;
  ResultSet& result_set = *rs_status_record_or;
  auto& rs_rows = result_set.rows;
  if (max_rows > 0 && max_rows < rs_rows.size()) {
    rs_rows.erase(rs_rows.begin() + max_rows, rs_rows.end());
  }
  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());
  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.SetConnectionHandle(&conn_handle);

  auto table_schema =
      BuildTableSchemaFromRowSchema(result_set.row_schema, kPrimaryKeysMap);
  if (!table_schema) {
    LOG(ERROR) << "SQLPrimaryKeys::BuildTableSchemaFromRowSchema:: "
               << table_schema.GetStatusRecord().message;
    return LogAndReturnCode(handle, table_schema);
  }

  TableReference table_fields;
  auto ird_status =
      StatementHandle::PopulateIrd(ird, *table_schema, table_fields, true);
  if (!ird_status.ok()) {
    LOG(ERROR) << "SQLPrimaryKeys::PopulateIrd:: " << ird_status.message;
    return LogAndReturnCode(handle, ird_status);
  }
  // Store the resultset in statement handle.
  handle.SetResultSet(result_set);
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  return rc;
}

namespace {

struct ColumnPrivilegeField {
  char const* name;
  SQLSMALLINT size;
  SQLSMALLINT nullable;
};

constexpr ColumnPrivilegeField kColumnPrivilegeFields[] = {
    {"TABLE_CAT", 128, SQL_NULLABLE},   {"TABLE_SCHEM", 1024, SQL_NULLABLE},
    {"TABLE_NAME", 1024, SQL_NO_NULLS}, {"COLUMN_NAME", 128, SQL_NO_NULLS},
    {"GRANTOR", 1024, SQL_NULLABLE},    {"GRANTEE", 1024, SQL_NO_NULLS},
    {"PRIVILEGE", 32, SQL_NO_NULLS},    {"IS_GRANTABLE", 3, SQL_NULLABLE},
};

// For SQL_NTS, look for a zero wire unit without reading more than the
// advertised limit plus the terminator. Explicit lengths do not require a
// null terminator and may describe an empty buffer.
StatusRecord ValidatePrivilegeName(void const* name, SQLSMALLINT length,
                                   SQLUSMALLINT max_length, SQLULEN unit_size) {
  if (length < 0 && length != SQL_NTS) {
    return {SQLStates::k_HY090(), "Invalid name length"};
  }
  if (name == nullptr) return StatusRecord::Ok();
  if (length == SQL_NTS) {
    auto const* bytes = static_cast<unsigned char const*>(name);
    for (SQLULEN i = 0; i <= max_length; ++i) {
      bool zero = true;
      for (SQLULEN j = 0; j < unit_size; ++j) {
        if (bytes[i * unit_size + j] != 0) {
          zero = false;
          break;
        }
      }
      if (zero) return StatusRecord::Ok();
    }
  } else if (length <= max_length) {
    return StatusRecord::Ok();
  }
  return {SQLStates::k_HY090(), "Name exceeds maximum supported length"};
}

}  // namespace

SQLRETURN SQLColumnPrivilegesInternal(
    SQLHSTMT stmt_handle, void const* catalog_name,
    SQLSMALLINT catalog_name_len, void const* schema_name,
    SQLSMALLINT schema_name_len, void const* table_name,
    SQLSMALLINT table_name_len, void const* column_name,
    SQLSMALLINT column_name_len, SQLULEN unit_size) {
  namespace internal = google::cloud::odbc_bq_driver_internal;
  LOG(INFO) << "SQLColumnPrivilegesInternal:: Start";
  auto handle_result = ValidateStatementHandle(stmt_handle);
  if (!handle_result) return handle_result.GetCalculatedReturnCode();
  StatementHandle& handle = *(*handle_result);

  switch (handle.GetStmtState()) {
    case StmtStates::kStatementExecutedWithRs:
      return LogAndReturnCode(
          handle, StatusRecord{SQLStates::k_24000(), "Cursor is open"});
    case StmtStates::kStatementAsyncPrepare:
    case StmtStates::kStatementAsyncExecute:
    case StmtStates::kStatementStillExecuting:
    case StmtStates::kNeedsParams:
    case StmtStates::kNeedsPutData:
      return LogAndReturnCode(handle, StatusRecord{SQLStates::k_HY010(),
                                                   "Function sequence error"});
    default:
      break;
  }

  auto* conn = handle.GetConnectionHandle();
  if (conn == nullptr) {
    return LogAndReturnCode(handle,
                            StatusRecord{SQLStates::k_HY013(),
                                         "Internal connection handle is null"});
  }
  if (!conn->IsConnected()) {
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_08S01(),
                             "Connection to the data source is broken"});
  }
  auto metadata_id = handle.GetAttribute(SQL_ATTR_METADATA_ID);
  if (!metadata_id) return LogAndReturnCode(handle, metadata_id);

  if (table_name == nullptr ||
      (*metadata_id == SQL_TRUE &&
       (catalog_name == nullptr || schema_name == nullptr ||
        column_name == nullptr))) {
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_HY009(), "Required name is null"});
  }
  if (unit_size != 1 && unit_size != 2 && unit_size != 4) {
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_HY000(), "Invalid name unit size"});
  }

  struct NameArgument {
    void const* name;
    SQLSMALLINT length;
    SQLUSMALLINT max_length;
  };
  NameArgument const arguments[] = {
      {catalog_name, catalog_name_len, internal::kMaxCatalogNameLen},
      {schema_name, schema_name_len, internal::kMaxSchemaNameLen},
      {table_name, table_name_len, internal::kMaxTableNameLen},
      {column_name, column_name_len, internal::kMaxColNameLen},
  };
  for (auto const& argument : arguments) {
    auto status = ValidatePrivilegeName(argument.name, argument.length,
                                        argument.max_length, unit_size);
    if (!status.ok()) return LogAndReturnCode(handle, status);
  }

  try {
    // BigQuery IAM and column policies do not map directly to SQL column
    // grants. Expose the catalog schema without inventing privilege rows.
    ResultSet result_set;
    std::map<std::string, internal::ColumnSchema> metadata_schema;
    int index = 0;
    for (auto const& field : kColumnPrivilegeFields) {
      internal::ColumnSchema schema{index++, internal::BQDataType::kString};
      metadata_schema.emplace(field.name, schema);
      result_set.row_schema.emplace_back(schema);
    }
    auto table_schema =
        BuildTableSchemaFromRowSchema(result_set.row_schema, metadata_schema);
    if (!table_schema) return LogAndReturnCode(handle, table_schema);

    // Build and validate the new metadata before replacing the current IRD.
    DescriptorHandle new_ird(DescriptorType::kIRD);
    new_ird.SetConnectionHandle(conn);
    TableReference table_fields;
    auto status = StatementHandle::PopulateIrd(new_ird, *table_schema,
                                               table_fields, true);
    if (!status.ok()) return LogAndReturnCode(handle, status);
    SQLSMALLINT ordinal = 1;
    for (auto const& field : kColumnPrivilegeFields) {
      auto& record = new_ird.GetDescriptorRecord(ordinal++);
      status = record.SetConciseType(SQL_WVARCHAR, DescriptorType::kIRD);
      if (!status.ok()) return LogAndReturnCode(handle, status);
      record.type_name = "WVARCHAR";
      record.local_type_name = "WVARCHAR";
      record.length = field.size;
      record.precision = field.size;
      record.scale = 0;
      record.nullable = field.nullable;
      record.case_sensitive = SQL_FALSE;
      record.searchable = SQL_UNSEARCHABLE;
      status = record.SetDisplaySize(SQL_WVARCHAR, field.size, field.size);
      if (!status.ok()) return LogAndReturnCode(handle, status);
      status = record.SetOctetLength(SQL_WVARCHAR, field.size, field.size);
      if (!status.ok()) return LogAndReturnCode(handle, status);
    }

    auto& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
    ird.SetConnectionHandle(conn);
    status = ird.SetDescriptorRecords(new_ird.GetDescriptorRecords());
    if (!status.ok()) return LogAndReturnCode(handle, status);

    // Do not fetch pages or Storage API rows from a previous SQL statement.
    handle.GetPagingInfo() = {};
    handle.SetDSResults(DSResults{});
    handle.ClearReadRowsIterator();
    handle.ClearReadRowsStream();
    handle.SetResultSet(result_set);
    handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
    return SQL_SUCCESS;
  } catch (std::bad_alloc const&) {
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_HY001(), "Memory allocation failed"});
  }
}

SQLRETURN SQLSpecialColumnsInternal(
    SQLHSTMT stmt_handle, SQLUSMALLINT identifier_type,
    SQLCHAR const* catalog_name, SQLSMALLINT catalog_name_len,
    SQLCHAR const* schema_name, SQLSMALLINT schema_name_len,
    SQLCHAR const* table_name, SQLSMALLINT table_name_len,
    SQLUSMALLINT min_row_id_scope, SQLUSMALLINT col_nullable) {
  LOG(INFO) << "SQLSpecialColumnsInternal:: Start";
  SQLRETURN rc = SQL_SUCCESS;

  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLSpecialColumnsInternal::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  StatementHandle& handle = *(*handle_result);

  if (identifier_type != SQL_BEST_ROWID && identifier_type != SQL_ROWVER) {
    LOG(ERROR) << "SQLSpecialColumnsInternal:: Invalid identifier_type";
    StatusRecord status_record{SQLStates::k_HY097(), "Invalid identifier_type"};
    return LogAndReturnCode(handle, status_record);
  }

  if (min_row_id_scope != SQL_SCOPE_CURROW &&
      min_row_id_scope != SQL_SCOPE_TRANSACTION &&
      min_row_id_scope != SQL_SCOPE_SESSION) {
    LOG(ERROR) << "SQLSpecialColumnsInternal:: Invalid min_row_id_scope";
    StatusRecord status_record{SQLStates::k_HY098(),
                               "Invalid min_row_id_scope"};
    return LogAndReturnCode(handle, status_record);
  }

  if (col_nullable != SQL_NO_NULLS && col_nullable != SQL_NULLABLE) {
    LOG(ERROR) << "SQLSpecialColumnsInternal:: Invalid col_nullable";
    StatusRecord status_record{SQLStates::k_HY099(), "Invalid col_nullable"};
    return LogAndReturnCode(handle, status_record);
  }

  if (!IsValidStringLength(catalog_name_len) ||
      !IsValidStringLength(schema_name_len) ||
      !IsValidStringLength(table_name_len)) {
    LOG(ERROR) << "SQLSpecialColumnsInternal:: Invalid string or buffer length";
    StatusRecord status_record{SQLStates::k_HY090(),
                               "Invalid string or buffer length"};
    return LogAndReturnCode(handle, status_record);
  }

  StatusRecordOr<ResultSet> rs_status_record_or = google::cloud::
      odbc_bq_driver_internal::FetchSpecialColumnsResultSetFromTableMetaData(
          handle, identifier_type,
          SqlCharToString(catalog_name, catalog_name_len), catalog_name_len,
          SqlCharToString(schema_name, schema_name_len), schema_name_len,
          SqlCharToString(table_name, table_name_len), table_name_len,
          min_row_id_scope, col_nullable);

  if (!rs_status_record_or) {
    LOG(ERROR) << "SQLSpecialColumnsInternal::FetchResultSet:: "
               << rs_status_record_or.GetStatusRecord().message;
    return LogAndReturnCode(handle, rs_status_record_or);
  }

  auto max_rows_status = handle.GetAttribute(SQL_ATTR_MAX_ROWS);
  if (!max_rows_status) {
    LOG(ERROR) << "SQLSpecialColumnsInternal::GetAttribute:: "
               << max_rows_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, max_rows_status);
  }
  SQLULEN max_rows = *max_rows_status;
  ResultSet& result_set = *rs_status_record_or;
  auto& rs_rows = result_set.rows;
  if (max_rows > 0 && max_rows < rs_rows.size()) {
    rs_rows.erase(rs_rows.begin() + max_rows, rs_rows.end());
  }

  if (handle.GetConnectionHandle() == nullptr) {
    LOG(ERROR)
        << "SQLSpecialColumnsInternal:: Internal connection handle is null";
    return LogAndReturnCode(handle,
                            StatusRecord{SQLStates::k_HY013(),
                                         "Internal connection handle is null"});
  }
  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());
  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.SetConnectionHandle(&conn_handle);

  auto table_schema = BuildTableSchemaFromRowSchema(
      result_set.row_schema,
      google::cloud::odbc_bq_driver_internal::kSpecialColumnsMap);
  if (!table_schema) {
    LOG(ERROR) << "SQLSpecialColumnsInternal::BuildTableSchemaFromRowSchema:: "
               << table_schema.GetStatusRecord().message;
    return LogAndReturnCode(handle, table_schema);
  }

  TableReference table_fields;
  auto ird_status =
      StatementHandle::PopulateIrd(ird, *table_schema, table_fields, true);
  if (!ird_status.ok()) {
    LOG(ERROR) << "SQLSpecialColumnsInternal::PopulateIrd:: "
               << ird_status.message;
    return LogAndReturnCode(handle, ird_status);
  }
  // Store the resultset in statement handle.
  handle.SetResultSet(result_set);
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  return rc;
}

SQLRETURN SQLForeignKeysInternal(
    SQLHSTMT stmt_handle, SQLCHAR const* pk_catalog_name,
    SQLSMALLINT pk_catalog_name_len, SQLCHAR const* pk_schema_name,
    SQLSMALLINT pk_schema_name_len, SQLCHAR const* pk_table_name,
    SQLSMALLINT pk_table_name_len, SQLCHAR const* fk_catalog_name,
    SQLSMALLINT fk_catalog_name_len, SQLCHAR const* fk_schema_name,
    SQLSMALLINT fk_schema_name_len, SQLCHAR const* fk_table_name,
    SQLSMALLINT fk_table_name_len) {
  LOG(INFO) << "SQLForeignKeysInternal:: Start";
  SQLRETURN rc = SQL_SUCCESS;
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLForeignKeys::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  if (!IsValidStringLength(pk_catalog_name_len) ||
      !IsValidStringLength(pk_schema_name_len) ||
      !IsValidStringLength(pk_table_name_len) ||
      !IsValidStringLength(fk_catalog_name_len) ||
      !IsValidStringLength(fk_schema_name_len) ||
      !IsValidStringLength(fk_table_name_len)) {
    LOG(ERROR) << "SQLForeignKeys:: Invalid string or buffer length";
    return LogAndReturnCode(
        handle,
        StatusRecord{SQLStates::k_HY090(), "Invalid string or buffer length"});
  }

  std::string pk_catalog_str;
  std::string fk_catalog_str;
  if (pk_catalog_name == nullptr || pk_catalog_name_len == 0 ||
      fk_catalog_name == nullptr || fk_catalog_name_len == 0) {
    if (handle.GetConnectionHandle() != nullptr) {
      std::string const current_catalog =
          GetCurrentCatalog(*handle.GetConnectionHandle());
      if (pk_catalog_name == nullptr || pk_catalog_name_len == 0) {
        pk_catalog_str = current_catalog;
        pk_catalog_name =
            reinterpret_cast<SQLCHAR const*>(pk_catalog_str.data());
        pk_catalog_name_len = static_cast<SQLSMALLINT>(pk_catalog_str.size());
      }
      if (fk_catalog_name == nullptr || fk_catalog_name_len == 0) {
        fk_catalog_str = current_catalog;
        fk_catalog_name =
            reinterpret_cast<SQLCHAR const*>(fk_catalog_str.data());
        fk_catalog_name_len = static_cast<SQLSMALLINT>(fk_catalog_str.size());
      }
    }
  }

  // First fetch the foreign keys from data source.
  StatusRecordOr<DSResults> ds_status_record_or =
      FetchForeignKeysFromDataSource(
          handle, SqlCharToString(pk_catalog_name, pk_catalog_name_len),
          pk_catalog_name_len,
          SqlCharToString(pk_schema_name, pk_schema_name_len),
          pk_schema_name_len, SqlCharToString(pk_table_name, pk_table_name_len),
          pk_table_name_len,
          SqlCharToString(fk_catalog_name, fk_catalog_name_len),
          fk_catalog_name_len,
          SqlCharToString(fk_schema_name, fk_schema_name_len),
          fk_schema_name_len, SqlCharToString(fk_table_name, fk_table_name_len),
          fk_table_name_len);
  if (!ds_status_record_or) {
    LOG(ERROR) << "SQLForeignKeys::FetchForeignKeysFromDataSource:: "
               << ds_status_record_or.GetStatusRecord().message;
    return LogAndReturnCode(handle, ds_status_record_or);
  }
  // Process the DSResults and convert to ResultSet.
  StatusRecordOr<ResultSet> rs_status_record_or =
      ProcessQueryResults(*ds_status_record_or);
  if (!rs_status_record_or) {
    LOG(ERROR) << "SQLForeignKeys::ProcessQueryResults:: "
               << rs_status_record_or.GetStatusRecord().message;
    return LogAndReturnCode(handle, rs_status_record_or);
  }
  auto max_rows_status = handle.GetAttribute(SQL_ATTR_MAX_ROWS);
  if (!max_rows_status) {
    LOG(ERROR) << "SQLForeignKeys::GetAttribute:: "
               << max_rows_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, max_rows_status);
  }
  SQLULEN max_rows = *max_rows_status;
  ResultSet& result_set = *rs_status_record_or;
  auto& rs_rows = result_set.rows;
  if (max_rows > 0 && max_rows < rs_rows.size()) {
    rs_rows.erase(rs_rows.begin() + max_rows, rs_rows.end());
  }
  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());
  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.SetConnectionHandle(&conn_handle);

  auto table_schema =
      BuildTableSchemaFromRowSchema(result_set.row_schema, kForeignKeysMap);
  if (!table_schema) {
    LOG(ERROR) << "SQLForeignKeys::BuildTableSchemaFromRowSchema:: "
               << table_schema.GetStatusRecord().message;
    return LogAndReturnCode(handle, table_schema);
  }

  TableReference table_fields;
  auto ird_status =
      StatementHandle::PopulateIrd(ird, *table_schema, table_fields, true);
  if (!ird_status.ok()) {
    LOG(ERROR) << "SQLForeignKeys::PopulateIrd:: " << ird_status.message;
    return LogAndReturnCode(handle, ird_status);
  }
  // Store the resultset in statement handle.
  handle.SetResultSet(result_set);
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  return rc;
}

SQLRETURN SQLTablesInternal(SQLHSTMT stmt_handle, SQLCHAR* catalog_name,
                            SQLSMALLINT catalog_name_len, SQLCHAR* schema_name,
                            SQLSMALLINT schema_name_len, SQLCHAR* table_name,
                            SQLSMALLINT table_name_len, SQLCHAR* table_type,
                            SQLSMALLINT table_type_len) {
  LOG(INFO) << "SQLTablesInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLTables::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  StatusRecordOr<SQLULEN> attr_status =
      handle.GetAttribute(SQL_ATTR_METADATA_ID);
  if (!attr_status) {
    LOG(ERROR) << "SQLTables::GetAttribute:: "
               << attr_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, attr_status);
  }
  SQLULEN metadata_id = *attr_status;

  auto input_param_status = ValidateInputParameters(
      catalog_name, catalog_name_len, schema_name, schema_name_len, table_name,
      table_name_len, table_type_len, metadata_id);
  if (!input_param_status.ok()) {
    LOG(ERROR) << "SQLTables::ValidateInputParameters:: "
               << input_param_status.message;
    return LogAndReturnCode(handle, input_param_status);
  }

  if (handle.GetConnectionHandle() == nullptr) {
    LOG(ERROR) << "SQLTables:: Internal connection handle is null";
    return LogAndReturnCode(handle,
                            StatusRecord{SQLStates::k_HY013(),
                                         "Internal connection handle is null"});
  }
  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());
  std::string catalog_str;
  if (catalog_name == nullptr || catalog_name_len == 0) {
    catalog_str = GetCurrentCatalog(conn_handle);
    if (!catalog_str.empty()) {
      catalog_name = reinterpret_cast<SQLCHAR*>(catalog_str.data());
      catalog_name_len = static_cast<SQLSMALLINT>(catalog_str.size());
    }
  }

  std::string project_filter =
      SqlCharToString(catalog_name, catalog_name_len, kMatchAll);
  std::string dataset_filter =
      SqlCharToString(schema_name, schema_name_len, kMatchAll);
  std::string table_filter =
      SqlCharToString(table_name, table_name_len, kMatchAll);
  std::string table_type_filter =
      SqlCharToString(table_type, table_type_len, kMatchAll);

  if (!metadata_id && dataset_filter == kMatchAll) {
    auto const dsn = conn_handle.GetDsn();
    if (dsn.filter_tables_on_default_dataset && !dsn.default_dataset.empty()) {
      // The configured default dataset is an exact identifier, not something
      // the application asked us to pattern-match, so escape any LIKE
      // metacharacters in it. Without this a name like "ODBC_TEST_DATASET"
      // would treat each '_' as a single-character wildcard: it would report
      // tables from datasets that were never configured (e.g.
      // "ODBCxTESTyDATASET"), and would force a full datasets.list plus
      // client-side matching instead of addressing the dataset directly.
      dataset_filter = EscapeOdbcPattern(dsn.default_dataset);
    }
  }
  if (!conn_handle.IsConnected()) {
    LOG(ERROR) << "SQLTables:: Connection to the data source is broken";
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_08S01(),
                             "Connection to the data source is broken"});
  }
  std::shared_ptr<ODBCBQClient> bq_client_ptr = conn_handle.GetClient();
  if (!bq_client_ptr) {
    LOG(ERROR) << "SQLTables:: Error establishing Datasource connection";
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_HY000(),
                             "Error establishing Datasource connection"});
  }
  ODBCBQClient& bq_client = *bq_client_ptr;
  StatusRecordOr<ResultSet> result_set_status;

  if (!metadata_id && project_filter == SQL_ALL_CATALOGS &&
      dataset_filter.empty() && table_filter.empty()) {
    result_set_status = GetResultSetForProjects(
        bq_client, metadata_id, conn_handle.GetDsn().additional_projects,
        conn_handle.GetDsn().allowed_projects);
  } else if (!metadata_id && project_filter.empty() &&
             dataset_filter == SQL_ALL_SCHEMAS && table_filter.empty()) {
    result_set_status =
        GetResultSetForDatasets(bq_client, metadata_id, kMatchAll,
                                conn_handle.GetDsn().additional_projects,
                                conn_handle.GetDsn().allowed_projects);
  } else if (!metadata_id && project_filter.empty() && dataset_filter.empty() &&
             table_filter.empty() && table_type_filter == SQL_ALL_TABLE_TYPES) {
    result_set_status = CreateResultSetForTableTypes();
  } else {
    result_set_status =
        GetResultSetForTables(handle, bq_client, project_filter, dataset_filter,
                              table_filter, table_type_filter, metadata_id);
  }
  if (!result_set_status) {
    LOG(ERROR) << "SQLTables::ResultSet:: "
               << result_set_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, result_set_status);
  }

  auto max_rows_status = handle.GetAttribute(SQL_ATTR_MAX_ROWS);
  if (!max_rows_status) {
    LOG(ERROR) << "SQLTables::GetAttribute:: "
               << max_rows_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, max_rows_status);
  }
  SQLULEN max_rows = *max_rows_status;
  ResultSet& result_set = *result_set_status;
  auto& rs_rows = result_set.rows;
  if (max_rows > 0 && max_rows < rs_rows.size()) {
    rs_rows.erase(rs_rows.begin() + max_rows, rs_rows.end());
  }

  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.SetConnectionHandle(&conn_handle);
  auto table_schema =
      BuildTableSchemaFromRowSchema(result_set.row_schema, kSchema);
  if (!table_schema) {
    LOG(ERROR) << "SQLTables::BuildTableSchemaFromRowSchema:: "
               << table_schema.GetStatusRecord().message;
    return LogAndReturnCode(handle, table_schema);
  }

  TableReference table_fields;
  auto ird_status =
      StatementHandle::PopulateIrd(ird, *table_schema, table_fields, true);
  if (!ird_status.ok()) {
    LOG(ERROR) << "SQLTables::PopulateIrd:: " << ird_status.message;
    return LogAndReturnCode(handle, ird_status);
  }

  handle.SetResultSet(result_set);
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  return SQL_SUCCESS;
}

SQLRETURN SQLColumnsInternal(SQLHSTMT stmt_handle, SQLCHAR* catalog_name,
                             SQLSMALLINT catalog_name_len, SQLCHAR* schema_name,
                             SQLSMALLINT schema_name_len, SQLCHAR* table_name,
                             SQLSMALLINT table_name_len, SQLCHAR* column_name,
                             SQLSMALLINT column_name_len) {
  LOG(INFO) << "SQLColumnsInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLColumns::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  StatusRecordOr<SQLULEN> attr_status =
      handle.GetAttribute(SQL_ATTR_METADATA_ID);
  if (!attr_status) {
    LOG(ERROR) << "SQLColumns::GetAttribute:: "
               << attr_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, attr_status);
  }
  SQLULEN metadata_id = *attr_status;

  if (handle.GetConnectionHandle() == nullptr) {
    LOG(ERROR) << "SQLColumns:: Internal connection handle is null";
    return LogAndReturnCode(handle,
                            StatusRecord{SQLStates::k_HY013(),
                                         "Internal connection handle is null"});
  }

  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());
  if (!conn_handle.IsConnected()) {
    LOG(ERROR) << "SQLColumns:: Connection to the data source is broken";
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_08S01(),
                             "Connection to the data source is broken"});
  }

  std::string catalog_str;
  if ((catalog_name == nullptr && IsValidStringLength(catalog_name_len)) ||
      catalog_name_len == 0) {
    catalog_str = GetCurrentCatalog(conn_handle);
    catalog_name = reinterpret_cast<SQLCHAR*>(catalog_str.data());
    catalog_name_len = static_cast<SQLSMALLINT>(catalog_str.size());
  }

  auto input_param_status = ValidateColumnParameters(
      catalog_name, catalog_name_len, schema_name, schema_name_len, table_name,
      table_name_len, column_name, column_name_len, metadata_id);
  if (!input_param_status.ok()) {
    LOG(ERROR) << "SQLColumns::ValidateColumnParameters:: "
               << input_param_status.message;
    return LogAndReturnCode(handle, input_param_status);
  }
  // catalog_name cannot be search pattern.
  std::string s_catalog_name = SqlCharToString(catalog_name, catalog_name_len);
  // Rest of the arguments can have search pattern characters.
  std::string s_dataset_name =
      SqlCharToString(schema_name, schema_name_len, kMatchAll);
  std::string s_table_name =
      SqlCharToString(table_name, table_name_len, kMatchAll);
  std::string s_column_name =
      SqlCharToString(column_name, column_name_len, kMatchAll);
  if (!metadata_id && s_dataset_name == kMatchAll) {
    auto const dsn = conn_handle.GetDsn();
    if (dsn.filter_tables_on_default_dataset && !dsn.default_dataset.empty()) {
      s_dataset_name = dsn.default_dataset;
    }
  }

  // For metadata_id == SQL_TRUE, all parameters are ID Arguments.
  // Sanitize the ID arguments before fetching data from BQ.
  // For sanitization rules see:
  // https://learn.microsoft.com/en-us/sql/odbc/reference/develop-app/identifier-arguments?view=sql-server-ver16
  if (metadata_id == SQL_TRUE) {
    // We don't sanitize catalog name to uppercase because BigQquery doesn't
    // allow it.
    SanitizeIdentifierArgument(s_dataset_name);
    SanitizeIdentifierArgument(s_table_name);
    SanitizeIdentifierArgument(s_column_name);
  }

  // Fetch BQ Table. This particular call fetches a single table.
  auto filtered_tables_data_status = FetchBQTablesData(
      handle, s_catalog_name, s_dataset_name, s_table_name, metadata_id);
  if (!filtered_tables_data_status) {
    LOG(ERROR) << "SQLColumns::FetchBQTablesData:: "
               << filtered_tables_data_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, filtered_tables_data_status);
  }

  // Process Table Results for each table returned from the list above.
  auto max_rows_status = handle.GetAttribute(SQL_MAX_ROWS);
  if (!max_rows_status) {
    LOG(ERROR) << "SQLColumns::GetAttribute:: "
               << max_rows_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, max_rows_status);
  }
  SQLULEN max_rows = *max_rows_status;

  ResultSet final_result_set;
  for (auto const& bq_table : *filtered_tables_data_status) {
    StatusRecordOr<ResultSet> table_result_set_status =
        ProcessTableResults(conn_handle, bq_table, s_column_name, metadata_id);

    if (!table_result_set_status) {
      LOG(ERROR) << "SQLColumns::ProcessTableResults:: "
                 << table_result_set_status.GetStatusRecord().message;
      return LogAndReturnCode(handle, table_result_set_status);
    }
    auto const& new_rows = table_result_set_status->rows;
    if (!new_rows.empty()) {
      if (final_result_set.row_schema.empty()) {
        final_result_set.row_schema = table_result_set_status->row_schema;
      }

      for (auto const& row : new_rows) {
        if (max_rows != 0 && final_result_set.rows.size() >= max_rows) {
          break;
        }
        final_result_set.rows.push_back(row);
      }

      if (max_rows != 0 && final_result_set.rows.size() >= max_rows) {
        break;
      }
    }
  }

  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  auto table_schema = BuildTableSchemaFromRowSchema(final_result_set.row_schema,
                                                    kODBCColumnsMap);
  if (!table_schema) {
    LOG(ERROR) << "SQLColumns::BuildTableSchemaFromRowSchema:: "
               << table_schema.GetStatusRecord().message;
    return LogAndReturnCode(handle, table_schema);
  }

  TableReference table_fields;
  ird.SetConnectionHandle(&conn_handle);
  auto ird_status =
      StatementHandle::PopulateIrd(ird, *table_schema, table_fields, true);
  if (!ird_status.ok()) {
    LOG(ERROR) << "SQLColumns::PopulateIrd:: " << ird_status.message;
    return LogAndReturnCode(handle, ird_status);
  }

  if (!final_result_set.rows.empty()) {
    handle.SetResultSet(final_result_set);
    handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  } else {
    handle.SetStmtState(StmtStates::kStatementExecutedWithoutRs);
  }

  return SQL_SUCCESS;
}

SQLRETURN SQLProcedureInternal(SQLHSTMT stmt_handle, SQLCHAR* catalog_name,
                               SQLSMALLINT catalog_name_len,
                               SQLCHAR* schema_name,
                               SQLSMALLINT schema_name_len, SQLCHAR* proc_name,
                               SQLSMALLINT proc_name_len) {
  LOG(INFO) << "SQLProcedureInternal:: Start";
  // Validate statement handle
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLProcedure::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  // Get metadata attribute
  StatusRecordOr<SQLULEN> attr_status =
      handle.GetAttribute(SQL_ATTR_METADATA_ID);
  if (!attr_status) {
    LOG(ERROR) << "SQLProcedure::GetAttribute:: "
               << attr_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, attr_status);
  }
  SQLULEN metadata_id = *attr_status;

  // Validate connection handle
  if (handle.GetConnectionHandle() == nullptr) {
    LOG(ERROR) << "SQLProcedure::Internal connection handle is null";
    return LogAndReturnCode(handle,
                            StatusRecord{SQLStates::k_HY013(),
                                         "Internal connection handle is null"});
  }
  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());

  if (!conn_handle.IsConnected()) {
    LOG(ERROR) << "SQLProcedure::Connection to the data source is broken";
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_08S01(),
                             "Connection to the data source is broken"});
  }

  std::string catalog_str;
  if ((catalog_name == nullptr && IsValidStringLength(catalog_name_len)) ||
      catalog_name_len == 0) {
    catalog_str = GetCurrentCatalog(conn_handle);
    catalog_name = reinterpret_cast<SQLCHAR*>(catalog_str.data());
    catalog_name_len = static_cast<SQLSMALLINT>(catalog_str.size());
  }

  // Validate input parameters
  auto input_param_status = ValidateProcedureColumnParameters(
      catalog_name, catalog_name_len, schema_name, schema_name_len, proc_name,
      proc_name_len, metadata_id);
  if (!input_param_status.Ok()) {
    LOG(ERROR) << "SQLProcedure::ValidateProcedureColumnParameters:: "
               << input_param_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, input_param_status);
  }

  // Convert parameters to strings
  std::string project_filter =
      SqlCharToString(catalog_name, catalog_name_len, kMatchAll);
  std::string dataset_filter =
      SqlCharToString(schema_name, schema_name_len, kMatchAll);
  std::string proc_filter =
      SqlCharToString(proc_name, proc_name_len, kMatchAll);

  auto filtered_procedure_data_status = FetchBQSQLProceduresData(
      handle, project_filter, dataset_filter, proc_filter, metadata_id);
  if (!filtered_procedure_data_status) {
    LOG(ERROR) << "SQLProcedure::FetchBQSQLProceduresData:: "
               << filtered_procedure_data_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, filtered_procedure_data_status);
  }

  auto max_rows_status = handle.GetAttribute(SQL_MAX_ROWS);
  if (!max_rows_status) {
    LOG(ERROR) << "SQLProcedure::GetAttribute:: "
               << max_rows_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, max_rows_status);
  }
  SQLULEN max_rows = *max_rows_status;

  ResultSet final_result_set;
  if (filtered_procedure_data_status.GetValue().empty()) {
    handle.SetResultSet(final_result_set);
    handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
    return SQL_SUCCESS;
  }

  StatusRecordOr<ResultSet> procedure_result_set_status =
      ProcessProcedures(filtered_procedure_data_status.GetValue());

  if (!procedure_result_set_status) {
    LOG(ERROR) << "SQLProcedure::ProcessProcedures:: "
               << procedure_result_set_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, procedure_result_set_status);
  }

  if (!procedure_result_set_status->rows.empty()) {
    if (final_result_set.row_schema.empty()) {
      final_result_set.row_schema = procedure_result_set_status->row_schema;
    }
    for (auto const& row : procedure_result_set_status->rows) {
      if (max_rows != 0 && final_result_set.rows.size() >= max_rows) {
        break;
      }
      final_result_set.rows.push_back(row);
    }
  }
  handle.SetResultSet(final_result_set);
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  return SQL_SUCCESS;
}

SQLRETURN SQLProcedureColumnsInternal(
    SQLHSTMT stmt_handle, SQLCHAR* catalog_name, SQLSMALLINT catalog_name_len,
    SQLCHAR* schema_name, SQLSMALLINT schema_name_len, SQLCHAR* proc_name,
    SQLSMALLINT proc_name_len, SQLCHAR* column_name,
    SQLSMALLINT column_name_len) {
  LOG(INFO) << "SQLProcedureColumnsInternal:: Start";
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLProcedureColumns::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  StatusRecordOr<SQLULEN> attr_status =
      handle.GetAttribute(SQL_ATTR_METADATA_ID);
  if (!attr_status) {
    LOG(ERROR) << "SQLProcedureColumns::GetAttribute:: "
               << attr_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, attr_status);
  }
  SQLULEN metadata_id = *attr_status;

  if (handle.GetConnectionHandle() == nullptr) {
    LOG(ERROR) << "SQLProcedureColumns:: Internal connection handle is null";
    return LogAndReturnCode(handle,
                            StatusRecord{SQLStates::k_HY013(),
                                         "Internal connection handle is null"});
  }

  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());
  if (!conn_handle.IsConnected()) {
    LOG(ERROR)
        << "SQLProcedureColumns::Connection to the data source is broken";
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_08S01(),
                             "Connection to the data source is broken"});
  }

  std::string catalog_str;
  if ((catalog_name == nullptr && IsValidStringLength(catalog_name_len)) ||
      catalog_name_len == 0) {
    catalog_str = GetCurrentCatalog(conn_handle);
    catalog_name = reinterpret_cast<SQLCHAR*>(catalog_str.data());
    catalog_name_len = static_cast<SQLSMALLINT>(catalog_str.size());
  }

  if (!IsValidStringLength(column_name_len)) {
    LOG(ERROR) << "SQLProcedureColumns:: Invalid column name length";
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_HY090(),
                             "Invalid buffer length - column name length is "
                             "invalid"});
  }

  auto input_param_status = ValidateProcedureColumnParameters(
      catalog_name, catalog_name_len, schema_name, schema_name_len, proc_name,
      proc_name_len, metadata_id);
  if (!input_param_status.Ok()) {
    LOG(ERROR) << "SQLProcedureColumns::ValidateProcedureColumnParameters:: "
               << input_param_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, input_param_status);
  }

  std::string s_catalog_name = SqlCharToString(catalog_name, catalog_name_len);
  std::string s_dataset_name =
      SqlCharToString(schema_name, schema_name_len, kMatchAll);
  std::string s_proc_name =
      SqlCharToString(proc_name, proc_name_len, kMatchAll);
  std::string s_column_name =
      SqlCharToString(column_name, column_name_len, kMatchAll);

  if (metadata_id == SQL_TRUE) {
    SanitizeIdentifierArgument(s_dataset_name);
    SanitizeIdentifierArgument(s_proc_name);
    SanitizeIdentifierArgument(s_column_name);
  }

  auto filtered_procedure_data_status = FetchBQProceduresData(
      handle, s_catalog_name, s_dataset_name, s_proc_name, metadata_id);

  if (!filtered_procedure_data_status) {
    LOG(ERROR) << "SQLProcedureColumns::FetchBQProceduresData:: "
               << filtered_procedure_data_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, filtered_procedure_data_status);
  }
  auto max_rows_status = handle.GetAttribute(SQL_MAX_ROWS);
  if (!max_rows_status) {
    LOG(ERROR) << "SQLProcedureColumns::GetAttribute:: "
               << max_rows_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, max_rows_status);
  }
  SQLULEN max_rows = *max_rows_status;

  ResultSet final_result_set;
  if (filtered_procedure_data_status.GetValue().empty()) {
    handle.SetResultSet(final_result_set);
    handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
    return SQL_SUCCESS;
  }

  for (auto const& bq_proc : *filtered_procedure_data_status) {
    StatusRecordOr<ResultSet> procedure_result_set_status =
        ProcessProcedureColumnResults(bq_proc, s_column_name, metadata_id);

    if (!procedure_result_set_status) {
      LOG(ERROR) << "SQLProcedureColumns::ProcessProcedureColumnResults:: "
                 << procedure_result_set_status.GetStatusRecord().message;
      return LogAndReturnCode(handle, procedure_result_set_status);
    }

    if (!procedure_result_set_status->rows.empty()) {
      if (final_result_set.row_schema.empty()) {
        final_result_set.row_schema = procedure_result_set_status->row_schema;
      }

      for (auto const& row : procedure_result_set_status->rows) {
        if (max_rows != 0 && final_result_set.rows.size() >= max_rows) {
          break;
        }
        final_result_set.rows.push_back(row);
      }
    }
  }

  handle.SetResultSet(final_result_set);
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  return SQL_SUCCESS;
}

SQLRETURN SQLStatisticsInternal(
    SQLHSTMT stmt_handle, SQLCHAR const* catalog_name,
    SQLSMALLINT catalog_name_len, SQLCHAR const* schema_name,
    SQLSMALLINT schema_name_len, SQLCHAR const* table_name,
    SQLSMALLINT table_name_len, SQLUSMALLINT unique, SQLUSMALLINT reserved) {
  StatusRecordOr<StatementHandle*> handle_result =
      ValidateStatementHandle(stmt_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLStatistics::ValidateStatementHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  StatementHandle& handle = *(*handle_result);

  if (!IsValidStringLength(catalog_name_len) ||
      !IsValidStringLength(schema_name_len) ||
      !IsValidStringLength(table_name_len)) {
    LOG(ERROR) << "SQLStatistics:: Invalid string or buffer length";
    return LogAndReturnCode(
        handle,
        StatusRecord{SQLStates::k_HY090(), "Invalid string or buffer length"});
  }

  if (handle.GetConnectionHandle() == nullptr) {
    LOG(ERROR) << "SQLStatistics:: Internal connection handle is null";
    return LogAndReturnCode(handle,
                            StatusRecord{SQLStates::k_HY013(),
                                         "Internal connection handle is null"});
  }
  ConnectionHandle& conn_handle = *(handle.GetConnectionHandle());

  // Resolve catalog (project). Per the spec, catalog_name is not a search
  // pattern. When null/empty, use the connection's current catalog.
  std::string s_catalog_name;
  if (catalog_name == nullptr || catalog_name_len == 0) {
    s_catalog_name = GetCurrentCatalog(conn_handle);
  } else {
    s_catalog_name = SqlCharToString(catalog_name, catalog_name_len);
  }

  // Per the spec, table_name is a required identifier argument (not a search
  // pattern). Applications may pass "dataset.table" in table_name with a null
  // schema_name; we split on '.' to extract the schema in that case.
  std::string s_schema_name = SqlCharToString(schema_name, schema_name_len);
  std::string s_table_name = SqlCharToString(table_name, table_name_len);

  if (s_schema_name.empty()) {
    // Try to parse "dataset.table" notation from table_name.
    auto const dot_pos = s_table_name.find('.');
    if (dot_pos != std::string::npos) {
      s_schema_name = s_table_name.substr(0, dot_pos);
      s_table_name = s_table_name.substr(dot_pos + 1);
    }
  }

  // If schema is still empty, fall back to the DSN's default dataset when
  // configured (matching the behaviour of SQLColumns).
  if (s_schema_name.empty()) {
    auto const dsn = conn_handle.GetDsn();
    if (dsn.filter_tables_on_default_dataset && !dsn.default_dataset.empty()) {
      s_schema_name = dsn.default_dataset;
    }
  }

  // Per the ODBC spec, table_name is a required argument — a null pointer
  // means "no table name specified" and is an error (HY009).
  // An empty string is treated as a valid (if unresolvable) identifier and
  // returns SQL_SUCCESS with an empty result set, consistent with Existing
  // driver.
  if (table_name == nullptr) {
    LOG(ERROR)
        << "SQLStatistics:: table_name is required (null pointer passed)";
    return LogAndReturnCode(
        handle, StatusRecord{SQLStates::k_HY009(),
                             "TableName is required for SQLStatistics"});
  }

  auto result_set_status = FetchStatisticsResultSet(
      handle, s_catalog_name, s_schema_name, s_table_name, unique, reserved);

  if (!result_set_status) {
    LOG(ERROR) << "SQLStatistics::FetchStatisticsResultSet:: "
               << result_set_status.GetStatusRecord().message;
    return LogAndReturnCode(handle, result_set_status);
  }

  ResultSet result_set = std::move(*result_set_status);

  // Apply SQL_ATTR_MAX_ROWS limit.
  auto max_rows_status = handle.GetAttribute(SQL_ATTR_MAX_ROWS);
  SQLULEN max_rows = 0;
  if (max_rows_status) {
    max_rows = *max_rows_status;
  }
  if (max_rows != 0 && result_set.rows.size() > max_rows) {
    result_set.rows.resize(max_rows);
  }

  // Populate the IRD so SQLNumResultCols / SQLDescribeCol work correctly.
  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.SetConnectionHandle(&conn_handle);

  auto table_schema =
      BuildTableSchemaFromRowSchema(result_set.row_schema, kStatisticsMap);
  if (!table_schema) {
    LOG(ERROR) << "SQLStatistics::BuildTableSchemaFromRowSchema:: "
               << table_schema.GetStatusRecord().message;
    return LogAndReturnCode(handle, table_schema);
  }

  TableReference table_fields;
  auto populate_status =
      StatementHandle::PopulateIrd(ird, *table_schema, table_fields, true);
  if (!populate_status.ok()) {
    LOG(ERROR) << "SQLStatistics::PopulateIrd:: " << populate_status.message;
    return LogAndReturnCode(handle, populate_status);
  }

  handle.SetResultSet(result_set);
  handle.SetStmtState(StmtStates::kStatementExecutedWithRs);
  return SQL_SUCCESS;
}

}  // namespace google::cloud::odbc_bq_driver
