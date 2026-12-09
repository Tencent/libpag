#!/bin/bash
#
#  Tencent is pleased to support the open source community by making libpag available.
#
#  Copyright (C) 2026 Tencent. All rights reserved.
#
#  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
#  except in compliance with the License. You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
#  unless required by applicable law or agreed to in writing, software distributed under the
#  license is distributed on an "as is" basis, without warranties or conditions of any kind,
#  either express or implied. see the license for the specific language governing permissions
#  and limitations under the license.
#

# Builds libpag.xcframework next to this script, so that Package.swift can point its binaryTarget
# at a local path while developing. The device and the simulator framework are built one after the
# other, because both of them are generated into the same ios/PAG directory.
#
# Usage: ios/PAGXSwiftUI/build_xcframework.sh [-Dcmake_variable=value]...
#
# Extra -D arguments are passed to CMake. -DPAG_USE_METAL=ON and -DPAG_BUILD_PAGX=ON are always
# passed, because the Swift package needs the PAGX runtime and Metal is the GPU backend on iOS.

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
PROJECT_DIR="${REPO_DIR}/ios/PAG"
FRAMEWORK_NAME="libpag.framework"
OUTPUT_PATH="${SCRIPT_DIR}/libpag.xcframework"
STAGING_DIR="${SCRIPT_DIR}/.xcframework-staging"
CONFIGURATION="${CONFIGURATION:-Release}"

CMAKE_ARGS=("-DPAG_USE_METAL=ON" "-DPAG_BUILD_PAGX=ON")
for arg in "$@"; do
  case "${arg}" in
  -D*) CMAKE_ARGS+=("${arg}") ;;
  *)
    echo "Unknown argument: ${arg}" >&2
    echo "Usage: $0 [-Dcmake_variable=value]..." >&2
    exit 1
    ;;
  esac
done

# Builds the framework for one platform and copies it out, so that the next platform can be
# generated into the same project directory without overwriting it.
build_platform() {
  local platform="$1"
  local gen_script="${REPO_DIR}/ios/gen_${platform}"
  echo "==> Generating the ${platform} project"
  node "${gen_script}" "${CMAKE_ARGS[@]}"

  echo "==> Building ${platform} (${CONFIGURATION})"
  xcodebuild -project "${PROJECT_DIR}/PAG.xcodeproj" \
    -target pag \
    -configuration "${CONFIGURATION}" \
    CODE_SIGNING_ALLOWED=NO \
    build

  local build_dir
  build_dir="$(xcodebuild -project "${PROJECT_DIR}/PAG.xcodeproj" \
    -target pag \
    -configuration "${CONFIGURATION}" \
    -showBuildSettings 2>/dev/null |
    awk -F' = ' '/ TARGET_BUILD_DIR = /{print $2; exit}')"
  if [ -z "${build_dir}" ] || [ ! -d "${build_dir}/${FRAMEWORK_NAME}" ]; then
    echo "The ${platform} framework was not found in '${build_dir}'." >&2
    exit 1
  fi
  rm -rf "${STAGING_DIR}/${platform}"
  mkdir -p "${STAGING_DIR}/${platform}"
  cp -R "${build_dir}/${FRAMEWORK_NAME}" "${STAGING_DIR}/${platform}/"
  echo "==> Staged ${STAGING_DIR}/${platform}/${FRAMEWORK_NAME}"
}

rm -rf "${STAGING_DIR}"
build_platform ios
build_platform simulator

echo "==> Merging into ${OUTPUT_PATH}"
rm -rf "${OUTPUT_PATH}"
xcodebuild -create-xcframework \
  -framework "${STAGING_DIR}/ios/${FRAMEWORK_NAME}" \
  -framework "${STAGING_DIR}/simulator/${FRAMEWORK_NAME}" \
  -output "${OUTPUT_PATH}"
rm -rf "${STAGING_DIR}"

echo "==> Built ${OUTPUT_PATH}"
