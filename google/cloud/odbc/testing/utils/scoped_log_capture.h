// Copyright 2026 Google LLC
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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_TESTING_UTILS_SCOPED_LOG_CAPTURE_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_TESTING_UTILS_SCOPED_LOG_CAPTURE_H

#include "absl/log/globals.h"
#include "absl/log/log_entry.h"
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"
#include <mutex>
#include <string>
#include <vector>

namespace google::cloud::odbc_testing_utils {

// Captures log messages for the lifetime of a unit test scope.
class ScopedLogCapture : public absl::LogSink {
 public:
  ScopedLogCapture() : prev_min_level_(absl::MinLogLevel()) {
    absl::SetMinLogLevel(absl::LogSeverityAtLeast::kInfo);
    absl::AddLogSink(this);
  }
  ~ScopedLogCapture() override {
    absl::RemoveLogSink(this);
    absl::SetMinLogLevel(prev_min_level_);
  }

  void Send(absl::LogEntry const& entry) override {
    std::lock_guard<std::mutex> lock(mu_);
    messages_.emplace_back(entry.text_message());
  }

  std::string JoinedMessages() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::string out;
    for (auto const& msg : messages_) {
      out.append(msg);
      out.push_back('\n');
    }
    return out;
  }

 private:
  absl::LogSeverityAtLeast prev_min_level_;
  mutable std::mutex mu_;
  std::vector<std::string> messages_;
};

}  // namespace google::cloud::odbc_testing_utils

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_TESTING_UTILS_SCOPED_LOG_CAPTURE_H
