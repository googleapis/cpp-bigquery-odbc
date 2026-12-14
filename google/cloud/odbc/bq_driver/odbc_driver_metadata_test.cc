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
#include "google/cloud/odbc/bq_driver/internal/odbc_conn_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_desc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_env_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_fns.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_info.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include "google/cloud/odbc/testing/bq_driver_utils/status_utils.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include <gtest/gtest.h>
#include <array>
#include <cstddef>
#include <vector>

namespace google::cloud::odbc_bq_driver {

using ::google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using ::google::cloud::odbc_bq_driver_internal::EnvironmentHandle;
using ::google::cloud::odbc_bq_driver_internal::kSqlApiAllFuncsSize;
using ::google::cloud::odbc_bq_driver_internal::Section;
using ::google::cloud::odbc_bq_driver_internal::StatementHandle;
using ::google::cloud::odbc_bq_driver_internal::StmtStates;
using ::google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using ::google::cloud::odbc_testing_bq_driver_utils::CreateConnectionHandle;
using ::google::cloud::odbc_testing_bq_driver_utils::GetLastStatusRecord;

std::string const kDsnDescription = "test-dsn";
std::string const kDsnCatalog = "bigquery-test";
std::string const kDsnDriver = "test-driver";
std::string const kDsnName = "SampleDSN";
std::string const kDriverVersion = "03.80";

std::string const kCatalog = "test-catalog";
std::string const kDataset = "test-schema";
std::string const kColumn = "test-column";
std::string const kPKTable = "pk-test-table";
std::string const kFKTable = "fk-test-table";

SQLCHAR* const kSqlCatalog = ToSqlChar(kCatalog.c_str());
SQLCHAR* const kSqlDataset = ToSqlChar(kDataset.c_str());
SQLCHAR* const kSqlColumn = ToSqlChar(kColumn.c_str());
SQLCHAR* const kSqlPKTable = ToSqlChar(kPKTable.c_str());
SQLCHAR* const kSqlFKTable = ToSqlChar(kFKTable.c_str());

SQLCHAR const kSqlEmpty[256] = "";

SQLSMALLINT const kSqlCatalogLen = kCatalog.length();
SQLSMALLINT const kSqlDatasetLen = kDataset.length();
SQLSMALLINT const kSqlColumnLen = kColumn.length();
SQLSMALLINT const kSqlPKTableLen = kPKTable.length();
SQLSMALLINT const kSqlFKTableLen = kFKTable.length();

std::string const kProcedure = "procedure";
SQLCHAR* const kSqlProcedure = ToSqlChar(kProcedure.c_str());
SQLSMALLINT const kSqlProcedureLen = kProcedure.length();

// Helper class and functions specific to odbc metadata unit tests.
namespace {
class OdbcMetadataConnectionHandleTest : public ConnectionHandle {
 public:
  explicit OdbcMetadataConnectionHandleTest() = default;
  void SetConnected() { is_connected_ = true; }
};

OdbcMetadataConnectionHandleTest* connection_handle = nullptr;

void CreateConnHandle(bool connected, bool setup_dsn) {
  connection_handle = new OdbcMetadataConnectionHandleTest();
  if (connected) {
    connection_handle->SetConnected();
  }
  if (setup_dsn) {
    Section dsn_section;
    dsn_section["DESCRIPTION"] = kDsnDescription;
    dsn_section["DRIVER"] = kDsnDriver;
    dsn_section["CATALOG"] = kDsnCatalog;
    connection_handle->SetUp(dsn_section, kDsnName);
  }
}

void CreateConnectedHandle() {
  return CreateConnHandle(true,
                          /*setup_dsn=*/false);
}

void CreateDisconnectedHandle() {
  return CreateConnHandle(false,
                          /*setup_dsn=*/false);
}

void CreateConnectedHandleWithDsn() {
  return CreateConnHandle(true,
                          /*setup_dsn=*/true);
}

void FreeHandles() { delete connection_handle; }

}  // namespace

TEST(SQLGetFunctionsInternal, AllSupportedOdbc3Functions) {
  SQLUSMALLINT odbc3_fns[SQL_API_ODBC3_ALL_FUNCTIONS_SIZE];
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);

  SQLRETURN rc = SQLGetFunctionsInternal(
      connection_handle, SQL_API_ODBC3_ALL_FUNCTIONS, odbc3_fns);
  EXPECT_EQ(SQL_SUCCESS, rc);

  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLALLOCHANDLE));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETDESCFIELD));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSETCONNECTATTR));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLDRIVERS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLBINDCOL));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETDESCREC));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLCANCEL));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETDIAGFIELD));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLCLOSECURSOR));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETDIAGREC));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLCOLATTRIBUTE));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETENVATTR));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLCONNECT));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETFUNCTIONS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLCOPYDESC));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETINFO));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLDATASOURCES));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETSTMTATTR));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLDESCRIBECOL));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETTYPEINFO));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLDISCONNECT));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLNUMRESULTCOLS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLPARAMDATA));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLENDTRAN));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLPREPARE));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLEXECDIRECT));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLPUTDATA));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLEXECUTE));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLROWCOUNT));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLFETCH));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLFETCHSCROLL));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSETCURSORNAME));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLFREEHANDLE));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSETDESCFIELD));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSETDESCREC));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETCONNECTATTR));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSETENVATTR));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETCURSORNAME));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSETSTMTATTR));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLGETDATA));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLCOLUMNS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSTATISTICS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSPECIALCOLUMNS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLTABLES));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLBINDPARAM));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLNATIVESQL));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLBROWSECONNECT));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLNUMPARAMS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLPRIMARYKEYS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLCOLUMNPRIVILEGES));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLPROCEDURECOLUMNS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLDESCRIBEPARAM));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLPROCEDURES));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLDRIVERCONNECT));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLFOREIGNKEYS));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLTABLEPRIVILEGES));
  EXPECT_EQ(SQL_TRUE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLMORERESULTS));
  FreeHandles();
}

TEST(SQLGetFunctionsInternal, AllUnSupportedOdbc3Functions) {
  SQLUSMALLINT odbc3_fns[SQL_API_ODBC3_ALL_FUNCTIONS_SIZE];

  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);

  SQLRETURN rc = SQLGetFunctionsInternal(
      connection_handle, SQL_API_ODBC3_ALL_FUNCTIONS, odbc3_fns);
  EXPECT_EQ(SQL_SUCCESS, rc);

  EXPECT_EQ(SQL_FALSE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLBULKOPERATIONS));
  EXPECT_EQ(SQL_FALSE, SQL_FUNC_EXISTS(odbc3_fns, SQL_API_SQLSETPOS));
  FreeHandles();
}

TEST(SQLGetFunctionsInternal, ODBC3FunctionIdSupported) {
  SQLUSMALLINT supported;

  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);

  SQLRETURN rc = SQLGetFunctionsInternal(connection_handle,
                                         SQL_API_SQLMORERESULTS, &supported);
  EXPECT_EQ(SQL_SUCCESS, rc);
  EXPECT_EQ(SQL_TRUE, supported);
  FreeHandles();
}

TEST(SQLGetFunctionsInternal, ODBC3FunctionIdNotSupported) {
  SQLUSMALLINT supported;

  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);

  SQLRETURN rc =
      SQLGetFunctionsInternal(connection_handle, SQL_API_SQLSETPOS, &supported);
  EXPECT_EQ(SQL_SUCCESS, rc);
  EXPECT_EQ(SQL_FALSE, supported);
  FreeHandles();
}

TEST(SQLGetFunctionsInternal, ODBC2FunctionIdNotSupported) {
  SQLUSMALLINT supported;

  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  SQLRETURN rc =
      SQLGetFunctionsInternal(connection_handle, SQL_API_SQLERROR, &supported);
  EXPECT_EQ(SQL_SUCCESS, rc);
  EXPECT_EQ(SQL_FALSE, supported);
  FreeHandles();
}

TEST(SQLGetFunctionsInternal, AllUnSupportedOdbc2Functions) {
  SQLUSMALLINT odbc2_fns[kSqlApiAllFuncsSize];

  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);

  SQLRETURN rc = SQLGetFunctionsInternal(connection_handle,
                                         SQL_API_ALL_FUNCTIONS, odbc2_fns);
  EXPECT_EQ(SQL_SUCCESS, rc);

  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLERROR]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLPARAMOPTIONS]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLSETSCROLLOPTIONS]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLSETPARAM]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLALLOCCONNECT]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLALLOCENV]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLALLOCSTMT]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLFREECONNECT]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLFREEENV]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLGETCONNECTOPTION]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLGETSTMTOPTION]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLSETCONNECTOPTION]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLSETSTMTOPTION]);
  EXPECT_EQ(SQL_FALSE, odbc2_fns[SQL_API_SQLTRANSACT]);

  FreeHandles();
}

TEST(SQLGetFunctionsInternal, Odbc2NullConnectionHandle) {
  SQLUSMALLINT odbc2_fns[kSqlApiAllFuncsSize];
  SQLRETURN rc =
      SQLGetFunctionsInternal(nullptr, SQL_API_ALL_FUNCTIONS, odbc2_fns);
  EXPECT_EQ(SQL_INVALID_HANDLE, rc);
}

TEST(SQLGetFunctionsInternal, Odbc3NullConnectionHandle) {
  SQLUSMALLINT odbc3_fns[SQL_API_ODBC3_ALL_FUNCTIONS_SIZE];
  SQLRETURN rc =
      SQLGetFunctionsInternal(nullptr, SQL_API_ODBC3_ALL_FUNCTIONS, odbc3_fns);
  EXPECT_EQ(SQL_INVALID_HANDLE, rc);
}

TEST(SQLGetFunctionsInternal, Odbc2InvalidConnectionHandleType) {
  EnvironmentHandle handle;
  SQLRETURN rc =
      SQLGetFunctionsInternal(&handle, SQL_API_ALL_FUNCTIONS, nullptr);
  EXPECT_EQ(SQL_INVALID_HANDLE, rc);
}

TEST(SQLGetFunctionsInternal, Odbc3InvalidConnectionHandleType) {
  EnvironmentHandle handle;
  SQLRETURN rc =
      SQLGetFunctionsInternal(&handle, SQL_API_ODBC3_ALL_FUNCTIONS, nullptr);
  EXPECT_EQ(SQL_INVALID_HANDLE, rc);
}

TEST(SQLGetFunctionsInternal, ConnectionHandleNotConnectedFailure) {
  CreateDisconnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);

  SQLRETURN rc = SQLGetFunctionsInternal(connection_handle,
                                         SQL_API_ODBC3_ALL_FUNCTIONS, nullptr);
  EXPECT_EQ(SQL_ERROR, rc);
  FreeHandles();
}

TEST(SQLGetInfoInternal, HandleConnectionInfoTypesDsnName) {
  SQLCHAR dest[256];
  SQLSMALLINT in_buffer_len = 256;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandleWithDsn();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_DATA_SOURCE_NAME, dest,
                               in_buffer_len, &str_len_ptr));

  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ(kDsnName, actual);
  EXPECT_EQ(str_len_ptr, 9);
  FreeHandles();
}

TEST(SQLGetInfoInternal, HandleConnectionInfoTypesDatabaseName) {
  SQLCHAR dest[256];
  SQLSMALLINT in_buffer_len = 256;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandleWithDsn();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_DATABASE_NAME, dest,
                               in_buffer_len, &str_len_ptr));

  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ(kDsnCatalog, actual);
  EXPECT_EQ(str_len_ptr, 13);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoCharSupported) {
  SQLCHAR dest[10];
  SQLSMALLINT in_buffer_len = 10;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS, SQLGetInfoInternal(connection_handle, SQL_CATALOG_NAME,
                                            reinterpret_cast<SQLPOINTER>(dest),
                                            in_buffer_len, &str_len_ptr));

  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("Y", actual);
  EXPECT_EQ(str_len_ptr, 1);
  FreeHandles();
}

TEST(SQLGetInfoInternal, NotConnectedFailure) {
  SQLCHAR dest[10];
  SQLSMALLINT in_buffer_len = 10;
  SQLSMALLINT str_len_ptr;
  CreateDisconnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  SQLRETURN rc = SQLGetInfoInternal(connection_handle, SQL_DATABASE_NAME,
                                    reinterpret_cast<SQLPOINTER>(dest),
                                    in_buffer_len, &str_len_ptr);

  EXPECT_EQ(SQL_ERROR, rc);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoCharUnSupported) {
  SQLCHAR dest[10];
  SQLSMALLINT in_buffer_len = 10;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_ACCESSIBLE_PROCEDURES,
                               reinterpret_cast<SQLPOINTER>(dest),
                               in_buffer_len, &str_len_ptr));

  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ("N", actual);
  EXPECT_EQ(str_len_ptr, 1);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoUSmallIntSupported) {
  SQLUSMALLINT dest;
  SQLSMALLINT in_buffer_len = 0;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_CATALOG_LOCATION,
                               reinterpret_cast<SQLPOINTER>(&dest),
                               in_buffer_len, &str_len_ptr));

  EXPECT_EQ(SQL_CL_START, dest);
  EXPECT_EQ(str_len_ptr, 2);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoUSmallIntUnSupported) {
  SQLUSMALLINT dest;
  SQLSMALLINT in_buffer_len = 0;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_ACTIVE_ENVIRONMENTS,
                               reinterpret_cast<SQLPOINTER>(&dest),
                               in_buffer_len, &str_len_ptr));

  EXPECT_EQ(0, dest);
  EXPECT_EQ(str_len_ptr, 2);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoUIntSupported) {
  SQLUINTEGER dest;
  SQLSMALLINT in_buffer_len = 0;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_DEFAULT_TXN_ISOLATION,
                               reinterpret_cast<SQLPOINTER>(&dest),
                               in_buffer_len, &str_len_ptr));

  EXPECT_EQ(SQL_TXN_SERIALIZABLE, dest);
  EXPECT_EQ(str_len_ptr, 4);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoUIntUnSupported) {
  SQLUINTEGER dest;
  SQLSMALLINT in_buffer_len = 0;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_BATCH_ROW_COUNT,
                               reinterpret_cast<SQLPOINTER>(&dest),
                               in_buffer_len, &str_len_ptr));

  EXPECT_EQ(0, dest);
  EXPECT_EQ(str_len_ptr, 4);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoBitmaskSupported) {
  SQLUINTEGER dest;
  SQLSMALLINT in_buffer_len = 0;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_CATALOG_USAGE,
                               reinterpret_cast<SQLPOINTER>(&dest),
                               in_buffer_len, &str_len_ptr));

  EXPECT_EQ(SQL_CU_DML_STATEMENTS, dest);
  EXPECT_EQ(str_len_ptr, 4);
  FreeHandles();
}

TEST(SQLGetInfoInternal, SQLGetInfoBitmaskIntUnSupported) {
  SQLUINTEGER dest;
  SQLSMALLINT in_buffer_len = 0;
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_SUCCESS, SQLGetInfoInternal(connection_handle, SQL_ALTER_DOMAIN,
                                            reinterpret_cast<SQLPOINTER>(&dest),
                                            in_buffer_len, &str_len_ptr));

  EXPECT_EQ(0L, dest);
  EXPECT_EQ(str_len_ptr, 4);
  FreeHandles();
}

TEST(SQLGetInfoInternal, InvalidInputBufferLength) {
  SQLCHAR dest[256];
  SQLSMALLINT str_len_ptr;
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  ASSERT_EQ(SQL_ERROR, SQLGetInfoInternal(connection_handle, SQL_CATALOG_NAME,
                                          reinterpret_cast<SQLPOINTER>(&dest),
                                          -1, &str_len_ptr));
  ASSERT_FALSE(connection_handle->GetDiagnostics().GetStatusRecords().empty());
  StatusRecord status_record = GetLastStatusRecord(*connection_handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Invalid Input BufferLength");
  FreeHandles();
}

TEST(SQLGetInfoW, LargeCatalogNullProbesAndTruncation) {
  CreateConnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);
  Section dsn_section;
  dsn_section["DESCRIPTION"] = kDsnDescription;
  dsn_section["DRIVER"] = kDsnDriver;
  dsn_section["CATALOG"] = std::string(5000, 'P');
  connection_handle->SetUp(dsn_section, kDsnName);

  size_t const wire_sz =
      google::cloud::odbc_bq_driver_internal::WireWcharSize();

  // 1. Numeric and string NULL-pointer length probes do not crash
  SQLSMALLINT info_len = 0;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetInfoW(connection_handle, SQL_TXN_CAPABLE,
                                       nullptr, 0, &info_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(sizeof(SQLUSMALLINT)), info_len);

  info_len = 0;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetInfoW(connection_handle, SQL_DATABASE_NAME,
                                       nullptr, 0, &info_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(5000 * wire_sz), info_len);

  // 2. >4096-byte Catalog succeeds without overflowing stack buffer
  std::vector<SQLWCHAR> out_wbuf(6000, static_cast<SQLWCHAR>(0x7F));
  info_len = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetInfoW(connection_handle, SQL_DATABASE_NAME, out_wbuf.data(),
                          static_cast<SQLSMALLINT>(6000 * wire_sz), &info_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(5000 * wire_sz), info_len);
  EXPECT_EQ(std::wstring(5000, L'P'),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                out_wbuf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), out_wbuf[5000]);

  // 3. Truncation NUL-terminates, reports untruncated byte length, returns
  // 01004
  std::vector<SQLWCHAR> small_wbuf(6, static_cast<SQLWCHAR>(0x7F));
  info_len = 0;
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetInfoW(connection_handle, SQL_DRIVER_NAME, small_wbuf.data(),
                          static_cast<SQLSMALLINT>(5 * wire_sz), &info_len));
  EXPECT_EQ(static_cast<SQLSMALLINT>(std::strlen("ODBC Driver For BigQuery") *
                                     wire_sz),
            info_len);
  EXPECT_EQ(L"ODBC", google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                         small_wbuf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), small_wbuf[4]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x7F), small_wbuf[5]);
  EXPECT_EQ(SQLStates::k_01004(),
            GetLastStatusRecord(*connection_handle).sql_state);

  // 4. Negative BufferLength returns HY090
  EXPECT_EQ(SQL_ERROR, ::SQLGetInfoW(connection_handle, SQL_DRIVER_NAME,
                                     small_wbuf.data(), -2, &info_len));
  EXPECT_EQ(SQLStates::k_HY090(),
            GetLastStatusRecord(*connection_handle).sql_state);

  FreeHandles();
}

TEST(SQLPrimaryKeys, FailureInvalidstatementhandle) {
  ASSERT_EQ(
      SQL_INVALID_HANDLE,
      SQLPrimaryKeysInternal(nullptr, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                             kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen));
}

TEST(SQLPrimaryKeys, FailureEmptycatalogname) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(
                           &handle, kSqlEmpty, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Parameter catalog_name cannot be empty");
}

TEST(SQLPrimaryKeys, FailureEmptycataloglen) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(&handle, kSqlCatalog, 0,
                                              kSqlDataset, kSqlDatasetLen,
                                              kSqlPKTable, kSqlPKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Parameter catalog_name cannot be empty");
}

TEST(SQLPrimaryKeys, FailureEmptyschemaname) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlEmpty,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Parameter schema_name cannot be empty");
}

TEST(SQLPrimaryKeys, FailureEmptyschemalen) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(&handle, kSqlCatalog,
                                              kSqlCatalogLen, kSqlDataset, 0,
                                              kSqlPKTable, kSqlPKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Parameter schema_name cannot be empty");
}

TEST(SQLPrimaryKeys, FailureEmptytablename) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlEmpty, kSqlPKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Parameter table_name cannot be empty");
}

TEST(SQLPrimaryKeys, FailureEmptytablelen) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(&handle, kSqlCatalog,
                                              kSqlCatalogLen, kSqlDataset,
                                              kSqlDatasetLen, kSqlPKTable, 0));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Parameter table_name cannot be empty");
}

TEST(SQLPrimaryKeys, FailureNullconnectionhandle) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY013());
  EXPECT_EQ(status_record.message, "Internal connection handle is null");
}

TEST(SQLPrimaryKeys, FailureInvalidconnectionhandleNotconnected) {
  CreateDisconnectedHandle();
  StatementHandle handle(connection_handle);
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_08S01());
  EXPECT_EQ(status_record.message, "Connection to the data source is broken");
  FreeHandles();
}

TEST(SQLPrimaryKeys, FailureInvalidbqclient) {
  CreateConnectedHandle();
  StatementHandle handle(connection_handle);
  ASSERT_EQ(SQL_ERROR, SQLPrimaryKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY000());
  EXPECT_EQ(status_record.message,
            "Invalid or null BQ Client within the connection handle");
  FreeHandles();
}

TEST(SQLSpecialColumns, FailureInvalidStatementHandle) {
  SQLRETURN status = SQLSpecialColumnsInternal(
      nullptr, SQL_BEST_ROWID, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
      kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen, SQL_SCOPE_SESSION,
      SQL_NULLABLE);
  ASSERT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLSpecialColumns, FailureInvalidIdentifierType) {
  StatementHandle handle;
  SQLRETURN status = SQLSpecialColumnsInternal(
      &handle, 999 /* invalid */, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
      kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen, SQL_SCOPE_SESSION,
      SQL_NULLABLE);
  ASSERT_EQ(SQL_ERROR, status);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY097());
  EXPECT_EQ(status_record.message, "Invalid identifier_type");
}

TEST(SQLSpecialColumns, FailureInvalidMinRowIdScope) {
  StatementHandle handle;
  SQLRETURN status = SQLSpecialColumnsInternal(
      &handle, SQL_BEST_ROWID, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
      kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen, 999 /* invalid */,
      SQL_NULLABLE);
  ASSERT_EQ(SQL_ERROR, status);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY098());
  EXPECT_EQ(status_record.message, "Invalid min_row_id_scope");
}

TEST(SQLSpecialColumns, FailureInvalidColNullable) {
  StatementHandle handle;
  SQLRETURN status = SQLSpecialColumnsInternal(
      &handle, SQL_BEST_ROWID, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
      kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen, SQL_SCOPE_SESSION,
      999 /* invalid */);
  ASSERT_EQ(SQL_ERROR, status);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY099());
  EXPECT_EQ(status_record.message, "Invalid col_nullable");
}

TEST(SQLForeignKeys, FailureEmptycatalogname) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR,
            SQLForeignKeysInternal(
                &handle, kSqlEmpty, kSqlCatalogLen, kSqlDataset, kSqlDatasetLen,
                kSqlPKTable, kSqlPKTableLen, kSqlEmpty, kSqlCatalogLen,
                kSqlDataset, kSqlDatasetLen, kSqlFKTable, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Catalog name for both primary and foreign keys "
            "cannot be empty. One of them needs to be provided");
}

TEST(SQLForeignKeys, FailureEmptycataloglen) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR,
            SQLForeignKeysInternal(&handle, kSqlCatalog, 0, kSqlDataset,
                                   kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen,
                                   kSqlCatalog, 0, kSqlDataset, kSqlDatasetLen,
                                   kSqlFKTable, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Catalog name for both primary and foreign keys "
            "cannot be empty. One of them needs to be provided");
}

TEST(SQLForeignKeys, FailureEmptyschemaname) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR,
            SQLForeignKeysInternal(
                &handle, kSqlCatalog, kSqlCatalogLen, kSqlEmpty, kSqlDatasetLen,
                kSqlPKTable, kSqlPKTableLen, kSqlCatalog, kSqlCatalogLen,
                kSqlEmpty, kSqlDatasetLen, kSqlFKTable, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Schema name for both primary and foreign keys "
            "cannot be empty. One of them needs to be provided");
}

TEST(SQLForeignKeys, FailureEmptyschemalen) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR,
            SQLForeignKeysInternal(&handle, kSqlCatalog, kSqlCatalogLen,
                                   kSqlDataset, 0, kSqlPKTable, kSqlPKTableLen,
                                   kSqlCatalog, kSqlCatalogLen, kSqlDataset, 0,
                                   kSqlFKTable, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Schema name for both primary and foreign keys "
            "cannot be empty. One of them needs to be provided");
}

TEST(SQLForeignKeys, FailureEmptytablename) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLForeignKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlEmpty, kSqlPKTableLen,
                           kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlEmpty, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY009());
  EXPECT_EQ(status_record.message,
            "Both Primary and Foreign key table names cannot be empty");
}

TEST(SQLForeignKeys, FailureEmptytablelen) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR,
            SQLForeignKeysInternal(&handle, kSqlCatalog, kSqlCatalogLen,
                                   kSqlDataset, kSqlDatasetLen, kSqlPKTable, 0,
                                   kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                                   kSqlDatasetLen, kSqlFKTable, 0));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY009());
  EXPECT_EQ(status_record.message,
            "Both Primary and Foreign key table names cannot be empty");
}

TEST(SQLForeignKeys, FailureDifferentPkFkCatalog) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLForeignKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen,
                           ToSqlChar("another-catalog"), 20, kSqlDataset,
                           kSqlDatasetLen, kSqlFKTable, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HYC00());
  EXPECT_EQ(status_record.message,
            "Optional feature not supported by the data source: PK "
            "and FK catalog needs to be the same");
}

TEST(SQLForeignKeys, FailureDifferentPkFkSchema) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLForeignKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen,
                           kSqlCatalog, kSqlCatalogLen, ToSqlChar("fk-schema"),
                           20, kSqlFKTable, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HYC00());
  EXPECT_EQ(status_record.message,
            "Optional feature not supported by the data source: PK "
            "and FK schema needs to be the same");
}

TEST(SQLForeignKeys, FailureNullconnectionhandle) {
  StatementHandle handle;
  ASSERT_EQ(SQL_ERROR, SQLForeignKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen,
                           kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlFKTable, kSqlFKTableLen));

  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY013());
  EXPECT_EQ(status_record.message, "Internal connection handle is null");
}

TEST(SQLForeignKeys, FailureInvalidconnectionhandleNotconnected) {
  CreateDisconnectedHandle();
  StatementHandle handle(connection_handle);
  ASSERT_EQ(SQL_ERROR, SQLForeignKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen,
                           kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlFKTable, kSqlFKTableLen));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_08S01());
  EXPECT_EQ(status_record.message, "Connection to the data source is broken");
  FreeHandles();
}

TEST(SQLForeignKeys, FailureInvalidbqclient) {
  CreateConnectedHandle();
  StatementHandle handle(connection_handle);
  ASSERT_EQ(SQL_ERROR, SQLForeignKeysInternal(
                           &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen,
                           kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlFKTable, kSqlFKTableLen));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementNotPrepared);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY000());
  EXPECT_EQ(status_record.message,
            "Invalid or null BQ Client within the connection handle");
  FreeHandles();
}

TEST(SQLTablesInternal, FailureCatalognamelennegative) {
  StatementHandle handle;

  SQLRETURN status = SQLTablesInternal(&handle, kSqlCatalog, -7, kSqlDataset, 7,
                                       kSqlPKTable, 7, kSqlFKTable, 7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - catalog length is invalid");
}

TEST(SQLTablesInternal, FailureSchemanamelennegative) {
  StatementHandle handle;

  SQLRETURN status = SQLTablesInternal(&handle, kSqlCatalog, 7, kSqlDataset, -7,
                                       kSqlPKTable, 7, kSqlFKTable, 7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - schema length is invalid");
}

TEST(SQLTablesInternal, FailureTablenamelennegative) {
  StatementHandle handle;

  SQLRETURN status = SQLTablesInternal(&handle, kSqlCatalog, 7, kSqlDataset, 7,
                                       kSqlPKTable, -7, kSqlFKTable, 7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - table name length is invalid");
}

TEST(SQLTablesInternal, FailureTabletypelennegative) {
  StatementHandle handle;

  SQLRETURN status = SQLTablesInternal(&handle, kSqlCatalog, 7, kSqlDataset, 7,
                                       kSqlPKTable, 7, kSqlFKTable, -7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - table type length is invalid");
}

TEST(SQLTablesInternal, FailureNullconnectionhandle) {
  StatementHandle handle;

  SQLRETURN status = SQLTablesInternal(&handle, kSqlCatalog, 7, kSqlDataset, 7,
                                       kSqlPKTable, 7, kSqlFKTable, 7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY013());
  EXPECT_EQ(status_record.message, "Internal connection handle is null");
}

TEST(SQLTablesInternal, FailureInvalidbqclient) {
  auto conn_handle = CreateConnectionHandle();
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLTablesInternal(&handle, kSqlCatalog, 7, kSqlDataset, 7,
                                       kSqlPKTable, 7, kSqlFKTable, 7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY000());
  EXPECT_EQ(status_record.message, "Error establishing Datasource connection");
}

TEST(SQLTablesInternal, FailureInvalidconnectionhandleNotconnected) {
  auto conn_handle = CreateConnectionHandle(false);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLTablesInternal(&handle, kSqlCatalog, 7, kSqlDataset, 7,
                                       kSqlPKTable, 7, kSqlFKTable, 7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_08S01());
  EXPECT_EQ(status_record.message, "Connection to the data source is broken");
}

TEST(SQLColumnsInternal, FailureCatalognamelennegative) {
  auto conn_handle = CreateConnectionHandle(true);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLColumnsInternal(
      &handle, kSqlCatalog, -7, kSqlDataset, kSqlDatasetLen, kSqlPKTable,
      kSqlPKTableLen, kSqlColumn, kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - catalog length is invalid");
}

TEST(SQLColumnsInternal, FailureSchemanamelennegative) {
  auto conn_handle = CreateConnectionHandle(true);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLColumnsInternal(
      &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset, -7, kSqlPKTable,
      kSqlPKTableLen, kSqlColumn, kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - schema length is invalid");
}

TEST(SQLColumnsInternal, FailureTablenamelennegative) {
  auto conn_handle = CreateConnectionHandle(true);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLColumnsInternal(
      &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset, kSqlDatasetLen,
      kSqlPKTable, -7, kSqlColumn, kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - table name length is invalid");
}

TEST(SQLColumnsInternal, FailureColumnnamelennegative) {
  auto conn_handle = CreateConnectionHandle(true);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLColumnsInternal(
      &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset, kSqlDatasetLen,
      kSqlPKTable, kSqlPKTableLen, kSqlColumn, -7);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message,
            "Invalid buffer length - column name length is invalid");
}

TEST(SQLColumnsInternal, FailureCatalognameissearchpattern) {
  auto conn_handle = CreateConnectionHandle(true);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLColumnsInternal(
      &handle, ToSqlChar("%catalog%"), kSqlCatalogLen, kSqlDataset,
      kSqlDatasetLen, kSqlPKTable, kSqlPKTableLen, kSqlColumn, kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Catalog name cannot be a search pattern");
}

TEST(SQLColumnsInternal, FailureNullconnectionhandle) {
  StatementHandle handle;

  SQLRETURN status = SQLColumnsInternal(
      &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset, kSqlDatasetLen,
      kSqlPKTable, kSqlPKTableLen, kSqlColumn, kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY013());
  EXPECT_EQ(status_record.message, "Internal connection handle is null");
}

TEST(SQLColumnsInternal, FailureInvalidconnectionhandleNotconnected) {
  auto conn_handle = CreateConnectionHandle(false);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLColumnsInternal(
      &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset, kSqlDatasetLen,
      kSqlPKTable, kSqlPKTableLen, kSqlColumn, kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_08S01());
  EXPECT_EQ(status_record.message, "Connection to the data source is broken");
}

TEST(SQLGetInfoInternal, NotConnectedSQLOdbcVer) {
  SQLCHAR dest[10];
  SQLSMALLINT in_buffer_len = 10;
  SQLSMALLINT str_len_ptr;
  CreateDisconnectedHandle();
  ASSERT_TRUE(connection_handle != nullptr);

  ASSERT_EQ(SQL_SUCCESS,
            SQLGetInfoInternal(connection_handle, SQL_DRIVER_ODBC_VER, dest,
                               in_buffer_len, &str_len_ptr));

  std::string actual = reinterpret_cast<char*>(dest);
  EXPECT_EQ(kDriverVersion, actual);
  EXPECT_EQ(str_len_ptr, 5);
  FreeHandles();
}

TEST(SQLProcedureInternal, InvalidStatementHandle) {
  SQLRETURN ret =
      SQLProcedureInternal(nullptr, nullptr, 0, nullptr, 0, nullptr, 0);
  EXPECT_EQ(ret, SQL_INVALID_HANDLE);
}

TEST(SQLProcedureInternal, NullConnectionHandle) {
  auto conn_handle = CreateConnectionHandle(false);
  StatementHandle handle(&conn_handle);
  SQLRETURN ret =
      SQLProcedureInternal(&handle, nullptr, 0, nullptr, 0, nullptr, 0);
  EXPECT_EQ(ret, SQL_ERROR);
}

TEST(SQLProcedureInternal, FailureInvalidconnectionhandleNotconnected) {
  auto conn_handle = CreateConnectionHandle(false);
  StatementHandle handle(&conn_handle);

  SQLRETURN status =
      SQLProcedureInternal(&handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset,
                           kSqlDatasetLen, kSqlProcedure, kSqlProcedureLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_08S01());
  EXPECT_EQ(status_record.message, "Connection to the data source is broken");
}

TEST(SQLProcedureColumnsInternal, InvalidStatementHandle) {
  SQLRETURN ret = SQLProcedureColumnsInternal(nullptr, nullptr, 0, nullptr, 0,
                                              nullptr, 0, nullptr, 0);
  EXPECT_EQ(ret, SQL_INVALID_HANDLE);
}

TEST(SQLProcedureColumnsInternal, NullConnectionHandle) {
  auto conn_handle = CreateConnectionHandle(false);
  StatementHandle handle(&conn_handle);
  SQLRETURN ret = SQLProcedureColumnsInternal(&handle, nullptr, 0, nullptr, 0,
                                              nullptr, 0, nullptr, 0);
  EXPECT_EQ(ret, SQL_ERROR);
}

TEST(SQLProcedureColumnsInternal, FailureInvalidconnectionhandleNotconnected) {
  auto conn_handle = CreateConnectionHandle(false);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLProcedureColumnsInternal(
      &handle, kSqlCatalog, kSqlCatalogLen, kSqlDataset, kSqlDatasetLen,
      kSqlProcedure, kSqlProcedureLen, kSqlColumn, kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_08S01());
  EXPECT_EQ(status_record.message, "Connection to the data source is broken");
}

TEST(SQLProcedureColumnsInternal, FailureCatalognameissearchpattern) {
  auto conn_handle = CreateConnectionHandle(true);
  StatementHandle handle(&conn_handle);

  SQLRETURN status = SQLProcedureColumnsInternal(
      &handle, ToSqlChar("%catalog%"), kSqlCatalogLen, kSqlDataset,
      kSqlDatasetLen, kSqlProcedure, kSqlProcedureLen, kSqlColumn,
      kSqlColumnLen);

  ASSERT_EQ(SQL_ERROR, status);
  StatusRecord status_record = GetLastStatusRecord(handle);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(status_record.message, "Catalog name cannot be a search pattern");
}

TEST(SQLTablePrivileges, InvalidStatementHandleReturnsInvalidHandle) {
  EXPECT_EQ(SQL_INVALID_HANDLE, SQLTablePrivilegesInternal(
                                    nullptr, kSqlCatalog, SQL_NTS, kSqlDataset,
                                    SQL_NTS, kSqlPKTable, SQL_NTS));
  EXPECT_EQ(
      SQL_INVALID_HANDLE,
      SQLTablePrivilegesWInternal(nullptr, nullptr, 0, nullptr, 0, nullptr, 0));

  EnvironmentHandle wrong_handle;
  EXPECT_EQ(SQL_INVALID_HANDLE,
            SQLTablePrivilegesInternal(&wrong_handle, nullptr, 0, nullptr, 0,
                                       nullptr, 0));
}

TEST(SQLTablePrivileges, NullConnectionHandleReturnsHY013) {
  StatementHandle handle;
  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesInternal(&handle, kSqlCatalog, SQL_NTS,
                                                  kSqlDataset, SQL_NTS,
                                                  kSqlPKTable, SQL_NTS));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY013());

  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesWInternal(&handle, nullptr, 0, nullptr,
                                                   0, nullptr, 0));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY013());
}

TEST(SQLTablePrivileges, SuccessPopulatesEmptyResultSetAndIrd) {
  using ::google::cloud::odbc_bq_driver_internal::DescriptorHandle;
  using ::google::cloud::odbc_bq_driver_internal::DescriptorRecord;
  using ::google::cloud::odbc_bq_driver_internal::DescriptorType;
  using ::google::cloud::odbc_bq_driver_internal::WireWcharSize;

  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  DescriptorHandle ard(DescriptorType::kARD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle apd(DescriptorType::kAPD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle ird(DescriptorType::kIRD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle ipd(DescriptorType::kIPD, SQL_DESC_ALLOC_AUTO);
  StatementHandle handle(&conn_handle, {ard, apd, ird, ipd});
  // Seed a stale IRD column beyond index 7 to verify cleanup.
  DescriptorRecord stale_rec;
  handle.GetDescriptorHandle(DescriptorType::kIRD)
      .BindNewDescriptorRecord(10, stale_rec);

  ASSERT_EQ(SQL_SUCCESS, SQLTablePrivilegesInternal(
                             &handle, kSqlCatalog, SQL_NTS, kSqlDataset,
                             SQL_NTS, kSqlPKTable, SQL_NTS));
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithRs);
  EXPECT_TRUE(handle.IsCursorOpen());
  EXPECT_TRUE(handle.GetResultSet().rows.empty());
  EXPECT_EQ(handle.GetResultSet().row_schema.size(), 7U);

  std::array<char const*, 7> constexpr kColNames = {
      "TABLE_CAT", "TABLE_SCHEM", "TABLE_NAME",  "GRANTOR",
      "GRANTEE",   "PRIVILEGE",   "IS_GRANTABLE"};
  std::array<SQLULEN, 7> constexpr kColLengths = {128,  1024, 1024, 1024,
                                                  1024, 32,   3};
  std::array<SQLSMALLINT, 7> constexpr kColNullables = {
      SQL_NULLABLE, SQL_NULLABLE, SQL_NO_NULLS, SQL_NULLABLE,
      SQL_NO_NULLS, SQL_NO_NULLS, SQL_NULLABLE};

  DescriptorHandle& out_ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  ASSERT_EQ(out_ird.GetDescriptorRecords().size(), 7U);
  for (std::size_t i = 0; i < kColNames.size(); ++i) {
    int const col_num = static_cast<int>(i + 1);
    ASSERT_TRUE(out_ird.HasDescriptorRecord(col_num));
    auto const& rec = out_ird.GetDescriptorRecord(col_num);
    EXPECT_EQ(rec.name, kColNames[i]);
    EXPECT_EQ(rec.concise_type, SQL_WVARCHAR);
    EXPECT_EQ(rec.type_name, "WVARCHAR");
    EXPECT_EQ(rec.length, kColLengths[i]);
    EXPECT_EQ(rec.precision, static_cast<SQLSMALLINT>(kColLengths[i]));
    EXPECT_EQ(rec.scale, 0);
    EXPECT_EQ(rec.nullable, kColNullables[i]);
    EXPECT_EQ(rec.octet_length,
              static_cast<SQLLEN>(kColLengths[i] * WireWcharSize()));
  }

  // Calling again while cursor is open returns 24000 without closing cursor.
  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesInternal(&handle, nullptr, 0, nullptr,
                                                  0, nullptr, 0));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_24000());
  EXPECT_TRUE(handle.IsCursorOpen());
}

TEST(SQLTablePrivileges, ValidationErrorsAndUnicodePropagation) {
  using ::google::cloud::odbc_bq_driver_internal::DescriptorHandle;
  using ::google::cloud::odbc_bq_driver_internal::DescriptorType;
  using ::google::cloud::odbc_bq_driver_internal::kMaxCatalogNameLen;
  using ::google::cloud::odbc_bq_driver_internal::kMaxSchemaNameLen;
  using ::google::cloud::odbc_bq_driver_internal::kMaxTableNameLen;

  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  DescriptorHandle ard(DescriptorType::kARD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle apd(DescriptorType::kAPD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle ird(DescriptorType::kIRD, SQL_DESC_ALLOC_AUTO);
  DescriptorHandle ipd(DescriptorType::kIPD, SQL_DESC_ALLOC_AUTO);
  StatementHandle handle(&conn_handle, {ard, apd, ird, ipd});

  // Negative length -> HY090.
  EXPECT_EQ(SQL_ERROR,
            SQLTablePrivilegesInternal(&handle, kSqlCatalog, -7, kSqlDataset,
                                       SQL_NTS, kSqlPKTable, SQL_NTS));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY090());
  EXPECT_FALSE(handle.IsCursorOpen());

  // Max identifier length overflow -> HY090.
  std::string const over_catalog(kMaxCatalogNameLen + 1, 'a');
  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesInternal(
                           &handle, ToSqlChar(over_catalog.c_str()), SQL_NTS,
                           kSqlDataset, SQL_NTS, kSqlPKTable, SQL_NTS));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY090());

  std::string const over_schema(kMaxSchemaNameLen + 1, 'b');
  EXPECT_EQ(SQL_ERROR,
            SQLTablePrivilegesInternal(&handle, kSqlCatalog, SQL_NTS,
                                       ToSqlChar(over_schema.c_str()), SQL_NTS,
                                       kSqlPKTable, SQL_NTS));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY090());

  std::string const over_table(kMaxTableNameLen + 1, 'c');
  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesInternal(
                           &handle, kSqlCatalog, SQL_NTS, kSqlDataset, SQL_NTS,
                           ToSqlChar(over_table.c_str()), SQL_NTS));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY090());

  // Null arguments under SQL_ATTR_METADATA_ID == SQL_TRUE -> HY009.
  ASSERT_TRUE(handle.SetAttribute(SQL_ATTR_METADATA_ID, SQL_TRUE).ok());
  EXPECT_EQ(SQL_ERROR,
            SQLTablePrivilegesInternal(&handle, nullptr, 0, kSqlDataset,
                                       SQL_NTS, kSqlPKTable, SQL_NTS));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY009());

  // Unicode variant validates in SQLWCHAR units and propagates diagnostics.
  auto const marker = static_cast<SQLWCHAR>('x');
  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesWInternal(&handle, nullptr, 0, &marker,
                                                   0, &marker, 0));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY009());

  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesWInternal(&handle, &marker, -7,
                                                   &marker, 0, &marker, 0));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_HY090());

  std::vector<SQLWCHAR> cjk_table(500, static_cast<SQLWCHAR>(0x4E2D));
  cjk_table.push_back(0);
  ASSERT_EQ(SQL_SUCCESS,
            SQLTablePrivilegesWInternal(&handle, &marker, 0, &marker, 0,
                                        cjk_table.data(), SQL_NTS));
  EXPECT_TRUE(handle.IsCursorOpen());
  EXPECT_EQ(handle.GetStmtState(), StmtStates::kStatementExecutedWithRs);

  // Open cursor on Unicode variant -> 24000.
  EXPECT_EQ(SQL_ERROR, SQLTablePrivilegesWInternal(&handle, &marker, 0, &marker,
                                                   0, &marker, 0));
  EXPECT_EQ(GetLastStatusRecord(handle).sql_state, SQLStates::k_24000());
}

}  // namespace google::cloud::odbc_bq_driver
