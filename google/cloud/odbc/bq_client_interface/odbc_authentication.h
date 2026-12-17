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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_CLIENT_INTERFACE_ODBC_AUTHENTICATION_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_CLIENT_INTERFACE_ODBC_AUTHENTICATION_H

#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/credentials.h"
#include "google/cloud/oauth2/access_token_generator.h"
#include "google/cloud/options.h"
#include "google/cloud/status_or.h"
#include "absl/strings/string_view.h"
#include <nlohmann/json.hpp>

namespace google::cloud::odbc_bigquery_client_interface {

// BYOID: Subject token types
std::string const kSubTokenTypeJWT = "urn:ietf:params:oauth:token-type:jwt";
std::string const kSubTokenTypeIdToken =
    "urn:ietf:params:oauth:token-type:id_token";
std::string const kSubTokenTypeSaml2 = "urn:ietf:params:oauth:token-type:saml2";
std::string const kSubTokenTypeAws4 =
    "urn:ietf:params:aws:token-type:aws4_request";

// Default BYOID properties.
std::string const kSubTokenTypeDefault = kSubTokenTypeIdToken;
std::string const kDefaultTokenUrl = "https://sts.googleapis.com/v1/token";

// NOTE: This should always specify the integral values with the type names
//  because the driver layer is tightly coupled to the integer values.
enum class OauthMechanism {
  kServiceAccount = 0,
  kUserAccount = 1,
  kApplicationDefault = 3,
  kExternalUser = 4,
};

struct SslCredentials {
  std::string pem_root_certs;
#ifdef _WIN32
  bool use_system_trust_store = false;
#endif
};

struct ProxyOptions {
  std::string hostname;
  std::string port;
  std::string username;
  std::string password;
};

struct GCD {
  bool enable_gcd = false;
  std::string universe_domain;
};

struct ConnProps {
  OauthMechanism auth_mechanism;
  std::string credentials_file_path;
  /////////////////////////////////////////////////////////////////
  // Optional BYOID Properties needed for external authentication.
  /////////////////////////////////////////////////////////////////
  // The audience which the token is intended for
  std::string byoid_aud_url;
  // A json object describing the file location of the subject token, or the URI
  // to request it.
  std::string byoid_creds_src;
  // The project number associated with the workforce pool. Populated only for
  // workforce authentication.
  std::string byoid_pool_user_project;
  // The subject token type (JWT/SAML/Id token..). Defaults to
  // urn:ietf:params:oauth:tokentype:id_token.
  std::string byoid_subj_token_type;
  // The URI used to generate authentication tokens. Defaults to
  // https://sts.<universe_domain>/v1/token
  // (https://sts.googleapis.com/v1/token when UniverseDomain is unset).
  std::string byoid_token_url;
  std::string quota_project_id;
  SslCredentials ssl_credentials;
  ProxyOptions proxy_options;
  std::string kms_key_name;
  std::string psc;
  GCD gcd;
  std::string impersonated_email;
  std::string partner_token;
};

// Returns true if all required BYOID properties are set.
inline bool IsBYOIDPropsSet(ConnProps const& conn_props) {
  return (!conn_props.byoid_aud_url.empty() &&
          !conn_props.byoid_creds_src.empty());
}

/// Creates an object of UnifiedCredentials depending on the input arguments.
odbc_internal::StatusRecordOr<std::shared_ptr<Credentials>> CreateCredentials(
    ConnProps const& conn_props,
    ::google::cloud::Options const& options = ::google::cloud::Options{});

/// Returns options for credential validation token generation.
///
/// For the default universe domain, disables self-signed JWTs per-credential so
/// service account keys are verified against Google Cloud without mutating
/// process-global environment variables. Custom universe domains only support
/// self-signed JWTs, so the option is left unset when a custom universe domain
/// is configured.
::google::cloud::Options MakeTokenValidationOptions(
    ::google::cloud::Options options);

/// Creates an OAuth2 access token using @p generator during connect-time
/// credential verification without mutating process environment variables.
/// Callers expecting server-side validation of service account keys should
/// construct @p generator from credentials created with
/// MakeTokenValidationOptions(). When redact_error_details is true (External
/// Account / BYOID authentication), upstream error details from this token
/// exchange are redacted to prevent leaking subject-token prefixes, local file
/// snippets, or raw HTTP error bodies via connect-time diagnostics or logs.
/// (Mid-session token refreshes performed internally by google-cloud-cpp
/// clients via UnifiedCredentialsOption are not covered here.)
odbc_internal::StatusRecordOr<AccessToken> GetOAuth2Token(
    std::shared_ptr<::google::cloud::oauth2::AccessTokenGenerator> const&
        generator,
    bool redact_error_details = false);

///////////////////////////////////////////////
// Helper functions for external authentication
///////////////////////////////////////////////
// Returns true if universe_domain is a valid multi-label DNS hostname (RFC
// 1123 labels, alphabetic TLD, no scheme, port, path, query, fragment, or
// whitespace).
bool IsValidUniverseDomain(absl::string_view universe_domain);

std::string DefaultByoidTokenUrl(absl::string_view universe_domain);

odbc_internal::StatusRecordOr<nlohmann::json> ParseByoidCredentialSourceJson(
    std::string const& byoid_creds_source);

odbc_internal::StatusRecordOr<nlohmann::json> CreateJsonCredsObject(
    std::string const& byoid_aud_url, std::string const& byoid_creds_source,
    std::string const& byoid_pool_user_project,
    std::string const& byoid_sub_token_type, std::string const& byoid_token_url,
    std::string const& universe_domain = "");

}  // namespace google::cloud::odbc_bigquery_client_interface

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_CLIENT_INTERFACE_ODBC_AUTHENTICATION_H
