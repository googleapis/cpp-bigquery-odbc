// Copyright 2024 Google LLC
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

#ifndef CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_TYPE_UTILS_H
#define CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_TYPE_UTILS_H

#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/internal/diagnostic_records.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string_view>
#include <type_traits>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {

struct DataBuffer {
  // C data type of the data the application expects
  SQLSMALLINT type;

  // Pointer to the buffer provided by the application
  SQLPOINTER buf;

  // Length of the buffer provided by the application
  SQLLEN buflen;

  // Length of the result populated by the driver
  SQLLEN* result_len;
};

struct Interval {
  SQLSMALLINT concise_sql_type;
  SQLSMALLINT concise_c_type;
  SQLSMALLINT datetime_interval_code;
};

static std::vector<Interval> const kDatetimeTypes = {
    {SQL_TYPE_DATE, SQL_C_TYPE_DATE, SQL_CODE_DATE},
    {SQL_TYPE_TIME, SQL_C_TYPE_TIME, SQL_CODE_TIME},
    {SQL_TYPE_TIMESTAMP, SQL_C_TYPE_TIMESTAMP, SQL_CODE_TIMESTAMP},
};

static std::vector<Interval> const kIntervalTypes = {
    {SQL_INTERVAL_MONTH, SQL_C_INTERVAL_MONTH, SQL_CODE_MONTH},
    {SQL_INTERVAL_YEAR, SQL_C_INTERVAL_YEAR, SQL_CODE_YEAR},
    {SQL_INTERVAL_YEAR_TO_MONTH, SQL_C_INTERVAL_YEAR_TO_MONTH,
     SQL_CODE_YEAR_TO_MONTH},
    {SQL_INTERVAL_DAY, SQL_C_INTERVAL_DAY, SQL_CODE_DAY},
    {SQL_INTERVAL_HOUR, SQL_C_INTERVAL_HOUR, SQL_CODE_HOUR},
    {SQL_INTERVAL_MINUTE, SQL_C_INTERVAL_MINUTE, SQL_CODE_MINUTE},
    {SQL_INTERVAL_SECOND, SQL_C_INTERVAL_SECOND, SQL_CODE_SECOND},
    {SQL_INTERVAL_DAY_TO_HOUR, SQL_C_INTERVAL_DAY_TO_HOUR,
     SQL_CODE_DAY_TO_HOUR},
    {SQL_INTERVAL_DAY_TO_MINUTE, SQL_C_INTERVAL_DAY_TO_MINUTE,
     SQL_CODE_DAY_TO_MINUTE},
    {SQL_INTERVAL_DAY_TO_SECOND, SQL_C_INTERVAL_DAY_TO_SECOND,
     SQL_CODE_DAY_TO_SECOND},
    {SQL_INTERVAL_HOUR_TO_MINUTE, SQL_C_INTERVAL_HOUR_TO_MINUTE,
     SQL_CODE_HOUR_TO_MINUTE},
    {SQL_INTERVAL_HOUR_TO_SECOND, SQL_C_INTERVAL_HOUR_TO_SECOND,
     SQL_CODE_HOUR_TO_SECOND},
    {SQL_INTERVAL_MINUTE_TO_SECOND, SQL_C_INTERVAL_MINUTE_TO_SECOND,
     SQL_CODE_MINUTE_TO_SECOND},
};

static std::vector<int> const kOtherSQLSupportedTypes = {
    SQL_CHAR,     SQL_VARCHAR,      SQL_LONGVARCHAR,   SQL_WCHAR,
    SQL_WVARCHAR, SQL_WLONGVARCHAR, SQL_DECIMAL,       SQL_NUMERIC,
    SQL_SMALLINT, SQL_INTEGER,      SQL_REAL,          SQL_FLOAT,
    SQL_DOUBLE,   SQL_BIT,          SQL_TINYINT,       SQL_BIGINT,
    SQL_BINARY,   SQL_VARBINARY,    SQL_LONGVARBINARY, SQL_GUID};

static std::vector<int> const kOtherCSupportedTypes = {
    SQL_C_CHAR,    SQL_C_WCHAR,    SQL_C_SSHORT,      SQL_C_USHORT,
    SQL_C_SLONG,   SQL_C_ULONG,    SQL_C_FLOAT,       SQL_C_DOUBLE,
    SQL_C_BIT,     SQL_C_STINYINT, SQL_C_UTINYINT,    SQL_C_SBIGINT,
    SQL_C_UBIGINT, SQL_C_BINARY,   SQL_C_VARBOOKMARK, SQL_C_NUMERIC,
    SQL_C_GUID};

// NOLINTBEGIN(performance-no-int-to-ptr)
template <typename T>
inline SQLPOINTER ToSqlPointer(T x) {
  return reinterpret_cast<SQLPOINTER>(x);
}
// NOLINTEND(performance-no-int-to-ptr)

// U usually can be SQLINTEGER, SQLSMALLINT or SQLLEN
template <typename U>
odbc_internal::StatusRecord StringValueToOutputBufferResponse(
    std::string_view src, SQLPOINTER buffer_ptr, U buffer_len, U* str_len_ptr) {
  auto const src_len = src.length();
  constexpr auto kMaxLen = static_cast<size_t>(std::numeric_limits<U>::max());
  auto const clamped_src_len = static_cast<U>(std::min(src_len, kMaxLen));
  if (str_len_ptr) {
    *str_len_ptr = clamped_src_len;
  }
  if (!buffer_ptr) {
    return odbc_internal::StatusRecord::Ok();
  }
  if (buffer_len < 0) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY090(),
                                       "Buffer length is negative"};
  }

  if (buffer_len == 0) {
    if (src_len == 0) {
      return odbc_internal::StatusRecord::Ok();
    }
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                       "String data, right truncated"};
  }

  auto* dest = reinterpret_cast<char*>(buffer_ptr);

  if (src_len == 0) {
    *dest = '\0';
    if (str_len_ptr) {
      *str_len_ptr = 0;
    }
    return odbc_internal::StatusRecord::Ok();
  }
  if (src_len < static_cast<size_t>(buffer_len)) {
    std::memcpy(dest, src.data(), src_len);
    dest[src_len] = '\0';
    if (str_len_ptr) {
      *str_len_ptr = clamped_src_len;
    }
    return odbc_internal::StatusRecord::Ok();
  }
  if (buffer_len > 1) {
    std::memcpy(dest, src.data(), static_cast<size_t>(buffer_len - 1));
  }
  dest[buffer_len - 1] = '\0';
  if (str_len_ptr) {
    *str_len_ptr = clamped_src_len;
  }
  return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                     "String data, right truncated"};
}

inline odbc_internal::StatusRecord StringValueToOutputBufferResponse(
    std::string_view src, DataBuffer& dest_data) {
  return StringValueToOutputBufferResponse<SQLLEN>(
      src, dest_data.buf, dest_data.buflen, dest_data.result_len);
}

inline odbc_internal::StatusRecord TimestampToOutputBufferResponse(
    const SQL_TIMESTAMP_STRUCT& conn_timestamp, SQLPOINTER dest_buf,
    SQLLEN* result_len) {
  auto* dest_timestamp = reinterpret_cast<SQL_TIMESTAMP_STRUCT*>(dest_buf);

  if (result_len) {
    *result_len = sizeof(SQL_TIMESTAMP_STRUCT);
  }

  dest_timestamp->year = conn_timestamp.year;
  dest_timestamp->month = conn_timestamp.month;
  dest_timestamp->day = conn_timestamp.day;
  dest_timestamp->hour = conn_timestamp.hour;
  dest_timestamp->minute = conn_timestamp.minute;
  dest_timestamp->second = conn_timestamp.second;
  dest_timestamp->fraction = conn_timestamp.fraction;

  return odbc_internal::StatusRecord::Ok();
}

// T usually can be SQLINTEGER, SQLSMALLINT, SQLLEN, and it's unsigned values
// U usually can be SQLINTEGER and SQLSMALLINT
template <typename T, typename U>
SQLRETURN IntValueToOutputBufferResponse(T val, SQLPOINTER buffer_ptr,
                                         U* str_len_ptr) {
  if (str_len_ptr) {
    *str_len_ptr = static_cast<U>(sizeof(T));
  }
  if (buffer_ptr) {
    auto* val_ptr = reinterpret_cast<T*>(buffer_ptr);
    *val_ptr = val;
  }
  return SQL_SUCCESS;
}

// Writes `count` wide characters from `src` directly into `dest` using the
// current wire encoding. If `null_terminate` is true, writes a NUL terminator
// at index `count`. `dest` must point to caller-owned storage of at least
// `(count + (null_terminate ? 1 : 0)) * WireWcharSize()` bytes.
inline void WriteWideToWireBuffer(std::wstring const& src, void* dest,
                                  size_t count, bool null_terminate = false) {
  if (count > src.size()) count = src.size();

#if defined(_WIN32)
  if (count > 0) {
    std::memcpy(dest, src.data(), count * sizeof(SQLWCHAR));
  }
  if (null_terminate) {
    auto* d = static_cast<SQLWCHAR*>(dest);
    d[count] = 0;
  }
#else
  switch (GetEffectiveWireEncoding()) {
    case WireEncoding::kUtf32Le:
    case WireEncoding::kDefault: {
      auto* d = static_cast<uint32_t*>(dest);
      for (size_t i = 0; i < count; ++i) {
        d[i] = static_cast<uint32_t>(
            static_cast<std::make_unsigned_t<wchar_t> >(src[i]));
      }
      if (null_terminate) {
        d[count] = 0;
      }
      return;
    }
    case WireEncoding::kUtf16Le: {
      auto* d = static_cast<uint16_t*>(dest);
      for (size_t i = 0; i < count; ++i) {
        d[i] = static_cast<uint16_t>(
            static_cast<std::make_unsigned_t<wchar_t> >(src[i]));
      }
      if (null_terminate) {
        d[count] = 0;
      }
      return;
    }
    case WireEncoding::kUtf8: {
      auto* d = static_cast<char*>(dest);
      auto utf8_res = Utf16ToUtf8(src.substr(0, count));
      std::string const& utf8_str = utf8_res.Ok() ? *utf8_res : std::string();
      if (!utf8_str.empty()) {
        std::memcpy(dest, utf8_str.data(), utf8_str.size());
      }
      if (null_terminate) {
        d[utf8_str.size()] = '\0';
      }
      return;
    }
  }
#endif
}

// Returns the number of wire code units required to represent `src` in the
// active wire encoding (excluding the NUL terminator).
inline size_t WireCharCount(std::wstring const& src) {
#ifndef _WIN32
  if (GetEffectiveWireEncoding() == WireEncoding::kUtf8) {
    auto utf8_res = Utf16ToUtf8(src);
    return utf8_res.Ok() ? utf8_res->size() : 0;
  }
#endif
  return src.size();
}

// Represents a caller-supplied output buffer paired with its capacity in bytes.
struct OutputBuffer {
  void* data = nullptr;
  size_t size_bytes = 0;
};

// Converts a wire code-unit count to bytes, saturating on overflow.
inline size_t WireCharsToBytes(size_t char_count) {
  size_t const wire_sz = WireWcharSize();
  if (char_count > std::numeric_limits<size_t>::max() / wire_sz) {
    return std::numeric_limits<size_t>::max();
  }
  return char_count * wire_sz;
}

// Writes `src` into `dest` bounded to `dest.size_bytes` bytes (converting to
// whole wire code units of `WireWcharSize()` bytes when needed), always
// NUL-terminating when `dest.data != nullptr` and `dest.size_bytes` can fit at
// least one wire NUL terminator.
// - If `out_required_bytes != nullptr`, sets it to the full wire-encoded byte
//   length of `src` (excluding the NUL terminator), even when `dest.data` is
//   null or truncation occurs.
// - When `dest.data == nullptr`: writes nothing and returns
//   `StatusRecord::Ok()`.
// - When `dest.size_bytes < WireWcharSize()` (with non-null `dest.data`):
//   writes nothing and returns SQLSTATE `01004` ("String data, right
//   truncated").
// - When the encoded string plus NUL exceeds `dest.size_bytes`: writes as many
//   complete wire units / UTF-8 code points as fit plus a wire NUL terminator
//   and returns SQLSTATE `01004`.
inline odbc_internal::StatusRecord WriteWideToWireBufferTruncating(
    std::wstring const& src, OutputBuffer dest,
    size_t* out_required_bytes = nullptr) {
#ifndef _WIN32
  if (GetEffectiveWireEncoding() == WireEncoding::kUtf8) {
    auto utf8_res = Utf16ToUtf8(src);
    std::string const& utf8_str = utf8_res.Ok() ? *utf8_res : std::string();
    if (out_required_bytes) {
      *out_required_bytes = utf8_str.size();
    }
    if (!dest.data) {
      return odbc_internal::StatusRecord::Ok();
    }
    if (dest.size_bytes == 0) {
      return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                         "String data, right truncated"};
    }
    auto* d = static_cast<char*>(dest.data);
    if (utf8_str.size() < dest.size_bytes) {
      if (!utf8_str.empty()) {
        std::memcpy(d, utf8_str.data(), utf8_str.size());
      }
      d[utf8_str.size()] = '\0';
      return odbc_internal::StatusRecord::Ok();
    }
    size_t max_bytes = dest.size_bytes - 1;
    // Step back to a UTF-8 code-point boundary so we do not emit a truncated
    // multi-byte UTF-8 sequence.
    while (max_bytes > 0 &&
           (static_cast<unsigned char>(utf8_str[max_bytes]) & 0xC0) == 0x80) {
      --max_bytes;
    }
    if (max_bytes > 0) {
      std::memcpy(d, utf8_str.data(), max_bytes);
    }
    d[max_bytes] = '\0';
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                       "String data, right truncated"};
  }
#endif

  size_t const wire_sz = WireWcharSize();
  if (out_required_bytes) {
    *out_required_bytes = WireCharsToBytes(src.size());
  }
  if (!dest.data) {
    return odbc_internal::StatusRecord::Ok();
  }
  size_t const capacity_units = dest.size_bytes / wire_sz;
  if (capacity_units == 0) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                       "String data, right truncated"};
  }
  if (src.size() < capacity_units) {
    WriteWideToWireBuffer(src, dest.data, src.size(), /*null_terminate=*/true);
    return odbc_internal::StatusRecord::Ok();
  }
  WriteWideToWireBuffer(src, dest.data, capacity_units - 1,
                        /*null_terminate=*/true);
  return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                     "String data, right truncated"};
}

// Writes a single wire-format NUL terminator (one code unit, 2 or 4 bytes)
// at byte offset `char_index * WireWcharSize()` from `dest`.
inline void WriteWireNul(void* dest, size_t char_index) {
  size_t const wire_sz = WireWcharSize();
  std::memset(static_cast<uint8_t*>(dest) + (char_index * wire_sz), 0, wire_sz);
}

// Copies `src` into `dest_data` within `dest_data.buflen` bytes. When
// `null_terminate` is true (SQL_C_CHAR), reserves 1 byte for the NUL
// terminator; when false (SQL_C_BINARY), copies raw bytes without NUL
// termination. Always populates `*dest_data.result_len` with `src.size()`
// on non-negative buffer lengths when `result_len` is non-null.
inline odbc_internal::StatusRecord BoundedCopyToDataBuffer(
    std::string_view src, DataBuffer const& dest_data, bool null_terminate) {
  if (!dest_data.buf) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY090(),
                                       "Destination buffer is null"};
  }
  if (dest_data.buflen < 0) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY090(),
                                       "Buffer length is negative"};
  }
  if (dest_data.result_len != nullptr) {
    *dest_data.result_len = static_cast<SQLLEN>(src.size());
  }
  auto const capacity = static_cast<size_t>(dest_data.buflen);
  if (null_terminate) {
    if (capacity == 0) {
      return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                         "String data, right truncated"};
    }
    auto* dest = reinterpret_cast<char*>(dest_data.buf);
    if (src.size() < capacity) {
      if (!src.empty()) {
        std::memcpy(dest, src.data(), src.size());
      }
      dest[src.size()] = '\0';
      return odbc_internal::StatusRecord::Ok();
    }
    size_t const copy_len = capacity - 1;
    if (copy_len > 0) {
      std::memcpy(dest, src.data(), copy_len);
    }
    dest[copy_len] = '\0';
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                       "String data, right truncated"};
  }

  size_t const copy_len = std::min(src.size(), capacity);
  if (copy_len > 0) {
    std::memcpy(dest_data.buf, src.data(), copy_len);
  }
  if (src.size() > capacity) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                       "Binary data, right truncated"};
  }
  return odbc_internal::StatusRecord::Ok();
}

// Copies wide string `src` into `dest_data` using the active wire encoding,
// bounding writes to `dest_data.buflen` bytes and NUL-terminating when at
// least one code unit fits. Sets `*dest_data.result_len` to total byte length.
inline odbc_internal::StatusRecord BoundedWideCopyToDataBuffer(
    std::wstring const& src, DataBuffer const& dest_data) {
  if (!dest_data.buf) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY090(),
                                       "Destination buffer is null"};
  }
  if (dest_data.buflen < 0) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY090(),
                                       "Buffer length is negative"};
  }
#ifndef _WIN32
  if (GetEffectiveWireEncoding() == WireEncoding::kUtf8) {
    auto utf8_res = Utf16ToUtf8(src);
    if (!utf8_res.Ok()) {
      return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY000(),
                                         "Conversion Failed"};
    }
    return BoundedCopyToDataBuffer(*utf8_res, dest_data,
                                   /*null_terminate=*/true);
  }
#endif
  size_t const wire_sz = WireWcharSize();
  if (dest_data.result_len != nullptr) {
    *dest_data.result_len = static_cast<SQLLEN>(src.size() * wire_sz);
  }
  size_t const unit_capacity = static_cast<size_t>(dest_data.buflen) / wire_sz;
  if (unit_capacity == 0) {
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                       "String data, right truncated"};
  }
  if (src.size() < unit_capacity) {
    if (src.empty()) {
      WriteWireNul(dest_data.buf, 0);
    } else {
      WriteWideToWireBuffer(src, dest_data.buf, src.size(),
                            /*null_terminate=*/true);
    }
    return odbc_internal::StatusRecord::Ok();
  }
  if (unit_capacity == 1) {
    WriteWireNul(dest_data.buf, 0);
  } else {
    WriteWideToWireBuffer(src, dest_data.buf, unit_capacity - 1,
                          /*null_terminate=*/true);
  }
  return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_01004(),
                                     "String data, right truncated"};
}

inline odbc_internal::StatusRecord WStrToOutputBufferResponse(
    std::wstring const& wstr, SQLPOINTER dest_buf, SQLLEN buffer_length,
    SQLINTEGER src_len, SQLINTEGER supp_max_len, SQLLEN* res_len) {
  auto status_record = odbc_internal::StatusRecord::Ok();
  size_t const wire_sz = WireWcharSize();

  if (wstr.empty()) {
    if (dest_buf && buffer_length > 0) {
      WriteWireNul(dest_buf, 0);
    }
    if (res_len) {
      *res_len = 0;
    }
    return status_record;
  }

#ifndef _WIN32
  if (GetEffectiveWireEncoding() == WireEncoding::kUtf8) {
    auto utf8_res = Utf16ToUtf8(wstr);
    if (!utf8_res.Ok()) {
      return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_HY000(),
                                         "UTF-8 wire conversion failed"};
    }
    std::string const& utf8_str = *utf8_res;
    auto const utf8_len = static_cast<SQLLEN>(utf8_str.size());
    if (buffer_length > utf8_len) {
      if (res_len) {
        *res_len = utf8_len;
      }
      if (dest_buf) {
        if (!utf8_str.empty()) {
          std::memcpy(dest_buf, utf8_str.data(), utf8_str.size());
        }
        static_cast<char*>(dest_buf)[utf8_str.size()] = '\0';
      }
      return status_record;
    }
    if (supp_max_len <= src_len && supp_max_len <= buffer_length &&
        buffer_length > 0) {
      auto trunc_status = WriteWideToWireBufferTruncating(
          wstr, OutputBuffer{dest_buf, static_cast<size_t>(buffer_length)});
      if (res_len) {
        *res_len = buffer_length;
      }
      return trunc_status;
    }
    return odbc_internal::StatusRecord{odbc_internal::SQLStates::k_22003(),
                                       "Buffer length is insufficient"};
  }
#endif

  if (buffer_length > src_len) {
    if (res_len) {
      *res_len = src_len * static_cast<SQLLEN>(wire_sz);
    }
    if (dest_buf) {
      WriteWideToWireBuffer(wstr, dest_buf, src_len, /*null_terminate=*/true);
    }
  } else if (supp_max_len <= buffer_length && buffer_length <= src_len &&
             buffer_length > 0) {
    if (res_len) {
      *res_len = buffer_length * static_cast<SQLLEN>(wire_sz);
    }
    if (dest_buf) {
      WriteWideToWireBuffer(wstr, dest_buf, buffer_length - 1,
                            /*null_terminate=*/true);
    }
    status_record = odbc_internal::StatusRecord{
        google::cloud::odbc_internal::SQLStates::k_01004(), "Data truncated"};
  } else {
    status_record = odbc_internal::StatusRecord{
        google::cloud::odbc_internal::SQLStates::k_22003(),
        "Buffer length is insufficient"};
  }
  return status_record;
}

SQLRETURN AddressToPointer(SQLPOINTER ptr, SQLPOINTER out_buf,
                           SQLINTEGER* str_len_ptr);

SQLRETURN AddressToPointer(SQLPOINTER ptr, SQLPOINTER out_buf,
                           SQLSMALLINT* str_len_ptr);

odbc_internal::StatusRecord WStrIntervalBufferResponse(
    std::wstring const& wstr, SQLPOINTER dest_buf, SQLLEN buffer_length,
    SQLINTEGER char_len, SQLINTEGER whole_digits_count, SQLLEN* res_len);
}  // namespace google::cloud::odbc_bq_driver_internal

#endif  // CPP_BIGQUERY_ODBC_GOOGLE_CLOUD_ODBC_BQ_DRIVER_INTERNAL_ODBC_TYPE_UTILS_H
