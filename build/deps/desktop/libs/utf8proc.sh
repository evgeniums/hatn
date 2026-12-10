export lib_name=utf8proc

export folder=$src_dir/$lib_name
export repo_path=https://github.com/JuliaStrings/$lib_name

export git_ref=v$utf8proc_version
source $scripts_root/scripts/clonegit.sh
unset git_ref

cd $lib_build_dir

cmake -DCMAKE_INSTALL_PREFIX=$root_dir \
        -DCMAKE_PREFIX_PATH=$root_dir \
        $folder

$make_tool install -j $build_workers install
