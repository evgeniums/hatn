#!/bin/bash

export lib_name=openssl-apple

export folder=$src_dir/$lib_name
export repo_path=https://github.com/passepartoutvpn/$lib_name

export git_ref=$openssl_apple_ref
source $scripts_root/../desktop/scripts/clonegit.sh
unset git_ref

cd $lib_build_dir

export CFLAGS="${bitcode_flags} ${visibility_flags}"
export CONFIG_OPTIONS="--prefix=$install_dir no-asm no-shared no-dso no-hw enable-engine no-dynamic-engine"

if [[ "${arch}" == "x86_64" ]]; then
    target=ios-sim-cross-x86_64
else
    if [[ "$ios_platform" == "SIMULATOR64"  ]]
    then
        target=ios-sim-cross-arm64
    else
        if [[ "${addres_model}" == "64e" ]];
            then
                target=ios64-cross-arm64e
            else
                target=ios64-cross-arm64
        fi
    fi
fi

cd $lib_build_dir

# build-libssl.sh downloads the OpenSSL tarball into the folder it runs in unless it is already
# there, and clonegit.sh empties that folder on every run. Keep the tarball (and its signature,
# when one was downloaded) in $downloads_dir and hand it back to the script each time. A tarball
# that does not pass gzip -t (an interrupted download) is neither used nor kept.
openssl_archive=openssl-$openssl_version.tar.gz
if [ -f "$downloads_dir/$openssl_archive" ]; then
    if gzip -t "$downloads_dir/$openssl_archive" 2>/dev/null; then
        cp "$downloads_dir/$openssl_archive" .
        if [ -f "$downloads_dir/$openssl_archive.asc" ]; then
            cp "$downloads_dir/$openssl_archive.asc" .
        fi
    else
        echo "$downloads_dir/$openssl_archive is broken, removing it"
        rm -f "$downloads_dir/$openssl_archive" "$downloads_dir/$openssl_archive.asc"
    fi
fi

$folder/build-libssl.sh --targets="$target" --version=$openssl_version

if [ ! -f "$downloads_dir/$openssl_archive" ] && [ -f "$openssl_archive" ] && gzip -t "$openssl_archive" 2>/dev/null; then
    cp "$openssl_archive" "$downloads_dir/"
    if [ -f "$openssl_archive.asc" ]; then
        cp "$openssl_archive.asc" "$downloads_dir/"
    fi
fi
unset openssl_archive

unset CONFIG_OPTIONS
unset CFLAGS
