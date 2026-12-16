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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_ODBC_DIAGNOSTICS_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_ODBC_DIAGNOSTICS_H

///////////////////////////////////////////////////////////
// Defines the following internal APIs related to
// ODBC diagnostics:
//
// SQLGetDiagFieldInternal
// SQLGetDiagFieldStringInternal
// SQLGetDiagRecInternal
// SQLGetDiagRecStringInternal
// ReportApiException
///////////////////////////////////////////////////////////

#include "google/cloud/odbc/internal/odbc_includes.h"
#include <string>

namespace google::cloud::odbc_bq_driver {

SQLRETURN SQLGetDiagFieldInternal(SQLSMALLINT handle_type, SQLHANDLE handle,
                                  SQLSMALLINT rec_number,
                                  SQLSMALLINT diag_identifier,
                                  SQLPOINTER diag_info,
                                  SQLSMALLINT diag_info_buffer_len,
                                  SQLSMALLINT* diag_info_string_len);

SQLRETURN SQLGetDiagFieldStringInternal(SQLSMALLINT handle_type,
                                        SQLHANDLE handle,
                                        SQLSMALLINT rec_number,
                                        SQLSMALLINT diag_identifier,
                                        SQLSMALLINT diag_info_buffer_len,
                                        std::string* out_value);

SQLRETURN SQLGetDiagRecInternal(SQLSMALLINT handle_type, SQLHANDLE handle,
                                SQLSMALLINT rec_number, SQLCHAR* sql_state,
                                SQLINTEGER* native_error, SQLCHAR* message_text,
                                SQLSMALLINT message_text_buffer_len,
                                SQLSMALLINT* message_text_len);

SQLRETURN SQLGetDiagRecStringInternal(SQLSMALLINT handle_type, SQLHANDLE handle,
                                      SQLSMALLINT rec_number,
                                      SQLSMALLINT message_text_buffer_len,
                                      std::string* out_sql_state,
                                      SQLINTEGER* native_error,
                                      std::string* out_message_text);

// Logs the currently active C++ exception and returns SQL_ERROR. When
// attach_diagnostic is true and handle is a valid handle matching handle_type,
// records a diagnostic with SQLSTATE HY001 (for std::bad_alloc) or HY000 (for
// all other exceptions) on that handle under its HandleLock. Never throws.
SQLRETURN ReportApiException(SQLSMALLINT handle_type, SQLHANDLE handle,
                             char const* api_name,
                             bool attach_diagnostic = true) noexcept;

}  // namespace google::cloud::odbc_bq_driver

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_ODBC_DIAGNOSTICS_H
