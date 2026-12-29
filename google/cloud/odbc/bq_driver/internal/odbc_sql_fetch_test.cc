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

#include "google/cloud/odbc/bq_driver/internal/odbc_sql_fetch.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_driver/odbc_descriptor.h"
#include "google/cloud/odbc/bq_driver/odbc_sql_results.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include <gtest/gtest.h>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {

using google::cloud::odbc_bq_driver::SQLBindColInternal;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecord;
using google::cloud::odbc_testing_bq_driver_utils::CreateStatementHandle;

struct TestingResultSetRow {
  SQLBIGINT int_field;
  SQLDOUBLE double_field;
  std::string str_field;
};

// It is hard to define null values in these data types
// To keep the tests simple, we define these magic numbers to assume null values
const SQLBIGINT kNullInt = 31415926;
const SQLDOUBLE kNullDouble = 3141.5926;
std::string const kNullStr = "3.1415926";

std::vector<TestingResultSetRow> const kTestingResultSetValues = {
    {9223372036854775807, /* highest int64 */
     7.123, "12a"},
    {12, 1.2, "c12b"},
    {13, kNullDouble, "12c"},
    {14, 1.4, kNullStr},
    {15, 1.5, kNullStr},
    {kNullInt, kNullDouble, kNullStr}};

void CreateTestingResultSet(ResultSet& result_set) {
  result_set.row_schema = {{
                               0,
                               BQDataType::kInt64,
                           },
                           {
                               1,
                               BQDataType::kFloat64,
                           },
                           {
                               2,
                               BQDataType::kString,
                           }};
  for (TestingResultSetRow const& rs_row : kTestingResultSetValues) {
    DSValue int_val;
    DSValue double_val;
    DSValue str_val;
    if (rs_row.int_field == kNullInt) {
      int_val = kNullValue;
    } else {
      ArithmeticToDSValue<SQLBIGINT>(rs_row.int_field, int_val);
    }
    if (rs_row.double_field == kNullDouble) {
      double_val = kNullValue;
    } else {
      ArithmeticToDSValue<SQLDOUBLE>(rs_row.double_field, double_val);
    }
    if (rs_row.str_field == kNullStr) {
      str_val = kNullValue;
    } else {
      StringToDSValue(rs_row.str_field, str_val);
    }
    DSRow ds_row{int_val, double_val, str_val};
    result_set.rows.emplace_back(ds_row);
  }
}

TEST(WriteRowset, SuccessBasic) {
  SQLRETURN status;
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLCHAR int_buf[20];
  SQLCHAR double_buf[20];
  SQLCHAR str_buf[20];
  SQLLEN strlen_ind_int, strlen_ind_double, strlen_ind_str;
  status = SQLBindColInternal(&stmt_handle, 1, SQL_C_SBIGINT, int_buf, 20,
                              &strlen_ind_int);
  ASSERT_EQ(SQL_SUCCESS, status);

  status = SQLBindColInternal(&stmt_handle, 2, SQL_C_DOUBLE, double_buf, 20,
                              &strlen_ind_double);
  ASSERT_EQ(SQL_SUCCESS, status);

  status = SQLBindColInternal(&stmt_handle, 3, SQL_C_CHAR, str_buf, 20,
                              &strlen_ind_str);
  ASSERT_EQ(SQL_SUCCESS, status);

  CreateTestingResultSet(stmt_handle.GetResultSet());

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLULEN rows_processed;
  ird.GetHeaderRecord().rows_processed_ptr = &rows_processed;

  auto* int_populated = reinterpret_cast<SQLBIGINT*>(int_buf);
  auto* double_populated = reinterpret_cast<SQLDOUBLE*>(double_buf);
  for (auto const& k_testing_result_set_value : kTestingResultSetValues) {
    stmt_handle.GetResultSet().cursor++;
    StatusRecord status_record = WriteRowset(stmt_handle, 1, ard, ird);
    EXPECT_TRUE(status_record.ok());
    EXPECT_EQ(rows_processed, 1);
    SQLBIGINT int_expected = k_testing_result_set_value.int_field;
    if (int_expected == kNullInt) {
      EXPECT_EQ(strlen_ind_int, SQL_NULL_DATA);
    } else {
      EXPECT_EQ(*int_populated, int_expected);
    }
    SQLDOUBLE double_expected = k_testing_result_set_value.double_field;
    if (double_expected == kNullDouble) {
      EXPECT_EQ(strlen_ind_double, SQL_NULL_DATA);
    } else {
      EXPECT_EQ(*double_populated, double_expected);
    }
    std::string str_populated = reinterpret_cast<char*>(str_buf);
    std::string str_expected = k_testing_result_set_value.str_field;
    if (str_expected == kNullStr) {
      EXPECT_EQ(strlen_ind_str, SQL_NULL_DATA);
    } else {
      EXPECT_EQ(str_populated, str_expected);
    }
  }
}

TEST(WriteRowset, SuccessMultiplerows) {
  SQLRETURN status;
  StatementHandle stmt_handle = CreateStatementHandle();
  constexpr int kRsSize = 3;
  SQLCHAR int_buf[30];
  // SQLINTEGER* strlen_inds = new SQLINTEGER[kRsSize];
  SQLLEN* strlen_inds = new SQLLEN[kRsSize];
  status = SQLBindColInternal(&stmt_handle, 1, SQL_C_SBIGINT, int_buf, 30,
                              strlen_inds);
  ASSERT_EQ(SQL_SUCCESS, status);

  CreateTestingResultSet(stmt_handle.GetResultSet());

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  ard.GetHeaderRecord().array_size = kRsSize;
  ard.GetHeaderRecord().bind_type = 0;
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLULEN rows_processed;
  ird.GetHeaderRecord().rows_processed_ptr = &rows_processed;

  for (int i = 0; i < kTestingResultSetValues.size(); i += kRsSize) {
    int num_rows_to_write =
        std::min(static_cast<int>(kTestingResultSetValues.size() - i), kRsSize);
    stmt_handle.GetResultSet().cursor++;
    StatusRecord status_record = WriteRowset(stmt_handle, kRsSize, ard, ird);
    EXPECT_TRUE(status_record.ok());
    // Verify if the field corresponding to stmt attribute
    // SQL_ATTR_ROWS_FETCHED_PTR was populated
    EXPECT_EQ(rows_processed, num_rows_to_write);
    auto* int_populated = reinterpret_cast<SQLBIGINT*>(int_buf);
    for (int row_i = 0; row_i < num_rows_to_write; row_i++) {
      SQLBIGINT int_expected = kTestingResultSetValues[i + row_i].int_field;
      if (int_expected == kNullInt) {
        EXPECT_EQ(strlen_inds[row_i], SQL_NULL_DATA);
      } else {
        // Rowset is populated sequentially starting from the base buffer
        // address(int_buf) in chunks of the size of the data type(if the data
        // type is fixed length).
        EXPECT_EQ(*(int_populated + row_i), int_expected);
      }
    }
  }
  delete[] strlen_inds;
}

TEST(WriteRowset, SuccessWithoffset) {
  SQLRETURN status;
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLLEN bound_offset = 8;
  SQLCHAR int_buf[20];
  SQLLEN strlen_ind_int;
  status = SQLBindColInternal(
      &stmt_handle, 1, SQL_C_SBIGINT, int_buf, 20,
      reinterpret_cast<SQLLEN*>(reinterpret_cast<char*>(&strlen_ind_int) -
                                bound_offset));
  ASSERT_EQ(SQL_SUCCESS, status);

  CreateTestingResultSet(stmt_handle.GetResultSet());

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  ard.GetHeaderRecord().bind_offset_ptr = &bound_offset;
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

  auto* int_populated = reinterpret_cast<SQLBIGINT*>(int_buf + bound_offset);
  for (auto const& k_testing_result_set_value : kTestingResultSetValues) {
    stmt_handle.GetResultSet().cursor++;
    StatusRecord status_record = WriteRowset(stmt_handle, 1, ard, ird);
    EXPECT_TRUE(status_record.ok());
    SQLBIGINT int_expected = k_testing_result_set_value.int_field;
    if (int_expected == kNullInt) {
      EXPECT_EQ(strlen_ind_int, SQL_NULL_DATA);
    } else {
      EXPECT_EQ(*int_populated, int_expected);
    }
  }
}

// Null StrLen_or_IndPtr should cause error during SQLFetch if there were any
// null values in the result set
TEST(WriteRowset, SuccessFailNullindicator) {
  SQLRETURN status;
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLCHAR int_buf[20];
  status =
      SQLBindColInternal(&stmt_handle, 1, SQL_C_SBIGINT, int_buf, 20, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  // Create result set for a single column and single row
  stmt_handle.GetResultSet() = {{{
      0,
      BQDataType::kInt64,
  }}};
  stmt_handle.GetResultSet().rows.emplace_back(DSRow{kNullValue});

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

  stmt_handle.GetResultSet().cursor++;
  StatusRecord status_record = WriteRowset(stmt_handle, 1, ard, ird);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22002(), status_record.sql_state);
  EXPECT_EQ("Indicator variable required but not supplied",
            status_record.message);
}

TEST(WriteRowset, FailureTranslationoutofrange) {
  SQLRETURN status;
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLCHAR int_buf[20];
  status =
      SQLBindColInternal(&stmt_handle, 1, SQL_C_SSHORT, int_buf, 20, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  CreateTestingResultSet(stmt_handle.GetResultSet());
  EXPECT_EQ(SQL_SUCCESS, status);

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  stmt_handle.GetResultSet().cursor++;
  StatusRecord status_record = WriteRowset(stmt_handle, 1, ard, ird);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_22003(), status_record.sql_state);
  EXPECT_EQ("Numeric value out of range", status_record.message);
  EXPECT_EQ(stmt_handle.GetResultSet().cursor, 0);
}

TEST(WriteRowset, FailureFractionaltruncation) {
  SQLRETURN status;
  StatementHandle stmt_handle = CreateStatementHandle();
  SQLCHAR double_buf[20];

  // Here we are trying to translate the 2nd column from double to int
  status =
      SQLBindColInternal(&stmt_handle, 2, SQL_C_SLONG, double_buf, 20, nullptr);
  ASSERT_EQ(SQL_SUCCESS, status);

  CreateTestingResultSet(stmt_handle.GetResultSet());
  EXPECT_EQ(SQL_SUCCESS, status);

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  stmt_handle.GetResultSet().cursor++;
  StatusRecord status_record = WriteRowset(stmt_handle, 1, ard, ird);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(SQLStates::k_01S07(), status_record.sql_state);
  EXPECT_EQ("Fractional truncation", status_record.message);
  EXPECT_EQ(stmt_handle.GetResultSet().cursor, 0);
  auto* double_populated = reinterpret_cast<SQLINTEGER*>(double_buf);
  EXPECT_EQ(*double_populated, floor(kTestingResultSetValues[0].double_field));
}

TEST(WriteRowset, BatchArrayFetchAllRowsWithRowStatus) {
  SQLRETURN status;
  StatementHandle stmt_handle = CreateStatementHandle();
  constexpr int kRowArraySize = 10;
  std::vector<SQLBIGINT> int_buf(kRowArraySize);
  std::vector<SQLDOUBLE> double_buf(kRowArraySize);
  std::vector<char> str_buf(kRowArraySize * 20);
  std::vector<SQLLEN> strlen_ind_int(kRowArraySize);
  std::vector<SQLLEN> strlen_ind_double(kRowArraySize);
  std::vector<SQLLEN> strlen_ind_str(kRowArraySize);
  std::vector<SQLUSMALLINT> row_status(kRowArraySize, 0);

  status = SQLBindColInternal(&stmt_handle, 1, SQL_C_SBIGINT, int_buf.data(),
                              sizeof(SQLBIGINT), strlen_ind_int.data());
  ASSERT_EQ(SQL_SUCCESS, status);

  status = SQLBindColInternal(&stmt_handle, 2, SQL_C_DOUBLE, double_buf.data(),
                              sizeof(SQLDOUBLE), strlen_ind_double.data());
  ASSERT_EQ(SQL_SUCCESS, status);

  status = SQLBindColInternal(&stmt_handle, 3, SQL_C_CHAR, str_buf.data(), 20,
                              strlen_ind_str.data());
  ASSERT_EQ(SQL_SUCCESS, status);

  CreateTestingResultSet(stmt_handle.GetResultSet());

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  ard.GetHeaderRecord().array_size = kRowArraySize;
  ard.GetHeaderRecord().bind_type = 0;

  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.GetHeaderRecord().array_status_ptr = row_status.data();
  SQLULEN rows_processed = 0;
  ird.GetHeaderRecord().rows_processed_ptr = &rows_processed;

  stmt_handle.GetResultSet().cursor++;
  StatusRecord status_record =
      WriteRowset(stmt_handle, kRowArraySize, ard, ird);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(rows_processed, kTestingResultSetValues.size());

  // Verify row status for written rows and unused rows
  for (size_t i = 0; i < kTestingResultSetValues.size(); ++i) {
    EXPECT_EQ(row_status[i], SQL_ROW_SUCCESS);
  }
  for (size_t i = kTestingResultSetValues.size(); i < kRowArraySize; ++i) {
    EXPECT_EQ(row_status[i], SQL_ROW_NOROW);
  }

  // Verify data populated for all rows
  for (size_t i = 0; i < kTestingResultSetValues.size(); ++i) {
    SQLBIGINT int_expected = kTestingResultSetValues[i].int_field;
    if (int_expected == kNullInt) {
      EXPECT_EQ(strlen_ind_int[i], SQL_NULL_DATA);
    } else {
      EXPECT_EQ(int_buf[i], int_expected);
    }

    SQLDOUBLE double_expected = kTestingResultSetValues[i].double_field;
    if (double_expected == kNullDouble) {
      EXPECT_EQ(strlen_ind_double[i], SQL_NULL_DATA);
    } else {
      EXPECT_EQ(double_buf[i], double_expected);
    }

    std::string str_expected = kTestingResultSetValues[i].str_field;
    if (str_expected == kNullStr) {
      EXPECT_EQ(strlen_ind_str[i], SQL_NULL_DATA);
    } else {
      std::string actual_str(&str_buf[i * 20]);
      EXPECT_EQ(actual_str, str_expected);
    }
  }

  // Cursor should point to the last written row index
  EXPECT_EQ(stmt_handle.GetResultSet().cursor,
            static_cast<int>(kTestingResultSetValues.size() - 1));

  // Next fetch should return SQL_NO_DATA
  stmt_handle.GetResultSet().cursor++;
  status_record = WriteRowset(stmt_handle, kRowArraySize, ard, ird);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_SQL_NO_DATA());
  EXPECT_EQ(rows_processed, 0);
  for (size_t i = 0; i < kRowArraySize; ++i) {
    EXPECT_EQ(row_status[i], SQL_ROW_NOROW);
  }
}

TEST(WriteRowset, FailureInvalidRowsetSize) {
  StatementHandle stmt_handle = CreateStatementHandle();
  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

  StatusRecord status_record = WriteRowset(stmt_handle, 0, ard, ird);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY000());
  EXPECT_EQ(status_record.message, "rowset_size should not be <= 0");

  status_record = WriteRowset(stmt_handle, -1, ard, ird);
  EXPECT_FALSE(status_record.ok());
  EXPECT_EQ(status_record.sql_state, SQLStates::k_HY000());
  EXPECT_EQ(status_record.message, "rowset_size should not be <= 0");
}

TEST(WriteRowset, EmptyResultSetReturnsNoData) {
  StatementHandle stmt_handle = CreateStatementHandle();
  constexpr int kRowArraySize = 5;
  std::vector<SQLUSMALLINT> row_status(kRowArraySize, SQL_ROW_SUCCESS);
  SQLULEN rows_processed = 999;

  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  ird.GetHeaderRecord().array_status_ptr = row_status.data();
  ird.GetHeaderRecord().rows_processed_ptr = &rows_processed;

  StatusRecord status_record =
      WriteRowset(stmt_handle, kRowArraySize, ard, ird);
  EXPECT_EQ(status_record.sql_state, SQLStates::k_SQL_NO_DATA());
  EXPECT_EQ(status_record.message, "No more data to return.");
  EXPECT_EQ(rows_processed, 0);
  for (int i = 0; i < kRowArraySize; ++i) {
    EXPECT_EQ(row_status[i], SQL_ROW_NOROW);
  }
}

TEST(WriteRowset, SkipsAllNullArdRecordInMultiRowFetch) {
  StatementHandle stmt_handle = CreateStatementHandle();
  constexpr int kRowArraySize = 2;

  // Bind column 1 with all-null pointers in ARD.
  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorRecord all_null_rec;
  all_null_rec.concise_type = SQL_C_SBIGINT;
  all_null_rec.data_ptr = nullptr;
  all_null_rec.indicator_ptr = nullptr;
  all_null_rec.octet_length_ptr = nullptr;
  ard.BindNewDescriptorRecord(1, all_null_rec);

  // Bind column 2 normally to verify other bound columns still populate.
  std::vector<SQLBIGINT> col2_buf(kRowArraySize, 0);
  std::vector<SQLLEN> col2_ind(kRowArraySize, 0);
  ASSERT_EQ(SQL_SUCCESS,
            SQLBindColInternal(&stmt_handle, 2, SQL_C_SBIGINT, col2_buf.data(),
                               sizeof(SQLBIGINT), col2_ind.data()));

  stmt_handle.GetResultSet().row_schema = {
      {0, BQDataType::kInt64},
      {1, BQDataType::kInt64},
  };
  DSValue v10;
  DSValue v20;
  ArithmeticToDSValue<SQLBIGINT>(10, v10);
  ArithmeticToDSValue<SQLBIGINT>(20, v20);
  // Include a NULL value in col 0 on row 1 to ensure all-null ARD skips cleanly
  // without failing with 22002.
  stmt_handle.GetResultSet().rows.emplace_back(DSRow{kNullValue, v10});
  stmt_handle.GetResultSet().rows.emplace_back(DSRow{v10, v20});

  ard.GetHeaderRecord().array_size = kRowArraySize;
  ard.GetHeaderRecord().bind_type = SQL_BIND_BY_COLUMN;

  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
  SQLULEN rows_processed = 0;
  ird.GetHeaderRecord().rows_processed_ptr = &rows_processed;

  stmt_handle.GetResultSet().cursor++;
  StatusRecord status_record =
      WriteRowset(stmt_handle, kRowArraySize, ard, ird);
  EXPECT_TRUE(status_record.ok());
  EXPECT_EQ(rows_processed, 2);
  EXPECT_EQ(col2_buf[0], 10);
  EXPECT_EQ(col2_buf[1], 20);
}

TEST(WriteRowset, SkipsUnboundArdRecordWithBindOffsetAndRowNum) {
  StatementHandle stmt_handle = CreateStatementHandle();
  DescriptorHandle& ard = stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorHandle& ird = stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

  // Even with a non-zero bind offset and multiple rows, unbound column
  // indicator and length buffers must remain unchanged.
  SQLLEN bind_offset = sizeof(SQLLEN);
  ard.GetHeaderRecord().bind_offset_ptr = &bind_offset;
  ard.GetHeaderRecord().bind_type = SQL_BIND_BY_COLUMN;
  constexpr int kRowArraySize = 2;
  ard.GetHeaderRecord().array_size = kRowArraySize;

  SQLULEN rows_processed = 0;
  ird.GetHeaderRecord().rows_processed_ptr = &rows_processed;

  std::vector<SQLLEN> int_ind(4, -999);
  std::vector<SQLLEN> int_octet(4, -999);
  DescriptorRecord int_rec;
  int_rec.concise_type = SQL_C_CHAR;
  int_rec.data_ptr = nullptr;
  int_rec.indicator_ptr = int_ind.data();
  int_rec.octet_length_ptr = int_octet.data();
  ard.BindNewDescriptorRecord(1, int_rec);

  std::vector<SQLLEN> str_ind(4, -999);
  std::vector<SQLLEN> str_octet(4, -999);
  DescriptorRecord str_rec;
  str_rec.concise_type = SQL_C_WCHAR;
  str_rec.data_ptr = nullptr;
  str_rec.indicator_ptr = str_ind.data();
  str_rec.octet_length_ptr = str_octet.data();
  ard.BindNewDescriptorRecord(2, str_rec);

  stmt_handle.GetResultSet().row_schema = {
      {0, BQDataType::kInt64},
      {1, BQDataType::kString},
  };

  DSValue int_val;
  DSValue str_val;
  ArithmeticToDSValue<SQLBIGINT>(12345, int_val);
  StringToDSValue("\xE4\xBD\xA0\xE5\xA5\xBD", str_val);
  // Batch 1: row 0 is NULL, row 1 (row_num >= 1) is non-NULL.
  stmt_handle.GetResultSet().rows.emplace_back(DSRow{kNullValue, kNullValue});
  stmt_handle.GetResultSet().rows.emplace_back(DSRow{int_val, str_val});
  // Batch 2: row 0 is non-NULL, row 1 (row_num >= 1) is NULL.
  stmt_handle.GetResultSet().rows.emplace_back(DSRow{int_val, str_val});
  stmt_handle.GetResultSet().rows.emplace_back(DSRow{kNullValue, kNullValue});

  std::vector<SQLLEN> const expected(4, -999);

  stmt_handle.GetResultSet().cursor++;
  StatusRecord status = WriteRowset(stmt_handle, kRowArraySize, ard, ird);
  EXPECT_TRUE(status.ok());
  EXPECT_EQ(rows_processed, 2);
  EXPECT_EQ(int_ind, expected);
  EXPECT_EQ(int_octet, expected);
  EXPECT_EQ(str_ind, expected);
  EXPECT_EQ(str_octet, expected);

  stmt_handle.GetResultSet().cursor++;
  status = WriteRowset(stmt_handle, kRowArraySize, ard, ird);
  EXPECT_TRUE(status.ok());
  EXPECT_EQ(rows_processed, 2);
  EXPECT_EQ(int_ind, expected);
  EXPECT_EQ(int_octet, expected);
  EXPECT_EQ(str_ind, expected);
  EXPECT_EQ(str_octet, expected);
}

TEST(WriteRowset, ArithmeticToWCharRespectsByteBufferLength) {
  constexpr size_t kGuard = 16;
  constexpr size_t kSmallBufBytes = 10;
  constexpr uint8_t kSentinel = 0xCC;

  // Undersized 10-byte SQL_C_WCHAR buffer for INT64_MIN (-9223372036854775808).
  {
    StatementHandle stmt_handle = CreateStatementHandle();
    std::vector<uint8_t> storage(kGuard + kSmallBufBytes + kGuard, kSentinel);
    SQLLEN strlen_ind = 0;
    ASSERT_EQ(SQL_SUCCESS,
              SQLBindColInternal(
                  &stmt_handle, 1, SQL_C_WCHAR, storage.data() + kGuard,
                  static_cast<SQLLEN>(kSmallBufBytes), &strlen_ind));

    DSValue int_val;
    ArithmeticToDSValue<SQLBIGINT>(std::numeric_limits<int64_t>::min(),
                                   int_val);
    stmt_handle.GetResultSet().row_schema = {{0, BQDataType::kInt64}};
    stmt_handle.GetResultSet().rows = {{int_val}};
    stmt_handle.GetResultSet().cursor = 0;

    DescriptorHandle& ard =
        stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
    DescriptorHandle& ird =
        stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
    StatusRecord status = WriteRowset(stmt_handle, 1, ard, ird);
    EXPECT_EQ(status.sql_state, SQLStates::k_22003());
    EXPECT_EQ(strlen_ind, static_cast<SQLLEN>(20 * WireWcharSize()));
    for (size_t i = 0; i < kGuard; ++i) {
      EXPECT_EQ(storage[i], kSentinel);
    }
    for (size_t i = kGuard + kSmallBufBytes; i < storage.size(); ++i) {
      EXPECT_EQ(storage[i], kSentinel);
    }
  }

  // Undersized 10-byte SQL_C_WCHAR buffer for FLOAT64.
  {
    StatementHandle stmt_handle = CreateStatementHandle();
    std::vector<uint8_t> storage(kGuard + kSmallBufBytes + kGuard, kSentinel);
    SQLLEN strlen_ind = 0;
    ASSERT_EQ(SQL_SUCCESS,
              SQLBindColInternal(
                  &stmt_handle, 1, SQL_C_WCHAR, storage.data() + kGuard,
                  static_cast<SQLLEN>(kSmallBufBytes), &strlen_ind));

    SQLDOUBLE const val = -123456.789012;
    std::string const expected = std::to_string(val);
    DSValue double_val;
    ArithmeticToDSValue<SQLDOUBLE>(val, double_val);
    stmt_handle.GetResultSet().row_schema = {{0, BQDataType::kFloat64}};
    stmt_handle.GetResultSet().rows = {{double_val}};
    stmt_handle.GetResultSet().cursor = 0;

    DescriptorHandle& ard =
        stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
    DescriptorHandle& ird =
        stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);
    StatusRecord status = WriteRowset(stmt_handle, 1, ard, ird);
    EXPECT_EQ(status.sql_state, SQLStates::k_22003());
    EXPECT_EQ(strlen_ind,
              static_cast<SQLLEN>(expected.size() * WireWcharSize()));
    for (size_t i = 0; i < kGuard; ++i) {
      EXPECT_EQ(storage[i], kSentinel);
    }
    for (size_t i = kGuard + kSmallBufBytes; i < storage.size(); ++i) {
      EXPECT_EQ(storage[i], kSentinel);
    }
  }
}

TEST(WriteRowset, SetDescFieldNegativeAndZeroLengthGuardedForJsonArrayBytes) {
  using google::cloud::odbc_bq_driver::SQLSetDescFieldInternal;

  constexpr size_t kGuard = 16;
  constexpr uint8_t kSentinel = 0xCC;

  // Negative SQL_DESC_OCTET_LENGTH via SQLSetDescFieldInternal must return
  // HY090 without wrapping signed-to-unsigned division for JSON/STRUCT/ARRAY
  // WCHAR.
  for (BQDataType bq_type :
       {BQDataType::kJson, BQDataType::kStruct, BQDataType::kArray}) {
    StatementHandle stmt_handle = CreateStatementHandle();
    DescriptorHandle& ard =
        stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
    DescriptorHandle& ird =
        stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

    std::vector<uint8_t> storage(kGuard * 2, kSentinel);
    SQLLEN octet_len_out = 99;
    ASSERT_EQ(
        SQL_SUCCESS,
        SQLSetDescFieldInternal(
            &ard, 1, SQL_DESC_CONCISE_TYPE,
            reinterpret_cast<SQLPOINTER>(static_cast<SQLLEN>(SQL_C_WCHAR)), 0));
    ASSERT_EQ(SQL_SUCCESS,
              SQLSetDescFieldInternal(
                  &ard, 1, SQL_DESC_OCTET_LENGTH,
                  reinterpret_cast<SQLPOINTER>(static_cast<SQLLEN>(-1)), 0));
    ASSERT_EQ(SQL_SUCCESS, SQLSetDescFieldInternal(&ard, 1, SQL_DESC_DATA_PTR,
                                                   storage.data() + kGuard, 0));
    ASSERT_EQ(SQL_SUCCESS,
              SQLSetDescFieldInternal(&ard, 1, SQL_DESC_OCTET_LENGTH_PTR,
                                      &octet_len_out, 0));

    DSValue val;
    StringToDSValue(R"({"v":[{"v":"alpha"}]})", val);
    stmt_handle.GetResultSet().row_schema = {{0, bq_type}};
    stmt_handle.GetResultSet().rows = {{val}};
    stmt_handle.GetResultSet().cursor = 0;

    StatusRecord status = WriteRowset(stmt_handle, 1, ard, ird);
    EXPECT_EQ(status.sql_state, SQLStates::k_HY090());
    EXPECT_EQ(octet_len_out, 99);
    EXPECT_EQ(storage, std::vector<uint8_t>(kGuard * 2, kSentinel));
  }

  // Zero SQL_DESC_OCTET_LENGTH via SQLSetDescFieldInternal for BYTES ->
  // SQL_C_CHAR must return 01004 without underflow or OOB write.
  {
    StatementHandle stmt_handle = CreateStatementHandle();
    DescriptorHandle& ard =
        stmt_handle.GetDescriptorHandle(DescriptorType::kARD);
    DescriptorHandle& ird =
        stmt_handle.GetDescriptorHandle(DescriptorType::kIRD);

    std::vector<uint8_t> storage(kGuard * 2, kSentinel);
    SQLLEN octet_len_out = 99;
    ASSERT_EQ(
        SQL_SUCCESS,
        SQLSetDescFieldInternal(
            &ard, 1, SQL_DESC_CONCISE_TYPE,
            reinterpret_cast<SQLPOINTER>(static_cast<SQLLEN>(SQL_C_CHAR)), 0));
    ASSERT_EQ(SQL_SUCCESS,
              SQLSetDescFieldInternal(
                  &ard, 1, SQL_DESC_OCTET_LENGTH,
                  reinterpret_cast<SQLPOINTER>(static_cast<SQLLEN>(0)), 0));
    ASSERT_EQ(SQL_SUCCESS, SQLSetDescFieldInternal(&ard, 1, SQL_DESC_DATA_PTR,
                                                   storage.data() + kGuard, 0));
    ASSERT_EQ(SQL_SUCCESS,
              SQLSetDescFieldInternal(&ard, 1, SQL_DESC_OCTET_LENGTH_PTR,
                                      &octet_len_out, 0));

    DSValue val;
    StringToDSValue("SEVMTE9XT1JMRA==", val);
    stmt_handle.GetResultSet().row_schema = {{0, BQDataType::kBytes}};
    stmt_handle.GetResultSet().rows = {{val}};
    stmt_handle.GetResultSet().cursor = 0;

    StatusRecord status = WriteRowset(stmt_handle, 1, ard, ird);
    EXPECT_EQ(status.sql_state, SQLStates::k_01004());
    EXPECT_EQ(octet_len_out, 0);
    EXPECT_EQ(storage, std::vector<uint8_t>(kGuard * 2, kSentinel));
  }
}

}  // namespace google::cloud::odbc_bq_driver_internal
