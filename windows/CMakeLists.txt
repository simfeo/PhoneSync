cmake_minimum_required(VERSION 3.21)
project(PhoneSync VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT WIN32)
    message(FATAL_ERROR "PhoneSync talks to phones through Windows Portable Devices and builds on Windows only")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

add_executable(PhoneSync
    src/main.cpp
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

# Console subsystem on purpose: the CLI must block cmd and support pipes.
# GUI launches detach from the console they were given (see main.cpp).
set_target_properties(PhoneSync PROPERTIES WIN32_EXECUTABLE OFF)
