#!/usr/bin/env bash
# Build separate, portable CPU/Metal payloads without altering full-build artifacts.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TARGET_ARCH="${LLAMA_MACOS_ARCH:-$(uname -m)}"
ENABLE_METAL="${LLAMA_MACOS_ENABLE_METAL:-auto}"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --arch) TARGET_ARCH="${2:?Missing architecture}"; shift 2 ;;
    --cpu-only) ENABLE_METAL=0; shift ;;
    -h|--help)
      echo 'Usage: build_macos_light_backends.sh [--arch arm64|x86_64] [--cpu-only]'
      echo 'Outputs: ${AI_FILE_SORTER_DIST_DIR:-~/projects/dist/ai-file-sorter}/macos-backend-runtime/<arch>'
      exit 0 ;;
    *) echo "Unknown option: $1" >&2; exit 1 ;;
  esac
done
case "$TARGET_ARCH" in arm64|x86_64) ;; *) echo 'Use arm64 or x86_64.' >&2; exit 1 ;; esac
if [[ "$ENABLE_METAL" == auto ]]; then
  if [[ "$TARGET_ARCH" == arm64 ]]; then ENABLE_METAL=1; else ENABLE_METAL=0; fi
fi
case "$ENABLE_METAL" in 0|1) ;; *) echo 'LLAMA_MACOS_ENABLE_METAL must be 0, 1 or auto.' >&2; exit 1 ;; esac
BUILD_JOBS="${AI_FILE_SORTER_MACOS_RUNTIME_JOBS:-4}"
[[ "$BUILD_JOBS" =~ ^[1-9][0-9]*$ ]] || { echo 'Build jobs must be positive.' >&2; exit 1; }
DIST_ROOT="${AI_FILE_SORTER_DIST_DIR:-$HOME/projects/dist/ai-file-sorter}"
RUNTIME_ROOT="$DIST_ROOT/macos-backend-runtime/$TARGET_ARCH"
SIGNING_IDENTITY="${AIFS_CODESIGN_IDENTITY:--}"
signing_args=(--signing-identity "$SIGNING_IDENTITY")
if [[ "${AIFS_HARDENED_RUNTIME:-0}" == 1 ]]; then signing_args+=(--hardened-runtime); fi
for backend in cpu metal; do
  if [[ "$backend" == metal && "$ENABLE_METAL" == 0 ]]; then continue; fi
  metal=OFF
  if [[ "$backend" == metal ]]; then metal=ON; fi
  build="$DIST_ROOT/macos-backend-build/$TARGET_ARCH/$backend"
  cmake -S "$SCRIPT_DIR/../runtime" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$TARGET_ARCH" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-26.0}" -DGGML_METAL="$metal"
  cmake --build "$build" --target aifs-chat mtmd --parallel "$BUILD_JOBS"
  stage="$(mktemp -d "$build/stage.XXXXXX")"
  rmdir "$stage"
  python3 "$SCRIPT_DIR/macos_backend_packs.py" --normalize "$build/bin" --source "$stage" \
    --arch "$TARGET_ARCH" "${signing_args[@]}"
  cp "$SCRIPT_DIR/../include/external/llama.cpp/LICENSE" "$stage/LICENSE-llama.cpp.txt"
  cp "$SCRIPT_DIR/../include/external/llama.cpp/licenses/LICENSE-jsonhpp" "$stage/LICENSE-jsonhpp.txt"
  cp "$SCRIPT_DIR/../include/external/llama.cpp/vendor/cpp-httplib/LICENSE" "$stage/LICENSE-httplib.txt"
  cp "$SCRIPT_DIR/../include/external/llama.cpp/vendor/hash/xxhash/LICENSE" "$stage/LICENSE-xxhash.txt"
  cp "$SCRIPT_DIR/../include/external/llama.cpp/vendor/hash/sha256/LICENSE" "$stage/LICENSE-sha256.txt"
  cp "$SCRIPT_DIR/../include/external/llama.cpp/vendor/hash/rotate-bits/LICENSE.md" "$stage/LICENSE-rotate-bits.txt"
  mkdir -p "$RUNTIME_ROOT/$backend"
  # Only these dedicated optional payloads are replaced; never full-build outputs.
  rm -rf "$RUNTIME_ROOT/$backend/bin"
  mv "$stage" "$RUNTIME_ROOT/$backend/bin"
done
if [[ "$ENABLE_METAL" == 0 ]]; then
  # Keep a reused CPU-only source from advertising an older Metal payload.
  rm -rf "$RUNTIME_ROOT/metal"
fi
echo "Optional macOS backends staged at $RUNTIME_ROOT"
