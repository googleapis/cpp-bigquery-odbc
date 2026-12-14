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
#include "google/cloud/bigquery/v2/minimal/internal/job_response.h"
#include "google/cloud/internal/backoff_policy.h"
#include "absl/log/log.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace google::cloud::odbc_bigquery_client_interface {
struct MaxRetriesOption {
  using Type = int;
};

// Page size requested from paginated metadata list APIs (projects.list,
// datasets.list, tables.list). When maxResults is unset the BigQuery REST API
// returns small pages (50), which multiplies sequential HTTP round trips
constexpr std::int32_t kMetadataPageSize = 1000;

// Maximum length of a BigQuery dataset ID (per BigQuery documentation).
inline constexpr std::size_t kMaxDatasetIdLength = 1024;

// Maximum length of a GCP project ID (including domain-scoped IDs).
inline constexpr std::size_t kMaxProjectIdLength = 1024;

namespace detail {

inline bool IsAsciiAlphanumeric(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9');
}

}  // namespace detail

// Validates a BigQuery dataset ID: 1-1024 ASCII letters, digits, or
// underscores.
inline bool IsValidDatasetId(std::string const& dataset_id) {
  if (dataset_id.empty() || dataset_id.size() > kMaxDatasetIdLength) {
    return false;
  }
  return std::all_of(dataset_id.begin(), dataset_id.end(), [](unsigned char c) {
    return detail::IsAsciiAlphanumeric(c) || c == '_';
  });
}

// Validates a GCP project ID (standard lowercase/digits/hyphens, numeric
// project numbers, or domain-scoped `example.com:project-id`). Rejects empty
// strings, path traversal (`..`, `/`), SQL metacharacters, and whitespace.
inline bool IsValidProjectId(std::string const& project_id) {
  if (project_id.empty() || project_id.size() > kMaxProjectIdLength) {
    return false;
  }
  if (!detail::IsAsciiAlphanumeric(
          static_cast<unsigned char>(project_id.front())) ||
      !detail::IsAsciiAlphanumeric(
          static_cast<unsigned char>(project_id.back()))) {
    return false;
  }
  int colon_count = 0;
  char prev = '\0';
  for (unsigned char c : project_id) {
    if (detail::IsAsciiAlphanumeric(c) || c == '-') {
      prev = static_cast<char>(c);
      continue;
    }
    if (c == '.') {
      if (prev == '.' || prev == ':') {
        return false;
      }
    } else if (c == ':') {
      ++colon_count;
      if (colon_count > 1 || prev == '.' || prev == '-') {
        return false;
      }
    } else {
      return false;
    }
    prev = static_cast<char>(c);
  }
  return true;
}

// Wraps an identifier in GoogleSQL backticks, escaping embedded backslashes
// and backticks so the value cannot break out of identifier quoting.
inline std::string QuoteGoogleSqlIdentifier(std::string const& identifier) {
  std::string quoted;
  quoted.reserve(identifier.size() + 2);
  quoted.push_back('`');
  for (char c : identifier) {
    if (c == '\\' || c == '`') {
      quoted.push_back('\\');
    }
    quoted.push_back(c);
  }
  quoted.push_back('`');
  return quoted;
}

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

// Redacts sensitive BigQuery request/response fields in-place for diagnostic
// logging:
// - Replaces `rows`, `arrowRecordBatch`, `serializedRecordBatch`, and
//   `parameterValue` payloads.
// - Replaces SQL `query` strings and script stack frame `text` with
//   "<redacted>" while preserving query objects and other metadata.
// Preserves job references, statistics, schema, and error metadata.
inline void RedactJsonForLogging(nlohmann::json& json_obj) {
  std::vector<nlohmann::json*> stack;
  stack.push_back(&json_obj);
  while (!stack.empty()) {
    nlohmann::json* current = stack.back();
    stack.pop_back();
    if (current->is_object()) {
      for (auto const& [key, val] : current->items()) {
        if (key == "rows") {
          if (val.is_array()) {
            val = "<redacted (" + std::to_string(val.size()) + " rows)>";
          } else {
            val = "<redacted>";
          }
        } else if (key == "arrowRecordBatch" ||
                   key == "serializedRecordBatch" || key == "parameterValue" ||
                   (key == "query" && val.is_string())) {
          val = "<redacted>";
        } else if (key == "stackFrames" && val.is_array()) {
          for (auto& frame : val) {
            if (frame.is_object()) {
              auto text_it = frame.find("text");
              if (text_it != frame.end() && text_it->is_string()) {
                *text_it = "<redacted>";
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

// The response metadata mirrors the SDK's to_json fields, except for rows
// and arrowRecordBatch, which are deliberately not serialized here.
// Keep this in sync with the SDK when updating its version.
template <typename T>
inline nlohmann::json QueryResultsMetadataForLogging(T const& response) {
  nlohmann::json metadata = {
      {"kind", response.kind},
      {"pageToken", response.page_token},
      {"totalRows", response.total_rows},
      {"totalBytesProcessed", response.total_bytes_processed},
      {"numDmlAffectedRows", response.num_dml_affected_rows},
      {"jobComplete", response.job_complete},
      {"cacheHit", response.cache_hit},
      {"schema", response.schema},
      {"jobReference", response.job_reference},
      {"errors", response.errors}};
  if constexpr (std::is_same_v<
                    T, bigquery_v2_minimal_internal::PostQueryResults>) {
    metadata["statementType"] = response.statement_type;
    metadata["sessionInfo"] = response.session_info;
    metadata["dmlStats"] = response.dml_stats;
  } else {
    metadata["etag"] = response.etag;
  }
  if (!response.arrow_schema.serialized_schema.empty()) {
    metadata["arrowSchema"] = response.arrow_schema;
  }
  if (response.page_row_count > 0) {
    metadata["pageRowCount"] = std::to_string(response.page_row_count);
  }
  return metadata;
}

// Serializes a BigQuery request or response to indented JSON for logging,
// applying RedactJsonForLogging and replacing invalid UTF-8 bytes so logging
// never throws.
template <typename T>
inline std::string GetRedactedJsonRegResp(T const& req_or_resp) {
  try {
    nlohmann::json json_obj;
    if constexpr (std::is_same_v<
                      T, bigquery_v2_minimal_internal::GetQueryResults> ||
                  std::is_same_v<
                      T, bigquery_v2_minimal_internal::PostQueryResults>) {
      json_obj = QueryResultsMetadataForLogging(req_or_resp);
      RedactJsonForLogging(json_obj);
      json_obj["rows"] =
          "<redacted (" + std::to_string(req_or_resp.rows.size()) + " rows)>";
      if (!req_or_resp.arrow_record_batch.serialized_record_batch.empty()) {
        json_obj["arrowRecordBatch"] = "<redacted>";
      }
    } else {
      to_json(json_obj, req_or_resp);
      RedactJsonForLogging(json_obj);
    }
    return json_obj.dump(4, ' ', false,
                         nlohmann::json::error_handler_t::replace);
  } catch (std::exception const&) {
    return "<failed to serialize payload for logging>";
  }
}

}  // namespace google::cloud::odbc_bigquery_client_interface
#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_CLIENT_INTERFACE_UTILS_H
