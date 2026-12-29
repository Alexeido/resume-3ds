#!/bin/sh
# Builds everything in Docker. Output: build/Resume.cia and build/Resume.3dsx
set -e
cd "$(dirname "$0")"
image=3ds-save-sync-build:2
docker image inspect $image >/dev/null 2>&1 || docker build -t $image docker
exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/work" $image make -j4 "$@"
