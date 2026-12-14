#!/bin/bash
# 收资源包整棵克隆（pack/jobs/core.clone_tree，ipa.adopt_product 用）：临时目录合成，不连设备：bash tests/clone_tree_test.sh
# 门禁覆盖：pack/jobs/core.py pack/jobs/ipa.py
set -u; cd "$(dirname "$0")/.." || exit 1
python3 -B -m unittest tests.clone_tree_test 2>&1 | tail -3; rc=${PIPESTATUS[0]}
[ "$rc" = 0 ] && echo "clone_tree 单测全过" || { echo "clone_tree 单测有不通"; exit 1; }
