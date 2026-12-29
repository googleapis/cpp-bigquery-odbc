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

#include "google/cloud/odbc/bq_driver/internal/odbc_conn_handle.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/internal/getenv.h"
#include <gtest/gtest.h>
#include <cstring>

namespace google::cloud::odbc_bq_driver_internal {

using google::cloud::odbc_bigquery_client_interface::kDefaultTokenUrl;
using google::cloud::odbc_bigquery_client_interface::kSubTokenTypeDefault;
using google::cloud::odbc_bigquery_client_interface::kSubTokenTypeIdToken;
using google::cloud::odbc_bigquery_client_interface::OauthMechanism;
using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;

std::string const kDsnDescription = "test-dsn";
std::string const kDsnCatalog = "bigquery-test";
std::string const kDsnDefaultDataset = "bigquery-test-dataset";
std::string const kDsnDriver = "test-driver";
std::string const kDsnName = "SampleDSN";
std::string const kDsnListProjectsParent = "TestListProjectsParent";
std::string const kEmail = "a@b.com";
std::string const kRefreshToken = "test-token";
std::string const kImpersonatedEmail = "impersonate@example.com";
// BYOID Properties

std::string const kAudienceUrl = "test-aud";
std::string const kCredsSource = R"({"file": "~/workload/tkn.txt"})";
std::string const kTokenUrl = "https://test-token-url";
std::string const kSubTokenType = kSubTokenTypeIdToken;
std::string const kUserPoolProject = "test-project";

TEST(ConnectionHandle, ConnectWithInvalidFile) {
  std::string test_data_path =
      google::cloud::internal::GetEnv("CPP_BIGQUERY_ODBC_DRIVER_TEST_DATA_PATH")
          .value_or("");
  std::string credentials_file_path = test_data_path + "random_file.json";

  Authentication auth = {
      {OauthMechanism::kServiceAccount, credentials_file_path}};
  ConnectionHandle conn_handle;
  StatusRecord status = conn_handle.Connect(auth);
  EXPECT_EQ(status.ok(), false);
  EXPECT_FALSE(conn_handle.IsConnected());
}

TEST(ConnectionHandle, ConnectWithUnImplementedAuth) {
  Authentication auth = {{OauthMechanism::kExternalUser, "path-to-the-file"}};
  ConnectionHandle conn_handle;
  StatusRecord status = conn_handle.Connect(auth);
  EXPECT_EQ(status.ok(), false);
  EXPECT_EQ(status.sql_state, SQLStates::k_HY000());
  EXPECT_FALSE(conn_handle.IsConnected());
}

TEST(ConnectionHandle, ConnectWithInvalidAuth) {
  Authentication auth = {{static_cast<OauthMechanism>(7), "path-to-the-file"}};
  ConnectionHandle conn_handle;
  StatusRecord status = conn_handle.Connect(auth);
  EXPECT_EQ(status.ok(), false);
  EXPECT_EQ(status.sql_state, SQLStates::k_HY000());
  EXPECT_FALSE(conn_handle.IsConnected());
}

TEST(ConnectionHandle, DsnSetup) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["DESCRIPTION"] = kDsnDescription;
  dsn_section["DRIVER"] = kDsnDriver;
  dsn_section["CATALOG"] = kDsnCatalog;
  dsn_section["LISTPROJECTSPARENT"] = kDsnListProjectsParent;
  dsn_section["DEFAULTDATASET"] = kDsnDefaultDataset;
  dsn_section["SQLDIALECT"] = "0";
  dsn_section["EMAIL"] = kEmail;
  dsn_section["REFRESHTOKEN"] = kRefreshToken;
  dsn_section["SERVICEACCOUNTIMPERSONATIONEMAIL"] = kImpersonatedEmail;

  conn_handle.SetUp(dsn_section, kDsnName);
  Dsn actual = conn_handle.GetDsn();

  EXPECT_EQ(actual.catalog, kDsnCatalog);
  EXPECT_EQ(actual.default_dataset, kDsnDefaultDataset);
  EXPECT_EQ(actual.driver, kDsnDriver);
  EXPECT_EQ(actual.description, kDsnDescription);
  EXPECT_EQ(actual.list_projects_parent, kDsnListProjectsParent);
  EXPECT_EQ(actual.dsn_name, kDsnName);
  EXPECT_EQ(actual.email, kEmail);
  EXPECT_EQ(actual.refresh_token, kRefreshToken);
  EXPECT_EQ(actual.impersonated_email, kImpersonatedEmail);
  EXPECT_TRUE(actual.is_bq_legacy_sql);
  // `is_job_creation_required` is supposed to be false by default
  EXPECT_FALSE(actual.is_job_creation_required);
  EXPECT_FALSE(actual.sessions_enabled);
  EXPECT_FALSE(conn_handle.IsConnected());
  // Aseert BYOID Default Property values.
  EXPECT_EQ(actual.byoid_subj_token_type, kSubTokenTypeDefault);
  EXPECT_EQ(actual.byoid_token_url, kDefaultTokenUrl);
}

TEST(ConnectionHandle, DsnSetupHtapiDefaultValues) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  conn_handle.SetUp(dsn_section, kDsnName);
  Dsn actual = conn_handle.GetDsn();
  EXPECT_TRUE(actual.use_default_large_results_dataset);
  EXPECT_FALSE(actual.allow_htapi);
  EXPECT_FALSE(actual.skip_htapi_arrow_validation);
  EXPECT_FALSE(conn_handle.ShouldValidateHtapiArrowBatches());
  EXPECT_EQ(actual.large_results_dataset_id, kDefaultDestDatasetId);
  EXPECT_EQ(actual.large_table_expiration_time,
            kDefaultLargeResultsTableExpiration);
}

TEST(ConnectionHandle, DsnSetupHtapiBasic) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["USEDEFAULTLARGERESULTSDATASET"] = "0";
  dsn_section["LARGERESULTSDATASETID"] = "large_dataset";
  dsn_section["ALLOWHTAPIFORLARGERESULTS"] = "1";
  dsn_section["LARGERESULTSTEMPTABLEEXPIRATIONTIME"] = "36000";

  conn_handle.SetUp(dsn_section, kDsnName);
  Dsn actual = conn_handle.GetDsn();

  EXPECT_FALSE(actual.use_default_large_results_dataset);
  EXPECT_EQ(actual.large_results_dataset_id, "large_dataset");
  EXPECT_TRUE(actual.allow_htapi);
  EXPECT_EQ(actual.large_table_expiration_time, "36000");
}

TEST(ConnectionHandle, DsnSetupByoid) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  // BYOID Properties
  dsn_section["BYOID_AUDIENCEURL"] = kAudienceUrl;
  dsn_section["BYOID_CREDENTIALSOURCE"] = kCredsSource;
  dsn_section["BYOID_POOLUSERPROJECT"] = kUserPoolProject;
  dsn_section["BYOID_SUBJECTTOKENTYPE"] = kSubTokenType;
  dsn_section["BYOID_TOKENURL"] = kTokenUrl;

  conn_handle.SetUp(dsn_section, kDsnName);
  Dsn actual = conn_handle.GetDsn();

  // `is_job_creation_required` is supposed to be false by default
  EXPECT_FALSE(actual.is_job_creation_required);
  EXPECT_FALSE(actual.sessions_enabled);
  EXPECT_FALSE(conn_handle.IsConnected());
  // BYOID Properties
  EXPECT_EQ(actual.byoid_aud_url, kAudienceUrl);
  EXPECT_EQ(actual.byoid_creds_src, kCredsSource);
  EXPECT_EQ(actual.byoid_pool_user_project, kUserPoolProject);
  EXPECT_EQ(actual.byoid_subj_token_type, kSubTokenType);
  EXPECT_EQ(actual.byoid_token_url, kTokenUrl);
}

TEST(ConnectionHandle, DsnSetupByoidDefaultTokenUrlUsesUniverseDomain) {
  {
    ConnectionHandle conn_handle;
    Section dsn_section;
    dsn_section["UNIVERSEDOMAIN"] = "S3NSAPIS.FR";
    conn_handle.SetUp(dsn_section, kDsnName);
    EXPECT_EQ(conn_handle.GetDsn().byoid_token_url,
              "https://sts.s3nsapis.fr/v1/token");
  }

  {
    ConnectionHandle conn_handle;
    Section dsn_section;
    dsn_section["UNIVERSEDOMAIN"] = "s3nsapis.fr";
    dsn_section["BYOID_TOKENURL"] = "https://sts-psc.p.s3nsapis.fr/v1/token";
    conn_handle.SetUp(dsn_section, kDsnName);
    EXPECT_EQ(conn_handle.GetDsn().byoid_token_url,
              "https://sts-psc.p.s3nsapis.fr/v1/token");
  }

  {
    ConnectionHandle conn_handle;
    Section dsn_section;
    dsn_section["UNIVERSEDOMAIN"] = "evil.com/foo#";
    conn_handle.SetUp(dsn_section, kDsnName);
    EXPECT_EQ(conn_handle.GetDsn().byoid_token_url, "");
  }
}

TEST(ConnectionHandle, ValidateBYOIDPropertiesSuccess) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  // BYOID Properties
  dsn_section["BYOID_AUDIENCEURL"] = kAudienceUrl;
  dsn_section["BYOID_CREDENTIALSOURCE"] = kCredsSource;
  dsn_section["BYOID_POOLUSERPROJECT"] = kUserPoolProject;
  dsn_section["BYOID_SUBJECTTOKENTYPE"] = kSubTokenType;
  dsn_section["BYOID_TOKENURL"] = kTokenUrl;

  conn_handle.SetUp(dsn_section, kDsnName);
  EXPECT_TRUE(conn_handle.ValidateDsnBYOIDProperties().ok());
}

TEST(ConnectionHandle, ValidateBYOIDPropertiesFailAudienceNotSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  // BYOID Properties
  dsn_section["BYOID_CREDENTIALSOURCE"] = kCredsSource;
  dsn_section["BYOID_POOLUSERPROJECT"] = kUserPoolProject;
  dsn_section["BYOID_SUBJECTTOKENTYPE"] = kSubTokenType;
  dsn_section["BYOID_TOKENURL"] = kTokenUrl;

  conn_handle.SetUp(dsn_section, kDsnName);
  auto result = conn_handle.ValidateDsnBYOIDProperties();

  EXPECT_EQ(result.message, "Required BYOID properties not set");
}

TEST(ConnectionHandle, ValidateBYOIDPropertiesFailCredSrcNotSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  // BYOID Properties
  dsn_section["BYOID_AUDIENCEURL"] = kAudienceUrl;
  dsn_section["BYOID_POOLUSERPROJECT"] = kUserPoolProject;
  dsn_section["BYOID_SUBJECTTOKENTYPE"] = kSubTokenType;
  dsn_section["BYOID_TOKENURL"] = kTokenUrl;

  conn_handle.SetUp(dsn_section, kDsnName);
  auto result = conn_handle.ValidateDsnBYOIDProperties();

  EXPECT_EQ(result.message, "Required BYOID properties not set");
}

TEST(ConnectionHandle, ValidateBYOIDPropertiesSuccessSubTokenTypeNotSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  // BYOID Properties
  dsn_section["BYOID_AUDIENCEURL"] = kAudienceUrl;
  dsn_section["BYOID_CREDENTIALSOURCE"] = kCredsSource;
  dsn_section["BYOID_POOLUSERPROJECT"] = kUserPoolProject;
  dsn_section["BYOID_TOKENURL"] = kTokenUrl;

  conn_handle.SetUp(dsn_section, kDsnName);
  auto result = conn_handle.ValidateDsnBYOIDProperties();
  EXPECT_TRUE(result.ok());
}

TEST(ConnectionHandle, ValidateBYOIDPropertiesFailInvalidSubTokenType) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  // BYOID Properties
  dsn_section["BYOID_AUDIENCEURL"] = kAudienceUrl;
  dsn_section["BYOID_CREDENTIALSOURCE"] = kCredsSource;
  dsn_section["BYOID_POOLUSERPROJECT"] = kUserPoolProject;
  dsn_section["BYOID_SUBJECTTOKENTYPE"] = "invalid";
  dsn_section["BYOID_TOKENURL"] = kTokenUrl;

  conn_handle.SetUp(dsn_section, kDsnName);
  auto result = conn_handle.ValidateDsnBYOIDProperties();
  EXPECT_EQ(result.message, "Invalid subject token type");
}

TEST(ConnectionHandle, ValidateBYOIDPropertiesFailMalformedOrNonObjectCredSrc) {
  auto invalid_json = ConnectionHandle::ValidateBYOIDProperties(
      kAudienceUrl, "not-json", kSubTokenType);
  EXPECT_EQ(invalid_json.sql_state, SQLStates::k_HY000());
  EXPECT_EQ(invalid_json.message,
            "BYOID_CREDENTIALSOURCE is not a valid JSON string");

  for (std::string const& payload :
       {"null", "true", "123", R"("text")", R"([1,2])", "{}"}) {
    auto non_object = ConnectionHandle::ValidateBYOIDProperties(
        kAudienceUrl, payload, kSubTokenType);
    EXPECT_EQ(non_object.sql_state, SQLStates::k_HY000())
        << "payload=" << payload;
    EXPECT_EQ(non_object.message,
              "BYOID_CREDENTIALSOURCE must be a non-empty JSON object")
        << "payload=" << payload;
  }
}

TEST(ConnectionHandle, DsnSetupJobCreationRequired) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["JOBCREATIONMODE"] = "1";

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_TRUE(actual.is_job_creation_required);
}

TEST(ConnectionHandle, DsnSetupJobCreationDefault) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["JOBCREATIONMODE"] = "9";

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_FALSE(actual.is_job_creation_required);
}

TEST(ConnectionHandle, DsnSetupSessionsEnabledAnyString) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["ENABLESESSION"] = "aaaaaa";

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_TRUE(actual.sessions_enabled);
}

TEST(ConnectionHandle, DsnSetupSessionsEnabledTrue) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["ENABLESESSION"] = "1";

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_TRUE(actual.sessions_enabled);
}

TEST(ConnectionHandle, DsnSetupSessionsEnabledFalse) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["ENABLESESSION"] = "0";

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_FALSE(actual.sessions_enabled);
}

TEST(ConnectionHandle, DsnSetupSetCurrentCatalog) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["CATALOG"] = kDsnCatalog;

  conn_handle.SetUp(dsn_section, kDsnName);

  SQLCHAR buf_out[256];
  auto status =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 256, nullptr);
  std::string actual_val(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(actual_val, kDsnCatalog);
}

TEST(ConnectionHandle, DsnSetupNotSetCurrentCatalogSetBefore) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["CATALOG"] = kDsnCatalog;

  SQLCHAR buf[256] = "test";
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(buf), 4);
  ASSERT_TRUE(status_record.ok());

  conn_handle.SetUp(dsn_section, kDsnName);

  SQLCHAR buf_out[256];
  auto status =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 256, nullptr);
  std::string actual_val(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(actual_val, "test");
}

TEST(ConnectionHandle, DsnSetupSQLDialectNotSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_FALSE(actual.is_bq_legacy_sql);
}

TEST(ConnectionHandle, DsnSetupListProjectsParentNotSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_TRUE(actual.list_projects_parent.empty());
}

TEST(ConnectionHandle, DsnSetupListProjectsParentSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;

  dsn_section["LISTPROJECTSPARENT"] = kDsnListProjectsParent;
  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_EQ(actual.list_projects_parent, kDsnListProjectsParent);
}

TEST(ConnectionHandle, DsnSetupAllowedProjectsNotSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;

  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_TRUE(actual.allowed_projects.empty());
}

TEST(ConnectionHandle, DsnSetupAllowedProjectsSet) {
  ConnectionHandle conn_handle;
  Section dsn_section;

  dsn_section["ALLOWEDPROJECTS"] = "project-1,project-2";
  conn_handle.SetUp(dsn_section, kDsnName);

  Dsn actual = conn_handle.GetDsn();
  EXPECT_EQ(actual.allowed_projects, "project-1,project-2");
  // AdditionalProjects and AllowedProjects are independent settings.
  EXPECT_TRUE(actual.additional_projects.empty());
}

TEST(ConnectionHandle, SetAttributeSuccessSQLUInt) {
  ConnectionHandle conn_handle;

  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_ACCESS_MODE, reinterpret_cast<SQLPOINTER>(SQL_MODE_READ_ONLY),
      0);
  EXPECT_TRUE(status_record.ok());
}
TEST(ConnectionHandle, SetAttributeSuccessSQLChar) {
  ConnectionHandle conn_handle;

  SQLCHAR buf[256] = "test";
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(buf), 4);
  EXPECT_TRUE(status_record.ok());
}

TEST(ConnectionHandle, SetAttributeSuccessSQLULen) {
  ConnectionHandle conn_handle;

  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_ASYNC_ENABLE, reinterpret_cast<SQLPOINTER>(SQL_ASYNC_ENABLE_OFF),
      0);
  EXPECT_TRUE(status_record.ok());
}

TEST(ConnectionHandle, SetAttributeSuccessSQLIntBitmask) {
  ConnectionHandle conn_handle;

  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_TXN_ISOLATION,
      reinterpret_cast<SQLPOINTER>(SQL_TRANSACTION_SERIALIZABLE), 0);
  EXPECT_TRUE(status_record.ok());
}

TEST(ConnectionHandle, SetAttributeFailUnsupportedSetAttribute) {
  ConnectionHandle conn_handle;
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_TRANSLATE_OPTION, reinterpret_cast<SQLPOINTER>(1), 0);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY092());
}

TEST(ConnectionHandle, SetAttributeFailUnSupportedAttribute) {
  ConnectionHandle conn_handle;
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_ODBC_CURSORS, reinterpret_cast<SQLPOINTER>(1), 0);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY092());
}

TEST(ConnectionHandle, SetAttributeFailInvalidAttributeValue) {
  ConnectionHandle conn_handle;

  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_ACCESS_MODE, reinterpret_cast<SQLPOINTER>(2), 0);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY024());
}

TEST(ConnectionHandle, SetAttributeFailNegativeStringLen) {
  ConnectionHandle conn_handle;

  SQLCHAR catalog[256] = "test";
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(catalog), -1);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
}

TEST(ConnectionHandle, SetAttributeFailInvalidStringLen) {
  ConnectionHandle conn_handle;

  SQLCHAR catalog[256] = "test";
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(catalog), 2);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY090());
}

TEST(ConnectionHandle, SetAttributeFailInvalidStringValue) {
  ConnectionHandle conn_handle;

  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, static_cast<SQLPOINTER>(nullptr), 0);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY009());
}

TEST(ConnectionHandle, GetAttributeFailUnsupportedGetAttribute) {
  ConnectionHandle conn_handle;
  SQLULEN val;
  SQLINTEGER str_len;
  auto status_record =
      conn_handle.GetAttribute(SQL_ATTR_ODBC_CURSORS, &val, 0, &str_len);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY092());
}

TEST(ConnectionHandle, GetAttributeFailInvalidConnectionBehavior) {
  ConnectionHandle conn_handle;
  SQLUINTEGER val;
  SQLINTEGER str_len;
  auto status_record =
      conn_handle.GetAttribute(SQL_ATTR_CONNECTION_DEAD, &val, 0, &str_len);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_08003());
}

TEST(ConnectionHandle, GetAttributeSuccessSQLUInteger) {
  ConnectionHandle conn_handle;
  SQLUINTEGER val;
  SQLINTEGER str_len;
  auto expected_len = sizeof(SQLUINTEGER);
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_ACCESS_MODE, reinterpret_cast<SQLPOINTER>(SQL_MODE_READ_ONLY),
      0);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_ACCESS_MODE, &val, 0, &str_len);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(val, (SQLUINTEGER)SQL_MODE_READ_ONLY);
  EXPECT_EQ(str_len, expected_len);
}
TEST(ConnectionHandle, GetAttributeSuccessSQLULEN) {
  ConnectionHandle conn_handle;
  SQLULEN val;
  SQLINTEGER str_len;
  auto expected_len = sizeof(SQLULEN);
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_ASYNC_ENABLE, reinterpret_cast<SQLPOINTER>(SQL_ASYNC_ENABLE_OFF),
      0);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_ASYNC_ENABLE, &val, 0, &str_len);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(val, (SQLUINTEGER)SQL_ASYNC_ENABLE_OFF);
  EXPECT_EQ(str_len, expected_len);
}

TEST(ConnectionHandle, GetAttributeSuccessSQLIntBitmask) {
  ConnectionHandle conn_handle;
  SQLINTEGER val;
  SQLINTEGER str_len;
  auto expected_len = sizeof(SQLINTEGER);
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_TXN_ISOLATION,
      reinterpret_cast<SQLPOINTER>(SQL_TRANSACTION_SERIALIZABLE), 0);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_TXN_ISOLATION, &val, 0, &str_len);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(val, (SQLUINTEGER)SQL_TRANSACTION_SERIALIZABLE);
  EXPECT_EQ(str_len, expected_len);
}

TEST(ConnectionHandle, GetAttributeIsolationLevelGetOnlySupportedOne) {
  ConnectionHandle conn_handle;
  SQLINTEGER val;
  SQLINTEGER str_len;
  auto expected_len = sizeof(SQLINTEGER);
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_TXN_ISOLATION,
      reinterpret_cast<SQLPOINTER>(SQL_TRANSACTION_READ_COMMITTED), 0);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_TXN_ISOLATION, &val, 0, &str_len);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(val, (SQLUINTEGER)SQL_TRANSACTION_SERIALIZABLE);
  EXPECT_EQ(str_len, expected_len);
}

TEST(ConnectionHandle, GetAttributeSuccessSQLCharDestBufferGT) {
  ConnectionHandle conn_handle;
  SQLCHAR buf_in[256] = "test";
  SQLCHAR buf_out[256];
  SQLINTEGER str_len;
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(buf_in), 4);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 5, &str_len);
  EXPECT_TRUE(status_record.ok());
  std::string actual_val(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(actual_val, "test");
  EXPECT_EQ(str_len, 4);

  // Parity with existing Driver:
  // Modifying the input values should have no effect on the attribute stored.
  buf_in[0] = 'a';

  status_record =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 5, &str_len);
  EXPECT_TRUE(status_record.ok());
  std::string actual_val2(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(actual_val2, "test");
  EXPECT_EQ(str_len, 4);

  buf_in[0] = 'a';
  status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(buf_in), 4);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 5, &str_len);
  EXPECT_TRUE(status_record.ok());
  std::string actual_val3(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(actual_val3, "aest");
  EXPECT_EQ(str_len, 4);
}

TEST(ConnectionHandle, GetAttributeSuccessSQLCharDestBufferSmaller) {
  ConnectionHandle conn_handle;
  SQLCHAR buf_in[256] = "test";
  SQLCHAR buf_out[256];
  SQLINTEGER str_len;
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(buf_in), 4);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 3, &str_len);
  EXPECT_FALSE(status_record.ok());
  std::string actual_val(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(status_record.sql_state, SQLStates::k_01004());
  EXPECT_EQ(actual_val, "te");
}

TEST(ConnectionHandle, GetAttributeSuccessSQLCharDestBufferEQ) {
  ConnectionHandle conn_handle;
  SQLCHAR buf_in[256] = "test";
  SQLCHAR buf_out[256];
  SQLINTEGER str_len;
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(buf_in), 4);
  EXPECT_TRUE(status_record.ok());
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 4, &str_len);
  EXPECT_FALSE(status_record.ok());
  std::string actual_val(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(status_record.sql_state, SQLStates::k_01004());
  EXPECT_EQ(actual_val, "tes");
}

TEST(ConnectionHandle, GetAttributeUnsetStringReturnsEmptyWithoutStackLeak) {
  ConnectionHandle conn_handle;
  SQLCHAR buf_out[64];
  std::memset(buf_out, 0xAA, sizeof(buf_out));
  SQLINTEGER str_len = -1;

  auto status_record = conn_handle.GetAttribute(
      SQL_ATTR_CURRENT_CATALOG, buf_out, sizeof(buf_out), &str_len);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(buf_out[0], '\0');
  EXPECT_EQ(str_len, 0);

  std::memset(buf_out, 0xAA, sizeof(buf_out));
  str_len = -1;
  status_record = conn_handle.GetAttribute(SQL_ATTR_TRACEFILE, buf_out,
                                           sizeof(buf_out), &str_len);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(buf_out[0], '\0');
  EXPECT_EQ(str_len, 0);
}

TEST(ConnectionHandle, SetAttributeSetTwice) {
  ConnectionHandle conn_handle;

  SQLCHAR buf_in[256] = "test";
  auto status_record = conn_handle.SetAttribute(
      SQL_ATTR_CURRENT_CATALOG, reinterpret_cast<SQLPOINTER>(buf_in), SQL_NTS);
  EXPECT_TRUE(status_record.ok());

  SQLCHAR buf_out[256];
  status_record =
      conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out, 256, nullptr);
  EXPECT_TRUE(status_record.ok());
  std::string actual_val(reinterpret_cast<char*>(buf_out));
  EXPECT_EQ(actual_val, "test");

  SQLCHAR buf_in_2[256] = "test_2";
  status_record =
      conn_handle.SetAttribute(SQL_ATTR_CURRENT_CATALOG,
                               reinterpret_cast<SQLPOINTER>(buf_in_2), SQL_NTS);
  EXPECT_TRUE(status_record.ok());

  SQLCHAR buf_out_2[256];
  status_record = conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out_2,
                                           256, nullptr);
  EXPECT_TRUE(status_record.ok());
  std::string actual_val_2(reinterpret_cast<char*>(buf_out_2));
  EXPECT_EQ(actual_val_2, "test_2");
}

TEST(ConnectionHandle, ValidateExternalUserSuccessByoidWithPoolUser) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_aud_url = "test-aud";
  auth.conn_props.byoid_creds_src = R"({"file": "test-creds"})";
  auth.conn_props.byoid_subj_token_type = kSubTokenTypeDefault;
  auth.conn_props.byoid_pool_user_project = "test-pool-user-project";
  auth.conn_props.byoid_token_url = kDefaultTokenUrl;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_TRUE(status.ok());
}

TEST(ConnectionHandle, ValidateExternalUserSuccessByoidWithoutPoolUser) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_aud_url = "test-aud";
  auth.conn_props.byoid_creds_src = R"({"file": "test-creds"})";
  auth.conn_props.byoid_subj_token_type = kSubTokenTypeDefault;
  auth.conn_props.byoid_token_url = kDefaultTokenUrl;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_TRUE(status.ok());
}

TEST(ConnectionHandle, ValidateExternalUserSuccessJson) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.credentials_file_path = "path-to-file";

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_TRUE(status.ok());
}

TEST(ConnectionHandle, ValidateExternalUserSuccessNotExternalUser) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kServiceAccount;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_TRUE(status.ok());
}

TEST(ConnectionHandle, ValidateExternalUserFailByoid) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_aud_url = "test-aud";
  auth.conn_props.byoid_creds_src = "test-creds";
  auth.conn_props.byoid_subj_token_type = "invalid";
  auth.conn_props.byoid_token_url = kDefaultTokenUrl;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(status.message, "Invalid subject token type");
}

TEST(ConnectionHandle, ValidateExternalUserFailJson) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(status.message, "Required BYOID properties not set");
}

TEST(ConnectionHandle,
     ValidateExternalUserSuccessJsonWithIncorrectByoidProperties) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.credentials_file_path = "path-to-file";
  // KeyFilePath takes precedence, so these incorrect/empty BYOID properties
  // should be ignored.
  auth.conn_props.byoid_aud_url = "";
  auth.conn_props.byoid_creds_src = "";
  auth.conn_props.byoid_subj_token_type = "invalid";

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_TRUE(status.ok());
}

TEST(ConnectionHandle, ValidateExternalUserFailByoidAudienceNotSet) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_creds_src = "test-creds";
  auth.conn_props.byoid_subj_token_type = kSubTokenTypeDefault;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(status.message, "Required BYOID properties not set");
}

TEST(ConnectionHandle, ValidateExternalUserFailByoidCredSourceNotSet) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_aud_url = "test-aud";
  auth.conn_props.byoid_subj_token_type = kSubTokenTypeDefault;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(status.message, "Required BYOID properties not set");
}

TEST(ConnectionHandle, ValidateExternalUserSuccessByoidJwtToken) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_aud_url = "test-aud";
  auth.conn_props.byoid_creds_src = R"({"file": "test-creds"})";
  auth.conn_props.byoid_subj_token_type =
      odbc_bigquery_client_interface::kSubTokenTypeJWT;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_TRUE(status.ok());
}

TEST(ConnectionHandle, ValidateExternalUserSuccessByoidSaml2Token) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_aud_url = "test-aud";
  auth.conn_props.byoid_creds_src = R"({"file": "test-creds"})";
  auth.conn_props.byoid_subj_token_type =
      odbc_bigquery_client_interface::kSubTokenTypeSaml2;

  StatusRecord status = ConnectionHandle::ValidateExternalUser(auth);
  EXPECT_TRUE(status.ok());
}

TEST(ConnectionHandle, ValidateExternalUserReusesProvidedHostPolicy) {
  Authentication auth;
  auth.conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  auth.conn_props.byoid_aud_url = "test-aud";
  auth.conn_props.byoid_creds_src = R"({"file": "test-creds"})";
  auth.conn_props.byoid_subj_token_type = kSubTokenTypeDefault;

  // Explicit kDisabled blocks External User authentication.
  StatusRecord disabled_status =
      ConnectionHandle::ValidateExternalUser(auth, ByoidHostPolicy::kDisabled);
  EXPECT_FALSE(disabled_status.ok());
  EXPECT_EQ(disabled_status.sql_state, SQLStates::k_HY000());
  EXPECT_NE(
      disabled_status.message.find("disabled by host administrator policy"),
      std::string::npos);

  // Explicit kAllow is honored without re-evaluating GetByoidHostPolicy().
  StatusRecord allow_status =
      ConnectionHandle::ValidateExternalUser(auth, ByoidHostPolicy::kAllow);
  EXPECT_TRUE(allow_status.ok());
}

TEST(ConnectionHandle, DsnSetupQueryPropertiesParsedCorrectly) {
  Section dsn_section;
  dsn_section["QUERYPROPERTIES"] = "key1=value1, key2=value2";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN");

  std::vector<ConnectionProperty> const& props_vec =
      handle.GetDsn().connection_properties;
  ASSERT_EQ(props_vec.size(), 2);

  ConnectionProperty const& prop0 = props_vec[0];
  ConnectionProperty const& prop1 = props_vec[1];

  EXPECT_EQ(prop0.key, "key1");
  EXPECT_EQ(prop0.value, "value1");
  EXPECT_EQ(prop1.key, "key2");
  EXPECT_EQ(prop1.value, "value2");
}

TEST(ConnectionHandle, DsnSetupQueryPropertiesEmptyString) {
  Section dsn_section;
  dsn_section["QUERYPROPERTIES"] = "";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN_EmptyQueryProps");

  EXPECT_TRUE(handle.GetDsn().connection_properties.empty());
}

TEST(ConnectionHandle, DsnSetupQuotaProjectIdSpecified) {
  Section dsn_section;
  dsn_section["CATALOG"] = "my-project";
  dsn_section["QUOTAPROJECTID"] = "my-quota-project";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN");

  EXPECT_EQ(handle.GetDsn().quota_project_id, "my-quota-project");
}

TEST(ConnectionHandle, DsnSetupQuotaProjectIdNotSpecified) {
  Section dsn_section;
  dsn_section["CATALOG"] = "my-project";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN");

  EXPECT_EQ(handle.GetDsn().quota_project_id, "");
}

TEST(ConnectionHandle, DsnSetupMaximumBytesBilledSpecified) {
  Section dsn_section;
  dsn_section["CATALOG"] = "my-project";
  // 1 TiB: larger than SQLUINTEGER can hold, which a byte count must support.
  dsn_section["MAXIMUMBYTESBILLED"] = "1099511627776";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN");

  EXPECT_EQ(handle.GetDsn().maximum_bytes_billed, 1099511627776);
}

TEST(ConnectionHandle, DsnSetupMaximumBytesBilledNotSpecified) {
  Section dsn_section;
  dsn_section["CATALOG"] = "my-project";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN");

  // Unset leaves the field at 0, which keeps it out of the request entirely.
  EXPECT_EQ(handle.GetDsn().maximum_bytes_billed, 0);
}

TEST(ConnectionHandle, DsnSetupMaximumBytesBilledInvalidIsIgnored) {
  Section dsn_section;
  dsn_section["CATALOG"] = "my-project";
  dsn_section["MAXIMUMBYTESBILLED"] = "not-a-number";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN");

  // A malformed value must not silently become a limit, and must not throw.
  EXPECT_EQ(handle.GetDsn().maximum_bytes_billed, 0);
}

TEST(ConnectionHandle, DsnSetupQuotaProjectIdExplicitlyEmpty) {
  Section dsn_section;
  dsn_section["CATALOG"] = "my-project";
  dsn_section["QUOTAPROJECTID"] = "";

  ConnectionHandle handle;
  handle.SetUp(dsn_section, "TestDSN");

  EXPECT_EQ(handle.GetDsn().quota_project_id, "");
}

TEST(ConnectionHandle, DisconnectClearsSessionAndTransactionState) {
  ConnectionHandle conn_handle;
  conn_handle.SetSessionId("session-a");
  conn_handle.SetTransactionActive(true);
  ASSERT_TRUE(conn_handle.IsSessionStarted());
  ASSERT_TRUE(conn_handle.IsTransactionActive());

  conn_handle.Disconnect();

  EXPECT_FALSE(conn_handle.IsConnected());
  EXPECT_FALSE(conn_handle.IsSessionStarted());
  EXPECT_TRUE(conn_handle.GetSessionId().empty());
  EXPECT_FALSE(conn_handle.IsTransactionActive());
}

TEST(ConnectionHandle, SetUpClearsSessionAndTransactionState) {
  ConnectionHandle conn_handle;
  conn_handle.SetSessionId("session-a");
  conn_handle.SetTransactionActive(true);

  Section dsn_section;
  dsn_section["CATALOG"] = "project-b";
  conn_handle.SetUp(dsn_section, kDsnName);

  EXPECT_FALSE(conn_handle.IsSessionStarted());
  EXPECT_TRUE(conn_handle.GetSessionId().empty());
  EXPECT_FALSE(conn_handle.IsTransactionActive());
}

TEST(ConnectionHandle, SetUpResetsDsnFieldsOnReconnect) {
  ConnectionHandle conn_handle;

  Section first_dsn;
  first_dsn["CATALOG"] = "project-a";
  first_dsn["DEFAULTDATASET"] = "dataset-a";
  first_dsn["ENABLESESSION"] = "1";
  first_dsn["USEQUERYCACHE"] = "0";
  first_dsn["FILTERTABLESONDEFAULTDATASET"] = "1";
  first_dsn["ROWSFETCHEDPERBLOCK"] = "50";
  first_dsn["DEFAULTSTRINGCOLUMNLENGTH"] = "128";
  first_dsn["MAXIMUMBYTESBILLED"] = "1000";
  first_dsn["QUERYPROPERTIES"] = "key1=val1";
  conn_handle.SetUp(first_dsn, "DsnA");

  Section second_dsn;
  second_dsn["CATALOG"] = "project-b";
  conn_handle.SetUp(second_dsn, "DsnB");

  Dsn actual = conn_handle.GetDsn();
  EXPECT_EQ(actual.catalog, "project-b");
  EXPECT_TRUE(actual.default_dataset.empty());
  EXPECT_FALSE(actual.sessions_enabled);
  EXPECT_TRUE(actual.is_query_cache);
  EXPECT_FALSE(actual.filter_tables_on_default_dataset);
  EXPECT_EQ(actual.row_fetched_per_block, 100000);
  EXPECT_EQ(actual.default_string_column_length, 16384);
  EXPECT_EQ(actual.maximum_bytes_billed, 0);
  EXPECT_TRUE(actual.connection_properties.empty());
}

TEST(ConnectionHandle, CurrentCatalogUnsetReturnsEmptyString) {
  ConnectionHandle conn_handle;
  SQLCHAR buf_out[256] = "sentinel";
  SQLINTEGER str_len = -1;

  auto status = conn_handle.GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                         sizeof(buf_out), &str_len);
  EXPECT_TRUE(status.ok());
  EXPECT_EQ(str_len, 0);
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "");
}

TEST(ConnectionHandle, CurrentCatalogRefreshedOnReconnectWhenNotAppSet) {
  ConnectionHandle conn_handle;
  SQLCHAR buf_out[256] = {};
  SQLINTEGER str_len = -1;

  Section first_dsn;
  first_dsn["CATALOG"] = "project-a";
  conn_handle.SetUp(first_dsn, "DsnA");
  ASSERT_TRUE(conn_handle
                  .GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                sizeof(buf_out), &str_len)
                  .ok());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "project-a");

  conn_handle.Disconnect();

  Section second_dsn;
  second_dsn["CATALOG"] = "project-b";
  conn_handle.SetUp(second_dsn, "DsnB");
  ASSERT_TRUE(conn_handle
                  .GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                sizeof(buf_out), &str_len)
                  .ok());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "project-b");

  conn_handle.Disconnect();

  Section third_dsn;
  conn_handle.SetUp(third_dsn, "DsnC");
  ASSERT_TRUE(conn_handle
                  .GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                sizeof(buf_out), &str_len)
                  .ok());
  EXPECT_EQ(str_len, 0);
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "");
}

TEST(ConnectionHandle,
     AppSetCurrentCatalogPersistsAcrossDisconnectAndResetsOnResetConnection) {
  ConnectionHandle conn_handle;
  SQLCHAR buf_out[256] = {};

  Section first_dsn;
  first_dsn["CATALOG"] = "project-a";
  conn_handle.SetUp(first_dsn, "DsnA");

  SQLCHAR app_catalog[256] = "app-catalog";
  ASSERT_TRUE(conn_handle
                  .SetAttribute(SQL_ATTR_CURRENT_CATALOG,
                                reinterpret_cast<SQLPOINTER>(app_catalog),
                                SQL_NTS)
                  .ok());

  conn_handle.Disconnect();
  ASSERT_TRUE(conn_handle
                  .GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                sizeof(buf_out), nullptr)
                  .ok());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "app-catalog");

  Section second_dsn;
  second_dsn["CATALOG"] = "project-b";
  conn_handle.SetUp(second_dsn, "DsnB");
  ASSERT_TRUE(conn_handle
                  .GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                sizeof(buf_out), nullptr)
                  .ok());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "app-catalog");

  ASSERT_TRUE(conn_handle
                  .SetAttribute(
                      SQL_ATTR_RESET_CONNECTION,
                      reinterpret_cast<SQLPOINTER>(SQL_RESET_CONNECTION_YES), 0)
                  .ok());
  ASSERT_TRUE(conn_handle
                  .GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                sizeof(buf_out), nullptr)
                  .ok());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "project-b");
}

TEST(ConnectionHandle, ResetConnectionRestoresDefaultsAndClearsSessionState) {
  ConnectionHandle conn_handle;
  Section dsn_section;
  dsn_section["CATALOG"] = "project-a";
  dsn_section["ENABLESESSION"] = "1";
  conn_handle.SetUp(dsn_section, kDsnName);

  ASSERT_TRUE(
      conn_handle
          .SetAttribute(SQL_ATTR_ACCESS_MODE,
                        reinterpret_cast<SQLPOINTER>(SQL_MODE_READ_ONLY), 0)
          .ok());
  ASSERT_TRUE(
      conn_handle
          .SetAttribute(SQL_ATTR_AUTOCOMMIT,
                        reinterpret_cast<SQLPOINTER>(SQL_AUTOCOMMIT_OFF), 0)
          .ok());
  SQLCHAR override_catalog[256] = "override-catalog";
  ASSERT_TRUE(conn_handle
                  .SetAttribute(SQL_ATTR_CURRENT_CATALOG,
                                reinterpret_cast<SQLPOINTER>(override_catalog),
                                SQL_NTS)
                  .ok());
  conn_handle.SetSessionId("session-1");
  conn_handle.SetTransactionActive(true);

  auto status = conn_handle.SetAttribute(
      SQL_ATTR_RESET_CONNECTION,
      reinterpret_cast<SQLPOINTER>(SQL_RESET_CONNECTION_YES), 0);
  ASSERT_TRUE(status.ok());

  EXPECT_FALSE(conn_handle.IsSessionStarted());
  EXPECT_TRUE(conn_handle.GetSessionId().empty());
  EXPECT_FALSE(conn_handle.IsTransactionActive());

  SQLUINTEGER access_mode = 0;
  ASSERT_TRUE(
      conn_handle.GetAttribute(SQL_ATTR_ACCESS_MODE, &access_mode, 0, nullptr)
          .ok());
  EXPECT_EQ(access_mode, static_cast<SQLUINTEGER>(SQL_MODE_READ_WRITE));

  SQLUINTEGER autocommit = 0;
  ASSERT_TRUE(
      conn_handle.GetAttribute(SQL_ATTR_AUTOCOMMIT, &autocommit, 0, nullptr)
          .ok());
  EXPECT_EQ(autocommit, static_cast<SQLUINTEGER>(SQL_AUTOCOMMIT_ON));

  SQLCHAR buf_out[256] = {};
  ASSERT_TRUE(conn_handle
                  .GetAttribute(SQL_ATTR_CURRENT_CATALOG, buf_out,
                                sizeof(buf_out), nullptr)
                  .ok());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buf_out)), "project-a");
}

TEST(ConnectionHandle, ResetConnectionRejectsInvalidValueAndGetAttribute) {
  ConnectionHandle conn_handle;
  ASSERT_TRUE(
      conn_handle
          .SetAttribute(SQL_ATTR_ACCESS_MODE,
                        reinterpret_cast<SQLPOINTER>(SQL_MODE_READ_ONLY), 0)
          .ok());
  conn_handle.SetSessionId("session-1");

  auto zero_status = conn_handle.SetAttribute(
      SQL_ATTR_RESET_CONNECTION, reinterpret_cast<SQLPOINTER>(0), 0);
  EXPECT_FALSE(zero_status.ok());
  EXPECT_EQ(zero_status.sql_state, SQLStates::k_HY024());

  auto invalid_status = conn_handle.SetAttribute(
      SQL_ATTR_RESET_CONNECTION, reinterpret_cast<SQLPOINTER>(2), 0);
  EXPECT_FALSE(invalid_status.ok());
  EXPECT_EQ(invalid_status.sql_state, SQLStates::k_HY024());

  // Failed resets must not clear existing attributes or session state.
  EXPECT_TRUE(conn_handle.IsSessionStarted());
  SQLUINTEGER access_mode = 0;
  ASSERT_TRUE(
      conn_handle.GetAttribute(SQL_ATTR_ACCESS_MODE, &access_mode, 0, nullptr)
          .ok());
  EXPECT_EQ(access_mode, static_cast<SQLUINTEGER>(SQL_MODE_READ_ONLY));

  SQLUINTEGER reset_val = 0;
  auto get_status = conn_handle.GetAttribute(SQL_ATTR_RESET_CONNECTION,
                                             &reset_val, 0, nullptr);
  EXPECT_FALSE(get_status.ok());
  EXPECT_EQ(get_status.sql_state, SQLStates::k_HY092());
}

TEST(ConnectionHandle, DsnSetupSkipHtapiArrowValidationParsing) {
  auto parse_value = [](std::string const& value) {
    Section dsn_section;
    dsn_section["SKIPHTAPIARROWVALIDATION"] = value;
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    return handle.GetDsn().skip_htapi_arrow_validation;
  };

  EXPECT_TRUE(parse_value("1"));
  EXPECT_TRUE(parse_value("true"));
  EXPECT_TRUE(parse_value("TRUE"));
  EXPECT_TRUE(parse_value("True"));
  EXPECT_FALSE(parse_value("0"));
  EXPECT_FALSE(parse_value("false"));
  EXPECT_FALSE(parse_value(""));
  EXPECT_FALSE(parse_value("invalid"));
}

TEST(ConnectionHandle, ShouldValidateHtapiArrowBatchesPolicy) {
  // Default (no PSC): validation disabled.
  {
    Section dsn_section;
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(ShouldValidateHtapiArrowBatches(handle.GetDsn()));
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled without READ_API override (HTAPI uses default googleapis.com):
  // validation disabled.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "BIGQUERY=https://bigquery.us-east1.rep.googleapis.com/";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled with googleapis.com READ_API endpoint: validation disabled.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "BIGQUERY=https://bigquery.us-east1.rep.googleapis.com/,"
        "READ_API=bigquerystorage.us-east1.rep.googleapis.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled with *.p.googleapis.com READ_API endpoint: validation disabled.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "READ_API=bigquerystorage-mypsc.p.googleapis.com:443";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled with custom non-googleapis.com READ_API endpoint: validation
  // enabled by default.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "BIGQUERY=https://custom.corp.internal/,"
        "READ_API=custom-psc.corp.internal:443";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());

    // Copy and move preserve cached validation flag.
    ConnectionHandle copied(handle);
    EXPECT_TRUE(copied.ShouldValidateHtapiArrowBatches());
    ConnectionHandle moved(std::move(copied));
    EXPECT_TRUE(moved.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled with custom READ_API endpoint + SkipHtapiArrowValidation=1:
  // user override disables validation.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "READ_API=custom-psc.corp.internal:443";
    dsn_section["SKIPHTAPIARROWVALIDATION"] = "1";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled with custom READ_API endpoint + SkipHtapiArrowValidation=0:
  // validation remains enabled.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "READ_API=custom-psc.corp.internal";
    dsn_section["SKIPHTAPIARROWVALIDATION"] = "0";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled with spoofed or plaintext http READ_API endpoint: validation
  // enabled.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "READ_API=http://bigquerystorage.googleapis.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());
  }
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "READ_API=bigquerystorage.googleapis.com.evil.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled without READ_API but with GCD targeting a non-googleapis.com
  // universe domain: validation enabled unless overridden.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "BIGQUERY=https://bigquery.tpc.example.com/";
    dsn_section["ENABLEGCD"] = "1";
    dsn_section["UNIVERSEDOMAIN"] = "tpc.example.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());

    dsn_section["SKIPHTAPIARROWVALIDATION"] = "true";
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // PSC enabled without READ_API and non-googleapis.com UniverseDomain without
  // EnableGCD=1: validation enabled because UniverseDomain is honored directly.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "BIGQUERY=https://bigquery.tpc.example.com/";
    dsn_section["UNIVERSEDOMAIN"] = "tpc.example.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());
  }

  // Non-googleapis.com UniverseDomain with empty PSC and EnableGCD=0:
  // validation enabled because BigQueryReadClient routes to
  // bigquerystorage.<universe_domain>.
  {
    Section dsn_section;
    dsn_section["UNIVERSEDOMAIN"] = "tpc.example.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());

    dsn_section["ENABLEGCD"] = "1";
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());

    dsn_section["SKIPHTAPIARROWVALIDATION"] = "1";
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // Default googleapis.com UniverseDomain with empty PSC: validation disabled.
  for (std::string const& ud : {"googleapis.com", "GOOGLEAPIS.COM"}) {
    Section dsn_section;
    dsn_section["UNIVERSEDOMAIN"] = ud;
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches()) << "ud=" << ud;
  }

  // Spoofed UniverseDomain suffix with empty PSC: validation enabled.
  {
    Section dsn_section;
    dsn_section["UNIVERSEDOMAIN"] = "evilgoogleapis.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());
  }

  // Explicit googleapis.com PSC READ_API overrides non-googleapis.com
  // UniverseDomain: validation disabled.
  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "READ_API=bigquerystorage.us-east1.rep.googleapis.com";
    dsn_section["UNIVERSEDOMAIN"] = "tpc.example.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_FALSE(handle.ShouldValidateHtapiArrowBatches());
  }

  // Space-padded PSC READ_API keys are ignored by ODBCBQClient and must not
  // bypass UniverseDomain or earlier custom PSC READ_API validation.
  for (std::string const& psc : {"READ_API =bigquerystorage.googleapis.com",
                                 "BIGQUERY=https://bigquery.tpc.example.com/, "
                                 "READ_API=bigquerystorage.googleapis.com"}) {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] = psc;
    dsn_section["UNIVERSEDOMAIN"] = "tpc.example.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches()) << "psc=" << psc;
  }

  {
    Section dsn_section;
    dsn_section["PRIVATESERVICECONNECTURIS"] =
        "READ_API=custom-psc.corp.internal, "
        "READ_API=bigquerystorage.googleapis.com";
    ConnectionHandle handle;
    handle.SetUp(dsn_section, "TestDSN");
    EXPECT_TRUE(handle.ShouldValidateHtapiArrowBatches());
  }
}

TEST(ConnectionHandle,
     DsnSetupInvalidMaxThreadsAndMaxRetriesFallbackToDefault) {
  Section dsn_section;
  dsn_section["MAXTHREADS"] = "invalid";
  dsn_section["MAXRETRIES"] = "invalid";
#ifdef _WIN32
  dsn_section["USESYSTEMTRUSTSTORE"] = "invalid";
#endif

  ConnectionHandle handle;
  EXPECT_NO_THROW(handle.SetUp(dsn_section, "TestDSN"));
  EXPECT_EQ(handle.GetDsn().max_threads, kDefaultMaxThreads);
  EXPECT_EQ(handle.GetDsn().max_retries, kDefaultMaxRetries);
#ifdef _WIN32
  EXPECT_FALSE(handle.GetDsn().use_trust_store);
#endif

  dsn_section["MAXTHREADS"] = "-5";
  dsn_section["MAXRETRIES"] = "999999999999999999999";
#ifdef _WIN32
  dsn_section["USESYSTEMTRUSTSTORE"] = "999999999999999999999";
#endif
  EXPECT_NO_THROW(handle.SetUp(dsn_section, "TestDSN"));
  EXPECT_EQ(handle.GetDsn().max_threads, kDefaultMaxThreads);
  EXPECT_EQ(handle.GetDsn().max_retries, kDefaultMaxRetries);
#ifdef _WIN32
  EXPECT_FALSE(handle.GetDsn().use_trust_store);
#endif
}
}  // namespace google::cloud::odbc_bq_driver_internal
