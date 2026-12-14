#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# 保存当前作业已链接的应用目录。归档解开后应保留签名、执行权限及全部资源。
set -euo pipefail
case ${1:-} in
  host)
    app=build/host16/ios/S2Arm.app
    identifier=com.xyzl.s2arm.host16
    archive=S2Arm-Host-iOS16
    ;;
  check)
    app=build/ios16/S2ArmCheck.app
    identifier=com.xyzl.s2arm.compat16
    archive=S2Arm-Check-iOS16
    ;;
  *) echo '请指定 host 或 check' >&2; exit 2 ;;
esac
out=build/download/$archive
bundle=${app##*/}
exe=${bundle%.app}
mkdir -p "$out"
stage=$(mktemp -d "${RUNNER_TEMP:?}/s2arm-verify.XXXXXXXX")
trap 'rm -rf -- "${stage:?}"' EXIT
trap 'echo "::error::应用归档或回读失败，检查脚本第 $LINENO 行"' ERR
export COPYFILE_DISABLE=1
# 只处理副本，保留编译目录供后续检查。临时签名不使用证书或描述文件。
mkdir "$stage/source" "$stage/readback"
cp -R "$app" "$stage/source/"
copy=$stage/source/$bundle
if [[ $1 == host ]]; then
  codesign --force --sign - --timestamp=none "$copy/Frameworks/NS2Pro.framework"
fi
codesign --force --sign - --timestamp=none "$copy"
codesign --verify --strict --deep "$copy"
tar -czf "${out:?}/$archive.tar.gz" -C "$stage/source" "$bundle"
tar -xzf "$out/$archive.tar.gz" -C "$stage/readback"
restored=$stage/readback/$bundle
diff -qr "$copy" "$restored"
codesign --verify --strict --deep "$restored"
test -x "$restored/$exe"
test -s "$restored/Probe.metallib"
test -s "$restored/s2a_catalogue.json"
test "$(plutil -extract CFBundleIdentifier raw -o - "$restored/Info.plist")" = "$identifier"
test "$(plutil -extract MinimumOSVersion raw -o - "$restored/Info.plist")" = 16.3
if [[ $1 == host ]]; then
  test -x "$restored/Frameworks/NS2Pro.framework/NS2Pro"
fi
(cd "$out" && shasum -a 256 "$archive.tar.gz" > SHA256SUMS && shasum -a 256 -c SHA256SUMS)
