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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_UTILS_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_UTILS_H

#ifdef _WIN32

#ifndef _WINSOCKAPI_
#define _WINSOCKAPI_
#endif
#include <limits>
#include <windows.h>
#undef max
#undef GetJob
#include <winreg.h>
extern HINSTANCE g_hDllInstance;
#else
#include <dlfcn.h>
#endif  //_WIN32

#include "google/cloud/odbc/bq_client_interface/odbc_authentication.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/bigquery/v2/minimal/internal/common_v2_resources.h"
#include "google/cloud/options.h"
#include "google/cloud/status_or.h"
#include "re2/re2.h"
#include <algorithm>
#include <chrono>
#include <codecvt>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {
extern bool g_suppress_dropdown;

using Section = std::map<std::string, std::string>;
using Sections = std::map<std::string, Section>;
using google::cloud::bigquery_v2_minimal_internal::ConnectionProperty;

#ifdef _WIN64
// 64-bit
inline std::string k_trace_reg_path =
    R"(SOFTWARE\\Google\\ODBC Driver for BigQuery)";
#else
// 32-bit
inline std::string k_trace_reg_path =
    R"(SOFTWARE\\WOW6432Node\\Google\\ODBC Driver for BigQuery)";
#endif  // _WIN64

static std::string const kBase64Chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789+/";

/**
 * @brief Generates a cryptographically-seeded, unique ID string.
 *
 * @param length The length of the resulting string
 * @return A random string.
 */
std::string GenerateRandomId(int length = 16);

/**
 * @brief Generates a ID by prepending the current epoch time
 * to a random string, separated by an underscore.
 *
 * @return A unique ID string.
 */
std::string GenerateTableId();

// Converts a stringified double value into an integral string.
odbc_internal::StatusRecord DoubleStrToInt(std::string& double_str);

size_t NormalizeBufferSize(int size, size_t max_size = 256);

size_t BufferSizeForType(SQLSMALLINT type, size_t requested);

SQLLEN GetElemSize(SQLSMALLINT target_c_type, SQLLEN app_buffer_len);

// -----------------------------------------------------------------------------
// Generic Parallel Execution Utility
// -----------------------------------------------------------------------------

// Executes a function in parallel for a list of inputs, limiting the number of
// concurrent threads to max_threads.
//
// TaskInput: The type of a single item in the input vector.
// TaskResult: The type of data returned by the function on success.
//
// Returns: A vector containing the results of all successful tasks, or the
// StatusRecord of the first error encountered.
template <typename TaskInput, typename TaskResult>
odbc_internal::StatusRecordOr<std::vector<TaskResult>> ExecuteParallelTasks(
    std::uint32_t max_threads, std::vector<TaskInput> const& inputs,
    std::function<odbc_internal::StatusRecordOr<TaskResult>(TaskInput const&)>
        task_func) {
  using FutureType = std::future<odbc_internal::StatusRecordOr<TaskResult>>;

  std::vector<FutureType> active_futures;
  std::vector<TaskResult> aggregated_results;
  odbc_internal::StatusRecord error_status = odbc_internal::StatusRecord::Ok();
  bool error_occurred = false;

  // Helper to collect result from a finished future
  auto process_future = [&](FutureType& f) {
    auto result = f.get();
    if (!result) {
      // Record the first error that occurs, but keep draining threads
      if (!error_occurred) {
        error_status = result.GetStatusRecord();
        error_occurred = true;
      }
    } else if (!error_occurred) {
      // Only store results if we are still in a success state
      aggregated_results.push_back(std::move(*result));
    }
  };

  // A max_threads of 0 (a misconfigured MaxThreads) would make the slot-wait
  // loop below spin forever: the condition 0 >= 0 holds while there is no
  // future to drain. Treat it as serial execution.
  if (max_threads == 0) max_threads = 1;

  for (auto const& input : inputs) {
    // If we have hit the thread limit, wait for at least one thread to finish
    while (active_futures.size() >= max_threads) {
      bool slot_freed = false;
      for (auto it = active_futures.begin(); it != active_futures.end();) {
        // Check if ready without blocking
        if (it->wait_for(std::chrono::milliseconds(1)) ==
            std::future_status::ready) {
          process_future(*it);
          it = active_futures.erase(it);
          slot_freed = true;
          break;  // We freed a slot, proceed to launch next task
        }
        ++it;
      }

      // If no threads finished yet, block on the oldest one to prevent spinning
      if (!slot_freed && !active_futures.empty()) {
        process_future(active_futures.front());
        active_futures.erase(active_futures.begin());
      }
    }

    // If an error occurred previously, we stop spawning new tasks,
    // but the loop continues to ensure we drain existing futures safely.
    if (!error_occurred) {
      active_futures.push_back(
          std::async(std::launch::async, task_func, input));
    }
  }

  // Wait for and collect all remaining threads
  for (auto& f : active_futures) {
    process_future(f);
  }

  if (error_occurred) {
    return error_status;
  }

  return aggregated_results;
}

inline void LTrim(std::string& s) {
  s.erase(s.begin(), std::find_if(s.begin(), s.end(), [](char ch) {
            return (std::isspace(ch) == 0);
          }));
}

inline void RTrim(std::string& s) {
  s.erase(std::find_if(s.rbegin(), s.rend(),
                       [](char ch) { return (std::isspace(ch) == 0); })
              .base(),
          s.end());
}

inline void Trim(std::string& s) {
  LTrim(s);
  RTrim(s);
}

inline void GetUpperStr(std::string& s) {
  std::transform(s.begin(), s.end(), s.begin(), ::toupper);
}

/**
 * @param s The string to be split
 *
 * @param delimiter The substring which creates the splits. This will not be
 * included in the output
 *
 * @param limit The maximum size of the output list. Splitting stops when the
 * size reaches this. 0/undefined imples it will find all possible splits
 *
 * @return Vector containing the substrings
 *
 * @example Split("SOFTWARE\\ODBC\\ODBC.INI", "\\", 2) will return ["SOFTWARE",
 * "ODBC"]
 */
std::vector<std::string> Split(std::string const& s,
                               std::string const& delimiter = " ",
                               int limit = 0);

std::string Join(std::vector<std::string> v, std::string const& separator = "",
                 int start_ind = 0);

odbc_internal::StatusRecordOr<std::string> Utf16ToUtf8(
    std::wstring const& utf_16_str);

odbc_internal::StatusRecordOr<std::wstring> Utf8ToUtf16(
    std::string_view utf_8_str);

odbc_internal::StatusRecordOr<std::string> BqConvertSQLWCHARToString(
    SQLWCHAR const* in_str, SQLINTEGER in_str_len);

// Returns true when WcharEncoding=UTF-16LE is set in
// Supported wire encodings for SQLWCHAR buffers across the ODBC driver
// boundary.
enum class WireEncoding {
  kDefault,  // Inferred from build: UTF-16LE on Windows/unixODBC (2 bytes),
             // UTF-32LE on iODBC (4 bytes)
  kUtf8,     // 1 byte per character (UTF-8)
  kUtf16Le,  // 2 bytes per character (UTF-16LE, e.g. SAP HANA,
             // DriverUnicodeType=1)
  kUtf32Le   // 4 bytes per character (UTF-32LE, e.g. iODBC native)
};

// Returns the effective wire encoding in use at runtime.
WireEncoding GetEffectiveWireEncoding();

// Apply the WcharEncoding value read from googlebigqueryodbc.ini. Accepted
// values:
//   "UTF-8"     1-byte UTF-8 wire format
//   "UTF-16LE"  2-byte UTF-16LE wire format
//   "UTF-32LE"  4-byte UTF-32LE wire format
//   "" / "default" default: based on sizeof(SQLWCHAR)
// No-op on Windows.
void SetWcharEncodingFromConfig(std::string const& value);

// Bytes per character on the wire between this driver and its caller.
// Returns 1 for UTF-8, 2 for UTF-16LE, 4 for UTF-32LE.
// Use this in arithmetic expressions converting between byte counts and
// character counts on buffers that cross the driver/caller boundary.
size_t WireWcharSize();

std::wstring SQLWcharToWstring(const SQLWCHAR* in_str);

bool IsDiagIdentifierString(SQLSMALLINT DiagIdentifier);

bool IsFieldIdentifierString(SQLSMALLINT FieldIdentifier);

bool IsInfoTypeString(SQLUSMALLINT InfoType);

// To validate target c type supported in SQLGetData
bool CheckTargetType(int c_type);

// To get the default C type for a given SQL type
SQLSMALLINT GetDefaultCType(SQLSMALLINT sql_type);

// To validate target c type is length sensitive in SQLBindCol
bool IsLengthSensitiveType(SQLSMALLINT c_type);

std::string GetPathToOdbcIni();

#ifdef _WIN32

constexpr int kMaxKeyLength = 4096;

constexpr int kMaxValueNameLen = 4096;

/**
 * @param registry_key Registry key path assuming it has a flat hierarchy. Keys
 * which have sub_keys are ignored.
 *
 * @return Map of property->value(string-string)
 *
 * @example GetSectionWin("SOFTWARE\\ODBC\\ODBC.INI\\ODBCTestsDSN")
 */
odbc_internal::StatusRecordOr<std::shared_ptr<Section>> GetSectionWin(
    std::string const& registry_key, HKEY root_hive = HKEY_LOCAL_MACHINE,
    bool log_error = true);

/**
 * @brief Reads a DSN section from Windows registry, checking HKEY_CURRENT_USER
 * (User DSN) first, then falling back to HKEY_LOCAL_MACHINE (System DSN).
 *
 * @param dsn_name Name of the DSN.
 * @return Map of property->value for the DSN section.
 */
odbc_internal::StatusRecordOr<std::shared_ptr<Section>> GetDsnSectionWin(
    std::string const& dsn_name,
    std::string const& user_base_path = "SOFTWARE\\ODBC\\ODBC.INI",
    std::string const& system_base_path = GetPathToOdbcIni(),
    HKEY user_hive = HKEY_CURRENT_USER, HKEY system_hive = HKEY_LOCAL_MACHINE);

/**
 * @brief Sets registry string values for the given section under registry_root.
 *
 * @param registry_root Registry root hive (e.g. HKEY_LOCAL_MACHINE or
 * HKEY_CURRENT_USER).
 * @param registry_path Subkey path.
 * @param section Map of property->value to set.
 * @return StatusRecord::Ok() on success, or an error StatusRecord.
 */
odbc_internal::StatusRecord SetRegValues(HKEY registry_root,
                                         std::string const& registry_path,
                                         Section const& section);

/**
 * @param registry_key Registry key path assuming it keys which have sub-keys.
 *  When it looks for keys in the registry key path, it will ignore keys which
 *  do not have sub-keys
 *
 * @return Map of depth 2
 *
 * @example ParseConfig("SOFTWARE\\ODBC\\ODBC.INI")
 */
odbc_internal::StatusRecordOr<std::shared_ptr<Sections>> ParseConfig(
    std::string const& registry_key, HKEY root_hive = HKEY_LOCAL_MACHINE);

HWND CreateLabel(HWND parent, char const* text, int x, int y, int width,
                 int height, int id);

HWND CreateEditBox(HWND parent, int x, int y, int width, int height, int id);

HWND CreateComboBox(HWND parent, int x, int y, int width, int height, int id);

HWND CreateButton(HWND parent, char const* text, int x, int y, int width,
                  int height, int id);

HWND CreateCheckBox(HWND parent, char const* text, int x, int y, int width,
                    int height, int id);

HWND CreateScrollableEditBox(HWND parent, int x, int y, int width, int height,
                             int id);
HWND CreateGroupBox(HWND parent, char const* text, int x, int y, int width,
                    int height, int id);
HWND CreateNumericEditBox(HWND parent, char const* text, int x, int y,
                          int width, int height, int id);

HWND CreateHyperlinkLabel(HWND parent, char const* text, int x, int y,
                          int width, int height, int id);
void ShowErrorWindow(HWND hwnd, std::string const message);
void setWindowIcon(HWND hwnd);
std::string GetRootsPemPath();

std::string BuildConnectionString(Section const& section);

odbc_internal::StatusRecord AllocateEnvAndDbc(SQLHENV& env, SQLHDBC& dbc);

odbc_internal::StatusRecord ExtractOdbcError(SQLHANDLE handle,
                                             SQLSMALLINT handle_type);

odbc_internal::StatusRecord CheckSqlInfo(SQLHDBC dbc, SQLUSMALLINT info_type,
                                         char const* name);

odbc_internal::StatusRecord NormalizeOAuthMechanism(Section& section);

LRESULT CALLBACK InputSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                   LPARAM l_param, UINT_PTR sub_id,
                                   DWORD_PTR ref_data);

LRESULT CALLBACK EditBlockSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                       LPARAM l_param, UINT_PTR sub_id,
                                       DWORD_PTR ref_data);

LRESULT CALLBACK ComboBoxSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                      LPARAM l_param, UINT_PTR sub_id,
                                      DWORD_PTR ref_data);

LRESULT CALLBACK CheckboxSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                      LPARAM l_param, UINT_PTR sub_id,
                                      DWORD_PTR ref_data);

inline constexpr char kBigQueryDocsURL[] =
    "https://cloud.google.com/bigquery/docs/reference/odbc-jdbc-drivers?hl=en";

inline std::string GetValueOrDefault(Section const& attribute_map,
                                     std::string const& key,
                                     std::string const& default_value = "") {
  auto it = std::find_if(
      attribute_map.begin(), attribute_map.end(), [&](auto const& pair) {
        return std::equal(
            pair.first.begin(), pair.first.end(), key.begin(), key.end(),
            [](char a, char b) { return std::tolower(a) == std::tolower(b); });
      });

  return (it != attribute_map.end() && !it->second.empty()) ? it->second
                                                            : default_value;
}

#else

odbc_internal::StatusRecordOr<std::shared_ptr<Sections>> ParseConfig(
    std::string const& file_path);

#endif  //_WIN32

odbc_internal::StatusRecordOr<Section> ParseConnectionString(std::string& str);

// Common validation used by both SQLTables and SQLColumns
odbc_internal::StatusRecord ValidateTableParameters(
    const SQLCHAR* catalog_name, SQLSMALLINT catalog_name_len,
    const SQLCHAR* schema_name, SQLSMALLINT schema_name_len,
    const SQLCHAR* table_name, SQLSMALLINT table_name_len, SQLULEN metadata_id);

#ifndef _WIN32
/**
 * @brief Returns the path to the system odbc.ini file ($ODBCSYSINI/odbc.ini or
 * /etc/odbc.ini).
 */
std::string GetPathToSystemOdbcIni();
#endif  // !_WIN32

/**
 * @brief Reads a DSN section checking User DSN first, then System DSN.
 * On Windows: checks HKCU before HKLM.
 * On Linux/macOS: checks User ODBC file ($ODBCINI / ~/.odbc.ini)
 * before System ODBC file ($ODBCSYSINI/odbc.ini / /etc/odbc.ini).
 *
 * @param dsn_name Name of the DSN.
 * @return Map of property->value for the DSN section.
 */
odbc_internal::StatusRecordOr<std::shared_ptr<Section>> GetDsnSection(
    std::string const& dsn_name);

std::string GetOdbcTraceConfigPath();

std::string GetDefaultPemFile();

// Translates an ODBC LIKE pattern into an RE2-compatible regex pattern.
// Implemented as a manual single-pass loop rather than chained
// std::regex_replace calls to avoid std::regex DFA initialization crashes
// on some hosts (e.g. SAP HANA with libstdc++/libc++).
std::string CastOdbcRegexToCppRegex(std::string const& str);

// Escapes the ODBC LIKE metacharacters in `identifier` -- '%', '_', and the
// escape character '\' itself -- so that it matches only itself when the result
// is interpreted as a search pattern.
//
// Required wherever an exact identifier that did not come from the application
// (e.g. the DSN's configured default dataset) is substituted into an argument
// the ODBC spec defines as a pattern. BigQuery dataset and table names
// routinely contain '_', which would otherwise act as a single-character
// wildcard and match objects the user never configured.
std::string EscapeOdbcPattern(std::string const& identifier);

std::vector<std::string> SplitTableTypes(std::string const& table_types);

std::unique_ptr<re2::RE2> BuildRegex(std::string filter_pattern,
                                     SQLULEN metadata_id);

inline bool IsSearchPatternArgument(std::string const& arg) {
  return (absl::StrContains(arg, "_") || absl::StrContains(arg, "%") ||
          absl::StrContains(arg, "\\"));
}

inline bool IsQuotedIDArgument(std::string const& arg) {
  return (absl::StrContains(arg, "'") || absl::StrContains(arg, "\""));
}

inline bool isValidUint32(char const* str) {
  if (!str || *str == '\0') return false;
  std::string t = str;
  t.erase(0, t.find_first_not_of('0'));

  static std::string const kMaxVal = std::to_string(UINT32_MAX);
  return (t.size() < kMaxVal.size()) ||
         (t.size() == kMaxVal.size() && t <= kMaxVal);
}

inline void RemoveQuotes(std::string& str) {
  str.erase(std::remove(str.begin(), str.end(), '\''), str.end());
  str.erase(std::remove(str.begin(), str.end(), '\"'), str.end());
}

inline void SanitizeIdentifierArgument(std::string& id_arg) {
  if (IsQuotedIDArgument(id_arg)) {
    // For quotes arguments, remove leading and trailing blanks and remove
    // quotes
    Trim(id_arg);
    RemoveQuotes(id_arg);
  } else {
    // For non-quoted args, remove trailing blanks and convert the string to
    // upper case.
    RTrim(id_arg);
    std::transform(id_arg.begin(), id_arg.end(), id_arg.begin(), ::toupper);
  }
}
#ifdef _WIN32
std::string ConvertLPCSTRToString(LPCSTR lpsz_attributes);

odbc_internal::StatusRecord AddLogTraceToRegistry(Section const& section);

#endif  // _WIN32

inline int GetWholeDigitCount(std::string& src_str) {
  int digit_count = 0;
  for (char ch : src_str) {
    if (std::isdigit(ch)) {
      ++digit_count;
    }
  }
  return digit_count;
}

odbc_internal::StatusRecord PopulateOutputConnectionString(
    SQLCHAR* out_conn_str, SQLSMALLINT out_conn_str_buflen,
    SQLSMALLINT* out_conn_str_len, std::string& conn_string,
    bool is_conn_str_empty = true);

std::string Base64Encode(uint8_t const* data, int length);

odbc_internal::StatusRecordOr<std::vector<ConnectionProperty>>
ParseQueryProperties(std::string const& input);

odbc_internal::StatusRecordOr<SQLUINTEGER> ParseStringToInteger(
    std::string const& input);

// Parses a decimal string into a 64-bit value, rejecting non-digits and
// detecting overflow. Needed where SQLUINTEGER is too narrow, e.g. a byte
// count. An empty input yields 0, so callers must check for empty first.
odbc_internal::StatusRecordOr<std::int64_t> ParseStringToInt64(
    std::string const& input);

std::string GetLocationfromPSC(std::string const& psc);

std::string TranslateOdbcEscapeSequences(std::string const& sql);

// Populates default CA roots and proxy `Options` from `conn_props` when not
// already present in `options`.
::google::cloud::StatusOr<::google::cloud::Options> BuildHttpPostFormOptions(
    odbc_bigquery_client_interface::ConnProps const& conn_props,
    ::google::cloud::Options options = {});

inline std::string const kDefaultOAuthAuthUrl =
    "https://accounts.google.com/o/oauth2/v2/auth";
inline std::string const kDefaultOAuthTokenUrl =
    "https://oauth2.googleapis.com/token";

struct OAuthSignInResult {
  std::string refresh_token;
  std::string access_token;
  std::int64_t expires_in = 0;
  std::string client_id;
  std::string client_secret;
  std::string token_url;
  std::string audience;
  std::string universe_domain;
  bool is_workforce = false;
};

using BrowserLauncher =
    std::function<odbc_internal::StatusRecord(std::string const& url)>;
using HttpPostFormFn = std::function<StatusOr<std::string>(
    std::string const& url,
    std::vector<std::pair<std::string, std::string>> const& headers,
    std::vector<std::pair<std::string, std::string>> const& form_data)>;

/// Generates a cryptographically random RFC 7636 PKCE code_verifier.
std::string GeneratePkceCodeVerifier();

/// Computes the RFC 7636 S256 code_challenge for a PKCE code_verifier.
std::string ComputePkceCodeChallenge(std::string const& code_verifier);

/// Runs an interactive OAuth 2.0 + PKCE (S256) browser flow with a local
/// loopback redirect listener for Google user account or Workforce Identity
/// Federation authentication.
odbc_internal::StatusRecordOr<OAuthSignInResult> RunInteractiveOAuthSignIn(
    odbc_bigquery_client_interface::ConnProps const& conn_props,
    ::google::cloud::Options const& options = ::google::cloud::Options{},
    BrowserLauncher browser_launcher = nullptr,
    HttpPostFormFn http_post_fn = nullptr,
    std::chrono::seconds timeout = std::chrono::seconds(120));

/// Returns cached interactive OAuth sign-in credentials if present and
/// unexpired, without launching a browser.
std::optional<OAuthSignInResult> GetCachedInteractiveOAuthSignIn(
    odbc_bigquery_client_interface::ConnProps const& conn_props);

/// Returns cached interactive OAuth sign-in credentials if present, otherwise
/// runs RunInteractiveOAuthSignIn.
odbc_internal::StatusRecordOr<OAuthSignInResult> GetOrRunInteractiveOAuthSignIn(
    odbc_bigquery_client_interface::ConnProps const& conn_props,
    ::google::cloud::Options const& options = ::google::cloud::Options{});

/// Clears cached interactive OAuth refresh tokens, in memory and on disk
/// (primarily for testing).
void ClearInteractiveOAuthTokenCache();

/// Drops the cached sign-in of @p conn_props if it holds one of the tokens
/// that were just refused (expired refresh token, revoked session...).
void ForgetInteractiveOAuthSignIn(
    odbc_bigquery_client_interface::ConnProps const& conn_props,
    std::string const& failed_refresh_token,
    std::string const& failed_access_token);

/// True when a browser opened by this process would be seen by someone: a
/// user desktop session, not a service (session 0) or a hidden window station.
bool IsInteractiveDesktopSession();

/// Signals any in-progress interactive OAuth browser wait to cancel early.
void CancelInteractiveOAuthSignIn();

/// Inspects connection properties and any referenced credentials JSON file to
/// resolve universe_domain and quota/user project.
void ResolveCredentialMetadata(
    odbc_bigquery_client_interface::ConnProps const& conn_props,
    std::string& universe_domain_out, std::string& user_project_out);
}  // namespace google::cloud::odbc_bq_driver_internal

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_UTILS_H
