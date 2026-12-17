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

#include "google/cloud/odbc/bq_client_interface/odbc_authentication.h"
#include "google/cloud/odbc/bq_client_interface/setenv.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/common_options.h"
#include "google/cloud/internal/credentials_impl.h"
#include "google/cloud/internal/getenv.h"
#include "google/cloud/internal/oauth2_google_application_default_credentials_file.h"
#include "google/cloud/internal/oauth2_service_account_credentials.h"
#include "google/cloud/internal/unified_rest_credentials.h"
#include "google/cloud/oauth2/access_token_generator.h"
#include "google/cloud/options.h"
#include "google/cloud/universe_domain_options.h"
#include "absl/types/optional.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace google::cloud::odbc_bigquery_client_interface {

namespace {

constexpr char const* kSelfSignedJwtEnvVar =
    "GOOGLE_CLOUD_CPP_EXPERIMENTAL_DISABLE_SELF_SIGNED_JWT";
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
    std::ofstream out(path_);
    out << contents;
    out.flush();
    EXPECT_TRUE(out.good()) << "Failed to write temp file: " << path_;
  }

  ~ScopedTempFile() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }

  ScopedTempFile(ScopedTempFile const&) = delete;
  ScopedTempFile& operator=(ScopedTempFile const&) = delete;

  [[nodiscard]] std::string path() const { return path_.string(); }

 private:
  std::filesystem::path path_;
};

class ScopedWellKnownAdcFile {
 public:
  ScopedWellKnownAdcFile(std::string const& dir_name,
                         std::string const& contents)
      : home_dir_(std::filesystem::path(::testing::TempDir()) / dir_name),
        home_guard_(::google::cloud::oauth2_internal::GoogleAdcHomeEnvVar(),
                    home_dir_.string()) {
    std::error_code ec;
    std::filesystem::remove_all(home_dir_, ec);
    ec.clear();
#ifdef _WIN32
    std::filesystem::path const adc_path =
        home_dir_ / "gcloud" / "application_default_credentials.json";
#else
    std::filesystem::path const adc_path =
        home_dir_ / ".config" / "gcloud" /
        "application_default_credentials.json";
#endif
    std::filesystem::create_directories(adc_path.parent_path(), ec);
    EXPECT_FALSE(ec) << "Failed to create directory for " << adc_path << ": "
                     << ec.message();
    std::ofstream out(adc_path);
    out << contents;
    out.flush();
    EXPECT_TRUE(out.good()) << "Failed to write temp file: " << adc_path;
    EXPECT_EQ(
        std::filesystem::path(::google::cloud::oauth2_internal::
                                  GoogleAdcFilePathFromWellKnownPathOrEmpty())
            .lexically_normal(),
        adc_path.lexically_normal());
  }

  ~ScopedWellKnownAdcFile() {
    std::error_code ec;
    std::filesystem::remove_all(home_dir_, ec);
  }

  ScopedWellKnownAdcFile(ScopedWellKnownAdcFile const&) = delete;
  ScopedWellKnownAdcFile& operator=(ScopedWellKnownAdcFile const&) = delete;

 private:
  std::filesystem::path home_dir_;
  ScopedEnvVar home_guard_;
};

class OptionsExtractorVisitor
    : public ::google::cloud::internal::CredentialsVisitor {
 public:
  void visit(
      ::google::cloud::internal::ErrorCredentialsConfig const&) override {}
  void visit(::google::cloud::internal::InsecureCredentialsConfig const& cfg)
      override {
    options_ = cfg.options();
  }
  void visit(::google::cloud::internal::GoogleDefaultCredentialsConfig const&
                 cfg) override {
    options_ = cfg.options();
  }
  void visit(::google::cloud::internal::AccessTokenConfig const& cfg) override {
    options_ = cfg.options();
  }
  void visit(::google::cloud::internal::ImpersonateServiceAccountConfig const&
                 cfg) override {
    options_ = cfg.options();
  }
  void visit(
      ::google::cloud::internal::ServiceAccountConfig const& cfg) override {
    options_ = cfg.options();
  }
  void visit(
      ::google::cloud::internal::ExternalAccountConfig const& cfg) override {
    options_ = cfg.options();
    external_account_json_ = cfg.json_object();
  }
  void visit(::google::cloud::internal::ApiKeyConfig const& cfg) override {
    options_ = cfg.options();
  }
  void visit(::google::cloud::internal::ComputeEngineCredentialsConfig const&
                 cfg) override {
    options_ = cfg.options();
  }
  void visit(
      ::google::cloud::internal::AuthorizedUserConfig const& cfg) override {
    options_ = cfg.options();
  }
  void visit(
      ::google::cloud::internal::GDCHServiceAccountConfig const& cfg) override {
    options_ = cfg.options();
  }

  [[nodiscard]] Options const& options() const { return options_; }
  [[nodiscard]] std::string const& external_account_json() const {
    return external_account_json_;
  }

 private:
  Options options_;
  std::string external_account_json_;
};

Options ExtractCredentialsOptions(Credentials const& credentials) {
  OptionsExtractorVisitor visitor;
  ::google::cloud::internal::CredentialsVisitor::dispatch(credentials, visitor);
  return visitor.options();
}

std::string ExtractExternalAccountJson(Credentials const& credentials) {
  OptionsExtractorVisitor visitor;
  ::google::cloud::internal::CredentialsVisitor::dispatch(credentials, visitor);
  return visitor.external_account_json();
}

}  // namespace

using google::cloud::odbc_internal::StatusRecordOr;

class MockAccessTokenGenerator
    : public ::google::cloud::oauth2::AccessTokenGenerator {
 public:
  MOCK_METHOD(StatusOr<AccessToken>, GetToken, (), (override));
};

using google::cloud::internal::GetEnv;
using google::cloud::odbc_testing_utils::StatusRecordIs;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Return;

TEST(ServiceAuthentication, InvalidPathFileDoesNotExist) {
  std::string invalid_path = "non_existing_key.json";

  auto credentials =
      CreateCredentials({OauthMechanism::kServiceAccount, invalid_path});

  EXPECT_THAT(credentials,
              StatusRecordIs(odbc_internal::SQLStates::k_HY000(),
                             testing::HasSubstr(
                                 "Could not open Service Account key file")));
}

TEST(DefaultApplicationAuthentication, DefaultApplicationAuthentication) {
  auto credentials =
      CreateCredentials({OauthMechanism::kApplicationDefault, ""});

  ASSERT_STATUS_RECORD_OK(credentials);
}

TEST(ServiceAuthentication, EmptyPath) {
  auto credentials = CreateCredentials({OauthMechanism::kServiceAccount, ""});

  EXPECT_THAT(credentials,
              StatusRecordIs(odbc_internal::SQLStates::k_HY000(),
                             HasSubstr("The path to the file can't be empty")));
}

TEST(UserAuthentication, InvalidPathFileDoesNotExist) {
  std::string invalid_path = "non_existing_key.json";

  auto credentials =
      CreateCredentials({OauthMechanism::kUserAccount, invalid_path});

  EXPECT_THAT(credentials,
              StatusRecordIs(
                  odbc_internal::SQLStates::k_HY000(),
                  testing::HasSubstr("Could not open User Account key file")));
}

TEST(UserAuthentication, EmptyPath) {
  auto credentials = CreateCredentials({OauthMechanism::kUserAccount, ""});

  EXPECT_THAT(credentials,
              StatusRecordIs(odbc_internal::SQLStates::k_HY000(),
                             HasSubstr("The path to the file can't be empty")));
}

TEST(GetOAuth2Token, GetToken) {
  auto const expiration =
      std::chrono::system_clock::now() + std::chrono::minutes(15);
  auto access_token = AccessToken{"test-token", expiration};
  std::string const env_var = "something";
  ScopedEnvVar env_guard(kSelfSignedJwtEnvVar, env_var);

  auto mock_generator = std::make_shared<MockAccessTokenGenerator>();
  EXPECT_CALL(*mock_generator, GetToken())
      .Times(1)
      .WillOnce([&access_token, &env_var]() {
        EXPECT_EQ(GetEnv(kSelfSignedJwtEnvVar).value_or(""), env_var);
        return StatusOr<AccessToken>(access_token);
      });

  odbc_internal::StatusRecordOr<AccessToken> token =
      GetOAuth2Token(mock_generator);

  ASSERT_STATUS_RECORD_OK(token);
  EXPECT_EQ(token->token, "test-token");
  EXPECT_EQ(GetEnv(kSelfSignedJwtEnvVar).value_or(""), env_var);
}

TEST(GetOAuth2Token, UnauthenticatedPreservesDetailsByDefault) {
  std::string const env_var = "something";
  ScopedEnvVar env_guard(kSelfSignedJwtEnvVar, env_var);

  auto mock_generator = std::make_shared<MockAccessTokenGenerator>();
  EXPECT_CALL(*mock_generator, GetToken()).Times(1).WillOnce([&env_var]() {
    EXPECT_EQ(GetEnv(kSelfSignedJwtEnvVar).value_or(""), env_var);
    return Status(StatusCode::kUnauthenticated, "no access");
  });

  odbc_internal::StatusRecordOr<AccessToken> token =
      GetOAuth2Token(mock_generator);

  EXPECT_THAT(token, StatusRecordIs(odbc_internal::SQLStates::k_28000(),
                                    HasSubstr("no access")));
  EXPECT_EQ(GetEnv(kSelfSignedJwtEnvVar).value_or(""), env_var);
}

TEST(GetOAuth2Token, UnauthenticatedRedactsUpstreamDetailsWhenEnabled) {
  std::string const env_var = "something";
  ScopedEnvVar env_guard(kSelfSignedJwtEnvVar, env_var);
  auto mock_generator = std::make_shared<MockAccessTokenGenerator>();
  google::cloud::ErrorInfo error_info(
      "TOKEN_EXCHANGE_FAILED", "sts.googleapis.com",
      {{"subject_token", "eyJhbGciOiJSUzI1NiIsInR5cCI6IkpX"},
       {"token_url", "https://internal.example/token"}});
  EXPECT_CALL(*mock_generator, GetToken())
      .Times(1)
      .WillOnce([&env_var, error_info]() {
        EXPECT_EQ(GetEnv(kSelfSignedJwtEnvVar).value_or(""), env_var);
        return Status(
            StatusCode::kUnauthenticated,
            "no access: subject_token=eyJhbGciOiJSUzI1NiIsInR5cCI6IkpX "
            "body=root:x:0:0:root:/root:/bin/bash",
            error_info);
      });

  odbc_internal::StatusRecordOr<AccessToken> token =
      GetOAuth2Token(mock_generator, /*redact_error_details=*/true);

  EXPECT_THAT(
      token, StatusRecordIs(odbc_internal::SQLStates::k_28000(),
                            HasSubstr("Failed to obtain OAuth2 access token")));
  EXPECT_EQ(token.GetStatusRecord().native_error_code, 401);
  EXPECT_THAT(token.GetStatusRecord().message, HasSubstr("UNAUTHENTICATED"));
  EXPECT_THAT(token.GetStatusRecord().message, Not(HasSubstr("no access")));
  EXPECT_THAT(token.GetStatusRecord().message,
              Not(HasSubstr("eyJhbGciOiJSUzI1NiIsInR5cCI6IkpX")));
  EXPECT_THAT(token.GetStatusRecord().message, Not(HasSubstr("root:x:0:0")));
  EXPECT_THAT(token.GetStatusRecord().message,
              Not(HasSubstr("internal.example")));
  EXPECT_EQ(GetEnv(kSelfSignedJwtEnvVar).value_or(""), env_var);
}

TEST(GetOAuth2Token, DoesNotModifyUnsetEnvironment) {
  ScopedEnvVar env_guard(kSelfSignedJwtEnvVar, absl::nullopt);
  auto const expiration =
      std::chrono::system_clock::now() + std::chrono::minutes(15);
  auto const access_token = AccessToken{"test-token", expiration};

  auto mock_generator = std::make_shared<MockAccessTokenGenerator>();
  EXPECT_CALL(*mock_generator, GetToken()).Times(1).WillOnce([&access_token]() {
    EXPECT_FALSE(GetEnv(kSelfSignedJwtEnvVar).has_value());
    return StatusOr<AccessToken>(access_token);
  });

  odbc_internal::StatusRecordOr<AccessToken> token =
      GetOAuth2Token(mock_generator);

  ASSERT_STATUS_RECORD_OK(token);
  EXPECT_EQ(token->token, "test-token");
  EXPECT_FALSE(GetEnv(kSelfSignedJwtEnvVar).has_value());
}

TEST(GetOAuth2Token, ConcurrentCallsAndGetEnvAreRaceFree) {
  ScopedEnvVar env_guard(kSelfSignedJwtEnvVar, absl::nullopt);
  auto const expiration =
      std::chrono::system_clock::now() + std::chrono::minutes(15);

  class StubAccessTokenGenerator
      : public ::google::cloud::oauth2::AccessTokenGenerator {
   public:
    explicit StubAccessTokenGenerator(AccessToken token)
        : token_(std::move(token)) {}
    StatusOr<AccessToken> GetToken() override { return token_; }

   private:
    AccessToken token_;
  };

  auto generator = std::make_shared<StubAccessTokenGenerator>(
      AccessToken{"concurrent-token", expiration});

  constexpr int kNumTokenThreads = 4;
  constexpr int kNumReaderThreads = 4;
  constexpr int kIterations = 200;

  std::atomic<bool> start{false};
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  threads.reserve(kNumTokenThreads + kNumReaderThreads);

  for (int i = 0; i < kNumTokenThreads; ++i) {
    threads.emplace_back([&]() {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (int iter = 0; iter < kIterations; ++iter) {
        auto token = GetOAuth2Token(generator);
        if (!token.Ok() || token->token != "concurrent-token") {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }

  for (int i = 0; i < kNumReaderThreads; ++i) {
    threads.emplace_back([&]() {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (int iter = 0; iter < kIterations; ++iter) {
        if (GetEnv(kSelfSignedJwtEnvVar).has_value()) {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
        (void)GetEnv("PATH");
      }
    });
  }

  start.store(true, std::memory_order_release);
  for (auto& thread : threads) {
    thread.join();
  }

  EXPECT_EQ(failures.load(), 0);
  EXPECT_FALSE(GetEnv(kSelfSignedJwtEnvVar).has_value());
}

TEST(MakeTokenValidationOptions, DefaultUniverseDisablesSelfSignedJwt) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  Options const api_options =
      Options{}.set<google::cloud::UserAgentProductsOption>({"test-agent"});

  Options const validation_options = MakeTokenValidationOptions(api_options);

  EXPECT_FALSE(
      api_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  EXPECT_TRUE(
      validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  EXPECT_EQ(validation_options.get<google::cloud::UserAgentProductsOption>(),
            (std::vector<std::string>{"test-agent"}));
}

TEST(MakeTokenValidationOptions, ExplicitDefaultUniverseDisablesSelfSignedJwt) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  Options const googleapis_options = MakeTokenValidationOptions(
      Options{}.set<::google::cloud::internal::UniverseDomainOption>(
          "googleapis.com"));
  EXPECT_TRUE(
      googleapis_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());

  Options const empty_universe_options = MakeTokenValidationOptions(
      Options{}.set<::google::cloud::internal::UniverseDomainOption>(""));
  EXPECT_TRUE(
      empty_universe_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(MakeTokenValidationOptions, CustomUniversePreservesSelfSignedJwt) {
  Options const custom_options =
      Options{}
          .set<::google::cloud::internal::UniverseDomainOption>(
              "my-custom-universe.example")
          .set<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>(
              {});

  Options const validation_options = MakeTokenValidationOptions(custom_options);

  EXPECT_FALSE(
      validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  EXPECT_EQ(
      validation_options.get<::google::cloud::internal::UniverseDomainOption>(),
      "my-custom-universe.example");
}

TEST(MakeTokenValidationOptions, CustomUniverseEnvVarPreservesSelfSignedJwt) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar,
                              "my-custom-universe.example");

  Options const validation_options = MakeTokenValidationOptions(Options{});
  EXPECT_FALSE(
      validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());

  // Explicit default UniverseDomainOption takes precedence over the env var.
  Options const explicit_default = MakeTokenValidationOptions(
      Options{}.set<::google::cloud::internal::UniverseDomainOption>(
          "googleapis.com"));
  EXPECT_TRUE(
      explicit_default
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(ValidationCredentials,
     DefaultUniverseSetsOptionWhileApiCredentialsUnchanged) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedTempFile key_file("odbc_auth_test_default_universe_sa.json",
                          R"({"type":"service_account"})");
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kServiceAccount;
  conn_props.credentials_file_path = key_file.path();

  Options const api_options =
      Options{}.set<google::cloud::UserAgentProductsOption>({"test-agent"});
  auto api_credentials = CreateCredentials(conn_props, api_options);
  ASSERT_STATUS_RECORD_OK(api_credentials);

  auto validation_credentials =
      CreateCredentials(conn_props, MakeTokenValidationOptions(api_options));
  ASSERT_STATUS_RECORD_OK(validation_credentials);

  Options const extracted_api_options =
      ExtractCredentialsOptions(*(*api_credentials));
  Options const extracted_validation_options =
      ExtractCredentialsOptions(*(*validation_credentials));

  EXPECT_FALSE(
      extracted_api_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  EXPECT_TRUE(
      extracted_validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(ValidationCredentials, CustomUniverseDoesNotSetOption) {
  ScopedTempFile key_file("odbc_auth_test_custom_universe_sa.json",
                          R"({"type":"service_account"})");
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kServiceAccount;
  conn_props.credentials_file_path = key_file.path();

  Options const api_options =
      Options{}.set<::google::cloud::internal::UniverseDomainOption>(
          "my-custom-universe.example");
  auto api_credentials = CreateCredentials(conn_props, api_options);
  ASSERT_STATUS_RECORD_OK(api_credentials);

  auto validation_credentials =
      CreateCredentials(conn_props, MakeTokenValidationOptions(api_options));
  ASSERT_STATUS_RECORD_OK(validation_credentials);

  Options const extracted_api_options =
      ExtractCredentialsOptions(*(*api_credentials));
  Options const extracted_validation_options =
      ExtractCredentialsOptions(*(*validation_credentials));

  EXPECT_FALSE(
      extracted_api_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  EXPECT_FALSE(
      extracted_validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  EXPECT_EQ(extracted_validation_options
                .get<::google::cloud::internal::UniverseDomainOption>(),
            "my-custom-universe.example");
}

TEST(ValidationCredentials, ServiceAccountJsonCustomUniverseDoesNotSetOption) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedTempFile key_file(
      "odbc_auth_test_sa_json_custom_universe.json",
      R"({"type":"service_account","universe_domain":"my-custom-universe.example"})");
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kServiceAccount;
  conn_props.credentials_file_path = key_file.path();

  auto validation_credentials =
      CreateCredentials(conn_props, MakeTokenValidationOptions(Options{}));
  ASSERT_STATUS_RECORD_OK(validation_credentials);

  Options const extracted_validation_options =
      ExtractCredentialsOptions(*(*validation_credentials));
  EXPECT_FALSE(
      extracted_validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(ValidationCredentials,
     AdcServiceAccountJsonCustomUniverseDoesNotSetOption) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedTempFile key_file(
      "odbc_auth_test_adc_json_custom_universe.json",
      R"({"type":"service_account","universe_domain":"my-custom-universe.example"})");
  ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, key_file.path());
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kApplicationDefault;

  auto validation_credentials =
      CreateCredentials(conn_props, MakeTokenValidationOptions(Options{}));
  ASSERT_STATUS_RECORD_OK(validation_credentials);

  Options const extracted_validation_options =
      ExtractCredentialsOptions(*(*validation_credentials));
  EXPECT_FALSE(
      extracted_validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(ValidationCredentials, AdcWellKnownPathCustomUniverseDoesNotSetOption) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedWellKnownAdcFile adc_file(
      "odbc_auth_test_adc_well_known_custom_universe",
      R"({"type":"service_account","universe_domain":"my-custom-universe.example"})");
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kApplicationDefault;

  {
    ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, absl::nullopt);
    auto validation_credentials =
        CreateCredentials(conn_props, MakeTokenValidationOptions(Options{}));
    ASSERT_STATUS_RECORD_OK(validation_credentials);

    Options const extracted_validation_options =
        ExtractCredentialsOptions(*(*validation_credentials));
    EXPECT_FALSE(
        extracted_validation_options.has<
            ::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  }

  {
    ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, "");
    auto validation_credentials =
        CreateCredentials(conn_props, MakeTokenValidationOptions(Options{}));
    ASSERT_STATUS_RECORD_OK(validation_credentials);

    Options const extracted_validation_options =
        ExtractCredentialsOptions(*(*validation_credentials));
    EXPECT_FALSE(
        extracted_validation_options.has<
            ::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
  }
}

TEST(ValidationCredentials, AdcWellKnownPathDefaultUniverseKeepsOption) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, absl::nullopt);
  ScopedWellKnownAdcFile adc_file(
      "odbc_auth_test_adc_well_known_default_universe",
      R"({"type":"service_account","universe_domain":"googleapis.com"})");
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kApplicationDefault;

  auto validation_credentials =
      CreateCredentials(conn_props, MakeTokenValidationOptions(Options{}));
  ASSERT_STATUS_RECORD_OK(validation_credentials);

  Options const extracted_validation_options =
      ExtractCredentialsOptions(*(*validation_credentials));
  EXPECT_TRUE(
      extracted_validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(ValidationCredentials,
     AdcImpersonatedServiceAccountCustomUniverseDoesNotSetOption) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedTempFile key_file(
      "odbc_auth_test_adc_impersonated_custom_universe.json",
      R"({"type":"impersonated_service_account","service_account_impersonation_url":"https://iamcredentials.my-custom-universe.example/v1/projects/-/serviceAccounts/target@example.iam.gserviceaccount.com:generateAccessToken","source_credentials":{"type":"service_account","universe_domain":"my-custom-universe.example"}})");
  ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, key_file.path());
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kApplicationDefault;

  auto validation_credentials =
      CreateCredentials(conn_props, MakeTokenValidationOptions(Options{}));
  ASSERT_STATUS_RECORD_OK(validation_credentials);

  Options const extracted_validation_options =
      ExtractCredentialsOptions(*(*validation_credentials));
  EXPECT_FALSE(
      extracted_validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(ValidationCredentials,
     AdcImpersonatedServiceAccountDefaultUniverseKeepsOption) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);
  ScopedTempFile key_file(
      "odbc_auth_test_adc_impersonated_default_universe.json",
      R"({"type":"impersonated_service_account","service_account_impersonation_url":"https://iamcredentials.googleapis.com/v1/projects/-/serviceAccounts/target@example.iam.gserviceaccount.com:generateAccessToken","source_credentials":{"type":"service_account","universe_domain":"googleapis.com"}})");
  ScopedEnvVar adc_guard(kGoogleApplicationCredentialsEnvVar, key_file.path());
  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kApplicationDefault;

  auto validation_credentials =
      CreateCredentials(conn_props, MakeTokenValidationOptions(Options{}));
  ASSERT_STATUS_RECORD_OK(validation_credentials);

  Options const extracted_validation_options =
      ExtractCredentialsOptions(*(*validation_credentials));
  EXPECT_TRUE(
      extracted_validation_options
          .has<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>());
}

TEST(GetOAuth2Token, PreservesSqlStateAndScrubsHttpAndFileSnippets) {
  struct Case {
    StatusCode code;
    std::string expected_sql_state;
    SQLINTEGER expected_native_code;
    std::string expected_code_name;
  };
  std::vector<Case> const cases = {
      {StatusCode::kInvalidArgument, odbc_internal::SQLStates::k_42000(), 400,
       "INVALID_ARGUMENT"},
      {StatusCode::kPermissionDenied, odbc_internal::SQLStates::k_42000(), 403,
       "PERMISSION_DENIED"},
      {StatusCode::kInternal, odbc_internal::SQLStates::k_HY000(), 501,
       "INTERNAL"},
  };
  for (auto const& c : cases) {
    auto mock_generator = std::make_shared<MockAccessTokenGenerator>();
    EXPECT_CALL(*mock_generator, GetToken())
        .Times(1)
        .WillOnce(Return(Status(
            c.code,
            "HTTP 500 raw-internal-secret-body /etc/shadow secret-prefix")));

    odbc_internal::StatusRecordOr<AccessToken> token =
        GetOAuth2Token(mock_generator, /*redact_error_details=*/true);

    EXPECT_THAT(token, StatusRecordIs(c.expected_sql_state,
                                      HasSubstr(c.expected_code_name)));
    EXPECT_EQ(token.GetStatusRecord().native_error_code,
              c.expected_native_code);
    EXPECT_THAT(token.GetStatusRecord().message,
                Not(HasSubstr("raw-internal-secret-body")));
    EXPECT_THAT(token.GetStatusRecord().message, Not(HasSubstr("/etc/shadow")));
    EXPECT_THAT(token.GetStatusRecord().message,
                Not(HasSubstr("secret-prefix")));
  }
}

TEST(ExternalAuthentication, InvalidPathFileDoesNotExist) {
  std::string invalid_path = "non_existing_key.json";
  auto credentials =
      CreateCredentials({OauthMechanism::kExternalUser, invalid_path});

  EXPECT_THAT(credentials,
              StatusRecordIs(odbc_internal::SQLStates::k_HY000(),
                             testing::HasSubstr(
                                 "Could not open External Account key file")));
}

TEST(ExternalAuthentication, FailEmptyJsonPathNoReqdByoidPropsSet) {
  auto credentials = CreateCredentials({OauthMechanism::kExternalUser, ""});

  EXPECT_THAT(
      credentials,
      StatusRecordIs(
          odbc_internal::SQLStates::k_HY000(),
          HasSubstr("The path to the external auth JSON file can't be empty")));
}

TEST(ExternalAuthentication, FailInvalidCredentialSourceJson) {
  auto credentials = CreateCredentials(
      {OauthMechanism::kExternalUser, "", "test-aud-url", "test-creds-src"});

  EXPECT_THAT(
      credentials,
      StatusRecordIs(
          odbc_internal::SQLStates::k_HY000(),
          HasSubstr("BYOID_CREDENTIALSOURCE is not a valid JSON string")));
}

TEST(ExternalAuthentication, FailNonObjectCredentialSourceJson) {
  std::vector<std::string> const non_object_payloads = {
      "null", "true", "42", R"("string-value")", R"(["file", "/etc/passwd"])",
      "{}",
  };
  for (std::string const& payload : non_object_payloads) {
    auto json_result = CreateJsonCredsObject(
        "test-aud", payload, "", "test-subj-token", "test-token-url");
    EXPECT_THAT(
        json_result,
        StatusRecordIs(
            odbc_internal::SQLStates::k_HY000(),
            HasSubstr(
                "BYOID_CREDENTIALSOURCE must be a non-empty JSON object")))
        << "payload=" << payload;

    auto creds_result = CreateCredentials(
        {OauthMechanism::kExternalUser, "", "test-aud-url", payload, "",
         "test-sub-token-type", "test-token-url"});
    EXPECT_THAT(
        creds_result,
        StatusRecordIs(
            odbc_internal::SQLStates::k_HY000(),
            HasSubstr(
                "BYOID_CREDENTIALSOURCE must be a non-empty JSON object")))
        << "payload=" << payload;
  }
}

TEST(CreateJsonCredsObject, WithPoolUser) {
  StatusRecordOr<nlohmann::json> result = CreateJsonCredsObject(
      "test-aud", R"({"file": "test-creds"})", "test-pool-user_project",
      "test-subj-token", "test-token-url");
  ASSERT_STATUS_RECORD_OK(result);
  EXPECT_EQ(result->value("type", ""), "external_account");
  EXPECT_EQ(result->value("audience", ""), "test-aud");
  EXPECT_EQ(result->value("credential_source", nlohmann::json::object()),
            nlohmann::json::parse(R"({"file": "test-creds"})"));
  EXPECT_EQ(result->value("subject_token_type", ""), "test-subj-token");
  EXPECT_EQ(result->value("token_url", ""), "test-token-url");
  EXPECT_EQ(result->value("workforce_pool_user_project", ""),
            "test-pool-user_project");
}

TEST(CreateJsonCredsObject, WithoutPoolUser) {
  StatusRecordOr<nlohmann::json> result =
      CreateJsonCredsObject("test-aud", R"({"file": "test-creds"})", "",
                            "test-subj-token", "test-token-url");
  ASSERT_STATUS_RECORD_OK(result);
  EXPECT_EQ(result->value("type", ""), "external_account");
  EXPECT_EQ(result->value("audience", ""), "test-aud");
  EXPECT_EQ(result->value("credential_source", nlohmann::json::object()),
            nlohmann::json::parse(R"({"file": "test-creds"})"));
  EXPECT_EQ(result->value("subject_token_type", ""), "test-subj-token");
  EXPECT_EQ(result->value("token_url", ""), "test-token-url");
  EXPECT_EQ(result->value("workforce_pool_user_project", "NotSet"), "NotSet");
}

TEST(ExternalAuthentication, SuccessByoidPropsSetWithPoolUser) {
  auto credentials =
      CreateCredentials({OauthMechanism::kExternalUser, "", "test-aud-url",
                         R"({"file": "test-creds-src"})", "test-pool-user",
                         "test-sub-token-type", "test-token-url"});

  ASSERT_STATUS_RECORD_OK(credentials);
}

TEST(ExternalAuthentication, SuccessByoidPropsSetWithoutPoolUser) {
  auto credentials =
      CreateCredentials({OauthMechanism::kExternalUser, "", "test-aud-url",
                         R"({"file": "test-creds-src"})", "",
                         "test-sub-token-type", "test-token-url"});

  ASSERT_STATUS_RECORD_OK(credentials);
}

TEST(IsValidUniverseDomain, ValidatesDnsHostnameSyntax) {
  EXPECT_TRUE(IsValidUniverseDomain("googleapis.com"));
  EXPECT_TRUE(IsValidUniverseDomain("s3nsapis.fr"));
  EXPECT_TRUE(IsValidUniverseDomain("S3NSAPIS.FR"));
  EXPECT_TRUE(IsValidUniverseDomain("my-custom-universe.example"));
  EXPECT_TRUE(IsValidUniverseDomain("a.b-c.d1"));

  EXPECT_FALSE(IsValidUniverseDomain(""));
  EXPECT_FALSE(IsValidUniverseDomain("localhost"));
  EXPECT_FALSE(IsValidUniverseDomain("127.0.0.1"));
  EXPECT_FALSE(IsValidUniverseDomain("evil.com/foo#"));
  EXPECT_FALSE(IsValidUniverseDomain("evil.com?x=1#"));
  EXPECT_FALSE(IsValidUniverseDomain("evil.com:8443"));
  EXPECT_FALSE(IsValidUniverseDomain("s3nsapis.fr/../../other#"));
  EXPECT_FALSE(IsValidUniverseDomain("https://s3nsapis.fr"));
  EXPECT_FALSE(IsValidUniverseDomain("user@s3nsapis.fr"));
  EXPECT_FALSE(IsValidUniverseDomain("s3nsapis.fr\\foo"));
  EXPECT_FALSE(IsValidUniverseDomain("s3nsapis.fr%2ffoo"));
  EXPECT_FALSE(IsValidUniverseDomain("s3nsapis.fr "));
  EXPECT_FALSE(IsValidUniverseDomain("s3nsapis.fr\n"));
  EXPECT_FALSE(IsValidUniverseDomain("s3nsapis.fr."));
  EXPECT_FALSE(IsValidUniverseDomain(".s3nsapis.fr"));
  EXPECT_FALSE(IsValidUniverseDomain("s3ns..fr"));
  EXPECT_FALSE(IsValidUniverseDomain("-bad.example"));
  EXPECT_FALSE(IsValidUniverseDomain("bad-.example"));
  EXPECT_FALSE(IsValidUniverseDomain(std::string(64, 'a') + ".com"));
  EXPECT_FALSE(IsValidUniverseDomain(std::string(250, 'a') + ".com"));
}

TEST(DefaultByoidTokenUrl, DerivesFromUniverseDomain) {
  EXPECT_EQ(DefaultByoidTokenUrl(""), kDefaultTokenUrl);
  EXPECT_EQ(DefaultByoidTokenUrl("googleapis.com"), kDefaultTokenUrl);
  EXPECT_EQ(DefaultByoidTokenUrl("s3nsapis.fr"),
            "https://sts.s3nsapis.fr/v1/token");
  EXPECT_EQ(DefaultByoidTokenUrl("S3NSAPIS.FR"),
            "https://sts.s3nsapis.fr/v1/token");
  EXPECT_EQ(DefaultByoidTokenUrl("evil.com/foo#"), "");
  EXPECT_EQ(DefaultByoidTokenUrl("evil.com:8443"), "");
}

TEST(CreateJsonCredsObject, PopulatesUniverseDomainAndDefaultTokenUrl) {
  StatusRecordOr<nlohmann::json> default_result = CreateJsonCredsObject(
      "test-aud", R"({"file": "test-creds"})", "", kSubTokenTypeDefault, "");
  ASSERT_STATUS_RECORD_OK(default_result);
  EXPECT_EQ(default_result->value("token_url", ""), kDefaultTokenUrl);
  EXPECT_EQ(default_result->value("universe_domain", ""), "googleapis.com");

  StatusRecordOr<nlohmann::json> custom_default_url =
      CreateJsonCredsObject("test-aud", R"({"file": "test-creds"})", "",
                            kSubTokenTypeDefault, "", "S3NSAPIS.FR");
  ASSERT_STATUS_RECORD_OK(custom_default_url);
  EXPECT_EQ(custom_default_url->value("token_url", ""),
            "https://sts.s3nsapis.fr/v1/token");
  EXPECT_EQ(custom_default_url->value("universe_domain", ""), "s3nsapis.fr");

  StatusRecordOr<nlohmann::json> custom_explicit_url = CreateJsonCredsObject(
      "test-aud", R"({"file": "test-creds"})", "", kSubTokenTypeDefault,
      "https://sts-psc.p.s3nsapis.fr/v1/token", "S3NSAPIS.FR");
  ASSERT_STATUS_RECORD_OK(custom_explicit_url);
  EXPECT_EQ(custom_explicit_url->value("token_url", ""),
            "https://sts-psc.p.s3nsapis.fr/v1/token");
  EXPECT_EQ(custom_explicit_url->value("universe_domain", ""), "s3nsapis.fr");

  for (char const* bad_ud : {"evil.com/foo#", "evil.com?x=1#", "evil.com:8443",
                             "s3nsapis.fr/../../other#"}) {
    StatusRecordOr<nlohmann::json> invalid_ud =
        CreateJsonCredsObject("test-aud", R"({"file": "test-creds"})", "",
                              kSubTokenTypeDefault, "", bad_ud);
    ASSERT_FALSE(invalid_ud.Ok()) << bad_ud;
    EXPECT_EQ(invalid_ud.GetStatusRecord().sql_state,
              odbc_internal::SQLStates::k_HY024())
        << bad_ud;
  }
}

TEST(ExternalAuthentication, ByoidPropagatesUniverseDomainFromOptionsAndProps) {
  ScopedEnvVar universe_guard(kUniverseDomainEnvVar, absl::nullopt);

  ConnProps conn_props{};
  conn_props.auth_mechanism = OauthMechanism::kExternalUser;
  conn_props.byoid_aud_url =
      "//iam.s3nsapis.fr/projects/123/locations/global/workloadIdentityPools/"
      "pool/providers/provider";
  conn_props.byoid_creds_src = R"({"file": "/tmp/subject-token"})";
  conn_props.byoid_subj_token_type = kSubTokenTypeDefault;
  conn_props.byoid_token_url = "";
  conn_props.gcd.universe_domain = "fallback.example.com";

  // UniverseDomainOption takes precedence over conn_props.gcd.universe_domain
  // and flows into JSON + mapped creds.
  Options const options =
      Options{}.set<::google::cloud::internal::UniverseDomainOption>(
          "s3nsapis.fr");
  auto creds_from_options = CreateCredentials(conn_props, options);
  ASSERT_STATUS_RECORD_OK(creds_from_options);
  nlohmann::json parsed_from_options =
      nlohmann::json::parse(ExtractExternalAccountJson(*(*creds_from_options)));
  EXPECT_EQ(parsed_from_options.value("token_url", ""),
            "https://sts.s3nsapis.fr/v1/token");
  EXPECT_EQ(parsed_from_options.value("universe_domain", ""), "s3nsapis.fr");
  auto mapped_ud = ::google::cloud::rest_internal::MapCredentials(
                       *(*creds_from_options), options)
                       ->universe_domain(options);
  ASSERT_TRUE(mapped_ud.ok()) << mapped_ud.status();
  EXPECT_EQ(*mapped_ud, "s3nsapis.fr");

  // Falls back to conn_props.gcd.universe_domain when UniverseDomainOption is
  // unset.
  conn_props.gcd.universe_domain = "S3NSAPIS.FR";
  auto creds_from_props = CreateCredentials(conn_props);
  ASSERT_STATUS_RECORD_OK(creds_from_props);
  nlohmann::json parsed_from_props =
      nlohmann::json::parse(ExtractExternalAccountJson(*(*creds_from_props)));
  EXPECT_EQ(parsed_from_props.value("token_url", ""),
            "https://sts.s3nsapis.fr/v1/token");
  EXPECT_EQ(parsed_from_props.value("universe_domain", ""), "s3nsapis.fr");
}
}  // namespace google::cloud::odbc_bigquery_client_interface
