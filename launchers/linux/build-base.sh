#!/bin/bash
# Build (and optionally push) the S2Arm Linux build base image.
#
#   launchers/linux/build-base.sh                 # build local image
#   S2A_LINUX_BUILD_IMAGE=stevenvww/s2arm-linux-build-public:alma9-dotnet10.0.404-rust1.99.1 \
#     PUSH=1 launchers/linux/build-base.sh        # build + docker push (docker login first)
#
# The linux-appimage workflow uses the image through the repository variable
# S2A_LINUX_BUILD_IMAGE; when it is unset the workflow falls back to
# almalinux:9 and installs the toolchain every run.
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
IMAGE=${S2A_LINUX_BUILD_IMAGE:-s2arm-linux-build:alma9-dotnet10.0.404-rust1.99.1}
MIRROR=${S2A_DNF_MIRROR:-https://repo.almalinux.org/almalinux/}
EPEL=${S2A_EPEL_MIRROR:-https://mirrors.aliyun.com/epel/}
DOTNET=${S2A_DOTNET_VERSION:-10.0.404}
RUST=${S2A_RUST_VERSION:-1.99.1}

say() { echo "[build-base] $*"; }
say "镜像 $IMAGE（DNF $MIRROR / EPEL $EPEL / .NET $DOTNET / Rust $RUST）"
# Dockerfile 不 COPY 仓库文件；用空 context，避免把 build/（几十 GB）发给 daemon。
CTX=$(mktemp -d "${TMPDIR:-/tmp}/s2arm-build-base.XXXXXX")
trap 'rm -rf "$CTX"' EXIT
docker build -f "$ROOT/launchers/linux/build-base.Dockerfile" \
    --build-arg "DNF_MIRROR=$MIRROR" \
    --build-arg "EPEL_MIRROR=$EPEL" \
    --build-arg "DOTNET_VERSION=$DOTNET" \
    --build-arg "RUST_VERSION=$RUST" \
    -t "$IMAGE" "$CTX"
if [ "${PUSH:-0}" = "1" ]; then
    say "推送 $IMAGE"
    docker push "$IMAGE"
else
    say "未推送；要放到 Docker Hub：docker login 后 PUSH=1 重跑，或 docker push $IMAGE"
fi
