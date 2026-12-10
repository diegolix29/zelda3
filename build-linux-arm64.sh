#!/usr/bin/env bash
# Builds the Linux aarch64 (ARM64) zelda3 in an arm64 Debian container.
# Requirements: Docker, with qemu-user-static/binfmt when the host is not
# ARM64, and the US ROM named zelda3.sfc in this folder.
# The result is ./zelda3 (aarch64) and zelda3_assets.dat, made from your ROM.
set -euo pipefail
cd "$(dirname "$0")"
if [ ! -f zelda3.sfc ]; then
  echo "zelda3.sfc is missing: put your US ROM here (see BUILDING.md)" >&2
  exit 1
fi
# The Dockerfile copies nothing: no build context, so the ROM never enters the image
docker build --platform linux/arm64 -t zelda3-arm64-build - < Dockerfile.arm64
# objects of another build are removed first; CFLAGS from the environment:
# the Makefile adds -I . and the SDL flags to them
docker run --rm --platform linux/arm64 --user "$(id -u):$(id -g)" \
  -v "$PWD:/work" -w /work zelda3-arm64-build \
  bash -c 'make clean_obj && CFLAGS="-O2 -Wno-error" make -j"$(nproc)"'
echo "Done: ./zelda3 (aarch64)"
