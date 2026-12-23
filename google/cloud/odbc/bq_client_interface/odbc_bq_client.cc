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
#include "google/cloud/odbc/bq_client_interface/datasets.h"
#include "google/cloud/odbc/bq_client_interface/jobs.h"
#include "google/cloud/odbc/bq_client_interface/odbc_authentication.h"
#include "google/cloud/odbc/bq_client_interface/projects.h"
#include "google/cloud/odbc/bq_client_interface/storage.h"
#include "google/cloud/odbc/bq_client_interface/tables.h"
#include "google/cloud/odbc/bq_client_interface/utils.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/odbc/internal/version.h"
#include "google/cloud/backoff_policy.h"
#include "google/cloud/common_options.h"
#include "google/cloud/completion_queue.h"
#include "google/cloud/credentials.h"
#include "google/cloud/grpc_options.h"
#include "google/cloud/internal/getenv.h"
#include "google/cloud/internal/oauth2_service_account_credentials.h"
#include "google/cloud/internal/unified_rest_credentials.h"
#include "google/cloud/status.h"
#include "google/cloud/universe_domain_options.h"
#include "absl/log/log.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include <grpcpp/security/tls_credentials_options.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#if defined(__has_include)
#if __has_include(<openssl/crypto.h>)
#include <openssl/crypto.h>
#endif
#endif

namespace google::cloud::odbc_bigquery_client_interface {

using google::cloud::StatusOr;
using ::google::cloud::bigquery_storage_v1::BigQueryReadClient;
using ::google::cloud::bigquery_storage_v1::MakeBigQueryReadConnection;
using ::google::cloud::bigquery_v2_minimal_internal::Dataset;
using ::google::cloud::bigquery_v2_minimal_internal::DatasetClient;
using ::google::cloud::bigquery_v2_minimal_internal::GetQueryResults;
using ::google::cloud::bigquery_v2_minimal_internal::GetQueryResultsRequest;
using ::google::cloud::bigquery_v2_minimal_internal::Job;
using ::google::cloud::bigquery_v2_minimal_internal::JobClient;
using ::google::cloud::bigquery_v2_minimal_internal::ListFormatDataset;
using ::google::cloud::bigquery_v2_minimal_internal::ListFormatJob;
using ::google::cloud::bigquery_v2_minimal_internal::ListFormatTable;
using ::google::cloud::bigquery_v2_minimal_internal::MakeBigQueryJobConnection;
using ::google::cloud::bigquery_v2_minimal_internal::MakeDatasetConnection;
using ::google::cloud::bigquery_v2_minimal_internal::MakeProjectConnection;
using ::google::cloud::bigquery_v2_minimal_internal::MakeTableConnection;
using ::google::cloud::bigquery_v2_minimal_internal::PostQueryRequest;
using ::google::cloud::bigquery_v2_minimal_internal::PostQueryResults;
using ::google::cloud::bigquery_v2_minimal_internal::Project;
using ::google::cloud::bigquery_v2_minimal_internal::ProjectClient;
using ::google::cloud::bigquery_v2_minimal_internal::QueryRequest;
using ::google::cloud::bigquery_v2_minimal_internal::Table;
using ::google::cloud::bigquery_v2_minimal_internal::TableClient;
using ::google::cloud::odbc_bigquery_client_interface::CreateCredentials;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;
using ::google::cloud::serviceusage_v1::MakeServiceUsageConnection;
using ::google::cloud::serviceusage_v1::ServiceUsageClient;

#ifdef _WIN32
#include <wincrypt.h>
#include <windows.h>

odbc_internal::StatusRecordOr<std::string> ExportWindowsSystemCertsToPem() {
  char temp_path[MAX_PATH];
  GetTempPathA(MAX_PATH, temp_path);
  std::string pem_file = std::string(temp_path) + "bqca_roots.pem";

  WIN32_FILE_ATTRIBUTE_DATA file_info;
  if (GetFileAttributesExA(pem_file.c_str(), GetFileExInfoStandard,
                           &file_info)) {
    if (file_info.nFileSizeHigh > 0 || file_info.nFileSizeLow > 0) {
      return pem_file;
    }
  }

  LOG(INFO)
      << "ExportWindowsSystemCertsToPem:: Calling CertOpenSystemStoreA...";
  HCERTSTORE h_store = CertOpenSystemStoreA(NULL, "ROOT");
  if (!h_store) {
    LOG(ERROR) << "Failed to open Windows ROOT certificate store.";
    return odbc_internal::StatusRecord{
        odbc_internal::SQLStates::k_HY000(),
        "Failed to open Windows ROOT certificate store."};
  }

  PCCERT_CONTEXT p_context = nullptr;
  std::string pem_data;

  while ((p_context = CertEnumCertificatesInStore(h_store, p_context)) !=
         nullptr) {
    DWORD size = 0;
    if (!CryptBinaryToStringA(p_context->pbCertEncoded,
                              p_context->cbCertEncoded,
                              CRYPT_STRING_BASE64HEADER, NULL, &size)) {
      continue;
    }

    std::vector<char> buffer(size);
    if (CryptBinaryToStringA(p_context->pbCertEncoded, p_context->cbCertEncoded,
                             CRYPT_STRING_BASE64HEADER, buffer.data(), &size)) {
      pem_data.append(buffer.data());
      pem_data.append("\n");
    }
  }

  CertCloseStore(h_store, 0);

  HANDLE h_file = CreateFileA(pem_file.c_str(), GENERIC_WRITE, 0, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

  if (h_file == INVALID_HANDLE_VALUE) {
    LOG(ERROR) << "Failed to create .pem file.";
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY000(),
                                       "Failed to create .pem file."};
  }

  DWORD bytes_written = 0;
  BOOL ok =
      WriteFile(h_file, pem_data.data(), static_cast<DWORD>(pem_data.size()),
                &bytes_written, NULL);

  CloseHandle(h_file);

  if (!ok || bytes_written != pem_data.size()) {
    LOG(ERROR) << "Failed to write certificate data to .pem file.";
    return odbc_internal::StatusRecord{
        odbc_internal::SQLStates::k_HY000(),
        "Failed to write certificate data to .pem file."};
  }

  return pem_file;
}

#endif

namespace {

void EnsureOpenSslNoAtExit() {
#ifdef OPENSSL_INIT_NO_ATEXIT
  static std::once_flag init_flag;
  std::call_once(init_flag, [] {
    // Suppress OpenSSL's default atexit(OPENSSL_cleanup) registration.
    // gRPC's WorkStealingThreadPool tears down grpc_ssl_credentials
    // (X509_STORE_free / SSL_CTX_free) asynchronously after SQLDisconnect/
    // SQLFreeHandle returns; running OPENSSL_cleanup() concurrently during
    // process exit corrupts the heap in ossl_lib_ctx_default_deinit().
    OPENSSL_init_crypto(OPENSSL_INIT_NO_ATEXIT, nullptr);
  });
#endif
}

google::cloud::ProxyConfig CreateProxyConfig(std::string hostname,
                                             std::string port,
                                             std::string username,
                                             std::string password,
                                             std::string scheme = "http") {
  google::cloud::ProxyConfig proxy_config;
  proxy_config.set_hostname(std::move(hostname))
      .set_port(std::move(port))
      .set_username(std::move(username))
      .set_password(std::move(password))
      .set_scheme(std::move(scheme));
  return proxy_config;
}

StatusRecordOr<std::shared_ptr<Credentials>> CreateConnectionCredentials(
    ConnProps const& conn_props, google::cloud::Options const& options) {
  StatusRecordOr<std::shared_ptr<Credentials>> credentials =
      CreateCredentials(conn_props, options);
  if (!credentials.Ok()) {
    LOG(ERROR) << "CreateBQClient::CreateCredentials:: "
               << credentials.GetStatusRecord().message;
    return credentials.GetStatusRecord();
  }
  if (credentials.GetValue() == nullptr) {
    LOG(ERROR)
        << "CreateBQClient::CreateCredentials:: credentials pointer is null";
    return google::cloud::odbc_internal::StatusRecord{
        google::cloud::odbc_internal::SQLStates::k_HY000(),
        "Failed to create credentials: null pointer returned"};
  }

  if (!conn_props.impersonated_email.empty()) {
    credentials = google::cloud::MakeImpersonateServiceAccountCredentials(
        credentials.GetValue(), conn_props.impersonated_email, options);
    if (credentials.GetValue() == nullptr) {
      LOG(ERROR)
          << "CreateBQClient::MakeImpersonateServiceAccountCredentials:: "
             "credentials pointer is null";
      return google::cloud::odbc_internal::StatusRecord{
          google::cloud::odbc_internal::SQLStates::k_HY000(),
          "Failed to create impersonated credentials: null pointer returned"};
    }
  }

  return credentials;
}

constexpr char const* kDefaultUniverseDomain = "googleapis.com";
constexpr char const* kUniverseDomainEnvVar = "GOOGLE_CLOUD_UNIVERSE_DOMAIN";

class BoundedUniverseDomainRetryPolicy final
    : public ::google::cloud::internal::UniverseDomainRetryPolicy {
 public:
  explicit BoundedUniverseDomainRetryPolicy(int remaining = 3)
      : remaining_(remaining) {}
  bool OnFailure(Status const& status) override {
    return !IsPermanentFailure(status) && --remaining_ > 0;
  }
  [[nodiscard]] bool IsExhausted() const override { return remaining_ <= 0; }
  [[nodiscard]] bool IsPermanentFailure(Status const& status) const override {
    return status.code() != StatusCode::kOk &&
           status.code() != StatusCode::kUnavailable;
  }
  [[nodiscard]] std::unique_ptr<UniverseDomainRetryPolicy> clone()
      const override {
    return std::make_unique<BoundedUniverseDomainRetryPolicy>(remaining_);
  }

 private:
  int remaining_;
};

StatusRecordOr<std::string> ResolveUniverseDomain(ConnProps const& conn_props) {
  std::string effective;
  if (!conn_props.gcd.universe_domain.empty()) {
    if (!IsValidUniverseDomain(conn_props.gcd.universe_domain)) {
      return StatusRecord{
          SQLStates::k_HY024(),
          "Invalid UniverseDomain: must be a valid DNS hostname"};
    }
    effective = absl::AsciiStrToLower(conn_props.gcd.universe_domain);
  } else if (conn_props.gcd.enable_gcd && conn_props.psc.empty()) {
    return StatusRecord{SQLStates::k_HY024(),
                        "Invalid UniverseDomain: value cannot be empty when "
                        "EnableGCD is enabled"};
  } else {
    effective = kDefaultUniverseDomain;
  }

  auto env_ud = ::google::cloud::internal::GetEnv(kUniverseDomainEnvVar);
  if (env_ud.has_value() && !env_ud->empty() &&
      !absl::EqualsIgnoreCase(*env_ud, effective)) {
    return StatusRecord{
        SQLStates::k_HY024(),
        absl::StrCat("Environment variable ", kUniverseDomainEnvVar, " (",
                     *env_ud, ") conflicts with configured UniverseDomain (",
                     effective, ")")};
  }
  return effective;
}

StatusRecord ValidateAdcUniverseDomain(Credentials const& credentials,
                                       Options const& options) {
  Options mds_options = options;
  if (!mds_options
           .has<::google::cloud::internal::UniverseDomainRetryPolicyOption>()) {
    mds_options.set<::google::cloud::internal::UniverseDomainRetryPolicyOption>(
        std::make_shared<BoundedUniverseDomainRetryPolicy>());
  }
  if (!mds_options.has<
          ::google::cloud::internal::UniverseDomainBackoffPolicyOption>()) {
    mds_options
        .set<::google::cloud::internal::UniverseDomainBackoffPolicyOption>(
            std::shared_ptr<BackoffPolicy>(
                ExponentialBackoffPolicy(std::chrono::milliseconds(100),
                                         std::chrono::milliseconds(500), 2.0)
                    .clone()));
  }
  auto ud =
      ::google::cloud::rest_internal::MapCredentials(credentials, mds_options)
          ->universe_domain(mds_options);
  if (!ud) {
    return StatusRecord::ConvertFrom(ud.status());
  }
  return StatusRecord::Ok();
}

bool IsAllowedOAuth2Host(absl::string_view lower_host) {
  constexpr absl::string_view kDefaultOAuth2Host = "oauth2.googleapis.com";
  constexpr absl::string_view kPscOAuth2Prefix = "oauth2-";
  constexpr absl::string_view kPscSuffix = ".p.googleapis.com";
  constexpr absl::string_view kRepOAuth2Prefix = "oauth2.";
  constexpr absl::string_view kRepSuffix = ".rep.googleapis.com";

  if (lower_host == kDefaultOAuth2Host) {
    return true;
  }
  if (absl::StartsWith(lower_host, kPscOAuth2Prefix) &&
      absl::EndsWith(lower_host, kPscSuffix) &&
      lower_host.size() > kPscOAuth2Prefix.size() + kPscSuffix.size()) {
    absl::string_view endpoint_suffix = lower_host;
    endpoint_suffix.remove_prefix(kPscOAuth2Prefix.size());
    endpoint_suffix.remove_suffix(kPscSuffix.size());
    return !absl::StrContains(endpoint_suffix, '.');
  }
  if (absl::StartsWith(lower_host, kRepOAuth2Prefix) &&
      absl::EndsWith(lower_host, kRepSuffix) &&
      lower_host.size() > kRepOAuth2Prefix.size() + kRepSuffix.size()) {
    absl::string_view region_label = lower_host;
    region_label.remove_prefix(kRepOAuth2Prefix.size());
    region_label.remove_suffix(kRepSuffix.size());
    return !absl::StrContains(region_label, '.');
  }
  return false;
}

// Validates and normalizes an OAUTH2 entry from PrivateServiceConnectUris into
// https://<host>[:443]/token. Accepts optional https:// (no other scheme),
// optional :443, and an empty path, "/", or "/token".
std::optional<std::string> NormalizeOAuth2Endpoint(absl::string_view uri) {
  constexpr absl::string_view kHttpsPrefix = "https://";
  constexpr absl::string_view kTokenPath = "/token";
  constexpr absl::string_view kSchemeSep = "://";

  absl::string_view rest = uri;
  if (absl::StrContains(uri, kSchemeSep)) {
    if (!absl::StartsWithIgnoreCase(uri, kHttpsPrefix)) {
      return std::nullopt;
    }
    rest.remove_prefix(kHttpsPrefix.size());
  }

  absl::string_view authority = rest;
  std::size_t const slash = rest.find('/');
  if (slash != absl::string_view::npos) {
    absl::string_view const path = rest.substr(slash);
    if (path != "/" && path != kTokenPath) {
      return std::nullopt;
    }
    authority = rest.substr(0, slash);
  }

  absl::string_view host = authority;
  bool has_explicit_port = false;
  std::size_t const colon = authority.find(':');
  if (colon != absl::string_view::npos) {
    if (authority.substr(colon + 1) != "443") {
      return std::nullopt;
    }
    host = authority.substr(0, colon);
    has_explicit_port = true;
  }

  // Enforces strict RFC 1123 ASCII DNS labels (rejecting empty labels, IP
  // literals, '@', '\\', '%', '?', '#', whitespace, and control characters).
  if (!IsValidUniverseDomain(host)) {
    return std::nullopt;
  }
  std::string const lower_host = absl::AsciiStrToLower(host);
  if (!IsAllowedOAuth2Host(lower_host)) {
    return std::nullopt;
  }
  return absl::StrCat(kHttpsPrefix, lower_host, has_explicit_port ? ":443" : "",
                      kTokenPath);
}

}  // namespace

StatusRecordOr<ODBCBQClient::ClientConnections>
ODBCBQClient::CreateClientConnections(ConnProps const& conn_props) {
  EnsureOpenSslNoAtExit();

  // 1. Initialize Options and set Proxy/SSL settings FIRST
  google::cloud::Options options;

  std::string pem_file = conn_props.ssl_credentials.pem_root_certs;
#ifdef _WIN32
  bool use_system_trust_store =
      conn_props.ssl_credentials.use_system_trust_store;
  std::string pem_path;
  if (use_system_trust_store == true) {
    auto pem_path_or = ExportWindowsSystemCertsToPem();
    if (!pem_path_or) {
      return pem_path_or.GetStatusRecord();
    }
    pem_path = *pem_path_or;
    options.set<google::cloud::CARootsFilePathOption>(pem_path);
  } else {
    if (!pem_file.empty()) {
      options.set<google::cloud::CARootsFilePathOption>(pem_file);
    }
  }
#else
  // NON-WINDOWS (Linux, Mac): UseSystemTrustStore is ignored
  if (!pem_file.empty()) {
    options.set<google::cloud::CARootsFilePathOption>(pem_file);
  }
#endif

  // Set Proxy
  options.set<google::cloud::ProxyOption>(
      ProxyConfig()
          .set_hostname(conn_props.proxy_options.hostname)
          .set_port(conn_props.proxy_options.port)
          .set_username(conn_props.proxy_options.username)
          .set_password(conn_props.proxy_options.password)
          .set_scheme("http"));

  auto partner_token_or =
      ::google::cloud::odbc_bigquery_client_interface::ParsePartnerToken(
          conn_props.partner_token);
  if (!partner_token_or) {
    LOG(ERROR) << "CreateBQClient::ParsePartnerToken:: "
               << partner_token_or.GetStatusRecord().message;
    return partner_token_or.GetStatusRecord();
  }
  std::string partner_token = *partner_token_or;
  std::string user_agent =
      "Google-Bigquery-ODBC/" + std::string(DRIVER_VERSION) + partner_token;
  options.set<google::cloud::UserAgentProductsOption>({user_agent});

  auto effective_universe_domain = ResolveUniverseDomain(conn_props);
  if (!effective_universe_domain) {
    LOG(ERROR) << "CreateClientConnections::ResolveUniverseDomain:: "
               << effective_universe_domain.GetStatusRecord().message;
    return effective_universe_domain.GetStatusRecord();
  }
  options.set<google::cloud::internal::UniverseDomainOption>(
      *effective_universe_domain);

  // Parse Private Service Connect URIs before creating credentials so OAUTH2=
  // can override the service account token-exchange URL while preserving the
  // JWT audience from the key file's token_uri.
  std::string bigquery_endpoint;
  std::string readapi_endpoint;
  std::string oauth2_endpoint;
  // Only Service Account and SA-backed ADC credentials consume
  // ServiceAccountCredentialsTokenUriOption, and only on googleapis.com
  // (non-default universe domains use self-signed JWTs).
  bool const supports_oauth2_override =
      (conn_props.auth_mechanism == OauthMechanism::kServiceAccount ||
       conn_props.auth_mechanism == OauthMechanism::kApplicationDefault) &&
      *effective_universe_domain == kDefaultUniverseDomain;
  bool seen_oauth2 = false;

  if (!conn_props.psc.empty()) {
    std::stringstream ss(conn_props.psc);
    std::string token;
    while (std::getline(ss, token, ',')) {
      auto pos = token.find('=');
      if (pos != std::string::npos) {
        auto key = token.substr(0, pos);
        auto value = token.substr(pos + 1);
        if (key == "BIGQUERY") {
          bigquery_endpoint = std::move(value);
        } else if (key == "READ_API") {
          readapi_endpoint = std::move(value);
        } else if (absl::EqualsIgnoreCase(absl::StripAsciiWhitespace(key),
                                          "OAUTH2")) {
          if (!supports_oauth2_override) {
            if (!seen_oauth2) {
              LOG(WARNING) << "CreateClientConnections:: Ignoring OAUTH2 "
                              "endpoint in PrivateServiceConnectUris (only "
                              "applies to Service Account / ADC auth on "
                           << kDefaultUniverseDomain << ")";
              seen_oauth2 = true;
            }
            continue;
          }
          if (seen_oauth2) {
            LOG(ERROR) << "CreateClientConnections:: Duplicate OAUTH2 endpoint "
                          "in PrivateServiceConnectUris";
            return StatusRecord{
                SQLStates::k_HY024(),
                "Invalid PrivateServiceConnectUris OAUTH2 value: duplicate "
                "OAUTH2 entry"};
          }
          seen_oauth2 = true;
          oauth2_endpoint = std::string(absl::StripAsciiWhitespace(value));
        }
      }
    }
  }

  if (supports_oauth2_override && seen_oauth2) {
    std::optional<std::string> normalized_oauth2 =
        NormalizeOAuth2Endpoint(oauth2_endpoint);
    if (!normalized_oauth2) {
      LOG(ERROR) << "CreateClientConnections:: Invalid OAUTH2 endpoint in "
                    "PrivateServiceConnectUris";
      return StatusRecord{
          SQLStates::k_HY024(),
          "Invalid PrivateServiceConnectUris OAUTH2 value: must be "
          "[https://]oauth2-<endpoint>.p.googleapis.com[:443][/token], "
          "[https://]oauth2.<region>.rep.googleapis.com[:443][/token], or "
          "[https://]oauth2.googleapis.com[:443][/token]"};
    }
    options.set<::google::cloud::oauth2_internal::
                    ServiceAccountCredentialsTokenUriOption>(
        std::move(*normalized_oauth2));
  }

  StatusRecordOr<std::shared_ptr<Credentials>> credentials =
      CreateConnectionCredentials(conn_props, options);
  if (!credentials.Ok()) {
    return credentials.GetStatusRecord();
  }

  if (conn_props.auth_mechanism == OauthMechanism::kApplicationDefault &&
      *effective_universe_domain != kDefaultUniverseDomain) {
    StatusRecord adc_status =
        ValidateAdcUniverseDomain(*(*credentials), options);
    if (!adc_status.ok()) {
      LOG(ERROR) << "CreateClientConnections::ValidateAdcUniverseDomain:: "
                 << adc_status.message;
      return adc_status;
    }
  }

  // Create separate validation credentials for GetOAuth2Token() so service
  // account keys are verified via OAuth without mutating process environment
  // variables, while leaving API-call credentials unchanged.
  StatusRecordOr<std::shared_ptr<Credentials>> validation_credentials =
      CreateConnectionCredentials(conn_props,
                                  MakeTokenValidationOptions(options));
  if (!validation_credentials.Ok()) {
    return validation_credentials.GetStatusRecord();
  }

  options.set<google::cloud::UnifiedCredentialsOption>(*credentials);

  if (!conn_props.quota_project_id.empty()) {
    options.set<google::cloud::UserProjectOption>(conn_props.quota_project_id);
  }

  // REST client options (BIGQUERY PSC)
  Options rest_options = options;
  if (!bigquery_endpoint.empty()) {
    rest_options.set<google::cloud::EndpointOption>(bigquery_endpoint);
  }

  auto job_connection = MakeBigQueryJobConnection(rest_options);

  // Catalog clients (Dataset, Project, Table) in google-cloud-cpp minimal rest
  // stub have a known bug where headers are duplicated if UserProjectOption is
  // present.
  Options catalog_options = rest_options;
  catalog_options.unset<google::cloud::UserProjectOption>();

  auto dataset_connection = MakeDatasetConnection(catalog_options);
  auto project_connection = MakeProjectConnection(catalog_options);
  auto table_connection = MakeTableConnection(catalog_options);
  std::shared_ptr<::google::cloud::oauth2::AccessTokenGenerator> generator =
      ::google::cloud::oauth2::MakeAccessTokenGenerator(
          *(*validation_credentials));

  Options read_options = options;

  // Note: We will not override GrpcCompletionQueueOption with an unserviced
  // local CompletionQueue, as asynchronous credential resolution (e.g. service
  // account impersonation) will hang waiting on completion events.

  grpc::ChannelArguments channel_arguments;
  channel_arguments.SetUserAgentPrefix(user_agent);
  channel_arguments.SetInt(
      GRPC_ARG_KEEPALIVE_TIME_MS,
      static_cast<int>(
          std::chrono::milliseconds(std::chrono::seconds(30)).count()));
  channel_arguments.SetInt(
      GRPC_ARG_KEEPALIVE_TIMEOUT_MS,
      static_cast<int>(
          std::chrono::milliseconds(std::chrono::seconds(10)).count()));
  channel_arguments.SetInt(GRPC_ARG_KEEPALIVE_PERMIT_WITHOUT_CALLS, 1);
  channel_arguments.SetInt(GRPC_ARG_HTTP2_MAX_PINGS_WITHOUT_DATA, 0);

  if (!readapi_endpoint.empty()) {
    // Set Endpoint and Authority
    read_options.set<google::cloud::EndpointOption>(readapi_endpoint);
    read_options.set<google::cloud::AuthorityOption>(readapi_endpoint);

    channel_arguments.SetSslTargetNameOverride(readapi_endpoint);
  }

  read_options.set<google::cloud::GrpcChannelArgumentsNativeOption>(
      std::move(channel_arguments));
  grpc::SslCredentialsOptions ssl_opts;

#ifdef _WIN32
  if (use_system_trust_store) {
    auto pem_path_or = ExportWindowsSystemCertsToPem();
    if (!pem_path_or) {
      return pem_path_or.GetStatusRecord();
    }
    std::string pem_path = *pem_path_or;
    ssl_opts.pem_root_certs = pem_path;
    auto ssl_creds = grpc::SslCredentials(ssl_opts);
    read_options.set<google::cloud::GrpcCredentialOption>(ssl_creds);
  } else if (!pem_file.empty()) {
    ssl_opts.pem_root_certs = pem_file;
    auto ssl_creds = grpc::SslCredentials(ssl_opts);
    read_options.set<google::cloud::GrpcCredentialOption>(ssl_creds);
  }
#else
  if (!pem_file.empty()) {
    ssl_opts.pem_root_certs = pem_file;
    auto ssl_creds = grpc::SslCredentials(ssl_opts);
    read_options.set<google::cloud::GrpcCredentialOption>(ssl_creds);
  }
#endif
  auto bigquery_read_connection = MakeBigQueryReadConnection(read_options);

  // Create the resource manager project client from base options so a
  // BIGQUERY= PSC endpoint override is not applied to Resource Manager.
  auto project_rm_connection =
      ::google::cloud::resourcemanager_v3::MakeProjectsConnection(options);

  // Create the service usage client from base options so a BIGQUERY= PSC
  // endpoint override is not applied to Service Usage.
  auto service_usage_connection = MakeServiceUsageConnection(options);

  return ClientConnections{std::move(dataset_connection),
                           std::move(job_connection),
                           std::move(project_connection),
                           std::move(project_rm_connection),
                           std::move(service_usage_connection),
                           std::move(table_connection),
                           std::move(generator),
                           std::move(bigquery_read_connection)};
}

StatusRecordOr<std::shared_ptr<ODBCBQClient>> ODBCBQClient::CreateBQClient(
    ConnProps const& conn_props) {
  auto connections = CreateClientConnections(conn_props);
  if (!connections) {
    return connections.GetStatusRecord();
  }
  bool const redact_auth_errors =
      (conn_props.auth_mechanism == OauthMechanism::kExternalUser);
  return std::shared_ptr<ODBCBQClient>(new ODBCBQClient(
      DatasetClient(std::move(connections->dataset_connection)),
      JobClient(std::move(connections->job_connection)),
      ProjectClient(std::move(connections->project_connection)),
      ::google::cloud::resourcemanager_v3::ProjectsClient(
          std::move(connections->project_rm_connection)),
      ServiceUsageClient(std::move(connections->service_usage_connection)),
      TableClient(std::move(connections->table_connection)),
      std::move(connections->access_token_generator),
      BigQueryReadClient(std::move(connections->bigquery_read_connection)),
      redact_auth_errors));
}

StatusRecordOr<AccessToken> ODBCBQClient::GetOAuth2Token() {
  return ::google::cloud::odbc_bigquery_client_interface::GetOAuth2Token(
      access_token_generator_, redact_auth_errors_);
}

StatusRecordOr<Project> ODBCBQClient::GetProject(std::string const& project_id,
                                                 Options const& options,
                                                 bool use_resource_mgr) {
  if (use_resource_mgr) {
    return ::google::cloud::odbc_bigquery_client_interface::GetProjectRM(
        project_rm_client_, service_usage_client_, project_id, options);
  }
  return ::google::cloud::odbc_bigquery_client_interface::GetProject(
      project_client_, project_id, options);
}

StatusRecordOr<std::vector<Project>> ODBCBQClient::ListAllProjects(
    Options const& options) {
  // RM List API using the provided parent.
  if (!GetListProjectsParent().empty()) {
    return ListAllProjectsRM(GetListProjectsParent(), options);
  }
  // BQ Projects API.
  return ListAllProjectsInternal(options, /*parent*/ "", /*query*/ "", false);
}

StatusRecordOr<std::vector<Project>> ODBCBQClient::ListAllProjectsRM(
    std::string const& parent, Options const& options) {
  return ListAllProjectsInternal(options, parent, /*query*/ "", true);
}

StatusRecordOr<std::vector<Project>> ODBCBQClient::SearchAllProjectsRM(
    std::string const& query, Options const& options) {
  auto all_projects_status =
      ListAllProjectsInternal(options, /*parent*/ "", query, true);
  if (!all_projects_status) {
    LOG(ERROR) << "SearchAllProjectsRM::ListAllProjectsInternal:: "
               << all_projects_status.GetStatusRecord().message;
    return all_projects_status.GetStatusRecord();
  }
  std::vector<Project> all_projects = *all_projects_status;
  // Search API returns results in unspecified order.
  std::sort(all_projects.begin(), all_projects.end(),
            [](Project const& p1, Project const& p2) {
              return p1.numeric_id < p2.numeric_id;
            });
  return all_projects;
}

StatusRecordOr<std::vector<Project>> ODBCBQClient::ListAllProjectsInternal(
    Options const& options, std::string const& parent, std::string const& query,
    bool use_resource_manager) {
  // Calls BQ API
  if (!use_resource_manager) {
    return ::google::cloud::odbc_bigquery_client_interface::ListAllProjects(
        project_client_, options);
  }
  // Calls RM projects.List
  if (!parent.empty()) {
    return ::google::cloud::odbc_bigquery_client_interface::ListAllProjectsRM(
        project_rm_client_, service_usage_client_, parent, options);
  }
  // Calls RM projects.Search
  return ::google::cloud::odbc_bigquery_client_interface::SearchProjectsRM(
      project_rm_client_, service_usage_client_, query, options);
}

StatusRecordOr<std::vector<Project>> ODBCBQClient::FilterProjects(
    std::vector<std::string> const& project_ids, Options const& options) {
  // Filters projects via RM List API using the provided parent.
  if (!GetListProjectsParent().empty()) {
    return FilterProjectsRMList(GetListProjectsParent(), project_ids, options);
  }
  // Calls BQ API
  return ::google::cloud::odbc_bigquery_client_interface::FilterProjects(
      project_client_, project_ids, options);
}

StatusRecordOr<Dataset> ODBCBQClient::GetDataset(std::string const& project_id,
                                                 std::string const& dataset_id,
                                                 Options const& options) {
  return google::cloud::odbc_bigquery_client_interface::GetDataset(
      dataset_client_, project_id, dataset_id, options);
}

StatusRecordOr<std::vector<ListFormatDataset>> ODBCBQClient::ListAllDatasets(
    std::string const& project_id, Options const& options) {
  return google::cloud::odbc_bigquery_client_interface::ListAllDatasets(
      dataset_client_, project_id, options);
}

StatusRecordOr<std::vector<ListFormatDataset>> ODBCBQClient::FilterDatasets(
    std::string const& project_id, DatasetFilter const& dataset_filter,
    ::google::cloud::Options const& options) {
  return google::cloud::odbc_bigquery_client_interface::FilterDatasets(
      dataset_client_, project_id, dataset_filter, options);
}

StatusRecordOr<Table> ODBCBQClient::GetTable(
    std::string const& project_id, std::string const& dataset_id,
    std::string const& table_id, TableFilter const& table_filter,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::GetTable(
      table_client_, project_id, dataset_id, table_id, table_filter, options);
}

StatusRecordOr<std::vector<ListFormatTable>> ODBCBQClient::ListAllTables(
    std::string const& project_id, std::string const& dataset_id,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::ListAllTables(
      table_client_, project_id, dataset_id, options);
}

StatusRecordOr<Job> ODBCBQClient::GetJob(
    std::string const& project_id, std::string const& job_id,
    std::string const& location, ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::GetJob(
      job_client_, project_id, job_id, location, options);
}

StatusRecordOr<std::vector<ListFormatJob>> ODBCBQClient::ListAllJobs(
    std::string const& project_id, std::string const& parent_job_id,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::ListAllJobs(
      job_client_, project_id, parent_job_id, options);
}

StatusRecordOr<std::vector<ListFormatJob>> ODBCBQClient::ListAllJobs(
    std::string const& project_id, ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::ListAllJobs(
      job_client_, project_id, options);
}

StatusRecordOr<std::vector<ListFormatJob>> ODBCBQClient::FilterJobs(
    std::string const& project_id, JobFilter const& job_filter,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::FilterJobs(
      job_client_, project_id, job_filter, options);
}

StatusRecordOr<Job> ODBCBQClient::InsertJob(
    std::string const& project_id, Job const& job,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::InsertJob(
      job_client_, project_id, job, options);
}

StatusRecordOr<Job> ODBCBQClient::CancelJob(
    std::string const& project_id, std::string const& job_id,
    std::string const& location, ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::CancelJob(
      job_client_, project_id, job_id, location, options);
}

StatusRecordOr<PostQueryResults> ODBCBQClient::Query(
    std::string const& project_id, QueryRequest const& query_request,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::Query(
      job_client_, project_id, query_request, options);
}

StatusRecordOr<PostQueryResults> ODBCBQClient::PostQuery(
    PostQueryRequest const& post_query_request,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::PostQuery(
      job_client_, post_query_request, options);
}

StatusRecordOr<::google::cloud::bigquery_v2_minimal_internal::GetQueryResults>
ODBCBQClient::GetAllQueryResults(std::string const& project_id,
                                 std::string const& job_id,
                                 std::string const& location,
                                 std::chrono::milliseconds timeout_ms,
                                 ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::GetAllQueryResults(
      job_client_, project_id, job_id, location, timeout_ms, options);
}

StatusOr<GetQueryResults> ODBCBQClient::GetQueryResults(
    GetQueryResultsRequest const& request,
    ::google::cloud::Options const& options) {
  return job_client_.QueryResults(request, options);
}

StatusRecordOr<GetQueryResults> ODBCBQClient::FilterQueryResults(
    std::string const& project_id, std::string const& job_id,
    std::string const& location,
    QueryResultsFilterParams const& query_results_filter,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::FilterQueryResults(
      job_client_, project_id, job_id, location, query_results_filter, options);
}

StatusRecordOr<::google::cloud::bigquery::storage::v1::ReadSession>
ODBCBQClient::CreateReadSession(
    ::google::cloud::bigquery::storage::v1::CreateReadSessionRequest const&
        read_session_request,
    ::google::cloud::Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::CreateReadSession(
      bigquery_read_client_, read_session_request, options);
}

StreamRange<google::cloud::bigquery::storage::v1::ReadRowsResponse>
ODBCBQClient::GetReadRowsStream(
    ::google::cloud::bigquery::storage::v1::ReadRowsRequest const&
        read_rows_request,
    ::google::cloud::Options const& options) {
  return bigquery_read_client_.ReadRows(read_rows_request, options);
}

// Filter projects for the user, based on project_ids, using RM List API.
StatusRecordOr<std::vector<Project>> ODBCBQClient::FilterProjectsRMList(
    std::string const& parent, std::vector<std::string> const& project_ids,
    Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::FilterProjectsRMList(
      project_rm_client_, service_usage_client_, parent, project_ids, options);
}
// Filter projects for the user, based on project_ids, using RM Search API.
StatusRecordOr<std::vector<Project>> ODBCBQClient::FilterProjectsRMSearch(
    std::string const& query, std::vector<std::string> const& project_ids,
    Options const& options) {
  return ::google::cloud::odbc_bigquery_client_interface::
      FilterProjectsRMSearch(project_rm_client_, service_usage_client_, query,
                             project_ids, options);
}

}  // namespace google::cloud::odbc_bigquery_client_interface
