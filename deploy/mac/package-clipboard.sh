#!/usr/bin/env bash
# SPDX-FileCopyrightText: (C) 2026 Deskflow contributors
# SPDX-License-Identifier: MIT

set -euo pipefail
output=$1
archs=(arm64)
if [[ $2 == universal ]]; then
  archs+=(x86_64)
fi

# 使用项目自己的 install 和 macdeployqt, 在无交互的运行器上直接制作镜像.
stage=$(mktemp -d "$RUNNER_TEMP/deskflow-stage.XXXXXX")
mount=$(mktemp -d "$RUNNER_TEMP/deskflow-mount.XXXXXX")
cmake --install build --config Release --prefix "$stage"
hdiutil create -srcfolder "$stage" -volname Deskflow -format UDZO -fs HFS+ "$output"
hdiutil verify "$output"
hdiutil attach -readonly -nobrowse -mountpoint "$mount" "$output"
trap 'hdiutil detach "$mount"' EXIT

app="$mount/Deskflow.app"
contents="$app/Contents"
codesign --verify --deep --strict --all-architectures --verbose=2 "$app"
test -f "$contents/Frameworks/QtWidgets.framework/Versions/A/QtWidgets"
test -f "$contents/PlugIns/platforms/libqcocoa.dylib"
while IFS= read -r -d '' binary; do
  if file -b "$binary" | grep -q 'Mach-O'; then
    lipo "$binary" -verify_arch "${archs[@]}"
  fi
done < <(find "$contents" -type f -print0)

# 逐个切片检查实际签名, 避免只在 Intel 机器上通过, ARM 启动时才被 dyld 拒绝.
for name in Deskflow deskflow-core; do
  exe="$contents/MacOS/$name"
  lipo -archs "$exe"
  for arch in "${archs[@]}"; do
    metadata=$(codesign --display --arch "$arch" --verbose=4 "$exe" 2>&1)
    printf '%s %s\n' "$name" "$arch"
    printf '%s\n' "$metadata" | grep -E '^(CodeDirectory |Signature=|TeamIdentifier=)'
    if [[ $metadata == *'Signature=adhoc'* && $metadata == *'runtime'* ]]; then
      echo 'An ad-hoc executable unexpectedly requires hardened library validation.' >&2
      exit 1
    fi
  done
  # 在挂载的 DMG 内加载 Cocoa 和 Qt, 不使用构建机的 Qt 环境变量.
  env -i HOME="$HOME" TMPDIR="$TMPDIR" PATH=/usr/bin:/bin:/usr/sbin:/sbin "$exe" --version
done
