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
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/credentials.h"
#include "google/cloud/internal/credentials_impl.h"
#include "google/cloud/internal/getenv.h"
#include "google/cloud/internal/oauth2_google_application_default_credentials_file.h"
#include "google/cloud/internal/oauth2_service_account_credentials.h"
#include "google/cloud/oauth2/access_token_generator.h"
#include "google/cloud/options.h"
#include "google/cloud/status_or.h"
#include "google/cloud/universe_domain_options.h"
#include "absl/log/log.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include <nlohmann/json.hpp>
#include <cstddef>
#include <fstream>
#include <iterator>
namespace google::cloud::odbc_bigquery_client_interface {

namespace {

constexpr char const* kDefaultUniverseDomain = "googleapis.com";
constexpr char const* kUniverseDomainEnvVar = "GOOGLE_CLOUD_UNIVERSE_DOMAIN";

bool HasCustomUniverseDomain(std::string const& json_contents) {
  auto parsed = nlohmann::json::parse(json_contents, nullptr, false);
  nlohmann::json const* current = &parsed;
  constexpr int kMaxImpersonationDepth = 8;
  for (int depth = 0; depth < kMaxImpersonationDepth; ++depth) {
    if (!current->is_object()) {
      return false;
    }
    auto it = current->find("universe_domain");
    if (it != current->end() && it->is_string()) {
      auto const& universe_domain = it->get_ref<std::string const&>();
      if (!universe_domain.empty() &&
          universe_domain != kDefaultUniverseDomain) {
        return true;
      }
    }
    auto type_it = current->find("type");
    if (type_it == current->end() || !type_it->is_string() ||
        type_it->get_ref<std::string const&>() !=
            "impersonated_service_account") {
      return false;
    }
    auto source_it = current->find("source_credentials");
    if (source_it == current->end() || !source_it->is_object()) {
      return false;
    }
    current = &(*source_it);
  }
  return false;
}

bool FileHasCustomUniverseDomain(std::string const& path) {
  std::ifstream creds_stream(path);
  if (!creds_stream) {
    return false;
  }
  std::string contents((std::istreambuf_iterator<char>(creds_stream)),
                       std::istreambuf_iterator<char>());
  return !contents.empty() && HasCustomUniverseDomain(contents);
}

}  // namespace

using ::google::cloud::internal::GetEnv;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;

StatusRecordOr<std::shared_ptr<Credentials>> CreateServiceCredentials(
    std::string const& credentials_file_path, Options const& options) {
  if (credentials_file_path.empty()) {
    LOG(ERROR)
        << "CreateServiceCredentials:: The path to the file can't be empty";
    return StatusRecord{SQLStates::k_HY000(),
                        "The path to the file can't be empty"};
  }
  std::ifstream creds_stream(credentials_file_path);
  if (!creds_stream) {
    LOG(ERROR) << "CreateServiceCredentials:: Could not open Service Account "
                  "key file: "
               << credentials_file_path;
    return StatusRecord{
        SQLStates::k_HY000(),
        "Could not open Service Account key file: " + credentials_file_path};
  }

  std::string contents((std::istreambuf_iterator<char>(creds_stream)),
                       std::istreambuf_iterator<char>());

  if (contents.empty()) {
    LOG(ERROR) << "CreateServiceCredentials:: Service Account key file is "
                  "empty or could not be read: "
               << credentials_file_path;
    return StatusRecord{
        SQLStates::k_HY000(),
        "Service Account key file is empty or could not be read: " +
            credentials_file_path};
  }

  Options effective_options = options;
  if (effective_options.has<
          ::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>() &&
      HasCustomUniverseDomain(contents)) {
    effective_options
        .unset<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>();
  }

  return ::google::cloud::MakeServiceAccountCredentials(contents,
                                                        effective_options);
}

StatusRecordOr<std::shared_ptr<Credentials>> CreateUserCredentials(
    std::string const& credentials_file_path, Options const& options) {
  if (credentials_file_path.empty()) {
    LOG(ERROR) << "CreateUserCredentials:: The path to the file can't be empty";
    return StatusRecord{SQLStates::k_HY000(),
                        "The path to the file can't be empty"};
  }

  std::ifstream creds_stream(credentials_file_path);
  if (!creds_stream) {
    LOG(ERROR) << "CreateUserCredentials:: Could not open User Account "
                  "key file: "
               << credentials_file_path;
    return StatusRecord{
        SQLStates::k_HY000(),
        "Could not open User Account key file: " + credentials_file_path};
  }

  std::string contents((std::istreambuf_iterator<char>(creds_stream)),
                       std::istreambuf_iterator<char>());

  if (contents.empty()) {
    LOG(ERROR) << "CreateUserCredentials:: User Account key file is "
                  "empty or could not be read: "
               << credentials_file_path;
    return StatusRecord{
        SQLStates::k_HY000(),
        "User Account key file is empty or could not be read: " +
            credentials_file_path};
  }

  return ::google::cloud::internal::MakeUserAccountCredentials(contents,
                                                               options);
}

StatusRecordOr<std::shared_ptr<Credentials>>
CreateApplicationDefaultCredentials(Options const& options) {
  // C++ client library in google-cloud-cpp first checks
  // GOOGLE_APPLICATION_CREDENTIALS env var and use it if it's present. Then it
  // looks for a 'default' location of the file with credentials.
  Options effective_options = options;
  if (effective_options.has<
          ::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>()) {
    std::string adc_path =
        ::google::cloud::oauth2_internal::GoogleAdcFilePathFromEnvVarOrEmpty();
    if (adc_path.empty()) {
      adc_path = ::google::cloud::oauth2_internal::
          GoogleAdcFilePathFromWellKnownPathOrEmpty();
    }
    if (!adc_path.empty() && FileHasCustomUniverseDomain(adc_path)) {
      effective_options.unset<
          ::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>();
    }
  }
  return ::google::cloud::MakeGoogleDefaultCredentials(effective_options);
}

StatusRecordOr<std::shared_ptr<Credentials>> CreateExternalAuthCredentialsJSON(
    std::string const& credentials_file_path, Options const& options) {
  if (credentials_file_path.empty()) {
    LOG(ERROR) << "CreateExternalAuthCredentialsJSON:: The path to the "
                  "external auth JSON file can't be empty";
    return StatusRecord{
        SQLStates::k_HY000(),
        "The path to the external auth JSON file can't be empty"};
  }
  // Client libraries MakeGoogleDefaultCredentials() processes the
  // GOOGLE_APPLICATION_CREDENTIALS env var to get to the file with
  // credentials. It parses the file and works for different authentication
  // types including external authentication. For more details see the
  // link below:
  // https://github.com/googleapis/google-cloud-cpp/blob/d3104eff1632bc3793a29572315ec7e80b143746/google/cloud/internal/unified_rest_credentials.cc#L97

  std::ifstream creds_stream(credentials_file_path);
  if (!creds_stream) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "Could not open External Account key file: " + credentials_file_path};
  }

  std::string contents((std::istreambuf_iterator<char>(creds_stream)),
                       std::istreambuf_iterator<char>());

  if (contents.empty()) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "External Account key file is empty or could not be read: " +
            credentials_file_path};
  }

  return ::google::cloud::MakeExternalAccountCredentials(contents, options);
}

bool IsValidUniverseDomain(absl::string_view universe_domain) {
  if (universe_domain.empty() || universe_domain.size() > 253) {
    return false;
  }
  std::size_t label_count = 0;
  absl::string_view last_label;
  std::size_t start = 0;
  while (start <= universe_domain.size()) {
    std::size_t const dot = universe_domain.find('.', start);
    absl::string_view const label =
        (dot == absl::string_view::npos)
            ? universe_domain.substr(start)
            : universe_domain.substr(start, dot - start);
    if (label.empty() || label.size() > 63) {
      return false;
    }
    if (!absl::ascii_isalnum(static_cast<unsigned char>(label.front())) ||
        !absl::ascii_isalnum(static_cast<unsigned char>(label.back()))) {
      return false;
    }
    for (char const c : label) {
      auto const uc = static_cast<unsigned char>(c);
      if (!absl::ascii_isalnum(uc) && c != '-') {
        return false;
      }
    }
    last_label = label;
    ++label_count;
    if (dot == absl::string_view::npos) {
      break;
    }
    start = dot + 1;
  }
  return label_count >= 2 &&
         absl::ascii_isalpha(static_cast<unsigned char>(last_label.front()));
}

std::string DefaultByoidTokenUrl(absl::string_view universe_domain) {
  if (universe_domain.empty()) {
    return kDefaultTokenUrl;
  }
  if (!IsValidUniverseDomain(universe_domain)) {
    return "";
  }
  return absl::StrCat("https://sts.", absl::AsciiStrToLower(universe_domain),
                      "/v1/token");
}

StatusRecordOr<nlohmann::json> ParseByoidCredentialSourceJson(
    std::string const& byoid_creds_source) {
  auto parsed = nlohmann::json::parse(byoid_creds_source, /*cb=*/nullptr,
                                      /*allow_exceptions=*/false);
  if (parsed.is_discarded()) {
    return StatusRecord{SQLStates::k_HY000(),
                        "BYOID_CREDENTIALSOURCE is not a valid JSON string"};
  }
  if (!parsed.is_object() || parsed.empty()) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "BYOID_CREDENTIALSOURCE must be a non-empty JSON object"};
  }
  return parsed;
}

StatusRecordOr<nlohmann::json> CreateJsonCredsObject(
    std::string const& byoid_aud_url, std::string const& byoid_creds_source,
    std::string const& byoid_pool_user_project,
    std::string const& byoid_sub_token_type, std::string const& byoid_token_url,
    std::string const& universe_domain) {
  auto parsed_creds_source = ParseByoidCredentialSourceJson(byoid_creds_source);
  if (!parsed_creds_source) {
    return parsed_creds_source.GetStatusRecord();
  }
  if (!universe_domain.empty() && !IsValidUniverseDomain(universe_domain)) {
    return StatusRecord{SQLStates::k_HY024(),
                        "Invalid UniverseDomain: must be a valid DNS hostname"};
  }
  std::string const effective_universe_domain =
      universe_domain.empty() ? std::string(kDefaultUniverseDomain)
                              : absl::AsciiStrToLower(universe_domain);
  std::string const effective_token_url =
      byoid_token_url.empty() ? DefaultByoidTokenUrl(effective_universe_domain)
                              : byoid_token_url;
  nlohmann::json json;
  json["type"] = "external_account";
  json["audience"] = byoid_aud_url;
  json["credential_source"] = std::move(*parsed_creds_source);
  json["subject_token_type"] = byoid_sub_token_type;
  json["token_url"] = effective_token_url;
  json["universe_domain"] = effective_universe_domain;
  if (!byoid_pool_user_project.empty()) {
    json["workforce_pool_user_project"] = byoid_pool_user_project;
  }
  return json;
}

StatusRecordOr<std::shared_ptr<Credentials>>
CreateExternalAccountAuthenticationBYOID(ConnProps const& conn_props,
                                         Options const& options) {
  if (!IsBYOIDPropsSet(conn_props)) {
    LOG(ERROR)
        << "CreateExternalAccountAuthenticationBYOID:: Unable to create "
           "external auth credentials: Required BYOID Properties are not set ";
    return StatusRecord{SQLStates::k_HY000(),
                        "Unable to create external auth credentials: Required "
                        "BYOID Properties are not set "};
  }
  std::string universe_domain =
      options.get<::google::cloud::internal::UniverseDomainOption>();
  if (universe_domain.empty()) {
    universe_domain = conn_props.gcd.universe_domain;
  }
  StatusRecordOr<nlohmann::json> json_creds = CreateJsonCredsObject(
      conn_props.byoid_aud_url, conn_props.byoid_creds_src,
      conn_props.byoid_pool_user_project, conn_props.byoid_subj_token_type,
      conn_props.byoid_token_url, universe_domain);
  if (!json_creds) {
    LOG(ERROR)
        << "CreateExternalAccountAuthenticationBYOID::CreateJsonCredsObject:: "
        << json_creds.GetStatusRecord().message;
    return json_creds.GetStatusRecord();
  }
  return ::google::cloud::MakeExternalAccountCredentials((*json_creds).dump(),
                                                         options);
}

StatusRecordOr<std::shared_ptr<Credentials>> CreateCredentials(
    ConnProps const& conn_props, Options const& options) {
  switch (conn_props.auth_mechanism) {
    case OauthMechanism::kServiceAccount:
      return CreateServiceCredentials(conn_props.credentials_file_path,
                                      options);
    case OauthMechanism::kUserAccount:
      return CreateUserCredentials(conn_props.credentials_file_path, options);
    case OauthMechanism::kApplicationDefault:
      return CreateApplicationDefaultCredentials(options);
    case OauthMechanism::kExternalUser: {
      if (conn_props.credentials_file_path.empty() &&
          !IsBYOIDPropsSet(conn_props)) {
        LOG(ERROR) << "CreateCredentials:: The path to the external auth JSON "
                      "file can't be empty";
        return StatusRecord{
            SQLStates::k_HY000(),
            "The path to the external auth JSON file can't be empty"};
      }
      if (!conn_props.credentials_file_path.empty()) {
        // Call creation of external auth via JSON file
        return CreateExternalAuthCredentialsJSON(
            conn_props.credentials_file_path, options);
      }
      // Call creation of external auth via BYOID properties.
      return CreateExternalAccountAuthenticationBYOID(conn_props, options);
    }
  }
  LOG(ERROR) << "CreateCredentials:: OauthMechanism enum is invalid";
  return StatusRecord{SQLStates::k_HY000(), "OauthMechanism enum is invalid"};
}

Options MakeTokenValidationOptions(Options options) {
  std::string universe_domain =
      options.get<::google::cloud::internal::UniverseDomainOption>();
  if (universe_domain.empty()) {
    auto env_universe_domain = GetEnv(kUniverseDomainEnvVar);
    if (env_universe_domain.has_value()) {
      universe_domain = *env_universe_domain;
    }
  }
  if (universe_domain.empty() || universe_domain == kDefaultUniverseDomain) {
    options.set<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>(
        {});
  } else {
    options
        .unset<::google::cloud::oauth2_internal::DisableSelfSignedJWTOption>();
  }
  return options;
}

StatusRecordOr<AccessToken> GetOAuth2Token(
    std::shared_ptr<::google::cloud::oauth2::AccessTokenGenerator> const&
        generator,
    bool redact_error_details) {
  StatusOr<AccessToken> access_token = generator->GetToken();
  if (!access_token && redact_error_details) {
    // Redact connect-time upstream auth error details for External Account /
    // BYOID so subject-token prefixes, local file snippets, and internal HTTP
    // error bodies are not surfaced via ODBC diagnostic records
    // (SQLGetDiagRec) or driver logs during connection establishment.
    // Note: mid-session token refreshes performed internally by
    // google-cloud-cpp clients via UnifiedCredentialsOption are outside this
    // path and tracked separately.
    StatusRecord record = StatusRecord::ConvertFrom(access_token.status());
    record.message = "[BigQuery] Failed to obtain OAuth2 access token (" +
                     StatusCodeToString(access_token.status().code()) + ")";
    return record;
  }
  return StatusRecordOr<AccessToken>::ConvertFromStatusOr(access_token);
}

}  // namespace google::cloud::odbc_bigquery_client_interface
