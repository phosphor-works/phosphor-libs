# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorPackages: the package installer of an app. Manifests, version
# ranges, the SHA-256 tree hash, the lock file and the store of installed
# packages. The app passes its name, its script API version, its permission
# names and its directories (AppProfile): the library names no app.

cmake_minimum_required(VERSION 3.16)

set(PHOSPHORPACKAGES_VERSION "0.1.0")

if(DEFINED QT_MIN_VERSION)
    set(PHOSPHORPACKAGES_QT_MIN ${QT_MIN_VERSION})
else()
    set(PHOSPHORPACKAGES_QT_MIN "6.10.0")
endif()

if(NOT PROJECT_VERSION)
    project(PhosphorPackages VERSION ${PHOSPHORPACKAGES_VERSION} LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

include(GenerateExportHeader)

find_package(Qt6 ${PHOSPHORPACKAGES_QT_MIN} REQUIRED COMPONENTS Core)

if(NOT COMMAND phosphor_install_targets)
    include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/PhosphorSuite.cmake")
endif()

set(phosphorpackages_public_HDRS
    include/PhosphorPackages/AppProfile.h
    include/PhosphorPackages/LockFile.h
    include/PhosphorPackages/Manifest.h
    include/PhosphorPackages/Store.h
    include/PhosphorPackages/TreeHash.h
    include/PhosphorPackages/Version.h
)

set(phosphorpackages_SRCS
    src/appprofile.cpp
    src/lockfile.cpp
    src/manifest.cpp
    src/store.cpp
    src/treehash.cpp
    src/version.cpp
)

add_library(PhosphorPackages SHARED
    ${phosphorpackages_public_HDRS}
    ${phosphorpackages_SRCS}
)

add_library(PhosphorPackages::PhosphorPackages ALIAS PhosphorPackages)

generate_export_header(PhosphorPackages
    EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/PhosphorPackages/phosphorpackages_export.h
    EXPORT_MACRO_NAME PHOSPHORPACKAGES_EXPORT
)

if(NOT DEFINED KDE_INSTALL_INCLUDEDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_INCLUDEDIR ${CMAKE_INSTALL_INCLUDEDIR})
endif()
if(NOT DEFINED KDE_INSTALL_LIBDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_LIBDIR ${CMAKE_INSTALL_LIBDIR})
endif()
if(NOT DEFINED KDE_INSTALL_BINDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_BINDIR ${CMAKE_INSTALL_BINDIR})
endif()

target_include_directories(PhosphorPackages
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>
)

target_compile_features(PhosphorPackages PUBLIC cxx_std_20)

target_link_libraries(PhosphorPackages
    PUBLIC
        Qt6::Core
)

set_target_properties(PhosphorPackages PROPERTIES
    VERSION ${PHOSPHORPACKAGES_VERSION}
    SOVERSION 0
)

if(CMAKE_PROJECT_NAME STREQUAL "PhosphorPackages" OR PHOSPHOR_LIBS_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

phosphor_install_targets(TARGETS PhosphorPackages EXPORT PhosphorPackagesTargets)

phosphor_install_devel(FILES ${phosphorpackages_public_HDRS}
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPackages
)
phosphor_install_devel(FILES ${CMAKE_CURRENT_BINARY_DIR}/PhosphorPackages/phosphorpackages_export.h
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPackages
)
phosphor_install_devel(EXPORT PhosphorPackagesTargets
    FILE PhosphorPackagesTargets.cmake
    NAMESPACE PhosphorPackages::
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPackages
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PhosphorPackagesConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPackagesConfig.cmake"
    INSTALL_DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPackages
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPackagesConfigVersion.cmake"
    VERSION ${PHOSPHORPACKAGES_VERSION}
    COMPATIBILITY SameMajorVersion
)
phosphor_install_devel(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPackagesConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPackagesConfigVersion.cmake"
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPackages
)
