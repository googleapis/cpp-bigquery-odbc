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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_ODBC_DRIVER_METADATA_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_ODBC_DRIVER_METADATA_H

///////////////////////////////////////////////////////////
// Defines the following internal APIs related to
// features or metadata supported by driver or datasource:
//
// SQLGetInfoInternal
// SQLGetFunctionsInternal
// SQLGetTypeInfoInternal
// SQLColumnsInternal
// SQLTablesInternal
// SQLPrimaryKeysInternal
// SQLForeignKeysInternal
// SQLProcedureColumnsInternal
// SQLProcedureInternal
// SQLSpecialColumnsInternal
// SQLStatisticsInternal
// SQLTablePrivilegesInternal
// SQLColumnPrivilegesInternal
///////////////////////////////////////////////////////////

#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/internal/odbc_includes.h"
#include <string>

namespace google::cloud::odbc_bq_driver {

// Implements the semantics for SQLGetFunctions
// as per the ODBC 3.8 spec. For details on
// semantics please refer to:
//
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetfunctions-function
SQLRETURN SQLGetFunctionsInternal(SQLHDBC connection_handle,
                                  SQLUSMALLINT function_id,
                                  SQLUSMALLINT* supported_fn);

// Implements the semantics for SQLGetInfo ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// Design Doc: http://goto.google.com/sql-get-info-design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgetinfo-function
SQLRETURN SQLGetInfoInternal(SQLHDBC connection_handle, SQLUSMALLINT info_type,
                             SQLPOINTER info_value_ptr,
                             SQLSMALLINT in_buffer_len,
                             SQLSMALLINT* str_len_ptr);

SQLRETURN SQLGetInfoStringInternal(SQLHDBC connection_handle,
                                   SQLUSMALLINT info_type,
                                   SQLSMALLINT in_buffer_len,
                                   std::string* out_value);

// Implements the semantics for SQLGetTypeInfo ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// Design Doc: http://goto.google.com/bq-odbc-sql-get-type-info-design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlgettypeinfo-function?view=sql-server-ver16
SQLRETURN SQLGetTypeInfoInternal(SQLHSTMT stmt_handle, SQLSMALLINT data_type);

// Implements the semantics for SQLPrimaryKeys ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// Design Doc: http://goto.google.com/odbc-sql-primarykeys-design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlprimarykeys-function?view=sql-server-ver16
SQLRETURN SQLPrimaryKeysInternal(SQLHSTMT stmt_handle,
                                 SQLCHAR const* catalog_name,
                                 SQLSMALLINT catalog_name_len,
                                 SQLCHAR const* schema_name,
                                 SQLSMALLINT schema_name_len,
                                 SQLCHAR const* table_name,
                                 SQLSMALLINT table_name_len);

// Implements the semantics for SQLForeignKeys ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// Design Doc: http://goto.google.com/odbc-sql-foreignkeys-design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlforeignkeys-function?view=sql-server-ver16
SQLRETURN SQLForeignKeysInternal(
    SQLHSTMT stmt_handle, SQLCHAR const* pk_catalog_name,
    SQLSMALLINT pk_catalog_name_len, SQLCHAR const* pk_schema_name,
    SQLSMALLINT pk_schema_name_len, SQLCHAR const* pk_table_name,
    SQLSMALLINT pk_table_name_len, SQLCHAR const* fk_catalog_name,
    SQLSMALLINT fk_catalog_name_len, SQLCHAR const* fk_schema_name,
    SQLSMALLINT fk_schema_name_len, SQLCHAR const* fk_table_name,
    SQLSMALLINT fk_table_name_len);

// Implements the semantics for SQLTables ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// Design Doc: http://goto.google.com/odbc-sql-tables-design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqltables-function?view=sql-server-ver16
SQLRETURN SQLTablesInternal(SQLHSTMT stmt_handle, SQLCHAR* catalog_name,
                            SQLSMALLINT catalog_name_len, SQLCHAR* schema_name,
                            SQLSMALLINT schema_name_len, SQLCHAR* table_name,
                            SQLSMALLINT table_name_len, SQLCHAR* table_type,
                            SQLSMALLINT table_type_len);

// Implements the semantics for SQLColumns ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// Design Doc: http://goto.google.com/odbc_sql_columns_design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlcolumns-function?view=sql-server-ver16
SQLRETURN SQLColumnsInternal(SQLHSTMT stmt_handle, SQLCHAR* catalog_name,
                             SQLSMALLINT catalog_name_len, SQLCHAR* schema_name,
                             SQLSMALLINT schema_name_len, SQLCHAR* table_name,
                             SQLSMALLINT table_name_len, SQLCHAR* column_name,
                             SQLSMALLINT column_name_len);

// Implements the semantics for SQLSpecialColumns ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// Design Doc: http://go/bq-odbc-sql-special-columns-design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlspecialcolumns-function?view=sql-server-ver17
SQLRETURN SQLSpecialColumnsInternal(
    SQLHSTMT stmt_handle, SQLUSMALLINT identifier_type,
    SQLCHAR const* catalog_name, SQLSMALLINT catalog_name_len,
    SQLCHAR const* schema_name, SQLSMALLINT schema_name_len,
    SQLCHAR const* table_name, SQLSMALLINT table_name_len,
    SQLUSMALLINT min_row_id_scope, SQLUSMALLINT col_nullable);

SQLRETURN SQLProcedureInternal(SQLHSTMT stmt_handle, SQLCHAR* catalog_name,
                               SQLSMALLINT catalog_name_len,
                               SQLCHAR* schema_name,
                               SQLSMALLINT schema_name_len, SQLCHAR* proc_name,
                               SQLSMALLINT proc_name_len);

// Implements the semantics for SQLProcedureColumns ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics, please refer to
// the following:
//
// Design Doc: http://goto.google.com/odbc_sql_procedure_columns_design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlprocedurecolumns-function
SQLRETURN SQLProcedureColumnsInternal(
    SQLHSTMT stmt_handle, SQLCHAR* catalog_name, SQLSMALLINT catalog_name_len,
    SQLCHAR* schema_name, SQLSMALLINT schema_name_len, SQLCHAR* proc_name,
    SQLSMALLINT proc_name_len, SQLCHAR* column_name,
    SQLSMALLINT column_name_len);

// Implements the semantics for SQLStatistics ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// For details on the implementation semantics please refer to
// the following:
//
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqlstatistics-function
SQLRETURN SQLStatisticsInternal(
    SQLHSTMT stmt_handle, SQLCHAR const* catalog_name,
    SQLSMALLINT catalog_name_len, SQLCHAR const* schema_name,
    SQLSMALLINT schema_name_len, SQLCHAR const* table_name,
    SQLSMALLINT table_name_len, SQLUSMALLINT unique, SQLUSMALLINT reserved);

// Implements the semantics for SQLTablePrivileges ODBC API
// as per the ODBC 3.8 spec and the design doc.
//
// Design Doc: http://go/bq-odbc-sql-table-privileges-design
// ODBC Spec:
// https://learn.microsoft.com/en-us/sql/odbc/reference/syntax/sqltableprivileges-function
SQLRETURN SQLTablePrivilegesInternal(SQLHSTMT stmt_handle,
                                     SQLCHAR const* catalog_name,
                                     SQLSMALLINT catalog_name_len,
                                     SQLCHAR const* schema_name,
                                     SQLSMALLINT schema_name_len,
                                     SQLCHAR const* table_name,
                                     SQLSMALLINT table_name_len);

SQLRETURN SQLTablePrivilegesWInternal(SQLHSTMT stmt_handle,
                                      SQLWCHAR const* catalog_name,
                                      SQLSMALLINT catalog_name_len,
                                      SQLWCHAR const* schema_name,
                                      SQLSMALLINT schema_name_len,
                                      SQLWCHAR const* table_name,
                                      SQLSMALLINT table_name_len);

}  // namespace google::cloud::odbc_bq_driver

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_ODBC_DRIVER_METADATA_H
