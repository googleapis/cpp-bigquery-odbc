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

#include "google/cloud/odbc/bq_driver/internal/data_translation.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {

using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_internal::StatusRecordOr;
using ::google::cloud::odbc_testing_utils::StatusRecIs;
using ::testing::StrEq;
using json = nlohmann::json;
using ::fuzztest::Arbitrary;
using ::fuzztest::InRange;
using google::cloud::odbc_bq_driver_internal::BqConvertSQLWCHARToString;

TEST(CheckLimitsArithmetic, Basic) {
  StatusRecord status_record;
  status_record = CheckLimitsArithmetic<int, double>(100);
  EXPECT_TRUE(status_record.ok());

  status_record = CheckLimitsArithmetic<int, double>(-100);
  EXPECT_TRUE(status_record.ok());

  status_record = CheckLimitsArithmetic<int, unsigned char>(-1);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Numeric value out of range", status_record.message);

  status_record = CheckLimitsArithmetic<int, char>(-100);
  EXPECT_TRUE(status_record.ok());

  status_record = CheckLimitsArithmetic<int, char>(-200);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Numeric value out of range", status_record.message);

  status_record = CheckLimitsArithmetic<double, int>(100.0);
  EXPECT_TRUE(status_record.ok());

  status_record = CheckLimitsArithmetic<double, int>(100.5);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01S07(), status_record.sql_state);
  EXPECT_EQ("Fractional truncation", status_record.message);

  status_record = CheckLimitsArithmetic<double, unsigned char>(-200.5);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Numeric value out of range", status_record.message);

  status_record = CheckLimitsArithmetic<int64_t, int>(100);
  EXPECT_TRUE(status_record.ok());

  status_record = CheckLimitsArithmetic<int64_t, int>(9223372036854775807);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Numeric value out of range", status_record.message);

  status_record = CheckLimitsArithmetic<double, int>(922337203685477.1);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Numeric value out of range", status_record.message);

  status_record = CheckLimitsArithmetic<double, int>(92233720.1);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01S07(), status_record.sql_state);
  EXPECT_EQ("Fractional truncation", status_record.message);

  status_record = CheckLimitsArithmetic<bool, int>(true);
  EXPECT_TRUE(status_record.ok());
}

template <typename SrcType, typename DestType>
void FromArithmeticToArithmeticTest(SrcType src_val, DestType expected_val,
                                    SQLSMALLINT dest_type,
                                    std::string const& expected_state = "",
                                    std::string const& expected_message = "") {
  SQLPOINTER buf = malloc(50);
  DataBuffer data = {dest_type, buf, 50, nullptr};
  DSValue ds_value;

  ArithmeticToDSValue<SrcType>(src_val, ds_value);
  StatusRecord status_record =
      ConvertFromArithmeticDSValue<SrcType>(ds_value, data);
  if (expected_state.empty() || expected_state == SQLStates::k_01S07()) {
    auto* returned_val = reinterpret_cast<DestType*>(data.buf);
    EXPECT_EQ(*returned_val, expected_val);
    EXPECT_EQ(expected_message, status_record.message);
  } else {
    EXPECT_EQ(expected_state, status_record.sql_state);
    EXPECT_EQ(expected_message, status_record.message);
  }

  free(buf);
}

template <typename SQLType, typename CType>
void FromIntervalToExpectedTest(SQLINTERVAL interval_type, CType interval_value,
                                SQLSMALLINT c_type) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = interval_type;
  switch (interval_type) {
    case SQL_IS_DAY:
      interval.intval.day_second.day = interval_value;
      break;
    case SQL_IS_MINUTE:
      interval.intval.day_second.minute = interval_value;
      break;
    case SQL_IS_HOUR:
      interval.intval.day_second.hour = interval_value;
      break;
    case SQL_IS_MONTH:
      interval.intval.year_month.month = interval_value;
      break;
    case SQL_IS_YEAR:
      interval.intval.year_month.year = interval_value;
      break;
    default:
      throw std::runtime_error("Invalid interval Type");
      break;
  }
  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[80];

  DataBuffer dest_data{c_type, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto returned_val = reinterpret_cast<SQLType*>(dest_data.buf);
  auto expected_val = static_cast<CType>(interval_value);

  EXPECT_EQ(*returned_val, expected_val);
}

template <typename SrcType>
void FromArithmeticToStringTest(SrcType src_val,
                                std::string const& expected_val,
                                SQLSMALLINT dest_type,
                                std::string const& expected_state = "",
                                std::string const& expected_message = "") {
  SQLPOINTER buf = malloc(50);
  DataBuffer data = {dest_type, buf, 50, nullptr};
  DSValue ds_value;

  ArithmeticToDSValue<SrcType>(src_val, ds_value);
  StatusRecord status_record =
      ConvertFromArithmeticDSValue<SrcType>(ds_value, data);
  if (expected_state.empty() || expected_state == SQLStates::k_01S07()) {
    std::string returned_val =
        reinterpret_cast<char*>(static_cast<SQLCHAR*>(data.buf));
    if constexpr (std::is_same_v<SrcType, SQLCHAR*>) {
      EXPECT_EQ(returned_val, expected_val);
    } else if constexpr (std::is_same_v<SrcType, float>) {
      EXPECT_EQ(std::stof(returned_val), std::stof(expected_val));
    } else if constexpr (std::is_same_v<SrcType, double>) {
      EXPECT_EQ(std::stod(returned_val), std::stod(expected_val));
    } else if constexpr (std::is_same_v<SrcType, int>) {
      EXPECT_EQ(std::stoi(returned_val), std::stoi(expected_val));
    } else if constexpr (std::is_same_v<SrcType, int64_t>) {
      EXPECT_EQ(std::stol(returned_val), std::stol(expected_val));
    } else {
      EXPECT_EQ(std::stod(returned_val), std::stod(expected_val));
    }
    EXPECT_EQ(expected_message, status_record.message);
  } else {
    EXPECT_EQ(expected_state, status_record.sql_state);
    EXPECT_EQ(expected_message, status_record.message);
  }

  free(buf);
}

TEST(ConvertFromArithmeticDsValue, ToSqlCFloat) {
  FromArithmeticToArithmeticTest<int64_t, SQLREAL>(42, 42, SQL_C_FLOAT);
  FromArithmeticToArithmeticTest<int64_t, SQLREAL>(
      922337203437347, 922337203437347, SQL_C_FLOAT);
  FromArithmeticToArithmeticTest<double, SQLREAL>(42.1, 42.1, SQL_C_FLOAT);
  FromArithmeticToArithmeticTest<double, SQLREAL>(-1.1, -1.1, SQL_C_FLOAT);
}

TEST(ConvertFromArithmeticDsValue, NullDestinationBufferReturnsHY090) {
  DSValue ds_value;
  ArithmeticToDSValue<int64_t>(42, ds_value);
  SQLLEN result_len = 0;
  DataBuffer dest_data = {SQL_C_SBIGINT, nullptr, sizeof(SQLBIGINT),
                          &result_len};
  StatusRecord status =
      ConvertFromArithmeticDSValue<int64_t>(ds_value, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                  StrEq("Destination buffer is null")));
}

TEST(ConvertFromArithmeticDsValue, ToSqlCSShort) {
  FromArithmeticToArithmeticTest<int64_t, SQLSMALLINT>(42, 42, SQL_C_SSHORT);
  FromArithmeticToArithmeticTest<int64_t, SQLSMALLINT>(
      92233720368547, 1111, SQL_C_SSHORT, SQLStates::k_22003(),
      "Numeric value out of range");
  FromArithmeticToArithmeticTest<int64_t, SQLSMALLINT>(-13, -13, SQL_C_SSHORT);
  FromArithmeticToArithmeticTest<float, SQLSMALLINT>(
      1.1, 1, SQL_C_SSHORT, SQLStates::k_01S07(), "Fractional truncation");
  FromArithmeticToArithmeticTest<double, SQLSMALLINT>(
      -42.1, -42, SQL_C_SSHORT, SQLStates::k_01S07(), "Fractional truncation");
}

TEST(ConvertFromArithmeticDsValue, ToSqlCUShort) {
  FromArithmeticToArithmeticTest<int64_t, SQLUSMALLINT>(42, 42, SQL_C_USHORT);
  FromArithmeticToArithmeticTest<int64_t, SQLUSMALLINT>(
      92233720368547, 1111, SQL_C_USHORT, SQLStates::k_22003(),
      "Numeric value out of range");
  FromArithmeticToArithmeticTest<int64_t, SQLUSMALLINT>(
      -13, -13, SQL_C_USHORT, SQLStates::k_22003(),
      "Numeric value out of range");
  FromArithmeticToArithmeticTest<float, SQLUSMALLINT>(
      1.1, 1, SQL_C_USHORT, SQLStates::k_01S07(), "Fractional truncation");
  FromArithmeticToArithmeticTest<double, SQLUSMALLINT>(
      -42.1, -42, SQL_C_USHORT, SQLStates::k_22003(),
      "Numeric value out of range");
}

TEST(ConvertFromArithmeticDsValue, ToSqlCChar) {
  FromArithmeticToStringTest<int64_t>(42, "42", SQL_C_CHAR);
  FromArithmeticToStringTest<int64_t>(-42, "-42", SQL_C_CHAR);
  FromArithmeticToStringTest<int64_t>(9223372036854775807,
                                      "9223372036854775807", SQL_C_CHAR);
  FromArithmeticToStringTest<float>(42.1, "42.1", SQL_C_CHAR);
  FromArithmeticToStringTest<double>(92233720367.1, "92233720367.1",
                                     SQL_C_CHAR);
}

namespace {

template <typename SrcType>
void VerifyArithmeticToWCharBounds(SrcType src_val) {
  SCOPED_TRACE(src_val);
  DSValue ds_value;
  ArithmeticToDSValue<SrcType>(src_val, ds_value);

  std::string const expected = std::to_string(src_val);
  size_t const wire_sz = WireWcharSize();
  auto const expected_bytes = static_cast<SQLLEN>(expected.size() * wire_sz);
  constexpr size_t kGuard = 16;  // Multiple of 8 to keep slice aligned.
  constexpr uint8_t kSentinel = 0xA5;

  auto check_buffer = [&](SQLLEN buflen, bool expect_ok,
                          std::string const& expected_state,
                          std::string const& expected_prefix) {
    SCOPED_TRACE(buflen);
    size_t const alloc_bytes = buflen > 0 ? static_cast<size_t>(buflen) : 0;
    std::vector<uint8_t> storage(kGuard + alloc_bytes + kGuard, kSentinel);
    SQLLEN res_len = -999;
    DataBuffer data = {SQL_C_WCHAR, storage.data() + kGuard, buflen, &res_len};

    StatusRecord status = ConvertFromArithmeticDSValue<SrcType>(ds_value, data);
    if (expect_ok) {
      EXPECT_TRUE(status.ok()) << status.sql_state << ": " << status.message;
    } else {
      EXPECT_FALSE(status.ok());
      EXPECT_EQ(status.sql_state, expected_state);
    }

    // Leading and trailing sentinels must never be modified.
    for (size_t i = 0; i < kGuard; ++i) {
      EXPECT_EQ(storage[i], kSentinel) << "leading sentinel clobbered at " << i;
    }
    for (size_t i = kGuard + alloc_bytes; i < storage.size(); ++i) {
      EXPECT_EQ(storage[i], kSentinel)
          << "trailing sentinel clobbered at offset "
          << (i - kGuard - alloc_bytes) << " (buflen=" << buflen << ")";
    }

    if (buflen < 0) {
      EXPECT_EQ(res_len, -999);
      return;
    }

    EXPECT_EQ(res_len, expected_bytes);
    size_t const unit_capacity = static_cast<size_t>(buflen) / wire_sz;
    if (unit_capacity == 0) {
      for (size_t i = 0; i < alloc_bytes; ++i) {
        EXPECT_EQ(storage[kGuard + i], kSentinel)
            << "sub-wchar buffer modified at byte " << i;
      }
    } else {
      auto converted = BqConvertSQLWCHARToString(
          reinterpret_cast<SQLWCHAR const*>(storage.data() + kGuard), SQL_NTS);
      ASSERT_TRUE(converted.Ok());
      EXPECT_EQ(*converted, expected_prefix);

      // Trailing partial-unit bytes in odd/unaligned buffers must stay intact.
      size_t const written_bytes = (expected_prefix.size() + 1) * wire_sz;
      for (size_t i = written_bytes; i < alloc_bytes; ++i) {
        EXPECT_EQ(storage[kGuard + i], kSentinel)
            << "unwritten trailing byte modified at " << i
            << " (buflen=" << buflen << ")";
      }
    }
  };

  // Sufficient buffer.
  check_buffer(static_cast<SQLLEN>((expected.size() + 8) * wire_sz), true, "",
               expected);

  // Exact-fit buffer (chars + NUL).
  check_buffer(static_cast<SQLLEN>((expected.size() + 1) * wire_sz), true, "",
               expected);

  // Undersized even-byte and odd-byte buffers: exact char count without NUL,
  // 10 bytes, 12 bytes (exercises src_len < buflen < (src_len + 1) * wire_sz
  // when src_len == 10), single wire unit (NUL only), and 1/3/5 odd bytes.
  for (SQLLEN buflen :
       {expected_bytes, static_cast<SQLLEN>(10), static_cast<SQLLEN>(12),
        static_cast<SQLLEN>(wire_sz), SQLLEN{1}, SQLLEN{3}, SQLLEN{5}}) {
    if (buflen >= static_cast<SQLLEN>((expected.size() + 1) * wire_sz)) {
      continue;
    }
    size_t const unit_cap = static_cast<size_t>(buflen) / wire_sz;
    std::string const prefix =
        unit_cap > 0 ? expected.substr(0, unit_cap - 1) : "";
    check_buffer(buflen, false, SQLStates::k_22003(), prefix);
  }

  // Zero-length buffer.
  check_buffer(0, false, SQLStates::k_22003(), "");

  // Negative-length buffers.
  check_buffer(-1, false, SQLStates::k_HY090(), "");
  check_buffer(-10, false, SQLStates::k_HY090(), "");

  // Null buffer.
  {
    SQLLEN res_len = -999;
    DataBuffer null_data = {SQL_C_WCHAR, nullptr, 32, &res_len};
    StatusRecord status =
        ConvertFromArithmeticDSValue<SrcType>(ds_value, null_data);
    EXPECT_FALSE(status.ok());
    EXPECT_EQ(status.sql_state, SQLStates::k_HY090());
    EXPECT_EQ(res_len, -999);
  }
}

}  // namespace

TEST(ConvertFromArithmeticDsValue, ToSqlCWCharBoundsInt64AndFloat64) {
  VerifyArithmeticToWCharBounds<SQLBIGINT>(std::numeric_limits<int64_t>::min());
  VerifyArithmeticToWCharBounds<SQLBIGINT>(1234567890LL);
  VerifyArithmeticToWCharBounds<SQLBIGINT>(42LL);
  VerifyArithmeticToWCharBounds<SQLDOUBLE>(-123456.789012);
  VerifyArithmeticToWCharBounds<SQLDOUBLE>(42.5);
}

#ifndef _WIN32
TEST(ConvertFromArithmeticDsValue, ToSqlCWCharBoundsUtf16AndUtf32) {
  struct EncodingGuard {
    ~EncodingGuard() { SetWcharEncodingFromConfig(""); }
  } guard;

  for (char const* encoding : {"UTF-16LE", "UTF-32LE"}) {
    SCOPED_TRACE(encoding);
    SetWcharEncodingFromConfig(encoding);
    VerifyArithmeticToWCharBounds<SQLBIGINT>(
        std::numeric_limits<int64_t>::min());
    VerifyArithmeticToWCharBounds<SQLBIGINT>(1234567890LL);
    VerifyArithmeticToWCharBounds<SQLDOUBLE>(-123456.789012);
  }
}
#endif

TEST(ConvertFromArithmeticDsValue, ToSqlCBit) {
  FromArithmeticToArithmeticTest<int64_t, SQLCHAR>(1, 1, SQL_C_BIT);
  FromArithmeticToArithmeticTest<int64_t, SQLCHAR>(0, 0, SQL_C_BIT);
  FromArithmeticToArithmeticTest<int64_t, SQLCHAR>(
      2, 42 /* doesn't matter */, SQL_C_BIT, SQLStates::k_22003(),
      "Numeric value out of range");
  FromArithmeticToArithmeticTest<int64_t, SQLCHAR>(
      -1, 42 /* doesn't matter */, SQL_C_BIT, SQLStates::k_22003(),
      "Numeric value out of range");
}

// Numeric Function Unit Test
TEST(GetNumericDetailsFromStr, ToNumericVal) {
  SQL_NUMERIC_STRUCT numst;
  std::string str_input = "121.66";
  SQLCHAR precision = 5;
  SQLSCHAR scale = 2;
  SQLCHAR sign = 1; /* 0 for negative, 1 for positive */
  SQLCHAR val[SQL_MAX_NUMERIC_LEN] = "12166";
  auto status_record = GetNumericDetailsFromStr(str_input, numst);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(numst.precision, precision);
  EXPECT_EQ(numst.sign, sign);
  EXPECT_EQ(numst.scale, scale);
}

template <typename DestType>
void FromNumericToAllTest(std::string const& src_val, DestType expected_val,
                          SQLSMALLINT dest_type,
                          std::string const& expected_state = "",
                          std::string const& expected_message = "") {
  SQLPOINTER buf = malloc(50);
  SQLLEN result_len = 0;
  DataBuffer data = {dest_type, buf, 50, &result_len};
  DSValue ds_value;

  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);
  if (expected_state.empty() || expected_state == SQLStates::k_01S07()) {
    auto* returned_val = reinterpret_cast<DestType*>(data.buf);
    EXPECT_EQ(*returned_val, expected_val);
    EXPECT_EQ(result_len, sizeof(DestType));
    EXPECT_EQ(expected_message, status_record.message);
  } else {
    EXPECT_EQ(expected_state, status_record.sql_state);
    EXPECT_EQ(expected_message, status_record.message);
  }

  free(buf);
}

TEST(ConvertFromNumericDSValue, ToSqlCFloat) {
  FromNumericToAllTest<SQLREAL>("42", 42, SQL_C_FLOAT);
  FromNumericToAllTest<SQLREAL>("42.1", 42.1, SQL_C_FLOAT);
  FromNumericToAllTest<SQLREAL>("-1.1", -1.1, SQL_C_FLOAT);
  FromNumericToAllTest<SQLREAL>("abc", 0, SQL_C_FLOAT, SQLStates::k_HY000(),
                                "Invalid conversion");
  FromNumericToAllTest<SQLREAL>("-1.0e100", 0, SQL_C_FLOAT,
                                SQLStates::k_22003(),
                                "Numeric value out of range");
}

TEST(ConvertFromNumericDSValue, ToSqlCNumeric) {
  // Prepare buffer for SQL_NUMERIC_STRUCT
  SQL_NUMERIC_STRUCT numeric_struct;
  memset(&numeric_struct, 0, sizeof(numeric_struct));

  // Successful conversion cases
  SQLPOINTER buf = &numeric_struct;
  SQLLEN result_len = 0;
  DataBuffer data = {SQL_C_NUMERIC, buf, sizeof(SQL_NUMERIC_STRUCT),
                     &result_len};

  {
    DSValue ds_value;
    uint64_t value = 0;
    StringToDSValue("42", ds_value);
    StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);
    memcpy(&value, numeric_struct.val, sizeof(value));
    EXPECT_EQ(value, 42);
    EXPECT_EQ(numeric_struct.sign, 1);  // Positive number
    EXPECT_EQ(result_len, sizeof(SQL_NUMERIC_STRUCT));
  }

  {
    DSValue ds_value;
    uint64_t value = 0;
    StringToDSValue("-99", ds_value);
    StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);
    memcpy(&value, numeric_struct.val, sizeof(value));
    EXPECT_EQ(value, 99);
    EXPECT_EQ(numeric_struct.sign, 0);  // Negative number
    EXPECT_EQ(result_len, sizeof(SQL_NUMERIC_STRUCT));
  }

  // Failure cases
  {
    DSValue ds_value;
    StringToDSValue("abc", ds_value);  // Invalid numeric input
    StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);

    EXPECT_EQ(status_record.sql_state,
              SQLStates::k_HY000());  // Invalid conversion error
    EXPECT_EQ(status_record.message, "Invalid conversion");
  }

  {
    DSValue ds_value;
    StringToDSValue("123456789123456789123456789123456789.123456789", ds_value);
    StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);
    EXPECT_EQ(status_record.sql_state,
              SQLStates::k_22003());  // Expect "Numeric value out of range"
    EXPECT_EQ(status_record.message, "Numeric value out of range");
  }

  {
    DSValue ds_value;
    uint64_t value = 0;
    StringToDSValue("-0.00000000000000000000000000000000000001", ds_value);
    StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);
    memcpy(&value, numeric_struct.val, sizeof(value));
    EXPECT_EQ(value, 0);
    EXPECT_EQ(numeric_struct.scale, 0);
    EXPECT_EQ(numeric_struct.sign, 1);
    EXPECT_EQ(result_len, sizeof(SQL_NUMERIC_STRUCT));
    EXPECT_EQ(status_record.CalculateReturnCode(), SQL_SUCCESS);
  }

  {
    DSValue ds_value;
    uint64_t value = 0;
    StringToDSValue("0.123456789123456789", ds_value);
    StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);
    memcpy(&value, numeric_struct.val, sizeof(value));
    EXPECT_EQ(value, 123456789);
    EXPECT_EQ(numeric_struct.scale, 9);
    EXPECT_EQ(numeric_struct.sign, 1);
    EXPECT_EQ(result_len, sizeof(SQL_NUMERIC_STRUCT));
    EXPECT_EQ(status_record.sql_state, SQLStates::k_01S07());
    EXPECT_EQ(status_record.message,
              "Fractional truncation (loss of precision)");
    EXPECT_EQ(status_record.CalculateReturnCode(), SQL_SUCCESS_WITH_INFO);
  }
}

TEST(ConvertFromNumericDSValue, ToSqlCSshort) {
  FromNumericToAllTest<SQLSMALLINT>("42", 42, SQL_C_SSHORT);
  FromNumericToAllTest<SQLSMALLINT>(
      "42.1", 42, SQL_C_SSHORT, SQLStates::k_01S07(), "Fractional truncation");
  FromNumericToAllTest<SQLSMALLINT>("-3", -3, SQL_C_SSHORT);
  FromNumericToAllTest<SQLSMALLINT>("-17.1", -17, SQL_C_SSHORT,
                                    SQLStates::k_01S07(),
                                    "Fractional truncation");
}

TEST(ConvertFromNumericDSValue, ToSqlCUshort) {
  FromNumericToAllTest<SQLUSMALLINT>("42", 42, SQL_C_USHORT);
  FromNumericToAllTest<SQLUSMALLINT>(
      "42.1", 42, SQL_C_USHORT, SQLStates::k_01S07(), "Fractional truncation");
  FromNumericToAllTest<SQLUSMALLINT>("-3", 11111 /* doesn't matter */,
                                     SQL_C_USHORT, SQLStates::k_22003(),
                                     "Numeric value out of range");
  FromNumericToAllTest<SQLUSMALLINT>("-17.1", 11111 /* doesn't matter */,
                                     SQL_C_USHORT, SQLStates::k_22003(),
                                     "Numeric value out of range");
}

TEST(ConvertFromNumericDSValue, ToSqlCCharSuccess) {
  SQLPOINTER buf = malloc(50);
  SQLLEN result_len = 0;
  DataBuffer data = {SQL_C_CHAR, buf, 50, &result_len};
  DSValue ds_value;
  std::string src_val = "123";

  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromNumericDSValue(ds_value, data);
  ASSERT_TRUE(status_record.ok());
  std::string returned_val = reinterpret_cast<char*>(data.buf);
  EXPECT_EQ(returned_val, src_val);
  free(buf);
}
// End Numeric conversion function unit test

TEST(ConvertFromStringDSValue, ToSqlCCharSuccess) {
  SQLPOINTER buf = malloc(50);
  SQLLEN result_len = 0;
  DataBuffer data = {SQL_C_CHAR, buf, 50, &result_len};
  DSValue ds_value;
  std::string src_val = "Hello";

  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromStringDSValue(ds_value, data);
  ASSERT_TRUE(status_record.ok());
  std::string returned_val = reinterpret_cast<char*>(data.buf);
  EXPECT_EQ(returned_val, src_val);
  EXPECT_EQ(result_len, (SQLLEN)src_val.size());

  free(buf);
}

TEST(ConvertFromStringDSValue, ToSqlCCharTruncation) {
  SQLLEN buflen = 10;
  SQLLEN result_len = 0;
  SQLPOINTER buf = malloc(buflen);
  DataBuffer data = {SQL_C_CHAR, buf, buflen, &result_len};
  DSValue ds_value;
  std::string src_val = "1234567891011";

  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromStringDSValue(ds_value, data);
  ASSERT_FALSE(status_record.ok());
  std::string returned_val = reinterpret_cast<char*>(data.buf);
  EXPECT_EQ(returned_val, src_val.substr(0, buflen - 1));
  EXPECT_EQ(result_len, static_cast<SQLLEN>(src_val.size()));
  EXPECT_EQ(SQLStates::k_01004(), status_record.sql_state);
  EXPECT_EQ("String data, right truncated", status_record.message);

  free(buf);
}

template <typename DestType>
void FromStringToArithmeticTest(std::string const& src_val,
                                DestType expected_val, SQLSMALLINT dest_type,
                                std::string const& expected_state = "",
                                std::string const& expected_message = "") {
  SQLPOINTER buf = malloc(50);
  SQLLEN result_len = 0;
  DataBuffer data = {dest_type, buf, 50, &result_len};
  DSValue ds_value;

  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromStringDSValue(ds_value, data);
  if (expected_state.empty() || expected_state == SQLStates::k_01S07()) {
    auto returned_val = reinterpret_cast<DestType*>(data.buf);
    EXPECT_EQ(*returned_val, expected_val);
    EXPECT_EQ(result_len, sizeof(DestType));
    EXPECT_EQ(expected_message, status_record.message);
  } else {
    EXPECT_EQ(expected_state, status_record.sql_state);
    EXPECT_EQ(expected_message, status_record.message);
  }

  free(buf);
}

TEST(ConvertFromStringDSValue, ToSqlCFloat) {
  FromStringToArithmeticTest<SQLREAL>("42", 42, SQL_C_FLOAT);
  FromStringToArithmeticTest<SQLREAL>("42.1", 42.1, SQL_C_FLOAT);
  FromStringToArithmeticTest<SQLREAL>("-1.1", -1.1, SQL_C_FLOAT);
}

TEST(ConvertFromStringDSValue, ToSqlCSshort) {
  FromStringToArithmeticTest<SQLSMALLINT>("42", 42, SQL_C_SSHORT);
  FromStringToArithmeticTest<SQLSMALLINT>(
      "42.1", 42, SQL_C_SSHORT, SQLStates::k_01S07(), "Fractional truncation");
  FromStringToArithmeticTest<SQLSMALLINT>("-3", -3, SQL_C_SSHORT);
  FromStringToArithmeticTest<SQLSMALLINT>("-17.1", -17, SQL_C_SSHORT,
                                          SQLStates::k_01S07(),
                                          "Fractional truncation");
}

TEST(ConvertFromStringDSValue, ToSqlCUshort) {
  FromStringToArithmeticTest<SQLUSMALLINT>("42", 42, SQL_C_USHORT);
  FromStringToArithmeticTest<SQLUSMALLINT>(
      "42.1", 42, SQL_C_USHORT, SQLStates::k_01S07(), "Fractional truncation");
  FromStringToArithmeticTest<SQLUSMALLINT>("-3", 11111 /* doesn't matter */,
                                           SQL_C_USHORT, SQLStates::k_22003(),
                                           "Numeric value out of range");
  FromStringToArithmeticTest<SQLUSMALLINT>("-17.1", 11111 /* doesn't matter */,
                                           SQL_C_USHORT, SQLStates::k_22003(),
                                           "Numeric value out of range");
}

TEST(ConvertFromStringDSValue, ToSqlCBinaryNonNumericAndExactFit) {
  DSValue ds_value;
  std::string const src_val = "hello_non_numeric";
  StringToDSValue(src_val, ds_value);

  // Larger buffer: succeeds with no trailing NUL written beyond src_val.size()
  {
    SQLLEN const buflen = 30;
    std::vector<char> buf(buflen + 4, '\xAA');
    SQLLEN res_len = -1;
    DataBuffer data{SQL_C_BINARY, buf.data(), buflen, &res_len};
    StatusRecord status = ConvertFromStringDSValue(ds_value, data);
    ASSERT_TRUE(status.ok());
    EXPECT_EQ(res_len, static_cast<SQLLEN>(src_val.size()));
    EXPECT_EQ(std::string(buf.data(), src_val.size()), src_val);
    EXPECT_EQ(buf[src_val.size()], '\xAA');
    for (SQLLEN i = buflen; i < static_cast<SQLLEN>(buf.size()); ++i) {
      EXPECT_EQ(buf[i], '\xAA');
    }
  }

  // Exact fit: buflen == src_val.size(), no trailing NUL, guard bytes intact
  {
    auto const buflen = static_cast<SQLLEN>(src_val.size());
    std::vector<char> buf(buflen + 4, '\xBB');
    SQLLEN res_len = -1;
    DataBuffer data{SQL_C_BINARY, buf.data(), buflen, &res_len};
    StatusRecord status = ConvertFromStringDSValue(ds_value, data);
    ASSERT_TRUE(status.ok());
    EXPECT_EQ(res_len, static_cast<SQLLEN>(src_val.size()));
    EXPECT_EQ(std::string(buf.data(), buflen), src_val);
    for (SQLLEN i = buflen; i < static_cast<SQLLEN>(buf.size()); ++i) {
      EXPECT_EQ(buf[i], '\xBB');
    }
  }
}

TEST(ConvertFromStringDSValue, ToSqlCBinaryTruncationAndInvalidBuffers) {
  DSValue ds_value;
  std::string const src_val = "hello_non_numeric";
  StringToDSValue(src_val, ds_value);

  // Truncation: copies buflen bytes, returns 01004, guard bytes untouched
  {
    SQLLEN const buflen = 5;
    std::vector<char> buf(buflen + 4, '\xCC');
    SQLLEN res_len = -1;
    DataBuffer data{SQL_C_BINARY, buf.data(), buflen, &res_len};
    StatusRecord status = ConvertFromStringDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("Binary data, right truncated")));
    EXPECT_EQ(res_len, static_cast<SQLLEN>(src_val.size()));
    EXPECT_EQ(std::string(buf.data(), buflen), src_val.substr(0, buflen));
    for (SQLLEN i = buflen; i < static_cast<SQLLEN>(buf.size()); ++i) {
      EXPECT_EQ(buf[i], '\xCC');
    }
  }

  // Zero buflen: returns 01004, sentinel untouched
  {
    std::vector<char> buf(4, '\xDD');
    SQLLEN res_len = -1;
    DataBuffer data{SQL_C_BINARY, buf.data(), 0, &res_len};
    StatusRecord status = ConvertFromStringDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("Binary data, right truncated")));
    EXPECT_EQ(res_len, static_cast<SQLLEN>(src_val.size()));
    for (char c : buf) {
      EXPECT_EQ(c, '\xDD');
    }
  }

  // Negative buflen: returns HY090
  {
    char buf[8] = {'\xEE'};
    SQLLEN res_len = 99;
    DataBuffer data{SQL_C_BINARY, buf, -1, &res_len};
    StatusRecord status = ConvertFromStringDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Buffer length is negative")));
    EXPECT_EQ(res_len, 99);
  }

  // Null buffer: returns HY090
  {
    SQLLEN res_len = 99;
    DataBuffer data{SQL_C_BINARY, nullptr, 8, &res_len};
    StatusRecord status = ConvertFromStringDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Destination buffer is null")));
    EXPECT_EQ(res_len, 99);
  }
}
TEST(ConvertFromDateDSValue, UnsupportedConversion) {
  SQL_DATE_STRUCT date;
  date.year = 2020;
  date.month = 10;
  date.day = 10;
  DSValue src_dsval;
  DateToDSValue(date, src_dsval);
  char dest_buf[11];
  DataBuffer dest_data{SQL_C_ULONG, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromDateDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY000(),
                                  StrEq("Conversion is unsupported")));
}

TEST(ConvertFromDateDSValue, convertToDate) {
  SQL_DATE_STRUCT date;
  date.year = 2020;
  date.month = 10;
  date.day = 10;
  DSValue src_dsval;
  DateToDSValue(date, src_dsval);
  SQLLEN result_len = 0;

  alignas(SQL_DATE_STRUCT) char dest_buf[sizeof(SQL_DATE_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_DATE, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromDateDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_DATE_STRUCT*>(dest_data.buf);

  EXPECT_EQ(data->year, date.year);
  EXPECT_EQ(data->month, date.month);
  EXPECT_EQ(data->day, date.day);
  EXPECT_EQ(result_len, sizeof(SQL_DATE_STRUCT));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromDateDSValue, convertToTimestamp) {
  SQL_DATE_STRUCT date;
  date.year = 2020;
  date.month = 10;
  date.day = 10;
  SQLLEN result_len = 0;

  DSValue src_dsval;
  DateToDSValue(date, src_dsval);

  char dest_buf[sizeof(SQL_TIMESTAMP_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_TIMESTAMP, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromDateDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  auto* data = reinterpret_cast<SQL_TIMESTAMP_STRUCT*>(dest_buf);
  EXPECT_EQ(data->year, date.year);
  EXPECT_EQ(data->month, date.month);
  EXPECT_EQ(data->day, date.day);
  EXPECT_EQ(result_len, sizeof(SQL_TIMESTAMP_STRUCT));
}

TEST(ConvertFromDateDSValue, convertToBinarySuccess) {
  SQL_DATE_STRUCT date;
  date.year = 2020;
  date.month = 10;
  date.day = 10;
  SQLLEN result_len = 0;

  DSValue src_dsval;
  DateToDSValue(date, src_dsval);
  char dest_buf[20];
  DataBuffer dest_data = {SQL_C_BINARY, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromDateDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto* data = reinterpret_cast<SQL_DATE_STRUCT*>(dest_buf);

  EXPECT_EQ(data->year, date.year);
  EXPECT_EQ(data->month, date.month);
  EXPECT_EQ(data->day, date.day);
  EXPECT_EQ(result_len, sizeof(SQL_DATE_STRUCT));
}

TEST(ConvertFromDateDSValue, convertToChar) {
  SQL_DATE_STRUCT date;
  date.year = 2020;
  date.month = 10;
  date.day = 10;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  DateToDSValue(date, src_dsval);
  char dest_buf[11];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromDateDSValue(src_dsval, dest_data);
  std::string expected_date = "2020-10-10";
  std::string data(dest_buf);
  EXPECT_EQ(data, expected_date);
  EXPECT_EQ(result_len, (SQLLEN)expected_date.size());
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromDateDSValue, FailureIncorrectConversion) {
  SQL_DATE_STRUCT date;
  date.year = 2020;
  date.month = 10;
  date.day = 10;
  DSValue src_dsval;
  DateToDSValue(date, src_dsval);
  wchar_t dest_buf[11];
  DataBuffer dest_data = {SQL_DATE, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromDateDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY000(),
                                  StrEq("Conversion is unsupported")));
}

TEST(ConvertFromDateDSValue, convertToBinaryInsufficientbuffer) {
  SQL_DATE_STRUCT date;
  date.year = 2020;
  date.month = 10;
  date.day = 10;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  DateToDSValue(date, src_dsval);
  char dest_buf[5];
  DataBuffer dest_data = {SQL_C_BINARY, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromDateDSValue(src_dsval, dest_data);
  EXPECT_EQ(result_len, sizeof(dest_buf));
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                  StrEq("Binary data, right truncated")));
}

TEST(ConvertFromDateDSValue, NullDestinationBuffer) {
  SQL_DATE_STRUCT date_struct = {2024, 9, 10};
  DSValue ds_value;
  DateToDSValue(date_struct, ds_value);

  DataBuffer dest_data = {SQL_C_TYPE_DATE, nullptr, 10, nullptr};

  auto result = ConvertFromDateDSValue(ds_value, dest_data);
  EXPECT_THAT(result, StatusRecIs(SQLStates::k_HY090(),
                                  StrEq("Destination buffer is null")));
}

TEST(ConvertFromDateDSValue, NegativeBufferLength) {
  SQL_DATE_STRUCT date_struct = {2024, 9, 10};
  DSValue ds_value;
  DateToDSValue(date_struct, ds_value);

  char buffer[10];
  DataBuffer dest_data = {SQL_C_CHAR, buffer, -1, nullptr};

  auto result = ConvertFromDateDSValue(ds_value, dest_data);
  EXPECT_THAT(result, StatusRecIs(SQLStates::k_HY090(),
                                  StrEq("Invalid Buffer length")));
}

TEST(ConvertFromDateDSValue, SmallBufferForStringOutput) {
  SQL_DATE_STRUCT date_struct = {2024, 9, 10};
  DSValue ds_value;
  SQLLEN result_len = 0;
  DateToDSValue(date_struct, ds_value);

  char buffer[5];
  DataBuffer dest_data = {SQL_C_CHAR, buffer, sizeof(buffer), &result_len};

  auto result = ConvertFromDateDSValue(ds_value, dest_data);
  EXPECT_THAT(result, StatusRecIs(SQLStates::k_01004(),
                                  StrEq("String data, right truncated")));
  EXPECT_EQ(result_len, sizeof(buffer));
  EXPECT_STREQ(buffer, "YYYY");
}

TEST(ConvertFromTimeDSValue, ToTime) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 33;
  time.second = 48;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);
  alignas(SQL_TIME_STRUCT) char dest_buf[sizeof(SQL_TIME_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_TIME, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_TIME_STRUCT*>(dest_data.buf);

  EXPECT_EQ(data->hour, time.hour);
  EXPECT_EQ(data->minute, time.minute);
  EXPECT_EQ(data->second, time.second);
  EXPECT_EQ(result_len, sizeof(SQL_TIME_STRUCT));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimeDSValue, ToTimeInsufficientbuffercase) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 33;
  time.second = 48;
  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);
  char dest_buf[sizeof(SQL_TIME_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_TIME, dest_buf, 0, nullptr};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_TIME_STRUCT*>(dest_data.buf);
  EXPECT_EQ(data->hour, time.hour);
  EXPECT_EQ(data->minute, time.minute);
  EXPECT_EQ(data->second, time.second);
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimeDSValue, ToTimestamp) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 33;
  time.second = 48;

  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);

  char dest_buf[sizeof(SQL_TIMESTAMP_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_TIMESTAMP, dest_buf, sizeof(dest_buf),
                          nullptr};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  auto* data = reinterpret_cast<SQL_TIMESTAMP_STRUCT*>(dest_buf);
  EXPECT_EQ(data->hour, time.hour);
  EXPECT_EQ(data->minute, time.minute);
  EXPECT_EQ(data->second, time.second);
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimeDSValue, ToBinary) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 33;
  time.second = 48;
  SQLLEN result_len = 0;

  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);
  char dest_buf[20];
  DataBuffer dest_data = {SQL_C_BINARY, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  auto* data = reinterpret_cast<SQL_TIME_STRUCT*>(dest_buf);

  EXPECT_EQ(data->hour, time.hour);
  EXPECT_EQ(data->minute, time.minute);
  EXPECT_EQ(data->second, time.second);
  EXPECT_EQ(result_len, sizeof(SQL_TIME_STRUCT));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimeDSValue, ToWChar) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 07;
  time.second = 20;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);
  SQLWCHAR dest_buf[32] = {0};
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  std::string expected_time = "19:07:20";
  auto data = BqConvertSQLWCHARToString(reinterpret_cast<SQLWCHAR*>(dest_buf),
                                        static_cast<SQLINTEGER>(15));
  EXPECT_STREQ(data->c_str(), expected_time.c_str());
  EXPECT_EQ(result_len, expected_time.size() * sizeof(SQLWCHAR));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimeDSValue, ToChar) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 33;
  time.second = 48;
  SQLLEN result_len = 0;
  SQLLEN expected_size = 8;
  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);
  char dest_buf[16];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  std::string expected_time = "19:33:48";
  std::string data(dest_buf);
  EXPECT_EQ(data, expected_time);
  EXPECT_EQ(result_len, expected_size);
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimeDSValue, InsufficientBufferCase) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 33;
  time.second = 48;
  DSValue src_dsval;
  SQLLEN result_len = 0;
  TimeToDSValue(time, src_dsval);
  char dest_buf[5];
  DataBuffer dest_data = {SQL_C_BINARY, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  EXPECT_EQ(result_len, sizeof(dest_buf));
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_01004());
}

TEST(ConvertFromTimeDSValue, convertToInvalidTypeFailed) {
  SQL_TIME_STRUCT time;
  time.hour = 19;
  time.minute = 33;
  time.second = 48;
  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);
  char dest_buf[16];
  DataBuffer dest_data = {SQL_C_SLONG, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromTimeDSValue(src_dsval, dest_data);
  ASSERT_EQ(status.sql_state, odbc_internal::SQLStates::k_HY000());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromJsonDSValue, ToSqlCCharSuccess) {
  SQLPOINTER buf = malloc(100);
  DataBuffer data = {SQL_C_CHAR, buf, 100, nullptr};
  DSValue ds_value;
  json src_val = nlohmann::json({{"age", 30}, {"name", "Sita"}});
  std::string expected_val = R"({"age":30,"name":"Sita"})";
  std::string str = src_val.dump();
  StringToDSValue(str, ds_value);
  StatusRecord status_record = ConvertFromJsonDSValue(ds_value, data);
  std::string returned_val = static_cast<char*>(data.buf);
  EXPECT_EQ(returned_val, expected_val);
  free(buf);
}

TEST(ConvertFromJsonDSValue, ToSqlCCharFailure) {
  SQLPOINTER buf = malloc(10);
  DataBuffer data = {SQL_C_CHAR, buf, 10, nullptr};
  DSValue ds_value;
  json src_val = nlohmann::json({{"age", 30}, {"name", "Suzan"}});
  std::string expected_val = R"({"age":30,"name":"Suzan"})";
  std::string str = src_val.dump();
  StringToDSValue(str, ds_value);
  StatusRecord status_record = ConvertFromJsonDSValue(ds_value, data);
  EXPECT_THAT(
      status_record,
      StatusRecIs(SQLStates::k_01004(), StrEq("String data, right truncated")));
  free(buf);
}

TEST(ConvertFromJsonDSValue, ToSqlCWcharSuccess) {
  SQLWCHAR dest_buf[100] = {0};
  SQLLEN data_len;
  DataBuffer data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf), &data_len};
  DSValue ds_value;
  json src_val = nlohmann::json({{"age", 30}, {"name", "Shivam"}});
  std::string expected_val = R"({"age":30,"name":"Shivam"})";
  std::string str = src_val.dump();
  StringToDSValue(str, ds_value);
  StatusRecord status_record = ConvertFromJsonDSValue(ds_value, data);
  SQLINTEGER length = data_len / sizeof(SQLWCHAR);
  auto returned_val = BqConvertSQLWCHARToString(
      reinterpret_cast<SQLWCHAR*>(dest_buf), static_cast<SQLINTEGER>(26));
  EXPECT_STREQ(returned_val.GetValue().c_str(), expected_val.c_str());
}

TEST(ConvertFromJsonDSValue, convertToWcharFailed) {
  DSValue ds_value;
  json src_val = nlohmann::json({{"age", 30}, {"name", "Shivam"}});
  std::string expected_val = R"({"age":30,"name":"Shivam"})";
  std::string str = src_val.dump();
  StringToDSValue(str, ds_value);
  char dest_buf[10];
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromJsonDSValue(ds_value, dest_data);
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_22003());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromJsonDSValue, ToSqlCBinarySuccess) {
  SQLPOINTER buf = new char[100];
  SQLLEN data_len;
  DataBuffer data = {SQL_C_BINARY, buf, 100, &data_len};

  DSValue ds_value;
  json src_val = nlohmann::json({{"age", 30}, {"name", "Ravi"}});
  std::string expected_val = R"({"age":30,"name":"Ravi"})";

  std::string str = src_val.dump();
  StringToDSValue(str, ds_value);

  StatusRecord status_record = ConvertFromJsonDSValue(ds_value, data);

  std::string returned_val(static_cast<char*>(buf), data_len);

  EXPECT_EQ(returned_val, expected_val);
  delete[] static_cast<char*>(buf);
}

TEST(ConvertFromJsonDSValue, ToSqlCBinaryFailure) {
  SQLPOINTER buf = new char[5];
  SQLLEN data_len;
  DataBuffer data = {SQL_C_BINARY, buf, 5, &data_len};

  DSValue ds_value;
  json src_val = nlohmann::json({{"age", 30}, {"name", "Ravi"}});
  std::string expected_val = R"({"age":30,"name":"Ravi"})";

  std::string str = src_val.dump();
  StringToDSValue(str, ds_value);

  StatusRecord status_record = ConvertFromJsonDSValue(ds_value, data);

  EXPECT_THAT(
      status_record,
      StatusRecIs(SQLStates::k_01004(), StrEq("String data, right truncated")));
  delete[] static_cast<char*>(buf);
}

TEST(ConvertFromJsonDSValue, ToSqlCWcharNegativeZeroAndNullBuffer) {
  DSValue ds_value;
  std::string const str = R"({"age":30,"name":"Shivam"})";
  StringToDSValue(str, ds_value);

  constexpr size_t kGuard = 8;
  constexpr char kSentinel = '\xCD';

  // Negative buffer length must return HY090 without wrapping buflen /
  // WireWcharSize() and writing past the buffer.
  for (SQLLEN bad_len : {SQLLEN{-1}, SQLLEN{-4}}) {
    SCOPED_TRACE(bad_len);
    std::vector<char> storage(kGuard * 2, kSentinel);
    SQLLEN data_len = 77;
    DataBuffer dest_data = {SQL_C_WCHAR, storage.data() + kGuard, bad_len,
                            &data_len};
    StatusRecord status = ConvertFromJsonDSValue(ds_value, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Buffer length is negative")));
    EXPECT_EQ(data_len, 77);
    EXPECT_EQ(storage, std::vector<char>(kGuard * 2, kSentinel));
  }

  // Null destination buffer must return HY090 instead of dereferencing null.
  {
    SQLLEN data_len = 77;
    DataBuffer dest_data = {SQL_C_WCHAR, nullptr, 64, &data_len};
    StatusRecord status = ConvertFromJsonDSValue(ds_value, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Destination buffer is null")));
    EXPECT_EQ(data_len, 77);
  }

  // Zero and sub-wchar buffer lengths must return 22003 without underflow or
  // writing bytes.
  for (SQLLEN small_len :
       {SQLLEN{0}, static_cast<SQLLEN>(WireWcharSize() - 1)}) {
    SCOPED_TRACE(small_len);
    std::vector<char> storage(kGuard * 2, kSentinel);
    SQLLEN data_len = 77;
    DataBuffer dest_data = {SQL_C_WCHAR, storage.data() + kGuard, small_len,
                            &data_len};
    StatusRecord status = ConvertFromJsonDSValue(ds_value, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_22003(),
                                    StrEq("Buffer length is insufficient")));
    EXPECT_EQ(data_len, 77);
    EXPECT_EQ(storage, std::vector<char>(kGuard * 2, kSentinel));
  }
}

TEST(ConvertFromStructDSValue, ToSqlCWcharNegativeZeroAndNullBuffer) {
  DSValue ds_value;
  std::string const str = R"([{"v":"1"},{"v":"alpha"}])";
  StringToDSValue(str, ds_value);

  constexpr size_t kGuard = 8;
  constexpr char kSentinel = '\xCE';

  {
    std::vector<char> storage(kGuard * 2, kSentinel);
    SQLLEN data_len = 88;
    DataBuffer dest_data = {SQL_C_WCHAR, storage.data() + kGuard, -1,
                            &data_len};
    StatusRecord status = ConvertFromStructDSValue(ds_value, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Buffer length is negative")));
    EXPECT_EQ(data_len, 88);
    EXPECT_EQ(storage, std::vector<char>(kGuard * 2, kSentinel));
  }

  {
    SQLLEN data_len = 88;
    DataBuffer dest_data = {SQL_C_WCHAR, nullptr, 64, &data_len};
    StatusRecord status = ConvertFromStructDSValue(ds_value, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Destination buffer is null")));
    EXPECT_EQ(data_len, 88);
  }

  for (SQLLEN small_len :
       {SQLLEN{0}, static_cast<SQLLEN>(WireWcharSize() - 1)}) {
    SCOPED_TRACE(small_len);
    std::vector<char> storage(kGuard * 2, kSentinel);
    SQLLEN data_len = 88;
    DataBuffer dest_data = {SQL_C_WCHAR, storage.data() + kGuard, small_len,
                            &data_len};
    StatusRecord status = ConvertFromStructDSValue(ds_value, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_22003(),
                                    StrEq("Buffer length is insufficient")));
    EXPECT_EQ(data_len, 88);
    EXPECT_EQ(storage, std::vector<char>(kGuard * 2, kSentinel));
  }
}

TEST(ConvertFromTimestampDSValue, convertToDateInsufficientbuffer) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2020;
  timestamp.month = 1;
  timestamp.day = 10;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 123456;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  // Ensure alignment for SQL_DATE_STRUCT
  alignas(SQL_DATE_STRUCT) char dest_buf[sizeof(SQL_DATE_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_DATE, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_DATE_STRUCT*>(dest_data.buf);

  EXPECT_EQ(data->year, timestamp.year);
  EXPECT_EQ(data->month, timestamp.month);
  EXPECT_EQ(data->day, timestamp.day);
  EXPECT_EQ(result_len, sizeof(SQL_DATE_STRUCT));
  EXPECT_EQ(status.sql_state, SQLStates::k_01S07());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToDateSuccess) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2020;
  timestamp.month = 1;
  timestamp.day = 10;
  timestamp.hour = 00;
  timestamp.minute = 00;
  timestamp.second = 00;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  // Ensure alignment for SQL_DATE_STRUCT
  alignas(SQL_DATE_STRUCT) char dest_buf[sizeof(SQL_DATE_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_DATE, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_DATE_STRUCT*>(dest_data.buf);

  EXPECT_EQ(data->year, timestamp.year);
  EXPECT_EQ(data->month, timestamp.month);
  EXPECT_EQ(data->day, timestamp.day);
  EXPECT_EQ(result_len, sizeof(SQL_DATE_STRUCT));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToTimeInsufficientbuffer) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2020;
  timestamp.month = 1;
  timestamp.day = 10;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 123456;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  // Ensure alignment for SQL_TIME_STRUCT
  alignas(SQL_TIME_STRUCT) char dest_buf[sizeof(SQL_TIME_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_TIME, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_TIME_STRUCT*>(dest_data.buf);

  EXPECT_EQ(data->hour, timestamp.hour);
  EXPECT_EQ(data->minute, timestamp.minute);
  EXPECT_EQ(data->second, timestamp.second);
  EXPECT_EQ(result_len, sizeof(SQL_TIME_STRUCT));
  EXPECT_EQ(status.sql_state, SQLStates::k_01S07());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToTimeSuccess) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 0;
  timestamp.month = 0;
  timestamp.day = 0;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 0;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  // Ensure alignment for SQL_TIME_STRUCT
  alignas(SQL_TIME_STRUCT) char dest_buf[sizeof(SQL_TIME_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_TIME, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_TIME_STRUCT*>(dest_data.buf);

  EXPECT_EQ(data->hour, timestamp.hour);
  EXPECT_EQ(data->minute, timestamp.minute);
  EXPECT_EQ(data->second, timestamp.second);
  EXPECT_EQ(result_len, sizeof(SQL_TIME_STRUCT));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToTimestampSuccess) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 0;
  timestamp.month = 0;
  timestamp.day = 0;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 0;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  // Ensure alignment for SQL_TIMESTAMP_STRUCT
  alignas(SQL_TIMESTAMP_STRUCT) char dest_buf[sizeof(SQL_TIMESTAMP_STRUCT)];
  DataBuffer dest_data = {SQL_C_TYPE_TIMESTAMP, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_TIMESTAMP_STRUCT*>(dest_data.buf);

  EXPECT_EQ(data->year, timestamp.year);
  EXPECT_EQ(data->month, timestamp.month);
  EXPECT_EQ(data->day, timestamp.day);
  EXPECT_EQ(data->hour, timestamp.hour);
  EXPECT_EQ(data->minute, timestamp.minute);
  EXPECT_EQ(data->second, timestamp.second);
  EXPECT_EQ(result_len, sizeof(SQL_TIMESTAMP_STRUCT));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToBinaryInsufficientbuffer) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  char dest_buf[10];
  DataBuffer dest_data = {SQL_C_BINARY, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_22003());
}

TEST(ConvertFromTimestampDSValue, convertToBinarySuccess) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  SQL_TIMESTAMP_STRUCT expected_timestamp;
  expected_timestamp.year = 2024;
  expected_timestamp.month = 10;
  expected_timestamp.day = 20;
  expected_timestamp.hour = 01;
  expected_timestamp.minute = 59;
  expected_timestamp.second = 43;
  expected_timestamp.fraction = 112233000;
  char dest_buf[30];
  DataBuffer dest_data = {SQL_C_BINARY, dest_buf, sizeof(dest_buf),
                          &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto* data = reinterpret_cast<SQL_TIMESTAMP_STRUCT*>(dest_buf);

  EXPECT_EQ(data->year, expected_timestamp.year);
  EXPECT_EQ(data->month, expected_timestamp.month);
  EXPECT_EQ(data->day, expected_timestamp.day);
  EXPECT_EQ(data->hour, expected_timestamp.hour);
  EXPECT_EQ(data->minute, expected_timestamp.minute);
  EXPECT_EQ(data->second, expected_timestamp.second);
  EXPECT_EQ(data->fraction, expected_timestamp.fraction);
  EXPECT_EQ(result_len, sizeof(SQL_TIMESTAMP_STRUCT));
}

TEST(ConvertFromTimestampDSValue, convertToCharSuccess) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  char dest_buf[30];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  std::string expected_date = "2024-10-20 01:59:43.112233";
  std::string data(dest_buf);
  EXPECT_EQ(data, expected_date);
  EXPECT_EQ(result_len, expected_date.size());
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToCharInsufficientbuffer) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  SQLLEN result_len = 0;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  char dest_buf[24];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  std::string data(dest_buf);
  std::string expected_date = "2024-10-20 01:59:43.112";
  EXPECT_EQ(data, expected_date);
  EXPECT_EQ(result_len, sizeof(dest_buf));
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_01004());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToCharFailed) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  char dest_buf[10];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_22003());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToWcharSuccess) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  wchar_t dest_buf[30];
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  std::string expected_date = "2";
  auto* dest = reinterpret_cast<char*>(dest_buf);
  std::string data(dest);
  EXPECT_EQ(data, expected_date);
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToWcharInsufficientbuffer) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  wchar_t dest_buf[24];
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf, 24, nullptr};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_22003());
  EXPECT_EQ(status.message, "Buffer length is insufficient");
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToWcharFailed) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  char dest_buf[10];
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_22003());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromTimestampDSValue, convertToInvalidTypeFailed) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = 2024;
  timestamp.month = 10;
  timestamp.day = 20;
  timestamp.hour = 01;
  timestamp.minute = 59;
  timestamp.second = 43;
  timestamp.fraction = 112233;
  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  char dest_buf[10];
  DataBuffer dest_data = {SQL_C_SLONG, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromTimestampDSValue(src_dsval, dest_data);
  ASSERT_EQ(status.sql_state, odbc_internal::SQLStates::k_HY000());
  ASSERT_FALSE(status.ok());
}
TEST(ConvertFromIntervalDSValue, ToSqlCChar) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_YEAR;
  interval.intval.year_month.year = 5;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);

  char dest_buf[80];
  DataBuffer dest_data{SQL_C_CHAR, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto* returned_val = reinterpret_cast<char*>(dest_data.buf);
  EXPECT_EQ(interval_str, returned_val);
}
TEST(ConvertFromIntervalDSValue, ToSqlCWchar) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_HOUR;
  interval.intval.day_second.hour = 7;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);

  SQLWCHAR dest_buf[80] = {0};
  DataBuffer dest_data{SQL_C_WCHAR, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  auto returned_val =
      BqConvertSQLWCHARToString(reinterpret_cast<SQLWCHAR*>(dest_data.buf),
                                static_cast<SQLINTEGER>(interval_str.length()));
  EXPECT_STREQ(returned_val.GetValue().c_str(), interval_str.data());
}

TEST(ConvertFromIntervalDSValue, ToSqlCStinyint) {
  FromIntervalToExpectedTest<SQLCHAR, SQLCHAR>(SQL_IS_DAY, 5, SQL_C_STINYINT);
}

TEST(ConvertFromIntervalDSValue, ToSqlCUtinyint) {
  FromIntervalToExpectedTest<SQLCHAR, SQLCHAR>(SQL_IS_MINUTE, 25,
                                               SQL_C_UTINYINT);
}

TEST(ConvertFromIntervalDSValue, ToSqlCSshort) {
  FromIntervalToExpectedTest<SQLSMALLINT, SQLSMALLINT>(SQL_IS_MONTH, 10,
                                                       SQL_C_SSHORT);
}

TEST(ConvertFromIntervalDSValue, ToSqlCUshort) {
  FromIntervalToExpectedTest<SQLUSMALLINT, SQLSMALLINT>(SQL_IS_MONTH, 7,
                                                        SQL_C_USHORT);
}

TEST(ConvertFromIntervalDSValue, ToSqlCUlong) {
  FromIntervalToExpectedTest<SQLUINTEGER, SQLUINTEGER>(SQL_IS_YEAR, 9,
                                                       SQL_C_ULONG);
}

TEST(ConvertFromIntervalDSValue, ToSqlCSbigint) {
  FromIntervalToExpectedTest<SQLBIGINT, SQLUINTEGER>(SQL_IS_HOUR, 20,
                                                     SQL_C_SBIGINT);
}

TEST(ConvertFromIntervalDSValue, ToSqlCNumeric) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_YEAR;
  interval.intval.day_second.hour = 20;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[80];

  DataBuffer dest_data{SQL_C_NUMERIC, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto* returned_val = reinterpret_cast<SQL_NUMERIC_STRUCT*>(dest_data.buf);

  EXPECT_EQ(returned_val->sign, 1);
  EXPECT_EQ(returned_val->precision, 10);
  EXPECT_EQ(returned_val->scale, 0);
}

TEST(ConvertFromIntervalDSValue, ToSqlCInterval) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_DAY_TO_SECOND;
  interval.intval.day_second.day = 20;
  interval.intval.day_second.hour = 10;
  interval.intval.day_second.minute = 5;
  interval.intval.day_second.second = 16;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[80];

  DataBuffer dest_data{SQL_C_INTERVAL_DAY_TO_SECOND, dest_buf,
                       sizeof(dest_buf)};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto* data = reinterpret_cast<SQL_INTERVAL_STRUCT*>(dest_buf);
  EXPECT_EQ(data->interval_type, interval.interval_type);
  EXPECT_EQ(data->intval.day_second.day, interval.intval.day_second.day);
  EXPECT_EQ(data->intval.day_second.hour, interval.intval.day_second.hour);
  EXPECT_EQ(data->intval.day_second.minute, interval.intval.day_second.minute);
  EXPECT_EQ(data->intval.day_second.second, interval.intval.day_second.second);
}

TEST(ConvertFromIntervalDSValue, ToSqlCNegInterval) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_FALSE;
  interval.interval_type = SQL_IS_YEAR_TO_MONTH;
  interval.intval.year_month.year = 20;
  interval.intval.year_month.month = 10;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[80];

  DataBuffer dest_data{SQL_C_INTERVAL_YEAR_TO_MONTH, dest_buf,
                       sizeof(dest_buf)};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto* data = reinterpret_cast<SQL_INTERVAL_STRUCT*>(dest_buf);
  EXPECT_EQ(data->interval_type, interval.interval_type);
  EXPECT_EQ(data->intval.year_month.year, interval.intval.year_month.year);
  EXPECT_EQ(data->intval.year_month.month, interval.intval.year_month.month);
}

TEST(ConvertFromIntervalDSValue, UnsupportedDatatype) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_YEAR;
  interval.intval.day_second.hour = 20;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[50];

  DataBuffer dest_data{SQL_C_FLOAT, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY000(),
                                  StrEq("Conversion is unsupported")));
}

TEST(ConvertFromIntervalDSValue, NegativeBufferLength) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_YEAR;
  interval.intval.year_month.year = 1;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[50];

  DataBuffer dest_data{SQL_C_INTERVAL_YEAR, dest_buf,
                       -1};  // Negative buffer length
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  auto* data = reinterpret_cast<SQL_INTERVAL_STRUCT*>(dest_buf);
  EXPECT_EQ(data->interval_type, interval.interval_type);
  EXPECT_EQ(data->intval.year_month.year, interval.intval.year_month.year);
}

TEST(ConvertFromIntervalDSValue, InsufficientBufferLength) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_MONTH;
  interval.intval.year_month.year = 1;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[5];

  DataBuffer dest_data{SQL_C_CHAR, dest_buf,
                       sizeof(dest_buf)};  // Negative buffer length
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_22003(),
                                  StrEq("Buffer length is insufficient")));
}

TEST(ConvertFromIntervalDSValue, DataTruncatedChar) {
  SQL_INTERVAL_STRUCT interval = {};
  interval.interval_sign = SQL_TRUE;
  interval.interval_type = SQL_IS_YEAR_TO_MONTH;
  interval.intval.year_month.year = 4;
  interval.intval.year_month.month = 2;

  DSValue src_dsval;
  std::string interval_str = FormatIntervalToString(interval);
  StringToDSValue(interval_str, src_dsval);
  char dest_buf[8];  // Smaller buffer than required for the 11-char string
  SQLLEN res_len = 0;

  DataBuffer dest_data{SQL_C_CHAR, dest_buf, sizeof(dest_buf), &res_len};
  auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);
  EXPECT_THAT(status,
              StatusRecIs(SQLStates::k_01004(), StrEq("Data truncated")));
  EXPECT_STREQ(dest_buf, "4-2 0 0");
  EXPECT_EQ(res_len, 11);
}

TEST(ConvertFromIntervalDSValue, CharBoundaryAndGuardBytes11Char) {
  DSValue src_dsval;
  std::string const interval_str = "4-2 0 0:0:0";  // 11 chars, 6 digits
  ASSERT_EQ(interval_str.size(), 11U);
  StringToDSValue(interval_str, src_dsval);

  for (SQLLEN buflen : {1, 6, 11, 12}) {
    std::vector<char> buf(static_cast<size_t>(buflen) + 8, '\xAA');
    SQLLEN res_len = -1;
    DataBuffer dest_data{SQL_C_CHAR, buf.data(), buflen, &res_len};
    auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);

    if (buflen <= 6) {
      EXPECT_THAT(status, StatusRecIs(SQLStates::k_22003(),
                                      StrEq("Buffer length is insufficient")));
      EXPECT_EQ(buf[0], '\0');
    } else if (buflen <= 11) {
      EXPECT_THAT(status,
                  StatusRecIs(SQLStates::k_01004(), StrEq("Data truncated")));
      EXPECT_STREQ(buf.data(), interval_str.substr(0, buflen - 1).c_str());
      EXPECT_EQ(res_len, 11);
    } else {
      EXPECT_TRUE(status.ok());
      EXPECT_STREQ(buf.data(), interval_str.c_str());
      EXPECT_EQ(res_len, 11);
    }
    for (auto i = static_cast<size_t>(buflen); i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], '\xAA')
          << "Overrun at buflen=" << buflen << " idx=" << i;
    }
  }
}

TEST(ConvertFromIntervalDSValue, CharBoundaryAndGuardBytes35Char) {
  DSValue src_dsval;
  // 35 chars total, 27 digits
  std::string const interval_str = "0-0  -1234567890 12:34:56.123456789";
  ASSERT_EQ(interval_str.size(), 35U);
  StringToDSValue(interval_str, src_dsval);

  for (SQLLEN buflen : {1, 27, 28, 32, 35, 36}) {
    std::vector<char> buf(static_cast<size_t>(buflen) + 8, '\xBB');
    SQLLEN res_len = -1;
    DataBuffer dest_data{SQL_C_CHAR, buf.data(), buflen, &res_len};
    auto status = ConvertFromIntervalDSValue(src_dsval, dest_data);

    if (buflen <= 27) {
      EXPECT_THAT(status, StatusRecIs(SQLStates::k_22003(),
                                      StrEq("Buffer length is insufficient")));
      EXPECT_EQ(buf[0], '\0');
    } else if (buflen <= 35) {
      EXPECT_THAT(status,
                  StatusRecIs(SQLStates::k_01004(), StrEq("Data truncated")));
      EXPECT_STREQ(buf.data(), interval_str.substr(0, buflen - 1).c_str());
      EXPECT_EQ(res_len, 35);
    } else {
      EXPECT_TRUE(status.ok());
      EXPECT_STREQ(buf.data(), interval_str.c_str());
      EXPECT_EQ(res_len, 35);
    }
    for (auto i = static_cast<size_t>(buflen); i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], '\xBB')
          << "Overrun at buflen=" << buflen << " idx=" << i;
    }
  }
}

TEST(ConvertFromBooleanDSValue, UnsupportedConversion) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  char dest_buf[11];
  DataBuffer dest_data{SQL_C_TYPE_DATE, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY000(),
                                  StrEq("Conversion is unsupported")));
}

TEST(ConvertFromBooleanDSValue, convertToChar) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  char dest_buf[5];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_EQ(std::string(dest_buf), "true");
  ASSERT_TRUE(status.ok());
}

// On linux bool value only accepts true and false,else it throws out of scope
// error. But on windows it supports TRUE and FALSE as well.
#ifdef _WIN32
TEST(ConvertFromBooleanDSValue, caseSensitive) {
  DSValue src_dsval;
  BooleanToDSValue(TRUE, src_dsval);
  char dest_buf[5];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_EQ(std::string(dest_buf), "true");
  ASSERT_TRUE(status.ok());
}
#endif  //_WIN32

TEST(ConvertFromBooleanDSValue, convertToWChar) {
  DSValue src_dsval;
  BooleanToDSValue(false, src_dsval);
  SQLWCHAR dest_buf[10] = {0};
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  auto returned_val = BqConvertSQLWCHARToString(dest_buf, SQL_NTS);
  ASSERT_TRUE(returned_val.Ok());
  EXPECT_EQ(*returned_val, "false");
}

TEST(ConvertFromBooleanDSValue, convertToBinary) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  char dest_buf[sizeof(bool)];
  DataBuffer dest_data = {SQL_C_BINARY, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_TRUE(*reinterpret_cast<bool*>(dest_buf));
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromBooleanDSValue, convertToLong) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  SQLINTEGER dest_value = 0;
  DataBuffer dest_data = {SQL_C_LONG, &dest_value, sizeof(dest_value)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_EQ(dest_value, 1);
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromBooleanDSValue, convertToDouble) {
  DSValue src_dsval;
  BooleanToDSValue(false, src_dsval);
  SQLDOUBLE dest_value = 1.0;
  DataBuffer dest_data = {SQL_C_DOUBLE, &dest_value, sizeof(dest_value)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_EQ(dest_value, 0.0);
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromBooleanDSValue, convertToBit) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  SQLCHAR dest_value = 0;
  DataBuffer dest_data = {SQL_C_BIT, &dest_value, sizeof(dest_value)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_EQ(dest_value, 1);
  ASSERT_TRUE(status.ok());
}

TEST(ConvertFromBooleanDSValue, NullDestinationBuffer) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  DataBuffer dest_data = {SQL_C_CHAR, nullptr, 2};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                  StrEq("Destination buffer is null")));
}

TEST(ConvertFromBooleanDSValue, NegativeBufferLength) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  char dest_buf[2];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, -1};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                  StrEq("Buffer length is negative")));
}

TEST(ConvertFromBooleanDSValue, InsufficientBufferForChar) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);
  char dest_buf[1];
  DataBuffer dest_data = {SQL_C_CHAR, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                  StrEq("String data, right truncated")));
  EXPECT_EQ(dest_buf[0], '\0');
}

TEST(ConvertFromBooleanDSValue, CharZeroAndExactLength) {
  DSValue src_dsval;
  BooleanToDSValue(true, src_dsval);  // "true" (4 chars)

  // buflen == 0 -> 01004, sentinel untouched
  {
    std::vector<char> buf(4, '\xAA');
    SQLLEN res_len = -1;
    DataBuffer dest_data = {SQL_C_CHAR, buf.data(), 0, &res_len};
    auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_EQ(res_len, 4);
    for (char c : buf) {
      EXPECT_EQ(c, '\xAA');
    }
  }

  // buflen == 4 (exact src length, no room for NUL) -> truncates to "tru"
  {
    std::vector<char> buf(4 + 4, '\xAA');
    SQLLEN res_len = -1;
    DataBuffer dest_data = {SQL_C_CHAR, buf.data(), 4, &res_len};
    auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_STREQ(buf.data(), "tru");
    EXPECT_EQ(res_len, 4);
    for (size_t i = 4; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], '\xAA');
    }
  }

  // buflen == 5 (exact fit including NUL) -> succeeds with "true"
  {
    std::vector<char> buf(5 + 4, '\xAA');
    SQLLEN res_len = -1;
    DataBuffer dest_data = {SQL_C_CHAR, buf.data(), 5, &res_len};
    auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
    EXPECT_TRUE(status.ok());
    EXPECT_STREQ(buf.data(), "true");
    EXPECT_EQ(res_len, 4);
    for (size_t i = 5; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], '\xAA');
    }
  }
}

TEST(ConvertFromBooleanDSValue, WCharZeroSubWcharAndTruncation) {
  DSValue src_dsval;
  BooleanToDSValue(false, src_dsval);  // "false" (5 chars)
  size_t const wire_sz = WireWcharSize();

  // buflen == 0 -> 01004, sentinel untouched
  {
    std::vector<uint8_t> buf(8, 0xCC);
    SQLLEN res_len = -1;
    DataBuffer dest_data = {SQL_C_WCHAR, buf.data(), 0, &res_len};
    auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    for (uint8_t b : buf) {
      EXPECT_EQ(b, 0xCC);
    }
  }

  // Sub-wchar buflen -> 01004, sentinel untouched
  if (wire_sz > 1) {
    std::vector<uint8_t> buf(8, 0xCC);
    SQLLEN res_len = -1;
    DataBuffer dest_data = {SQL_C_WCHAR, buf.data(),
                            static_cast<SQLLEN>(wire_sz - 1), &res_len};
    auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    for (uint8_t b : buf) {
      EXPECT_EQ(b, 0xCC);
    }
  }

  // Truncation: 3 code units -> "fa" + NUL, guard bytes untouched
  {
    auto const buflen = static_cast<SQLLEN>(3 * wire_sz);
    std::vector<uint8_t> buf(static_cast<size_t>(buflen) + 8, 0xCC);
    SQLLEN res_len = -1;
    DataBuffer dest_data = {SQL_C_WCHAR, buf.data(), buflen, &res_len};
    auto status = ConvertFromBooleanDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_EQ(res_len, static_cast<SQLLEN>(5 * wire_sz));
    auto converted = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(buf.data()), SQL_NTS);
    ASSERT_TRUE(converted.Ok());
    EXPECT_EQ(*converted, "fa");
    for (auto i = static_cast<size_t>(buflen); i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], 0xCC);
    }
  }
}

TEST(ConvertFromGeographyDSValue, InsufficientBufferForWChar) {
  DSValue src_dsval;
  std::string geo_str = "POINT(120.987 14.599)";

  StringToDSValue(geo_str, src_dsval);

  SQLWCHAR dest_buf[2];
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf,
                          sizeof(dest_buf) / sizeof(SQLWCHAR)};

  auto status = ConvertFromGeographyDSValue(src_dsval, dest_data);

  EXPECT_THAT(status, StatusRecIs(SQLStates::k_22003(),
                                  StrEq("Buffer length is insufficient")));
}

TEST(ConvertFromGeographyDSValue, InvalidConversion) {
  DSValue src_dsval;
  std::string geo_str = "POINT(120.987 14.599)";
  StringToDSValue(geo_str, src_dsval);

  char dest_buf[50];
  DataBuffer dest_data{SQL_C_SSHORT, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromGeographyDSValue(src_dsval, dest_data);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY000(),
                                  StrEq("Conversion is unsupported")));
}

TEST(ConvertFromGeographyDSValue, ToSqlCChar) {
  DSValue src_dsval;
  std::string geo_str = "LINESTRING(121.1 14.5, 122.1 15.5)";
  StringToDSValue(geo_str, src_dsval);

  char dest_buf[100];
  DataBuffer dest_data{SQL_C_CHAR, dest_buf, sizeof(dest_buf)};
  auto status = ConvertFromGeographyDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());

  auto* returned_val = reinterpret_cast<char*>(dest_data.buf);
  EXPECT_EQ(geo_str, returned_val);
}

TEST(ConvertFromGeographyDSValue, TOSqlCWchar) {
  DSValue src_dsval;
  std::string geo_str = "POLYGON((120 14, 121 14, 121 15, 120 15, 120 14))";
  StringToDSValue(geo_str, src_dsval);

  SQLWCHAR dest_buf[100];
  SQLLEN result_len;
  DataBuffer dest_data{SQL_C_WCHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromGeographyDSValue(src_dsval, dest_data);

  ASSERT_TRUE(status.ok());

  auto returned_val = BqConvertSQLWCHARToString(
      reinterpret_cast<SQLWCHAR*>(dest_data.buf),
      static_cast<SQLINTEGER>(result_len / sizeof(SQLWCHAR)));
  EXPECT_EQ(returned_val.GetValue().c_str(), geo_str);
}

TEST(ConvertFromGeographyDSValue, TOSqlCBinary) {
  DSValue src_dsval;
  std::string geo_str = "POINT(7.67999999999928 12.4)";
  StringToDSValue(geo_str, src_dsval);

  char dest_buf[100];
  SQLLEN res_len;

  DataBuffer dest_data{SQL_C_BINARY, dest_buf, sizeof(dest_buf), &res_len};
  auto status = ConvertFromGeographyDSValue(src_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  EXPECT_EQ(res_len, (SQLLEN)geo_str.size());

  std::string returned_val = reinterpret_cast<char*>(dest_data.buf);
  EXPECT_EQ(returned_val, geo_str);
}

TEST(ConvertFromBytesDSValueTest, HandlesBinaryConversion) {
  std::string input = "SGk=";  // "Hi" in Base64
  DSValue src_dsval;
  StringToDSValue(input, src_dsval);
  DataBuffer dest_data;
  DSValue buffer(2);
  dest_data.buf = buffer.data();
  dest_data.buflen = buffer.size();
  dest_data.type = SQL_C_BINARY;
  dest_data.result_len = nullptr;

  StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);

  EXPECT_TRUE(status.ok());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(dest_data.buf), 2), "Hi");
}

TEST(ConvertFromBytesDSValueTest, HandlesCharConversion) {
  std::string input = "VGVzdA==";  // "Test" in Base64
  DSValue src_dsval;
  StringToDSValue(input, src_dsval);
  DataBuffer dest_data;
  std::vector<char> buffer(22);
  dest_data.buf = buffer.data();
  dest_data.buflen = buffer.size();
  dest_data.type = SQL_C_CHAR;
  dest_data.result_len = nullptr;

  StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);

  EXPECT_TRUE(status.ok());
  EXPECT_STREQ(buffer.data(),
               input.c_str());  // SQL_C_CHAR returns data is base64
}

TEST(ConvertFromBytesDSValueTest, HandlesNullBuffer) {
  std::string input = "SEVMTE9XT1JMRA==";  // "Hello world" in Base64
  DSValue src_dsval;
  StringToDSValue(input, src_dsval);
  DataBuffer dest_data;
  dest_data.buf = nullptr;
  dest_data.buflen = 20;
  dest_data.type = SQL_C_BINARY;
  dest_data.result_len = nullptr;

  StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);

  EXPECT_EQ(status.sql_state, SQLStates::k_HY090());
}

TEST(ConvertFromBytesDSValueTest, HandlesNegativeBufferLength) {
  std::string input = "SEVMTE9XT1JMRA==";  // "Hello world" in Base64
  DSValue src_dsval;
  StringToDSValue(input, src_dsval);
  DataBuffer dest_data;
  DSValue buffer(20);
  dest_data.buf = buffer.data();
  dest_data.buflen = -1;  // Invalid length
  dest_data.type = SQL_C_BINARY;
  dest_data.result_len = nullptr;

  StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);

  EXPECT_EQ(status.sql_state, SQLStates::k_HY090());
}

TEST(ConvertFromBytesDSValueTest, HandlesCharZeroAndOneByteBufferTruncation) {
  std::string input = "SEVMTE9XT1JMRA==";  // "Hello world" in Base64
  DSValue src_dsval;
  StringToDSValue(input, src_dsval);

  constexpr size_t kGuard = 8;
  constexpr char kSentinel = '\x5A';

  // buflen == 0 must not compute buflen - 1 as SIZE_MAX or write dest[-1].
  {
    std::vector<char> storage(kGuard * 2, kSentinel);
    SQLLEN res_len = -1;
    DataBuffer dest_data{SQL_C_CHAR, storage.data() + kGuard, 0, &res_len};
    StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_EQ(res_len, 0);
    EXPECT_EQ(storage, std::vector<char>(kGuard * 2, kSentinel));
  }

  // buflen == 1 writes only the NUL terminator at index 0.
  {
    std::vector<char> storage(kGuard + 1 + kGuard, kSentinel);
    std::vector<char> expected(kGuard + 1 + kGuard, kSentinel);
    expected[kGuard] = '\0';
    SQLLEN res_len = -1;
    DataBuffer dest_data{SQL_C_CHAR, storage.data() + kGuard, 1, &res_len};
    StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_EQ(res_len, 1);
    EXPECT_EQ(storage, expected);
  }

  // buflen > 1 copies buflen - 1 bytes and NUL-terminates without overrun.
  {
    constexpr SQLLEN kBufLen = 5;
    std::vector<char> storage(kGuard + kBufLen + kGuard, kSentinel);
    std::vector<char> expected(kGuard + kBufLen + kGuard, kSentinel);
    expected[kGuard + 0] = 'S';
    expected[kGuard + 1] = 'E';
    expected[kGuard + 2] = 'V';
    expected[kGuard + 3] = 'M';
    expected[kGuard + 4] = '\0';
    SQLLEN res_len = -1;
    DataBuffer dest_data{SQL_C_CHAR, storage.data() + kGuard, kBufLen,
                         &res_len};
    StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("String data, right truncated")));
    EXPECT_EQ(res_len, kBufLen);
    EXPECT_EQ(storage, expected);
  }
}

TEST(ConvertFromBytesDSValueTest, HandlesUnsupportedType) {
  std::string input = "SEVMTE9XT1JMRA==";  // "Hello world" in Base64
  DSValue src_dsval;
  StringToDSValue(input, src_dsval);
  DataBuffer dest_data;
  DSValue buffer(20);
  dest_data.buf = buffer.data();
  dest_data.buflen = buffer.size();
  dest_data.type = SQL_C_DOUBLE;  // Unsupported type
  dest_data.result_len = nullptr;

  StatusRecord status = ConvertFromBytesDSValue(src_dsval, dest_data);

  EXPECT_EQ(status.sql_state, SQLStates::k_HY000());
}

TEST(ConvertFromArrayDSValue, ToSqlCCharSuccess) {
  char buf[100];
  SQLLEN data_len;
  DataBuffer data = {SQL_C_CHAR, buf, 100, &data_len};
  DSValue ds_value;
  std::string src_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  std::string expected_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromArrayDSValue(ds_value, data);
  std::string returned_val = static_cast<char*>(data.buf);
  EXPECT_EQ(returned_val, expected_val);
  EXPECT_EQ(data_len, expected_val.length());
}

TEST(ConvertFromArrayDSValue, ToSqlCCharInsufficientbuffer) {
  char buf[10];
  SQLLEN data_len;
  SQLLEN buf_len = 10;
  DataBuffer data = {SQL_C_CHAR, buf, buf_len, &data_len};
  DSValue ds_value;
  std::string src_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromArrayDSValue(ds_value, data);
  EXPECT_EQ(data_len, static_cast<SQLLEN>(src_val.size()));
  EXPECT_THAT(
      status_record,
      StatusRecIs(SQLStates::k_01004(), StrEq("String data, right truncated")));
}

TEST(ConvertFromArrayDSValue, ToSqlCWcharSuccess) {
  SQLWCHAR dest_buf[100] = {0};
  SQLLEN data_len;
  DataBuffer data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf), &data_len};
  DSValue ds_value;
  std::string src_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  std::string expected_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromArrayDSValue(ds_value, data);
  SQLINTEGER length = data_len / sizeof(SQLWCHAR);
  StatusRecordOr<std::string> returned_val =
      BqConvertSQLWCHARToString(reinterpret_cast<SQLWCHAR*>(dest_buf), length);
  EXPECT_EQ(length, expected_val.length());
  EXPECT_STREQ(returned_val->c_str(), expected_val.c_str());
}

TEST(ConvertFromArrayDSValue, convertToWcharInsufficientbuffer) {
  DSValue ds_value;
  std::string src_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  StringToDSValue(src_val, ds_value);
  char dest_buf[10];
  DataBuffer dest_data = {SQL_C_WCHAR, dest_buf, sizeof(dest_buf), nullptr};
  auto status = ConvertFromArrayDSValue(ds_value, dest_data);
  EXPECT_EQ(status.sql_state, odbc_internal::SQLStates::k_22003());
  ASSERT_FALSE(status.ok());
}

TEST(ConvertFromArrayDSValue, ToSqlCBinarySuccess) {
  char buf[100] = {0};
  SQLLEN data_len;
  DataBuffer data = {SQL_C_BINARY, buf, 100, &data_len};
  DSValue ds_value;
  std::string src_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  std::string expected_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromArrayDSValue(ds_value, data);
  std::string returned_val = static_cast<char*>(data.buf);
  EXPECT_EQ(returned_val, expected_val);
  EXPECT_EQ(data_len, expected_val.length());
}

TEST(ConvertFromArrayDSValue, ToSqlCBinaryInsufficientbuffer) {
  SQLLEN buf_len = 10;
  std::vector<char> buf(buf_len + 4, '\xAB');
  SQLLEN data_len = 0;
  DataBuffer data = {SQL_C_BINARY, buf.data(), buf_len, &data_len};
  DSValue ds_value;
  std::string src_val = R"({"v":[{"v":"121"},{"v":"123"},{"v":"1212"}]})";
  StringToDSValue(src_val, ds_value);
  StatusRecord status_record = ConvertFromArrayDSValue(ds_value, data);
  EXPECT_EQ(data_len, static_cast<SQLLEN>(src_val.length()));
  EXPECT_THAT(
      status_record,
      StatusRecIs(SQLStates::k_01004(), StrEq("Binary data, right truncated")));
  EXPECT_EQ(std::string(buf.data(), buf_len), src_val.substr(0, buf_len));
  for (SQLLEN i = buf_len; i < static_cast<SQLLEN>(buf.size()); ++i) {
    EXPECT_EQ(buf[i], '\xAB');
  }
}

TEST(ConvertFromArrayDSValue, ToSqlCBinaryExactFitZeroNegativeAndNull) {
  DSValue ds_value;
  std::string const src_val = R"({"v":[{"v":"121"}]})";
  StringToDSValue(src_val, ds_value);

  // Exact fit: no NUL written, guard bytes untouched
  {
    auto const buflen = static_cast<SQLLEN>(src_val.size());
    std::vector<char> buf(buflen + 4, '\xDE');
    SQLLEN data_len = -1;
    DataBuffer data = {SQL_C_BINARY, buf.data(), buflen, &data_len};
    StatusRecord status = ConvertFromArrayDSValue(ds_value, data);
    ASSERT_TRUE(status.ok());
    EXPECT_EQ(data_len, buflen);
    EXPECT_EQ(std::string(buf.data(), buflen), src_val);
    for (SQLLEN i = buflen; i < static_cast<SQLLEN>(buf.size()); ++i) {
      EXPECT_EQ(buf[i], '\xDE');
    }
  }

  // Zero buflen: returns 01004, sentinel untouched
  {
    std::vector<char> buf(4, '\xDE');
    SQLLEN data_len = -1;
    DataBuffer data = {SQL_C_BINARY, buf.data(), 0, &data_len};
    StatusRecord status = ConvertFromArrayDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_01004(),
                                    StrEq("Binary data, right truncated")));
    EXPECT_EQ(data_len, static_cast<SQLLEN>(src_val.size()));
    for (char c : buf) {
      EXPECT_EQ(c, '\xDE');
    }
  }

  // Negative buflen: returns HY090
  {
    char buf[8] = {'\xDE'};
    SQLLEN data_len = 99;
    DataBuffer data = {SQL_C_BINARY, buf, -1, &data_len};
    StatusRecord status = ConvertFromArrayDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Buffer length is negative")));
    EXPECT_EQ(data_len, 99);
  }

  // Null buffer: returns HY090
  {
    SQLLEN data_len = 99;
    DataBuffer data = {SQL_C_BINARY, nullptr, 8, &data_len};
    StatusRecord status = ConvertFromArrayDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Destination buffer is null")));
    EXPECT_EQ(data_len, 99);
  }
}

TEST(ConvertFromArrayDSValue, ToSqlCWcharNegativeZeroAndNullBuffer) {
  DSValue ds_value;
  std::string const src_val = R"({"v":[{"v":"121"},{"v":"123"}]})";
  StringToDSValue(src_val, ds_value);

  constexpr size_t kGuard = 8;
  constexpr char kSentinel = '\xDF';

  for (SQLLEN bad_len : {SQLLEN{-1}, SQLLEN{-4}}) {
    SCOPED_TRACE(bad_len);
    std::vector<char> storage(kGuard * 2, kSentinel);
    SQLLEN data_len = 99;
    DataBuffer data = {SQL_C_WCHAR, storage.data() + kGuard, bad_len,
                       &data_len};
    StatusRecord status = ConvertFromArrayDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Buffer length is negative")));
    EXPECT_EQ(data_len, 99);
    EXPECT_EQ(storage, std::vector<char>(kGuard * 2, kSentinel));
  }

  {
    SQLLEN data_len = 99;
    DataBuffer data = {SQL_C_WCHAR, nullptr, 64, &data_len};
    StatusRecord status = ConvertFromArrayDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY090(),
                                    StrEq("Destination buffer is null")));
    EXPECT_EQ(data_len, 99);
  }

  for (SQLLEN small_len :
       {SQLLEN{0}, static_cast<SQLLEN>(WireWcharSize() - 1)}) {
    SCOPED_TRACE(small_len);
    std::vector<char> storage(kGuard * 2, kSentinel);
    SQLLEN data_len = 99;
    DataBuffer data = {SQL_C_WCHAR, storage.data() + kGuard, small_len,
                       &data_len};
    StatusRecord status = ConvertFromArrayDSValue(ds_value, data);
    EXPECT_THAT(status, StatusRecIs(SQLStates::k_22003(),
                                    StrEq("Buffer length is insufficient")));
    EXPECT_EQ(data_len, 99);
    EXPECT_EQ(storage, std::vector<char>(kGuard * 2, kSentinel));
  }
}

TEST(ConvertFromRangeDSValueTest, ValidDateRangeConversionToSQLCChar) {
  DSValue src_dsval;
  StringToDSValue("[2024-01-01, 2024-12-31)", src_dsval);
  char buffer[50];
  DataBuffer dest_data{SQL_C_CHAR, buffer, sizeof(buffer), nullptr};

  StatusRecord status = ConvertFromRangeDSValue(src_dsval, dest_data);

  EXPECT_TRUE(status.ok());
  EXPECT_STREQ(buffer, "[2024-01-01, 2024-12-31)");
}

TEST(ConvertFromRangeDSValueTest, ValidTimeStampRangeConversionToSQLCChar) {
  DSValue src_dsval;
  StringToDSValue("[1708432245.000000, 1710944130.000425)", src_dsval);
  char buffer[100];
  DataBuffer dest_data{SQL_C_CHAR, buffer, sizeof(buffer), nullptr};

  StatusRecord status = ConvertFromRangeDSValue(src_dsval, dest_data);

  EXPECT_TRUE(status.ok());
  EXPECT_STREQ(buffer, "[2024-02-20 12:30:45, 2024-03-20 14:15:30.000425)");
}

TEST(ConvertFromRangeDSValueTest, ValidDateRangeConversionToSQLCBinary) {
  DSValue src_dsval;
  StringToDSValue("[2024-01-01, 2024-12-31)", src_dsval);

  char buffer[50];
  DataBuffer dest_data{SQL_C_BINARY, buffer, sizeof(buffer), nullptr};

  StatusRecord status = ConvertFromRangeDSValue(src_dsval, dest_data);

  EXPECT_TRUE(status.ok());
  EXPECT_STREQ(buffer, "[2024-01-01, 2024-12-31)");
}

TEST(ConvertFromRangeDSValueTest, ValidTimeStampRangeConversionToSQLCBinary) {
  DSValue src_dsval;
  StringToDSValue("[1708432245.000000, 1710944130.000425)", src_dsval);
  char buffer[100];
  DataBuffer dest_data{SQL_C_BINARY, buffer, sizeof(buffer), nullptr};

  StatusRecord status = ConvertFromRangeDSValue(src_dsval, dest_data);

  EXPECT_TRUE(status.ok());
  std::string expected = "[2024-02-20 12:30:45, 2024-03-20 14:15:30.000425)";
#ifdef _WIN32
  expected.append(" ");
#else
  expected.append(":");
#endif  //_WIN32
  EXPECT_EQ(buffer, expected);
}

TEST(ConvertFromRangeDSValueTest, ValidDateRangeConversionToSQLCWchar) {
  DSValue src_dsval;
  StringToDSValue("[2024-01-01, 2024-12-31)", src_dsval);

  SQLWCHAR dest_buf[100];
  SQLLEN result_len;
  DataBuffer dest_data{SQL_C_WCHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromRangeDSValue(src_dsval, dest_data);

  ASSERT_TRUE(status.ok());

  auto returned = BqConvertSQLWCHARToString(
      reinterpret_cast<SQLWCHAR*>(dest_data.buf),
      static_cast<SQLINTEGER>(result_len / sizeof(SQLWCHAR)));
  std::string expected = "[2024-01-01, 2024-12-31)";
  EXPECT_EQ(returned.GetValue().c_str(), expected);
}

TEST(ConvertFromRangeDSValueTest, ValidTimeStampRangeConversionToSQLCWchar) {
  DSValue src_dsval;
  StringToDSValue("[1708432245.000000, 1710944130.000425)", src_dsval);

  SQLWCHAR dest_buf[100];
  SQLLEN result_len;
  DataBuffer dest_data{SQL_C_WCHAR, dest_buf, sizeof(dest_buf), &result_len};
  auto status = ConvertFromRangeDSValue(src_dsval, dest_data);

  ASSERT_TRUE(status.ok());

  auto returned = BqConvertSQLWCHARToString(
      reinterpret_cast<SQLWCHAR*>(dest_data.buf),
      static_cast<SQLINTEGER>(result_len / sizeof(SQLWCHAR)));
  std::string expected = "[2024-02-20 12:30:45, 2024-03-20 14:15:30.000425)";
  EXPECT_EQ(returned.GetValue().c_str(), expected);
}

TEST(ConvertFromRangeDSValueTest, BufferTooSmall) {
  DSValue src_dsval;
  StringToDSValue("2024/01/01 - 2024/12/31", src_dsval);
  char buffer[5];  // Too small buffer
  DataBuffer dest_data{SQL_C_CHAR, buffer, sizeof(buffer), nullptr};

  StatusRecord status = ConvertFromRangeDSValue(src_dsval, dest_data);

  EXPECT_FALSE(status.ok());
}

TEST(ConvertFromBytesDSValue, WCharDataExactFit) {
  std::string input = "YWIA";  // Base64 string
  DSValue source_dsval;

  StringToDSValue(input, source_dsval);
  DataBuffer dest_data;
  std::vector<SQLWCHAR> dest_buf(4, 0);
  dest_data.buf = dest_buf.data();
  dest_data.buflen = dest_buf.size() * sizeof(SQLWCHAR);
  SQLLEN result_len = 0;
  dest_data.result_len = &result_len;
  dest_data.type = SQL_C_WCHAR;

  auto status = ConvertFromBytesDSValue(source_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  std::wstring return_val(dest_buf.begin(), dest_buf.end());
  ASSERT_EQ(return_val,
            L"YWIA");  // SQL_C_WCHAR returns data is base64
}

TEST(ConvertFromBytesDSValue, WCharDataWithTruncation) {
  std::string input = "SEVMTE9XT1JMRA==";  // "Hello world" in Base64
  DSValue source_dsval;
  StringToDSValue(input, source_dsval);

  DataBuffer dest_data;
  std::vector<SQLWCHAR> dest_buf(4);
  dest_data.buf = dest_buf.data();
  dest_data.buflen = 4 * sizeof(SQLWCHAR);
  SQLLEN result_len = 0;
  dest_data.result_len = &result_len;
  dest_data.type = SQL_C_WCHAR;

  auto status = ConvertFromBytesDSValue(source_dsval, dest_data);

  ASSERT_FALSE(status.ok());
  EXPECT_EQ(status.sql_state, SQLStates::k_01004());
}

TEST(ConvertFromBytesDSValue, WCharDataEmptyInput) {
  std::string input;  // Empty Base64 string
  DSValue source_dsval;
  StringToDSValue(input, source_dsval);

  DataBuffer dest_data;
  std::vector<SQLWCHAR> dest_buf(8, 0);
  dest_data.buf = dest_buf.data();
  dest_data.buflen = dest_buf.size() * sizeof(SQLWCHAR);
  SQLLEN result_len = 0;
  dest_data.result_len = &result_len;
  dest_data.type = SQL_C_WCHAR;

  auto status = ConvertFromBytesDSValue(source_dsval, dest_data);
  ASSERT_TRUE(status.ok());
  ASSERT_EQ(std::wstring(reinterpret_cast<wchar_t*>(dest_buf.data())), L"");
}

TEST(ConvertFromBytesDSValue, WCharDataNullBuffer) {
  std::string input = "YWIA";  // Base64 string
  DSValue source_dsval;
  StringToDSValue(input, source_dsval);

  DataBuffer dest_data;
  dest_data.buf = nullptr;
  dest_data.buflen = 8 * sizeof(SQLWCHAR);
  SQLLEN result_len = 0;
  dest_data.result_len = &result_len;
  dest_data.type = SQL_C_WCHAR;

  auto status = ConvertFromBytesDSValue(source_dsval, dest_data);
  ASSERT_FALSE(status.ok());
  EXPECT_EQ(status.sql_state, SQLStates::k_HY090());  // Null buffer error
}

TEST(ConvertFromBytesDSValue, WCharDataNegativeBufferLength) {
  std::string input = "YWIA";  // Base64 string
  DSValue source_dsval;
  StringToDSValue(input, source_dsval);

  DataBuffer dest_data;
  std::vector<SQLWCHAR> dest_buf(8, 0);
  dest_data.buf = dest_buf.data();
  dest_data.buflen = -1;  // Invalid buffer length
  SQLLEN result_len = 0;
  dest_data.result_len = &result_len;
  dest_data.type = SQL_C_WCHAR;

  auto status = ConvertFromBytesDSValue(source_dsval, dest_data);
  ASSERT_FALSE(status.ok());
  EXPECT_EQ(status.sql_state,
            SQLStates::k_HY090());  // Negative buffer length error
}

// Helper to manage buffers in fuzz tests so we don't manually malloc/free.
struct ScopedDataBuffer {
  std::vector<uint64_t> aligned_buffer;
  DataBuffer data_buffer;

  ScopedDataBuffer(SQLSMALLINT type, size_t size_in_bytes) {
    size_t vec_size = (size_in_bytes + sizeof(uint64_t) - 1) / sizeof(uint64_t);
    if (vec_size == 0) vec_size = 1;

    aligned_buffer.resize(vec_size, 0);

    data_buffer.type = type;
    data_buffer.buf = reinterpret_cast<void*>(aligned_buffer.data());
    data_buffer.buflen = static_cast<SQLLEN>(size_in_bytes);
    data_buffer.result_len = nullptr;
  }
};

// 1. Arithmetic Fuzzer
void FuzzCheckLimitsArithmetic(int int_val, double double_val) {
  CheckLimitsArithmetic<int, double>(int_val);
  CheckLimitsArithmetic<double, int>(double_val);
}
FUZZ_TEST(DataTranslationFuzz, FuzzCheckLimitsArithmetic);

// 2. Date Conversion Fuzzer
void FuzzConvertFromDate(int16_t year, uint16_t month, uint16_t day,
                         SQLSMALLINT dest_type, int buffer_size) {
  SQL_DATE_STRUCT date;
  date.year = year;
  date.month = month;
  date.day = day;

  DSValue src_dsval;
  DateToDSValue(date, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);

  ConvertFromDateDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromDate)
    .WithDomains(Arbitrary<int16_t>(), InRange<uint16_t>(0, 100),
                 InRange<uint16_t>(0, 100),
                 fuzztest::ElementOf({SQL_C_TYPE_DATE, SQL_C_CHAR, SQL_C_WCHAR,
                                      SQL_C_BINARY, SQL_C_TYPE_TIMESTAMP}),
                 Arbitrary<int>());

// 3. Time Conversion Fuzzer
void FuzzConvertFromTime(uint16_t hour, uint16_t minute, uint16_t second,
                         SQLSMALLINT dest_type, int buffer_size) {
  SQL_TIME_STRUCT time;
  time.hour = hour;
  time.minute = minute;
  time.second = second;

  DSValue src_dsval;
  TimeToDSValue(time, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);

  ConvertFromTimeDSValue(src_dsval, dest.data_buffer);
}

FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromTime)
    .WithDomains(/*hour:*/ fuzztest::InRange<uint16_t>(0, 23),
                 /*minute:*/ fuzztest::InRange<uint16_t>(0, 59),
                 /*second:*/ fuzztest::InRange<uint16_t>(0, 59),
                 /*dest_type:*/
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_TYPE_TIME,
                                                   SQL_C_TYPE_TIMESTAMP,
                                                   SQL_C_WCHAR, SQL_C_BINARY}),
                 Arbitrary<int>());

// 4. String Conversion Fuzzer
void FuzzConvertFromString(std::string const& input_str, SQLSMALLINT dest_type,
                           int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromStringDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromString)
    .WithDomains(Arbitrary<std::string>(),
                 fuzztest::ElementOf({SQL_C_CHAR, SQL_C_WCHAR, SQL_C_BINARY,
                                      SQL_C_DOUBLE, SQL_C_LONG, SQL_C_TYPE_DATE,
                                      SQL_C_TYPE_TIME, SQL_C_TYPE_TIMESTAMP,
                                      SQL_C_NUMERIC}),
                 Arbitrary<int>());

// 5. Bytes Conversion Fuzzer
void FuzzConvertFromBytes(std::string const& input_bytes, int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_bytes, src_dsval);

  size_t safe_size = NormalizeBufferSize(buffer_size, 1024);
  ScopedDataBuffer dest(SQL_C_BINARY, safe_size);

  ConvertFromBytesDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromBytes)
    .WithDomains(Arbitrary<std::string>(), Arbitrary<int>());

// 6. Timestamp Conversion Fuzzer
void FuzzConvertFromTimestamp(int16_t year, uint16_t month, uint16_t day,
                              uint16_t hour, uint16_t minute, uint16_t second,
                              uint32_t fraction, SQLSMALLINT dest_type,
                              int buffer_size) {
  SQL_TIMESTAMP_STRUCT timestamp;
  timestamp.year = year;
  timestamp.month = month;
  timestamp.day = day;
  timestamp.hour = hour;
  timestamp.minute = minute;
  timestamp.second = second;
  timestamp.fraction = fraction;

  DSValue src_dsval;
  TimestampToDSValue(timestamp, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromTimestampDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromTimestamp)
    .WithDomains(
        fuzztest::InRange<int16_t>(0, 9999), fuzztest::InRange<uint16_t>(0, 12),
        fuzztest::InRange<uint16_t>(0, 31), fuzztest::InRange<uint16_t>(0, 23),
        fuzztest::InRange<uint16_t>(0, 59), fuzztest::InRange<uint16_t>(0, 59),
        fuzztest::InRange<uint32_t>(0, 999999),
        fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR, SQL_C_BINARY,
                                          SQL_C_TYPE_DATE, SQL_C_TYPE_TIME,
                                          SQL_C_TYPE_TIMESTAMP}),
        Arbitrary<int>());

// 7. Numeric Conversion Fuzzer
void FuzzConvertFromNumeric(std::string const& input_str, SQLSMALLINT dest_type,
                            int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromNumericDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromNumeric)
    .WithDomains(Arbitrary<std::string>(),
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_NUMERIC, SQL_C_CHAR,
                                                   SQL_C_WCHAR, SQL_C_DOUBLE,
                                                   SQL_C_SBIGINT, SQL_C_UBIGINT,
                                                   SQL_C_BIT, SQL_C_BINARY}),
                 Arbitrary<int>());

// 8. Boolean Conversion Fuzzer
void FuzzConvertFromBoolean(bool input_value, SQLSMALLINT dest_type,
                            int buffer_size) {
  DSValue src_dsval;
  BooleanToDSValue(input_value, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromBooleanDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromBoolean)
    .WithDomains(Arbitrary<bool>(),
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR,
                                                   SQL_C_BINARY, SQL_C_LONG,
                                                   SQL_C_DOUBLE, SQL_C_BIT}),
                 Arbitrary<int>());

// 9. Geography Conversion Fuzzer
void FuzzConvertFromGeography(std::string const& input_str,
                              SQLSMALLINT dest_type, int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromGeographyDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromGeography)
    .WithDomains(Arbitrary<std::string>(),
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR,
                                                   SQL_C_BINARY, SQL_C_SSHORT}),
                 Arbitrary<int>());

// 10. Array Conversion Fuzzer
void FuzzConvertFromArray(std::string const& input_str, SQLSMALLINT dest_type,
                          int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromArrayDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromArray)
    .WithDomains(Arbitrary<std::string>(),
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR,
                                                   SQL_C_BINARY}),
                 Arbitrary<int>());

// 11. Json/Struct Conversion Fuzzer
void FuzzConvertFromJson(std::string const& input_str, SQLSMALLINT dest_type,
                         int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromJsonDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromJson)
    .WithDomains(Arbitrary<std::string>(),
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR,
                                                   SQL_C_BINARY}),
                 Arbitrary<int>());

void FuzzConvertFromStruct(std::string const& input_str, SQLSMALLINT dest_type,
                           int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromStructDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromStruct)
    .WithDomains(Arbitrary<std::string>(),
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR,
                                                   SQL_C_BINARY}),
                 Arbitrary<int>());

// 12. Range Conversion Fuzzer
void FuzzConvertFromRange(std::string const& input_str, SQLSMALLINT dest_type,
                          int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromRangeDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromRange)
    .WithDomains(Arbitrary<std::string>(),
                 fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR,
                                                   SQL_C_BINARY}),
                 Arbitrary<int>());

// 13. Interval Conversion Fuzzer
void FuzzConvertFromInterval(std::string const& input_str,
                             SQLSMALLINT dest_type, int buffer_size) {
  DSValue src_dsval;
  StringToDSValue(input_str, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromIntervalDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromInterval)
    .WithDomains(
        Arbitrary<std::string>(),
        fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR,
                                          SQL_C_WCHAR,
                                          SQL_C_STINYINT,
                                          SQL_C_UTINYINT,
                                          SQL_C_SSHORT,
                                          SQL_C_USHORT,
                                          SQL_C_ULONG,
                                          SQL_C_SBIGINT,
                                          SQL_C_NUMERIC,
                                          SQL_C_INTERVAL_YEAR,
                                          SQL_C_INTERVAL_MONTH,
                                          SQL_C_INTERVAL_DAY,
                                          SQL_C_INTERVAL_HOUR,
                                          SQL_C_INTERVAL_MINUTE,
                                          SQL_C_INTERVAL_SECOND,
                                          SQL_C_INTERVAL_YEAR_TO_MONTH,
                                          SQL_C_INTERVAL_DAY_TO_HOUR,
                                          SQL_C_INTERVAL_DAY_TO_MINUTE,
                                          SQL_C_INTERVAL_DAY_TO_SECOND,
                                          SQL_C_INTERVAL_HOUR_TO_MINUTE,
                                          SQL_C_INTERVAL_HOUR_TO_SECOND,
                                          SQL_C_INTERVAL_MINUTE_TO_SECOND}),
        Arbitrary<int>());

// 14. Datetime Conversion Fuzzer
void FuzzConvertFromDatetime(int16_t year, uint16_t month, uint16_t day,
                             uint16_t hour, uint16_t minute, uint16_t second,
                             uint32_t fraction, SQLSMALLINT dest_type,
                             int buffer_size) {
  SQL_TIMESTAMP_STRUCT datetime;
  datetime.year = year;
  datetime.month = month;
  datetime.day = day;
  datetime.hour = hour;
  datetime.minute = minute;
  datetime.second = second;
  datetime.fraction = fraction;

  DSValue src_dsval;
  TimestampToDSValue(datetime, src_dsval);

  size_t dest_size =
      BufferSizeForType(dest_type, NormalizeBufferSize(buffer_size));
  ScopedDataBuffer dest(dest_type, dest_size);
  ConvertFromDatetimeDSValue(src_dsval, dest.data_buffer);
}
FUZZ_TEST(DataTranslationFuzz, FuzzConvertFromDatetime)
    .WithDomains(
        fuzztest::InRange<int16_t>(0, 9999), fuzztest::InRange<uint16_t>(0, 12),
        fuzztest::InRange<uint16_t>(0, 31), fuzztest::InRange<uint16_t>(0, 23),
        fuzztest::InRange<uint16_t>(0, 59), fuzztest::InRange<uint16_t>(0, 59),
        fuzztest::InRange<uint32_t>(0, 999999),
        fuzztest::ElementOf<SQLSMALLINT>({SQL_C_CHAR, SQL_C_WCHAR, SQL_C_BINARY,
                                          SQL_C_TYPE_DATE, SQL_C_TYPE_TIME,
                                          SQL_C_TYPE_TIMESTAMP}),
        Arbitrary<int>());

}  // namespace google::cloud::odbc_bq_driver_internal
