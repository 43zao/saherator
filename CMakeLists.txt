cmake_minimum_required(VERSION 3.14)

project(Saherator)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SAHERATOR_NATIVE_OPTIMIZATION
    "Enable native CPU optimizations for local builds"
    ON
)

set(SAHERATOR_X86_TARGET "" CACHE STRING "Explicit x86-64 Release target (overrides native optimization)")
set_property(CACHE SAHERATOR_X86_TARGET PROPERTY STRINGS "" x86-64 x86-64-v2 x86-64-v3)
if(NOT SAHERATOR_X86_TARGET STREQUAL "")
    if(NOT SAHERATOR_X86_TARGET MATCHES "^x86-64(-v[23])?$")
        message(FATAL_ERROR "Unsupported x86-64 target: ${SAHERATOR_X86_TARGET}")
    endif()
    if(MSVC)
        message(FATAL_ERROR "SAHERATOR_X86_TARGET requires GCC or Clang with -march support")
    endif()
endif()

include_directories(include)

file(GLOB SOURCES CONFIGURE_DEPENDS
    src/*.cpp
)

add_executable(Saherator ${SOURCES})
target_sources(Saherator PRIVATE tests/tests.cpp)

if(WIN32)
    # Windows large page support for the TT
    target_link_libraries(Saherator PRIVATE advapi32)
endif()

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

# Fathom is always linked. SyzygyPath can be set at runtime in any build.
option(SAHERATOR_ENABLE_SYZYGY
    "Use the project's Syzygy directory as the default UCI path"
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

    # Converting the book to C++ takes several seconds. Keep the header and
    # its timestamp when reconfiguring with the same book.
    set(book_header "${CMAKE_CURRENT_BINARY_DIR}/embedded_book_data.h")
    file(SHA256 "${SAHERATOR_OPENING_BOOK_FILE}" book_hash)
    if(NOT EXISTS "${book_header}" OR NOT book_hash STREQUAL SAHERATOR_EMBEDDED_BOOK_HASH)
        file(READ "${SAHERATOR_OPENING_BOOK_FILE}" SAHERATOR_BOOK_HEX HEX)

        string(REGEX REPLACE
            "([0-9A-Fa-f][0-9A-Fa-f])"
            "0x\\1,"
            SAHERATOR_BOOK_BYTES
            "${SAHERATOR_BOOK_HEX}"
        )

        file(WRITE "${book_header}.tmp"
            "#pragma once\n"
            "#include <cstddef>\n"
            "namespace EmbeddedBookData {\n"
            "inline constexpr unsigned char bytes[] = {${SAHERATOR_BOOK_BYTES}};\n"
            "inline constexpr std::size_t size = sizeof(bytes);\n"
            "}\n"
        )

        file(RENAME "${book_header}.tmp" "${book_header}")
        set(SAHERATOR_EMBEDDED_BOOK_HASH "${book_hash}" CACHE INTERNAL "Embedded Polyglot book digest")
    endif()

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
        $<$<CONFIG:Release>:/O2>
    )
else()
    target_compile_options(Saherator PRIVATE
        -Wall
        -Wextra
        $<$<CONFIG:Debug>:-O2>
        $<$<CONFIG:Release>:-O3>
    )

    # use the same CPU target when compiling and linking with LTO
    if(SAHERATOR_X86_TARGET OR SAHERATOR_NATIVE_OPTIMIZATION)
        set(cpu_target native)
        if(SAHERATOR_X86_TARGET)
            set(cpu_target "${SAHERATOR_X86_TARGET}")
        endif()
        target_compile_options(Saherator PRIVATE
            $<$<CONFIG:Release>:-march=${cpu_target} -flto>
        )
        target_link_options(Saherator PRIVATE
            $<$<CONFIG:Release>:-march=${cpu_target} -flto>
        )
    endif()
endif()
