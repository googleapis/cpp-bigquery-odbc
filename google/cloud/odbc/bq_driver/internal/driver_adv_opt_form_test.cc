// Copyright 2025 Google LLC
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

#include "google/cloud/odbc/bq_driver/internal/driver_adv_opt_form.h"
#include <gtest/gtest.h>

namespace google::cloud::odbc_bq_driver_internal {

class AdvanceOptionsTest : public ::testing::Test {
 protected:
  AdvanceOptions* advance_options;

  void SetUp() override {
    advance_options = new AdvanceOptions();
    HFONT h_font =
        CreateFont(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                   DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    advance_options->CreateLanguageControls(h_font);
    advance_options->CreateLargeResultsControls(h_font);
    advance_options->CreateHighThroughputControls(h_font);
    advance_options->CreateEncryptionControls(h_font);
    advance_options->CreateSessionControls(h_font);
    advance_options->CreateAdditionalControls(h_font);
    advance_options->CreateButtons(h_font);
  }

  void TearDown() override {
    if (advance_options->GetHwnd() != nullptr) {
      DestroyWindow(advance_options->GetHwnd());
    }
    delete advance_options;
  }

  void ProcessMessages() {
    MSG msg;
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }
  }

  void ClickButton(HWND hwnd, int button_id) {
    HWND button = GetDlgItem(hwnd, button_id);
    ASSERT_NE(button, nullptr) << "Button should be created.";
    SendMessage(button, BM_CLICK, 0, 0);
    ProcessMessages();
  }
};
TEST_F(AdvanceOptionsTest, ShowWindow) {
  HWND hwnd = advance_options->GetHwnd();
  ASSERT_EQ(hwnd, nullptr) << "Window should not be shown initially.";

  advance_options->Show(nullptr);

  hwnd = advance_options->GetHwnd();
  ASSERT_NE(hwnd, nullptr) << "Window should be created and displayed.";

  ShowWindow(hwnd, SW_SHOWNORMAL);
  ASSERT_EQ(IsWindow(hwnd), TRUE)
      << "Window should be visible after calling Show.";
}

TEST_F(AdvanceOptionsTest, AllowedProjectsRoundTripsThroughOk) {
  // A saved value should appear in the field when the dialog opens, and OK
  // should save back whatever the field then holds.
  advance_options->SetValues({{"AllowedProjects", "project-a,project-b"}});

  // Show() runs a modal GetMessage loop. Queue WM_QUIT first so it builds the
  // controls and returns immediately instead of blocking this test; the window
  // itself stays alive for the assertions below.
  PostQuitMessage(0);
  advance_options->Show(nullptr);
  HWND hwnd = advance_options->GetHwnd();
  ASSERT_NE(hwnd, nullptr) << "Window should be created and displayed.";

  HWND h_edit = GetDlgItem(hwnd, kIdcAllowedProjectsEdit);
  ASSERT_NE(h_edit, nullptr) << "Allowed projects field should be created.";
  char buffer[256] = {0};
  GetWindowText(h_edit, buffer, sizeof(buffer));
  EXPECT_STREQ(buffer, "project-a,project-b");

  SetWindowText(h_edit, "project-a");
  ClickButton(hwnd, kIdcOKButton);

  EXPECT_EQ(advance_options->GetAllowedProjects(), "project-a");
}

TEST_F(AdvanceOptionsTest, SkipHtapiArrowValidationUncheckRoundTripsThroughOk) {
  advance_options->SetValues(
      {{"AllowHtapiForLargeResults", "1"}, {"SkipHtapiArrowValidation", "1"}});

  PostQuitMessage(0);
  advance_options->Show(nullptr);
  HWND hwnd = advance_options->GetHwnd();
  ASSERT_NE(hwnd, nullptr) << "Window should be created and displayed.";

  EXPECT_TRUE(
      IsWindowEnabled(GetDlgItem(hwnd, kIdcSkipHtapiArrowValidationCheckbox)));
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcSkipHtapiArrowValidationCheckbox),
            BST_CHECKED);

  CheckDlgButton(hwnd, kIdcSkipHtapiArrowValidationCheckbox, BST_UNCHECKED);
  ClickButton(hwnd, kIdcOKButton);
  EXPECT_EQ(advance_options->GetSkipHtapiArrowValidation(), "0");
}

TEST_F(AdvanceOptionsTest, SkipHtapiArrowValidationCheckRoundTripsThroughOk) {
  advance_options->SetValues(
      {{"AllowHtapiForLargeResults", "1"}, {"SkipHtapiArrowValidation", "0"}});

  PostQuitMessage(0);
  advance_options->Show(nullptr);
  HWND hwnd = advance_options->GetHwnd();
  ASSERT_NE(hwnd, nullptr) << "Window should be created and displayed.";

  EXPECT_TRUE(
      IsWindowEnabled(GetDlgItem(hwnd, kIdcSkipHtapiArrowValidationCheckbox)));
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcSkipHtapiArrowValidationCheckbox),
            BST_UNCHECKED);

  CheckDlgButton(hwnd, kIdcSkipHtapiArrowValidationCheckbox, BST_CHECKED);
  ClickButton(hwnd, kIdcOKButton);
  EXPECT_EQ(advance_options->GetSkipHtapiArrowValidation(), "1");
}

TEST_F(AdvanceOptionsTest, SkipHtapiArrowValidationDisabledUnlessHtapiEnabled) {
  advance_options->SetValues(
      {{"AllowHtapiForLargeResults", "0"}, {"SkipHtapiArrowValidation", "1"}});

  PostQuitMessage(0);
  advance_options->Show(nullptr);
  HWND hwnd = advance_options->GetHwnd();
  ASSERT_NE(hwnd, nullptr) << "Window should be created and displayed.";

  HWND h_skip_checkbox = GetDlgItem(hwnd, kIdcSkipHtapiArrowValidationCheckbox);
  ASSERT_NE(h_skip_checkbox, nullptr);
  EXPECT_FALSE(IsWindowEnabled(h_skip_checkbox));
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcSkipHtapiArrowValidationCheckbox),
            BST_UNCHECKED);

  ClickButton(hwnd, kIdcAllowHighThroughputCheckbox);
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcAllowHighThroughputCheckbox),
            BST_CHECKED);
  EXPECT_TRUE(IsWindowEnabled(h_skip_checkbox));

  ClickButton(hwnd, kIdcSkipHtapiArrowValidationCheckbox);
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcSkipHtapiArrowValidationCheckbox),
            BST_CHECKED);

  ClickButton(hwnd, kIdcAllowHighThroughputCheckbox);
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcAllowHighThroughputCheckbox),
            BST_UNCHECKED);
  EXPECT_FALSE(IsWindowEnabled(h_skip_checkbox));
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcSkipHtapiArrowValidationCheckbox),
            BST_UNCHECKED);

  ClickButton(hwnd, kIdcOKButton);
  EXPECT_EQ(advance_options->GetAllowHtapiForLargeResultsCheckbox(), "0");
  EXPECT_EQ(advance_options->GetSkipHtapiArrowValidation(), "0");
}

TEST_F(AdvanceOptionsTest, SetValuesValidinput) {
  Section attribute_map = {{"SQLDialect", "1"},
                           {"LargeResultsDatasetId", "dataset1"},
                           {"KMSKeyName", "key123"},
                           {"RowsFetchedPerBlock", "500"},
                           {"DefaultStringColumnLength", "10000"},
                           {"LargeResultsTempTableExpirationTime", "3600000"},
                           {"SessionLocation", "USA"},
                           {"AdditionalProjects", "projectA,projectB"},
                           {"AllowedProjects", "projectC,projectD"},
                           {"QueryProperties", "property1=value1"},
                           {"MaxThreads", "10"},
                           {"MaxRetries", "9"},
                           {"SkipHtapiArrowValidation", "1"}};

  AdvanceOptions options;
  options.SetValues(attribute_map);

  EXPECT_EQ(options.GetLanguageDialect(), "GoogleSQL");
  EXPECT_EQ(options.GetDatasetName(), "dataset1");
  EXPECT_EQ(options.GetEncryptionKey(), "key123");
  EXPECT_EQ(options.GetRowsPerBlock(), "500");
  EXPECT_EQ(options.GetDefaultStringLength(), "10000");
  EXPECT_EQ(options.GetTempTableExpiration(), "3600000");
  EXPECT_EQ(options.GetSessionLocation(), "USA");
  EXPECT_EQ(options.GetAdditionalProjects(), "projectA,projectB");
  EXPECT_EQ(options.GetAllowedProjects(), "projectC,projectD");
  EXPECT_EQ(options.GetQueryProperties(), "property1=value1");
  EXPECT_EQ(options.GetMaxThreads(), "10");
  EXPECT_EQ(options.GetMaxRetries(), "9");
  EXPECT_EQ(options.GetSkipHtapiArrowValidation(), "1");
}
TEST_F(AdvanceOptionsTest, SetValuesMissingkeys) {
  Section attribute_map = {
      {"SQLDialect", "1"},
  };

  AdvanceOptions options;
  options.SetValues(attribute_map);

  EXPECT_EQ(options.GetLanguageDialect(), "GoogleSQL");
  EXPECT_EQ(options.GetMaxThreads(), "8");
  EXPECT_EQ(options.GetMaxRetries(), "6");
  EXPECT_EQ(options.GetDatasetName(), "_odbc_temp_tables");
  EXPECT_EQ(options.GetEncryptionKey(), "");
  EXPECT_EQ(options.GetRowsPerBlock(), "100000");
  EXPECT_EQ(options.GetDefaultStringLength(), "16384");
  EXPECT_EQ(options.GetTempTableExpiration(), "3600000");
  EXPECT_EQ(options.GetSessionLocation(), "");
  EXPECT_EQ(options.GetAdditionalProjects(), "");
  EXPECT_EQ(options.GetAllowedProjects(), "");
  EXPECT_EQ(options.GetQueryProperties(), "");
  EXPECT_EQ(options.GetAllowHtapiForLargeResultsCheckbox(), "");
  EXPECT_EQ(options.GetSkipHtapiArrowValidation(), "");
}

TEST_F(AdvanceOptionsTest, ResetToDefaultsClearsAllowedProjects) {
  AdvanceOptions options;
  options.SetValues({{"AllowedProjects", "projectC,projectD"},
                     {"SkipHtapiArrowValidation", "1"}});
  ASSERT_EQ(options.GetAllowedProjects(), "projectC,projectD");
  ASSERT_EQ(options.GetSkipHtapiArrowValidation(), "1");

  options.ResetToDefaults();

  EXPECT_EQ(options.GetAllowedProjects(), "");
  EXPECT_EQ(options.GetSkipHtapiArrowValidation(), "");
}

}  // namespace google::cloud::odbc_bq_driver_internal
