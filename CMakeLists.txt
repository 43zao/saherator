cmake_minimum_required(VERSION 3.14)

project(Saherator)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SAHERATOR_NATIVE_OPTIMIZATION
    "Enable native CPU optimizations for local builds"
    ON
)

include_directories(include)

file(GLOB SOURCES CONFIGURE_DEPENDS
    src/*.cpp
)

add_executable(Saherator ${SOURCES})
target_sources(Saherator PRIVATE tests/tests.cpp)

# Releases pass their tag explicitly. Local builds use the checkout at configure time.
set(SAHERATOR_VERSION "" CACHE STRING "Version shown in the UCI engine name (default: Git description)")
if(NOT SAHERATOR_VERSION)
    find_package(Git QUIET)
    if(GIT_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --match "v[0-9]*" --always --dirty
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE SAHERATOR_VERSION
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
    endif()
    if(NOT SAHERATOR_VERSION)
        set(SAHERATOR_VERSION "dev")
    elseif(NOT SAHERATOR_VERSION MATCHES "^v[0-9]")
        set(SAHERATOR_VERSION "dev-${SAHERATOR_VERSION}")
    endif()
endif()
if(NOT SAHERATOR_VERSION MATCHES "^[A-Za-z0-9][A-Za-z0-9._+-]*$")
    message(FATAL_ERROR "Invalid Saherator version: ${SAHERATOR_VERSION}")
endif()
set_property(SOURCE src/uci.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    "SAHERATOR_VERSION=\"${SAHERATOR_VERSION}\"")

# Fathom provides Syzygy tablebase probing.
# Tablebase data stays external.
target_sources(Saherator PRIVATE third_party/fathom/tbprobe.c)

if(MSVC)
    set_source_files_properties(
        third_party/fathom/tbprobe.c
        PROPERTIES
        COMPILE_OPTIONS "/std:c11;/experimental:c11atomics"
    )
endif()

target_include_directories(Saherator PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fathom"
)

# Syzygy probing is opt-in for release builds. When enabled, the engine's
# default UCI path points at this checkout's tablebase directory.
option(SAHERATOR_ENABLE_SYZYGY
    "Enable Syzygy tablebase probing"
    OFF
)

if(SAHERATOR_ENABLE_SYZYGY)
    target_compile_definitions(Saherator PRIVATE SAHERATOR_ENABLE_SYZYGY=1)
endif()

# Optionally embed a Polyglot opening book.
option(SAHERATOR_EMBED_OPENING_BOOK
    "Embed a Polyglot opening book in the executable"
    ON
)

set(SAHERATOR_OPENING_BOOK_FILE
    "${CMAKE_CURRENT_SOURCE_DIR}/opening-book/komodo.bin"
    CACHE FILEPATH "Polyglot opening book to embed"
)

if(SAHERATOR_EMBED_OPENING_BOOK)

    if(NOT EXISTS "${SAHERATOR_OPENING_BOOK_FILE}")
        message(FATAL_ERROR
            "SAHERATOR_EMBED_OPENING_BOOK is enabled, but the book file does not exist: ${SAHERATOR_OPENING_BOOK_FILE}"
        )
    endif()

    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SAHERATOR_OPENING_BOOK_FILE}")
    file(SIZE "${SAHERATOR_OPENING_BOOK_FILE}" SAHERATOR_BOOK_SIZE)

    math(EXPR SAHERATOR_BOOK_REMAINDER "${SAHERATOR_BOOK_SIZE} % 16")

    if(SAHERATOR_BOOK_SIZE EQUAL 0 OR NOT SAHERATOR_BOOK_REMAINDER EQUAL 0)
        message(FATAL_ERROR
            "The selected Polyglot book must contain complete 16-byte records"
        )
    endif()

    file(READ "${SAHERATOR_OPENING_BOOK_FILE}" SAHERATOR_BOOK_HEX HEX)

    string(REGEX REPLACE
        "([0-9A-Fa-f][0-9A-Fa-f])"
        "0x\\1,"
        SAHERATOR_BOOK_BYTES
        "${SAHERATOR_BOOK_HEX}"
    )

    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/embedded_book_data.h"
        "#pragma once\n"
        "#include <cstddef>\n"
        "namespace EmbeddedBookData {\n"
        "inline constexpr unsigned char bytes[] = {${SAHERATOR_BOOK_BYTES}};\n"
        "inline constexpr std::size_t size = sizeof(bytes);\n"
        "}\n"
    )

    target_include_directories(Saherator PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}"
    )

    target_compile_definitions(Saherator PRIVATE
        SAHERATOR_EMBED_OPENING_BOOK=1
    )

endif()

# Default build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

if(MSVC)

    target_compile_options(Saherator PRIVATE
        /W4
    )

    # Release optimizations
    target_compile_options(Saherator PRIVATE
        $<$<CONFIG:Release>:/O2>
    )

else()

    # Common flags
    target_compile_options(Saherator PRIVATE
        -Wall
        -Wextra
    )

    # Default optimization level
    target_compile_options(Saherator PRIVATE
        $<$<CONFIG:Debug>:-O2>
    )

    # Strong release build
    target_compile_options(Saherator PRIVATE
        $<$<CONFIG:Release>:-O3>
    )

    # Native CPU optimizations and LTO (local builds)
    if(SAHERATOR_NATIVE_OPTIMIZATION)

        target_compile_options(Saherator PRIVATE
            $<$<CONFIG:Release>:-march=native -flto>
        )

        target_link_options(Saherator PRIVATE
            $<$<CONFIG:Release>:-flto>
        )

    endif()

endif()
