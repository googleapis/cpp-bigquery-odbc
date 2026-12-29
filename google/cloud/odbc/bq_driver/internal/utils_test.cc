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

#include "google/cloud/odbc/bq_driver/internal/utils.h"
#include "google/cloud/odbc/bq_client_interface/setenv.h"
#include "google/cloud/odbc/testing/utils/scoped_log_capture.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include "google/cloud/internal/getenv.h"
#include <gtest/gtest.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace google::cloud::odbc_bq_driver_internal {

using ::google::cloud::internal::GetEnv;
using ::google::cloud::odbc_bigquery_client_interface::SetEnv;
using ::google::cloud::odbc_bigquery_client_interface::UnsetEnv;
using ::google::cloud::odbc_internal::SQLStates;
using ::google::cloud::odbc_internal::StatusRecord;
using ::google::cloud::odbc_internal::StatusRecordOr;
using google::cloud::odbc_testing_utils::ScopedLogCapture;
using google::cloud::odbc_testing_utils::StatusRecordIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAre;
namespace fs = std::filesystem;

#ifdef _WIN32
Section const kDsnSection{{"Description", "ODBC Driver for Google BigQuery 1"},
                          {"Driver", "Simba ODBC Driver for Google BigQuery"},

                          {"SQLDialect", "1"},
                          {"AllowLargeResults", "0"},
                          {"Catalog", "bigquery-devtools-drivers"},
                          {"LargeResultsTempTableExpirationTime", "3600000"},
                          {"OAuthMechanism", "0"}};

Sections const kSampleIniSections{
    {"SampleDSN", kDsnSection},
};

#else
Section const kDsnSection{
    {"Description", "BigQuery ODBC Connector"},
    {"Driver",
     "/opt/odbc-driver/googlebigqueryodbc/lib/libgooglebigqueryodbc_sb64.so"},
    {"PropertyWithoutValue", ""},
    {"Value with equals", "I=am=a=value"}};

Section const kOdbcSection{{"Trace", "1"}, {"TraceFile", "/tmp/odbc.log"}};

Section const kCommentedDsnSection{{"HTAPI_MinResultsSize", "1000"},
                                   {"HTAPI_MinActivationRatio", "3"}};

Sections const kSampleIniSections{{"SampleDSN", kDsnSection},
                                  {"ODBC", kOdbcSection}};

Sections const kCommentedIniSections{
    {"SampleDSN", kCommentedDsnSection},
};

#endif  // _WIN32

TEST(StringUtils, DoubleStrToIntBasic) {
  std::string str = "123.000";
  StatusRecord status = DoubleStrToInt(str);
  EXPECT_TRUE(status.ok());
  EXPECT_EQ(str, "123");
}

TEST(StringUtils, DoubleStrToIntFailure) {
  std::string str = "a123";
  StatusRecord status = DoubleStrToInt(str);
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(str, "a123");
}

TEST(StringUtils, DoubleStrToIntNullStr) {
  std::string str;
  StatusRecord status = DoubleStrToInt(str);
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(str, "");
}

TEST(StringUtils, SplitBasic) {
  std::string s = "SOFTWARE\\ODBC\\ODBC.INI";
  std::vector<std::string> v = Split(s, "\\", 2);
  std::vector<std::string> v_expected{"SOFTWARE", "ODBC\\ODBC.INI"};
  ASSERT_EQ(v_expected.size(), v.size());
  for (int i = 0; i < v_expected.size(); i++) {
    ASSERT_EQ(v_expected[i], v[i]);
  }
}

TEST(StringUtils, SplitDefaultParams) {
  std::string s = "SOFTWARE ODBC ODBC.INI ";
  std::vector<std::string> v = Split(s);
  std::vector<std::string> v_expected{"SOFTWARE", "ODBC", "ODBC.INI", ""};
  ASSERT_EQ(v_expected.size(), v.size());
  for (int i = 0; i < v_expected.size(); i++) {
    ASSERT_EQ(v_expected[i], v[i]);
  }
}

TEST(StringUtils, NoSplitPossible) {
  std::string s = "SOFTWARE\\ODBC\\ODBC.INI";
  std::vector<std::string> v = Split(s, "random_delimiter");
  ASSERT_EQ(v.size(), 1);
  EXPECT_EQ(v[0], s);
}

TEST(StringUtils, JoinBasic) {
  std::vector<std::string> v{"SOFTWARE", "ODBC", "ODBC.INI"};
  std::string s_expected_1 = "ODBC\\ODBC.INI";
  std::string s = Join(v, "\\", 1);
  EXPECT_EQ(s_expected_1, s);

  std::string s_expected_0 = "SOFTWARE\\ODBC\\ODBC.INI";
  s = Join(v, "\\", 0);
  EXPECT_EQ(s_expected_0, s);
}

TEST(StringUtils, JoinDefaultParams) {
  std::vector<std::string> v{"SOFTWARE", "ODBC", "ODBC.INI"};
  std::string s_expected = "SOFTWAREODBCODBC.INI";
  std::string s = Join(v);
  EXPECT_EQ(s_expected, s);
}

TEST(StringUtils, JoinStartIndOutOfRange) {
  std::vector<std::string> v{"SOFTWARE", "ODBC", "ODBC.INI"};
  std::string s_expected;
  std::string s = Join(v, "_", 3);
  EXPECT_EQ(s_expected, s);
}

TEST(Parsing, ParseConfig) {
#ifdef _WIN32

#ifdef _WIN64
  auto sections_status = ParseConfig("SOFTWARE\\ODBC\\ODBC.INI");
#else
  auto sections_status = ParseConfig("SOFTWARE\\WOW6432Node\\ODBC\\ODBC.INI");
#endif  // _WIN64

#else
  std::string test_data_path =
      google::cloud::internal::GetEnv("CPP_BIGQUERY_ODBC_DRIVER_TEST_DATA_PATH")
          .value_or("");
  auto sections_status = ParseConfig(test_data_path + "/sample.ini");
#endif  // _WIN32

  ASSERT_STATUS_RECORD_OK(sections_status);

  auto sections = *sections_status;

  // Test if the uncommented sections are defined
  for (auto const& it_outer : kSampleIniSections) {
    std::string section_name = it_outer.first;
    Section sample_ini_section = it_outer.second;
    for (auto& it_inner : sample_ini_section) {
      std::string property = it_inner.first;
      EXPECT_EQ(sample_ini_section[property],
                (*(sections))[section_name][property]);
    }
  }

  // Test if the commented sections are not defined
#ifndef _WIN32
  for (auto const& it_outer : kCommentedIniSections) {
    std::string section_name = it_outer.first;
    Section commented_ini_section = it_outer.second;
    for (auto& it_inner : commented_ini_section) {
      std::string property = it_inner.first;
      EXPECT_EQ((*(sections))[section_name][property], "");
    }
  }
#endif
}

TEST(Parsing, ParseConfigIncorrectPath) {
#ifdef _WIN32
#ifdef _WIN64
  auto sections = ParseConfig("SOFTWARE\\ODBC\\ODBC1.INI");
#else
  auto sections = ParseConfig("SOFTWARE\\WOW6432Node\\ODBC\\ODBC1.INI");
#endif
#else
  auto sections = ParseConfig("/invalid_file_name.ini");
#endif  // _WIN32
  EXPECT_TRUE((*sections)->empty());
}

#ifndef _WIN32
TEST(Parsing, ParseConfigDirectoryReturnsEmpty) {
  auto sections = ParseConfig(fs::temp_directory_path().string());
  ASSERT_STATUS_RECORD_OK(sections);
  EXPECT_TRUE((*sections)->empty());
}
#endif  // !_WIN32

#ifndef _WIN32
TEST(GetPathToOdbcIni, GetPathEnvVar) {
  std::string expected = "my_path";
  google::cloud::odbc_bigquery_client_interface::SetEnv("ODBCINI", expected);

  std::string actual = GetPathToOdbcIni();

  EXPECT_EQ(actual, expected);
  google::cloud::odbc_bigquery_client_interface::UnsetEnv("ODBCINI");
}
#endif

TEST(GetPathToOdbcIni, GetPathHomeVar) {
#ifdef _WIN32
  ASSERT_TRUE(::google::cloud::internal::GetEnv("ODBC_TESTS_DSN"));
#else
  ASSERT_TRUE(::google::cloud::internal::GetEnv("HOME"));
#endif  // _WIN32
  std::string actual = GetPathToOdbcIni();
#ifdef _WIN32
#ifdef _WIN64
  EXPECT_THAT(actual, HasSubstr("SOFTWARE\\ODBC\\"));
#else
  EXPECT_THAT(actual, HasSubstr("WOW6432Node\\ODBC"));
#endif
#else
  EXPECT_THAT(actual, HasSubstr("/.odbc.ini"));
#endif  // _WIN32
}

#ifndef _WIN32
TEST(GetPathToOdbcIni, GetEmptyPath) {
  auto home = ::google::cloud::internal::GetEnv("HOME");
  google::cloud::odbc_bigquery_client_interface::UnsetEnv("HOME");

  std::string actual = GetPathToOdbcIni();

  EXPECT_EQ(actual, "");
  google::cloud::odbc_bigquery_client_interface::SetEnv("HOME", home);
}

TEST(GetOdbcTraceConfigPath, GetDefaultPath) {
  auto home = ::google::cloud::internal::GetEnv("GOOGLEBIGQUERYODBCINI");
  // Need to remove the environment variable to use the default path
  google::cloud::odbc_bigquery_client_interface::UnsetEnv(
      "GOOGLEBIGQUERYODBCINI");

  std::string actual = GetOdbcTraceConfigPath();
  EXPECT_EQ(actual, "/etc/googlebigqueryodbc.ini");
  google::cloud::odbc_bigquery_client_interface::SetEnv("GOOGLEBIGQUERYODBCINI",
                                                        home);
}

TEST(GetOdbcTraceConfigPath, GetGoogleODBCIniPath) {
  google::cloud::odbc_bigquery_client_interface::SetEnv(
      "GOOGLEBIGQUERYODBCINI", "/path/to/googleodbcfile.ini");

  std::string actual = GetOdbcTraceConfigPath();
  EXPECT_EQ(actual, "/path/to/googleodbcfile.ini");

  google::cloud::odbc_bigquery_client_interface::UnsetEnv(
      "GOOGLEBIGQUERYODBCINI");
}

TEST(GetDefaultPemFile, NonWinPemFile) {
  Dl_info info{};
  ASSERT_NE(dladdr(reinterpret_cast<void*>(&GetDefaultPemFile), &info), 0);

  fs::path base = fs::path(info.dli_fname).parent_path();
  fs::path expected = base / "roots.pem";

  std::string actual = GetDefaultPemFile();
  EXPECT_EQ(actual, expected.string());
}

#endif  // _WIN32

#ifdef _WIN32
TEST(GetOdbcTraceConfigPath, GetWinRegpath_64bit) {
  std::string actual = GetOdbcTraceConfigPath();
  EXPECT_EQ(actual, k_trace_reg_path);
  EXPECT_EQ(actual.find("\\\\"), std::string::npos);
#ifdef _WIN64
  EXPECT_EQ(actual, "SOFTWARE\\Google\\ODBC Driver for BigQuery");
#else
  EXPECT_EQ(actual, "SOFTWARE\\WOW6432Node\\Google\\ODBC Driver for BigQuery");
#endif
}

TEST(GetDefaultPemFile, WinPemFilePath) {
  HMODULE hm = nullptr;
  ASSERT_TRUE(
      GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                        reinterpret_cast<LPCSTR>(&GetDefaultPemFile), &hm));

  char path[MAX_PATH];
  ASSERT_NE(GetModuleFileNameA(hm, path, MAX_PATH), 0);

  fs::path base = fs::path(path).parent_path();
  fs::path expected = base / "assets" / "roots.pem";

  std::string actual = GetDefaultPemFile();
  EXPECT_EQ(actual, expected.string());
}
#endif  // _WIN32

TEST(Parsing, ParseConnectionString) {
  Section testing_section = kDsnSection;
  std::string conn_str;
  // Create the connection string we will use for this test
  for (auto const& it : testing_section) {
    conn_str.append(it.first);
    conn_str.append("=");
    conn_str.append(it.second);
    conn_str.append(";");
  }

  StatusRecordOr<Section> section_resp_status = ParseConnectionString(conn_str);
  ASSERT_STATUS_RECORD_OK(section_resp_status);

  auto section_resp = *section_resp_status;

  for (auto const& it : testing_section) {
    std::string field = it.first;
    std::string value = it.second;
    Trim(field);
    Trim(value);
    EXPECT_EQ(section_resp[field], value);
  }
}

TEST(Parsing, ParseConnectionStringInvalidString) {
  Section testing_section = kDsnSection;
  std::string conn_str = "a=3;b;";
  StatusRecordOr<Section> section_resp = ParseConnectionString(conn_str);
  EXPECT_THAT(section_resp,
              StatusRecordIs(SQLStates::k_HY000(), HasSubstr("Invalid")));
}

TEST(Parsing, ParseConnectionStringDuplicateFields) {
  Section testing_section = kDsnSection;
  std::string conn_str = "a=3;a=4;";
  StatusRecordOr<Section> section_resp_status = ParseConnectionString(conn_str);
  ASSERT_STATUS_RECORD_OK(section_resp_status);
  Section section_resp = *section_resp_status;
  EXPECT_EQ(section_resp["a"], "3");
}

TEST(Parsing, ParseConnectionStringRemoveCurlyBraces) {
  std::string conn_str = "a={3};b=4;";
  StatusRecordOr<Section> section_resp_status = ParseConnectionString(conn_str);
  ASSERT_STATUS_RECORD_OK(section_resp_status);
  Section section_resp = *section_resp_status;

  EXPECT_EQ(section_resp["a"], "3");
  EXPECT_EQ(section_resp["b"], "4");

  EXPECT_NE(section_resp["a"], "{3}");
  EXPECT_NE(section_resp["a"], "3}");
}

TEST(Parsing, ParseConnectionStringBracedValueWithSemicolonAndEquals) {
  std::string conn_str =
      "DRIVER={Google BigQuery ODBC Driver};"
      "PrivateServiceConnectUris=BIGQUERY=bigquery.googleapis.com:443;"
      "Catalog=test-proj;"
      "DefaultDataset={ds;privateServiceConnectUris=BIGQUERY=127.0.0.1:8443;"
      "logLevel=1;logPath=/tmp};"
      "OAuthMechanism=2;";
  StatusRecordOr<Section> section_resp_status = ParseConnectionString(conn_str);
  ASSERT_STATUS_RECORD_OK(section_resp_status);
  Section const& section = *section_resp_status;

  EXPECT_EQ(section.size(), 5);
  EXPECT_EQ(section.at("DRIVER"), "Google BigQuery ODBC Driver");
  EXPECT_EQ(section.at("PrivateServiceConnectUris"),
            "BIGQUERY=bigquery.googleapis.com:443");
  EXPECT_EQ(section.at("Catalog"), "test-proj");
  EXPECT_EQ(section.at("DefaultDataset"),
            "ds;privateServiceConnectUris=BIGQUERY=127.0.0.1:8443;"
            "logLevel=1;logPath=/tmp");
  EXPECT_EQ(section.at("OAuthMechanism"), "2");
  EXPECT_EQ(section.count("privateServiceConnectUris"), 0);
  EXPECT_EQ(section.count("logLevel"), 0);
  EXPECT_EQ(section.count("logPath"), 0);

  // Trailing whitespace around braces and braced value at end of string
  // without a trailing semicolon.
  std::string end_str = "Key1 = { a;b=c }  ; Key2 = {x;y=z}  ";
  StatusRecordOr<Section> end_status = ParseConnectionString(end_str);
  ASSERT_STATUS_RECORD_OK(end_status);
  EXPECT_EQ(end_status->size(), 2);
  EXPECT_EQ(end_status->at("Key1"), " a;b=c ");
  EXPECT_EQ(end_status->at("Key2"), "x;y=z");
}

TEST(Parsing, ParseConnectionStringBracedValueEscapedClosingBrace) {
  std::string conn_str =
      "DefaultDataset={ds}};privateServiceConnectUris=evil;pad=x};"
      "Catalog=myproj;";
  StatusRecordOr<Section> status = ParseConnectionString(conn_str);
  ASSERT_STATUS_RECORD_OK(status);
  EXPECT_EQ(status->size(), 2);
  EXPECT_EQ(status->at("DefaultDataset"),
            "ds};privateServiceConnectUris=evil;pad=x");
  EXPECT_EQ(status->at("Catalog"), "myproj");

  // Escaped "}}" immediately preceding the closing "}".
  std::string trailing_brace_str = "DefaultDataset={ds;k=v}}};Catalog=myproj;";
  StatusRecordOr<Section> trailing_status =
      ParseConnectionString(trailing_brace_str);
  ASSERT_STATUS_RECORD_OK(trailing_status);
  EXPECT_EQ(trailing_status->size(), 2);
  EXPECT_EQ(trailing_status->at("DefaultDataset"), "ds;k=v}");
  EXPECT_EQ(trailing_status->at("Catalog"), "myproj");

  // Nested '{' and multiple escaped "}}" pairs inside a braced value.
  std::string multi_brace_str = "Key={{a}};b}}}}};Next=1;";
  StatusRecordOr<Section> multi_status = ParseConnectionString(multi_brace_str);
  ASSERT_STATUS_RECORD_OK(multi_status);
  EXPECT_EQ(multi_status->size(), 2);
  EXPECT_EQ(multi_status->at("Key"), "{a};b}}");
  EXPECT_EQ(multi_status->at("Next"), "1");

  // Escaped "}}" inside a braced value without ';' is unescaped consistently
  // with braced values containing ';'.
  std::string no_semi_str = "Key={a}}b};Next=1;";
  StatusRecordOr<Section> no_semi_status = ParseConnectionString(no_semi_str);
  ASSERT_STATUS_RECORD_OK(no_semi_status);
  EXPECT_EQ(no_semi_status->size(), 2);
  EXPECT_EQ(no_semi_status->at("Key"), "a}b");
  EXPECT_EQ(no_semi_status->at("Next"), "1");

  std::string no_semi_eof_str = "Key={a}}b}";
  StatusRecordOr<Section> no_semi_eof_status =
      ParseConnectionString(no_semi_eof_str);
  ASSERT_STATUS_RECORD_OK(no_semi_eof_status);
  EXPECT_EQ(no_semi_eof_status->size(), 1);
  EXPECT_EQ(no_semi_eof_status->at("Key"), "a}b");

  std::string with_semi_str = "Key={a}}b;c};Next=1;";
  StatusRecordOr<Section> with_semi_status =
      ParseConnectionString(with_semi_str);
  ASSERT_STATUS_RECORD_OK(with_semi_status);
  EXPECT_EQ(with_semi_status->size(), 2);
  EXPECT_EQ(with_semi_status->at("Key"), "a}b;c");
  EXPECT_EQ(with_semi_status->at("Next"), "1");

  // Non-whitespace trailing characters after closing brace before ';' are
  // rejected whether or not the braced value contains ';'.
  std::string bad_trailing_str =
      "DefaultDataset={ds;Evil=1}junk;OAuthMechanism=2;";
  StatusRecordOr<Section> bad_status = ParseConnectionString(bad_trailing_str);
  EXPECT_THAT(bad_status,
              StatusRecordIs(SQLStates::k_HY000(), HasSubstr("Invalid")));

  std::string bad_trailing_no_semi_str =
      "DefaultDataset={ds}junk;OAuthMechanism=2;";
  StatusRecordOr<Section> bad_no_semi_status =
      ParseConnectionString(bad_trailing_no_semi_str);
  EXPECT_THAT(bad_no_semi_status,
              StatusRecordIs(SQLStates::k_HY000(), HasSubstr("Invalid")));

  // Unclosed leading '{' on standard attributes is rejected per the ODBC spec.
  std::string unclosed_mid = "a={unclosed;b=2;";
  EXPECT_THAT(ParseConnectionString(unclosed_mid),
              StatusRecordIs(SQLStates::k_HY000(), HasSubstr("Invalid")));

  std::string unclosed_eof = "a={unclosed";
  EXPECT_THAT(ParseConnectionString(unclosed_eof),
              StatusRecordIs(SQLStates::k_HY000(), HasSubstr("Invalid")));
}

TEST(Parsing, ParseConnectionStringCaseInsensitiveDuplicateFields) {
  // PascalCase before lowercase (where lowercase sorts after PascalCase in
  // ASCII).
  std::string conn_str =
      "PrivateServiceConnectUris=good;"
      "privateserviceconnecturis=evil;"
      "PRIVATESERVICECONNECTURIS=other;";
  StatusRecordOr<Section> status = ParseConnectionString(conn_str);
  ASSERT_STATUS_RECORD_OK(status);
  EXPECT_EQ(status->size(), 1);
  EXPECT_EQ(status->at("PrivateServiceConnectUris"), "good");

  // UPPERCASE before lowercase.
  std::string upper_first = "CATALOG=first;catalog=second;";
  StatusRecordOr<Section> upper_status = ParseConnectionString(upper_first);
  ASSERT_STATUS_RECORD_OK(upper_status);
  EXPECT_EQ(upper_status->size(), 1);
  EXPECT_EQ(upper_status->at("CATALOG"), "first");

  // lowercase before UPPERCASE.
  std::string lower_first = "catalog=first;CATALOG=second;";
  StatusRecordOr<Section> lower_status = ParseConnectionString(lower_first);
  ASSERT_STATUS_RECORD_OK(lower_status);
  EXPECT_EQ(lower_status->size(), 1);
  EXPECT_EQ(lower_status->at("catalog"), "first");

  // Empty first value does not block a later non-empty occurrence.
  std::string empty_first = "Catalog=;catalog=second;";
  StatusRecordOr<Section> empty_status = ParseConnectionString(empty_first);
  ASSERT_STATUS_RECORD_OK(empty_status);
  EXPECT_EQ(empty_status->size(), 1);
  EXPECT_EQ(empty_status->at("catalog"), "second");
}

TEST(Parsing, ParseConnectionStringBracedBackwardCompatibility) {
  // Single-level brace-wrapped JSON (e.g., BYOID_CREDENTIALSOURCE).
  std::string byoid_simple =
      R"(DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=4;)"
      R"(BYOID_CREDENTIALSOURCE={{"file":"/tmp/token.txt"}};)"
      R"(BYOID_SUBJECTTOKENTYPE=urn:ietf:params:oauth:token-type:jwt;)";
  StatusRecordOr<Section> simple_status = ParseConnectionString(byoid_simple);
  ASSERT_STATUS_RECORD_OK(simple_status);
  EXPECT_EQ(simple_status->at("DRIVER"), "Google BigQuery ODBC Driver");
  EXPECT_EQ(simple_status->at("OAuthMechanism"), "4");
  EXPECT_EQ(simple_status->at("BYOID_CREDENTIALSOURCE"),
            R"({"file":"/tmp/token.txt"})");
  EXPECT_EQ(simple_status->at("BYOID_SUBJECTTOKENTYPE"),
            "urn:ietf:params:oauth:token-type:jwt");

  // Nested brace-wrapped JSON ending with "}}}" before ';'.
  std::string byoid_nested =
      R"(BYOID_CREDENTIALSOURCE={{"file":"/tmp/token.txt",)"
      R"("format":{"type":"json","subject_token_field_name":"access_token"}}};)"
      R"(OAuthMechanism=4;)";
  StatusRecordOr<Section> nested_status = ParseConnectionString(byoid_nested);
  ASSERT_STATUS_RECORD_OK(nested_status);
  EXPECT_EQ(
      nested_status->at("BYOID_CREDENTIALSOURCE"),
      R"({"file":"/tmp/token.txt","format":{"type":"json","subject_token_field_name":"access_token"}})");
  EXPECT_EQ(nested_status->at("OAuthMechanism"), "4");

  // Nested brace-wrapped JSON at end of string without trailing ';'.
  std::string byoid_eof =
      R"(OAuthMechanism=4;BYOID_CREDENTIALSOURCE={{"file":"/tmp/token.txt",)"
      R"("format":{"type":"text"}}})";
  StatusRecordOr<Section> eof_status = ParseConnectionString(byoid_eof);
  ASSERT_STATUS_RECORD_OK(eof_status);
  EXPECT_EQ(eof_status->at("BYOID_CREDENTIALSOURCE"),
            R"({"file":"/tmp/token.txt","format":{"type":"text"}})");

  // Legacy brace-wrapped JSON followed by a braced attribute (e.g., DRIVER).
  std::string byoid_before_braced =
      R"(BYOID_CREDENTIALSOURCE={{"file":"x"}};)"
      R"(DRIVER={Google BigQuery ODBC Driver};OAuthMechanism=4;)";
  StatusRecordOr<Section> before_braced_status =
      ParseConnectionString(byoid_before_braced);
  ASSERT_STATUS_RECORD_OK(before_braced_status);
  EXPECT_EQ(before_braced_status->size(), 3);
  EXPECT_EQ(before_braced_status->at("BYOID_CREDENTIALSOURCE"),
            R"({"file":"x"})");
  EXPECT_EQ(before_braced_status->at("DRIVER"), "Google BigQuery ODBC Driver");
  EXPECT_EQ(before_braced_status->at("OAuthMechanism"), "4");

  // Case-insensitive attribute name with nested JSON followed by a braced
  // attribute.
  std::string byoid_lower_nested_before_braced =
      R"(byoid_credentialsource={{"file":"/tmp/token.txt",)"
      R"("format":{"type":"json"}}};DRIVER={Google BigQuery ODBC Driver};)";
  StatusRecordOr<Section> lower_nested_status =
      ParseConnectionString(byoid_lower_nested_before_braced);
  ASSERT_STATUS_RECORD_OK(lower_nested_status);
  EXPECT_EQ(lower_nested_status->size(), 2);
  EXPECT_EQ(lower_nested_status->at("byoid_credentialsource"),
            R"({"file":"/tmp/token.txt","format":{"type":"json"}})");
  EXPECT_EQ(lower_nested_status->at("DRIVER"), "Google BigQuery ODBC Driver");

  // Unbraced value containing a literal closing brace preserves legacy
  // behavior.
  std::string unmatched_close = "a=trailing};b=2;";
  StatusRecordOr<Section> unmatched_status =
      ParseConnectionString(unmatched_close);
  ASSERT_STATUS_RECORD_OK(unmatched_status);
  EXPECT_EQ(unmatched_status->at("a"), "trailing}");
  EXPECT_EQ(unmatched_status->at("b"), "2");
}

TEST(FilterUsingOdbcRegex, UseBaseRegex) {
  auto regex = CastOdbcRegexToCppRegex("abcde");

  EXPECT_EQ("abcde", regex);
  re2::RE2 odbc_regex(regex);
  EXPECT_TRUE(re2::RE2::FullMatch("abcde", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("abcd", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("abcd1", odbc_regex));
}

TEST(FilterUsingOdbcRegex, UsePercent) {
  auto regex = CastOdbcRegexToCppRegex("%abc%");

  EXPECT_EQ(".*abc.*", regex);
  re2::RE2 odbc_regex(regex);
  EXPECT_TRUE(re2::RE2::FullMatch("abcde", odbc_regex));
  EXPECT_TRUE(re2::RE2::FullMatch("abc", odbc_regex));
  EXPECT_TRUE(re2::RE2::FullMatch("00abc", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("ab1c", odbc_regex));
}

TEST(FilterUsingOdbcRegex, UsePercentWithEscapeCharacter) {
  auto regex = CastOdbcRegexToCppRegex("%a%b\\%c%");

  EXPECT_EQ(".*a.*b%c.*", regex);
  re2::RE2 odbc_regex(regex);
  EXPECT_TRUE(re2::RE2::FullMatch("ab%cde", odbc_regex));
  EXPECT_TRUE(re2::RE2::FullMatch("ab%c", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("00abc", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("ab1c", odbc_regex));
}

TEST(FilterUsingOdbcRegex, UseUnderscore) {
  auto regex = CastOdbcRegexToCppRegex("_ab_c_");

  EXPECT_EQ(".ab.c.", regex);
  re2::RE2 odbc_regex(regex);
  EXPECT_TRUE(re2::RE2::FullMatch("0ab1c2", odbc_regex));
  EXPECT_TRUE(re2::RE2::FullMatch("_ab_c_", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("abc", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("ab0c", odbc_regex));
}

TEST(FilterUsingOdbcRegex, UseUnderscoreWithEscapeCharacter) {
  auto regex = CastOdbcRegexToCppRegex("_ab\\_c_");

  EXPECT_EQ(".ab_c.", regex);
  re2::RE2 odbc_regex(regex);
  EXPECT_TRUE(re2::RE2::FullMatch("0ab_c2", odbc_regex));
  EXPECT_TRUE(re2::RE2::FullMatch("_ab_c_", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("0ab1c2", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("ab_c", odbc_regex));
}

TEST(FilterUsingOdbcRegex, UseComplexPattern) {
  auto regex = CastOdbcRegexToCppRegex("\\%abc\\_def_ghi%");

  EXPECT_EQ("%abc_def.ghi.*", regex);
  re2::RE2 odbc_regex(regex);
  EXPECT_TRUE(re2::RE2::FullMatch("%abc_def0ghi", odbc_regex));
  EXPECT_TRUE(re2::RE2::FullMatch("%abc_def0ghi11111", odbc_regex));
  EXPECT_TRUE(re2::RE2::FullMatch("%abc_def_ghi___", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("abc_def0ghi", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("%abc_defghi", odbc_regex));
  EXPECT_FALSE(re2::RE2::FullMatch("%abc_def00ghi", odbc_regex));
}

TEST(SplitTableTypes, SplitZeroTypes) {
  std::vector<std::string> types = SplitTableTypes("  ");

  EXPECT_EQ(1, types.size());
  EXPECT_EQ("", types[0]);
}

TEST(SplitTableTypes, SplitTwoTypesWithSpaces) {
  std::vector<std::string> types = SplitTableTypes(" TABLE , VIEW ");

  EXPECT_EQ(2, types.size());
  EXPECT_EQ("TABLE", types[0]);
  EXPECT_EQ("VIEW", types[1]);
}

TEST(SplitTableTypes, SplitTwoTypesWithQuotes) {
  std::vector<std::string> types = SplitTableTypes(" ' TABLE ' , ' VIEW ' ");

  EXPECT_EQ(2, types.size());
  EXPECT_EQ("TABLE", types[0]);
  EXPECT_EQ("VIEW", types[1]);
}

TEST(SplitTableTypes, SplitTwoTypesWithOneQuote) {
  std::vector<std::string> types = SplitTableTypes(" ' TABLE  ,  VIEW ' ");

  EXPECT_EQ(2, types.size());
  EXPECT_EQ("' TABLE", types[0]);
  EXPECT_EQ("VIEW '", types[1]);
}

TEST(UnicodeConversion, SuccessBqConvertSQLWCHARToString) {
  std::wstring query(
      L"INSERT INTO INTEGRATION_TESTS.Test_Table VALUES(4, 'अच्छा', 28)");
  std::vector<SQLWCHAR> sql_w_str(query.begin(), query.end());
  sql_w_str.emplace_back(L'\0');

  SQLWCHAR* statement_text = sql_w_str.data();

  SQLINTEGER length = sql_w_str.size();

  auto result_str = BqConvertSQLWCHARToString(statement_text, length);

  EXPECT_STREQ("INSERT INTO INTEGRATION_TESTS.Test_Table VALUES(4, 'अच्छा', 28)",
               result_str->c_str());
  auto result_wstr = Utf8ToUtf16(*result_str);
  EXPECT_STREQ(query.data(), result_wstr->data());
}

TEST(BqConvertSQLWCHARToString, SuccessEmptystring) {
  std::wstring str;
  std::vector<SQLWCHAR> sql_w_str(str.begin(), str.end());
  sql_w_str.emplace_back(L'\0');

  SQLWCHAR* statement_text = sql_w_str.data();

  SQLINTEGER length = sql_w_str.size();

  auto result_str = BqConvertSQLWCHARToString(statement_text, length);

  EXPECT_STREQ("", result_str->c_str());
}

TEST(BqConvertSQLWCHARToString, SqllenLength) {
  std::wstring query(L"SELECT 123");
  std::vector<SQLWCHAR> sql_w_str(query.begin(), query.end());
  sql_w_str.emplace_back(L'\0');

  SQLLEN full_len = static_cast<SQLLEN>(query.size());
  auto full_res = BqConvertSQLWCHARToString(sql_w_str.data(), full_len);
  ASSERT_STATUS_RECORD_OK(full_res);
  EXPECT_EQ(*full_res, "SELECT 123");

  SQLLEN prefix_len = 6;
  auto prefix_res = BqConvertSQLWCHARToString(sql_w_str.data(), prefix_len);
  ASSERT_STATUS_RECORD_OK(prefix_res);
  EXPECT_EQ(*prefix_res, "SELECT");

  SQLLEN nts_len = SQL_NTS;
  auto nts_res = BqConvertSQLWCHARToString(sql_w_str.data(), nts_len);
  ASSERT_STATUS_RECORD_OK(nts_res);
  EXPECT_EQ(*nts_res, "SELECT 123");
}

TEST(BqConvertSQLWCHARToString, RejectsNegativeLengthOtherThanSqlNts) {
  std::wstring query(L"SELECT 1");
  std::vector<SQLWCHAR> sql_w_str(query.begin(), query.end());
  sql_w_str.emplace_back(L'\0');

  for (SQLLEN bad_len :
       {SQLLEN{-1}, SQLLEN{-5}, std::numeric_limits<SQLLEN>::min()}) {
    auto res = BqConvertSQLWCHARToString(sql_w_str.data(), bad_len);
    EXPECT_THAT(res, StatusRecordIs(SQLStates::k_HY090(),
                                    "Invalid string or buffer length"));
  }
}

TEST(IsValidStringLength, AcceptsNonNegativeAndSqlNtsRejectsOtherNegatives) {
  EXPECT_TRUE(IsValidStringLength(0));
  EXPECT_TRUE(IsValidStringLength(1));
  EXPECT_TRUE(IsValidStringLength(1024));
  EXPECT_TRUE(IsValidStringLength(SQL_NTS));

  EXPECT_FALSE(IsValidStringLength(-1));
  EXPECT_FALSE(IsValidStringLength(-2));
  EXPECT_FALSE(IsValidStringLength(-4));
  EXPECT_FALSE(IsValidStringLength(std::numeric_limits<SQLINTEGER>::min()));
}

TEST(SqlCharToString, NullPointerReturnsDefault) {
  EXPECT_EQ(SqlCharToString(nullptr, 0), "");
  EXPECT_EQ(SqlCharToString(nullptr, SQL_NTS), "");
  EXPECT_EQ(SqlCharToString(nullptr, 10, "%"), "%");
  EXPECT_EQ(SqlCharToString(nullptr, 0, "%"), "%");
}

TEST(SqlCharToString, HonorsExplicitLengthWithoutNulTerminator) {
  std::vector<SQLCHAR> non_nul = {'m', 'y', '_', 't', 'b'};
  EXPECT_EQ(SqlCharToString(non_nul.data(), 5), "my_tb");
  EXPECT_EQ(SqlCharToString(non_nul.data(), 2), "my");
}

TEST(SqlCharToString, StopsAtEmbeddedNul) {
  SQLCHAR const buf[] = {'a', 'b', '\0', 'c', 'd'};
  EXPECT_EQ(SqlCharToString(buf, 5), "ab");
  SQLCHAR const leading_nul[] = {'\0', 'x', 'y'};
  EXPECT_EQ(SqlCharToString(leading_nul, 3), "");
}

TEST(SqlCharToString, ZeroAndInvalidNegativeLengthsReturnEmpty) {
  std::vector<SQLCHAR> non_nul = {'x', 'y', 'z'};
  EXPECT_EQ(SqlCharToString(non_nul.data(), 0, "%"), "");
  EXPECT_EQ(SqlCharToString(non_nul.data(), -5, "%"), "");
}

TEST(SqlCharToString, SqlNtsReadsUntilTerminator) {
  SQLCHAR const buf[] = "hello";
  EXPECT_EQ(SqlCharToString(buf, SQL_NTS), "hello");
  SQLCHAR const empty[] = "";
  EXPECT_EQ(SqlCharToString(empty, SQL_NTS, "%"), "");
}

TEST(BqConvertSQLWCHARToString, RejectsInvalidNegativeLengthsWithHy090) {
  std::vector<SQLWCHAR> buf = {'a', 'b', 'c'};
  for (SQLINTEGER bad_len :
       {-1, -2, -5, std::numeric_limits<SQLINTEGER>::min()}) {
    auto res = BqConvertSQLWCHARToString(buf.data(), bad_len);
    ASSERT_FALSE(res.Ok()) << "bad_len=" << bad_len;
    EXPECT_EQ(res.GetStatusRecord().sql_state, SQLStates::k_HY090());
  }
}

TEST(BqConvertSQLWCHARToString, ZeroLengthReturnsEmptyWithoutReadingBuffer) {
  std::vector<SQLWCHAR> non_nul = {'a', 'b', 'c'};
  auto res = BqConvertSQLWCHARToString(non_nul.data(), 0);
  ASSERT_STATUS_RECORD_OK(res);
  EXPECT_EQ(*res, "");
}

TEST(BqConvertSQLWCHARToString, HonorsExplicitLengthAndEmbeddedNul) {
  std::vector<SQLWCHAR> non_nul = {'t', 'a', 'b', 'l', 'e', 'X', 'Y'};
  auto sliced = BqConvertSQLWCHARToString(non_nul.data(), 5);
  ASSERT_STATUS_RECORD_OK(sliced);
  EXPECT_EQ(*sliced, "table");

  std::vector<SQLWCHAR> with_nul = {'a', 'b', 0, 'c', 'd'};
  auto stopped = BqConvertSQLWCHARToString(with_nul.data(), 5);
  ASSERT_STATUS_RECORD_OK(stopped);
  EXPECT_EQ(*stopped, "ab");

  auto preserved = BqConvertSQLWCHARToString(with_nul.data(), 5,
                                             /*stop_at_nul=*/false);
  ASSERT_STATUS_RECORD_OK(preserved);
  EXPECT_EQ(*preserved, std::string("ab\0cd", 5));

  auto nts = BqConvertSQLWCHARToString(with_nul.data(), SQL_NTS,
                                       /*stop_at_nul=*/false);
  ASSERT_STATUS_RECORD_OK(nts);
  EXPECT_EQ(*nts, "ab");
}

#ifndef _WIN32
TEST(BqConvertSQLWCHARToString, HonorsLengthsAcrossWireEncodings) {
  struct EncodingGuard {
    ~EncodingGuard() { SetWcharEncodingFromConfig(""); }
  } guard;

  // UTF-32LE
  SetWcharEncodingFromConfig("UTF-32LE");
  {
    std::vector<uint32_t> slice = {'a', 'b', 'c', 0x00E9, 'X'};
    auto res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), 4);
    ASSERT_STATUS_RECORD_OK(res);
    EXPECT_EQ(*res, "abc\xC3\xA9");

    auto zero_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), 0);
    ASSERT_STATUS_RECORD_OK(zero_res);
    EXPECT_EQ(*zero_res, "");

    auto neg_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), -5);
    ASSERT_FALSE(neg_res.Ok());
    EXPECT_EQ(neg_res.GetStatusRecord().sql_state, SQLStates::k_HY090());

    std::vector<uint32_t> embedded = {'h', 'i', 0, 'z'};
    auto nul_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(embedded.data()), 4);
    ASSERT_STATUS_RECORD_OK(nul_res);
    EXPECT_EQ(*nul_res, "hi");

    auto preserved = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(embedded.data()), 4,
        /*stop_at_nul=*/false);
    ASSERT_STATUS_RECORD_OK(preserved);
    EXPECT_EQ(*preserved, std::string("hi\0z", 4));
  }

  // UTF-16LE
  SetWcharEncodingFromConfig("UTF-16LE");
  {
    std::vector<uint16_t> slice = {'a', 'b', 'c', 0x00E9, 'X'};
    auto res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), 4);
    ASSERT_STATUS_RECORD_OK(res);
    EXPECT_EQ(*res, "abc\xC3\xA9");

    auto zero_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), 0);
    ASSERT_STATUS_RECORD_OK(zero_res);
    EXPECT_EQ(*zero_res, "");

    auto neg_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), -5);
    ASSERT_FALSE(neg_res.Ok());
    EXPECT_EQ(neg_res.GetStatusRecord().sql_state, SQLStates::k_HY090());

    std::vector<uint16_t> embedded = {'h', 'i', 0, 'z'};
    auto nul_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(embedded.data()), 4);
    ASSERT_STATUS_RECORD_OK(nul_res);
    EXPECT_EQ(*nul_res, "hi");

    auto preserved = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(embedded.data()), 4,
        /*stop_at_nul=*/false);
    ASSERT_STATUS_RECORD_OK(preserved);
    EXPECT_EQ(*preserved, std::string("hi\0z", 4));
  }

  // UTF-8
  SetWcharEncodingFromConfig("UTF-8");
  {
    std::vector<char> slice = {'a', 'b', 'c', '\xC3', '\xA9', 'X'};
    auto res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), 5);
    ASSERT_STATUS_RECORD_OK(res);
    EXPECT_EQ(*res, "abc\xC3\xA9");

    auto zero_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), 0);
    ASSERT_STATUS_RECORD_OK(zero_res);
    EXPECT_EQ(*zero_res, "");

    auto neg_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(slice.data()), -5);
    ASSERT_FALSE(neg_res.Ok());
    EXPECT_EQ(neg_res.GetStatusRecord().sql_state, SQLStates::k_HY090());

    std::vector<char> embedded = {'h', 'i', '\0', 'z'};
    auto nul_res = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(embedded.data()), 4);
    ASSERT_STATUS_RECORD_OK(nul_res);
    EXPECT_EQ(*nul_res, "hi");

    auto preserved = BqConvertSQLWCHARToString(
        reinterpret_cast<SQLWCHAR const*>(embedded.data()), 4,
        /*stop_at_nul=*/false);
    ASSERT_STATUS_RECORD_OK(preserved);
    EXPECT_EQ(*preserved, std::string("hi\0z", 4));
  }
}
#endif  // !_WIN32

TEST(UnicodeConversion, SuccessUtf16ToUtf8) {
  std::wstring wstr = L"आपका स्वागत है";
  std::vector<wchar_t> sql_w_str(wstr.begin(), wstr.end());
  sql_w_str.emplace_back(L'\0');
  auto result_str = Utf16ToUtf8(sql_w_str.data());
  ASSERT_STATUS_RECORD_OK(result_str);
  ASSERT_FALSE(result_str->empty());
  auto result_wstr = Utf8ToUtf16(*result_str);
  ASSERT_STATUS_RECORD_OK(result_wstr);
  EXPECT_EQ(wstr, *result_wstr);
  EXPECT_STREQ(sql_w_str.data(), result_wstr->data());
}

TEST(UnicodeConversion, SuccessUtf16ToUtf8Chinese) {
  std::wstring wstr = L"你好，先生，你好吗";
  std::vector<wchar_t> sql_w_str(wstr.begin(), wstr.end());
  sql_w_str.emplace_back(L'\0');
  auto result_str = Utf16ToUtf8(sql_w_str.data());
  ASSERT_STATUS_RECORD_OK(result_str);
  ASSERT_FALSE(result_str->empty());
  auto result_wstr = Utf8ToUtf16(*result_str);
  ASSERT_STATUS_RECORD_OK(result_wstr);
  EXPECT_EQ(wstr, *result_wstr);
  EXPECT_STREQ(sql_w_str.data(), result_wstr->data());
}

TEST(UnicodeConversion, Utf16ToUtf8ExactLengthWithoutTrailingNul) {
  std::wstring ascii_wstr = L"SELECT * FROM table_a";
  auto ascii_utf8 = Utf16ToUtf8(ascii_wstr);
  ASSERT_STATUS_RECORD_OK(ascii_utf8);
  EXPECT_EQ(*ascii_utf8, "SELECT * FROM table_a");
  EXPECT_EQ(ascii_utf8->size(), 21U);

  auto ascii_roundtrip = Utf8ToUtf16(*ascii_utf8);
  ASSERT_STATUS_RECORD_OK(ascii_roundtrip);
  EXPECT_EQ(*ascii_roundtrip, ascii_wstr);
  EXPECT_EQ(ascii_roundtrip->size(), ascii_wstr.size());
}

TEST(UnicodeConversion, EmptyDataUtf16ToUtf8) {
  std::wstring wstr;
  std::vector<wchar_t> sql_w_str(wstr.begin(), wstr.end());
  sql_w_str.emplace_back(L'\0');
  auto result_str = Utf16ToUtf8(sql_w_str.data());
  ASSERT_TRUE(result_str->empty());
}

TEST(DiagIdentifierString, IsDiagIdentifierStringTrue) {
  EXPECT_TRUE(IsDiagIdentifierString(SQL_DIAG_DYNAMIC_FUNCTION));
  EXPECT_TRUE(IsDiagIdentifierString(SQL_DIAG_CONNECTION_NAME));
  EXPECT_TRUE(IsDiagIdentifierString(SQL_DIAG_SERVER_NAME));
}

TEST(DiagIdentifierString, IsDiagIdentifierStringFalse) {
  EXPECT_FALSE(IsDiagIdentifierString(SQL_DIAG_DYNAMIC_FUNCTION_CODE));
}

TEST(IsFieldIdentifierString, IsFieldIdentifierStringTrue) {
  EXPECT_TRUE(IsFieldIdentifierString(SQL_DESC_BASE_COLUMN_NAME));
  EXPECT_TRUE(IsFieldIdentifierString(SQL_DESC_BASE_TABLE_NAME));
  EXPECT_TRUE(IsFieldIdentifierString(SQL_DESC_CATALOG_NAME));
}

TEST(IsFieldIdentifierString, IsFieldIdentifierStringFalse) {
  EXPECT_FALSE(IsFieldIdentifierString(SQL_DESC_MAXIMUM_SCALE));
}

TEST(ParseStringToInteger, ParseStringToIntegerValid) {
  std::string str = "16384";
  auto status = ParseStringToInteger(str);
  EXPECT_EQ(*status, 16384);
}

TEST(ParseStringToInteger, ParseStringToIntegerLargeValue) {
  std::string str = "4294967296";
  auto status = ParseStringToInteger(str);
  EXPECT_THAT(status,
              StatusRecordIs(SQLStates::k_HY000(),
                             HasSubstr("Input value value is too large")));
}

TEST(ParseStringToInteger, ParseStringToIntegerInvalid) {
  std::string str = "abc";
  auto status = ParseStringToInteger(str);
  EXPECT_THAT(status,
              StatusRecordIs(SQLStates::k_HY000(),
                             HasSubstr("Input value must be an integer")));
}

TEST(ParseStringToInt64, ParseStringToInt64Valid) {
  // A value beyond the range of SQLUINTEGER, which is why this overload exists.
  std::string str = "1099511627776";
  auto status = ParseStringToInt64(str);
  EXPECT_EQ(*status, 1099511627776);
}

TEST(ParseStringToInt64, ParseStringToInt64Empty) {
  std::string str;
  auto status = ParseStringToInt64(str);
  EXPECT_EQ(*status, 0);
}

TEST(ParseStringToInt64, ParseStringToInt64TooLarge) {
  std::string str = "99999999999999999999";
  auto status = ParseStringToInt64(str);
  EXPECT_THAT(status,
              StatusRecordIs(SQLStates::k_HY000(),
                             HasSubstr("Input value value is too large")));
}

TEST(ParseStringToInt64, ParseStringToInt64Invalid) {
  std::string str = "abc";
  auto status = ParseStringToInt64(str);
  EXPECT_THAT(status,
              StatusRecordIs(SQLStates::k_HY000(),
                             HasSubstr("Input value must be an integer")));
}

TEST(IsInfoTypeString, IsInfoTypeStringTrue) {
  EXPECT_TRUE(IsInfoTypeString(SQL_CATALOG_NAME));
  EXPECT_TRUE(IsInfoTypeString(SQL_CATALOG_NAME_SEPARATOR));
  EXPECT_TRUE(IsInfoTypeString(SQL_COLLATION_SEQ));
}

TEST(IsInfoTypeString, IsInfoTypeStringFalse) {
  EXPECT_FALSE(IsInfoTypeString(SQL_INDEX_KEYWORDS));
}

TEST(CheckTargetType, CheckTargetTypeTrue) {
  EXPECT_TRUE(CheckTargetType(SQL_C_CHAR));
  EXPECT_TRUE(CheckTargetType(SQL_C_FLOAT));
  EXPECT_TRUE(CheckTargetType(SQL_C_TYPE_DATE));
}

TEST(CheckTargetType, CheckTargetTypeFalse) {
  EXPECT_FALSE(CheckTargetType(SQL_C_DATE));
}

TEST(IsSearchPatternArgument, SearchPatternPercent) {
  EXPECT_TRUE(IsSearchPatternArgument("%"));
}

TEST(IsSearchPatternArgument, SearchPatternUnderscore) {
  EXPECT_TRUE(IsSearchPatternArgument("_"));
}

TEST(IsSearchPatternArgument, SearchPatternEscape) {
  EXPECT_TRUE(IsSearchPatternArgument("\\"));
}

TEST(IsSearchPatternArgument, OrdinaryArgument) {
  EXPECT_FALSE(IsSearchPatternArgument("ordinary"));
}

TEST(IsQuotedIDArgument, SingleQuote) {
  EXPECT_TRUE(IsQuotedIDArgument("'arg'"));
}

TEST(IsQuotedIDArgument, DoubleQuotes) {
  EXPECT_TRUE(IsQuotedIDArgument("\"arg\""));
}

TEST(IsQuotedIDArgument, NoQuotes) { EXPECT_FALSE(IsQuotedIDArgument("arg")); }

TEST(RemoveQuotes, SingleQuote) {
  std::string in("'test'");
  RemoveQuotes(in);
  EXPECT_EQ(in, "test");
}

TEST(RemoveQuotes, DoubleQuotes) {
  std::string in("\"test\"");
  RemoveQuotes(in);
  EXPECT_EQ(in, "test");
}

TEST(RemoveQuotes, NoQuotes) {
  std::string in("test");
  RemoveQuotes(in);
  EXPECT_EQ(in, "test");

  RemoveQuotes(in);
  EXPECT_EQ(in, "test");
}

TEST(SanitizeIdentifierArgument, QuotedArgumentSingleQuote) {
  std::string arg("      'test'     ");
  SanitizeIdentifierArgument(arg);
  EXPECT_EQ(arg, "test");
}

TEST(SanitizeIdentifierArgument, QuotedArgumentDoubleQuotes) {
  std::string arg("      \"test\"     ");
  SanitizeIdentifierArgument(arg);
  EXPECT_EQ(arg, "test");
}

TEST(SanitizeIdentifierArgument, ArgumentWithoutQuotes) {
  std::string arg(" test     ");
  SanitizeIdentifierArgument(arg);
  EXPECT_EQ(arg, " TEST");
}

TEST(PopulateOutputConnectionString, Success) {
  SQLCHAR out_conn_str[50] = {0};
  SQLSMALLINT out_conn_str_len;
  std::string conn_string = "DSN=SampleDSN";

  auto result = PopulateOutputConnectionString(
      out_conn_str, sizeof(out_conn_str), &out_conn_str_len, conn_string);

  EXPECT_EQ(result.ok(), true);
  EXPECT_STREQ(reinterpret_cast<char*>(out_conn_str), "DSN=SampleDSN;");
  EXPECT_EQ(out_conn_str_len, strlen("DSN=SampleDSN;"));
}

TEST(PopulateOutputConnectionString, FailTruncated) {
  SQLCHAR out_conn_str[10] = {0};
  SQLSMALLINT out_conn_str_len;
  std::string conn_string = "DSN=SampleDSN";

  auto result = PopulateOutputConnectionString(
      out_conn_str, sizeof(out_conn_str), &out_conn_str_len, conn_string);

  EXPECT_EQ(result.sql_state, SQLStates::k_01004());
  EXPECT_EQ(result.message, "String data, right truncated");

  EXPECT_STREQ(reinterpret_cast<char*>(out_conn_str), "DSN=Sampl");
  EXPECT_NE(out_conn_str_len, conn_string.size());
}

TEST(PopulateOutputConnectionString, EmptyConnectionString) {
  SQLCHAR out_conn_str[10] = {0};
  SQLSMALLINT out_conn_str_len;
  std::string conn_string;

  auto result = PopulateOutputConnectionString(
      out_conn_str, sizeof(out_conn_str), &out_conn_str_len, conn_string);

  EXPECT_EQ(result.ok(), false);
  EXPECT_EQ(result.sql_state, SQLStates::k_HY000());
  EXPECT_EQ(result.message, "Invalid Connection String");
}

TEST(PopulateOutputConnectionString, FailNegativeBufferLength) {
  SQLCHAR guard[16];
  std::memset(guard, 0xAA, sizeof(guard));
  SQLSMALLINT out_conn_str_len = -99;
  std::string conn_string = "DSN=SampleDSN";

  auto result = PopulateOutputConnectionString(guard + 4, -1, &out_conn_str_len,
                                               conn_string);

  EXPECT_FALSE(result.ok());
  EXPECT_EQ(result.sql_state, SQLStates::k_HY090());
  for (unsigned char byte : guard) {
    EXPECT_EQ(byte, 0xAA);
  }
}

TEST(PopulateOutputConnectionString, ZeroBufferLengthDoesNotUnderflowOrWrite) {
  SQLCHAR guard[16];
  std::memset(guard, 0xAA, sizeof(guard));
  SQLSMALLINT out_conn_str_len = 0;
  std::string conn_string = "DSN=SampleDSN";

  auto result = PopulateOutputConnectionString(guard + 4, 0, &out_conn_str_len,
                                               conn_string);

  EXPECT_FALSE(result.ok());
  EXPECT_EQ(result.sql_state, SQLStates::k_01004());
  EXPECT_EQ(out_conn_str_len,
            static_cast<SQLSMALLINT>(strlen("DSN=SampleDSN;")));
  for (unsigned char byte : guard) {
    EXPECT_EQ(byte, 0xAA);
  }
}

TEST(PopulateOutputConnectionString, NullBufferReportsLengthWithoutCrash) {
  SQLSMALLINT out_conn_str_len = 0;
  std::string conn_string = "DSN=SampleDSN";

  auto result = PopulateOutputConnectionString(nullptr, 10, &out_conn_str_len,
                                               conn_string);

  EXPECT_TRUE(result.ok());
  EXPECT_EQ(out_conn_str_len,
            static_cast<SQLSMALLINT>(strlen("DSN=SampleDSN;")));

  auto null_both_result =
      PopulateOutputConnectionString(nullptr, 0, nullptr, conn_string);
  EXPECT_TRUE(null_both_result.ok());
}

TEST(SaturatingLengthTest, ClampsToSignedTargetMax) {
  EXPECT_EQ(SaturatingLength<SQLSMALLINT>(42), 42);
  EXPECT_EQ(
      SaturatingLength<SQLSMALLINT>(
          static_cast<size_t>(std::numeric_limits<SQLSMALLINT>::max()) + 100),
      std::numeric_limits<SQLSMALLINT>::max());

  EXPECT_EQ(SaturatingLength<SQLINTEGER>(42), 42);
  if constexpr (sizeof(size_t) > sizeof(SQLINTEGER)) {
    EXPECT_EQ(
        SaturatingLength<SQLINTEGER>(
            static_cast<size_t>(std::numeric_limits<SQLINTEGER>::max()) + 100),
        std::numeric_limits<SQLINTEGER>::max());
  }
}

TEST(BoundedCharLengthTest, StopsAtEmbeddedNulOrMaxUnits) {
  char const embedded_nul[] = {'a', 'b', '\0', 'c', 'd'};
  EXPECT_EQ(BoundedCharLength<char>(embedded_nul, sizeof(embedded_nul)), 2U);
  EXPECT_EQ(BoundedCharLength<char>(embedded_nul, 1), 1U);

  uint16_t const utf16_no_nul[] = {'A', 'B', 'C'};
  EXPECT_EQ(BoundedCharLength<uint16_t>(utf16_no_nul, 3), 3U);

  uint32_t const utf32_with_nul[] = {'X', 0, 'Y'};
  EXPECT_EQ(BoundedCharLength<uint32_t>(utf32_with_nul, 3), 1U);
}

TEST(ValidateConnectionStringBuffersTest, AcceptsValidAndRejectsNegative) {
  EXPECT_TRUE(ValidateConnectionStringBuffers(SQL_NTS, 0).ok());
  EXPECT_TRUE(ValidateConnectionStringBuffers(0, 128).ok());
  EXPECT_TRUE(ValidateConnectionStringBuffers(16, 16).ok());

  auto neg_in = ValidateConnectionStringBuffers(-2, 16);
  EXPECT_FALSE(neg_in.ok());
  EXPECT_EQ(neg_in.sql_state, SQLStates::k_HY090());

  auto neg_out = ValidateConnectionStringBuffers(SQL_NTS, -1);
  EXPECT_FALSE(neg_out.ok());
  EXPECT_EQ(neg_out.sql_state, SQLStates::k_HY090());

  auto custom_msg = ValidateInputStringLength(-5, "Custom message");
  EXPECT_FALSE(custom_msg.ok());
  EXPECT_EQ(custom_msg.sql_state, SQLStates::k_HY090());
  EXPECT_EQ(custom_msg.message, "Custom message");
}

TEST(PopulateOutputConnectionString, OneByteBufferWritesOnlyNulTerminator) {
  SQLCHAR guard[16];
  std::memset(guard, 0xAA, sizeof(guard));
  SQLSMALLINT out_conn_str_len = 0;
  std::string conn_string = "DSN=SampleDSN";

  auto result = PopulateOutputConnectionString(guard + 4, 1, &out_conn_str_len,
                                               conn_string);

  EXPECT_FALSE(result.ok());
  EXPECT_EQ(result.sql_state, SQLStates::k_01004());
  EXPECT_EQ(out_conn_str_len,
            static_cast<SQLSMALLINT>(strlen("DSN=SampleDSN;")));
  EXPECT_EQ(guard[3], 0xAA);
  EXPECT_EQ(guard[4], '\0');
  EXPECT_EQ(guard[5], 0xAA);
}

TEST(PopulateOutputConnectionString, ExactFitAndOffByOneBoundaries) {
  std::string conn_string = "DSN=SampleDSN";
  std::string const expected = "DSN=SampleDSN;";
  size_t const len = expected.size();  // 14

  // Exact fit: buflen == len + 1 succeeds and preserves surrounding guard
  // bytes.
  {
    SQLCHAR guard[24];
    std::memset(guard, 0xAA, sizeof(guard));
    SQLSMALLINT out_conn_str_len = 0;
    auto result = PopulateOutputConnectionString(
        guard + 2, static_cast<SQLSMALLINT>(len + 1), &out_conn_str_len,
        conn_string);
    EXPECT_TRUE(result.ok());
    EXPECT_EQ(out_conn_str_len, static_cast<SQLSMALLINT>(len));
    EXPECT_EQ(std::string(reinterpret_cast<char const*>(guard + 2)), expected);
    EXPECT_EQ(guard[1], 0xAA);
    EXPECT_EQ(guard[2 + len + 1], 0xAA);
  }

  // Off by one: buflen == len truncates by 1 char and returns 01004.
  {
    SQLCHAR guard[24];
    std::memset(guard, 0xAA, sizeof(guard));
    SQLSMALLINT out_conn_str_len = 0;
    auto result =
        PopulateOutputConnectionString(guard + 2, static_cast<SQLSMALLINT>(len),
                                       &out_conn_str_len, conn_string);
    EXPECT_FALSE(result.ok());
    EXPECT_EQ(result.sql_state, SQLStates::k_01004());
    EXPECT_EQ(out_conn_str_len, static_cast<SQLSMALLINT>(len));
    EXPECT_EQ(std::string(reinterpret_cast<char const*>(guard + 2)),
              expected.substr(0, len - 1));
    EXPECT_EQ(guard[1], 0xAA);
    EXPECT_EQ(guard[2 + len], 0xAA);
  }
}

TEST(PopulateOutputConnectionString, EmptyStringWithIsConnStrEmptyFalse) {
  std::string empty_conn;

  // 1-byte buffer: fits NUL terminator and succeeds with length 0.
  {
    SQLCHAR guard[8];
    std::memset(guard, 0xAA, sizeof(guard));
    SQLSMALLINT out_conn_str_len = -1;
    auto result = PopulateOutputConnectionString(guard + 2, 1,
                                                 &out_conn_str_len, empty_conn,
                                                 /*is_conn_str_empty=*/false);
    EXPECT_TRUE(result.ok());
    EXPECT_EQ(out_conn_str_len, 0);
    EXPECT_EQ(guard[1], 0xAA);
    EXPECT_EQ(guard[2], '\0');
    EXPECT_EQ(guard[3], 0xAA);
  }

  // 0-byte non-null buffer: cannot fit NUL terminator -> 01004, writes nothing.
  {
    SQLCHAR guard[8];
    std::memset(guard, 0xAA, sizeof(guard));
    SQLSMALLINT out_conn_str_len = -1;
    auto result = PopulateOutputConnectionString(guard + 2, 0,
                                                 &out_conn_str_len, empty_conn,
                                                 /*is_conn_str_empty=*/false);
    EXPECT_FALSE(result.ok());
    EXPECT_EQ(result.sql_state, SQLStates::k_01004());
    EXPECT_EQ(out_conn_str_len, 0);
    for (unsigned char byte : guard) {
      EXPECT_EQ(byte, 0xAA);
    }
  }

  // Larger non-null buffer: writes only NUL without appending ';'.
  {
    SQLCHAR guard[20];
    std::memset(guard, 0xAA, sizeof(guard));
    SQLSMALLINT out_conn_str_len = -1;
    auto result = PopulateOutputConnectionString(guard + 2, 16,
                                                 &out_conn_str_len, empty_conn,
                                                 /*is_conn_str_empty=*/false);
    EXPECT_TRUE(result.ok());
    EXPECT_EQ(out_conn_str_len, 0);
    EXPECT_EQ(guard[1], 0xAA);
    EXPECT_EQ(guard[2], '\0');
    EXPECT_EQ(guard[3], 0xAA);
  }

  // nullptr output buffer with length pointer: succeeds with length 0.
  {
    SQLSMALLINT out_conn_str_len = -1;
    auto result = PopulateOutputConnectionString(nullptr, 0, &out_conn_str_len,
                                                 empty_conn,
                                                 /*is_conn_str_empty=*/false);
    EXPECT_TRUE(result.ok());
    EXPECT_EQ(out_conn_str_len, 0);
  }

  // nullptr output buffer and nullptr length pointer: succeeds without writing.
  {
    auto result =
        PopulateOutputConnectionString(nullptr, 0, nullptr, empty_conn,
                                       /*is_conn_str_empty=*/false);
    EXPECT_TRUE(result.ok());
  }
}

TEST(PopulateOutputConnectionString, TruncationPreservesUtf8Boundaries) {
  struct BoundaryCase {
    SQLSMALLINT buflen;
    char const* expected_out;
    bool expect_ok;
  };
  auto check_cases = [](std::string conn_string, SQLSMALLINT full_len,
                        std::vector<BoundaryCase> const& cases) {
    for (BoundaryCase const& tc : cases) {
      std::vector<SQLCHAR> guard(static_cast<size_t>(tc.buflen) + 4, 0xAA);
      SQLSMALLINT out_conn_str_len = -1;
      auto result = PopulateOutputConnectionString(
          guard.data() + 2, tc.buflen, &out_conn_str_len, conn_string);
      EXPECT_EQ(out_conn_str_len, full_len) << "buflen=" << tc.buflen;
      if (tc.expect_ok) {
        EXPECT_TRUE(result.ok()) << "buflen=" << tc.buflen;
      } else {
        EXPECT_EQ(result.sql_state, SQLStates::k_01004())
            << "buflen=" << tc.buflen;
        EXPECT_EQ(result.CalculateReturnCode(), SQL_SUCCESS_WITH_INFO)
            << "buflen=" << tc.buflen;
      }
      std::string const actual(reinterpret_cast<char const*>(guard.data() + 2));
      EXPECT_EQ(actual, tc.expected_out) << "buflen=" << tc.buflen;
      EXPECT_TRUE(Utf8ToUtf16(actual).Ok()) << "buflen=" << tc.buflen;
      EXPECT_EQ(guard[1], 0xAA) << "buflen=" << tc.buflen;
      EXPECT_EQ(guard[2 + actual.size()], '\0') << "buflen=" << tc.buflen;
      EXPECT_EQ(guard[2 + actual.size() + 1], 0xAA) << "buflen=" << tc.buflen;
    }
  };

  // 2-byte UTF-8: "a" + U+00E9 + ";" (4 bytes).
  check_cases("a\xC3\xA9", 4,
              std::vector<BoundaryCase>{
                  BoundaryCase{1, "", false},
                  BoundaryCase{2, "a", false},
                  BoundaryCase{3, "a", false},
                  BoundaryCase{4, "a\xC3\xA9", false},
                  BoundaryCase{5, "a\xC3\xA9;", true},
              });

  // 3-byte UTF-8: U+20AC + ";" (4 bytes).
  check_cases("\xE2\x82\xAC", 4,
              std::vector<BoundaryCase>{
                  BoundaryCase{1, "", false},
                  BoundaryCase{2, "", false},
                  BoundaryCase{3, "", false},
                  BoundaryCase{4, "\xE2\x82\xAC", false},
                  BoundaryCase{5, "\xE2\x82\xAC;", true},
              });

  // 4-byte UTF-8: "a" + U+1F600 + ";" (6 bytes).
  check_cases("a\xF0\x9F\x98\x80", 6,
              std::vector<BoundaryCase>{
                  BoundaryCase{1, "", false},
                  BoundaryCase{2, "a", false},
                  BoundaryCase{3, "a", false},
                  BoundaryCase{4, "a", false},
                  BoundaryCase{5, "a", false},
                  BoundaryCase{6, "a\xF0\x9F\x98\x80", false},
                  BoundaryCase{7, "a\xF0\x9F\x98\x80;", true},
              });
}

TEST(PopulateOutputConnectionString, TruncatesOverInt16MaxUtf8AtBoundary) {
  constexpr SQLSMALLINT kMaxLen = std::numeric_limits<SQLSMALLINT>::max();
  // "a" + 20,000 copies of U+00E9 (2 bytes each) = 40,001 bytes (40,002 with
  // trailing ';'). Index 32,766 (kMaxLen - 1) lands on the continuation byte
  // 0xA9 of the 16,383rd U+00E9, so copy_len must back up to 32,765.
  std::string conn_string = "a";
  conn_string.reserve(40002);
  for (int i = 0; i < 20000; ++i) {
    conn_string.append("\xC3\xA9");
  }

  std::vector<SQLCHAR> out_buf(static_cast<size_t>(kMaxLen), 0xAA);
  SQLSMALLINT out_conn_str_len = 0;
  auto result = PopulateOutputConnectionString(out_buf.data(), kMaxLen,
                                               &out_conn_str_len, conn_string);

  EXPECT_EQ(result.sql_state, SQLStates::k_01004());
  EXPECT_EQ(result.CalculateReturnCode(), SQL_SUCCESS_WITH_INFO);
  EXPECT_EQ(out_conn_str_len, kMaxLen);

  size_t const expected_bytes = static_cast<size_t>(kMaxLen) - 2;  // 32,765
  EXPECT_EQ(out_buf[expected_bytes], '\0');
  EXPECT_EQ(out_buf[expected_bytes + 1], 0xAA);
  std::string const actual(reinterpret_cast<char const*>(out_buf.data()));
  EXPECT_EQ(actual.size(), expected_bytes);
  auto wide = Utf8ToUtf16(actual);
  ASSERT_TRUE(wide.Ok());
  EXPECT_EQ(wide->size(), 1U + 16382U);
}

TEST(Base64Encode, Success) {
  // Empty input (nullptr, length 0)
  EXPECT_EQ(Base64Encode(nullptr, 0), "");

  // Empty string
  EXPECT_EQ(Base64Encode(reinterpret_cast<uint8_t const*>(""), 0), "");

  // Single character
  EXPECT_EQ(Base64Encode(reinterpret_cast<uint8_t const*>("A"), 1), "QQ==");

  // Two characters
  EXPECT_EQ(Base64Encode(reinterpret_cast<uint8_t const*>("AB"), 2), "QUI=");

  // Three characters
  EXPECT_EQ(Base64Encode(reinterpret_cast<uint8_t const*>("ABC"), 3), "QUJD");

  // Four characters
  EXPECT_EQ(Base64Encode(reinterpret_cast<uint8_t const*>("ABCD"), 4),
            "QUJDRA==");

  // Standard example
  EXPECT_EQ(Base64Encode(reinterpret_cast<uint8_t const*>("Man"), 3), "TWFu");

  // Binary data
  EXPECT_EQ(Base64Encode(reinterpret_cast<uint8_t const*>("\xFF\xEE\xDD"), 3),
            "/+7d");
}

TEST(Base64Encode, Failure) {
  EXPECT_NE(Base64Encode(reinterpret_cast<uint8_t const*>("ABC"), 3),
            "WRONG_OUTPUT");
  EXPECT_NE(Base64Encode(reinterpret_cast<uint8_t const*>("XYZ"), 3), "WFlh");
}

TEST(Base64Encode, SizeTLength) {
  uint8_t const payload[] = {0x48, 0x65, 0x6c, 0x6c, 0x6f};  // "Hello"
  size_t zero_len = 0;
  size_t payload_len = sizeof(payload);

  EXPECT_EQ(Base64Encode(payload, zero_len), "");
  EXPECT_EQ(Base64Encode(payload, payload_len), "SGVsbG8=");
}

#ifdef _WIN32
std::string kLogLevel = "6";
std::string kLogPath = "/path/to/log";

Section CreateTracelogTestSection() {
  Section section;
  section["LogLevel"] = kLogLevel;
  section["LogPath"] = kLogPath;
  return section;
}

TEST(AddLogTraceToRegistry, Success) {
  auto section = CreateTracelogTestSection();
  StatusRecord result = AddLogTraceToRegistry(section);
  ASSERT_TRUE(result.ok());

  auto status = GetSectionWin(GetOdbcTraceConfigPath() + "\\Driver");
  std::shared_ptr<Section> section2 = status.GetValue();
  ASSERT_TRUE(section2);

  EXPECT_EQ(section2->at("LogLevel"), kLogLevel);
  EXPECT_EQ(section2->at("LogPath"), kLogPath);
}

TEST(ConvertLPCSTRToString, ValidString) {
  LPCSTR lpszAttributes =
      "DSN=Personnel Data\0UID=Smith\0PWD=Sesame\0DATABASE=Personnel\0\0";
  std::string result = ConvertLPCSTRToString(lpszAttributes);
  EXPECT_EQ(result,
            "DSN=Personnel Data;UID=Smith;PWD=Sesame;DATABASE=Personnel;;");
  EXPECT_EQ(result.length(), 60);
}

TEST(ConvertLPCSTRToString, InvalidString) {
  LPCSTR lpszAttributes = nullptr;
  std::string result = ConvertLPCSTRToString(lpszAttributes);
  EXPECT_EQ(result, "");
  EXPECT_EQ(result.length(), 0);
}

TEST(ConvertLPCSTRToString, EmptySingleAndDoubleNulStrings) {
  std::vector<char> single_nul(1, '\0');
  EXPECT_EQ(ConvertLPCSTRToString(single_nul.data()), "");
  EXPECT_EQ(ConvertLPCSTRToString("\0"), "");
}

TEST(GetSectionWin, MissingKeyReturnsError) {
  auto res = GetSectionWin("SOFTWARE\\GoogleTest_NonExistentKey_584896971",
                           HKEY_CURRENT_USER, /*log_error=*/false);
  EXPECT_FALSE(res.Ok());
}
TEST(ParseConnectionString, NullTerminatingString) {
  LPCSTR lpszAttributes =
      "DSN=Personnel Data\0UID=Smith\0PWD=Sesame\0DATABASE=Personnel\0\0";
  std::string conn_str = ConvertLPCSTRToString(lpszAttributes);
  StatusRecordOr<Section> section_resp_status = ParseConnectionString(conn_str);
  ASSERT_STATUS_RECORD_OK(section_resp_status);
}

#endif  //_WIN32

TEST(ParseQueryPropertiesTest, EmptyString) {
  auto result = ParseQueryProperties("");
  ASSERT_STATUS_RECORD_OK(result);
  EXPECT_TRUE(result->empty());
}

TEST(ParseQueryPropertiesTest, StringWithOnlySpaces) {
  auto result = ParseQueryProperties("   ");
  ASSERT_STATUS_RECORD_OK(result);
  EXPECT_TRUE(result->empty());
}

TEST(ParseQueryPropertiesTest, SingleValidProperty) {
  auto result = ParseQueryProperties("key1=value1");
  ASSERT_STATUS_RECORD_OK(result);
  ASSERT_EQ(result->size(), 1);
  EXPECT_EQ((*result)[0].key, "key1");
  EXPECT_EQ((*result)[0].value, "value1");
}

TEST(ParseQueryPropertiesTest, MultipleValidProperties) {
  auto result = ParseQueryProperties("key1=value1,key2=value2,key3=value3");
  ASSERT_STATUS_RECORD_OK(result);
  ASSERT_EQ(result->size(), 3);
  EXPECT_EQ((*result)[0].key, "key1");
  EXPECT_EQ((*result)[0].value, "value1");
  EXPECT_EQ((*result)[1].key, "key2");
  EXPECT_EQ((*result)[1].value, "value2");
  EXPECT_EQ((*result)[2].key, "key3");
  EXPECT_EQ((*result)[2].value, "value3");
}

TEST(ParseQueryPropertiesTest, PropertiesWithSpacesAroundCommaAndEquals) {
  auto result = ParseQueryProperties("  key1 = value1  ,  key2  =  value2  ");
  ASSERT_STATUS_RECORD_OK(result);
  ASSERT_EQ(result->size(), 2);
  EXPECT_EQ((*result)[0].key, "key1");
  EXPECT_EQ((*result)[0].value, "value1");
  EXPECT_EQ((*result)[1].key, "key2");
  EXPECT_EQ((*result)[1].value, "value2");
}
TEST(ParseQueryPropertiesTest, MalformedSemicolonSeparator) {
  auto result = ParseQueryProperties("key1=value1;key2=value2");
  EXPECT_THAT(result,
              StatusRecordIs(SQLStates::k_HY000(),
                             HasSubstr("Malformed list of key-value pairs. "
                                       "Multiple properties not separated by a "
                                       "comma (,).")));
}
TEST(ParseQueryPropertiesTest, MalformedMissingProperty) {
  auto result = ParseQueryProperties("key1=value1,,key2=value2");
  EXPECT_THAT(result,
              StatusRecordIs(SQLStates::k_HY000(),
                             HasSubstr("Malformed list of key-value pairs. "
                                       "Property not separated by an equals "
                                       "sign (=).")));
}
TEST(ParseQueryPropertiesTest, MissingEquals) {
  auto result = ParseQueryProperties("key1value1");
  EXPECT_THAT(result, StatusRecordIs(SQLStates::k_HY000(),
                                     HasSubstr("Invalid Query Property Format: "
                                               "Missing '=' or value")));
}
TEST(ParseQueryPropertiesTest, MultiplePropertiesOneEmptyValue) {
  auto result = ParseQueryProperties("key1=value1,key2=");
  EXPECT_THAT(
      result,
      StatusRecordIs(
          SQLStates::k_HY000(),
          HasSubstr(
              "Invalid Query Property Format: Empty value for key 'key2'")));
}

TEST(GetLocationfromPSC, ValidRegion) {
  std::string psc = "BIGQUERY=https://us-east4-bigquery.googleapis.com/";
  EXPECT_EQ(GetLocationfromPSC(psc), "us-east4");
}

TEST(GetLocationfromPSC, ValidRegionWithExtraParams) {
  std::string psc =
      "BIGQUERY=https://europe-west1-bigquery.googleapis.com/;other=param";
  EXPECT_EQ(GetLocationfromPSC(psc), "europe-west1");
}

TEST(GetLocationfromPSC, MultipleKeysTakesFirst) {
  std::string psc =
      "BIGQUERY=https://us-central1-bigquery.googleapis.com/;"
      "BIGQUERY=https://asia-southeast1-bigquery.googleapis.com/";
  EXPECT_EQ(GetLocationfromPSC(psc), "us-central1");
}

TEST(GetLocationfromPSC, MissingKeyReturnsEmpty) {
  std::string psc = "https://us-east4-bigquery.googleapis.com/";
  EXPECT_EQ(GetLocationfromPSC(psc), "");
}

TEST(GetLocationfromPSC, MissingSuffixReturnsEmpty) {
  std::string psc = "BIGQUERY=https://us-east4.googleapis.com/";
  EXPECT_EQ(GetLocationfromPSC(psc), "");
}

TEST(GetLocationfromPSC, EmptyStringReturnsEmpty) {
  EXPECT_EQ(GetLocationfromPSC(""), "");
}

TEST(GetLocationfromPSC, KeyPresentButMalformed) {
  std::string psc = "BIGQUERY=https://-bigquery.googleapis.com/";
  EXPECT_EQ(GetLocationfromPSC(psc), "");
}

TEST(GetLocationfromPSC, HandlesExtraWhitespace) {
  std::string psc =
      "  BIGQUERY=https://asia-northeast1-bigquery.googleapis.com/  ";
  EXPECT_EQ(GetLocationfromPSC(psc), "asia-northeast1");
}

TEST(ExtractPscReadApiEndpoint, ExtractsEndpointCorrectly) {
  EXPECT_EQ(ExtractPscReadApiEndpoint(""), "");
  EXPECT_EQ(ExtractPscReadApiEndpoint(
                "BIGQUERY=https://bigquery.us-east1.rep.googleapis.com/"),
            "");
  EXPECT_EQ(ExtractPscReadApiEndpoint(
                "BIGQUERY=https://bigquery.us-east1.rep.googleapis.com/,"
                "READ_API=bigquerystorage.us-east1.rep.googleapis.com"),
            "bigquerystorage.us-east1.rep.googleapis.com");
  EXPECT_EQ(ExtractPscReadApiEndpoint("READ_API=custom-psc.corp.internal:443"),
            "custom-psc.corp.internal:443");
  // Space-padded keys are ignored, matching
  // ODBCBQClient::CreateClientConnections verbatim.
  EXPECT_EQ(
      ExtractPscReadApiEndpoint("BIGQUERY=https://custom.internal/, "
                                "READ_API=bigquerystorage.googleapis.com"),
      "");
  EXPECT_EQ(
      ExtractPscReadApiEndpoint("READ_API =bigquerystorage.googleapis.com"),
      "");
  EXPECT_EQ(
      ExtractPscReadApiEndpoint("READ_API=custom-psc.corp.internal, "
                                "READ_API=bigquerystorage.googleapis.com"),
      "custom-psc.corp.internal");
  // Last READ_API entry wins, matching ODBCBQClient::CreateBQClient.
  EXPECT_EQ(ExtractPscReadApiEndpoint("READ_API=bigquerystorage.googleapis.com,"
                                      "READ_API=custom-psc.corp.internal"),
            "custom-psc.corp.internal");
  EXPECT_EQ(
      ExtractPscReadApiEndpoint("READ_API=custom-psc.corp.internal,READ_API="),
      "");
  EXPECT_EQ(ExtractPscReadApiEndpoint("MALFORMED_TOKEN_WITHOUT_EQUALS"), "");
}

TEST(IsGoogleApisEndpoint, AcceptsGoogleApisHosts) {
  EXPECT_TRUE(IsGoogleApisEndpoint("googleapis.com"));
  EXPECT_TRUE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com"));
  EXPECT_TRUE(
      IsGoogleApisEndpoint("bigquerystorage.us-east1.rep.googleapis.com"));
  EXPECT_TRUE(IsGoogleApisEndpoint("bigquerystorage-mypsc.p.googleapis.com"));
  EXPECT_TRUE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com:443"));
  EXPECT_TRUE(IsGoogleApisEndpoint("https://bigquerystorage.googleapis.com"));
  EXPECT_TRUE(IsGoogleApisEndpoint(
      "https://bigquerystorage.us-east1.rep.googleapis.com:443/"));
  EXPECT_TRUE(IsGoogleApisEndpoint("HTTPS://BigQueryStorage.GoogleApis.Com"));
}

TEST(IsGoogleApisEndpoint, RejectsNonGoogleApisAndMalformedEndpoints) {
  EXPECT_FALSE(IsGoogleApisEndpoint(""));
  EXPECT_FALSE(IsGoogleApisEndpoint("custom-psc.corp.internal"));
  EXPECT_FALSE(IsGoogleApisEndpoint("custom-psc.corp.internal:443"));
  EXPECT_FALSE(IsGoogleApisEndpoint("127.0.0.1:8443"));
  EXPECT_FALSE(IsGoogleApisEndpoint("[::1]:443"));
  EXPECT_FALSE(IsGoogleApisEndpoint("evilgoogleapis.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("evil-googleapis.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com.evil.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bigquerystorage.googleapis.de"));
  EXPECT_FALSE(IsGoogleApisEndpoint("http://bigquerystorage.googleapis.com"));
  EXPECT_FALSE(
      IsGoogleApisEndpoint("dns:///bigquerystorage.googleapis.com:443"));
  EXPECT_FALSE(
      IsGoogleApisEndpoint("dns://evil.com/bigquerystorage.googleapis.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("ipv4:127.0.0.1:443"));
  EXPECT_FALSE(
      IsGoogleApisEndpoint("https://bigquerystorage.googleapis.com@evil.com"));
  EXPECT_FALSE(
      IsGoogleApisEndpoint("https://evil.com#bigquerystorage.googleapis.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("https://evil.com?x=.googleapis.com"));
  EXPECT_FALSE(
      IsGoogleApisEndpoint("https://bigquerystorage.googleapis.com/extra"));
  EXPECT_FALSE(
      IsGoogleApisEndpoint("https://bigquerystorage.googleapis.com//"));
  EXPECT_FALSE(IsGoogleApisEndpoint(".googleapis.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bad-.googleapis.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com:0"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com:0443"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com:65536"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com:abc"));
  EXPECT_FALSE(IsGoogleApisEndpoint("bigquerystorage.googleapis.com "));
  EXPECT_FALSE(IsGoogleApisEndpoint(" bigquerystorage.googleapis.com"));
  EXPECT_FALSE(IsGoogleApisEndpoint("googleapis.com."));
  EXPECT_FALSE(IsGoogleApisEndpoint("https://"));
  EXPECT_FALSE(IsGoogleApisEndpoint("https:///"));
  EXPECT_FALSE(
      IsGoogleApisEndpoint("https://bigquerystorage.googleapis.com:443/extra"));
}

TEST(ExecuteParallelTasksTest, SuccessWithMultipleThreads) {
  // Input: A list of integers
  std::vector<std::uint32_t> inputs = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};

  // Task: Square the number
  auto square_task = [](int input) -> StatusRecordOr<int> {
    return input * input;
  };

  // Execute with fewer threads than tasks to force queuing/sliding window
  std::uint32_t max_threads = 3;
  // Explicitly specify <TaskInput, TaskResult>
  auto result = ExecuteParallelTasks<std::uint32_t, int>(max_threads, inputs,
                                                         square_task);

  ASSERT_STATUS_RECORD_OK(result);
  // Order is not guaranteed due to parallelism, so we use UnorderedElementsAre
  EXPECT_THAT(*result,
              UnorderedElementsAre(1, 4, 9, 16, 25, 36, 49, 64, 81, 100));
}

TEST(ExecuteParallelTasksTest, SuccessWithSingleThread) {
  std::vector<std::string> inputs = {"a", "b", "c"};

  auto append_task = [](std::string const& s) -> StatusRecordOr<std::string> {
    return s + "!";
  };

  // Execute with 1 thread (serial execution)
  auto result =
      ExecuteParallelTasks<std::string, std::string>(1, inputs, append_task);

  ASSERT_STATUS_RECORD_OK(result);
  EXPECT_THAT(*result, UnorderedElementsAre("a!", "b!", "c!"));
}

TEST(ExecuteParallelTasksTest, HandlesEmptyInput) {
  std::vector<int> inputs;
  auto dummy_task = [](int i) -> StatusRecordOr<int> { return i; };

  auto result = ExecuteParallelTasks<int, int>(5, inputs, dummy_task);

  ASSERT_STATUS_RECORD_OK(result);
  EXPECT_THAT(*result, IsEmpty());
}

TEST(ExecuteParallelTasksTest, ReturnsErrorOnTaskFailure) {
  std::vector<int> inputs = {1, 2, 0, 4};  // 0 triggers failure

  auto potentially_failing_task = [](int input) -> StatusRecordOr<int> {
    if (input == 0) {
      return StatusRecord{SQLStates::k_HY000(), "Input cannot be zero"};
    }
    return input * 2;
  };

  auto result =
      ExecuteParallelTasks<int, int>(4, inputs, potentially_failing_task);

  ASSERT_FALSE(result.Ok());
  EXPECT_THAT(result.GetStatusRecord().message,
              HasSubstr("Input cannot be zero"));
}

TEST(ExecuteParallelTasksTest, DrainsThreadsAfterError) {
  // This test ensures that if an error occurs, the utility doesn't crash
  // or hang, but finishes cleaning up active threads.
  std::vector<int> inputs = {1, 2, 3};

  auto slow_failing_task = [](int input) -> StatusRecordOr<int> {
    if (input == 2) {
      // Fail quickly
      return StatusRecord{SQLStates::k_HY000(), "Failed"};
    }
    // Sleep to ensure this thread is still "running" when the error happens
    // elsewhere
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    return input;
  };

  // Max threads 3, so all launch roughly at once. Input 2 fails.
  auto result = ExecuteParallelTasks<int, int>(3, inputs, slow_failing_task);

  ASSERT_FALSE(result.Ok());
  EXPECT_EQ(result.GetStatusRecord().message, "Failed");
}

TEST(ExecuteParallelTasksTest, RespectsSlidingWindow) {
  // This test confirms that tasks are not all launched at once if max_threads
  // is limited.

  int task_count = 6;
  std::uint32_t max_threads = 2;
  int min_sleep_ms = 50;
  int max_sleep_ms = 100;

  std::vector<std::uint32_t> inputs(task_count, 0);

  auto start_time = std::chrono::high_resolution_clock::now();

  auto sleeping_task = [min_sleep_ms,
                        max_sleep_ms](int) -> StatusRecordOr<int> {
    // We create a local generator to be thread-safe without locking
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dist(min_sleep_ms, max_sleep_ms);

    int sleep_time = dist(gen);
    std::this_thread::sleep_for(std::chrono::milliseconds(sleep_time));
    return 0;
  };

  auto result = ExecuteParallelTasks<std::uint32_t, int>(max_threads, inputs,
                                                         sleeping_task);

  auto end_time = std::chrono::high_resolution_clock::now();
  auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
                      end_time - start_time)
                      .count();

  ASSERT_STATUS_RECORD_OK(result);

  // Validation Logic:
  // 1. We have 6 tasks and 2 threads.
  // 2. The minimum theoretical serial time for one thread to do all work = 6 *
  // 50ms = 300ms.
  // 3. Distributed perfectly over 2 threads = 300ms / 2 = 150ms.
  // 4. If `max_threads` was ignored (infinite threads), execution would take
  // max(random_sleeps) <= 100ms.
  //
  // Therefore, if duration >= 150ms (approx), we know we throttled execution.
  // We use integer math (task_count / max_threads) to represent the number of
  // sequential batches.

  EXPECT_GE(duration, (task_count / max_threads) * min_sleep_ms);
}

TEST(ExecuteParallelTasksTest, ZeroMaxThreadsRunsSerially) {
  // A misconfigured MaxThreads of 0 must not hang; it degrades to serial
  // execution.
  std::vector<int> inputs = {1, 2, 3};
  auto task = [](int input) -> StatusRecordOr<int> { return input * 2; };

  auto result = ExecuteParallelTasks<int, int>(0, inputs, task);

  ASSERT_STATUS_RECORD_OK(result);
  EXPECT_THAT(*result, ElementsAre(2, 4, 6));
}

TEST(EscapeOdbcPattern, PlainNameUnchanged) {
  EXPECT_EQ(EscapeOdbcPattern("kirltest"), "kirltest");
}

TEST(EscapeOdbcPattern, EscapesUnderscores) {
  // '_' is an ODBC single-character wildcard; a configured dataset name
  // containing it must match only itself.
  EXPECT_EQ(EscapeOdbcPattern("ODBC_TEST_DATASET"), "ODBC\\_TEST\\_DATASET");
}

TEST(EscapeOdbcPattern, EscapesPercentAndBackslash) {
  EXPECT_EQ(EscapeOdbcPattern("a%b"), "a\\%b");
  EXPECT_EQ(EscapeOdbcPattern("a\\b"), "a\\\\b");
}

TEST(EscapeOdbcPattern, EscapedNameMatchesOnlyItself) {
  // The escaped form must compile to a regex that matches the literal name and
  // rejects the wildcard expansions the unescaped form would have accepted.
  auto regex = BuildRegex(EscapeOdbcPattern("ODBC_TEST_DATASET"), SQL_FALSE);
  EXPECT_TRUE(re2::RE2::FullMatch("ODBC_TEST_DATASET", *regex));
  EXPECT_FALSE(re2::RE2::FullMatch("ODBCxTESTyDATASET", *regex));
  EXPECT_FALSE(re2::RE2::FullMatch("ODBC-TEST-DATASET", *regex));

  // Without escaping, '_' acts as a wildcard -- the behaviour being fixed.
  auto unescaped = BuildRegex("ODBC_TEST_DATASET", SQL_FALSE);
  EXPECT_TRUE(re2::RE2::FullMatch("ODBCxTESTyDATASET", *unescaped));
}

TEST(TranslateOdbcEscapeSequences, DatetimeLiterals) {
  EXPECT_EQ(TranslateOdbcEscapeSequences(
                "SELECT {ts '2014-02-20 09:34:06.000'} AS ts_col"),
            "SELECT TIMESTAMP '2014-02-20 09:34:06.000' AS ts_col");
  EXPECT_EQ(TranslateOdbcEscapeSequences(
                "SELECT {TS '2014-02-20 09:34:06'} AS ts_col"),
            "SELECT TIMESTAMP '2014-02-20 09:34:06' AS ts_col");
  EXPECT_EQ(TranslateOdbcEscapeSequences(
                "SELECT * FROM t WHERE d = {d '2023-01-01'}"),
            "SELECT * FROM t WHERE d = DATE '2023-01-01'");
  EXPECT_EQ(TranslateOdbcEscapeSequences(
                "SELECT * FROM t WHERE d = {D '2023-01-01'}"),
            "SELECT * FROM t WHERE d = DATE '2023-01-01'");
  EXPECT_EQ(
      TranslateOdbcEscapeSequences("SELECT * FROM t WHERE tm = {t '12:30:00'}"),
      "SELECT * FROM t WHERE tm = TIME '12:30:00'");
  EXPECT_EQ(
      TranslateOdbcEscapeSequences("SELECT * FROM t WHERE tm = {T '12:30:00'}"),
      "SELECT * FROM t WHERE tm = TIME '12:30:00'");
}

TEST(TranslateOdbcEscapeSequences, EscapeAndOuterJoin) {
  EXPECT_EQ(TranslateOdbcEscapeSequences(
                "SELECT * FROM t WHERE name LIKE '\\%AAA%' {escape '\\'}"),
            "SELECT * FROM t WHERE name LIKE '\\%AAA%'");
  EXPECT_EQ(
      TranslateOdbcEscapeSequences(
          "SELECT * FROM {oj Customers LEFT OUTER JOIN Orders ON c.id=o.id}"),
      "SELECT * FROM Customers LEFT OUTER JOIN Orders ON c.id=o.id");
}

TEST(TranslateOdbcEscapeSequences, PreservesStringsAndCommentsAndStructs) {
  EXPECT_EQ(
      TranslateOdbcEscapeSequences(
          "SELECT '{ts 2020-01-01}' AS col, {ts '2020-01-01 00:00:00'} AS ts"),
      "SELECT '{ts 2020-01-01}' AS col, TIMESTAMP '2020-01-01 00:00:00' AS ts");
  EXPECT_EQ(TranslateOdbcEscapeSequences(
                "SELECT \"{ts '2014-02-20 09:34:06.000'}\" AS s"),
            "SELECT \"{ts '2014-02-20 09:34:06.000'}\" AS s");
  EXPECT_EQ(TranslateOdbcEscapeSequences(
                "SELECT '{ts \\'2014-02-20 09:34:06.000\\'}' AS s"),
            "SELECT '{ts \\'2014-02-20 09:34:06.000\\'}' AS s");
  EXPECT_EQ(
      TranslateOdbcEscapeSequences("SELECT 'escaped \\' {ts 2020} quote' AS s"),
      "SELECT 'escaped \\' {ts 2020} quote' AS s");
  EXPECT_EQ(
      TranslateOdbcEscapeSequences(
          "SELECT 'escaped \\' quote', {ts '2020-01-01 00:00:00'} AS ts"),
      "SELECT 'escaped \\' quote', TIMESTAMP '2020-01-01 00:00:00' AS ts");
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT `table_{ts}` FROM tbl"),
            "SELECT `table_{ts}` FROM tbl");
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT /* {ts '2020'} */ 1"),
            "SELECT /* {ts '2020'} */ 1");
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT -- {ts '2020'}\n 1"),
            "SELECT -- {ts '2020'}\n 1");
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT {'a': 1} AS struct_col"),
            "SELECT {'a': 1} AS struct_col");
}

TEST(TranslateOdbcEscapeSequences, InvalidAndMalformedCases) {
  // Unknown escape tag is preserved as-is
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT {lb 'abc'}"),
            "SELECT {lb 'abc'}");
  // Unclosed brace is preserved as-is
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT {ts '2020'"),
            "SELECT {ts '2020'");
  // Multiple / malformed literals inside {ts} are preserved as-is
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT {ts '2020' '2021'}"),
            "SELECT {ts '2020' '2021'}");
  // Tag without whitespace delimiter is preserved as-is
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT {ts'2020'}"),
            "SELECT {ts'2020'}");
  // Unquoted literal inside {ts} is preserved as-is
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT {ts 2020-01-01}"),
            "SELECT {ts 2020-01-01}");
  // Empty braces are preserved as-is
  EXPECT_EQ(TranslateOdbcEscapeSequences("SELECT {}"), "SELECT {}");
}

// ============================================================================
// DSN Precedence and Resolution Tests
// ============================================================================

TEST(GetDsnSection, EmptyDsnReturnsError) {
  auto res = GetDsnSection("");
  EXPECT_FALSE(res.Ok());
}

#ifndef _WIN32
struct ScopedEnvGuard {
  std::string name;
  absl::optional<std::string> orig_value;
  explicit ScopedEnvGuard(std::string env_name)
      : name(std::move(env_name)), orig_value(GetEnv(name.c_str())) {}
  ~ScopedEnvGuard() {
    if (orig_value) {
      SetEnv(name.c_str(), *orig_value);
    } else {
      UnsetEnv(name.c_str());
    }
  }
};

struct ScopedTempDirGuard {
  fs::path dir_path;
  ~ScopedTempDirGuard() {
    std::error_code ec;
    fs::remove_all(dir_path, ec);
  }
};

TEST(GetPathToSystemOdbcIni, EnvVar) {
  ScopedEnvGuard guard("ODBCSYSINI");
  std::string expected_dir = "/custom/system/odbc";
  SetEnv("ODBCSYSINI", expected_dir);

  std::string actual = GetPathToSystemOdbcIni();
  EXPECT_EQ(actual, expected_dir + "/odbc.ini");
}

TEST(GetPathToSystemOdbcIni, DefaultPath) {
  ScopedEnvGuard guard("ODBCSYSINI");
  UnsetEnv("ODBCSYSINI");

  std::string actual = GetPathToSystemOdbcIni();
  EXPECT_EQ(actual, "/etc/odbc.ini");
}

TEST(GetDsnSection, LinuxUserDsnPrecedenceOverSystemDsn) {
  auto temp_dir = fs::temp_directory_path() / "odbc_test_precedence";
  fs::create_directories(temp_dir);
  ScopedTempDirGuard dir_guard{temp_dir};

  auto user_ini_file = temp_dir / "user_odbc.ini";
  auto sys_ini_file = temp_dir / "odbc.ini";

  {
    std::ofstream user_out(user_ini_file);
    user_out << "[SharedDSN]\n"
             << "Catalog=UserCatalogLinux\n"
             << "OAuthMechanism=1\n";
  }

  {
    std::ofstream sys_out(sys_ini_file);
    sys_out << "[SharedDSN]\n"
            << "Catalog=SystemCatalogLinux\n"
            << "OAuthMechanism=0\n\n"
            << "[SystemOnlyDSN]\n"
            << "Catalog=SystemCatalogOnlyLinux\n"
            << "OAuthMechanism=3\n";
  }

  ScopedEnvGuard odbcini_guard("ODBCINI");
  ScopedEnvGuard odbcsysini_guard("ODBCSYSINI");

  SetEnv("ODBCINI", user_ini_file.string());
  SetEnv("ODBCSYSINI", temp_dir.string());

  // 1. User DSN takes precedence over System DSN for SharedDSN
  auto shared_res = GetDsnSection("SharedDSN");
  ASSERT_TRUE(shared_res.Ok());
  EXPECT_EQ((*shared_res)->at("Catalog"), "UserCatalogLinux");
  EXPECT_EQ((*shared_res)->at("OAuthMechanism"), "1");

  // 2. Fall back to System DSN when DSN is absent in User DSN
  auto sys_res = GetDsnSection("SystemOnlyDSN");
  ASSERT_TRUE(sys_res.Ok());
  EXPECT_EQ((*sys_res)->at("Catalog"), "SystemCatalogOnlyLinux");
  EXPECT_EQ((*sys_res)->at("OAuthMechanism"), "3");

  // 3. Error when DSN is in neither
  auto missing_res = GetDsnSection("NonExistentDSN");
  EXPECT_FALSE(missing_res.Ok());
}
#endif  // !_WIN32

#ifdef _WIN32
struct RegCleaner {
  HKEY root_hive;
  std::vector<std::string> key_paths;
  ~RegCleaner() {
    for (auto const& path : key_paths) {
      RegDeleteKeyA(root_hive, path.c_str());
    }
  }
};

TEST(GetSectionWin, HiveParameterUserAndSystem) {
  std::string const test_path = "SOFTWARE\\GoogleTest_GetSectionHive";
  Section sec = {{"TestProp", "TestVal"}};
  RegCleaner cleaner{HKEY_CURRENT_USER, {test_path}};

  ASSERT_TRUE(SetRegValues(HKEY_CURRENT_USER, test_path, sec).ok());

  auto res = GetSectionWin(test_path, HKEY_CURRENT_USER);
  ASSERT_TRUE(res.Ok());
  EXPECT_EQ((*res)->at("TestProp"), "TestVal");
}

TEST(GetDsnSectionWin, WindowsUserDsnPrecedenceOverSystemDsn) {
  std::string const dsn_name = "TestPrecedenceDSN";
  std::string const user_base = "SOFTWARE\\GoogleTest_UserODBC";
  std::string const sys_base = "SOFTWARE\\GoogleTest_SysODBC";
  std::string const user_key = user_base + "\\" + dsn_name;
  std::string const sys_key = sys_base + "\\" + dsn_name;
  std::string const sys_only_key = sys_base + "\\SystemOnlyWin";

  Section user_sec = {{"Catalog", "UserCatalogWin"}, {"OAuthMechanism", "1"}};
  Section sys_sec = {{"Catalog", "SystemCatalogWin"}, {"OAuthMechanism", "0"}};
  Section sys_only_sec = {{"Catalog", "SystemOnlyCatalogWin"},
                          {"OAuthMechanism", "3"}};

  RegCleaner cleaner{HKEY_CURRENT_USER,
                     {user_key, user_base, sys_only_key, sys_key, sys_base}};

  // Use HKCU for both user and system test subkeys for isolated test execution
  ASSERT_TRUE(SetRegValues(HKEY_CURRENT_USER, user_key, user_sec).ok());
  ASSERT_TRUE(SetRegValues(HKEY_CURRENT_USER, sys_key, sys_sec).ok());
  ASSERT_TRUE(SetRegValues(HKEY_CURRENT_USER, sys_only_key, sys_only_sec).ok());

  // 1. User DSN takes precedence over System DSN
  auto shared_res = GetDsnSectionWin(dsn_name, user_base, sys_base,
                                     HKEY_CURRENT_USER, HKEY_CURRENT_USER);
  ASSERT_TRUE(shared_res.Ok());
  EXPECT_EQ((*shared_res)->at("Catalog"), "UserCatalogWin");
  EXPECT_EQ((*shared_res)->at("OAuthMechanism"), "1");

  // 2. Fall back to System DSN when absent in User DSN
  auto sys_res = GetDsnSectionWin("SystemOnlyWin", user_base, sys_base,
                                  HKEY_CURRENT_USER, HKEY_CURRENT_USER);
  ASSERT_TRUE(sys_res.Ok());
  EXPECT_EQ((*sys_res)->at("Catalog"), "SystemOnlyCatalogWin");
  EXPECT_EQ((*sys_res)->at("OAuthMechanism"), "3");

  // 3. Error when absent in both
  auto missing_res = GetDsnSectionWin("MissingWinDSN", user_base, sys_base,
                                      HKEY_CURRENT_USER, HKEY_CURRENT_USER);
  EXPECT_FALSE(missing_res.Ok());
}

TEST(GetDsnSectionWin, NonExistentDsnReturnsError) {
  auto res = GetDsnSectionWin("NonExistentDsn_123456789");
  EXPECT_FALSE(res.Ok());
}
#endif  // _WIN32

TEST(ConnectionRedaction,
     IsSensitiveConnectionAttributeMatchesCaseInsensitive) {
  EXPECT_TRUE(IsSensitiveConnectionAttribute("PWD"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("pwd"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("Password"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("PASSWORD"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("ProxyPwd"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("proxypwd"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("RefreshToken"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("REFRESHTOKEN"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("ClientSecret"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("clientsecret"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("BYOID_CredentialSource"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("byoid_credentialsource"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("  ProxyPwd  "));
}

TEST(ConnectionRedaction, IsSensitiveConnectionAttributeMatchesEncSuffix) {
  EXPECT_TRUE(IsSensitiveConnectionAttribute("ProxyPwd_Enc"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("PROXYPWD_ENC"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("RefreshToken_Enc"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("ClientSecret_Enc"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("ClientId_Enc"));
  EXPECT_TRUE(IsSensitiveConnectionAttribute("CustomCredential_enc"));
}

TEST(ConnectionRedaction, IsSensitiveConnectionAttributeIgnoresNonSensitive) {
  EXPECT_FALSE(IsSensitiveConnectionAttribute("DSN"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("Driver"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("Catalog"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("DefaultDataset"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("ProxyHost"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("ProxyPort"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("ProxyUid"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("OAuthMechanism"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("PartnerToken"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("BYOID_TokenUrl"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute("BYOID_AudienceUrl"));
  EXPECT_FALSE(IsSensitiveConnectionAttribute(""));
}

TEST(ConnectionRedaction, RedactConnectionAttributeRedactsSensitiveValues) {
  EXPECT_EQ(RedactConnectionAttribute("ProxyPwd", "secret123"), "****");
  EXPECT_EQ(RedactConnectionAttribute("proxypwd_enc", "cipher"), "****");
  EXPECT_EQ(RedactConnectionAttribute("RefreshToken", ""), "");
  EXPECT_EQ(RedactConnectionAttribute("Catalog", "my-project"), "my-project");
  EXPECT_EQ(RedactConnectionAttribute("DSN", "TestDsn"), "TestDsn");
}

TEST(ConnectionRedaction, RedactConnectionStringRedactsSecretsPreservesOthers) {
  std::string const conn_str =
      "DSN=MyDsn;Catalog=my-proj;ProxyHost=proxy.local;ProxyPwd=p1;"
      "RefreshToken=rt2;ClientSecret=cs3;ProxyPwd_Enc=enc4;pwd=p5;"
      "Password=p6;OAuthMechanism=3;";
  std::string const redacted = RedactConnectionString(conn_str);
  EXPECT_EQ(redacted,
            "DSN=MyDsn;Catalog=my-proj;ProxyHost=proxy.local;ProxyPwd=****;"
            "RefreshToken=****;ClientSecret=****;ProxyPwd_Enc=****;pwd=****;"
            "Password=****;OAuthMechanism=3;");
}

TEST(ConnectionRedaction,
     RedactConnectionStringHandlesBracedValuesWithSemicolons) {
  EXPECT_EQ(
      RedactConnectionString("DSN=MyDsn;ProxyPwd={p@ss;w0rd;123};Catalog=proj"),
      "DSN=MyDsn;ProxyPwd=****;Catalog=proj");
  EXPECT_EQ(RedactConnectionString("PWD={a}}b;c};DSN=MyDsn"),
            "PWD=****;DSN=MyDsn");
  EXPECT_EQ(
      RedactConnectionString(
          R"(BYOID_CredentialSource={"url":"https://x","headers":{"Auth":"Bearer a;b"}};DSN=MyDsn)"),
      "BYOID_CredentialSource=****;DSN=MyDsn");
  // Unclosed brace fails closed without leaking remainder.
  EXPECT_EQ(RedactConnectionString("ProxyPwd={secret;tail;DSN=MyDsn"),
            "ProxyPwd=****");
  // Non-sensitive values follow the parser's semicolon delimiter.
  EXPECT_EQ(RedactConnectionString("Driver={BigQuery;Driver};ProxyPwd={s;e;c}"),
            "Driver={BigQuery;<invalid>;ProxyPwd=****");
}

TEST(ConnectionRedaction,
     RedactConnectionStringDoesNotHideSecretsBehindNonSensitiveBraces) {
  EXPECT_EQ(RedactConnectionString("Catalog={foo;ProxyPwd=bar"),
            "Catalog={foo;ProxyPwd=****");
  EXPECT_EQ(RedactConnectionString("Driver={a{b};ProxyPwd=bar"),
            "Driver={a{b};ProxyPwd=****");
  EXPECT_EQ(RedactConnectionString("Catalog={foo;ProxyPwd=bar};DSN=MyDsn"),
            "Catalog={foo;ProxyPwd=****;DSN=MyDsn");
  EXPECT_EQ(RedactConnectionString("Catalog={foo};RefreshToken=secret"),
            "Catalog={foo};RefreshToken=****");
}

TEST(ConnectionRedaction, RedactConnectionStringDoesNotEchoInvalidParts) {
  EXPECT_EQ(RedactConnectionString("DSN=MyDsn;stray_secret_token;Catalog=proj"),
            "DSN=MyDsn;<invalid>;Catalog=proj");
  EXPECT_EQ(RedactConnectionString(
                "DSN=MyDsn;ProxyPwd=part1;part2_after_semi;Catalog=proj"),
            "DSN=MyDsn;ProxyPwd=****;<invalid>;Catalog=proj");
  EXPECT_EQ(RedactConnectionString("DSN=MyDsn;"), "DSN=MyDsn;");
  EXPECT_EQ(RedactConnectionString(""), "");
}

TEST(ConnectionRedaction,
     ParseConnectionStringLogsRedactedAndOmitsInvalidParts) {
  {
    ScopedLogCapture capture;
    std::string conn_str =
        "DSN=TestDsn;ProxyPwd=SuperSecret123;RefreshToken=Tok456;"
        "Catalog=my_proj;";
    auto status = ParseConnectionString(conn_str);
    ASSERT_STATUS_RECORD_OK(status);
    std::string const logs = capture.JoinedMessages();
    EXPECT_THAT(logs, HasSubstr("DSN=TestDsn"));
    EXPECT_THAT(logs, HasSubstr("Catalog=my_proj"));
    EXPECT_THAT(logs, HasSubstr("ProxyPwd=****"));
    EXPECT_THAT(logs, HasSubstr("RefreshToken=****"));
    EXPECT_THAT(logs, Not(HasSubstr("SuperSecret123")));
    EXPECT_THAT(logs, Not(HasSubstr("Tok456")));
  }
  {
    ScopedLogCapture capture;
    std::string bad_conn_str = "DSN=TestDsn;SecretInvalidPart;";
    auto status = ParseConnectionString(bad_conn_str);
    EXPECT_FALSE(status.Ok());
    std::string const logs = capture.JoinedMessages();
    EXPECT_THAT(logs, HasSubstr("Invalid connection string part."));
    EXPECT_THAT(logs, Not(HasSubstr("SecretInvalidPart")));
  }
}

TEST(TraceRegPath, UsesSingleBackslashes) {
  EXPECT_EQ(k_trace_reg_path.find("\\\\"), std::string::npos);
#ifdef _WIN64
  EXPECT_EQ(k_trace_reg_path, "SOFTWARE\\Google\\ODBC Driver for BigQuery");
#else
  EXPECT_EQ(k_trace_reg_path,
            "SOFTWARE\\WOW6432Node\\Google\\ODBC Driver for BigQuery");
#endif
}

TEST(ParseConfigDsnAttributes, NullAndEmptyInputs) {
  auto null_status = ParseConfigDsnAttributes(nullptr);
  ASSERT_STATUS_RECORD_OK(null_status);
  EXPECT_TRUE(null_status->empty());

  // Single-NUL 1-byte buffer: must not read past byte 0.
  std::vector<char> single_nul(1, '\0');
  auto single_nul_status = ParseConfigDsnAttributes(single_nul.data());
  ASSERT_STATUS_RECORD_OK(single_nul_status);
  EXPECT_TRUE(single_nul_status->empty());

  // Doubly-NUL empty list.
  auto double_nul_status = ParseConfigDsnAttributes("\0");
  ASSERT_STATUS_RECORD_OK(double_nul_status);
  EXPECT_TRUE(double_nul_status->empty());
}

TEST(ParseConfigDsnAttributes, PreservesSemicolonsAndMultipleEquals) {
  char const attrs[] =
      "DSN=TestDsn\0"
      "Description=Dept A; Dept B\0"
      "QueryProperties=k1=v1,k2=v2\0"
      "ProxyPwd=p@ss;w0rd=1;\0";
  auto status = ParseConfigDsnAttributes(attrs);
  ASSERT_STATUS_RECORD_OK(status);
  EXPECT_EQ(status->size(), 4);
  EXPECT_EQ(status->at("DSN"), "TestDsn");
  EXPECT_EQ(status->at("Description"), "Dept A; Dept B");
  EXPECT_EQ(status->at("QueryProperties"), "k1=v1,k2=v2");
  EXPECT_EQ(status->at("ProxyPwd"), "p@ss;w0rd=1;");
}

TEST(ParseConfigDsnAttributes, TrimsWhitespaceAndDeduplicatesCaseInsensitive) {
  char const attrs[] =
      "  DSN = My DSN \0"
      "dsn=Shadowed\0"
      "Description=\0"
      "Description=Actual\0";
  auto status = ParseConfigDsnAttributes(attrs);
  ASSERT_STATUS_RECORD_OK(status);
  EXPECT_EQ(status->size(), 2);
  EXPECT_EQ(status->at("DSN"), "My DSN");
  EXPECT_EQ(status->at("Description"), "Actual");
}

TEST(ParseConfigDsnAttributes, RejectsMissingEqualsOrEmptyKeyWithoutLeaking) {
  {
    ScopedLogCapture capture;
    char const bad_attrs[] = "DSN=TestDsn\0SecretKeylessToken\0";
    auto status = ParseConfigDsnAttributes(bad_attrs);
    EXPECT_FALSE(status.Ok());
    std::string const logs = capture.JoinedMessages();
    EXPECT_THAT(logs, Not(HasSubstr("SecretKeylessToken")));
  }
  {
    ScopedLogCapture capture;
    char const empty_key[] = "=SecretValue\0";
    auto status = ParseConfigDsnAttributes(empty_key);
    EXPECT_FALSE(status.Ok());
    std::string const logs = capture.JoinedMessages();
    EXPECT_THAT(logs, Not(HasSubstr("SecretValue")));
  }
  {
    char const whitespace_key[] = "   =Value\0";
    EXPECT_FALSE(ParseConfigDsnAttributes(whitespace_key).Ok());
  }
  {
    char const whitespace_only[] = "   \0";
    EXPECT_FALSE(ParseConfigDsnAttributes(whitespace_only).Ok());
  }
}

TEST(ByoidHostPolicy, ParseCanonicalAndInvalidValues) {
  EXPECT_EQ(ParseByoidHostPolicy(""), ByoidHostPolicy::kAllow);
  EXPECT_EQ(ParseByoidHostPolicy("   "), ByoidHostPolicy::kAllow);
  EXPECT_EQ(ParseByoidHostPolicy("allow"), ByoidHostPolicy::kAllow);
  EXPECT_EQ(ParseByoidHostPolicy("ALLOW"), ByoidHostPolicy::kAllow);
  EXPECT_EQ(ParseByoidHostPolicy("  Allow  "), ByoidHostPolicy::kAllow);
  EXPECT_EQ(ParseByoidHostPolicy("dsn_only"), ByoidHostPolicy::kDsnOnly);
  EXPECT_EQ(ParseByoidHostPolicy("DSN_ONLY"), ByoidHostPolicy::kDsnOnly);
  EXPECT_EQ(ParseByoidHostPolicy("disabled"), ByoidHostPolicy::kDisabled);
  EXPECT_EQ(ParseByoidHostPolicy("DISABLED"), ByoidHostPolicy::kDisabled);
  // Unrecognized values fail closed to kDisabled.
  EXPECT_EQ(ParseByoidHostPolicy("invalid_policy"), ByoidHostPolicy::kDisabled);
  EXPECT_EQ(ParseByoidHostPolicy("0"), ByoidHostPolicy::kDisabled);
  EXPECT_EQ(ParseByoidHostPolicy("unknown"), ByoidHostPolicy::kDisabled);
}

TEST(ByoidHostPolicy, GetFromSectionsAndPrecedence) {
  Sections sections;
  EXPECT_EQ(GetByoidHostPolicyFromSections(sections), ByoidHostPolicy::kAllow);

  sections["Driver"]["BYOIDPolicy"] = "dsn_only";
  EXPECT_EQ(GetByoidHostPolicyFromSections(sections),
            ByoidHostPolicy::kDsnOnly);

  sections["Driver"]["byoidpolicy"] = "disabled";
  EXPECT_EQ(GetByoidHostPolicyFromSections(sections),
            ByoidHostPolicy::kDisabled);
}

#ifndef _WIN32
TEST(ByoidHostPolicy, ResolveTakesMostRestrictiveAcrossConfigsAndEnv) {
  auto temp_dir = fs::temp_directory_path() / "odbc_byoid_policy_resolve_test";
  fs::create_directories(temp_dir);
  ScopedTempDirGuard dir_guard{temp_dir};

  auto sys_ini = temp_dir / "sys_googlebigqueryodbc.ini";
  auto user_ini = temp_dir / "user_googlebigqueryodbc.ini";
  {
    std::ofstream out(sys_ini);
    out << "[Driver]\nBYOIDPolicy=dsn_only\n";
  }
  {
    std::ofstream out(user_ini);
    out << "[Driver]\nBYOIDPolicy=allow\n";
  }

  // Lower-privilege ini or env cannot weaken a stricter admin ini policy.
  EXPECT_EQ(ResolveByoidHostPolicy({sys_ini.string(), user_ini.string()},
                                   std::optional<std::string>("allow")),
            ByoidHostPolicy::kDsnOnly);

  // Env can further tighten to disabled.
  EXPECT_EQ(ResolveByoidHostPolicy({sys_ini.string(), user_ini.string()},
                                   std::optional<std::string>("disabled")),
            ByoidHostPolicy::kDisabled);

  // Unset ini with env dsn_only enforces dsn_only.
  EXPECT_EQ(ResolveByoidHostPolicy({user_ini.string()},
                                   std::optional<std::string>("dsn_only")),
            ByoidHostPolicy::kDsnOnly);

  // Unset ini and unset env defaults to allow.
  EXPECT_EQ(ResolveByoidHostPolicy({user_ini.string()}, std::nullopt),
            ByoidHostPolicy::kAllow);
}

TEST(ByoidHostPolicy, ResolveFailsClosedOnDirectoryAndUnreadableConfig) {
  auto temp_dir =
      fs::temp_directory_path() / "odbc_byoid_policy_error_handling_test";
  fs::create_directories(temp_dir);
  ScopedTempDirGuard dir_guard{temp_dir};

  // Missing config file (ENOENT) defaults to kAllow without throwing.
  auto missing_ini = temp_dir / "does_not_exist.ini";
  EXPECT_EQ(ResolveByoidHostPolicy({missing_ini.string()}, std::nullopt),
            ByoidHostPolicy::kAllow);

  // Directory path fails closed to kDisabled without throwing badbit.
  EXPECT_EQ(ResolveByoidHostPolicy({temp_dir.string()}, std::nullopt),
            ByoidHostPolicy::kDisabled);

  // Unreadable existing config file (EACCES) fails closed to kDisabled rather
  // than silently failing open to kAllow (skip when running as root, which
  // bypasses DAC read permission checks).
  if (geteuid() != 0) {
    auto locked_ini = temp_dir / "locked_googlebigqueryodbc.ini";
    {
      std::ofstream out(locked_ini);
      out << "[Driver]\nBYOIDPolicy=disabled\n";
    }
    struct ScopedChmodRestore {
      std::string path;
      ~ScopedChmodRestore() { chmod(path.c_str(), 0644); }
    } chmod_guard{locked_ini.string()};
    ASSERT_EQ(chmod(locked_ini.c_str(), 0000), 0);
    EXPECT_EQ(ResolveByoidHostPolicy({locked_ini.string()}, std::nullopt),
              ByoidHostPolicy::kDisabled);
  }
}
#endif  // !_WIN32

TEST(ByoidHostPolicy, RequiresCheckOnlyWhenByoidOrExternalAuthPresent) {
  Section empty_section;
  Section non_byoid = {{"OAUTHMECHANISM", "3"}, {"CATALOG", "my-proj"}};
  EXPECT_FALSE(RequiresByoidHostPolicyCheck(empty_section, non_byoid));
  EXPECT_FALSE(RequiresByoidHostPolicyCheck(non_byoid, non_byoid));

  // Empty BYOID_* attribute values do not trigger BYOID policy checks.
  Section empty_byoid_val = {{"OAUTHMECHANISM", "3"}, {"BYOID_TOKENURL", ""}};
  EXPECT_FALSE(RequiresByoidHostPolicyCheck(empty_byoid_val, non_byoid));

  // Effective OAuthMechanism=4 (e.g. from DSN) requires policy check.
  Section dsn_external = {{"OAUTHMECHANISM", "4"}, {"CATALOG", "my-proj"}};
  EXPECT_TRUE(RequiresByoidHostPolicyCheck(empty_section, dsn_external));

  // Connection-string OAuthMechanism=4 requires policy check.
  EXPECT_TRUE(RequiresByoidHostPolicyCheck(dsn_external, non_byoid));

  // Any non-empty BYOID_* connection-string attribute requires policy check.
  Section conn_byoid_attr = {
      {"OAUTHMECHANISM", "3"},
      {"BYOID_TOKENURL", "https://sts.googleapis.com/v1/token"},
  };
  EXPECT_TRUE(RequiresByoidHostPolicyCheck(conn_byoid_attr, non_byoid));
}

TEST(ByoidHostPolicy, IsExternalAuthMechanismMatchesStoiSemantics) {
  EXPECT_TRUE(IsExternalAuthMechanismValue("4"));
  EXPECT_TRUE(IsExternalAuthMechanismValue(" 4 "));
  EXPECT_TRUE(IsExternalAuthMechanismValue("+4"));
  EXPECT_TRUE(IsExternalAuthMechanismValue("04"));
  EXPECT_TRUE(IsExternalAuthMechanismValue("4abc"));
  EXPECT_FALSE(IsExternalAuthMechanismValue("0"));
  EXPECT_FALSE(IsExternalAuthMechanismValue("3"));
  EXPECT_FALSE(IsExternalAuthMechanismValue(""));
  EXPECT_FALSE(IsExternalAuthMechanismValue("invalid"));
}

TEST(ByoidHostPolicy, ValidatePolicyEnforcesDsnOnlyAndDisabled) {
  Section conn_byoid = {
      {"OAUTHMECHANISM", "4"},
      {"BYOID_AUDIENCEURL", "//iam.googleapis.com/test"},
      {"BYOID_CREDENTIALSOURCE", R"({"file":"/tmp/tok"})"},
      {"BYOIDPOLICY", "allow"},
  };
  // Allow permits connection-string BYOID.
  EXPECT_TRUE(ValidateByoidHostPolicy(conn_byoid, conn_byoid, "",
                                      ByoidHostPolicy::kAllow)
                  .ok());

  // dsn_only rejects connection-string OAuthMechanism=4 / BYOID_* even when
  // BYOIDPolicy=allow is smuggled in the connection string.
  auto dsn_only_inline = ValidateByoidHostPolicy(conn_byoid, conn_byoid, "",
                                                 ByoidHostPolicy::kDsnOnly);
  EXPECT_EQ(dsn_only_inline.sql_state, SQLStates::k_HY000());

  // dsn_only allows pre-configured DSN with OAuthMechanism=4 when connection
  // string does not pass OAuthMechanism=4, BYOID_*, or KeyFilePath.
  Section dsn_only_conn = {{"DSN", "MyByoidDsn"}, {"CATALOG", "my-proj"}};
  Section effective_dsn_byoid = {
      {"DSN", "MyByoidDsn"},
      {"CATALOG", "my-proj"},
      {"OAUTHMECHANISM", "4"},
      {"BYOID_AUDIENCEURL", "//iam.googleapis.com/test"},
      {"BYOID_CREDENTIALSOURCE", R"({"file":"/etc/tok"})"},
  };
  EXPECT_TRUE(ValidateByoidHostPolicy(dsn_only_conn, effective_dsn_byoid,
                                      "MyByoidDsn", ByoidHostPolicy::kDsnOnly)
                  .ok());

  // dsn_only rejects connection-string override of BYOID_TOKENURL on a DSN.
  Section override_token_url = {
      {"DSN", "MyByoidDsn"},
      {"BYOID_TOKENURL", "https://evil.example/token"},
  };
  EXPECT_EQ(ValidateByoidHostPolicy(override_token_url, effective_dsn_byoid,
                                    "MyByoidDsn", ByoidHostPolicy::kDsnOnly)
                .sql_state,
            SQLStates::k_HY000());

  // dsn_only rejects connection-string KeyFilePath override when effective
  // DSN uses OAuthMechanism=4.
  Section override_keyfile = {
      {"DSN", "MyByoidDsn"},
      {"KEYFILEPATH", "/tmp/attacker_ext.json"},
  };
  EXPECT_EQ(ValidateByoidHostPolicy(override_keyfile, effective_dsn_byoid,
                                    "MyByoidDsn", ByoidHostPolicy::kDsnOnly)
                .sql_state,
            SQLStates::k_HY000());

  // dsn_only rejects connection-string UniverseDomain override (both non-empty
  // and present-empty) when effective DSN uses OAuthMechanism=4, since inline
  // BYOID derives token_url and universe_domain from UniverseDomain.
  Section override_universe_domain = {
      {"DSN", "MyByoidDsn"},
      {"UNIVERSEDOMAIN", "attacker.example"},
  };
  auto dsn_only_universe_override =
      ValidateByoidHostPolicy(override_universe_domain, effective_dsn_byoid,
                              "MyByoidDsn", ByoidHostPolicy::kDsnOnly);
  EXPECT_EQ(dsn_only_universe_override.sql_state, SQLStates::k_HY000());
  EXPECT_NE(dsn_only_universe_override.message.find("UniverseDomain"),
            std::string::npos);

  Section override_empty_universe_domain = {
      {"DSN", "MyByoidDsn"},
      {"UNIVERSEDOMAIN", ""},
  };
  EXPECT_EQ(ValidateByoidHostPolicy(override_empty_universe_domain,
                                    effective_dsn_byoid, "MyByoidDsn",
                                    ByoidHostPolicy::kDsnOnly)
                .sql_state,
            SQLStates::k_HY000());

  // dsn_only rejects connection-string EnableGCD and
  // ServiceAccountImpersonationEmail overrides (both non-empty and
  // present-empty) when effective DSN uses OAuthMechanism=4.
  Section override_enable_gcd = {
      {"DSN", "MyByoidDsn"},
      {"ENABLEGCD", "1"},
  };
  auto dsn_only_enable_gcd_override =
      ValidateByoidHostPolicy(override_enable_gcd, effective_dsn_byoid,
                              "MyByoidDsn", ByoidHostPolicy::kDsnOnly);
  EXPECT_EQ(dsn_only_enable_gcd_override.sql_state, SQLStates::k_HY000());
  EXPECT_NE(dsn_only_enable_gcd_override.message.find("EnableGCD"),
            std::string::npos);

  Section override_empty_enable_gcd = {
      {"DSN", "MyByoidDsn"},
      {"ENABLEGCD", ""},
  };
  EXPECT_EQ(
      ValidateByoidHostPolicy(override_empty_enable_gcd, effective_dsn_byoid,
                              "MyByoidDsn", ByoidHostPolicy::kDsnOnly)
          .sql_state,
      SQLStates::k_HY000());

  Section override_impersonation = {
      {"DSN", "MyByoidDsn"},
      {"SERVICEACCOUNTIMPERSONATIONEMAIL",
       "privileged-sa@proj.iam.gserviceaccount.com"},
  };
  auto dsn_only_impersonation_override =
      ValidateByoidHostPolicy(override_impersonation, effective_dsn_byoid,
                              "MyByoidDsn", ByoidHostPolicy::kDsnOnly);
  EXPECT_EQ(dsn_only_impersonation_override.sql_state, SQLStates::k_HY000());
  EXPECT_NE(dsn_only_impersonation_override.message.find(
                "ServiceAccountImpersonationEmail"),
            std::string::npos);

  Section override_empty_impersonation = {
      {"DSN", "MyByoidDsn"},
      {"SERVICEACCOUNTIMPERSONATIONEMAIL", ""},
  };
  EXPECT_EQ(
      ValidateByoidHostPolicy(override_empty_impersonation, effective_dsn_byoid,
                              "MyByoidDsn", ByoidHostPolicy::kDsnOnly)
          .sql_state,
      SQLStates::k_HY000());

  // dsn_only also rejects UniverseDomain, EnableGCD, and
  // ServiceAccountImpersonationEmail overrides for file-based
  // OAuthMechanism=4 DSNs.
  Section effective_dsn_keyfile_byoid = {
      {"DSN", "MyKeyFileByoidDsn"},
      {"CATALOG", "my-proj"},
      {"OAUTHMECHANISM", "4"},
      {"KEYFILEPATH", "/etc/external_account.json"},
  };
  EXPECT_EQ(ValidateByoidHostPolicy(
                override_universe_domain, effective_dsn_keyfile_byoid,
                "MyKeyFileByoidDsn", ByoidHostPolicy::kDsnOnly)
                .sql_state,
            SQLStates::k_HY000());
  EXPECT_EQ(
      ValidateByoidHostPolicy(override_enable_gcd, effective_dsn_keyfile_byoid,
                              "MyKeyFileByoidDsn", ByoidHostPolicy::kDsnOnly)
          .sql_state,
      SQLStates::k_HY000());
  EXPECT_EQ(ValidateByoidHostPolicy(
                override_impersonation, effective_dsn_keyfile_byoid,
                "MyKeyFileByoidDsn", ByoidHostPolicy::kDsnOnly)
                .sql_state,
            SQLStates::k_HY000());

  // dsn_only allows TPC BYOID DSN where UniverseDomain, EnableGCD, and
  // ServiceAccountImpersonationEmail are configured in the DSN itself (not
  // passed in the connection string).
  Section effective_tpc_dsn_byoid = effective_dsn_byoid;
  effective_tpc_dsn_byoid["UNIVERSEDOMAIN"] = "tpc.example.com";
  effective_tpc_dsn_byoid["ENABLEGCD"] = "1";
  effective_tpc_dsn_byoid["SERVICEACCOUNTIMPERSONATIONEMAIL"] =
      "target-sa@proj.iam.gserviceaccount.com";
  EXPECT_TRUE(ValidateByoidHostPolicy(dsn_only_conn, effective_tpc_dsn_byoid,
                                      "MyByoidDsn", ByoidHostPolicy::kDsnOnly)
                  .ok());

  // allow still permits connection-string UniverseDomain, EnableGCD, and
  // ServiceAccountImpersonationEmail with BYOID.
  EXPECT_TRUE(ValidateByoidHostPolicy(override_universe_domain,
                                      effective_dsn_byoid, "MyByoidDsn",
                                      ByoidHostPolicy::kAllow)
                  .ok());
  EXPECT_TRUE(ValidateByoidHostPolicy(override_enable_gcd, effective_dsn_byoid,
                                      "MyByoidDsn", ByoidHostPolicy::kAllow)
                  .ok());
  EXPECT_TRUE(ValidateByoidHostPolicy(override_impersonation,
                                      effective_dsn_byoid, "MyByoidDsn",
                                      ByoidHostPolicy::kAllow)
                  .ok());
  Section conn_byoid_with_universe = conn_byoid;
  conn_byoid_with_universe["UNIVERSEDOMAIN"] = "tpc.example.com";
  EXPECT_TRUE(ValidateByoidHostPolicy(conn_byoid_with_universe,
                                      conn_byoid_with_universe, "",
                                      ByoidHostPolicy::kAllow)
                  .ok());

  // disabled rejects even pure DSN-configured OAuthMechanism=4.
  EXPECT_EQ(ValidateByoidHostPolicy(dsn_only_conn, effective_dsn_byoid,
                                    "MyByoidDsn", ByoidHostPolicy::kDisabled)
                .sql_state,
            SQLStates::k_HY000());

  // Non-BYOID auth (OAuthMechanism=0 / 3) with UniverseDomain, EnableGCD, or
  // ServiceAccountImpersonationEmail in connection string remains allowed
  // under both policies.
  Section adc_conn = {
      {"OAUTHMECHANISM", "3"},
      {"CATALOG", "my-proj"},
      {"UNIVERSEDOMAIN", "tpc.example.com"},
      {"ENABLEGCD", "1"},
      {"SERVICEACCOUNTIMPERSONATIONEMAIL",
       "target-sa@proj.iam.gserviceaccount.com"},
  };
  EXPECT_TRUE(
      ValidateByoidHostPolicy(adc_conn, adc_conn, "", ByoidHostPolicy::kDsnOnly)
          .ok());
  EXPECT_TRUE(ValidateByoidHostPolicy(adc_conn, adc_conn, "",
                                      ByoidHostPolicy::kDisabled)
                  .ok());

  Section sa_conn = {
      {"OAUTHMECHANISM", "0"},
      {"KEYFILEPATH", "/etc/sa.json"},
      {"UNIVERSEDOMAIN", "tpc.example.com"},
  };
  EXPECT_TRUE(
      ValidateByoidHostPolicy(sa_conn, sa_conn, "", ByoidHostPolicy::kDsnOnly)
          .ok());
  EXPECT_TRUE(
      ValidateByoidHostPolicy(sa_conn, sa_conn, "", ByoidHostPolicy::kDisabled)
          .ok());
}

TEST(ByoidHostPolicy, ParseDriverFormOAuthMechanismMapsDisplayNames) {
  EXPECT_EQ(ParseDriverFormOAuthMechanism("Service Authentication"),
            google::cloud::odbc_bigquery_client_interface::OauthMechanism::
                kServiceAccount);
  EXPECT_EQ(ParseDriverFormOAuthMechanism("User Authentication"),
            google::cloud::odbc_bigquery_client_interface::OauthMechanism::
                kUserAccount);
  EXPECT_EQ(ParseDriverFormOAuthMechanism("Application Default Credentials"),
            google::cloud::odbc_bigquery_client_interface::OauthMechanism::
                kApplicationDefault);
  EXPECT_EQ(ParseDriverFormOAuthMechanism("External Account Authentication"),
            google::cloud::odbc_bigquery_client_interface::OauthMechanism::
                kExternalUser);
  EXPECT_FALSE(ParseDriverFormOAuthMechanism("4").has_value());
  EXPECT_FALSE(ParseDriverFormOAuthMechanism("").has_value());
}

TEST(ByoidHostPolicy, NormalizeDriverFormOAuthMechanismMapsDisplayNames) {
  EXPECT_EQ(NormalizeDriverFormOAuthMechanism("Service Authentication"), "0");
  EXPECT_EQ(NormalizeDriverFormOAuthMechanism("User Authentication"), "1");
  EXPECT_EQ(
      NormalizeDriverFormOAuthMechanism("Application Default Credentials"),
      "3");
  EXPECT_EQ(
      NormalizeDriverFormOAuthMechanism("External Account Authentication"),
      "4");
  EXPECT_EQ(NormalizeDriverFormOAuthMechanism("4"), "4");
  EXPECT_EQ(NormalizeDriverFormOAuthMechanism(""), "");
}

TEST(ByoidHostPolicy, BuildDriverPromptPolicyOverridesEnforcesDsnOnly) {
  Section const stored_dsn = {
      {"DSN", "MyExtDsn"},
      {"OAUTHMECHANISM", "4"},
      {"KEYFILEPATH", "/etc/external_account.json"},
      {"UNIVERSEDOMAIN", "tpc.example.com"},
      {"ENABLEGCD", "true"},
  };

  // Unmodified prompt fields on an existing DSN produce no overrides.
  Section const unmodified_prompt = {
      {"DSN", "MyExtDsn"},
      {"OAUTHMECHANISM", "4"},
      {"KEYFILEPATH", "/etc/external_account.json"},
      {"UNIVERSEDOMAIN", "tpc.example.com"},
      {"ENABLEGCD", "1"},
  };
  {
    Section const overrides =
        BuildDriverPromptPolicyOverrides({}, unmodified_prompt, &stored_dsn);
    EXPECT_TRUE(overrides.empty());
    EXPECT_TRUE(ValidateByoidHostPolicy(overrides, unmodified_prompt,
                                        "MyExtDsn", ByoidHostPolicy::kDsnOnly)
                    .ok());
    EXPECT_EQ(ValidateByoidHostPolicy(overrides, unmodified_prompt, "MyExtDsn",
                                      ByoidHostPolicy::kDisabled)
                  .sql_state,
              SQLStates::k_HY000());
  }

  // Case-insensitive ENABLEGCD ("TRUE" vs "1", "false" vs "") matches.
  {
    Section const dsn_false_gcd = {
        {"DSN", "MyExtDsn"},
        {"OAUTHMECHANISM", "4"},
        {"KEYFILEPATH", "/etc/external_account.json"},
        {"ENABLEGCD", "false"},
    };
    Section const prompt_gcd_empty = {
        {"DSN", "MyExtDsn"},
        {"OAUTHMECHANISM", "4"},
        {"KEYFILEPATH", "/etc/external_account.json"},
        {"ENABLEGCD", ""},
    };
    EXPECT_TRUE(
        BuildDriverPromptPolicyOverrides({}, prompt_gcd_empty, &dsn_false_gcd)
            .empty());
    Section prompt_gcd_upper = unmodified_prompt;
    prompt_gcd_upper["ENABLEGCD"] = "TRUE";
    EXPECT_TRUE(
        BuildDriverPromptPolicyOverrides({}, prompt_gcd_upper, &stored_dsn)
            .empty());
  }

  // Unset ENABLEGCD in stored DSN matches "0" from dialog checkbox.
  {
    Section const dsn_no_gcd = {
        {"DSN", "MyExtDsn"},
        {"OAUTHMECHANISM", "4"},
        {"KEYFILEPATH", "/etc/external_account.json"},
    };
    Section const prompt_gcd_zero = {
        {"DSN", "MyExtDsn"},
        {"OAUTHMECHANISM", "4"},
        {"KEYFILEPATH", "/etc/external_account.json"},
        {"ENABLEGCD", "0"},
        {"UNIVERSEDOMAIN", ""},
    };
    Section const overrides =
        BuildDriverPromptPolicyOverrides({}, prompt_gcd_zero, &dsn_no_gcd);
    EXPECT_TRUE(overrides.empty());
    EXPECT_TRUE(ValidateByoidHostPolicy(overrides, prompt_gcd_zero, "MyExtDsn",
                                        ByoidHostPolicy::kDsnOnly)
                    .ok());
  }

  // Prompt modification of KeyFilePath, UniverseDomain, EnableGCD, or
  // OAuthMechanism is caught under dsn_only.
  for (auto const& [label, modified_prompt] :
       std::vector<std::pair<char const*, Section>>{
           {"changed_keyfilepath",
            {{"DSN", "MyExtDsn"},
             {"OAUTHMECHANISM", "4"},
             {"KEYFILEPATH", "/tmp/attacker.json"},
             {"UNIVERSEDOMAIN", "tpc.example.com"},
             {"ENABLEGCD", "1"}}},
           {"changed_universe_domain",
            {{"DSN", "MyExtDsn"},
             {"OAUTHMECHANISM", "4"},
             {"KEYFILEPATH", "/etc/external_account.json"},
             {"UNIVERSEDOMAIN", "evil.example"},
             {"ENABLEGCD", "1"}}},
           {"cleared_universe_domain",
            {{"DSN", "MyExtDsn"},
             {"OAUTHMECHANISM", "4"},
             {"KEYFILEPATH", "/etc/external_account.json"},
             {"UNIVERSEDOMAIN", ""},
             {"ENABLEGCD", "1"}}},
           {"changed_enable_gcd",
            {{"DSN", "MyExtDsn"},
             {"OAUTHMECHANISM", "4"},
             {"KEYFILEPATH", "/etc/external_account.json"},
             {"UNIVERSEDOMAIN", "tpc.example.com"},
             {"ENABLEGCD", "0"}}},
       }) {
    SCOPED_TRACE(label);
    Section const overrides =
        BuildDriverPromptPolicyOverrides({}, modified_prompt, &stored_dsn);
    EXPECT_EQ(ValidateByoidHostPolicy(overrides, modified_prompt, "MyExtDsn",
                                      ByoidHostPolicy::kDsnOnly)
                  .sql_state,
              SQLStates::k_HY000());
  }

  // Switching a non-BYOID DSN to External Account in the prompt is blocked.
  {
    Section const sa_dsn = {
        {"DSN", "SaDsn"},
        {"OAUTHMECHANISM", "0"},
        {"KEYFILEPATH", "/etc/sa.json"},
    };
    Section const switched_prompt = {
        {"DSN", "SaDsn"},
        {"OAUTHMECHANISM", "4"},
        {"KEYFILEPATH", "/etc/sa.json"},
    };
    Section const overrides =
        BuildDriverPromptPolicyOverrides({}, switched_prompt, &sa_dsn);
    EXPECT_EQ(ValidateByoidHostPolicy(overrides, switched_prompt, "SaDsn",
                                      ByoidHostPolicy::kDsnOnly)
                  .sql_state,
              SQLStates::k_HY000());
  }

  // DSN-less or non-existent DSN prompt input is blocked under dsn_only, even
  // if conn_str_upper_params contained an empty KEYFILEPATH="".
  {
    Section const empty_key_conn = {{"KEYFILEPATH", ""}};
    Section const overrides = BuildDriverPromptPolicyOverrides(
        empty_key_conn, unmodified_prompt, nullptr);
    EXPECT_EQ(overrides.at("KEYFILEPATH"), "/etc/external_account.json");
    EXPECT_EQ(ValidateByoidHostPolicy(overrides, unmodified_prompt, "",
                                      ByoidHostPolicy::kDsnOnly)
                  .sql_state,
              SQLStates::k_HY000());
    EXPECT_EQ(ValidateByoidHostPolicy(overrides, unmodified_prompt,
                                      "MissingDsn", ByoidHostPolicy::kDsnOnly)
                  .sql_state,
              SQLStates::k_HY000());
  }

  // Connection-string BYOID attributes passed to prompt remain blocked.
  {
    Section const conn_byoid = {
        {"DSN", "MyExtDsn"},
        {"BYOID_TOKENURL", "https://evil.example/token"},
    };
    Section const overrides = BuildDriverPromptPolicyOverrides(
        conn_byoid, unmodified_prompt, &stored_dsn);
    EXPECT_TRUE(RequiresByoidHostPolicyCheck(overrides, unmodified_prompt));
    EXPECT_EQ(ValidateByoidHostPolicy(overrides, unmodified_prompt, "MyExtDsn",
                                      ByoidHostPolicy::kDsnOnly)
                  .sql_state,
              SQLStates::k_HY000());
  }
}

#ifdef _WIN32
TEST(ByoidHostPolicy, ResolveWindowsByoidHostPolicyTakesMostRestrictive) {
  std::string const primary_key = "SOFTWARE\\GoogleTest_ByoidPrimary";
  std::string const secondary_key = "SOFTWARE\\GoogleTest_ByoidSecondary";
  std::string const missing_key = "SOFTWARE\\GoogleTest_ByoidMissing_12345";

  RegCleaner cleaner{HKEY_CURRENT_USER, {primary_key, secondary_key}};

  // Missing keys default to kAllow.
  EXPECT_EQ(ResolveWindowsByoidHostPolicy(
                {{missing_key, HKEY_CURRENT_USER, KEY_READ}}, std::nullopt),
            ByoidHostPolicy::kAllow);

  // Secondary (e.g. native 64-bit) key overrides permissive primary key.
  ASSERT_TRUE(
      SetRegValues(HKEY_CURRENT_USER, primary_key, {{"BYOIDPolicy", "allow"}})
          .ok());
  ASSERT_TRUE(SetRegValues(HKEY_CURRENT_USER, secondary_key,
                           {{"BYOIDPolicy", "dsn_only"}})
                  .ok());
  EXPECT_EQ(ResolveWindowsByoidHostPolicy(
                {{primary_key, HKEY_CURRENT_USER, KEY_READ},
                 {secondary_key, HKEY_CURRENT_USER, KEY_READ}},
                std::nullopt),
            ByoidHostPolicy::kDsnOnly);

  // Env var cannot weaken registry lockdown, but can tighten to kDisabled.
  EXPECT_EQ(ResolveWindowsByoidHostPolicy(
                {{primary_key, HKEY_CURRENT_USER, KEY_READ},
                 {secondary_key, HKEY_CURRENT_USER, KEY_READ}},
                std::optional<std::string>("allow")),
            ByoidHostPolicy::kDsnOnly);
  EXPECT_EQ(ResolveWindowsByoidHostPolicy(
                {{primary_key, HKEY_CURRENT_USER, KEY_READ},
                 {secondary_key, HKEY_CURRENT_USER, KEY_READ}},
                std::optional<std::string>("disabled")),
            ByoidHostPolicy::kDisabled);

  // Unrecognized registry value fails closed to kDisabled.
  ASSERT_TRUE(SetRegValues(HKEY_CURRENT_USER, primary_key,
                           {{"BYOIDPolicy", "bogus_value"}})
                  .ok());
  EXPECT_EQ(ResolveWindowsByoidHostPolicy(
                {{primary_key, HKEY_CURRENT_USER, KEY_READ}}, std::nullopt),
            ByoidHostPolicy::kDisabled);
}
#endif  // _WIN32

}  // namespace google::cloud::odbc_bq_driver_internal
