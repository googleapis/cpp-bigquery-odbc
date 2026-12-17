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

#include "google/cloud/odbc/bq_client_interface/odbc_bq_client.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/common_options.h"
#include "google/cloud/universe_domain_options.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>

namespace google::cloud::odbc_bigquery_client_interface {

using google::cloud::odbc_bigquery_client_interface::ODBCBQClient;
using google::cloud::odbc_testing_utils::StatusRecordIs;
using ::testing::HasSubstr;
using ::testing::Not;

class ODBCBQClientTestPeer {
 public:
  static odbc_internal::StatusRecordOr<ODBCBQClient::ClientConnections>
  CreateClientConnections(ConnProps const& conn_props) {
    return ODBCBQClient::CreateClientConnections(conn_props);
  }
};

TEST(ODBCBQClient, CreateBQClientFailsWithInvalidCredentials) {
  auto odbc_bq_client =
      ODBCBQClient::CreateBQClient({OauthMechanism::kServiceAccount, ""});

  auto const expected_sql_state = odbc_internal::SQLStates::k_HY000();
  auto const expected_message =
      HasSubstr("The path to the file can't be empty");
  auto const expected_status =
      StatusRecordIs(expected_sql_state, expected_message);

  EXPECT_THAT(odbc_bq_client, expected_status);
}

TEST(ODBCBQClient, BigQueryPscEndpointOnlyAppliesToBigQueryRestClients) {
  ConnProps props{};
  props.auth_mechanism = OauthMechanism::kApplicationDefault;
  props.quota_project_id = "test-quota-project";
  props.psc =
      "BIGQUERY=https://bigquery-psc.p.googleapis.com,"
      "READ_API=bigquerystorage-psc.p.googleapis.com:443";

  auto connections = ODBCBQClientTestPeer::CreateClientConnections(props);
  ASSERT_STATUS_RECORD_OK(connections);

  // BIGQUERY= endpoint applies to all BigQuery REST clients.
  EXPECT_EQ(connections->job_connection->options()
                .get<google::cloud::EndpointOption>(),
            "https://bigquery-psc.p.googleapis.com");
  EXPECT_EQ(connections->dataset_connection->options()
                .get<google::cloud::EndpointOption>(),
            "https://bigquery-psc.p.googleapis.com");
  EXPECT_EQ(connections->project_connection->options()
                .get<google::cloud::EndpointOption>(),
            "https://bigquery-psc.p.googleapis.com");
  EXPECT_EQ(connections->table_connection->options()
                .get<google::cloud::EndpointOption>(),
            "https://bigquery-psc.p.googleapis.com");

  // READ_API= endpoint applies to BigQuery Storage Read client.
  EXPECT_EQ(connections->bigquery_read_connection->options()
                .get<google::cloud::EndpointOption>(),
            "bigquerystorage-psc.p.googleapis.com:443");

  // Resource Manager and Service Usage clients must NOT reuse the BIGQUERY=
  // endpoint override from rest_options.
  EXPECT_EQ(connections->project_rm_connection->options()
                .get<google::cloud::EndpointOption>(),
            "cloudresourcemanager.googleapis.com");
  EXPECT_EQ(connections->service_usage_connection->options()
                .get<google::cloud::EndpointOption>(),
            "serviceusage.googleapis.com");

  // Base options such as UserProjectOption are still propagated.
  EXPECT_EQ(connections->project_rm_connection->options()
                .get<google::cloud::UserProjectOption>(),
            "test-quota-project");
  EXPECT_EQ(connections->service_usage_connection->options()
                .get<google::cloud::UserProjectOption>(),
            "test-quota-project");
}

TEST(ODBCBQClient,
     ResourceManagerAndServiceUsageUseUniverseDomainInsteadOfBigQueryPsc) {
  ConnProps props{};
  props.auth_mechanism = OauthMechanism::kApplicationDefault;
  props.gcd.enable_gcd = true;
  props.gcd.universe_domain = "custom.example.com";
  props.psc = "BIGQUERY=https://bigquery-psc.p.custom.example.com";

  auto connections = ODBCBQClientTestPeer::CreateClientConnections(props);
  ASSERT_STATUS_RECORD_OK(connections);

  EXPECT_EQ(connections->job_connection->options()
                .get<google::cloud::EndpointOption>(),
            "https://bigquery-psc.p.custom.example.com");
  EXPECT_EQ(connections->project_rm_connection->options()
                .get<google::cloud::EndpointOption>(),
            "cloudresourcemanager.custom.example.com");
  EXPECT_EQ(connections->service_usage_connection->options()
                .get<google::cloud::EndpointOption>(),
            "serviceusage.custom.example.com");
}

TEST(ODBCBQClient, ExternalUserRedactsGetOAuth2TokenErrors) {
  ConnProps props{};
  props.auth_mechanism = OauthMechanism::kExternalUser;
  props.byoid_aud_url = "//iam.googleapis.com/projects/123/locations/global";
  props.byoid_creds_src =
      R"({"file": "/nonexistent/secret-byoid-token-path-marker"})";
  props.byoid_subj_token_type = kSubTokenTypeDefault;
  props.byoid_token_url = kDefaultTokenUrl;

  auto odbc_bq_client = ODBCBQClient::CreateBQClient(props);
  ASSERT_STATUS_RECORD_OK(odbc_bq_client);

  auto token = (*odbc_bq_client)->GetOAuth2Token();
  ASSERT_FALSE(token.Ok());
  EXPECT_THAT(token.GetStatusRecord().message,
              HasSubstr("Failed to obtain OAuth2 access token"));
  EXPECT_THAT(token.GetStatusRecord().message,
              Not(HasSubstr("secret-byoid-token-path-marker")));
}

TEST(ODBCBQClient, ServiceAccountPreservesGetOAuth2TokenErrors) {
  auto key_path = std::filesystem::temp_directory_path() /
                  "odbc_bq_client_invalid_sa_key_test.json";
  {
    std::ofstream out(key_path);
    out << R"({"not_valid_service_account": true})";
  }

  ConnProps props{};
  props.auth_mechanism = OauthMechanism::kServiceAccount;
  props.credentials_file_path = key_path.string();

  auto odbc_bq_client = ODBCBQClient::CreateBQClient(props);
  ASSERT_STATUS_RECORD_OK(odbc_bq_client);

  auto token = (*odbc_bq_client)->GetOAuth2Token();
  std::filesystem::remove(key_path);

  ASSERT_FALSE(token.Ok());
  EXPECT_THAT(token.GetStatusRecord().message,
              Not(HasSubstr("Failed to obtain OAuth2 access token")));
}

#ifdef _WIN32
static std::string ReadFile(std::string const& path) {
  std::ifstream file(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(file)),
                     std::istreambuf_iterator<char>());
}

TEST(ExportWindowsSystemCertsToPemTest, PemContainsCertificateMarkers) {
  // Call the function
  auto result = ExportWindowsSystemCertsToPem();
  ASSERT_STATUS_RECORD_OK(result);

  // Extract the path from the StatusRecordOr
  std::string pem_path = *result;

  ASSERT_FALSE(pem_path.empty());
  ASSERT_TRUE(std::filesystem::exists(pem_path))
      << "PEM file should exist at " << pem_path;
  ASSERT_EQ(std::filesystem::path(pem_path).extension(), ".pem");

  std::string contents = ReadFile(pem_path);
  ASSERT_FALSE(contents.empty()) << "PEM file should not be empty";
  ASSERT_NE(contents.find("BEGIN CERTIFICATE"), std::string::npos)
      << "PEM should contain BEGIN CERTIFICATE";
  ASSERT_NE(contents.find("END CERTIFICATE"), std::string::npos)
      << "PEM should contain END CERTIFICATE";

  // Cleanup: Since the filename is now fixed/cached, remove it after the test
  // so the next run validates the generation logic again rather than just the
  // cache check.
  std::filesystem::remove(pem_path);
}

#endif
}  // namespace google::cloud::odbc_bigquery_client_interface
