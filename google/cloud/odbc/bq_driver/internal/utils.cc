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

// clang-format off
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <wincrypt.h>
#include <dpapi.h>
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ws2_32.lib")
#else
#include <arpa/inet.h>
#include <iconv.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
// clang-format on

#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_client_interface/odbc_authentication.h"
#include "google/cloud/odbc/bq_client_interface/odbc_bq_client.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/common_options.h"
#include "google/cloud/internal/base64_transforms.h"
#include "google/cloud/internal/getenv.h"
#include "google/cloud/internal/rest_client.h"
#include "google/cloud/internal/rest_context.h"
#include "google/cloud/internal/rest_request.h"
#include "google/cloud/internal/rest_response.h"
#include "google/cloud/internal/sha256_hash.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#ifdef _WIN32
#include <cstdlib>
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

StatusRecordOr<std::shared_ptr<Section>> GetSectionWin(
    std::string const& registry_key, HKEY root_hive, bool log_error) {
  Section section;
  HKEY key_handle;
  LONG status = RegOpenKeyEx(root_hive, LPCSTR(registry_key.c_str()), 0,
                             KEY_READ, &key_handle);
  if (status != ERROR_SUCCESS) {
    std::string msg = "Can't open registry key with path: ";
    msg.append(registry_key);
    if (log_error) {
      LOG(ERROR) << "GetSectionWin::RegOpenKeyEx:: " << msg;
    }
    return StatusRecord{SQLStates::k_HY000(), msg};
  }

  DWORD num_values = 0;
  DWORD longest_data_len = 0;
  status = RegQueryInfoKey(key_handle, NULL, NULL, NULL, NULL, NULL, NULL,
                           &num_values, NULL, &longest_data_len, NULL, NULL);

  std::vector<BYTE> buffer(
      std::max<DWORD>(longest_data_len + 1, kMaxValueNameLen));
  TCHAR property_name[kMaxValueNameLen];
  DWORD buffer_len = kMaxValueNameLen;

  for (int i = 0, status = ERROR_SUCCESS; i < num_values; i++) {
    buffer_len = kMaxValueNameLen;
    DWORD data_len = static_cast<DWORD>(buffer.size());
    property_name[0] = '\0';
    status = RegEnumValue(key_handle, i, property_name, &buffer_len, NULL, NULL,
                          NULL, NULL);
    if (status == ERROR_SUCCESS) {
      buffer[0] = '\0';
      LONG query_status = RegQueryValueEx(key_handle, property_name, 0, NULL,
                                          buffer.data(), &data_len);
      if (query_status == ERROR_SUCCESS) {
        std::string value(reinterpret_cast<char*>(buffer.data()), data_len);
        value.erase(std::find(value.begin(), value.end(), '\0'), value.end());
        std::string property(property_name);
        section[property] = value;
      }
    }
  }
  RegCloseKey(key_handle);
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
  if (user_section.Ok() && !(*user_section)->empty()) {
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
  HKEY key_handle;
  LONG status = RegOpenKeyEx(root_hive, LPCSTR(registry_key.c_str()), 0,
                             KEY_READ, &key_handle);
  if (status != ERROR_SUCCESS) {
    return std::make_shared<Sections>();
  }

  TCHAR subkey_name[kMaxKeyLength];
  DWORD name_len;
  DWORD num_sub_keys = 0;

  status = RegQueryInfoKey(key_handle, NULL, NULL, NULL, &num_sub_keys, NULL,
                           NULL, NULL, NULL, NULL, NULL, NULL);

  if (status != ERROR_SUCCESS) {
    RegCloseKey(key_handle);
    std::string msg = "RegQueryInfoKey failed with error code: ";
    msg.append(registry_key);
    LOG(ERROR) << "ParseConfig::RegQueryInfoKey:: " << msg;
    return StatusRecord{SQLStates::k_HY000(), msg};
  }

  Sections sections;
  // List all the sections
  for (int i = 0; i < num_sub_keys; i++) {
    name_len = kMaxKeyLength;
    status = RegEnumKeyEx(key_handle, i, subkey_name, &name_len, NULL, NULL,
                          NULL, NULL);
    if (status == ERROR_SUCCESS) {
      auto get_sections_response_status = GetSectionWin(
          registry_key + "\\" + std::string(subkey_name), root_hive);
      if (!get_sections_response_status) {
        LOG(ERROR) << "ParseConfig::GetSectionWin:: "
                   << get_sections_response_status.GetStatusRecord().message;
        return get_sections_response_status.GetStatusRecord();
      }
      auto get_sections_response = *get_sections_response_status;
      sections[subkey_name] = *get_sections_response;
    }
  }
  RegCloseKey(key_handle);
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

StatusRecordOr<std::shared_ptr<Sections>> ParseConfig(
    std::string const& file_path) {
  std::ifstream is(file_path);
  is.exceptions(std::ios::badbit);  // Minimal error handling
  Sections sections;
  if (is.is_open()) {
    std::string line;
    std::string current_section_name;
    while (getline(is, line)) {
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
    return std::make_shared<Sections>(sections);
  }
  return std::make_shared<Sections>();
}

#endif  //_WIN32

StatusRecordOr<Section> ParseConnectionString(std::string& str) {
  LOG(INFO) << "ParseConnectionString:: Received connection string: " << str
            << std::endl;
  Section section;
  std::vector<std::string> splits = Split(str, ";");
  for (std::string& property : splits) {
    Trim(property);
    if (property.empty()) {
      continue;
    }
    std::vector<std::string> property_splits = Split(property, "=", 2);
    if (property_splits.size() < 2) {
      LOG(ERROR) << "ParseConnectionString:: Invalid Connection String part: "
                 << property;
      return StatusRecord{SQLStates::k_HY000(), "Invalid Connection String"};
    }
    std::string field = property_splits[0];
    std::string value = Join(property_splits, "", 1);
    Trim(field);
    Trim(value);

    // Remove enclosing curly braces if they exist
    if (!value.empty() && value.front() == '{' && value.back() == '}') {
      value = value.substr(1, value.size() - 2);
    }
    if (field.empty() || value.empty()) {
      continue;
    }
    if (!section.count(field)) {
      section[field] = value;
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
  // https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-widechartomultibyte
  int utf8Length = WideCharToMultiByte(CP_UTF8, 0, utf_16_str.c_str(), -1, NULL,
                                       0, NULL, NULL);
  if (utf8Length == 0) {
    LOG(ERROR) << "Utf16ToUtf8:: Error determining buffer size while "
                  "converting wstring to string";
    return StatusRecord{
        SQLStates::k_HY000(),
        "Error determining buffer size while converting wstring to string"};
  }
  if (sizeof(SQLWCHAR) == 2) {
    utf8Length = utf8Length * sizeof(SQLWCHAR);
  }
  std::string utf8Str(utf8Length, 0);
  // https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-widechartomultibyte
  int result = WideCharToMultiByte(CP_UTF8, 0, utf_16_str.c_str(), -1,
                                   &utf8Str[0], utf8Length, NULL, NULL);
  if (result == 0) {
    LOG(ERROR) << "Utf16ToUtf8:: Error while converting wstring to string";
    return StatusRecord{SQLStates::k_HY000(),
                        "Error while converting wstring to string"};
  }
  return utf8Str;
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
    SQLWCHAR const* in_str, SQLINTEGER in_str_len) {
  if (in_str == nullptr) {
    return StatusRecord{SQLStates::k_HY000(), "in_str string is empty/Null"};
  }

#if defined(_WIN32)
  if (in_str[0] == '\0') {
    return std::string();
  }
  if (in_str_len == SQL_NTS || in_str_len == 0) {
    in_str_len =
        static_cast<SQLINTEGER>(std::char_traits<SQLWCHAR>::length(in_str));
  }
  std::wstring wstr(in_str, in_str + in_str_len);
  return Utf16ToUtf8(wstr);
#else
  switch (GetEffectiveWireEncoding()) {
    case WireEncoding::kUtf32Le:
    case WireEncoding::kDefault: {
      auto const* utf32 = reinterpret_cast<uint32_t const*>(in_str);
      if (utf32[0] == 0) {
        return std::string();
      }
      SQLINTEGER count = in_str_len;
      if (count == SQL_NTS || count == 0) {
        count = 0;
        while (utf32[count] != 0) ++count;
      }
      std::wstring wstr;
      wstr.reserve(count);
      for (SQLINTEGER i = 0; i < count; ++i) {
        wstr.push_back(static_cast<wchar_t>(utf32[i]));
      }
      return Utf16ToUtf8(wstr);
    }
    case WireEncoding::kUtf16Le: {
      auto const* utf16 = reinterpret_cast<uint16_t const*>(in_str);
      if (utf16[0] == 0) {
        return std::string();
      }
      SQLINTEGER count = in_str_len;
      if (count == SQL_NTS || count == 0) {
        count = 0;
        while (utf16[count] != 0) ++count;
      }
      std::wstring wstr;
      wstr.reserve(count);
      for (SQLINTEGER i = 0; i < count; ++i) {
        wstr.push_back(static_cast<wchar_t>(utf16[i]));
      }
      return Utf16ToUtf8(wstr);
    }
    case WireEncoding::kUtf8: {
      auto const* bytes = reinterpret_cast<char const*>(in_str);
      if (bytes[0] == '\0') {
        return std::string();
      }
      if (in_str_len == SQL_NTS || in_str_len == 0) {
        return std::string(bytes);
      }
      return std::string(bytes, in_str_len);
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

StatusRecord PopulateOutputConnectionString(SQLCHAR* out_conn_str,
                                            SQLSMALLINT out_conn_str_buflen,
                                            SQLSMALLINT* out_conn_str_len,
                                            std::string& conn_string,
                                            bool is_conn_str_empty) {
  if (is_conn_str_empty) {
    if (conn_string.empty()) {
      LOG(ERROR)
          << "PopulateOutputConnectionString:: Invalid Connection String";
      return StatusRecord{SQLStates::k_HY000(), "Invalid Connection String"};
    }
  }

  std::string out_tmp_str = conn_string;
  if (!out_tmp_str.empty() && out_tmp_str.back() != ';') {
    out_tmp_str.append(";");
  }

  auto out_str_len = out_tmp_str.length();

  if (out_str_len >= out_conn_str_buflen) {
    strncpy(reinterpret_cast<char*>(out_conn_str), out_tmp_str.c_str(),
            out_conn_str_buflen - 1);
    out_conn_str[out_conn_str_buflen - 1] = '\0';
    if (out_conn_str_len) {
      *out_conn_str_len = out_str_len;
    }
    LOG(ERROR)
        << "PopulateOutputConnectionString:: String data, right truncated";
    return StatusRecord{SQLStates::k_01004(), "String data, right truncated"};
  }
  strncpy(reinterpret_cast<char*>(out_conn_str), out_tmp_str.c_str(),
          out_tmp_str.length());
  out_conn_str[out_tmp_str.length()] = '\0';
  if (out_conn_str_len) {
    *out_conn_str_len = out_tmp_str.length();
  }
  return StatusRecord::Ok();
}

std::string Base64Encode(uint8_t const* data, int length) {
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
  if (lpszAttributes == nullptr) return "";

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
    if (section[kKeyFilePath].empty() && section[kRefreshToken].empty() &&
        !odbc_bigquery_client_interface::IsWorkforcePoolAudience(
            section["BYOID_AudienceUri"]) &&
        !odbc_bigquery_client_interface::IsWorkforcePoolAudience(
            section["BYOID_AudienceUrl"])) {
      return {SQLStates::k_HY000(),
              "Provide a Workforce Pool Audience URI, Refresh Token, or "
              "Config File Path for External Account Authentication."};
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

StatusOr<Options> BuildHttpPostFormOptions(
    odbc_bigquery_client_interface::ConnProps const& conn_props,
    Options options) {
  if (!options.has<::google::cloud::CARootsFilePathOption>()) {
    auto pem_path_or = odbc_bigquery_client_interface::ResolveCARootsFilePath(
        conn_props.ssl_credentials);
    if (!pem_path_or) {
      return Status(StatusCode::kInternal,
                    pem_path_or.GetStatusRecord().message);
    }
    if (!pem_path_or->empty()) {
      options.set<::google::cloud::CARootsFilePathOption>(
          std::move(*pem_path_or));
    }
  }
  if (!options.has<::google::cloud::ProxyOption>() &&
      !conn_props.proxy_options.hostname.empty()) {
    options.set<::google::cloud::ProxyOption>(
        ::google::cloud::ProxyConfig()
            .set_hostname(conn_props.proxy_options.hostname)
            .set_port(conn_props.proxy_options.port)
            .set_username(conn_props.proxy_options.username)
            .set_password(conn_props.proxy_options.password)
            .set_scheme("http"));
  }
  return options;
}

namespace {

using odbc_bigquery_client_interface::ConnProps;
using odbc_bigquery_client_interface::kDefaultOAuthClientId;
using odbc_bigquery_client_interface::kDefaultOAuthClientSecret;
using odbc_bigquery_client_interface::OauthMechanism;

constexpr int kPortSearchStart = 8085;
constexpr int kPortSearchEnd = 8185;
constexpr char kUserAccountScopes[] =
    "openid https://www.googleapis.com/auth/userinfo.email "
    "https://www.googleapis.com/auth/cloud-platform "
    "https://www.googleapis.com/auth/bigquery";
constexpr char kWorkforceScopes[] =
    "https://www.googleapis.com/auth/cloud-platform";

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
void CloseSocket(SocketHandle s) {
  if (s != INVALID_SOCKET) {
    closesocket(s);
  }
}
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
void CloseSocket(SocketHandle s) {
  if (s >= 0) {
    close(s);
  }
}
#endif

struct CachedOAuthSignIn {
  OAuthSignInResult result;
  std::chrono::steady_clock::time_point expires_at =
      std::chrono::steady_clock::time_point::max();
};

std::mutex& InteractiveTokenCacheMutex() {
  static auto* mu = new std::mutex();
  return *mu;
}

std::unordered_map<std::string, CachedOAuthSignIn>& InteractiveTokenCache() {
  static auto* cache = new std::unordered_map<std::string, CachedOAuthSignIn>();
  return *cache;
}

std::atomic<bool>& InteractiveSignInCancelFlag() {
  static std::atomic<bool> cancel_flag{false};
  return cancel_flag;
}

std::string MakeInteractiveTokenCacheKey(ConnProps const& conn_props) {
  return absl::StrCat(
      conn_props.credentials_file_path, "|", conn_props.byoid_aud_url, "|",
      conn_props.gcd.universe_domain, "|", conn_props.universe_cloud_web_domain,
      "|", conn_props.client_id, "|",
      conn_props.use_default_client_credentials ? "1" : "0");
}

#ifdef _WIN32
// ---------------------------------------------------------------------------
// Sign-in cache shared by every process of the Windows user.
//
// The in-memory cache above only lives as long as the process that signed in
// (ODBC Data Source Administrator, Power BI mashup container...). Each sign-in
// is also written to %LOCALAPPDATA%\Google\BigQueryODBC\SignIn, encrypted
// with DPAPI for the current user, so that another process of the same user
// finds it instead of opening the browser again.
// ---------------------------------------------------------------------------

// Short, file-name safe identifier of a cache key.
std::string SignInCacheId(ConnProps const& conn_props) {
  auto const digest = ::google::cloud::internal::Sha256Hash(
      MakeInteractiveTokenCacheKey(conn_props));
  static char const kHex[] = "0123456789abcdef";
  std::string id;
  for (std::size_t i = 0; i < 16 && i < digest.size(); ++i) {
    id.push_back(kHex[digest[i] >> 4]);
    id.push_back(kHex[digest[i] & 0x0F]);
  }
  return id;
}

std::optional<fs::path> SignInCacheDir() {
  auto base = ::google::cloud::internal::GetEnv("LOCALAPPDATA");
  if (!base || base->empty()) return std::nullopt;
  return fs::path(*base) / "Google" / "BigQueryODBC" / "SignIn";
}

std::optional<fs::path> SignInCacheFile(ConnProps const& conn_props) {
  auto dir = SignInCacheDir();
  if (!dir) return std::nullopt;
  return *dir / (SignInCacheId(conn_props) + ".dat");
}

// Encrypts (protect = true) or decrypts data for the current Windows user.
bool DpapiTransform(std::string const& in, std::string& out, bool protect) {
  DATA_BLOB input;
  DATA_BLOB output;
  input.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(in.data()));
  input.cbData = static_cast<DWORD>(in.size());
  BOOL const ok =
      protect ? CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr,
                                 CRYPTPROTECT_UI_FORBIDDEN, &output)
              : CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                                   CRYPTPROTECT_UI_FORBIDDEN, &output);
  if (!ok) return false;
  out.assign(reinterpret_cast<char*>(output.pbData), output.cbData);
  SecureZeroMemory(output.pbData, output.cbData);
  LocalFree(output.pbData);
  return true;
}

// expires_at_unix: 0 when the entry holds a refresh token (no fixed expiry).
void StoreSignInOnDisk(ConnProps const& conn_props,
                       OAuthSignInResult const& result,
                       std::int64_t expires_at_unix) {
  auto file = SignInCacheFile(conn_props);
  if (!file) return;
  nlohmann::json json = {
      {"refresh_token", result.refresh_token},
      {"access_token", result.access_token},
      {"expires_at", expires_at_unix},
      {"client_id", result.client_id},
      {"client_secret", result.client_secret},
      {"token_url", result.token_url},
      {"audience", result.audience},
      {"universe_domain", result.universe_domain},
      {"is_workforce", result.is_workforce},
  };
  std::string encrypted;
  if (!DpapiTransform(json.dump(), encrypted, /*protect=*/true)) {
    LOG(WARNING) << "StoreSignInOnDisk:: CryptProtectData failed: "
                 << GetLastError();
    return;
  }
  std::error_code ec;
  fs::create_directories(file->parent_path(), ec);
  // Written next to the target then renamed, so that a process reading the
  // cache never sees half a file.
  fs::path const tmp = fs::path(file->string() + ".tmp" +
                                std::to_string(GetCurrentProcessId()));
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      LOG(WARNING) << "StoreSignInOnDisk:: cannot write " << tmp.string();
      return;
    }
    out.write(encrypted.data(), static_cast<std::streamsize>(encrypted.size()));
  }
  fs::rename(tmp, *file, ec);
  if (ec) {
    LOG(WARNING) << "StoreSignInOnDisk:: " << ec.message();
    fs::remove(tmp, ec);
  }
}

std::optional<CachedOAuthSignIn> LoadSignInFromDisk(
    ConnProps const& conn_props) {
  auto file = SignInCacheFile(conn_props);
  if (!file) return std::nullopt;
  std::ifstream in(*file, std::ios::binary);
  if (!in) return std::nullopt;
  std::string encrypted((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
  std::string plain;
  if (!DpapiTransform(encrypted, plain, /*protect=*/false)) {
    LOG(WARNING) << "LoadSignInFromDisk:: CryptUnprotectData failed: "
                 << GetLastError();
    return std::nullopt;
  }
  auto json = nlohmann::json::parse(plain, nullptr, false);
  SecureZeroMemory(plain.data(), plain.size());
  if (!json.is_object()) return std::nullopt;

  CachedOAuthSignIn cached;
  cached.result.refresh_token = json.value("refresh_token", "");
  cached.result.access_token = json.value("access_token", "");
  cached.result.client_id = json.value("client_id", "");
  cached.result.client_secret = json.value("client_secret", "");
  cached.result.token_url = json.value("token_url", "");
  cached.result.audience = json.value("audience", "");
  cached.result.universe_domain = json.value("universe_domain", "");
  cached.result.is_workforce = json.value("is_workforce", false);
  std::int64_t const expires_at_unix = json.value("expires_at", 0LL);
  if (cached.result.refresh_token.empty()) {
    if (cached.result.access_token.empty() || expires_at_unix <= 0) {
      return std::nullopt;
    }
    auto const remaining =
        std::chrono::system_clock::from_time_t(
            static_cast<std::time_t>(expires_at_unix)) -
        std::chrono::system_clock::now();
    cached.result.expires_in =
        std::chrono::duration_cast<std::chrono::seconds>(remaining).count();
    cached.expires_at =
        std::chrono::steady_clock::now() +
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            remaining);
  }
  return cached;
}

void RemoveSignInFromDisk(ConnProps const& conn_props) {
  auto file = SignInCacheFile(conn_props);
  if (!file) return;
  std::error_code ec;
  fs::remove(*file, ec);
}

// Serialises sign-ins for one cache key across threads and processes of the
// Windows session: Power BI opens several connections at once, and only the
// first one may open the browser. The others wait, then find its result.
class SignInLock {
 public:
  explicit SignInLock(ConnProps const& conn_props) {
    std::string const name =
        "Local\\GoogleBigQueryOdbcSignIn-" + SignInCacheId(conn_props);
    handle_ = CreateMutexA(nullptr, FALSE, name.c_str());
    if (handle_ == nullptr) return;
    // Longer than the browser wait of RunInteractiveOAuthSignIn (120 s).
    DWORD const wait = WaitForSingleObject(handle_, 180 * 1000);
    owned_ = (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED);
  }
  ~SignInLock() {
    if (owned_) ReleaseMutex(handle_);
    if (handle_ != nullptr) CloseHandle(handle_);
  }
  SignInLock(SignInLock const&) = delete;
  SignInLock& operator=(SignInLock const&) = delete;

 private:
  HANDLE handle_ = nullptr;
  bool owned_ = false;
};
#endif  // _WIN32

std::string GenerateRandomUrlSafeToken(std::size_t num_bytes) {
  std::vector<std::uint8_t> bytes(num_bytes);
  std::random_device rd;
  for (std::size_t i = 0; i < num_bytes;) {
    unsigned int word = rd();
    for (int shift = 0; shift < 32 && i < num_bytes; shift += 8, ++i) {
      bytes[i] = static_cast<std::uint8_t>((word >> shift) & 0xFF);
    }
  }
  return ::google::cloud::internal::UrlsafeBase64Encode(bytes);
}

std::string UrlEncodeComponent(std::string const& input) {
  std::ostringstream escaped;
  escaped << std::hex << std::uppercase << std::setfill('0');
  for (unsigned char c : input) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      escaped << static_cast<char>(c);
    } else {
      escaped << '%' << std::setw(2) << static_cast<int>(c);
    }
  }
  return escaped.str();
}

std::string UrlDecodeComponent(std::string const& input) {
  std::string out;
  out.reserve(input.size());
  for (std::size_t i = 0; i < input.size(); ++i) {
    if (input[i] == '+') {
      out.push_back(' ');
    } else if (input[i] == '%' && i + 2 < input.size() &&
               std::isxdigit(static_cast<unsigned char>(input[i + 1])) &&
               std::isxdigit(static_cast<unsigned char>(input[i + 2]))) {
      int value = std::stoi(input.substr(i + 1, 2), nullptr, 16);
      out.push_back(static_cast<char>(value));
      i += 2;
    } else {
      out.push_back(input[i]);
    }
  }
  return out;
}

std::unordered_map<std::string, std::string> ParseQueryString(
    std::string const& query) {
  std::unordered_map<std::string, std::string> params;
  std::size_t start = 0;
  while (start <= query.size()) {
    std::size_t amp = query.find('&', start);
    std::string pair = (amp == std::string::npos)
                           ? query.substr(start)
                           : query.substr(start, amp - start);
    if (!pair.empty()) {
      std::size_t eq = pair.find('=');
      if (eq == std::string::npos) {
        params[UrlDecodeComponent(pair)] = "";
      } else {
        params[UrlDecodeComponent(pair.substr(0, eq))] =
            UrlDecodeComponent(pair.substr(eq + 1));
      }
    }
    if (amp == std::string::npos) break;
    start = amp + 1;
  }
  return params;
}

std::string BuildUrlWithQuery(
    std::string const& base_url,
    std::vector<std::pair<std::string, std::string>> const& params) {
  std::ostringstream oss;
  oss << base_url;
  char sep = !absl::StrContains(base_url, '?') ? '?' : '&';
  for (auto const& [k, v] : params) {
    oss << sep << UrlEncodeComponent(k) << '=' << UrlEncodeComponent(v);
    sep = '&';
  }
  return oss.str();
}

std::string NormalizeWorkforceAudience(std::string const& audience) {
  if (absl::StartsWith(audience, "locations/")) {
    return "//iam.googleapis.com/" + audience;
  }
  return audience;
}

bool IsHttpsUrl(std::string const& url) {
  for (unsigned char c : url) {
    if (c < 0x20 || c == 0x7F) return false;
  }
  return absl::StartsWith(url, "https://");
}

bool IsAllowedEndpointUrl(std::string const& url) {
  for (unsigned char c : url) {
    if (c < 0x20 || c == 0x7F) return false;
  }
  return absl::StartsWith(url, "https://") ||
         absl::StartsWith(url, "http://localhost:") ||
         absl::StartsWith(url, "http://127.0.0.1:");
}

StatusRecord LaunchSystemBrowser(std::string const& url) {
  if (!IsHttpsUrl(url)) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Refusing to launch browser for non-HTTPS URL"};
  }
#ifdef _WIN32
  HINSTANCE res = ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr,
                                SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(res) <= 32) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Failed to open system browser for authentication"};
  }
  return StatusRecord::Ok();
#else
  pid_t pid = fork();
  if (pid < 0) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Failed to fork process to open system browser"};
  }
  if (pid == 0) {
#ifdef __APPLE__
    execlp("open", "open", url.c_str(), static_cast<char*>(nullptr));
#else
    execlp("xdg-open", "xdg-open", url.c_str(), static_cast<char*>(nullptr));
#endif
    _exit(127);
  }
  int status = 0;
  waitpid(pid, &status, WNOHANG);
  return StatusRecord::Ok();
#endif
}

struct LoopbackServer {
  SocketHandle listen_sock = kInvalidSocket;
  int port = 0;
#ifdef _WIN32
  bool wsa_initialized = false;
#endif
  ~LoopbackServer() {
    CloseSocket(listen_sock);
#ifdef _WIN32
    if (wsa_initialized) {
      WSACleanup();
    }
#endif
  }
};

StatusRecord StartLoopbackServer(LoopbackServer& server) {
#ifdef _WIN32
  WSADATA wsa_data;
  if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Failed to initialize Winsock for OAuth callback"};
  }
  server.wsa_initialized = true;
#endif

  auto try_bind = [&](int candidate_port) -> bool {
    SocketHandle s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidSocket) return false;
#ifdef _WIN32
    int exclusive = 1;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
               reinterpret_cast<char const*>(&exclusive), sizeof(exclusive));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<std::uint16_t>(candidate_port));
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(s, 8) != 0) {
      CloseSocket(s);
      return false;
    }
    socklen_t addr_len = sizeof(addr);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addr_len) != 0) {
      CloseSocket(s);
      return false;
    }
    server.listen_sock = s;
    server.port = ntohs(addr.sin_port);
    return true;
  };

  for (int p = kPortSearchStart; p < kPortSearchEnd; ++p) {
    if (try_bind(p)) return StatusRecord::Ok();
  }
  if (try_bind(0)) return StatusRecord::Ok();

  return StatusRecord{
      SQLStates::k_HY000(),
      "Failed to bind local loopback server for OAuth redirect"};
}

void SendHttpHtmlResponse(SocketHandle client_sock, int status_code,
                          char const* status_text, std::string const& body) {
  std::ostringstream resp;
  resp << "HTTP/1.1 " << status_code << ' ' << status_text << "\r\n"
       << "Content-Type: text/html; charset=utf-8\r\n"
       << "Cache-Control: no-store\r\n"
       << "Content-Length: " << body.size() << "\r\n"
       << "Connection: close\r\n\r\n"
       << body;
  std::string wire = resp.str();
  send(client_sock, wire.data(), static_cast<int>(wire.size()), 0);
#ifdef _WIN32
  shutdown(client_sock, SD_SEND);
#else
  shutdown(client_sock, SHUT_WR);
#endif
}

StatusRecordOr<std::string> WaitForOAuthAuthorizationCode(
    SocketHandle listen_sock, std::string const& expected_state,
    std::chrono::seconds timeout) {
  auto const deadline = std::chrono::steady_clock::now() + timeout;
  std::vector<SocketHandle> clients;
  auto cleanup_clients = [&]() {
    for (SocketHandle c : clients) {
      CloseSocket(c);
    }
    clients.clear();
  };

  while (true) {
    if (InteractiveSignInCancelFlag().load(std::memory_order_relaxed)) {
      cleanup_clients();
      return StatusRecord{SQLStates::k_HY000(),
                          "Interactive OAuth sign-in was cancelled"};
    }
    auto const now = std::chrono::steady_clock::now();
    if (now >= deadline) {
      cleanup_clients();
      return StatusRecord{
          SQLStates::k_HY000(),
          "Timed out waiting for browser authentication callback"};
    }
    auto const remaining_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    auto const wait_ms =
        std::min<std::int64_t>(std::max<std::int64_t>(remaining_ms, 1), 100);

    fd_set read_fds;
    FD_ZERO(&read_fds);
    FD_SET(listen_sock, &read_fds);
    SocketHandle max_fd = listen_sock;
    for (SocketHandle c : clients) {
      FD_SET(c, &read_fds);
      if (c > max_fd) max_fd = c;
    }

    timeval tv{};
    tv.tv_sec = static_cast<decltype(tv.tv_sec)>(wait_ms / 1000);
    tv.tv_usec = static_cast<decltype(tv.tv_usec)>((wait_ms % 1000) * 1000);

    int ready =
        select(static_cast<int>(max_fd) + 1, &read_fds, nullptr, nullptr, &tv);
    if (ready < 0) {
#ifndef _WIN32
      if (errno == EINTR) continue;
#endif
      cleanup_clients();
      return StatusRecord{SQLStates::k_HY000(),
                          "Error waiting for OAuth redirect on local socket"};
    }
    if (ready == 0) {
      continue;
    }

    if (FD_ISSET(listen_sock, &read_fds)) {
      SocketHandle c = accept(listen_sock, nullptr, nullptr);
      if (c != kInvalidSocket) {
        clients.push_back(c);
      }
    }

    for (auto it = clients.begin(); it != clients.end();) {
      SocketHandle c = *it;
      if (!FD_ISSET(c, &read_fds)) {
        ++it;
        continue;
      }

      char buf[8192];
      int n = recv(c, buf, sizeof(buf) - 1, 0);
      if (n <= 0) {
        CloseSocket(c);
        it = clients.erase(it);
        continue;
      }
      buf[n] = '\0';
      std::string req(buf, static_cast<std::size_t>(n));

      std::size_t line_end = req.find("\r\n");
      std::string req_line =
          (line_end == std::string::npos) ? req : req.substr(0, line_end);
      std::istringstream iss(req_line);
      std::string method;
      std::string target;
      iss >> method >> target;

      if (absl::StartsWith(target, "/favicon.ico")) {
        SendHttpHtmlResponse(c, 404, "Not Found", "");
        CloseSocket(c);
        it = clients.erase(it);
        continue;
      }

      std::size_t qpos = target.find('?');
      std::string query =
          (qpos == std::string::npos) ? "" : target.substr(qpos + 1);
      auto params = ParseQueryString(query);

      if (params.count("error") != 0 && !params["error"].empty()) {
        std::string err_msg = "OAuth authorization failed: " + params["error"];
        if (!params["error_description"].empty()) {
          err_msg += " (" + params["error_description"] + ")";
        }
        SendHttpHtmlResponse(
            c, 200, "OK",
            "<html><body><h3>Authentication failed</h3><p>You may close this "
            "window and return to your application.</p></body></html>");
        cleanup_clients();
        return StatusRecord{SQLStates::k_28000(), err_msg};
      }

      auto code_it = params.find("code");
      if (code_it == params.end() || code_it->second.empty()) {
        SendHttpHtmlResponse(
            c, 400, "Bad Request",
            "<html><body>Invalid OAuth callback.</body></html>");
        CloseSocket(c);
        it = clients.erase(it);
        continue;
      }

      if (params["state"] != expected_state) {
        SendHttpHtmlResponse(
            c, 400, "Bad Request",
            "<html><body>Invalid OAuth state parameter.</body></html>");
        cleanup_clients();
        return StatusRecord{SQLStates::k_28000(),
                            "OAuth state mismatch in authorization callback"};
      }

      SendHttpHtmlResponse(
          c, 200, "OK",
          "<html><body><h3>Authentication complete</h3><p>You have signed in "
          "successfully. You may close this browser window and return to your "
          "application.</p></body></html>");
      std::string auth_code = code_it->second;
      cleanup_clients();
      return auth_code;
    }
  }
}

StatusOr<std::string> DefaultHttpPostForm(
    ConnProps const& conn_props, Options options, std::string const& url,
    std::vector<std::pair<std::string, std::string>> const& headers,
    std::vector<std::pair<std::string, std::string>> const& form_data) {
  auto resolved_options =
      BuildHttpPostFormOptions(conn_props, std::move(options));
  if (!resolved_options) return std::move(resolved_options).status();
  auto client = ::google::cloud::rest_internal::MakeDefaultRestClient(
      "", *resolved_options);
  ::google::cloud::rest_internal::RestRequest request(url);
  request.AddHeader("content-type", "application/x-www-form-urlencoded");
  for (auto const& [k, v] : headers) {
    request.AddHeader(k, v);
  }
  ::google::cloud::rest_internal::RestContext context;
  auto response = client->Post(context, request, form_data);
  if (!response) return std::move(response).status();
  if (::google::cloud::rest_internal::IsHttpError(**response)) {
    return ::google::cloud::rest_internal::AsStatus(std::move(**response));
  }
  return ::google::cloud::rest_internal::ReadAll(
      std::move(**response).ExtractPayload());
}

std::string EncodeBasicAuthHeader(std::string const& client_id,
                                  std::string const& client_secret) {
  ::google::cloud::internal::Base64Encoder encoder;
  for (unsigned char const c : absl::StrCat(client_id, ":", client_secret)) {
    encoder.PushBack(c);
  }
  return absl::StrCat("Basic ", std::move(encoder).FlushAndPad());
}

struct ResolvedOAuthFlowConfig {
  bool is_workforce = false;
  std::string auth_url;
  std::string token_url;
  std::string client_id;
  std::string client_secret;
  std::string audience;
  std::string provider_name;
  std::string universe_domain;
};

StatusRecord ResolveInteractiveClientCredentials(
    ConnProps const& conn_props, bool is_workforce, std::string& client_id_out,
    std::string& client_secret_out) {
  if (!conn_props.use_default_client_credentials) {
    if (conn_props.client_id.empty() || conn_props.client_secret.empty()) {
      return StatusRecord{SQLStates::k_HY000(),
                          "ClientId and ClientSecret must be provided when "
                          "UseDefaultClientCredentials is disabled"};
    }
    client_id_out = conn_props.client_id;
    client_secret_out = conn_props.client_secret;
    return StatusRecord::Ok();
  }
  if (!conn_props.client_id.empty() && !conn_props.client_secret.empty()) {
    client_id_out = conn_props.client_id;
    client_secret_out = conn_props.client_secret;
    return StatusRecord::Ok();
  }
  if (is_workforce) {
    client_id_out = odbc_bigquery_client_interface::kDefaultWifOAuthClientId;
    client_secret_out =
        odbc_bigquery_client_interface::kDefaultWifOAuthClientSecret;
  } else {
    client_id_out = kDefaultOAuthClientId;
    client_secret_out = kDefaultOAuthClientSecret;
  }
  return StatusRecord::Ok();
}

StatusRecordOr<ResolvedOAuthFlowConfig> ResolveOAuthFlowConfig(
    ConnProps const& conn_props) {
  ResolvedOAuthFlowConfig cfg;
  cfg.universe_domain =
      !conn_props.gcd.universe_domain.empty()
          ? conn_props.gcd.universe_domain
          : odbc_bigquery_client_interface::kDefaultUniverseDomain;
  std::string web_domain =
      !conn_props.universe_cloud_web_domain.empty()
          ? conn_props.universe_cloud_web_domain
          : odbc_bigquery_client_interface::kDefaultUniverseCloudWebDomain;

  if (!conn_props.credentials_file_path.empty()) {
    std::ifstream ifs(conn_props.credentials_file_path);
    if (!ifs) {
      return StatusRecord{SQLStates::k_HY000(),
                          "Could not open External Account key file: " +
                              conn_props.credentials_file_path};
    }
    std::string contents((std::istreambuf_iterator<char>(ifs)),
                         std::istreambuf_iterator<char>());
    auto json = nlohmann::json::parse(contents, nullptr, false);
    if (!json.is_object()) {
      return StatusRecord{
          SQLStates::k_HY000(),
          "Login configuration file is not a valid JSON object"};
    }
    if (json.value("type", "") ==
        "external_account_authorized_user_login_config") {
      cfg.is_workforce = true;
      std::string ud_json = json.value("universe_domain", "");
      if (!ud_json.empty()) cfg.universe_domain = ud_json;
      std::string wd_json = json.value("universe_cloud_web_domain", "");
      if (!wd_json.empty()) web_domain = wd_json;

      if (!odbc_bigquery_client_interface::IsValidDomainName(
              cfg.universe_domain)) {
        return StatusRecord{SQLStates::k_HY000(),
                            "Invalid UniverseDomain: " + cfg.universe_domain};
      }
      if (!odbc_bigquery_client_interface::IsValidDomainName(web_domain)) {
        return StatusRecord{SQLStates::k_HY000(),
                            "Invalid UniverseCloudWebDomain: " + web_domain};
      }

      cfg.audience = NormalizeWorkforceAudience(json.value("audience", ""));
      auto provider_or =
          odbc_bigquery_client_interface::ExtractWorkforceProviderName(
              cfg.audience);
      if (!provider_or) return provider_or.GetStatusRecord();
      cfg.provider_name = *provider_or;

      cfg.auth_url = json.value(
          "auth_url", absl::StrCat("https://auth.", web_domain, "/authorize"));
      cfg.token_url = json.value(
          "token_url",
          absl::StrCat("https://sts.", cfg.universe_domain, "/v1/oauthtoken"));

      auto status = ResolveInteractiveClientCredentials(
          conn_props, /*is_workforce=*/true, cfg.client_id, cfg.client_secret);
      if (!status.ok()) return status;
      return cfg;
    }
  }

  if (!odbc_bigquery_client_interface::IsValidDomainName(cfg.universe_domain)) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Invalid UniverseDomain: " + cfg.universe_domain};
  }
  if (!odbc_bigquery_client_interface::IsValidDomainName(web_domain)) {
    return StatusRecord{SQLStates::k_HY000(),
                        "Invalid UniverseCloudWebDomain: " + web_domain};
  }

  if (odbc_bigquery_client_interface::IsWorkforcePoolAudience(
          conn_props.byoid_aud_url)) {
    cfg.is_workforce = true;
    cfg.audience = NormalizeWorkforceAudience(conn_props.byoid_aud_url);
    auto provider_or =
        odbc_bigquery_client_interface::ExtractWorkforceProviderName(
            cfg.audience);
    if (!provider_or) return provider_or.GetStatusRecord();
    cfg.provider_name = *provider_or;
    cfg.auth_url = absl::StrCat("https://auth.", web_domain, "/authorize");
    if (!conn_props.byoid_token_url.empty() &&
        conn_props.byoid_token_url !=
            odbc_bigquery_client_interface::kDefaultTokenUrl) {
      cfg.token_url = conn_props.byoid_token_url;
    } else {
      cfg.token_url =
          absl::StrCat("https://sts.", cfg.universe_domain, "/v1/oauthtoken");
    }
    auto status = ResolveInteractiveClientCredentials(
        conn_props, /*is_workforce=*/true, cfg.client_id, cfg.client_secret);
    if (!status.ok()) return status;
    return cfg;
  }

  if (cfg.universe_domain !=
      odbc_bigquery_client_interface::kDefaultUniverseDomain) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "Interactive user authentication in custom universe domain '" +
            cfg.universe_domain +
            "' requires Workforce Identity Federation configuration "
            "(BYOID_AudienceUri or login config file)."};
  }

  cfg.is_workforce = false;
  cfg.auth_url = kDefaultOAuthAuthUrl;
  cfg.token_url = kDefaultOAuthTokenUrl;
  auto status = ResolveInteractiveClientCredentials(
      conn_props, /*is_workforce=*/false, cfg.client_id, cfg.client_secret);
  if (!status.ok()) return status;
  return cfg;
}

std::string FindAdcCredentialsFilePath() {
  if (auto env_adc =
          ::google::cloud::internal::GetEnv("GOOGLE_APPLICATION_CREDENTIALS");
      env_adc && !env_adc->empty()) {
    return *env_adc;
  }
  if (auto override_adc =
          ::google::cloud::internal::GetEnv("GOOGLE_GCLOUD_ADC_PATH_OVERRIDE");
      override_adc && !override_adc->empty()) {
    return *override_adc;
  }
#ifdef _WIN32
  if (auto appdata = ::google::cloud::internal::GetEnv("APPDATA");
      appdata && !appdata->empty()) {
    return *appdata + "\\gcloud\\application_default_credentials.json";
  }
#else
  if (auto home = ::google::cloud::internal::GetEnv("HOME");
      home && !home->empty()) {
    return *home + "/.config/gcloud/application_default_credentials.json";
  }
#endif
  return {};
}

bool TryParseJsonFile(std::string const& path, nlohmann::json& out) {
  if (path.empty()) return false;
  std::ifstream ifs(path);
  if (!ifs) return false;
  std::string contents((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
  out = nlohmann::json::parse(contents, nullptr, false);
  return out.is_object();
}

}  // namespace

std::string GeneratePkceCodeVerifier() {
  // 48 random bytes -> 64 unpadded base64url chars (RFC 7636 requires 43..128).
  return GenerateRandomUrlSafeToken(48);
}

std::string ComputePkceCodeChallenge(std::string const& code_verifier) {
  auto const digest = ::google::cloud::internal::Sha256Hash(code_verifier);
  return ::google::cloud::internal::UrlsafeBase64Encode(digest);
}

void ClearInteractiveOAuthTokenCache() {
  std::lock_guard<std::mutex> lk(InteractiveTokenCacheMutex());
  InteractiveTokenCache().clear();
#ifdef _WIN32
  if (auto dir = SignInCacheDir()) {
    std::error_code ec;
    fs::remove_all(*dir, ec);
  }
#endif
}

void ForgetInteractiveOAuthSignIn(ConnProps const& conn_props,
                                  std::string const& failed_refresh_token,
                                  std::string const& failed_access_token) {
  // Only the entry holding the token that failed is dropped: another process
  // may have just stored a fresh one under the same key.
  auto const holds_failed_token = [&](OAuthSignInResult const& r) {
    return (!failed_refresh_token.empty() &&
            r.refresh_token == failed_refresh_token) ||
           (!failed_access_token.empty() &&
            r.access_token == failed_access_token);
  };
  std::string const cache_key = MakeInteractiveTokenCacheKey(conn_props);
  {
    std::lock_guard<std::mutex> lk(InteractiveTokenCacheMutex());
    auto it = InteractiveTokenCache().find(cache_key);
    if (it != InteractiveTokenCache().end() &&
        holds_failed_token(it->second.result)) {
      InteractiveTokenCache().erase(it);
    }
  }
#ifdef _WIN32
  if (auto on_disk = LoadSignInFromDisk(conn_props);
      on_disk && holds_failed_token(on_disk->result)) {
    RemoveSignInFromDisk(conn_props);
  }
#endif
}

bool IsInteractiveDesktopSession() {
#ifdef _WIN32
  // Session 0 hosts services (on-premises data gateway, Report Server...):
  // nobody would see the browser there.
  DWORD session_id = 0;
  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session_id) ||
      session_id == 0) {
    return false;
  }
  USEROBJECTFLAGS flags{};
  HWINSTA station = GetProcessWindowStation();
  if (station == nullptr ||
      !GetUserObjectInformation(station, UOI_FLAGS, &flags, sizeof(flags),
                                nullptr)) {
    return false;
  }
  return (flags.dwFlags & WSF_VISIBLE) != 0;
#else
  return true;
#endif
}

void CancelInteractiveOAuthSignIn() {
  InteractiveSignInCancelFlag().store(true, std::memory_order_relaxed);
}

std::optional<OAuthSignInResult> GetCachedInteractiveOAuthSignIn(
    ConnProps const& conn_props) {
  std::string const cache_key = MakeInteractiveTokenCacheKey(conn_props);
  auto const now = std::chrono::steady_clock::now();
  auto const usable = [&now](CachedOAuthSignIn const& c) {
    return !c.result.refresh_token.empty() ||
           (!c.result.access_token.empty() &&
            now + std::chrono::seconds(60) < c.expires_at);
  };
  std::lock_guard<std::mutex> lk(InteractiveTokenCacheMutex());
  auto it = InteractiveTokenCache().find(cache_key);
  if (it != InteractiveTokenCache().end() && usable(it->second)) {
    return it->second.result;
  }
#ifdef _WIN32
  // Signed in by another process of this user (or before a restart).
  if (auto on_disk = LoadSignInFromDisk(conn_props);
      on_disk && usable(*on_disk)) {
    InteractiveTokenCache()[cache_key] = *on_disk;
    return on_disk->result;
  }
#endif
  return std::nullopt;
}

StatusRecordOr<OAuthSignInResult> GetOrRunInteractiveOAuthSignIn(
    ConnProps const& conn_props, Options const& options) {
  if (auto cached = GetCachedInteractiveOAuthSignIn(conn_props)) {
    return *cached;
  }
#ifdef _WIN32
  SignInLock lock(conn_props);
  // Another connection may have signed in while this one was waiting.
  if (auto cached = GetCachedInteractiveOAuthSignIn(conn_props)) {
    return *cached;
  }
#endif
  return RunInteractiveOAuthSignIn(conn_props, options);
}

StatusRecordOr<OAuthSignInResult> RunInteractiveOAuthSignIn(
    ConnProps const& conn_props, Options const& options,
    BrowserLauncher browser_launcher, HttpPostFormFn http_post_fn,
    std::chrono::seconds timeout) {
  InteractiveSignInCancelFlag().store(false, std::memory_order_relaxed);
  auto cfg_or = ResolveOAuthFlowConfig(conn_props);
  if (!cfg_or) return cfg_or.GetStatusRecord();
  auto const& cfg = *cfg_or;

  if (!IsAllowedEndpointUrl(cfg.auth_url) ||
      !IsAllowedEndpointUrl(cfg.token_url)) {
    return StatusRecord{SQLStates::k_HY000(),
                        "OAuth authorization and token URLs must use HTTPS"};
  }

  LoopbackServer server;
  auto server_status = StartLoopbackServer(server);
  if (!server_status.ok()) return server_status;

  std::string const redirect_uri =
      absl::StrCat("http://localhost:", server.port, "/");
  std::string const code_verifier = GeneratePkceCodeVerifier();
  std::string const code_challenge = ComputePkceCodeChallenge(code_verifier);
  std::string const state = GenerateRandomUrlSafeToken(24);

  std::vector<std::pair<std::string, std::string>> auth_params = {
      {"response_type", "code"},
      {"client_id", cfg.client_id},
      {"redirect_uri", redirect_uri},
      {"scope", cfg.is_workforce ? kWorkforceScopes : kUserAccountScopes},
      {"state", state},
      {"code_challenge", code_challenge},
      {"code_challenge_method", "S256"},
  };
  if (cfg.is_workforce) {
    auth_params.emplace_back("provider_name", cfg.provider_name);
  } else {
    auth_params.emplace_back("access_type", "offline");
    auth_params.emplace_back("prompt", "consent");
  }

  std::string const full_auth_url =
      BuildUrlWithQuery(cfg.auth_url, auth_params);
  auto launcher = browser_launcher ? std::move(browser_launcher)
                                   : BrowserLauncher(LaunchSystemBrowser);
  auto launch_status = launcher(full_auth_url);
  if (!launch_status.ok()) return launch_status;

  auto code_or =
      WaitForOAuthAuthorizationCode(server.listen_sock, state, timeout);
  if (!code_or) return code_or.GetStatusRecord();

  std::vector<std::pair<std::string, std::string>> headers;
  std::vector<std::pair<std::string, std::string>> form_data = {
      {"grant_type", "authorization_code"},
      {"code", *code_or},
      {"redirect_uri", redirect_uri},
      {"code_verifier", code_verifier},
  };
  if (cfg.is_workforce) {
    headers.emplace_back(
        "Authorization",
        EncodeBasicAuthHeader(cfg.client_id, cfg.client_secret));
  } else {
    form_data.emplace_back("client_id", cfg.client_id);
    form_data.emplace_back("client_secret", cfg.client_secret);
  }

  auto post_fn =
      http_post_fn
          ? std::move(http_post_fn)
          : HttpPostFormFn([&conn_props, &options](auto const& u, auto const& h,
                                                   auto const& f) {
              return DefaultHttpPostForm(conn_props, options, u, h, f);
            });

  StatusOr<std::string> token_payload =
      post_fn(cfg.token_url, headers, form_data);
  if (!token_payload) {
    return StatusRecord::ConvertFrom(token_payload.status());
  }

  auto token_json = nlohmann::json::parse(*token_payload, nullptr, false);
  if (!token_json.is_object()) {
    return StatusRecord{
        SQLStates::k_HY000(),
        "OAuth token exchange response could not be parsed as JSON"};
  }
  if (token_json.contains("error")) {
    std::string err = token_json.value("error", "oauth_error");
    std::string desc = token_json.value("error_description", "");
    return StatusRecord{SQLStates::k_28000(),
                        desc.empty() ? ("OAuth token exchange failed: " + err)
                                     : ("OAuth token exchange failed: " + err +
                                        " (" + desc + ")")};
  }

  OAuthSignInResult result;
  result.is_workforce = cfg.is_workforce;
  result.client_id = cfg.client_id;
  result.client_secret = cfg.client_secret;
  result.token_url = cfg.token_url;
  result.audience = cfg.audience;
  result.universe_domain = cfg.universe_domain;
  result.refresh_token = token_json.value("refresh_token", "");
  result.access_token = token_json.value("access_token", "");
  if (token_json.contains("expires_in") &&
      token_json["expires_in"].is_number_integer()) {
    result.expires_in = token_json["expires_in"].get<std::int64_t>();
  }

  if (!cfg.is_workforce && result.refresh_token.empty()) {
    return StatusRecord{SQLStates::k_28000(),
                        "OAuth token exchange did not return a refresh_token"};
  }
  if (cfg.is_workforce && result.refresh_token.empty() &&
      result.access_token.empty()) {
    return StatusRecord{SQLStates::k_28000(),
                        "Workforce OAuth token exchange did not return tokens"};
  }

  if (!result.refresh_token.empty() || !result.access_token.empty()) {
    CachedOAuthSignIn cached;
    cached.result = result;
    std::int64_t expires_at_unix = 0;
    if (result.refresh_token.empty()) {
      std::int64_t const ttl_secs =
          result.expires_in > 0 ? result.expires_in : 3600;
      cached.expires_at =
          std::chrono::steady_clock::now() + std::chrono::seconds(ttl_secs);
      expires_at_unix = static_cast<std::int64_t>(
                            std::chrono::system_clock::to_time_t(
                                std::chrono::system_clock::now())) +
                        ttl_secs;
    }
#ifdef _WIN32
    StoreSignInOnDisk(conn_props, result, expires_at_unix);
#else
    (void)expires_at_unix;
#endif
    std::lock_guard<std::mutex> lk(InteractiveTokenCacheMutex());
    InteractiveTokenCache()[MakeInteractiveTokenCacheKey(conn_props)] =
        std::move(cached);
  }
  return result;
}

void ResolveCredentialMetadata(ConnProps const& conn_props,
                               std::string& universe_domain_out,
                               std::string& user_project_out) {
  universe_domain_out = conn_props.gcd.universe_domain;
  user_project_out = !conn_props.quota_project_id.empty()
                         ? conn_props.quota_project_id
                         : conn_props.byoid_pool_user_project;

  std::string json_path = conn_props.credentials_file_path;
  if (json_path.empty() &&
      conn_props.auth_mechanism == OauthMechanism::kApplicationDefault) {
    json_path = FindAdcCredentialsFilePath();
  }
  nlohmann::json json;
  if (!TryParseJsonFile(json_path, json)) return;

  if (universe_domain_out.empty()) {
    universe_domain_out = json.value("universe_domain", "");
  }
  if (user_project_out.empty()) {
    user_project_out = json.value("quota_project_id", "");
    if (user_project_out.empty()) {
      user_project_out = json.value("workforce_pool_user_project", "");
    }
  }
}

}  // namespace google::cloud::odbc_bq_driver_internal
