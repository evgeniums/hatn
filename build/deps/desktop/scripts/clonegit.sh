if [ -n "$git_ref" ]; then
    # Pinned: $git_ref is a tag or a commit. Check the folder out at exactly that ref, whether it
    # is cloned now or was cloned before at another version (a plain pull would keep the old one).
    # Local edits (patches applied by the lib script) are discarded, so the lib script must
    # re-apply them after this. A ref that does not exist fails the fetch.
    # $git_submodule_args (optional) is passed to the submodule update, e.g. "--depth 1".
    #
    # A folder already at $git_ref is not fetched again: the commit the ref names is known locally
    # when the ref is a full commit id, a local tag, or the ref recorded by the last checkout here
    # (git config hatn.pinnedref / hatn.pinnedcommit). Its local edits are still discarded.
    _pinned_commit=
    if [ -d "$folder/.git" ]; then
        if [[ "$git_ref" =~ ^[0-9a-f]{40}$ ]]; then
            _pinned_commit=$git_ref
        elif [ "$(git -C $folder config --get hatn.pinnedref)" = "$git_ref" ]; then
            _pinned_commit=$(git -C $folder config --get hatn.pinnedcommit)
        else
            _pinned_commit=$(git -C $folder rev-parse -q --verify "refs/tags/$git_ref^{commit}")
        fi
    fi
    if [ -n "$_pinned_commit" ] && [ "$(git -C $folder rev-parse -q --verify HEAD)" = "$_pinned_commit" ]; then
        echo "$folder is already at $git_ref, skip fetching"
        git -C $folder checkout -q -f --detach HEAD
        git -C $folder submodule update -q --init --recursive $git_submodule_args
    else
        if [ ! -d "$folder/.git" ]; then
            mkdir -p $folder
            git -C $folder init -q
            git -C $folder remote add origin $repo_path
        fi
        echo "Checking out $repo_path at $git_ref"
        if git -C $folder fetch -q --depth 1 origin "$git_ref"; then
            git -C $folder checkout -q -f --detach FETCH_HEAD
            git -C $folder submodule update -q --init --recursive $git_submodule_args
            git -C $folder config hatn.pinnedref "$git_ref"
            git -C $folder config hatn.pinnedcommit "$(git -C $folder rev-parse HEAD)"
        else
            echo "Failed to fetch $git_ref from $repo_path"
        fi
    fi
    unset _pinned_commit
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

