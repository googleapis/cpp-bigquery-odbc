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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_TRACE_UTILS_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_TRACE_UTILS_H

#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/internal/odbc_includes.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "absl/log/globals.h"
#include "absl/log/initialize.h"
#include "absl/log/internal/log_sink_set.h"
#include "absl/log/log.h"
#include "absl/log/log_sink.h"
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {

inline std::string const kLogLevel = "LogLevel";
inline std::string const kLogPath = "LogPath";
inline std::string const kLogFileCount = "LogFileCount";
inline std::string const kLogFileSize = "LogFileSize";
inline std::string const kMaxThreadsParam = "MaxThreads";
inline std::string const kAllowConnectionStringTraceOptions =
    "AllowConnectionStringTraceOptions";
// Key controlling the wire encoding of SQLWCHAR buffers on Linux/macOS.
// Accepted values: "UTF-16LE", "UCS-4LE", or empty (auto-detect).
inline std::string const kWcharEncoding = "WcharEncoding";
// Concurrency for the catalog metadata fan-out (SQLTables / SQLColumns issue
// one datasets.list / tables.list REST call per project / dataset through
// ExecuteParallelTasks). These threads spend essentially all their time waiting
// on network I/O, not CPU, so full-catalog enumeration wall time is
// ceil(calls / kDefaultMaxThreads) * per_call_latency and the previous value of
// 8 bounded throughput well below what the service will serve.
inline std::uint32_t const kDefaultMaxThreads = 8;
// Upper bound for MaxThreads to prevent thread-exhaustion DoS and signed int
// overflow in catalog fan-out callers (SQLTables / SQLColumns).
inline constexpr std::uint32_t kMaxThreadsUpperBound = 64;
inline constexpr int kDefaultLogFileCount = 50;
inline constexpr int kDefaultLogFileSizeKb = 2000;
inline std::string const kDefaultMaxFiles = "50";
inline std::string const kDefaultMaxSize = "2000";

/////////////////////////////////////////////////////////////////////////////////
// TraceOptions facilitates ODBC tracing.
// Multiple instances of this class is forbidden.
//
// Usage:
//   auto options = CreateTraceOptionsConsole(true, 0);
//   if (*options.logging_enabled) {
//     ....
//   }
//
//   auto options = CreateTraceOptionsFromODBCConfigs("/tmp/odbc.ini");
//   if (!options.ok()) {
//      return options.status();
//   }
//   if (*options.logging_enabled) {
//     ....
//   }
/////////////////////////////////////////////////////////////////////////////////
struct TraceOptions {
  // Disallow Copy and Assignment.
  TraceOptions(TraceOptions& other) = delete;
  void operator=(TraceOptions const&) = delete;

  //////////////////////////////////////////////////////////
  // Creates TraceOptions for emitting to a trace file
  // specified in the ODBC ini Config file.
  //
  // Loads the ini config file, parses it and opens a trace file for logging.
  //
  // Returns a singleton object for file tracing
  //////////////////////////////////////////////////////////
  static odbc_internal::StatusRecordOr<std::shared_ptr<TraceOptions>>
  CreateTraceOptionsFile(std::string const& file_path);

  //////////////////////////////////////////////////////////
  // Creates TraceOptions based on the trace section in the
  // ODBC config file.
  //
  // Similar to the above version in that a trace file is opened for
  // logging but the ODBC config file is loaded and parsed by the caller.
  //
  // Returns a singleton object for file tracing
  //////////////////////////////////////////////////////////
  static odbc_internal::StatusRecordOr<std::shared_ptr<TraceOptions>>
  CreateTraceOptionsFile(std::shared_ptr<Sections> const& config_sections);

  ///////////////////////////////////////////////////////////
  // Get TraceOptions based on the trace section in the
  // ODBC config file.
  //
  // Returns a singleton object for file tracing
  ///////////////////////////////////////////////////////////
  static std::shared_ptr<TraceOptions> GetTraceOption();

  static bool InitializeLogging(bool is_trace_override = false);

  // Resets singleton trace state and destroys any active FileLogSink.
  // Intended for unit test isolation only.
  static void ResetForTesting();

  enum class InitState : std::uint8_t {
    kNeedsInit,
    kDisabled,
    kEnabled,
  };

  // Shared members (guarded by `m`, except atomic `init_state`).
  // Lock ordering: `TraceOptions::mu_` and `FileLogSink::file_sink_mu_` must
  // always be acquired before `TraceOptions::m`, never while holding `m`.
  bool logging_enabled{false};
  bool is_file_closed{false};
  bool allow_conn_str_trace_options{false};
  std::atomic<InitState> init_state{InitState::kNeedsInit};
  int log_level{0};
  int max_file_count{kDefaultLogFileCount};  // max number of log files (50).
  int max_file_size{
      kDefaultLogFileSizeKb};  // max file size of a single file (2000 KB).
  std::uint32_t max_threads = kDefaultMaxThreads;
  int current_file_index{0};
  std::string log_path;
  std::ofstream trace_file;
  // Used for guarding any logging operations with file or stdout.
  std::mutex m;

 private:
  TraceOptions() = default;
  static std::shared_ptr<TraceOptions> options_file_;
  // used for guarding update of internal options members.
  static std::mutex mu_;
};

// Default log file name
inline std::string const kLogTraceFileName = "odbcdriverforbigquery";

enum class LogLevel {
  kLogOff = 0,
  kLogError = 1,
  kLogWarning = 2,
  kLogInfo = 3,
};

class FileLogSink : public absl::LogSink {
 public:
  explicit FileLogSink(std::shared_ptr<TraceOptions> opts);
  ~FileLogSink() override;

  void Send(absl::LogEntry const& entry) override;
  [[nodiscard]] int GetLogLevel() const { return log_level_; }
  [[nodiscard]] bool IsOpen() const { return fp_ != nullptr; }

  static void InitializeFileLog(
      std::shared_ptr<TraceOptions> const& trace_opts);

 private:
  static std::unique_ptr<FileLogSink> file_sink_;
  // Serializes `file_sink_` lifecycle transitions. Must be acquired before
  // `TraceOptions::m` (FileLogSink ctor/dtor lock `opts_->m`).
  static std::mutex file_sink_mu_;

  std::shared_ptr<TraceOptions> opts_;
  int log_level_{0};
  std::string log_path_;
  int max_file_count_{kDefaultLogFileCount};
  int max_file_size_{kDefaultLogFileSizeKb};
  int current_file_index_{0};
  std::string current_file_;
  std::uintmax_t current_file_size_{0};
  std::mutex log_mutex_;
  FILE* fp_ = nullptr;
  bool is_registered_ = false;
};

// Get abseil severity as per internal driver log levels
absl::LogSeverity GetAbslSeverity(LogLevel level);

///////////////////////////////////////////
// Convenience Helper Methods.
////////////////////////////////////////////

// Returns whether connection strings are permitted to override process-global
// trace options (opt-in via driver config AllowConnectionStringTraceOptions=1).
bool ConnStrTraceOptionsAllowed();

// Removes trace-option keys (LogLevel, LogPath, LogFileSize, LogFileCount;
// case-insensitive exact match) from `section` and returns the removed key
// names. MaxThreads is handled separately and clamped to kMaxThreadsUpperBound.
std::vector<std::string> RemoveTraceOptionKeys(Section& section);

// Clamps a positive MaxThreads value to kMaxThreadsUpperBound. Non-positive
// values fall back to kDefaultMaxThreads.
inline constexpr std::uint32_t ClampMaxThreads(std::uint32_t max_threads) {
  return max_threads == 0 ? kDefaultMaxThreads
                          : std::min(max_threads, kMaxThreadsUpperBound);
}

// Updates TraceOptions::max_threads (clamped to kMaxThreadsUpperBound) without
// modifying or reinitializing file logging.
void UpdateMaxThreadsOption(std::uint32_t max_threads);

// Computes the rotation size limit in bytes from `max_file_size_kb` without
// signed 32-bit overflow. Non-positive values fall back to
// `kDefaultLogFileSizeKb`.
std::uintmax_t LogFileSizeLimitBytes(int max_file_size_kb);

// Securely opens `path` for append without following symlinks/reparse points
// or hard links, creating new files with owner-only permissions and verifying
// existing files are owned by the current user. On success, writes the initial
// file size to `out_initial_size` (if non-null).
FILE* OpenLogFileForAppend(std::string const& path,
                           std::uintmax_t* out_initial_size = nullptr);

void ClearOldLogFiles(std::string const& base_dir, int next_index,
                      int max_file_count);

void UpdateTraceOption(std::optional<int> log_level,
                       std::optional<std::string> log_path,
                       std::optional<int> log_file_size,
                       std::optional<int> log_file_count,
                       std::optional<std::uint32_t> max_threads);

std::string GetLogFileWithIndex(std::string const& log_path);
std::string GetFormattedMsg(absl::LogEntry const& entry);

////////////////////////////////////////////////////////////////////
// Additional Helper methods for validating and formatting strings
// based on parameter types.
////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////
// To Be Implemented:
// 1) Unicode types.
///////////////////////////////////////////////

/////////////////////////////////////////////
// Unicode Types
/////////////////////////////////////////////

/////////////////////////////////////////////
// Struct types.
/////////////////////////////////////////////

odbc_internal::StatusRecordOr<std::shared_ptr<TraceOptions>>&
GetTraceOptsFile();

}  // namespace google::cloud::odbc_bq_driver_internal

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_TRACE_UTILS_H
