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
#include "google/cloud/odbc/bq_driver/internal/odbc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_type_utils.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_lock.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include <algorithm>
#include <exception>
#include <new>
#include <string>
#include <utility>

namespace google::cloud::odbc_bq_driver {

using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::Diagnostics;
using google::cloud::odbc_bq_driver_internal::EnvironmentHandle;
using google::cloud::odbc_bq_driver_internal::HandleType;
using google::cloud::odbc_bq_driver_internal::IntValueToOutputBufferResponse;
using google::cloud::odbc_bq_driver_internal::IsDiagIdentifierString;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::StringValueToOutputBufferResponse;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;

static std::string const kPrefix = "[Google][ODBC BigQuery Driver] ";
static std::string const kIso9075 = "ISO 9075";
static std::string const kOdbc3 = "ODBC 3.0";
static std::vector<std::string> const kOdbcSubclasses = {
    SQLStates::k_01S00(), SQLStates::k_01S01(), SQLStates::k_01S02(),
    SQLStates::k_01S06(), SQLStates::k_01S07(), SQLStates::k_07S01(),
    SQLStates::k_08S01(), SQLStates::k_21S01(), SQLStates::k_21S02(),
    SQLStates::k_25S01(), SQLStates::k_25S02(), SQLStates::k_25S03(),
    SQLStates::k_42S01(), SQLStates::k_42S01(), SQLStates::k_42S11(),
    SQLStates::k_42S12(), SQLStates::k_42S21(), SQLStates::k_42S22(),
    SQLStates::k_HY095(), SQLStates::k_HY097(), SQLStates::k_HY098(),
    SQLStates::k_HY099(), SQLStates::k_HY100(), SQLStates::k_HY101(),
    SQLStates::k_HY105(), SQLStates::k_HY107(), SQLStates::k_HY109(),
    SQLStates::k_HY110(), SQLStates::k_HY111(), SQLStates::k_HYT00(),
    SQLStates::k_HYT01(), SQLStates::k_IM001(), SQLStates::k_IM002(),
    SQLStates::k_IM003(), SQLStates::k_IM004(), SQLStates::k_IM005(),
    SQLStates::k_IM006(), SQLStates::k_IM007(), SQLStates::k_IM008(),
    SQLStates::k_IM010(), SQLStates::k_IM011(), SQLStates::k_IM012()};

StatusRecordOr<Diagnostics> GetDiagnostics(SQLSMALLINT handleType,
                                           SQLHANDLE handle) {
  if (handle == nullptr) {
    return StatusRecordOr<Diagnostics>(
        StatusRecord{SQLStates::k_HY000(), "Handle is null pointer"},
        SQL_INVALID_HANDLE);
  }
  switch (handleType) {
    case SQL_HANDLE_ENV: {
      auto* handle_ptr = reinterpret_cast<EnvironmentHandle*>(handle);
      if (handle_ptr->kType != HandleType::kEnvHandle) {
        return StatusRecordOr<Diagnostics>(
            StatusRecord{SQLStates::k_HY000(), "Invalid handle type"},
            SQL_INVALID_HANDLE);
      }
      return handle_ptr->GetDiagnostics();
    }
    case SQL_HANDLE_DBC: {
      auto* handle_ptr = reinterpret_cast<ConnectionHandle*>(handle);
      if (handle_ptr->kType != HandleType::kConnHandle) {
        return StatusRecordOr<Diagnostics>(
            StatusRecord{SQLStates::k_HY000(), "Invalid handle type"},
            SQL_INVALID_HANDLE);
      }
      return handle_ptr->GetDiagnostics();
    }
    case SQL_HANDLE_STMT: {
      auto* handle_ptr = reinterpret_cast<StatementHandle*>(handle);
      if (handle_ptr->kType != HandleType::kStmtHandle) {
        return StatusRecordOr<Diagnostics>(
            StatusRecord{SQLStates::k_HY000(), "Invalid handle type"},
            SQL_INVALID_HANDLE);
      }
      return handle_ptr->GetDiagnostics();
    }
    case SQL_HANDLE_DESC: {
      auto* handle_ptr = reinterpret_cast<DescriptorHandle*>(handle);
      if (handle_ptr->kType != HandleType::kDescHandle) {
        return StatusRecordOr<Diagnostics>(
            StatusRecord{SQLStates::k_HY000(), "Invalid handle type"},
            SQL_INVALID_HANDLE);
      }
      return handle_ptr->GetDiagnostics();
    }
    default:
      return StatusRecord{SQLStates::k_HY000(), "handleType is not recognized"};
  }
}

namespace {

SQLRETURN ExtractDiagStringField(Diagnostics& diagnostics,
                                 SQLSMALLINT rec_number,
                                 SQLSMALLINT diag_identifier,
                                 std::string* out_value) {
  if (diag_identifier == SQL_DIAG_DYNAMIC_FUNCTION) {
    if (out_value) {
      *out_value = diagnostics.GetHeaderRecord().function;
    }
    return SQL_SUCCESS;
  }

  // recNumber validation
  if (rec_number <= 0) {
    LOG(ERROR) << "SQLGetDiagField:: recNumber is less than 1";
    return SQL_ERROR;
  }
  if (static_cast<unsigned>(rec_number) >
      diagnostics.GetStatusRecords().size()) {
    LOG(WARNING)
        << "SQLGetDiagField:: There is no Status Record for such recNumber";
    return SQL_NO_DATA;
  }

  auto const& status_record = diagnostics.GetStatusRecords()[rec_number - 1];
  std::string value;
  switch (diag_identifier) {
    case SQL_DIAG_SQLSTATE:
      value = status_record.sql_state;
      break;
    case SQL_DIAG_MESSAGE_TEXT:
      value = kPrefix + status_record.message;
      break;
    case SQL_DIAG_CONNECTION_NAME:
      value = status_record.connection_name;
      break;
    case SQL_DIAG_SERVER_NAME:
      value = status_record.server_name;
      break;
    case SQL_DIAG_CLASS_ORIGIN:
      value =
          absl::StartsWith(status_record.sql_state, "IM") ? kOdbc3 : kIso9075;
      break;
    case SQL_DIAG_SUBCLASS_ORIGIN:
      value = (std::find(kOdbcSubclasses.begin(), kOdbcSubclasses.end(),
                         status_record.sql_state) != kOdbcSubclasses.end())
                  ? kOdbc3
                  : kIso9075;
      break;
    default:
      LOG(ERROR) << "SQLGetDiagField:: diagIdentifier is invalid";
      return SQL_ERROR;
  }
  if (out_value) {
    *out_value = std::move(value);
  }
  return SQL_SUCCESS;
}

StatusRecord CurrentExceptionToStatusRecord(char const* api_name) {
  char const* name = api_name != nullptr ? api_name : "ODBC API";
  if (!std::current_exception()) {
    LOG(ERROR) << name
               << ":: ReportApiException called without active exception";
    return StatusRecord{SQLStates::k_HY000(),
                        std::string("Unhandled exception in ") + name};
  }
  try {
    throw;
  } catch (std::bad_alloc const&) {
    LOG(ERROR) << name << ":: Memory allocation failure (std::bad_alloc)";
    return StatusRecord{SQLStates::k_HY001(),
                        std::string("Memory allocation error in ") + name};
  } catch (std::exception const& ex) {
    LOG(ERROR) << name << ":: Unhandled C++ exception: " << ex.what();
    return StatusRecord{
        SQLStates::k_HY000(),
        std::string("Unhandled exception in ") + name + ": " + ex.what()};
  } catch (...) {
    LOG(ERROR) << name << ":: Unhandled unknown C++ exception";
    return StatusRecord{SQLStates::k_HY000(),
                        std::string("Unhandled unknown exception in ") + name};
  }
}

void AttachDiagnosticToHandle(SQLSMALLINT handle_type, SQLHANDLE handle,
                              StatusRecord const& record) {
  if (handle == nullptr) {
    return;
  }
  HandleLock lock(handle, handle_type);
  if (!lock.isLocked()) {
    return;
  }
  switch (handle_type) {
    case SQL_HANDLE_ENV: {
      auto* env_handle = reinterpret_cast<EnvironmentHandle*>(handle);
      if (env_handle->kType == HandleType::kEnvHandle) {
        env_handle->GetDiagnostics().AddStatusRecord(record);
      }
      break;
    }
    case SQL_HANDLE_DBC: {
      auto* conn_handle = reinterpret_cast<ConnectionHandle*>(handle);
      if (conn_handle->kType == HandleType::kConnHandle) {
        conn_handle->GetDiagnostics().AddStatusRecord(record);
      }
      break;
    }
    case SQL_HANDLE_STMT: {
      auto* stmt_handle = reinterpret_cast<StatementHandle*>(handle);
      if (stmt_handle->kType == HandleType::kStmtHandle) {
        stmt_handle->GetDiagnostics().AddStatusRecord(record);
      }
      break;
    }
    case SQL_HANDLE_DESC: {
      auto* desc_handle = reinterpret_cast<DescriptorHandle*>(handle);
      if (desc_handle->kType == HandleType::kDescHandle) {
        desc_handle->GetDiagnostics().AddStatusRecord(record);
      }
      break;
    }
    default:
      break;
  }
}

}  // namespace

SQLRETURN SQLGetDiagFieldInternal(SQLSMALLINT handle_type, SQLHANDLE handle,
                                  SQLSMALLINT rec_number,
                                  SQLSMALLINT diag_identifier,
                                  SQLPOINTER diag_info,
                                  SQLSMALLINT diag_info_buffer_len,
                                  SQLSMALLINT* diag_info_string_len) {
  LOG(INFO) << "SQLGetDiagFieldInternal:: Start";
  StatusRecordOr<Diagnostics> diagnostic_status =
      GetDiagnostics(handle_type, handle);
  if (!diagnostic_status) {
    LOG(ERROR) << "SQLGetDiagField::GetDiagnostics:: "
               << diagnostic_status.GetStatusRecord().message;
    return diagnostic_status.GetCalculatedReturnCode();
  }
  Diagnostics diagnostics = *diagnostic_status;

  if (IsDiagIdentifierString(diag_identifier)) {
    if (diag_info_buffer_len < 0) {
      LOG(ERROR) << "SQLGetDiagField:: Buffer length is negative";
      return SQL_ERROR;
    }
    std::string field_value;
    SQLRETURN rc = ExtractDiagStringField(diagnostics, rec_number,
                                          diag_identifier, &field_value);
    if (rc != SQL_SUCCESS) {
      return rc;
    }
    StatusRecord result = StringValueToOutputBufferResponse(
        field_value, diag_info, diag_info_buffer_len, diag_info_string_len);
    return result.CalculateReturnCode();
  }

  // Header Record numeric diagnostics:
  auto const& header_record = diagnostics.GetHeaderRecord();
  switch (diag_identifier) {
    case SQL_DIAG_DYNAMIC_FUNCTION_CODE:
      return IntValueToOutputBufferResponse(header_record.function_code,
                                            diag_info, diag_info_string_len);
    case SQL_DIAG_CURSOR_ROW_COUNT:
      return IntValueToOutputBufferResponse(header_record.cursor_row_count,
                                            diag_info, diag_info_string_len);
    case SQL_DIAG_ROW_COUNT:
      return IntValueToOutputBufferResponse(header_record.row_count, diag_info,
                                            diag_info_string_len);
    case SQL_DIAG_NUMBER:
      return IntValueToOutputBufferResponse<SQLINTEGER>(
          diagnostics.GetStatusRecords().size(), diag_info,
          diag_info_string_len);
    default:
      break;
  }

  // recNumber validation
  if (rec_number <= 0) {
    LOG(ERROR) << "SQLGetDiagField:: recNumber is less than 1";
    return SQL_ERROR;
  }
  if (static_cast<unsigned>(rec_number) >
      diagnostics.GetStatusRecords().size()) {
    LOG(WARNING)
        << "SQLGetDiagField:: There is no Status Record for such recNumber";
    return SQL_NO_DATA;
  }

  // Status Records numeric diagnostics:
  auto const& status_record = diagnostics.GetStatusRecords()[rec_number - 1];
  switch (diag_identifier) {
    case SQL_DIAG_NATIVE:
      return IntValueToOutputBufferResponse(status_record.native_error_code,
                                            diag_info, diag_info_string_len);
    case SQL_DIAG_COLUMN_NUMBER:
      return IntValueToOutputBufferResponse(status_record.column_number,
                                            diag_info, diag_info_string_len);
    case SQL_DIAG_ROW_NUMBER:
      return IntValueToOutputBufferResponse(status_record.row_number, diag_info,
                                            diag_info_string_len);
    default:
      break;
  }
  // diagIdentifier is invalid
  LOG(ERROR) << "SQLGetDiagField:: diagIdentifier is invalid";
  return SQL_ERROR;
}

SQLRETURN SQLGetDiagFieldStringInternal(SQLSMALLINT handle_type,
                                        SQLHANDLE handle,
                                        SQLSMALLINT rec_number,
                                        SQLSMALLINT diag_identifier,
                                        SQLSMALLINT diag_info_buffer_len,
                                        std::string* out_value) {
  LOG(INFO) << "SQLGetDiagFieldStringInternal:: Start";
  StatusRecordOr<Diagnostics> diagnostic_status =
      GetDiagnostics(handle_type, handle);
  if (!diagnostic_status) {
    LOG(ERROR) << "SQLGetDiagField::GetDiagnostics:: "
               << diagnostic_status.GetStatusRecord().message;
    return diagnostic_status.GetCalculatedReturnCode();
  }
  if (diag_info_buffer_len < 0) {
    LOG(ERROR) << "SQLGetDiagField:: Buffer length is negative";
    return SQL_ERROR;
  }
  return ExtractDiagStringField(*diagnostic_status, rec_number, diag_identifier,
                                out_value);
}

SQLRETURN SQLGetDiagRecInternal(SQLSMALLINT handle_type, SQLHANDLE handle,
                                SQLSMALLINT rec_number, SQLCHAR* sql_state,
                                SQLINTEGER* native_error, SQLCHAR* message_text,
                                SQLSMALLINT message_text_buffer_len,
                                SQLSMALLINT* message_text_len) {
  LOG(INFO) << "SQLGetDiagRecInternal:: Start";
  StatusRecordOr<Diagnostics> diagnostic_status =
      GetDiagnostics(handle_type, handle);
  if (!diagnostic_status) {
    LOG(ERROR) << "SQLGetDiagRec::GetDiagnostics "
               << diagnostic_status.GetStatusRecord().message;
    return diagnostic_status.GetCalculatedReturnCode();
  }

  if (message_text_buffer_len < 0) {
    LOG(ERROR) << "SQLGetDiagRec:: Buffer length is negative";
    return SQL_ERROR;
  }

  // recNumber validation
  if (rec_number <= 0) {
    LOG(ERROR) << "SQLGetDiagRec:: recNumber is less than 1";
    return SQL_ERROR;
  }
  if (static_cast<unsigned>(rec_number) >
      diagnostic_status->GetStatusRecords().size()) {
    LOG(WARNING)
        << "SQLGetDiagRec:: There is no Status Record for such recNumber";
    return SQL_NO_DATA;
  }

  auto const& status_record =
      diagnostic_status->GetStatusRecords()[rec_number - 1];

  // Writing down SqlState (always 5 characters + terminating NULL)
  StatusRecord sqlstate_result = StringValueToOutputBufferResponse<SQLINTEGER>(
      status_record.sql_state, sql_state, 6, nullptr);
  if (!sqlstate_result.ok()) {
    return sqlstate_result.CalculateReturnCode();
  }
  // Writing down NativeErrorCode
  IntValueToOutputBufferResponse<SQLINTEGER, SQLINTEGER>(
      status_record.native_error_code, native_error, nullptr);
  // Writing down Message
  StatusRecord message_result = StringValueToOutputBufferResponse(
      kPrefix + status_record.message, message_text, message_text_buffer_len,
      message_text_len);
  return message_result.CalculateReturnCode();
}

SQLRETURN SQLGetDiagRecStringInternal(SQLSMALLINT handle_type, SQLHANDLE handle,
                                      SQLSMALLINT rec_number,
                                      SQLSMALLINT message_text_buffer_len,
                                      std::string* out_sql_state,
                                      SQLINTEGER* native_error,
                                      std::string* out_message_text) {
  LOG(INFO) << "SQLGetDiagRecStringInternal:: Start";
  StatusRecordOr<Diagnostics> diagnostic_status =
      GetDiagnostics(handle_type, handle);
  if (!diagnostic_status) {
    LOG(ERROR) << "SQLGetDiagRec::GetDiagnostics "
               << diagnostic_status.GetStatusRecord().message;
    return diagnostic_status.GetCalculatedReturnCode();
  }

  if (message_text_buffer_len < 0) {
    LOG(ERROR) << "SQLGetDiagRec:: Buffer length is negative";
    return SQL_ERROR;
  }

  // recNumber validation
  if (rec_number <= 0) {
    LOG(ERROR) << "SQLGetDiagRec:: recNumber is less than 1";
    return SQL_ERROR;
  }
  if (static_cast<unsigned>(rec_number) >
      diagnostic_status->GetStatusRecords().size()) {
    LOG(WARNING)
        << "SQLGetDiagRec:: There is no Status Record for such recNumber";
    return SQL_NO_DATA;
  }

  auto const& status_record =
      diagnostic_status->GetStatusRecords()[rec_number - 1];
  if (out_sql_state) {
    *out_sql_state = status_record.sql_state;
  }
  IntValueToOutputBufferResponse<SQLINTEGER, SQLINTEGER>(
      status_record.native_error_code, native_error, nullptr);
  if (out_message_text) {
    *out_message_text = kPrefix + status_record.message;
  }
  return SQL_SUCCESS;
}

SQLRETURN ReportApiException(SQLSMALLINT handle_type, SQLHANDLE handle,
                             char const* api_name,
                             bool attach_diagnostic) noexcept {
  try {
    StatusRecord record = CurrentExceptionToStatusRecord(api_name);
    if (attach_diagnostic) {
      AttachDiagnosticToHandle(handle_type, handle, record);
    }
    return SQL_ERROR;
  } catch (...) {
    // Never allow a secondary exception (e.g., std::bad_alloc during logging or
    // diagnostic recording) to escape across an extern "C" boundary.
    return SQL_ERROR;
  }
}

}  // namespace google::cloud::odbc_bq_driver
