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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_SQL_PRIVILEGES_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_SQL_PRIVILEGES_H

#include "google/cloud/odbc/bq_driver/internal/odbc_internal_commons.h"
#include "google/cloud/odbc/internal/diagnostic_records.h"
#include "google/cloud/odbc/internal/odbc_includes.h"
#include <map>
#include <string>

namespace google::cloud::odbc_bq_driver_internal {

inline constexpr char const* kGrantorColName = "GRANTOR";
inline constexpr char const* kGranteeColName = "GRANTEE";
inline constexpr char const* kPrivilegeColName = "PRIVILEGE";
inline constexpr char const* kIsGrantableColName = "IS_GRANTABLE";

inline constexpr ColumnSchema kGrantorSchema{0, BQDataType::kString};
inline constexpr ColumnSchema kGranteeSchema{0, BQDataType::kString};
inline constexpr ColumnSchema kPrivilegeSchema{0, BQDataType::kString};
inline constexpr ColumnSchema kIsGrantableSchema{0, BQDataType::kString};

inline std::map<std::string, ColumnSchema> const kTablePrivilegesMap{
    {kTableCatColName, WithIndex(0, kTableCatSchema)},
    {kTableSchemaColName, WithIndex(1, kTableSchemaSchema)},
    {kTableNameColName, WithIndex(2, kTableNameSchema)},
    {kGrantorColName, WithIndex(3, kGrantorSchema)},
    {kGranteeColName, WithIndex(4, kGranteeSchema)},
    {kPrivilegeColName, WithIndex(5, kPrivilegeSchema)},
    {kIsGrantableColName, WithIndex(6, kIsGrantableSchema)}};

ResultSet CreateEmptyTablePrivilegesResultSet();

odbc_internal::StatusRecord ValidateTablePrivilegesCharLengths(
    SQLCHAR const* catalog_name, SQLSMALLINT catalog_name_len,
    SQLCHAR const* schema_name, SQLSMALLINT schema_name_len,
    SQLCHAR const* table_name, SQLSMALLINT table_name_len);

odbc_internal::StatusRecord ValidateTablePrivilegesWideParameters(
    SQLWCHAR const* catalog_name, SQLSMALLINT catalog_name_len,
    SQLWCHAR const* schema_name, SQLSMALLINT schema_name_len,
    SQLWCHAR const* table_name, SQLSMALLINT table_name_len,
    SQLULEN metadata_id);

}  // namespace google::cloud::odbc_bq_driver_internal

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_SQL_PRIVILEGES_H
