#!/usr/bin/env python3
"""编译并运行一个 ToyTensor 程序.

用法: python3 scripts/run.py examples/mnist_mlp.tt [--no-opt] [-- 传给程序的参数]
程序参数见 runtime/toytensor_rt.py, 例如 -- --device mps --data random.
"""

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COMPILER = ROOT / "build" / "ttc"
OUTPUT = ROOT / "build" / "out"


def main():
    args = sys.argv[1:]
    extra = []
    if "--" in args:
        split = args.index("--")
        args, extra = args[:split], args[split + 1 :]
    optimize = "--no-opt" not in args
    files = [a for a in args if a != "--no-opt"]
    if len(files) != 1:
        sys.exit(__doc__)
    if not COMPILER.exists():
        sys.exit("找不到 build/ttc, 请先构建: cmake -S . -B build && cmake --build build")

    command = [str(COMPILER), "-py", "-require-main", files[0]]
    if optimize:
        command.insert(2, "-opt")
    compiled = subprocess.run(command, stdout=subprocess.PIPE, text=True)
    if compiled.returncode != 0:
        sys.exit(compiled.returncode)

    OUTPUT.mkdir(parents=True, exist_ok=True)
    target = OUTPUT / (Path(files[0]).stem + ".py")
    target.write_text(compiled.stdout, encoding="utf-8")

    # 有项目虚拟环境时优先用它, 里面装了 PyTorch.
    venv = ROOT / ".venv" / "bin" / "python"
    python = str(venv) if venv.exists() else sys.executable
    env = dict(os.environ, PYTHONPATH=str(ROOT / "runtime"))
    sys.exit(subprocess.run([python, str(target), *extra], env=env).returncode)


if __name__ == "__main__":
    main()
