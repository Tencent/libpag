#!/usr/bin/env bash

# Refresh the selected backend's local baseline cache from origin/main.
# Usage: ./update_baseline.sh [USE_OPENGL|USE_OPENGL_SWIFTSHADER|USE_METAL|USE_WEBGL|USE_WEBGPU] [--skip-images]
# Screenshot outputs and version metadata remain shared, so run backends sequentially.

set -euo pipefail
cd "$(dirname "$0")"
WORKSPACE=$(pwd)
BACKEND_ARG=""
SKIP_IMAGES=0
for arg in "$@"; do
  case "$arg" in
    --skip-images) SKIP_IMAGES=1 ;;
    USE_OPENGL|USE_OPENGL_SWIFTSHADER|USE_METAL|USE_WEBGL|USE_WEBGPU)
      if [ -n "$BACKEND_ARG" ]; then
        echo "Error: specify only one backend." >&2
        exit 1
      fi
      BACKEND_ARG="$arg"
      ;;
    -h|--help)
      echo "Usage: $0 [USE_OPENGL|USE_OPENGL_SWIFTSHADER|USE_METAL|USE_WEBGL|USE_WEBGPU] [--skip-images]"
      exit 0
      ;;
    *) echo "Error: unknown argument '$arg'." >&2; exit 1 ;;
  esac
done

case "$BACKEND_ARG" in
  USE_WEBGL|USE_WEBGPU)
    # Web lanes run through the Emscripten harness in web/test.
    export PAG_WEB_BASELINE_INVOKED=1
    SKIP_FLAG=""
    if [ "$SKIP_IMAGES" -eq 1 ]; then SKIP_FLAG="--skip-images"; fi
    WEB_BACKEND=$(echo "${BACKEND_ARG#USE_}" | tr '[:upper:]' '[:lower:]')
    exec "$WORKSPACE/web/test/update_web_baseline.sh" "$WEB_BACKEND" "$SKIP_FLAG"
    ;;
esac

CMAKE_BACKEND_ARGS=(-DPAG_USE_METAL=OFF -DPAG_USE_OPENGL=ON -DPAG_USE_SWIFTSHADER=OFF)
case "$BACKEND_ARG" in
  USE_METAL)
    CMAKE_BACKEND_ARGS=(-DPAG_USE_METAL=ON -DPAG_USE_OPENGL=OFF -DPAG_USE_SWIFTSHADER=OFF)
    BACKEND_NAME=metal
    TARGET_SUFFIX=Metal
    ;;
  USE_OPENGL_SWIFTSHADER)
    CMAKE_BACKEND_ARGS=(-DPAG_USE_METAL=OFF -DPAG_USE_OPENGL=ON -DPAG_USE_SWIFTSHADER=ON)
    BACKEND_NAME=opengl-swiftshader
    TARGET_SUFFIX=OpenGL
    ;;
  USE_OPENGL|"")
    BACKEND_NAME=opengl
    TARGET_SUFFIX=OpenGL
    ;;
esac

git fetch origin main
MAIN_COMMIT=$(git rev-parse --verify 'origin/main^{commit}')
MAIN_VERSION=$(git show "$MAIN_COMMIT:test/baseline/version.json")

ReadBuildToolchain() {
  local directory="$1" compiler_file="" candidate compiler version simulate config
  for candidate in "$directory"/CMakeFiles/*/CMakeCXXCompiler.cmake; do
    [ -f "$candidate" ] || continue
    if [ -n "$compiler_file" ]; then
      echo "Error: ambiguous CMake compiler metadata in '$directory'." >&2
      return 1
    fi
    compiler_file="$candidate"
  done
  if [ -z "$compiler_file" ]; then
    echo "Error: missing CMake compiler metadata in '$directory'." >&2
    return 1
  fi
  compiler=$(awk -F '"' '$1 == "set(CMAKE_CXX_COMPILER_ID " { print $2; exit }' "$compiler_file")
  version=$(awk -F '"' '$1 == "set(CMAKE_CXX_COMPILER_VERSION " { print $2; exit }' "$compiler_file")
  simulate=$(awk -F '"' '$1 == "set(CMAKE_CXX_SIMULATE_ID " { print $2; exit }' "$compiler_file")
  config=$(awk -F '=' '$1 == "CMAKE_BUILD_TYPE:STRING" { sub(/\r$/, "", $2); print $2; exit }' \
    "$directory/CMakeCache.txt")
  if [ -z "$compiler" ] || [ -z "$version" ] || [ "$config" != Debug ]; then
    echo "Error: cannot verify the Debug toolchain in '$directory'." >&2
    return 1
  fi
  if [ "$simulate" = MSVC ] && [[ "$compiler" == *Clang* ]]; then
    compiler=clang-cl
  fi
  printf '%s %s %s\n' "$compiler" "$version" "$config"
}

ProbeToolchain() {
  local directory toolchain
  directory=$(mktemp -d "$WORKSPACE/build-toolchain-probe.XXXXXX") || return 1
  if ! cmake -S "$WORKSPACE" -B "$directory" -DPAG_TOOLCHAIN_ONLY=ON \
      -DCMAKE_BUILD_TYPE=Debug >&2; then
    rm -rf "$directory"
    return 1
  fi
  if ! toolchain=$(ReadBuildToolchain "$directory"); then
    rm -rf "$directory"
    return 1
  fi
  rm -rf "$directory"
  printf '%s\n' "$toolchain"
}

MarkerMatches() {
  [ -s "$1" ] && awk -v expected="$2" \
    '{ sub(/\r$/, ""); if ($0 != expected) bad = 1 } END { exit (NR != 1 || bad) }' "$1"
}

CacheMatches() {
  [ -s "$1/version.json" ] && [ -s "$1/md5.json" ] &&
    MarkerMatches "$1/toolchain.txt" "$2" && [ "$(cat "$1/version.json")" = "$3" ] &&
    node "$WORKSPACE/test/baseline-cache.js" "$1" >/dev/null 2>&1
}

# Detect only compiler metadata before a cache hit. No dependency installation, depsync or full
# libpag configuration is needed when compiler type/version, build type and ledger already match.
# A fresh probe observes the selected compiler without binding the cache to its installation path.
CACHE_DIR="$WORKSPACE/test/baseline/.cache/$BACKEND_NAME"
EXPECTED_TOOLCHAIN=""
if command -v cmake >/dev/null 2>&1; then
  EXPECTED_TOOLCHAIN=$(ProbeToolchain)
fi
if [ -n "$EXPECTED_TOOLCHAIN" ] && CacheMatches "$CACHE_DIR" "$EXPECTED_TOOLCHAIN" "$MAIN_VERSION"; then
  echo "Baseline cache for '$BACKEND_NAME' is up to date for '$EXPECTED_TOOLCHAIN'."
  exit 0
fi
if [ ! -s "$WORKSPACE/test/baseline-cache.js" ]; then
  echo "Error: missing native baseline cache validator." >&2
  exit 1
fi
BUILD_DIR="$WORKSPACE/build-update-baseline"
rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR"
# Keep the caller's validator available when refreshing a main revision that predates it.
CACHE_VALIDATOR="$BUILD_DIR/baseline-cache.js"
cp "$WORKSPACE/test/baseline-cache.js" "$CACHE_VALIDATOR"
CMAKE_IMAGE_ARGS=(-DPAG_SKIP_GENERATE_BASELINE_IMAGES=OFF)
if [ "$SKIP_IMAGES" -eq 1 ]; then
  CMAKE_IMAGE_ARGS=(-DPAG_SKIP_GENERATE_BASELINE_IMAGES=ON)
fi
CURRENT_BRANCH=$(git rev-parse --abbrev-ref HEAD)
CURRENT_COMMIT=$(git rev-parse HEAD)
STASH_BEFORE=$(git rev-parse --verify -q refs/stash || true)
STASH_CREATED=0
WORKSPACE_RESTORED=0

RestoreWorkspace() {
  if [ "$WORKSPACE_RESTORED" -eq 1 ]; then
    return 0
  fi
  cd "$WORKSPACE"
  if [ "$CURRENT_BRANCH" = HEAD ]; then
    git checkout "$CURRENT_COMMIT" --quiet || return 1
  else
    git switch "$CURRENT_BRANCH" --quiet || return 1
  fi
  if [ "$STASH_CREATED" -eq 1 ]; then
    git stash pop --index --quiet || return 1
    STASH_CREATED=0
  fi
  WORKSPACE_RESTORED=1
}

RestoreOnExit() {
  local status=$?
  trap - EXIT
  if ! RestoreWorkspace; then
    echo "Error: could not restore the original workspace. Keep the stash for recovery." >&2
    exit 1
  fi
  exit "$status"
}

trap RestoreOnExit EXIT
git stash push --include-untracked --quiet
STASH_AFTER=$(git rev-parse --verify -q refs/stash || true)
if [ "$STASH_BEFORE" != "$STASH_AFTER" ]; then
  STASH_CREATED=1
fi
git switch --detach "$MAIN_COMMIT" --quiet
./install_tools.sh
depsync

cmake -S "$WORKSPACE" -B "$BUILD_DIR" "${CMAKE_BACKEND_ARGS[@]}" "${CMAKE_IMAGE_ARGS[@]}" \
      -DPAG_BUILD_TESTS=ON -DPAG_SKIP_BASELINE_CHECK=ON -DCMAKE_BUILD_TYPE=Debug
GENERATED_TOOLCHAIN=$(ReadBuildToolchain "$BUILD_DIR")
if [ -n "$EXPECTED_TOOLCHAIN" ] && [ "$GENERATED_TOOLCHAIN" != "$EXPECTED_TOOLCHAIN" ]; then
  echo "Error: main selected '$GENERATED_TOOLCHAIN' instead of '$EXPECTED_TOOLCHAIN'." >&2
  exit 1
fi
BASELINE_TARGET="UpdateBaseline_$TARGET_SUFFIX"
GENERATED_CACHE_DIR="$CACHE_DIR"
TARGET_LIST="$BUILD_DIR/CMakeFiles/TargetDirectories.txt"
if ! grep -Fxq "$BUILD_DIR/CMakeFiles/$BASELINE_TARGET.dir" "$TARGET_LIST"; then
  if [ "$TARGET_SUFFIX" = OpenGL ] &&
     grep -Fxq "$BUILD_DIR/CMakeFiles/UpdateBaseline.dir" "$TARGET_LIST"; then
    BASELINE_TARGET=UpdateBaseline
    GENERATED_CACHE_DIR="$WORKSPACE/test/baseline/.cache"
    echo "Using the legacy OpenGL baseline target on main."
  else
    echo "Error: main does not provide $BASELINE_TARGET." >&2
    exit 1
  fi
fi

cmake --build "$BUILD_DIR" --target "$BASELINE_TARGET" -- -j 12
# The script can refresh a main revision whose binary predates marker publication. Invalidate
# provenance first and publish it only after this verified build completes and its files agree.
rm -f "$GENERATED_CACHE_DIR/toolchain.txt" "$GENERATED_CACHE_DIR/md5.json"
if ! "$BUILD_DIR/$BASELINE_TARGET"; then
  mkdir -p "$WORKSPACE/result"
  if [ -d "$WORKSPACE/test/out" ]; then
    cp -R "$WORKSPACE/test/out" "$WORKSPACE/result/"
  fi
  echo "Baseline cache refresh for '$BACKEND_NAME' failed." >&2
  exit 1
fi
if ! node "$CACHE_VALIDATOR" "$GENERATED_CACHE_DIR"; then
  rm -f "$GENERATED_CACHE_DIR/toolchain.txt"
  echo "Error: $BASELINE_TARGET produced an invalid baseline cache." >&2
  exit 1
fi
if [ ! -s "$GENERATED_CACHE_DIR/md5.json" ] ||
   [ ! -s "$GENERATED_CACHE_DIR/HEAD" ] ||
   ! cmp -s "$WORKSPACE/test/baseline/version.json" "$GENERATED_CACHE_DIR/version.json"; then
  echo "Error: $BASELINE_TARGET did not produce a complete baseline cache." >&2
  exit 1
fi
if [ -e "$GENERATED_CACHE_DIR/toolchain.txt" ] &&
   ! MarkerMatches "$GENERATED_CACHE_DIR/toolchain.txt" "$GENERATED_TOOLCHAIN"; then
  rm -f "$GENERATED_CACHE_DIR/toolchain.txt"
  echo "Error: $BASELINE_TARGET produced incompatible toolchain metadata." >&2
  exit 1
fi
if [ ! -e "$GENERATED_CACHE_DIR/toolchain.txt" ]; then
  printf '%s\n' "$GENERATED_TOOLCHAIN" > "$GENERATED_CACHE_DIR/toolchain.txt.tmp"
  mv -f "$GENERATED_CACHE_DIR/toolchain.txt.tmp" "$GENERATED_CACHE_DIR/toolchain.txt"
fi
if ! MarkerMatches "$GENERATED_CACHE_DIR/toolchain.txt" "$GENERATED_TOOLCHAIN"; then
  echo "Error: $BASELINE_TARGET did not publish a complete toolchain marker." >&2
  exit 1
fi
if [ "$GENERATED_CACHE_DIR" != "$CACHE_DIR" ]; then
  mkdir -p "$CACHE_DIR"
  rm -f "$CACHE_DIR/toolchain.txt"
  for name in version.json md5.json HEAD toolchain.txt; do
    cp "$GENERATED_CACHE_DIR/$name" "$CACHE_DIR/$name.tmp"
    mv -f "$CACHE_DIR/$name.tmp" "$CACHE_DIR/$name"
  done
  if ! node "$CACHE_VALIDATOR" "$CACHE_DIR"; then
    rm -f "$CACHE_DIR/toolchain.txt"
    echo "Error: importing the legacy OpenGL cache produced an invalid baseline cache." >&2
    exit 1
  fi
  echo "Imported the legacy OpenGL cache into '$BACKEND_NAME'."
fi
RestoreWorkspace
depsync
rm -rf "$BUILD_DIR"
echo "Baseline cache for '$BACKEND_NAME' refreshed successfully."
