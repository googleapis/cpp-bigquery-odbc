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

#include "google/cloud/odbc/bq_driver/odbc_windows.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_internal_commons.h"
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace google::cloud::odbc_bq_driver {
using google::cloud::odbc_bq_driver_internal::GetDsnSectionWin;
using google::cloud::odbc_bq_driver_internal::GetSectionWin;
using google::cloud::odbc_bq_driver_internal::Section;

TEST(ConfigDSNInternal, NullDriverDetails) {
  HWND hwnd_parent = NULL;
  WORD f_request = ODBC_ADD_DSN;
  LPCSTR lpsz_driver = NULL;
  LPCSTR lpsz_attributes =
      "DSN=Personnel Data\0UID=Smith\0PWD=Sesame\0DATABASE=Personnel\0\0";
  auto status =
      ConfigDSNInternal(hwnd_parent, f_request, lpsz_driver, lpsz_attributes);
  EXPECT_EQ(status, false);
}

TEST(ConfigDSNInternal, NullAttributes) {
  HWND hwnd_parent = NULL;
  WORD f_request = ODBC_ADD_DSN;
  LPCSTR lpsz_driver = NULL;
  LPCSTR lpsz_attributes = NULL;
  auto status =
      ConfigDSNInternal(hwnd_parent, f_request, lpsz_driver, lpsz_attributes);
  EXPECT_EQ(status, false);
}

TEST(ConfigDSNInternal, NullRequest) {
  HWND hwnd_parent = NULL;
  WORD f_request = NULL;
  LPCSTR lpsz_driver = "SQL Server";
  LPCSTR lpsz_attributes =
      "DSN=Personnel Data\0UID=Smith\0PWD=Sesame\0DATABASE=Personnel\0\0";
  auto status =
      ConfigDSNInternal(hwnd_parent, f_request, lpsz_driver, lpsz_attributes);
  EXPECT_EQ(status, false);
}

TEST(ConfigDSNInternal, NullhandleSuccess) {
  HWND hwnd_parent = NULL;
  WORD f_request = ODBC_ADD_DSN;
  LPCSTR lpsz_driver = "ODBC Driver For BigQuery";
  LPCSTR lpsz_attributes =
      "DSN=Personnel Data\0Email=Smith.Sesame@gmail.com\0Dataset=Personnel\0\0";
  auto result =
      ConfigDSNInternal(hwnd_parent, f_request, lpsz_driver, lpsz_attributes);
  EXPECT_EQ(result, true);
  auto status = GetSectionWin("SOFTWARE\\ODBC\\ODBC.INI\\Personnel Data");
  std::shared_ptr<Section> section2 = status.GetValue();
  ASSERT_TRUE(section2);

  EXPECT_EQ(section2->at("Email"), "Smith.Sesame@gmail.com");
  EXPECT_EQ(section2->at("DefaultDataset"), "Personnel");
  EXPECT_EQ(section2->at("MaxThreads"), "8");
  EXPECT_EQ(section2->at("MaxRetries"), "6");
  EXPECT_EQ(section2->at("LargeResultsDatasetId"), "_odbc_temp_tables");
  EXPECT_EQ(section2->at("LargeResultsTempTableExpirationTime"), "3600000");
  EXPECT_EQ(section2->at("RowsFetchedPerBlock"), "100000");
  EXPECT_EQ(section2->at("DefaultStringColumnLength"), "16384");
  result = ConfigDSNInternal(hwnd_parent, ODBC_REMOVE_DSN, lpsz_driver,
                             lpsz_attributes);
  EXPECT_EQ(result, true);
}

TEST(ConfigDSNInternal, KeylessAttributeReturnsFalseAndPostsInstallerError) {
  LPCSTR lpsz_attributes = "DSN=InvalidAttrDsn\0KeylessToken\0\0";
  bool result = ConfigDSNInternal(NULL, ODBC_ADD_DSN,
                                  "ODBC Driver for BigQuery", lpsz_attributes);
  EXPECT_FALSE(result);

  DWORD error_code = 0;
  char err_msg[512] = {};
  WORD msg_len = 0;
  RETCODE rc = SQLInstallerError(1, &error_code, err_msg,
                                 static_cast<WORD>(sizeof(err_msg)), &msg_len);
  EXPECT_EQ(rc, SQL_SUCCESS);
  EXPECT_EQ(error_code, static_cast<DWORD>(ODBC_ERROR_INVALID_KEYWORD_VALUE));
}

TEST(ConfigDSNInternal, SingleNulEmptyAttributesReturnsFalseOnInvalidRequest) {
  std::vector<char> single_nul(1, '\0');
  EXPECT_FALSE(ConfigDSNInternal(NULL, 0, "ODBC Driver for BigQuery",
                                 single_nul.data()));
}

TEST(ConfigDSNInternal, SemicolonInDescriptionSucceeds) {
  LPCSTR lpsz_driver = "ODBC Driver for BigQuery";
  LPCSTR lpsz_attributes =
      "DSN=SemicolonTestDsn\0Description=Dept A; Dept B\0\0";
  bool added =
      ConfigDSNInternal(NULL, ODBC_ADD_DSN, lpsz_driver, lpsz_attributes);
  ASSERT_TRUE(added);

  struct ScopedDsnCleanup {
    LPCSTR driver;
    LPCSTR attributes;
    ~ScopedDsnCleanup() {
      EXPECT_TRUE(ConfigDSNInternal(NULL, ODBC_REMOVE_DSN, driver, attributes));
    }
  } cleanup{lpsz_driver, lpsz_attributes};

  auto status = GetDsnSectionWin("SemicolonTestDsn");
  ASSERT_TRUE(status.Ok());
  ASSERT_NE(*status, nullptr);
  auto const it = (*status)->find("Description");
  ASSERT_NE(it, (*status)->end());
  EXPECT_EQ(it->second, "Dept A; Dept B");
}

TEST(ConfigDSNInternal, PreservesProxyPwdEncWithoutDoubleEncryption) {
  using google::cloud::odbc_bq_driver_internal::DecryptPassword;
  using google::cloud::odbc_bq_driver_internal::EncryptPassword;

  LPCSTR lpsz_driver = "ODBC Driver for BigQuery";
  std::string const encrypted_pwd = EncryptPassword("proxy-secret");
  ASSERT_FALSE(encrypted_pwd.empty());

  std::string attrs = "DSN=ProxyEncPreserveTestDsn";
  attrs.push_back('\0');
  attrs += "ProxyPwd_Enc=" + encrypted_pwd;
  attrs.push_back('\0');
  attrs.push_back('\0');

  bool added = ConfigDSNInternal(NULL, ODBC_ADD_DSN, lpsz_driver, attrs.data());
  ASSERT_TRUE(added);

  struct ScopedDsnCleanup {
    LPCSTR driver;
    LPCSTR attributes;
    ~ScopedDsnCleanup() {
      EXPECT_TRUE(ConfigDSNInternal(NULL, ODBC_REMOVE_DSN, driver, attributes));
    }
  } cleanup{lpsz_driver, attrs.data()};

  auto status = GetDsnSectionWin("ProxyEncPreserveTestDsn");
  ASSERT_TRUE(status.Ok());
  ASSERT_NE(*status, nullptr);
  auto const it = (*status)->find("ProxyPwd_Enc");
  ASSERT_NE(it, (*status)->end());
  EXPECT_EQ(it->second, encrypted_pwd);

  auto decrypted = DecryptPassword(it->second);
  ASSERT_TRUE(decrypted.Ok());
  EXPECT_EQ(*decrypted, "proxy-secret");
}

TEST(ConfigDSNInternal, EncryptsProxyPwdIntoProxyPwdEnc) {
  using google::cloud::odbc_bq_driver_internal::DecryptPassword;

  LPCSTR lpsz_driver = "ODBC Driver for BigQuery";
  LPCSTR lpsz_attributes =
      "DSN=ProxyEncPopulateTestDsn\0ProxyPwd=proxy-secret\0\0";
  bool added =
      ConfigDSNInternal(NULL, ODBC_ADD_DSN, lpsz_driver, lpsz_attributes);
  ASSERT_TRUE(added);

  struct ScopedDsnCleanup {
    LPCSTR driver;
    LPCSTR attributes;
    ~ScopedDsnCleanup() {
      EXPECT_TRUE(ConfigDSNInternal(NULL, ODBC_REMOVE_DSN, driver, attributes));
    }
  } cleanup{lpsz_driver, lpsz_attributes};

  auto status = GetDsnSectionWin("ProxyEncPopulateTestDsn");
  ASSERT_TRUE(status.Ok());
  ASSERT_NE(*status, nullptr);
  auto const it = (*status)->find("ProxyPwd_Enc");
  ASSERT_NE(it, (*status)->end());
  ASSERT_FALSE(it->second.empty());

  auto decrypted = DecryptPassword(it->second);
  ASSERT_TRUE(decrypted.Ok());
  EXPECT_EQ(*decrypted, "proxy-secret");
}

TEST(ConvertLogLevel, ValidateLogLevelConversion) {
  // Success
  EXPECT_EQ(ConvertLogLevel("LOG_INFO"), "3");
  EXPECT_EQ(ConvertLogLevel("LOG_OFF"), "0");

  // Invalid
  EXPECT_EQ(ConvertLogLevel("Invalid"), "");
  EXPECT_EQ(ConvertLogLevel(""), "");
  EXPECT_EQ(ConvertLogLevel("LOG"), "");
}
}  // namespace google::cloud::odbc_bq_driver
