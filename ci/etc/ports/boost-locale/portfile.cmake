# Overlay of vcpkg boost-locale@1.90.0#1 adding the CMake 4.5 source_group fix
# (from microsoft/vcpkg#55069).

vcpkg_from_github(
    OUT_SOURCE_PATH
    SOURCE_PATH
    REPO
    boostorg/locale
    REF
    boost-${VERSION}
    SHA512
    63c194297d74aa38bf7ed88957841830fcdb14ef49b3f5e14f85d03f6577352da69a7f6ff7cb8da43f57e3eb2d2fb02f21ac2b51266da0083cdbf52fb7533dd9
    HEAD_REF
    master)

# Fix CMake 4.5 source_group(TREE ...) error when include/boost/locale.hpp is
# still in sources_inc.
file(READ "${SOURCE_PATH}/CMakeLists.txt" _boost_locale_cmakelists)
string(
    REPLACE
        [=[source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/include/boost/locale" PREFIX "headers" FILES ${sources_inc})
source_group("headers" FILES "include/boost/locale.hpp")]=]
        [=[list(REMOVE_ITEM sources_inc "${CMAKE_CURRENT_SOURCE_DIR}/include/boost/locale.hpp")
source_group("headers" FILES "include/boost/locale.hpp")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/include/boost/locale" PREFIX "headers" FILES ${sources_inc})]=]
        _boost_locale_cmakelists
        "${_boost_locale_cmakelists}")
file(WRITE "${SOURCE_PATH}/CMakeLists.txt" "${_boost_locale_cmakelists}")

set(FEATURE_OPTIONS "")
vcpkg_check_features(
    OUT_FEATURE_OPTIONS
    FEATURE_OPTIONS
    FEATURES
    "icu"
    BOOST_LOCALE_ENABLE_ICU)

if (VCPKG_TARGET_IS_WINDOWS)
    set(BOOST_LOCALE_ENABLE_ICONV off)
    set(BOOST_LOCALE_ENABLE_POSIX off)
else ()
    set(BOOST_LOCALE_ENABLE_ICONV on)
    if (VCPKG_TARGET_IS_ANDROID)
        set(BOOST_LOCALE_ENABLE_POSIX off)
    else ()
        set(BOOST_LOCALE_ENABLE_POSIX on)
    endif ()
endif ()

list(APPEND FEATURE_OPTIONS
     -DBOOST_LOCALE_ENABLE_ICONV=${BOOST_LOCALE_ENABLE_ICONV}
     -DBOOST_LOCALE_ENABLE_POSIX=${BOOST_LOCALE_ENABLE_POSIX})

if (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND VCPKG_TARGET_IS_MINGW)
    # mingw cross compile toolchain lacks std conv support
    list(APPEND FEATURE_OPTIONS "-DBOOST_LOCALE_ENABLE_STD=OFF")
endif ()
boost_configure_and_install(
    SOURCE_PATH "${SOURCE_PATH}" OPTIONS ${FEATURE_OPTIONS})
