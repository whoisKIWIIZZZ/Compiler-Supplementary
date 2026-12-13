#!/usr/bin/env python3
"""回归测试. 比对 tests/ 下每个 .tt 用例的实际输出与基准文件.

用法:
    python3 scripts/test.py                 跑全部类别
    python3 scripts/test.py shape run       只跑指定类别
    python3 scripts/test.py --update        用当前输出重写基准, 之后必须人工核对 diff

类别与基准文件:
    lexical     -token 的输出与诊断               *.token
    syntax      -ast 的结论与诊断; 接受时附 AST   *.check
    semantic    -ast 的结论与诊断                 *.check
    shape       -ast 的结论与诊断; 接受时附形状   *.check
    run         编译后用 PyTorch 运行的输出       *.out
    extensions  多文件、值域、分支与跨过程检查
    examples    examples/ 下的程序都应被接受且没有警告, 不需要基准文件

run 类的每个用例运行三次: 不优化、优化、动态检查, 三次输出必须一致.
详细差异写入 tests/test.log.
"""

import difflib
import os
import subprocess
import sys
import unittest
from pathlib import Path

from test_extensions import Extensions

ROOT = Path(__file__).resolve().parent.parent
COMPILER = ROOT / "build" / "ttc"
TESTS = ROOT / "tests"
KINDS = ["lexical", "syntax", "semantic", "shape", "run", "examples", "extensions"]
SUFFIX = {"lexical": ".token", "run": ".out"}


def compile_case(path, *flags):
    """返回 (退出码, 标准输出, 诊断). 诊断里的路径换成文件名, 与运行目录无关."""
    result = subprocess.run([str(COMPILER), *flags, str(path)], capture_output=True, text=True, timeout=60)
    return result.returncode, result.stdout, result.stderr.replace(str(path), path.name)


def run_python(code):
    venv = ROOT / ".venv" / "bin" / "python"
    python = str(venv) if venv.exists() else sys.executable
    env = dict(os.environ, PYTHONPATH=str(ROOT / "runtime"), PYTHONDONTWRITEBYTECODE="1")
    result = subprocess.run([python, "-", "--data", "random"], input=code, capture_output=True, text=True, env=env, timeout=120)
    if result.returncode == 0:
        return result.stdout
    # 回溯里有行号和路径, 只留最后一行异常信息.
    return result.stdout + result.stderr.strip().splitlines()[-1] + "\n"


def actual_output(kind, path):
    if kind == "lexical":
        _, out, err = compile_case(path, "-token")
        return out + err
    if kind == "run":
        outputs = []
        for flags in ([], ["-opt"], ["-dynamic"]):
            code, out, err = compile_case(path, "-py", *flags)
            outputs.append(run_python(out) if code == 0 else err)
        if outputs[0] != outputs[1]:
            return f"优化前后输出不同:\n{outputs[0]}---\n{outputs[1]}"
        if outputs[0] != outputs[2]:
            return f"静态与动态检查输出不同:\n{outputs[0]}---\n{outputs[2]}"
        return outputs[0]

    code, verdict, err = compile_case(path, "-ast")
    text = verdict + err
    if code == 0 and kind == "syntax":
        text += compile_case(path, "-dump-ast")[1]
    if code == 0 and kind == "shape":
        text += compile_case(path, "-shape")[1]
    return text


def check_example(path):
    """示例必须无警告通过, 且优化前后都能生成合法的 Python."""
    code, _, err = compile_case(path, "-ast")
    if code != 0 or err:
        return err
    for flags in (["-py"], ["-py", "-opt"]):
        code, generated, err = compile_case(path, *flags)
        if code or err or not generated:
            return err or "未生成 Python"
        compile(generated, path.name, "exec")
    return ""


def main():
    update = "--update" in sys.argv
    kinds = [a for a in sys.argv[1:] if not a.startswith("-")] or KINDS
    if not COMPILER.exists():
        sys.exit("找不到 build/ttc, 请先构建")

    log = []
    failed = 0
    for kind in kinds:
        if kind == "extensions":
            suite = unittest.defaultTestLoader.loadTestsFromTestCase(Extensions)
            result = unittest.TestResult()
            suite.run(result)
            errors = result.errors + result.failures
            failed += len(errors)
            print(f"extensions: {result.testsRun - len(errors)}/{result.testsRun}")
            for case, detail in errors:
                print(f"FAIL {case}")
                log.append(detail)
            continue
        folder = ROOT / "examples" if kind == "examples" else TESTS / kind
        cases = sorted(folder.glob("*.tt"))
        if kind == "examples":
            cases.append(folder / "modules" / "train.tt")
        passed = 0
        for path in cases:
            if kind == "examples":
                actual, expected = check_example(path), ""
            else:
                baseline = path.with_suffix(SUFFIX.get(kind, ".check"))
                actual = actual_output(kind, path)
                if update:
                    baseline.write_text(actual, encoding="utf-8")
                expected = baseline.read_text(encoding="utf-8") if baseline.exists() else "<缺少基准文件>\n"

            if actual == expected:
                passed += 1
                continue
            failed += 1
            print(f"FAIL {kind}/{path.name}")
            diff = difflib.unified_diff(expected.splitlines(), actual.splitlines(), "期望", "实际", lineterm="")
            log.append(f"==== {kind}/{path.name}\n" + "\n".join(diff))
        print(f"{kind}: {passed}/{len(cases)}")

    (TESTS / "test.log").write_text("\n\n".join(log) + "\n", encoding="utf-8")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
