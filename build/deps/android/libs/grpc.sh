export lib_name=grpc

export folder=$src_dir/$lib_name
export repo_path=https://github.com/$lib_name/$lib_name

# Pinned tag; its submodules are fetched shallow. clonegit.sh also makes the per-toolchain
# $lib_build_dir that the build below runs in.
export git_ref=v$grpc_version
export git_submodule_args="--depth 1"
export build_dir=$toolchain_build_path
source $scripts_root/../desktop/scripts/clonegit.sh
unset git_ref
unset git_submodule_args

cd $lib_build_dir

toolchain_name=$toolchain-linux-android-clang
if [ "$toolchain" = "arm-linux-androideabi" ];
then
    toolchain_name=$toolchain-clang
fi

echo "Android platform is $platform, toolchain $toolchain_name, compiler $toolchain_clangpp, folder \"$folder\""

C_FLAGS=(
  # Overrides the NDK toolchain's default -g (last flag wins): line tables only — all that
  # crash-report symbolizers need; drops the type/variable DWARF that dominates size.
  "-gline-tables-only"
  "-Wno-macro-redefined"
  "-Wno-error=incompatible-function-pointer-types"
  "-Wno-implicit-function-declaration"
  "-DUPB_USE_TSAN=0"
  "-DGRPC_ASAN_SUPPRESSED=1"
  "-DUPB_ASAN_GUARD_SIZE=0"
  "-DUPB_TSAN_PUBLISHED_MEMBER="
  # By defining these as (void), they become: (void)(args);
  # This is valid C and avoids the shell syntax error entirely.
  "-DUPB_TSAN_INIT_PUBLISHED=\(void\)"
  "-DUPB_TSAN_CHECK_PUBLISHED=\(void\)"
  "-DUPB_POISON_MEMORY_REGION=\(void\)"
  "-DUPB_UNPOISON_MEMORY_REGION=\(void\)"
)

cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake \
    -DANDROID_TOOLCHAIN_NAME=$toolchain_name \
    -DANDROID_PLATFORM=$platform \
    -DCMAKE_INSTALL_PREFIX=$toolchain_install_path \
    -DCMAKE_PREFIX_PATH=$toolchain_install_path \
    -DgRPC_INSTALL=ON \
    -DgRPC_BUILD_TESTS=OFF \
    -DgRPC_BUILD_CODEGEN=OFF \
    -DgRPC_BUILD_CSHARP_EXT=OFF \
    -DgRPC_BUILD_GRPC_PHP_PLUGIN=OFF \
    -DgRPC_BUILD_GRPC_RUBY_PLUGIN=OFF \
    -DgRPC_BUILD_GRPC_PYTHON_PLUGIN=OFF \
    -DgRPC_ZLIB_PROVIDER=package \
    -DgRPC_CARES_PROVIDER=package \
    -DgRPC_SSL_PROVIDER=package \
    -DCMAKE_C_COMPILER_WORKS=ON \
    -DCMAKE_CXX_COMPILER_WORKS=ON \
    -DCMAKE_C_FLAGS="${C_FLAGS[*]}" \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
    -DCMAKE_IGNORE_PATH="/opt/homebrew" \
    -Dc-ares_DIR="$toolchain_install_path/lib/cmake/c-ares" \
    -DOPENSSL_INCLUDE_DIR="$toolchain_install_path/include" \
    -DOPENSSL_CRYPTO_LIBRARY="$toolchain_install_path/lib/libcrypto.a" \
    -DOPENSSL_SSL_LIBRARY="$toolchain_install_path/lib/libssl.a" \
    -DOPENSSL_USE_STATIC_LIBS=TRUE \
    -DCMAKE_CXX_FLAGS="-DSSL_get_peer_certificate=SSL_get1_peer_certificate -gline-tables-only" \
    $folder

cmake --build . -j$build_workers --target install
