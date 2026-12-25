#!/bin/sh
# Build CongOS with the containerised toolchain. Usage: ./build.sh [make args]
cd "$(dirname "$0")" && mkdir -p build
docker image inspect congos-toolchain >/dev/null 2>&1 || docker build -t congos-toolchain -f docker/toolchain.Dockerfile docker
exec docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/src" congos-toolchain make -j"$(nproc)" "$@"
