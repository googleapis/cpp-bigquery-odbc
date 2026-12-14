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
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include <gtest/gtest.h>
#include <cstddef>
#include <string>
#include <vector>

namespace google::cloud::odbc_bq_driver_internal {

using ::google::cloud::odbc_internal::SQLStates;

TEST(OdbcSqlPrivilegesTest, SchemaMapAndEmptyResultSet) {
  ASSERT_EQ(kTablePrivilegesMap.size(), 7U);
  EXPECT_EQ(kTablePrivilegesMap.at("TABLE_CAT").col_index, 0);
  EXPECT_EQ(kTablePrivilegesMap.at("TABLE_SCHEM").col_index, 1);
  EXPECT_EQ(kTablePrivilegesMap.at("TABLE_NAME").col_index, 2);
  EXPECT_EQ(kTablePrivilegesMap.at("GRANTOR").col_index, 3);
  EXPECT_EQ(kTablePrivilegesMap.at("GRANTEE").col_index, 4);
  EXPECT_EQ(kTablePrivilegesMap.at("PRIVILEGE").col_index, 5);
  EXPECT_EQ(kTablePrivilegesMap.at("IS_GRANTABLE").col_index, 6);

  ResultSet result_set = CreateEmptyTablePrivilegesResultSet();
  EXPECT_TRUE(result_set.rows.empty());
  ASSERT_EQ(result_set.row_schema.size(), 7U);
  for (std::size_t i = 0; i < result_set.row_schema.size(); ++i) {
    EXPECT_EQ(result_set.row_schema[i].col_index, static_cast<int>(i));
    EXPECT_EQ(result_set.row_schema[i].col_type, BQDataType::kString);
  }
}

TEST(OdbcSqlPrivilegesTest, CharLengthBoundaries) {
  std::string const max_catalog(kMaxCatalogNameLen, 'a');
  std::string const max_schema(kMaxSchemaNameLen, 'b');
  std::string const max_table(kMaxTableNameLen, 'c');

  auto ok_status = ValidateTablePrivilegesCharLengths(
      reinterpret_cast<SQLCHAR const*>(max_catalog.c_str()), SQL_NTS,
      reinterpret_cast<SQLCHAR const*>(max_schema.c_str()), SQL_NTS,
      reinterpret_cast<SQLCHAR const*>(max_table.c_str()), SQL_NTS);
  EXPECT_TRUE(ok_status.ok());

  // Explicit zero length must not scan non-null-terminated buffers.
  SQLCHAR const single_char = 'x';
  EXPECT_TRUE(ValidateTablePrivilegesCharLengths(&single_char, 0, &single_char,
                                                 0, &single_char, 0)
                  .ok());

  // Over-length catalog, schema, and table each return HY090.
  std::string const over_catalog(kMaxCatalogNameLen + 1, 'a');
  auto err_cat = ValidateTablePrivilegesCharLengths(
      reinterpret_cast<SQLCHAR const*>(over_catalog.c_str()), SQL_NTS, nullptr,
      0, nullptr, 0);
  EXPECT_FALSE(err_cat.ok());
  EXPECT_EQ(err_cat.sql_state, SQLStates::k_HY090());

  std::string const over_schema(kMaxSchemaNameLen + 1, 'b');
  auto err_schema = ValidateTablePrivilegesCharLengths(
      nullptr, 0, reinterpret_cast<SQLCHAR const*>(over_schema.c_str()),
      static_cast<SQLSMALLINT>(over_schema.size()), nullptr, 0);
  EXPECT_FALSE(err_schema.ok());
  EXPECT_EQ(err_schema.sql_state, SQLStates::k_HY090());

  std::string const over_table(kMaxTableNameLen + 1, 'c');
  auto err_table = ValidateTablePrivilegesCharLengths(
      nullptr, 0, nullptr, 0,
      reinterpret_cast<SQLCHAR const*>(over_table.c_str()), SQL_NTS);
  EXPECT_FALSE(err_table.ok());
  EXPECT_EQ(err_table.sql_state, SQLStates::k_HY090());
}

TEST(OdbcSqlPrivilegesTest, WideParametersValidationAndUnicodeCount) {
  auto const non_terminated = static_cast<SQLWCHAR>('x');
  EXPECT_TRUE(
      ValidateTablePrivilegesWideParameters(&non_terminated, 0, &non_terminated,
                                            0, &non_terminated, 0, SQL_TRUE)
          .ok());

  // 500 CJK code units encode to 1500 UTF-8 bytes (> 1024), but must be
  // validated against the 1024 SQLWCHAR character limit and succeed.
  std::vector<SQLWCHAR> cjk_name(500, static_cast<SQLWCHAR>(0x4E2D));
  cjk_name.push_back(0);
  EXPECT_TRUE(ValidateTablePrivilegesWideParameters(nullptr, 0, cjk_name.data(),
                                                    SQL_NTS, cjk_name.data(),
                                                    500, SQL_FALSE)
                  .ok());

  // Negative lengths other than SQL_NTS return HY090.
  auto neg_cat = ValidateTablePrivilegesWideParameters(
      &non_terminated, -7, nullptr, 0, nullptr, 0, SQL_FALSE);
  EXPECT_EQ(neg_cat.sql_state, SQLStates::k_HY090());

  auto neg_schema = ValidateTablePrivilegesWideParameters(
      nullptr, 0, &non_terminated, -7, nullptr, 0, SQL_FALSE);
  EXPECT_EQ(neg_schema.sql_state, SQLStates::k_HY090());

  auto neg_table = ValidateTablePrivilegesWideParameters(
      nullptr, 0, nullptr, 0, &non_terminated, -7, SQL_FALSE);
  EXPECT_EQ(neg_table.sql_state, SQLStates::k_HY090());

  // Null pointers under SQL_ATTR_METADATA_ID == SQL_TRUE return HY009.
  auto null_cat = ValidateTablePrivilegesWideParameters(
      nullptr, 0, &non_terminated, 0, &non_terminated, 0, SQL_TRUE);
  EXPECT_EQ(null_cat.sql_state, SQLStates::k_HY009());

  auto null_schema = ValidateTablePrivilegesWideParameters(
      &non_terminated, 0, nullptr, 0, &non_terminated, 0, SQL_TRUE);
  EXPECT_EQ(null_schema.sql_state, SQLStates::k_HY009());

  auto null_table = ValidateTablePrivilegesWideParameters(
      &non_terminated, 0, &non_terminated, 0, nullptr, 0, SQL_TRUE);
  EXPECT_EQ(null_table.sql_state, SQLStates::k_HY009());

  // Upper bounds in SQLWCHAR units return HY090 when exceeded.
  std::vector<SQLWCHAR> over_catalog(kMaxCatalogNameLen + 1,
                                     static_cast<SQLWCHAR>('a'));
  over_catalog.push_back(0);
  EXPECT_EQ(ValidateTablePrivilegesWideParameters(
                over_catalog.data(), SQL_NTS, nullptr, 0, nullptr, 0, SQL_FALSE)
                .sql_state,
            SQLStates::k_HY090());

  std::vector<SQLWCHAR> over_schema(kMaxSchemaNameLen + 1,
                                    static_cast<SQLWCHAR>('b'));
  EXPECT_EQ(
      ValidateTablePrivilegesWideParameters(
          nullptr, 0, over_schema.data(),
          static_cast<SQLSMALLINT>(over_schema.size()), nullptr, 0, SQL_FALSE)
          .sql_state,
      SQLStates::k_HY090());

  std::vector<SQLWCHAR> over_table(kMaxTableNameLen + 1,
                                   static_cast<SQLWCHAR>('c'));
  over_table.push_back(0);
  EXPECT_EQ(ValidateTablePrivilegesWideParameters(
                nullptr, 0, nullptr, 0, over_table.data(), SQL_NTS, SQL_FALSE)
                .sql_state,
            SQLStates::k_HY090());
}

}  // namespace google::cloud::odbc_bq_driver_internal
