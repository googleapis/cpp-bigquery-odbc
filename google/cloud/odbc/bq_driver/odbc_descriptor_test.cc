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

#include "google/cloud/odbc/bq_driver/odbc_descriptor.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_desc_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_env_handle.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_stmt_handle.h"
#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/internal/odbc_includes.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include <gtest/gtest.h>
#include <array>
#include <string>
#include <vector>

namespace google::cloud::odbc_bq_driver {

namespace {
template <typename T>
SQLPOINTER ToSqlPointer(T value) {
  SQLPOINTER ptr = nullptr;
  static_assert(sizeof(T) <= sizeof(SQLPOINTER),
                "The type of the value is larger than a pointer.");
  std::memcpy(&ptr, &value, sizeof(T));

  return ptr;
}
}  // namespace

using google::cloud::odbc_bq_driver_internal::ConnectionHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorHandle;
using google::cloud::odbc_bq_driver_internal::DescriptorRecord;
using google::cloud::odbc_bq_driver_internal::DescriptorType;
using google::cloud::odbc_bq_driver_internal::EnvironmentHandle;
using google::cloud::odbc_bq_driver_internal::StatementHandle;
using google::cloud::odbc_bq_driver_internal::StmtStates;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_testing_bq_driver_utils::CreateConnectionHandle;
using google::cloud::odbc_testing_bq_driver_utils::CreateExplicitDescriptor;

TEST(SQLAllocDescHandle, SQLAllocDescHandle) {
  ConnectionHandle conn_handle = CreateConnectionHandle(true);
  SQLPOINTER output;

  auto status = SQLAllocDescHandle(&conn_handle, &output);

  ASSERT_EQ(SQL_SUCCESS, status);
  auto* desc_handle = reinterpret_cast<DescriptorHandle*>(output);
  std::set<DescriptorHandle*>& desc_handles =
      conn_handle.GetDescriptorHandles();
  EXPECT_FALSE(desc_handles.empty());
  EXPECT_TRUE(desc_handles.find(desc_handle) != desc_handles.end());
  delete desc_handle;
}

TEST(SQLSetDescFieldInternal, FailsInvalidhandle) {
  EnvironmentHandle handle;

  auto status = SQLSetDescFieldInternal(&handle, 0, SQL_DESC_ARRAY_SIZE,
                                        ToSqlPointer(10), 0);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLSetDescFieldInternal,
     FailsInvalidfieldidentifierApplicationdescriptor) {
  DescriptorHandle handle;

  auto status = SQLSetDescFieldInternal(&handle, 0, SQL_DESC_ROWS_PROCESSED_PTR,
                                        ToSqlPointer(10), 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY091(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, FailsInvalidfieldidentifierIrd) {
  DescriptorHandle handle(DescriptorType::kIRD);

  auto status = SQLSetDescFieldInternal(&handle, 0, SQL_DESC_BIND_TYPE,
                                        ToSqlPointer(10), 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY091(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, FailsInvalidfieldidentifierIpd) {
  DescriptorHandle handle(DescriptorType::kIPD);

  auto status = SQLSetDescFieldInternal(&handle, 0, SQL_DESC_BIND_TYPE,
                                        ToSqlPointer(10), 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY091(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescBindTypeNullpointer) {
  DescriptorHandle handle;

  auto status =
      SQLSetDescFieldInternal(&handle, 0, SQL_DESC_BIND_TYPE, nullptr, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(0, handle.GetHeaderRecord().bind_type);
}

TEST(SQLSetDescFieldInternal, SetSqlDescArraySize) {
  DescriptorHandle handle;
#ifdef _WIN64
  uint64_t arr_size = 18446744073709551615UL;  // 64-bit max
#else
  uint64_t arr_size = 4294967295UL;  // 32-bit max
#endif /* WIN64 */
  auto status = SQLSetDescFieldInternal(&handle, 0, SQL_DESC_ARRAY_SIZE,
                                        ToSqlPointer(arr_size), 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(arr_size, handle.GetHeaderRecord().array_size);
}

TEST(SQLSetDescFieldInternal, SetSqlDescCount) {
  DescriptorHandle handle;
  int count = 3;
  auto* ptr_count = ToSqlPointer(count);
  auto status =
      SQLSetDescFieldInternal(&handle, 0, SQL_DESC_COUNT, ptr_count, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(count, handle.GetHeaderRecord().count);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescCountNegative) {
  DescriptorHandle handle;
  int count = -3;

  auto* ptr_count = ToSqlPointer(count);
  auto status =
      SQLSetDescFieldInternal(&handle, 0, SQL_DESC_COUNT, ptr_count, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescCountAndunbindrecords) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  handle.BindNewDescriptorRecord(1, descriptor_record);
  handle.BindNewDescriptorRecord(3, descriptor_record);
  SQLSMALLINT count = 0;

  auto* ptr_count = ToSqlPointer(count);
  auto status =
      SQLSetDescFieldInternal(&handle, 0, SQL_DESC_COUNT, ptr_count, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(count, handle.GetHeaderRecord().count);
  EXPECT_FALSE(handle.HasDescriptorRecord(1));
  EXPECT_FALSE(handle.HasDescriptorRecord(3));
}

TEST(SQLSetDescFieldInternal, FailsRecnumbernegative) {
  DescriptorHandle handle;
  SQLSMALLINT rec_number = -5;

  auto status = SQLSetDescFieldInternal(
      &handle, rec_number, SQL_DESC_CONCISE_TYPE, ToSqlPointer(3), 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescName) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLCHAR buf[256] = "test";

  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME,
                                        reinterpret_cast<SQLPOINTER>(buf), 4);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ("test", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_NAMED, handle.GetDescriptorRecord(1).unnamed);
}

TEST(SQLSetDescFieldInternal, SetSqlDescNameTruncated) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLCHAR buf[256] = "test";

  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME,
                                        reinterpret_cast<SQLPOINTER>(buf), 2);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("te", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_NAMED, handle.GetDescriptorRecord(1).unnamed);
}

TEST(SQLSetDescFieldInternal, SetSqlDescNameZerolength) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLCHAR buf[256] = "test";

  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME,
                                        reinterpret_cast<SQLPOINTER>(buf), 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ("", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_UNNAMED, handle.GetDescriptorRecord(1).unnamed);
}

TEST(SQLSetDescFieldInternal, SetSqlDescNameNullpointer) {
  DescriptorHandle handle(DescriptorType::kIPD);

  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME, nullptr, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ("", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_UNNAMED, handle.GetDescriptorRecord(1).unnamed);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescNameToobiglength) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLCHAR buf[256] = "test";

  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME,
                                        reinterpret_cast<SQLPOINTER>(buf),
                                        SQL_MAX_IDENTIFIER_LEN + 10);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_22001(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescNameSqlNtsTooBigLength) {
  DescriptorHandle handle(DescriptorType::kIPD);
  std::string too_long(static_cast<size_t>(SQL_MAX_IDENTIFIER_LEN) + 10, 'N');

  auto status = SQLSetDescFieldInternal(
      &handle, 1, SQL_DESC_NAME, reinterpret_cast<SQLPOINTER>(too_long.data()),
      SQL_NTS);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_22001(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescNameNegativelength) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLCHAR buf[256] = "test";

  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME,
                                        reinterpret_cast<SQLPOINTER>(buf), -5);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescNameLengthSqlNts) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLCHAR buf[256] = "test";

  auto status = SQLSetDescFieldInternal(
      &handle, 1, SQL_DESC_NAME, reinterpret_cast<SQLPOINTER>(buf), SQL_NTS);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ("test", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_NAMED, handle.GetDescriptorRecord(1).unnamed);
}

TEST(SQLSetDescFieldInternal, SetSqlDescNameEmptybuffer) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLCHAR buf[256] = "";

  auto status = SQLSetDescFieldInternal(
      &handle, 1, SQL_DESC_NAME, reinterpret_cast<SQLPOINTER>(buf), SQL_NTS);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ("", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_UNNAMED, handle.GetDescriptorRecord(1).unnamed);
}

TEST(SQLSetDescFieldInternal, SetSqlDescNameNonNulTerminatedSlice) {
  DescriptorHandle handle(DescriptorType::kIPD);
  std::vector<SQLCHAR> non_nul = {'c', 'o', 'l', '_', '1'};

  auto status =
      SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME, non_nul.data(), 5);
  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("col_1", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_NAMED, handle.GetDescriptorRecord(1).unnamed);

  SQLCHAR embedded[] = {'a', 'b', '\0', 'c', 'd'};
  status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NAME, embedded, 5);
  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("ab", handle.GetDescriptorRecord(1).name);
}

TEST(SQLSetDescFieldW, HonorsByteLengthZeroNullAndRejectsNegativeLength) {
  DescriptorHandle handle(DescriptorType::kIPD);
  size_t const wire_sz =
      google::cloud::odbc_bq_driver_internal::WireWcharSize();

  // Explicit byte length on a non-NUL-terminated wide slice (including a
  // multi-byte UTF-8 character) slices to the exact code-unit count and passes
  // the converted UTF-8 byte length.
  std::vector<SQLWCHAR> non_nul = {'a', 'b', 'c', static_cast<SQLWCHAR>(0x00E9),
                                   'X', 'Y'};
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLSetDescFieldW(&handle, 1, SQL_DESC_NAME, non_nul.data(),
                               static_cast<SQLINTEGER>(4 * wire_sz)));
  EXPECT_EQ("abc\xC3\xA9", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_NAMED, handle.GetDescriptorRecord(1).unnamed);

  // SQL_NTS reads full NUL-terminated wide string.
  std::vector<SQLWCHAR> nts = {'p', 'a', 'r', 'a', 'm', 0};
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLSetDescFieldW(&handle, 1, SQL_DESC_NAME, nts.data(), SQL_NTS));
  EXPECT_EQ("param", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_NAMED, handle.GetDescriptorRecord(1).unnamed);

  // Null pointer clears an existing descriptor name.
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLSetDescFieldW(&handle, 1, SQL_DESC_NAME, nullptr, 0));
  EXPECT_EQ("", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_UNNAMED, handle.GetDescriptorRecord(1).unnamed);

  // Restore a non-empty name so zero length must clear it as well.
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLSetDescFieldW(&handle, 1, SQL_DESC_NAME, nts.data(), SQL_NTS));
  EXPECT_EQ("param", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_NAMED, handle.GetDescriptorRecord(1).unnamed);

  // Zero byte length produces empty unnamed descriptor without reading buffer.
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLSetDescFieldW(&handle, 1, SQL_DESC_NAME, non_nul.data(), 0));
  EXPECT_EQ("", handle.GetDescriptorRecord(1).name);
  EXPECT_EQ(SQL_UNNAMED, handle.GetDescriptorRecord(1).unnamed);

  // Negative length != SQL_NTS returns SQL_ERROR with HY090 diagnostic.
  EXPECT_EQ(SQL_ERROR,
            ::SQLSetDescFieldW(&handle, 1, SQL_DESC_NAME, non_nul.data(), -5));
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescNumPrecRadix) {
  DescriptorHandle handle;
  int radix = 0;

  auto* ptr_radix = ToSqlPointer(radix);
  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NUM_PREC_RADIX,
                                        ptr_radix, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ(radix, handle.GetDescriptorRecord(1).num_prec_radix);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescNumPrecRadixWrongvalue) {
  DescriptorHandle handle;
  int radix = 1;

  auto* ptr_radix = ToSqlPointer(radix);
  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_NUM_PREC_RADIX,
                                        ptr_radix, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY092(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescParameterType) {
  DescriptorHandle handle(DescriptorType::kIPD);
  int type = SQL_PARAM_OUTPUT;

  auto* ptr_type = ToSqlPointer(type);
  auto status =
      SQLSetDescFieldInternal(&handle, 1, SQL_DESC_PARAMETER_TYPE, ptr_type, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ(type, handle.GetDescriptorRecord(1).parameter_type);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescParameterTypeWrongvalue) {
  DescriptorHandle handle(DescriptorType::kIPD);
  int type = 222;

  auto* ptr_type = ToSqlPointer(type);
  auto status =
      SQLSetDescFieldInternal(&handle, 1, SQL_DESC_PARAMETER_TYPE, ptr_type, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY105(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescUnnamed) {
  DescriptorHandle handle(DescriptorType::kIPD);
  int val = SQL_UNNAMED;

  auto* ptr_val = ToSqlPointer(val);
  auto status =
      SQLSetDescFieldInternal(&handle, 1, SQL_DESC_UNNAMED, ptr_val, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ(val, handle.GetDescriptorRecord(1).unnamed);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescUnnamedWrongvalue) {
  DescriptorHandle handle(DescriptorType::kIPD);
  int val = SQL_NAMED;

  auto* ptr_val = ToSqlPointer(val);
  auto status =
      SQLSetDescFieldInternal(&handle, 1, SQL_DESC_UNNAMED, ptr_val, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY091(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescType) {
  DescriptorHandle handle;
  int val = SQL_C_NUMERIC;

  auto* ptr_val = ToSqlPointer(val);
  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_TYPE, ptr_val, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ(val, handle.GetDescriptorRecord(1).type);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescTypeWrongvalue) {
  DescriptorHandle handle;
  int val = SQL_FLOAT;

  auto* ptr_val = ToSqlPointer(val);
  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_TYPE, ptr_val, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY021(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescConciseType) {
  DescriptorHandle handle;
  int val = SQL_C_NUMERIC;

  auto* ptr_val = ToSqlPointer(val);
  auto status =
      SQLSetDescFieldInternal(&handle, 1, SQL_DESC_CONCISE_TYPE, ptr_val, 0);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ(val, handle.GetDescriptorRecord(1).type);
}

TEST(SQLSetDescFieldInternal, FailsSqlDescConciseTypeWrongvalue) {
  DescriptorHandle handle;
  int val = SQL_FLOAT;

  auto* ptr_val = ToSqlPointer(val);
  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_TYPE, ptr_val, 0);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY021(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, SetSqlDescDataPtr) {
  DescriptorHandle handle;
  int val = 0;

  auto status = SQLSetDescFieldInternal(&handle, 1, SQL_DESC_DATA_PTR, &val,
                                        SQL_IS_POINTER);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_TRUE(handle.HasDescriptorRecord(1));
  EXPECT_EQ(&val, handle.GetDescriptorRecord(1).data_ptr);
}

TEST(SQLGetDescFieldInternal, FailsInvalidhandle) {
  EnvironmentHandle handle;
  SQLPOINTER buff = nullptr;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_ARRAY_SIZE, buff,
                                        0, nullptr);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLGetDescFieldInternal,
     FailsInvalidfieldidentifierApplicationdescriptor) {
  DescriptorHandle handle;
  SQLPOINTER buff = nullptr;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_ROWS_PROCESSED_PTR,
                                        buff, 0, nullptr);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY091(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescFieldInternal, FailsInvalidfieldidentifierIrd) {
  DescriptorHandle handle(DescriptorType::kIRD);
  SQLPOINTER buff = nullptr;

  auto status =
      SQLGetDescFieldInternal(&handle, 0, SQL_DESC_BIND_TYPE, buff, 0, nullptr);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY091(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescFieldInternal, FailsInvalidfieldidentifierIpd) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLPOINTER buff = nullptr;

  auto status =
      SQLGetDescFieldInternal(&handle, 0, SQL_DESC_BIND_TYPE, buff, 0, nullptr);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY091(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescFieldInternal, GetSqlDescAllocType) {
  DescriptorHandle handle = CreateExplicitDescriptor();
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_ALLOC_TYPE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(handle.GetHeaderRecord().GetAllocType(), out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescArraySize) {
  DescriptorHandle handle;
  handle.GetHeaderRecord().array_size = 15;
  SQLULEN out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_ARRAY_SIZE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(15, out_buf);
  EXPECT_EQ(sizeof(SQLULEN), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescArrayStatusPtr) {
  DescriptorHandle handle;
  SQLUSMALLINT array_status_ptr[] = {1, 2, 3};
  handle.GetHeaderRecord().array_status_ptr = array_status_ptr;
  SQLUSMALLINT* out_buf;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_ARRAY_STATUS_PTR,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(array_status_ptr, out_buf);
  EXPECT_EQ(1, out_buf[0]);
  EXPECT_EQ(2, out_buf[1]);
  EXPECT_EQ(3, out_buf[2]);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescBindOffsetPtr) {
  DescriptorHandle handle;
  SQLLEN bind_offset_ptr[] = {1, 2, 3};
  handle.GetHeaderRecord().bind_offset_ptr = bind_offset_ptr;
  SQLLEN* out_buf;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_BIND_OFFSET_PTR,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(bind_offset_ptr, out_buf);
  EXPECT_EQ(1, out_buf[0]);
  EXPECT_EQ(2, out_buf[1]);
  EXPECT_EQ(3, out_buf[2]);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescBindType) {
  DescriptorHandle handle;
  handle.GetHeaderRecord().bind_type = 42;
  SQLINTEGER out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_BIND_TYPE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLINTEGER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescCount) {
  DescriptorHandle handle;
  handle.GetHeaderRecord().count = 42;
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_COUNT, &out_buf, 0,
                                        &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, FailStatementisnotpreparedIrd) {
  StatementHandle stmt_handle;
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  SQLULEN* out_buf;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_CASE_SENSITIVE,
                                        &out_buf, 0, nullptr);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY007(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescFieldInternal, GetSqlDescRowsProcessedPtr) {
  DescriptorHandle handle(DescriptorType::kIPD);
  SQLULEN rows_processed_ptr[] = {1, 2, 3};
  handle.GetHeaderRecord().rows_processed_ptr = rows_processed_ptr;
  SQLULEN* out_buf;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 0, SQL_DESC_ROWS_PROCESSED_PTR,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(rows_processed_ptr, out_buf);
  EXPECT_EQ(1, out_buf[0]);
  EXPECT_EQ(2, out_buf[1]);
  EXPECT_EQ(3, out_buf[2]);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, FailsRecnumbernegative) {
  DescriptorHandle handle;
  SQLINTEGER* out_buf;
  SQLSMALLINT rec_number = -5;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_CONCISE_TYPE, &out_buf, 0, nullptr);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescFieldInternal, SucceedNodataBigrecnumber) {
  DescriptorHandle handle;
  SQLINTEGER* out_buf;
  SQLSMALLINT rec_number = 5;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_CONCISE_TYPE, &out_buf, 0, nullptr);

  EXPECT_EQ(SQL_NO_DATA, status);
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescFieldInternal, GetDefaultRecnumbernotexist) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.length = 42;
  handle.BindNewDescriptorRecord(3, descriptor_record);
  SQLULEN out_buf = 0;
  SQLSMALLINT rec_number = 1;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_LENGTH,
                                        &out_buf, 0, nullptr);

  EXPECT_EQ(SQL_SUCCESS, status);
  DescriptorRecord default_descriptor_record;
  EXPECT_EQ(default_descriptor_record.length, out_buf);
}

TEST(SQLGetDescFieldInternal, GetSqlDescAutoUniqueValue) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.auto_unique_value = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLINTEGER out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_AUTO_UNIQUE_VALUE, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLINTEGER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescBaseColumnName) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.base_column_name = "column";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR* out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_BASE_COLUMN_NAME, out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("column", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(6, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescBaseTableName) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.base_table_name = "table";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR* out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_BASE_TABLE_NAME, out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("table", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(5, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescCaseSensitive) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.case_sensitive = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLINTEGER out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_CASE_SENSITIVE, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLINTEGER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescCatalogName) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.catalog_name = "catalog";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR* out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_CATALOG_NAME, out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("catalog", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(7, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescConciseType) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.concise_type = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_CONCISE_TYPE, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescDataPtr) {
  DescriptorHandle handle;
  SQLINTEGER val = 5;
  DescriptorRecord descriptor_record;
  descriptor_record.data_ptr = &val;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLPOINTER out_buf;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_DATA_PTR,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(&val, out_buf);
  EXPECT_EQ(5, *reinterpret_cast<SQLINTEGER*>(out_buf));
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescDatetimeIntervalCode) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.datetime_interval_code = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number,
                                        SQL_DESC_DATETIME_INTERVAL_CODE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescDatetimeIntervalPrecision) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.datetime_interval_precision = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLINTEGER out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number,
                                        SQL_DESC_DATETIME_INTERVAL_PRECISION,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLINTEGER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescDisplaySize) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.display_size = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLLEN out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_DISPLAY_SIZE, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLLEN), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescFixedPrecScale) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.fixed_prec_scale = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_FIXED_PREC_SCALE, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescIndicatorPtr) {
  DescriptorHandle handle;
  SQLLEN val = 5;
  DescriptorRecord descriptor_record;
  descriptor_record.indicator_ptr = &val;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLLEN* out_buf = nullptr;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_INDICATOR_PTR, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(5, *out_buf);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescIndicatorPtrNullptr) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLLEN* out_buf = nullptr;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_INDICATOR_PTR, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(nullptr, out_buf);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescLabel) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.label = "label";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_LABEL,
                                        out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("label", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(5, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescLength) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.length = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLULEN out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_LENGTH,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLULEN), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescLiteralPrefix) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.literal_prefix = "prefix";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_LITERAL_PREFIX, out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("prefix", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(6, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescLiteralSuffix) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.literal_suffix = "suffix";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_LITERAL_SUFFIX, out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("suffix", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(6, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescLocalTypeName) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.local_type_name = "local name";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[11];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_LOCAL_TYPE_NAME, out_buf, 11, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("local name", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(10, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescName) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.name = "name";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_NAME,
                                        out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("name", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(4, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescNullable) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.nullable = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_NULLABLE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescNumPrecRadix) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.num_prec_radix = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLINTEGER out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_NUM_PREC_RADIX, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLINTEGER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescOctetLength) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.octet_length = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLLEN out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_OCTET_LENGTH, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLLEN), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescOctetLengthPtr) {
  DescriptorHandle handle;
  SQLLEN val = 5;
  DescriptorRecord descriptor_record;
  descriptor_record.octet_length_ptr = &val;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLLEN* out_buf = nullptr;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_OCTET_LENGTH_PTR, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(5, *out_buf);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescOctetLengthPtrNullptr) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLLEN* out_buf = nullptr;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_OCTET_LENGTH_PTR, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(nullptr, out_buf);
  EXPECT_EQ(sizeof(SQLPOINTER), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescParameterType) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.parameter_type = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_PARAMETER_TYPE, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescPrecision) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.precision = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_PRECISION,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescScale) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.scale = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_SCALE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescSchemaName) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.schema_name = "schema name";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[12];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_SCHEMA_NAME, out_buf, 12, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("schema name", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(11, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescSearchable) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.searchable = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_SEARCHABLE, &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescTableName) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.table_name = "table name";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[11];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(
      &handle, rec_number, SQL_DESC_TABLE_NAME, out_buf, 11, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("table name", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(10, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescType) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.type = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_TYPE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescTypeName) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.type_name = "type name";
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLCHAR out_buf[10];
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_TYPE_NAME,
                                        out_buf, 10, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("type name", std::string(reinterpret_cast<char*>(out_buf)));
  EXPECT_EQ(9, str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescUnnamed) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.unnamed = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_UNNAMED,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescUnsigned) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.sql_desc_unsigned = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_UNSIGNED,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLGetDescFieldInternal, GetSqlDescUpdatable) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.updatable = 42;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);
  SQLSMALLINT out_buf = 0;
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, rec_number, SQL_DESC_UPDATABLE,
                                        &out_buf, 0, &str_len);

  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(42, out_buf);
  EXPECT_EQ(sizeof(SQLSMALLINT), str_len);
}

TEST(SQLSetDescRecInternal, FailsInvalidhandle) {
  EnvironmentHandle handle;
  int data = 10;
  SQLLEN string_length_ptr = 0;
  SQLLEN indicator[3];

  auto status = SQLSetDescRecInternal(&handle, 0, 0, 0, 0, 0, 0, &data,
                                      &string_length_ptr, indicator);
  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLSetDescRecInternal, FailsRecnumbernegative) {
  DescriptorHandle handle;
  SQLSMALLINT rec_number = -5;
  int data = 10;
  SQLPOINTER data_ptr = &data;
  SQLLEN string_length_ptr = 0;
  SQLLEN indicator[3];

  auto status = SQLSetDescRecInternal(&handle, rec_number, 0, 0, 0, 0, 0,
                                      data_ptr, &string_length_ptr, indicator);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescRecInternal, Success) {
  DescriptorHandle handle;
  SQLSMALLINT type = SQL_DATETIME;
  SQLSMALLINT sub_type = SQL_CODE_DATE;
  SQLLEN length = 3;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  int data = 10;
  SQLLEN string_length = 0;
  SQLLEN indicator[3];

  auto status =
      SQLSetDescRecInternal(&handle, 1, type, sub_type, length, precision,
                            scale, &data, &string_length, indicator);
  EXPECT_EQ(SQL_SUCCESS, status);

  DescriptorRecord desc = handle.GetDescriptorRecord(1);
  EXPECT_EQ(type, desc.type);
  EXPECT_EQ(sub_type, desc.datetime_interval_code);
  EXPECT_EQ(length, desc.octet_length);
  EXPECT_EQ(precision, desc.precision);
  EXPECT_EQ(scale, desc.scale);
  EXPECT_EQ(&data, desc.data_ptr);
  EXPECT_EQ(&string_length, desc.octet_length_ptr);
  EXPECT_EQ(indicator, desc.indicator_ptr);
}

TEST(SQLSetDescRecInternal, DoNothingConcistencycheckfails) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  handle.BindNewDescriptorRecord(1, descriptor_record);
  SQLSMALLINT type = 555;
  SQLSMALLINT sub_type = 555;
  SQLLEN length = 3;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  int data = 10;
  SQLLEN string_length = 0;
  SQLLEN indicator[3];

  auto status =
      SQLSetDescRecInternal(&handle, 1, type, sub_type, length, precision,
                            scale, &data, &string_length, indicator);
  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY021(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  DescriptorRecord desc = handle.GetDescriptorRecord(1);
  EXPECT_EQ(descriptor_record.type, desc.type);
  EXPECT_EQ(descriptor_record.datetime_interval_code,
            desc.datetime_interval_code);
  EXPECT_EQ(descriptor_record.length, desc.octet_length);
  EXPECT_EQ(descriptor_record.precision, desc.precision);
  EXPECT_EQ(descriptor_record.scale, desc.scale);
  EXPECT_EQ(descriptor_record.data_ptr, desc.data_ptr);
  EXPECT_EQ(descriptor_record.octet_length_ptr, desc.octet_length_ptr);
  EXPECT_EQ(descriptor_record.indicator_ptr, desc.indicator_ptr);
}

TEST(SQLSetDescRecInternal, DoNotChangeExistingField) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.name = "test";
  handle.BindNewDescriptorRecord(1, descriptor_record);

  SQLSMALLINT type = SQL_DATETIME;
  SQLSMALLINT sub_type = SQL_CODE_DATE;
  SQLLEN length = 3;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  int data = 10;
  SQLLEN string_length = 0;
  SQLLEN indicator[3];

  auto status =
      SQLSetDescRecInternal(&handle, 1, type, sub_type, length, precision,
                            scale, &data, &string_length, indicator);
  EXPECT_EQ(SQL_SUCCESS, status);

  DescriptorRecord desc = handle.GetDescriptorRecord(1);
  EXPECT_EQ("test", desc.name);
}

TEST(SQLGetDescRecInternal, FailsInvalidhandle) {
  EnvironmentHandle handle;
  SQLCHAR name[10];
  SQLSMALLINT buffer_length = 10;
  SQLSMALLINT string_length = 0;
  SQLSMALLINT type = 0;
  SQLSMALLINT sub_type = 0;
  SQLLEN length = 0;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  SQLSMALLINT nullable = 0;

  auto status = SQLGetDescRecInternal(&handle, 1, name, buffer_length,
                                      &string_length, &type, &sub_type, &length,
                                      &precision, &scale, &nullable);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLGetDescRecInternal, FailsRecnumbernegative) {
  DescriptorHandle handle;
  SQLSMALLINT rec_number = -5;
  SQLCHAR name[10];
  SQLSMALLINT buffer_length = 10;
  SQLSMALLINT string_length = 0;
  SQLSMALLINT type = 0;
  SQLSMALLINT sub_type = 0;
  SQLLEN length = 0;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  SQLSMALLINT nullable = 0;

  auto status = SQLGetDescRecInternal(&handle, rec_number, name, buffer_length,
                                      &string_length, &type, &sub_type, &length,
                                      &precision, &scale, &nullable);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescRecInternal, SucceedNodataBigrecnumber) {
  DescriptorHandle handle;
  SQLSMALLINT rec_number = 5;
  SQLCHAR name[10];
  SQLSMALLINT buffer_length = 10;
  SQLSMALLINT string_length = 0;
  SQLSMALLINT type = 0;
  SQLSMALLINT sub_type = 0;
  SQLLEN length = 0;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  SQLSMALLINT nullable = 0;

  auto status = SQLGetDescRecInternal(&handle, rec_number, name, buffer_length,
                                      &string_length, &type, &sub_type, &length,
                                      &precision, &scale, &nullable);

  EXPECT_EQ(SQL_NO_DATA, status);
  EXPECT_EQ(SQLStates::k_07009(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescRecInternal, Success) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.name = "test";
  descriptor_record.type = SQL_INTEGER;
  descriptor_record.datetime_interval_code = 11;
  descriptor_record.octet_length = 12;
  descriptor_record.precision = 13;
  descriptor_record.scale = 14;
  descriptor_record.nullable = SQL_NO_NULLS;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);

  SQLCHAR name[10];
  SQLSMALLINT buffer_length = 10;
  SQLSMALLINT string_length = 0;
  SQLSMALLINT type = 0;
  SQLSMALLINT sub_type = 0;
  SQLLEN length = 0;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  SQLSMALLINT nullable = 0;

  auto status = SQLGetDescRecInternal(&handle, rec_number, name, buffer_length,
                                      &string_length, &type, &sub_type, &length,
                                      &precision, &scale, &nullable);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(descriptor_record.name, std::string(reinterpret_cast<char*>(name)));
  EXPECT_EQ(descriptor_record.name.size(), string_length);
  EXPECT_EQ(descriptor_record.type, type);
  EXPECT_EQ(descriptor_record.datetime_interval_code, sub_type);
  EXPECT_EQ(descriptor_record.octet_length, length);
  EXPECT_EQ(descriptor_record.precision, precision);
  EXPECT_EQ(descriptor_record.scale, scale);
  EXPECT_EQ(descriptor_record.nullable, nullable);
}

TEST(SQLGetDescRecInternal, GetDefaultRecnumbernotexist) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.length = 42;
  handle.BindNewDescriptorRecord(3, descriptor_record);

  SQLCHAR name[10];
  SQLSMALLINT buffer_length = 10;
  SQLSMALLINT string_length = 0;
  SQLSMALLINT type = 0;
  SQLSMALLINT sub_type = 0;
  SQLLEN length = 0;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  SQLSMALLINT nullable = 0;

  auto status = SQLGetDescRecInternal(&handle, 1, name, buffer_length,
                                      &string_length, &type, &sub_type, &length,
                                      &precision, &scale, &nullable);

  ASSERT_EQ(SQL_SUCCESS, status);
  DescriptorRecord default_descriptor_record;
  EXPECT_EQ(default_descriptor_record.name,
            std::string(reinterpret_cast<char*>(name)));
  EXPECT_EQ(default_descriptor_record.name.size(), string_length);
  EXPECT_EQ(default_descriptor_record.type, type);
  EXPECT_EQ(default_descriptor_record.datetime_interval_code, sub_type);
  EXPECT_EQ(default_descriptor_record.octet_length, length);
  EXPECT_EQ(default_descriptor_record.precision, precision);
  EXPECT_EQ(default_descriptor_record.scale, scale);
  EXPECT_EQ(descriptor_record.nullable, nullable);
}

TEST(SQLGetDescRecInternal, SuccessWithInfoBufferissmall) {
  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.name = "test";
  descriptor_record.type = SQL_INTEGER;
  descriptor_record.datetime_interval_code = 11;
  descriptor_record.octet_length = 12;
  descriptor_record.precision = 13;
  descriptor_record.scale = 14;
  descriptor_record.nullable = SQL_NO_NULLS;
  SQLSMALLINT rec_number = 1;
  handle.BindNewDescriptorRecord(rec_number, descriptor_record);

  SQLCHAR name[3];
  SQLSMALLINT buffer_length = 3;
  SQLSMALLINT string_length = 0;
  SQLSMALLINT type = 0;
  SQLSMALLINT sub_type = 0;
  SQLLEN length = 0;
  SQLSMALLINT precision = 0;
  SQLSMALLINT scale = 0;
  SQLSMALLINT nullable = 0;

  auto status = SQLGetDescRecInternal(&handle, rec_number, name, buffer_length,
                                      &string_length, &type, &sub_type, &length,
                                      &precision, &scale, &nullable);

  ASSERT_EQ(SQL_SUCCESS_WITH_INFO, status);
  EXPECT_EQ("te", std::string(reinterpret_cast<char*>(name)));
  EXPECT_EQ(static_cast<SQLSMALLINT>(descriptor_record.name.size()),
            string_length);
  EXPECT_EQ(descriptor_record.type, type);
  EXPECT_EQ(descriptor_record.datetime_interval_code, sub_type);
  EXPECT_EQ(descriptor_record.octet_length, length);
  EXPECT_EQ(descriptor_record.precision, precision);
  EXPECT_EQ(descriptor_record.scale, scale);
  EXPECT_EQ(descriptor_record.nullable, nullable);
}

TEST(SQLCopyDescInternal, CopyDescriptor) {
  DescriptorHandle src_handle = CreateExplicitDescriptor();
  src_handle.GetHeaderRecord().bind_type = 5;
  SQLLEN bind_offset = 3;
  src_handle.GetHeaderRecord().bind_offset_ptr = &bind_offset;
  DescriptorRecord descriptor_record;
  descriptor_record.octet_length = 6;
  descriptor_record.type = SQL_INTEGER;
  descriptor_record.concise_type = SQL_INTEGER;
  descriptor_record.precision = 1;
  src_handle.BindNewDescriptorRecord(3, descriptor_record);

  DescriptorHandle target_handle(DescriptorType::kApplication,
                                 SQL_DESC_ALLOC_AUTO);

  auto status = SQLCopyDescInternal(&src_handle, &target_handle);

  ASSERT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ(SQL_DESC_ALLOC_AUTO,
            target_handle.GetHeaderRecord().GetAllocType());
  EXPECT_EQ(src_handle.GetHeaderRecord().bind_type,
            target_handle.GetHeaderRecord().bind_type);
  EXPECT_EQ(src_handle.GetHeaderRecord().bind_offset_ptr,
            target_handle.GetHeaderRecord().bind_offset_ptr);
  DescriptorRecord target_descriptor_record =
      target_handle.GetDescriptorRecord(3);
  EXPECT_EQ(descriptor_record.octet_length,
            target_descriptor_record.octet_length);
  EXPECT_EQ(descriptor_record.type, target_descriptor_record.type);
  EXPECT_EQ(descriptor_record.concise_type,
            target_descriptor_record.concise_type);
  EXPECT_EQ(descriptor_record.precision, target_descriptor_record.precision);
}

TEST(SQLGetDescFieldW, LargeValueNullProbesNegativeWrapAndTruncation) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.name = std::string(5000, 'D');
  handle.BindNewDescriptorRecord(1, descriptor_record);

  size_t const wire_sz =
      google::cloud::odbc_bq_driver_internal::WireWcharSize();

  // 1. NULL output-buffer probes for both numeric (with SQL_IS_SMALLINT < 0)
  // and string fields
  SQLINTEGER str_len = 0;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetDescFieldW(&handle, 0, SQL_DESC_COUNT, nullptr,
                                            SQL_IS_SMALLINT, &str_len));
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLSMALLINT)), str_len);

  str_len = 0;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetDescFieldW(&handle, 1, SQL_DESC_NAME, nullptr,
                                            0, &str_len));
  EXPECT_EQ(static_cast<SQLINTEGER>(5000 * wire_sz), str_len);

  // 2. >4096-byte descriptor string succeeds without stack overflow
  std::vector<SQLWCHAR> large_buf(6000, static_cast<SQLWCHAR>(0x7F));
  str_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS,
      ::SQLGetDescFieldW(&handle, 1, SQL_DESC_NAME, large_buf.data(),
                         static_cast<SQLINTEGER>(6000 * wire_sz), &str_len));
  EXPECT_EQ(static_cast<SQLINTEGER>(5000 * wire_sz), str_len);
  EXPECT_EQ(std::wstring(5000, L'D'),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                large_buf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), large_buf[5000]);

  // 3. Truncation NUL-terminates and returns 01004 with untruncated byte length
  std::vector<SQLWCHAR> small_buf(5, static_cast<SQLWCHAR>(0x7F));
  str_len = 0;
  ASSERT_EQ(SQL_SUCCESS_WITH_INFO,
            ::SQLGetDescFieldW(&handle, 1, SQL_DESC_NAME, small_buf.data(),
                               static_cast<SQLINTEGER>(4 * wire_sz), &str_len));
  EXPECT_EQ(static_cast<SQLINTEGER>(5000 * wire_sz), str_len);
  EXPECT_EQ(std::wstring(3, L'D'),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                small_buf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), small_buf[3]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x7F), small_buf[4]);
  EXPECT_EQ(SQLStates::k_01004(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // 4. Negative 32-bit BufferLength with positive low 16 bits (-65530 -> +6)
  // must fail with HY090 on both narrow and wide paths
  EXPECT_EQ(SQL_ERROR, ::SQLGetDescFieldW(&handle, 1, SQL_DESC_NAME,
                                          small_buf.data(), -65530, &str_len));
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  SQLCHAR narrow_buf[16] = {0};
  EXPECT_EQ(SQL_ERROR, SQLGetDescFieldInternal(&handle, 1, SQL_DESC_NAME,
                                               narrow_buf, -65530, &str_len));
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLGetDescRecW, LargeNameNullProbeAndTruncation) {
  DescriptorHandle handle(DescriptorType::kIPD);
  DescriptorRecord descriptor_record;
  descriptor_record.name = std::string(5000, 'R');
  descriptor_record.type = SQL_VARCHAR;
  handle.BindNewDescriptorRecord(1, descriptor_record);

  // 1. NULL name probe
  SQLSMALLINT name_len = 0;
  SQLSMALLINT desc_type = 0;
  ASSERT_EQ(SQL_SUCCESS,
            ::SQLGetDescRecW(&handle, 1, nullptr, 0, &name_len, &desc_type,
                             nullptr, nullptr, nullptr, nullptr, nullptr));
  EXPECT_EQ(5000, name_len);
  EXPECT_EQ(SQL_VARCHAR, desc_type);

  // 2. >4096-byte name succeeds without stack overflow
  std::vector<SQLWCHAR> large_buf(6000, static_cast<SQLWCHAR>(0x7F));
  name_len = 0;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetDescRecW(&handle, 1, large_buf.data(), 6000,
                                          &name_len, nullptr, nullptr, nullptr,
                                          nullptr, nullptr, nullptr));
  EXPECT_EQ(5000, name_len);
  EXPECT_EQ(std::wstring(5000, L'R'),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                large_buf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), large_buf[5000]);

  // 3. Truncation NUL-terminates and returns 01004
  std::vector<SQLWCHAR> small_buf(5, static_cast<SQLWCHAR>(0x7F));
  name_len = 0;
  ASSERT_EQ(
      SQL_SUCCESS_WITH_INFO,
      ::SQLGetDescRecW(&handle, 1, small_buf.data(), 4, &name_len, nullptr,
                       nullptr, nullptr, nullptr, nullptr, nullptr));
  EXPECT_EQ(5000, name_len);
  EXPECT_EQ(std::wstring(3, L'R'),
            google::cloud::odbc_bq_driver_internal::SQLWcharToWstring(
                small_buf.data()));
  EXPECT_EQ(static_cast<SQLWCHAR>(0), small_buf[3]);
  EXPECT_EQ(static_cast<SQLWCHAR>(0x7F), small_buf[4]);
  EXPECT_EQ(SQLStates::k_01004(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);

  // 4. Negative BufferLength returns HY090
  EXPECT_EQ(SQL_ERROR, ::SQLGetDescRecW(&handle, 1, small_buf.data(), -1,
                                        &name_len, nullptr, nullptr, nullptr,
                                        nullptr, nullptr, nullptr));
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLSetDescFieldInternal, FailsInvalidhandleSource) {
  EnvironmentHandle src_handle;
  DescriptorHandle target_handle(DescriptorType::kApplication,
                                 SQL_DESC_ALLOC_AUTO);

  auto status = SQLCopyDescInternal(&src_handle, &target_handle);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLSetDescFieldInternal, FailsInvalidhandleTarget) {
  DescriptorHandle src_handle = CreateExplicitDescriptor();
  EnvironmentHandle target_handle;

  auto status = SQLCopyDescInternal(&src_handle, &target_handle);

  EXPECT_EQ(SQL_INVALID_HANDLE, status);
}

TEST(SQLSetDescFieldInternal, FailsInvalidhandletargettypeIrd) {
  DescriptorHandle src_handle = CreateExplicitDescriptor();
  DescriptorHandle target_handle(DescriptorType::kIRD, SQL_DESC_ALLOC_AUTO);

  auto status = SQLCopyDescInternal(&src_handle, &target_handle);

  EXPECT_EQ(SQL_ERROR, status);
  EXPECT_EQ(SQLStates::k_HY016(),
            target_handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
}

TEST(SQLCopyDescInternal, FailsInconsistentdescriptor) {
  DescriptorHandle src_handle = CreateExplicitDescriptor();
  DescriptorRecord descriptor_record_1;
  descriptor_record_1.type = SQL_INTEGER;
  descriptor_record_1.concise_type = SQL_CHAR;
  src_handle.BindNewDescriptorRecord(1, descriptor_record_1);
  DescriptorRecord descriptor_record_3;
  descriptor_record_3.type = SQL_INTEGER;
  descriptor_record_3.concise_type = SQL_CHAR;
  int data = 0;
  descriptor_record_3.data_ptr = &data;
  src_handle.BindNewDescriptorRecord(3, descriptor_record_3);
  DescriptorRecord descriptor_record_5;
  src_handle.BindNewDescriptorRecord(5, descriptor_record_5);

  DescriptorHandle target_handle(DescriptorType::kApplication,
                                 SQL_DESC_ALLOC_AUTO);

  auto status = SQLCopyDescInternal(&src_handle, &target_handle);

  ASSERT_EQ(SQL_ERROR, status);
  DescriptorRecord target_descriptor_record_1 =
      target_handle.GetDescriptorRecord(1);
  EXPECT_EQ(descriptor_record_1.type, target_descriptor_record_1.type);
  EXPECT_EQ(descriptor_record_1.concise_type,
            target_descriptor_record_1.concise_type);
  DescriptorRecord target_descriptor_record =
      target_handle.GetDescriptorRecord(3);
  EXPECT_EQ(descriptor_record_3.type, target_descriptor_record.type);
  EXPECT_EQ(descriptor_record_3.concise_type,
            target_descriptor_record.concise_type);
  EXPECT_EQ(nullptr, target_descriptor_record.data_ptr);
  EXPECT_FALSE(target_handle.HasDescriptorRecord(5));
}

TEST(SQLGetDescFieldInternal, WritesFullWidthStringLengthPtr) {
  constexpr SQLINTEGER kLenSentinel = 0x7FFF0000;

  // Application descriptor: integer header, integer record, and pointer fields.
  DescriptorHandle app_handle;
  SQLUSMALLINT array_status[] = {SQL_ROW_SUCCESS};
  app_handle.GetHeaderRecord().array_status_ptr = array_status;
  app_handle.GetHeaderRecord().array_size = 7;
  app_handle.GetHeaderRecord().bind_type = SQL_BIND_BY_COLUMN;
  SQLINTEGER data_val = 99;
  DescriptorRecord app_record;
  app_record.type = SQL_C_SLONG;
  app_record.num_prec_radix = 10;
  app_record.octet_length = 4;
  app_record.data_ptr = &data_val;
  app_handle.BindNewDescriptorRecord(1, app_record);

  SQLSMALLINT count_out = 0;
  SQLINTEGER str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS, SQLGetDescFieldInternal(&app_handle, 0, SQL_DESC_COUNT,
                                                 &count_out, 0, &str_len));
  EXPECT_EQ(1, count_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLSMALLINT)), str_len);

  SQLINTEGER bind_type_out = 0;
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDescFieldInternal(&app_handle, 0, SQL_DESC_BIND_TYPE,
                                    &bind_type_out, 0, &str_len));
  EXPECT_EQ(SQL_BIND_BY_COLUMN, bind_type_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLINTEGER)), str_len);

  SQLULEN array_size_out = 0;
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDescFieldInternal(&app_handle, 0, SQL_DESC_ARRAY_SIZE,
                                    &array_size_out, 0, &str_len));
  EXPECT_EQ(7U, array_size_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLULEN)), str_len);

  SQLSMALLINT type_out = 0;
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetDescField(&app_handle, 1, SQL_DESC_TYPE,
                                           &type_out, 0, &str_len));
  EXPECT_EQ(SQL_C_SLONG, type_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLSMALLINT)), str_len);

  SQLINTEGER radix_out = 0;
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDescFieldInternal(&app_handle, 1, SQL_DESC_NUM_PREC_RADIX,
                                    &radix_out, 0, &str_len));
  EXPECT_EQ(10, radix_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLINTEGER)), str_len);

  SQLLEN octet_len_out = 0;
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDescFieldInternal(&app_handle, 1, SQL_DESC_OCTET_LENGTH,
                                    &octet_len_out, 0, &str_len));
  EXPECT_EQ(4, octet_len_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLLEN)), str_len);

  SQLUSMALLINT* status_ptr_out = nullptr;
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDescFieldInternal(&app_handle, 0, SQL_DESC_ARRAY_STATUS_PTR,
                                    static_cast<SQLPOINTER>(&status_ptr_out), 0,
                                    &str_len));
  EXPECT_EQ(array_status, status_ptr_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLPOINTER)), str_len);

  SQLPOINTER data_ptr_out = nullptr;
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDescFieldInternal(&app_handle, 1, SQL_DESC_DATA_PTR,
                                    static_cast<SQLPOINTER>(&data_ptr_out), 0,
                                    &str_len));
  EXPECT_EQ(&data_val, data_ptr_out);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLPOINTER)), str_len);

  // String field on IPD.
  DescriptorHandle ipd_handle(DescriptorType::kIPD);
  DescriptorRecord ipd_record;
  ipd_record.name = "col_alpha";
  ipd_handle.BindNewDescriptorRecord(1, ipd_record);

  char name_buf[32] = {};
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS,
            SQLGetDescFieldInternal(&ipd_handle, 1, SQL_DESC_NAME, name_buf,
                                    static_cast<SQLINTEGER>(sizeof(name_buf)),
                                    &str_len));
  EXPECT_EQ("col_alpha", std::string(name_buf));
  EXPECT_EQ(9, str_len);
}

TEST(SQLGetDescFieldInternal, SmallIntFieldWritesOnlyTwoBytes) {
  constexpr SQLSMALLINT kGuard = 0x5A5A;
  constexpr SQLINTEGER kLenSentinel = 0x7FFF0000;

  DescriptorHandle handle;
  DescriptorRecord descriptor_record;
  descriptor_record.type = SQL_C_CHAR;
  descriptor_record.concise_type = SQL_C_CHAR;
  descriptor_record.precision = 18;
  handle.BindNewDescriptorRecord(1, descriptor_record);

  // Record field via public SQLGetDescField.
  std::array<SQLSMALLINT, 4> guarded = {0, kGuard, kGuard, kGuard};
  SQLINTEGER str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS, ::SQLGetDescField(&handle, 1, SQL_DESC_TYPE,
                                           guarded.data(), 0, &str_len));
  EXPECT_EQ(SQL_C_CHAR, guarded[0]);
  EXPECT_EQ(kGuard, guarded[1]);
  EXPECT_EQ(kGuard, guarded[2]);
  EXPECT_EQ(kGuard, guarded[3]);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLSMALLINT)), str_len);

  // Header SQLSMALLINT field via SQLGetDescFieldInternal.
  guarded = {0, kGuard, kGuard, kGuard};
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS, SQLGetDescFieldInternal(&handle, 0, SQL_DESC_COUNT,
                                                 guarded.data(), 0, &str_len));
  EXPECT_EQ(1, guarded[0]);
  EXPECT_EQ(kGuard, guarded[1]);
  EXPECT_EQ(kGuard, guarded[2]);
  EXPECT_EQ(kGuard, guarded[3]);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLSMALLINT)), str_len);

  // Record SQLSMALLINT field SQL_DESC_PRECISION.
  guarded = {0, kGuard, kGuard, kGuard};
  str_len = kLenSentinel;
  ASSERT_EQ(SQL_SUCCESS, SQLGetDescFieldInternal(&handle, 1, SQL_DESC_PRECISION,
                                                 guarded.data(), 0, &str_len));
  EXPECT_EQ(18, guarded[0]);
  EXPECT_EQ(kGuard, guarded[1]);
  EXPECT_EQ(kGuard, guarded[2]);
  EXPECT_EQ(kGuard, guarded[3]);
  EXPECT_EQ(static_cast<SQLINTEGER>(sizeof(SQLSMALLINT)), str_len);
}

TEST(SQLGetDescFieldInternal,
     NegativeBufferLengthReturnsHy090WithoutModifyingBuffer) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.label = "column_label";
  handle.BindNewDescriptorRecord(1, descriptor_record);

  // -60536 has low 16 bits equal to +5000 (0xFFFF1388).
  constexpr SQLINTEGER kNegativeWrapLen = -60536;
  std::vector<char> buf(64, 'Z');
  SQLINTEGER str_len = 0;

  auto status = SQLGetDescFieldInternal(&handle, 1, SQL_DESC_LABEL, buf.data(),
                                        kNegativeWrapLen, &str_len);
  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(std::string(64, 'Z'), std::string(buf.data(), buf.size()));

  status = ::SQLGetDescField(&handle, 1, SQL_DESC_LABEL, buf.data(),
                             kNegativeWrapLen, &str_len);
  EXPECT_EQ(SQL_ERROR, status);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(SQLStates::k_HY090(),
            handle.GetDiagnostics().GetStatusRecords()[0].sql_state);
  EXPECT_EQ(std::string(64, 'Z'), std::string(buf.data(), buf.size()));
}

TEST(SQLGetDescFieldInternal, BufferLength65536Succeeds) {
  StatementHandle stmt_handle;
  stmt_handle.SetStmtState(StmtStates::kStatementPrepared);
  DescriptorHandle handle(DescriptorType::kIRD);
  handle.GetAssociatedStatementHandles().emplace(&stmt_handle,
                                                 DescriptorType::kIRD);
  DescriptorRecord descriptor_record;
  descriptor_record.label = "column_label";
  handle.BindNewDescriptorRecord(1, descriptor_record);

  // 65536 has low 16 bits equal to 0 (0x00010000).
  constexpr SQLINTEGER kLargeBufferLen = 65536;
  std::vector<char> buf(static_cast<size_t>(kLargeBufferLen), 'Z');
  SQLINTEGER str_len = 0x7FFF0000;

  auto status = SQLGetDescFieldInternal(&handle, 1, SQL_DESC_LABEL, buf.data(),
                                        kLargeBufferLen, &str_len);
  EXPECT_EQ(SQL_SUCCESS, status);
  EXPECT_EQ("column_label", std::string(buf.data()));
  EXPECT_EQ(12, str_len);
}

TEST(GetDescField, WidensNonIrdNumericFieldsWhenIsTypeSqllenTrue) {
  constexpr auto kSentinel = static_cast<SQLLEN>(0xDEADBEEFCAFEBABEULL);

  DescriptorHandle app_handle;
  app_handle.GetHeaderRecord().array_size = 11;
  app_handle.GetHeaderRecord().bind_type = 32;

  SQLLEN out_val = kSentinel;
  auto res = GetDescField(&app_handle, 0, SQL_DESC_ARRAY_SIZE, &out_val, 0,
                          nullptr, /*is_type_sqllen=*/true);
  ASSERT_TRUE(res.Ok());
  EXPECT_EQ(SQL_SUCCESS, *res);
  EXPECT_EQ(11, out_val);

  out_val = kSentinel;
  res = GetDescField(&app_handle, 0, SQL_DESC_BIND_TYPE, &out_val, 0, nullptr,
                     /*is_type_sqllen=*/true);
  ASSERT_TRUE(res.Ok());
  EXPECT_EQ(SQL_SUCCESS, *res);
  EXPECT_EQ(32, out_val);

  DescriptorHandle ipd_handle(DescriptorType::kIPD);
  DescriptorRecord ipd_record;
  ipd_record.parameter_type = SQL_PARAM_INPUT_OUTPUT;
  ipd_handle.BindNewDescriptorRecord(1, ipd_record);

  out_val = kSentinel;
  res = GetDescField(&ipd_handle, 1, SQL_DESC_PARAMETER_TYPE, &out_val, 0,
                     nullptr, /*is_type_sqllen=*/true);
  ASSERT_TRUE(res.Ok());
  EXPECT_EQ(SQL_SUCCESS, *res);
  EXPECT_EQ(SQL_PARAM_INPUT_OUTPUT, out_val);
}

}  // namespace google::cloud::odbc_bq_driver
