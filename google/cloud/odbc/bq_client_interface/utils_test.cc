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
using ::google::cloud::bigquery_v2_minimal_internal::QueryParameterValue;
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

TEST(LogRedaction, RedactJsonForLoggingTruncatesSqlTextAndPreservesQueryObj) {
  std::string const short_sql = "SELECT 1";
  std::string const exact_sql(kMaxLoggedSqlLength, 'A');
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

  EXPECT_EQ(payload["query"], short_sql);
  std::string const truncated = payload["configuration"]["query"]["query"];
  EXPECT_EQ(truncated.size(), kMaxLoggedSqlLength + 3);
  EXPECT_EQ(truncated, long_sql.substr(0, kMaxLoggedSqlLength) + "...");
  EXPECT_THAT(truncated, Not(HasSubstr("SECRET_TAIL")));
  EXPECT_EQ(payload["configuration"]["query"]["destinationTable"]["tableId"],
            "dest_tbl");
  EXPECT_EQ(payload["statistics"]["scriptStatistics"]["stackFrames"][0]["text"],
            truncated);
  EXPECT_EQ(payload["statistics"]["scriptStatistics"]["stackFrames"][1]["text"],
            exact_sql);
}

TEST(LogRedaction, TruncateSqlForLoggingRespectsUtf8Boundary) {
  // 127 ASCII bytes + 3-byte UTF-8 character (U+3042) + trailing text.
  std::string const sql = std::string(127, 'a') + "\xE3\x81\x82" + "tail";
  std::string const truncated = TruncateSqlForLogging(sql);
  // Cuts before the 3-byte character rather than splitting it.
  EXPECT_EQ(truncated, std::string(127, 'a') + "...");
}

TEST(LogRedaction, GetRedactedJsonRegRespHandlesInvalidUtf8WithoutThrowing) {
  QueryRequest req;
  req.set_query(std::string("SELECT '\xFF\xFE\x80' AS raw_bytes"));
  req.set_location("US");
  QueryParameter param;
  param.name = "secret_param";
  param.parameter_type.type = "STRING";
  param.parameter_value.value = "top-secret-param-value";
  req.set_query_parameters({param});

  std::string output;
  EXPECT_NO_THROW(output = GetRedactedJsonRegResp<QueryRequest>(req));
  EXPECT_THAT(output, HasSubstr("US"));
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
  EXPECT_THAT(get_out, HasSubstr("job-456"));
  EXPECT_THAT(get_out, HasSubstr("<redacted (1 rows)>"));
  EXPECT_THAT(get_out, Not(HasSubstr("sensitive-row-payload")));
  EXPECT_THAT(get_out, Not(HasSubstr("arrow-secret-data")));
  EXPECT_THAT(get_out, Not(HasSubstr("serializedRecordBatch")));
  EXPECT_THAT(get_out, Not(HasSubstr("YXJyb3ctc2VjcmV0LWRhdGE")));
}

}  // namespace
}  // namespace google::cloud::odbc_bigquery_client_interface
