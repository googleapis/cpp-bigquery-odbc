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

# This bash library configures GCS-backed build caches (vcpkg, Bazel, sccache)
# so that Cloud Build, Kokoro, and local Docker builds share the same cache
# layout and environment setup.

# Make our include guard clean against set -o nounset.
test -n "${CI_CLOUDBUILD_BUILDS_LIB_CACHE_SH__:-}" || declare -i CI_CLOUDBUILD_BUILDS_LIB_CACHE_SH__=0
if ((CI_CLOUDBUILD_BUILDS_LIB_CACHE_SH__++ != 0)); then
  return 0
fi # include guard

source module ci/lib/io.sh

# Configures GCS build caches (vcpkg, Bazel, sccache) for the given distro and
# build name when CACHE_BUCKET is set, and prepares VCPKG_DOWNLOADS. Existing
# cache environment variables are preserved so callers can override individual
# caches.
#
# Cache scope precedence: PR_NUMBER -> TRIGGER_TYPE=pr -> TRIGGER_SOURCE ->
# BRANCH_NAME -> main. PR builds intentionally ignore BRANCH_NAME (and fall
# back to pr-unknown if PR_NUMBER is unset) so PRs can never write to main
# caches.
function cache::configure() {
  local distro="${1:-${DISTRO:-}}"
  local build_name="${2:-}"
  local bucket="${CACHE_BUCKET:-}"

  if [[ -n "${bucket}" && -n "${distro}" && -n "${build_name}" ]]; then
    local cache_scope=""
    if [[ -n "${PR_NUMBER:-}" ]]; then
      cache_scope="pr-${PR_NUMBER}"
    elif [[ "${TRIGGER_TYPE:-}" == "pr" ]]; then
      cache_scope="pr-unknown"
    elif [[ -n "${TRIGGER_SOURCE:-}" ]]; then
      cache_scope="${TRIGGER_SOURCE}"
    else
      cache_scope="${BRANCH_NAME:-main}"
    fi
    local sanitized_scope
    sanitized_scope="$(printf '%s' "${cache_scope}" | sed -E 's/[^a-zA-Z0-9._-]+/-/g; s/\.\.+/-/g; s/^-+//; s/-+$//')"
    if [[ -z "${sanitized_scope}" ]]; then
      sanitized_scope="unknown"
    fi

    local main_cache_id="main-${distro}-${build_name}"
    local scoped_cache_id="${sanitized_scope}-${distro}-${build_name}"
    io::log "Configuring GCS build caches in gs://${bucket} (${scoped_cache_id})"

    export VCPKG_BINARY_SOURCES="${VCPKG_BINARY_SOURCES:-clear;x-gcs,gs://${bucket}/vcpkg-cache/${main_cache_id},read;x-gcs,gs://${bucket}/vcpkg-cache/${scoped_cache_id},readwrite}"
    export VCPKG_DOWNLOADS="${VCPKG_DOWNLOADS:-${HOME:-/root}/.cache/vcpkg/downloads}"
    export BAZEL_REMOTE_CACHE="${BAZEL_REMOTE_CACHE:-https://storage.googleapis.com/${bucket}/bazel-cache/${scoped_cache_id}}"
    export SCCACHE_GCS_BUCKET="${SCCACHE_GCS_BUCKET:-${bucket}}"
    export SCCACHE_GCS_KEY_PREFIX="${SCCACHE_GCS_KEY_PREFIX:-sccache/${scoped_cache_id}}"
    export SCCACHE_GCS_RW_MODE="${SCCACHE_GCS_RW_MODE:-READ_WRITE}"
    if [[ -z "${SCCACHE_GCS_KEY_PATH:-}" && -n "${GCLOUD_SERVICE_ACCOUNT_KEY_FILE:-}" ]]; then
      export SCCACHE_GCS_KEY_PATH="${GCLOUD_SERVICE_ACCOUNT_KEY_FILE}"
    fi
  fi

  if [[ -n "${VCPKG_DOWNLOADS:-}" ]]; then
    io::log "Creating vcpkg downloads directory: ${VCPKG_DOWNLOADS}"
    mkdir -p "${VCPKG_DOWNLOADS}"
    # Force vcpkg to use the system gcloud storage (and other system tools) by removing
    # any previously cached standalone tools downloaded by vcpkg.
    if [[ -d "${VCPKG_DOWNLOADS}/tools" ]]; then
      io::log "Removing cached vcpkg tools to force system tool usage..."
      rm -rf "${VCPKG_DOWNLOADS}/tools"
    fi
  fi
}
