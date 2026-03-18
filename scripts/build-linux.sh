#!/usr/bin/env bash

set -euo pipefail

usage() {
    cat <<'EOF'
Build, test, and/or package SDLPopMod for Linux.

Usage:
  ./scripts/build-linux.sh [test] [clean] [rebuild] [dist] [options]

Modes:
  test      Run CTest after building
  clean     Wipe the build output before configuring
  rebuild   Shorthand for "clean test"
    dist      Create a release archive after building

Options:
    --dist-dir PATH               Archive output directory relative to repo root
                                                                Default: dist
  --sdlpopmod-build-dir PATH    SDLPopMod build directory relative to repo root
                                Default: build/default for Debug, build/release for Release
  --prince-dir PATH             Integrated SDLPoP checkout root relative to repo root
                                Default: build/integrated-sdlpop/SDLPoP
  --configuration VALUE         Debug or Release
                                Default: Debug
  --skip-patch                  Skip applying SDLPoP patches before building prince
  -h, --help                    Show this help text

Examples:
  ./scripts/build-linux.sh
  ./scripts/build-linux.sh test
  ./scripts/build-linux.sh rebuild dist
  ./scripts/build-linux.sh dist --configuration Release --dist-dir dist-release
EOF
}

log_section() {
    printf '\n=== %s ===\n' "$1"
}

die() {
    printf 'error: %s\n' "$1" >&2
    exit 1
}

require_command() {
    command -v "$1" >/dev/null 2>&1 || die "Required command not found: $1"
}

realpath_safe() {
    realpath -m "$1"
}

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(realpath_safe "$script_dir/..")"

run_tests=false
do_clean=false
make_dist=false
skip_patch=false
configuration="Debug"
dist_dir_rel="dist"
sdlpopmod_build_dir_rel=""
prince_dir_rel="build/integrated-sdlpop/SDLPoP"

while (($# > 0)); do
    case "$1" in
        test)
            run_tests=true
            ;;
        clean)
            do_clean=true
            ;;
        rebuild)
            do_clean=true
            run_tests=true
            ;;
        dist)
            make_dist=true
            ;;
        --dist-dir)
            [[ $# -ge 2 ]] || die "Missing value for --dist-dir"
            dist_dir_rel="$2"
            shift
            ;;
        --sdlpopmod-build-dir)
            [[ $# -ge 2 ]] || die "Missing value for --sdlpopmod-build-dir"
            sdlpopmod_build_dir_rel="$2"
            shift
            ;;
        --prince-dir)
            [[ $# -ge 2 ]] || die "Missing value for --prince-dir"
            prince_dir_rel="$2"
            shift
            ;;
        --configuration)
            [[ $# -ge 2 ]] || die "Missing value for --configuration"
            configuration="$2"
            shift
            ;;
        --skip-patch)
            skip_patch=true
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            die "Unknown argument: $1"
            ;;
    esac
    shift
done

case "$configuration" in
    Debug|Release)
        ;;
    *)
        die "Configuration must be Debug or Release"
        ;;
esac

if [[ -z "$sdlpopmod_build_dir_rel" ]]; then
    if [[ "$configuration" == "Release" ]]; then
        sdlpopmod_build_dir_rel="build/release"
    else
        sdlpopmod_build_dir_rel="build/default"
    fi
fi

dist_dir="$(realpath_safe "$repo_root/$dist_dir_rel")"
sdlpopmod_build_dir="$(realpath_safe "$repo_root/$sdlpopmod_build_dir_rel")"
prince_dir="$(realpath_safe "$repo_root/$prince_dir_rel")"
patch_dir="$(realpath_safe "$repo_root/sdlpop_patch")"
sdlpop_git_url='https://github.com/NagyD/SDLPoP.git'
sdlpop_git_branch='master'
sdlpopmod_build_shared='ON'
sdlpopmod_package_revision='01'

extract_version_from_file() {
    local file_path="$1"
    local pattern="$2"

    [[ -f "$file_path" ]] || return 0

    sed -nE "s/${pattern}/\\1/p" "$file_path" | head -n 1
}

get_package_version() {
    local version_text version_digits

    version_text="$(extract_version_from_file "$prince_dir/src/config.h" '^[[:space:]]*#define[[:space:]]+SDLPOP_VERSION[[:space:]]+"([^"]+)"[[:space:]]*$')"
    if [[ -z "$version_text" ]]; then
        version_text="$(extract_version_from_file "$prince_dir/src/CMakeLists.txt" '^[[:space:]]*set[[:space:]]*\([[:space:]]*SDLPoP_VERSION[[:space:]]+"([^"]+)"[[:space:]]*\)[[:space:]]*$')"
    fi
    [[ -n "$version_text" ]] || die "Could not determine SDLPoP version from $prince_dir/src/config.h or $prince_dir/src/CMakeLists.txt"

    version_digits="$(printf '%s' "$version_text" | tr -cd '0-9')"
    [[ -n "$version_digits" ]] || die "Could not normalize SDLPoP version: $version_text"

    printf '%s_%s\n' "$version_digits" "$sdlpopmod_package_revision"
}

if "$make_dist"; then
    sdlpopmod_build_shared='OFF'
fi

test_prince_patch_markers() {
    local sdlpop_src cmake_file menu_file seg000_file seg009_file

    sdlpop_src="$prince_dir/src"
    cmake_file="$sdlpop_src/CMakeLists.txt"
    menu_file="$sdlpop_src/menu.c"
    seg000_file="$sdlpop_src/seg000.c"
    seg009_file="$sdlpop_src/seg009.c"

    [[ -f "$cmake_file" ]] || return 1
    [[ -f "$menu_file" ]] || return 1
    [[ -f "$seg000_file" ]] || return 1
    [[ -f "$seg009_file" ]] || return 1

    grep -Fq 'SDLPOPMOD_SOURCE_DIR' "$cmake_file" &&
        grep -Fq 'PAUSE_MENU_CUSTOM_LEVELS' "$menu_file" &&
        grep -Fq 'sdlpopmod_on_return_to_menu();' "$seg000_file" &&
        grep -Fq 'sdlpopmod_init();' "$seg009_file"
}

apply_prince_patches() {
    local patch_name patch_path

    for patch_name in CMakeLists.patch menu.patch init.patch; do
        patch_path="$patch_dir/$patch_name"
        git -C "$prince_dir" apply --check "$patch_path" >/dev/null
        git -C "$prince_dir" apply "$patch_path"
    done
}

ensure_integrated_prince_source() {
    local prince_parent git_dir

    prince_parent="$(dirname -- "$prince_dir")"
    git_dir="$prince_dir/.git"

    mkdir -p "$prince_parent"

    if [[ ! -d "$prince_dir" ]]; then
        printf 'Cloning SDLPoP from %s ...\n' "$sdlpop_git_url"
        git clone --branch "$sdlpop_git_branch" --depth 1 "$sdlpop_git_url" "$prince_dir"
        return
    fi

    [[ -d "$git_dir" ]] || die "PrinceDir exists but is not a git checkout: $prince_dir"

    printf 'Refreshing SDLPoP checkout ...\n'
    git -C "$prince_dir" fetch --depth 1 origin "$sdlpop_git_branch"
    git -C "$prince_dir" reset --hard "origin/$sdlpop_git_branch"
    git -C "$prince_dir" clean -fd
}

build_integrated_prince() {
    local sdlpop_src build_dir sdlpopmod_source_dir prince_exe

    ensure_integrated_prince_source

    sdlpop_src="$prince_dir/src"
    build_dir="$prince_dir/build/${configuration,,}"
    sdlpopmod_source_dir="$(realpath_safe "$repo_root/src")"
    prince_exe="$prince_dir/prince"

    [[ -d "$sdlpop_src" ]] || die "Could not find SDLPoP src directory under: $prince_dir"

    if ! "$skip_patch" && ! test_prince_patch_markers; then
        apply_prince_patches
    fi

    if "$do_clean" && [[ -d "$build_dir" ]]; then
        rm -rf "$build_dir"
    fi

    if ! cmake -S "$sdlpop_src" \
        -B "$build_dir" \
        -G Ninja \
        -DCMAKE_BUILD_TYPE="$configuration" \
        -DSDLPOPMOD_SOURCE_DIR="$sdlpopmod_source_dir"; then
        if command -v pkg-config >/dev/null 2>&1 && ! pkg-config --exists SDL2_image; then
            die "Integrated SDLPoP build requires SDL2_image development files. Install SDL2_image for your distro (for example, libsdl2-image-dev on Debian/Ubuntu) or provide a CMake toolchain/package that exposes SDL2_image."
        fi
        die "Integrated prince configure failed."
    fi

    cmake --build "$build_dir"

    [[ -f "$prince_exe" ]] || die "prince not found at: $prince_exe"
}

create_dist_archive() {
    local package_version archive_base archive_name staging_root package_root

    package_version="$(get_package_version)"
    archive_base="SDLPopMod-v${package_version}-linux"
    archive_name="${archive_base}.tgz"
    staging_root="$(mktemp -d "$repo_root/.tmp-package-linux.XXXXXX")"
    package_root="$staging_root/$archive_base"

    mkdir -p "$dist_dir"
    rm -f "$dist_dir/$archive_name"
    mkdir -p "$package_root"

    printf 'SDLPopMod is embedded into prince on Linux; not packaging libSDLPopMod.so.\n'

    printf 'Copying runtime shared libraries (from sdlpopmod build) ...\n'
    copy_matching_files "$sdlpopmod_build_dir" "$package_root" \
        \( -name '*.so' -o -name '*.so.*' \) \
        ! -name 'libSDLPopMod.so' \
        ! -name 'libsqlite3.so' \
        ! -name 'libsqlite3.so.*'

    printf 'Copying prince ...\n'
    cp -a "$prince_exe" "$package_root/"

    printf 'Copying runtime shared libraries (from prince dir) ...\n'
    copy_matching_files "$prince_dir" "$package_root" \
        \( -name '*.so' -o -name '*.so.*' \) \
        ! -name 'libsqlite3.so' \
        ! -name 'libsqlite3.so.*'

    data_dir="$prince_dir/data"
    if [[ -d "$data_dir" ]]; then
        printf 'Copying data/ ...\n'
        cp -a "$data_dir" "$package_root/"
    else
        printf 'warning: data/ not found at %s - game will not run without game assets.\n' "$data_dir" >&2
    fi

    ini_file="$prince_dir/SDLPoP.ini"
    if [[ -f "$ini_file" ]]; then
        printf 'Copying SDLPoP.ini ...\n'
        cp -a "$ini_file" "$package_root/"
    else
        printf 'warning: SDLPoP.ini not found at %s\n' "$prince_dir" >&2
    fi

    mkdir -p "$package_root/replays"

    printf 'Creating archive %s ...\n' "$dist_dir/$archive_name"
    tar -C "$staging_root" -czf "$dist_dir/$archive_name" "$archive_base"
    rm -rf "$staging_root"

    printf '\nRelease archive ready: %s\n' "$dist_dir/$archive_name"
}

copy_matching_files() {
    local source_dir destination_dir
    source_dir="$1"
    destination_dir="$2"
    shift 2
    [[ -d "$source_dir" ]] || return 0

    while IFS= read -r -d '' file_path; do
        cp -a "$file_path" "$destination_dir/"
    done < <(find "$source_dir" -maxdepth 1 \( -type f -o -type l \) "$@" -print0)
}

require_command realpath
require_command git
require_command cmake
require_command ninja
require_command tar
if "$run_tests"; then
    require_command ctest
fi

if "$do_clean" && [[ -d "$sdlpopmod_build_dir" ]]; then
    log_section "Cleaning $sdlpopmod_build_dir"
    rm -rf "$sdlpopmod_build_dir"
fi

log_section "Building sdlpopmod ($configuration)"
cmake -S "$repo_root" \
    -B "$sdlpopmod_build_dir" \
    -G Ninja \
    -DCMAKE_BUILD_TYPE="$configuration" \
    -DSDLPOPMOD_BUILD_SHARED="$sdlpopmod_build_shared"
cmake --build "$sdlpopmod_build_dir"

if "$make_dist"; then
    rm -f "$sdlpopmod_build_dir"/libSDLPopMod.so "$sdlpopmod_build_dir"/libSDLPopMod.so.*
fi

printf '\nBuild completed successfully.\n'

if "$run_tests"; then
    log_section "Running tests"
    ctest --test-dir "$sdlpopmod_build_dir" --output-on-failure
    printf 'Tests completed successfully.\n'
fi

if ! "$make_dist"; then
    exit 0
fi

log_section "Building integrated prince"
build_integrated_prince

prince_exe="$prince_dir/prince"

[[ -f "$prince_exe" ]] || die "prince not found at: $prince_exe"

log_section "Creating release archive"
if "$do_clean" && [[ -d "$dist_dir" ]]; then
    printf 'Cleaning existing archive output directory: %s\n' "$dist_dir"
    rm -rf "$dist_dir"
fi
create_dist_archive