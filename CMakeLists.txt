cmake_minimum_required(VERSION 3.16)
project(RetroWaveLocal LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()

option(BUILD_CLIENT "Build Qt desktop client" ON)
option(BUILD_SERVER "Build TCP/HTTP server" ON)

# Keep executables, web assets and plugins together for multi-config generators.
set(bin_dir "${CMAKE_BINARY_DIR}/bin$<0:>")

if(BUILD_CLIENT)
    find_package(Qt6 6.2 REQUIRED COMPONENTS Core Widgets Network)
    add_executable(project_client WIN32 client/main.cpp)
    target_link_libraries(project_client PRIVATE Qt6::Widgets Qt6::Network)
    set_target_properties(project_client PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${bin_dir}")
endif()

if(BUILD_SERVER)
    find_package(Qt6 6.2 REQUIRED COMPONENTS Core Network)
    add_executable(project_server server/main.cpp)
    target_link_libraries(project_server PRIVATE Qt6::Core Qt6::Network)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT CMAKE_CROSSCOMPILING)
        target_compile_definitions(project_server PRIVATE
            "RETROWAVE_GNU_CXX_COMPILER=\"${CMAKE_CXX_COMPILER}\"")
    endif()
    set_target_properties(project_server PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${bin_dir}")
    configure_file(web/index.html "${CMAKE_BINARY_DIR}/bin/web/index.html" COPYONLY)

    foreach(plugin sine pulse fourier)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/${plugin}.cpp")
            add_library(${plugin} SHARED "plugins/${plugin}.cpp")
            add_dependencies(project_server ${plugin})
            set_target_properties(${plugin} PROPERTIES
                LIBRARY_OUTPUT_DIRECTORY "${bin_dir}/plugins"
                RUNTIME_OUTPUT_DIRECTORY "${bin_dir}/plugins"
                PREFIX "")
        endif()
    endforeach()
endif()

if(WIN32 AND BUILD_CLIENT AND BUILD_SERVER)
    configure_file(start-local.cmd.in "${CMAKE_CURRENT_BINARY_DIR}/start-local.cmd.in" @ONLY)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.20")
        set(launcher_newlines NEWLINE_STYLE WIN32)
    endif()
    file(GENERATE
        OUTPUT "${CMAKE_BINARY_DIR}/bin/start-local.cmd"
        INPUT "${CMAKE_CURRENT_BINARY_DIR}/start-local.cmd.in"
        ${launcher_newlines})
endif()
