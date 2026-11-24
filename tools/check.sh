#!/usr/bin/env bash
# Local verification of CyEIP on Linux and macOS: configure, build, test,
# module isolation, install + find_package. No hosted CI is used for this
# project: run this script before every commit.
#
#   tools/check.sh                       # default preset for this OS, Debug
#   tools/check.sh -p linux-gcc -c Release
#   tools/check.sh -p linux-asan --skip-isolation
#   tools/check.sh -j 1                  # one compile/link at a time (small machines, 4 GB of RAM)
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
modules=(Core Std Net Peer Host OpenAI Cli)

preset=""
config=Debug
skip_isolation=0
skip_package=0
clean=0
jobs=""

usage() {
    echo "usage: tools/check.sh [-p preset] [-c Debug|Release] [-j jobs] [--skip-isolation] [--skip-package] [--clean]"
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        -p|--preset) preset="$2"; shift 2 ;;
        -c|--config) config="$2"; shift 2 ;;
        -j|--jobs) jobs="$2"; shift 2 ;;
        --skip-isolation) skip_isolation=1; shift ;;
        --skip-package) skip_package=1; shift ;;
        --clean) clean=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) usage >&2; exit 1 ;;
    esac
done
case "$config" in Debug|Release) ;; *) echo "config must be Debug or Release" >&2; exit 1 ;; esac
if [[ -z "$preset" ]]; then
    case "$(uname -s)" in
        Linux) preset=linux-clang ;;
        Darwin) preset=macos-clang ;;
        *) echo "Unsupported system $(uname -s): on Windows use tools/check.ps1" >&2; exit 1 ;;
    esac
fi

step() { printf '\n\033[36m==> %s\033[0m\n' "$1"; }
need() { command -v "$1" >/dev/null 2>&1 || { echo "$1 not found. $2" >&2; exit 1; }; }

need cmake "Install CMake 3.25 or newer."
need ninja "Install Ninja (ninja-build)."
case "$preset" in
    *-gcc) compiler=g++ ;;
    *) compiler=clang++ ;;
esac
need "$compiler" "Install it or choose another preset with -p."

started=$(date +%s)
build="$root/build/$preset"
lower_config=$(echo "$config" | tr '[:upper:]' '[:lower:]')
build_preset="$preset-$lower_config"
[[ -z "$jobs" ]] && jobs=$( (command -v nproc >/dev/null && nproc) || sysctl -n hw.ncpu 2>/dev/null || echo 4)
case "$jobs" in ''|*[!0-9]*|0) echo "jobs must be a positive number" >&2; exit 1 ;; esac
[[ $clean -eq 1 ]] && rm -rf "$build"

step "Configure ($preset)"
cmake --preset "$preset" -DCYEIP_WARNINGS_AS_ERRORS=ON
step "Build ($build_preset)"
cmake --build --preset "$build_preset" --parallel "$jobs"
step "Test ($build_preset)"
ctest --preset "$build_preset"

if [[ $skip_isolation -eq 0 ]]; then
    for module in "${modules[@]}"; do
        step "Module isolation: $module"
        dir="$root/build/isolation/$preset/$module"
        cmake --preset "$preset" -B "$dir" -DCYEIP_MODULES="$module" \
            -DCYEIP_BUILD_RELAY=OFF -DCYEIP_BUILD_EXAMPLES=OFF -DCYEIP_WARNINGS_AS_ERRORS=ON
        cmake --build "$dir" --config "$config" --parallel "$jobs"
        ctest --test-dir "$dir" -C "$config" --output-on-failure --no-tests=error
    done
fi

if [[ $skip_package -eq 0 ]]; then
    step "Install + find_package consumer"
    prefix="$root/build/install/$preset"
    rm -rf "$prefix"
    cmake --install "$build" --config "$config" --prefix "$prefix"
    consumer="$root/build/package/$preset"
    rm -rf "$consumer" # a fresh configure, so that the toolchain file is always applied
    # The installed package finds its dependencies (reflect-cpp, OpenSSL, Boost) in the
    # vcpkg tree the library was built with.
    vcpkg_args=()
    if [[ -n "${VCPKG_ROOT:-}" ]]; then
        vcpkg_args=(-DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
            -DVCPKG_INSTALLED_DIR="$root/build/vcpkg_installed" -DVCPKG_MANIFEST_MODE=OFF)
    fi
    cmake -S "$root/tests/package" -B "$consumer" -G Ninja -DCMAKE_BUILD_TYPE="$config" \
        -DCMAKE_CXX_COMPILER="$compiler" -DCMAKE_PREFIX_PATH="$prefix" ${vcpkg_args[@]+"${vcpkg_args[@]}"} # bash 3.2 (macOS): empty array under set -u
    cmake --build "$consumer"
    "$consumer/package_check"
fi

printf '\n\033[32mAll checks passed (%s, %s, %ss).\033[0m\n' "$preset" "$config" "$(( $(date +%s) - started ))"
