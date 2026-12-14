# 判「没写位 / 没读位就做不了」的单测用：以文件属主身份、但不带越过权限位的能力跑命令。source 后用：
#   as_owner_ready || bad=1          # 先核一次：以 root 跑又降不了权时打一行【红】、返回 1（不跳过、不假绿）
#   as_owner rm -f "$只读目录/f"     # 普通用户原样跑（属主本来就受权限位约束）
# 为什么：root 无视权限位（Linux 影子门禁以 root 跑），「往只读目录写应失败」会照样写成功、「源设成不可读」照样读得到，
#   单测判出的是运行身份、不是被测行为。root 时用 setpriv 从能力边界集去掉 CAP_DAC_OVERRIDE / CAP_DAC_READ_SEARCH / CAP_FOWNER 再跑：
#   仍是 uid 0、仍是这些文件的属主，权限位对它重新生效，与普通用户跑同一判据
as_owner_ready() {
  [ "$(id -u)" != 0 ] && return 0
  command -v setpriv > /dev/null 2>&1 && return 0
  echo "【红】以 root 跑、又没有 setpriv（util-linux）去掉越权能力：判不了权限位，单测不通"; return 1
}
as_owner() {
  if [ "$(id -u)" = 0 ]; then setpriv --bounding-set=-dac_override,-dac_read_search,-fowner -- "$@"; else "$@"; fi
}
