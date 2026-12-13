#!/usr/bin/env python3
"""控制流还原的对照实验.

随机生成只含整数的 ToyTensor 程序, 同时写出语义相同的 Python 参考程序,
比较参考程序与编译结果 (不优化 / 优化) 的输出. 覆盖嵌套 if、while、break、continue、提前返回与短路求值.

用法: .venv/bin/python scripts/fuzz_flow.py [程序个数] [随机种子]
"""

import contextlib
import io
import random
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "runtime"))
sys.dont_write_bytecode = True

import toytensor_rt  # noqa: E402,F401  生成的代码会导入它

VARIABLES = ["a", "b", "c", "d"]


class Generator:
    def __init__(self, rng):
        self.rng = rng
        self.loops = 0
        self.source = []
        self.python = []

    def emit(self, depth, source, python):
        if source is not None:
            self.source.append("    " * depth + source)
        if python is not None:
            self.python.append("    " * depth + python)

    def expression(self, depth=0):
        """返回 (ToyTensor 写法, Python 写法)."""
        choice = self.rng.random()
        if depth > 2 or choice < 0.35:
            name = self.rng.choice(VARIABLES)
            return name, name
        if choice < 0.5:
            number = str(self.rng.randint(0, 9))
            return number, number
        left, left_py = self.expression(depth + 1)
        right, right_py = self.expression(depth + 1)
        if choice < 0.75:
            op = self.rng.choice(["+", "-", "*"])
            return f"({left} {op} {right}) % 97", f"(({left_py} {op} {right_py}) % 97)"
        if choice < 0.88:
            op = self.rng.choice(["<", ">", "==", "!=", "<=", ">="])
            return f"({left} {op} {right})", f"int({left_py} {op} {right_py})"
        # 右边用 trace 调用, 可以观察到它有没有被求值.
        op, op_py = self.rng.choice([("&&", "and"), ("||", "or")])
        return f"({left} {op} trace({right}))", f"int(bool({left_py} {op_py} trace({right_py})))"

    def block(self, depth, in_loop, budget):
        for _ in range(self.rng.randint(1, 4)):
            self.statement(depth, in_loop, budget)

    def statement(self, depth, in_loop, budget):
        choice = self.rng.random()
        if budget > 0 and choice < 0.25:
            cond, cond_py = self.expression()
            self.emit(depth, f"if ({cond}) {{", f"if {cond_py}:")
            self.block(depth + 1, in_loop, budget - 1)
            if self.rng.random() < 0.5:
                self.emit(depth, "} else {", "else:")
                self.block(depth + 1, in_loop, budget - 1)
            self.emit(depth, "}", None)
        elif budget > 0 and choice < 0.42:
            # 计数器在循环体开头递增, continue 不会造成死循环.
            counter = f"i{self.loops}"
            self.loops += 1
            limit = self.rng.randint(1, 5)
            endless = self.rng.random() < 0.3
            self.emit(depth, f"int {counter} = 0;", f"{counter} = 0")
            if endless:
                self.emit(depth, "while (1) {", "while True:")
                self.emit(depth + 1, f"if ({counter} >= {limit}) {{ break; }}", f"if {counter} >= {limit}: break")
            else:
                self.emit(depth, f"while ({counter} < {limit}) {{", f"while {counter} < {limit}:")
            self.emit(depth + 1, f"{counter} = {counter} + 1;", f"{counter} = {counter} + 1")
            self.block(depth + 1, True, budget - 1)
            self.emit(depth, "}", None)
        elif in_loop and choice < 0.5:
            word = self.rng.choice(["break", "continue"])
            self.emit(depth, f"{word};", word)
        elif choice < 0.53:
            value, value_py = self.expression()
            self.emit(depth, f"return {value};", f"return {value_py}")
        elif choice < 0.6:
            name = self.rng.choice(VARIABLES)
            self.emit(depth, f"print({name});", f"print({name})")
        else:
            name = self.rng.choice(VARIABLES)
            value, value_py = self.expression()
            self.emit(depth, f"{name} = {value};", f"{name} = {value_py}")

    def program(self):
        self.emit(0, "int trace(int x) { print(0 - 1, x); return x; }", "def trace(x): print(-1, x); return x")
        self.emit(0, "int run(int a, int b) {", "def run(a, b):")
        self.emit(1, "int c = 1; int d = 2;", "c = 1; d = 2")
        self.block(1, False, 4)
        self.emit(1, "print(a, b, c, d);", "print(a, b, c, d)")
        self.emit(1, "return a;", "return a")
        self.emit(0, "}", None)
        self.emit(0, "void main() { print(run(3, 5)); print(run(0, 1)); }", "def main(): print(run(3, 5)); print(run(0, 1))")
        return "\n".join(self.source), "\n".join(self.python)


def execute(code):
    space = {"__name__": "case"}
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        exec(compile(code, "case.py", "exec"), space)
        space["main"]()
    return output.getvalue()


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 1000
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    rng = random.Random(seed)
    folder = ROOT / "build" / "fuzz"
    folder.mkdir(parents=True, exist_ok=True)
    wrong = 0
    for index in range(count):
        source, python = Generator(rng).program()
        expected = execute(python)
        for flags in ([], ["-opt"]):
            result = subprocess.run([str(ROOT / "build" / "ttc"), "-py", *flags], input=source, capture_output=True, text=True)
            try:
                actual = execute(result.stdout) if result.returncode == 0 else result.stderr
            except Exception as error:
                actual = repr(error)
            if actual != expected:
                wrong += 1
                (folder / f"flow_{index}.tt").write_text(source, encoding="utf-8")
                print(f"不一致: 第 {index} 个程序, 参数 {flags}, 已保存到 build/fuzz/flow_{index}.tt")
                break
    print(f"{count} 个程序, 不一致 {wrong} 个")
    sys.exit(1 if wrong else 0)


if __name__ == "__main__":
    main()
