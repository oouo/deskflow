#!/usr/bin/env bash
# SPDX-FileCopyrightText: (C) 2026 Deskflow contributors
# SPDX-License-Identifier: MIT

# Homebrew's static OpenSSL library contains only the host architecture.
set -euo pipefail
cd "$RUNNER_TEMP"
archive=openssl-3.5.10.tar.gz
curl -fsSL --retry 2 --max-time 120 "https://github.com/openssl/openssl/releases/download/openssl-3.5.10/$archive" -o "$archive"
echo "809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03  $archive" | shasum -a 256 -c -

for arch in x86_64 arm64; do
  mkdir "src-$arch"
  tar -xzf "$archive" --strip-components 1 -C "src-$arch"
  (
    cd "src-$arch"
    ./Configure "darwin64-$arch" no-shared no-tests --libdir=lib --prefix="$RUNNER_TEMP/ssl-$arch"
    make -s -j4 install_dev > "$RUNNER_TEMP/openssl-$arch.log" || { tail -80 "$RUNNER_TEMP/openssl-$arch.log"; exit 1; }
  )
done

mkdir -p universal-ssl/lib
cp -R ssl-x86_64/include universal-ssl/
for lib in libssl.a libcrypto.a; do
  lipo -create "ssl-x86_64/lib/$lib" "ssl-arm64/lib/$lib" -output "universal-ssl/lib/$lib"
  lipo "universal-ssl/lib/$lib" -verify_arch x86_64 arm64
done
# Use the generated header for each target, including architecture-specific defines.
for arch in x86_64 arm64; do
  cp "ssl-$arch/include/openssl/configuration.h" "universal-ssl/include/openssl/configuration_$arch.h"
done
cat >universal-ssl/include/openssl/configuration.h <<'HEADER'
#ifdef __arm64__
# include "configuration_arm64.h"
#else
# include "configuration_x86_64.h"
#endif
HEADER
