#!/bin/bash
#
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

# Hermetic unit tests for PR cache isolation in `ci/cloudbuild/builds/lib/cache.sh`
# and `ci/cloudbuild/cache.sh`.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT

function assert_eq() {
  local label="$1"
  local expected="$2"
  local actual="$3"
  if [[ "${expected}" != "${actual}" ]]; then
    echo "FAIL [${label}]: expected '${expected}', got '${actual}'" >&2
    exit 1
  fi
}

function run_configure_case() {
  local expected_scope="$1"
  shift
  (
    cd "${REPO_ROOT}"
    unset VCPKG_BINARY_SOURCES VCPKG_DOWNLOADS BAZEL_REMOTE_CACHE
    unset SCCACHE_GCS_BUCKET SCCACHE_GCS_KEY_PREFIX SCCACHE_GCS_RW_MODE SCCACHE_GCS_KEY_PATH
    unset PR_NUMBER TRIGGER_TYPE TRIGGER_SOURCE BRANCH_NAME CACHE_BUCKET
    export HOME="${TMP_DIR}/home"
    export CACHE_BUCKET="test-bucket"
    # Apply per-case environment assignments (KEY=VALUE).
    local kv
    for kv in "$@"; do
      export "${kv?}"
    done
    source ci/lib/init.sh
    source module ci/cloudbuild/builds/lib/cache.sh </dev/null
    cache::configure "ubuntu-22.04" "asan" >/dev/null
    local id="${expected_scope}-ubuntu-22.04-asan"
    assert_eq "BAZEL_REMOTE_CACHE (${expected_scope})" \
      "https://storage.googleapis.com/test-bucket/bazel-cache/${id}" \
      "${BAZEL_REMOTE_CACHE}"
    assert_eq "SCCACHE_GCS_KEY_PREFIX (${expected_scope})" \
      "sccache/${id}" \
      "${SCCACHE_GCS_KEY_PREFIX}"
    assert_eq "VCPKG_BINARY_SOURCES (${expected_scope})" \
      "clear;x-gcs,gs://test-bucket/vcpkg-cache/main-ubuntu-22.04-asan,read;x-gcs,gs://test-bucket/vcpkg-cache/${id},readwrite" \
      "${VCPKG_BINARY_SOURCES}"
  )
}

# 1. cache::configure precedence and sanitization
run_configure_case "main" "TRIGGER_TYPE=ci" "TRIGGER_SOURCE=main" "BRANCH_NAME=main"
run_configure_case "pr-1768" "TRIGGER_TYPE=pr" "PR_NUMBER=1768" "TRIGGER_SOURCE=1768" "BRANCH_NAME=main"
run_configure_case "pr-unknown" "TRIGGER_TYPE=pr" "TRIGGER_SOURCE=main" "BRANCH_NAME=main"
run_configure_case "manual-user-google.com" "TRIGGER_TYPE=manual" "TRIGGER_SOURCE=manual-user@google.com" "BRANCH_NAME=main"
run_configure_case "feat-a-b-id" "BRANCH_NAME=feat/a..b;\$(id)"
run_configure_case "unknown" "BRANCH_NAME=///..."

# 2. Uncached release build (CACHE_BUCKET unset) leaves remote cache vars unset
(
  cd "${REPO_ROOT}"
  unset VCPKG_BINARY_SOURCES VCPKG_DOWNLOADS BAZEL_REMOTE_CACHE
  unset SCCACHE_GCS_BUCKET SCCACHE_GCS_KEY_PREFIX SCCACHE_GCS_RW_MODE
  unset PR_NUMBER TRIGGER_TYPE TRIGGER_SOURCE BRANCH_NAME CACHE_BUCKET
  export HOME="${TMP_DIR}/home-release"
  source ci/lib/init.sh
  source module ci/cloudbuild/builds/lib/cache.sh </dev/null
  cache::configure "ubuntu-20.04-release" "bq-driver-release" >/dev/null
  assert_eq "release BAZEL_REMOTE_CACHE" "" "${BAZEL_REMOTE_CACHE:-}"
  assert_eq "release VCPKG_BINARY_SOURCES" "" "${VCPKG_BINARY_SOURCES:-}"
  assert_eq "release SCCACHE_GCS_KEY_PREFIX" "" "${SCCACHE_GCS_KEY_PREFIX:-}"
)

# 2b. Caller-supplied cache overrides are preserved
(
  cd "${REPO_ROOT}"
  unset VCPKG_BINARY_SOURCES VCPKG_DOWNLOADS SCCACHE_GCS_BUCKET SCCACHE_GCS_KEY_PREFIX SCCACHE_GCS_RW_MODE
  unset PR_NUMBER TRIGGER_TYPE TRIGGER_SOURCE BRANCH_NAME
  export HOME="${TMP_DIR}/home-override"
  export CACHE_BUCKET="test-bucket"
  export BAZEL_REMOTE_CACHE="https://custom.example/cache"
  source ci/lib/init.sh
  source module ci/cloudbuild/builds/lib/cache.sh </dev/null
  cache::configure "ubuntu-22.04" "asan" >/dev/null
  assert_eq "preserved BAZEL_REMOTE_CACHE" "https://custom.example/cache" "${BAZEL_REMOTE_CACHE}"
)

# 3. ci/cloudbuild/cache.sh PR guard (using a stub gcloud binary)
STUB_BIN="${TMP_DIR}/bin"
GCLOUD_LOG="${TMP_DIR}/gcloud.log"
mkdir -p "${STUB_BIN}" "${TMP_DIR}/work/.cache/vcpkg"
cat >"${STUB_BIN}/gcloud" <<'EOF'
#!/bin/bash
printf '%s\n' "$*" >>"${GCLOUD_LOG}"
if [[ "$1 $2 $3" == "storage objects list" ]]; then
  exit 1
fi
exit 0
EOF
chmod +x "${STUB_BIN}/gcloud"

# 3a. TRIGGER_TYPE=pr with empty PR_NUMBER must refuse save to main
: >"${GCLOUD_LOG}"
(
  cd "${TMP_DIR}/work"
  PATH="${STUB_BIN}:${PATH}" GCLOUD_LOG="${GCLOUD_LOG}" \
    TRIGGER_TYPE="pr" PR_NUMBER="" \
    "${REPO_ROOT}/ci/cloudbuild/cache.sh" save \
    --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
    --key="main/main-ubuntu-22.04-asan/h" \
    --path=".cache/vcpkg" >/dev/null
)
assert_eq "pr empty PR_NUMBER save skips gcloud" "" "$(cat "${GCLOUD_LOG}")"

# 3b. PR_NUMBER set with main key must refuse save
: >"${GCLOUD_LOG}"
(
  cd "${TMP_DIR}/work"
  PATH="${STUB_BIN}:${PATH}" GCLOUD_LOG="${GCLOUD_LOG}" \
    TRIGGER_TYPE="pr" PR_NUMBER="1768" \
    "${REPO_ROOT}/ci/cloudbuild/cache.sh" save \
    --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
    --key="main/main-ubuntu-22.04-asan/h" \
    --path=".cache/vcpkg" >/dev/null
)
assert_eq "pr targeting main save skips gcloud" "" "$(cat "${GCLOUD_LOG}")"

# 3c. TRIGGER_TYPE=pr with empty PR_NUMBER restore skips primary key and tries fallback only
: >"${GCLOUD_LOG}"
(
  cd "${TMP_DIR}/work"
  PATH="${STUB_BIN}:${PATH}" GCLOUD_LOG="${GCLOUD_LOG}" \
    TRIGGER_TYPE="pr" PR_NUMBER="" \
    "${REPO_ROOT}/ci/cloudbuild/cache.sh" restore \
    --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
    --key="main/main-ubuntu-22.04-asan/h" \
    --fallback_key="main/main-ubuntu-22.04-asan/h" >/dev/null
)
assert_eq "pr empty PR_NUMBER restore queries fallback once" "1" "$(wc -l <"${GCLOUD_LOG}" | tr -d ' ')"

# 3d. Normal PR save writes to PR key
: >"${GCLOUD_LOG}"
(
  cd "${TMP_DIR}/work"
  PATH="${STUB_BIN}:${PATH}" GCLOUD_LOG="${GCLOUD_LOG}" \
    TRIGGER_TYPE="pr" PR_NUMBER="1768" \
    "${REPO_ROOT}/ci/cloudbuild/cache.sh" save \
    --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
    --key="1768/1768-ubuntu-22.04-asan/h" \
    --path=".cache/vcpkg" >/dev/null
)
assert_eq "normal PR save writes PR key" \
  "storage cp - gs://test-bucket/build-cache/cpp-bigquery-odbc/1768/1768-ubuntu-22.04-asan/h.tar.gz" \
  "$(cat "${GCLOUD_LOG}")"

# 3e. CI build (non-PR) still saves to main key
: >"${GCLOUD_LOG}"
(
  cd "${TMP_DIR}/work"
  PATH="${STUB_BIN}:${PATH}" GCLOUD_LOG="${GCLOUD_LOG}" \
    TRIGGER_TYPE="ci" PR_NUMBER="" \
    "${REPO_ROOT}/ci/cloudbuild/cache.sh" save \
    --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
    --key="main/main-ubuntu-22.04-asan/h" \
    --path=".cache/vcpkg" >/dev/null
)
assert_eq "CI build save writes main key" \
  "storage cp - gs://test-bucket/build-cache/cpp-bigquery-odbc/main/main-ubuntu-22.04-asan/h.tar.gz" \
  "$(cat "${GCLOUD_LOG}")"

echo "PASS: all cache isolation tests passed"
