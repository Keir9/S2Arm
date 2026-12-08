# syntax=docker/dockerfile:1
# S2Arm Linux build base image (AlmaLinux 9 / glibc 2.34).
#
# The release binaries must be built on glibc 2.34 so they run on Ubuntu 22.04,
# Debian 12, RHEL/Alma 9, Fedora 36+ and Arch.  This image preinstalls the
# toolchain that launchers/linux/build_portable.sh would otherwise install on
# every cold container: dnf build deps, .NET 10 SDK and Rust 1.99.1.
#
# Build / push (see launchers/linux/build-base.sh):
#   docker build -f launchers/linux/build-base.Dockerfile \
#     --build-arg DNF_MIRROR=https://mirrors.aliyun.com/almalinux/ \
#     -t stevenvww/s2arm-linux-build-public:alma9-dotnet10.0.404-rust1.99.1 .
#   docker push stevenvww/s2arm-linux-build-public:alma9-dotnet10.0.404-rust1.99.1
#
# Then set the repository variable S2A_LINUX_BUILD_IMAGE to that tag; the
# linux-appimage workflow uses it (falling back to almalinux:9 when unset).
FROM almalinux:9

ARG DNF_MIRROR=https://repo.almalinux.org/almalinux/
ARG EPEL_MIRROR=https://mirrors.aliyun.com/epel/
ARG DOTNET_VERSION=10.0.404
ARG RUST_VERSION=1.99.1

# Keep the dnf metadata/cache in the image: build_portable.sh re-runs dnf
# install for the same package set, and installed packages make that a no-op.
RUN if [ -n "$DNF_MIRROR" ]; then \
      sed -i -E "s|^mirrorlist=|#mirrorlist=|; s|^# baseurl=https://repo.almalinux.org/almalinux/|baseurl=${DNF_MIRROR%/}/|" \
        /etc/yum.repos.d/almalinux-*.repo; \
    fi \
 && dnf -q makecache \
 && dnf -q install -y --setopt=install_weak_deps=False \
      python3.12 git tar xz bzip2 patch which findutils diffutils ca-certificates \
      clang clang-libs gcc gcc-c++ make cmake perl zlib-devel libicu-devel \
      krb5-devel openssl-devel pkgconf-pkg-config \
 && (dnf -q install -y ninja-build || dnf -q install -y ninja || true) \
 && dnf -q install -y epel-release \
 && sed -i -E "s|^metalink=|#metalink=|; s|^#baseurl=.*|baseurl=${EPEL_MIRROR%/}/\$releasever/Everything/\$basearch/|" /etc/yum.repos.d/epel*.repo \
 && dnf -q makecache \
 && dnf -q install -y --setopt=install_weak_deps=False libplist-devel libusbx-devel

# .NET 10 SDK — NativeAOT for the launcher and the C# prebuilt tools.
RUN curl -sSL https://dot.net/v1/dotnet-install.sh -o /tmp/dotnet-install.sh \
 && bash /tmp/dotnet-install.sh --version "$DOTNET_VERSION" --install-dir /opt/dotnet \
 && ln -sf /opt/dotnet/dotnet /usr/local/bin/dotnet \
 && rm -f /tmp/dotnet-install.sh

# Rust 1.99.1 — pinned for plumesign and the Prepare devpush build.
RUN curl -sSf https://sh.rustup.rs -o /tmp/rustup-init.sh \
 && sh /tmp/rustup-init.sh -y --profile minimal --default-toolchain "$RUST_VERSION" \
 && rm -f /tmp/rustup-init.sh

ENV PATH=/root/.cargo/bin:/opt/dotnet:$PATH \
    DOTNET_ROOT=/opt/dotnet \
    DOTNET_CLI_TELEMETRY_OPTOUT=1 \
    DOTNET_NOLOGO=1 \
    DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1 \
    RUSTUP_HOME=/root/.rustup \
    CARGO_HOME=/root/.cargo

# build_portable.sh checks this marker and skips the repeated dnf install.
RUN touch /opt/s2arm-linux-build-base

WORKDIR /src
LABEL org.opencontainers.image.title="S2Arm Linux build base" \
      org.opencontainers.image.description="AlmaLinux 9 + .NET 10 + Rust 1.99.1 for S2Arm Linux AppImage builds" \
      org.opencontainers.image.source="https://github.com/jhaizhou-ops/S2Arm"
