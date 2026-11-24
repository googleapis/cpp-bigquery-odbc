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

//////////////////////////////////////////////////////////////////
// This file is the entry point for the implementation of the
// ODBC APIs defined in <sql.h>, <sqlext.h> and <sqlucode.h>
//////////////////////////////////////////////////////////////////

#include "google/cloud/odbc/bq_driver/internal/odbc_conn_attr.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_type_utils.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_commons.h"
#include "google/cloud/odbc/bq_driver/odbc_connection.h"
#include "google/cloud/odbc/bq_driver/odbc_descriptor.h"
#include "google/cloud/odbc/bq_driver/odbc_diagnostics.h"
#include "google/cloud/odbc/bq_driver/odbc_driver_metadata.h"
#include "google/cloud/odbc/bq_driver/odbc_environment.h"
#include "google/cloud/odbc/bq_driver/odbc_lock.h"
#include "google/cloud/odbc/bq_driver/odbc_sql_requests.h"
#include "google/cloud/odbc/bq_driver/odbc_sql_results.h"
#include "google/cloud/odbc/bq_driver/odbc_statement.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/internal/odbc_includes.h"
#include "google/cloud/status_or.h"
#include <algorithm>
#include <limits>
#include <string>
#ifdef _WIN32
#include "google/cloud/odbc/bq_driver/odbc_windows.h"
#endif  //_WIN32
////////////////////////////////////////////////////////////////////////////////////////
//
// ODBC APIs supported in initial driver release.
//
////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////////////////////
// Suppressing clang-tidy errors as we don't have function
// implementation right now. Remove the lint blocks once
// functions are implemented.
////////////////////////////////////////////////////////////////////////////////////////

// NOLINTBEGIN

using ::google::cloud::Status;
using ::google::cloud::StatusOr;
using google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString;
using google::cloud::odbc_bq_driver_internal::ConnectionAttr;
using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::ConnectionValueType;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::IsDiagIdentifierString;
using google::cloud::odbc_bq_driver_internal::IsFieldIdentifierString;
using google::cloud::odbc_bq_driver_internal::IsInfoTypeString;
using google::cloud::odbc_bq_driver_internal::OutputBuffer;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using ::google::cloud::odbc_bq_driver_internal::TraceOptions;
using google::cloud::odbc_bq_driver_internal::Utf8ToUtf16;
using google::cloud::odbc_bq_driver_internal::WireCharsToBytes;
using google::cloud::odbc_bq_driver_internal::WireWcharSize;
using google::cloud::odbc_bq_driver_internal::WriteWideToWireBuffer;
using google::cloud::odbc_bq_driver_internal::WriteWideToWireBufferTruncating;
using google::cloud::odbc_bq_driver_internal::WStrToOutputBufferResponse;
using ::google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using ::google::cloud::odbc_internal::StatusRecordOr;

using ::google::cloud::odbc_bq_driver::HandleLock;
using ::google::cloud::odbc_bq_driver::HandleLockError;
using ::google::cloud::odbc_bq_driver::ReportApiException;

using google::cloud::odbc_bq_driver::ToCharStr;
using google::cloud::odbc_bq_driver::ToSqlChar;

constexpr int kBufferLength = 4096;

// Internal Helper Functions
namespace {
void RecordTraceStatus(std::string const& name, StatusRecord const& s) {
  if (!s.ok()) {
    std::cout << "Tracing is misconfigured: " << s.message << std::endl;
    std::cout << "ODBC API: " << name << " will not be traced." << std::endl;
  }
}

void InitializeTracing(std::string const& name) {
  bool const kInitLogging = TraceOptions::InitializeLogging();
}

// Converts input pointer value which is SQLWCHAR* to SQLCHAR*
// and returns the converted value.
StatusRecordOr<std::string> ConvertSQLPointerToSQLChar(SQLPOINTER in_val,
                                                       SQLINTEGER in_val_len) {
  SQLWCHAR* in_wchar_val = reinterpret_cast<SQLWCHAR*>(in_val);
  StatusRecordOr<std::string> utf8_in_val =
      BqConvertSQLWCHARToString(in_wchar_val, in_val_len);
  if (!utf8_in_val) {
    return utf8_in_val.GetStatusRecord();
  }
  return utf8_in_val;
}

// Converts input pointer value which is a SQLCHAR* to SQLWCHAR*
// and returns the converted value.
StatusRecordOr<std::wstring> ConvertSQLPointerToSQLWChar(
    SQLPOINTER in_val, SQLINTEGER in_val_len) {
  SQLCHAR* in_sqlchar_val = reinterpret_cast<SQLCHAR*>(in_val);
  std::string in_str_val(ToCharStr(in_sqlchar_val));
  StatusRecordOr<std::wstring> utf16_in_val = Utf8ToUtf16(in_str_val);
  if (!utf16_in_val) {
    return utf16_in_val.GetStatusRecord();
  }
  return utf16_in_val;
}

template <typename TargetInt>
TargetInt SaturatingLength(size_t value) {
  constexpr auto kMax =
      static_cast<size_t>(std::numeric_limits<TargetInt>::max());
  return static_cast<TargetInt>(std::min(value, kMax));
}

SQLRETURN RecordHandleDiagnostic(SQLHANDLE handle,
                                 StatusRecord const& status_record) {
  if (handle && !status_record.ok() &&
      status_record.sql_state != SQLStates::k_SQL_NO_DATA()) {
    reinterpret_cast<google::cloud::odbc_bq_driver_internal::Handle*>(handle)
        ->GetDiagnostics()
        .AddStatusRecord(status_record);
  }
  return status_record.CalculateReturnCode();
}

SQLRETURN WriteUtf8AsWideOutput(SQLHANDLE handle, std::string const& utf8_value,
                                OutputBuffer out_buf, size_t* out_wire_bytes,
                                bool record_diagnostic = true) {
  StatusRecordOr<std::wstring> utf16_val = Utf8ToUtf16(utf8_value);
  if (!utf16_val) {
    return record_diagnostic
               ? RecordHandleDiagnostic(handle, utf16_val.GetStatusRecord())
               : utf16_val.GetCalculatedReturnCode();
  }
  StatusRecord write_status =
      WriteWideToWireBufferTruncating(*utf16_val, out_buf, out_wire_bytes);
  if (!write_status.ok()) {
    return record_diagnostic ? RecordHandleDiagnostic(handle, write_status)
                             : write_status.CalculateReturnCode();
  }
  return SQL_SUCCESS;
}

// Converts a wide input string argument (with explicit code-unit length or
// SQL_NTS) to a UTF-8 std::string without reading past `in_str_len` or past an
// embedded wire NUL terminator. Caller must validate negative lengths first.
StatusRecordOr<std::string> ConvertWideInputToUtf8(SQLWCHAR const* in_str,
                                                   SQLSMALLINT in_str_len) {
  if (in_str == nullptr || in_str_len == 0) {
    return std::string();
  }
  SQLINTEGER bounded_len = in_str_len;
  if (in_str_len > 0) {
    auto const max_units = static_cast<size_t>(in_str_len);
    size_t actual_units = 0;
#if defined(_WIN32)
    while (actual_units < max_units && in_str[actual_units] != 0) {
      ++actual_units;
    }
#else
    switch (
        google::cloud::odbc_bq_driver_internal::GetEffectiveWireEncoding()) {
      case google::cloud::odbc_bq_driver_internal::WireEncoding::kUtf32Le:
      case google::cloud::odbc_bq_driver_internal::WireEncoding::kDefault: {
        auto const* p = reinterpret_cast<uint32_t const*>(in_str);
        while (actual_units < max_units && p[actual_units] != 0) {
          ++actual_units;
        }
        break;
      }
      case google::cloud::odbc_bq_driver_internal::WireEncoding::kUtf16Le: {
        auto const* p = reinterpret_cast<uint16_t const*>(in_str);
        while (actual_units < max_units && p[actual_units] != 0) {
          ++actual_units;
        }
        break;
      }
      case google::cloud::odbc_bq_driver_internal::WireEncoding::kUtf8: {
        auto const* p = reinterpret_cast<char const*>(in_str);
        while (actual_units < max_units && p[actual_units] != '\0') {
          ++actual_units;
        }
        break;
      }
    }
#endif
    if (actual_units == 0) {
      return std::string();
    }
    bounded_len = static_cast<SQLINTEGER>(actual_units);
  }
  StatusRecordOr<std::string> utf8_res =
      BqConvertSQLWCHARToString(in_str, bounded_len);
  if (!utf8_res) {
    return utf8_res.GetStatusRecord();
  }
  return std::string(utf8_res->c_str());
}

// Writes `utf8_src` into `dest` using the active wire encoding, writing at most
// `dest_units - 1` wire code units plus a wire NUL terminator when `dest` is
// non-null and `dest_units > 0`. Sets `*total_units` to the untruncated wire
// code-unit length (excluding NUL) and `*truncated` to true iff `dest` is
// non-null and could not hold the full string plus NUL.
StatusRecord WriteBoundedWideOutput(std::string_view utf8_src, void* dest,
                                    size_t dest_units, size_t* total_units,
                                    bool* truncated) {
  *truncated = false;
#if !defined(_WIN32)
  if (google::cloud::odbc_bq_driver_internal::GetEffectiveWireEncoding() ==
      google::cloud::odbc_bq_driver_internal::WireEncoding::kUtf8) {
    *total_units = utf8_src.size();
    if (dest == nullptr) {
      return StatusRecord::Ok();
    }
    if (dest_units == 0) {
      *truncated = true;
      return StatusRecord::Ok();
    }
    auto* d = static_cast<char*>(dest);
    if (utf8_src.size() >= dest_units) {
      size_t const copy_len = dest_units - 1;
      if (copy_len > 0) {
        std::memcpy(d, utf8_src.data(), copy_len);
      }
      d[copy_len] = '\0';
      *truncated = true;
    } else {
      if (!utf8_src.empty()) {
        std::memcpy(d, utf8_src.data(), utf8_src.size());
      }
      d[utf8_src.size()] = '\0';
    }
    return StatusRecord::Ok();
  }
#endif
  StatusRecordOr<std::wstring> utf16_res = Utf8ToUtf16(utf8_src);
  if (!utf16_res) {
    return utf16_res.GetStatusRecord();
  }
  std::wstring const& wstr = *utf16_res;
  *total_units = wstr.size();
  if (dest == nullptr) {
    return StatusRecord::Ok();
  }
  if (dest_units == 0) {
    *truncated = true;
    return StatusRecord::Ok();
  }
  if (wstr.size() >= dest_units) {
    WriteWideToWireBuffer(wstr, dest, dest_units - 1, /*null_terminate=*/true);
    *truncated = true;
  } else {
    WriteWideToWireBuffer(wstr, dest, wstr.size(), /*null_terminate=*/true);
  }
  return StatusRecord::Ok();
}
}  // namespace

////////////////////////////////////////////////////////////////////////////////////////
// SQLAllocHandle allocates an environment, connection, statement,
// or descriptor handle based on the handle type passed in.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlallochandle-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLAllocHandle(SQLSMALLINT handleType, SQLHANDLE inputHandle,
                                 SQLHANDLE* outputHandle) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLAllocHandle");

  switch (handleType) {
    case SQL_HANDLE_ENV: {
      // Call to Acquire mutex for environment handle in odbc_lock.h.
      // Environment handle has no parent, so inputHandle isn't required.
      // Passing nullptr lets HandleLock use the global driver mutex for
      // thread-safe allocation.
      HandleLock lock(nullptr, SQL_HANDLE_ENV, true);
      if (!lock.isLocked()) {
        return SQL_ERROR;
      }
      rc = google::cloud::odbc_bq_driver::SQLAllocEnvHandle(outputHandle);

      // Call to Release mutex for environment handle in odbc_lock.h.
      break;
    }
    case SQL_HANDLE_DBC: {
      // Call to Acquire mutex for connection handle in odbc_lock.h.
      HandleLock lock(inputHandle, SQL_HANDLE_ENV);
      if (!lock.isLocked()) {
        HandleLockError(SQL_HANDLE_DBC, inputHandle, "SQLAllocHandle");
        return SQL_ERROR;
      }
      rc = google::cloud::odbc_bq_driver::SQLAllocConnHandle(inputHandle,
                                                             outputHandle);
      // Call to Release mutex for connection handle in odbc_lock.h.
      break;
    }
    case SQL_HANDLE_STMT: {
      // Call to Acquire mutex for connection handle in odbc_lock.h.
      HandleLock lock(inputHandle, SQL_HANDLE_DBC);
      if (!lock.isLocked()) {
        HandleLockError(SQL_HANDLE_STMT, inputHandle, "SQLAllocHandle");
        return SQL_ERROR;
      }
      rc = google::cloud::odbc_bq_driver::SQLAllocStmtHandle(inputHandle,
                                                             outputHandle);

      // Call to Release mutex for connection handle in odbc_lock.h.
      break;
    }
    case SQL_HANDLE_DESC: {
      // Call to Acquire mutex for descriptor handle in odbc_lock.h.
      HandleLock lock(inputHandle, SQL_HANDLE_DBC);
      if (!lock.isLocked()) {
        HandleLockError(SQL_HANDLE_DESC, inputHandle, "SQLAllocHandle");
        return SQL_ERROR;
      }
      rc = google::cloud::odbc_bq_driver::SQLAllocDescHandle(inputHandle,
                                                             outputHandle);

      // Call to Trace function exit in odbc_trace.h if tracing is enabled.
      // Call to Release mutex for descriptor handle in odbc_lock.h.
      break;
    }
    default: {
      return SQL_INVALID_HANDLE;
    }
  }

  return rc;
} catch (...) {
  if (outputHandle != nullptr) {
    *outputHandle = SQL_NULL_HANDLE;
  }
  SQLSMALLINT parent_type = 0;
  if (handleType == SQL_HANDLE_DBC) {
    parent_type = SQL_HANDLE_ENV;
  } else if (handleType == SQL_HANDLE_STMT || handleType == SQL_HANDLE_DESC) {
    parent_type = SQL_HANDLE_DBC;
  }
  return ReportApiException(parent_type, inputHandle, "SQLAllocHandle",
                            /*attach_diagnostic=*/parent_type != 0);
}

////////////////////////////////////////////////////////////////////////////////////////
// Establishes connection to a driver and data source.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqldriverconnect-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLDriverConnectA(
    SQLHDBC connectionHandle, SQLHWND windowHandle, SQLCHAR* inConnectionString,
    SQLSMALLINT inConnectionStringLen, SQLCHAR* outConnectionString,
    SQLSMALLINT outConnectionStringBufferLen,
    SQLSMALLINT* outConnectionStringLen, SQLUSMALLINT driverCompletion) {
  return SQLDriverConnect(connectionHandle, windowHandle, inConnectionString,
                          inConnectionStringLen, outConnectionString,
                          outConnectionStringBufferLen, outConnectionStringLen,
                          driverCompletion);
}

SQLRETURN SQL_API SQLDriverConnect(
    SQLHDBC connectionHandle, SQLHWND windowHandle, SQLCHAR* inConnectionString,
    SQLSMALLINT inConnectionStringLen, SQLCHAR* outConnectionString,
    SQLSMALLINT outConnectionStringBufferLen,
    SQLSMALLINT* outConnectionStringLen, SQLUSMALLINT driverCompletion) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLDriverConnect");

  // Call to Acquire mutex for connection handle in odbc_lock.h.
  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLDriverConnect");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLDriverConnect and SQLDriverConnectW
  // in odbc_connection.h.
  rc = google::cloud::odbc_bq_driver::SQLDriverConnectInternal(
      connectionHandle, windowHandle, inConnectionString, inConnectionStringLen,
      outConnectionString, outConnectionStringBufferLen, outConnectionStringLen,
      driverCompletion);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLDriverConnect");
}

//////////////////////////////////////
// Unicode version of SQLDriverConnect.
//////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLDriverConnectW(
    SQLHDBC connectionHandle, SQLHWND windowHandle,
    SQLWCHAR* inConnectionString, SQLSMALLINT inConnectionStringLen,
    SQLWCHAR* outConnectionString, SQLSMALLINT outConnectionStringBufferLen,
    SQLSMALLINT* outConnectionStringLen, SQLUSMALLINT driverCompletion) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLDriverConnectW");
  // Call to Acquire mutex for connection handle in odbc_lock.h.
  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLDriverConnectW");
    return SQL_ERROR;
  }

  StatusRecordOr<ConnectionHandle*> handle_result =
      google::cloud::odbc_bq_driver::ValidateConnectionHandle(connectionHandle,
                                                              false);
  if (!handle_result) {
    return handle_result.GetCalculatedReturnCode();
  }
  ConnectionHandle* conn_handle = *handle_result;

  if ((inConnectionStringLen < 0 && inConnectionStringLen != SQL_NTS) ||
      outConnectionStringBufferLen < 0) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle,
        StatusRecord{SQLStates::k_HY090(), "Invalid string or buffer length"});
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_in_connection_str =
      ConvertWideInputToUtf8(inConnectionString, inConnectionStringLen);
  if (!utf8_in_connection_str) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle, utf8_in_connection_str.GetStatusRecord());
  }
  SQLCHAR* sqlchar_in_connection_str =
      inConnectionString != nullptr ? ToSqlChar(utf8_in_connection_str->c_str())
                                    : nullptr;

  constexpr SQLSMALLINT kMaxConnStrScratchLen =
      std::numeric_limits<SQLSMALLINT>::max();
  std::vector<SQLCHAR> utf8_out_buf(static_cast<size_t>(kMaxConnStrScratchLen),
                                    0);
  SQLSMALLINT utf8_out_len = 0;

  rc = google::cloud::odbc_bq_driver::SQLDriverConnectInternal(
      connectionHandle, windowHandle, sqlchar_in_connection_str, SQL_NTS,
      utf8_out_buf.data(), kMaxConnStrScratchLen, &utf8_out_len,
      driverCompletion);

  // Handle Unicode conversion of output parameters.
  if (SQL_SUCCEEDED(rc)) {
    std::string_view utf8_out_view(
        reinterpret_cast<char const*>(utf8_out_buf.data()));
    size_t total_units = 0;
    bool truncated = false;
    size_t const dest_units =
        outConnectionString != nullptr
            ? static_cast<size_t>(outConnectionStringBufferLen)
            : 0;
    StatusRecord wide_status =
        WriteBoundedWideOutput(utf8_out_view, outConnectionString, dest_units,
                               &total_units, &truncated);
    if (!wide_status.ok()) {
      return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
          *conn_handle, wide_status);
    }
    if (outConnectionStringLen != nullptr) {
      *outConnectionStringLen = static_cast<SQLSMALLINT>(std::min<size_t>(
          total_units, std::numeric_limits<SQLSMALLINT>::max()));
    }
    if (truncated) {
      rc = google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
          *conn_handle,
          StatusRecord{SQLStates::k_01004(), "String data, right truncated"});
    }
  }

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLDriverConnectW");
}
////////////////////////////////////////////////////////////////////////////////////////
// Establishes connection to a driver and data source.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlbrowseconnect-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLBrowseConnectA(SQLHDBC connectionHandle,
                                    SQLCHAR* inConnectionString,
                                    SQLSMALLINT inConnectionStringLen,
                                    SQLCHAR* outConnectionString,
                                    SQLSMALLINT outConnectionStringBufferLen,
                                    SQLSMALLINT* outConnectionStringLen) {
  return SQLBrowseConnect(connectionHandle, inConnectionString,
                          inConnectionStringLen, outConnectionString,
                          outConnectionStringBufferLen, outConnectionStringLen);
}

SQLRETURN SQL_API SQLBrowseConnect(SQLHDBC connectionHandle,
                                   SQLCHAR* inConnectionString,
                                   SQLSMALLINT inConnectionStringLen,
                                   SQLCHAR* outConnectionString,
                                   SQLSMALLINT outConnectionStringBufferLen,
                                   SQLSMALLINT* outConnectionStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLBrowseConnect");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLBrowseConnect");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLBrowseConnect and SQLBrowseConnectW
  // in odbc_connection.h.
  rc = google::cloud::odbc_bq_driver::SQLBrowseConnectInternal(
      connectionHandle, inConnectionString, inConnectionStringLen,
      outConnectionString, outConnectionStringBufferLen,
      outConnectionStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLBrowseConnect");
}
//////////////////////////////////////
// Unicode version of SQLBrowseConnect.
//////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLBrowseConnectW(SQLHDBC connectionHandle,
                                    SQLWCHAR* inConnectionString,
                                    SQLSMALLINT inConnectionStringLen,
                                    SQLWCHAR* outConnectionString,
                                    SQLSMALLINT outConnectionStringBufferLen,
                                    SQLSMALLINT* outConnectionStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLBrowseConnectW");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLBrowseConnectW");
    return SQL_ERROR;
  }

  StatusRecordOr<ConnectionHandle*> handle_result =
      google::cloud::odbc_bq_driver::ValidateConnectionHandle(connectionHandle,
                                                              false);
  if (!handle_result) {
    return handle_result.GetCalculatedReturnCode();
  }
  ConnectionHandle* conn_handle = *handle_result;

  if ((inConnectionStringLen < 0 && inConnectionStringLen != SQL_NTS) ||
      outConnectionStringBufferLen < 0) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle,
        StatusRecord{SQLStates::k_HY090(), "Invalid string or buffer length"});
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_in_connection_str =
      ConvertWideInputToUtf8(inConnectionString, inConnectionStringLen);
  if (!utf8_in_connection_str) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle, utf8_in_connection_str.GetStatusRecord());
  }
  SQLCHAR* sqlchar_in_connection_str =
      inConnectionString != nullptr ? ToSqlChar(utf8_in_connection_str->c_str())
                                    : nullptr;

  constexpr SQLSMALLINT kMaxConnStrScratchLen =
      std::numeric_limits<SQLSMALLINT>::max();
  std::vector<SQLCHAR> utf8_out_buf(static_cast<size_t>(kMaxConnStrScratchLen),
                                    0);
  SQLSMALLINT utf8_out_len = 0;

  rc = google::cloud::odbc_bq_driver::SQLBrowseConnectInternal(
      connectionHandle, sqlchar_in_connection_str, SQL_NTS, utf8_out_buf.data(),
      kMaxConnStrScratchLen, &utf8_out_len);

  // Handle Unicode conversion of output parameters.
  if (SQL_SUCCEEDED(rc) || rc == SQL_NEED_DATA) {
    std::string_view utf8_out_view(
        reinterpret_cast<char const*>(utf8_out_buf.data()));
    size_t total_units = 0;
    bool truncated = false;
    size_t const dest_units =
        outConnectionString != nullptr
            ? static_cast<size_t>(outConnectionStringBufferLen)
            : 0;
    StatusRecord wide_status =
        WriteBoundedWideOutput(utf8_out_view, outConnectionString, dest_units,
                               &total_units, &truncated);
    if (!wide_status.ok()) {
      return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
          *conn_handle, wide_status);
    }
    if (outConnectionStringLen != nullptr) {
      *outConnectionStringLen = static_cast<SQLSMALLINT>(std::min<size_t>(
          total_units, std::numeric_limits<SQLSMALLINT>::max()));
    }
    if (truncated) {
      conn_handle->GetDiagnostics().AddStatusRecord(
          StatusRecord{SQLStates::k_01004(), "String data, right truncated"});
      rc = SQL_NEED_DATA;
    }
  }

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLBrowseConnectW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Establishes connection to a driver and data source.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlconnect-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLConnectA(SQLHDBC connectionHandle, SQLCHAR* serverName,
                              SQLSMALLINT serverNameLen, SQLCHAR* userName,
                              SQLSMALLINT userNameLen, SQLCHAR* authString,
                              SQLSMALLINT authStringLen) {
  return SQLConnect(connectionHandle, serverName, serverNameLen, userName,
                    userNameLen, authString, authStringLen);
}

SQLRETURN SQL_API SQLConnect(SQLHDBC connectionHandle, SQLCHAR* serverName,
                             SQLSMALLINT serverNameLen, SQLCHAR* userName,
                             SQLSMALLINT userNameLen, SQLCHAR* authString,
                             SQLSMALLINT authStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLConnect");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLConnect");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLConnect and SQLConnectW
  // in odbc_connection.h.
  rc = google::cloud::odbc_bq_driver::SQLConnectInternal(
      connectionHandle, serverName, serverNameLen, userName, userNameLen,
      authString, authStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle, "SQLConnect");
}
//////////////////////////////////////
// Unicode version of SQLConnect.
//////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLConnectW(SQLHDBC connectionHandle, SQLWCHAR* serverName,
                              SQLSMALLINT serverNameLen, SQLWCHAR* userName,
                              SQLSMALLINT userNameLen, SQLWCHAR* authString,
                              SQLSMALLINT authStringLen) try {
  InitializeTracing("SQLConnectW");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLConnectW");
    return SQL_ERROR;
  }

  StatusRecordOr<ConnectionHandle*> handle_result =
      google::cloud::odbc_bq_driver::ValidateConnectionHandle(connectionHandle,
                                                              false);
  if (!handle_result) {
    return handle_result.GetCalculatedReturnCode();
  }
  ConnectionHandle* conn_handle = *handle_result;

  if ((serverNameLen < 0 && serverNameLen != SQL_NTS) ||
      (userNameLen < 0 && userNameLen != SQL_NTS) ||
      (authStringLen < 0 && authStringLen != SQL_NTS)) {
    return google::cloud::odbc_bq_driver::SQLConnectInternal(
        connectionHandle, nullptr, serverNameLen, nullptr, userNameLen, nullptr,
        authStringLen);
  }

  StatusRecordOr<std::string> utf8_server_name =
      ConvertWideInputToUtf8(serverName, serverNameLen);
  if (!utf8_server_name) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle, utf8_server_name.GetStatusRecord());
  }

  StatusRecordOr<std::string> utf8_user_name =
      ConvertWideInputToUtf8(userName, userNameLen);
  if (!utf8_user_name) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle, utf8_user_name.GetStatusRecord());
  }

  StatusRecordOr<std::string> utf8_auth_str =
      ConvertWideInputToUtf8(authString, authStringLen);
  if (!utf8_auth_str) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle, utf8_auth_str.GetStatusRecord());
  }

  return google::cloud::odbc_bq_driver::SQLConnectInternal(
      connectionHandle,
      serverName != nullptr ? ToSqlChar(utf8_server_name->c_str()) : nullptr,
      SQL_NTS,
      userName != nullptr ? ToSqlChar(utf8_user_name->c_str()) : nullptr,
      SQL_NTS,
      authString != nullptr ? ToSqlChar(utf8_auth_str->c_str()) : nullptr,
      SQL_NTS);
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle, "SQLConnectW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns general information about the driver and data source
// associated with a connection
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetinfo-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetInfoA(SQLHDBC connectionHandle, SQLUSMALLINT infoType,
                              SQLPOINTER infoValue,
                              SQLSMALLINT infoValueBufferLen,
                              SQLSMALLINT* infoValueStringLen) {
  return SQLGetInfo(connectionHandle, infoType, infoValue, infoValueBufferLen,
                    infoValueStringLen);
}

SQLRETURN SQL_API SQLGetInfo(SQLHDBC connectionHandle, SQLUSMALLINT infoType,
                             SQLPOINTER infoValue,
                             SQLSMALLINT infoValueBufferLen,
                             SQLSMALLINT* infoValueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetInfo");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLGetInfo");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLGetInfo and SQLGetInfoW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetInfoInternal(
      connectionHandle, infoType, infoValue, infoValueBufferLen,
      infoValueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle, "SQLGetInfo");
}
//////////////////////////////////////
// Unicode version of SQLGetInfo.
//////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetInfoW(SQLHDBC connectionHandle, SQLUSMALLINT infoType,
                              SQLPOINTER infoValue,
                              SQLSMALLINT infoValueBufferLen,
                              SQLSMALLINT* infoValueStringLen) try {
  InitializeTracing("SQLGetInfoW");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLGetInfoW");
    return SQL_ERROR;
  }

  if (!IsInfoTypeString(infoType)) {
    return ::google::cloud::odbc_bq_driver::SQLGetInfoInternal(
        connectionHandle, infoType, infoValue, infoValueBufferLen,
        infoValueStringLen);
  }

  std::string utf8_info_val;
  SQLRETURN rc = ::google::cloud::odbc_bq_driver::SQLGetInfoStringInternal(
      connectionHandle, infoType, infoValueBufferLen, &utf8_info_val);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }

  OutputBuffer const out_buf{
      infoValue, infoValue ? static_cast<size_t>(infoValueBufferLen) : 0};
  size_t wire_bytes = 0;
  rc = WriteUtf8AsWideOutput(connectionHandle, utf8_info_val, out_buf,
                             &wire_bytes);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }
  if (infoValueStringLen) {
    *infoValueStringLen = SaturatingLength<SQLSMALLINT>(wire_bytes);
  }
  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle, "SQLGetInfoW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns information about whether a driver supports a specific ODBC function.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetfunctions-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetFunctions(SQLHDBC connectionHandle,
                                  SQLUSMALLINT functionId,
                                  SQLUSMALLINT* supportedFunction) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetFunctions");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLGetFunctions");
    return SQL_ERROR;
  }

  // Call to internal function for SQLGetFunctions in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetFunctionsInternal(
      connectionHandle, functionId, supportedFunction);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLGetFunctions");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns information about data types supported by the data source.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgettypeinfo-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetTypeInfoA(SQLHSTMT statementHandle,
                                  SQLSMALLINT dataType) {
  return SQLGetTypeInfo(statementHandle, dataType);
}

SQLRETURN SQL_API SQLGetTypeInfo(SQLHSTMT statementHandle,
                                 SQLSMALLINT dataType) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetTypeInfo");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLGetTypeInfo");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLGetTypeInfo and SQLGetTypeInfoW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetTypeInfoInternal(statementHandle,
                                                               dataType);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLGetTypeInfo");
}

////////////////////////////////////////
// Unicode version of SQLGetTypeInfo.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetTypeInfoW(SQLHSTMT statementHandle,
                                  SQLSMALLINT dataType) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetTypeInfoW");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLGetTypeInfoW");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLGetTypeInfo and SQLGetTypeInfoW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetTypeInfoInternal(statementHandle,
                                                               dataType);
  // Handle Unicode conversion of  output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLGetTypeInfoW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Sets connection attributes.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlsetconnectattr-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLSetConnectAttrA(SQLHDBC connectionHandle,
                                     SQLINTEGER attribute, SQLPOINTER value,
                                     SQLINTEGER valueStringLen) {
  return SQLSetConnectAttr(connectionHandle, attribute, value, valueStringLen);
}

SQLRETURN SQL_API SQLSetConnectAttr(SQLHDBC connectionHandle,
                                    SQLINTEGER attribute, SQLPOINTER value,
                                    SQLINTEGER valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLSetConnectAttr");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLSetConnectAttr");
    return SQL_ERROR;
  }
  // Call to internal common function for SQLSetConnectAttr and
  // SQLSetConnectAttrW in odbc_connection.h.
  rc = ::google::cloud::odbc_bq_driver::SQLSetConnectAttrInternal(
      connectionHandle, attribute, value, valueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLSetConnectAttr");
}
////////////////////////////////////////
// Unicode version of SQLSetConnectAttr.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLSetConnectAttrW(SQLHDBC connectionHandle,
                                     SQLINTEGER attribute, SQLPOINTER value,
                                     SQLINTEGER valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLSetConnectAttrW");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLSetConnectAttrW");
    return SQL_ERROR;
  }
  // If the Attribute value is a character string then we need to do the unicode
  // conversion on the input parameters.
  SQLPOINTER updated_attrib_val;
  SQLINTEGER updated_value_string_len;
  StatusRecordOr<std::string> updated_attrib_status;
  ConnectionAttr conn_attr;
  if (conn_attr.GetAttributeValueType(attribute) ==
      ConnectionValueType::kSqlChr) {
    if (valueStringLen && valueStringLen > 0) {
      updated_attrib_status =
          ConvertSQLPointerToSQLChar(value, valueStringLen / WireWcharSize());
    } else {
      updated_attrib_status = ConvertSQLPointerToSQLChar(value, valueStringLen);
    }
    if (!updated_attrib_status) {
      return updated_attrib_status.GetCalculatedReturnCode();
    }
    updated_attrib_val = (SQLPOINTER)ToSqlChar(updated_attrib_status->data());
    updated_value_string_len = strlen(updated_attrib_status->c_str());
  } else {
    // If we are not dealing with strings no conversions needed.
    updated_attrib_val = value;
    updated_value_string_len = valueStringLen;
  }

  // Handle Unicode conversion of input parameters.

  // Call to internal common function for SQLSetConnectAttr and
  // SQLSetConnectAttrW in odbc_connection.h.
  rc = ::google::cloud::odbc_bq_driver::SQLSetConnectAttrInternal(
      connectionHandle, attribute, updated_attrib_val,
      updated_value_string_len);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLSetConnectAttrW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the current setting of a connection attribute.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetconnectattr-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetConnectAttrA(SQLHDBC connectionHandle,
                                     SQLINTEGER attribute, SQLPOINTER value,
                                     SQLINTEGER valueBufferLen,
                                     SQLINTEGER* valueStringLen) {
  return SQLGetConnectAttr(connectionHandle, attribute, value, valueBufferLen,
                           valueStringLen);
}

SQLRETURN SQL_API SQLGetConnectAttr(SQLHDBC connectionHandle,
                                    SQLINTEGER attribute, SQLPOINTER value,
                                    SQLINTEGER valueBufferLen,
                                    SQLINTEGER* valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetConnectAttr");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLGetConnectAttr");
    return SQL_ERROR;
  }
  // Call to internal common function for SQLGetConnectAttr and
  // SQLGetConnectAttrW in odbc_connection.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetConnectAttrInternal(
      connectionHandle, attribute, value, valueBufferLen, valueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLGetConnectAttr");
}

////////////////////////////////////////
// Unicode version of SQLGetConnectAttr.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetConnectAttrW(SQLHDBC connectionHandle,
                                     SQLINTEGER attribute, SQLPOINTER value,
                                     SQLINTEGER valueBufferLen,
                                     SQLINTEGER* valueStringLen) try {
  InitializeTracing("SQLGetConnectAttrW");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLGetConnectAttrW");
    return SQL_ERROR;
  }

  ConnectionAttr conn_attr;
  if (conn_attr.GetAttributeValueType(attribute) !=
      ConnectionValueType::kSqlChr) {
    return ::google::cloud::odbc_bq_driver::SQLGetConnectAttrInternal(
        connectionHandle, attribute, value, valueBufferLen, valueStringLen);
  }

  // Probe length and validate handle/attribute/connection state first.
  SQLINTEGER internal_str_len = 0;
  SQLRETURN rc = ::google::cloud::odbc_bq_driver::SQLGetConnectAttrInternal(
      connectionHandle, attribute, nullptr, 0, &internal_str_len);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }

  StatusRecordOr<ConnectionHandle*> handle_result =
      google::cloud::odbc_bq_driver::ValidateConnectionHandle(connectionHandle,
                                                              false);
  if (!handle_result) {
    return handle_result.GetCalculatedReturnCode();
  }
  ConnectionHandle* conn_handle = *handle_result;

  if (valueBufferLen < 0) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle,
        StatusRecord{SQLStates::k_HY090(), "Buffer length is negative"});
  }

  std::vector<SQLCHAR> utf8_buf(static_cast<size_t>(internal_str_len) + 1, 0);
  rc = ::google::cloud::odbc_bq_driver::SQLGetConnectAttrInternal(
      connectionHandle, attribute, utf8_buf.data(),
      static_cast<SQLINTEGER>(utf8_buf.size()), &internal_str_len);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }

  std::string_view utf8_view(reinterpret_cast<char const*>(utf8_buf.data()),
                             static_cast<size_t>(internal_str_len));
  size_t const wire_sz = WireWcharSize();
  size_t const dest_units =
      value != nullptr ? static_cast<size_t>(valueBufferLen) / wire_sz : 0;
  size_t total_units = 0;
  bool truncated = false;
  StatusRecord wide_status = WriteBoundedWideOutput(
      utf8_view, value, dest_units, &total_units, &truncated);
  if (!wide_status.ok()) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle, wide_status);
  }

  if (valueStringLen != nullptr) {
    size_t const total_bytes = total_units * wire_sz;
    *valueStringLen = static_cast<SQLINTEGER>(std::min<size_t>(
        total_bytes,
        static_cast<size_t>(std::numeric_limits<SQLINTEGER>::max())));
  }

  if (truncated) {
    return google::cloud::odbc_bq_driver_internal::LogAndReturnCode(
        *conn_handle,
        StatusRecord{SQLStates::k_01004(), "String data, right truncated"});
  }

  return SQL_SUCCESS;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle,
                            "SQLGetConnectAttrW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Sets attributes related to a statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlsetstmtattr-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLSetStmtAttrA(SQLHSTMT statementHandle,
                                  SQLINTEGER attribute, SQLPOINTER value,
                                  SQLINTEGER valueStringLen) {
  return SQLSetStmtAttr(statementHandle, attribute, value, valueStringLen);
}

SQLRETURN SQL_API SQLSetStmtAttr(SQLHSTMT statementHandle, SQLINTEGER attribute,
                                 SQLPOINTER value,
                                 SQLINTEGER valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSetStmtAttr");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLSetStmtAttr");
    return SQL_ERROR;
  }
  // Call to internal common function for SQLSetStmtAttr and SQLSetStmtAttrW
  // in odbc_statement.h.
  rc = ::google::cloud::odbc_bq_driver::SQLSetStmtAttrInternal(
      statementHandle, attribute, value, valueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLSetStmtAttr");
}
////////////////////////////////////////
// Unicode version of SQLSetStmtAttr.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLSetStmtAttrW(SQLHSTMT statementHandle,
                                  SQLINTEGER attribute, SQLPOINTER value,
                                  SQLINTEGER valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSetStmtAttrW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLSetStmtAttrW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.

  // Call to internal common function for SQLSetStmtAttr and SQLSetStmtAttrW
  // in odbc_statement.h.
  rc = ::google::cloud::odbc_bq_driver::SQLSetStmtAttrInternal(
      statementHandle, attribute, value, valueStringLen);

  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLSetStmtAttrW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the current setting of a statement attribute.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetstmtattr-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetStmtAttrA(SQLHSTMT statementHandle,
                                  SQLINTEGER attribute, SQLPOINTER value,
                                  SQLINTEGER valueBufferLen,
                                  SQLINTEGER* valueStringLen) {
  return SQLGetStmtAttr(statementHandle, attribute, value, valueBufferLen,
                        valueStringLen);
}

SQLRETURN SQL_API SQLGetStmtAttr(SQLHSTMT statementHandle, SQLINTEGER attribute,
                                 SQLPOINTER value, SQLINTEGER valueBufferLen,
                                 SQLINTEGER* valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLGetStmtAttr");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLGetStmtAttr");
    return SQL_ERROR;
  }
  // Call to internal common function for SQLGetStmtAttr and SQLGetStmtAttrW
  // in odbc_statement.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetStmtAttrInternal(
      statementHandle, attribute, value, valueBufferLen, valueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLGetStmtAttr");
}
////////////////////////////////////////
// Unicode version of SQLSetStmtAttr.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetStmtAttrW(SQLHSTMT statementHandle,
                                  SQLINTEGER attribute, SQLPOINTER value,
                                  SQLINTEGER valueBufferLen,
                                  SQLINTEGER* valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLGetStmtAttrW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.
  // Call to internal common function for SQLGetStmtAttr and SQLGetStmtAttrW
  // in odbc_statement.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetStmtAttrInternal(
      statementHandle, attribute, value, valueBufferLen, valueStringLen);

  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLGetStmtAttrW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Sets attributes that govern aspects of environments.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlsetenvattr-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLSetEnvAttr(SQLHENV environmentHandle, SQLINTEGER attribute,
                                SQLPOINTER value,
                                SQLINTEGER valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLSetEnvAttr");

  HandleLock lock(environmentHandle, SQL_HANDLE_ENV);
  if (!lock.isLocked()) {
    return SQL_ERROR;
  }
  // Call to internal function for SQLSetEnvAttr in odbc_environment.h.
  rc = ::google::cloud::odbc_bq_driver::SQLSetEnvAttrInternal(
      environmentHandle, attribute, value, valueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_ENV, environmentHandle, "SQLSetEnvAttr");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the current setting of an environment attribute.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetenvattr-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetEnvAttr(SQLHENV environmentHandle, SQLINTEGER attribute,
                                SQLPOINTER value, SQLINTEGER valueBufferLen,
                                SQLINTEGER* valueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetEnvAttr");
  HandleLock lock(environmentHandle, SQL_HANDLE_ENV);
  if (!lock.isLocked()) {
    return SQL_ERROR;
  }

  // Call to internal function for SQLGetEnvAttr in odbc_environment.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetEnvAttrInternal(
      environmentHandle, attribute, value, valueBufferLen, valueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_ENV, environmentHandle, "SQLGetEnvAttr");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the current setting or value of a single field of a descriptor
// record.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetdescfield-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetDescFieldA(SQLHDESC descriptorHandle,
                                   SQLSMALLINT recNumber, SQLSMALLINT fieldId,
                                   SQLPOINTER outDescValue,
                                   SQLINTEGER outDescValueBufferLen,
                                   SQLINTEGER* outDescValueStringLen) {
  return SQLGetDescField(descriptorHandle, recNumber, fieldId, outDescValue,
                         outDescValueBufferLen, outDescValueStringLen);
}

SQLRETURN SQL_API SQLGetDescField(SQLHDESC descriptorHandle,
                                  SQLSMALLINT recNumber, SQLSMALLINT fieldId,
                                  SQLPOINTER outDescValue,
                                  SQLINTEGER outDescValueBufferLen,
                                  SQLINTEGER* outDescValueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLGetDescField");
  HandleLock lock(descriptorHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, descriptorHandle, "SQLGetDescField");
    return SQL_ERROR;
  }
  rc = google::cloud::odbc_bq_driver::SQLGetDescFieldInternal(
      descriptorHandle, recNumber, fieldId, outDescValue, outDescValueBufferLen,
      outDescValueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, descriptorHandle,
                            "SQLGetDescField");
}
////////////////////////////////////////
// Unicode version of SQLGetDescField.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetDescFieldW(SQLHDESC descriptorHandle,
                                   SQLSMALLINT recNumber, SQLSMALLINT fieldId,
                                   SQLPOINTER outDescValue,
                                   SQLINTEGER outDescValueBufferLen,
                                   SQLINTEGER* outDescValueStringLen) try {
  InitializeTracing("SQLGetDescFieldW");
  HandleLock lock(descriptorHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, descriptorHandle, "SQLGetDescFieldW");
    return SQL_ERROR;
  }

  if (!IsFieldIdentifierString(fieldId)) {
    return google::cloud::odbc_bq_driver::SQLGetDescFieldInternal(
        descriptorHandle, recNumber, fieldId, outDescValue,
        outDescValueBufferLen, outDescValueStringLen);
  }

  std::string utf8_desc_val;
  SQLRETURN rc = google::cloud::odbc_bq_driver::SQLGetDescFieldStringInternal(
      descriptorHandle, recNumber, fieldId, outDescValueBufferLen,
      &utf8_desc_val);
  if (rc != SQL_SUCCESS) {
    return rc;
  }

  OutputBuffer const out_buf{
      outDescValue,
      outDescValue ? static_cast<size_t>(outDescValueBufferLen) : 0};
  size_t wire_bytes = 0;
  rc = WriteUtf8AsWideOutput(descriptorHandle, utf8_desc_val, out_buf,
                             &wire_bytes);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }
  if (outDescValueStringLen) {
    *outDescValueStringLen = SaturatingLength<SQLINTEGER>(wire_bytes);
  }
  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, descriptorHandle,
                            "SQLGetDescFieldW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the current settings or values of multiple fields of a descriptor
// record.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetdescrec-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetDescRecA(
    SQLHDESC descriptorHandle, SQLSMALLINT recNumber, SQLCHAR* name,
    SQLSMALLINT nameBufferLen, SQLSMALLINT* nameStringLen,
    SQLSMALLINT* descType, SQLSMALLINT* descSubType, SQLLEN* descOctetLen,
    SQLSMALLINT* descPrecision, SQLSMALLINT* descScale, SQLSMALLINT* nullable) {
  return SQLGetDescRec(descriptorHandle, recNumber, name, nameBufferLen,
                       nameStringLen, descType, descSubType, descOctetLen,
                       descPrecision, descScale, nullable);
}

SQLRETURN SQL_API
SQLGetDescRec(SQLHDESC descriptorHandle, SQLSMALLINT recNumber, SQLCHAR* name,
              SQLSMALLINT nameBufferLen, SQLSMALLINT* nameStringLen,
              SQLSMALLINT* descType, SQLSMALLINT* descSubType,
              SQLLEN* descOctetLen, SQLSMALLINT* descPrecision,
              SQLSMALLINT* descScale, SQLSMALLINT* nullable) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLGetDescRec");
  HandleLock lock(descriptorHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, descriptorHandle, "SQLGetDescRec");
    return SQL_ERROR;
  }

  rc = google::cloud::odbc_bq_driver::SQLGetDescRecInternal(
      descriptorHandle, recNumber, name, nameBufferLen, nameStringLen, descType,
      descSubType, descOctetLen, descPrecision, descScale, nullable);

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, descriptorHandle, "SQLGetDescRec");
}
////////////////////////////////////////
// Unicode version of SQLGetDescRec.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API
SQLGetDescRecW(SQLHDESC descriptorHandle, SQLSMALLINT recNumber, SQLWCHAR* name,
               SQLSMALLINT nameBufferLen, SQLSMALLINT* nameStringLen,
               SQLSMALLINT* descType, SQLSMALLINT* descSubType,
               SQLLEN* descOctetLen, SQLSMALLINT* descPrecision,
               SQLSMALLINT* descScale, SQLSMALLINT* nullable) try {
  InitializeTracing("SQLGetDescRecW");
  HandleLock lock(descriptorHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, descriptorHandle, "SQLGetDescRecW");
    return SQL_ERROR;
  }

  std::string utf8_name;
  SQLRETURN rc = google::cloud::odbc_bq_driver::SQLGetDescRecStringInternal(
      descriptorHandle, recNumber, nameBufferLen, &utf8_name, descType,
      descSubType, descOctetLen, descPrecision, descScale, nullable);
  if (rc != SQL_SUCCESS) {
    return rc;
  }

  OutputBuffer const out_buf{
      name, name ? WireCharsToBytes(static_cast<size_t>(nameBufferLen)) : 0};
  size_t wire_bytes = 0;
  rc = WriteUtf8AsWideOutput(descriptorHandle, utf8_name, out_buf, &wire_bytes);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }
  if (nameStringLen) {
    *nameStringLen =
        SaturatingLength<SQLSMALLINT>(wire_bytes / WireWcharSize());
  }
  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, descriptorHandle,
                            "SQLGetDescRecW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Sets the value of a single field of a descriptor record.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlsetdescfield-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLSetDescFieldA(SQLHDESC descriptorHandle,
                                   SQLSMALLINT recNumber,
                                   SQLSMALLINT fieldIdentifier,
                                   SQLPOINTER descValue,
                                   SQLINTEGER descValueBufferLen) {
  return SQLSetDescField(descriptorHandle, recNumber, fieldIdentifier,
                         descValue, descValueBufferLen);
}

SQLRETURN SQL_API SQLSetDescField(SQLHDESC descriptorHandle,
                                  SQLSMALLINT recNumber,
                                  SQLSMALLINT fieldIdentifier,
                                  SQLPOINTER descValue,
                                  SQLINTEGER descValueBufferLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSetDescField");
  HandleLock lock(descriptorHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, descriptorHandle, "SQLSetDescField");
    return SQL_ERROR;
  }

  rc = google::cloud::odbc_bq_driver::SQLSetDescFieldInternal(
      descriptorHandle, recNumber, fieldIdentifier, descValue,
      descValueBufferLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, descriptorHandle,
                            "SQLSetDescField");
}
////////////////////////////////////////
// Unicode version of SQLSetDescField.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLSetDescFieldW(SQLHDESC descriptorHandle,
                                   SQLSMALLINT recNumber,
                                   SQLSMALLINT fieldIdentifier,
                                   SQLPOINTER descValue,
                                   SQLINTEGER descValueBufferLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSetDescFieldW");
  HandleLock lock(descriptorHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, descriptorHandle, "SQLSetDescFieldW");
    return SQL_ERROR;
  }

  SQLPOINTER updated_desc_val = descValue;
  SQLINTEGER updated_buf_len = descValueBufferLen;
  StatusRecordOr<std::string> updated_desc_status;
  if (IsFieldIdentifierString(fieldIdentifier)) {
    if (descValue != nullptr) {
      SQLINTEGER char_len = descValueBufferLen;
      if (descValueBufferLen > 0) {
        char_len = static_cast<SQLINTEGER>(
            static_cast<size_t>(descValueBufferLen) / WireWcharSize());
      }
      updated_desc_status = ConvertSQLPointerToSQLChar(descValue, char_len);
      if (!updated_desc_status) {
        auto handle_result =
            google::cloud::odbc_bq_driver::ValidateDescriptorHandle(
                descriptorHandle);
        if (!handle_result) {
          return handle_result.GetCalculatedReturnCode();
        }
        return RecordHandleDiagnostic(descriptorHandle,
                                      updated_desc_status.GetStatusRecord());
      }
      updated_desc_val = (SQLPOINTER)ToSqlChar(updated_desc_status->data());
      updated_buf_len =
          SaturatingLength<SQLINTEGER>(updated_desc_status->size());
    }
  }

  // Handle Unicode conversion of input parameters.

  // Call to common internal function for SQLSetDescField and SQLSetDescFieldW
  // in odbc_descriptor.h.
  rc = google::cloud::odbc_bq_driver::SQLSetDescFieldInternal(
      descriptorHandle, recNumber, fieldIdentifier, updated_desc_val,
      updated_buf_len);

  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, descriptorHandle,
                            "SQLSetDescFieldW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Sets multiple descriptor fields that affect the data type and buffer bound
// to a column or parameter data.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlsetdescrec-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLSetDescRec(SQLHDESC descriptorHandle,
                                SQLSMALLINT recNumber, SQLSMALLINT descType,
                                SQLSMALLINT descSubType, SQLLEN descOctetLen,
                                SQLSMALLINT descPrecision,
                                SQLSMALLINT descScale, SQLPOINTER descData,
                                SQLLEN* descOctetLenPtr,
                                SQLLEN* descIndicator) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSetDescRec");
  HandleLock lock(descriptorHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, descriptorHandle, "SQLSetDescRec");
    return SQL_ERROR;
  }

  rc = google::cloud::odbc_bq_driver::SQLSetDescRecInternal(
      descriptorHandle, recNumber, descType, descSubType, descOctetLen,
      descPrecision, descScale, descData, descOctetLenPtr, descIndicator);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, descriptorHandle, "SQLSetDescRec");
}

////////////////////////////////////////////////////////////////////////////////////////
// Copies descriptor information from one descriptor handle to another.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcopydesc-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLCopyDesc(SQLHDESC sourceDescHandle,
                              SQLHDESC targetDescHandle) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLCopyDesc");
  HandleLock lock(sourceDescHandle, SQL_HANDLE_DESC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DESC, sourceDescHandle, "SQLCopyDesc");
    return SQL_ERROR;
  }
  rc = google::cloud::odbc_bq_driver::SQLCopyDescInternal(sourceDescHandle,
                                                          targetDescHandle);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DESC, targetDescHandle, "SQLCopyDesc");
}

////////////////////////////////////////////////////////////////////////////////////////
// Prepares an SQL string for execution.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlprepare-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLPrepareA(SQLHSTMT statementHandle, SQLCHAR* statementText,
                              SQLINTEGER statementTextLen) {
  return SQLPrepare(statementHandle, statementText, statementTextLen);
}

SQLRETURN SQL_API SQLPrepare(SQLHSTMT statementHandle, SQLCHAR* statementText,
                             SQLINTEGER statementTextLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLPrepare");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLPrepare");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLPrepare and SQLPrepareW
  // in odbc_sql_requests.h.
  rc = google::cloud::odbc_bq_driver::SQLPrepareInternal(
      statementHandle, statementText, statementTextLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLPrepare");
}
////////////////////////////////////////
// Unicode version of SQLPrepare.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLPrepareW(SQLHSTMT statementHandle, SQLWCHAR* statementText,
                              SQLINTEGER statementTextLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLPrepareW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLPrepareW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_stmt_txt;
  SQLCHAR* sqlchar_stmt_txt = nullptr;
  if (statementText) {
    utf8_stmt_txt = BqConvertSQLWCHARToString(statementText, statementTextLen);
    if (!utf8_stmt_txt) {
      return utf8_stmt_txt.GetCalculatedReturnCode();
    }
    sqlchar_stmt_txt = ToSqlChar(utf8_stmt_txt->data());
    if (statementTextLen && statementTextLen != SQL_NTS)
      statementTextLen = utf8_stmt_txt->length();
  }
  // Call to common internal function for SQLPrepare and SQLPrepareW
  // in odbc_sql_requests.h.
  rc = google::cloud::odbc_bq_driver::SQLPrepareInternal(
      statementHandle, sqlchar_stmt_txt, statementTextLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLPrepareW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Binds a buffer to a parameter marker in an SQL statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlbindparameter-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API
SQLBindParameter(SQLHSTMT statementHandle, SQLUSMALLINT parameterNumber,
                 SQLSMALLINT inputOutputType, SQLSMALLINT valueType,
                 SQLSMALLINT parameterType, SQLULEN columnSize,
                 SQLSMALLINT decimalDigits, SQLPOINTER parameterValuePtr,
                 SQLLEN bufferLength, SQLLEN* strLen_or_IndPtr) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLBindParameter");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLBindParameter");
    return SQL_ERROR;
  }

  // Call to internal function for SQLBindParameter in odbc_sql_requests.h.
  rc = google::cloud::odbc_bq_driver::SQLBindParameterInternal(
      statementHandle, parameterNumber, inputOutputType, valueType,
      parameterType, columnSize, decimalDigits, parameterValuePtr, bufferLength,
      strLen_or_IndPtr);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLBindParameter");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the cursor name associated with a specified statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetcursorname-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetCursorNameA(SQLHSTMT statementHandle,
                                    SQLCHAR* cursorName,
                                    SQLSMALLINT cursorNameBufferLen,
                                    SQLSMALLINT* cursorNameStringLen) {
  return SQLGetCursorName(statementHandle, cursorName, cursorNameBufferLen,
                          cursorNameStringLen);
}

SQLRETURN SQL_API SQLGetCursorName(SQLHSTMT statementHandle,
                                   SQLCHAR* cursorName,
                                   SQLSMALLINT cursorNameBufferLen,
                                   SQLSMALLINT* cursorNameStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLGetCursorName");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLGetCursorName");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLGetCursorName and SQLGetCursorNameW
  // in odbc_sql_requests.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetCursorNameInternal(
      statementHandle, cursorName, cursorNameBufferLen, cursorNameStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLGetCursorName");
}
////////////////////////////////////////
// Unicode version of SQLGetCursorName.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetCursorNameW(SQLHSTMT statementHandle,
                                    SQLWCHAR* cursorName,
                                    SQLSMALLINT cursorNameBufferLen,
                                    SQLSMALLINT* cursorNameStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLGetCursorNameW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  SQLCHAR cursor_name[kBufferLength] = {0};
  SQLSMALLINT cursor_name_len = 0;

  // Call to common internal function for SQLGetCursorName and SQLGetCursorNameW
  // in odbc_sql_requests.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetCursorNameInternal(
      statementHandle, cursor_name, cursorNameBufferLen, &cursor_name_len);

  // Handle Unicode conversion of output parameters.
  if (SQL_SUCCEEDED(rc) && cursor_name_len > 0) {
    StatusRecordOr<std::wstring> utf16_cur_name =
        Utf8ToUtf16((char*)cursor_name);
    if (!utf16_cur_name) {
      return utf16_cur_name.GetCalculatedReturnCode();
    }
    WriteWideToWireBuffer(*utf16_cur_name, cursorName, utf16_cur_name->size(),
                          /*null_terminate=*/true);
  }
  if (cursorNameStringLen) *cursorNameStringLen = cursor_name_len;

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLGetCursorNameW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Associates a cursor name with an active statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlsetcursorname-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLSetCursorNameA(SQLHSTMT statementHandle,
                                    SQLCHAR* cursorName,
                                    SQLSMALLINT cursorNameLen) {
  return SQLSetCursorName(statementHandle, cursorName, cursorNameLen);
}

SQLRETURN SQL_API SQLSetCursorName(SQLHSTMT statementHandle,
                                   SQLCHAR* cursorName,
                                   SQLSMALLINT cursorNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSetCursorName");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLSetCursorName");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLSetCursorName and SQLSetCursorNameW
  // in odbc_sql_requests.h.
  rc = ::google::cloud::odbc_bq_driver::SQLSetCursorNameInternal(
      statementHandle, cursorName, cursorNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLSetCursorName");
}
////////////////////////////////////////
// Unicode version of SQLSetCursorName.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLSetCursorNameW(SQLHSTMT statementHandle,
                                    SQLWCHAR* cursorName,
                                    SQLSMALLINT cursorNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSetCursorNameW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLSetCursorNameW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.
  if (cursorNameLen <= 0 && cursorNameLen != SQL_NTS) {
    StatusRecord status_record = {SQLStates::k_HY090(),
                                  "Invalid string length"};
    return status_record.CalculateReturnCode();
  }
  SQLCHAR* sqlchar_cur_name = nullptr;
  StatusRecordOr<std::string> utf8_cur_name;
  if (cursorName) {
    utf8_cur_name = BqConvertSQLWCHARToString(cursorName, cursorNameLen);
    if (!utf8_cur_name) {
      return utf8_cur_name.GetCalculatedReturnCode();
    }
    sqlchar_cur_name = ToSqlChar(utf8_cur_name->data());
    if (cursorNameLen && cursorNameLen != SQL_NTS)
      cursorNameLen = utf8_cur_name->length();
  }

  // Call to common internal function for SQLSetCursorName and SQLSetCursorNameW
  // in odbc_sql_requests.h.
  rc = ::google::cloud::odbc_bq_driver::SQLSetCursorNameInternal(
      statementHandle, sqlchar_cur_name, cursorNameLen);

  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLSetCursorNameW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Executes a prepared statement, using the current values of the parameter
// marker variables if any parameter markers exist in the statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlexecute-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLExecute(SQLHSTMT statementHandle) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLExecute");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLExecute");
    return SQL_ERROR;
  }

  // Call to Acquire mutex for statement handle in odbc_lock.h.

  // Call to internal common function for SQLGetInfo and SQLGetInfoW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLExecuteInternal(statementHandle);

  // Call to Release mutex for statement handle in odbc_lock.h.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLExecute");
}

////////////////////////////////////////////////////////////////////////////////////////
// Executes a prepared statement, using the current values of the parameter
// marker variables if any parameter markers exist in the statement.
//
// Fastest way to submit a SQL statement for one-time execution
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlexecdirect-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLExecDirectA(SQLHSTMT statementHandle,
                                 SQLCHAR* statementText,
                                 SQLINTEGER statementTextLen) {
  return SQLExecDirect(statementHandle, statementText, statementTextLen);
}

SQLRETURN SQL_API SQLExecDirect(SQLHSTMT statementHandle,
                                SQLCHAR* statementText,
                                SQLINTEGER statementTextLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLExecDirect");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLExecDirect");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLExecDirect and SQLExecDirectW
  // in odbc_sql_requests.h.
  rc = google::cloud::odbc_bq_driver::SQLExecDirectInternal(
      statementHandle, statementText, statementTextLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLExecDirect");
}

////////////////////////////////////////
// Unicode version of SQLExecDirect.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLExecDirectW(SQLHSTMT statementHandle,
                                 SQLWCHAR* statementText,
                                 SQLINTEGER statementTextLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLExecDirectW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLExecDirectW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_stmt_txt;
  SQLCHAR* sqlchar_stmt_txt = nullptr;
  if (statementText) {
    utf8_stmt_txt = BqConvertSQLWCHARToString(statementText, statementTextLen);
    if (!utf8_stmt_txt) {
      return utf8_stmt_txt.GetCalculatedReturnCode();
    }
    sqlchar_stmt_txt = ToSqlChar(utf8_stmt_txt->data());
    if (statementTextLen && statementTextLen != SQL_NTS)
      statementTextLen = utf8_stmt_txt->length();
  }

  // Call to common internal function for SQLExecDirect and SQLExecDirectW
  // in odbc_sql_requests.h.
  // Handle Unicode conversion of output parameters.
  rc = google::cloud::odbc_bq_driver::SQLExecDirectInternal(
      statementHandle, sqlchar_stmt_txt, statementTextLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLExecDirectW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the SQL string as modified by the driver. Does not execute the SQL
// statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlnativesql-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLNativeSqlA(SQLHDBC connectionHandle,
                                SQLCHAR* inStatementText,
                                SQLINTEGER inStatementTextLen,
                                SQLCHAR* outStatementText,
                                SQLINTEGER outStatementTextBufferLen,
                                SQLINTEGER* outStatementTextLen) {
  return SQLNativeSql(connectionHandle, inStatementText, inStatementTextLen,
                      outStatementText, outStatementTextBufferLen,
                      outStatementTextLen);
}

SQLRETURN SQL_API SQLNativeSql(SQLHDBC connectionHandle,
                               SQLCHAR* inStatementText,
                               SQLINTEGER inStatementTextLen,
                               SQLCHAR* outStatementText,
                               SQLINTEGER outStatementTextBufferLen,
                               SQLINTEGER* outStatementTextLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLNativeSql");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLNativeSql");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLNativeSql and SQLNativeSqlW
  // in odbc_sql_results.h.
  rc = ::google::cloud::odbc_bq_driver::SQLNativeSqlInternal(
      connectionHandle, inStatementText, inStatementTextLen, outStatementText,
      outStatementTextBufferLen, outStatementTextLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle, "SQLNativeSql");
}
////////////////////////////////////////
// Unicode version of SQLNativeSql.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLNativeSqlW(SQLHDBC connectionHandle,
                                SQLWCHAR* inStatementText,
                                SQLINTEGER inStatementTextLen,
                                SQLWCHAR* outStatementText,
                                SQLINTEGER outStatementTextBufferLen,
                                SQLINTEGER* outStatementTextLen) try {
  InitializeTracing("SQLNativeSqlW");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLNativeSqlW");
    return SQL_ERROR;
  }

  StatusRecordOr<ConnectionHandle*> handle_result =
      google::cloud::odbc_bq_driver::ValidateConnectionHandle(connectionHandle);
  if (!handle_result) {
    return handle_result.GetCalculatedReturnCode();
  }

  if (!inStatementText) {
    return RecordHandleDiagnostic(
        connectionHandle,
        {SQLStates::k_HY009(), "Invalid use of null pointer"});
  }
  if ((inStatementTextLen < 0 && inStatementTextLen != SQL_NTS) ||
      outStatementTextBufferLen < 0) {
    return RecordHandleDiagnostic(
        connectionHandle,
        {SQLStates::k_HY090(), "Invalid string or buffer length"});
  }
  if (inStatementTextLen == 0) {
    return RecordHandleDiagnostic(
        connectionHandle, {SQLStates::k_HY090(), "Empty SQL statement"});
  }

  StatusRecordOr<std::string> utf8_in_stmt_txt =
      BqConvertSQLWCHARToString(inStatementText, inStatementTextLen);
  if (!utf8_in_stmt_txt) {
    return RecordHandleDiagnostic(connectionHandle,
                                  utf8_in_stmt_txt.GetStatusRecord());
  }

  std::string utf8_out_sql;
  SQLRETURN rc = ::google::cloud::odbc_bq_driver::SQLNativeSqlStringInternal(
      connectionHandle, ToSqlChar(utf8_in_stmt_txt->data()),
      static_cast<SQLINTEGER>(utf8_in_stmt_txt->size()), &utf8_out_sql);
  if (rc != SQL_SUCCESS) {
    return rc;
  }

  StatusRecordOr<std::wstring> utf16_out_stmt_txt = Utf8ToUtf16(utf8_out_sql);
  if (!utf16_out_stmt_txt) {
    return RecordHandleDiagnostic(connectionHandle,
                                  utf16_out_stmt_txt.GetStatusRecord());
  }

  size_t wire_bytes = 0;
  if (outStatementTextBufferLen == 0) {
    WriteWideToWireBufferTruncating(*utf16_out_stmt_txt,
                                    OutputBuffer{nullptr, 0}, &wire_bytes);
    if (outStatementTextLen) {
      *outStatementTextLen =
          SaturatingLength<SQLINTEGER>(wire_bytes / WireWcharSize());
    }
    return RecordHandleDiagnostic(
        connectionHandle,
        {SQLStates::k_01004(), "String data, right truncated"});
  }

  OutputBuffer const out_buf{
      outStatementText,
      outStatementText
          ? WireCharsToBytes(static_cast<size_t>(outStatementTextBufferLen))
          : 0};
  StatusRecord write_status = WriteWideToWireBufferTruncating(
      *utf16_out_stmt_txt, out_buf, &wire_bytes);
  if (outStatementTextLen) {
    *outStatementTextLen =
        SaturatingLength<SQLINTEGER>(wire_bytes / WireWcharSize());
  }
  if (!write_status.ok()) {
    return RecordHandleDiagnostic(connectionHandle, write_status);
  }

  return SQL_SUCCESS;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle, "SQLNativeSqlW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the number of parameters in an SQL statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlnumparams-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLNumParams(SQLHSTMT statementHandle,
                               SQLSMALLINT* paramCount) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLNumParams");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLNumParams");
    return SQL_ERROR;
  }

  // Call to internal function for SQLNumParams in odbc_sql_requests.h.
  rc = google::cloud::odbc_bq_driver::SQLNumParamsInternal(statementHandle,
                                                           paramCount);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLNumParams");
}

////////////////////////////////////////////////////////////////////////////////////////
// Used together with SQLPutData to supply parameter data at statement execution
// time, and with SQLGetData to retrieve streamed output parameter data.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlparamdata-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLParamData(SQLHSTMT statementHandle,
                               SQLPOINTER* paramOrTargetValue) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLParamData");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLParamData");
    return SQL_ERROR;
  }

  // Call to internal function for SQLParamData in odbc_sql_requests.h.
  rc = google::cloud::odbc_bq_driver::SQLParamDataInternal(statementHandle,
                                                           paramOrTargetValue);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLParamData");
}

////////////////////////////////////////////////////////////////////////////////////////
// Allows an application to send data for a parameter or column to the driver at
// statement execution time.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlputdata-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLPutData(SQLHSTMT statementHandle, SQLPOINTER paramData,
                             SQLLEN paramDataLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLPutData");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLPutData");
    return SQL_ERROR;
  }

  // Call to internal function for SQLPutData in odbc_sql_requests.h.
  rc = ::google::cloud::odbc_bq_driver::SQLPutDataInternal(
      statementHandle, paramData, paramDataLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLPutData");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the description of a parameter marker associated with a
// prepared SQL statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqldescribeparam-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLDescribeParam(SQLHSTMT statementHandle,
                                   SQLUSMALLINT paramNumber,
                                   SQLSMALLINT* paramSqlType,
                                   SQLULEN* paramSize, SQLSMALLINT* paramScale,
                                   SQLSMALLINT* paramNullable) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLDescribeParam");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLDescribeParam");
    return SQL_ERROR;
  }

  // Call to internal function for SQLDescribeParam in odbc_sql_requests.h.
  rc = ::google::cloud::odbc_bq_driver::SQLDescribeParamInternal(
      statementHandle, paramNumber, paramSqlType, paramSize, paramScale,
      paramNullable);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLDescribeParam");
}

////////////////////////////////////////////////////////////////////////////////////////
// Retrieves data for a single column in the result set.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetdata-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetData(SQLHSTMT statementHandle,
                             SQLUSMALLINT columnNumber, SQLSMALLINT targetCType,
                             SQLPOINTER targetValue,
                             SQLLEN targetValueBufferLen,
                             SQLLEN* targetValueStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLGetData");
    return SQL_ERROR;
  }

  // Call to internal function for SQLGetData in odbc_sql_results.h.
  rc = ::google::cloud::odbc_bq_driver::SQLGetDataInternal(
      statementHandle, columnNumber, targetCType, targetValue,
      targetValueBufferLen, targetValueStringLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLGetData");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the number of columns in a result set.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlnumresultcols-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLNumResultCols(SQLHSTMT statementHandle,
                                   SQLSMALLINT* columnCount) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLNumResultCols");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLNumResultCols");
    return SQL_ERROR;
  }
  // Call to internal function for SQLNumResultCols in odbc_sql_results.h.
  rc = google::cloud::odbc_bq_driver::SQLNumResultColsInternal(statementHandle,
                                                               columnCount);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLNumResultCols");
}
////////////////////////////////////////////////////////////////////////////////////////
// Fetches the next rowset of data from the result set and returns data for
// all bound columns.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlfetch-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLFetch(SQLHSTMT statementHandle) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLFetch");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLFetch");
    return SQL_ERROR;
  }
  // Call to internal common function for SQLGetInfo and SQLGetInfoW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLFetchInternal(statementHandle);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLFetch");
}

////////////////////////////////////////////////////////////////////////////////////////
// Fetches the specified rowset of data from the result set and returns data for
// all bound columns. Rowsets can be specified at an absolute or relative
// position or by bookmark.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlextendedfetch-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLExtendedFetch(SQLHSTMT statementHandletmt,
                                   SQLUSMALLINT fetchOrientation,
                                   SQLLEN fetchOffset, SQLULEN* rowCount,
                                   SQLUSMALLINT* rowStatusArray) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandletmt, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandletmt, "SQLExtendedFetch");
    return SQL_ERROR;
  }
  // Call to Trace function entry in odbc_trace.h if tracing is enabled.

  // Call to internal function for SQLExtendedFetch in odbc_sql_results.h.

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandletmt,
                            "SQLExtendedFetch");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns descriptor information for a column in a result set. Descriptor
// information is returned as a character string, a descriptor-dependent value,
// or an integer value.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcolattribute-function
////////////////////////////////////////////////////////////////////////////////////////
// TODO(b/369324094): Unicode SQLColAttribute API not linking with ODBC library
// on Windows x86
#if !defined(_WIN32) || defined(_WIN64)
SQLRETURN SQL_API SQLColAttributeA(SQLHSTMT statementHandle,
                                   SQLUSMALLINT columnNumber,
                                   SQLUSMALLINT fieldIdentifier,
                                   SQLPOINTER characterAttribute,
                                   SQLSMALLINT characterAttributeBufferLen,
                                   SQLSMALLINT* characterAttributeStringLen,
                                   SQLLEN* numericAttribute) {
  return SQLColAttribute(statementHandle, columnNumber, fieldIdentifier,
                         characterAttribute, characterAttributeBufferLen,
                         characterAttributeStringLen, numericAttribute);
}
#endif /* WIN32 || WIN64 */

SQLRETURN SQL_API SQLColAttribute(SQLHSTMT statementHandle,
                                  SQLUSMALLINT columnNumber,
                                  SQLUSMALLINT fieldIdentifier,
                                  SQLPOINTER characterAttribute,
                                  SQLSMALLINT characterAttributeBufferLen,
                                  SQLSMALLINT* characterAttributeStringLen,
                                  SQLLEN* numericAttribute) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLColAttribute");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColAttribute");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLColAttribute and SQLColAttributeW
  // in odbc_sql_results.h.
  rc = ::google::cloud::odbc_bq_driver::SQLColAttributeInternal(
      statementHandle, columnNumber, fieldIdentifier, characterAttribute,
      characterAttributeBufferLen, characterAttributeStringLen,
      numericAttribute);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLColAttribute");
}
////////////////////////////////////////
// Unicode version of SQLColAttribute.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLColAttributeW(SQLHSTMT statementHandle,
                                   SQLUSMALLINT columnNumber,
                                   SQLUSMALLINT fieldIdentifier,
                                   SQLPOINTER characterAttribute,
                                   SQLSMALLINT characterAttributeBufferLen,
                                   SQLSMALLINT* characterAttributeStringLen,
                                   SQLLEN* numericAttribute) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLSMALLINT character_attribute_string_len = 0;
  InitializeTracing("SQLColAttributeW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColAttributeW");
    return SQL_ERROR;
  }

  SQLPOINTER updated_character_attrib_val;
  SQLCHAR character_attrib_val[kBufferLength] = "Not Set";
  StatusRecordOr<std::wstring> updated_out_character_attr_status;
  updated_character_attrib_val = (SQLPOINTER)character_attrib_val;
  // reset characterAttribute buffer to make sure it doesn't contain garbage or
  // cache value.
  std::memset(characterAttribute, '\0', characterAttributeBufferLen);

  // Handle Unicode conversion of input parameters.
  // Call to common internal function for SQLColAttribute and SQLColAttributeW
  // in odbc_sql_results.h.
  rc = ::google::cloud::odbc_bq_driver::SQLColAttributeInternal(
      statementHandle, columnNumber, fieldIdentifier,
      updated_character_attrib_val, characterAttributeBufferLen,
      &character_attribute_string_len, numericAttribute);

  // Handle Unicode conversion of output parameters.
  if (SQL_SUCCEEDED(rc) && character_attribute_string_len >= 0) {
    if (IsFieldIdentifierString(fieldIdentifier)) {
      updated_out_character_attr_status = ConvertSQLPointerToSQLWChar(
          updated_character_attrib_val, characterAttributeBufferLen);
      if (!updated_out_character_attr_status) {
        return updated_out_character_attr_status.GetCalculatedReturnCode();
      }
      std::wstring const& wstr = *updated_out_character_attr_status;
      size_t const wire_sz = WireWcharSize();
      size_t const dest_chars =
          static_cast<size_t>(characterAttributeBufferLen) / wire_sz;
      size_t const to_copy = std::min<size_t>(wstr.size(), dest_chars);
      bool const can_null_terminate =
          static_cast<size_t>(characterAttributeBufferLen) >= wire_sz &&
          to_copy < dest_chars;
      WriteWideToWireBuffer(wstr, characterAttribute, to_copy,
                            can_null_terminate);
      character_attribute_string_len = static_cast<SQLSMALLINT>(wstr.size());

    } else {
      std::memcpy(characterAttribute, (SQLPOINTER)updated_character_attrib_val,
                  characterAttributeBufferLen);
    }
  }
  if (characterAttributeStringLen) {
    *characterAttributeStringLen = character_attribute_string_len;
#ifdef WIN32
    *characterAttributeStringLen =
        character_attribute_string_len * WireWcharSize();
#endif  // WIN32
  }

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLColAttributeW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Deprecated and Replaced by SQLColAttribute in ODBC 3.0.
// Please see the definition for that function.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcolattributes-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLColAttributesA(SQLHSTMT statementHandle,
                                    SQLUSMALLINT columnNumber,
                                    SQLUSMALLINT fieldIdentifier,
                                    SQLPOINTER characterAttribute,
                                    SQLSMALLINT characterAttributeBufferLen,
                                    SQLSMALLINT* characterAttributeStringLen,
                                    SQLLEN* numericAttribute) {
  return SQLColAttributes(statementHandle, columnNumber, fieldIdentifier,
                          characterAttribute, characterAttributeBufferLen,
                          characterAttributeStringLen, numericAttribute);
}

SQLRETURN SQL_API SQLColAttributes(SQLHSTMT statementHandle,
                                   SQLUSMALLINT columnNumber,
                                   SQLUSMALLINT fieldIdentifier,
                                   SQLPOINTER characterAttribute,
                                   SQLSMALLINT characterAttributeBufferLen,
                                   SQLSMALLINT* characterAttributeStringLen,
                                   SQLLEN* numericAttribute) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColAttributes");
    return SQL_ERROR;
  }
  // Call to Trace function entry in odbc_trace.h if tracing is enabled.

  // Call to common internal function for SQLColAttribute and SQLColAttributeW
  // in odbc_sql_results.h.

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLColAttributes");
}
////////////////////////////////////////
// Unicode version of SQLColAttributes.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLColAttributesW(SQLHSTMT statementHandle,
                                    SQLUSMALLINT columnNumber,
                                    SQLUSMALLINT fieldIdentifier,
                                    SQLPOINTER characterAttribute,
                                    SQLSMALLINT characterAttributeBufferLen,
                                    SQLSMALLINT* characterAttributeStringLen,
                                    SQLLEN* numericAttribute) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLCHAR character_attribute_buffer[kBufferLength] = {0};
  SQLSMALLINT character_attribute_buffer_len = 0;
  InitializeTracing("SQLColAttributesW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColAttributesW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  // Call to common internal function for SQLColAttribute and SQLColAttributeW
  // in odbc_sql_results.h.
  // Handle Unicode conversion of output parameters.
  if (SQL_SUCCEEDED(rc) && character_attribute_buffer_len > 0) {
    StatusRecordOr<std::wstring> utf16_character_attribute =
        Utf8ToUtf16((char*)character_attribute_buffer);
    if (!utf16_character_attribute) {
      return utf16_character_attribute.GetCalculatedReturnCode();
    }
    size_t const wire_sz = WireWcharSize();
    size_t const dest_chars =
        static_cast<size_t>(character_attribute_buffer_len) / wire_sz;
    size_t const to_copy =
        std::min<size_t>(utf16_character_attribute->size(), dest_chars);
    WriteWideToWireBuffer(*utf16_character_attribute, characterAttribute,
                          to_copy);
  }
  if (characterAttributeStringLen)
    *characterAttributeStringLen = character_attribute_buffer_len;

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLColAttributesW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the result descriptor information for one column in the result set.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqldescribecol-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLDescribeColA(
    SQLHSTMT statementHandle, SQLUSMALLINT columnNumber, SQLCHAR* columnName,
    SQLSMALLINT columnNameBufferLen, SQLSMALLINT* columnNameLe,
    SQLSMALLINT* columnSQLdataType, SQLULEN* columnSize,
    SQLSMALLINT* decimalDigits, SQLSMALLINT* columnNullable) {
  return SQLDescribeCol(statementHandle, columnNumber, columnName,
                        columnNameBufferLen, columnNameLe, columnSQLdataType,
                        columnSize, decimalDigits, columnNullable);
}

SQLRETURN SQL_API SQLDescribeCol(
    SQLHSTMT statementHandle, SQLUSMALLINT columnNumber, SQLCHAR* columnName,
    SQLSMALLINT columnNameBufferLen, SQLSMALLINT* columnNameLe,
    SQLSMALLINT* columnSQLdataType, SQLULEN* columnSize,
    SQLSMALLINT* decimalDigits, SQLSMALLINT* columnNullable) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLDescribeCol");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLDescribeCol");
    return SQL_ERROR;
  }
  // Call to common internal function for SQLDescribeCol and SQLDescribeColW
  // in odbc_sql_results.h.
  rc = ::google::cloud::odbc_bq_driver::SQLDescribeColInternal(
      statementHandle, columnNumber, columnName, columnNameBufferLen,
      columnNameLe, columnSQLdataType, columnSize, decimalDigits,
      columnNullable);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLDescribeCol");
}
////////////////////////////////////////
// Unicode version of SQLDescribeCol.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLDescribeColW(
    SQLHSTMT statementHandle, SQLUSMALLINT columnNumber, SQLWCHAR* columnName,
    SQLSMALLINT columnNameBufferLen, SQLSMALLINT* columnNameLen,
    SQLSMALLINT* columnSQLdataType, SQLULEN* columnSize,
    SQLSMALLINT* decimalDigits, SQLSMALLINT* columnNullable) try {
  InitializeTracing("SQLDescribeColW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLDescribeColW");
    return SQL_ERROR;
  }

  std::string utf8_col_name;
  SQLRETURN rc = ::google::cloud::odbc_bq_driver::SQLDescribeColStringInternal(
      statementHandle, columnNumber, columnNameBufferLen, &utf8_col_name,
      columnSQLdataType, columnSize, decimalDigits, columnNullable);
  if (rc != SQL_SUCCESS) {
    return rc;
  }

  OutputBuffer const out_buf{
      columnName,
      columnName ? WireCharsToBytes(static_cast<size_t>(columnNameBufferLen))
                 : 0};
  size_t wire_bytes = 0;
  rc = WriteUtf8AsWideOutput(statementHandle, utf8_col_name, out_buf,
                             &wire_bytes);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }
  if (columnNameLen) {
    *columnNameLen =
        SaturatingLength<SQLSMALLINT>(wire_bytes / WireWcharSize());
  }
  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLDescribeColW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Binds application data buffers to columns in the result set.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlbindcol-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLBindCol(SQLHSTMT statementHandle,
                             SQLUSMALLINT columnNumber, SQLSMALLINT targetCType,
                             SQLPOINTER targetValuePtr,
                             SQLLEN targetValueBufferLen,
                             SQLLEN* targetValueStrLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLBindCol");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLBindCol");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLGetInfo and SQLGetInfoW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLBindColInternal(
      statementHandle, columnNumber, targetCType, targetValuePtr,
      targetValueBufferLen, targetValueStrLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLBindCol");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the number of rows affected by an UPDATE, INSERT, or DELETE
// statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlrowcount-function.
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLRowCount(SQLHSTMT statementHandle, SQLLEN* rowCount) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLRowCount");

  // Call to Acquire mutex for statement handle in odbc_lock.h.
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLRowCount");
    return SQL_ERROR;
  }
  // Call to internal function for SQLRowCount in odbc_sql_results.h.
  rc = ::google::cloud::odbc_bq_driver::SQLRowCountInternal(statementHandle,
                                                            rowCount);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLRowCount");
}

////////////////////////////////////////////////////////////////////////////////////////
// Fetches the specified rowset of data from the result set and returns
// data for all bound columns.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlfetchscroll-function.
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLFetchScroll(SQLHSTMT statementHandle,
                                 SQLSMALLINT fetchOrientation,
                                 SQLLEN fetchOffset) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLFetchScroll");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLFetchScroll");
    return SQL_ERROR;
  }

  // Call to internal function for SQLFetchScroll in odbc_sql_results.h.
  rc = ::google::cloud::odbc_bq_driver::SQLFetchScrollInternal(
      statementHandle, fetchOrientation, fetchOffset);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLFetchScroll");
}

////////////////////////////////////////////////////////////////////////////////////////
// Determines whether more results are available on a statement containing
// SELECT, UPDATE, INSERT, or DELETE statements and, if so, initializes
// processing for those results.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlmoreresults-function
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLMoreResults(SQLHSTMT statementHandle) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLMoreResults");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLMoreResults");
    return SQL_ERROR;
  }

  // Call to internal common function for SQLGetInfo and SQLGetInfoW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLMoreResultsInternal(statementHandle);

  // Call to Release mutex for statement handle in odbc_lock.h.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLMoreResults");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the current value of a field of a record of the diagnostic data
// structure (associated with a specified handle) that contains error, warning,
// and status information.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetdiagfield-function.
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetDiagFieldA(SQLSMALLINT handleType, SQLHANDLE handle,
                                   SQLSMALLINT recNumber,
                                   SQLSMALLINT diagIdentifier,
                                   SQLPOINTER diagInfo,
                                   SQLSMALLINT diagInfoBufferLen,
                                   SQLSMALLINT* diagInfoStringLen) {
  return SQLGetDiagField(handleType, handle, recNumber, diagIdentifier,
                         diagInfo, diagInfoBufferLen, diagInfoStringLen);
}

SQLRETURN SQL_API SQLGetDiagField(SQLSMALLINT handleType, SQLHANDLE handle,
                                  SQLSMALLINT recNumber,
                                  SQLSMALLINT diagIdentifier,
                                  SQLPOINTER diagInfo,
                                  SQLSMALLINT diagInfoBufferLen,
                                  SQLSMALLINT* diagInfoStringLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetDiagField");

  HandleLock lock(handle, handleType);
  if (!lock.isLocked()) {
    HandleLockError(handleType, handle, "SQLGetDiagField");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLGetDiagField and SQLGetDiagFieldW
  // in odbc_diagnostics.h.
  rc = google::cloud::odbc_bq_driver::SQLGetDiagFieldInternal(
      handleType, handle, recNumber, diagIdentifier, diagInfo,
      diagInfoBufferLen, diagInfoStringLen);

  return rc;
} catch (...) {
  return ReportApiException(handleType, handle, "SQLGetDiagField",
                            /*attach_diagnostic=*/false);
}
////////////////////////////////////////
// Unicode version of SQLGetDiagField.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetDiagFieldW(SQLSMALLINT handleType, SQLHANDLE handle,
                                   SQLSMALLINT recNumber,
                                   SQLSMALLINT diagIdentifier,
                                   SQLPOINTER diagInfo,
                                   SQLSMALLINT diagInfoBufferLen,
                                   SQLSMALLINT* diagInfoStringLen) try {
  InitializeTracing("SQLGetDiagFieldW");

  HandleLock lock(handle, handleType);
  if (!lock.isLocked()) {
    HandleLockError(handleType, handle, "SQLGetDiagFieldW");
    return SQL_ERROR;
  }

  if (!IsDiagIdentifierString(diagIdentifier)) {
    return google::cloud::odbc_bq_driver::SQLGetDiagFieldInternal(
        handleType, handle, recNumber, diagIdentifier, diagInfo,
        diagInfoBufferLen, diagInfoStringLen);
  }

  std::string utf8_diag_info;
  SQLRETURN rc = google::cloud::odbc_bq_driver::SQLGetDiagFieldStringInternal(
      handleType, handle, recNumber, diagIdentifier, diagInfoBufferLen,
      &utf8_diag_info);
  if (rc != SQL_SUCCESS) {
    return rc;
  }

  OutputBuffer const out_buf{
      diagInfo, diagInfo ? static_cast<size_t>(diagInfoBufferLen) : 0};
  size_t wire_bytes = 0;
  rc = WriteUtf8AsWideOutput(handle, utf8_diag_info, out_buf, &wire_bytes,
                             /*record_diagnostic=*/false);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }
  if (diagInfoStringLen) {
    *diagInfoStringLen = SaturatingLength<SQLSMALLINT>(wire_bytes);
  }
  return rc;
} catch (...) {
  return ReportApiException(handleType, handle, "SQLGetDiagFieldW",
                            /*attach_diagnostic=*/false);
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the current values of multiple fields of a diagnostic record that
// contains error, warning, and status information.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetdiagrec-function.
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLGetDiagRecA(SQLSMALLINT handleType, SQLHANDLE handle,
                                 SQLSMALLINT recNumber, SQLCHAR* sqlState,
                                 SQLINTEGER* nativeError, SQLCHAR* messageText,
                                 SQLSMALLINT messageTextBufferLen,
                                 SQLSMALLINT* messageTextLen) {
  return SQLGetDiagRec(handleType, handle, recNumber, sqlState, nativeError,
                       messageText, messageTextBufferLen, messageTextLen);
}

SQLRETURN SQL_API SQLGetDiagRec(SQLSMALLINT handleType, SQLHANDLE handle,
                                SQLSMALLINT recNumber, SQLCHAR* sqlState,
                                SQLINTEGER* nativeError, SQLCHAR* messageText,
                                SQLSMALLINT messageTextBufferLen,
                                SQLSMALLINT* messageTextLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLGetDiagRec");

  HandleLock lock(handle, handleType);
  if (!lock.isLocked()) {
    HandleLockError(handleType, handle, "SQLGetDiagRec");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLGetDiagRec and SQLGetDiagRecW
  // in odbc_diagnostics.h.
  rc = google::cloud::odbc_bq_driver::SQLGetDiagRecInternal(
      handleType, handle, recNumber, sqlState, nativeError, messageText,
      messageTextBufferLen, messageTextLen);

  return rc;
} catch (...) {
  return ReportApiException(handleType, handle, "SQLGetDiagRec",
                            /*attach_diagnostic=*/false);
}
////////////////////////////////////////
// Unicode version of SQLGetDiagRec.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLGetDiagRecW(SQLSMALLINT handleType, SQLHANDLE handle,
                                 SQLSMALLINT recNumber, SQLWCHAR* sqlState,
                                 SQLINTEGER* nativeError, SQLWCHAR* messageText,
                                 SQLSMALLINT messageTextBufferLen,
                                 SQLSMALLINT* messageTextLen) try {
  InitializeTracing("SQLGetDiagRecW");

  HandleLock lock(handle, handleType);
  if (!lock.isLocked()) {
    HandleLockError(handleType, handle, "SQLGetDiagRecW");
    return SQL_ERROR;
  }

  std::string utf8_sql_state;
  std::string utf8_message_text;
  SQLRETURN rc = google::cloud::odbc_bq_driver::SQLGetDiagRecStringInternal(
      handleType, handle, recNumber, messageTextBufferLen, &utf8_sql_state,
      nativeError, &utf8_message_text);
  if (rc != SQL_SUCCESS) {
    return rc;
  }

  if (sqlState) {
    // SQLState is always 5 characters + terminating NUL (6 code units).
    StatusRecordOr<std::wstring> utf16_sql_state = Utf8ToUtf16(utf8_sql_state);
    if (!utf16_sql_state) {
      return utf16_sql_state.GetCalculatedReturnCode();
    }
    WriteWideToWireBufferTruncating(
        *utf16_sql_state, OutputBuffer{sqlState, WireCharsToBytes(6)});
  }

  OutputBuffer const out_buf{
      messageText,
      messageText ? WireCharsToBytes(static_cast<size_t>(messageTextBufferLen))
                  : 0};
  size_t wire_bytes = 0;
  rc = WriteUtf8AsWideOutput(handle, utf8_message_text, out_buf, &wire_bytes,
                             /*record_diagnostic=*/false);
  if (!SQL_SUCCEEDED(rc)) {
    return rc;
  }
  if (messageTextLen) {
    *messageTextLen =
        SaturatingLength<SQLSMALLINT>(wire_bytes / WireWcharSize());
  }
  return rc;
} catch (...) {
  return ReportApiException(handleType, handle, "SQLGetDiagRecW",
                            /*attach_diagnostic=*/false);
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the list of column names in specified tables.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcolumns-function.
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLColumnsA(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                              SQLSMALLINT catalogNameLen, SQLCHAR* schemaName,
                              SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
                              SQLSMALLINT tableNameLen, SQLCHAR* columnName,
                              SQLSMALLINT columnNameLen) {
  return SQLColumns(statementHandle, catalogName, catalogNameLen, schemaName,
                    schemaNameLen, tableName, tableNameLen, columnName,
                    columnNameLen);
}

SQLRETURN SQL_API SQLColumns(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                             SQLSMALLINT catalogNameLen, SQLCHAR* schemaName,
                             SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
                             SQLSMALLINT tableNameLen, SQLCHAR* columnName,
                             SQLSMALLINT columnNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLColumns");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColumns");
    return SQL_ERROR;
  }
  // Call to common internal function for SQLColumns and SQLColumnsW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLColumnsInternal(
      statementHandle, catalogName, catalogNameLen, schemaName, schemaNameLen,
      tableName, tableNameLen, columnName, columnNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLColumns");
}
////////////////////////////////////////
// Unicode version of SQLColumns.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLColumnsW(SQLHSTMT statementHandle, SQLWCHAR* catalogName,
                              SQLSMALLINT catalogNameLen, SQLWCHAR* schemaName,
                              SQLSMALLINT schemaNameLen, SQLWCHAR* tableName,
                              SQLSMALLINT tableNameLen, SQLWCHAR* columnName,
                              SQLSMALLINT columnNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLColumnsW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColumnsW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_catalog_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_catalog_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_table_name;
  SQLCHAR* sqlchar_table_name = nullptr;
  if (tableName) {
    utf8_table_name = BqConvertSQLWCHARToString(tableName, tableNameLen);
    if (!utf8_table_name) {
      return utf8_table_name.GetCalculatedReturnCode();
    }
    sqlchar_table_name = ToSqlChar(utf8_table_name->data());
    if (tableNameLen && tableNameLen != SQL_NTS)
      tableNameLen = utf8_table_name->length();
  }

  StatusRecordOr<std::string> utf8_col_name;
  SQLCHAR* sqlchar_column_name = nullptr;
  if (columnName) {
    utf8_col_name = BqConvertSQLWCHARToString(columnName, columnNameLen);
    if (!utf8_col_name) {
      return utf8_col_name.GetCalculatedReturnCode();
    }
    sqlchar_column_name = ToSqlChar(utf8_col_name->data());
    if (columnNameLen && columnNameLen != SQL_NTS)
      columnNameLen = utf8_col_name->length();
  }

  // Call to common internal function for SQLColumns and SQLColumnsW
  // in odbc_driver_metadata.h.
  // Handle Unicode conversion of output parameters.
  rc = google::cloud::odbc_bq_driver::SQLColumnsInternal(
      statementHandle, sqlchar_catalog_name, catalogNameLen,
      sqlchar_schema_name, schemaNameLen, sqlchar_table_name, tableNameLen,
      sqlchar_column_name, columnNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLColumnsW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the list of table, catalog, or schema names, and table types,
// stored in a specific data source.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqltables-function.
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLTablesA(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                             SQLSMALLINT catalogNameLen, SQLCHAR* schemaName,
                             SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
                             SQLSMALLINT tableNameLen, SQLCHAR* tableType,
                             SQLSMALLINT tableTypeLen) {
  return SQLTables(statementHandle, catalogName, catalogNameLen, schemaName,
                   schemaNameLen, tableName, tableNameLen, tableType,
                   tableTypeLen);
}

SQLRETURN SQL_API SQLTables(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                            SQLSMALLINT catalogNameLen, SQLCHAR* schemaName,
                            SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
                            SQLSMALLINT tableNameLen, SQLCHAR* tableType,
                            SQLSMALLINT tableTypeLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLTables");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLTables");
    return SQL_ERROR;
  }
  // Call to common internal function for SQLTables and SQLTablesW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLTablesInternal(
      statementHandle, catalogName, catalogNameLen, schemaName, schemaNameLen,
      tableName, tableNameLen, tableType, tableTypeLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLTables");
}
////////////////////////////////////////
// Unicode version of SQLTables.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLTablesW(SQLHSTMT statementHandle, SQLWCHAR* catalogName,
                             SQLSMALLINT catalogNameLen, SQLWCHAR* schemaName,
                             SQLSMALLINT schemaNameLen, SQLWCHAR* tableName,
                             SQLSMALLINT tableNameLen, SQLWCHAR* tableType,
                             SQLSMALLINT tableTypeLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLTablesW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLTablesW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_category_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_category_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_table_name;
  SQLCHAR* sqlchar_table_name = nullptr;
  if (tableName) {
    utf8_table_name = BqConvertSQLWCHARToString(tableName, tableNameLen);
    if (!utf8_table_name) {
      return utf8_table_name.GetCalculatedReturnCode();
    }
    sqlchar_table_name = ToSqlChar(utf8_table_name->data());
    if (tableNameLen && tableNameLen != SQL_NTS)
      tableNameLen = utf8_table_name->length();
  }

  StatusRecordOr<std::string> utf8_table_type;
  SQLCHAR* sqlchar_table_type = nullptr;
  if (tableType) {
    utf8_table_type = BqConvertSQLWCHARToString(tableType, tableTypeLen);
    if (!utf8_table_type) {
      return utf8_table_type.GetCalculatedReturnCode();
    }
    sqlchar_table_type = ToSqlChar(utf8_table_type->data());

    if (tableTypeLen && tableTypeLen != SQL_NTS)
      tableTypeLen = utf8_table_type->length();
  }

  // Call to common internal function for SQLTables and SQLTablesW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLTablesInternal(
      statementHandle, sqlchar_category_name, catalogNameLen,
      sqlchar_schema_name, schemaNameLen, sqlchar_table_name, tableNameLen,
      sqlchar_table_type, tableTypeLen);
  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLTablesW");
}

////////////////////////////////////////////////////////////////////////////////////////
// Returns the column names that make up the primary key for a table.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlprimarykeys-function.
////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLPrimaryKeysA(SQLHSTMT statementHandle,
                                  SQLCHAR* catalogName,
                                  SQLSMALLINT catalogNameLen,
                                  SQLCHAR* schemaName,
                                  SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
                                  SQLSMALLINT tableNameLen) {
  return SQLPrimaryKeys(statementHandle, catalogName, catalogNameLen,
                        schemaName, schemaNameLen, tableName, tableNameLen);
}

SQLRETURN SQL_API SQLPrimaryKeys(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                                 SQLSMALLINT catalogNameLen,
                                 SQLCHAR* schemaName, SQLSMALLINT schemaNameLen,
                                 SQLCHAR* tableName,
                                 SQLSMALLINT tableNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLPrimaryKeys");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLPrimaryKeys");
    return SQL_ERROR;
  }
  // Call to common internal function for SQLPrimaryKeys and SQLPrimaryKeysW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLPrimaryKeysInternal(
      statementHandle, catalogName, catalogNameLen, schemaName, schemaNameLen,
      tableName, tableNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLPrimaryKeys");
}
////////////////////////////////////////
// Unicode version of SQLPrimaryKeys.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLPrimaryKeysW(
    SQLHSTMT statementHandle, SQLWCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLWCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLWCHAR* tableName,
    SQLSMALLINT tableNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLPrimaryKeysW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_category_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_category_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_table_name;
  SQLCHAR* sqlchar_table_name = nullptr;
  if (tableName) {
    utf8_table_name = BqConvertSQLWCHARToString(tableName, tableNameLen);
    if (!utf8_table_name) {
      return utf8_table_name.GetCalculatedReturnCode();
    }
    sqlchar_table_name = ToSqlChar(utf8_table_name->data());
    if (tableNameLen && tableNameLen != SQL_NTS)
      tableNameLen = utf8_table_name->length();
  }

  // Call to common internal function for SQLPrimaryKeys and SQLPrimaryKeysW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLPrimaryKeysInternal(
      statementHandle, sqlchar_category_name, catalogNameLen,
      sqlchar_schema_name, schemaNameLen, sqlchar_table_name, tableNameLen);

  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLPrimaryKeysW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Returns the list of input and output parameters, as well as the columns that
// make up the result set for the specified procedures.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlprocedurecolumns-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLProcedureColumnsA(
    SQLHSTMT statementHandle, SQLCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLCHAR* procName,
    SQLSMALLINT procNameLen, SQLCHAR* columnName, SQLSMALLINT columnNameLen) {
  return SQLProcedureColumns(statementHandle, catalogName, catalogNameLen,
                             schemaName, schemaNameLen, procName, procNameLen,
                             columnName, columnNameLen);
}

SQLRETURN SQL_API SQLProcedureColumns(
    SQLHSTMT statementHandle, SQLCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLCHAR* procName,
    SQLSMALLINT procNameLen, SQLCHAR* columnName,
    SQLSMALLINT columnNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLProcedureColumns");

  // Call to Acquire mutex for statement handle in odbc_lock.h.
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLProcedureColumns");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLProcedureColumns and
  // SQLProcedureColumnsW in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLProcedureColumnsInternal(
      statementHandle, catalogName, catalogNameLen, schemaName, schemaNameLen,
      procName, procNameLen, columnName, columnNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLProcedureColumns");
}
////////////////////////////////////////
// Unicode version of SQLProcedureColumns.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLProcedureColumnsW(
    SQLHSTMT statementHandle, SQLWCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLWCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLWCHAR* procName,
    SQLSMALLINT procNameLen, SQLWCHAR* columnName,
    SQLSMALLINT columnNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLProcedureColumnsW");

  // Call to Acquire mutex for statement handle in odbc_lock.h.
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLProcedureColumnsW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_catalog_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_catalog_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_proc_name;
  SQLCHAR* sqlchar_proc_name = nullptr;
  if (procName) {
    utf8_proc_name = BqConvertSQLWCHARToString(procName, procNameLen);
    if (!utf8_proc_name) {
      return utf8_proc_name.GetCalculatedReturnCode();
    }
    sqlchar_proc_name = ToSqlChar(utf8_proc_name->data());
    if (procNameLen && procNameLen != SQL_NTS)
      procNameLen = utf8_proc_name->length();
  }

  StatusRecordOr<std::string> utf8_col_name;
  SQLCHAR* sqlchar_column_name = nullptr;
  if (columnName) {
    utf8_col_name = BqConvertSQLWCHARToString(columnName, columnNameLen);
    if (!utf8_col_name) {
      return utf8_col_name.GetCalculatedReturnCode();
    }
    sqlchar_column_name = ToSqlChar(utf8_col_name->data());
    if (columnNameLen && columnNameLen != SQL_NTS)
      columnNameLen = utf8_col_name->length();
  }

  // Call to common internal function for SQLProcedureColumns and
  // SQLProcedureColumnsW in odbc_driver_metadata.h.
  // Handle Unicode conversion of output parameters.
  rc = google::cloud::odbc_bq_driver::SQLProcedureColumnsInternal(
      statementHandle, sqlchar_catalog_name, catalogNameLen,
      sqlchar_schema_name, schemaNameLen, sqlchar_proc_name, procNameLen,
      sqlchar_column_name, columnNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLProcedureColumnsW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Returns the list of procedure names stored in a specific data source.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlprocedures-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLProceduresA(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                                 SQLSMALLINT catalogNameLen,
                                 SQLCHAR* schemaName, SQLSMALLINT schemaNameLen,
                                 SQLCHAR* procName, SQLSMALLINT procNameLen) {
  return SQLProcedures(statementHandle, catalogName, catalogNameLen, schemaName,
                       schemaNameLen, procName, procNameLen);
}

SQLRETURN SQL_API SQLProcedures(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                                SQLSMALLINT catalogNameLen, SQLCHAR* schemaName,
                                SQLSMALLINT schemaNameLen, SQLCHAR* procName,
                                SQLSMALLINT procNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLProcedures");

  // Acquire mutex lock
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLProcedures");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLProcedures and SQLProceduresW
  // in odbc_driver_metadata.h.
  rc = ::google::cloud::odbc_bq_driver::SQLProcedureInternal(
      statementHandle, catalogName, catalogNameLen, schemaName, schemaNameLen,
      procName, procNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLProcedures");
}
////////////////////////////////////////
// Unicode version of SQLProcedures.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLProceduresW(SQLHSTMT statementHandle,
                                 SQLWCHAR* catalogName,
                                 SQLSMALLINT catalogNameLen,
                                 SQLWCHAR* schemaName,
                                 SQLSMALLINT schemaNameLen, SQLWCHAR* procName,
                                 SQLSMALLINT procNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLProceduresW");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLProceduresW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.

  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_catalog_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_catalog_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_proc_name;
  SQLCHAR* sqlchar_proc_name = nullptr;
  if (procName) {
    utf8_proc_name = BqConvertSQLWCHARToString(procName, procNameLen);
    if (!utf8_proc_name) {
      return utf8_proc_name.GetCalculatedReturnCode();
    }
    sqlchar_proc_name = ToSqlChar(utf8_proc_name->data());
    if (procNameLen && procNameLen != SQL_NTS)
      procNameLen = utf8_proc_name->length();
  }

  // Call to common internal function for SQLProcedures and SQLProceduresW
  // in odbc_driver_metadata.h.
  // Handle Unicode conversion of output parameters.
  rc = google::cloud::odbc_bq_driver::SQLProcedureInternal(
      statementHandle, sqlchar_catalog_name, catalogNameLen,
      sqlchar_schema_name, schemaNameLen, sqlchar_proc_name, procNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLProceduresW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Retrieves the following information about columns within a specified table:
//   - The optimal set of columns that uniquely identifies a row in the table.
//   - Columns that are automatically updated when any value in the row is
//     updated by a transaction.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlspecialcolumns-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLSpecialColumnsA(
    SQLHSTMT statementHandle, SQLUSMALLINT identifierType, SQLCHAR* catalogName,
    SQLSMALLINT catalogNameLen, SQLCHAR* schemaName, SQLSMALLINT schemaNameLen,
    SQLCHAR* tableName, SQLSMALLINT tableNameLen, SQLUSMALLINT minRowIdScope,
    SQLUSMALLINT colNullable) {
  return SQLSpecialColumns(statementHandle, identifierType, catalogName,
                           catalogNameLen, schemaName, schemaNameLen, tableName,
                           tableNameLen, minRowIdScope, colNullable);
}

SQLRETURN SQL_API SQLSpecialColumns(
    SQLHSTMT statementHandle, SQLUSMALLINT identifierType, SQLCHAR* catalogName,
    SQLSMALLINT catalogNameLen, SQLCHAR* schemaName, SQLSMALLINT schemaNameLen,
    SQLCHAR* tableName, SQLSMALLINT tableNameLen, SQLUSMALLINT minRowIdScope,
    SQLUSMALLINT colNullable) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLSpecialColumns");
    return SQL_ERROR;
  }
  // Call to Trace function entry in odbc_trace.h if tracing is enabled.

  // Call to common internal function for SQLSpecialColumns and
  // SQLSpecialColumnsW in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLSpecialColumnsInternal(
      statementHandle, identifierType, catalogName, catalogNameLen, schemaName,
      schemaNameLen, tableName, tableNameLen, minRowIdScope, colNullable);

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLSpecialColumns");
}
////////////////////////////////////////
// Unicode version of SQLSpecialColumns.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLSpecialColumnsW(
    SQLHSTMT statementHandle, SQLUSMALLINT identifierType,
    SQLWCHAR* catalogName, SQLSMALLINT catalogNameLen, SQLWCHAR* schemaName,
    SQLSMALLINT schemaNameLen, SQLWCHAR* tableName, SQLSMALLINT tableNameLen,
    SQLUSMALLINT minRowIdScope, SQLUSMALLINT colNullable) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLSpecialColumnsW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLSpecialColumnsW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_category_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_category_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_table_name;
  SQLCHAR* sqlchar_table_name = nullptr;
  if (tableName) {
    utf8_table_name = BqConvertSQLWCHARToString(tableName, tableNameLen);
    if (!utf8_table_name) {
      return utf8_table_name.GetCalculatedReturnCode();
    }
    sqlchar_table_name = ToSqlChar(utf8_table_name->data());
    if (tableNameLen && tableNameLen != SQL_NTS)
      tableNameLen = utf8_table_name->length();
  }
  // Call to common internal function for SQLSpecialColumns and
  // SQLSpecialColumnsW in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLSpecialColumnsInternal(
      statementHandle, identifierType, sqlchar_category_name, catalogNameLen,
      sqlchar_schema_name, schemaNameLen, sqlchar_table_name, tableNameLen,
      minRowIdScope, colNullable);
  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLSpecialColumnsW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Retrieves a list of statistics about a single table and the indexes
// associated with the table. The driver returns the information as a result
// set.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlstatistics-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLStatisticsA(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                                 SQLSMALLINT catalogNameLen,
                                 SQLCHAR* schemaName, SQLSMALLINT schemaNameLen,
                                 SQLCHAR* tableName, SQLSMALLINT tableNameLen,
                                 SQLUSMALLINT indexType,
                                 SQLUSMALLINT reserved) {
  return SQLStatistics(statementHandle, catalogName, catalogNameLen, schemaName,
                       schemaNameLen, tableName, tableNameLen, indexType,
                       reserved);
}

SQLRETURN SQL_API SQLStatistics(SQLHSTMT statementHandle, SQLCHAR* catalogName,
                                SQLSMALLINT catalogNameLen, SQLCHAR* schemaName,
                                SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
                                SQLSMALLINT tableNameLen,
                                SQLUSMALLINT indexType,
                                SQLUSMALLINT reserved) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLStatistics");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLStatistics");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLStatistics and SQLStatisticsW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLStatisticsInternal(
      statementHandle, catalogName, catalogNameLen, schemaName, schemaNameLen,
      tableName, tableNameLen, indexType, reserved);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLStatistics");
}
////////////////////////////////////////
// Unicode version of SQLStatistics.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLStatisticsW(
    SQLHSTMT statementHandle, SQLWCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLWCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLWCHAR* tableName,
    SQLSMALLINT tableNameLen, SQLUSMALLINT indexType,
    SQLUSMALLINT reserved) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLStatisticsW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLStatisticsW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_category_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_category_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_table_name;
  SQLCHAR* sqlchar_table_name = nullptr;
  if (tableName) {
    utf8_table_name = BqConvertSQLWCHARToString(tableName, tableNameLen);
    if (!utf8_table_name) {
      return utf8_table_name.GetCalculatedReturnCode();
    }
    sqlchar_table_name = ToSqlChar(utf8_table_name->data());
    if (tableNameLen && tableNameLen != SQL_NTS)
      tableNameLen = utf8_table_name->length();
  }

  // Call to common internal function for SQLStatistics and SQLStatisticsW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLStatisticsInternal(
      statementHandle, sqlchar_category_name, catalogNameLen,
      sqlchar_schema_name, schemaNameLen, sqlchar_table_name, tableNameLen,
      indexType, reserved);
  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLStatisticsW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Returns a list of tables and the privileges associated with each table.
// The driver returns the information as a result set on the specified
// statement..
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqltableprivileges-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLTablePrivilegesA(
    SQLHSTMT statementHandle, SQLCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
    SQLSMALLINT tableNameLen) {
  return SQLTablePrivileges(statementHandle, catalogName, catalogNameLen,
                            schemaName, schemaNameLen, tableName, tableNameLen);
}

SQLRETURN SQL_API SQLTablePrivileges(
    SQLHSTMT statementHandle, SQLCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
    SQLSMALLINT tableNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLTablePrivileges");
    return SQL_ERROR;
  }
  // Call to Trace function entry in odbc_trace.h if tracing is enabled.

  // Call to common internal function for SQLTablePrivileges and
  // SQLTablePrivilegesW in odbc_driver_metadata.h.

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLTablePrivileges");
}
////////////////////////////////////////
// Unicode version of SQLTablePrivileges.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLTablePrivilegesW(
    SQLHSTMT statementHandle, SQLWCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLWCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLWCHAR* tableName,
    SQLSMALLINT tableNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLTablePrivilegesW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLTablePrivilegesW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_category_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_category_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_table_name;
  SQLCHAR* sqlchar_table_name = nullptr;
  if (tableName) {
    utf8_table_name = BqConvertSQLWCHARToString(tableName, tableNameLen);
    if (!utf8_table_name) {
      return utf8_table_name.GetCalculatedReturnCode();
    }
    sqlchar_table_name = ToSqlChar(utf8_table_name->data());
    if (tableNameLen && tableNameLen != SQL_NTS)
      tableNameLen = utf8_table_name->length();
  }

  // Call to common internal function for SQLTablePrivileges and
  // SQLTablePrivilegesW in odbc_driver_metadata.h.
  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLTablePrivilegesW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Returns
//   -- A list of foreign keys in the specified table (columns in the specified
//   table that
//      refer to primary keys in other tables).
//   -- A list of foreign keys in other tables that refer to the primary key in
//   the
//      specified table.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlforeignkeys-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API
SQLForeignKeysA(SQLHSTMT statementHandle, SQLCHAR* pkCatalogName,
                SQLSMALLINT pkCatalogNameLen, SQLCHAR* pkSchemaName,
                SQLSMALLINT pkSchemaNameLen, SQLCHAR* pkTableName,
                SQLSMALLINT pkTableNameLen, SQLCHAR* fkCatalogName,
                SQLSMALLINT fkCatalogNameLen, SQLCHAR* fkSchemaName,
                SQLSMALLINT fkSchemaNameLen, SQLCHAR* fkTableName,
                SQLSMALLINT fkTableNameLen) {
  return SQLForeignKeys(statementHandle, pkCatalogName, pkCatalogNameLen,
                        pkSchemaName, pkSchemaNameLen, pkTableName,
                        pkTableNameLen, fkCatalogName, fkCatalogNameLen,
                        fkSchemaName, fkSchemaNameLen, fkTableName,
                        fkTableNameLen);
}

SQLRETURN SQL_API
SQLForeignKeys(SQLHSTMT statementHandle, SQLCHAR* pkCatalogName,
               SQLSMALLINT pkCatalogNameLen, SQLCHAR* pkSchemaName,
               SQLSMALLINT pkSchemaNameLen, SQLCHAR* pkTableName,
               SQLSMALLINT pkTableNameLen, SQLCHAR* fkCatalogName,
               SQLSMALLINT fkCatalogNameLen, SQLCHAR* fkSchemaName,
               SQLSMALLINT fkSchemaNameLen, SQLCHAR* fkTableName,
               SQLSMALLINT fkTableNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLForeignKeys");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLForeignKeys");
    return SQL_ERROR;
  }

  // Call to common internal function for SQLForeignKeys and SQLForeignKeysW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLForeignKeysInternal(
      statementHandle, pkCatalogName, pkCatalogNameLen, pkSchemaName,
      pkSchemaNameLen, pkTableName, pkTableNameLen, fkCatalogName,
      fkCatalogNameLen, fkSchemaName, fkSchemaNameLen, fkTableName,
      fkTableNameLen);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLForeignKeys");
}
////////////////////////////////////////
// Unicode version of SQLForeignKeys.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API
SQLForeignKeysW(SQLHSTMT statementHandle, SQLWCHAR* pkCatalogName,
                SQLSMALLINT pkCatalogNameLen, SQLWCHAR* pkSchemaName,
                SQLSMALLINT pkSchemaNameLen, SQLWCHAR* pkTableName,
                SQLSMALLINT pkTableNameLen, SQLWCHAR* fkCatalogName,
                SQLSMALLINT fkCatalogNameLen, SQLWCHAR* fkSchemaName,
                SQLSMALLINT fkSchemaNameLen, SQLWCHAR* fkTableName,
                SQLSMALLINT fkTableNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLForeignKeysW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLForeignKeysW");
    return SQL_ERROR;
  }

  // Handle Unicode conversion of input parameters.
  StatusRecordOr<std::string> utf8_pk_catalog_name;
  SQLCHAR* sqlchar_pk_category_name = nullptr;
  if (pkCatalogName) {
    utf8_pk_catalog_name =
        BqConvertSQLWCHARToString(pkCatalogName, pkCatalogNameLen);
    if (!utf8_pk_catalog_name) {
      return utf8_pk_catalog_name.GetCalculatedReturnCode();
    }

    sqlchar_pk_category_name = ToSqlChar(utf8_pk_catalog_name->data());
    if (pkCatalogNameLen && pkCatalogNameLen != SQL_NTS)
      pkCatalogNameLen = utf8_pk_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_pk_schema_name;
  SQLCHAR* sqlchar_pk_schema_name = nullptr;
  if (pkSchemaName) {
    utf8_pk_schema_name =
        BqConvertSQLWCHARToString(pkSchemaName, pkSchemaNameLen);
    if (!utf8_pk_schema_name) {
      return utf8_pk_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_pk_schema_name = ToSqlChar(utf8_pk_schema_name->data());
    if (pkSchemaNameLen && pkSchemaNameLen != SQL_NTS)
      pkSchemaNameLen = utf8_pk_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_pk_table_name;
  SQLCHAR* sqlchar_pk_table_name = nullptr;
  if (pkTableName) {
    utf8_pk_table_name = BqConvertSQLWCHARToString(pkTableName, pkTableNameLen);
    if (!utf8_pk_table_name) {
      return utf8_pk_table_name.GetCalculatedReturnCode();
    }
    sqlchar_pk_table_name = ToSqlChar(utf8_pk_table_name->data());
    if (pkTableNameLen && pkTableNameLen != SQL_NTS)
      pkTableNameLen = utf8_pk_table_name->length();
  }

  StatusRecordOr<std::string> utf8_fk_catalog_name;
  SQLCHAR* sqlchar_fk_category_name = nullptr;
  if (fkCatalogName) {
    utf8_fk_catalog_name =
        BqConvertSQLWCHARToString(fkCatalogName, fkCatalogNameLen);
    if (!utf8_fk_catalog_name) {
      return utf8_fk_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_fk_category_name = ToSqlChar(utf8_fk_catalog_name->data());
    if (fkCatalogNameLen && fkCatalogNameLen != SQL_NTS)
      fkCatalogNameLen = utf8_fk_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_fk_schema_name;
  SQLCHAR* sqlchar_fk_schema_name = nullptr;
  if (fkSchemaName) {
    utf8_fk_schema_name =
        BqConvertSQLWCHARToString(fkSchemaName, fkSchemaNameLen);
    if (!utf8_fk_schema_name) {
      return utf8_fk_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_fk_schema_name = ToSqlChar(utf8_fk_schema_name->data());
    if (fkSchemaNameLen && fkSchemaNameLen != SQL_NTS)
      fkSchemaNameLen = utf8_fk_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_fk_table_name;
  SQLCHAR* sqlchar_fk_table_name = nullptr;
  if (fkTableName) {
    utf8_fk_table_name = BqConvertSQLWCHARToString(fkTableName, fkTableNameLen);
    if (!utf8_fk_table_name) {
      return utf8_fk_table_name.GetCalculatedReturnCode();
    }
    sqlchar_fk_table_name = ToSqlChar(utf8_fk_table_name->data());
    if (fkTableNameLen && fkTableNameLen != SQL_NTS)
      fkTableNameLen = utf8_fk_table_name->length();
  }

  // Call to common internal function for SQLForeignKeys and SQLForeignKeysW
  // in odbc_driver_metadata.h.
  rc = google::cloud::odbc_bq_driver::SQLForeignKeysInternal(
      statementHandle, sqlchar_pk_category_name, pkCatalogNameLen,
      sqlchar_pk_schema_name, pkSchemaNameLen, sqlchar_pk_table_name,
      pkTableNameLen, sqlchar_fk_category_name, fkCatalogNameLen,
      sqlchar_fk_schema_name, fkSchemaNameLen, sqlchar_fk_table_name,
      fkTableNameLen);

  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLForeignKeysW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Returns a list of columns and associated privileges for the specified table.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcolumnprivileges-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLColumnPrivilegesA(
    SQLHSTMT statementHandle, SQLCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
    SQLSMALLINT tableNameLen, SQLCHAR* columnName, SQLSMALLINT columnNameLen) {
  return SQLColumnPrivileges(statementHandle, catalogName, catalogNameLen,
                             schemaName, schemaNameLen, tableName, tableNameLen,
                             columnName, columnNameLen);
}

SQLRETURN SQL_API SQLColumnPrivileges(
    SQLHSTMT statementHandle, SQLCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLCHAR* tableName,
    SQLSMALLINT tableNameLen, SQLCHAR* columnName,
    SQLSMALLINT columnNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColumnPrivileges");
    return SQL_ERROR;
  }

  // Call to Trace function entry in odbc_trace.h if tracing is enabled.

  // Call to common internal function for SQLColumnPrivileges and
  // SQLColumnPrivilegesW in odbc_driver_metadata.h.

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLColumnPrivileges");
}
////////////////////////////////////////
// Unicode version of SQLColumnPrivileges.
////////////////////////////////////////
// TODO(b/361047481): Add Integration Testcase for Unicode Support.
SQLRETURN SQL_API SQLColumnPrivilegesW(
    SQLHSTMT statementHandle, SQLWCHAR* catalogName, SQLSMALLINT catalogNameLen,
    SQLWCHAR* schemaName, SQLSMALLINT schemaNameLen, SQLWCHAR* tableName,
    SQLSMALLINT tableNameLen, SQLWCHAR* columnName,
    SQLSMALLINT columnNameLen) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLColumnPrivilegesW");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLColumnPrivilegesW");
    return SQL_ERROR;
  }
  // Handle Unicode conversion of input parameters.

  StatusRecordOr<std::string> utf8_catalog_name;
  SQLCHAR* sqlchar_category_name = nullptr;
  if (catalogName) {
    utf8_catalog_name = BqConvertSQLWCHARToString(catalogName, catalogNameLen);
    if (!utf8_catalog_name) {
      return utf8_catalog_name.GetCalculatedReturnCode();
    }
    sqlchar_category_name = ToSqlChar(utf8_catalog_name->data());
    if (catalogNameLen && catalogNameLen != SQL_NTS)
      catalogNameLen = utf8_catalog_name->length();
  }

  StatusRecordOr<std::string> utf8_schema_name;
  SQLCHAR* sqlchar_schema_name = nullptr;
  if (schemaName) {
    utf8_schema_name = BqConvertSQLWCHARToString(schemaName, schemaNameLen);
    if (!utf8_schema_name) {
      return utf8_schema_name.GetCalculatedReturnCode();
    }
    sqlchar_schema_name = ToSqlChar(utf8_schema_name->data());
    if (schemaNameLen && schemaNameLen != SQL_NTS)
      schemaNameLen = utf8_schema_name->length();
  }

  StatusRecordOr<std::string> utf8_table_name;
  SQLCHAR* sqlchar_table_name = nullptr;
  if (tableName) {
    utf8_table_name = BqConvertSQLWCHARToString(tableName, tableNameLen);
    if (!utf8_table_name) {
      return utf8_table_name.GetCalculatedReturnCode();
    }
    sqlchar_table_name = ToSqlChar(utf8_table_name->data());
    if (tableNameLen && tableNameLen != SQL_NTS)
      tableNameLen = utf8_table_name->length();
  }

  StatusRecordOr<std::string> utf8_col_name;
  SQLCHAR* sqlchar_column_name = nullptr;
  if (columnName) {
    utf8_col_name = BqConvertSQLWCHARToString(columnName, columnNameLen);
    if (!utf8_col_name) {
      return utf8_col_name.GetCalculatedReturnCode();
    }
    sqlchar_column_name = ToSqlChar(utf8_col_name->data());
    if (columnNameLen && columnNameLen != SQL_NTS)
      columnNameLen = utf8_col_name->length();
  }

  // Call to common internal function for SQLColumnPrivileges and
  // SQLColumnPrivilegesW in odbc_driver_metadata.h.
  // Handle Unicode conversion of output parameters.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLColumnPrivilegesW");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Stops processing associated with a specific statement, closes any open
// cursors associated with the statement, discards pending results, or,
// optionally, frees all resources associated with the statement handle.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlfreestmt-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLFreeStmt(SQLHSTMT statementHandle,
                              SQLUSMALLINT option) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLFreeStmt");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLFreeStmt");
    return SQL_ERROR;
  }

  // Call to internal function for SQLFreeStmt in odbc_statement.h.
  rc = google::cloud::odbc_bq_driver::SQLFreeStmtInternal(statementHandle,
                                                          option);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLFreeStmt");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Requests a commit or rollback operation for all active operations on all
// statements associated with a connection.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlendtran-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLEndTran(SQLSMALLINT handleType, SQLHANDLE handle,
                             SQLSMALLINT completionType) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLEndTran");

  HandleLock lock(handle, handleType);
  if (!lock.isLocked()) {
    HandleLockError(handleType, handle, "SQLEndTran");
    return SQL_ERROR;
  }

  // Call to internal function for SQLEndTran in odbc_statement.h.
  rc = google::cloud::odbc_bq_driver::SQLEndTranInternal(handleType, handle,
                                                         completionType);

  return rc;
} catch (...) {
  return ReportApiException(handleType, handle, "SQLEndTran");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Cancels the processing on a statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcancel-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLCancel(SQLHSTMT statementHandle) try {
  SQLRETURN status = SQL_SUCCESS;
  InitializeTracing("SQLCancel");

  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLCancel");
    return SQL_ERROR;
  }

  // Call to internal function for SQLCancel in odbc_sql_results.h.
  status = google::cloud::odbc_bq_driver::SQLCancelInternal(statementHandle);

  return status;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLCancel");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Closes a cursor that has been opened on a statement and discards pending
// results.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlclosecursor-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLCloseCursor(SQLHSTMT statementHandle) try {
  SQLRETURN rc = SQL_SUCCESS;
  InitializeTracing("SQLCloseCursor");
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLCloseCursor");
    return SQL_ERROR;
  }

  // Call to internal function for SQLCloseCursor in odbc_sql_results.h.
  rc = google::cloud::odbc_bq_driver::SQLCloseCursorInternal(statementHandle);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLCloseCursor");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Closes the connection associated with a specific connection handle.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqldisconnect-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLDisconnect(SQLHDBC connectionHandle) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLDisconnect");

  HandleLock lock(connectionHandle, SQL_HANDLE_DBC);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_DBC, connectionHandle, "SQLDisconnect");
    return SQL_ERROR;
  }

  // Call to internal function for SQLCancel in odbc_connection.h.
  rc = google::cloud::odbc_bq_driver::SQLDisconnectInternal(connectionHandle);

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_DBC, connectionHandle, "SQLDisconnect");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Frees resources associated with a specific environment, connection,
// statement, or descriptor handle.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlfreehandle-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLFreeHandle(SQLSMALLINT handleType, SQLHANDLE handle) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;
  InitializeTracing("SQLFreeHandle");

  // Send lock request on the parent as the handle will be deleted
  HandleLock lock(handle, handleType, true);
  if (!lock.isLocked()) {
    HandleLockError(handleType, handle, "SQLFreeHandle");
    return SQL_ERROR;
  }
  // Call to internal function for SQLFreeHandle in odbc_commons.h
  rc = google::cloud::odbc_bq_driver::SQLFreeHandleInternal(handleType, handle);

  return rc;
} catch (...) {
  return ReportApiException(handleType, handle, "SQLFreeHandle",
                            /*attach_diagnostic=*/false);
}

////////////////////////////////////////////////////////////////////////////////////////////
//
// ODBC APIs supported in future driver releases.
//
////////////////////////////////////////////////////////////////////////////////////////////

#if !defined(_WIN32) || defined(_WIN64)

////////////////////////////////////////////////////////////////////////////////////////////
// Cancels the processing on a connection or statement.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcancelhandle-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQLCancelHandle(SQLSMALLINT handleType, SQLHANDLE handle) try {
  SQLRETURN rc = SQL_SUCCESS;
  SQLRETURN status;

  HandleLock lock(handle, handleType);
  if (!lock.isLocked()) {
    HandleLockError(handleType, handle, "SQLCancelHandle");
    return SQL_ERROR;
  }
  // passed in. Call to Trace function entry in odbc_trace.h if tracing is
  // enabled.

  // Call to internal function for SQLCancelHandle in odbc_environment.h

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  // passed in.

  return rc;
} catch (...) {
  return ReportApiException(handleType, handle, "SQLCancelHandle");
}

////////////////////////////////////////////////////////////////////////////////////////////
// Sets the cursor position in a rowset and allows an application to refresh
// data in the rowset or to update or delete data in the result set.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlsetpos-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQLSetPos(SQLHSTMT statementHandle, SQLSETPOSIROW rowNumber,
                    SQLUSMALLINT operation, SQLUSMALLINT lockType) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLSetPos");
    return SQL_ERROR;
  }
  // Call to Trace function entry in odbc_trace.h if tracing is enabled.

  // Call to internal function for SQLSetPos in odbc_sql_results.h.

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle, "SQLSetPos");
}
#endif  //_WIN32

////////////////////////////////////////////////////////////////////////////////////////////
// Performs bulk insertions and bulk bookmark operations, including update,
// delete, and fetch by bookmark.
//
// For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlbulkoperations-function.
////////////////////////////////////////////////////////////////////////////////////////////
SQLRETURN SQL_API SQLBulkOperations(SQLHSTMT statementHandle,
                                    SQLSMALLINT operation) try {
  SQLRETURN rc = SQL_SUCCESS;
  HandleLock lock(statementHandle, SQL_HANDLE_STMT);
  if (!lock.isLocked()) {
    HandleLockError(SQL_HANDLE_STMT, statementHandle, "SQLBulkOperations");
    return SQL_ERROR;
  }

  // Call to Trace function entry in odbc_trace.h if tracing is enabled.

  // Call to internal function for SQLBulkOperations in odbc_sql_requests.h.

  // Call to Trace function exit in odbc_trace.h if tracing is enabled.

  return rc;
} catch (...) {
  return ReportApiException(SQL_HANDLE_STMT, statementHandle,
                            "SQLBulkOperations");
}

#ifdef _WIN32
////////////////////////////////////////////////////////////////////////////////////////////
//  adds, modifies, or deletes data sources from the system information.
// It may prompt the user for connection information. It can be in the driver
// DLL or a separate setup DLL. For more details see:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/configdsn-function?view=sql-server-ver16
////////////////////////////////////////////////////////////////////////////////////////////
BOOL SQL_API ConfigDSN(HWND hwndParent, WORD fRequest, LPCSTR lpszDriver,
                       LPCSTR lpszAttributes) try {
  bool rc = TRUE;
  InitializeTracing("ConfigDSN");

  // Call to common internal function for ConfigDSN
  // in odbc_windows.h.
  rc = google::cloud::odbc_bq_driver::ConfigDSNInternal(
      hwndParent, fRequest, lpszDriver, lpszAttributes);

  return rc;
} catch (...) {
  ReportApiException(0, SQL_NULL_HANDLE, "ConfigDSN",
                     /*attach_diagnostic=*/false);
  return FALSE;
}
#endif  // _WIN32
// NOLINTEND
