
IF NOT DEFINED DEP_LIBS (
SET DEP_LIBS=openssl boost c-ares lz4 gflags rapidjson rocksdb utf8proc sentry
)
ECHO "Building libraries: %DEP_LIBS%"

IF NOT DEFINED SENTRY_VERSION (
SET SENTRY_VERSION=0.14.2
)
ECHO "Using Sentry version %SENTRY_VERSION%"

IF NOT DEFINED DEPS_ROOT (
SET DEPS_ROOT=%SCRIPTS_ROOT%/libs
)
ECHO "Using dependenacies root path %DEPS_ROOT%"

IF NOT DEFINED OPENSSL_VERSION (
SET OPENSSL_VERSION=3.5.10
)
ECHO "Using OpenSSL version %OPENSSL_VERSION%"

IF NOT DEFINED BOOST_VERSION (
SET BOOST_VERSION=1.91.0
)
ECHO "Using Boost version %BOOST_VERSION%"

IF NOT DEFINED CARES_VERSION (
SET CARES_VERSION=1.34.9
)
ECHO "Using c-ares version %CARES_VERSION%"

REM Pinned source refs of the libraries that are cloned from git (clonegit.bat checks out exactly
REM these, also in a source folder cloned before at another version). rocksdb stays on 10.x: 11.0
REM removed the raw DB*/TransactionDB* Open overloads that the hatn rocksdb plugin uses.
IF NOT DEFINED ROCKSDB_VERSION (
SET ROCKSDB_VERSION=10.10.1
)
ECHO "Using RocksDB version %ROCKSDB_VERSION%"

IF NOT DEFINED LZ4_VERSION (
SET LZ4_VERSION=1.11.1
)
ECHO "Using lz4 version %LZ4_VERSION%"

IF NOT DEFINED UTF8PROC_VERSION (
SET UTF8PROC_VERSION=2.12.0
)
ECHO "Using utf8proc version %UTF8PROC_VERSION%"

IF NOT DEFINED GFLAGS_VERSION (
SET GFLAGS_VERSION=2.3.1
)
ECHO "Using gflags version %GFLAGS_VERSION%"

REM rapidjson has had no release since 1.1.0 (2016); the fixes since then (CVE-2024-38517 and
REM others) exist only on master, so pin a master commit.
IF NOT DEFINED RAPIDJSON_REF (
SET RAPIDJSON_REF=297637bc0a0f00dc504dbc1a47ebdaa577f8ae19
)
ECHO "Using rapidjson commit %RAPIDJSON_REF%"

IF NOT DEFINED GRPC_VERSION (
SET GRPC_VERSION=1.78.1
)
ECHO "Using gRPC version %GRPC_VERSION%"

REM task-spellcheck.md. Not in the default DEP_LIBS above -- opt-in, same as gRPC.
IF NOT DEFINED HUNSPELL_VERSION (
SET HUNSPELL_VERSION=1.7.2
)
ECHO "Using hunspell version %HUNSPELL_VERSION%"

REM hatn media module (Ogg/Opus). Not in the default DEP_LIBS above -- opt-in, same as gRPC and
REM hunspell. The media module still builds without them, just with no Opus backend.
IF NOT DEFINED OGG_VERSION (
SET OGG_VERSION=1.3.5
)
ECHO "Using libogg version %OGG_VERSION%"

IF NOT DEFINED OPUS_VERSION (
SET OPUS_VERSION=1.5.2
)
ECHO "Using libopus version %OPUS_VERSION%"

IF NOT DEFINED COMPILER_VERSION (
SET COMPILER_VERSION=14.51
)
FOR /f "tokens=1,2 delims=." %%a IN ("%COMPILER_VERSION%") do SET MSVC_COMPILER=v%%a%%b
ECHO "Using %COMPILER_VERSION% (%MSVC_COMPILER%) toolset"

SET BUILD_WORKERS=8