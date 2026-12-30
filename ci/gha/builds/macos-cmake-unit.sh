#!/usr/bin/env bash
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

set -euo pipefail

: "${VCPKG_ROOT:?Set VCPKG_ROOT to the vcpkg checkout}"
: "${ODBC_INCLUDE_PATH:?Set ODBC_INCLUDE_PATH to the iODBC include directory}"

source "$(dirname "$0")/../../lib/init.sh"
source module ci/gha/builds/lib/macos.sh
source module ci/gha/builds/lib/cmake.sh

unit_build=cmake-out-unit
export CPP_BIGQUERY_ODBC_DRIVER_TEST_DATA_PATH="${PROJECT_ROOT}/google/cloud/odbc/bq_driver/internal/test_data/"

mapfile -t args < <(cmake::common_args "$unit_build")
mapfile -t vcpkg_args < <(cmake::vcpkg_args)
args+=(
  -DODBC_EXAMPLES=OFF
  -DODBC_UNIT_TESTING=ON
  -DODBC_INTEGRATION_TESTING=OFF
  -DCLIENT_LIBRARY_INTEGRATION_TESTING=OFF
  -DBQ_DRIVER_INTEGRATION_TESTS=OFF
  -DCMAKE_CXX_FLAGS="-I${ODBC_INCLUDE_PATH}"
  -DCMAKE_CXX_STANDARD=17
)

io::log_h1 "Starting macOS Unit Test Build"
io::run cmake "${args[@]}" "${vcpkg_args[@]}"
io::run cmake --build "$unit_build" --parallel --target \
  google_cloud_odbc_bq_driver_unit_tests \
  odbc_bq_client_interface_unit_tests \
  odbc_internal_unit_tests

io::log_h1 "Running macOS unit tests"
io::run ctest --test-dir "$unit_build" \
  -LE integration-test \
  --no-tests=error \
  --output-on-failure \
  --parallel 2 \
  --timeout 300 \
  --schedule-random
