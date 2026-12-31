#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/out"
mkdir -p "${OUT_DIR}"

TARGETS=(
  android13-5.15
  android14-5.15
  android14-6.1
  android15-6.1
  android15-6.6
  android16-6.6
  android16-6.12
  android17-6.12
  android17-6.18
  android18-6.18
  android18-7.3
)

for target in "${TARGETS[@]}"; do
  echo "=== Building ${target} ==="
  dddk pull --target "${target}"
  dddk clean --target "${target}" --module "${ROOT_DIR}/driver" || true
  dddk build --target "${target}" --module "${ROOT_DIR}/driver" -- -j"$(nproc)"
  mkdir -p "${OUT_DIR}/${target}"
  cp "${ROOT_DIR}/driver/mydriver.ko" "${OUT_DIR}/${target}/mydriver.ko"
  modinfo "${OUT_DIR}/${target}/mydriver.ko" || true
done
