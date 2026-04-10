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

#include "google/cloud/odbc/bq_driver/internal/driver_form.h"
#include "google/cloud/odbc/bq_driver/internal/odbc_internal_commons.h"
#include "google/cloud/odbc/testing/utils/status_matchers.h"
#include <gtest/gtest.h>

namespace google::cloud::odbc_bq_driver_internal {
using google::cloud::odbc_internal::SQLStates;
using google::cloud::odbc_testing_utils::StatusRecIs;
using ::testing::HasSubstr;

class DriverFormTest : public ::testing::Test {
 protected:
  DriverForm* form = nullptr;
  std::thread ui_thread;

  void SetUp() override {
    form = new DriverForm();
    form->ResetToDefaults();

    // Run UI in background thread so Show() doesn't block tests
    ui_thread = std::thread([this]() { form->Show(); });

    WaitForWindow();
  }

  void TearDown() override {
    if (form && form->GetHwnd() != nullptr) {
      PostMessage(form->GetHwnd(), WM_CLOSE, 0, 0);
    }

    if (ui_thread.joinable()) ui_thread.join();

    delete form;
  }

  void ProcessMessages() {
    MSG msg;
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }
  }

  void WaitForWindow() {
    for (int i = 0; i < 40; ++i) {
      ProcessMessages();
      if (form->GetHwnd() && IsWindow(form->GetHwnd())) return;
      Sleep(50);
    }
  }

  void ClickButton(HWND hwnd, int button_id) {
    HWND button = GetDlgItem(hwnd, button_id);
    ASSERT_NE(button, nullptr);
    SendMessage(button, BM_CLICK, 0, 0);
    ProcessMessages();
  }
};
void MockOpenFileDialog(HWND hwnd, HWND h_edit, char const* simulated_path) {
  OpenFileDialog(hwnd, h_edit, simulated_path);
}

TEST_F(DriverFormTest, TestUIOpens) {
  ASSERT_NE(form->GetHwnd(), nullptr) << "Form window should be created.";
  ASSERT_TRUE(IsWindow(form->GetHwnd())) << "Form window should be visible.";
}

TEST_F(DriverFormTest, TestButtonClickCancel) {
  ASSERT_NE(form->GetHwnd(), nullptr);

  ClickButton(form->GetHwnd(), kIdcButtonCancel);

  ProcessMessages();

  EXPECT_EQ(IsWindow(form->GetHwnd()), FALSE);
}
TEST_F(DriverFormTest, TestAuthDropdown) {
  ProcessMessages();

  HWND hwnd = form->GetHwnd();
  ASSERT_NE(hwnd, nullptr);

  HWND h_combo_box = nullptr;

  // Wait for the control to appear
  for (int i = 0; i < 20; ++i) {
    ProcessMessages();
    h_combo_box = GetDlgItem(hwnd, kIdcAuthBox);
    if (h_combo_box != nullptr) break;
    Sleep(50);
  }

  ASSERT_NE(h_combo_box, nullptr) << "Auth dropdown should be created.";

  ASSERT_EQ(SendMessage(h_combo_box, CB_GETCOUNT, 0, 0), 3)
      << "Auth dropdown should have 3 items.";

  int selected_index = SendMessage(h_combo_box, CB_GETCURSEL, 0, 0);
  ASSERT_EQ(selected_index, 0);

  char buffer[256];
  SendMessage(h_combo_box, CB_GETLBTEXT, selected_index, (LPARAM)buffer);
  ASSERT_STREQ(buffer, "Service Authentication")
      << "First item text should be 'Service Authentication'.";

  SendMessage(h_combo_box, CB_GETLBTEXT, 1, (LPARAM)buffer);
  ASSERT_STREQ(buffer, "Application Default Credentials")
      << "Second item text should be 'Application Default Credentials'.";

  SendMessage(h_combo_box, CB_GETLBTEXT, 2, (LPARAM)buffer);
  ASSERT_STREQ(buffer, "External Account Authentication")
      << "Third item text should be 'External Account Authentication'.";
}

TEST_F(DriverFormTest, SetValuesUserAuthentication) {
  Section attributes = {{"DSN", "test_user_dsn"},
                        {"OAuthMechanism", "1"},
                        {"RefreshToken", "test_refresh_token"},
                        {"ClientId", "test_client_id"},
                        {"ClientSecret", "test_client_secret"},
                        {"UseDefaultClientCredentials", "0"},
                        {"Catalog", "test_catalog"},
                        {"DefaultDataset", "test_dataset"}};

  form->SetValues(attributes);

  EXPECT_EQ(form->GetOAuthMechanism(), "User Authentication");
  EXPECT_EQ(form->GetRefreshToken(), "test_refresh_token");
  EXPECT_EQ(form->GetClientId(), "test_client_id");
  EXPECT_EQ(form->GetClientSecret(), "test_client_secret");
  EXPECT_EQ(form->GetUseDefaultClientCredentials(), "0");
  EXPECT_EQ(form->GetCatalogName(), "test_catalog");
  EXPECT_EQ(form->GetDatasetName(), "test_dataset");
}

TEST_F(DriverFormTest, SetValuesUserAuthenticationEncrypted) {
  Section attributes = {
      {"DSN", "test_user_dsn"},
      {"OAuthMechanism", "1"},
      {"RefreshToken", ""},
      {"RefreshToken_Enc", EncryptPassword("test_refresh_token")},
      {"ClientId", ""},
      {"ClientId_Enc", EncryptPassword("test_client_id")},
      {"ClientSecret", ""},
      {"ClientSecret_Enc", EncryptPassword("test_client_secret")},
      {"UseDefaultClientCredentials", "0"},
      {"Catalog", "test_catalog"},
      {"DefaultDataset", "test_dataset"}};

  form->SetValues(attributes);

  EXPECT_EQ(form->GetOAuthMechanism(), "User Authentication");
  EXPECT_EQ(form->GetRefreshToken(), "test_refresh_token");
  EXPECT_EQ(form->GetClientId(), "test_client_id");
  EXPECT_EQ(form->GetClientSecret(), "test_client_secret");
  EXPECT_EQ(form->GetUseDefaultClientCredentials(), "0");
  EXPECT_EQ(form->GetCatalogName(), "test_catalog");
  EXPECT_EQ(form->GetDatasetName(), "test_dataset");
}

// Temporarily disabled while "User Authentication" is omitted from the dropdown
// until the sign-on UI is merged.
TEST_F(DriverFormTest, DISABLED_TestUserAuthDynamicControls) {
  HWND hwnd = form->GetHwnd();
  HWND h_combo_box = GetDlgItem(hwnd, kIdcAuthBox);
  ASSERT_NE(h_combo_box, nullptr);

  // Select "User Authentication" (index 1)
  SendMessage(h_combo_box, CB_SETCURSEL, 1, 0);
  SendMessage(hwnd, WM_COMMAND, MAKEWPARAM(kIdcAuthBox, CBN_SELCHANGE),
              reinterpret_cast<LPARAM>(h_combo_box));
  ProcessMessages();

  EXPECT_FALSE(IsWindowVisible(GetDlgItem(hwnd, kIdcKeyfileEdit)));
  EXPECT_FALSE(IsWindowVisible(GetDlgItem(hwnd, kIdcBrowseButton)));
  EXPECT_TRUE(IsWindowVisible(GetDlgItem(hwnd, kIdcSignInHeader)));
  EXPECT_TRUE(IsWindowVisible(GetDlgItem(hwnd, kIdcSignInButton)));
  EXPECT_TRUE(IsWindowVisible(GetDlgItem(hwnd, kIdcRefreshTokenEdit)));
  EXPECT_TRUE(IsWindowVisible(GetDlgItem(hwnd, kIdcUseDefaultCredsCheckbox)));
  EXPECT_TRUE(IsWindowVisible(GetDlgItem(hwnd, kIdcClientIdEdit)));
  EXPECT_TRUE(IsWindowVisible(GetDlgItem(hwnd, kIdcClientSecretEdit)));

  // By default "Use Default Client Credentials" is checked, so Client ID and
  // Client Secret headers and edit boxes are disabled.
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcUseDefaultCredsCheckbox), BST_CHECKED);
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientIdHeader)));
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientIdEdit)));
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientSecretHeader)));
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientSecretEdit)));

  // Uncheck "Use Default Client Credentials" -> Client ID & Secret enabled.
  CheckDlgButton(hwnd, kIdcUseDefaultCredsCheckbox, BST_UNCHECKED);
  SendMessage(
      hwnd, WM_COMMAND, MAKEWPARAM(kIdcUseDefaultCredsCheckbox, BN_CLICKED),
      reinterpret_cast<LPARAM>(GetDlgItem(hwnd, kIdcUseDefaultCredsCheckbox)));
  ProcessMessages();

  EXPECT_TRUE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientIdHeader)));
  EXPECT_TRUE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientIdEdit)));
  EXPECT_TRUE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientSecretHeader)));
  EXPECT_TRUE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientSecretEdit)));
}

TEST_F(DriverFormTest, SetValuesDefaultsToUseDefaultClientCredentials) {
  HWND hwnd = form->GetHwnd();
  Section attributes = {{"DSN", "test_user_auth"},
                        {"OAuthMechanism", "1"},
                        {"RefreshToken", "test_refresh_token"},
                        {"ClientId", ""},
                        {"ClientSecret", ""},
                        {"UseDefaultClientCredentials", "0"},
                        {"Catalog", "test_catalog"},
                        {"DefaultDataset", "test_dataset"}};

  form->SetValues(attributes);

  EXPECT_EQ(form->GetOAuthMechanism(), "User Authentication");
  EXPECT_EQ(form->GetUseDefaultClientCredentials(), "1");
  EXPECT_EQ(IsDlgButtonChecked(hwnd, kIdcUseDefaultCredsCheckbox), BST_CHECKED);
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientIdHeader)));
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientIdEdit)));
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientSecretHeader)));
  EXPECT_FALSE(IsWindowEnabled(GetDlgItem(hwnd, kIdcClientSecretEdit)));
}

TEST_F(DriverFormTest, SetValuesValidinput) {
  ProcessMessages();  // Ensure UI controls are created

  Section attributes = {{"DSN", "test"},
                        {"OAuthMechanism", "0"},
                        {"KeyFilePath", "/path/to/key"},
                        {"Catalog", "test_catalog"},
                        {"DefaultDataset", "test_dataset"}};

  form->SetValues(attributes);

  ProcessMessages();  // Let UI update

  EXPECT_EQ(form->GetOAuthMechanism(), "Service Authentication");
  EXPECT_EQ(form->GetKeyFilePath(), "/path/to/key");
  EXPECT_EQ(form->GetCatalogName(), "test_catalog");
  EXPECT_EQ(form->GetDatasetName(), "test_dataset");
}

TEST_F(DriverFormTest, SetValuesCheckcaseinsensitive) {
  ProcessMessages();
  Section attributes = {{"DSN", "test"},
                        {"OAuthMechanISM", "0"},
                        {"KeyFilePATH", "/path/to/key"},
                        {"CaTaLoG", "test_catalog"},
                        {"DefAUltDAtaSET", "test_dataset"}};

  form->SetValues(attributes);
  ProcessMessages();  // Let UI update

  EXPECT_EQ(form->GetOAuthMechanism(), "Service Authentication");
  EXPECT_EQ(form->GetKeyFilePath(), "/path/to/key");
  EXPECT_EQ(form->GetCatalogName(), "test_catalog");
  EXPECT_EQ(form->GetDatasetName(), "test_dataset");
}

TEST_F(DriverFormTest, SetValuesMissingattributes) {
  Section attributes = {
      {"OAuthMechanism", "0"},
  };

  Section trace_log_attributes = {{"LogFile", "/path/to/file"}};
  form->SetValues(attributes);
  form->SetLogTraceValues(trace_log_attributes);

  ProcessMessages();  // Let UI update

  EXPECT_EQ(form->GetOAuthMechanism(), "Service Authentication");
  EXPECT_EQ(form->GetKeyFilePath(), "");
  EXPECT_EQ(form->GetCatalogName(), "");
  EXPECT_EQ(form->GetDatasetName(), "");
  EXPECT_EQ(form->GetLogLevel(), "LOG_OFF");
  EXPECT_EQ(form->GetLogFilePath(), "");
}

TEST_F(DriverFormTest, SetValuesEmptyinput) {
  Section attributes = {};

  form->SetValues(attributes);
  form->SetLogTraceValues({});

  EXPECT_EQ(form->GetOAuthMechanism(), "");
  EXPECT_EQ(form->GetKeyFilePath(), "");
  EXPECT_EQ(form->GetCatalogName(), "");
  EXPECT_EQ(form->GetDatasetName(), "");
  EXPECT_EQ(form->GetLogLevel(), "LOG_OFF");
  EXPECT_EQ(form->GetLogFilePath(), "");
}

TEST_F(DriverFormTest, TestConnectionSectionisnull) {
  Section log_section;
  auto status = DriverForm::TestODBCConnection(nullptr, log_section);
  EXPECT_THAT(status, StatusRecIs(SQLStates::k_HY000(),
                                  HasSubstr("The provided section is null.")));
}

TEST_F(DriverFormTest, TestConnectionOauthmechanismismissing) {
  auto section = std::make_shared<Section>();
  (*section)["KeyFilePath"] = "ValidKeyFilePath";
  (*section)["Catalog"] = "CatalogValue";
  Section log_section;
  auto status = DriverForm::TestODBCConnection(section, log_section);
  EXPECT_THAT(status,
              StatusRecIs(SQLStates::k_HY000(),
                          HasSubstr("OAuthMechanism is missing or empty")));
}

TEST_F(DriverFormTest, TestConnectionWrongoauth) {
  auto section = std::make_shared<Section>();
  Section log_section;
  (*section)["KeyFilePath"] = "ValidKeyFilePath";
  (*section)["OAuthMechanism"] = "OAuthMechanismValue";
  auto status = DriverForm::TestODBCConnection(section, log_section);
  EXPECT_THAT(
      status,
      StatusRecIs(SQLStates::k_HY000(),
                  HasSubstr("OAuthMechanism must be 'Service Authentication', "
                            "'User Authentication', "
                            "'Application Default Credentials', or "
                            "'External Account Authentication'.")));
}

TEST_F(DriverFormTest, TestConnectionUserAuthMissingRefreshToken) {
  auto section = std::make_shared<Section>();
  (*section)["OAuthMechanism"] = "User Authentication";
  auto status = DriverForm::TestODBCConnection(section, {});
  EXPECT_THAT(status,
              StatusRecIs(SQLStates::k_HY000(),
                          HasSubstr("RefreshToken is missing or empty.")));
}

TEST_F(DriverFormTest, TestConnectionUserAuthMissingClientCreds) {
  auto section = std::make_shared<Section>();
  (*section)["OAuthMechanism"] = "User Authentication";
  (*section)["RefreshToken"] = "some_refresh_token";
  (*section)["UseDefaultClientCredentials"] = "0";
  auto status = DriverForm::TestODBCConnection(section, {});
  EXPECT_THAT(
      status,
      StatusRecIs(SQLStates::k_HY000(),
                  HasSubstr("ClientId or ClientSecret is missing or empty.")));
}
TEST_F(DriverFormTest, GetCatalogAndDatasetInvalidinputforcatalog) {
  auto result = DriverForm::GetCatalogAndDataset("Catalog", "", "");
  EXPECT_FALSE(result.Ok());
  EXPECT_EQ(result.GetStatusRecord().message,
            "The path to the external auth JSON file can't be empty");
}
TEST_F(DriverFormTest, GetCatalogAndDatasetInvalidinputfordataset) {
  auto result = DriverForm::GetCatalogAndDataset("DefaultDataset", "", "");
  EXPECT_FALSE(result.Ok());
  EXPECT_EQ(result.GetStatusRecord().message,
            "The path to the external auth JSON file can't be empty");
}

TEST_F(DriverFormTest, TestEncryptDataDropdown) {
  HWND h_encrypt_data_combo_box =
      GetDlgItem(form->GetHwnd(), kIdcEncryptDataComboBox);
  ASSERT_NE(h_encrypt_data_combo_box, nullptr)
      << "Encrypt Data dropdown should be created.";

  ASSERT_EQ(SendMessage(h_encrypt_data_combo_box, CB_GETCOUNT, 0, 0), 2)
      << "Encrypt Data dropdown should have 2 items.";

  int selected_index =
      SendMessage(h_encrypt_data_combo_box, CB_GETCURSEL, 0, 0);
  ASSERT_EQ(selected_index, 0) << "First item should be selected by default.";

  char buffer[256];
  SendMessage(h_encrypt_data_combo_box, CB_GETLBTEXT, selected_index,
              (LPARAM)buffer);
  ASSERT_STREQ(buffer, "For Current User Only")
      << "First item text should be 'For Current User Only'.";
}

TEST_F(DriverFormTest, TestMinTLSVersionDropdown) {
  HWND h_min_tls_combo_box = GetDlgItem(form->GetHwnd(), kIdcMinTLSComboBox);
  ASSERT_NE(h_min_tls_combo_box, nullptr)
      << "Minimum TLS Version dropdown should be created.";

  ASSERT_EQ(SendMessage(h_min_tls_combo_box, CB_GETCOUNT, 0, 0), 1)
      << "Minimum TLS Version dropdown should have 3 items.";

  int selected_index = SendMessage(h_min_tls_combo_box, CB_GETCURSEL, 0, 0);
  ASSERT_EQ(selected_index, 0) << "First item should be selected by default.";

  char buffer[256];
  SendMessage(h_min_tls_combo_box, CB_GETLBTEXT, selected_index,
              (LPARAM)buffer);
  ASSERT_STREQ(buffer, "1.2") << "Selected TLS version should be '1.2'.";
}

TEST_F(DriverFormTest, TestProxyOptionsButton) {
  HWND h_proxy_button = GetDlgItem(form->GetHwnd(), kIdcProxyOptionsButton);
  ASSERT_NE(h_proxy_button, nullptr)
      << "Proxy Options button should be created.";

  char buffer[256];
  GetWindowText(h_proxy_button, buffer, sizeof(buffer));
  ASSERT_STREQ(buffer, "Proxy options...")
      << "Proxy Options button text should be 'Proxy options...'.";
}

TEST_F(DriverFormTest, TestTestButtonDisabled) {
  HWND h_test_button = GetDlgItem(form->GetHwnd(), kIdcButtonTest);
  ASSERT_NE(h_test_button, nullptr) << "Test button should be created.";

  ASSERT_FALSE(IsWindowEnabled(h_test_button))
      << "Test button should be disabled by default.";
}

TEST_F(DriverFormTest, TestOKButtonDisabled) {
  HWND h_ok_button = GetDlgItem(form->GetHwnd(), kIdcButtonOk);
  ASSERT_NE(h_ok_button, nullptr) << "OK button should be created.";

  ASSERT_FALSE(IsWindowEnabled(h_ok_button))
      << "OK button should be disabled by default.";
}
TEST_F(DriverFormTest, TestAdvanceOptionsButton) {
  HWND h_advance_opt_button = GetDlgItem(form->GetHwnd(), kIdcAdvanceOptBtn);
  ASSERT_NE(h_advance_opt_button, nullptr)
      << "Advance Options button should be created.";

  ASSERT_TRUE(IsWindowVisible(h_advance_opt_button))
      << "Advance Options button should be visible.";
  ASSERT_TRUE(IsWindowEnabled(h_advance_opt_button))
      << "Advance Options button should be enabled.";

  char buffer[256];
  GetWindowText(h_advance_opt_button, buffer, sizeof(buffer));
  ASSERT_STREQ(buffer, "Advanced options...")
      << "Advance Options button text should be 'Advanced options...'.";
}
TEST_F(DriverFormTest, TestLoggingOptionsButton) {
  HWND h_logging_button = GetDlgItem(form->GetHwnd(), kIdcLoggingBtn);
  ASSERT_NE(h_logging_button, nullptr)
      << "Logging Options button should be created.";

  ASSERT_TRUE(IsWindowVisible(h_logging_button))
      << "Logging Options button should be visible.";
  ASSERT_TRUE(IsWindowEnabled(h_logging_button))
      << "Logging Options button should be enabled.";

  char buffer[256];
  GetWindowText(h_logging_button, buffer, sizeof(buffer));
  ASSERT_STREQ(buffer, "Logging options...")
      << "Logging Options button text should be 'Logging options...'.";
}

TEST_F(DriverFormTest, GetComboBoxItemTextReadsFullItem) {
  HWND h_dataset_box = GetDlgItem(form->GetHwnd(), kIdcDatasetBOX);
  ASSERT_NE(h_dataset_box, nullptr);

  SendMessage(h_dataset_box, CB_RESETCONTENT, 0, 0);
  std::string const long_dataset(1024, 'a');
  auto const long_index = static_cast<int>(
      SendMessage(h_dataset_box, CB_ADDSTRING, 0,
                  reinterpret_cast<LPARAM>(long_dataset.c_str())));
  ASSERT_GE(long_index, 0);

  auto const empty_index = static_cast<int>(SendMessage(
      h_dataset_box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("")));
  ASSERT_GE(empty_index, 0);

  auto const read_long = GetComboBoxItemText(h_dataset_box, long_index);
  ASSERT_TRUE(read_long.has_value());
  EXPECT_EQ(*read_long, long_dataset);

  auto const read_empty = GetComboBoxItemText(h_dataset_box, empty_index);
  ASSERT_TRUE(read_empty.has_value());
  EXPECT_EQ(*read_empty, "");

  EXPECT_FALSE(GetComboBoxItemText(h_dataset_box, -1).has_value());
  EXPECT_FALSE(GetComboBoxItemText(h_dataset_box, 99).has_value());
  EXPECT_FALSE(GetComboBoxItemText(nullptr, 0).has_value());
  EXPECT_EQ(GetWindowTextString(nullptr), "");
}

TEST_F(DriverFormTest, SelectionChangeKeepsLongProjectAndDatasetIds) {
  HWND hwnd = form->GetHwnd();
  HWND h_catalog_box = GetDlgItem(hwnd, kIdcCatlogBOX);
  HWND h_dataset_box = GetDlgItem(hwnd, kIdcDatasetBOX);
  ASSERT_NE(h_catalog_box, nullptr);
  ASSERT_NE(h_dataset_box, nullptr);

  std::string const long_project(1024, 'p');
  std::string const long_dataset(1024, 'd');

  SendMessage(h_catalog_box, CB_RESETCONTENT, 0, 0);
  auto const project_index = static_cast<int>(
      SendMessage(h_catalog_box, CB_ADDSTRING, 0,
                  reinterpret_cast<LPARAM>(long_project.c_str())));
  ASSERT_GE(project_index, 0);
  SendMessage(h_catalog_box, CB_SETCURSEL, static_cast<WPARAM>(project_index),
              0);
  SendMessage(hwnd, WM_COMMAND, MAKEWPARAM(kIdcCatlogBOX, CBN_SELCHANGE),
              reinterpret_cast<LPARAM>(h_catalog_box));

  SendMessage(h_dataset_box, CB_RESETCONTENT, 0, 0);
  auto const dataset_index = static_cast<int>(
      SendMessage(h_dataset_box, CB_ADDSTRING, 0,
                  reinterpret_cast<LPARAM>(long_dataset.c_str())));
  ASSERT_GE(dataset_index, 0);
  SendMessage(h_dataset_box, CB_SETCURSEL, static_cast<WPARAM>(dataset_index),
              0);
  SendMessage(hwnd, WM_COMMAND, MAKEWPARAM(kIdcDatasetBOX, CBN_SELCHANGE),
              reinterpret_cast<LPARAM>(h_dataset_box));
  ProcessMessages();

  EXPECT_EQ(GetWindowTextString(h_catalog_box), long_project);
  EXPECT_EQ(GetWindowTextString(h_dataset_box), long_dataset);

  SendMessage(hwnd, WM_COMMAND, MAKEWPARAM(kIdcButtonOk, BN_CLICKED), 0);
  ProcessMessages();

  EXPECT_EQ(form->GetCatalogName(), long_project);
  EXPECT_EQ(form->GetDatasetName(), long_dataset);
}

TEST(DriverFormResetToDefaultsTest, ClearsStaleProxyState) {
  std::string const encrypted_pwd = EncryptPassword("proxy-secret");
  ASSERT_FALSE(encrypted_pwd.empty());
  {
    DriverForm prior_form;
    Section const proxy_attrs = {
        {"ProxyEnable", "1"},
        {"ProxyHost", "proxy.example.com"},
        {"ProxyPort", "8080"},
        {"ProxyUid", "proxy-user"},
        {"ProxyPwd_Enc", encrypted_pwd},
    };
    prior_form.GetProxyOptions()->SetValues(proxy_attrs);
    ASSERT_EQ(prior_form.GetProxyOptions()->GetProxyPass(), "proxy-secret");
  }

  DriverForm fresh_form;
  fresh_form.ResetToDefaults();
  EXPECT_EQ(fresh_form.GetProxyOptions()->GetProxyCheck(), "0");
  EXPECT_TRUE(fresh_form.GetProxyOptions()->GetProxyHost().empty());
  EXPECT_TRUE(fresh_form.GetProxyOptions()->GetProxyPort().empty());
  EXPECT_TRUE(fresh_form.GetProxyOptions()->GetProxyUsername().empty());
  EXPECT_TRUE(fresh_form.GetProxyOptions()->GetProxyPass().empty());
}

}  // namespace google::cloud::odbc_bq_driver_internal
