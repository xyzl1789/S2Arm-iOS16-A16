#!/usr/bin/env bash
# 门禁只看：android/native/direct/texture_facts.* android/native/direct/input_identity.* android/tests/texture_fact_lookup_test.c android/tests/golden/texture-matrix.hex
set -eu
cd "$(dirname "$0")/.."
out=build/texture-fact-lookup
mkdir -p "$out"
flags=(-std=c11 -O2 -Wall -Wextra -Werror -Iandroid/native -Igraphics/nvn/gfx/nvn/include)
"${CC:-cc}" "${flags[@]}" -Dstrcmp=counted_strcmp -c android/native/direct/texture_facts.c -o "$out/facts.o"
"${CC:-cc}" "${flags[@]}" android/tests/texture_fact_lookup_test.c android/native/direct/input_identity.c "$out/facts.o" -o "$out/test"
python3 - "$out/texture-matrix.bin" <<'PYTHON'
from pathlib import Path
import sys

fixture = Path('android/tests/golden/texture-matrix.hex').read_text(encoding='ascii')
Path(sys.argv[1]).write_bytes(bytes.fromhex(fixture))
PYTHON
"$out/test" "$out/texture-matrix.bin"
