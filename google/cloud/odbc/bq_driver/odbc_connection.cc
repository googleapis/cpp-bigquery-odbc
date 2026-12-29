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

#include "google/cloud/odbc/bq_driver/odbc_connection.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_desc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_env_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_commons.h"
#include "google/cloud/odbc/bq_driver/odbc_utils.h"
#include "google/cloud/odbc/internal/diagnostic_records.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/internal/getenv.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#ifdef _WIN32
#include "google/cloud/odbc/bq_driver/internal/driver_form.h"
#endif  // WIN32

// NOLINTBEGIN(misc-unused-parameters, readability-non-const-parameter)
namespace google::cloud::odbc_bq_driver {

using google::cloud::odbc_bigquery_client_interface::OauthMechanism;
using google::cloud::odbc_bq_driver_internal::Authentication;
using google::cloud::odbc_bq_driver_internal::BoundedCharLength;
using google::cloud::odbc_bq_driver_internal::BuildDriverPromptPolicyOverrides;
using google::cloud::odbc_bq_driver_internal::ByoidHostPolicy;
using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::ConnStrTraceOptionsAllowed;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::Dsn;
using google::cloud::odbc_bq_driver_internal::EnvironmentHandle;
using google::cloud::odbc_bq_driver_internal::GetByoidHostPolicy;
using google::cloud::odbc_bq_driver_internal::GetDefaultPemFile;
using google::cloud::odbc_bq_driver_internal::GetDsnSection;
using google::cloud::odbc_bq_driver_internal::GetTraceOptsFile;
using google::cloud::odbc_bq_driver_internal::GetUpperStr;
using google::cloud::odbc_bq_driver_internal::LogAndReturnCode;
using google::cloud::odbc_bq_driver_internal::NormalizeDriverFormOAuthMechanism;
using google::cloud::odbc_bq_driver_internal::PopulateOutputConnectionString;
using google::cloud::odbc_bq_driver_internal::RedactConnectionAttribute;
using google::cloud::odbc_bq_driver_internal::RemoveTraceOptionKeys;
using google::cloud::odbc_bq_driver_internal::RequiresByoidHostPolicyCheck;
using google::cloud::odbc_bq_driver_internal::Section;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::UpdateMaxThreadsOption;
using google::cloud::odbc_bq_driver_internal::UpdateTraceOption;
using google::cloud::odbc_bq_driver_internal::ValidateAllowedAttributes;
using google::cloud::odbc_bq_driver_internal::ValidateByoidHostPolicy;
using google::cloud::odbc_bq_driver_internal::ValidateConnectionStringBuffers;
using google::cloud::odbc_bq_driver_internal::ValidateInputStringLength;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;

#ifdef _WIN32
using google::cloud::odbc_bq_driver_internal::DriverForm;
#endif  // _WIN32

namespace {
std::string InputArgToString(SQLCHAR const* str, SQLSMALLINT len) {
  if (str == nullptr || len == 0) {
    return "";
  }
  auto const* cstr = reinterpret_cast<char const*>(str);
  if (len == SQL_NTS) {
    return std::string(cstr);
  }
  return std::string(cstr,
                     BoundedCharLength<char>(cstr, static_cast<size_t>(len)));
}

void StripSkipHtapiArrowValidationKey(Section& section,
                                      std::string_view caller) {
  for (auto it = section.begin(); it != section.end();) {
    if (absl::EqualsIgnoreCase(it->first, "SkipHtapiArrowValidation")) {
      LOG(WARNING)
          << caller << ":: Ignoring connection-string option '" << it->first
          << "' because SkipHtapiArrowValidation may only be configured in a "
             "DSN.";
      it = section.erase(it);
    } else {
      ++it;
    }
  }
}
}  // namespace

/////////////////////////////
// Internal Helper Functions
/////////////////////////////

Authentication CreateAuth(Dsn const& dsn) {
  Authentication auth;
  int auth_int;
  try {
    auth_int = stoi(dsn.o_auth_mechanism);
  } catch (std::exception const& ex) {
    LOG(ERROR) << "CreateAuth:: " << ex.what();
    auth_int = 0;
  }
  auth.conn_props.auth_mechanism = static_cast<OauthMechanism>(auth_int);
  auth.conn_props.credentials_file_path = dsn.key_file_path;
  auth.refresh_token = dsn.refresh_token;
  // Populate BYOID Properties from Dsn.
  auth.conn_props.byoid_aud_url = dsn.byoid_aud_url;
  auth.conn_props.byoid_creds_src = dsn.byoid_creds_src;
  auth.conn_props.byoid_pool_user_project = dsn.byoid_pool_user_project;
  auth.conn_props.byoid_subj_token_type = dsn.byoid_subj_token_type;
  auth.conn_props.byoid_token_url = dsn.byoid_token_url;
  auth.conn_props.quota_project_id = dsn.quota_project_id;
  auth.conn_props.ssl_credentials.pem_root_certs =
      (!dsn.pem_file.empty()) ? dsn.pem_file : GetDefaultPemFile();
#ifdef _WIN32
  auth.conn_props.ssl_credentials.use_system_trust_store = dsn.use_trust_store;
#endif
  auth.conn_props.proxy_options.hostname = dsn.proxy_options.hostname;
  auth.conn_props.proxy_options.port = dsn.proxy_options.port;
  auth.conn_props.proxy_options.username = dsn.proxy_options.username;
  auth.conn_props.proxy_options.password = dsn.proxy_options.password;
  auth.conn_props.kms_key_name = dsn.kms_key_name;
  auth.conn_props.psc = dsn.psc;
  auth.conn_props.gcd.enable_gcd = dsn.enable_gcd;
  auth.conn_props.gcd.universe_domain = dsn.universe_domain;
  auth.conn_props.impersonated_email = dsn.impersonated_email;
  auth.conn_props.partner_token = dsn.partner_token;
  return auth;
}

StatusRecord OverrideDsnSectionFromEnv(Section& dsn_section,
                                       std::string const& dsn_name) {
  auto dsn_status = GetDsnSection(dsn_name);
  if (dsn_status.Ok()) {
    auto const& section = *dsn_status;
    for (auto const& [key, value] : *section) {
      std::string upper_key = key;
      GetUpperStr(upper_key);
      dsn_section[upper_key] = value;
      LOG(INFO) << "OverrideDsnSectionFromEnv:: " << upper_key << " : "
                << RedactConnectionAttribute(upper_key, value);
    }
  } else {
    LOG(INFO) << "OverrideDsnSectionFromEnv:: "
              << dsn_status.GetStatusRecord().message;
  }
  return StatusRecord::Ok();
}

StatusRecord ConfigTraceFromSection(Section const& section) {
  std::optional<int> log_level;
  std::optional<std::string> log_path;
  std::optional<int> log_file_count;
  std::optional<int> log_file_size;

  if (auto it = section.find("LOGLEVEL"); it != section.end()) {
    int parsed = 0;
    if (absl::SimpleAtoi(it->second, &parsed)) {
      log_level = parsed;
    }
  }

  if (auto it = section.find("LOGPATH"); it != section.end()) {
    log_path = it->second;
  }

  if (auto it = section.find("LOGFILESIZE"); it != section.end()) {
    int parsed = 0;
    if (absl::SimpleAtoi(it->second, &parsed) && parsed > 0) {
      log_file_size = parsed;
    }
  }

  if (auto it = section.find("LOGFILECOUNT"); it != section.end()) {
    int parsed = 0;
    if (absl::SimpleAtoi(it->second, &parsed) && parsed > 0) {
      log_file_count = parsed;
    }
  }

  if (log_level || log_path || log_file_size || log_file_count) {
    UpdateTraceOption(log_level, log_path, log_file_size, log_file_count,
                      std::nullopt);
  }
  return StatusRecord::Ok();
}

void ApplyMaxThreadsFromSection(Section const& section) {
  if (auto it = section.find("MAXTHREADS"); it != section.end()) {
    std::uint32_t parsed = 0;
    if (absl::SimpleAtoi(it->second, &parsed) && parsed > 0) {
      UpdateMaxThreadsOption(parsed);
    }
  }
}

#ifdef _WIN32
SQLRETURN HandleDriverPrompt(std::string& conn_string, SQLHWND window_handle,
                             SQLCHAR* out_conn_str,
                             SQLSMALLINT out_conn_str_buflen,
                             SQLSMALLINT* out_conn_str_len,
                             ConnectionHandle* handle_ref) {
  if (!window_handle) {
    LOG(ERROR) << "HandleDriverPrompt:: Dialog failed";
    return LogAndReturnCode(
        *handle_ref, StatusRecord{SQLStates::k_IM008(), "Dialog failed"});
  }

  auto connection_params_status =
      google::cloud::odbc_bq_driver_internal::ParseConnectionString(
          conn_string);
  if (!connection_params_status) {
    LOG(ERROR) << "HandleDriverPrompt::ParseConnectionString:: "
               << connection_params_status.GetStatusRecord().message;
    return LogAndReturnCode(*handle_ref, connection_params_status);
  }

  auto connection_params = *connection_params_status;
  Section conn_str_upper_params;
  for (auto const& [key, value] : connection_params) {
    std::string upper_key = key;
    GetUpperStr(upper_key);
    conn_str_upper_params[std::move(upper_key)] = value;
  }
  std::string dsn_name = conn_str_upper_params["DSN"];
  if (RequiresByoidHostPolicyCheck(conn_str_upper_params,
                                   conn_str_upper_params)) {
    ByoidHostPolicy const policy = GetByoidHostPolicy();
    StatusRecord byoid_policy_status = ValidateByoidHostPolicy(
        conn_str_upper_params, conn_str_upper_params, dsn_name, policy);
    if (!byoid_policy_status.ok()) {
      LOG(ERROR) << "HandleDriverPrompt::ValidateByoidHostPolicy:: "
                 << byoid_policy_status.message;
      return LogAndReturnCode(*handle_ref, byoid_policy_status);
    }
  }

  DriverForm form(window_handle);
  form.ResetToDefaults();

  if (!dsn_name.empty()) {
    auto section_status = GetDsnSection(dsn_name);
    if (section_status.Ok()) {
      auto section = section_status.GetValue();
      (*section)["DSN"] = dsn_name;
      form.SetValues(*section);
    }
  }

  form.Show();

  // Event loop to handle form.
  MSG msg = {};
  while (GetMessage(&msg, NULL, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }

  // Retrieve user inputs and configure the connection.
  std::string const effective_dsn_name = form.GetDSN();
  Section dsn_section = {
      {"DSN", effective_dsn_name},
      {"KEYFILEPATH", form.GetKeyFilePath()},
      {"OAUTHMECHANISM",
       NormalizeDriverFormOAuthMechanism(form.GetOAuthMechanism())},
      {"CATALOG", form.GetCatalogName()},
      {"DEFAULTDATASET", form.GetDatasetName()},
      {"TRUSTEDCERTS", form.GetTrustedCerts()},
      {"USESYSTEMTRUSTSTORE", form.GetUseTrustedStore()},
      {"PROXYHOST", form.GetProxyOptions()->GetProxyHost()},
      {"PROXYPORT", form.GetProxyOptions()->GetProxyPort()},
      {"PROXYUID", form.GetProxyOptions()->GetProxyUsername()},
      {"PROXYPWD_ENC", form.GetProxyOptions()->GetProxyPass()},
      {"KMSKEYNAME", form.GetAdvanceOptions()->GetEncryptionKey()},
      {"SESSIONLOCATION", form.GetAdvanceOptions()->GetSessionLocation()},
      {"ENABLESESSION", form.GetAdvanceOptions()->GetEnableSession()},
      {"ADDITIONALPROJECTS", form.GetAdvanceOptions()->GetAdditionalProjects()},
      {"ALLOWEDPROJECTS", form.GetAdvanceOptions()->GetAllowedProjects()},
      {"PRIVATESERVICECONNECTURIS",
       form.GetAdvanceOptions()->GetPrivateServiceConnectUris()},
      {"SKIPHTAPIARROWVALIDATION",
       form.GetAdvanceOptions()->GetSkipHtapiArrowValidation()},
      {"ENABLEGCD", form.GetAdvanceOptions()->GetEnableGcd()},
      {"UNIVERSEDOMAIN", form.GetAdvanceOptions()->GetUniverseDomain()},
  };

  Section stored_dsn_upper;
  Section const* stored_dsn_upper_ptr = nullptr;
  if (!effective_dsn_name.empty()) {
    auto stored_status = GetDsnSection(effective_dsn_name);
    if (stored_status.Ok()) {
      for (auto const& [key, value] : *(*stored_status)) {
        std::string upper_key = key;
        GetUpperStr(upper_key);
        stored_dsn_upper[std::move(upper_key)] = value;
      }
      stored_dsn_upper_ptr = &stored_dsn_upper;
    }
  }

  Section const prompt_overrides = BuildDriverPromptPolicyOverrides(
      conn_str_upper_params, dsn_section, stored_dsn_upper_ptr);
  std::optional<ByoidHostPolicy> resolved_byoid_policy;
  if (RequiresByoidHostPolicyCheck(prompt_overrides, dsn_section)) {
    resolved_byoid_policy = GetByoidHostPolicy();
    StatusRecord byoid_policy_status =
        ValidateByoidHostPolicy(prompt_overrides, dsn_section,
                                effective_dsn_name, *resolved_byoid_policy);
    if (!byoid_policy_status.ok()) {
      LOG(ERROR) << "HandleDriverPrompt::ValidateByoidHostPolicy:: "
                 << byoid_policy_status.message;
      return LogAndReturnCode(*handle_ref, byoid_policy_status);
    }
  }

  handle_ref->SetUp(dsn_section, effective_dsn_name);
  Authentication auth = CreateAuth(handle_ref->GetDsn());
  auto status = handle_ref->Connect(auth, resolved_byoid_policy);
  if (!status.ok()) {
    LOG(ERROR) << "HandleDriverPrompt:: " << status.message << "\n";
    return LogAndReturnCode(*handle_ref, status);
  }

  auto status_record = PopulateOutputConnectionString(
      out_conn_str, out_conn_str_buflen, out_conn_str_len, conn_string,
      /*is_conn_str_empty=*/false);
  if (!status_record.ok()) {
    LOG(ERROR) << "HandleDriverPrompt::PopulateOutputConnectionString:: "
               << status_record.message;
    return LogAndReturnCode(*handle_ref, status_record);
  }
  return SQL_SUCCESS;
}
#endif  //_WIN32

//////////////////////
// Public Functions
//////////////////////

SQLRETURN SQLAllocConnHandle(SQLHDBC in_handle, SQLHANDLE* out_conn_handle) {
  StatusRecordOr<EnvironmentHandle*> handle_result =
      ValidateEnvironmentHandle(in_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLAllocConnHandle::ValidateEnvironmentHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  EnvironmentHandle* env_handle = *handle_result;

  auto* conn_handle = new ConnectionHandle(env_handle);
  env_handle->GetConnectionHandles().insert(conn_handle);
  *out_conn_handle = conn_handle;
  return SQL_SUCCESS;
}

SQLRETURN SQLDriverConnectInternal(SQLHDBC conn_handle, SQLHWND window_handle,
                                   SQLCHAR* in_conn_str,
                                   SQLSMALLINT in_conn_str_len,
                                   SQLCHAR* out_conn_str,
                                   SQLSMALLINT out_conn_str_buflen,
                                   SQLSMALLINT* out_conn_str_len,
                                   SQLUSMALLINT driver_completion) {
  LOG(INFO) << "SQLDriverConnectInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(conn_handle, false);
  if (!handle_result) {
    LOG(ERROR) << "SQLDriverConnect::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  auto* handle_ref = *handle_result;
  auto validation_status =
      ValidateConnectionStringBuffers(in_conn_str_len, out_conn_str_buflen);
  if (!validation_status.ok()) {
    LOG(ERROR) << "SQLDriverConnect:: " << validation_status.message;
    return LogAndReturnCode(*handle_ref, validation_status);
  }
  std::string conn_string = InputArgToString(in_conn_str, in_conn_str_len);

  switch (driver_completion) {
#ifdef _WIN32
    case SQL_DRIVER_PROMPT: {
      return HandleDriverPrompt(conn_string, window_handle, out_conn_str,
                                out_conn_str_buflen, out_conn_str_len,
                                handle_ref);
    }
#endif  // _WIN32
    case SQL_DRIVER_COMPLETE:
    case SQL_DRIVER_COMPLETE_REQUIRED: {
      if (conn_string.empty() && !window_handle) {
        LOG(ERROR) << "SQLDriverConnect:: Dialog failed";
        return LogAndReturnCode(
            *handle_ref, StatusRecord{SQLStates::k_IM008(), "Dialog failed"});
      }
      break;
    }
    default:
      break;
  }
  StatusRecordOr<Section> connection_params_resp_status =
      google::cloud::odbc_bq_driver_internal::ParseConnectionString(
          conn_string);

  if (!connection_params_resp_status) {
    LOG(ERROR) << "SQLDriverConnect::ParseConnectionString:: "
               << connection_params_resp_status.GetStatusRecord().message;
    return LogAndReturnCode(*handle_ref, connection_params_resp_status);
  }

  auto connection_params_resp = *connection_params_resp_status;
  StripSkipHtapiArrowValidationKey(connection_params_resp,
                                   "SQLDriverConnectInternal");
  bool const allow_conn_str_trace = ConnStrTraceOptionsAllowed();
  if (!allow_conn_str_trace) {
    auto removed_keys = RemoveTraceOptionKeys(connection_params_resp);
    for (auto const& key : removed_keys) {
      LOG(WARNING) << "SQLDriverConnectInternal:: Ignoring connection-string "
                      "trace option '"
                   << key
                   << "' because AllowConnectionStringTraceOptions is not "
                      "enabled in driver configuration.";
    }
  }

  Section conn_str_params;
  for (auto const& it : connection_params_resp) {
    std::string property = it.first;
    std::string value = it.second;
    GetUpperStr(property);
    conn_str_params[property] = value;
  }
  Section dsn_section = conn_str_params;
  // Tracing specified via connection string takes priority only when
  // explicitly enabled in driver configuration.
  if (allow_conn_str_trace) {
    ConfigTraceFromSection(dsn_section);
  }

  // Any parameters defined in the env should
  //  override the DSN section properties.
  std::string dsn_name = dsn_section["DSN"];
  if (!dsn_name.empty()) {
    OverrideDsnSectionFromEnv(dsn_section, dsn_name);

    for (auto const& it : connection_params_resp) {
      std::string property = it.first;
      GetUpperStr(property);
      dsn_section[property] = it.second;
    }
    if (GetTraceOptsFile().Ok()) {
      auto const& trace_options = GetTraceOptsFile().GetValue();
      bool logging_enabled = false;
      {
        std::lock_guard<std::mutex> lock(trace_options->m);
        logging_enabled = trace_options->logging_enabled;
      }
      if (!logging_enabled) {
        ConfigTraceFromSection(dsn_section);
      }
    }
  }
  ApplyMaxThreadsFromSection(dsn_section);
  std::optional<ByoidHostPolicy> resolved_byoid_policy;
  if (RequiresByoidHostPolicyCheck(conn_str_params, dsn_section)) {
    resolved_byoid_policy = GetByoidHostPolicy();
    StatusRecord byoid_policy_status = ValidateByoidHostPolicy(
        conn_str_params, dsn_section, dsn_name, *resolved_byoid_policy);
    if (!byoid_policy_status.ok()) {
      LOG(ERROR) << "SQLDriverConnect::ValidateByoidHostPolicy:: "
                 << byoid_policy_status.message;
      return LogAndReturnCode(*handle_ref, byoid_policy_status);
    }
  }
  // Populate the DSN info inside the handle.
  // This wasn't being called before.
  handle_ref->SetUp(dsn_section, dsn_name);
  Authentication auth = CreateAuth(handle_ref->GetDsn());
  StatusRecord status = handle_ref->Connect(auth, resolved_byoid_policy);
  if (!status.ok()) {
    return LogAndReturnCode(*handle_ref, status);
  }

  // Populate the output parameters as per the spec.
  auto status_record = PopulateOutputConnectionString(
      out_conn_str, out_conn_str_buflen, out_conn_str_len, conn_string);
  if (!status_record.ok()) {
    LOG(ERROR) << "SQLDriverConnect::PopulateOutputConnectionString:: "
               << status_record.message;
    return LogAndReturnCode(*handle_ref, status_record);
  }
  return SQL_SUCCESS;
}

SQLRETURN SQLConnectInternal(SQLHDBC conn_handle, SQLCHAR* server_name,
                             SQLSMALLINT server_name_len, SQLCHAR* user_name,
                             SQLSMALLINT user_name_len, SQLCHAR* auth_string,
                             SQLSMALLINT auth_string_len) {
  LOG(INFO) << "SQLConnectInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(conn_handle, false);
  if (!handle_result) {
    LOG(ERROR) << "SQLConnect::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  auto& handle_ref = *(*handle_result);
  for (auto const& [len, msg] : {
           std::pair<SQLSMALLINT, std::string_view>{
               server_name_len, "Invalid server name length"},
           std::pair<SQLSMALLINT, std::string_view>{user_name_len,
                                                    "Invalid user name length"},
           std::pair<SQLSMALLINT, std::string_view>{
               auth_string_len, "Invalid auth string length"},
       }) {
    auto validation_status = ValidateInputStringLength(len, msg);
    if (!validation_status.ok()) {
      LOG(ERROR) << "SQLConnect:: " << validation_status.message;
      return LogAndReturnCode(handle_ref, validation_status);
    }
  }

  std::string dsn_name = InputArgToString(server_name, server_name_len);
  std::string user_name_str = InputArgToString(user_name, user_name_len);
  std::string auth_string_str = InputArgToString(auth_string, auth_string_len);

  Section dsn_section;
  if (!dsn_name.empty()) {
    auto status_record = OverrideDsnSectionFromEnv(dsn_section, dsn_name);
    if (!status_record.ok()) {
      LOG(ERROR) << "SQLConnect::OverrideDsnSectionFromEnv:: "
                 << status_record.message;
      return LogAndReturnCode(handle_ref, status_record);
    }
  } else {
    // DSN is not provided. Use the optional username and auth string which in
    // our case is email and a credentials file path. For security reasons,
    // refresh_token as auth string is not supported.
    if (user_name_str.empty()) {
      auto status_record =
          StatusRecord{SQLStates::k_HY090(),
                       "Username cannot be empty for DSN-less usecase"};
      LOG(ERROR) << "SQLConnect:: " << status_record.message;
      return LogAndReturnCode(handle_ref, status_record);
    }
    if (auth_string_str.empty()) {
      auto status_record =
          StatusRecord{SQLStates::k_HY090(),
                       "Auth String cannot be empty for DSN-less usecase"};
      LOG(ERROR) << "SQLConnect:: " << status_record.message;
      return LogAndReturnCode(handle_ref, status_record);
    }
    if (!IsValidEmail(user_name_str)) {
      auto status_record = StatusRecord{
          SQLStates::k_HY090(), "Username needs to be an email address"};
      LOG(ERROR) << "SQLConnect:: " << status_record.message;
      return LogAndReturnCode(handle_ref, status_record);
    }
    dsn_section["OAUTHMECHANISM"] =
        std::to_string(static_cast<int>(OauthMechanism::kServiceAccount));
    dsn_section["KEYFILEPATH"] = auth_string_str;
  }
  std::optional<ByoidHostPolicy> resolved_byoid_policy;
  if (RequiresByoidHostPolicyCheck({}, dsn_section)) {
    resolved_byoid_policy = GetByoidHostPolicy();
    StatusRecord byoid_policy_status = ValidateByoidHostPolicy(
        {}, dsn_section, dsn_name, *resolved_byoid_policy);
    if (!byoid_policy_status.ok()) {
      LOG(ERROR) << "SQLConnect::ValidateByoidHostPolicy:: "
                 << byoid_policy_status.message;
      return LogAndReturnCode(handle_ref, byoid_policy_status);
    }
  }
  // Populate the DSN info inside the handle.
  // This wasn't being called before.
  handle_ref.SetUp(dsn_section, dsn_name);

  Authentication auth = CreateAuth(handle_ref.GetDsn());
  StatusRecord status = handle_ref.Connect(auth, resolved_byoid_policy);
  LOG(INFO) << "SQLConnect:: Driver connected with data source "
            << status.message;
  return LogAndReturnCode(handle_ref, status);
}

SQLRETURN SQLGetConnectAttrInternal(SQLHDBC connection_handle,
                                    SQLINTEGER attribute, SQLPOINTER value,
                                    SQLINTEGER buf_len, SQLINTEGER* str_len) {
  LOG(INFO) << "SQLGetConnectAttrInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(connection_handle, false);
  if (!handle_result) {
    LOG(ERROR) << "SQLGetConnectAttr::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  auto* conn_handle = *handle_result;
  auto status_record =
      conn_handle->GetAttribute(attribute, value, buf_len, str_len);
  LOG(INFO) << "SQLGetConnectAttr::GetAttribute:: " << status_record.message;
  return LogAndReturnCode(*conn_handle, status_record);
}

SQLRETURN SQLSetConnectAttrInternal(SQLHDBC connection_handle,
                                    SQLINTEGER attribute, SQLPOINTER value,
                                    SQLINTEGER str_len) {
  LOG(INFO) << "SQLSetConnectAttrInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(connection_handle, false);
  if (!handle_result) {
    LOG(ERROR) << "SQLSetConnectAttr::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }

  auto* conn_handle = *handle_result;
  auto status_record = conn_handle->SetAttribute(attribute, value, str_len);
  if (!status_record.ok()) {
    LOG(ERROR) << "SQLSetConnectAttr: " << status_record.message;
    return LogAndReturnCode(*conn_handle, status_record);
  }

#ifndef WIN32
  if (attribute == SQL_ATTR_ANSI_APP) {
    return SQL_SUCCESS;
  }
#endif
  // Additionally set these attributes to all associated statement handles
  if (attribute == SQL_ATTR_METADATA_ID || attribute == SQL_ATTR_ASYNC_ENABLE) {
    for (auto* const stmt_handle : conn_handle->GetStatementHandles()) {
      status_record = stmt_handle->SetAttribute(
          attribute, reinterpret_cast<SQLULEN>(value));
      if (!status_record.ok()) {
        LOG(ERROR) << "SQLSetConnectAttr: " << status_record.message;
        return LogAndReturnCode(*conn_handle, status_record);
      }
    }
  }

  return SQL_SUCCESS;
}

SQLRETURN SQLDisconnectInternal(SQLHDBC connection_handle) {
  LOG(INFO) << "SQLDisconnectInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(connection_handle);
  if (!handle_result) {
    LOG(ERROR) << "SQLDisconnect::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  ConnectionHandle* conn_handle = *handle_result;

  if (conn_handle->IsTransactionActive()) {
    StatusRecord record{SQLStates::k_25000(),
                        "Outstanding transactions during disconnect"};
    LOG(ERROR) << "SQLDisconnect:: " << record.message;
    return LogAndReturnCode(*conn_handle, record);
  }

  conn_handle->Disconnect();
  LOG(INFO) << "SQLDisconnect:: Connection handle disconnect";
  std::vector<DescriptorHandle*> desc_handles(
      conn_handle->GetDescriptorHandles().begin(),
      conn_handle->GetDescriptorHandles().end());
  for (auto* const desc_handle : desc_handles) {
    auto status = SQLFreeHandleInternal(SQL_HANDLE_DESC, desc_handle);
    if (status != SQL_SUCCESS) {
      return status;
    }
  }
  std::vector<StatementHandle*> stmt_handles(
      conn_handle->GetStatementHandles().begin(),
      conn_handle->GetStatementHandles().end());
  for (auto* const stmt_handle : stmt_handles) {
    auto status = SQLFreeHandleInternal(SQL_HANDLE_STMT, stmt_handle);
    if (status != SQL_SUCCESS) {
      return status;
    }
  }
  return SQL_SUCCESS;
}

SQLRETURN SQLBrowseConnectInternal(SQLHDBC conn_handle, SQLCHAR* in_conn_str,
                                   SQLSMALLINT in_conn_str_len,
                                   SQLCHAR* out_conn_str,
                                   SQLSMALLINT out_conn_str_bufflen,
                                   SQLSMALLINT* out_conn_str_len) {
  LOG(INFO) << "SQLBrowseConnectInternal:: Start";
  StatusRecordOr<ConnectionHandle*> handle_result =
      ValidateConnectionHandle(conn_handle, false);
  if (!handle_result) {
    LOG(ERROR) << "SQLBrowseConnect::ValidateConnectionHandle:: "
               << handle_result.GetStatusRecord().message;
    return handle_result.GetCalculatedReturnCode();
  }
  auto* handle_ref = *handle_result;
  auto buf_validation_status =
      ValidateConnectionStringBuffers(in_conn_str_len, out_conn_str_bufflen);
  if (!buf_validation_status.ok()) {
    LOG(ERROR) << "SQLBrowseConnect:: " << buf_validation_status.message;
    return LogAndReturnCode(*handle_ref, buf_validation_status);
  }

  std::string conn_string = InputArgToString(in_conn_str, in_conn_str_len);
  StatusRecordOr<Section> connection_params_resp_status =
      google::cloud::odbc_bq_driver_internal::ParseConnectionString(
          conn_string);

  if (!connection_params_resp_status) {
    LOG(ERROR) << "SQLBrowseConnect::ParseConnectionString:: "
               << connection_params_resp_status.GetStatusRecord().message;
    return LogAndReturnCode(*handle_ref, connection_params_resp_status);
  }

  auto connection_params_resp = *connection_params_resp_status;

  Section conn_str_params;
  for (auto const& it : connection_params_resp) {
    std::string property = it.first;
    std::string value = it.second;
    GetUpperStr(property);
    conn_str_params[property] = value;
    LOG(INFO) << "SQLBrowseConnect:: Connection string params:: " << property
              << " : " << RedactConnectionAttribute(property, value);
  }
  Section dsn_section = conn_str_params;

  StatusRecord validation_status =
      ValidateAllowedAttributes(handle_ref, dsn_section);
  if (!validation_status.ok()) {
    LOG(ERROR) << "SQLBrowseConnect::ValidateAllowedAttributes:: "
               << validation_status.message;
    return LogAndReturnCode(*handle_ref, validation_status);
  }

  // Defense-in-depth after ValidateAllowedAttributes so SQLBrowseConnect still
  // rejects SkipHtapiArrowValidation as a non-requested attribute.
  StripSkipHtapiArrowValidationKey(connection_params_resp,
                                   "SQLBrowseConnectInternal");
  StripSkipHtapiArrowValidationKey(dsn_section, "SQLBrowseConnectInternal");

  std::string dsn_name = dsn_section["DSN"];
  if (!dsn_name.empty()) {
    OverrideDsnSectionFromEnv(dsn_section, dsn_name);

    for (auto const& it : connection_params_resp) {
      std::string property = it.first;
      GetUpperStr(property);
      dsn_section[property] = it.second;
    }
  }
  std::optional<ByoidHostPolicy> resolved_byoid_policy;
  if (RequiresByoidHostPolicyCheck(conn_str_params, dsn_section)) {
    resolved_byoid_policy = GetByoidHostPolicy();
    StatusRecord byoid_policy_status = ValidateByoidHostPolicy(
        conn_str_params, dsn_section, dsn_name, *resolved_byoid_policy);
    if (!byoid_policy_status.ok()) {
      LOG(ERROR) << "SQLBrowseConnect::ValidateByoidHostPolicy:: "
                 << byoid_policy_status.message;
      return LogAndReturnCode(*handle_ref, byoid_policy_status);
    }
  }
  handle_ref->SetUp(dsn_section, dsn_name);
  auto missing_att_str = GetMissingAttributesStr(handle_ref);

  if (missing_att_str) {
    auto status_record = PopulateOutputConnectionString(
        out_conn_str, out_conn_str_bufflen, out_conn_str_len, *missing_att_str,
        false);
    if (!status_record.ok()) {
      LOG(ERROR) << "SQLBrowseConnect::PopulateOutputConnectionString:: "
                 << status_record.message;
    }
    return SQL_NEED_DATA;
  }
  Authentication auth = CreateAuth(handle_ref->GetDsn());
  StatusRecord status = handle_ref->Connect(auth, resolved_byoid_policy);

  if (status.ok() && (out_conn_str != nullptr || out_conn_str_len != nullptr)) {
    // Populate the output parameters as per the spec.
    std::ostringstream str_stream;

    if (dsn_name.empty()) {
      str_stream << "DRIVER={" << handle_ref->GetDsn().driver << "};";
    } else {
      str_stream << "DSN=" << handle_ref->GetDsn().dsn_name << ";";
    }
    str_stream << "Catalog=" << handle_ref->GetDsn().catalog << ";"
               << "KeyFilePath=" << handle_ref->GetDsn().key_file_path << ";"
               << "OAuthMechanism=" << handle_ref->GetDsn().o_auth_mechanism
               << ";";

    std::string constructed_str = str_stream.str();
    auto status_record = PopulateOutputConnectionString(
        out_conn_str, out_conn_str_bufflen, out_conn_str_len, constructed_str,
        false);
    if (!status_record.ok()) {
      LOG(ERROR) << "SQLBrowseConnect::PopulateOutputConnectionString:: "
                 << status_record.message;
      return SQL_NEED_DATA;
    }
  }
  return SQL_SUCCESS;
}
}  // namespace google::cloud::odbc_bq_driver
// NOLINTEND(misc-unused-parameters, readability-non-const-parameter)
