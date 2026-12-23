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

#include <vector>

#include "google/cloud/odbc/testing/odbc_utils/connection.h"
#include "google/cloud/odbc/testing/odbc_utils/properties.h"

namespace google::cloud::odbc_tests {
namespace {
// Allocates padded, 16-byte-aligned storage for SQLBindCol targets and
// indicators so adding a non-negative row bind offset stays inside the buffer
// without forming out-of-bounds pointers before stack variables.
template <typename T>
class OffsetBoundBuffer {
 public:
  explicit OffsetBoundBuffer(SQLLEN bind_offset)
      : bind_offset_(bind_offset),
        pad_(bind_offset > 0
                 ? static_cast<size_t>(((bind_offset + 15) / 16) * 16)
                 : 0),
        storage_(pad_ + sizeof(T), 0) {}

  void* bind_ptr() { return storage_.data() + pad_ - bind_offset_; }
  SQLLEN* bind_len_ptr() { return reinterpret_cast<SQLLEN*>(bind_ptr()); }
  T* value_ptr() { return reinterpret_cast<T*>(storage_.data() + pad_); }

 private:
  SQLLEN bind_offset_;
  size_t pad_;
  std::vector<char> storage_;
};
}  // namespace

void CheckDataTypes(
    std::shared_ptr<ODBCHandles> conn, SQLSMALLINT in_data_type = SQL_ALL_TYPES,
    bool is_supported = true, bool use_ansi = false, SQLLEN bind_offset = 0) {
  SQLRETURN status;
  status = SQLSetStmtAttr(conn->hstmt, SQL_ATTR_ROW_BIND_OFFSET_PTR,
                          &bind_offset, 0);
  if (use_ansi) {
    status = SQLGetTypeInfoA(conn->hstmt, in_data_type);
  } else {
    status = SQLGetTypeInfo(conn->hstmt, in_data_type);
  }
  CheckError(status, "SQLGetTypeInfo", conn, use_ansi);

  OffsetBoundBuffer<SQLCHAR[kBufferLength]> type_name_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> data_type_buf(bind_offset);
  OffsetBoundBuffer<SQLINTEGER> col_size_buf(bind_offset);
  OffsetBoundBuffer<SQLCHAR[kBufferLength]> literal_prefix_buf(bind_offset);
  OffsetBoundBuffer<SQLCHAR[kBufferLength]> literal_suffix_buf(bind_offset);
  OffsetBoundBuffer<SQLCHAR[kBufferLength]> create_params_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> nullable_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> case_sensitive_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> searchable_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> unsigned_attribute_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> fixed_prec_scale_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> auto_unique_value_buf(bind_offset);
  OffsetBoundBuffer<SQLCHAR[kBufferLength]> local_type_name_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> minimum_scale_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> maximum_scale_buf(bind_offset);

  OffsetBoundBuffer<SQLSMALLINT> sql_data_type_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> sql_datetime_sub_buf(bind_offset);
  OffsetBoundBuffer<SQLINTEGER> num_prec_radix_buf(bind_offset);
  OffsetBoundBuffer<SQLSMALLINT> interval_precision_buf(bind_offset);

  OffsetBoundBuffer<SQLLEN> type_name_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> data_type_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> col_size_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> literal_prefix_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> literal_suffix_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> create_params_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> nullable_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> case_sensitive_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> searchable_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> unsigned_attribute_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> fixed_prec_scale_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> auto_unique_value_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> local_type_name_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> minimum_scale_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> maximum_scale_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> sql_data_type_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> sql_datetime_sub_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> num_prec_radix_len_buf(bind_offset);
  OffsetBoundBuffer<SQLLEN> interval_precision_len_buf(bind_offset);

  SQLCHAR* type_name = *type_name_buf.value_ptr();
  SQLSMALLINT& data_type = *data_type_buf.value_ptr();
  SQLINTEGER& col_size = *col_size_buf.value_ptr();
  SQLCHAR* literal_prefix = *literal_prefix_buf.value_ptr();
  SQLCHAR* literal_suffix = *literal_suffix_buf.value_ptr();
  SQLCHAR* create_params = *create_params_buf.value_ptr();
  SQLSMALLINT& nullable = *nullable_buf.value_ptr();
  SQLSMALLINT& case_sensitive = *case_sensitive_buf.value_ptr();
  SQLSMALLINT& searchable = *searchable_buf.value_ptr();
  SQLSMALLINT& unsigned_attribute = *unsigned_attribute_buf.value_ptr();
  SQLSMALLINT& fixed_prec_scale = *fixed_prec_scale_buf.value_ptr();
  SQLSMALLINT& auto_unique_value = *auto_unique_value_buf.value_ptr();
  SQLCHAR* local_type_name = *local_type_name_buf.value_ptr();
  SQLSMALLINT& minimum_scale = *minimum_scale_buf.value_ptr();
  SQLSMALLINT& maximum_scale = *maximum_scale_buf.value_ptr();
  SQLSMALLINT& sql_data_type = *sql_data_type_buf.value_ptr();
  SQLSMALLINT& sql_datetime_sub = *sql_datetime_sub_buf.value_ptr();
  SQLINTEGER& num_prec_radix = *num_prec_radix_buf.value_ptr();
  SQLSMALLINT& interval_precision = *interval_precision_buf.value_ptr();

  // No ANSI version for SQLBindCol.

  status = SQLBindCol(conn->hstmt, 1, SQL_C_CHAR, type_name_buf.bind_ptr(),
                      (SQLLEN)kBufferLength, type_name_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_CHAR)", conn);

  status = SQLBindCol(conn->hstmt, 2, SQL_C_SSHORT, data_type_buf.bind_ptr(),
                      (SQLLEN)sizeof(data_type),
                      data_type_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 3, SQL_C_SLONG, col_size_buf.bind_ptr(),
                      (SQLLEN)sizeof(col_size),
                      col_size_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SLONG)", conn);

  status = SQLBindCol(conn->hstmt, 4, SQL_C_CHAR,
                      literal_prefix_buf.bind_ptr(), (SQLLEN)kBufferLength,
                      literal_prefix_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_CHAR)", conn);

  status = SQLBindCol(conn->hstmt, 5, SQL_C_CHAR,
                      literal_suffix_buf.bind_ptr(), (SQLLEN)kBufferLength,
                      literal_suffix_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_CHAR)", conn);

  status = SQLBindCol(conn->hstmt, 6, SQL_C_CHAR,
                      create_params_buf.bind_ptr(), (SQLLEN)kBufferLength,
                      create_params_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_CHAR)", conn);

  status = SQLBindCol(conn->hstmt, 7, SQL_C_SSHORT, nullable_buf.bind_ptr(),
                      (SQLLEN)sizeof(nullable),
                      nullable_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 8, SQL_C_SSHORT,
                      case_sensitive_buf.bind_ptr(),
                      (SQLLEN)sizeof(case_sensitive),
                      case_sensitive_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 9, SQL_C_SSHORT, searchable_buf.bind_ptr(),
                      (SQLLEN)sizeof(searchable),
                      searchable_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 10, SQL_C_SSHORT,
                      unsigned_attribute_buf.bind_ptr(),
                      (SQLLEN)sizeof(unsigned_attribute),
                      unsigned_attribute_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 11, SQL_C_SSHORT,
                      fixed_prec_scale_buf.bind_ptr(),
                      (SQLLEN)sizeof(fixed_prec_scale),
                      fixed_prec_scale_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 12, SQL_C_SSHORT,
                      auto_unique_value_buf.bind_ptr(),
                      (SQLLEN)sizeof(auto_unique_value),
                      auto_unique_value_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 13, SQL_C_CHAR,
                      local_type_name_buf.bind_ptr(), (SQLLEN)kBufferLength,
                      local_type_name_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 14, SQL_C_SSHORT,
                      minimum_scale_buf.bind_ptr(),
                      (SQLLEN)sizeof(minimum_scale),
                      minimum_scale_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 15, SQL_C_SSHORT,
                      maximum_scale_buf.bind_ptr(),
                      (SQLLEN)sizeof(maximum_scale),
                      maximum_scale_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 16, SQL_C_SSHORT,
                      sql_data_type_buf.bind_ptr(),
                      (SQLLEN)sizeof(sql_data_type),
                      sql_data_type_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 17, SQL_C_SSHORT,
                      sql_datetime_sub_buf.bind_ptr(),
                      (SQLLEN)sizeof(sql_datetime_sub),
                      sql_datetime_sub_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  status = SQLBindCol(conn->hstmt, 18, SQL_C_SLONG,
                      num_prec_radix_buf.bind_ptr(),
                      (SQLLEN)sizeof(num_prec_radix),
                      num_prec_radix_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SLONG)", conn);

  status = SQLBindCol(conn->hstmt, 19, SQL_C_SSHORT,
                      interval_precision_buf.bind_ptr(),
                      (SQLLEN)sizeof(interval_precision),
                      interval_precision_len_buf.bind_len_ptr());
  CheckError(status, "SQLBindCol(SQL_C_SSHORT)", conn);

  bool fetched_some_data = false;
  while (1) {
    status = SQLFetch(conn->hstmt);  // No ANSI version for SQLFetch.
    if (status == SQL_NO_DATA) {
      break;
    }
    CheckError(status, "SQLFetch", conn);
    fetched_some_data = true;

    std::string bq_data_type = (char*)type_name;

    if (in_data_type != SQL_ALL_TYPES) {
      // Only the rows corresponding to the input SQL data type must be returned
      // if the input to SQLGetTypeInfo is not SQL_ALL_TYPES
      ASSERT_EQ(data_type, in_data_type);
    }
    // Check if the SQL data_type exists in validation data
    ASSERT_TRUE(kSqlToBqDataTypes.count(data_type))
        << " data_type:: " << data_type;
    // Check if the BQ data_type exists in validation data
    ASSERT_TRUE(kSqlToBqDataTypes.at(data_type).count(bq_data_type))
        << " data_type:: " << data_type << ", bq_data_type:: " << bq_data_type;
    TypeInfoRow validationData =
        kSqlToBqDataTypes.at(data_type).at(bq_data_type);

    EXPECT_STREQ((char const*)type_name, (char const*)validationData.type_name);
    EXPECT_EQ(data_type, validationData.data_type);
    EXPECT_EQ(col_size, validationData.col_size);

    if (validationData.literal_prefix &&
        // The existing driver doesn't return some fields when the application
        // fetches info for a specific SQL data type. In that case, we want to
        // test only for the Google Driver
        (kIsBqDriver || in_data_type == SQL_ALL_TYPES)) {
      EXPECT_STREQ((char const*)literal_prefix,
                   (char const*)validationData.literal_prefix);
    }
    if (validationData.literal_suffix &&
        (kIsBqDriver || in_data_type == SQL_ALL_TYPES)) {
      EXPECT_STREQ((char const*)literal_suffix,
                   (char const*)validationData.literal_suffix);
    }
    if (validationData.create_params) {
      EXPECT_STREQ((char const*)create_params,
                   (char const*)validationData.create_params);
    }
    EXPECT_EQ(nullable, validationData.nullable);
    EXPECT_EQ(case_sensitive, validationData.case_sensitive);
    EXPECT_EQ(searchable, validationData.searchable);
    if (kIsBqDriver || in_data_type == SQL_ALL_TYPES) {
      EXPECT_EQ(unsigned_attribute, validationData.unsigned_attribute);
    }
    EXPECT_EQ(fixed_prec_scale, validationData.fixed_prec_scale);
    if (validationData.auto_unique_value) {
      EXPECT_STREQ((char const*)auto_unique_value,
                   (char const*)validationData.auto_unique_value);
    }
    EXPECT_STREQ((char const*)local_type_name,
                 (char const*)validationData.local_type_name);
    if (kIsBqDriver || in_data_type == SQL_ALL_TYPES) {
      EXPECT_EQ(minimum_scale, validationData.minimum_scale);
    }
    if (kIsBqDriver || in_data_type == SQL_ALL_TYPES) {
      EXPECT_EQ(maximum_scale, validationData.maximum_scale);
    }
    EXPECT_EQ(sql_data_type, validationData.sql_data_type);
    if (validationData.sql_datetime_sub &&
        (kIsBqDriver || (in_data_type == SQL_ALL_TYPES && bind_offset == 0))) {
      EXPECT_EQ(sql_datetime_sub, validationData.sql_datetime_sub);
    }
    if (kIsBqDriver || (in_data_type == SQL_ALL_TYPES && bind_offset == 0)) {
      EXPECT_EQ(num_prec_radix, validationData.num_prec_radix);
    }
    if (validationData.interval_precision) {
      EXPECT_STREQ((char const*)interval_precision,
                   (char const*)validationData.interval_precision);
    }
  }
  // SQLFetch should return some rows for the SQL data types that can be mapped
  // to a BQ data type
  EXPECT_EQ(fetched_some_data, is_supported);
}

TEST(SQLGetTypeInfoTest, all_datatypes) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_ALL_TYPES);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

#ifndef _WIN32
// On Windows, this test times-out for the existing driver and our driver
// CheckDataTypes function times out at the last statement and flow doesn't
// reach this TEST
// TODO(b/477506552): Fix memory issue in SQLGetTypeInfoTest bind offset
TEST(SQLGetTypeInfoTest, all_datatypes_with_offset) {
#ifdef NDEBUG
  GTEST_SKIP();
#endif  // NDEBUG
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_ALL_TYPES, true, false, 9);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
#endif  // defined(BQ_DRIVER_INTEGRATION_TESTS) || !defined(_WIN32)

TEST(SQLGetTypeInfoTestAnsi, all_datatypes) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_ALL_TYPES, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTestWide, all_datatypes) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  SQLRETURN status = SQLGetTypeInfoW(conn->hstmt, SQL_ALL_TYPES);
  CheckError(status, "SQLGetTypeInfo", conn);

  SQLCHAR type_name[kBufferLength];
  SQLLEN type_name_len;

  status = SQLBindCol(conn->hstmt, 1, SQL_C_CHAR, (SQLPOINTER)type_name,
                      (SQLLEN)sizeof(type_name), &type_name_len);
  CheckError(status, "SQLBindCol(SQL_C_CHAR)", conn);

  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_BIGINT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_BIGINT, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Supported_SQL_BIGINT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_BIGINT, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_BIT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_BIT, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTesAnsit, Supported_SQL_BIT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_BIT, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_TYPE_DATE) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_TYPE_DATE, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Supported_SQL_TYPE_DATE) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_TYPE_DATE, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_DOUBLE) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_DOUBLE, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Supported_SQL_DOUBLE) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_DOUBLE, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_TYPE_TIME) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_TYPE_TIME, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Supported_SQL_TYPE_TIME) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_TYPE_TIME, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_TYPE_TIMESTAMP) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_TYPE_TIMESTAMP, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestANsi, Supported_SQL_TYPE_TIMESTAMP) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_TYPE_TIMESTAMP, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_VARBINARY) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_VARBINARY, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Supported_SQL_VARBINARY) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_VARBINARY, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_VARCHAR) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_VARCHAR, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Supported_SQL_VARCHAR) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_VARCHAR, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Supported_SQL_NUMERIC) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_NUMERIC, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Supported_SQL_NUMERIC) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_NUMERIC, true, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Unsupported_SQL_CHAR) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_CHAR, false);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Unsupported_SQL_CHAR) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_CHAR, false, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Unsupported_SQL_DECIMAL) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_DECIMAL, false);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Unsupported_SQL_DECIMAL) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_DECIMAL, false, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Unsupported_SQL_INTEGER) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_INTEGER, false);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Unsupported_SQL_INTEGER) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_INTEGER, false, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Unsupported_SQL_SMALLINT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_SMALLINT, false);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Unsupported_SQL_SMALLINT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_SMALLINT, false, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Unsupported_SQL_FLOAT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_FLOAT, false);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Unsupported_SQL_FLOAT) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_FLOAT, false, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

TEST(SQLGetTypeInfoTest, Unsupported_SQL_REAL) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_REAL, false);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
TEST(SQLGetTypeInfoTestAnsi, Unsupported_SQL_REAL) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn, true), SQL_SUCCESS);
  CheckDataTypes(conn, SQL_REAL, false, true);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}

// No ANSI version for SQLGetFunctions
TEST(DriverPropertiesTest, SQLGetFunctions) {
  auto conn = std::make_shared<ODBCHandles>();
  EXPECT_EQ(Connect(kDefaultConnectionString, conn), SQL_SUCCESS);
  EXPECT_EQ(GetAllFunctions(conn), SQL_SUCCESS);
  EXPECT_EQ(Disconnect(conn), SQL_SUCCESS);
}
}  // namespace google::cloud::odbc_tests
