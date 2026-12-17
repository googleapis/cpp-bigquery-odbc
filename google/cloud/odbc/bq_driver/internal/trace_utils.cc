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

#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "absl/log/internal/globals.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include <filesystem>
#include <sstream>
#include <system_error>
#include <vector>
#ifdef _WIN32
#include <aclapi.h>
#include <fcntl.h>
#include <io.h>
#include <sddl.h>
#else
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif  // _WIN32

namespace google::cloud::odbc_bq_driver_internal {

using ::google::cloud::odbc_internal::SQLStates;
using ::google::cloud::odbc_internal::StatusRecord;
using ::google::cloud::odbc_internal::StatusRecordOr;

namespace fs = std::filesystem;
constexpr std::uintmax_t kKB = 1024;
constexpr int kCharBufSize2 = 256;

static std::once_flag absl_log_init_flag;
// Initialize the Singleton instance.
std::shared_ptr<TraceOptions> TraceOptions::options_file_ = nullptr;
std::mutex TraceOptions::mu_;

odbc_internal::StatusRecordOr<std::shared_ptr<TraceOptions>>&
GetTraceOptsFile() {
  static auto* trace_opts =
      new odbc_internal::StatusRecordOr<std::shared_ptr<TraceOptions>>(
          TraceOptions::CreateTraceOptionsFile(GetOdbcTraceConfigPath()));
  return *trace_opts;
}

#ifdef _WIN32
constexpr char kPathSeparator = '\\';
#else
constexpr char kPathSeparator = '/';
#endif  // _WIN32

namespace {

std::string FormatLogFilePath(std::string const& base_dir, int file_index) {
  std::string separator =
      (!base_dir.empty() && base_dir.back() != kPathSeparator)
          ? std::string(1, kPathSeparator)
          : "";
  return absl::StrFormat("%s%s%s_%d.log", base_dir, separator,
                         kLogTraceFileName, file_index);
}

bool IsTraceOptionKey(absl::string_view key) {
  return absl::EqualsIgnoreCase(key, kLogLevel) ||
         absl::EqualsIgnoreCase(key, kLogPath) ||
         absl::EqualsIgnoreCase(key, kLogFileSize) ||
         absl::EqualsIgnoreCase(key, kLogFileCount);
}

#ifdef _WIN32
struct LocalFreeDeleter {
  void operator()(void* ptr) const {
    if (ptr != nullptr) {
      ::LocalFree(ptr);
    }
  }
};

struct HandleCloser {
  void operator()(HANDLE handle) const {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(handle);
    }
  }
};

using UniqueLocalMem = std::unique_ptr<void, LocalFreeDeleter>;
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

struct TokenSids {
  std::vector<BYTE> user_buf;
  std::vector<BYTE> owner_buf;

  PSID user_sid() const {
    if (user_buf.empty()) return nullptr;
    return reinterpret_cast<TOKEN_USER const*>(user_buf.data())->User.Sid;
  }

  PSID owner_sid() const {
    if (owner_buf.empty()) return nullptr;
    return reinterpret_cast<TOKEN_OWNER const*>(owner_buf.data())->Owner;
  }
};

bool GetCurrentTokenSids(TokenSids& out_sids) {
  HANDLE raw_token = nullptr;
  if (!::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE, &raw_token)) {
    if (::GetLastError() != ERROR_NO_TOKEN ||
        !::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &raw_token)) {
      return false;
    }
  }
  UniqueHandle token(raw_token);

  auto query_info = [&](TOKEN_INFORMATION_CLASS info_class,
                        std::vector<BYTE>& buf) {
    DWORD size = 0;
    ::GetTokenInformation(token.get(), info_class, nullptr, 0, &size);
    if (size == 0) {
      return false;
    }
    buf.resize(size);
    return ::GetTokenInformation(token.get(), info_class, buf.data(), size,
                                 &size) != 0;
  };

  if (!query_info(TokenUser, out_sids.user_buf) ||
      out_sids.user_sid() == nullptr || !::IsValidSid(out_sids.user_sid())) {
    return false;
  }
  if (!query_info(TokenOwner, out_sids.owner_buf) ||
      out_sids.owner_sid() == nullptr || !::IsValidSid(out_sids.owner_sid())) {
    return false;
  }
  return true;
}

UniqueLocalMem BuildOwnerOnlySecurityDescriptor(PSID user_sid) {
  if (user_sid == nullptr) {
    return nullptr;
  }
  LPSTR raw_sid_str = nullptr;
  if (!::ConvertSidToStringSidA(user_sid, &raw_sid_str) ||
      raw_sid_str == nullptr) {
    return nullptr;
  }
  UniqueLocalMem sid_str(raw_sid_str);

  // S-1-5-32-544 is the well-known SID for Built-in Administrators.
  std::string sddl =
      absl::StrFormat("D:P(A;;FA;;;%s)(A;;FA;;;SY)(A;;FA;;;S-1-5-32-544)",
                      static_cast<char const*>(sid_str.get()));

  PSECURITY_DESCRIPTOR sd = nullptr;
  if (!::ConvertStringSecurityDescriptorToSecurityDescriptorA(
          sddl.c_str(), SDDL_REVISION_1, &sd, nullptr) ||
      sd == nullptr) {
    return nullptr;
  }
  return UniqueLocalMem(sd);
}

bool FileOwnedByCurrentToken(HANDLE file_handle, TokenSids const& sids) {
  PSID file_owner_sid = nullptr;
  PSECURITY_DESCRIPTOR raw_file_sd = nullptr;
  if (::GetSecurityInfo(file_handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
                        &file_owner_sid, nullptr, nullptr, nullptr,
                        &raw_file_sd) != ERROR_SUCCESS) {
    return false;
  }
  UniqueLocalMem file_sd(raw_file_sd);
  if (file_owner_sid == nullptr || !::IsValidSid(file_owner_sid)) {
    return false;
  }
  // Match either TokenUser or TokenOwner (elevated Administrators create files
  // owned by BUILTIN\Administrators via TokenOwner rather than TokenUser).
  return ::EqualSid(file_owner_sid, sids.user_sid()) != 0 ||
         ::EqualSid(file_owner_sid, sids.owner_sid()) != 0;
}
#endif  // _WIN32

}  // namespace

std::unique_ptr<FileLogSink> FileLogSink::file_sink_ = nullptr;
std::mutex FileLogSink::file_sink_mu_;

bool ConnStrTraceOptionsAllowed() {
  auto trace_opts = TraceOptions::GetTraceOption();
  if (!trace_opts) {
    if (GetTraceOptsFile().Ok()) {
      trace_opts = GetTraceOptsFile().GetValue();
    }
  }
  if (!trace_opts) {
    return false;
  }
  std::lock_guard<std::mutex> lock(trace_opts->m);
  return trace_opts->allow_conn_str_trace_options;
}

std::vector<std::string> RemoveTraceOptionKeys(Section& section) {
  std::vector<std::string> removed;
  for (auto it = section.begin(); it != section.end();) {
    if (IsTraceOptionKey(it->first)) {
      removed.push_back(it->first);
      it = section.erase(it);
    } else {
      ++it;
    }
  }
  return removed;
}

std::uintmax_t LogFileSizeLimitBytes(int max_file_size_kb) {
  int effective_kb =
      max_file_size_kb > 0 ? max_file_size_kb : kDefaultLogFileSizeKb;
  return static_cast<std::uintmax_t>(effective_kb) * kKB;
}

FILE* OpenLogFileForAppend(std::string const& path,
                           std::uintmax_t* out_initial_size) {
  if (out_initial_size != nullptr) {
    *out_initial_size = 0;
  }
  if (path.empty()) {
    return nullptr;
  }

#ifdef _WIN32
  TokenSids token_sids;
  if (!GetCurrentTokenSids(token_sids)) {
    return nullptr;
  }
  auto sd = BuildOwnerOnlySecurityDescriptor(token_sids.user_sid());
  if (!sd) {
    return nullptr;
  }

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.lpSecurityDescriptor = sd.get();
  sa.bInheritHandle = FALSE;

  HANDLE raw_handle = ::CreateFileA(
      path.c_str(),
      FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | READ_CONTROL | SYNCHRONIZE,
      FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_ALWAYS,
      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (raw_handle == INVALID_HANDLE_VALUE) {
    return nullptr;
  }
  UniqueHandle handle(raw_handle);

  if (::GetFileType(handle.get()) != FILE_TYPE_DISK) {
    return nullptr;
  }

  BY_HANDLE_FILE_INFORMATION info{};
  if (!::GetFileInformationByHandle(handle.get(), &info) ||
      (info.dwFileAttributes &
       (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
      info.nNumberOfLinks > 1 ||
      !FileOwnedByCurrentToken(handle.get(), token_sids)) {
    return nullptr;
  }

  int fd =
      ::_open_osfhandle(reinterpret_cast<intptr_t>(handle.get()), _O_APPEND);
  if (fd == -1) {
    return nullptr;
  }
  handle.release();

  FILE* fp = ::_fdopen(fd, "a");
  if (fp == nullptr) {
    ::_close(fd);
    return nullptr;
  }

  if (out_initial_size != nullptr) {
    *out_initial_size =
        (static_cast<std::uintmax_t>(info.nFileSizeHigh) << 32) |
        static_cast<std::uintmax_t>(info.nFileSizeLow);
  }
  return fp;
#else
  int flags =
      O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
  int fd = ::open(path.c_str(), flags, S_IRUSR | S_IWUSR);
  if (fd < 0) {
    return nullptr;
  }

  struct stat st {};
  if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_nlink > 1 ||
      st.st_uid != ::geteuid()) {
    ::close(fd);
    return nullptr;
  }

  // Clear O_NONBLOCK now that we confirmed fd is a regular file (O_NONBLOCK
  // prevented blocking on a pre-planted FIFO during open()).
  int current_flags = ::fcntl(fd, F_GETFL);
  if (current_flags >= 0 && (current_flags & O_NONBLOCK) != 0) {
    ::fcntl(fd, F_SETFL, current_flags & ~O_NONBLOCK);
  }

  FILE* fp = ::fdopen(fd, "a");
  if (fp == nullptr) {
    ::close(fd);
    return nullptr;
  }

  if (out_initial_size != nullptr) {
    *out_initial_size =
        st.st_size > 0 ? static_cast<std::uintmax_t>(st.st_size) : 0;
  }
  return fp;
#endif  // _WIN32
}

FileLogSink::FileLogSink(std::shared_ptr<TraceOptions> opts)
    : opts_(std::move(opts)) {
  if (!opts_) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(opts_->m);
    log_level_ = opts_->log_level;
    log_path_ = opts_->log_path;
    max_file_count_ = opts_->max_file_count > 0 ? opts_->max_file_count
                                                : kDefaultLogFileCount;
    max_file_size_ =
        opts_->max_file_size > 0 ? opts_->max_file_size : kDefaultLogFileSizeKb;
    current_file_index_ =
        opts_->current_file_index >= 0 ? opts_->current_file_index : 0;
  }

  // File is created only when both log path and log level are provided
  if (log_level_ > 0 && !log_path_.empty()) {
    // If file open fails, driver continues silently.
    std::error_code ec;
    fs::path log_dir(log_path_);
    if (!fs::exists(log_dir, ec) || ec || !fs::is_directory(log_dir, ec) ||
        ec) {
      return;
    }
    current_file_ = FormatLogFilePath(log_path_, current_file_index_);
    fp_ = OpenLogFileForAppend(current_file_, &current_file_size_);
  }
}

FileLogSink::~FileLogSink() {
  if (is_registered_) {
    absl::log_internal::RemoveLogSink(this);
    is_registered_ = false;
  }
  // Close the file pointer if it was opened
  if (fp_ != nullptr) {
    fclose(fp_);
    fp_ = nullptr;
  }
  if (opts_) {
    std::lock_guard<std::mutex> lock(opts_->m);
    opts_->current_file_index = current_file_index_;
  }
}
// Required for writing to the driver's default log file
void FileLogSink::Send(absl::LogEntry const& entry) {
  std::lock_guard<std::mutex> lock(log_mutex_);
  // Logging disabled or never initialized
  if (!fp_) return;

  auto formatted_msg = GetFormattedMsg(entry);

  std::uintmax_t new_log_size = formatted_msg.size();
  std::uintmax_t max_file_size_bytes = LogFileSizeLimitBytes(max_file_size_);
  if (current_file_size_ >= max_file_size_bytes ||
      new_log_size >= max_file_size_bytes - current_file_size_) {
    fclose(fp_);
    fp_ = nullptr;
    // Remove the oldest log file (if limit reached), then advance to the next
    // index.
    ClearOldLogFiles(log_path_, current_file_index_, max_file_count_);
    ++current_file_index_;

    current_file_ = FormatLogFilePath(log_path_, current_file_index_);
    fp_ = OpenLogFileForAppend(current_file_, &current_file_size_);
    if (!fp_) return;
  }
  absl::FPrintF(fp_, "%s", formatted_msg.c_str());
  fflush(fp_);
  current_file_size_ += new_log_size;
}

absl::LogSeverity GetAbslSeverity(LogLevel level) {
  switch (level) {
    case LogLevel::kLogInfo:
      return absl::LogSeverity::kInfo;
    case LogLevel::kLogWarning:
      return absl::LogSeverity::kWarning;
    case LogLevel::kLogError:
      return absl::LogSeverity::kError;
    default:
      return static_cast<absl::LogSeverity>(100);  // disables all logging
  }
}

// Formats log msg in format: [LOG_LEVEL] [TIME] [FILE:LINE] MSG
std::string GetFormattedMsg(absl::LogEntry const& entry) {
  static absl::TimeZone const kTimeZone = absl::LocalTimeZone();
  std::string time_str =
      absl::FormatTime("%Y-%m-%d %H:%M:%S", entry.timestamp(), kTimeZone);

  char const* log_tag = absl::LogSeverityName(entry.log_severity());
  absl::string_view full_path = entry.source_filename();

  size_t pos = full_path.rfind('/');
  if (pos == absl::string_view::npos) pos = full_path.rfind('\\');

  absl::string_view file_name =
      pos == absl::string_view::npos ? full_path : full_path.substr(pos + 1);

  std::string msg =
      absl::StrFormat("[%s] [%s] [%s:%d] %s\n", log_tag, time_str, file_name,
                      entry.source_line(), entry.text_message());
  return msg;
}

void ClearOldLogFiles(std::string const& base_dir, int next_index,
                      int max_file_count) {
  if (max_file_count < 1 || base_dir.empty()) return;

  // Oldest index that must be deleted
  int oldest_index = next_index - (max_file_count - 1);
  if (oldest_index < 0) return;  // Not enough history yet

  std::string old_log_file = FormatLogFilePath(base_dir, oldest_index);

  std::error_code ec;
  fs::file_status st = fs::symlink_status(old_log_file, ec);
  if (ec || !fs::is_regular_file(st)) {
    return;
  }
  fs::remove(old_log_file, ec);
}

void UpdateTraceOption(std::optional<int> log_level,
                       std::optional<std::string> log_path,
                       std::optional<int> log_file_size,
                       std::optional<int> log_file_count,
                       std::optional<std::uint32_t> max_threads) {
  if (!GetTraceOptsFile().Ok() || !(log_level || log_path || log_file_size ||
                                    log_file_count || max_threads))
    return;

  auto const& trace_options = GetTraceOptsFile().GetValue();
  {
    std::lock_guard<std::mutex> lock(trace_options->m);

    if (log_level) {
      trace_options->log_level = *log_level;
    }
    if (trace_options->log_level > 0) {
      if (log_path) trace_options->log_path = *log_path;
      if (log_file_size && *log_file_size > 0) {
        trace_options->max_file_size = *log_file_size;
      }
      if (log_file_count && *log_file_count > 0) {
        trace_options->max_file_count = *log_file_count;
      }
      if (max_threads && *max_threads > 0) {
        trace_options->max_threads = ClampMaxThreads(*max_threads);
      }
    }
    trace_options->init_state.store(TraceOptions::InitState::kNeedsInit,
                                    std::memory_order_release);
  }

  TraceOptions::InitializeLogging(true);
}

void UpdateMaxThreadsOption(std::uint32_t max_threads) {
  if (max_threads == 0 || !GetTraceOptsFile().Ok()) {
    return;
  }
  auto const& trace_options = GetTraceOptsFile().GetValue();
  std::lock_guard<std::mutex> lock(trace_options->m);
  trace_options->max_threads = ClampMaxThreads(max_threads);
}

std::string GetLogFileWithIndex(std::string const& log_path) {
  int file_index = 0;
  if (GetTraceOptsFile().Ok()) {
    auto const& trace_opts = GetTraceOptsFile().GetValue();
    std::lock_guard<std::mutex> lock(trace_opts->m);
    file_index = trace_opts->current_file_index;
  }
  return FormatLogFilePath(log_path, file_index);
}

void FileLogSink::InitializeFileLog(
    std::shared_ptr<TraceOptions> const& trace_opts) {
  std::lock_guard<std::mutex> lock(file_sink_mu_);
  file_sink_.reset();
  if (!trace_opts) return;

  auto new_sink = std::make_unique<FileLogSink>(trace_opts);
  if (new_sink->IsOpen()) {
    absl::log_internal::AddLogSink(new_sink.get());
    new_sink->is_registered_ = true;
    file_sink_ = std::move(new_sink);
  }
}

bool TraceOptions::InitializeLogging(bool is_trace_override) {
  // Suppress all stderr output.
  std::call_once(absl_log_init_flag, []() {
    absl::InitializeLog();
    absl::SetStderrThreshold(absl::LogSeverityAtLeast::kInfinity);
  });

  if (!GetTraceOptsFile().Ok()) return false;
  auto const& trace_opts = GetTraceOptsFile().GetValue();

  // Lock-free fast path for steady-state calls on hot ODBC API entry points.
  if (!is_trace_override) {
    auto const state = trace_opts->init_state.load(std::memory_order_acquire);
    if (state != InitState::kNeedsInit) {
      return state == InitState::kEnabled;
    }
  }

  std::unique_lock<std::mutex> lock(trace_opts->m);

  // If logging is disabled, return false.
  if (trace_opts->log_level <= 0) {
    bool const was_enabled = trace_opts->logging_enabled;
    trace_opts->logging_enabled = false;
    trace_opts->init_state.store(InitState::kDisabled,
                                 std::memory_order_release);
    absl::SetMinLogLevel(absl::LogSeverityAtLeast::kInfinity);
    lock.unlock();
    if (was_enabled || is_trace_override) {
      // Pass `trace_opts` (not nullptr) so FileLogSink::InitializeFileLog
      // re-reads `log_level` under `file_sink_mu_` and `trace_opts->m`. If a
      // concurrent thread re-enabled logging before we acquire `file_sink_mu_`,
      // this preserves an active sink instead of destroying it.
      FileLogSink::InitializeFileLog(trace_opts);
    }
    return false;
  }

  // Logging already initialized and no override requested.
  if (trace_opts->logging_enabled && !is_trace_override) {
    trace_opts->init_state.store(InitState::kEnabled,
                                 std::memory_order_release);
    return true;
  }

  auto log_severity =
      GetAbslSeverity(static_cast<LogLevel>(trace_opts->log_level));
  absl::SetMinLogLevel(static_cast<absl::LogSeverityAtLeast>(log_severity));
  trace_opts->logging_enabled = true;
  trace_opts->init_state.store(InitState::kEnabled, std::memory_order_release);
  lock.unlock();

  FileLogSink::InitializeFileLog(trace_opts);
  return true;
}

void TraceOptions::ResetForTesting() {
  // Destroy the active sink before resetting TraceOptions so ~FileLogSink()
  // cannot write its rotated current_file_index_ back after we zero it.
  FileLogSink::InitializeFileLog(nullptr);
  if (auto opts = TraceOptions::GetTraceOption()) {
    std::lock_guard<std::mutex> lock(opts->m);
    opts->log_level = 0;
    opts->logging_enabled = false;
    opts->is_file_closed = false;
    opts->allow_conn_str_trace_options = false;
    opts->log_path.clear();
    opts->max_file_size = kDefaultLogFileSizeKb;
    opts->max_file_count = kDefaultLogFileCount;
    opts->max_threads = kDefaultMaxThreads;
    opts->current_file_index = 0;
    opts->init_state.store(InitState::kNeedsInit, std::memory_order_release);
    absl::SetMinLogLevel(absl::LogSeverityAtLeast::kInfinity);
  }
}

StatusRecordOr<std::shared_ptr<TraceOptions>>
TraceOptions::CreateTraceOptionsFile(std::string const& file_path) {
  auto configs = ParseConfig(file_path);
  if (!configs) {
    return configs.GetStatusRecord();
  }
  std::shared_ptr<Sections> sections_ptr = *configs;
  return CreateTraceOptionsFile(sections_ptr);
}

StatusRecordOr<std::shared_ptr<TraceOptions>>
TraceOptions::CreateTraceOptionsFile(
    std::shared_ptr<Sections> const& config_sections) {
  if (!config_sections) {
    return StatusRecord{SQLStates::k_HY000(), "Invalid ODBC Driver Config"};
  }

  Section trace_sections;
  auto const odbc_section = config_sections->find("Driver");
  if (odbc_section != config_sections->end()) {
    trace_sections = odbc_section->second;
  }

  std::string log_path;
  int log_level = 0;
  int log_file_count = kDefaultLogFileCount;
  int log_file_size = kDefaultLogFileSizeKb;
  // Must track kDefaultMaxThreads: a literal here silently overrides it
  // whenever the driver config key has no MaxThreads value.
  std::uint32_t max_threads = kDefaultMaxThreads;
  bool allow_conn_str_trace_options = false;
  for (auto const& s : trace_sections) {
    if (s.first == kLogLevel && !s.second.empty()) {
      int parsed = 0;
      if (absl::SimpleAtoi(s.second, &parsed)) {
        log_level = parsed;
      }
    } else if (s.first == kLogPath) {
      log_path = s.second;
    } else if (s.first == kLogFileCount) {
      int parsed = 0;
      if (absl::SimpleAtoi(s.second, &parsed) && parsed > 0) {
        log_file_count = parsed;
      }
    } else if (s.first == kLogFileSize) {
      int parsed = 0;
      if (absl::SimpleAtoi(s.second, &parsed) && parsed > 0) {
        log_file_size = parsed;
      }
    } else if (s.first == kMaxThreadsParam) {
      std::uint32_t parsed = 0;
      if (absl::SimpleAtoi(s.second, &parsed) && parsed > 0) {
        max_threads = ClampMaxThreads(parsed);
      }
    } else if (s.first == kAllowConnectionStringTraceOptions) {
      allow_conn_str_trace_options = (s.second == "1");
#if !defined(_WIN32)
    } else if (s.first == kWcharEncoding) {
      SetWcharEncodingFromConfig(s.second);
#endif
    }
  }

  std::lock_guard<std::mutex> lk(mu_);
  if (options_file_ == nullptr) {
    // Cannot use std::make_shared because constructor is private.
    options_file_ = std::shared_ptr<TraceOptions>(new TraceOptions());
  }

  {
    std::lock_guard<std::mutex> opts_lk(options_file_->m);
    options_file_->allow_conn_str_trace_options = allow_conn_str_trace_options;
    if (log_level > 0) {
      options_file_->log_level = log_level;
      options_file_->log_path = log_path;
      options_file_->max_file_count = log_file_count;
      options_file_->max_file_size = log_file_size;
      options_file_->max_threads = max_threads;
      options_file_->init_state.store(TraceOptions::InitState::kNeedsInit,
                                      std::memory_order_release);
    }
  }
  return options_file_;
}

std::shared_ptr<TraceOptions> TraceOptions::GetTraceOption() {
  std::lock_guard<std::mutex> lk(mu_);
  return options_file_;
}

}  // namespace google::cloud::odbc_bq_driver_internal
