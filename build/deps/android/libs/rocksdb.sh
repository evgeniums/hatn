export lib_name=rocksdb

export folder=$src_dir/$lib_name

export repo_path=https://github.com/facebook/$lib_name

export git_ref=v$rocksdb_version
source $scripts_root/../desktop/scripts/clonegit.sh
unset git_ref

cd $lib_build_dir

set LZ4_INCLUDE=$root_dir/include
set LZ4_LIB_RELEASE=$root_dir/lib/liblz4.a

# -gline-tables-only overrides the NDK toolchain's default -g (last flag wins): keeps the line
# tables crash-report symbolizers need while dropping the type/variable DWARF that dominates
# debug-info size. Same flag is applied in cmake/hatn/Config.cmake for Release Android builds.
export CXXFLAGS="-DOS_LINUX -fPIC -gline-tables-only"

toolchain_name=$toolchain-linux-android-clang
if [ "$toolchain" = "arm-linux-androideabi" ];
then
    toolchain_name=$toolchain-clang
else
	if [ "$toolchain" = "i686" ];
	then
	    export CXXFLAGS="-DOS_LINUX -fPIC -D__i386__ -gline-tables-only"
	fi
fi

echo "Android platform is $platform, toolchain $toolchain_name, compiler $toolchain_clangpp, folder \"$folder\""

cmake -G "Unix Makefiles" \
	    -DCMAKE_BUILD_TYPE=Release \
	    -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake \
	    -DANDROID_TOOLCHAIN_NAME=$toolchain_name \
	    -DANDROID_PLATFORM=$platform \
	    -DCMAKE_INSTALL_PREFIX=$toolchain_install_path \
	    -DWITH_TESTS=0 \
	    -DFAIL_ON_WARNINGS=0 \
	    -DWITH_GFLAGS=0 \
	    -DWITH_LZ4=1 \
	    -Dlz4_INCLUDE_DIRS=$toolchain_install_path/include \
	    -Dlz4_LIBRARIES=$toolchain_install_path/lib/liblz4.a \
	    -DROCKSDB_BUILD_SHARED=0 \
	    -DDISABLE_MARCH_NATIVE=1 \
	    -DWITH_PERF_CONTEXT=0 \
	    -DWITH_IOSTATS_CONTEXT=0 \
	    -DUSE_RTTI=1 \
	    -DCMAKE_CXX_FLAGS="$CXXFLAGS" \
	    $folder

# @todo Make patch for DDISABLE_MARCH_NATIVE

make -j$build_workers install
unset CXXFLAGS
