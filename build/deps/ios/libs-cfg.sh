#!/bin/bash

if [ -z "$dep_libs" ]; then
export dep_libs="openssl boost c-ares rapidjson lz4 rocksdb utf8proc sentry"
fi

if [ -z "$sentry_version" ]; then
export sentry_version=0.14.2
fi

if [ -z "$openssl_version" ]; then
export openssl_version=3.5.10
fi

if [ -z "$boost_version" ]; then
export boost_version=1.91.0
fi

if [ -z "$grpc_version" ]; then
export grpc_version=1.78.1
fi

if [ -z "$cares_version" ]; then
export cares_version=1.34.9
fi

# Pinned source refs of the libraries that are cloned from git (clonegit.sh checks out exactly
# these, also in a source folder cloned before at another version). rocksdb stays on 10.x: 11.0
# removed the raw DB*/TransactionDB* Open overloads that the hatn rocksdb plugin uses.
if [ -z "$rocksdb_version" ]; then
export rocksdb_version=10.10.1
fi

if [ -z "$lz4_version" ]; then
export lz4_version=1.11.1
fi

if [ -z "$utf8proc_version" ]; then
export utf8proc_version=2.12.0
fi

if [ -z "$gflags_version" ]; then
export gflags_version=2.3.1
fi

# rapidjson has had no release since 1.1.0 (2016); the fixes since then (CVE-2024-38517 and
# others) exist only on master, so pin a master commit.
if [ -z "$rapidjson_ref" ]; then
export rapidjson_ref=297637bc0a0f00dc504dbc1a47ebdaa577f8ae19
fi

# openssl-apple only provides the build script; it downloads OpenSSL $openssl_version itself.
if [ -z "$openssl_apple_ref" ]; then
export openssl_apple_ref=2b2f9ab766614c68df2c85e32e2f4d770bedc5fc
fi

# task-spellcheck.md. Not in the default $dep_libs above -- opt-in, same as grpc.
if [ -z "$hunspell_version" ]; then
export hunspell_version=1.7.2
fi

# hatn media module (Ogg/Opus). Not in the default $dep_libs above -- opt-in, same as grpc and
# hunspell. NOTE: the iOS static lib must be screened for duplicate/leaked libopus symbols against
# the webrtc call plugin's own bundled opus before both are linked into one app.
if [ -z "$ogg_version" ]; then
export ogg_version=1.3.5
fi

if [ -z "$opus_version" ]; then
export opus_version=1.5.2
fi

