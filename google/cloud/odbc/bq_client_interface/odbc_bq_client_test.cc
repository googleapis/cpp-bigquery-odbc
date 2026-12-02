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
#include <gtest/gtest.h>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace google::cloud::odbc_bigquery_client_interface {

using google::cloud::odbc_bigquery_client_interface::ODBCBQClient;
using google::cloud::odbc_testing_utils::StatusRecordIs;
using ::testing::HasSubstr;

namespace {

class ScopedTempJsonFile {
 public:
  explicit ScopedTempJsonFile(std::string const& contents) {
    static std::atomic<int> counter{0};
    auto filename =
        "odbc_bq_client_test_" + std::to_string(counter.fetch_add(1)) + ".json";
    path_ = (std::filesystem::temp_directory_path() / filename).string();
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    out << contents;
  }
  ~ScopedTempJsonFile() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }
  [[nodiscard]] std::string const& path() const { return path_; }

 private:
  std::string path_;
};

std::string GenerateFakePrivateKeyPem() {
  std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
      EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr), &EVP_PKEY_CTX_free);
  if (!ctx || EVP_PKEY_keygen_init(ctx.get()) <= 0 ||
      EVP_PKEY_CTX_set_rsa_keygen_bits(ctx.get(), 2048) <= 0) {
    return "";
  }
  EVP_PKEY* raw_key = nullptr;
  if (EVP_PKEY_keygen(ctx.get(), &raw_key) <= 0 || raw_key == nullptr) {
    return "";
  }
  std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(raw_key,
                                                          &EVP_PKEY_free);
  std::unique_ptr<BIO, decltype(&BIO_free_all)> bio(BIO_new(BIO_s_mem()),
                                                    &BIO_free_all);
  if (!bio ||
      PEM_write_bio_PKCS8PrivateKey(bio.get(), key.get(), nullptr, nullptr, 0,
                                    nullptr, nullptr) != 1) {
    return "";
  }
  std::string pem;
  std::array<char, 1024> buf{};
  for (;;) {
    int n = BIO_read(bio.get(), buf.data(), static_cast<int>(buf.size()));
    if (n <= 0) break;
    pem.append(buf.data(), static_cast<std::size_t>(n));
  }
  return pem;
}

}  // namespace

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

TEST(ODBCBQClient, CreateBQClientValidatesUniverseDomainAndCredentials) {
  std::string fake_private_key = GenerateFakePrivateKeyPem();
  ASSERT_FALSE(fake_private_key.empty());

  nlohmann::json tpc_sa = {
      {"type", "service_account"},
      {"project_id", "test-project"},
      {"private_key_id", "key-id"},
      {"private_key", fake_private_key},
      {"client_email", "sa@test-project.iam.gserviceaccount.com"},
      {"client_id", "123456789"},
      {"token_uri", "https://oauth2.s3nsapis.fr/token"},
      {"universe_domain", "s3nsapis.fr"},
  };
  ScopedTempJsonFile tpc_sa_file(tpc_sa.dump());

  // Malformed UniverseDomain fails with HY024 before credential loading.
  ConnProps bad_domain_props{OauthMechanism::kServiceAccount,
                             tpc_sa_file.path()};
  bad_domain_props.gcd.universe_domain = "https://s3nsapis.fr";
  EXPECT_THAT(ODBCBQClient::CreateBQClient(bad_domain_props),
              StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                             HasSubstr("Invalid UniverseDomain")));

  // EnableGCD=1 with empty UniverseDomain and no PSC fails with HY024.
  ConnProps empty_gcd_props{OauthMechanism::kServiceAccount,
                            tpc_sa_file.path()};
  empty_gcd_props.gcd.enable_gcd = true;
  EXPECT_THAT(ODBCBQClient::CreateBQClient(empty_gcd_props),
              StatusRecordIs(odbc_internal::SQLStates::k_HY024(),
                             HasSubstr("Invalid UniverseDomain")));

  // Omitting UniverseDomain with TPC credentials fails closed (28000) instead
  // of sending TPC tokens to googleapis.com.
  ConnProps missing_ud_props{OauthMechanism::kServiceAccount,
                             tpc_sa_file.path()};
  EXPECT_THAT(ODBCBQClient::CreateBQClient(missing_ud_props),
              StatusRecordIs(odbc_internal::SQLStates::k_28000(),
                             HasSubstr("does not match the universe domain")));

  // Matching UniverseDomain (even without EnableGCD=1, matching public docs)
  // succeeds.
  ConnProps matching_tpc_props{OauthMechanism::kServiceAccount,
                               tpc_sa_file.path()};
  matching_tpc_props.gcd.universe_domain = "s3nsapis.fr";
  ASSERT_STATUS_RECORD_OK(ODBCBQClient::CreateBQClient(matching_tpc_props));

  // Service account impersonation with matching TPC ServiceAccount succeeds.
  ConnProps imp_tpc_sa_props = matching_tpc_props;
  imp_tpc_sa_props.impersonated_email =
      "target@test-project.iam.gserviceaccount.com";
  ASSERT_STATUS_RECORD_OK(ODBCBQClient::CreateBQClient(imp_tpc_sa_props));

  // AuthorizedUser + impersonation in a non-default universe fails closed
  // because google-cloud-cpp v3.10.0 AuthorizedUserCredentials ignores
  // universe_domain when resolving REST IAM endpoints.
  nlohmann::json tpc_user = {
      {"type", "authorized_user"},        {"client_id", "cid"},
      {"client_secret", "csec"},          {"refresh_token", "rtok"},
      {"universe_domain", "s3nsapis.fr"},
  };
  ScopedTempJsonFile tpc_user_file(tpc_user.dump());
  ConnProps imp_tpc_user_props{OauthMechanism::kUserAccount,
                               tpc_user_file.path()};
  imp_tpc_user_props.gcd.universe_domain = "s3nsapis.fr";
  imp_tpc_user_props.impersonated_email =
      "target@test-project.iam.gserviceaccount.com";
  EXPECT_THAT(ODBCBQClient::CreateBQClient(imp_tpc_user_props),
              StatusRecordIs(
                  odbc_internal::SQLStates::k_28000(),
                  HasSubstr("do not support service account impersonation")));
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
