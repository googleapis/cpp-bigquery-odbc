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
#include "google/cloud/odbc/bq_client_interface/odbc_authentication.h"
#include "google/cloud/odbc/bq_client_interface/setenv.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/common_options.h"
#include "google/cloud/internal/compute_engine_util.h"
#include "google/cloud/internal/credentials_impl.h"
#include "google/cloud/internal/getenv.h"
#include "google/cloud/internal/oauth2_google_application_default_credentials_file.h"
#include "google/cloud/internal/oauth2_service_account_credentials.h"
#include "google/cloud/internal/unified_rest_credentials.h"
#include "google/cloud/status.h"
#include "google/cloud/universe_domain_options.h"
#include "absl/types/optional.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <optional>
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

std::string MakeServiceAccountJson(std::string const& universe_domain = "",
                                   std::string const& token_uri = "") {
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
  if (!token_uri.empty()) {
    j["token_uri"] = token_uri;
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

    // Malformed UniverseDomain values (port/path/query/fragment injection,
    // single-label host) fail closed with HY024 before client creation.
    for (char const* bad_ud :
         {"evil.com/foo#", "evil.com?x=1#", "evil.com:8443",
          "s3nsapis.fr/../../other#", "localhost"}) {
      ConnProps bad_ud_props = default_props;
      bad_ud_props.gcd.universe_domain = bad_ud;
      EXPECT_THAT(ODBCBQClientTestPeer::CreateClientConnections(bad_ud_props),
                  StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                                 HasSubstr("Invalid UniverseDomain")))
          << bad_ud;
    }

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

TEST(ODBCBQClient, InlineByoidUsesUniverseDomainForTokenUrlAndImpersonation) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);

  class ExternalAccountJsonVisitor
      : public ::google::cloud::internal::CredentialsVisitor {
   public:
    void visit(
        ::google::cloud::internal::ErrorCredentialsConfig const&) override {}
    void visit(
        ::google::cloud::internal::InsecureCredentialsConfig const&) override {}
    void visit(::google::cloud::internal::GoogleDefaultCredentialsConfig const&)
        override {}
    void visit(::google::cloud::internal::AccessTokenConfig const&) override {}
    void visit(::google::cloud::internal::ImpersonateServiceAccountConfig const&
                   cfg) override {
      if (cfg.base_credentials()) {
        ::google::cloud::internal::CredentialsVisitor::dispatch(
            *cfg.base_credentials(), *this);
      }
    }
    void visit(
        ::google::cloud::internal::ServiceAccountConfig const&) override {}
    void visit(
        ::google::cloud::internal::ExternalAccountConfig const& cfg) override {
      json_object_ = cfg.json_object();
    }
    void visit(::google::cloud::internal::ApiKeyConfig const&) override {}
    void visit(::google::cloud::internal::ComputeEngineCredentialsConfig const&)
        override {}
    void visit(
        ::google::cloud::internal::AuthorizedUserConfig const&) override {}
    void visit(
        ::google::cloud::internal::GDCHServiceAccountConfig const&) override {}

    std::string json_object_;
  };

  // Path A: empty BYOID_TOKENURL with custom UniverseDomain derives
  // https://sts.<universe_domain>/v1/token and populates universe_domain.
  ConnProps props{};
  props.auth_mechanism = OauthMechanism::kExternalUser;
  props.byoid_aud_url =
      "//iam.s3nsapis.fr/projects/123/locations/global/workloadIdentityPools/"
      "pool/providers/provider";
  props.byoid_creds_src =
      R"({"file": "/nonexistent/byoid-subject-token-file"})";
  props.byoid_subj_token_type = kSubTokenTypeDefault;
  props.byoid_token_url = "";
  props.gcd.universe_domain = "S3NSAPIS.FR";

  auto connections = ODBCBQClientTestPeer::CreateClientConnections(props);
  ASSERT_STATUS_RECORD_OK(connections);
  auto const& job_options = connections->job_connection->options();
  auto const creds = job_options.get<google::cloud::UnifiedCredentialsOption>();
  ASSERT_NE(creds, nullptr);

  ExternalAccountJsonVisitor visitor;
  ::google::cloud::internal::CredentialsVisitor::dispatch(*creds, visitor);
  nlohmann::json parsed = nlohmann::json::parse(visitor.json_object_);
  EXPECT_EQ(parsed.value("token_url", ""), "https://sts.s3nsapis.fr/v1/token");
  EXPECT_EQ(parsed.value("universe_domain", ""), "s3nsapis.fr");

  auto mapped_ud =
      ::google::cloud::rest_internal::MapCredentials(*creds, job_options)
          ->universe_domain(job_options);
  ASSERT_TRUE(mapped_ud.ok()) << mapped_ud.status();
  EXPECT_EQ(*mapped_ud, "s3nsapis.fr");

  // Path B: pairing inline BYOID + custom UniverseDomain with
  // ServiceAccountImpersonationEmail resolves impersonation universe_domain
  // to s3nsapis.fr (targeting iamcredentials.s3nsapis.fr, not googleapis.com).
  ConnProps impersonated_props = props;
  impersonated_props.gcd.enable_gcd = true;
  impersonated_props.byoid_token_url = "https://sts.s3nsapis.fr/v1/token";
  impersonated_props.impersonated_email =
      "target-sa@test-project.iam.gserviceaccount.com";

  auto impersonated_connections =
      ODBCBQClientTestPeer::CreateClientConnections(impersonated_props);
  ASSERT_STATUS_RECORD_OK(impersonated_connections);
  auto const& imp_options = impersonated_connections->job_connection->options();
  auto const imp_creds =
      imp_options.get<google::cloud::UnifiedCredentialsOption>();
  ASSERT_NE(imp_creds, nullptr);

  ExternalAccountJsonVisitor imp_visitor;
  ::google::cloud::internal::CredentialsVisitor::dispatch(*imp_creds,
                                                          imp_visitor);
  nlohmann::json imp_parsed = nlohmann::json::parse(imp_visitor.json_object_);
  EXPECT_EQ(imp_parsed.value("token_url", ""),
            "https://sts.s3nsapis.fr/v1/token");
  EXPECT_EQ(imp_parsed.value("universe_domain", ""), "s3nsapis.fr");

  auto imp_ud =
      ::google::cloud::rest_internal::MapCredentials(*imp_creds, imp_options)
          ->universe_domain(imp_options);
  ASSERT_TRUE(imp_ud.ok()) << imp_ud.status();
  EXPECT_EQ(*imp_ud, "s3nsapis.fr");

  // Explicit GDU token_url with custom UniverseDomain still fails closed with
  // INVALID_ARGUMENT (SQLSTATE 42000) before reading the subject token.
  // Verify the unredacted SDK rejection reason directly (not just redacted
  // GetOAuth2Token(), which would also return INVALID_ARGUMENT for a missing
  // subject token file).
  ConnProps gdu_url_props = props;
  gdu_url_props.byoid_token_url = kDefaultTokenUrl;
  auto gdu_connections =
      ODBCBQClientTestPeer::CreateClientConnections(gdu_url_props);
  ASSERT_STATUS_RECORD_OK(gdu_connections);
  auto const& gdu_options = gdu_connections->job_connection->options();
  auto const gdu_creds =
      gdu_options.get<google::cloud::UnifiedCredentialsOption>();
  ASSERT_NE(gdu_creds, nullptr);
  auto gdu_ud =
      ::google::cloud::rest_internal::MapCredentials(*gdu_creds, gdu_options)
          ->universe_domain(gdu_options);
  ASSERT_FALSE(gdu_ud.ok());
  EXPECT_EQ(gdu_ud.status().code(),
            google::cloud::StatusCode::kInvalidArgument);
  EXPECT_THAT(gdu_ud.status().message(),
              HasSubstr("cannot use a Google Default Universe token_url"));

  auto gdu_url_client = ODBCBQClient::CreateBQClient(gdu_url_props);
  ASSERT_STATUS_RECORD_OK(gdu_url_client);
  auto token = (*gdu_url_client)->GetOAuth2Token();
  EXPECT_THAT(token, StatusRecordIs(odbc_internal::SQLStates::k_42000(),
                                    HasSubstr("INVALID_ARGUMENT")));

  // Malformed UniverseDomain fails closed with HY024 before deriving token_url.
  for (char const* bad_ud : {"evil.com/foo#", "evil.com?x=1#", "evil.com:8443",
                             "s3nsapis.fr/../../other#"}) {
    ConnProps bad_ud_props = props;
    bad_ud_props.gcd.universe_domain = bad_ud;
    EXPECT_THAT(ODBCBQClientTestPeer::CreateClientConnections(bad_ud_props),
                StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                               HasSubstr("Invalid UniverseDomain")))
        << bad_ud;
  }
}

TEST(ODBCBQClient, PscOAuth2EndpointOverridesServiceAccountTokenUri) {
  using ::google::cloud::oauth2_internal::DisableSelfSignedJWTOption;
  using ::google::cloud::oauth2_internal::
      ServiceAccountCredentialsTokenUriOption;

  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  constexpr char const* kDefaultOAuthTokenUri =
      "https://oauth2.googleapis.com/token";
  ScopedTempFile const sa_file(
      "odbc_bq_client_test_psc_sa.json",
      MakeServiceAccountJson(/*universe_domain=*/"", kDefaultOAuthTokenUri));

  class ServiceAccountVisitor
      : public ::google::cloud::internal::CredentialsVisitor {
   public:
    void visit(
        ::google::cloud::internal::ErrorCredentialsConfig const&) override {}
    void visit(
        ::google::cloud::internal::InsecureCredentialsConfig const&) override {}
    void visit(::google::cloud::internal::GoogleDefaultCredentialsConfig const&
                   cfg) override {
      adc_options_ = cfg.options();
    }
    void visit(::google::cloud::internal::AccessTokenConfig const&) override {}
    void visit(::google::cloud::internal::ImpersonateServiceAccountConfig const&
                   cfg) override {
      if (cfg.base_credentials()) {
        ::google::cloud::internal::CredentialsVisitor::dispatch(
            *cfg.base_credentials(), *this);
      }
    }
    void visit(
        ::google::cloud::internal::ServiceAccountConfig const& cfg) override {
      seen_ = true;
      json_object_ = cfg.json_object();
      options_ = cfg.options();
    }
    void visit(
        ::google::cloud::internal::ExternalAccountConfig const& cfg) override {
      external_options_ = cfg.options();
    }
    void visit(::google::cloud::internal::ApiKeyConfig const&) override {}
    void visit(::google::cloud::internal::ComputeEngineCredentialsConfig const&)
        override {}
    void visit(
        ::google::cloud::internal::AuthorizedUserConfig const& cfg) override {
      authorized_user_options_ = cfg.options();
    }
    void visit(
        ::google::cloud::internal::GDCHServiceAccountConfig const&) override {}

    bool seen_ = false;
    std::optional<std::string> json_object_;
    Options options_;
    std::optional<Options> adc_options_;
    std::optional<Options> external_options_;
    std::optional<Options> authorized_user_options_;
  };

  auto inspect_sa = [](auto const& conns) {
    ServiceAccountVisitor visitor;
    Options const& opts = conns.job_connection->options();
    auto const& creds = opts.get<google::cloud::UnifiedCredentialsOption>();
    ::google::cloud::internal::CredentialsVisitor::dispatch(*creds, visitor);
    return visitor;
  };

  // OAUTH2= (case-insensitive key, trimmed) sets
  // ServiceAccountCredentialsTokenUriOption without rewriting token_uri inside
  // the JSON payload (preserving JWT audience) or client EndpointOptions.
  ConnProps props{};
  props.auth_mechanism = OauthMechanism::kServiceAccount;
  props.credentials_file_path = sa_file.path();
  props.psc =
      "BIGQUERY=https://bigquery-psc.p.googleapis.com,"
      "READ_API=bigquerystorage-psc.p.googleapis.com,"
      " OAuth2 = https://oauth2-psc.p.googleapis.com/token ";

  auto conns = ODBCBQClientTestPeer::CreateClientConnections(props);
  ASSERT_STATUS_RECORD_OK(conns);

  auto visitor = inspect_sa(*conns);
  ASSERT_TRUE(visitor.seen_);
  EXPECT_EQ(visitor.options_.get<ServiceAccountCredentialsTokenUriOption>(),
            "https://oauth2-psc.p.googleapis.com/token");
  ASSERT_TRUE(visitor.json_object_.has_value());
  EXPECT_EQ(nlohmann::json::parse(*visitor.json_object_).at("token_uri"),
            kDefaultOAuthTokenUri);

  // Validation options preserve the OAUTH2 override alongside
  // DisableSelfSignedJWTOption for connect-time GetOAuth2Token().
  Options const validation_opts = MakeTokenValidationOptions(visitor.options_);
  EXPECT_EQ(validation_opts.get<ServiceAccountCredentialsTokenUriOption>(),
            "https://oauth2-psc.p.googleapis.com/token");
  EXPECT_TRUE(validation_opts.has<DisableSelfSignedJWTOption>());

  EXPECT_EQ(
      conns->job_connection->options().get<google::cloud::EndpointOption>(),
      "https://bigquery-psc.p.googleapis.com");
  EXPECT_EQ(conns->bigquery_read_connection->options()
                .get<google::cloud::EndpointOption>(),
            "bigquerystorage-psc.p.googleapis.com");
  EXPECT_EQ(conns->project_rm_connection->options()
                .get<google::cloud::EndpointOption>(),
            "cloudresourcemanager.googleapis.com");
  EXPECT_EQ(conns->service_usage_connection->options()
                .get<google::cloud::EndpointOption>(),
            "serviceusage.googleapis.com");

  // Other valid allowlisted forms (PSC, REP, default host; optional https://,
  // optional :443, empty path / "/" / "/token", mixed case) normalize to
  // canonical https://<lower_host>[:443]/token.
  struct OAuth2Case {
    char const* input;
    char const* expected;
  };
  for (OAuth2Case const& tc : {
           OAuth2Case{"https://oauth2-psc.p.googleapis.com:443/token",
                      "https://oauth2-psc.p.googleapis.com:443/token"},
           OAuth2Case{"https://oauth2-psc.p.googleapis.com",
                      "https://oauth2-psc.p.googleapis.com/token"},
           OAuth2Case{"https://oauth2-psc.p.googleapis.com/",
                      "https://oauth2-psc.p.googleapis.com/token"},
           OAuth2Case{"oauth2-psc.p.googleapis.com",
                      "https://oauth2-psc.p.googleapis.com/token"},
           OAuth2Case{"oauth2-psc.p.googleapis.com:443",
                      "https://oauth2-psc.p.googleapis.com:443/token"},
           OAuth2Case{"oauth2-psc.p.googleapis.com/token",
                      "https://oauth2-psc.p.googleapis.com/token"},
           OAuth2Case{"oauth2.us-east4.rep.googleapis.com",
                      "https://oauth2.us-east4.rep.googleapis.com/token"},
           OAuth2Case{"oauth2.us-east4.rep.googleapis.com/",
                      "https://oauth2.us-east4.rep.googleapis.com/token"},
           OAuth2Case{"oauth2.us-east4.rep.googleapis.com:443",
                      "https://oauth2.us-east4.rep.googleapis.com:443/token"},
           OAuth2Case{"https://oauth2.us-east4.rep.googleapis.com",
                      "https://oauth2.us-east4.rep.googleapis.com/token"},
           OAuth2Case{"https://oauth2.us-east4.rep.googleapis.com/token",
                      "https://oauth2.us-east4.rep.googleapis.com/token"},
           OAuth2Case{"oauth2.googleapis.com",
                      "https://oauth2.googleapis.com/token"},
           OAuth2Case{"https://oauth2.googleapis.com",
                      "https://oauth2.googleapis.com/token"},
           OAuth2Case{"https://oauth2.googleapis.com/token",
                      "https://oauth2.googleapis.com/token"},
           OAuth2Case{"https://oauth2.googleapis.com:443/token",
                      "https://oauth2.googleapis.com:443/token"},
           OAuth2Case{"HTTPS://OAuth2-PSC.P.Googleapis.COM/token",
                      "https://oauth2-psc.p.googleapis.com/token"},
           OAuth2Case{"OAUTH2.US-EAST4.REP.GOOGLEAPIS.COM",
                      "https://oauth2.us-east4.rep.googleapis.com/token"},
       }) {
    ConnProps good_props = props;
    good_props.psc = std::string("OAUTH2=") + tc.input;
    auto good_conns = ODBCBQClientTestPeer::CreateClientConnections(good_props);
    ASSERT_STATUS_RECORD_OK(good_conns) << tc.input;
    EXPECT_EQ(inspect_sa(*good_conns)
                  .options_.get<ServiceAccountCredentialsTokenUriOption>(),
              tc.expected)
        << tc.input;
  }

  // Omitted OAUTH2= leaves ServiceAccountCredentialsTokenUriOption unset.
  ConnProps no_oauth_props = props;
  no_oauth_props.psc = "BIGQUERY=https://bigquery-psc.p.googleapis.com";
  auto no_oauth_conns =
      ODBCBQClientTestPeer::CreateClientConnections(no_oauth_props);
  ASSERT_STATUS_RECORD_OK(no_oauth_conns);
  auto no_oauth_visitor = inspect_sa(*no_oauth_conns);
  ASSERT_TRUE(no_oauth_visitor.seen_);
  EXPECT_FALSE(
      no_oauth_visitor.options_.has<ServiceAccountCredentialsTokenUriOption>());

  // Duplicate OAUTH2= entries fail closed (including overwriting an invalid
  // entry or clearing a prior one).
  for (char const* dup_psc : {
           "OAUTH2=https://oauth2-first.p.googleapis.com/token,"
           "OAuth2=https://oauth2-psc.p.googleapis.com/token",
           "OAUTH2=https://oauth2-psc.p.googleapis.com/token,OAUTH2=",
           "OAUTH2=http://evil.example/token,"
           "OAUTH2=https://oauth2-psc.p.googleapis.com/token",
           "OAUTH2=http://evil.example/token,OAUTH2=",
       }) {
    ConnProps dup_props = props;
    dup_props.psc = dup_psc;
    EXPECT_THAT(ODBCBQClientTestPeer::CreateClientConnections(dup_props),
                StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                               HasSubstr("duplicate OAUTH2 entry")))
        << dup_psc;
  }

  // ADC (OAuthMechanism=3) on googleapis.com also validates and normalizes
  // OAUTH2= because SA-backed ADC consumes the option.
  {
    ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, sa_file.path());
    ConnProps adc_props{};
    adc_props.auth_mechanism = OauthMechanism::kApplicationDefault;
    adc_props.psc = "OAUTH2=oauth2.us-east4.rep.googleapis.com";
    auto adc_conns = ODBCBQClientTestPeer::CreateClientConnections(adc_props);
    ASSERT_STATUS_RECORD_OK(adc_conns);
    auto adc_visitor = inspect_sa(*adc_conns);
    ASSERT_TRUE(adc_visitor.adc_options_.has_value());
    EXPECT_EQ(adc_visitor.adc_options_
                  ->get<ServiceAccountCredentialsTokenUriOption>(),
              "https://oauth2.us-east4.rep.googleapis.com/token");

    adc_props.psc = "OAUTH2=https://evil.example/token";
    EXPECT_THAT(ODBCBQClientTestPeer::CreateClientConnections(adc_props),
                StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                               HasSubstr("Invalid PrivateServiceConnectUris "
                                         "OAUTH2 value")));
  }

  // OAUTH2= is ignored (and never applied) on non-default universe domains,
  // preserving compatibility with TPC+PSC DSNs.
  for (char const* tpc_psc : {
           "OAUTH2=https://oauth2.s3nsapis.fr,"
           "BIGQUERY=https://bigquery.s3nsapis.fr",
           "OAUTH2=https://oauth2.s3nsapis.fr,OAUTH2=http://evil.example",
       }) {
    ConnProps custom_ud_props = props;
    custom_ud_props.gcd.universe_domain = "s3nsapis.fr";
    custom_ud_props.psc = tpc_psc;
    auto custom_ud_conns =
        ODBCBQClientTestPeer::CreateClientConnections(custom_ud_props);
    ASSERT_STATUS_RECORD_OK(custom_ud_conns) << tpc_psc;
    auto custom_ud_visitor = inspect_sa(*custom_ud_conns);
    ASSERT_TRUE(custom_ud_visitor.seen_);
    EXPECT_FALSE(custom_ud_visitor.options_
                     .has<ServiceAccountCredentialsTokenUriOption>());
  }

  // OAUTH2= is ignored (and never applied) for auth mechanisms that do not use
  // ServiceAccountCredentialsTokenUriOption.
  {
    ScopedTempFile const user_file(
        "odbc_bq_client_test_psc_user.json",
        R"({"type":"authorized_user","client_id":"cid","client_secret":"csec","refresh_token":"rt"})");
    ConnProps user_props{};
    user_props.auth_mechanism = OauthMechanism::kUserAccount;
    user_props.credentials_file_path = user_file.path();
    user_props.psc = "OAUTH2=http://evil.example/token,OAUTH2=http://other";
    auto user_conns = ODBCBQClientTestPeer::CreateClientConnections(user_props);
    ASSERT_STATUS_RECORD_OK(user_conns);
    auto user_visitor = inspect_sa(*user_conns);
    ASSERT_TRUE(user_visitor.authorized_user_options_.has_value());
    EXPECT_FALSE(user_visitor.authorized_user_options_
                     ->has<ServiceAccountCredentialsTokenUriOption>());

    ConnProps ext_props{};
    ext_props.auth_mechanism = OauthMechanism::kExternalUser;
    ext_props.byoid_aud_url =
        "//iam.googleapis.com/projects/123/locations/global/"
        "workloadIdentityPools/pool/providers/provider";
    ext_props.byoid_creds_src =
        R"({"file": "/nonexistent/byoid-subject-token-file"})";
    ext_props.byoid_subj_token_type = kSubTokenTypeDefault;
    ext_props.psc = "OAUTH2=http://evil.example/token";
    auto ext_conns = ODBCBQClientTestPeer::CreateClientConnections(ext_props);
    ASSERT_STATUS_RECORD_OK(ext_conns);
    auto ext_visitor = inspect_sa(*ext_conns);
    ASSERT_TRUE(ext_visitor.external_options_.has_value());
    EXPECT_FALSE(ext_visitor.external_options_
                     ->has<ServiceAccountCredentialsTokenUriOption>());
  }

  // Empty, non-https, non-allowlisted, or malformed OAUTH2= URIs fail closed
  // with HY024 so signed JWT assertions cannot be sent to arbitrary endpoints.
  for (char const* bad_oauth : {
           "",
           "   ",
           "http://oauth2-psc.p.googleapis.com/token",
           "http://oauth2-psc.p.googleapis.com",
           "ftp://oauth2.googleapis.com/token",
           "http:oauth2.googleapis.com",
           "https:oauth2.googleapis.com",
           "://oauth2.googleapis.com/token",
           "//oauth2.googleapis.com/token",
           "///token",
           "https://",
           "https:///token",
           "https://:443/token",
           "https://user@oauth2-psc.p.googleapis.com/token",
           "user@oauth2.googleapis.com",
           "https://evil.example/token",
           "evil.example",
           "https://oauth2-psc.p.googleapis.com.evil.example/token",
           "https://sub.oauth2-psc.p.googleapis.com/token",
           "https://oauth2-a.b.p.googleapis.com/token",
           "https://oauth2-.p.googleapis.com/token",
           "https://oauth2.p.googleapis.com/token",
           "https://bigquery-psc.p.googleapis.com/token",
           "oauth2.rep.googleapis.com",
           "oauth2..rep.googleapis.com",
           "oauth2.us.east4.rep.googleapis.com",
           "sub.oauth2.us-east4.rep.googleapis.com",
           "oauth2.-us.rep.googleapis.com",
           "oauth2.us-.rep.googleapis.com",
           "oauth2-us-east4.rep.googleapis.com",
           "bigquery.us-east4.rep.googleapis.com",
           "oauth2.us-east4.rep.googleapis.com.evil.example",
           "oauth2.us-east4.p.googleapis.com",
           "oauth2.googleapis.com.",
           "https://127.0.0.1/token",
           "https://[::1]/token",
           "https://169.254.169.254/token",
           "https://%6fauth2-psc.p.googleapis.com/token",
           R"(https://evil.example\oauth2-psc.p.googleapis.com/token)",
           "https://oauth2-psc.p.googleapis.com:8443/token",
           "oauth2.googleapis.com:8443",
           "https://oauth2-psc.p.googleapis.com:/token",
           "https://oauth2-psc.p.googleapis.com:0443/token",
           "https://oauth2-psc.p.googleapis.com:443:443/token",
           "https://oauth2-psc.p.googleapis.com:443?x=/token",
           "https://oauth2-psc.p.googleapis.com?x=/token",
           "oauth2.googleapis.com?foo=bar",
           "oauth2.googleapis.com#frag",
           "oauth2.googleapis.com:443?x=1",
           "oauth2.googleapis.com:443?x=https://evil.example",
           "https://oauth2.googleapis.com//",
           "https://oauth2.googleapis.com/?foo=bar",
           "https://oauth2.googleapis.com/#frag",
           "https://oauth2-psc.p.googleapis.com/token/",
           "https://oauth2-psc.p.googleapis.com/TOKEN",
           "https://oauth2-psc.p.googleapis.com/other",
           "https://oauth2-psc.p.googleapis.com/token?foo=bar",
           "https://oauth2-psc.p.googleapis.com/token#frag",
           "https://oauth2-psc.p.googleapis.com/to\r\nken",
           "https://oauth2-psc.p.googleapis.com/ token",
       }) {
    ConnProps bad_props = props;
    bad_props.psc = std::string("OAUTH2=") + bad_oauth;
    EXPECT_THAT(ODBCBQClientTestPeer::CreateClientConnections(bad_props),
                StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                               HasSubstr("Invalid PrivateServiceConnectUris "
                                         "OAUTH2 value")))
        << bad_oauth;
  }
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
