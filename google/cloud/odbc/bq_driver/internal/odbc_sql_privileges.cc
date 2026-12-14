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

#include "google/cloud/odbc/bq_driver/internal/odbc_sql_privileges.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_sql_info.h"
#include "google/cloud/odbc/bq_driver/internal/trace_utils.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace google::cloud::odbc_bq_driver_internal {

using ::google::cloud::odbc_internal::SQLStates;
using ::google::cloud::odbc_internal::StatusRecord;

ResultSet CreateEmptyTablePrivilegesResultSet() {
  ResultSet result_set;
  result_set.row_schema.reserve(kTablePrivilegesMap.size());
  for (auto const& entry : kTablePrivilegesMap) {
    result_set.row_schema.emplace_back(entry.second);
  }
  std::sort(result_set.row_schema.begin(), result_set.row_schema.end(),
            [](ColumnSchema const& a, ColumnSchema const& b) {
              return a.col_index < b.col_index;
            });
  return result_set;
}

StatusRecord ValidateTablePrivilegesCharLengths(SQLCHAR const* catalog_name,
                                                SQLSMALLINT catalog_name_len,
                                                SQLCHAR const* schema_name,
                                                SQLSMALLINT schema_name_len,
                                                SQLCHAR const* table_name,
                                                SQLSMALLINT table_name_len) {
  auto check_char_len = [](SQLCHAR const* name, SQLSMALLINT name_len,
                           SQLUSMALLINT max_len,
                           char const* error_msg) -> StatusRecord {
    if (name == nullptr) {
      return StatusRecord::Ok();
    }
    std::size_t effective_len = 0;
    if (name_len == SQL_NTS) {
      auto const* str = reinterpret_cast<char const*>(name);
      std::size_t const limit = static_cast<std::size_t>(max_len) + 1;
      while (effective_len < limit && str[effective_len] != '\0') {
        ++effective_len;
      }
    } else {
      effective_len = static_cast<std::size_t>(name_len);
    }
    if (effective_len > max_len) {
      LOG(ERROR) << "ValidateTablePrivilegesCharLengths:: " << error_msg;
      return StatusRecord{SQLStates::k_HY090(), error_msg};
    }
    return StatusRecord::Ok();
  };

  StatusRecord status = check_char_len(
      catalog_name, catalog_name_len, kMaxCatalogNameLen,
      "Invalid string or buffer length - catalog name exceeds maximum length");
  if (!status.ok()) {
    return status;
  }
  status = check_char_len(
      schema_name, schema_name_len, kMaxSchemaNameLen,
      "Invalid string or buffer length - schema name exceeds maximum length");
  if (!status.ok()) {
    return status;
  }
  return check_char_len(
      table_name, table_name_len, kMaxTableNameLen,
      "Invalid string or buffer length - table name exceeds maximum length");
}

StatusRecord ValidateTablePrivilegesWideParameters(SQLWCHAR const* catalog_name,
                                                   SQLSMALLINT catalog_name_len,
                                                   SQLWCHAR const* schema_name,
                                                   SQLSMALLINT schema_name_len,
                                                   SQLWCHAR const* table_name,
                                                   SQLSMALLINT table_name_len,
                                                   SQLULEN metadata_id) {
  if (catalog_name_len < 0 && catalog_name_len != SQL_NTS) {
    LOG(ERROR) << "ValidateTablePrivilegesWideParameters:: Invalid catalog "
                  "name length: "
               << catalog_name_len;
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid buffer length - catalog length is invalid"};
  }
  if (schema_name_len < 0 && schema_name_len != SQL_NTS) {
    LOG(ERROR) << "ValidateTablePrivilegesWideParameters:: Invalid schema name "
                  "length: "
               << schema_name_len;
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid buffer length - schema length is invalid"};
  }
  if (table_name_len < 0 && table_name_len != SQL_NTS) {
    LOG(ERROR) << "ValidateTablePrivilegesWideParameters:: Invalid table name "
                  "length: "
               << table_name_len;
    return StatusRecord{SQLStates::k_HY090(),
                        "Invalid buffer length - table name length is invalid"};
  }
  if (metadata_id == SQL_TRUE) {
    if (catalog_name == nullptr) {
      LOG(ERROR) << "ValidateTablePrivilegesWideParameters:: Invalid catalog "
                    "name: NULL";
      return StatusRecord{SQLStates::k_HY009(),
                          "Invalid use of NULL pointer for catalog name"};
    }
    if (schema_name == nullptr) {
      LOG(ERROR) << "ValidateTablePrivilegesWideParameters:: Invalid schema "
                    "name: NULL";
      return StatusRecord{SQLStates::k_HY009(),
                          "Invalid use of NULL pointer for schema name"};
    }
    if (table_name == nullptr) {
      LOG(ERROR) << "ValidateTablePrivilegesWideParameters:: Invalid table "
                    "name: NULL";
      return StatusRecord{SQLStates::k_HY009(),
                          "Invalid use of NULL pointer for table name"};
    }
  }

  auto check_wide_len = [](SQLWCHAR const* name, SQLSMALLINT name_len,
                           SQLUSMALLINT max_len,
                           char const* error_msg) -> StatusRecord {
    if (name == nullptr) {
      return StatusRecord::Ok();
    }
    std::size_t effective_len = 0;
    if (name_len == SQL_NTS) {
      std::size_t const limit = static_cast<std::size_t>(max_len) + 1;
#if defined(_WIN32)
      while (effective_len < limit && name[effective_len] != 0) {
        ++effective_len;
      }
#else
      switch (GetEffectiveWireEncoding()) {
        case WireEncoding::kUtf32Le:
        case WireEncoding::kDefault: {
          auto const* utf32 = reinterpret_cast<std::uint32_t const*>(name);
          while (effective_len < limit && utf32[effective_len] != 0) {
            ++effective_len;
          }
          break;
        }
        case WireEncoding::kUtf16Le: {
          auto const* utf16 = reinterpret_cast<std::uint16_t const*>(name);
          while (effective_len < limit && utf16[effective_len] != 0) {
            ++effective_len;
          }
          break;
        }
        case WireEncoding::kUtf8: {
          auto const* bytes = reinterpret_cast<char const*>(name);
          while (effective_len < limit && bytes[effective_len] != '\0') {
            ++effective_len;
          }
          break;
        }
      }
#endif
    } else {
      effective_len = static_cast<std::size_t>(name_len);
    }
    if (effective_len > max_len) {
      LOG(ERROR) << "ValidateTablePrivilegesWideParameters:: " << error_msg;
      return StatusRecord{SQLStates::k_HY090(), error_msg};
    }
    return StatusRecord::Ok();
  };

  StatusRecord status = check_wide_len(
      catalog_name, catalog_name_len, kMaxCatalogNameLen,
      "Invalid string or buffer length - catalog name exceeds maximum length");
  if (!status.ok()) {
    return status;
  }
  status = check_wide_len(
      schema_name, schema_name_len, kMaxSchemaNameLen,
      "Invalid string or buffer length - schema name exceeds maximum length");
  if (!status.ok()) {
    return status;
  }
  return check_wide_len(
      table_name, table_name_len, kMaxTableNameLen,
      "Invalid string or buffer length - table name exceeds maximum length");
}

}  // namespace google::cloud::odbc_bq_driver_internal
