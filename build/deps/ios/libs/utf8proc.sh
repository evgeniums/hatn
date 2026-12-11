export lib_name=utf8proc

export folder=$src_dir/$lib_name
export repo_path=https://github.com/JuliaStrings/$lib_name

export git_ref=v$utf8proc_version
source $scripts_root/../desktop/scripts/clonegit.sh
unset git_ref

cd $lib_build_dir

export CXXFLAGS=-fPIC

cmake -G "Unix Makefiles" \
	    -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_TOOLCHAIN_FILE=$IOS_CMAKE \
            -DDEPLOYMENT_TARGET=$min_ios_version \
            -DARCHS=$arch \
            -DENABLE_BITCODE=$enable_bitcode \
            -DENABLE_VISIBILITY=$enable_visibility \
            -DENABLE_ARC=0 \
            -DPLATFORM=$ios_platform \
            -DCMAKE_INSTALL_PREFIX=$install_dir \
	    -DREGISTER_INSTALL_PREFIX=0 \
	    $folder

make -j$build_workers install
unset CXXFLAGS
