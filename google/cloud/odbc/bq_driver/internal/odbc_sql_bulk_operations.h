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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_SQL_BULK_OPERATIONS_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_SQL_BULK_OPERATIONS_H

#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/internal/odbc_includes.h"
#include <string>

namespace google::cloud::odbc_bq_driver_internal {

// Parses table reference (catalog, schema, table) from a query string.
// Supports [catalog.]schema.table or `catalog.schema.table` formats.
void ParseTableReferenceFromQuery(std::string const& query,
                                  std::string& catalog_name,
                                  std::string& schema_name,
                                  std::string& table_name);

// Implements SQL_ADD for SQLBulkOperations: reads bound buffers from the ARD,
// generates BigQuery parameterized INSERT statements, executes them against
// the target table derived from the IRD, and updates row status and rows
// processed arrays in the IRD.
SQLRETURN SQLAddInternal(StatementHandle& stmt_handle);

}  // namespace google::cloud::odbc_bq_driver_internal

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_SQL_BULK_OPERATIONS_H
