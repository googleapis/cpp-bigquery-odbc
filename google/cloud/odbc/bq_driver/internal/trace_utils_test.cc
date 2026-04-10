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
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/internal/getenv.h"
#include "absl/strings/str_format.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif  // !_WIN32

namespace google::cloud::odbc_bq_driver_internal {

using ::google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_testing_utils::StatusRecordIs;

// Common Test Values.
Section const kDriverSection2{{"LogLevel", "0"}, {"LogPath", "/tmp"}};
Section const kDriverSection4{{"LogLevel", "4"}, {"LogPath", "/tmp"}};
Section const kDriverSection5{{"LogLevel", "1"}};

Sections const kConfigSections2{{"Driver", kDriverSection2}};
Sections const kConfigSections4{{"Driver", kDriverSection4}};
Sections const kConfigSections5{{"Driver", kDriverSection5}};

#ifdef _WIN32
Section const kWINDriverSection1{{"LogLevel", "1"}, {"LogPath", "C:\\b"}};
Sections const kWINConfigSections1{{"Driver", kWINDriverSection1}};
#endif  // _WIN32

static void CreateDummyFile(std::string const& path) {
  std::ofstream ofs(path);
  ofs << "test";
}

void CreateTestFile(std::string const& filename, std::size_t size) {
  std::ofstream file(filename, std::ios::binary);
  file.seekp(size - 1);
  file.write("", 1);
}

void DeleteTestFile(std::string const& filename) {
  std::remove(filename.c_str());
}

TEST(TraceLoggingFile, TraceOptionsEmptyConfigs) {
  std::shared_ptr<Sections> config_sections = nullptr;
  auto opts = TraceOptions::CreateTraceOptionsFile(config_sections);
  EXPECT_THAT(
      opts, StatusRecordIs(SQLStates::k_HY000(), "Invalid ODBC Driver Config"));
}

TEST(TraceLoggingFile, DefaultsLogFileCountAndSizeWhenOmittedOrEmpty) {
  auto existing = TraceOptions::GetTraceOption();
  int const orig_log_level = existing ? existing->log_level : 0;
  std::string const orig_log_path = existing ? existing->log_path : "";
  int const orig_max_file_count =
      existing ? existing->max_file_count : std::stoi(kDefaultMaxFiles);
  int const orig_max_file_size =
      existing ? existing->max_file_size : std::stoi(kDefaultMaxSize);
  std::uint32_t const orig_max_threads =
      existing ? existing->max_threads : kDefaultMaxThreads;

  struct ScopedTraceOptionsRestore {
    int log_level;
    std::string log_path;
    int max_file_count;
    int max_file_size;
    std::uint32_t max_threads;
    ~ScopedTraceOptionsRestore() {
      if (auto cur = TraceOptions::GetTraceOption()) {
        cur->log_level = log_level;
        cur->log_path = log_path;
        cur->max_file_count = max_file_count;
        cur->max_file_size = max_file_size;
        cur->max_threads = max_threads;
      }
    }
  } restore{orig_log_level, orig_log_path, orig_max_file_count,
            orig_max_file_size, orig_max_threads};

  {
    auto sections = std::make_shared<Sections>(Sections{
        {"Driver", {{"LogLevel", "1"}, {"LogPath", "/tmp"}}},
    });
    auto opts = TraceOptions::CreateTraceOptionsFile(sections);
    ASSERT_STATUS_RECORD_OK(opts);
    ASSERT_NE(*opts, nullptr);
    EXPECT_EQ((*opts)->log_level, 1);
    EXPECT_EQ((*opts)->max_file_count, std::stoi(kDefaultMaxFiles));
    EXPECT_EQ((*opts)->max_file_size, std::stoi(kDefaultMaxSize));
  }

  {
    auto sections = std::make_shared<Sections>(Sections{
        {"Driver",
         {{"LogLevel", "2"}, {"LogFileCount", "12"}, {"LogFileSize", "4096"}}},
    });
    auto opts = TraceOptions::CreateTraceOptionsFile(sections);
    ASSERT_STATUS_RECORD_OK(opts);
    ASSERT_NE(*opts, nullptr);
    EXPECT_EQ((*opts)->max_file_count, 12);
    EXPECT_EQ((*opts)->max_file_size, 4096);
  }

  {
    auto sections = std::make_shared<Sections>(Sections{
        {"Driver",
         {{"LogLevel", "1"}, {"LogFileCount", ""}, {"LogFileSize", ""}}},
    });
    auto opts = TraceOptions::CreateTraceOptionsFile(sections);
    ASSERT_STATUS_RECORD_OK(opts);
    ASSERT_NE(*opts, nullptr);
    EXPECT_EQ((*opts)->max_file_count, std::stoi(kDefaultMaxFiles));
    EXPECT_EQ((*opts)->max_file_size, std::stoi(kDefaultMaxSize));
  }
}

TEST(GetAbslSeverity, MapLogLevelWithAbslSeverity) {
  EXPECT_EQ(GetAbslSeverity(LogLevel::kLogInfo), absl::LogSeverity::kInfo);
  EXPECT_EQ(GetAbslSeverity(LogLevel::kLogWarning),
            absl::LogSeverity::kWarning);
  EXPECT_EQ(GetAbslSeverity(LogLevel::kLogError), absl::LogSeverity::kError);
}

TEST(GetAbslSeverity, InvalidAbslSeverity) {
  auto invalid = static_cast<LogLevel>(-1);

  EXPECT_EQ(GetAbslSeverity(invalid), static_cast<absl::LogSeverity>(100));
}

TEST(GetLogFileWithIndex, CustomLogPath) {
  std::string log_path = "/custom/path/to/log/file";
#ifdef _WIN32
  std::string expected =
      "/custom/path/to/log/file\\" + kLogTraceFileName + "_0.log";
#else
  std::string expected =
      "/custom/path/to/log/file/" + kLogTraceFileName + "_0.log";
#endif

  auto actual = GetLogFileWithIndex(log_path);
  EXPECT_EQ(actual, expected);
}

TEST(ClearOldLogFiles, WhenMaxFileCountIsOne) {
  std::string dir = std::filesystem::temp_directory_path().string();
  std::string file = dir + "/Tracetestingcountone_0.log";

  CreateDummyFile(file);

  ClearOldLogFiles(dir, 5, 1);

  EXPECT_TRUE(std::filesystem::exists(file));

  std::filesystem::remove(file);
}

TEST(ClearOldLogFiles, WhenLessThanMaxCount) {
  std::string dir = std::filesystem::temp_directory_path().string();
  std::string file = dir + "/Tracetestingmaxcount_0.log";

  CreateDummyFile(file);
  ClearOldLogFiles(dir, 2, 5);
  EXPECT_TRUE(std::filesystem::exists(file));

  std::filesystem::remove(file);
}

TEST(ClearOldLogFiles, RemoveOldestLogFile) {
  std::string dir = std::filesystem::temp_directory_path().string();
  std::string separator =
      (!dir.empty() && dir.back() != '/' && dir.back() != '\\') ? "/" : "";

  std::string file_to_delete =
      absl::StrFormat("%s%s%s_%d.log", dir, separator, kLogTraceFileName, 2);

  CreateDummyFile(file_to_delete);
  ClearOldLogFiles(dir, 6, 5);

  EXPECT_FALSE(std::filesystem::exists(file_to_delete));
}

TEST(ClearOldLogFiles, IgnoresMissingOldFile) {
  std::string dir = std::filesystem::temp_directory_path().string();

  // Ensure file does NOT exist
  std::string missing_file = dir + "/trace_10.log";
  std::filesystem::remove(missing_file);

  // Should not throw or crash
  EXPECT_NO_THROW(ClearOldLogFiles(dir, 12, 5));
}

namespace {

class ScopedTempDir {
 public:
  explicit ScopedTempDir(std::string const& prefix) {
    auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    std::error_code ec;
    path_ = std::filesystem::temp_directory_path(ec) / (prefix + "_" + suffix);
    std::filesystem::remove_all(path_, ec);
    std::filesystem::create_directories(path_, ec);
  }
  ~ScopedTempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  [[nodiscard]] std::filesystem::path const& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

class TraceOptionsResetGuard {
 public:
  TraceOptionsResetGuard() {
    // Ensure one-time static GetTraceOptsFile initialization happens before
    // tests override options_file_ via CreateTraceOptionsFile.
    (void)GetTraceOptsFile();
  }
  ~TraceOptionsResetGuard() { TraceOptions::ResetForTesting(); }
};

}  // namespace

TEST(TraceLoggingFile, DefaultsUsedWhenLimitsOmitted) {
  TraceOptionsResetGuard guard;
  auto sections = std::make_shared<Sections>(
      Sections{{"Driver", {{kLogLevel, "3"}, {kLogPath, "/tmp"}}}});

  auto opts_or = TraceOptions::CreateTraceOptionsFile(sections);
  ASSERT_STATUS_RECORD_OK(opts_or);
  auto opts = *opts_or;
  std::lock_guard<std::mutex> lock(opts->m);
  EXPECT_EQ(opts->log_level, 3);
  EXPECT_EQ(opts->log_path, "/tmp");
  EXPECT_EQ(opts->max_file_count, kDefaultLogFileCount);
  EXPECT_EQ(opts->max_file_size, kDefaultLogFileSizeKb);
  EXPECT_EQ(opts->max_threads, kDefaultMaxThreads);
  EXPECT_FALSE(opts->allow_conn_str_trace_options);
}

TEST(TraceLoggingFile, InvalidAndNonPositiveLimitsFallBackToDefaults) {
  TraceOptionsResetGuard guard;
  auto sections =
      std::make_shared<Sections>(Sections{{"Driver",
                                           {{kLogLevel, "3"},
                                            {kLogPath, "/tmp"},
                                            {kLogFileCount, "-5"},
                                            {kLogFileSize, "not_a_number"},
                                            {kMaxThreadsParam, "abc"}}}});

  auto opts_or = TraceOptions::CreateTraceOptionsFile(sections);
  ASSERT_STATUS_RECORD_OK(opts_or);
  auto opts = *opts_or;
  std::lock_guard<std::mutex> lock(opts->m);
  EXPECT_EQ(opts->max_file_count, kDefaultLogFileCount);
  EXPECT_EQ(opts->max_file_size, kDefaultLogFileSizeKb);
  EXPECT_EQ(opts->max_threads, kDefaultMaxThreads);
}

TEST(TraceLoggingFile, UpdateTraceOptionIgnoresNonPositiveLimits) {
  TraceOptionsResetGuard guard;
  ScopedTempDir tmp("bq_odbc_update_limits");
  UpdateTraceOption(3, tmp.path().string(), 1024, 10, 4);
  UpdateTraceOption(std::nullopt, std::nullopt, 0, -3, 0);

  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);
  std::lock_guard<std::mutex> lock(opts->m);
  EXPECT_EQ(opts->max_file_size, 1024);
  EXPECT_EQ(opts->max_file_count, 10);
  EXPECT_EQ(opts->max_threads, 4U);
}

TEST(TraceLoggingFile, AllowConnectionStringTraceOptionsDefaultAndOptIn) {
  TraceOptionsResetGuard guard;

  auto default_sections = std::make_shared<Sections>(Sections{{"Driver", {}}});
  ASSERT_STATUS_RECORD_OK(
      TraceOptions::CreateTraceOptionsFile(default_sections));
  EXPECT_FALSE(ConnStrTraceOptionsAllowed());

  for (std::string const& non_opt_in : {"", "0", "true", "yes", "2"}) {
    auto sections = std::make_shared<Sections>(Sections{
        {"Driver", {{kAllowConnectionStringTraceOptions, non_opt_in}}}});
    ASSERT_STATUS_RECORD_OK(TraceOptions::CreateTraceOptionsFile(sections));
    EXPECT_FALSE(ConnStrTraceOptionsAllowed()) << "value=" << non_opt_in;
  }

  auto enabled_sections = std::make_shared<Sections>(
      Sections{{"Driver", {{kAllowConnectionStringTraceOptions, "1"}}}});
  ASSERT_STATUS_RECORD_OK(
      TraceOptions::CreateTraceOptionsFile(enabled_sections));
  EXPECT_TRUE(ConnStrTraceOptionsAllowed());
}

TEST(TraceLoggingFile, RemoveTraceOptionKeysCaseInsensitiveExactMatch) {
  Section section = {
      {"LogLevel", "3"},         {"logpath", "/tmp/evil"},
      {"LOGFILESIZE", "100"},    {"LogFileCount", "5"},
      {"maxThreads", "64"},      {"DSN", "MyDsn"},
      {"Catalog", "my-project"}, {"LogLevel2", "keep"},
      {"MyLogPath", "keep"},
  };

  auto removed = RemoveTraceOptionKeys(section);
  EXPECT_THAT(removed,
              ::testing::UnorderedElementsAre("LogLevel", "logpath",
                                              "LOGFILESIZE", "LogFileCount"));
  EXPECT_EQ(section.size(), 5U);
  EXPECT_EQ(section["maxThreads"], "64");
  EXPECT_EQ(section["DSN"], "MyDsn");
  EXPECT_EQ(section["Catalog"], "my-project");
  EXPECT_EQ(section["LogLevel2"], "keep");
  EXPECT_EQ(section["MyLogPath"], "keep");
}

TEST(TraceLoggingFile, ClampAndUpdateMaxThreads) {
  TraceOptionsResetGuard guard;

  EXPECT_EQ(ClampMaxThreads(0), kDefaultMaxThreads);
  EXPECT_EQ(ClampMaxThreads(1), 1U);
  EXPECT_EQ(ClampMaxThreads(16), 16U);
  EXPECT_EQ(ClampMaxThreads(kMaxThreadsUpperBound), kMaxThreadsUpperBound);
  EXPECT_EQ(ClampMaxThreads(kMaxThreadsUpperBound + 1), kMaxThreadsUpperBound);
  EXPECT_EQ(ClampMaxThreads(std::numeric_limits<std::uint32_t>::max()),
            kMaxThreadsUpperBound);

  auto sections = std::make_shared<Sections>(Sections{
      {"Driver",
       {{kLogLevel, "3"}, {kLogPath, "/tmp"}, {kMaxThreadsParam, "999999"}}}});
  auto opts_or = TraceOptions::CreateTraceOptionsFile(sections);
  ASSERT_STATUS_RECORD_OK(opts_or);
  {
    std::lock_guard<std::mutex> lock((*opts_or)->m);
    EXPECT_EQ((*opts_or)->max_threads, kMaxThreadsUpperBound);
  }

  TraceOptions::ResetForTesting();
  UpdateMaxThreadsOption(16);
  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_EQ(opts->max_threads, 16U);
    EXPECT_FALSE(opts->logging_enabled);
    EXPECT_EQ(opts->log_level, 0);
  }

  UpdateMaxThreadsOption(1000);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_EQ(opts->max_threads, kMaxThreadsUpperBound);
  }

  // Zero is ignored and leaves the previous setting intact.
  UpdateMaxThreadsOption(0);
  {
    std::lock_guard<std::mutex> lock(opts->m);
    EXPECT_EQ(opts->max_threads, kMaxThreadsUpperBound);
  }
}

TEST(LogFileSizeLimitBytes, PreventsSignedOverflowAndNonPositiveFallback) {
  // 2097152 * 1024 overflows 32-bit signed int (2147483648).
  EXPECT_EQ(LogFileSizeLimitBytes(2097152),
            std::uintmax_t{2097152} * std::uintmax_t{1024});
  EXPECT_EQ(LogFileSizeLimitBytes(std::numeric_limits<int>::max()),
            static_cast<std::uintmax_t>(std::numeric_limits<int>::max()) *
                std::uintmax_t{1024});
  EXPECT_EQ(LogFileSizeLimitBytes(0),
            static_cast<std::uintmax_t>(kDefaultLogFileSizeKb) *
                std::uintmax_t{1024});
  EXPECT_EQ(LogFileSizeLimitBytes(-10),
            static_cast<std::uintmax_t>(kDefaultLogFileSizeKb) *
                std::uintmax_t{1024});
}

TEST(OpenLogFileForAppend, CreatesOwnerOnlyFileAndAppendsWithInitialSize) {
  ScopedTempDir tmp("bq_odbc_open_append");
  auto log_file = tmp.path() / "trace.log";

  std::uintmax_t initial_size = 999;
  FILE* fp = OpenLogFileForAppend(log_file.string(), &initial_size);
  ASSERT_NE(fp, nullptr);
  EXPECT_EQ(initial_size, 0U);
  std::fputs("hello", fp);
  std::fclose(fp);

#ifndef _WIN32
  struct stat st {};
  ASSERT_EQ(::stat(log_file.c_str(), &st), 0);
  EXPECT_EQ(st.st_mode & 0777, 0600);
  EXPECT_EQ(st.st_uid, ::geteuid());
#endif  // !_WIN32

  initial_size = 0;
  fp = OpenLogFileForAppend(log_file.string(), &initial_size);
  ASSERT_NE(fp, nullptr);
  EXPECT_EQ(initial_size, 5U);
  std::fputs("_world", fp);
  std::fclose(fp);

  std::ifstream ifs(log_file, std::ios::binary);
  std::string contents((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
  EXPECT_EQ(contents, "hello_world");
}

TEST(OpenLogFileForAppend, RejectsDirectory) {
  ScopedTempDir tmp("bq_odbc_open_dir");
  EXPECT_EQ(OpenLogFileForAppend(tmp.path().string()), nullptr);
}

TEST(OpenLogFileForAppend, RejectsHardLink) {
  ScopedTempDir tmp("bq_odbc_open_hardlink");
  auto target = tmp.path() / "target.txt";
  auto link = tmp.path() / "link.log";
  CreateDummyFile(target.string());

  std::error_code ec;
  std::filesystem::create_hard_link(target, link, ec);
  ASSERT_FALSE(ec);

  EXPECT_EQ(OpenLogFileForAppend(link.string()), nullptr);
}

#ifndef _WIN32
TEST(OpenLogFileForAppend, RejectsSymlinkAndDanglingSymlink) {
  ScopedTempDir tmp("bq_odbc_open_symlink");
  auto target = tmp.path() / "target.txt";
  CreateDummyFile(target.string());
  auto symlink_path = tmp.path() / "symlink.log";
  std::error_code ec;
  std::filesystem::create_symlink(target, symlink_path, ec);
  ASSERT_FALSE(ec);

  EXPECT_EQ(OpenLogFileForAppend(symlink_path.string()), nullptr);
  // Target must remain untouched.
  std::ifstream ifs(target);
  std::string contents((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
  EXPECT_EQ(contents, "test");

  auto dangling_target = tmp.path() / "should_not_exist.txt";
  auto dangling_symlink = tmp.path() / "dangling.log";
  std::filesystem::create_symlink(dangling_target, dangling_symlink, ec);
  ASSERT_FALSE(ec);

  EXPECT_EQ(OpenLogFileForAppend(dangling_symlink.string()), nullptr);
  EXPECT_FALSE(std::filesystem::exists(dangling_target, ec));
}

TEST(ClearOldLogFiles, DoesNotRemoveSymlinkOrDirectory) {
  ScopedTempDir tmp("bq_odbc_clear_nonregular");
  auto target = tmp.path() / "precious.txt";
  CreateDummyFile(target.string());

  auto symlink_entry = tmp.path() / (kLogTraceFileName + "_0.log");
  std::error_code ec;
  std::filesystem::create_symlink(target, symlink_entry, ec);
  ASSERT_FALSE(ec);

  EXPECT_NO_THROW(ClearOldLogFiles(tmp.path().string(), 4, 5));
  EXPECT_TRUE(std::filesystem::is_symlink(
      std::filesystem::symlink_status(symlink_entry, ec)));
  EXPECT_TRUE(std::filesystem::exists(target, ec));

  auto dir_entry = tmp.path() / (kLogTraceFileName + "_1.log");
  ASSERT_TRUE(std::filesystem::create_directory(dir_entry, ec));
  EXPECT_NO_THROW(ClearOldLogFiles(tmp.path().string(), 5, 5));
  EXPECT_TRUE(std::filesystem::is_directory(dir_entry, ec));
}
#endif  // !_WIN32

TEST(FileLogSink, RotatesLogFileWhenSizeLimitReached) {
  TraceOptionsResetGuard guard;
  ScopedTempDir tmp("bq_odbc_rotate");
  UpdateTraceOption(3, tmp.path().string(), /*log_file_size=*/1,
                    /*log_file_count=*/2, kDefaultMaxThreads);

  std::string const payload(256, 'x');
  // 4 entries (~1.2 KB total) trigger a single rotation from _0.log to _1.log.
  for (int i = 0; i < 4; ++i) {
    LOG(INFO) << "rotate_entry_" << i << "_" << payload;
  }

  std::error_code ec;
  auto const file0 = tmp.path() / (kLogTraceFileName + "_0.log");
  auto const file1 = tmp.path() / (kLogTraceFileName + "_1.log");
  auto const file2 = tmp.path() / (kLogTraceFileName + "_2.log");
  EXPECT_TRUE(std::filesystem::exists(file0, ec));
  EXPECT_TRUE(std::filesystem::exists(file1, ec));

  // 4 more entries rotate to _2.log and prune _0.log under max_file_count=2.
  for (int i = 4; i < 8; ++i) {
    LOG(INFO) << "rotate_entry_" << i << "_" << payload;
  }
  EXPECT_FALSE(std::filesystem::exists(file0, ec));
  EXPECT_TRUE(std::filesystem::exists(file1, ec));
  EXPECT_TRUE(std::filesystem::exists(file2, ec));
}

#ifndef _WIN32
TEST(FileLogSink, RotationRefusesSymlinkTarget) {
  TraceOptionsResetGuard guard;
  ScopedTempDir tmp("bq_odbc_rotate_symlink");

  auto const victim = tmp.path() / "victim.txt";
  CreateDummyFile(victim.string());
  auto const rotated_symlink = tmp.path() / (kLogTraceFileName + "_1.log");
  std::error_code ec;
  std::filesystem::create_symlink(victim, rotated_symlink, ec);
  ASSERT_FALSE(ec);

  UpdateTraceOption(3, tmp.path().string(), /*log_file_size=*/1,
                    /*log_file_count=*/2, kDefaultMaxThreads);

  std::string const payload(256, 'y');
  for (int i = 0; i < 8; ++i) {
    LOG(INFO) << "symlink_rotate_" << i << "_" << payload;
  }

  // Verify initial log file was written (proving logging ran and rotation to
  // _1.log was attempted) and victim file received no rotated output.
  auto const file0 = tmp.path() / (kLogTraceFileName + "_0.log");
  auto const file2 = tmp.path() / (kLogTraceFileName + "_2.log");
  EXPECT_TRUE(std::filesystem::exists(file0, ec));
  EXPECT_GT(std::filesystem::file_size(file0, ec), 0U);
  EXPECT_FALSE(std::filesystem::exists(file2, ec));

  std::ifstream ifs(victim);
  std::string contents((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
  EXPECT_EQ(contents, "test");
}
#endif  // !_WIN32

TEST(TraceLoggingFile, DisableActiveSinkStopsFileLogging) {
  TraceOptionsResetGuard guard;
  ScopedTempDir tmp("bq_odbc_disable_sink");

  UpdateTraceOption(3, tmp.path().string(), kDefaultLogFileSizeKb,
                    kDefaultLogFileCount, kDefaultMaxThreads);
  EXPECT_TRUE(TraceOptions::InitializeLogging(false));
  LOG(INFO) << "before_disable_marker";

  UpdateTraceOption(0, std::nullopt, std::nullopt, std::nullopt, std::nullopt);
  EXPECT_FALSE(TraceOptions::InitializeLogging(false));
  // Repeated call exercises the lock-free fast path.
  EXPECT_FALSE(TraceOptions::InitializeLogging(false));
  LOG(INFO) << "after_disable_marker";

  auto const log_file = tmp.path() / (kLogTraceFileName + "_0.log");
  std::ifstream ifs(log_file);
  ASSERT_TRUE(ifs.is_open());
  std::string contents((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
  EXPECT_THAT(contents, ::testing::HasSubstr("before_disable_marker"));
  EXPECT_THAT(contents,
              ::testing::Not(::testing::HasSubstr("after_disable_marker")));
}

TEST(FileLogSinkConcurrency, ConcurrentInitializeFileLogIsSafe) {
  TraceOptionsResetGuard guard;
  ScopedTempDir tmp("bq_odbc_concurrent_sink");
  UpdateTraceOption(3, tmp.path().string(), 2000, 50, kDefaultMaxThreads);
  auto opts = TraceOptions::GetTraceOption();
  ASSERT_NE(opts, nullptr);

  constexpr int kThreads = 8;
  constexpr int kIterations = 50;
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t]() {
      for (int i = 0; i < kIterations; ++i) {
        if (i % 5 == 0) {
          FileLogSink::InitializeFileLog(opts);
        } else if (i % 5 == 1) {
          TraceOptions::InitializeLogging(false);
        } else if (i % 5 == 2) {
          UpdateTraceOption(3, tmp.path().string(), 2000, 50,
                            kDefaultMaxThreads);
        } else if (i % 5 == 3) {
          UpdateTraceOption(0, std::nullopt, std::nullopt, std::nullopt,
                            std::nullopt);
        } else {
          LOG(INFO) << "concurrent log thread=" << t << " iter=" << i;
        }
      }
    });
  }
  for (auto& th : threads) {
    th.join();
  }

  // Re-enabling after concurrent enable/disable churn must leave an active
  // sink that writes subsequent log entries to disk.
  UpdateTraceOption(3, tmp.path().string(), 2000, 50, kDefaultMaxThreads);
  EXPECT_TRUE(TraceOptions::InitializeLogging(false));
  LOG(INFO) << "post_concurrent_enable_marker";

  auto const log_file = GetLogFileWithIndex(tmp.path().string());
  std::ifstream ifs(log_file);
  ASSERT_TRUE(ifs.is_open()) << "expected log file at " << log_file;
  std::string contents((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
  EXPECT_THAT(contents, ::testing::HasSubstr("post_concurrent_enable_marker"));
}

#ifdef WIN32
// TODO(b/375112496) enable this function after trace registry work is done
// TEST(TraceLoggingFile, WINTraceOptionsFromConfigTraceEnabled) {
// #ifdef _WIN64
//   auto sections_status =
//       ParseConfig("SOFTWARE\\Google\\ODBC Driver for BigQuery");
// #else
//   auto sections_status = ParseConfig(
//       "SOFTWARE\\WOW6432Node\\Google\\ODBC Driver for BigQuery");
// #endif  // _WIN64
//   ASSERT_STATUS_RECORD_OK(sections_status);
//   auto sections = *sections_status;

//   for (auto const& it_outer : kWINConfigSections1) {
//     std::string section_name = it_outer.first;
//     Section sample_ini_section = it_outer.second;
//     for (auto& it_inner : sample_ini_section) {
//       std::string property = it_inner.first;
//       EXPECT_EQ(sample_ini_section[property],
//                 (*(sections))[section_name][property]);
//     }
//   }
// }
#endif  // _WIN32

}  // namespace google::cloud::odbc_bq_driver_internal
