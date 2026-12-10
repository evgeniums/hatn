export lib_name=lz4

export folder=$src_dir/$lib_name
export repo_path=https://github.com/lz4/$lib_name

export git_ref=v$lz4_version
source $scripts_root/scripts/clonegit.sh
unset git_ref

cd $folder

$make_tool clean
$make_tool prefix=$root_dir uninstall
$make_tool prefix=$root_dir -j$build_workers install
