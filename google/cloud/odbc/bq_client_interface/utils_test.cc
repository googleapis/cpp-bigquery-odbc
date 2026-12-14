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

#include "google/cloud/odbc/bq_client_interface/utils.h"
#include "google/cloud/bigquery/v2/minimal/internal/job_request.h"
#include "google/cloud/bigquery/v2/minimal/internal/job_response.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <string>

namespace google::cloud::odbc_bigquery_client_interface {
namespace {

TEST(ParsePartnerToken, ValidFull) {
  std::string raw = "(GPN:PartnerName;Environment)";
  auto result = ParsePartnerToken(raw);
  EXPECT_TRUE(result.Ok());
  EXPECT_EQ(*result, " (GPN:PartnerName; Environment)");
}

TEST(ParsePartnerToken, ValidShort) {
  std::string raw = "(GPN:PartnerName)";
  auto result = ParsePartnerToken(raw);
  EXPECT_TRUE(result.Ok());
  EXPECT_EQ(*result, " (GPN:PartnerName)");
}

TEST(ParsePartnerToken, ValidWithSpaces) {
  std::string raw = " ( GPN:PartnerName ; Environment ) ";
  auto result = ParsePartnerToken(raw);
  EXPECT_TRUE(result.Ok());
  EXPECT_EQ(*result, " (GPN:PartnerName; Environment)");
}

TEST(ParsePartnerToken, InvalidNoGpn) {
  std::string raw = "(PartnerName; Environment)";
  auto result = ParsePartnerToken(raw);
  EXPECT_FALSE(result.Ok());
}

TEST(ParsePartnerToken, Empty) {
  std::string raw;
  auto result = ParsePartnerToken(raw);
  EXPECT_TRUE(result.Ok());
  EXPECT_EQ(*result, "");
}

TEST(ParsePartnerToken, NoMatch) {
  std::string raw = "invalid";
  auto result = ParsePartnerToken(raw);
  EXPECT_FALSE(result.Ok());
}

using ::google::cloud::bigquery_v2_minimal_internal::ColumnData;
using ::google::cloud::bigquery_v2_minimal_internal::ErrorProto;
using ::google::cloud::bigquery_v2_minimal_internal::GetQueryResults;
using ::google::cloud::bigquery_v2_minimal_internal::PostQueryResults;
using ::google::cloud::bigquery_v2_minimal_internal::QueryParameter;
using ::google::cloud::bigquery_v2_minimal_internal::QueryRequest;
using ::google::cloud::bigquery_v2_minimal_internal::RowData;
using ::google::cloud::bigquery_v2_minimal_internal::TableFieldSchema;
using ::testing::HasSubstr;
using ::testing::Not;

TEST(LogRedaction, RedactJsonForLoggingRedactsRowsArrowAndParameters) {
  nlohmann::json payload = {
      {"jobReference",
       {{"projectId", "proj-1"}, {"jobId", "job-1"}, {"location", "US"}}},
      {"schema", {{"fields", {{{"name", "ssn"}, {"type", "STRING"}}}}}},
      {"errors", {{{"reason", "invalid"}, {"message", "bad input"}}}},
      {"statistics",
       {{"totalBytesProcessed", "4096"},
        {"query",
         {{"undeclaredQueryParameters",
           {{{"name", "u1"},
             {"parameterType", {{"type", "STRING"}}},
             {"parameterValue", {{"value", "undeclared-secret"}}}}}}}}}},
      {"queryParameters",
       {{{"name", "p1"},
         {"parameterType", {{"type", "STRING"}}},
         {"parameterValue",
          {{"value", "999-00-1234"},
           {"arrayValues", {{{"value", "arr-secret"}}}},
           {"structValues", {{"k", {{"value", "struct-secret"}}}}}}}}}},
      {"rows",
       {{{"f", {{{"v", "customer-row-1"}}}}},
        {{"f", {{{"v", "customer-row-2"}}}}}}},
      {"arrowRecordBatch",
       {{"serializedRecordBatch", "QUJDREVGRw=="}, {"rowCount", "2"}}}};

  RedactJsonForLogging(payload);

  EXPECT_EQ(payload["rows"], "<redacted (2 rows)>");
  EXPECT_EQ(payload["arrowRecordBatch"], "<redacted>");
  EXPECT_EQ(payload["queryParameters"][0]["name"], "p1");
  EXPECT_EQ(payload["queryParameters"][0]["parameterType"]["type"], "STRING");
  EXPECT_EQ(payload["queryParameters"][0]["parameterValue"], "<redacted>");
  EXPECT_EQ(payload["statistics"]["query"]["undeclaredQueryParameters"][0]
                   ["parameterValue"],
            "<redacted>");
  // Metadata is preserved.
  EXPECT_EQ(payload["jobReference"]["jobId"], "job-1");
  EXPECT_EQ(payload["statistics"]["totalBytesProcessed"], "4096");
  EXPECT_EQ(payload["schema"]["fields"][0]["name"], "ssn");
  EXPECT_EQ(payload["errors"][0]["reason"], "invalid");

  std::string const dumped = payload.dump();
  EXPECT_THAT(dumped, Not(HasSubstr("999-00-1234")));
  EXPECT_THAT(dumped, Not(HasSubstr("arr-secret")));
  EXPECT_THAT(dumped, Not(HasSubstr("struct-secret")));
  EXPECT_THAT(dumped, Not(HasSubstr("undeclared-secret")));
  EXPECT_THAT(dumped, Not(HasSubstr("customer-row-1")));
  EXPECT_THAT(dumped, Not(HasSubstr("customer-row-2")));
  EXPECT_THAT(dumped, Not(HasSubstr("QUJDREVGRw==")));
}

TEST(LogRedaction, RedactJsonForLoggingRedactsSqlTextAndPreservesQueryObj) {
  std::string const short_sql = "SELECT 1";
  std::string const exact_sql(128, 'A');
  std::string const long_sql = "SELECT * FROM sensitive_table WHERE " +
                               std::string(120, 'x') + " SECRET_TAIL";

  nlohmann::json payload = {
      {"query", short_sql},
      {"configuration",
       {{"query",
         {{"query", long_sql},
          {"destinationTable", {{"tableId", "dest_tbl"}}}}}}},
      {"statistics",
       {{"scriptStatistics",
         {{"stackFrames",
           {{{"startLine", 1}, {"text", long_sql}},
            {{"startLine", 2}, {"text", exact_sql}}}}}}}}};

  RedactJsonForLogging(payload);

  EXPECT_EQ(payload["query"], "<redacted>");
  EXPECT_EQ(payload["configuration"]["query"]["query"], "<redacted>");
  EXPECT_EQ(payload["configuration"]["query"]["destinationTable"]["tableId"],
            "dest_tbl");
  EXPECT_EQ(payload["statistics"]["scriptStatistics"]["stackFrames"][0]["text"],
            "<redacted>");
  EXPECT_EQ(payload["statistics"]["scriptStatistics"]["stackFrames"][1]["text"],
            "<redacted>");
  EXPECT_EQ(
      payload["statistics"]["scriptStatistics"]["stackFrames"][0]["startLine"],
      1);
}

TEST(LogRedaction, RedactJsonForLoggingRedactsUnicodeSql) {
  std::string const sql = std::string(127, 'a') + "\xE3\x81\x82" + "tail";
  nlohmann::json payload = {{"query", sql}};
  RedactJsonForLogging(payload);
  EXPECT_EQ(payload["query"], "<redacted>");
}

TEST(LogRedaction, GetRedactedJsonRegRespHandlesInvalidUtf8WithoutThrowing) {
  QueryRequest req;
  req.set_query(std::string("SELECT '\xFF\xFE\x80' AS raw_bytes"));
  req.set_location("US");
  QueryParameter param;
  param.name = std::string("secret_param\xFF");
  param.parameter_type.type = "STRING";
  param.parameter_value.value = "top-secret-param-value";
  req.set_query_parameters({param});

  std::string output;
  EXPECT_NO_THROW(output = GetRedactedJsonRegResp<QueryRequest>(req));
  EXPECT_THAT(output, HasSubstr("US"));
  EXPECT_THAT(output, HasSubstr("secret_param"));
  EXPECT_EQ(nlohmann::json::parse(output)["query"], "<redacted>");
  EXPECT_THAT(output, HasSubstr("<redacted>"));
  EXPECT_THAT(output, Not(HasSubstr("top-secret-param-value")));
}

TEST(LogRedaction, GetRedactedJsonRegRespRedactsQueryResultsPayloads) {
  PostQueryResults post_results;
  post_results.job_reference.project_id = "proj-1";
  post_results.job_reference.job_id = "job-123";
  TableFieldSchema field;
  field.name = "col1";
  field.type = "STRING";
  post_results.schema.fields.push_back(field);
  RowData row;
  row.columns.push_back(ColumnData{"sensitive-row-payload", false});
  post_results.rows.push_back(row);
  post_results.arrow_record_batch.serialized_record_batch = "arrow-secret-data";
  post_results.arrow_record_batch.row_count = 1;
  ErrorProto err;
  err.reason = "warning";
  err.message = "sample error";
  post_results.errors.push_back(err);

  std::string const post_out =
      GetRedactedJsonRegResp<PostQueryResults>(post_results);
  nlohmann::json post_expected;
  to_json(post_expected, post_results);
  RedactJsonForLogging(post_expected);
  EXPECT_EQ(nlohmann::json::parse(post_out), post_expected);
  EXPECT_THAT(post_out, HasSubstr("job-123"));
  EXPECT_THAT(post_out, HasSubstr("col1"));
  EXPECT_THAT(post_out, HasSubstr("sample error"));
  EXPECT_THAT(post_out, HasSubstr("<redacted (1 rows)>"));
  EXPECT_THAT(post_out, HasSubstr("<redacted>"));
  EXPECT_THAT(post_out, Not(HasSubstr("sensitive-row-payload")));
  EXPECT_THAT(post_out, Not(HasSubstr("arrow-secret-data")));
  EXPECT_THAT(post_out, Not(HasSubstr("serializedRecordBatch")));
  EXPECT_THAT(post_out, Not(HasSubstr("YXJyb3ctc2VjcmV0LWRhdGE")));

  GetQueryResults get_results;
  get_results.job_reference.project_id = "proj-1";
  get_results.job_reference.job_id = "job-456";
  get_results.rows.push_back(row);
  get_results.arrow_record_batch.serialized_record_batch = "arrow-secret-data";

  std::string const get_out =
      GetRedactedJsonRegResp<GetQueryResults>(get_results);
  nlohmann::json get_expected;
  to_json(get_expected, get_results);
  RedactJsonForLogging(get_expected);
  EXPECT_EQ(nlohmann::json::parse(get_out), get_expected);
  EXPECT_THAT(get_out, HasSubstr("job-456"));
  EXPECT_THAT(get_out, HasSubstr("<redacted (1 rows)>"));
  EXPECT_THAT(get_out, Not(HasSubstr("sensitive-row-payload")));
  EXPECT_THAT(get_out, Not(HasSubstr("arrow-secret-data")));
  EXPECT_THAT(get_out, Not(HasSubstr("serializedRecordBatch")));
  EXPECT_THAT(get_out, Not(HasSubstr("YXJyb3ctc2VjcmV0LWRhdGE")));
  EXPECT_EQ(post_results.rows.size(), 1);
  EXPECT_EQ(get_results.rows.size(), 1);
  EXPECT_EQ(post_results.arrow_record_batch.serialized_record_batch,
            "arrow-secret-data");
  EXPECT_EQ(get_results.arrow_record_batch.serialized_record_batch,
            "arrow-secret-data");
}

TEST(LogRedaction, LargeQueryResultsLogContainsOnlyMetadataAndRowCount) {
  GetQueryResults results;
  results.job_reference.job_id = "large-job";
  results.total_rows = 1000;
  results.page_row_count = 64;
  RowData row;
  row.columns.push_back(ColumnData{std::string(8192, 'x'), false});
  results.rows.assign(64, row);
  results.arrow_record_batch.serialized_record_batch =
      std::string(1024 * 1024, 'y');
  auto const output = GetRedactedJsonRegResp<GetQueryResults>(results);
  auto const logged = nlohmann::json::parse(output);
  EXPECT_EQ(logged["rows"], "<redacted (64 rows)>");
  EXPECT_EQ(logged["arrowRecordBatch"], "<redacted>");
  EXPECT_EQ(logged["totalRows"], 1000);
  EXPECT_EQ(logged["pageRowCount"], "64");
  EXPECT_EQ(logged["jobReference"]["jobId"], "large-job");
  EXPECT_LT(output.size(), 4096);
  EXPECT_EQ(results.rows.size(), 64);
  EXPECT_EQ(results.arrow_record_batch.serialized_record_batch.size(),
            1024 * 1024);
}

TEST(IsValidDatasetId, AcceptsValidIds) {
  EXPECT_TRUE(IsValidDatasetId("_bqodbc_temp_tables"));
  EXPECT_TRUE(IsValidDatasetId("my_dataset_123"));
  EXPECT_TRUE(IsValidDatasetId("ODBC_TEST_DATASET"));
  EXPECT_TRUE(IsValidDatasetId("a"));
  EXPECT_TRUE(IsValidDatasetId(std::string(kMaxDatasetIdLength, 'a')));
}

TEST(IsValidDatasetId, RejectsInvalidIds) {
  EXPECT_FALSE(IsValidDatasetId(""));
  EXPECT_FALSE(IsValidDatasetId(std::string(kMaxDatasetIdLength + 1, 'a')));
  EXPECT_FALSE(IsValidDatasetId("temp_ds`;SELECT(1);--/../missing_ds_404"));
  EXPECT_FALSE(IsValidDatasetId("has-hyphen"));
  EXPECT_FALSE(IsValidDatasetId("has.dot"));
  EXPECT_FALSE(IsValidDatasetId(".."));
  EXPECT_FALSE(IsValidDatasetId("ds/other"));
  EXPECT_FALSE(IsValidDatasetId("ds;DROP"));
  EXPECT_FALSE(IsValidDatasetId("ds`tick"));
  EXPECT_FALSE(IsValidDatasetId("ds\\slash"));
  EXPECT_FALSE(IsValidDatasetId("ds with space"));
  EXPECT_FALSE(IsValidDatasetId("ds\nnewline"));
  EXPECT_FALSE(IsValidDatasetId("ds\ttab"));
  EXPECT_FALSE(IsValidDatasetId("ds\xC3\xA9"));
}

TEST(IsValidProjectId, AcceptsValidIds) {
  EXPECT_TRUE(IsValidProjectId("my-project-123"));
  EXPECT_TRUE(IsValidProjectId("123456789012"));
  EXPECT_TRUE(IsValidProjectId("example.com:my-project"));
  EXPECT_TRUE(IsValidProjectId("sub.example.com:api-project-123"));
  EXPECT_TRUE(IsValidProjectId("MyProject123"));
  EXPECT_TRUE(IsValidProjectId("p"));
  EXPECT_TRUE(IsValidProjectId(std::string(kMaxProjectIdLength, 'a')));
}

TEST(IsValidProjectId, RejectsInvalidIds) {
  EXPECT_FALSE(IsValidProjectId(""));
  EXPECT_FALSE(IsValidProjectId(std::string(kMaxProjectIdLength + 1, 'a')));
  EXPECT_FALSE(IsValidProjectId("-leading-hyphen"));
  EXPECT_FALSE(IsValidProjectId("trailing-hyphen-"));
  EXPECT_FALSE(IsValidProjectId(".leading-dot"));
  EXPECT_FALSE(IsValidProjectId("trailing-dot."));
  EXPECT_FALSE(IsValidProjectId(":leading-colon"));
  EXPECT_FALSE(IsValidProjectId("trailing-colon:"));
  EXPECT_FALSE(IsValidProjectId("."));
  EXPECT_FALSE(IsValidProjectId(".."));
  EXPECT_FALSE(IsValidProjectId("a..b"));
  EXPECT_FALSE(IsValidProjectId("a.:b"));
  EXPECT_FALSE(IsValidProjectId("a:.b"));
  EXPECT_FALSE(IsValidProjectId("a-:b"));
  EXPECT_FALSE(IsValidProjectId("a:b:c"));
  EXPECT_FALSE(IsValidProjectId("proj`;SELECT 1;--"));
  EXPECT_FALSE(IsValidProjectId("proj/../../other"));
  EXPECT_FALSE(IsValidProjectId("proj?foo=bar"));
  EXPECT_FALSE(IsValidProjectId("proj#frag"));
  EXPECT_FALSE(IsValidProjectId("proj\\slash"));
  EXPECT_FALSE(IsValidProjectId("proj with space"));
  EXPECT_FALSE(IsValidProjectId("proj\nnewline"));
  EXPECT_FALSE(IsValidProjectId("proj\ttab"));
  EXPECT_FALSE(IsValidProjectId("proj_underscore"));
  EXPECT_FALSE(IsValidProjectId("proj\xC3\xA9"));
}

TEST(QuoteGoogleSqlIdentifier, QuotesAndEscapesSafely) {
  EXPECT_EQ(QuoteGoogleSqlIdentifier(""), "``");
  EXPECT_EQ(QuoteGoogleSqlIdentifier("my-project._bqodbc_temp_tables"),
            "`my-project._bqodbc_temp_tables`");
  EXPECT_EQ(QuoteGoogleSqlIdentifier("example.com:my-project.my_dataset"),
            "`example.com:my-project.my_dataset`");
  EXPECT_EQ(QuoteGoogleSqlIdentifier("a`b"), "`a\\`b`");
  EXPECT_EQ(QuoteGoogleSqlIdentifier("a\\b"), "`a\\\\b`");
  EXPECT_EQ(QuoteGoogleSqlIdentifier("a\\`b"), "`a\\\\\\`b`");
  EXPECT_EQ(QuoteGoogleSqlIdentifier("temp_ds`;SELECT(1);--"),
            "`temp_ds\\`;SELECT(1);--`");
}

}  // namespace
}  // namespace google::cloud::odbc_bigquery_client_interface
