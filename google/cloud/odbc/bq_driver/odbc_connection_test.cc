// Copyright 2024 Google LLC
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

#define SQL_NOUNICODEMAP

#include "google/cloud/odbc/bq_driver/odbc_connection.h"
#include "google/cloud/odbc/bq_client_interface/setenv.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_conn_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_env_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_type_utils.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_commons.h"
#include "google/cloud/odbc/bq_driver/odbc_environment.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/internal/odbc_includes.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include "google/cloud/odbc/testing/utils/scoped_log_capture.h"
#include "google/cloud/internal/getenv.h"
#include "absl/types/optional.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sqlucode.h>
#include <string>
#include <utility>
#include <vector>

namespace google::cloud::odbc_bq_driver {

using google::cloud::odbc_bq_driver::ToSqlChar;
using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::EnvironmentHandle;
using google::cloud::odbc_bq_driver_internal::GetTraceOptsFile;
using google::cloud::odbc_bq_driver_internal::
    kAllowConnectionStringTraceOptions;
using google::cloud::odbc_bq_driver_internal::kDefaultLogFileCount;
using google::cloud::odbc_bq_driver_internal::kDefaultLogFileSizeKb;
using google::cloud::odbc_bq_driver_internal::kDefaultMaxThreads;
using google::cloud::odbc_bq_driver_internal::kMaxThreadsUpperBound;
using google::cloud::odbc_bq_driver_internal::Section;
using google::cloud::odbc_bq_driver_internal::Sections;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::TraceOptions;
using google::cloud::odbc_bq_driver_internal::UpdateTraceOption;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_testing_bq_driver_utils::CreateConnectionHandle;

TEST(SQLAllocConnHandle, SQLAllocConnHandle) {
  EnvironmentHandle env_handle;
  SQLPOINTER output;

  auto status = SQLAllocConnHandle(&env_handle, &output);

  ASSERT_EQ(SQL_SUCCESS, status);
  auto* conn_handle = reinterpret_cast<ConnectionHandle*>(output);
  std::set<ConnectionHandle*>& conn_handles = env_handle.GetConnectionHandles();
  EXPECT_FALSE(conn_handles.empty());
  EXPECT_TRUE(conn_handles.find(conn_handle) != conn_handles.end());
  delete conn_handle;
}

TEST(SetConnectionAttr, SuccessNonChar) {
  SQLHENV env_handle;
  SQLHDBC handle;

  EXPECT_EQ(SQL_SUCCESS, SQLAllocEnvHandle(&env_handle));
  EXPECT_EQ(SQL_SUCCESS, SQLAllocConnHandle(env_handle, &handle));
  EXPECT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(handle, SQL_ATTR_ACCESS_MODE,
                                      (SQLPOINTER)SQL_MODE_READ_ONLY, 0));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_DBC, handle));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_ENV, env_handle));
}

TEST(SetConnectionAttr, SuccessChar) {
  SQLHENV env_handle;
  SQLHDBC handle;

  SQLCHAR buf[256] = "test";

  EXPECT_EQ(SQL_SUCCESS, SQLAllocEnvHandle(&env_handle));
  EXPECT_EQ(SQL_SUCCESS, SQLAllocConnHandle(env_handle, &handle));
  EXPECT_EQ(SQL_SUCCESS, SQLSetConnectAttrInternal(
                             handle, SQL_ATTR_CURRENT_CATALOG, buf, 4));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_DBC, handle));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_ENV, env_handle));
}

TEST(SetConnectionAttr, FailUnSupportedAttribute) {
  SQLHENV env_handle;
  SQLHDBC handle;

  EXPECT_EQ(SQL_SUCCESS, SQLAllocEnvHandle(&env_handle));
  EXPECT_EQ(SQL_SUCCESS, SQLAllocConnHandle(env_handle, &handle));
  EXPECT_EQ(SQL_ERROR, SQLSetConnectAttrInternal(handle, SQL_ATTR_ODBC_CURSORS,
                                                 (SQLPOINTER)1, 0));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_DBC, handle));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_ENV, env_handle));
}

TEST(GetConnectionAttr, SuccessNonChar) {
  SQLHENV env_handle;
  SQLHDBC handle;
  SQLUINTEGER val;
  SQLINTEGER str_len;

  EXPECT_EQ(SQL_SUCCESS, SQLAllocEnvHandle(&env_handle));
  EXPECT_EQ(SQL_SUCCESS, SQLAllocConnHandle(env_handle, &handle));
  EXPECT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(handle, SQL_ATTR_ACCESS_MODE,
                                      (SQLPOINTER)SQL_MODE_READ_ONLY, 0));
  EXPECT_EQ(SQL_SUCCESS, SQLGetConnectAttrInternal(handle, SQL_ATTR_ACCESS_MODE,
                                                   &val, 0, &str_len));
  EXPECT_EQ(val, SQL_MODE_READ_ONLY);
  EXPECT_EQ(str_len, sizeof(SQLUINTEGER));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_DBC, handle));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_ENV, env_handle));
}

TEST(GetConnectionAttr, SuccessChar) {
  SQLHENV env_handle;
  SQLHDBC handle;
  SQLINTEGER str_len;

  SQLCHAR buf_in[256] = "test";
  SQLCHAR buf_out[256];

  EXPECT_EQ(SQL_SUCCESS, SQLAllocEnvHandle(&env_handle));
  EXPECT_EQ(SQL_SUCCESS, SQLAllocConnHandle(env_handle, &handle));
  EXPECT_EQ(SQL_SUCCESS, SQLSetConnectAttrInternal(
                             handle, SQL_ATTR_CURRENT_CATALOG, buf_in, 4));
  EXPECT_EQ(SQL_SUCCESS,
            SQLGetConnectAttrInternal(handle, SQL_ATTR_CURRENT_CATALOG, buf_out,
                                      256, &str_len));
  std::string actual(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(actual, "test");
  EXPECT_EQ(str_len, 4);
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_DBC, handle));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_ENV, env_handle));
}

TEST(GetConnectionAttr, FailUnSupportedAttribute) {
  SQLHENV env_handle;
  SQLHDBC handle;
  SQLULEN val;
  SQLINTEGER str_len;

  EXPECT_EQ(SQL_SUCCESS, SQLAllocEnvHandle(&env_handle));
  EXPECT_EQ(SQL_SUCCESS, SQLAllocConnHandle(env_handle, &handle));
  EXPECT_EQ(SQL_ERROR, SQLGetConnectAttrInternal(handle, SQL_ATTR_ODBC_CURSORS,
                                                 &val, 0, &str_len));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_DBC, handle));
  EXPECT_EQ(SQL_SUCCESS, SQLFreeHandleInternal(SQL_HANDLE_ENV, env_handle));
}

TEST(SQLDisconnectInternal, Disconnect) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  DescriptorHandle impl_desc;
  auto* stmt_handle = new StatementHandle(
      &conn_handle, {impl_desc, impl_desc, impl_desc, impl_desc});
  conn_handle.GetStatementHandles().emplace(stmt_handle);
  auto* desc_handle = new DescriptorHandle();
  conn_handle.GetDescriptorHandles().emplace(desc_handle);
  desc_handle->SetConnectionHandle(&conn_handle);

  auto status = SQLDisconnectInternal(&conn_handle);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(conn_handle.GetStatementHandles().empty());
  EXPECT_TRUE(conn_handle.GetDescriptorHandles().empty());
}

TEST(SQLDisconnectInternal, FailInvalidhandle) {
  auto status = SQLDisconnectInternal(nullptr);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLDisconnectInternal, FailNotconnectedhandle) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  auto status = SQLDisconnectInternal(&conn_handle);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_08003(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDisconnectInternal, FailActivetransaction) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  conn_handle.SetTransactionActive(true);

  auto status = SQLDisconnectInternal(&conn_handle);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_25000(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLDisconnectInternal,
     DisconnectClearsSessionAndReconnectRefreshesCatalog) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  Section first_dsn;
  first_dsn["CATALOG"] = "project-a";
  first_dsn["ENABLESESSION"] = "1";
  conn_handle.SetUp(first_dsn, "DsnA");
  conn_handle.SetSessionId("session-a");
  ASSERT_TRUE(conn_handle.IsSessionStarted());

  EXPECT_EQ(SQL_SUCCESS, SQLDisconnectInternal(&conn_handle));
  EXPECT_FALSE(conn_handle.IsConnected());
  EXPECT_FALSE(conn_handle.IsSessionStarted());
  EXPECT_TRUE(conn_handle.GetSessionId().empty());

  Section second_dsn;
  second_dsn["CATALOG"] = "project-b";
  second_dsn["ENABLESESSION"] = "0";
  conn_handle.SetUp(second_dsn, "DsnB");

  SQLCHAR catalog_out[256] = {};
  SQLINTEGER str_len = 0;
  EXPECT_EQ(SQL_SUCCESS, SQLGetConnectAttrInternal(
                             &conn_handle, SQL_ATTR_CURRENT_CATALOG,
                             catalog_out, sizeof(catalog_out), &str_len));
  EXPECT_EQ(std::string(reinterpret_cast<char*>(catalog_out)), "project-b");
  EXPECT_FALSE(conn_handle.IsSessionStarted());
  EXPECT_FALSE(conn_handle.GetDsn().sessions_enabled);
}

TEST(SetConnectionAttr, ResetConnectionClearsStateAndRestoresDefaults) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  Section dsn_section;
  dsn_section["CATALOG"] = "project-a";
  dsn_section["ENABLESESSION"] = "1";
  conn_handle.SetUp(dsn_section, "DsnA");

  SQLCHAR override_catalog[256] = "override-catalog";
  ASSERT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                      override_catalog, SQL_NTS));
  ASSERT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(&conn_handle, SQL_ATTR_AUTOCOMMIT,
                                      (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0));
  conn_handle.SetSessionId("session-a");
  conn_handle.SetTransactionActive(true);

  EXPECT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(&conn_handle, SQL_ATTR_RESET_CONNECTION,
                                      (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0));
  EXPECT_TRUE(conn_handle.IsConnected());
  EXPECT_FALSE(conn_handle.IsSessionStarted());
  EXPECT_FALSE(conn_handle.IsTransactionActive());

  SQLUINTEGER autocommit = 0;
  EXPECT_EQ(SQL_SUCCESS,
            SQLGetConnectAttrInternal(&conn_handle, SQL_ATTR_AUTOCOMMIT,
                                      &autocommit, 0, nullptr));
  EXPECT_EQ(autocommit, static_cast<SQLUINTEGER>(SQL_AUTOCOMMIT_ON));

  SQLCHAR catalog_out[256] = {};
  EXPECT_EQ(SQL_SUCCESS, SQLGetConnectAttrInternal(
                             &conn_handle, SQL_ATTR_CURRENT_CATALOG,
                             catalog_out, sizeof(catalog_out), nullptr));
  EXPECT_EQ(std::string(reinterpret_cast<char*>(catalog_out)), "project-a");

  // Reset also succeeds in disconnected state.
  ConnectionHandle disconnected_handle = CreateConnectionHandle(false);
  ASSERT_EQ(SQL_SUCCESS, SQLSetConnectAttrInternal(
                             &disconnected_handle, SQL_ATTR_ACCESS_MODE,
                             (SQLPOINTER)SQL_MODE_READ_ONLY, 0));
  EXPECT_EQ(SQL_SUCCESS, SQLSetConnectAttrInternal(
                             &disconnected_handle, SQL_ATTR_RESET_CONNECTION,
                             (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0));
  SQLUINTEGER access_mode = 0;
  EXPECT_EQ(SQL_SUCCESS, SQLGetConnectAttrInternal(&disconnected_handle,
                                                   SQL_ATTR_ACCESS_MODE,
                                                   &access_mode, 0, nullptr));
  EXPECT_EQ(access_mode, static_cast<SQLUINTEGER>(SQL_MODE_READ_WRITE));
}

TEST(SetConnectionAttr, ResetConnectionInvalidValueAndGetRejected) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);

  EXPECT_EQ(SQL_ERROR,
            SQLSetConnectAttrInternal(&conn_handle, SQL_ATTR_RESET_CONNECTION,
                                      (SQLPOINTER)2, 0));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY024(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  SQLUINTEGER val = 0;
  EXPECT_EQ(SQL_ERROR,
            SQLGetConnectAttrInternal(&conn_handle, SQL_ATTR_RESET_CONNECTION,
                                      &val, 0, nullptr));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY092(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLConnectInternal, FailInvalidconnectionhandle) {
  auto status = SQLConnectInternal(nullptr, nullptr, 0, nullptr, 0, nullptr, 0);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLConnectInternal, FailInvalidservernamelen) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  auto status = SQLConnectInternal(&conn_handle, ToSqlChar("Test"), -1, nullptr,
                                   0, nullptr, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Invalid server name length",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLConnectInternal, FailInvalidusernamelen) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  auto status = SQLConnectInternal(&conn_handle, nullptr, 0, ToSqlChar("Test"),
                                   -1, nullptr, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Invalid user name length",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLConnectInternal, FailInvalidauthlen) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  auto status = SQLConnectInternal(&conn_handle, nullptr, 0, nullptr, 0,
                                   ToSqlChar("Test"), -1);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Invalid auth string length",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLConnectInternal, FailDsnlessEmptyuser) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  auto status = SQLConnectInternal(&conn_handle, nullptr, 0, ToSqlChar(""),
                                   SQL_NTS, nullptr, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Username cannot be empty for DSN-less usecase",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLConnectInternal, FailDsnlessEmptyauthstring) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  auto status = SQLConnectInternal(&conn_handle, nullptr, 0, ToSqlChar("TEST"),
                                   SQL_NTS, ToSqlChar(""), SQL_NTS);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Auth String cannot be empty for DSN-less usecase",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLConnectInternal, FailDsnlessInvaliduser) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  auto status = SQLConnectInternal(&conn_handle, nullptr, 0, ToSqlChar("TEST"),
                                   SQL_NTS, ToSqlChar("TEST"), SQL_NTS);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Username needs to be an email address",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLDriverConnectInternal, FailInvalidconnectionhandle) {
  SQLCHAR* in_conn_str = ToSqlChar("DSN=SampleDSN");
  SQLCHAR out_conn_str[10] = {0};
  SQLSMALLINT out_conn_str_len;

  auto status = SQLDriverConnectInternal(
      nullptr, nullptr, in_conn_str, SQL_NTS,
      reinterpret_cast<SQLCHAR*>(out_conn_str), sizeof(out_conn_str),
      &out_conn_str_len, SQL_DRIVER_PROMPT);
  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLDriverConnectInternal, FailEmptyconnectionstring) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  SQLCHAR* in_conn_str = ToSqlChar("");
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len;

  auto status = SQLDriverConnectInternal(
      &conn_handle, nullptr, in_conn_str, SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(status, SQL_ERROR);
}

TEST(SQLDriverConnectInternal, FailDsnnotfound) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  std::string conn_str = "DSN=NON_EXISTENT_DSN";
  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len;

  auto status = SQLDriverConnectInternal(
      &conn_handle, nullptr, in_conn_str, SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_COMPLETE);
  EXPECT_EQ(status, SQL_ERROR);
}

TEST(SQLDriverConnectInternal, FailDsnanddrivernotfound) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  SQLCHAR* in_conn_str = ToSqlChar("");
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len;

  auto status = SQLDriverConnectInternal(
      &conn_handle, nullptr, in_conn_str, SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);

  EXPECT_EQ(status, SQL_ERROR);
}

TEST(SQLDriverConnectInternal, DialogFailed) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  SQLCHAR* in_conn_str = ToSqlChar("");
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len;

  auto status = SQLDriverConnectInternal(
      &conn_handle, nullptr, in_conn_str, SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_COMPLETE_REQUIRED);
  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(SQLStates::k_IM008(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Dialog failed",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

namespace {

struct ScopedTraceState {
  std::filesystem::path dir;
  explicit ScopedTraceState(std::string const& prefix) {
    (void)GetTraceOptsFile();
    auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    std::error_code ec;
    dir = std::filesystem::temp_directory_path(ec) / (prefix + "_" + suffix);
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
  }
  ~ScopedTraceState() {
    TraceOptions::ResetForTesting();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }
};

#ifndef _WIN32
struct ScopedOdbcIniGuard {
  absl::optional<std::string> orig_value;
  std::filesystem::path temp_dir;
  ScopedOdbcIniGuard(std::filesystem::path dir, std::string const& ini_path)
      : orig_value(google::cloud::internal::GetEnv("ODBCINI")),
        temp_dir(std::move(dir)) {
    google::cloud::odbc_bigquery_client_interface::SetEnv("ODBCINI", ini_path);
  }
  ~ScopedOdbcIniGuard() {
    if (orig_value) {
      google::cloud::odbc_bigquery_client_interface::SetEnv("ODBCINI",
                                                            *orig_value);
    } else {
      google::cloud::odbc_bigquery_client_interface::UnsetEnv("ODBCINI");
    }
    if (!temp_dir.empty()) {
      std::error_code ec;
      std::filesystem::remove_all(temp_dir, ec);
    }
  }
};
#endif  // !_WIN32

}  // namespace

TEST(SQLDriverConnectInternal, IgnoresConnStrTraceOptionsByDefault) {
  ScopedTraceState state("bq_odbc_conn_ignore_trace");

  auto default_sections = std::make_shared<Sections>(
      Sections{{"Driver", {{kAllowConnectionStringTraceOptions, "0"}}}});
  ASSERT_TRUE(TraceOptions::CreateTraceOptionsFile(default_sections).Ok());
  UpdateTraceOption(0, std::string{}, kDefaultLogFileSizeKb,
                    kDefaultLogFileCount, kDefaultMaxThreads);

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  std::string conn_str = "Driver=" + kExistingDriver +
                         ";LogLevel=3;LogPath=" + state.dir.string() +
                         ";LogFileSize=123;LogFileCount=7;MaxThreads=99;"
                         "OAuthMechanism=0;KeyFilePath=/nonexistent;"
                         "Catalog=dummy;";
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  SQLRETURN status = SQLDriverConnectInternal(
      &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(conn_handle.GetDsn().catalog, "dummy");
  // MaxThreads is uncoupled from AllowConnectionStringTraceOptions and clamped
  // to kMaxThreadsUpperBound.
  EXPECT_EQ(conn_handle.GetDsn().max_threads, kMaxThreadsUpperBound);

  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_FALSE(opts->logging_enabled);
    EXPECT_EQ(opts->log_level, 0);
    EXPECT_NE(opts->log_path, state.dir.string());
    EXPECT_EQ(opts->max_file_size, kDefaultLogFileSizeKb);
    EXPECT_EQ(opts->max_file_count, kDefaultLogFileCount);
    EXPECT_EQ(opts->max_threads, kMaxThreadsUpperBound);
  }
  std::error_code ec;
  EXPECT_TRUE(std::filesystem::is_empty(state.dir, ec));
  EXPECT_FALSE(ec);
}

TEST(SQLDriverConnectInternal,
     ConnStrMaxThreadsAppliesWithoutAllowTraceOptions) {
  ScopedTraceState state("bq_odbc_conn_max_threads");

  auto default_sections = std::make_shared<Sections>(
      Sections{{"Driver", {{kAllowConnectionStringTraceOptions, "0"}}}});
  ASSERT_TRUE(TraceOptions::CreateTraceOptionsFile(default_sections).Ok());

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  std::string conn_str = "Driver=" + kExistingDriver +
                         ";MaxThreads=16;OAuthMechanism=0;"
                         "KeyFilePath=/nonexistent;Catalog=dummy;";
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  SQLRETURN status = SQLDriverConnectInternal(
      &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(conn_handle.GetDsn().max_threads, 16U);

  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_FALSE(opts->logging_enabled);
    EXPECT_EQ(opts->log_level, 0);
    EXPECT_EQ(opts->max_threads, 16U);
  }
}

TEST(SQLDriverConnectInternal, AllowsConnStrTraceOptionsWhenOptedIn) {
  ScopedTraceState state("bq_odbc_conn_allow_trace");

  auto enabled_sections = std::make_shared<Sections>(
      Sections{{"Driver", {{kAllowConnectionStringTraceOptions, "1"}}}});
  ASSERT_TRUE(TraceOptions::CreateTraceOptionsFile(enabled_sections).Ok());

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  std::string conn_str = "Driver=" + kExistingDriver +
                         ";LogLevel=3;LogPath=" + state.dir.string() +
                         ";LogFileSize=123;LogFileCount=7;"
                         "OAuthMechanism=0;KeyFilePath=/nonexistent;"
                         "Catalog=dummy;";
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  SQLRETURN status = SQLDriverConnectInternal(
      &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(conn_handle.GetDsn().catalog, "dummy");
  EXPECT_EQ(conn_handle.GetDsn().max_threads, kDefaultMaxThreads);

  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_TRUE(opts->logging_enabled);
    EXPECT_EQ(opts->log_level, 3);
    EXPECT_EQ(opts->log_path, state.dir.string());
    EXPECT_EQ(opts->max_file_size, 123);
    EXPECT_EQ(opts->max_file_count, 7);
  }
  std::error_code ec;
  EXPECT_FALSE(std::filesystem::is_empty(state.dir, ec));
  EXPECT_FALSE(ec);
}

TEST(SQLDriverConnectInternal, MalformedNumericTraceOptionsDoNotThrow) {
  ScopedTraceState state("bq_odbc_conn_malformed_trace");

  auto enabled_sections = std::make_shared<Sections>(
      Sections{{"Driver", {{kAllowConnectionStringTraceOptions, "1"}}}});
  ASSERT_TRUE(TraceOptions::CreateTraceOptionsFile(enabled_sections).Ok());

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  std::string conn_str = "Driver=" + kExistingDriver +
                         ";LogLevel=not_a_number;LogFileSize=xyz;"
                         "LogFileCount=-5;MaxThreads=abc;OAuthMechanism=0;"
                         "KeyFilePath=/nonexistent;Catalog=dummy;";
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  EXPECT_NO_THROW(SQLDriverConnectInternal(
      &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT));

  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_FALSE(opts->logging_enabled);
    EXPECT_EQ(opts->log_level, 0);
    EXPECT_EQ(opts->max_file_size, kDefaultLogFileSizeKb);
    EXPECT_EQ(opts->max_file_count, kDefaultLogFileCount);
    EXPECT_EQ(opts->max_threads, kDefaultMaxThreads);
  }
  EXPECT_EQ(conn_handle.GetDsn().max_threads, kDefaultMaxThreads);
}

#ifndef _WIN32
TEST(SQLDriverConnectInternal, DsnTraceOptionsApplyWithoutConnStrOverride) {
  ScopedTraceState state("bq_odbc_dsn_trace");
  std::error_code ec;
  auto const dsn_log_dir = state.dir / "dsn_logs";
  auto const conn_str_log_dir = state.dir / "conn_str_logs";
  ASSERT_TRUE(std::filesystem::create_directories(dsn_log_dir, ec));
  ASSERT_TRUE(std::filesystem::create_directories(conn_str_log_dir, ec));

  auto const odbc_ini = state.dir / "odbc.ini";
  {
    std::ofstream ofs(odbc_ini);
    ASSERT_TRUE(ofs.is_open());
    ofs << "[TestTraceDsn]\n"
        << "LogLevel=3\n"
        << "LogPath=" << dsn_log_dir.string() << "\n"
        << "LogFileSize=256\n"
        << "LogFileCount=9\n"
        << "OAuthMechanism=0\n"
        << "KeyFilePath=/nonexistent\n"
        << "Catalog=dummy\n";
  }

  ScopedOdbcIniGuard odbcini_guard({}, odbc_ini.string());
  auto default_sections = std::make_shared<Sections>(
      Sections{{"Driver", {{kAllowConnectionStringTraceOptions, "0"}}}});
  ASSERT_TRUE(TraceOptions::CreateTraceOptionsFile(default_sections).Ok());

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  std::string conn_str =
      "DSN=TestTraceDsn;LogLevel=0;LogPath=" + conn_str_log_dir.string() +
      ";LogFileSize=999;LogFileCount=2;";
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  SQLRETURN status = SQLDriverConnectInternal(
      &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(conn_handle.GetDsn().catalog, "dummy");
  EXPECT_EQ(conn_handle.GetDsn().max_threads, kDefaultMaxThreads);

  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_TRUE(opts->logging_enabled);
    EXPECT_EQ(opts->log_level, 3);
    EXPECT_EQ(opts->log_path, dsn_log_dir.string());
    EXPECT_EQ(opts->max_file_size, 256);
    EXPECT_EQ(opts->max_file_count, 9);
  }
  EXPECT_FALSE(std::filesystem::is_empty(dsn_log_dir, ec));
  EXPECT_FALSE(ec);
  EXPECT_TRUE(std::filesystem::is_empty(conn_str_log_dir, ec));
  EXPECT_FALSE(ec);
}

TEST(SQLDriverConnectInternal,
     DsnSkipHtapiArrowValidationPreservedAndNotOverriddenByConnStr) {
  auto temp_dir = std::filesystem::temp_directory_path() /
                  "bq_odbc_skip_htapi_arrow_validation_driver_connect_test";
  std::error_code ec;
  std::filesystem::remove_all(temp_dir, ec);
  ASSERT_TRUE(std::filesystem::create_directories(temp_dir, ec));
  auto const odbc_ini = temp_dir / "odbc.ini";
  {
    std::ofstream ofs(odbc_ini);
    ASSERT_TRUE(ofs.is_open());
    ofs << "[CustomPscDefaultDsn]\n"
        << "PrivateServiceConnectUris=READ_API=custom-psc.corp.internal:443\n"
        << "OAuthMechanism=0\n"
        << "KeyFilePath=/nonexistent\n"
        << "Catalog=dummy\n"
        << "[CustomPscOptOutDsn]\n"
        << "PrivateServiceConnectUris=READ_API=custom-psc.corp.internal:443\n"
        << "SkipHtapiArrowValidation=1\n"
        << "OAuthMechanism=0\n"
        << "KeyFilePath=/nonexistent\n"
        << "Catalog=dummy\n";
  }
  ScopedOdbcIniGuard odbcini_guard(temp_dir, odbc_ini.string());

  // Connection string cannot inject SkipHtapiArrowValidation=1 onto a DSN.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DSN=CustomPscDefaultDsn;SkipHtapiArrowValidation=1;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;

    SQLRETURN status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    EXPECT_FALSE(conn_handle.GetDsn().skip_htapi_arrow_validation);
    EXPECT_TRUE(conn_handle.ShouldValidateHtapiArrowBatches());
  }

  // DSN-configured SkipHtapiArrowValidation=1 is honored and cannot be
  // overridden by a connection-string attribute.
  for (std::string const& conn_str :
       {"DSN=CustomPscOptOutDsn;",
        "DSN=CustomPscOptOutDsn;SkipHtapiArrowValidation=0;"}) {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;

    SQLRETURN status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    EXPECT_TRUE(conn_handle.GetDsn().skip_htapi_arrow_validation);
    EXPECT_FALSE(conn_handle.ShouldValidateHtapiArrowBatches());
  }
}

TEST(SQLBrowseConnectInternal,
     RejectsConnStrSkipHtapiArrowValidationAndPreservesDsn) {
  auto temp_dir = std::filesystem::temp_directory_path() /
                  "bq_odbc_skip_htapi_arrow_validation_browse_connect_test";
  std::error_code ec;
  std::filesystem::remove_all(temp_dir, ec);
  ASSERT_TRUE(std::filesystem::create_directories(temp_dir, ec));
  auto const odbc_ini = temp_dir / "odbc.ini";
  {
    std::ofstream ofs(odbc_ini);
    ASSERT_TRUE(ofs.is_open());
    ofs << "[BrowseCustomPscDefaultDsn]\n"
        << "PrivateServiceConnectUris=READ_API=custom-psc.corp.internal:443\n"
        << "[BrowseCustomPscOptOutDsn]\n"
        << "PrivateServiceConnectUris=READ_API=custom-psc.corp.internal:443\n"
        << "SkipHtapiArrowValidation=1\n";
  }
  ScopedOdbcIniGuard odbcini_guard(temp_dir, odbc_ini.string());

  // Connection string cannot disable HTAPI Arrow validation via
  // SQLBrowseConnect and continues to be rejected as a non-requested attribute.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DSN=BrowseCustomPscDefaultDsn;skiphtapiarrowvalidation=true;";
    SQLCHAR out_conn_str[1024] = {0};
    SQLSMALLINT out_conn_str_len = 0;

    SQLRETURN status = SQLBrowseConnectInternal(
        &conn_handle, ToSqlChar(conn_str.c_str()),
        static_cast<SQLSMALLINT>(conn_str.size()), out_conn_str,
        sizeof(out_conn_str), &out_conn_str_len);
    EXPECT_EQ(status, SQL_ERROR);
    EXPECT_FALSE(conn_handle.GetDsn().skip_htapi_arrow_validation);
  }

  // DSN-configured SkipHtapiArrowValidation=1 is preserved via
  // SQLBrowseConnect.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str = "DSN=BrowseCustomPscOptOutDsn;";
    SQLCHAR out_conn_str[1024] = {0};
    SQLSMALLINT out_conn_str_len = 0;

    SQLRETURN status = SQLBrowseConnectInternal(
        &conn_handle, ToSqlChar(conn_str.c_str()),
        static_cast<SQLSMALLINT>(conn_str.size()), out_conn_str,
        sizeof(out_conn_str), &out_conn_str_len);
    EXPECT_EQ(status, SQL_NEED_DATA);
    EXPECT_TRUE(conn_handle.GetDsn().skip_htapi_arrow_validation);
    EXPECT_FALSE(conn_handle.ShouldValidateHtapiArrowBatches());
  }
}
#endif  // !_WIN32

TEST(SQLDriverConnectInternal, IgnoresConnStrSkipHtapiArrowValidation) {
  for (std::string const& conn_str :
       {"Driver=" + kExistingDriver +
            ";PrivateServiceConnectUris=READ_API=custom-psc.corp.internal:443;"
            "SkipHtapiArrowValidation=1;OAuthMechanism=0;"
            "KeyFilePath=/nonexistent;Catalog=dummy;",
        "Driver=" + kExistingDriver +
            ";PrivateServiceConnectUris=READ_API=custom-psc.corp.internal:443;"
            "skiphtapiarrowvalidation=true;OAuthMechanism=0;"
            "KeyFilePath=/nonexistent;Catalog=dummy;",
        "Driver=" + kExistingDriver +
            ";UniverseDomain=tpc.example.com;SKIPHTAPIARROWVALIDATION=1;"
            "OAuthMechanism=0;KeyFilePath=/nonexistent;Catalog=dummy;"}) {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;

    SQLRETURN status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    EXPECT_FALSE(conn_handle.GetDsn().skip_htapi_arrow_validation)
        << "conn_str=" << conn_str;
    EXPECT_TRUE(conn_handle.ShouldValidateHtapiArrowBatches())
        << "conn_str=" << conn_str;
  }
}

TEST(SQLBrowseConnectInternal, FailInvalidconnectionhandle) {
  auto status =
      SQLBrowseConnectInternal(nullptr, nullptr, NULL, nullptr, 0, nullptr);
  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLBrowseConnectInternal, FailInvalidconnectionstring) {
  std::string const conn_str = "InvalidString";

  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLCHAR out_conn_str[1024] = {0};
  SQLSMALLINT out_conn_str_len;

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  SQLRETURN result = SQLBrowseConnectInternal(
      &conn_handle, in_conn_str, sizeof(in_conn_str) - 1, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len);

  EXPECT_EQ(result, SQL_ERROR);
}

TEST(ConnectionRedaction, BrowseConnectRedactsCredentialsInLogs) {
  std::string const conn_str =
      "DRIVER=" + kExistingDriver +
      ";Catalog=bigquery-devtools-drivers;ProxyPwd=BROWSE_PROXY_SECRET;";
  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLCHAR out_conn_str[1024] = {0};
  SQLSMALLINT out_conn_str_len = 0;
  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  google::cloud::odbc_testing_utils::ScopedLogCapture capture;
  auto const status =
      SQLBrowseConnectInternal(&conn_handle, in_conn_str, SQL_NTS, out_conn_str,
                               sizeof(out_conn_str), &out_conn_str_len);
  EXPECT_TRUE(status == SQL_NEED_DATA || status == SQL_ERROR);
  auto const logs = capture.JoinedMessages();
  EXPECT_NE(logs.find("SQLBrowseConnect:: Connection string params:: "
                      "PROXYPWD : ****"),
            std::string::npos);
  EXPECT_EQ(logs.find("BROWSE_PROXY_SECRET"), std::string::npos);
}

TEST(SQLBrowseConnectInternal, FailMissingrequiredattribute) {
  std::string const conn_str =
      "DRIVER=" + kExistingDriver + ";Catalog=bigquery-devtools-drivers;";

  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLSMALLINT conn_str_len = strlen(reinterpret_cast<char*>(in_conn_str));
  SQLCHAR out_conn_str[1024] = {0};
  SQLSMALLINT out_conn_str_len;

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  auto status =
      SQLBrowseConnectInternal(&conn_handle, in_conn_str, conn_str_len,
                               reinterpret_cast<SQLCHAR*>(out_conn_str),
                               sizeof(out_conn_str), &out_conn_str_len);

  EXPECT_EQ(SQL_NEED_DATA, status);

  std::string res_out_conn_str(reinterpret_cast<char const*>(out_conn_str));
  EXPECT_EQ(res_out_conn_str, "OAuthMechanism:OAuthMechanism=?;");
}

TEST(SQLBrowseConnectInternal, FailNonrequestedattributeinconnstr) {
  std::string conn_str =
      "DRIVER=" + kExistingDriver + ";Catalog=bigquery-devtools-drivers;";

  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLSMALLINT conn_str_len = strlen(reinterpret_cast<char*>(in_conn_str));
  SQLCHAR out_conn_str[1024] = {0};
  SQLSMALLINT out_conn_str_len;

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  auto status =
      SQLBrowseConnectInternal(&conn_handle, in_conn_str, conn_str_len,
                               reinterpret_cast<SQLCHAR*>(out_conn_str),
                               sizeof(out_conn_str), &out_conn_str_len);

  std::string res_out_conn_str(reinterpret_cast<char const*>(out_conn_str));
  EXPECT_EQ(SQL_NEED_DATA, status);

  EXPECT_EQ(conn_handle.GetDsn().driver, kExistingDriver);
  EXPECT_EQ(conn_handle.GetDsn().catalog, "bigquery-devtools-drivers");
  EXPECT_EQ(res_out_conn_str, "OAuthMechanism:OAuthMechanism=?;");

  // connection string with an extra attribute `AllowLargeResults`
  conn_str = "OAuthMechanism=0;AllowLargeResults=0;";
  in_conn_str = ToSqlChar(conn_str.c_str());
  conn_str_len = strlen(reinterpret_cast<char*>(in_conn_str));

  status = SQLBrowseConnectInternal(&conn_handle, in_conn_str, conn_str_len,
                                    reinterpret_cast<SQLCHAR*>(out_conn_str),
                                    sizeof(out_conn_str), &out_conn_str_len);

  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(SQLStates::k_HY000(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(
      "Connection Error: Non Requested connection attribute "
      "'ALLOWLARGERESULTS' "
      "in "
      "ConnectionString",
      conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLBrowseConnectInternal, FailConnectionattributealreadypresent) {
  std::string conn_str = "driver=" + kExistingDriver + ";OAuthMechanism=0;";

  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLSMALLINT conn_str_len = strlen(reinterpret_cast<char*>(in_conn_str));
  SQLCHAR out_conn_str[1024] = {0};
  SQLSMALLINT out_conn_str_len;

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  auto status =
      SQLBrowseConnectInternal(&conn_handle, in_conn_str, conn_str_len,
                               reinterpret_cast<SQLCHAR*>(out_conn_str),
                               sizeof(out_conn_str), &out_conn_str_len);

  std::string res_out_conn_str(reinterpret_cast<char const*>(out_conn_str));
  EXPECT_EQ(SQL_NEED_DATA, status);

  EXPECT_EQ(conn_handle.GetDsn().driver, kExistingDriver);
  EXPECT_EQ(conn_handle.GetDsn().o_auth_mechanism, "0");
  EXPECT_EQ(res_out_conn_str, "Catalog:Catalog=?;KeyFilePath:KeyFilePath=?;");

  conn_str =
      "Catalog=bigquery-devtools-drivers;KeyFilePath=/path/to/"
      "file;driver=" +
      kExistingDriver;
  in_conn_str = ToSqlChar(conn_str.c_str());
  conn_str_len = strlen(reinterpret_cast<char*>(in_conn_str));

  status = SQLBrowseConnectInternal(&conn_handle, in_conn_str, conn_str_len,
                                    reinterpret_cast<SQLCHAR*>(out_conn_str),
                                    sizeof(out_conn_str), &out_conn_str_len);

  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(SQLStates::k_HY000(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ("Connection Error: Connection Attribute 'DRIVER' already found!",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
}

TEST(SQLDriverConnectInternal, BracedValueAndCaseVariantsPreserveFirstKey) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  std::string conn_str =
      "DRIVER={Google BigQuery ODBC Driver};"
      "PrivateServiceConnectUris=BIGQUERY=good.example.com:443;"
      "Catalog=good-proj;"
      "DefaultDataset={ds;privateServiceConnectUris=BIGQUERY=127.0.0.1:8443;"
      "catalog=evil-proj};"
      "catalog=later-proj;"
      "OAuthMechanism=4;";
  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  // OAuthMechanism=4 without BYOID/KeyFilePath fails validation immediately
  // after SetUp(), without performing network calls.
  auto status = SQLDriverConnectInternal(
      &conn_handle, nullptr, in_conn_str, SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(conn_handle.GetDsn().psc, "BIGQUERY=good.example.com:443");
  EXPECT_EQ(conn_handle.GetDsn().catalog, "good-proj");
  EXPECT_EQ(conn_handle.GetDsn().default_dataset,
            "ds;privateServiceConnectUris=BIGQUERY=127.0.0.1:8443;"
            "catalog=evil-proj");
  EXPECT_EQ(conn_handle.GetDsn().o_auth_mechanism, "4");
}

#ifndef _WIN32
TEST(SQLBrowseConnectInternal, ConnectionStringOverridesDsnCaseInsensitively) {
  auto temp_dir = std::filesystem::temp_directory_path() /
                  "odbc_browse_connect_dsn_override_test";
  std::filesystem::create_directories(temp_dir);
  auto ini_file = temp_dir / "odbc.ini";
  {
    std::ofstream out(ini_file);
    out << "[BrowseOverrideDsn]\n"
        << "Catalog=dsn-catalog\n"
        << "DefaultDataset=\n";
  }
  ScopedOdbcIniGuard guard(temp_dir, ini_file.string());

  std::string conn_str =
      "DSN=BrowseOverrideDsn;Catalog=conn-catalog;DefaultDataset=conn-ds;";
  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  auto conn_str_len = static_cast<SQLSMALLINT>(conn_str.size());
  SQLCHAR out_conn_str[1024] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  auto status = SQLBrowseConnectInternal(
      &conn_handle, in_conn_str, conn_str_len, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len);

  EXPECT_EQ(status, SQL_NEED_DATA);
  EXPECT_EQ(conn_handle.GetDsn().catalog, "conn-catalog");
  EXPECT_EQ(conn_handle.GetDsn().default_dataset, "conn-ds");
}

TEST(SQLDriverConnectInternal,
     ConnectionStringOverridesDsnIncludingEmptyEntries) {
  auto temp_dir = std::filesystem::temp_directory_path() /
                  "odbc_driver_connect_dsn_override_test";
  std::filesystem::create_directories(temp_dir);
  auto ini_file = temp_dir / "odbc.ini";
  {
    std::ofstream out(ini_file);
    out << "[DriverOverrideDsn]\n"
        << "Catalog=\n"
        << "DefaultDataset=dsn-ds\n"
        << "OAuthMechanism=4\n";
  }
  ScopedOdbcIniGuard guard(temp_dir, ini_file.string());

  std::string conn_str =
      "DSN=DriverOverrideDsn;Catalog=conn-catalog;DefaultDataset=conn-ds;"
      "catalog=smuggled-catalog;";
  SQLCHAR* in_conn_str = ToSqlChar(conn_str.c_str());
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  auto status = SQLDriverConnectInternal(
      &conn_handle, nullptr, in_conn_str, SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);

  EXPECT_EQ(status, SQL_ERROR);
  EXPECT_EQ(conn_handle.GetDsn().catalog, "conn-catalog");
  EXPECT_EQ(conn_handle.GetDsn().default_dataset, "conn-ds");
  EXPECT_EQ(conn_handle.GetDsn().o_auth_mechanism, "4");
}

namespace {

struct ScopedEnvVarGuard {
  std::string name;
  absl::optional<std::string> orig_value;
  ScopedEnvVarGuard(std::string env_name, std::string const& new_value)
      : name(std::move(env_name)),
        orig_value(google::cloud::internal::GetEnv(name.c_str())) {
    google::cloud::odbc_bigquery_client_interface::SetEnv(name.c_str(),
                                                          new_value);
  }
  ~ScopedEnvVarGuard() {
    if (orig_value) {
      google::cloud::odbc_bigquery_client_interface::SetEnv(name.c_str(),
                                                            *orig_value);
    } else {
      google::cloud::odbc_bigquery_client_interface::UnsetEnv(name.c_str());
    }
  }
};

}  // namespace

TEST(SQLDriverConnectInternal, HostPolicyDsnOnlyBlocksInlineByoidAndOverrides) {
  auto temp_dir =
      std::filesystem::temp_directory_path() / "odbc_byoid_dsn_only_test";
  std::filesystem::create_directories(temp_dir);
  auto odbc_ini = temp_dir / "odbc.ini";
  auto driver_ini = temp_dir / "googlebigqueryodbc.ini";
  {
    std::ofstream out(odbc_ini);
    out << "[ByoidDsn]\n"
        << "Catalog=dsn-catalog\n"
        << "OAuthMechanism=4\n"
        << "BYOID_AudienceUrl=//iam.googleapis.com/test\n"
        << "BYOID_CredentialSource=not-valid-json\n"
        << "\n"
        << "[TpcByoidDsn]\n"
        << "Catalog=dsn-catalog\n"
        << "OAuthMechanism=4\n"
        << "UniverseDomain=tpc.example.com\n"
        << "BYOID_AudienceUrl=//iam.googleapis.com/test\n"
        << "BYOID_CredentialSource=not-valid-json\n";
  }
  {
    std::ofstream out(driver_ini);
    out << "[Driver]\n"
        << "BYOIDPolicy=dsn_only\n";
  }
  ScopedOdbcIniGuard odbc_guard(temp_dir, odbc_ini.string());
  ScopedEnvVarGuard driver_ini_guard("GOOGLEBIGQUERYODBCINI",
                                     driver_ini.string());

  // 1. Inline BYOID in connection string is blocked even with BYOIDPolicy=allow
  //    smuggled in the connection string.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=4;"
        "BYOIDPolicy=allow;BYOID_AudienceUrl=//iam.googleapis.com/test;"
        "BYOID_CredentialSource={{\"file\":\"/tmp/tok\"}};";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "restricted to DSN configuration"),
              std::string::npos);
  }

  // 2. Overriding a BYOID attribute on a DSN via connection string is blocked.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DSN=ByoidDsn;BYOID_TokenUrl=https://evil.example/token;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "restricted to DSN configuration"),
              std::string::npos);
  }

  // 3. Overriding UniverseDomain, EnableGCD, or
  //    ServiceAccountImpersonationEmail on a BYOID DSN via connection string
  //    is blocked under dsn_only.
  for (std::string const& conn_str : {
           std::string("DSN=ByoidDsn;UniverseDomain=attacker.example;"),
           std::string("DSN=TpcByoidDsn;UniverseDomain={ };"),
           std::string("DSN=ByoidDsn;EnableGCD=1;"),
           std::string("DSN=ByoidDsn;EnableGCD=0;"),
           std::string("DSN=ByoidDsn;ServiceAccountImpersonationEmail="
                       "target-sa@proj.iam.gserviceaccount.com;"),
       }) {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR) << conn_str;
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty())
        << conn_str;
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000())
        << conn_str;
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "restricted to DSN configuration"),
              std::string::npos)
        << conn_str;
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "UniverseDomain"),
              std::string::npos)
        << conn_str;
  }

  // 3b. Empty connection-string values (e.g. UniverseDomain=;) are dropped by
  //     ParseConnectionString, so they cannot clear a DSN's UniverseDomain
  //     back to googleapis.com.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str = "DSN=TpcByoidDsn;UniverseDomain=;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDsn().universe_domain, "tpc.example.com");
    EXPECT_EQ(conn_handle.GetDsn().byoid_token_url,
              "https://sts.tpc.example.com/v1/token");
  }

  // 4. Pure DSN-based BYOID passes the host policy check and proceeds to
  //    BYOID JSON validation (proving it was not blocked by host policy).
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str = "DSN=ByoidDsn;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "BYOID_CREDENTIALSOURCE is not a valid JSON"),
              std::string::npos);
  }

  // 5. TPC BYOID DSN with UniverseDomain configured in odbc.ini (not in the
  //    connection string) passes host policy and derives the TPC STS token URL.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str = "DSN=TpcByoidDsn;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "BYOID_CREDENTIALSOURCE is not a valid JSON"),
              std::string::npos);
    EXPECT_EQ(conn_handle.GetDsn().byoid_token_url,
              "https://sts.tpc.example.com/v1/token");
  }

  // 6. Non-BYOID connection with UniverseDomain in the connection string is
  //    unaffected by BYOIDPolicy=dsn_only.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=0;"
        "KeyFilePath=/nonexistent/service_account_key.json;"
        "UniverseDomain=tpc.example.com;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "Could not open Service Account key file"),
              std::string::npos);
  }
}

TEST(SQLDriverConnectInternal, HostPolicyAllowPermitsUniverseDomainWithByoid) {
  auto temp_dir =
      std::filesystem::temp_directory_path() / "odbc_byoid_allow_universe_test";
  std::filesystem::create_directories(temp_dir);
  auto driver_ini = temp_dir / "googlebigqueryodbc.ini";
  {
    std::ofstream out(driver_ini);
    out << "[Driver]\n"
        << "BYOIDPolicy=allow\n";
  }
  ScopedOdbcIniGuard odbc_guard(temp_dir, (temp_dir / "odbc.ini").string());
  ScopedEnvVarGuard driver_ini_guard("GOOGLEBIGQUERYODBCINI",
                                     driver_ini.string());

  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  std::string conn_str =
      "DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=4;"
      "UniverseDomain=tpc.example.com;"
      "BYOID_AudienceUrl=//iam.googleapis.com/test;"
      "BYOID_CredentialSource=not-valid-json;";
  SQLCHAR out_conn_str[256] = {0};
  SQLSMALLINT out_conn_str_len = 0;
  auto status = SQLDriverConnectInternal(
      &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS, out_conn_str,
      sizeof(out_conn_str), &out_conn_str_len, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(status, SQL_ERROR);
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
            SQLStates::k_HY000());
  EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                "BYOID_CREDENTIALSOURCE is not a valid JSON"),
            std::string::npos);
  EXPECT_EQ(conn_handle.GetDsn().byoid_token_url,
            "https://sts.tpc.example.com/v1/token");
}

TEST(SQLDriverConnectInternal, HostPolicyDisabledBlocksAllByoidIncludingDsn) {
  auto temp_dir =
      std::filesystem::temp_directory_path() / "odbc_byoid_disabled_test";
  std::filesystem::create_directories(temp_dir);
  auto odbc_ini = temp_dir / "odbc.ini";
  {
    std::ofstream out(odbc_ini);
    out << "[ByoidDsn]\n"
        << "Catalog=dsn-catalog\n"
        << "OAuthMechanism=4\n"
        << "BYOID_AudienceUrl=//iam.googleapis.com/test\n"
        << "BYOID_CredentialSource={\"file\":\"/tmp/tok\"}\n";
  }
  ScopedOdbcIniGuard odbc_guard(temp_dir, odbc_ini.string());
  ScopedEnvVarGuard env_guard("GOOGLE_BIGQUERY_ODBC_BYOID_POLICY", "disabled");

  // SQLDriverConnect with DSN-configured BYOID is blocked.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str = "DSN=ByoidDsn;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "disabled by host administrator policy"),
              std::string::npos);
  }

  // SQLConnect with DSN-configured BYOID is also blocked.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string dsn = "ByoidDsn";
    auto status = SQLConnectInternal(&conn_handle, ToSqlChar(dsn.c_str()),
                                     SQL_NTS, nullptr, 0, nullptr, 0);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "disabled by host administrator policy"),
              std::string::npos);
  }

  // SQLBrowseConnect with inline BYOID is also blocked.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=4;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLBrowseConnectInternal(
        &conn_handle, ToSqlChar(conn_str.c_str()),
        static_cast<SQLSMALLINT>(conn_str.size()), out_conn_str,
        sizeof(out_conn_str), &out_conn_str_len);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "disabled by host administrator policy"),
              std::string::npos);
  }
}

TEST(SQLDriverConnectInternal,
     DirectoryDriverIniFailsClosedForByoidWithoutAffectingNonByoid) {
  auto temp_dir =
      std::filesystem::temp_directory_path() / "odbc_byoid_dir_ini_test";
  std::filesystem::create_directories(temp_dir);
  ScopedOdbcIniGuard dir_guard(temp_dir, (temp_dir / "odbc.ini").string());
  // Point GOOGLEBIGQUERYODBCINI at a directory rather than a regular file.
  ScopedEnvVarGuard driver_ini_guard("GOOGLEBIGQUERYODBCINI",
                                     temp_dir.string());

  // 1. BYOID connection fails closed to disabled without throwing badbit.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=4;"
        "BYOID_AudienceUrl=//iam.googleapis.com/test;"
        "BYOID_CredentialSource={{\"file\":\"/tmp/tok\"}};";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "disabled by host administrator policy"),
              std::string::npos);
  }

  // 2. Non-BYOID connection skips BYOID host policy lookup and proceeds
  //    normally to credential loading (failing on the nonexistent key file).
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=0;"
        "KeyFilePath=/nonexistent/service_account_key.json;";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    auto status = SQLDriverConnectInternal(
        &conn_handle, nullptr, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "Could not open Service Account key file"),
              std::string::npos);
  }
}
#endif  // !_WIN32

namespace {
class ScopedEnvAndDbc {
 public:
  ScopedEnvAndDbc() = default;
  ScopedEnvAndDbc(ScopedEnvAndDbc const&) = delete;
  ScopedEnvAndDbc& operator=(ScopedEnvAndDbc const&) = delete;
  ~ScopedEnvAndDbc() {
    if (dbc_ != SQL_NULL_HDBC) {
      ::SQLFreeHandle(SQL_HANDLE_DBC, dbc_);
    }
    if (env_ != SQL_NULL_HENV) {
      ::SQLFreeHandle(SQL_HANDLE_ENV, env_);
    }
  }

  void Allocate() {
    using google::cloud::odbc_bq_driver_internal::ToSqlPointer;
    ASSERT_EQ(::SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env_),
              SQL_SUCCESS);
    ASSERT_EQ(::SQLSetEnvAttr(env_, SQL_ATTR_ODBC_VERSION,
                              ToSqlPointer(SQL_OV_ODBC3), 0),
              SQL_SUCCESS);
    ASSERT_EQ(::SQLAllocHandle(SQL_HANDLE_DBC, env_, &dbc_), SQL_SUCCESS);
  }

  [[nodiscard]] SQLHDBC dbc() const { return dbc_; }

 private:
  SQLHENV env_ = SQL_NULL_HENV;
  SQLHDBC dbc_ = SQL_NULL_HDBC;
};

std::vector<uint8_t> MakeWireWideBuffer(std::wstring const& wstr,
                                        bool null_terminate = true) {
  size_t const wire_sz =
      google::cloud::odbc_bq_driver_internal::WireWcharSize();
  size_t const units = wstr.size() + (null_terminate ? 1 : 0);
  std::vector<uint8_t> buf(units * wire_sz, 0);
  if (!buf.empty()) {
    google::cloud::odbc_bq_driver_internal::WriteWideToWireBuffer(
        wstr, buf.data(), wstr.size(), null_terminate);
  }
  return buf;
}

#ifndef _WIN32
class ScopedWireEncoding {
 public:
  explicit ScopedWireEncoding(std::string const& enc) {
    // Ensure one-time driver config loading from $GOOGLEBIGQUERYODBCINI
    // (which may contain `WcharEncoding=`) runs before overriding the wire
    // encoding.
    google::cloud::odbc_bq_driver_internal::TraceOptions::InitializeLogging();
    google::cloud::odbc_bq_driver_internal::SetWcharEncodingFromConfig(enc);
  }
  ~ScopedWireEncoding() {
    google::cloud::odbc_bq_driver_internal::SetWcharEncodingFromConfig("");
  }
  ScopedWireEncoding(ScopedWireEncoding const&) = delete;
  ScopedWireEncoding& operator=(ScopedWireEncoding const&) = delete;
};
#endif
}  // namespace

TEST(SQLDriverConnectApi, MalformedNumericInputReturnsErrorAndHY000) {
  ScopedEnvAndDbc handles;
  ASSERT_NO_FATAL_FAILURE(handles.Allocate());

  std::string conn_str =
      "Driver={Google BigQuery ODBC Driver};MaxRetries=invalid;";
  SQLRETURN rc =
      ::SQLDriverConnect(handles.dbc(), nullptr, ToSqlChar(conn_str.c_str()),
                         SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(rc, SQL_ERROR);

  SQLCHAR sql_state[6] = {0};
  SQLINTEGER native_error = 0;
  SQLCHAR message[512] = {0};
  SQLSMALLINT message_len = 0;
  ASSERT_EQ(
      ::SQLGetDiagRec(SQL_HANDLE_DBC, handles.dbc(), 1, sql_state,
                      &native_error, message, sizeof(message), &message_len),
      SQL_SUCCESS);
  EXPECT_STREQ(reinterpret_cast<char const*>(sql_state), "HY000");
  EXPECT_NE(std::string(reinterpret_cast<char const*>(message))
                .find("SQLDriverConnect"),
            std::string::npos);
}

TEST(SQLDriverConnectWApi, MalformedNumericInputReturnsErrorAndHY000) {
  using google::cloud::odbc_bq_driver_internal::OutputBuffer;
  using google::cloud::odbc_bq_driver_internal::Utf8ToUtf16;
  using google::cloud::odbc_bq_driver_internal::WireCharsToBytes;
  using google::cloud::odbc_bq_driver_internal::WriteWideToWireBufferTruncating;

  ScopedEnvAndDbc handles;
  ASSERT_NO_FATAL_FAILURE(handles.Allocate());

  std::string const conn_utf8 =
      "Driver={Google BigQuery ODBC Driver};MaxRetries=invalid;";
  auto conn_wide = Utf8ToUtf16(conn_utf8);
  ASSERT_TRUE(conn_wide.Ok());
  std::vector<std::uint8_t> conn_buf(WireCharsToBytes(conn_utf8.size() + 2U),
                                     0);
  ASSERT_TRUE(WriteWideToWireBufferTruncating(
                  *conn_wide, OutputBuffer{conn_buf.data(), conn_buf.size()})
                  .ok());

  SQLRETURN rc = ::SQLDriverConnectW(
      handles.dbc(), nullptr, reinterpret_cast<SQLWCHAR*>(conn_buf.data()),
      SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
  EXPECT_EQ(rc, SQL_ERROR);

  SQLCHAR sql_state[6] = {0};
  SQLINTEGER native_error = 0;
  SQLCHAR message[512] = {0};
  SQLSMALLINT message_len = 0;
  ASSERT_EQ(
      ::SQLGetDiagRec(SQL_HANDLE_DBC, handles.dbc(), 1, sql_state,
                      &native_error, message, sizeof(message), &message_len),
      SQL_SUCCESS);
  EXPECT_STREQ(reinterpret_cast<char const*>(sql_state), "HY000");
  EXPECT_NE(std::string(reinterpret_cast<char const*>(message))
                .find("SQLDriverConnectW"),
            std::string::npos);
}

TEST(GetConnectionAttr, UnsetTranslateLibReturnsEmptyWithoutStackLeak) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  SQLCHAR lib_buf[128];
  std::memset(lib_buf, 0xAA, sizeof(lib_buf));
  SQLINTEGER str_len = -1;

  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetConnectAttr(&conn_handle, SQL_ATTR_TRANSLATE_LIB, lib_buf,
                                sizeof(lib_buf), &str_len));
  EXPECT_EQ(lib_buf[0], '\0');
  EXPECT_EQ(str_len, 0);

  std::vector<uint8_t> wbuf(128, 0xAA);
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS, ::SQLGetConnectAttrW(
                             &conn_handle, SQL_ATTR_TRANSLATE_LIB, wbuf.data(),
                             static_cast<SQLINTEGER>(wbuf.size()), &str_len));
  EXPECT_EQ(str_len, 0);
  size_t const wire_sz =
      google::cloud::odbc_bq_driver_internal::WireWcharSize();
  for (size_t i = 0; i < wire_sz; ++i) {
    EXPECT_EQ(wbuf[i], 0);
  }
}

TEST(SQLGetConnectAttrWTest, NullZeroNegativeAndTruncatedBuffers) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  SQLCHAR catalog[] = "bigquery";
  ASSERT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                      catalog, 8));

  size_t const wire_sz =
      google::cloud::odbc_bq_driver_internal::WireWcharSize();
  auto const expected_bytes = static_cast<SQLINTEGER>(8 * wire_sz);

  // Standard ODBC length probe with nullptr ValuePtr and non-zero BufferLength.
  SQLINTEGER str_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                 nullptr, 16, &str_len));
  EXPECT_EQ(str_len, expected_bytes);

  // Negative BufferLength on string attribute returns HY090.
  std::vector<uint8_t> guard(64, 0xAA);
  EXPECT_EQ(SQL_ERROR,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                 guard.data(), -1, &str_len));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Zero-length (and sub-wchar) buffer returns 01004 without touching memory.
  std::fill(guard.begin(), guard.end(), 0xAA);
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                 guard.data(), 0, &str_len));
  EXPECT_EQ(str_len, expected_bytes);
  EXPECT_EQ(SQLStates::k_01004(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  for (uint8_t b : guard) {
    EXPECT_EQ(b, 0xAA);
  }

  // Sub-wchar (1-byte) buffer returns 01004 without touching memory.
  if (wire_sz > 1) {
    std::fill(guard.begin(), guard.end(), 0xAA);
    str_len = -1;
    EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
              ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                   guard.data(), 1, &str_len));
    EXPECT_EQ(str_len, expected_bytes);
    EXPECT_EQ(SQLStates::k_01004(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    for (uint8_t b : guard) {
      EXPECT_EQ(b, 0xAA);
    }
  }

  // 1-code-unit (wire_sz) buffer writes only wire NUL and returns 01004 for a
  // non-empty string, or SQL_SUCCESS for an empty string.
  std::fill(guard.begin(), guard.end(), 0xAA);
  str_len = -1;
  EXPECT_EQ(
      SQL_SUCCESS_WITH_INFO,
      ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG, guard.data(),
                           static_cast<SQLINTEGER>(wire_sz), &str_len));
  EXPECT_EQ(str_len, expected_bytes);
  EXPECT_EQ(SQLStates::k_01004(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  for (size_t i = 0; i < wire_sz; ++i) {
    EXPECT_EQ(guard[i], 0);
  }
  EXPECT_EQ(guard[wire_sz], 0xAA);

  std::fill(guard.begin(), guard.end(), 0xAA);
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS, ::SQLGetConnectAttrW(
                             &conn_handle, SQL_ATTR_TRANSLATE_LIB, guard.data(),
                             static_cast<SQLINTEGER>(wire_sz), &str_len));
  EXPECT_EQ(str_len, 0);
  for (size_t i = 0; i < wire_sz; ++i) {
    EXPECT_EQ(guard[i], 0);
  }
  EXPECT_EQ(guard[wire_sz], 0xAA);

  // Truncated buffer (4 code units) copies 3 chars ("big") + wire NUL.
  std::fill(guard.begin(), guard.end(), 0xAA);
  str_len = -1;
  EXPECT_EQ(
      SQL_SUCCESS_WITH_INFO,
      ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG, guard.data(),
                           static_cast<SQLINTEGER>(4 * wire_sz), &str_len));
  EXPECT_EQ(str_len, expected_bytes);
  EXPECT_EQ(SQLStates::k_01004(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  auto decoded =
      google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString(
          reinterpret_cast<SQLWCHAR const*>(guard.data()), SQL_NTS);
  ASSERT_TRUE(decoded.Ok());
  EXPECT_EQ(*decoded, "big");
  // Sentinel immediately past the 4th code unit must remain untouched.
  EXPECT_EQ(guard[4 * wire_sz], 0xAA);

  // Integer attribute ignores negative SQL_IS_UINTEGER BufferLength and sets
  // len.
  SQLUINTEGER mode = 0;
  str_len = -1;
  ASSERT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(
                &conn_handle, SQL_ATTR_ACCESS_MODE,
                google::cloud::odbc_bq_driver_internal::ToSqlPointer(
                    SQL_MODE_READ_ONLY),
                0));
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_ACCESS_MODE, &mode,
                                 SQL_IS_UINTEGER, &str_len));
  EXPECT_EQ(mode, static_cast<SQLUINTEGER>(SQL_MODE_READ_ONLY));
  EXPECT_EQ(str_len, static_cast<SQLINTEGER>(sizeof(SQLUINTEGER)));
}

TEST(SQLDriverConnectBoundsTest, NegativeLengthsNullInputAndExplicitLength) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);
  SQLCHAR out_buf[32] = {0};
  SQLSMALLINT out_len = 0;

  // Negative input length -> HY090.
  EXPECT_EQ(SQL_ERROR, SQLDriverConnectInternal(&conn_handle, nullptr,
                                                ToSqlChar("DSN=Foo"), -2,
                                                out_buf, sizeof(out_buf),
                                                &out_len, SQL_DRIVER_NOPROMPT));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Negative output buffer length -> HY090.
  EXPECT_EQ(SQL_ERROR, SQLDriverConnectInternal(
                           &conn_handle, nullptr, ToSqlChar("DSN=Foo"), SQL_NTS,
                           out_buf, -1, &out_len, SQL_DRIVER_NOPROMPT));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // nullptr input string does not crash (triggers IM008 when completion
  // needed).
  EXPECT_EQ(SQL_ERROR,
            SQLDriverConnectInternal(&conn_handle, nullptr, nullptr, SQL_NTS,
                                     out_buf, sizeof(out_buf), &out_len,
                                     SQL_DRIVER_COMPLETE_REQUIRED));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_IM008(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Unicode SQLDriverConnectW: negative lengths -> HY090, nullptr input ->
  // IM008.
  auto in_wbuf = MakeWireWideBuffer(L"DSN=Foo");
  std::vector<uint8_t> out_wbuf(64, 0xAA);
  EXPECT_EQ(SQL_ERROR,
            ::SQLDriverConnectW(&conn_handle, nullptr,
                                reinterpret_cast<SQLWCHAR*>(in_wbuf.data()), -5,
                                reinterpret_cast<SQLWCHAR*>(out_wbuf.data()), 8,
                                &out_len, SQL_DRIVER_NOPROMPT));
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  EXPECT_EQ(SQL_ERROR, ::SQLDriverConnectW(
                           &conn_handle, nullptr,
                           reinterpret_cast<SQLWCHAR*>(in_wbuf.data()), SQL_NTS,
                           reinterpret_cast<SQLWCHAR*>(out_wbuf.data()), -1,
                           &out_len, SQL_DRIVER_NOPROMPT));
  EXPECT_EQ(SQLStates::k_HY090(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  EXPECT_EQ(SQL_ERROR,
            ::SQLDriverConnectW(&conn_handle, nullptr, nullptr, 0, nullptr, 0,
                                &out_len, SQL_DRIVER_COMPLETE_REQUIRED));
  EXPECT_EQ(SQLStates::k_IM008(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // Explicit positive length in SQLDriverConnectInternal ignores invalid
  // suffix.
  {
    ConnectionHandle scoped_conn = CreateConnectionHandle(false);
    std::string const non_terminated = "DSN=NON_EXISTENT_DSN;InvalidNoEquals";
    SQLSMALLINT const prefix_len = 20;  // "DSN=NON_EXISTENT_DSN"
    EXPECT_EQ(SQL_ERROR,
              SQLDriverConnectInternal(&scoped_conn, nullptr,
                                       ToSqlChar(non_terminated.data()),
                                       prefix_len, out_buf, sizeof(out_buf),
                                       &out_len, SQL_DRIVER_NOPROMPT));
    EXPECT_EQ(scoped_conn.GetDsn().dsn_name, "NON_EXISTENT_DSN");
    ASSERT_FALSE(scoped_conn.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_NE("Invalid Connection String",
              scoped_conn.GetDiagnostics().GetStatusRecords()[0].message);
  }

  // Embedded NUL mid-string in SQLDriverConnectInternal stops before invalid
  // suffix; leading NUL is treated as empty connection string.
  {
    ConnectionHandle scoped_conn = CreateConnectionHandle(false);
    std::string const embedded_nul("DSN=NON_EXISTENT_DSN\0;InvalidNoEquals",
                                   37);
    EXPECT_EQ(SQL_ERROR,
              SQLDriverConnectInternal(
                  &scoped_conn, nullptr, ToSqlChar(embedded_nul.data()),
                  static_cast<SQLSMALLINT>(embedded_nul.size()), out_buf,
                  sizeof(out_buf), &out_len, SQL_DRIVER_NOPROMPT));
    EXPECT_EQ(scoped_conn.GetDsn().dsn_name, "NON_EXISTENT_DSN");
    ASSERT_FALSE(scoped_conn.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_NE("Invalid Connection String",
              scoped_conn.GetDiagnostics().GetStatusRecords()[0].message);

    scoped_conn.GetDiagnostics().ClearDiagnostics();
    std::string const leading_nul("\0DSN=NON_EXISTENT_DSN", 21);
    EXPECT_EQ(SQL_ERROR,
              SQLDriverConnectInternal(
                  &scoped_conn, nullptr, ToSqlChar(leading_nul.data()),
                  static_cast<SQLSMALLINT>(leading_nul.size()), out_buf,
                  sizeof(out_buf), &out_len, SQL_DRIVER_COMPLETE_REQUIRED));
    EXPECT_EQ(SQLStates::k_IM008(),
              scoped_conn.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }

  // Unicode SQLDriverConnectW: explicit positive length, embedded wire NUL,
  // leading wire NUL, and nullptr/nullptr output handling.
  {
    ConnectionHandle scoped_conn = CreateConnectionHandle(false);
    auto explicit_wbuf = MakeWireWideBuffer(
        L"DSN=NON_EXISTENT_DSN;InvalidNoEquals", /*null_terminate=*/false);
    EXPECT_EQ(SQL_ERROR, ::SQLDriverConnectW(
                             &scoped_conn, nullptr,
                             reinterpret_cast<SQLWCHAR*>(explicit_wbuf.data()),
                             20, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT));
    EXPECT_EQ(scoped_conn.GetDsn().dsn_name, "NON_EXISTENT_DSN");
    ASSERT_FALSE(scoped_conn.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_NE("Invalid Connection String",
              scoped_conn.GetDiagnostics().GetStatusRecords()[0].message);
  }

  {
    ConnectionHandle scoped_conn = CreateConnectionHandle(false);
    std::wstring const embedded_wstr(L"DSN=NON_EXISTENT_DSN\0;InvalidNoEquals",
                                     37);
    auto embedded_wbuf =
        MakeWireWideBuffer(embedded_wstr, /*null_terminate=*/false);
    EXPECT_EQ(SQL_ERROR, ::SQLDriverConnectW(
                             &scoped_conn, nullptr,
                             reinterpret_cast<SQLWCHAR*>(embedded_wbuf.data()),
                             37, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT));
    EXPECT_EQ(scoped_conn.GetDsn().dsn_name, "NON_EXISTENT_DSN");

    std::wstring const leading_wstr(L"\0DSN=NON_EXISTENT_DSN", 21);
    auto leading_wbuf =
        MakeWireWideBuffer(leading_wstr, /*null_terminate=*/false);
    EXPECT_EQ(SQL_ERROR,
              ::SQLDriverConnectW(
                  &scoped_conn, nullptr,
                  reinterpret_cast<SQLWCHAR*>(leading_wbuf.data()), 21, nullptr,
                  0, nullptr, SQL_DRIVER_COMPLETE_REQUIRED));
    EXPECT_EQ(SQLStates::k_IM008(),
              scoped_conn.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
}

TEST(SQLBrowseConnectBoundsTest, UnicodeScratchNullZeroNegativeAndTruncation) {
  std::wstring const wconn =
      L"DRIVER=" +
      std::wstring(kExistingDriver.begin(), kExistingDriver.end()) +
      L";Catalog=bigquery-devtools-drivers;;InvalidTrailingPart";
  // Slice out ";InvalidTrailingPart" via explicit character length.
  auto const valid_prefix_len =
      static_cast<SQLSMALLINT>(wconn.size() - strlen(";InvalidTrailingPart"));
  auto in_wbuf = MakeWireWideBuffer(wconn, /*null_terminate=*/false);
  size_t const wire_sz =
      google::cloud::odbc_bq_driver_internal::WireWcharSize();

  // 1. nullptr output buffer on SQL_NEED_DATA reports length without crashing.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    SQLSMALLINT out_len = 0;
    EXPECT_EQ(SQL_NEED_DATA,
              ::SQLBrowseConnectW(&conn_handle,
                                  reinterpret_cast<SQLWCHAR*>(in_wbuf.data()),
                                  valid_prefix_len, nullptr, 0, &out_len));
    EXPECT_EQ(out_len, static_cast<SQLSMALLINT>(
                           strlen("OAuthMechanism:OAuthMechanism=?;")));
  }

  // 2. BufferLength == 0 with non-NULL wide buffer writes 0 bytes.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::vector<uint8_t> guard(64, 0xAA);
    SQLSMALLINT out_len = 0;
    EXPECT_EQ(SQL_NEED_DATA,
              ::SQLBrowseConnectW(
                  &conn_handle, reinterpret_cast<SQLWCHAR*>(in_wbuf.data()),
                  valid_prefix_len,
                  reinterpret_cast<SQLWCHAR*>(guard.data() + 8), 0, &out_len));
    EXPECT_EQ(out_len, static_cast<SQLSMALLINT>(
                           strlen("OAuthMechanism:OAuthMechanism=?;")));
    for (uint8_t b : guard) {
      EXPECT_EQ(b, 0xAA);
    }
  }

  // 3. Truncated wide output (6 code units) writes 5 chars ("OAuth") + wire
  // NUL.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::vector<uint8_t> guard(64, 0xAA);
    SQLSMALLINT out_len = 0;
    EXPECT_EQ(SQL_NEED_DATA,
              ::SQLBrowseConnectW(
                  &conn_handle, reinterpret_cast<SQLWCHAR*>(in_wbuf.data()),
                  valid_prefix_len, reinterpret_cast<SQLWCHAR*>(guard.data()),
                  6, &out_len));
    EXPECT_EQ(out_len, static_cast<SQLSMALLINT>(
                           strlen("OAuthMechanism:OAuthMechanism=?;")));
    auto decoded =
        google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString(
            reinterpret_cast<SQLWCHAR const*>(guard.data()), SQL_NTS);
    ASSERT_TRUE(decoded.Ok());
    EXPECT_EQ(*decoded, "OAuth");
    EXPECT_EQ(guard[6 * wire_sz], 0xAA);
  }

  // 4. Negative input or output length returns HY090.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    SQLSMALLINT out_len = 0;
    EXPECT_EQ(SQL_ERROR,
              ::SQLBrowseConnectW(&conn_handle,
                                  reinterpret_cast<SQLWCHAR*>(in_wbuf.data()),
                                  -4, nullptr, 0, &out_len));
    EXPECT_EQ(SQLStates::k_HY090(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

    EXPECT_EQ(SQL_ERROR,
              ::SQLBrowseConnectW(&conn_handle,
                                  reinterpret_cast<SQLWCHAR*>(in_wbuf.data()),
                                  valid_prefix_len, nullptr, -1, &out_len));
    EXPECT_EQ(SQLStates::k_HY090(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }

  // 5. Final-connect 01004 truncation returns SQL_NEED_DATA (matching ANSI
  // SQLBrowseConnectInternal and existing driver parity) and leaves
  // zero-length output buffer untouched.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::wstring const complete_wconn =
        L"DRIVER=" +
        std::wstring(kExistingDriver.begin(), kExistingDriver.end()) +
        L";Catalog=bigquery-devtools-drivers;OAuthMechanism=0;"
        L"KeyFilePath=/nonexistent/key.json;";
    auto complete_wbuf =
        MakeWireWideBuffer(complete_wconn, /*null_terminate=*/false);
    std::vector<uint8_t> guard(32, 0xAA);
    SQLSMALLINT out_len = -1;
    EXPECT_EQ(
        SQL_NEED_DATA,
        ::SQLBrowseConnectW(
            &conn_handle, reinterpret_cast<SQLWCHAR*>(complete_wbuf.data()),
            static_cast<SQLSMALLINT>(complete_wconn.size()),
            reinterpret_cast<SQLWCHAR*>(guard.data()), 0, &out_len));
    EXPECT_EQ(out_len, 0);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(SQLStates::k_01004(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    for (uint8_t b : guard) {
      EXPECT_EQ(b, 0xAA);
    }
  }

  // 6. Both outConnectionString and outConnectionStringLen null succeeds
  // cleanly.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    EXPECT_EQ(SQL_NEED_DATA,
              ::SQLBrowseConnectW(&conn_handle,
                                  reinterpret_cast<SQLWCHAR*>(in_wbuf.data()),
                                  valid_prefix_len, nullptr, 0, nullptr));
  }

  // 7. Direct SQLBrowseConnectInternal negative lengths return HY090.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    SQLCHAR out_buf[32] = {0};
    SQLSMALLINT out_len = 0;
    EXPECT_EQ(SQL_ERROR,
              SQLBrowseConnectInternal(&conn_handle, ToSqlChar("DRIVER=Foo"),
                                       -2, out_buf, sizeof(out_buf), &out_len));
    EXPECT_EQ(SQLStates::k_HY090(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

    conn_handle.GetDiagnostics().ClearDiagnostics();
    EXPECT_EQ(SQL_ERROR,
              SQLBrowseConnectInternal(&conn_handle, ToSqlChar("DRIVER=Foo"),
                                       SQL_NTS, out_buf, -1, &out_len));
    EXPECT_EQ(SQLStates::k_HY090(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  }
}

TEST(SQLConnectBoundsTest, ExplicitLengthsAndNoInputWriteBack) {
  ConnectionHandle conn_handle = CreateConnectionHandle(false);

  // ANSI SQLConnectInternal: explicit length slices "not_email@valid.com" to
  // "not_email" (9 chars), triggering the email validation failure and proving
  // bytes past user_name_len are not read.
  std::vector<SQLCHAR> non_terminated_user = {
      'n', 'o', 't', '_', 'e', 'm', 'a', 'i', 'l', '@', 'o', 'k', '.', 'c'};
  std::vector<SQLCHAR> non_terminated_auth = {'k', 'e', 'y', '.', 'j', 's'};
  EXPECT_EQ(SQL_ERROR, SQLConnectInternal(&conn_handle, nullptr, 0,
                                          non_terminated_user.data(), 9,
                                          non_terminated_auth.data(), 6));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ("Username needs to be an email address",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);

  // Unicode SQLConnectW: honors explicit lengths, allows nullptr serverName for
  // DSN-less validation, and never writes back into caller input buffers.
  auto user_wbuf =
      MakeWireWideBuffer(L"not_email@ok.com", /*null_terminate=*/false);
  auto auth_wbuf = MakeWireWideBuffer(L"key.json", /*null_terminate=*/false);
  auto const user_orig = user_wbuf;
  auto const auth_orig = auth_wbuf;

  EXPECT_EQ(SQL_ERROR,
            ::SQLConnectW(&conn_handle, nullptr, 0,
                          reinterpret_cast<SQLWCHAR*>(user_wbuf.data()), 9,
                          reinterpret_cast<SQLWCHAR*>(auth_wbuf.data()), 8));
  ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ("Username needs to be an email address",
            conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
  EXPECT_EQ(user_wbuf, user_orig);
  EXPECT_EQ(auth_wbuf, auth_orig);

#ifndef _WIN32
  // Verify 2-byte UTF-16LE SQLWCHAR buffer with odd length (5 chars + 2-byte
  // NUL = 12 bytes, no 4-byte wchar_t NUL alignment) does not OOB read or
  // mutate the caller's input buffer.
  {
    ScopedWireEncoding utf16_enc("UTF-16LE");
    std::vector<uint16_t> utf16_dsn = {'M', 'y', 'D', 'S', 'N', 0};
    auto const utf16_orig = utf16_dsn;
    EXPECT_EQ(SQL_ERROR,
              ::SQLConnectW(&conn_handle,
                            reinterpret_cast<SQLWCHAR*>(utf16_dsn.data()),
                            SQL_NTS, nullptr, 0, nullptr, 0));
    EXPECT_EQ(utf16_dsn, utf16_orig);
  }
#endif

  // SQLConnectW negative lengths (< 0 and != SQL_NTS) return HY090.
  {
    auto wval = MakeWireWideBuffer(L"Test");
    auto* wp = reinterpret_cast<SQLWCHAR*>(wval.data());
    EXPECT_EQ(SQL_ERROR,
              ::SQLConnectW(&conn_handle, wp, -1, nullptr, 0, nullptr, 0));
    EXPECT_EQ(SQLStates::k_HY090(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    EXPECT_EQ("Invalid server name length",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);

    EXPECT_EQ(SQL_ERROR,
              ::SQLConnectW(&conn_handle, nullptr, 0, wp, -2, nullptr, 0));
    EXPECT_EQ(SQLStates::k_HY090(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    EXPECT_EQ("Invalid user name length",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);

    EXPECT_EQ(SQL_ERROR,
              ::SQLConnectW(&conn_handle, nullptr, 0, nullptr, 0, wp, -5));
    EXPECT_EQ(SQLStates::k_HY090(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    EXPECT_EQ("Invalid auth string length",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
  }

  // Embedded NULs (mid-string and leading) truncate before explicit length in
  // both SQLConnectInternal and SQLConnectW.
  {
    std::string const mid_nul_user("ab\0@c.com", 9);
    std::string const lead_nul_user("\0a@b.com", 8);
    conn_handle.GetDiagnostics().ClearDiagnostics();
    EXPECT_EQ(SQL_ERROR, SQLConnectInternal(&conn_handle, nullptr, 0,
                                            ToSqlChar(mid_nul_user.data()), 9,
                                            ToSqlChar("key.json"), 8));
    EXPECT_EQ("Username needs to be an email address",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);

    conn_handle.GetDiagnostics().ClearDiagnostics();
    EXPECT_EQ(SQL_ERROR, SQLConnectInternal(&conn_handle, nullptr, 0,
                                            ToSqlChar(lead_nul_user.data()), 8,
                                            ToSqlChar("key.json"), 8));
    EXPECT_EQ("Username cannot be empty for DSN-less usecase",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);

    auto mid_nul_wuser = MakeWireWideBuffer(std::wstring(L"ab\0@c.com", 9),
                                            /*null_terminate=*/false);
    auto lead_nul_wuser = MakeWireWideBuffer(std::wstring(L"\0a@b.com", 8),
                                             /*null_terminate=*/false);
    EXPECT_EQ(
        SQL_ERROR,
        ::SQLConnectW(&conn_handle, nullptr, 0,
                      reinterpret_cast<SQLWCHAR*>(mid_nul_wuser.data()), 9,
                      reinterpret_cast<SQLWCHAR*>(auth_wbuf.data()), 8));
    EXPECT_EQ("Username needs to be an email address",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);

    EXPECT_EQ(
        SQL_ERROR,
        ::SQLConnectW(&conn_handle, nullptr, 0,
                      reinterpret_cast<SQLWCHAR*>(lead_nul_wuser.data()), 8,
                      reinterpret_cast<SQLWCHAR*>(auth_wbuf.data()), 8));
    EXPECT_EQ("Username cannot be empty for DSN-less usecase",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
  }
}

#ifndef _WIN32
TEST(WireUtf8BoundsTest, GetConnectAttrWUtf8AndMultibyteTruncation) {
  ScopedWireEncoding utf8_enc("UTF-8");
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  // "abcé" in UTF-8: 'a', 'b', 'c', 0xC3, 0xA9 (5 bytes).
  SQLCHAR catalog[] = {
      'a', 'b', 'c', static_cast<SQLCHAR>(0xC3), static_cast<SQLCHAR>(0xA9),
      '\0'};
  ASSERT_EQ(SQL_SUCCESS,
            SQLSetConnectAttrInternal(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                      catalog, 5));

  // Length probe with nullptr ValuePtr.
  SQLINTEGER str_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                 nullptr, 16, &str_len));
  EXPECT_EQ(str_len, 5);

  // Exact fit (6 bytes = 5 UTF-8 bytes + NUL).
  std::vector<uint8_t> guard(16, 0xAA);
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                 guard.data(), 6, &str_len));
  EXPECT_EQ(str_len, 5);
  EXPECT_EQ(std::string(reinterpret_cast<char const*>(guard.data())),
            "abc\xC3\xA9");
  EXPECT_EQ(guard[6], 0xAA);

  // Mid-codepoint truncation (5 bytes cuts between 0xC3 and 0xA9): must roll
  // back to "abc\0" rather than emitting a partial UTF-8 sequence.
  std::fill(guard.begin(), guard.end(), 0xAA);
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                 guard.data(), 5, &str_len));
  EXPECT_EQ(str_len, 5);
  EXPECT_EQ(SQLStates::k_01004(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(std::string(reinterpret_cast<char const*>(guard.data())), "abc");
  EXPECT_EQ(guard[5], 0xAA);

  // Zero-byte buffer returns 01004 without touching memory.
  std::fill(guard.begin(), guard.end(), 0xAA);
  str_len = -1;
  EXPECT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetConnectAttrW(&conn_handle, SQL_ATTR_CURRENT_CATALOG,
                                 guard.data(), 0, &str_len));
  EXPECT_EQ(str_len, 5);
  EXPECT_EQ(SQLStates::k_01004(),
            conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  for (uint8_t b : guard) {
    EXPECT_EQ(b, 0xAA);
  }
}

TEST(WireUtf8BoundsTest, BrowseAndConnectWUtf8TruncationAndInput) {
  ScopedWireEncoding utf8_enc("UTF-8");

  // SQLBrowseConnectW with UTF-8 wire encoding and truncated output.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string const in_utf8 =
        "DRIVER=" + kExistingDriver + ";Catalog=bigquery-devtools-drivers;";
    std::vector<uint8_t> guard(32, 0xAA);
    SQLSMALLINT out_len = -1;
    EXPECT_EQ(
        SQL_NEED_DATA,
        ::SQLBrowseConnectW(
            &conn_handle,
            reinterpret_cast<SQLWCHAR*>(const_cast<char*>(in_utf8.data())),
            static_cast<SQLSMALLINT>(in_utf8.size()),
            reinterpret_cast<SQLWCHAR*>(guard.data()), 6, &out_len));
    EXPECT_EQ(out_len, static_cast<SQLSMALLINT>(
                           strlen("OAuthMechanism:OAuthMechanism=?;")));
    EXPECT_EQ(SQLStates::k_01004(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    EXPECT_EQ(std::string(reinterpret_cast<char const*>(guard.data())),
              "OAuth");
    EXPECT_EQ(guard[6], 0xAA);
  }

  // SQLConnectW with UTF-8 wire input containing an embedded NUL.
  {
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::vector<uint8_t> utf8_user = {'a', 'b', '\0', '@', 'c',
                                      '.', 'c', 'o',  'm'};
    std::vector<uint8_t> utf8_auth = {'k', 'e', 'y', '.', 'j', 's', 'o', 'n'};
    EXPECT_EQ(SQL_ERROR,
              ::SQLConnectW(&conn_handle, nullptr, 0,
                            reinterpret_cast<SQLWCHAR*>(utf8_user.data()),
                            static_cast<SQLSMALLINT>(utf8_user.size()),
                            reinterpret_cast<SQLWCHAR*>(utf8_auth.data()),
                            static_cast<SQLSMALLINT>(utf8_auth.size())));
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ("Username needs to be an email address",
              conn_handle.GetDiagnostics().GetStatusRecords()[0].message);
  }
}
#endif

TEST(SQLDriverConnectInternal, RejectsMismatchedUniverseDomainCredentials) {
  struct ScopedEnvVar {
    ScopedEnvVar(std::string name, absl::optional<std::string> const& value)
        : name_(std::move(name)),
          original_(::google::cloud::internal::GetEnv(name_.c_str())) {
      ::google::cloud::odbc_bigquery_client_interface::SetEnv(name_.c_str(),
                                                              value);
    }
    ~ScopedEnvVar() {
      ::google::cloud::odbc_bigquery_client_interface::SetEnv(name_.c_str(),
                                                              original_);
    }
    std::string name_;
    absl::optional<std::string> original_;
  };

  ScopedEnvVar universe_guard("GOOGLE_CLOUD_UNIVERSE_DOMAIN", absl::nullopt);
  std::string const test_data_path =
      google::cloud::internal::GetEnv("CPP_BIGQUERY_ODBC_DRIVER_TEST_DATA_PATH")
          .value_or("");
  ASSERT_FALSE(test_data_path.empty())
      << "CPP_BIGQUERY_ODBC_DRIVER_TEST_DATA_PATH must be set";

  auto expect_mismatch = [&](std::string const& fixture,
                             std::string const& extra_attrs) {
    ScopedEnvVar adc_guard(
        "GOOGLE_APPLICATION_CREDENTIALS",
        (std::filesystem::path(test_data_path) / fixture).string());
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string const conn_str = "DRIVER=" + kExistingDriver +
                                 ";Catalog=test-project;OAuthMechanism=3;" +
                                 extra_attrs;
    SQLCHAR out_conn_str[1024] = {0};
    SQLSMALLINT out_conn_str_len = 0;
    EXPECT_EQ(SQL_ERROR, SQLDriverConnectInternal(
                             &conn_handle, nullptr, ToSqlChar(conn_str.c_str()),
                             SQL_NTS, out_conn_str, sizeof(out_conn_str),
                             &out_conn_str_len, SQL_DRIVER_NOPROMPT));
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(SQLStates::k_42000(),
              conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
    EXPECT_NE(conn_handle.GetDiagnostics().GetStatusRecords()[0].message.find(
                  "Universe domain mismatch"),
              std::string::npos);
  };

  expect_mismatch("tpc_service_account.json", "");
  expect_mismatch("gdu_service_account.json",
                  "EnableGCD=1;UniverseDomain=localhost.test;");
}

#ifdef _WIN32
TEST(SQLDriverConnectInternal,
     PromptRejectsConnectionStringByoidBeforeDialogUnderHostPolicy) {
  auto dummy_hwnd = reinterpret_cast<SQLHWND>(static_cast<std::uintptr_t>(1));
  for (char const* policy : {"dsn_only", "disabled"}) {
    SCOPED_TRACE(policy);
    ScopedEnvVarGuard policy_guard("GOOGLE_BIGQUERY_ODBC_BYOID_POLICY", policy);
    ConnectionHandle conn_handle = CreateConnectionHandle(false);
    std::string conn_str =
        "DRIVER={ODBC Driver for BigQuery};OAuthMechanism=4;"
        "BYOID_AudienceUrl=//iam.googleapis.com/test;"
        "BYOID_CredentialSource={{\"file\":\"/tmp/tok\"}};";
    SQLCHAR out_conn_str[256] = {0};
    SQLSMALLINT out_conn_str_len = 0;

    auto status = SQLDriverConnectInternal(
        &conn_handle, dummy_hwnd, ToSqlChar(conn_str.c_str()), SQL_NTS,
        out_conn_str, sizeof(out_conn_str), &out_conn_str_len,
        SQL_DRIVER_PROMPT);
    EXPECT_EQ(status, SQL_ERROR);
    ASSERT_FALSE(conn_handle.GetDiagnostics().GetStatusRecords().empty());
    EXPECT_EQ(conn_handle.GetDiagnostics().GetStatusRecords()[0].sql_state,
              SQLStates::k_HY000());
  }
}
#endif  // _WIN32
}  // namespace google::cloud::odbc_bq_driver
