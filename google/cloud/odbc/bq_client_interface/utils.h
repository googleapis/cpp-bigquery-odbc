// Copyright 2025 Google LLC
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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_CLIENT_INTERFACE_UTILS_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_CLIENT_INTERFACE_UTILS_H

#include "google/cloud/odbc/internal/sql_state_constants.h"
#include "google/cloud/odbc/internal/status_record_or.h"
#include "google/cloud/internal/backoff_policy.h"
#include "absl/log/log.h"
#include <nlohmann/json.hpp>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace google::cloud::odbc_bigquery_client_interface {
struct MaxRetriesOption {
  using Type = int;
};

// Page size requested from paginated metadata list APIs (projects.list,
// datasets.list, tables.list). When maxResults is unset the BigQuery REST API
// returns small pages (50), which multiplies sequential HTTP round trips
constexpr std::int32_t kMetadataPageSize = 1000;

// URL-encodes a value for safe use as a single path segment.
inline std::string UrlEncodeSegment(std::string const& value) {
  std::ostringstream os;
  os << std::uppercase << std::hex;
  for (unsigned char c : value) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '~') {
      os << static_cast<char>(c);
    } else {
      os << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(c);
    }
  }
  return os.str();
}

template <typename Functor>
auto RetryLoop(Functor&& functor, std::string const& operation_name,
               int max_retries, int initial_delay_ms = 500,
               int max_delay_ms = 20000,
               double backoff_multiplier = 2.0) -> decltype(functor()) {
  int attempt = 0;
  using ReturnType = decltype(functor());
  ReturnType response;

  google::cloud::internal::ExponentialBackoffPolicy backoff_policy(
      std::chrono::milliseconds(initial_delay_ms),
      std::chrono::milliseconds(max_delay_ms), backoff_multiplier);

  while (attempt <= max_retries) {
    response = functor();

    if (response.ok()) {
      LOG(INFO) << operation_name << " succeeded on attempt " << attempt;
      return response;
    }

    auto code = response.status().code();
    std::string message = response.status().message();

    bool is_rate_limit =
        (code == google::cloud::StatusCode::kPermissionDenied &&
         absl::StrContains(message, "Exceeded rate limits"));

    if ((code != google::cloud::StatusCode::kDeadlineExceeded &&
         !is_rate_limit)) {
      LOG(WARNING) << operation_name
                   << " failed permanently: " << response.status();
      return response;
    }

    auto delay = backoff_policy.OnCompletion();
    LOG(WARNING)
        << operation_name << " failed (attempt " << attempt
        << "): " << response.status() << " -- retrying after "
        << std::chrono::duration_cast<std::chrono::milliseconds>(delay).count()
        << "ms";

    std::this_thread::sleep_for(delay);
    ++attempt;
  }

  return response;
}

inline google::cloud::odbc_internal::StatusRecordOr<std::string>
ParsePartnerToken(std::string const& raw_token) {
  if (raw_token.empty()) {
    return std::string("");
  }
  std::regex pattern(R"(\(\s*(GPN:[^;]*?)\s*(?:;\s*([^)]*?))?\s*\))");
  std::smatch match;
  if (std::regex_search(raw_token, match, pattern)) {
    std::string gpn_part = match[1].str();
    std::string env_part = match[2].str();
    std::string partner_token = " (";
    partner_token += gpn_part;
    if (!env_part.empty()) {
      partner_token += "; ";
      partner_token += env_part;
    }
    partner_token += ")";
    return partner_token;
  }
  return google::cloud::odbc_internal::StatusRecord{
      google::cloud::odbc_internal::SQLStates::k_HY024(),
      "Invalid PartnerToken format."};
}

// Maximum length of SQL query text emitted in driver INFO logs.
constexpr std::size_t kMaxLoggedSqlLength = 128;

// Truncates SQL text to at most kMaxLoggedSqlLength bytes (without splitting
// a multi-byte UTF-8 sequence) and appends "..." when truncated.
inline std::string TruncateSqlForLogging(std::string const& sql) {
  if (sql.size() <= kMaxLoggedSqlLength) {
    return sql;
  }
  std::size_t cut = kMaxLoggedSqlLength;
  std::size_t steps = 0;
  while (cut > 0 && steps < 3 &&
         (static_cast<unsigned char>(sql[cut]) & 0xC0) == 0x80) {
    --cut;
    ++steps;
  }
  return sql.substr(0, cut) + "...";
}

// Redacts sensitive BigQuery request/response fields in-place for diagnostic
// logging:
// - Replaces `rows`, `arrowRecordBatch`, `serializedRecordBatch`, and
//   `parameterValue` payloads.
// - Truncates SQL `query` strings (and script stack frame `text`) to
//   kMaxLoggedSqlLength characters + "...".
// Preserves job references, statistics, schema, and error metadata.
inline void RedactJsonForLogging(nlohmann::json& json_obj) {
  std::vector<nlohmann::json*> stack;
  stack.push_back(&json_obj);
  while (!stack.empty()) {
    nlohmann::json* current = stack.back();
    stack.pop_back();
    if (current->is_object()) {
      for (auto& [key, val] : current->items()) {
        if (key == "rows") {
          if (val.is_array()) {
            val = "<redacted (" + std::to_string(val.size()) + " rows)>";
          } else {
            val = "<redacted>";
          }
        } else if (key == "arrowRecordBatch" ||
                   key == "serializedRecordBatch" || key == "parameterValue") {
          val = "<redacted>";
        } else if (key == "query" && val.is_string()) {
          val = TruncateSqlForLogging(val.get<std::string>());
        } else if (key == "stackFrames" && val.is_array()) {
          for (auto& frame : val) {
            if (frame.is_object()) {
              auto text_it = frame.find("text");
              if (text_it != frame.end() && text_it->is_string()) {
                *text_it = TruncateSqlForLogging(text_it->get<std::string>());
              }
            }
            if (frame.is_object() || frame.is_array()) {
              stack.push_back(&frame);
            }
          }
        } else if (val.is_object() || val.is_array()) {
          stack.push_back(&val);
        }
      }
    } else if (current->is_array()) {
      for (auto& elem : *current) {
        if (elem.is_object() || elem.is_array()) {
          stack.push_back(&elem);
        }
      }
    }
  }
}

// Serializes a BigQuery request or response to indented JSON for logging,
// applying RedactJsonForLogging and replacing invalid UTF-8 bytes so logging
// never throws.
template <typename T>
inline std::string GetRedactedJsonRegResp(T const& req_or_resp) {
  try {
    nlohmann::json json_obj;
    to_json(json_obj, req_or_resp);
    RedactJsonForLogging(json_obj);
    return json_obj.dump(4, ' ', false,
                         nlohmann::json::error_handler_t::replace);
  } catch (std::exception const& ex) {
    return std::string("<failed to serialize payload for logging: ") +
           ex.what() + ">";
  }
}

}  // namespace google::cloud::odbc_bigquery_client_interface
#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_CLIENT_INTERFACE_UTILS_H
