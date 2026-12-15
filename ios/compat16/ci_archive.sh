#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# 保存当前作业已链接的应用目录。归档解开后应保留签名、执行权限及全部资源。
set -euo pipefail
case ${1:-} in
  full)
    app=build/full16/ios/S2Arm.app
    identifier=com.xyzl.s2arm.full16
    archive=S2Arm-Full-iOS16
    ;;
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
  *) echo '请指定 host、full 或 check' >&2; exit 2 ;;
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
if [[ $1 != check ]]; then
  codesign --force --sign - --timestamp=none "$copy/Frameworks/NS2Pro.framework"
fi
if [[ $1 == full ]]; then
  codesign --force --sign - --timestamp=none --entitlements pack/app.entitlements "$copy"
else
  codesign --force --sign - --timestamp=none "$copy"
fi
codesign --verify --strict --deep "$copy"
# 复用 S2Arm 的归档入口，直接保存本轮原生构建的签名字节。
python3 pack/app_bundle.py write_ipa "$copy" "${out:?}/$archive.ipa"
unzip -q "$out/$archive.ipa" -d "$stage/readback"
restored=$stage/readback/Payload/S2Arm.app
diff -qr "$copy" "$restored"
codesign --verify --strict --deep "$restored"
test -x "$restored/$exe"
test -s "$restored/Probe.metallib"
test -s "$restored/s2a_catalogue.json"
test "$(plutil -extract CFBundleIdentifier raw -o - "$restored/Info.plist")" = "$identifier"
test "$(plutil -extract MinimumOSVersion raw -o - "$restored/Info.plist")" = 16.3
if [[ $1 != check ]]; then
  test -x "$restored/Frameworks/NS2Pro.framework/NS2Pro"
fi
if [[ $1 == full ]]; then
  scene=UIApplicationSceneManifest.UISceneConfigurations.UIWindowSceneSessionRoleApplication.0.UISceneDelegateClassName
  test "$(plutil -extract "$scene" raw -o - "$restored/Info.plist")" = S2ASceneDelegate
  if ! codesign -d --entitlements :- "$restored" > "$stage/entitlements.plist" 2> "$stage/codesign-entitlements.log"; then
    cat "$stage/codesign-entitlements.log"
    echo '::error title=签名权限回读::codesign 无法导出应用 entitlement plist'
    exit 1
  fi
  if ! python3 ios/compat16/check_entitlements.py "$stage/entitlements.plist"; then
    echo '::error title=签名权限校验::回读的 entitlement plist 缺失提高内存上限权限，或无法解析'
    exit 1
  fi
fi
(cd "${out:?}" && shasum -a 256 "$archive.ipa" > SHA256SUMS && shasum -a 256 -c SHA256SUMS)
