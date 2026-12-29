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

# Runs a test mode in a clean `bash` child process after sourcing `cache.sh`
# with an isolated HOME directory. Passes env vars via `env` (avoiding
# SC2030/SC2031) and uses a single-quoted heredoc (avoiding SC2016), redirecting
# stdin from /dev/null so `ci/lib/io.sh` TTY detection never emits ANSI codes.
function run_with_cache_lib() {
  local mode="$1"
  shift
  local home_dir
  home_dir="$(mktemp -d "${TMP_DIR}/home.XXXXXX")"
  local -a env_vars=(
    "HOME=${home_dir}"
    "PATH=${PATH}"
    "REPO_ROOT=${REPO_ROOT}"
  )
  while [[ $# -gt 0 ]]; do
    env_vars+=("$1")
    shift
  done
  env -i "${env_vars[@]}" bash -s "${mode}" <<'EOF'
set -euo pipefail
mode="$1"
cd "${REPO_ROOT}"
source ci/lib/init.sh
source module ci/cloudbuild/builds/lib/cache.sh </dev/null
case "${mode}" in
  configure)
    cache::configure "ubuntu-22.04" "asan" >/dev/null
    printf "%s\n%s\n%s\n" \
      "${BAZEL_REMOTE_CACHE}" \
      "${SCCACHE_GCS_KEY_PREFIX}" \
      "${VCPKG_BINARY_SOURCES}"
    ;;
  release)
    cache::configure "ubuntu-20.04-release" "bq-driver-release" >/dev/null
    printf "%s|%s|%s\n" \
      "${BAZEL_REMOTE_CACHE:-}" \
      "${VCPKG_BINARY_SOURCES:-}" \
      "${SCCACHE_GCS_KEY_PREFIX:-}"
    ;;
  missing_build)
    cache::configure "ubuntu-22.04" "" >/dev/null
    printf "%s|%s\n" "${BAZEL_REMOTE_CACHE:-}" "${VCPKG_DOWNLOADS:-}"
    ;;
  overrides)
    mkdir -p "${HOME}/.cache/vcpkg/downloads/tools/fake"
    cache::configure "" "asan" >/dev/null
    tools_exists="no"
    [[ -d "${VCPKG_DOWNLOADS}/tools" ]] && tools_exists="yes"
    printf "%s|%s|%s|%s|%s\n" \
      "${BAZEL_REMOTE_CACHE}" \
      "${VCPKG_BINARY_SOURCES}" \
      "${SCCACHE_GCS_KEY_PREFIX}" \
      "${SCCACHE_GCS_KEY_PATH}" \
      "${tools_exists}"
    ;;
  *)
    echo "Unknown test mode: ${mode}" >&2
    exit 1
    ;;
esac
EOF
}

function run_configure_case() {
  local expected_scope="$1"
  shift
  local actual
  actual="$(run_with_cache_lib "configure" "CACHE_BUCKET=test-bucket" "$@")"
  local id="${expected_scope}-ubuntu-22.04-asan"
  local bazel_actual sccache_actual vcpkg_actual
  {
    IFS= read -r bazel_actual
    IFS= read -r sccache_actual
    IFS= read -r vcpkg_actual
  } <<<"${actual}"
  assert_eq "BAZEL_REMOTE_CACHE (${expected_scope})" \
    "https://storage.googleapis.com/test-bucket/bazel-cache/${id}" \
    "${bazel_actual}"
  assert_eq "SCCACHE_GCS_KEY_PREFIX (${expected_scope})" \
    "sccache/${id}" \
    "${sccache_actual}"
  assert_eq "VCPKG_BINARY_SOURCES (${expected_scope})" \
    "clear;x-gcs,gs://test-bucket/vcpkg-cache/main-ubuntu-22.04-asan,read;x-gcs,gs://test-bucket/vcpkg-cache/${id},readwrite" \
    "${vcpkg_actual}"
}

# 1. cache::configure precedence and sanitization
run_configure_case "main" "TRIGGER_TYPE=ci" "TRIGGER_SOURCE=main" "BRANCH_NAME=main"
run_configure_case "pr-1768" "TRIGGER_TYPE=pr" "PR_NUMBER=1768" "TRIGGER_SOURCE=1768" "BRANCH_NAME=main"
run_configure_case "pr-unknown" "TRIGGER_TYPE=pr" "TRIGGER_SOURCE=main" "BRANCH_NAME=main"
run_configure_case "manual-user-google.com" "TRIGGER_TYPE=manual" "TRIGGER_SOURCE=manual-user@google.com" "BRANCH_NAME=main"
run_configure_case "feat-a-b-id" "BRANCH_NAME=feat/a..b;\$(id)"
run_configure_case "unknown" "BRANCH_NAME=///..."
run_configure_case "main"

# 2. Uncached release build (CACHE_BUCKET unset) leaves remote cache vars unset
release_actual="$(run_with_cache_lib "release")"
assert_eq "release remote cache vars unset" "||" "${release_actual}"

# 2b. Missing distro/build_name skips remote cache vars, while DISTRO fallback and
# caller overrides/SA key propagation/tools cleanup still work.
missing_build_actual="$(run_with_cache_lib "missing_build" "CACHE_BUCKET=test-bucket")"
assert_eq "missing build_name skips remote cache" "|" "${missing_build_actual%%/*}"

override_actual="$(run_with_cache_lib "overrides" \
  "CACHE_BUCKET=test-bucket" \
  "DISTRO=ubuntu-22.04" \
  "BAZEL_REMOTE_CACHE=https://custom.example/cache" \
  "VCPKG_BINARY_SOURCES=custom-vcpkg" \
  "SCCACHE_GCS_KEY_PREFIX=custom-sccache" \
  "GCLOUD_SERVICE_ACCOUNT_KEY_FILE=/tmp/sa.json")"
assert_eq "preserved overrides, SA key, and tools cleanup" \
  "https://custom.example/cache|custom-vcpkg|custom-sccache|/tmp/sa.json|no" \
  "${override_actual}"

# 3. ci/cloudbuild/cache.sh PR guard and archive round-trip (using a local GCS stub)
STUB_BIN="${TMP_DIR}/bin"
GCLOUD_LOG="${TMP_DIR}/gcloud.log"
MOCK_GCS="${TMP_DIR}/gcs"
WORK_DIR="${TMP_DIR}/work"
mkdir -p "${STUB_BIN}" "${MOCK_GCS}" "${WORK_DIR}/.cache/vcpkg"
cat >"${STUB_BIN}/gcloud" <<'EOF'
#!/bin/bash
set -euo pipefail
printf '%s\n' "$*" >>"${GCLOUD_LOG}"
if [[ "${1:-} ${2:-} ${3:-}" == "storage objects list" ]]; then
  url="${!#}"
  rel="${url#gs://}"
  [[ -f "${MOCK_GCS}/${rel}" ]]
  exit 0
fi
if [[ "${1:-} ${2:-}" == "storage cp" ]]; then
  src="$3"
  dst="$4"
  if [[ "${src}" == "-" && "${dst}" == gs://* ]]; then
    out="${MOCK_GCS}/${dst#gs://}"
    mkdir -p "$(dirname "${out}")"
    cat >"${out}"
    exit 0
  elif [[ "${src}" == gs://* && "${dst}" == "-" ]]; then
    cat "${MOCK_GCS}/${src#gs://}"
    exit 0
  fi
fi
exit 1
EOF
chmod +x "${STUB_BIN}/gcloud"

function run_cache_cli() {
  local workdir="$1"
  shift
  local -a env_vars=(
    "PATH=${STUB_BIN}:${PATH}"
    "GCLOUD_LOG=${GCLOUD_LOG}"
    "MOCK_GCS=${MOCK_GCS}"
  )
  while [[ $# -gt 0 && "$1" != "--" ]]; do
    env_vars+=("$1")
    shift
  done
  shift # consume '--'
  : >"${GCLOUD_LOG}"
  env -C "${workdir}" "${env_vars[@]}" "${REPO_ROOT}/ci/cloudbuild/cache.sh" "$@" >/dev/null
}

# 3a. Empty PR_NUMBER alone (non-main key) refuses save
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=pr" "PR_NUMBER=" -- \
  save --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="1768/1768-ubuntu-22.04-asan/h" --path=".cache/vcpkg"
assert_eq "pr empty PR_NUMBER save skips gcloud" "" "$(cat "${GCLOUD_LOG}")"

# 3b. PR_NUMBER set with main/, exact main, /main/, and .. traversal refuses save
for bad_key in "main/main-ubuntu-22.04-asan/h" "main" "/main/foo" "1768/../main/h"; do
  run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=pr" "PR_NUMBER=1768" -- \
    save --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
    --key="${bad_key}" --path=".cache/vcpkg"
  assert_eq "pr save blocks '${bad_key}'" "" "$(cat "${GCLOUD_LOG}")"
done

# 3c. PR_NUMBER alone (even if TRIGGER_TYPE is not pr) triggers PR guard
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=ci" "PR_NUMBER=1768" -- \
  save --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="main/main-ubuntu-22.04-asan/h" --path=".cache/vcpkg"
assert_eq "PR_NUMBER alone blocks main save" "" "$(cat "${GCLOUD_LOG}")"

# 3d. Empty PR_NUMBER on restore skips primary non-main key and queries fallback only
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=pr" "PR_NUMBER=" -- \
  restore --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="1768/1768-ubuntu-22.04-asan/h" \
  --fallback_key="main/main-ubuntu-22.04-asan/h"
assert_eq "pr empty PR_NUMBER restore queries fallback exact cmd" \
  "storage objects list --stat --fetch-encrypted-object-hashes gs://test-bucket/build-cache/cpp-bigquery-odbc/main/main-ubuntu-22.04-asan/h.tar.gz" \
  "$(cat "${GCLOUD_LOG}")"

# 3e. PR_NUMBER set with main primary key skips primary and queries fallback only
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=pr" "PR_NUMBER=1768" -- \
  restore --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="main/main-ubuntu-22.04-asan/h" \
  --fallback_key="main/main-ubuntu-22.04-asan/h"
assert_eq "pr main key restore queries fallback exact cmd" \
  "storage objects list --stat --fetch-encrypted-object-hashes gs://test-bucket/build-cache/cpp-bigquery-odbc/main/main-ubuntu-22.04-asan/h.tar.gz" \
  "$(cat "${GCLOUD_LOG}")"

# 3f. Empty PR_NUMBER on restore without fallback makes zero gcloud calls
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=pr" "PR_NUMBER=" -- \
  restore --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="1768/1768-ubuntu-22.04-asan/h"
assert_eq "pr empty PR_NUMBER restore without fallback skips gcloud" "" "$(cat "${GCLOUD_LOG}")"

# 3g. save with only nonexistent paths exits 0 without calling gcloud
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=ci" "PR_NUMBER=" -- \
  save --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="main/main-ubuntu-22.04-asan/h" --path=".cache/does-not-exist"
assert_eq "save missing paths skips gcloud" "" "$(cat "${GCLOUD_LOG}")"

# 3h. End-to-end save -> primary restore hit (does not query fallback) & fallback hit
printf 'ci-main-data\n' >"${WORK_DIR}/.cache/vcpkg/sentinel.txt"
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=ci" "PR_NUMBER=" -- \
  save --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="main/main-ubuntu-22.04-asan/h" --path=".cache/vcpkg"
assert_eq "CI build save writes main key" \
  "storage cp - gs://test-bucket/build-cache/cpp-bigquery-odbc/main/main-ubuntu-22.04-asan/h.tar.gz" \
  "$(cat "${GCLOUD_LOG}")"

printf 'pr-data\n' >"${WORK_DIR}/.cache/vcpkg/sentinel.txt"
run_cache_cli "${WORK_DIR}" "TRIGGER_TYPE=pr" "PR_NUMBER=1768" -- \
  save --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="1768/1768-ubuntu-22.04-asan/h" --path=".cache/vcpkg"
assert_eq "normal PR save writes PR key" \
  "storage cp - gs://test-bucket/build-cache/cpp-bigquery-odbc/1768/1768-ubuntu-22.04-asan/h.tar.gz" \
  "$(cat "${GCLOUD_LOG}")"

RESTORE_PRIMARY="${TMP_DIR}/restore-primary"
mkdir -p "${RESTORE_PRIMARY}"
run_cache_cli "${RESTORE_PRIMARY}" "TRIGGER_TYPE=pr" "PR_NUMBER=1768" -- \
  restore --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="1768/1768-ubuntu-22.04-asan/h" \
  --fallback_key="main/main-ubuntu-22.04-asan/h"
assert_eq "primary restore extracts PR archive" "pr-data" \
  "$(cat "${RESTORE_PRIMARY}/.cache/vcpkg/sentinel.txt")"
assert_eq "primary restore hit skips fallback" "2" "$(wc -l <"${GCLOUD_LOG}" | tr -d ' ')"

RESTORE_FALLBACK="${TMP_DIR}/restore-fallback"
mkdir -p "${RESTORE_FALLBACK}"
run_cache_cli "${RESTORE_FALLBACK}" "TRIGGER_TYPE=pr" "PR_NUMBER=9999" -- \
  restore --bucket_url="gs://test-bucket/build-cache/cpp-bigquery-odbc" \
  --key="9999/9999-ubuntu-22.04-asan/h" \
  --fallback_key="main/main-ubuntu-22.04-asan/h"
assert_eq "fallback restore extracts main archive" "ci-main-data" \
  "$(cat "${RESTORE_FALLBACK}/.cache/vcpkg/sentinel.txt")"

echo "PASS: all cache isolation tests passed"
