SET oldpwd=%cd%
IF DEFINED GIT_REF GOTO clonegit_pinned
IF EXIST %folder% (
    ECHO  %folder% already exists, just pull
    cd %folder%
    git pull --recurse-submodules
    cd %oldpwd%
) else (
    cd %SRC%
    git clone --recurse-submodules %repo_path%
    cd %oldpwd%
    IF %errorlevel% NEQ 0 (
        ECHO Failed to clone repository
        EXIT /b %errorlevel%
    )
)
GOTO clonegit_build_dir

REM Pinned: GIT_REF is a tag or a commit. Check the folder out at exactly that ref, whether it is
REM cloned now or was cloned before at another version (a plain pull would keep the old one). Local
REM edits (patches applied by the lib script) are discarded, so the lib script must re-apply them
REM after this. Exits with an error if the ref cannot be fetched or checked out.
:clonegit_pinned
IF NOT EXIST %folder%\.git (
    mkdir %folder%
    git -C %folder% init -q
    git -C %folder% remote add origin %repo_path%
)
ECHO Checking out %repo_path% at %GIT_REF%
git -C %folder% fetch -q --depth 1 origin %GIT_REF%
IF %errorlevel% NEQ 0 (
    ECHO Failed to fetch %GIT_REF% from %repo_path%
    EXIT /b 1
)
git -C %folder% checkout -q -f --detach FETCH_HEAD
IF %errorlevel% NEQ 0 (
    ECHO Failed to check out %GIT_REF% in %folder%
    EXIT /b 1
)
git -C %folder% submodule update -q --init --recursive

:clonegit_build_dir
SET build_dir=%BUILD_FOLDER%\%lib_name%
IF EXIST %build_dir% (
    rmdir /s /q %build_dir%
)
mkdir %build_dir%

cd %folder%
