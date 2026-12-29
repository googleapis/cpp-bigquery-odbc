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

#ifndef _WIN32
#include <sys/stat.h>
#include <cerrno>
#include <iconv.h>
#endif  // !_WIN32

#include "google/cloud/odbc/bq_client_interface/odbc_authentication.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/internal/getenv.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <random>
#include <set>
#include <sstream>
#include <string>
#ifdef _WIN32
#include <cstdlib>
#include <limits>
#include <uxtheme.h>                 // Required for SetWindowTheme
#pragma comment(lib, "UxTheme.lib")  // Link UxTheme.lib
HINSTANCE g_hDllInstance = NULL;
#endif
#include <filesystem>
namespace fs = std::filesystem;

namespace google::cloud::odbc_bq_driver_internal {
bool g_suppress_dropdown = false;
using ::google::cloud::odbc_internal::SQLStates;
using ::google::cloud::odbc_internal::StatusRecord;
using ::google::cloud::odbc_internal::StatusRecordOr;
#if defined(_WIN32)
WireEncoding GetEffectiveWireEncoding() { return WireEncoding::kUtf16Le; }

size_t WireWcharSize() { return sizeof(SQLWCHAR); }

void SetWcharEncodingFromConfig(std::string const&) {
  // No-op on Windows: SQLWCHAR is always 2-byte UTF-16LE.
}
#else
namespace {
std::atomic<WireEncoding> g_wire_encoding{WireEncoding::kDefault};
}  // namespace

WireEncoding GetEffectiveWireEncoding() {
  auto configured = g_wire_encoding.load(std::memory_order_relaxed);
  if (configured != WireEncoding::kDefault) {
    return configured;
  }
  // Default is based on compile-time SQLWCHAR size
  return (sizeof(SQLWCHAR) == 2) ? WireEncoding::kUtf16Le
                                 : WireEncoding::kUtf32Le;
}

size_t WireWcharSize() {
  switch (GetEffectiveWireEncoding()) {
    case WireEncoding::kUtf32Le:
    case WireEncoding::kDefault:
      return 4;
    case WireEncoding::kUtf16Le:
      return 2;
    case WireEncoding::kUtf8:
      return 1;
  }
  return sizeof(SQLWCHAR);
}

void SetWcharEncodingFromConfig(std::string const& value) {
  if (value == "UTF-8" || value == "UTF8") {
    g_wire_encoding.store(WireEncoding::kUtf8, std::memory_order_relaxed);
  } else if (value == "UTF-16LE" || value == "UTF16LE" || value == "UTF-16") {
    g_wire_encoding.store(WireEncoding::kUtf16Le, std::memory_order_relaxed);
  } else if (value == "UTF-32LE" || value == "UTF32LE" || value == "UTF-32" ||
             value == "UCS-4LE") {
    g_wire_encoding.store(WireEncoding::kUtf32Le, std::memory_order_relaxed);
  } else if (value.empty() || value == "default") {
    g_wire_encoding.store(WireEncoding::kDefault, std::memory_order_relaxed);
  }
}
#endif

#ifdef _WIN32
using google::cloud::odbc_bigquery_client_interface::OauthMechanism;
static std::string const kOAuthMechanism = "OAuthMechanism";
static std::string const kKeyFilePath = "KeyFilePath";
static std::string const kRefreshToken = "RefreshToken";
static std::string const kClientId = "ClientId";
static std::string const kClientSecret = "ClientSecret";
static std::string const kUseDefaultClientCredentials =
    "UseDefaultClientCredentials";
#endif

#ifdef __APPLE__
std::string const kFromCode = "UTF-32LE";
#else
std::string const kFromCode = "WCHAR_T";
#endif

constexpr char kRandomIdChars[] =
    "abcdefghijklmnopqrstuvwxyz"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "0123456789-_";

std::string GenerateRandomId(int length) {
  std::random_device rd;
  std::mt19937_64 gen(rd());
  std::uniform_int_distribution<std::size_t> distrib(
      0, sizeof(kRandomIdChars) - 2);  // -2 because of null terminator

  std::string id(length, ' ');
  for (int i = 0; i < length; ++i) {
    id[i] = kRandomIdChars[distrib(gen)];
  }
  return id;
}

std::string GetDefaultPemFile() {
  fs::path base;
#ifdef WIN32
  HMODULE hm = nullptr;

  if (!GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCSTR>(&GetDefaultPemFile), &hm)) {
    return {};
  }

  char path[MAX_PATH];
  if (GetModuleFileNameA(hm, path, MAX_PATH) == 0) {
    return {};
  }

  base = fs::path(path).parent_path();

  return (base / "assets" / "roots.pem").string();
#else
  Dl_info info;
  if (dladdr(reinterpret_cast<void*>(&GetDefaultPemFile), &info) == 0) {
    return {};
  }

  base = fs::path(info.dli_fname).parent_path();
  return (base / "roots.pem").string();
#endif /* WIN32 */
}

std::string GenerateTableId() {
  auto now = std::chrono::system_clock::now();
  auto epoch_time =
      std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch())
          .count();
  std::string time_str = std::to_string(epoch_time);
  std::string random_id = GenerateRandomId(6);
  std::string table_id = time_str + "_" + random_id;
  return table_id;
}

std::wstring SQLWcharToWstring(const SQLWCHAR* in_str) {
  if (!in_str) return {};
#ifdef _WIN32
  return std::wstring(reinterpret_cast<wchar_t const*>(in_str));
#else
  std::wstring result;
  while (*in_str) {
    result.push_back(static_cast<wchar_t>(*in_str));
    ++in_str;
  }
  return result;
#endif /* _WIN32 */
}

StatusRecord DoubleStrToInt(std::string& double_str) {
  std::istringstream iss(double_str);
  int64_t int_value;
  iss >> int_value;
  if (iss.fail()) {
    LOG(ERROR) << "DoubleStrToInt:: Not a valid floating point value: "
               << double_str;
    return StatusRecord{SQLStates::k_HY000(),
                        "Internal error: Not a valid floating point value"};
  }
  double_str = std::to_string(int_value);
  return StatusRecord::Ok();
}

size_t NormalizeBufferSize(int size, size_t max_size) {
  size_t normalized = static_cast<size_t>(std::abs(size)) % max_size;
  return std::max<size_t>(1, normalized);
}

size_t BufferSizeForType(SQLSMALLINT type, size_t requested) {
  size_t minimum_size = 1;
  switch (type) {
    case SQL_C_BIT:
    case SQL_C_TINYINT:
    case SQL_C_STINYINT:
    case SQL_C_UTINYINT:
      minimum_size = sizeof(SQLCHAR);
      break;
    case SQL_C_SHORT:
    case SQL_C_SSHORT:
    case SQL_C_USHORT:
      minimum_size = sizeof(SQLSMALLINT);
      break;
    case SQL_C_LONG:
    case SQL_C_SLONG:
    case SQL_C_ULONG:
      minimum_size = sizeof(SQLINTEGER);
      break;
    case SQL_C_DOUBLE:
      minimum_size = sizeof(SQLDOUBLE);
      break;
    case SQL_C_FLOAT:
      minimum_size = sizeof(SQLREAL);
      break;
    case SQL_C_TYPE_DATE:
      minimum_size = sizeof(SQL_DATE_STRUCT);
      break;
    case SQL_C_TYPE_TIME:
      minimum_size = sizeof(SQL_TIME_STRUCT);
      break;
    case SQL_C_TYPE_TIMESTAMP:
      minimum_size = sizeof(SQL_TIMESTAMP_STRUCT);
      break;
    case SQL_C_WCHAR:
      minimum_size = WireWcharSize();
      break;
    case SQL_C_SBIGINT:
      minimum_size = sizeof(SQLBIGINT);
      break;
    case SQL_C_UBIGINT:
      minimum_size = sizeof(SQLUBIGINT);
      break;
    case SQL_C_NUMERIC:
      minimum_size = sizeof(SQL_NUMERIC_STRUCT);
      break;
    case SQL_C_INTERVAL_YEAR:
    case SQL_C_INTERVAL_MONTH:
    case SQL_C_INTERVAL_YEAR_TO_MONTH:
    case SQL_C_INTERVAL_DAY:
    case SQL_C_INTERVAL_HOUR:
    case SQL_C_INTERVAL_MINUTE:
    case SQL_C_INTERVAL_SECOND:
    case SQL_C_INTERVAL_DAY_TO_HOUR:
    case SQL_C_INTERVAL_DAY_TO_MINUTE:
    case SQL_C_INTERVAL_DAY_TO_SECOND:
    case SQL_C_INTERVAL_HOUR_TO_MINUTE:
    case SQL_C_INTERVAL_HOUR_TO_SECOND:
    case SQL_C_INTERVAL_MINUTE_TO_SECOND:
      minimum_size = sizeof(SQL_INTERVAL_STRUCT);
      break;
    default:
      break;
  }
  return std::max(requested, minimum_size);
}

SQLLEN GetElemSize(SQLSMALLINT target_c_type, SQLLEN app_buffer_len) {
  switch (target_c_type) {
    case SQL_C_CHAR:
    case SQL_C_WCHAR:
    case SQL_C_BINARY:
      return app_buffer_len;
    case SQL_C_SSHORT:
    case SQL_C_SHORT:
      return sizeof(SQLSMALLINT);
    case SQL_C_USHORT:
      return sizeof(SQLUSMALLINT);
    case SQL_C_SLONG:
    case SQL_C_LONG:
      return sizeof(SQLINTEGER);
    case SQL_C_ULONG:
      return sizeof(SQLUINTEGER);
    case SQL_C_FLOAT:
      return sizeof(SQLREAL);
    case SQL_C_DOUBLE:
      return sizeof(SQLDOUBLE);
    case SQL_C_BIT:
      return sizeof(SQLCHAR);
    case SQL_C_STINYINT:
    case SQL_C_TINYINT:
      return sizeof(SQLSCHAR);
    case SQL_C_UTINYINT:
      return sizeof(SQLCHAR);
    case SQL_C_SBIGINT:
      return sizeof(SQLBIGINT);
    case SQL_C_UBIGINT:
      return sizeof(SQLUBIGINT);
    case SQL_C_NUMERIC:
      return sizeof(SQL_NUMERIC_STRUCT);
    case SQL_C_TYPE_DATE:
      return sizeof(SQL_DATE_STRUCT);
    case SQL_C_TYPE_TIME:
      return sizeof(SQL_TIME_STRUCT);
    case SQL_C_TYPE_TIMESTAMP:
      return sizeof(SQL_TIMESTAMP_STRUCT);
    case SQL_C_INTERVAL_YEAR:
    case SQL_C_INTERVAL_MONTH:
    case SQL_C_INTERVAL_YEAR_TO_MONTH:
    case SQL_C_INTERVAL_DAY:
    case SQL_C_INTERVAL_HOUR:
    case SQL_C_INTERVAL_MINUTE:
    case SQL_C_INTERVAL_SECOND:
    case SQL_C_INTERVAL_DAY_TO_HOUR:
    case SQL_C_INTERVAL_DAY_TO_MINUTE:
    case SQL_C_INTERVAL_DAY_TO_SECOND:
    case SQL_C_INTERVAL_HOUR_TO_MINUTE:
    case SQL_C_INTERVAL_HOUR_TO_SECOND:
    case SQL_C_INTERVAL_MINUTE_TO_SECOND:
      return sizeof(SQL_INTERVAL_STRUCT);
    case SQL_C_GUID:
      return sizeof(SQLGUID);
    default:
      return app_buffer_len;
  }
}

std::vector<std::string> Split(std::string const& s,
                               std::string const& delimiter, int limit) {
  int start_ind = 0;
  int end_ind;
  int len_del = delimiter.length();
  std::string split;
  std::vector<std::string> splits;

  while ((end_ind = s.find(delimiter, start_ind)) != std::string::npos &&
         --limit) {
    split = s.substr(start_ind, end_ind - start_ind);
    start_ind = end_ind + len_del;
    splits.push_back(split);
  }

  splits.push_back(s.substr(start_ind));
  return splits;
}

std::string Join(std::vector<std::string> v, std::string const& separator,
                 int start_ind) {
  if (v.empty() || start_ind >= v.size()) {
    return "";
  }
  if (start_ind < 0) {
    start_ind = 0;
  }
  std::string joined;
  for (; start_ind < v.size() - 1; start_ind++) {
    joined.append(v[start_ind]);
    joined.append(separator);
  }
  joined.append(v[v.size() - 1]);
  return joined;
}

#ifdef _WIN32

namespace {
struct ScopedRegKey {
  HKEY handle = nullptr;
  explicit ScopedRegKey(HKEY h) : handle(h) {}
  ~ScopedRegKey() {
    if (handle != nullptr) {
      RegCloseKey(handle);
    }
  }
  ScopedRegKey(ScopedRegKey const&) = delete;
  ScopedRegKey& operator=(ScopedRegKey const&) = delete;
};
}  // namespace

StatusRecordOr<std::shared_ptr<Section>> GetSectionWin(
    std::string const& registry_key, HKEY root_hive, bool log_error) {
  Section section;
  HKEY raw_key_handle = nullptr;
  LONG status = RegOpenKeyEx(root_hive, LPCSTR(registry_key.c_str()), 0,
                             KEY_READ, &raw_key_handle);
  if (status != ERROR_SUCCESS) {
    std::string msg = "Can't open registry key with path: ";
    msg.append(registry_key);
    if (log_error) {
      LOG(ERROR) << "GetSectionWin::RegOpenKeyEx:: " << msg;
    }
    return StatusRecord{SQLStates::k_HY000(), msg};
  }
  ScopedRegKey key_handle(raw_key_handle);

  DWORD num_values = 0;
  status = RegQueryInfoKey(key_handle.handle, NULL, NULL, NULL, NULL, NULL,
                           NULL, &num_values, NULL, NULL, NULL, NULL);
  if (status != ERROR_SUCCESS) {
    std::string msg = "RegQueryInfoKey failed for registry key: ";
    msg.append(registry_key);
    if (log_error) {
      LOG(ERROR) << "GetSectionWin::RegQueryInfoKey:: " << msg;
    }
    return StatusRecord{SQLStates::k_HY000(), msg};
  }

  BYTE buffer[kMaxValueNameLen];
  TCHAR property_name[kMaxValueNameLen];

  for (DWORD i = 0; i < num_values; ++i) {
    DWORD buffer_len = kMaxValueNameLen;
    DWORD data_len = sizeof(buffer);
    property_name[0] = '\0';
    LONG enum_status = RegEnumValue(key_handle.handle, i, property_name,
                                    &buffer_len, NULL, NULL, NULL, NULL);
    if (enum_status == ERROR_SUCCESS) {
      buffer[0] = '\0';
      LONG query_status = RegQueryValueEx(key_handle.handle, property_name, 0,
                                          NULL, buffer, &data_len);
      if (query_status == ERROR_SUCCESS) {
        std::string value(reinterpret_cast<char*>(buffer), data_len);
        value.erase(std::find(value.begin(), value.end(), '\0'), value.end());
        std::string property(property_name, buffer_len);
        section[property] = value;
      }
    }
  }
  return std::make_shared<Section>(section);
}

StatusRecordOr<std::shared_ptr<Section>> GetDsnSectionWin(
    std::string const& dsn_name, std::string const& user_base_path,
    std::string const& system_base_path, HKEY user_hive, HKEY system_hive) {
  if (dsn_name.empty()) {
    return StatusRecord{SQLStates::k_HY000(), "DSN name cannot be empty"};
  }
  std::string user_key = user_base_path + "\\" + dsn_name;
  // 1. Try user_hive (User DSN) first, without logging error if absent.
  auto user_section = GetSectionWin(user_key, user_hive, /*log_error=*/false);
  if (user_section.Ok()) {
    return user_section;
  }
  // 2. Fall back to system_hive (System DSN).
  std::string system_key = system_base_path + "\\" + dsn_name;
  return GetSectionWin(system_key, system_hive, /*log_error=*/true);
}

StatusRecordOr<std::shared_ptr<Section>> GetDsnSection(
    std::string const& dsn_name) {
  return GetDsnSectionWin(dsn_name);
}

StatusRecordOr<std::shared_ptr<Sections>> ParseConfig(
    std::string const& registry_key, HKEY root_hive) {
  HKEY raw_key_handle = nullptr;
  LONG status = RegOpenKeyEx(root_hive, LPCSTR(registry_key.c_str()), 0,
                             KEY_READ, &raw_key_handle);
  if (status != ERROR_SUCCESS) {
    return std::make_shared<Sections>();
  }
  ScopedRegKey key_handle(raw_key_handle);

  TCHAR subkey_name[kMaxKeyLength];
  DWORD name_len = 0;
  DWORD num_sub_keys = 0;

  status = RegQueryInfoKey(key_handle.handle, NULL, NULL, NULL, &num_sub_keys,
                           NULL, NULL, NULL, NULL, NULL, NULL, NULL);

  if (status != ERROR_SUCCESS) {
    std::string msg = "RegQueryInfoKey failed with error code: ";
    msg.append(registry_key);
    LOG(ERROR) << "ParseConfig::RegQueryInfoKey:: " << msg;
    return StatusRecord{SQLStates::k_HY000(), msg};
  }

  Sections sections;
  // List all the sections
  for (DWORD i = 0; i < num_sub_keys; ++i) {
    name_len = kMaxKeyLength;
    status = RegEnumKeyEx(key_handle.handle, i, subkey_name, &name_len, NULL,
                          NULL, NULL, NULL);
    if (status == ERROR_SUCCESS) {
      std::string const subkey(subkey_name, name_len);
      auto get_sections_response_status =
          GetSectionWin(registry_key + "\\" + subkey, root_hive);
      if (!get_sections_response_status) {
        LOG(ERROR) << "ParseConfig::GetSectionWin:: "
                   << get_sections_response_status.GetStatusRecord().message;
        return get_sections_response_status.GetStatusRecord();
      }
      auto get_sections_response = *get_sections_response_status;
      sections[subkey] = *get_sections_response;
    }
  }
  return std::make_shared<Sections>(sections);
}

// Helper function to create a static label
HWND CreateLabel(HWND parent, char const* text, int x, int y, int width,
                 int height, int id) {
  return CreateWindowEx(0, "STATIC", text,
                        WS_VISIBLE | WS_CHILD | SS_LEFT | SS_NOTIFY, x, y,
                        width, height, parent, (HMENU)id, g_hDllInstance, NULL);
}

// Helper function to create an edit box
HWND CreateEditBox(HWND parent, int x, int y, int width, int height, int id) {
  return CreateWindowEx(
      0, "EDIT", "",
      WS_TABSTOP | WS_VISIBLE | WS_CHILD | WS_BORDER | ES_LEFT | ES_AUTOHSCROLL,
      x, y, width, height, parent, (HMENU)id, g_hDllInstance, NULL);
}

HWND CreateScrollableEditBox(HWND parent, int x, int y, int width, int height,
                             int id) {
  HWND hwndEdit = CreateWindowEx(
      0, "EDIT", "",
      WS_TABSTOP | WS_VISIBLE | WS_CHILD | WS_BORDER | ES_LEFT | ES_MULTILINE |
          ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL,
      x, y, width, height, parent, (HMENU)id, g_hDllInstance, NULL);

  // Attach the input subclass to handle VK_TAB and VK_ESCAPE
  if (hwndEdit) {
    SetWindowSubclass(hwndEdit, InputSubclassProc, 1, 0);
  }

  return hwndEdit;
}

// Helper function to create a combo box (dropdown)
HWND CreateComboBox(HWND parent, int x, int y, int width, int height, int id) {
  HWND hwndCombo = CreateWindowEx(
      0, "COMBOBOX", "",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_LEFT |
          ES_MULTILINE | ES_AUTOHSCROLL | ES_AUTOVSCROLL | CBS_DROPDOWN |
          CBS_HASSTRINGS,
      x, y, width, height, parent, (HMENU)id, g_hDllInstance, NULL);

  return hwndCombo;
}

std::optional<std::string> GetComboBoxItemText(HWND h_combo, int index) {
  if (h_combo == nullptr || index < 0) {
    return std::nullopt;
  }
  LRESULT const len =
      SendMessage(h_combo, CB_GETLBTEXTLEN, static_cast<WPARAM>(index), 0);
  if (len == CB_ERR || len < 0) {
    return std::nullopt;
  }
  auto const expected_len = static_cast<size_t>(len);
  std::string text(expected_len + 1, '\0');
  LRESULT const copied =
      SendMessage(h_combo, CB_GETLBTEXT, static_cast<WPARAM>(index),
                  reinterpret_cast<LPARAM>(text.data()));
  if (copied == CB_ERR || copied < 0) {
    return std::nullopt;
  }
  text.resize(std::min(static_cast<size_t>(copied), expected_len));
  return text;
}

std::string GetWindowTextString(HWND hwnd) {
  if (hwnd == nullptr) {
    return {};
  }
  int const len = GetWindowTextLength(hwnd);
  if (len <= 0 || len == std::numeric_limits<int>::max()) {
    return {};
  }
  auto const expected_len = static_cast<size_t>(len);
  std::string text(expected_len + 1, '\0');
  int const copied = GetWindowText(hwnd, text.data(), len + 1);
  if (copied <= 0) {
    return {};
  }
  text.resize(std::min(static_cast<size_t>(copied), expected_len));
  return text;
}

HWND CreateButton(HWND parent, char const* text, int x, int y, int width,
                  int height, int id) {
  HWND hButton = CreateWindowEx(
      0, "BUTTON", text, WS_TABSTOP | WS_VISIBLE | WS_CHILD | BS_FLAT, x, y,
      width, height, parent, (HMENU)id, g_hDllInstance, NULL);

  // Disable Windows theme to remove any rounding
  if (hButton) {
    SetWindowTheme(hButton, L"", L"");
  }

  return hButton;
}

// Helper function to create a checkbox
HWND CreateCheckBox(HWND parent, char const* text, int x, int y, int width,
                    int height, int id) {
  return CreateWindowEx(
      0, "BUTTON", text, WS_TABSTOP | WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX,
      x, y, width, height, parent, (HMENU)id, g_hDllInstance, NULL);
}
// Helper function to create a group box
HWND CreateGroupBox(HWND parent, char const* text, int x, int y, int width,
                    int height, int id) {
  return CreateWindowEx(0, "BUTTON", text, WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                        x, y, width, height, parent, (HMENU)id, g_hDllInstance,
                        NULL);
}
HWND CreateNumericEditBox(HWND parent, char const* text, int x, int y,
                          int width, int height, int id) {
  HWND hEditBox = CreateWindowEx(
      WS_EX_CLIENTEDGE, "EDIT", text,
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER |
          ES_RIGHT,  // ES_NUMBER restricts input to numbers
      x, y, width, height, parent, (HMENU)id, g_hDllInstance, NULL);

  if (hEditBox) {
    SendMessage(hEditBox, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT),
                TRUE);
  }

  return hEditBox;
}
HWND CreateHyperlinkLabel(HWND parent, char const* text, int x, int y,
                          int width, int height, int id) {
  HWND h_hyperlink =
      CreateWindowEx(0, "STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOTIFY, x, y,
                     width, height, parent, (HMENU)id, g_hDllInstance, NULL);

  return h_hyperlink;
}
void ShowErrorWindow(HWND hwnd, std::string const message) {
  MessageBoxA(hwnd, message.c_str(), "DSN Configuration Error",
              MB_OK | MB_ICONWARNING);
}

extern "C" BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason,
                                 LPVOID lpReserved) {
  switch (ul_reason) {
    case DLL_PROCESS_ATTACH:
      g_hDllInstance = hModule;
      _putenv_s("GRPC_DNS_RESOLVER", "native");
      break;
  }
  return TRUE;
}

std::wstring GetModuleDirectory() {
  HMODULE hModule = NULL;

  if (!GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCSTR>(&GetModuleDirectory),
                         &hModule)) {
    return L"";
  }

  wchar_t dll_path[MAX_PATH];
  if (GetModuleFileNameW(hModule, dll_path, MAX_PATH) == 0) {
    return L"";
  }

  std::wstring path(dll_path);
  size_t pos = path.find_last_of(L"\\/");
  if (pos == std::wstring::npos) return L"";

  return path.substr(0, pos);  // directory only
}

void setWindowIcon(HWND hwnd) {
  std::wstring dir = GetModuleDirectory();
  if (dir.empty()) return;

  // Compose icon path (e.g., DLL directory + "\\assets\\bq.ico")
  std::wstring iconPath = dir + L"\\assets\\bq.ico";

  HICON hIcon = (HICON)LoadImageW(NULL, iconPath.c_str(), IMAGE_ICON, 32, 32,
                                  LR_LOADFROMFILE);

  if (!hIcon) {
    OutputDebugStringW(
        (L"Failed to load icon at: " + iconPath + L"\n").c_str());
    return;
  }
  SendMessage(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
  SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
}
std::string GetRootsPemPath() {
  std::wstring dir = GetModuleDirectory();
  if (dir.empty()) return "";

  std::wstring full_wpath = dir + L"\\assets\\roots.pem";

  int size_needed = WideCharToMultiByte(CP_UTF8, 0, full_wpath.c_str(), -1,
                                        nullptr, 0, nullptr, nullptr);

  std::string utf8_path(size_needed, 0);
  WideCharToMultiByte(CP_UTF8, 0, full_wpath.c_str(), -1, &utf8_path[0],
                      size_needed, nullptr, nullptr);

  if (!utf8_path.empty() && utf8_path.back() == '\0') {
    utf8_path.pop_back();
  }

  return utf8_path;
}

LRESULT CALLBACK InputSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                   LPARAM l_param, UINT_PTR sub_id,
                                   DWORD_PTR ref_data) {
  if (msg == WM_KEYDOWN) {
    if (w_param == VK_ESCAPE) {
      SendMessage(GetParent(hwnd), WM_CLOSE, 0, 0);  // Close the parent dialog
      return 0;                                      // Mark message as handled
    } else if (w_param == VK_TAB) {
      // Move focus to next or previous control
      BOOL shiftPressed = (GetKeyState(VK_SHIFT) & 0x8000);
      HWND next = GetNextDlgTabItem(GetParent(hwnd), hwnd, shiftPressed);
      if (next) SetFocus(next);
      return 0;  // Mark as handled to prevent tab character insertion
    }
  }
  return DefSubclassProc(hwnd, msg, w_param, l_param);
}

LRESULT CALLBACK EditBlockSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                       LPARAM l_param, UINT_PTR sub_id,
                                       DWORD_PTR ref_data) {
  switch (msg) {
    case WM_CHAR:  // block character input
    case WM_PASTE:
    case WM_CUT:
      return 0;  // block typing and clipboard actions
  }
  return DefSubclassProc(hwnd, msg, w_param, l_param);
}

LRESULT CALLBACK ComboBoxSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                      LPARAM l_param, UINT_PTR sub_id,
                                      DWORD_PTR ref_data) {
  if (msg == WM_CTLCOLORLISTBOX) {
    if (g_suppress_dropdown) {
      SendMessage(hwnd, CB_SHOWDROPDOWN, FALSE, 0);
      return (LRESULT)GetStockObject(WHITE_BRUSH);
    }
  }
  if (msg == WM_KEYDOWN) {
    if (w_param == VK_ESCAPE) {
      SendMessage(GetParent(hwnd), WM_CLOSE, 0, 0);
      return 0;
    } else if (w_param == VK_RETURN) {
      HWND h_ok = GetDlgItem(GetParent(hwnd), IDOK);
      if (h_ok) SendMessage(GetParent(hwnd), WM_COMMAND, IDOK, (LPARAM)h_ok);
      return 0;
    }
  }
  return DefSubclassProc(hwnd, msg, w_param, l_param);
}

LRESULT CALLBACK CheckboxSubclassProc(HWND hwnd, UINT msg, WPARAM w_param,
                                      LPARAM l_param, UINT_PTR sub_id,
                                      DWORD_PTR ref_data) {
  if (msg == WM_KEYDOWN && w_param == VK_ESCAPE) {
    SendMessage(GetParent(hwnd), WM_CLOSE, 0, 0);
    return 0;
  }
  return DefSubclassProc(hwnd, msg, w_param, l_param);
}

#else

namespace {

Sections ParseSectionsFromStream(std::istream& is) {
  Sections sections;
  std::string line;
  std::string current_section_name;
  while (std::getline(is, line)) {
    Trim(line);
    if (line.empty() || line.at(0) == ';' || line.at(0) == '#') {
      // Blank lines and comment lines are ignored.
    } else if (line.at(0) == '[' && line.back() == ']') {
      // Section line.
      line.erase(0, 1);
      line.pop_back();
      Trim(line);
      current_section_name = line;
    } else {
      // Property line.
      size_t pos = line.find_first_of('=');
      std::string property = line.substr(0, pos);
      Trim(property);
      std::string value;
      if (pos != std::string::npos) {
        value = line.substr(pos + 1);
        Trim(value);
      }
      if (!current_section_name.empty()) {
        sections[current_section_name][property] = value;
      }
    }
  }
  return sections;
}

ByoidHostPolicy ReadByoidHostPolicyFromIniFile(std::string const& file_path) {
  struct stat st {};
  if (stat(file_path.c_str(), &st) != 0) {
    int const err = errno;
    if (err == ENOENT || err == ENOTDIR) {
      return ByoidHostPolicy::kAllow;
    }
    LOG(ERROR) << "ReadByoidHostPolicyFromIniFile:: Failed to stat '"
               << file_path << "' (errno=" << err
               << "); failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }
  if (S_ISDIR(st.st_mode)) {
    LOG(ERROR) << "ReadByoidHostPolicyFromIniFile:: Path '" << file_path
               << "' is a directory; failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }

  errno = 0;
  std::ifstream is(file_path);
  if (!is.is_open()) {
    int const err = errno;
    if (err == ENOENT || err == ENOTDIR) {
      return ByoidHostPolicy::kAllow;
    }
    LOG(ERROR) << "ReadByoidHostPolicyFromIniFile:: Failed to open '"
               << file_path << "' (errno=" << err
               << "); failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }

  Sections const sections = ParseSectionsFromStream(is);
  if (is.bad() || (!is.eof() && is.fail())) {
    LOG(ERROR) << "ReadByoidHostPolicyFromIniFile:: Failed while reading '"
               << file_path << "'; failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }
  return GetByoidHostPolicyFromSections(sections);
}

}  // namespace

StatusRecordOr<std::shared_ptr<Sections>> ParseConfig(
    std::string const& file_path) {
  struct stat st {};
  if (stat(file_path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
    LOG(WARNING) << "ParseConfig:: Path '" << file_path
                 << "' is a directory; returning empty configuration";
    return std::make_shared<Sections>();
  }
  std::ifstream is(file_path);
  is.exceptions(std::ios::badbit);  // Minimal error handling
  if (is.is_open()) {
    return std::make_shared<Sections>(ParseSectionsFromStream(is));
  }
  return std::make_shared<Sections>();
}

#endif  //_WIN32

namespace {

// Finds the matching unescaped closing brace '}' for the opening brace at
// `open_brace_pos`, treating doubled "}}" as an escaped literal '}'.
// Returns std::string::npos if no unescaped closing brace is found.
std::size_t FindClosingBrace(std::string const& str,
                             std::size_t open_brace_pos) {
  std::size_t i = open_brace_pos + 1;
  while (i < str.size()) {
    if (str[i] == '}') {
      if (i + 1 < str.size() && str[i + 1] == '}') {
        i += 2;
        continue;
      }
      return i;
    }
    ++i;
  }
  return std::string::npos;
}

// Unescapes doubled "}}" sequences to a single '}' within
// str[begin_pos, end_pos).
std::string UnescapeBracedValue(std::string const& str, std::size_t begin_pos,
                                std::size_t end_pos) {
  std::string out;
  out.reserve(end_pos - begin_pos);
  std::size_t i = begin_pos;
  while (i < end_pos) {
    if (str[i] == '}' && i + 1 < end_pos && str[i + 1] == '}') {
      out.push_back('}');
      i += 2;
    } else {
      out.push_back(str[i]);
      ++i;
    }
  }
  return out;
}

// Known JSON-valued attributes that historically accept raw JSON wrapped in a
// single pair of outer braces without ODBC "}}" escaping (e.g.,
// BYOID_CREDENTIALSOURCE={{"file":"..."}}).
bool IsLegacyJsonAttribute(std::string const& upper_field) {
  return upper_field == "BYOID_CREDENTIALSOURCE";
}

}  // namespace

bool IsSensitiveConnectionAttribute(std::string_view key) {
  std::string_view const trimmed = absl::StripAsciiWhitespace(key);
  return absl::EqualsIgnoreCase(trimmed, "PWD") ||
         absl::EqualsIgnoreCase(trimmed, "PASSWORD") ||
         absl::EqualsIgnoreCase(trimmed, "PROXYPWD") ||
         absl::EqualsIgnoreCase(trimmed, "REFRESHTOKEN") ||
         absl::EqualsIgnoreCase(trimmed, "CLIENTSECRET") ||
         absl::EqualsIgnoreCase(trimmed, "BYOID_CREDENTIALSOURCE") ||
         absl::EndsWithIgnoreCase(trimmed, "_ENC");
}

std::string RedactConnectionAttribute(std::string_view key,
                                      std::string_view value) {
  if (IsSensitiveConnectionAttribute(key)) {
    return value.empty() ? std::string() : "****";
  }
  return std::string(value);
}

std::string RedactConnectionString(std::string_view conn_str) {
  std::string result;
  result.reserve(conn_str.size());
  std::size_t pos = 0;
  std::size_t const len = conn_str.size();

  while (pos < len) {
    // Scan up to '=' or ';' to locate the attribute key.
    std::size_t scan = pos;
    std::size_t eq_pos = std::string_view::npos;
    while (scan < len && conn_str[scan] != ';') {
      if (conn_str[scan] == '=' && eq_pos == std::string_view::npos) {
        eq_pos = scan;
        break;
      }
      ++scan;
    }

    if (eq_pos == std::string_view::npos) {
      std::string_view const segment = conn_str.substr(pos, scan - pos);
      if (absl::StripAsciiWhitespace(segment).empty()) {
        result.append(segment);
      } else {
        result.append("<invalid>");
      }
      if (scan < len) {
        result.push_back(';');
        pos = scan + 1;
      } else {
        break;
      }
      continue;
    }

    // Only scan braces for sensitive values. For other attributes, honor
    // ParseConnectionString's semicolon delimiter so a malformed brace
    // cannot hide a subsequent credential from redaction.
    std::string_view const key = conn_str.substr(pos, eq_pos - pos);
    std::size_t const val_start = eq_pos + 1;
    std::size_t val_scan = val_start;
    while (val_scan < len &&
           std::isspace(static_cast<unsigned char>(conn_str[val_scan])) != 0) {
      ++val_scan;
    }

    if (IsSensitiveConnectionAttribute(key) && val_scan < len &&
        conn_str[val_scan] == '{') {
      int brace_depth = 1;
      ++val_scan;
      while (val_scan < len && brace_depth > 0) {
        if (conn_str[val_scan] == '{') {
          ++brace_depth;
        } else if (conn_str[val_scan] == '}') {
          if (brace_depth == 1 && val_scan + 1 < len &&
              conn_str[val_scan + 1] == '}') {
            val_scan += 2;
            continue;
          }
          --brace_depth;
        }
        ++val_scan;
      }
    }

    while (val_scan < len && conn_str[val_scan] != ';') {
      ++val_scan;
    }

    std::string_view const value =
        conn_str.substr(val_start, val_scan - val_start);
    result.append(key);
    result.push_back('=');
    result.append(RedactConnectionAttribute(key, value));

    if (val_scan < len) {
      result.push_back(';');
      pos = val_scan + 1;
    } else {
      break;
    }
  }

  return result;
}

StatusRecordOr<Section> ParseConnectionString(std::string& str) {
  LOG(INFO) << "ParseConnectionString:: Received connection string: "
            << RedactConnectionString(str);
  Section section;
  std::set<std::string> seen_upper_keys;
  std::size_t const n = str.size();
  std::size_t pos = 0;

  while (pos < n) {
    while (pos < n && std::isspace(static_cast<unsigned char>(str[pos])) != 0) {
      ++pos;
    }
    if (pos >= n) {
      break;
    }
    if (str[pos] == ';') {
      ++pos;
      continue;
    }

    std::size_t const semi_pos = str.find(';', pos);
    std::size_t const eq_pos = str.find('=', pos);
    if (eq_pos == std::string::npos ||
        (semi_pos != std::string::npos && eq_pos > semi_pos)) {
      LOG(ERROR) << "ParseConnectionString:: Invalid connection string part.";
      return StatusRecord{SQLStates::k_HY000(), "Invalid Connection String"};
    }

    std::string field = str.substr(pos, eq_pos - pos);
    Trim(field);
    std::string upper_field = field;
    GetUpperStr(upper_field);

    std::size_t val_start = eq_pos + 1;
    while (val_start < n &&
           std::isspace(static_cast<unsigned char>(str[val_start])) != 0) {
      ++val_start;
    }

    std::string value;
    bool handled_braced = false;
    if (!IsLegacyJsonAttribute(upper_field) && val_start < n &&
        str[val_start] == '{') {
      std::size_t const closing_brace = FindClosingBrace(str, val_start);
      if (closing_brace == std::string::npos) {
        LOG(ERROR) << "ParseConnectionString:: Invalid connection string part.";
        return StatusRecord{SQLStates::k_HY000(), "Invalid Connection String"};
      }
      std::size_t after_close = closing_brace + 1;
      while (after_close < n &&
             std::isspace(static_cast<unsigned char>(str[after_close])) != 0) {
        ++after_close;
      }
      if (after_close < n && str[after_close] != ';') {
        LOG(ERROR) << "ParseConnectionString:: Invalid connection string part.";
        return StatusRecord{SQLStates::k_HY000(), "Invalid Connection String"};
      }
      value = UnescapeBracedValue(str, val_start + 1, closing_brace);
      pos = (after_close < n) ? after_close + 1 : n;
      handled_braced = true;
    }

    if (!handled_braced) {
      std::size_t const val_end =
          (semi_pos == std::string::npos) ? n : semi_pos;
      value = str.substr(val_start, val_end - val_start);
      Trim(value);
      // Remove enclosing curly braces if they exist (legacy JSON-valued
      // attributes such as BYOID_CREDENTIALSOURCE).
      if (value.size() >= 2 && value.front() == '{' && value.back() == '}') {
        value = value.substr(1, value.size() - 2);
      }
      pos = (semi_pos == std::string::npos) ? n : semi_pos + 1;
    }

    if (field.empty() || value.empty()) {
      continue;
    }
    if (seen_upper_keys.insert(upper_field).second) {
      section[field] = value;
    }
  }
  return section;
}

StatusRecordOr<Section> ParseConfigDsnAttributes(char const* attributes) {
  Section section;
  if (attributes == nullptr || *attributes == '\0') {
    return section;
  }

  std::set<std::string> seen_upper_keys;
  char const* cur = attributes;
  while (*cur != '\0') {
    std::string_view const entry(cur);
    cur += entry.size() + 1;

    std::size_t const eq_pos = entry.find('=');
    if (eq_pos == std::string_view::npos) {
      LOG(ERROR) << "ParseConfigDsnAttributes:: Invalid attribute entry: "
                    "missing '='";
      return StatusRecord{SQLStates::k_HY000(), "Invalid keyword-value pair"};
    }

    std::string_view const key_view =
        absl::StripAsciiWhitespace(entry.substr(0, eq_pos));
    if (key_view.empty()) {
      LOG(ERROR) << "ParseConfigDsnAttributes:: Invalid attribute entry: "
                    "empty keyword";
      return StatusRecord{SQLStates::k_HY000(), "Invalid keyword-value pair"};
    }

    std::string_view const val_view =
        absl::StripAsciiWhitespace(entry.substr(eq_pos + 1));
    if (val_view.empty()) {
      continue;
    }

    std::string upper_key = absl::AsciiStrToUpper(key_view);
    if (seen_upper_keys.insert(std::move(upper_key)).second) {
      section.emplace(std::string(key_view), std::string(val_view));
    }
  }

  return section;
}

std::string GetPathToOdbcIni() {
#ifdef _WIN32
  // 64-bit
  std::string path = "SOFTWARE\\ODBC\\ODBC.INI";
#ifndef _WIN64
  // 32-bit
  path = "SOFTWARE\\WOW6432Node\\ODBC\\ODBC.INI";
#endif  // _WIN64
  return path;
#else
  auto path = google::cloud::internal::GetEnv("ODBCINI");
  if (path) {
    return *path;
  }
  auto home = google::cloud::internal::GetEnv("HOME");
  if (home) {
    return *home + "/.odbc.ini";
  }
#endif  // _WIN32
  return "";
}

#ifndef _WIN32
std::string GetPathToSystemOdbcIni() {
  auto path = google::cloud::internal::GetEnv("ODBCSYSINI");
  if (path) {
    return *path + "/odbc.ini";
  }
  return "/etc/odbc.ini";
}

StatusRecordOr<std::shared_ptr<Section>> GetDsnSection(
    std::string const& dsn_name) {
  if (dsn_name.empty()) {
    return StatusRecord{SQLStates::k_HY000(), "DSN name cannot be empty"};
  }

  // 1. Check User DSN: $ODBCINI or ~/.odbc.ini
  std::string user_ini = GetPathToOdbcIni();
  if (!user_ini.empty()) {
    auto user_sections_status = ParseConfig(user_ini);
    if (user_sections_status.Ok()) {
      auto const& user_sections = *user_sections_status;
      auto it = user_sections->find(dsn_name);
      if (it != user_sections->end()) {
        return std::make_shared<Section>(it->second);
      }
    }
  }

  // 2. Check System DSN: $ODBCSYSINI/odbc.ini or /etc/odbc.ini
  std::string system_ini = GetPathToSystemOdbcIni();
  if (!system_ini.empty()) {
    auto sys_sections_status = ParseConfig(system_ini);
    if (sys_sections_status.Ok()) {
      auto const& sys_sections = *sys_sections_status;
      auto it = sys_sections->find(dsn_name);
      if (it != sys_sections->end()) {
        return std::make_shared<Section>(it->second);
      }
    }
  }

  return StatusRecord{SQLStates::k_IM002(),
                      "Data source name '" + dsn_name + "' not found"};
}
#endif  // !_WIN32

std::string GetOdbcTraceConfigPath() {
#ifndef _WIN32
  auto path = google::cloud::internal::GetEnv("GOOGLEBIGQUERYODBCINI");
  if (path) {
    return *path;
  }
  // Default to using ~ path directly
  return "/etc/googlebigqueryodbc.ini";
#else
  return k_trace_reg_path;
#endif  // _WIN32
}

ByoidHostPolicy ParseByoidHostPolicy(std::string_view value) {
  std::string_view const trimmed = absl::StripAsciiWhitespace(value);
  if (trimmed.empty() || absl::EqualsIgnoreCase(trimmed, "allow")) {
    return ByoidHostPolicy::kAllow;
  }
  if (absl::EqualsIgnoreCase(trimmed, "dsn_only")) {
    return ByoidHostPolicy::kDsnOnly;
  }
  if (absl::EqualsIgnoreCase(trimmed, "disabled")) {
    return ByoidHostPolicy::kDisabled;
  }
  LOG(ERROR) << "ParseByoidHostPolicy:: Unrecognized BYOIDPolicy value '"
             << trimmed << "'; failing closed to disabled";
  return ByoidHostPolicy::kDisabled;
}

ByoidHostPolicy GetByoidHostPolicyFromSections(Sections const& sections) {
  ByoidHostPolicy policy = ByoidHostPolicy::kAllow;
  for (auto const& [section_name, entries] : sections) {
    if (!absl::EqualsIgnoreCase(section_name, "Driver")) {
      continue;
    }
    for (auto const& [key, val] : entries) {
      if (absl::EqualsIgnoreCase(key, kByoidPolicyKey)) {
        policy = std::max(policy, ParseByoidHostPolicy(val));
      }
    }
  }
  return policy;
}

#ifndef _WIN32
ByoidHostPolicy ResolveByoidHostPolicy(
    std::vector<std::string> const& config_paths,
    std::optional<std::string> const& env_value) {
  ByoidHostPolicy policy = ByoidHostPolicy::kAllow;
  for (std::string const& path : config_paths) {
    if (path.empty()) {
      continue;
    }
    policy = std::max(policy, ReadByoidHostPolicyFromIniFile(path));
  }
  if (env_value && !env_value->empty()) {
    policy = std::max(policy, ParseByoidHostPolicy(*env_value));
  }
  return policy;
}
#else
namespace {
ByoidHostPolicy ReadByoidHostPolicyFromRegistry(std::string const& registry_key,
                                                HKEY root_hive,
                                                REGSAM sam_desired = KEY_READ) {
  HKEY raw_key_handle = nullptr;
  LONG status = RegOpenKeyEx(root_hive, LPCSTR(registry_key.c_str()), 0,
                             sam_desired, &raw_key_handle);
  if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
    return ByoidHostPolicy::kAllow;
  }
  if (status != ERROR_SUCCESS) {
    LOG(ERROR) << "ReadByoidHostPolicyFromRegistry:: Failed to open registry "
                  "key '"
               << registry_key << "' (error=" << status
               << "); failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }
  ScopedRegKey key_handle(raw_key_handle);

  DWORD value_type = 0;
  DWORD data_len = 0;
  status = RegQueryValueEx(key_handle.handle, LPCSTR(kByoidPolicyKey.c_str()),
                           nullptr, &value_type, nullptr, &data_len);
  if (status == ERROR_FILE_NOT_FOUND) {
    return ByoidHostPolicy::kAllow;
  }
  if (status != ERROR_SUCCESS) {
    LOG(ERROR) << "ReadByoidHostPolicyFromRegistry:: Failed to query '"
               << kByoidPolicyKey << "' in '" << registry_key
               << "' (error=" << status << "); failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }
  if (value_type != REG_SZ && value_type != REG_EXPAND_SZ) {
    LOG(ERROR) << "ReadByoidHostPolicyFromRegistry:: Unexpected registry value "
                  "type ("
               << value_type << ") for '" << kByoidPolicyKey
               << "'; failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }
  if (data_len == 0) {
    return ByoidHostPolicy::kAllow;
  }
  std::string buffer(data_len, '\0');
  status = RegQueryValueEx(key_handle.handle, LPCSTR(kByoidPolicyKey.c_str()),
                           nullptr, &value_type,
                           reinterpret_cast<LPBYTE>(buffer.data()), &data_len);
  if (status != ERROR_SUCCESS ||
      (value_type != REG_SZ && value_type != REG_EXPAND_SZ)) {
    LOG(ERROR) << "ReadByoidHostPolicyFromRegistry:: Failed to read '"
               << kByoidPolicyKey << "' in '" << registry_key
               << "' (error=" << status << "); failing closed to disabled";
    return ByoidHostPolicy::kDisabled;
  }
  buffer.resize(std::min(static_cast<std::size_t>(data_len), buffer.size()));
  auto nul_pos = buffer.find('\0');
  if (nul_pos != std::string::npos) {
    buffer.resize(nul_pos);
  }
  return ParseByoidHostPolicy(buffer);
}
}  // namespace
#endif  // !_WIN32

ByoidHostPolicy GetByoidHostPolicy() {
  auto env_val = google::cloud::internal::GetEnv(kByoidPolicyEnvVar.c_str());
  std::optional<std::string> env_opt;
  if (env_val) {
    env_opt = *env_val;
  }
#ifndef _WIN32
  std::vector<std::string> config_paths;
  constexpr char kSystemDriverIniPath[] = "/etc/googlebigqueryodbc.ini";
  config_paths.emplace_back(kSystemDriverIniPath);
  std::string trace_config_path = GetOdbcTraceConfigPath();
  if (!trace_config_path.empty() && trace_config_path != kSystemDriverIniPath) {
    config_paths.push_back(std::move(trace_config_path));
  }
  return ResolveByoidHostPolicy(config_paths, env_opt);
#else
  ByoidHostPolicy policy = ReadByoidHostPolicyFromRegistry(
      GetOdbcTraceConfigPath() + "\\Driver", HKEY_LOCAL_MACHINE, KEY_READ);
#ifndef _WIN64
  // On 64-bit Windows, 32-bit x86 processes only inspect WOW6432Node by
  // default. Also inspect the native 64-bit HKLM driver key so a host-wide
  // policy set there cannot be bypassed by 32-bit clients.
  policy =
      std::max(policy, ReadByoidHostPolicyFromRegistry(
                           R"(SOFTWARE\Google\ODBC Driver for BigQuery\Driver)",
                           HKEY_LOCAL_MACHINE, KEY_READ | KEY_WOW64_64KEY));
#endif  // !_WIN64
  if (env_opt && !env_opt->empty()) {
    policy = std::max(policy, ParseByoidHostPolicy(*env_opt));
  }
  return policy;
#endif  // !_WIN32
}

bool IsByoidAttributeKey(std::string_view upper_key) {
  return absl::StartsWith(upper_key, "BYOID_");
}

bool IsExternalAuthMechanismValue(std::string_view value) {
  if (value.empty()) {
    return false;
  }
  try {
    int parsed = std::stoi(std::string(value));
    return parsed ==
           static_cast<int>(google::cloud::odbc_bigquery_client_interface::
                                OauthMechanism::kExternalUser);
  } catch (std::exception const&) {
    return false;
  }
}

namespace {

bool SectionHasExternalAuth(Section const& section) {
  auto it = section.find("OAUTHMECHANISM");
  return it != section.end() && IsExternalAuthMechanismValue(it->second);
}

bool SectionHasByoidAttr(Section const& section) {
  return std::any_of(section.begin(), section.end(), [](auto const& entry) {
    return IsByoidAttributeKey(entry.first) && !entry.second.empty();
  });
}

bool SectionHasNonEmptyKey(Section const& section, std::string const& key) {
  auto it = section.find(key);
  return it != section.end() && !it->second.empty();
}

}  // namespace

bool RequiresByoidHostPolicyCheck(Section const& conn_str_upper_params,
                                  Section const& effective_upper_section) {
  return SectionHasExternalAuth(effective_upper_section) ||
         SectionHasExternalAuth(conn_str_upper_params) ||
         SectionHasByoidAttr(conn_str_upper_params);
}

StatusRecord ValidateByoidHostPolicy(Section const& conn_str_upper_params,
                                     Section const& effective_upper_section,
                                     std::string const& dsn_name,
                                     ByoidHostPolicy policy) {
  if (policy == ByoidHostPolicy::kAllow) {
    return StatusRecord::Ok();
  }

  bool const effective_is_external =
      SectionHasExternalAuth(effective_upper_section);
  bool const conn_str_sets_external =
      SectionHasExternalAuth(conn_str_upper_params);
  bool const conn_str_sets_byoid = SectionHasByoidAttr(conn_str_upper_params);

  if (policy == ByoidHostPolicy::kDisabled) {
    if (effective_is_external || conn_str_sets_external ||
        conn_str_sets_byoid) {
      LOG(ERROR) << "ValidateByoidHostPolicy:: External account / BYOID "
                    "authentication is disabled by host administrator policy";
      return StatusRecord{
          SQLStates::k_HY000(),
          "External account / BYOID authentication (OAuthMechanism=4) is "
          "disabled by host administrator policy"};
    }
    return StatusRecord::Ok();
  }

  // ByoidHostPolicy::kDsnOnly
  // Block UNIVERSEDOMAIN, ENABLEGCD, and SERVICEACCOUNTIMPERSONATIONEMAIL
  // overrides when effective auth is external/BYOID because inline BYOID
  // derives token_url and JSON universe_domain from UniverseDomain and pairs
  // with service account impersonation.
  auto conn_str_has_key = [&](std::string const& key) {
    return conn_str_upper_params.find(key) != conn_str_upper_params.end();
  };
  if (conn_str_sets_external || conn_str_sets_byoid ||
      (effective_is_external &&
       (dsn_name.empty() ||
        SectionHasNonEmptyKey(conn_str_upper_params, "KEYFILEPATH") ||
        conn_str_has_key("UNIVERSEDOMAIN") || conn_str_has_key("ENABLEGCD") ||
        conn_str_has_key("SERVICEACCOUNTIMPERSONATIONEMAIL")))) {
    LOG(ERROR) << "ValidateByoidHostPolicy:: Connection-string External "
                  "account / BYOID attributes are blocked by host "
                  "administrator policy (dsn_only)";
    return StatusRecord{
        SQLStates::k_HY000(),
        "External account / BYOID authentication (OAuthMechanism=4 / BYOID_* "
        "/ KeyFilePath / UniverseDomain / EnableGCD / "
        "ServiceAccountImpersonationEmail) is restricted to DSN configuration "
        "by host administrator policy"};
  }
  return StatusRecord::Ok();
}

std::string NormalizeDriverFormOAuthMechanism(std::string_view value) {
  if (value == "Service Authentication") {
    return std::to_string(
        static_cast<int>(google::cloud::odbc_bigquery_client_interface::
                             OauthMechanism::kServiceAccount));
  }
  if (value == "User Authentication") {
    return std::to_string(
        static_cast<int>(google::cloud::odbc_bigquery_client_interface::
                             OauthMechanism::kUserAccount));
  }
  if (value == "Application Default Credentials") {
    return std::to_string(
        static_cast<int>(google::cloud::odbc_bigquery_client_interface::
                             OauthMechanism::kApplicationDefault));
  }
  if (value == "External Account Authentication") {
    return std::to_string(
        static_cast<int>(google::cloud::odbc_bigquery_client_interface::
                             OauthMechanism::kExternalUser));
  }
  return std::string(value);
}

namespace {

std::string GetSectionValueOrEmpty(Section const& section,
                                   std::string const& key) {
  auto it = section.find(key);
  return it != section.end() ? it->second : std::string{};
}

bool IsTruthyFlag(std::string_view value) {
  return value == "1" || absl::EqualsIgnoreCase(value, "true");
}

}  // namespace

Section BuildDriverPromptPolicyOverrides(
    Section const& conn_str_upper_params, Section const& prompt_upper_section,
    Section const* stored_dsn_upper_section) {
  Section overrides = conn_str_upper_params;

  static constexpr char const* kPromptSensitiveKeys[] = {
      "OAUTHMECHANISM",
      "KEYFILEPATH",
      "UNIVERSEDOMAIN",
      "ENABLEGCD",
  };

  if (stored_dsn_upper_section == nullptr) {
    for (char const* key : kPromptSensitiveKeys) {
      std::string val = GetSectionValueOrEmpty(prompt_upper_section, key);
      if (!val.empty()) {
        overrides.emplace(key, std::move(val));
      }
    }
    for (auto const& [key, val] : prompt_upper_section) {
      if (IsByoidAttributeKey(key) && !val.empty()) {
        overrides.emplace(key, val);
      }
    }
    return overrides;
  }

  for (char const* key : kPromptSensitiveKeys) {
    std::string prompt_val = GetSectionValueOrEmpty(prompt_upper_section, key);
    std::string stored_val =
        GetSectionValueOrEmpty(*stored_dsn_upper_section, key);
    bool const changed =
        (std::string_view(key) == "ENABLEGCD")
            ? (IsTruthyFlag(prompt_val) != IsTruthyFlag(stored_val))
            : (prompt_val != stored_val);
    if (changed) {
      overrides[key] = std::move(prompt_val);
    }
  }
  for (auto const& [key, val] : prompt_upper_section) {
    if (IsByoidAttributeKey(key) && !val.empty() &&
        val != GetSectionValueOrEmpty(*stored_dsn_upper_section, key)) {
      overrides[key] = val;
    }
  }
  return overrides;
}

std::vector<std::string> SplitTableTypes(std::string const& table_types) {
  std::vector<std::string> types = Split(table_types, ",");
  for (auto& type : types) {
    Trim(type);
    if (type[0] == '\'' && type[type.length() - 1] == '\'') {
      type = type.substr(1, type.length() - 2);
      Trim(type);
    }
  }
  return types;
}

odbc_internal::StatusRecordOr<std::string> Utf16ToUtf8(
    std::wstring const& utf_16_str) {
  if (utf_16_str.empty()) {
    return std::string();
  }
#ifdef _WIN32
  if (utf_16_str.size() >
      static_cast<size_t>(std::numeric_limits<int>::max())) {
    LOG(ERROR) << "Utf16ToUtf8:: Input wstring exceeds maximum length";
    return StatusRecord{
        SQLStates::k_HY000(),
        "Error determining buffer size while converting wstring to string"};
  }
  int const in_len = static_cast<int>(utf_16_str.size());
  // https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-widechartomultibyte
  // Pass an explicit input length so WideCharToMultiByte returns the exact
  // UTF-8 byte count without an extra trailing NUL, matching the non-Windows
  // iconv path.
  int utf8_length = WideCharToMultiByte(CP_UTF8, 0, utf_16_str.data(), in_len,
                                        nullptr, 0, nullptr, nullptr);
  if (utf8_length <= 0) {
    LOG(ERROR) << "Utf16ToUtf8:: Error determining buffer size while "
                  "converting wstring to string";
    return StatusRecord{
        SQLStates::k_HY000(),
        "Error determining buffer size while converting wstring to string"};
  }
  std::string utf8_str(static_cast<size_t>(utf8_length), '\0');
  int result =
      WideCharToMultiByte(CP_UTF8, 0, utf_16_str.data(), in_len,
                          utf8_str.data(), utf8_length, nullptr, nullptr);
  if (result <= 0) {
    LOG(ERROR) << "Utf16ToUtf8:: Error while converting wstring to string";
    return StatusRecord{SQLStates::k_HY000(),
                        "Error while converting wstring to string"};
  }
  utf8_str.resize(static_cast<size_t>(result));
  return utf8_str;
#else
  iconv_t cd = iconv_open("UTF-8", kFromCode.c_str());
  int errorno = -1;
  int* errorptr = &errorno;
  if (cd == reinterpret_cast<iconv_t>(errorptr)) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "iconv_open failed while converting wstring to string: " +
            std::string(strerror(errno))};
  }

  std::vector<char> inbuf(
      reinterpret_cast<char const*>(utf_16_str.data()),
      reinterpret_cast<char const*>(utf_16_str.data() + utf_16_str.length()));
  size_t inbytesleft = inbuf.size();
  size_t outbytesleft = inbytesleft * 4;  // Allocate more space for utf8 output

  std::string utf8str(outbytesleft, '\0');
  char* inptr = inbuf.data();
  char* outptr = utf8str.data();

  size_t res = iconv(cd, &inptr, &inbytesleft, &outptr, &outbytesleft);
  if (res == static_cast<size_t>(-1)) {
    iconv_close(cd);
    return StatusRecord{SQLStates::k_HY000(),
                        "iconv16 failed while converting wstring to string " +
                            std::string(strerror(errno))};
  }

  iconv_close(cd);
  utf8str.resize(outptr - utf8str.data());
  return utf8str;
#endif
}

odbc_internal::StatusRecordOr<std::wstring> Utf8ToUtf16(
    std::string_view utf_8_str) {
  if (utf_8_str.empty()) {
    return std::wstring();
  }
#ifdef _WIN32
  // https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-multibytetowidechar
  int utf16Length =
      MultiByteToWideChar(CP_UTF8, 0, utf_8_str.data(),
                          static_cast<int>(utf_8_str.length()), NULL, 0);
  if (utf16Length == 0) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "Error determining buffer size while converting string to wstring"};
  }
  std::wstring utf16Str(utf16Length, 0);
  // https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-multibytetowidechar
  int result = MultiByteToWideChar(CP_UTF8, 0, utf_8_str.data(),
                                   static_cast<int>(utf_8_str.length()),
                                   &utf16Str[0], utf16Length);
  if (result == 0) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Error while converting string to wstring"};
  }
  // MultiByteToWideChar was called with an explicit input length, so
  // utf16Length is the character count without a null terminator and
  // wstring::size() already reflects the actual character count,
  // matching the Linux iconv path behaviour.
  return utf16Str;
#else
  iconv_t cd = iconv_open(kFromCode.c_str(), "UTF-8");
  int errorno = -1;
  int* errorptr = &errorno;
  if (cd == reinterpret_cast<iconv_t>(errorptr)) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "iconv_open failed while converting string to wstring " +
            std::string(strerror(errno))};
  }

  // Use string length for input byte count
  size_t inbytesleft = utf_8_str.length();
  // Allocate more space for the output buffer
  size_t outbytesleft = inbytesleft * sizeof(wchar_t);
  std::wstring utf16str(outbytesleft + sizeof(wchar_t), L'\0');

  char* inbuf = const_cast<char*>(utf_8_str.data());
  char* outbuf = reinterpret_cast<char*>(utf16str.data());

  size_t res = iconv(cd, &inbuf, &inbytesleft, &outbuf, &outbytesleft);
  if (res == static_cast<size_t>(-1)) {
    iconv_close(cd);
    return StatusRecord{SQLStates::k_HY000(),
                        "iconv8 failed while converting string to wstring " +
                            std::string(strerror(errno))};
  }

  iconv_close(cd);

  // Resize the output string to the actual converted size. No trailing NUL is
  // appended: wstring::size() is the character count, matching the Windows
  // MultiByteToWideChar path above. Callers own their own NUL termination.
  utf16str.resize((outbuf - reinterpret_cast<char*>(utf16str.data())) /
                  sizeof(wchar_t));
  return utf16str;
#endif
}

odbc_internal::StatusRecordOr<std::string> BqConvertSQLWCHARToString(
    SQLWCHAR const* in_str, SQLLEN in_str_len, bool stop_at_nul) {
  if (in_str == nullptr) {
    return StatusRecord{SQLStates::k_HY000(), "in_str string is empty/Null"};
  }
  if (!IsValidStringLength(in_str_len)) {
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid string or buffer length"};
  }
  if (in_str_len == 0) {
    return std::string();
  }

#if defined(_WIN32)
  size_t count = 0;
  if (in_str_len == SQL_NTS) {
    count = std::char_traits<SQLWCHAR>::length(in_str);
  } else if (!stop_at_nul) {
    count = static_cast<size_t>(in_str_len);
  } else {
    auto const max_len = static_cast<size_t>(in_str_len);
    auto const* nul =
        std::char_traits<SQLWCHAR>::find(in_str, max_len, SQLWCHAR{0});
    count = nul != nullptr ? static_cast<size_t>(nul - in_str) : max_len;
  }
  if (count == 0) {
    return std::string();
  }
  std::wstring wstr(in_str, in_str + count);
  return Utf16ToUtf8(wstr);
#else
  switch (GetEffectiveWireEncoding()) {
    case WireEncoding::kUtf32Le:
    case WireEncoding::kDefault: {
      auto const* utf32 = reinterpret_cast<uint32_t const*>(in_str);
      size_t count = 0;
      if (in_str_len == SQL_NTS) {
        while (utf32[count] != 0) ++count;
      } else if (!stop_at_nul) {
        count = static_cast<size_t>(in_str_len);
      } else {
        auto const max_len = static_cast<size_t>(in_str_len);
        while (count < max_len && utf32[count] != 0) ++count;
      }
      if (count == 0) {
        return std::string();
      }
      std::wstring wstr;
      wstr.reserve(count);
      for (size_t i = 0; i < count; ++i) {
        wstr.push_back(static_cast<wchar_t>(utf32[i]));
      }
      return Utf16ToUtf8(wstr);
    }
    case WireEncoding::kUtf16Le: {
      auto const* utf16 = reinterpret_cast<uint16_t const*>(in_str);
      size_t count = 0;
      if (in_str_len == SQL_NTS) {
        while (utf16[count] != 0) ++count;
      } else if (!stop_at_nul) {
        count = static_cast<size_t>(in_str_len);
      } else {
        auto const max_len = static_cast<size_t>(in_str_len);
        while (count < max_len && utf16[count] != 0) ++count;
      }
      if (count == 0) {
        return std::string();
      }
      std::wstring wstr;
      wstr.reserve(count);
      for (size_t i = 0; i < count; ++i) {
        wstr.push_back(static_cast<wchar_t>(utf16[i]));
      }
      return Utf16ToUtf8(wstr);
    }
    case WireEncoding::kUtf8: {
      auto const* bytes = reinterpret_cast<char const*>(in_str);
      if (in_str_len == SQL_NTS) {
        return std::string(bytes);
      }
      auto const max_len = static_cast<size_t>(in_str_len);
      if (!stop_at_nul) {
        return std::string(bytes, max_len);
      }
      auto const* nul =
          static_cast<char const*>(std::memchr(bytes, '\0', max_len));
      size_t const actual_len =
          nul != nullptr ? static_cast<size_t>(nul - bytes) : max_len;
      return std::string(bytes, actual_len);
    }
  }

  return std::string();
#endif
}

bool IsDiagIdentifierString(SQLSMALLINT DiagIdentifier) {
  switch (DiagIdentifier) {
    case SQL_DIAG_DYNAMIC_FUNCTION:
    case SQL_DIAG_CLASS_ORIGIN:
    case SQL_DIAG_CONNECTION_NAME:
    case SQL_DIAG_MESSAGE_TEXT:
    case SQL_DIAG_SERVER_NAME:
    case SQL_DIAG_SQLSTATE:
    case SQL_DIAG_SUBCLASS_ORIGIN:
      return true;
      break;

    default:
      return false;
      break;
  }
}

StatusRecordOr<SQLUINTEGER> ParseStringToInteger(std::string const& input) {
  SQLUINTEGER value = 0;
  for (char c : input) {
    if (!std::isdigit(c)) {
      return StatusRecord{SQLStates::k_HY000(),
                          "Input value must be an integer"};
    }
    int digit = c - '0';
    if (value > (std::numeric_limits<SQLUINTEGER>::max() - digit) / 10) {
      return StatusRecord{SQLStates::k_HY000(),
                          "Input value value is too large"};
    }
    value = value * 10 + digit;
  }
  return value;  // success
}

StatusRecordOr<std::int64_t> ParseStringToInt64(std::string const& input) {
  std::int64_t value = 0;
  for (char c : input) {
    if (!std::isdigit(static_cast<unsigned char>(c))) {
      return StatusRecord{SQLStates::k_HY000(),
                          "Input value must be an integer"};
    }
    int digit = c - '0';
    if (value > (std::numeric_limits<std::int64_t>::max() - digit) / 10) {
      return StatusRecord{SQLStates::k_HY000(),
                          "Input value value is too large"};
    }
    value = value * 10 + digit;
  }
  return value;  // success
}

bool IsFieldIdentifierString(SQLSMALLINT FieldIdentifier) {
  switch (FieldIdentifier) {
    case SQL_DESC_BASE_COLUMN_NAME:
    case SQL_DESC_BASE_TABLE_NAME:
    case SQL_DESC_CATALOG_NAME:
    case SQL_DESC_LABEL:
    case SQL_DESC_LITERAL_PREFIX:
    case SQL_DESC_LITERAL_SUFFIX:
    case SQL_DESC_LOCAL_TYPE_NAME:
    case SQL_DESC_NAME:
    case SQL_DESC_SCHEMA_NAME:
    case SQL_DESC_TABLE_NAME:
    case SQL_DESC_TYPE_NAME:
      return true;
      break;

    default:
      return false;
      break;
  }
}

bool IsInfoTypeString(SQLUSMALLINT InfoType) {
  switch (InfoType) {
      /* info_type that returns a string */
    case SQL_ACCESSIBLE_PROCEDURES:
    case SQL_ACCESSIBLE_TABLES:
    case SQL_CATALOG_NAME:
    case SQL_CATALOG_NAME_SEPARATOR:
    case SQL_CATALOG_TERM:
    case SQL_COLLATION_SEQ:
    case SQL_COLUMN_ALIAS:
    case SQL_DATA_SOURCE_NAME:
    case SQL_DATA_SOURCE_READ_ONLY:
    case SQL_DATABASE_NAME:
    case SQL_DBMS_NAME:
    case SQL_DBMS_VER:
    case SQL_DESCRIBE_PARAMETER:
    case SQL_DRIVER_NAME:
    case SQL_DRIVER_ODBC_VER:
    case SQL_DRIVER_VER:
    case SQL_EXPRESSIONS_IN_ORDERBY:
    case SQL_IDENTIFIER_QUOTE_CHAR:
    case SQL_INTEGRITY:
    case SQL_KEYWORDS:
    case SQL_LIKE_ESCAPE_CLAUSE:
    case SQL_MAX_ROW_SIZE_INCLUDES_LONG:
    case SQL_MULT_RESULT_SETS:
    case SQL_MULTIPLE_ACTIVE_TXN:
    case SQL_NEED_LONG_DATA_LEN:
    case SQL_ORDER_BY_COLUMNS_IN_SELECT:
    case SQL_PROCEDURE_TERM:
    case SQL_PROCEDURES:
    case SQL_ROW_UPDATES:
    case SQL_SCHEMA_TERM:
    case SQL_SEARCH_PATTERN_ESCAPE:
    case SQL_SERVER_NAME:
    case SQL_SPECIAL_CHARACTERS:
    case SQL_TABLE_TERM:
    case SQL_USER_NAME:
    case SQL_XOPEN_CLI_YEAR:
      return true;
      break;

    default:
      return false;
      break;
  }
}

// Translate an ODBC LIKE pattern into a C++ regex pattern.
//
// ODBC pattern semantics (per ODBC spec):
//   '%'  -> any sequence of characters (regex ".*")
//   '_'  -> any single character (regex ".")
//   '\X' -> literal X (the backslash is the escape; consumed in output)
//   any other char -> emitted as-is
//
// Implemented as a manual single-pass loop producing an RE2-compatible
// pattern. RE2 is used instead of std::regex to avoid DFA initialization
// crashes in libstdc++/libc++ on certain hosts (e.g. SAP HANA).
std::string CastOdbcRegexToCppRegex(std::string const& str) {
  std::string result;
  // Worst case: every character becomes ".*" (2 chars).
  result.reserve(str.size() * 2);
  for (size_t i = 0; i < str.size(); ++i) {
    char c = str[i];
    if (c == '\\') {
      if (i + 1 < str.size()) {
        // Escape: emit the next char literally, consume both the
        // backslash and the following char from the input.
        result.push_back(str[i + 1]);
        ++i;
      }
      // else: lone trailing backslash — drop it (matches the previous
      // regex-based implementation, which stripped all stray backslashes
      // at the end of processing).
    } else if (c == '%') {
      result.append(".*");
    } else if (c == '_') {
      result.push_back('.');
    } else {
      result.push_back(c);
    }
  }
  return result;
}

std::string EscapeOdbcPattern(std::string const& identifier) {
  std::string escaped;
  // Worst case: every character needs a backslash.
  escaped.reserve(identifier.size() * 2);
  for (char c : identifier) {
    if (c == '%' || c == '_' || c == '\\') {
      escaped.push_back('\\');
    }
    escaped.push_back(c);
  }
  return escaped;
}

std::unique_ptr<re2::RE2> BuildRegex(std::string filter_pattern,
                                     SQLULEN metadata_id) {
  if (metadata_id == SQL_TRUE) {
    RTrim(filter_pattern);
    re2::RE2::Options opts;
    opts.set_case_sensitive(false);
    return std::make_unique<re2::RE2>(filter_pattern, opts);
  }
  return std::make_unique<re2::RE2>(CastOdbcRegexToCppRegex(filter_pattern));
}

StatusRecord ValidateTableParameters(const SQLCHAR* catalog_name,
                                     SQLSMALLINT catalog_name_len,
                                     const SQLCHAR* schema_name,
                                     SQLSMALLINT schema_name_len,
                                     const SQLCHAR* table_name,
                                     SQLSMALLINT table_name_len,
                                     SQLULEN metadata_id) {
  if (catalog_name_len < 0 && catalog_name_len != SQL_NTS) {
    LOG(ERROR) << "ValidateTableParameters:: Invalid catalog name length: "
               << catalog_name_len;
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid buffer length - catalog length is invalid"};
  }
  if (schema_name_len < 0 && schema_name_len != SQL_NTS) {
    LOG(ERROR) << "ValidateTableParameters:: Invalid catalog name length: "
               << catalog_name_len;
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid buffer length - schema length is invalid"};
  }
  if (table_name_len < 0 && table_name_len != SQL_NTS) {
    LOG(ERROR) << "ValidateTableParameters:: Invalid table name length: "
               << table_name_len;
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid buffer length - table name length is invalid"};
  }
  if (metadata_id == SQL_TRUE) {
    if (!catalog_name) {
      LOG(ERROR) << "ValidateTableParameters:: Invalid catalog name: NULL";
      return StatusRecord{SQLStates::k_HY009(),
                          "Invalid use of NULL pointer for catalog name"};
    }
    if (!schema_name) {
      LOG(ERROR) << "ValidateTableParameters:: Invalid schema name: NULL";
      return StatusRecord{SQLStates::k_HY009(),
                          "Invalid use of NULL pointer for schema name"};
    }
    if (!table_name) {
      LOG(ERROR) << "ValidateTableParameters:: Invalid table name: NULL";
      return StatusRecord{SQLStates::k_HY009(),
                          "Invalid use of NULL pointer for table name"};
    }
  }
  return StatusRecord::Ok();
}

StatusRecord ValidateInputStringLength(SQLSMALLINT str_len,
                                       std::string_view err_msg) {
  if (str_len < 0 && str_len != SQL_NTS) {
    return StatusRecord{SQLStates::k_HY090(), std::string(err_msg)};
  }
  return StatusRecord::Ok();
}

StatusRecord ValidateConnectionStringBuffers(SQLSMALLINT in_conn_str_len,
                                             SQLSMALLINT out_conn_str_buflen) {
  auto in_status = ValidateInputStringLength(in_conn_str_len);
  if (!in_status.ok()) {
    return in_status;
  }
  if (out_conn_str_buflen < 0) {
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid string or buffer length"};
  }
  return StatusRecord::Ok();
}

StatusRecord PopulateOutputConnectionString(SQLCHAR* out_conn_str,
                                            SQLSMALLINT out_conn_str_buflen,
                                            SQLSMALLINT* out_conn_str_len,
                                            std::string& conn_string,
                                            bool is_conn_str_empty) {
  // Per ODBC spec, BufferLength < 0 is HY090; BufferLength == 0 is allowed
  // (either with a NULL output buffer or as a length probe that writes 0 bytes
  // and reports truncation via 01004).
  if (out_conn_str_buflen < 0) {
    LOG(ERROR)
        << "PopulateOutputConnectionString:: Invalid output buffer length: "
        << out_conn_str_buflen;
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid string or buffer length"};
  }
  if (out_conn_str == nullptr && out_conn_str_len == nullptr) {
    return StatusRecord::Ok();
  }
  if (is_conn_str_empty && conn_string.empty()) {
    LOG(ERROR) << "PopulateOutputConnectionString:: Invalid Connection String";
    return StatusRecord{SQLStates::k_HY000(), "Invalid Connection String"};
  }

  // ODBC connection strings returned by SQLDriverConnect/SQLBrowseConnect are
  // semicolon-delimited attribute lists; ensure a trailing ';' when non-empty
  // so callers receive a consistently terminated string.
  std::string out_tmp_str = conn_string;
  if (!out_tmp_str.empty() && out_tmp_str.back() != ';') {
    out_tmp_str.append(";");
  }

  size_t const out_str_len = out_tmp_str.length();
  if (out_conn_str_len != nullptr) {
    *out_conn_str_len = SaturatingLength<SQLSMALLINT>(out_str_len);
  }

  // Per ODBC spec, when OutConnectionString is NULL, still report the required
  // length in *out_conn_str_len and succeed without writing.
  if (out_conn_str == nullptr) {
    return StatusRecord::Ok();
  }

  auto const max_buf_len = static_cast<size_t>(out_conn_str_buflen);
  if (out_str_len >= max_buf_len) {
    if (max_buf_len > 0) {
      size_t copy_len = max_buf_len - 1;
      // Step back to a UTF-8 code-point boundary so truncation does not split
      // a multi-byte UTF-8 sequence.
      while (copy_len > 0 &&
             (static_cast<unsigned char>(out_tmp_str[copy_len]) & 0xC0) ==
                 0x80) {
        --copy_len;
      }
      if (copy_len > 0) {
        std::memcpy(out_conn_str, out_tmp_str.data(), copy_len);
      }
      out_conn_str[copy_len] = '\0';
    }
    LOG(ERROR)
        << "PopulateOutputConnectionString:: String data, right truncated";
    return StatusRecord{SQLStates::k_01004(), "String data, right truncated"};
  }

  if (out_str_len > 0) {
    std::memcpy(out_conn_str, out_tmp_str.data(), out_str_len);
  }
  out_conn_str[out_str_len] = '\0';
  return StatusRecord::Ok();
}

std::string Base64Encode(uint8_t const* data, size_t length) {
  std::string encoded_str;
  uint32_t val = 0;
  int val_b = -6;
  for (size_t i = 0; i < length; i++) {
    val = (val << 8) + data[i];
    val_b += 8;
    while (val_b >= 0) {
      encoded_str.push_back(kBase64Chars[(val >> val_b) & 0x3F]);
      val_b -= 6;
    }
  }
  if (val_b > -6)
    encoded_str.push_back(kBase64Chars[((val << 8) >> (val_b + 8)) & 0x3F]);
  while (encoded_str.size() % 4) encoded_str.push_back('=');
  return encoded_str;
}

#ifdef _WIN32
std::string ConvertLPCSTRToString(LPCSTR lpszAttributes) {
  if (lpszAttributes == nullptr || *lpszAttributes == '\0') return "";

  std::string result;
  while (true) {
    while (*lpszAttributes != '\0') {
      result += *lpszAttributes;
      lpszAttributes++;
    }
    result += ';';
    lpszAttributes++;
    if (*lpszAttributes == '\0') {
      result += ';';
      break;
    }
  }

  return result;
}

// TODO(b/385158889): Support other log levels for tracing
StatusRecord SetRegValues(HKEY registry_root, std::string const& registry_path,
                          Section const& section) {
  HKEY h_key = nullptr;
  if (RegCreateKeyExA(registry_root, registry_path.c_str(), 0, NULL, 0,
                      KEY_WRITE, NULL, &h_key, NULL) != ERROR_SUCCESS) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Failed to create or open registry key for DSN"};
  }
  for (auto const& kv : section) {
    if (RegSetValueExA(h_key, kv.first.c_str(), 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(kv.second.c_str()),
                       static_cast<DWORD>(kv.second.size() + 1)) !=
        ERROR_SUCCESS) {
      RegCloseKey(h_key);
      return StatusRecord{SQLStates::k_HY000(),
                          "Failed to set " + kv.first + " value"};
    }
  }
  RegCloseKey(h_key);
  return StatusRecord::Ok();
}

StatusRecord AddLogTraceToRegistry(Section const& section) {
  std::string const registry_path = GetOdbcTraceConfigPath() + "\\Driver";
  StatusRecord status =
      SetRegValues(HKEY_LOCAL_MACHINE, registry_path, section);
  if (!status.ok()) {
    return status;
  }
  return StatusRecord::Ok();
}

#endif  // _WIN32

bool IsLengthSensitiveType(SQLSMALLINT c_type) {
  switch (c_type) {
    case SQL_C_CHAR:
    case SQL_C_WCHAR:
    case SQL_C_BINARY:
      return true;
    default:
      return false;
  }
}

bool CheckTargetType(int c_type) {
  switch (c_type) {
    case SQL_C_CHAR:
    case SQL_C_LONG:
    case SQL_C_SHORT:
    case SQL_C_FLOAT:
    case SQL_C_NUMERIC:
    case SQL_C_DEFAULT:
    case SQL_C_TYPE_DATE:
    case SQL_C_TYPE_TIME:
    case SQL_C_TYPE_TIMESTAMP:
    case SQL_C_INTERVAL_YEAR:
    case SQL_C_INTERVAL_MONTH:
    case SQL_C_INTERVAL_DAY:
    case SQL_C_INTERVAL_HOUR:
    case SQL_C_INTERVAL_MINUTE:
    case SQL_C_INTERVAL_SECOND:
    case SQL_C_INTERVAL_YEAR_TO_MONTH:
    case SQL_C_INTERVAL_DAY_TO_HOUR:
    case SQL_C_INTERVAL_DAY_TO_MINUTE:
    case SQL_C_INTERVAL_DAY_TO_SECOND:
    case SQL_C_INTERVAL_HOUR_TO_MINUTE:
    case SQL_C_INTERVAL_HOUR_TO_SECOND:
    case SQL_C_INTERVAL_MINUTE_TO_SECOND:
    case SQL_C_BINARY:
    case SQL_C_BIT:
    case SQL_C_SBIGINT:
    case SQL_C_UBIGINT:
    case SQL_C_TINYINT:
    case SQL_C_SLONG:
    case SQL_C_SSHORT:
    case SQL_C_STINYINT:
    case SQL_C_ULONG:
    case SQL_C_USHORT:
    case SQL_C_UTINYINT:
    case SQL_C_GUID:
    case SQL_C_WCHAR:
    case SQL_C_DOUBLE:
    case SQL_ARD_TYPE:
      return true;

    default:
      return false;
  }
}

SQLSMALLINT GetDefaultCType(SQLSMALLINT sql_type) {
  switch (sql_type) {
    case SQL_CHAR:
    case SQL_VARCHAR:
    case SQL_LONGVARCHAR:
      return SQL_C_CHAR;
    case SQL_WCHAR:
    case SQL_WVARCHAR:
    case SQL_WLONGVARCHAR:
      return SQL_C_WCHAR;
    case SQL_DECIMAL:
    case SQL_NUMERIC:
      return SQL_C_NUMERIC;
    case SQL_SMALLINT:
      return SQL_C_SSHORT;
    case SQL_INTEGER:
      return SQL_C_SLONG;
    case SQL_REAL:
      return SQL_C_FLOAT;
    case SQL_FLOAT:
    case SQL_DOUBLE:
      return SQL_C_DOUBLE;
    case SQL_BIT:
      return SQL_C_BIT;
    case SQL_TINYINT:
      return SQL_C_STINYINT;
    case SQL_BIGINT:
      return SQL_C_SBIGINT;
    case SQL_BINARY:
    case SQL_VARBINARY:
    case SQL_LONGVARBINARY:
      return SQL_C_BINARY;
    case SQL_TYPE_DATE:
      return SQL_C_TYPE_DATE;
    case SQL_TYPE_TIME:
      return SQL_C_TYPE_TIME;
    case SQL_TYPE_TIMESTAMP:
      return SQL_C_TYPE_TIMESTAMP;
    case SQL_GUID:
      return SQL_C_GUID;
    default:
      return SQL_C_CHAR;
  }
}

StatusRecordOr<std::vector<ConnectionProperty>> ParseQueryProperties(
    std::string const& input) {
  std::string temp_input = input;
  Trim(temp_input);

  if (temp_input.empty()) {
    return std::vector<ConnectionProperty>{};
  }
  std::vector<ConnectionProperty> properties;
  std::vector<std::string> splits = Split(input, ",");

  for (std::string& property_str : splits) {
    Trim(property_str);

    if (property_str.empty()) {
      LOG(ERROR) << "ParseQueryProperties:: Empty property string";
      return StatusRecord{SQLStates::k_HY000(),
                          "Malformed list of key-value pairs. Property not "
                          "separated by an equals sign (=)."};
    }
    if (absl::StrContains(property_str, ';')) {
      LOG(ERROR) << "ParseQueryProperties:: Malformed property string: "
                 << property_str;
      return StatusRecord{
          SQLStates::k_HY000(),
          "Malformed list of key-value pairs. Multiple properties not "
          "separated by a comma (,)."};
    }

    std::vector<std::string> property_splits = Split(property_str, "=", 2);
    if (property_splits.size() != 2) {
      LOG(ERROR) << "ParseQueryProperties:: Invalid Query Property Format: "
                 << property_str;
      return StatusRecord{
          SQLStates::k_HY000(),
          "Invalid Query Property Format: Missing '=' or value"};
    }

    std::string key = property_splits[0];
    std::string value = property_splits[1];
    Trim(key);
    Trim(value);

    if (key.empty()) {
      LOG(ERROR) << "ParseQueryProperties:: Invalid Query Property Format: "
                    "Empty key name";
      return StatusRecord{SQLStates::k_HY000(),
                          "Invalid Query Property Format: Empty key name"};
    }
    if (value.empty()) {
      LOG(ERROR) << "ParseQueryProperties:: Invalid Query Property Format: "
                    "Empty value for key '"
                 << key << "'";
      return StatusRecord{
          SQLStates::k_HY000(),
          "Invalid Query Property Format: Empty value for key '" + key + "'"};
    }
    if (absl::StrContains(value, '=')) {
      LOG(ERROR) << "ParseQueryProperties:: Invalid Query Property Format: "
                    "Value for key '"
                 << key << "' contains an unexpected '='";
      return StatusRecord{
          SQLStates::k_HY000(),
          "Invalid Query Property Format: Value for key '" + key +
              "' contains an unexpected '='. Values cannot contain '='."};
    }

    properties.emplace_back(ConnectionProperty{key, value});
  }

  return properties;
}

std::string GetLocationfromPSC(std::string const& psc) {
  std::string location;
  std::string key = "BIGQUERY=https://";
  auto start_pos = psc.find(key);
  if (start_pos != std::string::npos) {
    start_pos += key.length();
    std::string suffix = "-bigquery.googleapis.com";
    auto end_pos = psc.find(suffix, start_pos);

    if (end_pos != std::string::npos) {
      location = psc.substr(start_pos, end_pos - start_pos);
    }
  }
  return location;
}

namespace {

bool IsAsciiAlpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }

bool IsAsciiAlnum(char c) { return IsAsciiAlpha(c) || IsAsciiDigit(c); }

std::string AsciiToLower(std::string_view s) {
  std::string out(s.data(), s.size());
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return out;
}

bool IsValidDnsLabel(std::string_view label) {
  if (label.empty() || label.size() > 63) {
    return false;
  }
  if (!IsAsciiAlnum(label.front()) || !IsAsciiAlnum(label.back())) {
    return false;
  }
  return std::all_of(label.begin(), label.end(),
                     [](char c) { return IsAsciiAlnum(c) || c == '-'; });
}

bool IsValidDnsHostname(std::string_view host) {
  if (host.empty() || host.size() > 253) {
    return false;
  }
  size_t label_count = 0;
  std::string_view last_label;
  size_t start = 0;
  while (start <= host.size()) {
    size_t const dot = host.find('.', start);
    std::string_view const label = (dot == std::string_view::npos)
                                       ? host.substr(start)
                                       : host.substr(start, dot - start);
    if (!IsValidDnsLabel(label)) {
      return false;
    }
    last_label = label;
    ++label_count;
    if (dot == std::string_view::npos) {
      break;
    }
    start = dot + 1;
  }
  return label_count >= 2 && IsAsciiAlpha(last_label.front());
}

bool IsValidPort(std::string_view port_str) {
  if (port_str.empty() || port_str.size() > 5 || port_str.front() == '0') {
    return false;
  }
  int port = 0;
  for (char c : port_str) {
    if (!IsAsciiDigit(c)) {
      return false;
    }
    port = port * 10 + (c - '0');
  }
  return port >= 1 && port <= 65535;
}

}  // namespace

std::string ExtractPscReadApiEndpoint(std::string_view psc) {
  std::string readapi_endpoint;
  size_t start = 0;
  while (start <= psc.size()) {
    size_t const comma = psc.find(',', start);
    std::string_view const token = (comma == std::string_view::npos)
                                       ? psc.substr(start)
                                       : psc.substr(start, comma - start);
    size_t const eq = token.find('=');
    if (eq != std::string_view::npos) {
      // Match ODBCBQClient::CreateClientConnections verbatim (no whitespace
      // trimming) so space-padded keys cannot create a parser mismatch.
      std::string_view const key = token.substr(0, eq);
      if (key == "READ_API") {
        readapi_endpoint = std::string(token.substr(eq + 1));
      }
    }
    if (comma == std::string_view::npos) {
      break;
    }
    start = comma + 1;
  }
  return readapi_endpoint;
}

bool IsGoogleApisEndpoint(std::string_view endpoint) {
  if (endpoint.empty()) {
    return false;
  }
  if (std::any_of(endpoint.begin(), endpoint.end(), [](char c) {
        auto const uc = static_cast<unsigned char>(c);
        return uc <= 0x20 || uc >= 0x7F;
      })) {
    return false;
  }
  std::string_view rest = endpoint;
  constexpr std::string_view kHttpsScheme = "https://";
  if (absl::StrContains(rest, "://")) {
    if (rest.size() <= kHttpsScheme.size() ||
        AsciiToLower(rest.substr(0, kHttpsScheme.size())) != kHttpsScheme) {
      return false;
    }
    rest.remove_prefix(kHttpsScheme.size());
    if (!rest.empty() && rest.back() == '/') {
      rest.remove_suffix(1);
    }
  }
  if (rest.empty()) {
    return false;
  }
  std::string_view host = rest;
  size_t const colon = rest.find(':');
  if (colon != std::string_view::npos) {
    host = rest.substr(0, colon);
    std::string_view const port_str = rest.substr(colon + 1);
    if (!IsValidPort(port_str)) {
      return false;
    }
  }
  if (!IsValidDnsHostname(host)) {
    return false;
  }
  std::string const lower_host = AsciiToLower(host);
  constexpr std::string_view kGoogleApisDomain = "googleapis.com";
  constexpr std::string_view kGoogleApisSuffix = ".googleapis.com";
  if (lower_host == kGoogleApisDomain) {
    return true;
  }
  return lower_host.size() > kGoogleApisSuffix.size() &&
         absl::EndsWith(lower_host, kGoogleApisSuffix);
}
#ifdef _WIN32
std::string BuildConnectionString(Section const& section) {
  std::ostringstream ss;
  for (auto const& [k, v] : section) {
    if (!v.empty()) {
      ss << k << "=" << v << ";";
    }
  }
  return ss.str();
}

StatusRecord AllocateEnvAndDbc(SQLHENV& env, SQLHDBC& dbc) {
  SQLRETURN rc = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env);
  if (!SQL_SUCCEEDED(rc)) {
    return {SQLStates::k_HY000(),
            "Failed to allocate ODBC environment handle."};
  }

  rc = SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
  if (!SQL_SUCCEEDED(rc)) {
    SQLFreeHandle(SQL_HANDLE_ENV, env);
    env = nullptr;
    return {SQLStates::k_HY000(), "Failed to set ODBC environment attributes."};
  }

  rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc);
  if (!SQL_SUCCEEDED(rc)) {
    SQLFreeHandle(SQL_HANDLE_ENV, env);
    env = nullptr;
    return {SQLStates::k_HY000(), "Failed to allocate ODBC connection handle."};
  }
  return StatusRecord::Ok();
}

StatusRecord ExtractOdbcError(SQLHANDLE handle, SQLSMALLINT handle_type) {
  SQLCHAR sqlstate[6] = {};
  SQLCHAR msg[1024] = {};
  SQLINTEGER native = 0;
  SQLSMALLINT len = 0;

  SQLGetDiagRec(handle_type, handle, 1, sqlstate, &native, msg, sizeof(msg),
                &len);

  return {std::string(reinterpret_cast<char*>(sqlstate), 5),
          std::string(reinterpret_cast<char*>(msg))};
}

StatusRecord CheckSqlInfo(SQLHDBC dbc, SQLUSMALLINT info_type,
                          char const* name) {
  SQLCHAR buf[256] = {};
  SQLSMALLINT len = 0;

  SQLRETURN rc = SQLGetInfo(dbc, info_type, buf, sizeof(buf), &len);
  if (!SQL_SUCCEEDED(rc) || len == 0) {
    return {SQLStates::k_HY000(), std::string("Failed to retrieve ") + name};
  }
  return StatusRecord::Ok();
}

StatusRecord NormalizeOAuthMechanism(Section& section) {
  auto it = section.find(kOAuthMechanism);
  if (it == section.end() || it->second.empty()) {
    return {SQLStates::k_HY000(), "OAuthMechanism is missing or empty."};
  }

  std::string oauth_value;
  if (it->second == "Service Authentication") {
    if (section[kKeyFilePath].empty()) {
      return {SQLStates::k_HY000(), "KeyFilePath is missing or empty."};
    }
    oauth_value =
        std::to_string(static_cast<int>(OauthMechanism::kServiceAccount));
  } else if (it->second == "User Authentication") {
    if (section[kRefreshToken].empty()) {
      return {SQLStates::k_HY000(), "RefreshToken is missing or empty."};
    }
    if (section[kUseDefaultClientCredentials] == "0" &&
        (section[kClientId].empty() || section[kClientSecret].empty())) {
      return {SQLStates::k_HY000(),
              "ClientId or ClientSecret is missing or empty."};
    }
    oauth_value =
        std::to_string(static_cast<int>(OauthMechanism::kUserAccount));
    section[kKeyFilePath].clear();
  } else if (it->second == "Application Default Credentials") {
    oauth_value =
        std::to_string(static_cast<int>(OauthMechanism::kApplicationDefault));
    section[kKeyFilePath].clear();
  } else if (it->second == "External Account Authentication") {
    if (section[kKeyFilePath].empty()) {
      return {SQLStates::k_HY000(), "Config File Path is missing or empty."};
    }
    oauth_value =
        std::to_string(static_cast<int>(OauthMechanism::kExternalUser));
  } else {
    return {SQLStates::k_HY000(),
            "OAuthMechanism must be 'Service Authentication', "
            "'User Authentication', "
            "'Application Default Credentials', or "
            "'External Account Authentication'."};
  }

  section[kOAuthMechanism] = oauth_value;
  return StatusRecord::Ok();
}
#endif  // _WIN32

namespace {

bool ExtractQuotedLiteral(std::string_view sv, std::string& out_literal) {
  sv = absl::StripAsciiWhitespace(sv);
  if (sv.size() < 2) {
    return false;
  }
  char const quote = sv.front();
  if (quote != '\'' && quote != '"') {
    return false;
  }

  size_t i = 1;
  size_t const n = sv.size();
  std::string literal;
  literal.reserve(n - 2);

  while (i < n) {
    char c = sv[i];
    if (c == '\\' && i + 1 < n) {
      // Escaped character inside quotes (e.g. \', \", \\)
      literal.push_back(c);
      literal.push_back(sv[i + 1]);
      i += 2;
    } else if (c == quote) {
      if (i + 1 < n && sv[i + 1] == quote) {
        // Escaped doubled quote (e.g. '')
        literal.push_back(quote);
        i += 2;
      } else {
        // Closing quote found. Verify no trailing non-whitespace characters.
        std::string_view const trailing =
            absl::StripAsciiWhitespace(sv.substr(i + 1));
        if (!trailing.empty()) {
          return false;
        }
        out_literal = std::move(literal);
        return true;
      }
    } else {
      literal.push_back(c);
      ++i;
    }
  }

  return false;
}

std::string ProcessEscapeContent(std::string_view content) {
  content = absl::StripAsciiWhitespace(content);
  if (content.empty()) {
    return "{}";
  }

  // Check for {ts '...'} / {TS '...'}
  if (absl::StartsWithIgnoreCase(content, "ts") && content.size() > 2 &&
      absl::ascii_isspace(content[2])) {
    std::string_view const rest = absl::StripAsciiWhitespace(content.substr(2));
    std::string literal;
    if (ExtractQuotedLiteral(rest, literal)) {
      return "TIMESTAMP '" + literal + "'";
    }
  }

  // Check for {d '...'} / {D '...'}
  if (absl::StartsWithIgnoreCase(content, "d") && content.size() > 1 &&
      absl::ascii_isspace(content[1])) {
    std::string_view const rest = absl::StripAsciiWhitespace(content.substr(1));
    std::string literal;
    if (ExtractQuotedLiteral(rest, literal)) {
      return "DATE '" + literal + "'";
    }
  }

  // Check for {t '...'} / {T '...'}
  if (absl::StartsWithIgnoreCase(content, "t") && content.size() > 1 &&
      absl::ascii_isspace(content[1])) {
    std::string_view const rest = absl::StripAsciiWhitespace(content.substr(1));
    std::string literal;
    if (ExtractQuotedLiteral(rest, literal)) {
      return "TIME '" + literal + "'";
    }
  }

  // Check for {escape '...'}
  // Note: BigQuery GoogleSQL does not support an `ESCAPE` clause in `LIKE`
  // queries; backslash `\` is already the default escape character for `LIKE`.
  // If the escape character is `\`, we strip the clause so BigQuery can execute
  // the predicate natively without syntax errors. If any other character is
  // used, we leave it unmodified as BigQuery does not support custom escape
  // characters.
  if (absl::StartsWithIgnoreCase(content, "escape") && content.size() > 6 &&
      absl::ascii_isspace(content[6])) {
    std::string_view const rest = absl::StripAsciiWhitespace(content.substr(6));
    if (rest.size() >= 3 && (rest.front() == '\'' || rest.front() == '"') &&
        rest.back() == rest.front()) {
      std::string_view const char_view = rest.substr(1, rest.size() - 2);
      if (char_view == "\\" || char_view == "\\\\") {
        return "";
      }
    }
  }

  // Check for {guid '...'}
  if (absl::StartsWithIgnoreCase(content, "guid") && content.size() > 4 &&
      absl::ascii_isspace(content[4])) {
    std::string_view const rest = absl::StripAsciiWhitespace(content.substr(4));
    std::string literal;
    if (ExtractQuotedLiteral(rest, literal)) {
      return "'" + literal + "'";
    }
  }

  // Check for {oj ...} -> outer join
  if (absl::StartsWithIgnoreCase(content, "oj") && content.size() > 2 &&
      absl::ascii_isspace(content[2])) {
    std::string_view const rest = absl::StripAsciiWhitespace(content.substr(2));
    return std::string(rest);
  }

  // Check for {fn ...} -> scalar function
  if (absl::StartsWithIgnoreCase(content, "fn") && content.size() > 2 &&
      absl::ascii_isspace(content[2])) {
    std::string_view const rest = absl::StripAsciiWhitespace(content.substr(2));
    return std::string(rest);
  }

  // If none matched, return original braced text
  return "{" + std::string(content) + "}";
}

}  // namespace

std::string TranslateOdbcEscapeSequences(std::string const& sql) {
  // Fast path: if there are no braces, no ODBC escape sequence can be present.
  if (!absl::StrContains(sql, '{')) {
    return sql;
  }

  std::string current = sql;
  constexpr int kMaxPasses = 10;
  for (int pass = 0; pass < kMaxPasses; ++pass) {
    std::string result;
    result.reserve(current.size());
    bool changed = false;

    size_t i = 0;
    size_t const n = current.size();

    while (i < n) {
      char c = current[i];

      // Check for single-line comment: -- or #
      if ((c == '-' && i + 1 < n && current[i + 1] == '-') || c == '#') {
        size_t comment_end = current.find('\n', i);
        if (comment_end == std::string::npos) {
          result.append(current, i, n - i);
          break;
        }
        result.append(current, i, comment_end - i + 1);
        i = comment_end + 1;
        continue;
      }

      // Check for multi-line comment: /* ... */
      if (c == '/' && i + 1 < n && current[i + 1] == '*') {
        size_t comment_end = current.find("*/", i + 2);
        if (comment_end == std::string::npos) {
          result.append(current, i, n - i);
          break;
        }
        result.append(current, i, comment_end + 2 - i);
        i = comment_end + 2;
        continue;
      }

      // Check for string literals and quoted identifiers: '...', "...", `...`
      if (c == '\'' || c == '"' || c == '`') {
        char const quote_char = c;
        result.push_back(c);
        ++i;
        while (i < n) {
          char sc = current[i];
          result.push_back(sc);
          if (sc == '\\' && i + 1 < n) {
            // Escaped character (e.g. \', \", \\)
            ++i;
            result.push_back(current[i]);
            ++i;
          } else if (sc == quote_char) {
            if (i + 1 < n && current[i + 1] == quote_char) {
              // Escaped quote (e.g. '')
              ++i;
              result.push_back(current[i]);
              ++i;
            } else {
              ++i;
              break;
            }
          } else {
            ++i;
          }
        }
        continue;
      }

      // Check for opening brace `{`
      if (c == '{') {
        // Find matching `}` while respecting quotes inside
        size_t start_brace = i;
        size_t j = i + 1;
        int brace_depth = 1;
        bool matched = false;

        while (j < n && brace_depth > 0) {
          char jc = current[j];
          if (jc == '\'' || jc == '"' || jc == '`') {
            char const quote_char = jc;
            size_t const quote_start = j;
            ++j;
            while (j < n) {
              if (current[j] == '\\' && j + 1 < n) {
                // Escaped character inside quotes.
                // In ODBC {escape '\'}, a single raw backslash is enclosed in
                // quotes.
                if (current[j + 1] == quote_char && j == quote_start + 1 &&
                    (j + 2 >= n || current[j + 2] == '}' ||
                     absl::ascii_isspace(current[j + 2]))) {
                  j += 2;
                  break;
                }
                j += 2;
              } else if (current[j] == quote_char) {
                if (j + 1 < n && current[j + 1] == quote_char) {
                  j += 2;
                } else {
                  ++j;
                  break;
                }
              } else {
                ++j;
              }
            }
          } else if (jc == '{') {
            ++brace_depth;
            ++j;
          } else if (jc == '}') {
            --brace_depth;
            if (brace_depth == 0) {
              matched = true;
              break;
            }
            ++j;
          } else {
            ++j;
          }
        }

        if (matched) {
          std::string_view const inner = std::string_view{current}.substr(
              start_brace + 1, j - start_brace - 1);
          std::string replaced = ProcessEscapeContent(inner);
          if (replaced != current.substr(start_brace, j - start_brace + 1)) {
            changed = true;
          }
          if (replaced.empty() && !result.empty() && result.back() == ' ') {
            result.pop_back();
          }
          result.append(replaced);
          i = j + 1;
          continue;
        }

        // No matching brace found, output '{'
        result.push_back(c);
        ++i;
        continue;
      }

      result.push_back(c);
      ++i;
    }

    if (!changed) {
      return result;
    }
    current = std::move(result);
  }

  return current;
}

}  // namespace google::cloud::odbc_bq_driver_internal
