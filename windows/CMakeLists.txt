cmake_minimum_required(VERSION 3.21)
# The release workflow passes the version from the git tag.
set(PHONESYNC_VERSION "1.0.2" CACHE STRING "Application version, major.minor.patch")
project(PhoneSync VERSION ${PHONESYNC_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT WIN32)
    message(FATAL_ERROR "PhoneSync talks to phones through Windows Portable Devices and builds on Windows only")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Network LinguistTools)

configure_file(resources/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)

add_executable(PhoneSync
    ${CMAKE_CURRENT_BINARY_DIR}/version.rc
    src/main.cpp
    src/singleinstance.cpp src/singleinstance.h
    src/cli.cpp src/cli.h
    src/wpd.cpp src/wpd.h
    src/wifiserver.cpp src/wifiserver.h
    src/syncengine.cpp src/syncengine.h
    src/appsettings.cpp src/appsettings.h
    src/mainwindow.cpp src/mainwindow.h
    src/widgets.cpp src/widgets.h
    resources/resources.qrc
)

target_include_directories(PhoneSync PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../external/FancyArgumentParser)
target_compile_definitions(PhoneSync PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    PHONESYNC_VERSION="${PROJECT_VERSION}")
target_compile_options(PhoneSync PRIVATE /W4 /utf-8 /permissive-)
target_link_libraries(PhoneSync PRIVATE Qt6::Widgets Qt6::Network PortableDeviceGuids Ole32 OleAut32 Dwmapi)

# Same set of languages as the Android app; `cmake --build build --target update_translations`
# refreshes the .ts files from the sources, tools/translate.py fills in what is missing.
set(PHONESYNC_LANGUAGES de es fr it ja ko pt uk zh_CN)
set(PHONESYNC_TS_FILES)
foreach(lang IN LISTS PHONESYNC_LANGUAGES)
    list(APPEND PHONESYNC_TS_FILES ${CMAKE_CURRENT_SOURCE_DIR}/translations/phonesync_${lang}.ts)
endforeach()
qt_add_translations(PhoneSync
    TS_FILES ${PHONESYNC_TS_FILES}
    RESOURCE_PREFIX /i18n
    LUPDATE_OPTIONS -no-obsolete -locations none)

# Console subsystem on purpose: the CLI must block cmd and support pipes.
# GUI launches detach from the console they were given (see main.cpp).
set_target_properties(PhoneSync PROPERTIES WIN32_EXECUTABLE OFF)
