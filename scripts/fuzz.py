#!/usr/bin/env python3
"""静态分析与 PyTorch 实际运行的对照实验.

做法: 取 examples/ 里的正确程序, 缩小训练规模后随机改一两处与形状有关的代码,
对每个变异程序分别记录
    静态结论: 报错 / 有警告 / 完全通过
    运行结果: 用 -dynamic 生成不做静态检查、保留全部运行时检查的代码, 看是否抛出异常
再统计两者的对应关系. 完全通过却运行失败就是漏报, 期望为 0.

用法: .venv/bin/python scripts/fuzz.py [变异个数] [随机种子]
结果写入 build/fuzz/, 漏报和误报的程序会单独保存.
"""

import contextlib
import io
import random
import re
import signal
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "runtime"))
sys.dont_write_bytecode = True

import torch  # noqa: E402

import toytensor_rt as rt  # noqa: E402

COMPILER = ROOT / "build" / "ttc"
OUTPUT = ROOT / "build" / "fuzz"
CASE = OUTPUT / "case.tt"
NUMBERS = [1, 2, 3, 4, 5, 7, 8, 10, 14, 16, 28, 32, 49, 64, 128]

# 把训练规模缩到一步, 每个变异程序只需要几十毫秒.
SHRINK = [
    ("BATCH = 64", "BATCH = 6"),
    ("STEPS = 2000", "STEPS = 1"),
    ("TRAIN = 60000", "TRAIN = 6"),
    ("EPOCHS = 2", "EPOCHS = 1"),
    ("int steps = 3000", "int steps = 1"),
    ("evaluate(10, 1000)", "evaluate(1, 5)"),
    ("evaluate(20, 500)", "evaluate(1, 5)"),
]


class Timeout(Exception):
    pass


def load_seeds():
    seeds = {}
    for path in sorted((ROOT / "examples").glob("mnist_*.tt")):
        text = path.read_text(encoding="utf-8")
        for old, new in SHRINK:
            text = text.replace(old, new)
        # 去掉注释, 免得改动落在注释里.
        text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        text = re.sub(r"//[^\n]*", "", text)
        seeds[path.stem] = text
    return seeds


def replace_span(text, span, new):
    return text[: span[0]] + new + text[span[1] :]


def mutate(text, rng):
    """随机改一处, 返回 (新程序, 变异种类)."""
    kind = rng.choice(["number", "number", "dimension", "transpose", "axis", "unknown", "swap"])
    if kind == "number":
        spots = [m.span() for m in re.finditer(r"(?<![\w.])\d+(?![\w.])", text)]
        return replace_span(text, rng.choice(spots), str(rng.choice(NUMBERS))), kind
    if kind == "dimension":
        # 把某个方括号里的维度变量换成同一个方括号里的另一个, 或换成常数.
        spots = []
        for group in re.finditer(r"\[[^\[\]]*\]", text):
            names = [m.group() for m in re.finditer(r"\b[A-Z]\w*\b", group.group())]
            for m in re.finditer(r"\b[A-Z]\w*\b", group.group()):
                offset = group.start()
                spots.append(((offset + m.start(), offset + m.end()), names))
        span, names = rng.choice(spots)
        return replace_span(text, span, rng.choice(names + ["4", "16"])), kind
    if kind == "transpose":
        spots = [m for m in re.finditer(r"transpose\((\w+), (\d), (\d)\)", text)]
        if spots:
            m = rng.choice(spots)
            return replace_span(text, m.span(), m.group(1)), kind
    if kind == "axis":
        spots = [m.span(1) for m in re.finditer(r", (-?\d)\)", text)]
        if spots:
            return replace_span(text, rng.choice(spots), str(rng.choice([-2, -1, 0, 1, 2, 3]))), kind
    if kind == "unknown":
        # 把标注里的一维改成 ?, 检验"无法判断"这条路径.
        spots = []
        for group in re.finditer(r"Tensor\[([^\[\]]+)\]", text):
            for m in re.finditer(r"[^,]+", group.group(1)):
                offset = group.start(1)
                spots.append((offset + m.start(), offset + m.end()))
        return replace_span(text, rng.choice(spots), " ?"), kind
    # 交换一次调用的前两个实参.
    spots = list(re.finditer(r"\((\w+), (\w+)([,)])", text))
    m = rng.choice(spots)
    return replace_span(text, m.span(), f"({m.group(2)}, {m.group(1)}{m.group(3)}"), "swap"


def compile_case(text, *flags):
    CASE.write_text(text, encoding="utf-8")
    return subprocess.run([str(COMPILER), *flags, str(CASE)], capture_output=True, text=True, timeout=20)


def run_case(code):
    """执行生成的代码, 返回 None 或异常的说明."""

    def expire(*_):
        raise Timeout()

    signal.signal(signal.SIGALRM, expire)
    signal.alarm(10)
    rt.configure(data="random")
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            space = {"__name__": "case"}
            exec(compile(code, "case.py", "exec"), space)
            space["main"]()
        return None
    except Timeout:
        return "timeout"
    except Exception as error:
        return f"{type(error).__name__}: {str(error).splitlines()[0] if str(error) else ''}"
    finally:
        signal.alarm(0)


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 1000
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    rng = random.Random(seed)
    torch.set_num_threads(2)
    OUTPUT.mkdir(parents=True, exist_ok=True)
    for old in OUTPUT.glob("*_*.tt"):
        old.unlink()

    seeds = load_seeds()
    for name, text in seeds.items():
        result = compile_case(text, "-py", "-dynamic")
        error = run_case(result.stdout)
        if result.returncode != 0 or error:
            sys.exit(f"原始程序 {name} 本身不能运行: {error or result.stderr}")

    table = Counter()
    kinds = Counter()
    skipped = 0
    seen = set(seeds.values())
    while sum(table.values()) < count:
        name = rng.choice(list(seeds))
        text, kind = mutate(seeds[name], rng)
        if rng.random() < 0.3:
            text, _ = mutate(text, rng)
        if text in seen:
            continue
        seen.add(text)

        dynamic = compile_case(text, "-py", "-dynamic")
        if dynamic.returncode != 0:
            skipped += 1  # 词法、语法或语义阶段就被拒绝, 与形状分析无关
            continue
        check = compile_case(text, "-ast")
        static = "error" if check.returncode != 0 else "warning" if check.stderr else "clean"
        error = run_case(dynamic.stdout)
        if error == "timeout" or (error and error.startswith("ZeroDivisionError")):
            skipped += 1
            continue

        actual = "fail" if error else "ok"
        table[static, actual] += 1
        kinds[kind, static, actual] += 1
        if (static, actual) in (("clean", "fail"), ("error", "ok")):
            label = "missed" if static == "clean" else "strict"
            index = table[static, actual]
            note = (error or "") + "\n" + check.stderr
            note = "".join(f"// {line}\n" for line in note.splitlines())
            (OUTPUT / f"{label}_{index:03d}.tt").write_text(note + text, encoding="utf-8")

        # 静态接受的程序, 优化后的代码必须与动态模式有相同的成败.
        if static != "error":
            optimized = run_case(compile_case(text, "-py", "-opt").stdout)
            if bool(optimized) != bool(error):
                table["优化改变了结果", actual] += 1
                (OUTPUT / f"optbug_{sum(table.values()):03d}.tt").write_text(f"// {error} / {optimized}\n" + text, encoding="utf-8")

    lines = [f"变异程序 {count} 个, 种子 {seed}, 另有 {skipped} 个在形状分析之前被拒绝或超时", "", "| 静态结论 | 运行失败 | 运行成功 |", "|---|---|---|"]
    for static, label in (("error", "报错"), ("warning", "有警告"), ("clean", "完全通过")):
        lines.append(f"| {label} | {table[static, 'fail']} | {table[static, 'ok']} |")
    bad = {k: v for k, v in table.items() if k[0] not in ("error", "warning", "clean")}
    lines += ["", f"优化前后成败不一致: {sum(bad.values())}", "", "按变异种类 (静态结论/运行结果):"]
    for key, value in sorted(kinds.items()):
        lines.append(f"  {' '.join(key)}: {value}")
    report = "\n".join(lines)
    (OUTPUT / "summary.md").write_text(report + "\n", encoding="utf-8")
    print(report)


if __name__ == "__main__":
    main()
