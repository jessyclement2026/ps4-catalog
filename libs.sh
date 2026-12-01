#!/usr/bin/env bash
set -e
# libs.sh — Add external static libraries here (sourced by build.sh)

if [ -d "$(pwd)/ps4-payload-sdk" ]; then
  export SDK="$(pwd)/ps4-payload-sdk"
elif [ -d "$(pwd)/../ps4-payload-sdk" ]; then
  export SDK="$(cd "$(pwd)/../ps4-payload-sdk" && pwd)"
else
  echo "ERROR: ps4-payload-sdk not found!"
  exit 1
fi

export SYSROOT="${SYSROOT:-$SDK/target}"
export SRCDIR="${SRCDIR:-$(pwd)}"

echo "==> Using SDK at: $SDK"

# 1. Fetch and build zlib if not already installed
if [ ! -f "$SYSROOT/lib/libz.a" ]; then
  if [ ! -d "zlib-1.4" ]; then
    echo "==> Fetching zlib..."
    [ -f zlib-1.4.tar.gz ] || wget -q https://zlib.net/zlib-1.4.tar.gz -O zlib-1.4.tar.gz
    tar xf zlib-1.4.tar.gz
  fi

  echo "==> Building zlib..."
  rm -rf zlib-1.4/build

  cmake -S zlib-1.4 -B zlib-1.4/build \
    -DCMAKE_SYSTEM_NAME=Generic \
    -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
    -DCMAKE_C_COMPILER="$SDK/bin/orbis-clang" \
    -DCMAKE_AR="$SDK/bin/orbis-ar" \
    -DCMAKE_RANLIB="$SDK/bin/orbis-ranlib" \
    -DCMAKE_SYSROOT="$SYSROOT" \
    -DCMAKE_C_FLAGS="-O2 -fPIC -ffreestanding -fno-builtin -I$SYSROOT/include" \
    -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
    -DBUILD_SHARED_LIBS=OFF \
    -DZLIB_BUILD_EXAMPLES=OFF \
    -DCMAKE_INSTALL_PREFIX="$SYSROOT"

  cmake --build zlib-1.4/build -j$(nproc)
  cmake --install zlib-1.4/build
fi

# 2. Fetch and build mbedTLS (v3.6 LTS) if not already installed
if [ ! -f "$SYSROOT/lib/libmbedtls.a" ]; then
  if [ ! -d "mbedtls" ]; then
    echo "==> Fetching mbedTLS..."
    git clone --depth 1 --branch v3.6.2 --recurse-submodules https://github.com/Mbed-TLS/mbedtls.git
  fi

  echo "==> Building mbedTLS..."
  rm -rf mbedtls/build

      cmake -S mbedtls -B mbedtls/build \
        -DCMAKE_SYSTEM_NAME=Generic \
        -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
        -DCMAKE_C_COMPILER="$SDK/bin/orbis-clang" \
        -DCMAKE_AR="$SDK/bin/orbis-ar" \
        -DCMAKE_RANLIB="$SDK/bin/orbis-ranlib" \
        -DCMAKE_SYSROOT="$SYSROOT" \
        -DCMAKE_C_FLAGS="-O2 -fPIC -ffreestanding -fno-builtin -Wno-sign-compare -I$SYSROOT/include -DMBEDTLS_NO_PLATFORM_ENTROPY -DMBEDTLS_ENTROPY_HARDWARE_ALT" \
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
        -DMBEDTLS_FATAL_WARNINGS=OFF \
        -DENABLE_PROGRAMS=OFF \
        -DENABLE_TESTING=OFF \
        -DUSE_SHARED_MBEDTLS_LIBRARY=OFF \
        -DUSE_STATIC_MBEDTLS_LIBRARY=ON \
        -DCMAKE_INSTALL_PREFIX="$SYSROOT"

  cmake --build mbedtls/build -j$(nproc)
  cmake --install mbedtls/build
fi

# 3. Fetch and build libcurl with mbedTLS + zlib if not already installed
if [ ! -d "curl" ]; then
  echo "==> Fetching curl..."
  git clone --depth 1 https://github.com/curl/curl.git
fi

if [ ! -f "$SYSROOT/lib/libcurl.a" ]; then
  echo "==> Building curl with HTTPS (mbedTLS)..."
  rm -rf curl/build

  cmake -S curl -B curl/build \
    -DCMAKE_SYSTEM_NAME=Generic \
    -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
    -DCMAKE_C_COMPILER="$SDK/bin/orbis-clang" \
    -DCMAKE_AR="$SDK/bin/orbis-ar" \
    -DCMAKE_RANLIB="$SDK/bin/orbis-ranlib" \
    -DCMAKE_SYSROOT="$SYSROOT" \
    -DCMAKE_C_FLAGS="-O2 -fPIC -ffreestanding -fno-builtin -I$SYSROOT/include" \
    -DCMAKE_EXE_LINKER_FLAGS="-T $SDK/ldscripts/elf_x86_64.x -L$SYSROOT/lib -lSceLibcInternal -lkernel" \
    -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_CURL_EXE=OFF \
    -DCURL_ZLIB=ON \
    -DZLIB_INCLUDE_DIR="$SYSROOT/include" \
    -DZLIB_LIBRARY="$SYSROOT/lib/libz.a" \
    -DCURL_USE_OPENSSL=OFF \
    -DCURL_USE_MBEDTLS=ON \
    -DMBEDTLS_INCLUDE_DIRS="$SYSROOT/include" \
    -DMBEDTLS_LIBRARY="$SYSROOT/lib/libmbedtls.a" \
    -DMBEDX509_LIBRARY="$SYSROOT/lib/libmbedx509.a" \
    -DMBEDCRYPTO_LIBRARY="$SYSROOT/lib/libmbedcrypto.a" \
    -DCURL_DISABLE_LDAP=ON \
    -DCURL_DISABLE_LDAPS=ON \
    -DCURL_USE_LIBPSL=OFF \
    -DENABLE_UNIX_SOCKETS=OFF \
    -DENABLE_THREADED_RESOLVER=OFF \
    -DHAVE_GETADDRINFO=OFF \
    -DCMAKE_INSTALL_PREFIX="$SYSROOT"

  cmake --build curl/build -j$(nproc)
  cmake --install curl/build
fi
