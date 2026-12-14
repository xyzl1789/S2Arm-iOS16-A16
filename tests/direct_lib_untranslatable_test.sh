#!/bin/bash
# 直连库离线一支都翻不了（全部 translation failed、一个键都没出）→ 出运行时现编空库不挡出包的认定（见 direct_lib_untranslatable_test.py）
# 门禁覆盖：graphics/tools/direct/direct_lib.py tests/direct_lib_untranslatable_test.py
set -eu
R=$(cd "$(dirname "$0")/.." && pwd)
PY=${S2A_PYTHON:-${S2A_PY:-python3}}
exec "$PY" "$R/tests/direct_lib_untranslatable_test.py" "$@"
