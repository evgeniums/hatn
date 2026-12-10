export lib_name=utf8proc

export folder=$src_dir/$lib_name
export repo_path=https://github.com/JuliaStrings/$lib_name

export build_dir=$toolchain_build_path
export git_ref=v$utf8proc_version
source $scripts_root/../desktop/scripts/clonegit.sh
unset git_ref

cd $lib_build_dir

export CXXFLAGS=-fPIC

toolchain_name=$toolchain-linux-android-clang$toolchain_version
if [ "$toolchain" = "arm-linux-androideabi" ];
then
    toolchain_name=$toolchain-clang$toolchain_version
fi

echo "Android platform is $platform, toolchain $toolchain_name"

cmake -G "Unix Makefiles" \
	    -DCMAKE_BUILD_TYPE=Release \
	    -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake \
	    -DANDROID_TOOLCHAIN_NAME=$toolchain_name \
	    -DANDROID_PLATFORM=$platform \
	    -DCMAKE_INSTALL_PREFIX=$toolchain_install_path \
	    -DREGISTER_INSTALL_PREFIX=0 \
	    $folder

make -j$build_workers install
unset CXXFLAGS
