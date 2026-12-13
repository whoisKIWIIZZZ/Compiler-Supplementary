#!/usr/bin/env python3
"""比较优化前后生成代码的运行时间与结果.

用法: .venv/bin/python scripts/bench.py [程序] [重复次数]
"""

import contextlib
import io
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "runtime"))

import toytensor_rt as rt  # noqa: E402


def measure(path, flags, repeat):
    """返回 (各次耗时, 最后一次的输出). 第一次用来预热, 不计入."""
    command = [str(ROOT / "build" / "ttc"), "-py", *flags, str(path)]
    code = compile(subprocess.run(command, capture_output=True, text=True, check=True).stdout, path.name, "exec")
    times = []
    for _ in range(repeat + 1):
        rt.configure(data="random")
        space = {"__name__": "bench"}
        exec(code, space)
        output = io.StringIO()
        start = time.perf_counter()
        with contextlib.redirect_stdout(output):
            space["main"]()
        times.append(time.perf_counter() - start)
    return times[1:], output.getvalue().strip()


def main():
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "examples" / "lowrank.tt"
    repeat = int(sys.argv[2]) if len(sys.argv) > 2 else 7
    medians = []
    for label, flags in (("优化前", []), ("优化后", ["-opt"])):
        times, output = measure(path, flags, repeat)
        medians.append(statistics.median(times))
        print(f"{label}: 中位数 {medians[-1] * 1000:.1f} ms, 最小 {min(times) * 1000:.1f} ms, 输出: {output}")
    print(f"加速比: {medians[0] / medians[1]:.2f}")


if __name__ == "__main__":
    main()
