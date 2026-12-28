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

#include "google/cloud/odbc/bq_driver/internal/odbc_sql_bulk_operations.h"
#include "google/cloud/odbc/bq_driver/odbc_sql_requests.h"
#include "google/cloud/odbc/testing/bq_driver_utils/handles.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include <gtest/gtest.h>

namespace google::cloud::odbc_bq_driver_internal {
namespace {

using ::google::cloud::odbc_bq_driver::SQLBulkOperationsInternal;
using ::google::cloud::odbc_internal::SQLStates;
using ::google::cloud::odbc_testing_bq_driver_utils::CreateConnectionHandle;
using ::google::cloud::odbc_testing_bq_driver_utils::CreateStmtHandleWithState;

// ---------------------------------------------------------------------------
// 1. Table Reference Parsing Tests
// ---------------------------------------------------------------------------

TEST(ParseTableReferenceTest, ThreePartNameWithBackticks) {
  std::string catalog, schema, table;
  ParseTableReferenceFromQuery(
      "SELECT id, name FROM `my-project.my_dataset.my_table` WHERE 1=0",
      catalog, schema, table);
  EXPECT_EQ(catalog, "my-project");
  EXPECT_EQ(schema, "my_dataset");
  EXPECT_EQ(table, "my_table");
}

TEST(ParseTableReferenceTest, TwoPartName) {
  std::string catalog, schema, table;
  ParseTableReferenceFromQuery("SELECT a, b, c FROM dataset_123.tbl_456",
                              catalog, schema, table);
  EXPECT_TRUE(catalog.empty());
  EXPECT_EQ(schema, "dataset_123");
  EXPECT_EQ(table, "tbl_456");
}

TEST(ParseTableReferenceTest, OnePartName) {
  std::string catalog, schema, table;
  ParseTableReferenceFromQuery("SELECT * FROM simple_table WHERE x > 5",
                              catalog, schema, table);
  EXPECT_TRUE(catalog.empty());
  EXPECT_TRUE(schema.empty());
  EXPECT_EQ(table, "simple_table");
}

TEST(ParseTableReferenceTest, CaseInsensitiveFrom) {
  std::string catalog, schema, table;
  ParseTableReferenceFromQuery("select col1 from `proj.ds.tbl`", catalog,
                              schema, table);
  EXPECT_EQ(catalog, "proj");
  EXPECT_EQ(schema, "ds");
  EXPECT_EQ(table, "tbl");
}

TEST(ParseTableReferenceTest, PreservesExistingMetadata) {
  std::string catalog = "existing_project";
  std::string schema = "existing_dataset";
  std::string table;
  ParseTableReferenceFromQuery("SELECT col FROM my_table", catalog, schema,
                              table);
  EXPECT_EQ(catalog, "existing_project");
  EXPECT_EQ(schema, "existing_dataset");
  EXPECT_EQ(table, "my_table");
}

// ---------------------------------------------------------------------------
// 2. Precondition & Sequence Error (HY010) Tests
// ---------------------------------------------------------------------------

TEST(SQLAddInternalPreconditionTest, StillExecutingReturnsHY010) {
  auto handle = CreateStmtHandleWithState(StmtStates::kStatementStillExecuting);
  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY010());
}

TEST(SQLAddInternalPreconditionTest, AsyncExecuteReturnsHY010) {
  auto handle = CreateStmtHandleWithState(StmtStates::kStatementAsyncExecute);
  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY010());
}

TEST(SQLAddInternalPreconditionTest, AsyncPrepareReturnsHY010) {
  auto handle = CreateStmtHandleWithState(StmtStates::kStatementAsyncPrepare);
  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY010());
}

TEST(SQLAddInternalPreconditionTest, PutDataPendingReturnsHY010) {
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  handle.SetIsPartialPutdataCalled(true);
  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY010());
}

TEST(SQLAddInternalPreconditionTest, NotExecutedWithRsReturnsHY010) {
  auto handle = CreateStmtHandleWithState(StmtStates::kStatementPrepared);
  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY010());
}

TEST(SQLAddInternalPreconditionTest, EmptyIrdReturnsHY010) {
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  // IRD count defaults to 0
  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY010());
}

// ---------------------------------------------------------------------------
// 3. Descriptor Validation Tests
// ---------------------------------------------------------------------------

TEST(SQLAddInternalDescriptorTest, BoundColumnExceedsIrdCountReturns07009) {
  auto conn = CreateConnectionHandle(true);
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  handle.SetConnectionHandle(&conn);

  // Set up IRD with 1 column
  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  DescriptorRecord ird_rec;
  ird_rec.SetName("col1", 4);
  ird_rec.SetConciseType(SQL_INTEGER, DescriptorType::kIRD);
  ird.BindNewDescriptorRecord(1, ird_rec);

  // Set up ARD with column 2 (exceeds IRD count of 1)
  DescriptorHandle& ard = handle.GetDescriptorHandle(DescriptorType::kARD);
  DescriptorRecord ard_rec;
  SQLINTEGER val = 42;
  ard_rec.data_ptr = &val;
  ard_rec.octet_length = sizeof(val);
  ard_rec.SetConciseType(SQL_C_SLONG, DescriptorType::kARD);
  ard.BindNewDescriptorRecord(2, ard_rec);

  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_07009());
}

TEST(SQLAddInternalDescriptorTest, NoBoundColumnsReturnsHY000) {
  auto conn = CreateConnectionHandle(true);
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  handle.SetConnectionHandle(&conn);

  // Set up IRD with 1 column
  DescriptorHandle& ird = handle.GetDescriptorHandle(DescriptorType::kIRD);
  DescriptorRecord ird_rec;
  ird_rec.SetName("col1", 4);
  ird_rec.SetConciseType(SQL_INTEGER, DescriptorType::kIRD);
  ird.BindNewDescriptorRecord(1, ird_rec);

  // ARD has no records bound
  SQLRETURN rc = SQLAddInternal(handle);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY000());
}

// ---------------------------------------------------------------------------
// 4. Bookmark Operations Not Supported (HYC00) Tests
// ---------------------------------------------------------------------------

TEST(SQLBulkOperationsInternalTest, UpdateByBookmarkReturnsHYC00) {
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  SQLRETURN rc = SQLBulkOperationsInternal(&handle, SQL_UPDATE_BY_BOOKMARK);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HYC00());
}

TEST(SQLBulkOperationsInternalTest, DeleteByBookmarkReturnsHYC00) {
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  SQLRETURN rc = SQLBulkOperationsInternal(&handle, SQL_DELETE_BY_BOOKMARK);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HYC00());
}

TEST(SQLBulkOperationsInternalTest, FetchByBookmarkReturnsHYC00) {
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  SQLRETURN rc = SQLBulkOperationsInternal(&handle, SQL_FETCH_BY_BOOKMARK);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HYC00());
}

// ---------------------------------------------------------------------------
// 5. Invalid Operation Code (HY092) Tests
// ---------------------------------------------------------------------------

TEST(SQLBulkOperationsInternalTest, InvalidOperationCodeReturnsHY092) {
  auto handle =
      CreateStmtHandleWithState(StmtStates::kStatementExecutedWithRs);
  SQLRETURN rc = SQLBulkOperationsInternal(&handle, 999);
  EXPECT_EQ(rc, SQL_ERROR);
  ASSERT_FALSE(handle.GetDiagnostics().GetStatusRecords().empty());
  EXPECT_EQ(handle.GetDiagnostics().GetStatusRecords().front().sql_state,
            SQLStates::k_HY092());
}

}  // namespace
}  // namespace google::cloud::odbc_bq_driver_internal
