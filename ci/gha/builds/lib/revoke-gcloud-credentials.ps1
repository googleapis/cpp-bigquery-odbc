# Copyright 2026 Google LLC
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     https://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# Clear CLOUDSDK_AUTH_CREDENTIAL_FILE_OVERRIDE, revoke stored gcloud accounts
# individually (so any GCE-provided metadata account does not abort revocation),
# and delete the credentials file referenced by GOOGLE_GHA_CREDS_PATH.
if (Get-Command gcloud -ErrorAction SilentlyContinue) {
  Remove-Item Env:CLOUDSDK_AUTH_CREDENTIAL_FILE_OVERRIDE -ErrorAction SilentlyContinue
  $accounts = @(gcloud auth list --format='value(account)' 2>$null)
  foreach ($acct in $accounts) {
    if ($acct) {
      gcloud auth revoke $acct --quiet 2>$null
    }
  }
  $global:LASTEXITCODE = 0
}
if ($env:GOOGLE_GHA_CREDS_PATH -and (Test-Path -LiteralPath $env:GOOGLE_GHA_CREDS_PATH -PathType Leaf)) {
  Remove-Item -LiteralPath $env:GOOGLE_GHA_CREDS_PATH -Force
}
