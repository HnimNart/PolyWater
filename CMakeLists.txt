cmake_minimum_required(VERSION 3.22...3.31)

if(APPLE)
    set(MACOS_LANGS OBJC OBJCXX)
endif()
# The renderer version. Bump it here only; the code reads it from the generated
# core/version.hpp.
project(my_render VERSION 0.0.1 LANGUAGES C CXX ${MACOS_LANGS})

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
endif()

set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_LIST_DIR}/ext/vulkansdk/libs/cmake)

set(ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(COMMON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
list(APPEND CMAKE_PREFIX_PATH "${CMAKE_SOURCE_DIR}/ext/vulkansdk/x86_64")

add_subdirectory(ext)
add_subdirectory(src)
add_subdirectory(app)
add_subdirectory(tests)


if(CMAKE_EXPORT_COMPILE_COMMANDS)
    set(CMAKE_DATABASE_OUTPUT_PATH "${CMAKE_BINARY_DIR}/compile_commands.json")
    add_custom_target(copy_compile_commands ALL
        COMMAND ${CMAKE_COMMAND} -E create_symlink
            "${CMAKE_DATABASE_OUTPUT_PATH}"
            "${CMAKE_SOURCE_DIR}/compile_commands.json"
        COMMENT "Linking compile_commands.json to project root"
    )
endif()
