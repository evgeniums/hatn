INCLUDE_GUARD()
INCLUDE(CheckIncludeFileCXX)

GET_DIRECTORY_PROPERTY(HasParent PARENT_DIRECTORY)

IF (NOT DEPS_ROOT)
    IF (BUILD_IOS OR BUILD_ANDROID)
        FILE(TO_CMAKE_PATH $ENV{deps_arch} DEPS_ARCH_PATH)
        SET(DEPS_ROOT ${DEPS_ARCH_PATH} CACHE STRING "Root folder of dependencies")
    ELSE()
        FILE(TO_CMAKE_PATH $ENV{deps_root} DEPS_ROOT_PATH)
        SET(DEPS_ROOT ${DEPS_ROOT_PATH} CACHE STRING "Root folder of dependencies")
    ENDIF()
ENDIF()

MESSAGE(STATUS "Using DEPS_ROOT: ${DEPS_ROOT}")

IF (MSVC)
SET(Boost_IGNORE_TOOLSET ON)
SET(Boost_COMPILER "-vc1451")
ENDIF()

LIST(APPEND CMAKE_MODULE_PATH ${DEPS_ROOT}/cmake ${DEPS_ROOT}/lib/cmake)
SET(HATN_INCLUDE_DIRECTORIES ${DEPS_ROOT}/include CACHE STRING "Include folder of dependencies")
SET(HATN_LINK_DIRECTORIES ${DEPS_ROOT}/lib CACHE STRING "Library folder of dependencies")

# Optional separate root for a gRPC (+ protobuf/abseil/re2) build that was compiled with a
# different toolchain than the rest of the deps — typically clang-cl gRPC against MSVC deps.
# When set, cmake find_package(gRPC/Protobuf CONFIG) resolves here first; abseil/re2/utf8_range
# installed alongside gRPC are found transitively from the same prefix.
# Set via -DGRPC_DEPS_ROOT=<path> or the GRPC_DEPS_ROOT environment variable.
IF (NOT GRPC_DEPS_ROOT AND NOT "$ENV{GRPC_DEPS_ROOT}" STREQUAL "")
    SET(GRPC_DEPS_ROOT "$ENV{GRPC_DEPS_ROOT}")
ENDIF()
IF (GRPC_DEPS_ROOT)
    FILE(TO_CMAKE_PATH "${GRPC_DEPS_ROOT}" GRPC_DEPS_ROOT)
    MESSAGE(STATUS "Using GRPC_DEPS_ROOT: ${GRPC_DEPS_ROOT}")
    LIST(APPEND CMAKE_MODULE_PATH "${GRPC_DEPS_ROOT}/cmake" "${GRPC_DEPS_ROOT}/lib/cmake")
    LIST(APPEND CMAKE_PREFIX_PATH "${GRPC_DEPS_ROOT}")
    # Set package DIR hints directly so find_package(X CONFIG) doesn't rely solely on
    # prefix-path search — covers transitive find_dependency calls inside gRPCConfig.cmake.
    IF (NOT Protobuf_DIR)
        SET(Protobuf_DIR "${GRPC_DEPS_ROOT}/lib/cmake/protobuf")
    ENDIF()
    IF (NOT gRPC_DIR)
        SET(gRPC_DIR "${GRPC_DEPS_ROOT}/lib/cmake/grpc")
    ENDIF()
    IF (NOT absl_DIR)
        SET(absl_DIR "${GRPC_DEPS_ROOT}/lib/cmake/absl")
    ENDIF()
    IF (NOT re2_DIR)
        SET(re2_DIR "${GRPC_DEPS_ROOT}/lib/cmake/re2")
    ENDIF()
    IF (NOT utf8_range_DIR)
        SET(utf8_range_DIR "${GRPC_DEPS_ROOT}/lib/cmake/utf8_range")
    ENDIF()
ENDIF()

IF (MSVC)
    STRING(TOLOWER "${CMAKE_GENERATOR}" gen)
    IF ("${gen}" STREQUAL "ninja")
    ELSE()
        SET(HATN_CMAKE_MSVC CACHE BOOL "Building with cmake msbuild")
    ENDIF()
ENDIF()

IF (NOT MSVC)
    SET_PROPERTY(GLOBAL PROPERTY ALLOW_DUPLICATE_CUSTOM_TARGETS TRUE)
ENDIF()

STRING (TOUPPER ${CMAKE_BUILD_TYPE} BUILD_TYPE)
IF(${BUILD_TYPE} STREQUAL "DEBUG")
    MESSAGE(STATUS "Compiling with Debug build type")
    SET(LIB_POSTFIX d)
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DHATN_BUILD_DEBUG)
    SET(BUILD_TYPE_CONFIGURATION Debug)
    SET(BUILD_DEBUG TRUE)
ELSE(${BUILD_TYPE} STREQUAL "DEBUG")
    MESSAGE(STATUS "Compiling with Release build type")
    SET(BUILD_TYPE_CONFIGURATION Release)
    SET(BUILD_RELEASE TRUE)
ENDIF(${BUILD_TYPE} STREQUAL "DEBUG")

IF(${BUILD_TYPE} STREQUAL "RELWITHDEBINFO")
    MESSAGE(STATUS "Compiling with RelWithDebInfo build type")
    SET(BUILD_RELWITHDEBINFO TRUE)
ENDIF()

IF ($ENV{HATN_SMARTPOINTERS_STD})
    SET (HATN_SMARTPOINTERS_STD_DEFAULT $ENV{HATN_SMARTPOINTERS_STD})
ENDIF()

OPTION(BUILD_TESTS "Build tests" ON)
OPTION(BUILD_STATIC "Build static hatn libraries" OFF)
OPTION(BOOST_STATIC "Use static version of boost libraries" OFF)
OPTION(ENABLE_TRANSLATIONS "Enable translations (gettext is required)" OFF)
OPTION(STRIP_SYMBOLS "Strip symbols from release dynamic libraries or executable binaries" ON)
OPTION(INSTALL_DEV "Install development package" OFF)
OPTION(TREAT_WARNING_AS_ERROR "Treat all warnings as errors" OFF)
OPTION(ENABLE_DYNAMIC_PLUGINS_FOR_STATIC_BUILD "Enable dynamic plugins for static library" OFF)
OPTION(HATN_SMARTPOINTERS_STD "Use smartpointers from standard std library instead of hatn library" ${HATN_SMARTPOINTERS_STD_DEFAULT})

OPTION(BUILD_SERVER_LIBS "Build server hatn libraries" OFF)

# Locking secret buffers in RAM (mlock/VirtualLock) is defence-in-depth hardening, not a
# correctness requirement. Mobile platforms cap RLIMIT_MEMLOCK very low - 64 KiB on many Android
# devices - so once a handful of pages are held every further lock request fails, and treating
# that as fatal aborted the process from inside an async task. When this option is on, a failed
# lock is reported once and the buffer is used unlocked; the buffer is still zeroed on release.
# Default it on where the limit is small, off on desktop/server where locking is expected to work.
IF (BUILD_ANDROID OR BUILD_IOS)
    SET (HATN_MEMORY_LOCK_BEST_EFFORT_DEFAULT ON)
ELSE()
    SET (HATN_MEMORY_LOCK_BEST_EFFORT_DEFAULT OFF)
ENDIF()
IF (DEFINED ENV{HATN_MEMORY_LOCK_BEST_EFFORT})
    SET (HATN_MEMORY_LOCK_BEST_EFFORT_DEFAULT $ENV{HATN_MEMORY_LOCK_BEST_EFFORT})
ENDIF()
OPTION(HATN_MEMORY_LOCK_BEST_EFFORT "Treat failure to lock memory pages as a warning instead of an error" ${HATN_MEMORY_LOCK_BEST_EFFORT_DEFAULT})
IF (HATN_MEMORY_LOCK_BEST_EFFORT)
    MESSAGE(STATUS "Memory locking is best effort: lock failures will be reported, not thrown")
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DHATN_MEMORY_LOCK_BEST_EFFORT)
ENDIF()

IF (BUILD_IOS)
    MESSAGE(STATUS "Building for iOS")
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBUILD_IOS)
ENDIF()

IF (NOT CMAKE_CXX_STANDARD)
    IF ($ENV{CMAKE_CXX_STANDARD})
        SET (CMAKE_CXX_STANDARD $ENV{CMAKE_CXX_STANDARD})
        MESSAGE(STATUS "Using c++${CMAKE_CXX_STANDARD} standard as requested in environment")
    ELSE()
        SET (CMAKE_CXX_STANDARD 17)
        MESSAGE(STATUS "Using default c++${CMAKE_CXX_STANDARD} standard")
    ENDIF()

ENDIF()

IF (MSVC)
    MESSAGE(STATUS "Compiling with MSVC_VERSION=${MSVC_VERSION}")
    IF (MSVC_VERSION LESS 1914)
        MESSAGE(FATAL_ERROR "\n*****************************\nTo compile hatn library you need Visual Studio 2017 version 15.7 or later!\n*****************************\n")
    ENDIF()
    IF (CMAKE_CXX_STANDARD LESS 17)
        MESSAGE(FATAL_ERROR "\n*****************************\nOnly C++17 and later standards are supported for MSVC\nSet CMAKE_CXX_STANDARD=17 in build environment\n*****************************\n")
    ENDIF()
ELSE ()
    IF (CMAKE_CXX_STANDARD LESS 14)
        MESSAGE(FATAL_ERROR "\n*****************************\nOnly C++14 and later standards are supported\n*****************************\n")
    ENDIF()
ENDIF()

IF ($ENV{HATN_TEST_VALGRIND})
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBUILD_VALGRIND)
    MESSAGE(STATUS "Building for Valgrind environment")
ENDIF()

IF ($ENV{HATN_TREAT_WARNING_AS_ERROR})
    SET (TREAT_WARNING_AS_ERROR $ENV{HATN_TREAT_WARNING_AS_ERROR})
ENDIF()

IF ($ENV{HATN_TEST_WRAP_C})
    SET (HATN_TEST_WRAP_C $ENV{HATN_TEST_WRAP_C})
ENDIF()

IF (APPLE AND IOS_SDK_VERSION_X10)
    MESSAGE(STATUS "Using IOS_SDK_VERSION_X10: ${IOS_SDK_VERSION_X10}")
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DIOS_SDK_VERSION_X10=${IOS_SDK_VERSION_X10})
ENDIF()

MESSAGE (STATUS "Using CMake generator ${CMAKE_GENERATOR}")

SET(CMAKE_DEBUG_POSTFIX d)

IF(BUILD_STATIC)
    SET(INSTALL_DEV ON CACHE BOOL "Install development package")
ENDIF(BUILD_STATIC)

IF(BUILD_RELEASE)
    IF (NOT MSVC)
        IF (STRIP_SYMBOLS)
            # MESSAGE(STATUS "Strip symbols")
            # IF (NOT (CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang"))
            #     SET(HATN_SHARED_LINKER_FLAGS "${HATN_SHARED_LINKER_FLAGS} -s")
            #     SET(HATN_EXE_LINKER_FLAGS "${HATN_EXE_LINKER_FLAGS} -s")
            # ELSE()
            # # for macOS use "strip -x" after building
            # ENDIF()
        ENDIF ()
    ELSE()
        SET(HATN_EXE_LINKER_FLAGS "/TSAWARE /MANIFEST:NO")
    ENDIF()
ENDIF()

IF (MSVC AND BUILD_DEBUG)
    SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} /bigobj)
ENDIF()

IF (BOOST_STATIC)
    SET (Boost_USE_STATIC_LIBS ON CACHE BOOL "Boost static libs")
    SET(Boost_USE_STATIC_RUNTIME ON CACHE BOOL "Boost static runtime")
ELSE (BOOST_STATIC)
    SET (Boost_USE_STATIC_LIBS OFF CACHE BOOL "Boost static libs")
    SET(Boost_USE_STATIC_RUNTIME OFF)
    IF(WIN32)
        SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBOOST_ALL_NO_LIB)
    ENDIF(WIN32)
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBOOST_ALL_DYN_LINK)
ENDIF (BOOST_STATIC)

# Asio 1.91+ (Boost 1.91) picks the internal slim_mutex of its services (kqueue/epoll reactor, strand service) by the
# C++ standard: an atomic-wait mutex in C++20, a pthread mutex in C++17. hatn targets mix C++17 and C++20, and those
# header-only services are created through weak symbols, so the process uses one library's layout and the others read
# the object with theirs (crash in kqueue_reactor::allocate_descriptor_state). Keep one layout for every target.
SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBOOST_ASIO_DISABLE_STD_ATOMIC_WAIT)

IF (NOT PYTHON_EXE)
    IF (NOT "$ENV{PYTHON_EXE}" STREQUAL "")
        MESSAGE(STATUS "Using python from environment: $ENV{PYTHON_EXE}")
    	SET (PYTHON_EXE $ENV{PYTHON_EXE})
    ENDIF()
ELSE()
    MESSAGE (STATUS "Using python from command line: ${PYTHON_EXE}")
ENDIF()

IF (NOT PYTHON_EXE)
    IF(WIN32)
        FIND_PROGRAM(PYTHON_EXE python PATHS "$PATH" "${PYTHON_PATH}")
    ELSE(WIN32)
        SET(PYTHON_EXE "python")
    ENDIF(WIN32)
ENDIF (NOT PYTHON_EXE)

FIND_PROGRAM(PYTHON_CHECK ${PYTHON_EXE})
IF (NOT PYTHON_CHECK)
    MESSAGE (FATAL_ERROR "\n***************\nPython is not found (expected: ${PYTHON_EXE})\nPlease, install python and/or set PYTHON_EXE.\n***************\n")
ELSE ()
    MESSAGE (STATUS "Using python: ${PYTHON_CHECK}")
    SET(PYTHON_EXE ${PYTHON_CHECK})
ENDIF()

IF(MINGW)
    SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -U__STRICT_ANSI__)
ENDIF(MINGW)

FIND_PACKAGE(Threads REQUIRED)

SET (BOOST_MODULES thread regex program_options date_time filesystem locale)

IF (CMAKE_CXX_STANDARD GREATER_EQUAL 17)
    CHECK_INCLUDE_FILE_CXX("memory_resource" HAVE_PMR)
ELSE()
    SET(HAVE_PMR OFF)
ENDIF()

IF (HAVE_PMR)
    MESSAGE(STATUS "Using standard pmr implementation")
ELSE()
    MESSAGE(STATUS "Using Boost.Container for pmr")
    SET (BOOST_MODULES ${BOOST_MODULES} container)
ENDIF()

IF(HATN_MASTER_PROJECT)
    SET (BOOST_MODULES ${BOOST_MODULES} unit_test_framework)
ENDIF(HATN_MASTER_PROJECT)

SET(Boost_USE_MULTITHREADED ON)

IF (BUILD_ANDROID)
    FIND_PACKAGE(Boost 1.65 COMPONENTS ${BOOST_MODULES} REQUIRED)
ELSE()
    FIND_PACKAGE(Boost CONFIG 1.65 COMPONENTS ${BOOST_MODULES} REQUIRED)
ENDIF()

SET (HATN_LINK_DIRECTORIES
    ${HATN_LINK_DIRECTORIES}
    ${Boost_LIBRARY_DIRS}
)

IF(WIN32)
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DWIN32 -D_WIN32_WINNT=0x0600 -Dstrcasecmp=stricmp)
    IF(MSVC)
        SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -D_CRT_SECURE_NO_WARNINGS -D_SCL_SECURE_NO_WARNINGS)
        SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -wd4251 -wd4275 -wd4996 -nologo -W3 -EHsc /wd4250 /wd4005 /wd4661 /wd4267 /wd5285 /Zc:__cplusplus /Zc:ternary)
    ENDIF(MSVC)
ENDIF(WIN32)

IF (NOT STATIC_BUILD)
    IF (NOT WIN32)
        SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -fPIC)
    ENDIF (NOT WIN32)
ENDIF (NOT STATIC_BUILD)

IF (BUILD_ANDROID)
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBUILD_ANDROID)
    SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -Os -fPIC)
    # The NDK toolchain compiles everything with -g (full DWARF), even Release, which inflates
    # static archives of heavily templated code to multi-GB sizes. For Release keep only line
    # tables (last flag wins over the toolchain's -g): crash-report symbolizers (Breakpad-style
    # tools) use exactly function symbols + line tables, so symbolication quality is unchanged;
    # only local debugger variable/type info is dropped. Debug builds keep the full -g.
    SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} $<$<CONFIG:Release>:-gline-tables-only>)
    SET(CMAKE_CXX_VISIBILITY_PRESET hidden)
    SET(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
ENDIF (BUILD_ANDROID)

# Symmetric with BUILD_ANDROID/BUILD_IOS above: emitted for every non-mobile build (macOS,
# Windows, Linux desktop) so app-lifecycle code that should apply to "any desktop platform" (e.g.
# system sleep/wake network-suspend) can gate on one explicit macro instead of inverting the
# mobile checks.
IF (NOT BUILD_ANDROID AND NOT BUILD_IOS)
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBUILD_DESKTOP)
ENDIF (NOT BUILD_ANDROID AND NOT BUILD_IOS)

IF (NOT MSVC)
    SET(HATN_COMPILE_EXTRA_WARNINGS ${HATN_COMPILE_EXTRA_WARNINGS}
        -Wextra
        -Wall
        -Wnon-virtual-dtor
        -Wreorder-ctor
        -Wunused-lambda-capture
        -Wunused-variable
    )
    IF (NOT MINGW)
        SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -fstack-protector-all)
    ENDIF()
ENDIF (NOT MSVC)

IF (BUILD_DEBUG)
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DBUILD_DEBUG)
ENDIF()

IF ((${CMAKE_CXX_COMPILER_ID} MATCHES "Clang"))
    SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -Wno-unused-function -Qunused-arguments -Wno-deprecated-declarations)
    IF (MSVC)
        # clang-cl: MSVC STL marks std type traits [[clang::no_specializations]],
        # validator/aggregation/wrap_index.hpp specializes is_floating_point/is_signed
        SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -Wno-invalid-specialization)
    ENDIF()
ENDIF()

IF(WIN32)
    IF(NOT MSVC)
        SET(HATN_SYSTEM_LIBS ws2_32 iphlpapi uuid rpcrt4 winmm ole32)
    ELSE(NOT MSVC)
        SET(HATN_SYSTEM_LIBS)
        SET(CMAKE_INSTALL_PREFIX ${HATN_BINARY_DIR}/install)
    ENDIF(NOT MSVC)
ELSE(WIN32)
    SET(HATN_SYSTEM_LIBS dl)
    IF (LIBICONV_ROOT)
        SET (HATN_INCLUDE_DIRECTORIES
            ${HATN_INCLUDE_DIRECTORIES}
            ${LIBICONV_ROOT}/include
	)
        SET (HATN_LINK_DIRECTORIES
            ${HATN_LINK_DIRECTORIES}
            ${LIBICONV_ROOT}/lib
        )
    ENDIF(LIBICONV_ROOT)
    IF(NOT ${CMAKE_SYSTEM_NAME} MATCHES "Linux" OR BUILD_ANDROID)
        SET(HATN_SYSTEM_LIBS ${HATN_SYSTEM_LIBS} iconv)
    ENDIF()
ENDIF(WIN32)

IF ($ENV{BUILD_DRMEMORY})
    IF (MINGW)
        MESSAGE(STATUS "Building for Dr.Memory")
        SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -static-libgcc -static-libstdc++ -gdwarf-2")
    ENDIF ()
ENDIF ()

IF(NOT BUILD_STATIC)
    INCLUDE(hatn/ConfigDynamic)
ELSE(NOT BUILD_STATIC)
    INCLUDE(hatn/ConfigStatic)
ENDIF(NOT BUILD_STATIC)

IF(NO_DYNAMIC_HATN_PLUGINS)
    SET(HATN_COMPILE_DEFINITIONS ${HATN_COMPILE_DEFINITIONS} -DNO_DYNAMIC_HATN_PLUGINS)
ENDIF(NO_DYNAMIC_HATN_PLUGINS)

IF (TREAT_WARNING_AS_ERROR)
    MESSAGE(STATUS "Treat warnings as errors")
    IF(MSVC)
        SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} /WX)
    ELSE(MSVC)
        SET(HATN_COMPILE_OPTIONS ${HATN_COMPILE_OPTIONS} -Werror)
    ENDIF(MSVC)
ENDIF (TREAT_WARNING_AS_ERROR)

SET (HATN_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} ${HATN_SHARED_LINKER_FLAGS}")
SET (HATN_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${HATN_EXE_LINKER_FLAGS}")

SET (CMAKE_SHARED_LINKER_FLAGS ${HATN_SHARED_LINKER_FLAGS})
SET (CMAKE_EXE_LINKER_FLAGS ${HATN_EXE_LINKER_FLAGS})

SET (HATN_INCLUDE_DIRECTORIES
    ${HATN_INCLUDE_DIRECTORIES}
    ${Boost_INCLUDE_DIR}
)

IF(APPLE OR BUILD_IOS)
    SET (CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,-no_warn_duplicate_libraries")
    SET (CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-no_warn_duplicate_libraries")
ENDIF()
