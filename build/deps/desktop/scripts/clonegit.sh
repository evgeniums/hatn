if [ -n "$git_ref" ]; then
    # Pinned: $git_ref is a tag or a commit. Check the folder out at exactly that ref, whether it
    # is cloned now or was cloned before at another version (a plain pull would keep the old one).
    # Local edits (patches applied by the lib script) are discarded, so the lib script must
    # re-apply them after this. A ref that does not exist fails the fetch.
    if [ ! -d "$folder/.git" ]; then
        mkdir -p $folder
        git -C $folder init -q
        git -C $folder remote add origin $repo_path
    fi
    echo "Checking out $repo_path at $git_ref"
    git -C $folder fetch -q --depth 1 origin "$git_ref"
    git -C $folder checkout -q -f --detach FETCH_HEAD
    git -C $folder submodule update -q --init --recursive
elif [ -d "$folder" ]; then
    echo  $folder already exists, just pull
    cd $folder
    git pull --recurse-submodules
    cd -
else
    cd $src_dir
    git clone --recurse-submodules $git_extra_args $repo_path
    cd -
fi

export lib_build_dir=$build_dir/$lib_name
if [ -d "$lib_build_dir" ]; then
    rm -rf $lib_build_dir
fi
mkdir -p $lib_build_dir

