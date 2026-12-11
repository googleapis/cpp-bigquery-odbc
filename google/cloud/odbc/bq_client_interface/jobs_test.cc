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

#include "google/cloud/odbc/bq_client_interface/jobs.h"
#include "google/cloud/odbc/internal/sql_state_constants.h"
#include "google/cloud/odbc/testing/utils/scoped_log_capture.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/bigquery/v2/minimal/mocks/mock_job_connection.h"
#include "google/cloud/mocks/mock_stream_range.h"
#include <gmock/gmock.h>
#include <vector>

namespace google::cloud::odbc_bigquery_client_interface {

using ::google::cloud::Options;
using ::google::cloud::bigquery_v2_minimal_internal::CancelJobRequest;
using ::google::cloud::bigquery_v2_minimal_internal::ColumnData;
using ::google::cloud::bigquery_v2_minimal_internal::DatasetReference;
using ::google::cloud::bigquery_v2_minimal_internal::GetJobRequest;
using ::google::cloud::bigquery_v2_minimal_internal::GetQueryResults;
using ::google::cloud::bigquery_v2_minimal_internal::GetQueryResultsRequest;
using ::google::cloud::bigquery_v2_minimal_internal::InsertJobRequest;
using ::google::cloud::bigquery_v2_minimal_internal::Job;
using ::google::cloud::bigquery_v2_minimal_internal::JobClient;
using ::google::cloud::bigquery_v2_minimal_internal::JobConfiguration;
using ::google::cloud::bigquery_v2_minimal_internal::JobConfigurationQuery;
using ::google::cloud::bigquery_v2_minimal_internal::ListFormatJob;
using ::google::cloud::bigquery_v2_minimal_internal::ListJobsRequest;
using ::google::cloud::bigquery_v2_minimal_internal::MockBigQueryJobConnection;
using ::google::cloud::bigquery_v2_minimal_internal::PostQueryRequest;
using ::google::cloud::bigquery_v2_minimal_internal::PostQueryResults;
using ::google::cloud::bigquery_v2_minimal_internal::Projection;
using ::google::cloud::bigquery_v2_minimal_internal::QueryParameter;
using ::google::cloud::bigquery_v2_minimal_internal::QueryRequest;
using ::google::cloud::bigquery_v2_minimal_internal::RowData;
using ::google::cloud::bigquery_v2_minimal_internal::ScriptOptions;
using ::google::cloud::bigquery_v2_minimal_internal::StateFilter;
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_internal::StatusRecordOr;
using google::cloud::odbc_testing_utils::ScopedLogCapture;
using google::cloud::odbc_testing_utils::StatusRecordIs;
using ::testing::Contains;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Return;

using chrono_ms = std::chrono::milliseconds;

TEST(GetJob, GetJobSuccess) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  Job job{"j-kind", "j-etag", "job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, GetJob).WillOnce([&](GetJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_id, request.job_id());
    EXPECT_EQ(location, request.location());
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual =
      GetJob(job_client, project_id, job_id, location, options);

  ASSERT_STATUS_RECORD_OK(actual);
  EXPECT_EQ(actual->id, job.id);
}

TEST(GetJob, GetJobEmptyinputparams) {
  Options options;
  std::string project_id;
  std::string job_id;
  std::string location;
  Job job{"j-kind", "j-etag", "job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, GetJob).WillOnce([&](GetJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_id, request.job_id());
    EXPECT_EQ(location, request.location());
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual =
      GetJob(job_client, project_id, job_id, location, options);

  ASSERT_STATUS_RECORD_OK(actual);
  EXPECT_EQ(actual->id, job.id);
}

TEST(GetJob, GetJobFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, GetJob).WillOnce([&](GetJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_id, request.job_id());
    EXPECT_EQ(location, request.location());
    return Status(StatusCode::kUnauthenticated, "denied");
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual =
      GetJob(job_client, project_id, job_id, location, options);

  EXPECT_THAT(actual,
              StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(ListAllJobs, ListZeroJobsSuccess) {
  Options options;
  std::string project_id = "project_id";
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    return mocks::MakeStreamRange<ListFormatJob>({});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(0, jobs->size());
}

TEST(ListAllJobs, ListAllJobsSuccess) {
  Options options;
  std::string project_id = "project_id";
  ListFormatJob expected{"job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    return mocks::MakeStreamRange<ListFormatJob>({expected});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(1, jobs->size());
  EXPECT_EQ(expected.id, jobs->at(0).id);
}

TEST(ListAllJobs, ListAllJobsEmptyinputparams) {
  Options options;
  std::string project_id;
  ListFormatJob expected{"job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    return mocks::MakeStreamRange<ListFormatJob>({expected});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(1, jobs->size());
  EXPECT_EQ(expected.id, jobs->at(0).id);
}

TEST(ListAllJobs, ListAllJobsFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    return mocks::MakeStreamRange<ListFormatJob>(
        {}, Status(StatusCode::kUnauthenticated, "denied"));
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, options);

  EXPECT_THAT(jobs, StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(ListAllJobs, ListZeroJobsSuccessWithParentId) {
  Options options;
  std::string project_id = "project_id";
  std::string parent_job_id = "parent_job_id";
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(parent_job_id, request.parent_job_id());
    return mocks::MakeStreamRange<ListFormatJob>({});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, parent_job_id, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(0, jobs->size());
}

TEST(ListAllJobs, ListAllJobsSuccessWithParentId) {
  Options options;
  std::string project_id = "project_id";
  std::string parent_job_id = "parent_job_id";
  ListFormatJob expected{"job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(parent_job_id, request.parent_job_id());
    return mocks::MakeStreamRange<ListFormatJob>({expected});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, parent_job_id, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(1, jobs->size());
  EXPECT_EQ(expected.id, jobs->at(0).id);
}

TEST(ListAllJobs, ListAllJobsEmptyinputparamswithparentid) {
  Options options;
  std::string project_id;     // Empty project_id
  std::string parent_job_id;  // Empty parent_job_id
  auto mock = std::make_shared<MockBigQueryJobConnection>();

  EXPECT_CALL(*mock, options);            // Allow options() to be called
  EXPECT_CALL(*mock, ListJobs).Times(0);  // Ensure ListJobs is never called

  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, parent_job_id, options);

  // Expect failure due to empty project_id
  EXPECT_THAT(jobs, StatusRecordIs(SQLStates::k_42000(),
                                   HasSubstr("project_id cannot be empty")));
}

TEST(ListAllJobs, ListAllJobsFailureUnauthenticatedrequestwithparentid) {
  Options options;
  std::string project_id = "project_id";
  std::string parent_job_id = "parent_job_id";
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(parent_job_id, request.parent_job_id());
    return mocks::MakeStreamRange<ListFormatJob>(
        {}, Status(StatusCode::kUnauthenticated, "denied"));
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, parent_job_id, options);

  EXPECT_THAT(jobs, StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(ListAllJobs, ListAllJobsFailureWithparentid) {
  Options options;
  std::string project_id = "project_id";
  std::string parent_job_id = "parent_job_id";
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(parent_job_id, request.parent_job_id());
    return mocks::MakeStreamRange<ListFormatJob>(
        {}, Status(StatusCode::kInternal, "Internal Server Error"));
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, parent_job_id, options);

  EXPECT_THAT(jobs, StatusRecordIs(SQLStates::k_HY000(),
                                   HasSubstr("Internal Server Error")));
}

TEST(ListAllJobs, ListAllJobsFailureEmptyparentid) {
  Options options;
  std::string project_id = "project_id";
  std::string parent_job_id;  // Empty parent job ID
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock,
              options);  // Allow options() to be called without restricting it.
  EXPECT_CALL(*mock, ListJobs).Times(0);  // Ensure ListJobs is not called.

  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      ListAllJobs(job_client, project_id, parent_job_id, options);

  EXPECT_THAT(jobs, StatusRecordIs(SQLStates::k_42000(),
                                   HasSubstr("parent_job_id cannot be empty")));
}

TEST(FilterJobs, FilterZeroJobsSuccess) {
  Options options;
  std::string project_id = "project_id";
  JobFilter job_filter;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_filter.allUsers, request.all_users());
    EXPECT_EQ(job_filter.min_creation_time, request.min_creation_time());
    EXPECT_EQ(job_filter.max_creation_time, request.max_creation_time());
    EXPECT_EQ(job_filter.state_filter.value, request.state_filter().value);
    EXPECT_EQ(job_filter.parent_job_id, request.parent_job_id());
    EXPECT_EQ(job_filter.projection.value, request.projection().value);
    return mocks::MakeStreamRange<ListFormatJob>({});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      FilterJobs(job_client, project_id, job_filter, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(0, jobs->size());
}

TEST(FilterJobs, FilterJobsSuccess) {
  Options options;
  std::string project_id = "project_id";
  JobFilter job_filter;
  job_filter.allUsers = true;
  job_filter.min_creation_time = std::chrono::system_clock::now();
  job_filter.max_creation_time = std::chrono::system_clock::now();
  job_filter.state_filter = StateFilter::Done();
  job_filter.parent_job_id = "parent_job_id";
  job_filter.projection = Projection::Full();
  ListFormatJob expected{"job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_filter.allUsers, request.all_users());
    EXPECT_EQ(job_filter.min_creation_time, request.min_creation_time());
    EXPECT_EQ(job_filter.max_creation_time, request.max_creation_time());
    EXPECT_EQ(job_filter.state_filter.value, request.state_filter().value);
    EXPECT_EQ(job_filter.parent_job_id, request.parent_job_id());
    EXPECT_EQ(job_filter.projection.value, request.projection().value);
    return mocks::MakeStreamRange<ListFormatJob>({expected});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      FilterJobs(job_client, project_id, job_filter, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(1, jobs->size());
  EXPECT_EQ(expected.id, jobs->at(0).id);
}

TEST(FilterJobs, FilterJobsEmptyinputparams) {
  Options options;
  std::string project_id;
  JobFilter job_filter;
  ListFormatJob expected{"job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_filter.allUsers, request.all_users());
    EXPECT_EQ(job_filter.min_creation_time, request.min_creation_time());
    EXPECT_EQ(job_filter.max_creation_time, request.max_creation_time());
    EXPECT_EQ(job_filter.state_filter.value, request.state_filter().value);
    EXPECT_EQ(job_filter.parent_job_id, request.parent_job_id());
    EXPECT_EQ(job_filter.projection.value, request.projection().value);
    return mocks::MakeStreamRange<ListFormatJob>({expected});
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      FilterJobs(job_client, project_id, job_filter, options);

  ASSERT_STATUS_RECORD_OK(jobs);
  EXPECT_EQ(1, jobs->size());
  EXPECT_EQ(expected.id, jobs->at(0).id);
}

TEST(FilterJobs, FilterJobsFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  JobFilter job_filter;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_filter.allUsers, request.all_users());
    EXPECT_EQ(job_filter.min_creation_time, request.min_creation_time());
    EXPECT_EQ(job_filter.max_creation_time, request.max_creation_time());
    EXPECT_EQ(job_filter.state_filter.value, request.state_filter().value);
    EXPECT_EQ(job_filter.parent_job_id, request.parent_job_id());
    EXPECT_EQ(job_filter.projection.value, request.projection().value);
    return mocks::MakeStreamRange<ListFormatJob>(
        {}, Status(StatusCode::kUnauthenticated, "denied"));
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<std::vector<ListFormatJob>> jobs =
      FilterJobs(job_client, project_id, job_filter, options);

  EXPECT_THAT(jobs, StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(InsertJob, InsertJobSuccess) {
  Options options;
  std::string project_id = "project_id";
  Job job{"j-kind", "j-etag", "job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, InsertJob).WillOnce([&](InsertJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual = InsertJob(job_client, project_id, job, options);

  ASSERT_STATUS_RECORD_OK(actual);
  EXPECT_EQ(actual->id, job.id);
}

TEST(InsertJob, InsertJobSuccessEmptyinputparams) {
  Options options;
  std::string project_id;
  Job job{"j-kind", "j-etag", "job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, InsertJob).WillOnce([&](InsertJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual = InsertJob(job_client, project_id, job, options);

  ASSERT_STATUS_RECORD_OK(actual);
  EXPECT_EQ(actual->id, job.id);
}

TEST(InsertJob, InsertJobFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  Job job{"j-kind", "j-etag", "job_id"};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, InsertJob).WillOnce([&](InsertJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return Status(StatusCode::kUnauthenticated, "denied");
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual = InsertJob(job_client, project_id, job, options);

  EXPECT_THAT(actual,
              StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(InsertJob, InsertJobSuccessJobobjectisempty) {
  Options options;
  std::string project_id = "project_id";
  Job job;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, InsertJob).WillOnce([&](InsertJobRequest const& request) {
    EXPECT_THAT(request.json_filter_keys(), Contains("defaultDataset"));
    EXPECT_THAT(request.json_filter_keys(), Contains("destinationTable"));
    EXPECT_THAT(request.json_filter_keys(), Contains("maximumBytesBilled"));
    EXPECT_THAT(request.json_filter_keys(), Contains("keyResultStatement"));
    EXPECT_THAT(request.json_filter_keys(), Contains("jobReference"));
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual = InsertJob(job_client, project_id, job, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(InsertJob, InsertJobSuccessJobobjectisfull) {
  Options options;
  std::string project_id = "project_id";
  JobConfigurationQuery job_configuration_query;
  job_configuration_query.maximum_bytes_billed = 111;
  job_configuration_query.default_dataset = {"dataset_id", "project_id"};
  job_configuration_query.destination_table = {"project_id", "dataset_id",
                                               "table_id"};
  ScriptOptions script_options;
  script_options.key_result_statement = ::google::cloud::
      bigquery_v2_minimal_internal::KeyResultStatementKind::UnSpecified();
  job_configuration_query.script_options = script_options;
  JobConfiguration job_configuration;
  job_configuration.query = job_configuration_query;
  Job job{"j-kind", "j-etag", "job_id"};
  job.job_reference = {"project_id", "job_id"};
  job.configuration = job_configuration;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, InsertJob).WillOnce([&](InsertJobRequest const& request) {
    EXPECT_FALSE(request.json_filter_keys().empty());
    EXPECT_THAT(request.json_filter_keys(),
                Contains("defaultDataset").Times(0));
    EXPECT_THAT(request.json_filter_keys(),
                Contains("destinationTable").Times(0));
    EXPECT_THAT(request.json_filter_keys(),
                Contains("maximumBytesBilled").Times(0));
    EXPECT_THAT(request.json_filter_keys(),
                Contains("keyResultStatement").Times(0));
    EXPECT_THAT(request.json_filter_keys(), Contains("jobReference").Times(0));
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual = InsertJob(job_client, project_id, job, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(CancelJob, CancelJobSuccess) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  Job job;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, CancelJob).WillOnce([&](CancelJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_id, request.job_id());
    EXPECT_EQ(location, request.location());
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual =
      CancelJob(job_client, project_id, job_id, location, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(CancelJob, CancelJobEmptyinputparams) {
  Options options;
  std::string project_id;
  std::string job_id;
  std::string location;
  Job job;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, CancelJob).WillOnce([&](CancelJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_id, request.job_id());
    EXPECT_EQ(location, request.location());
    return make_status_or(job);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual =
      CancelJob(job_client, project_id, job_id, location, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(CancelJob, CancelJobFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, CancelJob).WillOnce([&](CancelJobRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_EQ(job_id, request.job_id());
    EXPECT_EQ(location, request.location());
    return Status(StatusCode::kUnauthenticated, "denied");
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<Job> actual =
      CancelJob(job_client, project_id, job_id, location, options);

  EXPECT_THAT(actual,
              StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(Query, QuerySuccess) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  query_request.set_query("SELECT *");
  PostQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      Query(job_client, project_id, query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(Query, QuerySuccessEmptyinputparams) {
  Options options;
  std::string project_id;
  QueryRequest query_request;
  PostQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      Query(job_client, project_id, query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(Query, QueryFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return Status(StatusCode::kUnauthenticated, "denied");
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      Query(job_client, project_id, query_request, options);

  EXPECT_THAT(actual,
              StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(Query, QuerySuccessQueryrequestobjectisempty) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  PostQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_THAT(request.json_filter_keys(), Contains("defaultDataset"));
    EXPECT_THAT(request.json_filter_keys(), Contains("maximumBytesBilled"));
    EXPECT_THAT(request.json_filter_keys(), Contains("maxResults"));
    EXPECT_THAT(request.json_filter_keys(), Contains("timeoutMs"));
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      Query(job_client, project_id, query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(Query, QuerySuccessQueryrequestobjectisfull) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  query_request.set_maximum_bytes_billed(1);
  DatasetReference ds_ref;
  ds_ref.project_id = "project_id";
  ds_ref.dataset_id = "dataset_id";
  query_request.set_default_dataset(ds_ref);
  PostQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_THAT(request.json_filter_keys(),
                Contains("defaultDataset").Times(0));
    EXPECT_THAT(request.json_filter_keys(),
                Contains("maximumBytesBilled").Times(0));
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      Query(job_client, project_id, query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(PostQuery, PostQuerySuccess) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  query_request.set_query("SELECT *");
  PostQueryRequest post_query_request;
  post_query_request.set_project_id(project_id);
  post_query_request.set_query_request(query_request);
  PostQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      PostQuery(job_client, post_query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(PostQuery, PostQuerySuccessEmptyinputparams) {
  Options options;
  std::string project_id;
  QueryRequest query_request;
  PostQueryResults expected;
  PostQueryRequest post_query_request;
  post_query_request.set_project_id(project_id);
  post_query_request.set_query_request(query_request);
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      PostQuery(job_client, post_query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(PostQuery, PostQueryFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  PostQueryRequest post_query_request;
  post_query_request.set_project_id(project_id);
  post_query_request.set_query_request(query_request);
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_FALSE(request.json_filter_keys().empty());
    return Status(StatusCode::kUnauthenticated, "denied");
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      PostQuery(job_client, post_query_request, options);

  EXPECT_THAT(actual,
              StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(PostQuery, PostQuerySuccessQueryrequestobjectisempty) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  PostQueryResults expected;
  PostQueryRequest post_query_request;
  post_query_request.set_project_id(project_id);
  post_query_request.set_query_request(query_request);
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_THAT(request.json_filter_keys(), Contains("defaultDataset"));
    EXPECT_THAT(request.json_filter_keys(), Contains("maximumBytesBilled"));
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      PostQuery(job_client, post_query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(PostQuery, PostQuerySuccessQueryrequestobjectisfull) {
  Options options;
  std::string project_id = "project_id";
  QueryRequest query_request;
  query_request.set_maximum_bytes_billed(1);
  DatasetReference ds_ref;
  ds_ref.project_id = "project_id";
  ds_ref.dataset_id = "dataset_id";
  query_request.set_default_dataset(ds_ref);

  PostQueryRequest post_query_request;
  post_query_request.set_project_id(project_id);
  post_query_request.set_query_request(query_request);

  PostQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce([&](PostQueryRequest const& request) {
    EXPECT_EQ(project_id, request.project_id());
    EXPECT_THAT(request.json_filter_keys(),
                Contains("defaultDataset").Times(0));
    EXPECT_THAT(request.json_filter_keys(),
                Contains("maximumBytesBilled").Times(0));
    return make_status_or(expected);
  });
  JobClient job_client(std::move(mock));

  StatusRecordOr<PostQueryResults> actual =
      PostQuery(job_client, post_query_request, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(GetAllQueryResults, GetAllQueryResultsSuccess) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  int timeout_ms = 1000;

  GetQueryResults query_resp_1;
  query_resp_1.job_reference.project_id = project_id;
  query_resp_1.job_reference.job_id = job_id;
  query_resp_1.job_reference.location = location;
  query_resp_1.job_complete = false;
  GetQueryResults query_resp_2 = query_resp_1;
  query_resp_2.job_complete = true;
  query_resp_2.rows = {{{{{"some_value"}}}}};

  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults)
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(project_id, request.project_id());
        EXPECT_EQ(job_id, request.job_id());
        EXPECT_EQ(location, request.location());
        EXPECT_EQ(timeout_ms, request.timeout().count());
        return make_status_or(query_resp_1);
      })
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(project_id, request.project_id());
        EXPECT_EQ(job_id, request.job_id());
        EXPECT_EQ(location, request.location());
        EXPECT_EQ(timeout_ms, request.timeout().count());
        return make_status_or(query_resp_2);
      });

  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual = GetAllQueryResults(
      job_client, project_id, job_id, location, chrono_ms(timeout_ms), options);

  ASSERT_STATUS_RECORD_OK(actual);
  EXPECT_EQ(actual->job_reference.project_id, project_id);
  EXPECT_EQ(actual->job_reference.job_id, job_id);
  EXPECT_EQ(actual->job_reference.location, location);
  EXPECT_EQ(actual->rows.size(), 1);
}

TEST(GetAllQueryResults, GetAllQueryResultsSuccessUsepagination) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  GetQueryResults expected_1;
  expected_1.job_complete = true;
  expected_1.page_token = "token";
  expected_1.rows = {{{{{"value_1"}}}}};
  GetQueryResults expected_2;
  expected_2.job_complete = true;
  expected_2.rows = {{{{{"value_2"}}}}};
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults)
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_TRUE(request.page_token().empty());
        return make_status_or(expected_1);
      })
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(expected_1.page_token, request.page_token());
        return make_status_or(expected_2);
      });
  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual = GetAllQueryResults(
      job_client, project_id, job_id, location, chrono_ms(0), options);

  ASSERT_STATUS_RECORD_OK(actual);
  EXPECT_EQ(2, actual->rows.size());
  EXPECT_TRUE(actual->page_token.empty());
}

TEST(GetAllQueryResults, GetAllQueryResultsSuccessEmptyinputparams) {
  Options options;
  std::string project_id;
  std::string job_id;
  std::string location;
  GetQueryResults expected;
  expected.job_complete = true;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults)
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(project_id, request.project_id());
        EXPECT_EQ(job_id, request.job_id());
        EXPECT_EQ(location, request.location());
        EXPECT_EQ(0, request.timeout().count());
        return make_status_or(expected);
      });
  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual = GetAllQueryResults(
      job_client, project_id, job_id, location, chrono_ms(0), options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(GetAllQueryResults, GetAllQueryResultsFailureTimeout) {
  // GTEST_SKIP() << "Skipping this test will we can use a Mock clock";
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  int timeout_ms = 200;

  GetQueryResults query_resp;
  query_resp.job_reference.project_id = project_id;
  query_resp.job_reference.job_id = job_id;
  query_resp.job_reference.location = location;
  query_resp.job_complete = false;

  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults).WillRepeatedly(Return(query_resp));
  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual = GetAllQueryResults(
      job_client, project_id, job_id, location, chrono_ms(timeout_ms), options);

  EXPECT_THAT(actual,
              StatusRecordIs(
                  SQLStates::k_HYT00(),
                  HasSubstr("The query timeout period of 200ms has expired")));
}

TEST(GetAllQueryResults, GetAllQueryResultsFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  int timeout = 13;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults)
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(project_id, request.project_id());
        EXPECT_EQ(job_id, request.job_id());
        EXPECT_EQ(location, request.location());
        EXPECT_EQ(timeout, request.timeout().count());
        return Status(StatusCode::kUnauthenticated, "denied");
      });
  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual = GetAllQueryResults(
      job_client, project_id, job_id, location, chrono_ms(timeout), options);

  EXPECT_THAT(actual,
              StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(FilterQueryResults, FilterQueryResultsSuccess) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  QueryResultsFilterParams query_results_filter_params;
  query_results_filter_params.start_index = 1;
  query_results_filter_params.query_timeout_ms = 100;
  query_results_filter_params.max_results = 15;
  query_results_filter_params.page_token = "token";
  GetQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults)
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(project_id, request.project_id());
        EXPECT_EQ(job_id, request.job_id());
        EXPECT_EQ(location, request.location());
        EXPECT_EQ(query_results_filter_params.start_index,
                  request.start_index());
        EXPECT_EQ(query_results_filter_params.query_timeout_ms,
                  request.timeout().count());
        EXPECT_EQ(query_results_filter_params.max_results,
                  request.max_results());
        EXPECT_EQ(query_results_filter_params.page_token, request.page_token());
        return make_status_or(expected);
      });
  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual =
      FilterQueryResults(job_client, project_id, job_id, location,
                         query_results_filter_params, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(FilterQueryResults, FilterQueryResultsSuccessEmptyinputparams) {
  Options options;
  std::string project_id;
  std::string job_id;
  std::string location;
  QueryResultsFilterParams query_results_filter_params;
  GetQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults)
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(project_id, request.project_id());
        EXPECT_EQ(job_id, request.job_id());
        EXPECT_EQ(location, request.location());
        EXPECT_EQ(query_results_filter_params.start_index,
                  request.start_index());
        EXPECT_EQ(query_results_filter_params.query_timeout_ms,
                  request.timeout().count());
        EXPECT_EQ(query_results_filter_params.max_results,
                  request.max_results());
        EXPECT_EQ(query_results_filter_params.page_token, request.page_token());
        return make_status_or(expected);
      });
  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual =
      FilterQueryResults(job_client, project_id, job_id, location,
                         query_results_filter_params, options);

  ASSERT_STATUS_RECORD_OK(actual);
}

TEST(FilterQueryResults, FilterQueryResultsFailureUnauthenticatedrequest) {
  Options options;
  std::string project_id = "project_id";
  std::string job_id = "job_id";
  std::string location = "location";
  QueryResultsFilterParams query_results_filter_params;
  GetQueryResults expected;
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults)
      .WillOnce([&](GetQueryResultsRequest const& request) {
        EXPECT_EQ(project_id, request.project_id());
        EXPECT_EQ(job_id, request.job_id());
        EXPECT_EQ(location, request.location());
        EXPECT_EQ(query_results_filter_params.start_index,
                  request.start_index());
        EXPECT_EQ(query_results_filter_params.query_timeout_ms,
                  request.timeout().count());
        return Status(StatusCode::kUnauthenticated, "denied");
      });
  JobClient job_client(std::move(mock));

  StatusRecordOr<GetQueryResults> actual =
      FilterQueryResults(job_client, project_id, job_id, location,
                         query_results_filter_params, options);

  EXPECT_THAT(actual,
              StatusRecordIs(SQLStates::k_28000(), HasSubstr("denied")));
}

TEST(JobsLogRedaction, QueryRedactsParametersRowsArrowAndSql) {
  Options options;
  std::string const project_id = "proj-redact";
  QueryRequest query_request;
  query_request.set_query(
      "SELECT * FROM my_dataset.users WHERE ssn = ? AND note = '" +
      std::string(120, 'q') + "SECRET_SQL_TAIL_MARKER'");
  QueryParameter param;
  param.name = "ssn";
  param.parameter_type.type = "STRING";
  param.parameter_value.value = "999-00-1234";
  query_request.set_query_parameters({param});

  PostQueryResults expected;
  expected.job_complete = true;
  expected.job_reference.project_id = project_id;
  expected.job_reference.job_id = "job-query-redact";
  RowData row;
  row.columns.push_back(ColumnData{"CUSTOMER_ROW_SECRET_VALUE", false});
  expected.rows.push_back(row);
  expected.arrow_record_batch.serialized_record_batch = "ARROW_SECRET_BYTES";
  expected.arrow_record_batch.row_count = 1;

  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, Query).WillOnce(Return(make_status_or(expected)));
  JobClient job_client(std::move(mock));

  ScopedLogCapture capture;
  auto actual = Query(job_client, project_id, query_request, options);
  ASSERT_STATUS_RECORD_OK(actual);

  std::string const logs = capture.JoinedMessages();
  EXPECT_THAT(logs, HasSubstr("job-query-redact"));
  EXPECT_THAT(logs, HasSubstr("<redacted (1 rows)>"));
  EXPECT_THAT(logs, HasSubstr("<redacted>"));
  EXPECT_THAT(logs, Not(HasSubstr("999-00-1234")));
  EXPECT_THAT(logs, Not(HasSubstr("CUSTOMER_ROW_SECRET_VALUE")));
  EXPECT_THAT(logs, Not(HasSubstr("ARROW_SECRET_BYTES")));
  EXPECT_THAT(logs, Not(HasSubstr("QVJST1dfU0VDUkVUX0JZVEVT")));
  EXPECT_THAT(logs, Not(HasSubstr("serializedRecordBatch")));
  EXPECT_THAT(logs, HasSubstr("\"query\": \"<redacted>\""));
  EXPECT_THAT(logs, HasSubstr("\"parameterValue\": \"<redacted>\""));
  EXPECT_THAT(logs, Not(HasSubstr("SELECT * FROM my_dataset.users")));
  EXPECT_THAT(logs, Not(HasSubstr("SECRET_SQL_TAIL_MARKER")));
}

TEST(JobsLogRedaction, GetAllQueryResultsRedactsRowsAndArrowBatch) {
  Options options;
  GetQueryResults expected;
  expected.job_complete = true;
  expected.job_reference.project_id = "proj-redact";
  expected.job_reference.job_id = "job-pages-redact";
  RowData row;
  row.columns.push_back(ColumnData{"PAGINATED_ROW_SECRET", false});
  expected.rows.push_back(row);
  expected.arrow_record_batch.serialized_record_batch = "ARROW_PAGE_SECRET";
  expected.arrow_record_batch.row_count = 1;

  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults).WillOnce(Return(make_status_or(expected)));
  JobClient job_client(std::move(mock));

  ScopedLogCapture capture;
  auto actual =
      GetAllQueryResults(job_client, "proj-redact", "job-pages-redact", "US",
                         chrono_ms(5000), options);
  ASSERT_STATUS_RECORD_OK(actual);

  std::string const logs = capture.JoinedMessages();
  EXPECT_THAT(logs, HasSubstr("job-pages-redact"));
  EXPECT_THAT(logs, HasSubstr("<redacted (1 rows)>"));
  EXPECT_THAT(logs, HasSubstr("<redacted>"));
  EXPECT_THAT(logs, Not(HasSubstr("PAGINATED_ROW_SECRET")));
  EXPECT_THAT(logs, Not(HasSubstr("ARROW_PAGE_SECRET")));
  EXPECT_THAT(logs, Not(HasSubstr("QVJST1dfUEFHRV9TRUNSRVQ")));
  EXPECT_THAT(logs, Not(HasSubstr("serializedRecordBatch")));
}

TEST(JobsLogRedaction, InsertJobRedactsParametersAndSql) {
  Options options;
  Job job;
  job.id = "job-insert-redact";
  job.job_reference.project_id = "proj-redact";
  job.job_reference.job_id = "job-insert-redact";
  job.configuration.query.query =
      "SELECT * FROM my_dataset.secret_table WHERE token = ? AND pad = '" +
      std::string(120, 'p') + "INSERT_SQL_TAIL_SECRET'";
  QueryParameter param;
  param.name = "token";
  param.parameter_type.type = "STRING";
  param.parameter_value.value = "BOUND_PARAM_SECRET";
  job.configuration.query.query_parameters.push_back(param);

  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, InsertJob).WillOnce(Return(make_status_or(job)));
  JobClient job_client(std::move(mock));

  ScopedLogCapture capture;
  auto actual = InsertJob(job_client, "proj-redact", job, options);
  ASSERT_STATUS_RECORD_OK(actual);

  std::string const logs = capture.JoinedMessages();
  EXPECT_THAT(logs, HasSubstr("job-insert-redact"));
  EXPECT_THAT(logs, HasSubstr("<redacted>"));
  EXPECT_THAT(logs, Not(HasSubstr("BOUND_PARAM_SECRET")));
  EXPECT_THAT(logs, HasSubstr("\"query\": \"<redacted>\""));
  EXPECT_THAT(logs, HasSubstr("\"parameterValue\": \"<redacted>\""));
  EXPECT_THAT(logs, Not(HasSubstr("SELECT * FROM my_dataset.secret_table")));
  EXPECT_THAT(logs, Not(HasSubstr("INSERT_SQL_TAIL_SECRET")));
}

TEST(JobsLogRedaction, ListAllJobsRedactsSqlAndParameters) {
  Options options;
  ListFormatJob expected{"job-list-redact"};
  expected.configuration.query.query = "SELECT 'LIST_SQL_SECRET'";
  QueryParameter param;
  param.name = "token";
  param.parameter_type.type = "STRING";
  param.parameter_value.value = "LIST_PARAM_SECRET";
  expected.configuration.query.query_parameters.push_back(param);
  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, ListJobs).WillOnce([&](ListJobsRequest const&) {
    return mocks::MakeStreamRange<ListFormatJob>({expected});
  });
  JobClient job_client(std::move(mock));

  ScopedLogCapture capture;
  auto actual = ListAllJobs(job_client, "proj-redact", options);
  ASSERT_STATUS_RECORD_OK(actual);
  ASSERT_EQ(actual->size(), 1);
  EXPECT_EQ(actual->at(0).configuration.query.query,
            "SELECT 'LIST_SQL_SECRET'");
  std::string const logs = capture.JoinedMessages();
  EXPECT_THAT(logs, HasSubstr("job-list-redact"));
  EXPECT_THAT(logs, HasSubstr("\"query\": \"<redacted>\""));
  EXPECT_THAT(logs, HasSubstr("\"parameterValue\": \"<redacted>\""));
  EXPECT_THAT(logs, Not(HasSubstr("LIST_SQL_SECRET")));
  EXPECT_THAT(logs, Not(HasSubstr("LIST_PARAM_SECRET")));
}

TEST(JobsLogRedaction, FilterQueryResultsRedactsRows) {
  Options options;
  QueryResultsFilterParams filter_params;
  GetQueryResults expected;
  expected.job_complete = true;
  expected.job_reference.job_id = "job-filter-redact";
  RowData row;
  row.columns.push_back(ColumnData{"FILTERED_ROW_SECRET", false});
  expected.rows.push_back(row);

  auto mock = std::make_shared<MockBigQueryJobConnection>();
  EXPECT_CALL(*mock, options);
  EXPECT_CALL(*mock, QueryResults).WillOnce(Return(make_status_or(expected)));
  JobClient job_client(std::move(mock));

  ScopedLogCapture capture;
  auto actual =
      FilterQueryResults(job_client, "proj-redact", "job-filter-redact", "US",
                         filter_params, options);
  ASSERT_STATUS_RECORD_OK(actual);

  std::string const logs = capture.JoinedMessages();
  EXPECT_THAT(logs, HasSubstr("job-filter-redact"));
  EXPECT_THAT(logs, HasSubstr("<redacted (1 rows)>"));
  EXPECT_THAT(logs, Not(HasSubstr("FILTERED_ROW_SECRET")));
}

}  // namespace google::cloud::odbc_bigquery_client_interface
