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

#define _WINSOCKAPI_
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
#include "google/cloud/status_or.h"
#include "re2/re2.h"
#include <algorithm>
#include <chrono>
#include <codecvt>
#include <cstring>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {
extern bool g_suppress_dropdown;

using Section = std::map<std::string, std::string>;
using Sections = std::map<std::string, Section>;
using google::cloud::bigquery_v2_minimal_internal::ConnectionProperty;

#ifdef _WIN64
// 64-bit
inline std::string k_trace_reg_path =
    R"(SOFTWARE\Google\ODBC Driver for BigQuery)";
#else
// 32-bit
inline std::string k_trace_reg_path =
    R"(SOFTWARE\WOW6432Node\Google\ODBC Driver for BigQuery)";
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

// Returns true if `len` is a valid ODBC input string length (>= 0 or SQL_NTS).
inline bool IsValidStringLength(SQLLEN len) {
  return len >= 0 || len == SQL_NTS;
}

// Converts an ODBC (SQLCHAR*, length) input pair to a std::string without
// reading past `len` bytes:
// - `ptr == nullptr` returns `default_val`.
// - `len == SQL_NTS` reads up to the NUL terminator.
// - `len <= 0` (non-SQL_NTS) returns an empty string without dereferencing
//   `ptr`.
// - `len > 0` reads at most `len` bytes, stopping at any embedded NUL.
inline std::string SqlCharToString(SQLCHAR const* ptr, SQLINTEGER len,
                                   std::string const& default_val = "") {
  if (ptr == nullptr) {
    return default_val;
  }
  if (len == SQL_NTS) {
    return std::string(reinterpret_cast<char const*>(ptr));
  }
  if (len <= 0) {
    return "";
  }
  auto const* cptr = reinterpret_cast<char const*>(ptr);
  auto const max_len = static_cast<size_t>(len);
  auto const* nul = static_cast<char const*>(std::memchr(cptr, '\0', max_len));
  size_t const actual_len =
      nul != nullptr ? static_cast<size_t>(nul - cptr) : max_len;
  return std::string(cptr, actual_len);
}

// Converts an ODBC wide-character input buffer into a UTF-8 std::string.
// `in_str_len` is measured in wire code units (not bytes):
// - Negative values other than `SQL_NTS` fail with SQLSTATE HY090.
// - `0` returns an empty string without dereferencing `in_str`.
// - `SQL_NTS` reads until the terminating NUL code unit.
// - Positive values read at most `in_str_len` code units, stopping at any
//   embedded NUL code unit unless `stop_at_nul` is false. In that case,
//   all explicit-length code units are converted, including embedded NULs.
odbc_internal::StatusRecordOr<std::string> BqConvertSQLWCHARToString(
    SQLWCHAR const* in_str, SQLLEN in_str_len, bool stop_at_nul = true);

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

// Reads the text of a combo box list item sized via CB_GETLBTEXTLEN.
// Returns std::nullopt if the handle is null, index is invalid, or the read
// fails.
std::optional<std::string> GetComboBoxItemText(HWND h_combo, int index);

// Reads window/control text sized dynamically via GetWindowTextLength.
std::string GetWindowTextString(HWND hwnd);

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

// Returns true if the ODBC connection attribute key holds sensitive
// credentials or encrypted secrets (case-insensitive).
bool IsSensitiveConnectionAttribute(std::string_view key);

// Returns "****" for non-empty values of sensitive connection attributes,
// or the original value otherwise.
std::string RedactConnectionAttribute(std::string_view key,
                                      std::string_view value);

// Returns a copy of an ODBC connection string with sensitive attribute values
// replaced by "****" and malformed segments (missing '=') replaced by
// "<invalid>". Handles braced sensitive values containing ';' and treats
// semicolons in other values as delimiters, matching ParseConnectionString.
std::string RedactConnectionString(std::string_view conn_str);

odbc_internal::StatusRecordOr<Section> ParseConnectionString(std::string& str);

// Parses a doubly-NUL-terminated ODBC ConfigDSN attribute list
// ("Key1=Val1\0Key2=Val2\0\0") directly into a Section without joining or
// re-splitting on ';'. Returns an empty Section for nullptr or a leading '\0',
// and an error StatusRecord if any entry lacks '=' or has an empty keyword.
odbc_internal::StatusRecordOr<Section> ParseConfigDsnAttributes(
    char const* attributes);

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

// Host/admin-only policy controlling External Account / BYOID authentication
// (OAuthMechanism=4 and BYOID_* attributes). Strictly configured out-of-band
// via host configuration (googlebigqueryodbc.ini [Driver] / Windows Registry
// HKLM\...\Driver) and/or the GOOGLE_BIGQUERY_ODBC_BYOID_POLICY environment
// variable; never overridable via SQLDriverConnect or SQLBrowseConnect.
enum class ByoidHostPolicy {
  kAllow = 0,
  kDsnOnly = 1,
  kDisabled = 2,
};

inline std::string const kByoidPolicyKey = "BYOIDPolicy";
inline std::string const kByoidPolicyEnvVar =
    "GOOGLE_BIGQUERY_ODBC_BYOID_POLICY";

// Parses a BYOID host policy string (case-insensitive): "allow" (or empty),
// "dsn_only", or "disabled". Unrecognized values fail closed to kDisabled.
ByoidHostPolicy ParseByoidHostPolicy(std::string_view value);

// Reads BYOIDPolicy from the [Driver] section of a parsed config object.
ByoidHostPolicy GetByoidHostPolicyFromSections(Sections const& sections);

#ifndef _WIN32
// Resolves the most restrictive BYOID host policy across the provided INI
// config file paths and an optional environment variable value.
ByoidHostPolicy ResolveByoidHostPolicy(
    std::vector<std::string> const& config_paths,
    std::optional<std::string> const& env_value);
#else
struct RegistryPolicyLocation {
  std::string registry_key;
  HKEY root_hive;
  REGSAM sam_desired;
};

ByoidHostPolicy ReadByoidHostPolicyFromRegistry(std::string const& registry_key,
                                                HKEY root_hive,
                                                REGSAM sam_desired);

// Resolves the most restrictive BYOID host policy across the provided Windows
// registry locations and an optional environment variable value.
ByoidHostPolicy ResolveWindowsByoidHostPolicy(
    std::vector<RegistryPolicyLocation> const& locations,
    std::optional<std::string> const& env_value);
#endif  // !_WIN32

// Returns the active out-of-band host BYOID policy, combining host config
// (googlebigqueryodbc.ini / HKLM Registry) and
// GOOGLE_BIGQUERY_ODBC_BYOID_POLICY using most-restrictive precedence so
// lower-privilege overrides cannot weaken an administrator lockdown.
ByoidHostPolicy GetByoidHostPolicy();

// Returns true if an uppercased connection attribute key is a BYOID_* property.
bool IsByoidAttributeKey(std::string_view upper_key);

// Returns true if an OAuthMechanism attribute value parses as
// OauthMechanism::kExternalUser (4), matching CreateAuth's stoi semantics.
bool IsExternalAuthMechanismValue(std::string_view value);

// Returns true if the connection string or merged effective section uses
// External Account / BYOID authentication (OAuthMechanism=4) or passes any
// non-empty BYOID_* attribute in the connection string, indicating that host
// BYOID policy evaluation is required.
bool RequiresByoidHostPolicyCheck(Section const& conn_str_upper_params,
                                  Section const& effective_upper_section);

// Enforces the host BYOID policy against connection-string attributes and the
// merged effective DSN/connection section. Fails with SQLSTATE HY000 if
// disallowed.
odbc_internal::StatusRecord ValidateByoidHostPolicy(
    Section const& conn_str_upper_params,
    Section const& effective_upper_section, std::string const& dsn_name,
    ByoidHostPolicy policy);

// Parses a DriverForm OAuth mechanism display name (e.g. "External Account
// Authentication") into its OauthMechanism enum value.
std::optional<google::cloud::odbc_bigquery_client_interface::OauthMechanism>
ParseDriverFormOAuthMechanism(std::string_view value);

// Maps DriverForm OAuth mechanism display names (e.g. "External Account
// Authentication") to their numeric OAuthMechanism codes ("0", "1", "3", "4");
// returns `value` unchanged if it is not one of the known display names.
std::string NormalizeDriverFormOAuthMechanism(std::string_view value);

// Computes the effective non-DSN / prompt-override attribute map for
// HandleDriverPrompt BYOID host-policy validation by combining
// connection-string attributes with prompt inputs that are DSN-less or differ
// from the stored DSN configuration.
Section BuildDriverPromptPolicyOverrides(
    Section const& conn_str_upper_params, Section const& prompt_upper_section,
    Section const* stored_dsn_upper_section);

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
    if (std::isdigit(static_cast<unsigned char>(ch))) {
      ++digit_count;
    }
  }
  return digit_count;
}

// Clamps `value` to the maximum value representable by signed ODBC length
// type `TargetInt`.
template <typename TargetInt>
inline TargetInt SaturatingLength(size_t value) {
  static_assert(std::is_integral_v<TargetInt> && std::is_signed_v<TargetInt>,
                "ODBC length target must be a signed integral type");
  constexpr auto kMax =
      static_cast<size_t>(std::numeric_limits<TargetInt>::max());
  return static_cast<TargetInt>(std::min<size_t>(value, kMax));
}

// Returns the number of `CharT` code units before the first NUL terminator,
// scanning at most `max_units` code units.
template <typename CharT>
inline size_t BoundedCharLength(void const* ptr, size_t max_units) {
  auto const* p = reinterpret_cast<CharT const*>(ptr);
  size_t len = 0;
  while (len < max_units && p[len] != CharT{0}) {
    ++len;
  }
  return len;
}

// Validates an ODBC input string length (must be >= 0 or SQL_NTS).
odbc_internal::StatusRecord ValidateInputStringLength(
    SQLSMALLINT str_len,
    std::string_view err_msg = "Invalid string or buffer length");

// Validates input string length and output buffer length for connection string
// APIs (SQLDriverConnect / SQLBrowseConnect).
odbc_internal::StatusRecord ValidateConnectionStringBuffers(
    SQLSMALLINT in_conn_str_len, SQLSMALLINT out_conn_str_buflen);

odbc_internal::StatusRecord PopulateOutputConnectionString(
    SQLCHAR* out_conn_str, SQLSMALLINT out_conn_str_buflen,
    SQLSMALLINT* out_conn_str_len, std::string& conn_string,
    bool is_conn_str_empty = true);

std::string Base64Encode(uint8_t const* data, size_t length);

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

std::string ExtractPscReadApiEndpoint(std::string_view psc);

bool IsGoogleApisEndpoint(std::string_view endpoint);

std::string TranslateOdbcEscapeSequences(std::string const& sql);
}  // namespace google::cloud::odbc_bq_driver_internal

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_UTILS_H
