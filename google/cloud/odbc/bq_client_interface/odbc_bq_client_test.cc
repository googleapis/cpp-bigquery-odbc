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
#include "google/cloud/odbc/bq_client_interface/setenv.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/common_options.h"
#include "google/cloud/grpc_options.h"
#include "google/cloud/internal/compute_engine_util.h"
#include "google/cloud/internal/getenv.h"
#include "google/cloud/internal/oauth2_google_application_default_credentials_file.h"
#include "google/cloud/universe_domain_options.h"
#include "absl/types/optional.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

namespace google::cloud::odbc_bigquery_client_interface {

using google::cloud::odbc_bigquery_client_interface::ODBCBQClient;
using google::cloud::odbc_testing_utils::StatusRecordIs;
using ::testing::HasSubstr;
using ::testing::Not;

namespace {

constexpr char const* kUniverseDomainEnvVar = "GOOGLE_CLOUD_UNIVERSE_DOMAIN";
constexpr char const* kGoogleApplicationCredentialsEnvVar =
    "GOOGLE_APPLICATION_CREDENTIALS";

class ScopedEnvVar {
 public:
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
  ScopedEnvVar(ScopedEnvVar const&) = delete;
  ScopedEnvVar& operator=(ScopedEnvVar const&) = delete;

 private:
  std::string name_;
  absl::optional<std::string> original_;
};

class ScopedTempFile {
 public:
  ScopedTempFile(std::string const& filename, std::string const& contents)
      : path_(std::filesystem::path(::testing::TempDir()) / filename) {
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    out << contents;
    out.flush();
    EXPECT_TRUE(out.good()) << "Failed to write temp file: " << path_;
  }
  ~ScopedTempFile() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }
  [[nodiscard]] std::string path() const { return path_.string(); }

 private:
  std::filesystem::path path_;
};

std::string MakeServiceAccountJson(std::string const& universe_domain = "") {
  nlohmann::json j = {
      {"type", "service_account"},
      {"project_id", "test-project"},
      {"private_key_id", "key-id"},
      {"private_key",
       "-----BEGIN PRIVATE KEY-----\nMIIE\n-----END PRIVATE KEY-----\n"},
      {"client_email", "sa@test-project.iam.gserviceaccount.com"},
      {"client_id", "123456789"},
  };
  if (!universe_domain.empty()) {
    j["universe_domain"] = universe_domain;
  }
  return j.dump();
}

}  // namespace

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
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedTempFile adc_file("odbc_bq_client_test_custom_universe_adc.json",
                          MakeServiceAccountJson("custom.example.com"));
  ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, adc_file.path());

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

TEST(ODBCBQClient, UniverseDomainResolutionAndValidation) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedTempFile tpc_sa("odbc_bq_client_test_tpc_sa.json",
                        MakeServiceAccountJson("s3nsapis.fr"));
  ScopedTempFile gdu_sa("odbc_bq_client_test_gdu_sa.json",
                        MakeServiceAccountJson());

  EXPECT_FALSE(GCD{}.enable_gcd);

  {
    ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, tpc_sa.path());

    // Default explicitly sets UniverseDomainOption to googleapis.com.
    ConnProps default_props{};
    default_props.auth_mechanism = OauthMechanism::kApplicationDefault;
    auto default_conns =
        ODBCBQClientTestPeer::CreateClientConnections(default_props);
    ASSERT_STATUS_RECORD_OK(default_conns);
    EXPECT_EQ(default_conns->job_connection->options()
                  .get<google::cloud::internal::UniverseDomainOption>(),
              "googleapis.com");

    // Non-empty UniverseDomain is honored and lowercased without EnableGCD=1.
    ConnProps tpc_props = default_props;
    tpc_props.gcd.universe_domain = "S3NSAPIS.FR";
    auto tpc_conns = ODBCBQClientTestPeer::CreateClientConnections(tpc_props);
    ASSERT_STATUS_RECORD_OK(tpc_conns);
    EXPECT_EQ(tpc_conns->job_connection->options()
                  .get<google::cloud::internal::UniverseDomainOption>(),
              "s3nsapis.fr");

    // EnableGCD=1 with empty UniverseDomain fails unless PSC is configured.
    ConnProps empty_gcd = default_props;
    empty_gcd.gcd.enable_gcd = true;
    EXPECT_THAT(ODBCBQClientTestPeer::CreateClientConnections(empty_gcd),
                StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                               HasSubstr("Invalid UniverseDomain")));
    empty_gcd.psc = "BIGQUERY=https://bigquery-psc.p.googleapis.com";
    auto psc_conns = ODBCBQClientTestPeer::CreateClientConnections(empty_gcd);
    ASSERT_STATUS_RECORD_OK(psc_conns);
    EXPECT_EQ(psc_conns->job_connection->options()
                  .get<google::cloud::internal::UniverseDomainOption>(),
              "googleapis.com");

    // GOOGLE_CLOUD_UNIVERSE_DOMAIN: empty ignored, matching allowed, conflict
    // fails with HY024.
    {
      ScopedEnvVar empty_env(kUniverseDomainEnvVar, std::string(""));
      ASSERT_STATUS_RECORD_OK(
          ODBCBQClientTestPeer::CreateClientConnections(default_props));
    }
    {
      ScopedEnvVar match_env(kUniverseDomainEnvVar, std::string("s3nsapis.fr"));
      ASSERT_STATUS_RECORD_OK(
          ODBCBQClientTestPeer::CreateClientConnections(tpc_props));
      EXPECT_THAT(ODBCBQClientTestPeer::CreateClientConnections(default_props),
                  StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                                 HasSubstr("conflicts")));
    }

    // TPC ADC with omitted UniverseDomain fails eagerly at GetOAuth2Token().
    auto client = ODBCBQClient::CreateBQClient(default_props);
    ASSERT_STATUS_RECORD_OK(client);
    EXPECT_THAT((*client)->GetOAuth2Token(),
                StatusRecordIs(odbc_internal::SQLStates::k_42000(),
                               HasSubstr("Universe domain mismatch")));
  }

  // GDU ADC with non-default UniverseDomain fails eagerly with 42000.
  {
    ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, gdu_sa.path());
    ConnProps mismatch_props{};
    mismatch_props.auth_mechanism = OauthMechanism::kApplicationDefault;
    mismatch_props.gcd.universe_domain = "localhost.test";
    EXPECT_THAT(ODBCBQClient::CreateBQClient(mismatch_props),
                StatusRecordIs(odbc_internal::SQLStates::k_42000(),
                               HasSubstr("Universe domain mismatch")));
  }

  // Unreachable MDS fails closed quickly for non-default UniverseDomain.
  {
    std::filesystem::path const empty_home =
        std::filesystem::path(::testing::TempDir()) /
        "odbc_bq_client_test_empty_adc_home";
    std::error_code ec;
    std::filesystem::remove_all(empty_home, ec);
    std::filesystem::create_directories(empty_home, ec);
    ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, absl::nullopt);
    ScopedEnvVar home_guard(
        ::google::cloud::oauth2_internal::GoogleAdcHomeEnvVar(),
        empty_home.string());
    ScopedEnvVar mds_guard(
        ::google::cloud::internal::GceMetadataHostnameEnvVar(),
        std::string("127.0.0.1:1"));
    ConnProps mds_props{};
    mds_props.auth_mechanism = OauthMechanism::kApplicationDefault;
    mds_props.gcd.universe_domain = "s3nsapis.fr";
    auto result = ODBCBQClient::CreateBQClient(mds_props);
    EXPECT_FALSE(result.Ok());
    EXPECT_EQ(result.GetStatusRecord().sql_state,
              odbc_internal::SQLStates::k_HY000());
    std::filesystem::remove_all(empty_home, ec);
  }
}

TEST(ODBCBQClient, ReadClientUsesCARootsFilePathWithoutGrpcCredentialOption) {
  auto const missing_pem =
      (std::filesystem::path(::testing::TempDir()) / "odbc_bq_test_roots.pem")
          .string();
  std::error_code ec;
  std::filesystem::remove(missing_pem, ec);

  ConnProps adc_props{};
  adc_props.auth_mechanism = OauthMechanism::kApplicationDefault;
  adc_props.ssl_credentials.pem_root_certs = missing_pem;

  testing::internal::CaptureStderr();
  auto adc_conns = ODBCBQClientTestPeer::CreateClientConnections(adc_props);
  std::string const adc_stderr = testing::internal::GetCapturedStderr();

  ASSERT_STATUS_RECORD_OK(adc_conns);
  auto const& adc_read_opts = adc_conns->bigquery_read_connection->options();
  EXPECT_EQ(adc_read_opts.get<google::cloud::CARootsFilePathOption>(),
            missing_pem);
  EXPECT_FALSE(adc_read_opts.has<google::cloud::GrpcCredentialOption>());
  EXPECT_THAT(adc_stderr,
              Not(HasSubstr("Could not load any root certificate")));
  EXPECT_THAT(adc_stderr,
              Not(HasSubstr("Cannot load server root certificates")));
  EXPECT_THAT(adc_stderr, Not(HasSubstr("Handshaker factory creation failed")));

  // External account auth delegates PEM loading to google-cloud-cpp via
  // CARootsFilePathOption; malformed PEM contents confirm it is actually read.
  ScopedTempFile const invalid_pem("odbc_bq_test_invalid_roots.pem",
                                   "not valid PEM data");
  ConnProps ext_props{};
  ext_props.auth_mechanism = OauthMechanism::kExternalUser;
  ext_props.byoid_aud_url =
      "//iam.googleapis.com/projects/123/locations/global";
  ext_props.byoid_creds_src = R"({"file": "test-subject-token"})";
  ext_props.byoid_subj_token_type = kSubTokenTypeDefault;
  ext_props.byoid_token_url = kDefaultTokenUrl;
  ext_props.ssl_credentials.pem_root_certs = invalid_pem.path();

  testing::internal::CaptureStderr();
  auto ext_conns = ODBCBQClientTestPeer::CreateClientConnections(ext_props);
  std::string const ext_stderr = testing::internal::GetCapturedStderr();

  ASSERT_STATUS_RECORD_OK(ext_conns);
  auto const& ext_read_opts = ext_conns->bigquery_read_connection->options();
  EXPECT_EQ(ext_read_opts.get<google::cloud::CARootsFilePathOption>(),
            invalid_pem.path());
  EXPECT_FALSE(ext_read_opts.has<google::cloud::GrpcCredentialOption>());
  EXPECT_THAT(ext_stderr, HasSubstr("Could not load any root certificate"));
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

TEST(ExportWindowsSystemCertsToPemTest,
     ReadClientUsesExportedSystemTrustStoreWithoutGrpcCredentialOption) {
  ConnProps props{};
  props.auth_mechanism = OauthMechanism::kExternalUser;
  props.byoid_aud_url = "//iam.googleapis.com/projects/123/locations/global";
  props.byoid_creds_src = R"({"file": "test-subject-token"})";
  props.byoid_subj_token_type = kSubTokenTypeDefault;
  props.byoid_token_url = kDefaultTokenUrl;
  props.ssl_credentials.use_system_trust_store = true;

  testing::internal::CaptureStderr();
  auto connections = ODBCBQClientTestPeer::CreateClientConnections(props);
  std::string const stderr_output = testing::internal::GetCapturedStderr();

  ASSERT_STATUS_RECORD_OK(connections);
  auto const& read_opts = connections->bigquery_read_connection->options();
  ASSERT_TRUE(read_opts.has<google::cloud::CARootsFilePathOption>());
  std::string const& exported_pem =
      read_opts.get<google::cloud::CARootsFilePathOption>();
  EXPECT_EQ(std::filesystem::path(exported_pem).filename(), "bqca_roots.pem");
  EXPECT_FALSE(read_opts.has<google::cloud::GrpcCredentialOption>());
  EXPECT_THAT(stderr_output,
              Not(HasSubstr("Could not load any root certificate")));
  EXPECT_THAT(stderr_output,
              Not(HasSubstr("Cannot load server root certificates")));
  EXPECT_THAT(stderr_output,
              Not(HasSubstr("Handshaker factory creation failed")));

  std::error_code ec;
  std::filesystem::remove(exported_pem, ec);
}

#endif
}  // namespace google::cloud::odbc_bigquery_client_interface
