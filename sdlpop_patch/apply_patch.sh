#!/usr/bin/env bash
set -eu

if [ $# -ne 1 ]; then
    echo "Usage: $0 /path/to/SDLPoP" >&2
    exit 1
fi

repo_root=$1
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

cd "$repo_root"
patch -p1 < "$script_dir/CMakeLists.patch"
