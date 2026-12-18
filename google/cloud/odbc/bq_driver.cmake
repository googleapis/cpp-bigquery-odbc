# ~~~
# Copyright 2023 Google LLC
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
# ~~~

# To avoid maintaining the list of files for the library, export them to a .bzl
# file.
if (NOT COMMAND create_bazel_config)
    include(CreateOdbcBazelConfig)
endif ()

set(COMMON_SOURCES
    bq_driver/internal/data_translation.cc
    bq_driver/internal/data_translation.h
    bq_driver/internal/data_translation_inv.cc
    bq_driver/internal/data_translation_inv.h
    bq_driver/internal/diagnostics.cc
    bq_driver/internal/diagnostics.h
    bq_driver/internal/odbc_conn_attr.cc
    bq_driver/internal/odbc_conn_attr.h
    bq_driver/internal/odbc_conn_handle.cc
    bq_driver/internal/odbc_conn_handle.h
    bq_driver/internal/odbc_desc_attr.cc
    bq_driver/internal/odbc_desc_attr.h
    bq_driver/internal/odbc_desc_handle.cc
    bq_driver/internal/odbc_desc_handle.h
    bq_driver/internal/odbc_env_handle.cc
    bq_driver/internal/odbc_env_handle.h
    bq_driver/internal/odbc_handle.cc
    bq_driver/internal/odbc_handle.h
    bq_driver/internal/odbc_internal_commons.cc
    bq_driver/internal/odbc_internal_commons.h
    bq_driver/internal/odbc_procedure_utils.cc
    bq_driver/internal/odbc_procedure_utils.h
    bq_driver/internal/odbc_query.cc
    bq_driver/internal/odbc_query.h
    bq_driver/internal/odbc_sql_columns.cc
    bq_driver/internal/odbc_sql_columns.h
    bq_driver/internal/odbc_sql_columns_utils.cc
    bq_driver/internal/odbc_sql_columns_utils.h
    bq_driver/internal/odbc_sql_execute_utils.cc
    bq_driver/internal/odbc_sql_execute_utils.h
    bq_driver/internal/odbc_sql_fetch.cc
    bq_driver/internal/odbc_sql_fetch.h
    bq_driver/internal/odbc_sql_fns.cc
    bq_driver/internal/odbc_sql_fns.h
    bq_driver/internal/odbc_sql_foreign_keys.cc
    bq_driver/internal/odbc_sql_foreign_keys.h
    bq_driver/internal/odbc_sql_info.cc
    bq_driver/internal/odbc_sql_info.h
    bq_driver/internal/odbc_sql_primary_keys.cc
    bq_driver/internal/odbc_sql_primary_keys.h
    bq_driver/internal/odbc_sql_special_columns.cc
    bq_driver/internal/odbc_sql_special_columns.h
    bq_driver/internal/odbc_sql_statistics.cc
    bq_driver/internal/odbc_sql_statistics.h
    bq_driver/internal/odbc_sql_tables.cc
    bq_driver/internal/odbc_sql_tables.h
    bq_driver/internal/odbc_sql_type_info.cc
    bq_driver/internal/odbc_sql_type_info.h
    bq_driver/internal/odbc_stmt_attr.cc
    bq_driver/internal/odbc_stmt_attr.h
    bq_driver/internal/odbc_stmt_handle.cc
    bq_driver/internal/odbc_stmt_handle.h
    bq_driver/internal/odbc_transactions.cc
    bq_driver/internal/odbc_transactions.h
    bq_driver/internal/odbc_type_utils.cc
    bq_driver/internal/odbc_type_utils.h
    bq_driver/internal/trace_utils.cc
    bq_driver/internal/trace_utils.h
    bq_driver/internal/utils.cc
    bq_driver/internal/utils.h)

# Add Windows-specific source files if compiling on Windows
if (WIN32)
    list(
        APPEND
        COMMON_SOURCES
        bq_driver/internal/driver_form.cc
        bq_driver/internal/driver_form.h
        bq_driver/internal/driver_log_form.cc
        bq_driver/internal/driver_log_form.h
        bq_driver/internal/driver_form_proxy.cc
        bq_driver/internal/driver_form_proxy.h
        bq_driver/internal/driver_adv_opt_form.h
        bq_driver/internal/driver_adv_opt_form.cc)
endif ()

# Create the library target
add_library(google_cloud_odbc_bq_driver_internal STATIC ${COMMON_SOURCES})

# Ensure C++17 for this library
target_compile_features(google_cloud_odbc_bq_driver_internal PUBLIC cxx_std_17)

set(COMMON_LIBS
    google-cloud-cpp::experimental-bigquery_rest # We need this dependency to
                                                 # use 'options' from client
                                                 # libraries
    re2::re2
    odbc_bq_client_interface
    odbc_internal)

# Add Arrow::arrow_static conditionally for 64-bit build
if (CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT NO_ARROW)
    list(APPEND COMMON_LIBS Arrow::arrow_static)
    message(STATUS "Arrow::arrow_static added for 64-bit build.")
endif ()

# Add Windows-specific libraries only if compiling on Windows
if (WIN32)
    list(
        APPEND
        COMMON_LIBS
        user32
        gdi32
        odbccp32
        legacy_stdio_definitions
        legacy_stdio_wide_specifiers)
endif ()

# Link the collected libraries to the target
target_link_libraries(google_cloud_odbc_bq_driver_internal ${COMMON_LIBS})

target_include_directories(
    google_cloud_odbc_bq_driver_internal PUBLIC ${CMAKE_SOURCE_DIR}
                                                ${fuzztest_SOURCE_DIR}/include)
target_include_directories(google_cloud_odbc_bq_driver_internal
                           PRIVATE $ENV{ODBC_INCLUDE_PATH})

create_bazel_config(google_cloud_odbc_bq_driver_internal YEAR 2023)

# BQ Driver Library
set(COMMON_SOURCES_BQ
    bq_driver/odbc_api.cc
    bq_driver/odbc_commons.cc
    bq_driver/odbc_commons.h
    bq_driver/odbc_connection.cc
    bq_driver/odbc_connection.h
    bq_driver/odbc_descriptor.cc
    bq_driver/odbc_descriptor.h
    bq_driver/odbc_diagnostics.cc
    bq_driver/odbc_diagnostics.h
    bq_driver/odbc_driver_metadata.cc
    bq_driver/odbc_driver_metadata.h
    bq_driver/odbc_environment.cc
    bq_driver/odbc_environment.h
    bq_driver/odbc_lock.cc
    bq_driver/odbc_lock.h
    bq_driver/odbc_sql_requests.cc
    bq_driver/odbc_sql_requests.h
    bq_driver/odbc_sql_results.cc
    bq_driver/odbc_sql_results.h
    bq_driver/odbc_statement.cc
    bq_driver/odbc_statement.h
    bq_driver/odbc_utils.cc
    bq_driver/odbc_utils.h)

# Add Windows-specific source files if compiling on Windows
if (WIN32)
    list(APPEND COMMON_SOURCES_BQ bq_driver/odbc_windows.cc
         bq_driver/odbc_windows.h)
endif ()

# BQ Driver Library
add_library(google_cloud_odbc_bq_driver ${COMMON_SOURCES_BQ})

target_include_directories(google_cloud_odbc_bq_driver PUBLIC ./)
target_include_directories(google_cloud_odbc_bq_driver
                           PRIVATE $ENV{ODBC_INCLUDE_PATH})

add_subdirectory(bq_client_interface)
add_subdirectory(internal)

if (BUILD_SHARED_LIBS)
    if (WIN32)
        set_target_properties(
            google_cloud_odbc_bq_driver
            PROPERTIES LINK_FLAGS
                       "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/exports.def")
    endif ()
    # Combine all OBJ dependencies and add it to the Shared Object.
    if (NOT TARGET google_cloud_cpp_bigquery_rest)
        add_library(google_cloud_cpp_bigquery_rest OBJECT IMPORTED)
    endif ()
    if (NOT TARGET google_cloud_cpp_bigquery)
        add_library(google_cloud_cpp_bigquery OBJECT IMPORTED)
    endif ()
    if (NOT TARGET google_cloud_cpp_oauth2)
        add_library(google_cloud_cpp_oauth2 OBJECT IMPORTED)
    endif ()
    target_link_libraries(
        google_cloud_odbc_bq_driver
        PUBLIC google_cloud_odbc_bq_driver_internal
               google_cloud_cpp_bigquery_rest
               google_cloud_cpp_bigquery
               google_cloud_cpp_oauth2
               $<TARGET_OBJECTS:google_cloud_odbc_bq_driver_internal>
               $<TARGET_OBJECTS:google_cloud_cpp_bigquery_rest>
               $<TARGET_OBJECTS:google_cloud_cpp_bigquery>
               $<TARGET_OBJECTS:google_cloud_cpp_oauth2>
               $<TARGET_OBJECTS:odbc_bq_client_interface>
               $<TARGET_OBJECTS:odbc_internal>)
else ()
    target_link_libraries(google_cloud_odbc_bq_driver
                          PUBLIC google_cloud_odbc_bq_driver_internal)
endif ()

target_link_libraries(
    google_cloud_odbc_bq_driver
    PRIVATE absl::log
            absl::log_initialize
            absl::log_sink
            absl::log_severity
            absl::strings
            absl::time
            absl::time_zone
            absl::base)

target_compile_features(google_cloud_odbc_bq_driver PUBLIC cxx_std_17)
if (UNIX AND TARGET OpenSSL::Crypto)
    # Initialize OpenSSL with OPENSSL_INIT_NO_ATEXIT on Unix so atexit() does
    # not tear down global OpenSSL locks while gRPC's WorkStealingThreadPool is
    # still destroying SSL_CTX objects during process exit.
    target_link_libraries(google_cloud_odbc_bq_driver PRIVATE OpenSSL::Crypto)
    target_compile_definitions(google_cloud_odbc_bq_driver
                               PRIVATE ODBC_HAS_OPENSSL)
endif ()
if (UNIX AND NOT APPLE)
    if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_link_options(google_cloud_odbc_bq_driver PRIVATE
                            "-static-libstdc++" "-static-libgcc")
    endif ()
endif ()
# On Windows, add architecture suffix to the DLL name to follow Windows ODBC
# driver conventions (e.g. 64 vs 32) and prevent module name collisions.
if (WIN32 AND BUILD_SHARED_LIBS)
    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_bq_driver_output_name "google_cloud_odbc_bq_driver64")
    else ()
        set(_bq_driver_output_name "google_cloud_odbc_bq_driver32")
    endif ()
else ()
    set(_bq_driver_output_name "google_cloud_odbc_bq_driver")
endif ()

set_target_properties(
    google_cloud_odbc_bq_driver
    PROPERTIES EXPORT_NAME google-cloud-odbc::bq-driver
               OUTPUT_NAME "${_bq_driver_output_name}"
               VERSION "${PROJECT_VERSION}"
               SOVERSION "${PROJECT_VERSION_MAJOR}")

add_library(google-cloud-odbc::bq-driver ALIAS google_cloud_odbc_bq_driver)

create_bazel_config(google_cloud_odbc_bq_driver YEAR 2023)

# Function for running for unit tests
function (bq_driver_define_unit_tests)
    if (NOT ODBC_UNIT_TESTING)
        return()
    endif ()

    enable_testing()
    set(TEST_SOURCES
        bq_driver/internal/data_translation_inv_test.cc
        bq_driver/internal/data_translation_test.cc
        bq_driver/internal/diagnostics_test.cc
        bq_driver/internal/odbc_sql_execute_utils_test.cc
        bq_driver/internal/odbc_conn_attr_test.cc
        bq_driver/internal/odbc_conn_handle_test.cc
        bq_driver/internal/odbc_desc_attr_test.cc
        bq_driver/internal/odbc_desc_handle_test.cc
        bq_driver/internal/odbc_env_handle_test.cc
        bq_driver/internal/odbc_internal_commons_test.cc
        bq_driver/internal/odbc_procedure_utils_test.cc
        bq_driver/internal/odbc_sql_columns_test.cc
        bq_driver/internal/odbc_sql_columns_utils_test.cc
        bq_driver/internal/odbc_sql_fetch_test.cc
        bq_driver/internal/odbc_sql_fns_test.cc
        bq_driver/internal/odbc_sql_foreign_keys_test.cc
        bq_driver/internal/odbc_sql_info_test.cc
        bq_driver/internal/odbc_sql_primary_keys_test.cc
        bq_driver/internal/odbc_sql_special_columns_test.cc
        bq_driver/internal/odbc_sql_statistics_test.cc
        bq_driver/internal/odbc_sql_tables_test.cc
        bq_driver/internal/odbc_sql_type_info_test.cc
        bq_driver/internal/odbc_stmt_attr_test.cc
        bq_driver/internal/odbc_stmt_handle_test.cc
        bq_driver/internal/odbc_transactions_test.cc
        bq_driver/internal/odbc_type_utils_test.cc
        bq_driver/internal/trace_utils_test.cc
        bq_driver/internal/utils_test.cc
        bq_driver/odbc_commons_test.cc
        bq_driver/odbc_connection_test.cc
        bq_driver/odbc_descriptor_test.cc
        bq_driver/odbc_diagnostics_test.cc
        bq_driver/odbc_driver_metadata_test.cc
        bq_driver/odbc_environment_test.cc
        bq_driver/odbc_lock_test.cc
        bq_driver/odbc_sql_requests_test.cc
        bq_driver/odbc_sql_results_test.cc
        bq_driver/odbc_statement_test.cc
        bq_driver/odbc_utils_test.cc)

    if (WIN32)
        list(
            APPEND
            TEST_SOURCES
            bq_driver/internal/driver_form_test.cc
            bq_driver/internal/driver_log_form_test.cc
            bq_driver/internal/driver_form_proxy_test.cc
            bq_driver/internal/driver_adv_opt_form_test.cc
            bq_driver/odbc_windows_test.cc)
    endif ()

    add_executable(google_cloud_odbc_bq_driver_unit_tests ${TEST_SOURCES})

    target_link_libraries(
        google_cloud_odbc_bq_driver_unit_tests google_cloud_odbc_testing_utils
        google_cloud_odbc_testing_bq_driver_utils GTest::gtest
        fuzztest::fuzztest fuzztest::fuzztest_gtest_main)

    target_compile_features(google_cloud_odbc_bq_driver_unit_tests
                            PUBLIC cxx_std_17)

    include(GoogleTest)
    gtest_discover_tests(google_cloud_odbc_bq_driver_unit_tests)
endfunction ()

bq_driver_define_unit_tests()
