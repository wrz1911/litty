cmake_minimum_required(VERSION 3.25)
project(litty VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Native-only build: target the host CPU directly with aggressive
# optimization (litty is Wayland/Vulkan-only for this Linux desktop).
add_compile_options(-march=native -O3)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GHOSTTY_VT REQUIRED IMPORTED_TARGET libghostty-vt)
pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)

# litty is developed next to the libliui checkout. Prefer an installed libliui
# package; fall back to the adjacent source and build trees so a fresh checkout
# of both repositories builds without installing anything system-wide.
set(LITTY_LIBLIUI_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libliui"
    CACHE PATH "libliui source tree")
# build-jing-image is libliui's official Release preset with LIBLIUI_BUILD_IMAGE=ON
# (litty encodes render.snapshot PNGs with libliui_image). Plain jing-release
# defaults LIBLIUI_BUILD_IMAGE to OFF and can leave stale liblibliui_image.so files.
set(LITTY_LIBLIUI_BUILD_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/../libliui/build-jing-image"
    CACHE PATH "libliui build tree")

find_package(libliui CONFIG QUIET)
set(LITTY_LIBLIUI_RPATH "")
if(libliui_FOUND)
    set(LITTY_LIBLIUI_TARGETS libliui::core libliui::ui libliui::unix libliui::agency
        libliui::agency_host libliui::image)
    message(STATUS "litty: using installed libliui")
else()
    if(NOT EXISTS "${LITTY_LIBLIUI_BUILD_DIR}/liblibliui_core.so")
        message(FATAL_ERROR
            "litty: libliui was not found. Install libliui, or build it in "
            "${LITTY_LIBLIUI_BUILD_DIR} (or set LITTY_LIBLIUI_BUILD_DIR).")
    endif()
    set(_litty_libliui_image_on FALSE)
    if(EXISTS "${LITTY_LIBLIUI_BUILD_DIR}/CMakeCache.txt")
        file(STRINGS "${LITTY_LIBLIUI_BUILD_DIR}/CMakeCache.txt"
            _litty_image_cache_line REGEX "^LIBLIUI_BUILD_IMAGE:BOOL=")
        if(_litty_image_cache_line STREQUAL "LIBLIUI_BUILD_IMAGE:BOOL=ON")
            set(_litty_libliui_image_on TRUE)
        endif()
    endif()
    if(NOT _litty_libliui_image_on OR
       NOT EXISTS "${LITTY_LIBLIUI_BUILD_DIR}/liblibliui_image.so")
        message(FATAL_ERROR
            "litty: libliui build tree ${LITTY_LIBLIUI_BUILD_DIR} does not have "
            "LIBLIUI_BUILD_IMAGE=ON. Use libliui's jing-image preset: "
            "cmake --preset jing-image && cmake --build --preset jing-image "
            "--target libliui_core libliui_unix libliui_agency "
            "libliui_agency_host libliui_image, or pass "
            "-DLITTY_LIBLIUI_BUILD_DIR=... to an IMAGE=ON build tree.")
    endif()
    foreach(component IN ITEMS core ui unix agency agency_host image)
        add_library(libliui::${component} SHARED IMPORTED)
        set_target_properties(libliui::${component} PROPERTIES
            IMPORTED_LOCATION
                "${LITTY_LIBLIUI_BUILD_DIR}/liblibliui_${component}.so"
            INTERFACE_INCLUDE_DIRECTORIES
                "${LITTY_LIBLIUI_SOURCE_DIR}/include")
    endforeach()
    set(LITTY_LIBLIUI_TARGETS libliui::core libliui::ui libliui::unix libliui::agency
        libliui::agency_host libliui::image)
    set(LITTY_LIBLIUI_RPATH "${LITTY_LIBLIUI_BUILD_DIR}")
    message(STATUS "litty: using libliui build tree ${LITTY_LIBLIUI_BUILD_DIR}")
endif()

add_library(litty_core STATIC
    src/app.cpp
    src/keys.cpp
    src/lap.cpp
    src/overlay_xun.cpp
    src/settings.cpp
    src/terminal.cpp
    src/theme.cpp
    src/window_config.cpp)
target_include_directories(litty_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(litty_core PUBLIC
    ${LITTY_LIBLIUI_TARGETS}
    PkgConfig::GHOSTTY_VT
    PkgConfig::XKBCOMMON)
find_package(nlohmann_json 3.11 CONFIG QUIET)
if(nlohmann_json_FOUND)
    target_link_libraries(litty_core PUBLIC nlohmann_json::nlohmann_json)
endif()
target_compile_options(litty_core PRIVATE -Wall -Wextra)

include(GNUInstallDirs)

add_executable(litty src/main.cpp)
target_link_libraries(litty PRIVATE litty_core)
if(LITTY_LIBLIUI_RPATH)
    set_target_properties(litty PROPERTIES BUILD_RPATH "${LITTY_LIBLIUI_RPATH}")
endif()

install(TARGETS litty RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/litty.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)

include(CTest)
if(BUILD_TESTING)
    add_executable(litty_terminal_test tests/terminal_test.cpp)
    target_link_libraries(litty_terminal_test PRIVATE litty_core)
    if(LITTY_LIBLIUI_RPATH)
        set_target_properties(litty_terminal_test
            PROPERTIES BUILD_RPATH "${LITTY_LIBLIUI_RPATH}")
    endif()
    add_test(NAME litty.terminal COMMAND litty_terminal_test)
    set_tests_properties(litty.terminal PROPERTIES TIMEOUT 30)

    add_executable(litty_window_config_test tests/window_config_test.cpp)
    target_link_libraries(litty_window_config_test PRIVATE litty_core)
    if(LITTY_LIBLIUI_RPATH)
        set_target_properties(litty_window_config_test
            PROPERTIES BUILD_RPATH "${LITTY_LIBLIUI_RPATH}")
    endif()
    add_executable(litty_settings_test tests/settings_test.cpp)
    target_link_libraries(litty_settings_test PRIVATE litty_core)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME litty.ui_chrome
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ui_chrome.py
                $<TARGET_FILE:litty>)
        set_tests_properties(litty.ui_chrome PROPERTIES
            TIMEOUT 120
            SKIP_REGULAR_EXPRESSION "SKIP:")
    endif()
    add_test(NAME litty.settings COMMAND litty_settings_test)
    set_tests_properties(litty.settings PROPERTIES TIMEOUT 30)

    add_test(NAME litty.window_config COMMAND litty_window_config_test)
    set_tests_properties(litty.window_config PROPERTIES TIMEOUT 30)
endif()
