#!/usr/bin/env bash
# 编译并运行本目录下的一个程序, 多余的参数传给生成的 Python 程序.
#   ./run.sh growing_smoke.tt --device cuda --seed 42
# 环境变量: TOOLCHAIN 编译器仓库根目录, PYTHON 装有 PyTorch 的解释器, TT_DATA 数据目录.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
if [ -z "${TOOLCHAIN:-}" ]; then
    TOOLCHAIN=$here/../..
    if [ -d "$here/toolchain" ]; then
        TOOLCHAIN=$here/toolchain
    fi
fi
if [ -z "${PYTHON:-}" ]; then
    PYTHON=python3
    if [ -x "$TOOLCHAIN/.venv/bin/python" ]; then
        PYTHON=$TOOLCHAIN/.venv/bin/python
    fi
fi

name=$(basename "$1" .tt)
shift
mkdir -p "$here/build"
"$TOOLCHAIN/build/ttc" -py -opt -Werror -require-main "$here/$name.tt" > "$here/build/$name.py"

export TT_DATA=${TT_DATA:-$here/data}
export PYTHONPATH=$TOOLCHAIN/runtime
exec "$PYTHON" "$here/build/$name.py" "$@"
