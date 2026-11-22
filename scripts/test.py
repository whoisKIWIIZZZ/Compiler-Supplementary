#!/usr/bin/env python3
"""ToyC 编译器统一测试驱动。

按官方驱动接口（源码走 stdin，结果走 stdout，诊断走 stderr）评测 tests/：

    -token  词法分析：比较 .token，并检查编译器退出码为 0
    -ast    语法与选做语义：比较 .check-ast 首行与后续行首行号，不判断退出码
    -asm    代码生成：生成汇编，链接 libtoyc.a，用 qemu-riscv64 运行，
            比较 .out/.exit；performance 用例默认加 -opt，并与 GCC -O2 基准
            比较运行时间，按整体加速比（几何平均）给出性能分档

默认情况下，未指定 --compiler 时若找到 CMakeLists.txt 或 Makefile 就自动
构建（CMake 优先），然后在源码目录、仓库根目录和构建目录中查找编译器。
可用 --no-build 跳过构建，或直接用 --compiler 指定已构建的可执行文件。

评测时 stdout 只输出每个用例的 PASS/FAIL/TLE（TLE 即运行超时，也算失败）；失败详情、完整输出差异、耗时和
汇总默认写入 tests/lexical.log、tests/syntax.log、tests/codegen.log，可用
--log-dir 改目录、--no-log 关闭。构建和工具链信息走 stderr。

退出码：0 全部通过；1 有失败用例；2 配置、构建或工具链错误。
"""

from __future__ import annotations

import argparse
import concurrent.futures
import datetime
import difflib
import itertools
import math
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, Sequence

REPO_ROOT = Path(__file__).resolve().parent.parent
TESTS_ROOT = REPO_ROOT / "tests"

MODES = ("token", "ast", "asm")
MODE_FLAGS = {"token": "-token", "ast": "-ast", "asm": "-asm"}
MODE_TITLES = {
    "token": "词法分析 (-token)",
    "ast": "语法与语义 (-ast)",
    "asm": "目标代码生成 (-asm)",
}

# 每个模式的日志固定写到 tests/ 下，--log-dir 可以改目录。
LOG_NAMES = {
    "token": "lexical.log",
    "ast": "syntax.log",
    "asm": "codegen.log",
}

# 每种模式默认扫描的目录；命令行传入路径时只扫传入的路径。
DEFAULT_ROOTS = {
    "token": [TESTS_ROOT / "lexical"],
    "ast": [TESTS_ROOT / "syntax"],
    "asm": [TESTS_ROOT / "codegen" / "functional", TESTS_ROOT / "codegen" / "performance"],
}

# 构建后在源码目录、仓库根目录和构建目录中按此顺序查找编译器；
# --compiler 可直接指定，跳过这里的查找。
COMPILER_CANDIDATES = (
    "build/compiler",
    "compiler",
    "build/toyc",
    "toyc",
    "bin/compiler",
    "bin/toyc",
)
MAKEFILE_NAMES = ("GNUmakefile", "makefile", "Makefile")
SUITE_ORDER = {"functional": 0, "performance": 1}

LINK_FLAGS = ("-march=rv64gc", "-mabi=lp64d", "-nostdlib", "-static")

# GCC 基准编译 ToyC 源码时补上运行时库的声明；ToyC 源码直接调用 getint/putint。
RUNTIME_PROTOTYPES = "int getint(void);\nvoid putint(int);\n"

# 性能分档：整体加速比 S 的下界 -> 性能项得分比例。按下界从高到低匹配。
PERF_TIERS = ((0.80, 100), (0.70, 90), (0.50, 80), (0.30, 70), (0.15, 60), (0.0, 40))
PERF_FULL_POINTS = 7.5
OFFICIAL_PERF_TIMEOUT = 20.0
# 运行超时的失败说明以此开头，据此把用例标为 TLE。
TLE_PREFIX = "TLE："


class DiscoveryError(Exception):
    """测试用例或期望文件配置有误，例如文件缺失、格式错误。"""


@dataclass(frozen=True)
class TestCase:
    """一个可执行的测试用例。"""

    mode: str
    name: str
    source: Path
    expected_stdout: Path
    suite: str = ""
    stdin_path: Path | None = None
    expected_exit: int | None = None
    expect_accept: bool | None = None
    opt: bool = False


@dataclass
class CaseResult:
    """一个用例的运行结果。"""

    case: TestCase
    ok: bool
    elapsed: float
    detail: str = ""
    # 附加诊断（例如 -ast 首行匹配但完整输出不同），只写入日志。
    notes: str = ""
    # 性能用例的计时（结果正确且启用性能评分时才有）。
    perf: PerfSample | None = None
    # 程序运行超过时限（Time Limit Exceeded）；ok 同时为 False。
    tle: bool = False


@dataclass
class PerfSample:
    """一个性能用例的计时，单位秒，已扣除模拟器启动开销。"""

    student: float
    reference: float
    # 原始墙钟时间（未扣开销），用于对照官方时限。
    student_raw: float
    note: str = ""

    @property
    def speedup(self) -> float:
        return self.reference / self.student


# ---------------------------------------------------------------------------
# 命令行
# ---------------------------------------------------------------------------


def parse_args(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        prog="test.py",
        description="ToyC 编译器统一测试驱动：按 -token / -ast / -asm 三类模式评测 tests/。",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "示例：\n"
            "  python3 scripts/test.py                 依次跑三类\n"
            "  python3 scripts/test.py -token          只跑词法\n"
            "  python3 scripts/test.py -asm --no-opt   性能用例也关闭 -opt\n"
            "  python3 scripts/test.py -asm tests/codegen/functional\n"
            "  python3 scripts/test.py -asm --no-perf-score  只判对错，不跑 GCC 基准\n"
            "  python3 scripts/test.py -token -v --keep\n"
            "\n"
            "退出码：0 全部通过，1 有失败用例，2 构建/配置/工具链错误。\n"
        ),
    )

    mode_group = parser.add_mutually_exclusive_group()
    mode_group.add_argument(
        "-token", dest="mode", action="store_const", const="token",
        help="只评测词法：比较 -token 的 stdout 与 .token",
    )
    mode_group.add_argument(
        "-ast", dest="mode", action="store_const", const="ast",
        help="只评测语法/语义：比较 -ast 输出的首行与后续行首行号",
    )
    mode_group.add_argument(
        "-asm", dest="mode", action="store_const", const="asm",
        help="只评测代码生成：编译、链接 libtoyc.a、qemu 运行并比较 .out/.exit",
    )
    parser.add_argument(
        "paths", nargs="*", metavar="路径",
        help="要评测的源文件或目录；省略时使用该模式的默认目录",
    )

    build_group = parser.add_argument_group("构建（CMake / Make）")
    build_mode = build_group.add_mutually_exclusive_group()
    build_mode.add_argument(
        "--build", dest="build", action="store_true", default=None,
        help="强制构建（默认：未指定 --compiler 且找到构建配置时构建）",
    )
    build_mode.add_argument(
        "--no-build", dest="build", action="store_false",
        help="跳过构建，直接使用已构建好的编译器",
    )
    build_group.add_argument(
        "--build-system", choices=("auto", "cmake", "make", "none"), default="auto",
        help="构建系统（默认 auto：优先 CMakeLists.txt，其次 Makefile）",
    )
    build_group.add_argument(
        "--source-dir", "--make-dir", dest="source_dir", default=str(REPO_ROOT),
        metavar="目录",
        help="构建配置所在目录：CMakeLists.txt 或 Makefile（默认仓库根目录）",
    )
    build_group.add_argument(
        "--build-dir", default=str(REPO_ROOT / "build"), metavar="目录",
        help="CMake 构建目录（默认 build/）",
    )
    build_group.add_argument(
        "--cmake-command", default=os.environ.get("CMAKE", "cmake"),
        help="cmake 命令（默认取环境变量 CMAKE，否则 cmake）",
    )
    build_group.add_argument(
        "--cmake-arg", action="append", default=[], metavar="参数",
        help="额外传给 cmake 配置阶段的参数，可重复，例如 --cmake-arg=-DCMAKE_BUILD_TYPE=Debug",
    )
    build_group.add_argument(
        "--build-jobs", type=int, default=0, metavar="N",
        help="构建并发数，0 表示交给构建系统决定（默认 0）",
    )
    build_group.add_argument(
        "--make-command", default=os.environ.get("MAKE", "make"),
        help="make 命令（默认取环境变量 MAKE，否则 make）",
    )
    build_group.add_argument(
        "--make-target", default=os.environ.get("TOYC_MAKE_TARGET"),
        help="传给 make 的目标（默认不指定，即默认目标）",
    )
    build_group.add_argument(
        "--make-arg", action="append", default=[], metavar="参数",
        help="额外传给 make 的参数，可重复，例如 --make-arg=-j8",
    )
    build_group.add_argument(
        "--build-timeout", type=float, default=600.0, metavar="秒",
        help="单次构建命令的超时时间（默认 600 秒）",
    )
    build_group.add_argument(
        "--compiler", default=os.environ.get("TOYC_COMPILER"), metavar="路径",
        help="编译器可执行文件；指定后默认不再构建（相对路径按当前目录解析）",
    )

    tool_group = parser.add_argument_group("链接与运行工具链")
    tool_group.add_argument(
        "--cc", default=os.environ.get("TOYC_CC", "riscv64-unknown-elf-gcc"),
        help="RISC-V 链接器（默认 TOYC_CC 或 riscv64-unknown-elf-gcc）",
    )
    tool_group.add_argument(
        "--qemu", default=os.environ.get("TOYC_QEMU", "qemu-riscv64"),
        help="RISC-V 模拟器（默认 TOYC_QEMU 或 qemu-riscv64）",
    )
    tool_group.add_argument(
        "--libtoyc",
        default=os.environ.get("TOYC_LIBTOYC", str(REPO_ROOT / "third_party/toyc/libtoyc.a")),
        metavar="路径",
        help="运行时库 libtoyc.a 的路径（默认 third_party/toyc/libtoyc.a）",
    )

    run_group = parser.add_argument_group("运行控制")
    run_group.add_argument(
        "-j", "--jobs", type=int, default=1, metavar="N",
        help="并发用例数（默认 1；性能用例并发会互相争抢 CPU，计时仅供参考）",
    )
    run_group.add_argument(
        "--timeout", type=float, default=60.0, metavar="秒",
        help="单次编译/链接的超时时间（默认 60 秒）",
    )
    run_group.add_argument(
        "--run-timeout", type=float, default=60.0, metavar="秒",
        help="单个功能用例的运行超时（默认 60 秒）",
    )
    run_group.add_argument(
        "--tle", "--perf-timeout", dest="perf_timeout", type=float,
        default=OFFICIAL_PERF_TIMEOUT, metavar="秒",
        help="性能用例的运行时限，超过记为 TLE（默认 20 秒，与官方平台一致）",
    )
    opt_group = run_group.add_mutually_exclusive_group()
    opt_group.add_argument(
        "--opt", dest="opt", action="store_true", default=None,
        help="所有 -asm 用例都传 -opt（默认只对 performance 传）",
    )
    opt_group.add_argument(
        "--no-opt", dest="opt", action="store_false",
        help="所有 -asm 用例都不传 -opt",
    )
    perf_group = parser.add_argument_group("性能评分（-asm 的 performance 用例）")
    perf_group.add_argument(
        "--no-perf-score", dest="perf_score", action="store_false", default=True,
        help="不编译 GCC 基准、不计算性能分，只判定结果正确性",
    )
    perf_group.add_argument(
        "--ref-cc", default=os.environ.get("TOYC_REF_CC"),
        help="编译基准程序的 GCC（默认与 --cc 相同）",
    )
    perf_group.add_argument(
        "--ref-cflags", default="-O2", metavar="选项",
        help="基准程序的优化选项（默认 -O2）",
    )
    perf_group.add_argument(
        "--perf-overhead", default="auto", metavar="秒|auto",
        help="每次运行要扣除的模拟器启动开销；auto 用空程序实测（默认），0 表示不扣",
    )
    run_group.add_argument(
        "--skip-compiler-exit-check", action="store_true",
        help="不检查 -token 编译器的退出码（-ast 始终不检查退出码）",
    )
    run_group.add_argument(
        "--ignore-runtime-stderr", action="store_true",
        help="不把程序运行时的非空 stderr 视为失败（默认视为失败）",
    )
    run_group.add_argument(
        "--fail-fast", action="store_true", help="遇到第一个失败就停止"
    )
    run_group.add_argument(
        "-v", "--verbose", action="store_true",
        help="把实际执行的命令打印到 stderr"
    )
    run_group.add_argument(
        "--keep", action="store_true", help="保留汇编、可执行文件等中间产物"
    )
    run_group.add_argument(
        "--list", dest="list_only", action="store_true", help="只列出用例，不执行"
    )
    run_group.add_argument(
        "--max-diff-lines", type=int, default=20, metavar="N",
        help="最多显示多少行 diff（默认 20）",
    )
    run_group.add_argument(
        "--color", choices=("auto", "always", "never"), default="auto",
        help="彩色输出（默认 auto）",
    )

    log_group = parser.add_argument_group("日志")
    log_group.add_argument(
        "--log-dir", default=str(TESTS_ROOT), metavar="目录",
        help="日志输出目录（默认 tests/）；每个模式写一个固定文件",
    )
    log_group.add_argument(
        "--no-log", dest="write_log", action="store_false", default=True,
        help="不写日志文件",
    )

    args = parser.parse_args(argv)
    if args.jobs < 1:
        parser.error("--jobs 必须大于等于 1")
    if args.timeout <= 0 or args.run_timeout <= 0 or args.perf_timeout <= 0:
        parser.error("超时时间必须大于 0")
    if args.build_timeout <= 0:
        parser.error("--build-timeout 必须大于 0")
    if args.build_jobs < 0:
        parser.error("--build-jobs 必须大于等于 0")
    if args.build and args.build_system == "none":
        parser.error("--build 与 --build-system none 不能同时使用")
    if args.perf_overhead != "auto":
        try:
            if float(args.perf_overhead) < 0:
                raise ValueError
        except ValueError:
            parser.error("--perf-overhead 必须是 auto 或非负秒数")
    if args.max_diff_lines < 1:
        parser.error("--max-diff-lines 必须大于等于 1")
    if args.paths and args.mode is None:
        parser.error("指定路径时请同时用 -token、-ast 或 -asm 选择评测模式")
    return args


# ---------------------------------------------------------------------------
# 用例发现
# ---------------------------------------------------------------------------


_NATURAL_RE = re.compile(r"(\d+)")


def natural_key(text: str) -> list[object]:
    """把 l2、l10 按人的直觉排序。"""
    return [int(part) if part.isdigit() else part.lower() for part in _NATURAL_RE.split(text)]


def case_name(source: Path, suffix: str = "") -> str:
    """生成简短、可读的用例名，优先相对于 tests/ 显示。"""
    source = source.resolve()
    try:
        relative = source.relative_to(TESTS_ROOT)
    except ValueError:
        relative = source
    return relative.with_suffix("").as_posix() + suffix


def _read_expected_accept(path: Path) -> bool:
    data = path.read_bytes().lstrip(b"\xef\xbb\xbf")
    lines = data.splitlines()
    first_line = lines[0].strip() if lines else b""
    if first_line == b"accept":
        return True
    if first_line == b"reject":
        return False
    raise DiscoveryError(f"{path} 第一行必须是 accept 或 reject，实际是 {first_line!r}")


def _read_expected_exit(path: Path) -> int:
    raw = path.read_bytes().strip()
    try:
        return int(raw)
    except ValueError as exc:
        raise DiscoveryError(f"{path} 不是合法的退出码：{raw!r}") from exc


def _want_opt(suite: str, opt_option: bool | None) -> bool:
    if opt_option is not None:
        return opt_option
    return suite == "performance"


def _number_suffixes(source: Path) -> list[tuple[str, Path, Path, Path]]:
    """找出性能用例的 .N.in/.N.out/.N.exit 三元组，返回 (N, in, out, exit)。"""
    pattern = re.compile(re.escape(source.stem) + r"\.(\d+)\.in\Z")
    found: list[tuple[str, Path, Path, Path]] = []
    for entry in source.parent.iterdir():
        match = pattern.match(entry.name)
        if not match:
            continue
        index = match.group(1)
        out_path = source.parent / f"{source.stem}.{index}.out"
        exit_path = source.parent / f"{source.stem}.{index}.exit"
        found.append((index, entry, out_path, exit_path))
    found.sort(key=lambda item: int(item[0]))
    return found


def build_cases_for_source(
    mode: str, source: Path, opt_option: bool | None
) -> list[TestCase]:
    """为一个 .c 源文件构造一个或多个测试用例。

    期望文件缺失或格式错误时抛出 DiscoveryError。
    """
    if mode == "token":
        expected = source.with_suffix(".token")
        if not expected.is_file():
            raise DiscoveryError(f"{source} 缺少期望输出 {expected.name}")
        return [
            TestCase(
                mode="token",
                name=case_name(source),
                source=source,
                expected_stdout=expected,
            )
        ]

    if mode == "ast":
        expected = source.with_suffix(".check-ast")
        if not expected.is_file():
            raise DiscoveryError(f"{source} 缺少期望输出 {expected.name}")
        return [
            TestCase(
                mode="ast",
                name=case_name(source),
                source=source,
                expected_stdout=expected,
                expect_accept=_read_expected_accept(expected),
            )
        ]

    # asm：功能用例是 name.in/.out/.exit，性能用例是 name.N.in/.out/.exit。
    cases: list[TestCase] = []
    plain_in = source.with_suffix(".in")
    if plain_in.is_file():
        # 默认按功能用例处理；未显式指定 --opt/--no-opt 时，只有
        # performance 目录下的用例加 -opt。
        suite = "performance" if "performance" in source.parts else "functional"
        out_path = source.with_suffix(".out")
        exit_path = source.with_suffix(".exit")
        if not out_path.is_file() or not exit_path.is_file():
            raise DiscoveryError(f"{source} 的 .in 缺少配对的 .out 或 .exit")
        cases.append(
            TestCase(
                mode="asm",
                name=case_name(source),
                source=source,
                expected_stdout=out_path,
                suite=suite,
                stdin_path=plain_in,
                expected_exit=_read_expected_exit(exit_path),
                opt=_want_opt(suite, opt_option),
            )
        )

    for index, in_path, out_path, exit_path in _number_suffixes(source):
        if not out_path.is_file() or not exit_path.is_file():
            raise DiscoveryError(f"{in_path} 缺少配对的 .out 或 .exit")
        cases.append(
            TestCase(
                mode="asm",
                name=case_name(source, f".{index}"),
                source=source,
                expected_stdout=out_path,
                suite="performance",
                stdin_path=in_path,
                expected_exit=_read_expected_exit(exit_path),
                opt=_want_opt("performance", opt_option),
            )
        )

    if not cases:
        raise DiscoveryError(f"{source} 找不到配对的 .in/.out/.exit")
    return cases


def collect_cases(
    mode: str, roots: Iterable[str | Path], opt_option: bool | None
) -> tuple[list[TestCase], list[str], list[str]]:
    """按模式收集用例，返回 (用例, 错误, 警告)。"""
    cases: list[TestCase] = []
    errors: list[str] = []
    warnings: list[str] = []

    for raw_root in roots:
        root = Path(raw_root).expanduser()
        if not root.exists():
            errors.append(f"路径不存在：{raw_root}")
            continue

        if root.is_file():
            candidates = [root]
            explicit = True
            if root.suffix != ".c":
                errors.append(f"不是 .c 源文件：{raw_root}")
                continue
        else:
            candidates = sorted(root.rglob("*.c"), key=lambda p: natural_key(str(p)))
            explicit = False

        for source in candidates:
            try:
                cases.extend(build_cases_for_source(mode, source, opt_option))
            except DiscoveryError as exc:
                if explicit:
                    errors.append(str(exc))
                else:
                    warnings.append(str(exc))

    cases.sort(key=lambda c: (SUITE_ORDER.get(c.suite, 9), natural_key(c.name)))
    return cases, errors, warnings


# ---------------------------------------------------------------------------
# 进程与比较
# ---------------------------------------------------------------------------


def run_process(
    command: Sequence[str],
    *,
    stdin_bytes: bytes | None = None,
    timeout: float,
    cwd: Path | None = None,
    verbose: bool = False,
) -> tuple[subprocess.CompletedProcess[bytes] | None, str | None]:
    # 模拟器包装脚本（如 scripts/qemu-riscv64-docker.sh）读这个变量，在容器内也设时限，
    # 否则这里杀掉的只是 docker 客户端，超时的程序会在容器里继续跑。
    env = dict(os.environ)
    env["TOYC_RUN_TIMEOUT"] = str(math.ceil(timeout) + 1)
    """执行命令并捕获输出。

    成功启动时返回 ``(CompletedProcess, None)``；超时、找不到命令或其他
    OSError 时返回 ``(None, 错误说明)``。
    """
    if verbose:
        print(
            f"    $ {' '.join(str(part) for part in command)}",
            file=sys.stderr,
            flush=True,
        )
    try:
        completed = subprocess.run(
            [str(part) for part in command],
            input=stdin_bytes,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout,
            cwd=str(cwd) if cwd else None,
            env=env,
        )
    except subprocess.TimeoutExpired:
        return None, f"超时（{timeout:g} 秒）：{' '.join(str(part) for part in command)}"
    except FileNotFoundError:
        return None, f"找不到可执行文件：{command[0]}"
    except OSError as exc:
        return None, f"无法执行 {command[0]}：{exc}"
    return completed, None


def _byte_window(data: bytes, offset: int, radius: int = 16) -> str:
    lo = max(0, offset - radius)
    hi = min(len(data), offset + radius)
    prefix = b"..." if lo > 0 else b""
    suffix = b"..." if hi < len(data) else b""
    return repr(prefix + data[lo:hi] + suffix)


def _truncate_text(text: str, max_lines: int) -> str:
    lines = text.splitlines()
    if len(lines) <= max_lines:
        return text
    return "\n".join(lines[:max_lines]) + f"\n...（还有 {len(lines) - max_lines} 行）"


def _first_line(data: bytes) -> str:
    """返回文本的第一行，去掉 BOM 和首尾空白。"""
    lines = data.decode("utf-8", "backslashreplace").lstrip("\ufeff").splitlines()
    return lines[0].strip() if lines else ""


def compare_bytes(
    label: str, expected: bytes, actual: bytes, max_diff_lines: int
) -> str | None:
    """逐字节比较；一致返回 None，否则返回可读的差异说明。"""
    if expected == actual:
        return None

    parts = [f"{label}不一致（期望 {len(expected)} 字节，实际 {len(actual)} 字节）"]
    first_diff = next(
        (index for index, (left, right) in enumerate(zip(expected, actual)) if left != right),
        min(len(expected), len(actual)),
    )
    parts.append(
        f"首个差异在字节 {first_diff}：期望 {_byte_window(expected, first_diff)}，"
        f"实际 {_byte_window(actual, first_diff)}"
    )
    if expected.rstrip(b"\r\n") == actual.rstrip(b"\r\n"):
        parts.append("提醒：去掉行尾换行后内容相同，检查末尾的换行/回车。")

    expected_text = expected.decode("utf-8", "backslashreplace")
    actual_text = actual.decode("utf-8", "backslashreplace")
    diff = list(
        difflib.unified_diff(
            expected_text.splitlines(),
            actual_text.splitlines(),
            fromfile="期望",
            tofile="实际",
            n=2,
            lineterm="",
        )
    )
    if diff:
        parts.append("\n".join(diff[:max_diff_lines]).rstrip())
        if len(diff) > max_diff_lines:
            parts.append(f"...（diff 还有 {len(diff) - max_diff_lines} 行）")
    return "\n".join(parts)


def _normalize_newlines(data: bytes) -> bytes:
    """把 CRLF 与单独的 CR 统一成 LF，用于判断是否只差行尾符。"""
    return data.replace(b"\r\n", b"\n").replace(b"\r", b"\n")


def _render_output_lines(data: bytes) -> str:
    """逐行展示输出，行尾换行符以转义形式显示。"""
    text = data.decode("utf-8", "backslashreplace")
    if not text:
        return "  （空输出）"
    lines = text.splitlines(keepends=True)
    width = len(str(len(lines)))
    return "\n".join(
        f"  {index:>{width}} | {line!r}" for index, line in enumerate(lines, 1)
    )


def compare_ast_output(expected: bytes, actual: bytes) -> str | None:
    """生成 -ast 输出的详细对比；完全一致时返回 None。"""
    if expected == actual:
        return None

    parts = [f"标准输出不一致（期望 {len(expected)} 字节，实际 {len(actual)} 字节）"]
    first_diff = next(
        (
            index
            for index, (left, right) in enumerate(zip(expected, actual))
            if left != right
        ),
        min(len(expected), len(actual)),
    )
    parts.append(
        f"首个差异在字节 {first_diff}：期望 {_byte_window(expected, first_diff)}，"
        f"实际 {_byte_window(actual, first_diff)}"
    )
    if _normalize_newlines(expected) == _normalize_newlines(actual):
        parts.append("说明：忽略行尾换行符差异后，期望与实际内容完全一致。")
    parts.append("期望输出（正确，行尾换行符以转义形式显示）：")
    parts.append(_render_output_lines(expected))
    parts.append("实际输出：")
    parts.append(_render_output_lines(actual))

    expected_text = expected.decode("utf-8", "backslashreplace")
    actual_text = actual.decode("utf-8", "backslashreplace")
    diff = list(
        difflib.unified_diff(
            expected_text.splitlines(),
            actual_text.splitlines(),
            fromfile="期望",
            tofile="实际",
            n=3,
            lineterm="",
        )
    )
    if diff:
        parts.append("内容差异（期望 -> 实际）：")
        parts.append("\n".join(diff).rstrip())
    else:
        parts.append("内容差异：忽略行尾换行符后没有文本差异。")
    return "\n".join(parts)


def _ast_line_numbers(data: bytes) -> tuple[list[int], str | None]:
    """提取 -ast 输出首行之后每行开头的 0-based 行号。

    空行跳过；非空行不以数字开头时，返回已提取的行号和格式错误说明。
    """
    text = data.decode("utf-8-sig", "backslashreplace")
    lines = text.splitlines()
    numbers: list[int] = []
    for line_index, line in enumerate(lines[1:], 2):
        content = line.strip()
        if not content:
            continue
        match = re.match(r"(\d+)", content)
        if match is None:
            return numbers, f"第 {line_index} 行不以行号开头：{content!r}"
        numbers.append(int(match.group(1)))
    return numbers, None


def compare_ast_result(expected: bytes, actual: bytes) -> tuple[str | None, str]:
    """按 -ast 评测规则比较输出，返回 (失败详情, 附加信息)。

    判定条件是首行 accept/reject 相同，且后续每行开头的行号序列相同。
    报错信息、行尾符等完整文本差异不影响判定，只写入附加信息。
    """
    problems: list[str] = []
    expected_first = _first_line(expected)
    actual_first = _first_line(actual)
    if actual_first != expected_first:
        problems.append(f"第一行不匹配：期望 {expected_first!r}，实际 {actual_first!r}")

    expected_numbers, expected_error = _ast_line_numbers(expected)
    actual_numbers, actual_error = _ast_line_numbers(actual)
    if expected_error:
        problems.append(f"期望输出格式错误：{expected_error}")
    if actual_error:
        problems.append(f"实际输出格式错误：{actual_error}")
    if expected_numbers != actual_numbers:
        problems.append(
            f"错误行号不匹配：期望 {expected_numbers}，实际 {actual_numbers}"
        )

    difference = compare_ast_output(expected, actual)
    if problems:
        if difference:
            problems.append(difference)
        return "\n".join(problems), ""
    return None, difference or ""


def _describe_stderr(stderr: bytes, max_lines: int) -> str:
    text = stderr.decode("utf-8", "backslashreplace").strip()
    if not text:
        return ""
    return _truncate_text(text, max_lines)


# ---------------------------------------------------------------------------
# 构建与工具链
# ---------------------------------------------------------------------------


def die(message: str, code: int = 2) -> None:
    print(f"错误：{message}", file=sys.stderr)
    raise SystemExit(code)


def _which_or_path(value: str, label: str, flag: str) -> str:
    """把工具名或显式路径解析成可执行文件路径。

    显式路径必须真实存在且可执行；裸命令名交给 PATH 查找。
    """
    candidate = Path(value).expanduser()
    looks_like_path = candidate.is_absolute() or candidate.parent != Path(".")
    if looks_like_path:
        candidate = candidate.resolve()
        if not candidate.is_file() or not os.access(candidate, os.X_OK):
            die(f"{label}不存在或不可执行：{candidate}")
        return str(candidate)
    found = shutil.which(value)
    if found is None:
        die(f"找不到{label}：{value}（可用 {flag} 指定）")
    return found


def find_makefile(directory: Path) -> Path | None:
    for name in MAKEFILE_NAMES:
        candidate = directory / name
        if candidate.is_file():
            return candidate
    return None


def _print_build_output(output: bytes | str | None) -> None:
    """把构建命令捕获的输出写到 stderr，避免污染 stdout。"""
    if not output:
        return
    if isinstance(output, bytes):
        text = output.decode("utf-8", "backslashreplace")
    else:
        text = output
    text = text.rstrip()
    if text:
        print(text, file=sys.stderr)


def _run_build_command(
    command: Sequence[str], cwd: Path, timeout: float, label: str
) -> None:
    """执行一条构建命令；失败或超时输出构建日志后以退出码 2 结束。"""
    try:
        completed = subprocess.run(
            command,
            cwd=str(cwd),
            timeout=timeout,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
    except subprocess.TimeoutExpired as exc:
        _print_build_output(exc.output)
        die(f"{label}超时（{timeout:g} 秒）")
    except OSError as exc:
        die(f"无法执行 {command[0]}：{exc}")
    if completed.returncode != 0:
        _print_build_output(completed.stdout)
        die(f"{label}失败，退出码 {completed.returncode}")


def run_make(args: argparse.Namespace, source_dir: Path) -> None:
    make_command = _which_or_path(args.make_command, "make 命令", "--make-command")
    if not source_dir.is_dir():
        die(f"--source-dir 不是目录：{source_dir}")

    command = [make_command]
    if args.build_jobs:
        command.append(f"-j{args.build_jobs}")
    command.extend(args.make_arg)
    if args.make_target:
        command.append(args.make_target)

    if args.verbose:
        print(
            f"构建：{' '.join(command)}（目录 {source_dir}）",
            file=sys.stderr,
            flush=True,
        )
    _run_build_command(command, source_dir, args.build_timeout, "make ")


def run_cmake(args: argparse.Namespace, source_dir: Path) -> None:
    cmake = _which_or_path(args.cmake_command, "cmake 命令", "--cmake-command")
    build_dir = Path(args.build_dir).expanduser().resolve()
    build_dir.mkdir(parents=True, exist_ok=True)

    # 先配置再构建；通过 --cmake-arg 显式给出的 -DCMAKE_BUILD_TYPE
    # 优先于默认 Release。
    configure = [cmake, "-S", str(source_dir), "-B", str(build_dir)]
    if not any(arg.startswith("-DCMAKE_BUILD_TYPE") for arg in args.cmake_arg):
        configure.append("-DCMAKE_BUILD_TYPE=Release")
    configure.extend(args.cmake_arg)
    if args.verbose:
        print(
            f"构建：{' '.join(configure)}（目录 {source_dir}）",
            file=sys.stderr,
            flush=True,
        )
    _run_build_command(configure, source_dir, args.build_timeout, "cmake 配置")

    build = [cmake, "--build", str(build_dir)]
    if args.build_jobs:
        build.extend(["--parallel", str(args.build_jobs)])
    if args.verbose:
        print(f"构建：{' '.join(build)}", file=sys.stderr, flush=True)
    _run_build_command(build, source_dir, args.build_timeout, "cmake 构建")


def detect_build_system(args: argparse.Namespace, source_dir: Path) -> str | None:
    """返回 cmake / make；没有可用构建配置或指定 none 时返回 None。"""
    if args.build_system != "auto":
        return None if args.build_system == "none" else args.build_system
    if (source_dir / "CMakeLists.txt").is_file():
        return "cmake"
    if find_makefile(source_dir) is not None:
        return "make"
    return None


def run_build(args: argparse.Namespace, source_dir: Path, system: str) -> None:
    if system == "cmake":
        run_cmake(args, source_dir)
    elif system == "make":
        run_make(args, source_dir)
    else:
        die("没有可用的构建配置（需要 CMakeLists.txt 或 Makefile）")


def prepare_compiler(args: argparse.Namespace) -> Path:
    """按需构建并定位编译器，返回可执行文件路径。"""
    source_dir = Path(args.source_dir).expanduser().resolve()
    build_dir = Path(args.build_dir).expanduser().resolve()

    explicit = args.compiler
    if explicit:
        path = Path(explicit).expanduser()
        if not path.is_absolute():
            path = Path.cwd() / path
        path = path.resolve()
        if args.build:
            system = detect_build_system(args, source_dir)
            if system is None:
                die("--build 需要 CMakeLists.txt 或 Makefile；或用 --compiler 直接指定")
            run_build(args, source_dir, system)
        if not path.is_file() or not os.access(path, os.X_OK):
            die(f"--compiler 指定的文件不存在或不可执行：{path}")
        return path

    system = detect_build_system(args, source_dir)
    should_build = args.build
    if should_build is None:
        should_build = system is not None
    if should_build:
        if system is None:
            die(
                f"在 {source_dir} 没有找到 CMakeLists.txt 或 Makefile；"
                "请先用 --compiler 指定编译器，或用 --source-dir 指向构建配置目录"
            )
        run_build(args, source_dir, system)

    search_roots: list[Path] = []
    for base in (source_dir, REPO_ROOT, build_dir):
        if base not in search_roots:
            search_roots.append(base)
    for base in search_roots:
        for relative in COMPILER_CANDIDATES:
            candidate = (base / relative).resolve()
            if candidate.is_file() and os.access(candidate, os.X_OK):
                return candidate

    searched = "、".join(COMPILER_CANDIDATES)
    roots = "、".join(str(root) for root in search_roots)
    hint = (
        "没有找到编译器。请确认构建系统会生成它，"
        f"或用 --compiler 指定（已查找：{roots}，候选：{searched}）。"
    )
    if system is None and args.build_system == "auto":
        hint = "没有找到 CMakeLists.txt 或 Makefile。" + hint
    die(hint)


# ---------------------------------------------------------------------------
# 执行
# ---------------------------------------------------------------------------


class Runner:
    """执行单个测试用例；持有编译器、工具链和运行参数。"""

    def __init__(self, args: argparse.Namespace, compiler: Path, needs_toolchain: bool):
        self.args = args
        self.compiler = compiler
        self.cc: str | None = None
        self.qemu: str | None = None
        self.libtoyc: Path | None = None
        if needs_toolchain:
            self.cc = _which_or_path(args.cc, "链接器", "--cc")
            self.qemu = _which_or_path(args.qemu, "模拟器", "--qemu")
            self.libtoyc = Path(args.libtoyc).expanduser().resolve()
            if not self.libtoyc.is_file():
                die(f"找不到运行时库 libtoyc.a：{self.libtoyc}")
        self.work_root = Path(tempfile.mkdtemp(prefix="toyc-tests-"))
        self._case_ids = itertools.count()
        # 性能评分: 基准程序按源码缓存, 三组输入共用一个二进制.
        self.ref_cc: str | None = None
        self._ref_lock = threading.Lock()
        self._ref_binaries: dict[Path, tuple[Path | None, str]] = {}
        self.perf_overhead: float | None = None
        if needs_toolchain and args.perf_score:
            self.ref_cc = _which_or_path(args.ref_cc or args.cc, "基准编译器", "--ref-cc")

    def cleanup(self) -> None:
        if self.args.keep:
            return
        shutil.rmtree(self.work_root, ignore_errors=True)

    # -- 公共入口 ---------------------------------------------------------

    def run_case(self, case: TestCase) -> CaseResult:
        started = time.perf_counter()
        if case.mode in ("token", "ast"):
            detail, notes = self._run_frontend(case)
        else:
            detail, perf = self._run_asm(case)
            notes = ""
            tle = detail is not None and detail.startswith(TLE_PREFIX)
        result = CaseResult(
            case=case,
            ok=detail is None,
            elapsed=time.perf_counter() - started,
            detail=detail or "",
            notes=notes,
        )
        if case.mode == "asm":
            result.perf = perf
            result.tle = tle
        return result

    # -- 前端模式 ---------------------------------------------------------

    def _run_frontend(self, case: TestCase) -> tuple[str | None, str]:
        source = case.source.read_bytes()
        completed, error = run_process(
            [str(self.compiler), MODE_FLAGS[case.mode]],
            stdin_bytes=source,
            timeout=self.args.timeout,
            verbose=self.args.verbose,
        )
        if error:
            return error, ""

        details: list[str] = []
        # -ast 只比较输出内容，不判断编译器退出码。
        if (
            case.mode == "token"
            and not self.args.skip_compiler_exit_check
            and completed.returncode != 0
        ):
            details.append(f"编译器退出码为 {completed.returncode}，成功时应为 0")

        expected = case.expected_stdout.read_bytes()
        notes = ""
        if case.mode == "ast":
            # -ast 判定看首行 accept/reject 与后续每行开头的行号，报错信息文本不参与判定。
            failure, notes = compare_ast_result(expected, completed.stdout)
            if failure:
                details.append(failure)
        else:
            mismatch = compare_bytes(
                "标准输出", expected, completed.stdout, self.args.max_diff_lines
            )
            if mismatch:
                details.append(mismatch)

        stderr = _describe_stderr(completed.stderr, self.args.max_diff_lines)
        if stderr and details:
            details.append(f"stderr：\n{stderr}")
        elif stderr and self.args.verbose:
            # verbose 模式下，输出正确但 stderr 有诊断：只提示，不影响判定。
            print(f"    提醒：{case.name} 的 stderr 非空", file=sys.stderr)
        return ("\n".join(details) if details else None), notes

    # -- 代码生成模式 -----------------------------------------------------

    def _case_dir(self, case: TestCase) -> Path:
        safe_name = re.sub(r"[^A-Za-z0-9_.-]+", "_", case.name)
        directory = self.work_root / f"{next(self._case_ids):03d}_{safe_name}"
        directory.mkdir(parents=True, exist_ok=True)
        return directory

    def _run_asm(self, case: TestCase) -> tuple[str | None, PerfSample | None]:
        if self.cc is None or self.qemu is None or self.libtoyc is None:
            return "内部错误：代码生成用例缺少 RISC-V 工具链配置", None
        directory = self._case_dir(case)
        source = case.source.read_bytes()

        command = [str(self.compiler), "-asm"]
        if case.opt:
            command.append("-opt")
        compile_result, error = run_process(
            command,
            stdin_bytes=source,
            timeout=self.args.timeout,
            cwd=directory,
            verbose=self.args.verbose,
        )
        if error:
            return error, None
        if compile_result.returncode != 0:
            details = [f"编译失败（-asm 退出码 {compile_result.returncode}）"]
            stderr = _describe_stderr(compile_result.stderr, self.args.max_diff_lines)
            if stderr:
                details.append(f"stderr：\n{stderr}")
            return "\n".join(details), None

        assembly = compile_result.stdout
        if not assembly.strip():
            return "编译器没有输出汇编（stdout 为空）", None
        assembly_path = directory / "input.s"
        assembly_path.write_bytes(assembly)

        binary_path = directory / "input"
        link_result, error = run_process(
            [
                self.cc,
                *LINK_FLAGS,
                assembly_path.name,
                str(self.libtoyc),
                "-o",
                binary_path.name,
            ],
            timeout=self.args.timeout,
            cwd=directory,
            verbose=self.args.verbose,
        )
        if error:
            return error, None
        if link_result.returncode != 0:
            details = [f"链接失败（退出码 {link_result.returncode}）"]
            stderr = _describe_stderr(link_result.stderr, self.args.max_diff_lines)
            if stderr:
                details.append(f"stderr：\n{stderr}")
            return "\n".join(details), None

        runtime_input = case.stdin_path.read_bytes() if case.stdin_path else b""
        run_timeout = (
            self.args.perf_timeout if case.suite == "performance" else self.args.run_timeout
        )
        run_started = time.perf_counter()
        run_result, error = run_process(
            [self.qemu, str(binary_path)],
            stdin_bytes=runtime_input,
            timeout=run_timeout,
            cwd=directory,
            verbose=self.args.verbose,
        )
        student_raw = time.perf_counter() - run_started
        if error and run_result is None and error.startswith("超时"):
            return f"{TLE_PREFIX}程序运行超过 {run_timeout:g} 秒时限", None
        if error:
            return error, None

        details: list[str] = []
        if case.expected_exit is not None and run_result.returncode != case.expected_exit:
            details.append(
                f"程序退出码为 {run_result.returncode}，期望 {case.expected_exit}"
            )

        expected = case.expected_stdout.read_bytes()
        mismatch = compare_bytes(
            "程序标准输出", expected, run_result.stdout, self.args.max_diff_lines
        )
        if mismatch:
            details.append(mismatch)

        if not self.args.ignore_runtime_stderr and run_result.stderr:
            details.append(
                "程序标准错误不为空：\n"
                + _describe_stderr(run_result.stderr, self.args.max_diff_lines)
            )

        if details:
            return "\n".join(details), None

        perf = None
        if case.suite == "performance" and self.ref_cc is not None:
            perf = self._measure_reference(case, runtime_input, run_timeout, student_raw)
        return None, perf

    # -- 性能评分 ---------------------------------------------------------

    def _timed_run(
        self, binary: Path, stdin_bytes: bytes, timeout: float, cwd: Path
    ) -> tuple[subprocess.CompletedProcess[bytes] | None, str | None, float]:
        started = time.perf_counter()
        completed, error = run_process(
            [self.qemu, str(binary)],
            stdin_bytes=stdin_bytes,
            timeout=timeout,
            cwd=cwd,
            verbose=self.args.verbose,
        )
        return completed, error, time.perf_counter() - started

    def _link_reference(self, source: Path, output: Path) -> str | None:
        """用 GCC 编译 ToyC 源码并链接 libtoyc.a；成功返回 None，否则返回原因。"""
        header = output.parent / "toyc_runtime.h"
        header.write_text(RUNTIME_PROTOTYPES, encoding="utf-8")
        command = [
            self.ref_cc, *shlex.split(self.args.ref_cflags), *LINK_FLAGS, "-w",
            "-include", str(header), "-x", "c", str(source), "-x", "none",
            str(self.libtoyc), "-o", str(output),
        ]
        completed, error = run_process(
            command, timeout=self.args.timeout, verbose=self.args.verbose
        )
        if error:
            return error
        if completed.returncode != 0:
            stderr = _describe_stderr(completed.stderr, self.args.max_diff_lines)
            return f"基准程序编译失败（退出码 {completed.returncode}）：\n{stderr}"
        return None

    def _calibrate_overhead(self) -> float:
        """模拟器每次启动的固定开销：空程序跑 5 次取最小值。需持有 _ref_lock。"""
        if self.args.perf_overhead != "auto":
            return float(self.args.perf_overhead)
        directory = self.work_root / "perf_calibrate"
        directory.mkdir(parents=True, exist_ok=True)
        source = directory / "empty.c"
        source.write_text("int main(void) { return 0; }\n", encoding="utf-8")
        binary = directory / "empty"
        if self._link_reference(source, binary) is not None:
            return 0.0
        samples = []
        for _ in range(5):
            _, error, elapsed = self._timed_run(binary, b"", self.args.timeout, directory)
            if error:
                return 0.0
            samples.append(elapsed)
        return min(samples)

    def _reference_binary(self, source: Path) -> tuple[Path | None, str]:
        """同一源码只编译一次基准程序。返回 (二进制, 失败原因)。"""
        with self._ref_lock:
            if self.perf_overhead is None:
                self.perf_overhead = self._calibrate_overhead()
            cached = self._ref_binaries.get(source)
            if cached is not None:
                return cached
            directory = self.work_root / f"ref_{len(self._ref_binaries):03d}_{source.stem}"
            directory.mkdir(parents=True, exist_ok=True)
            binary = directory / "reference"
            error = self._link_reference(source, binary)
            entry = (None, error) if error else (binary, "")
            self._ref_binaries[source] = entry
            return entry

    def _measure_reference(
        self, case: TestCase, stdin_bytes: bytes, timeout: float, student_raw: float
    ) -> PerfSample | None:
        """运行 GCC 基准并与学生程序的耗时配对；基准不可用时返回带说明的样本或 None。"""
        binary, error = self._reference_binary(case.source)
        if binary is None:
            print(f"警告：{case.name} 的基准程序不可用：{error}", file=sys.stderr)
            return None
        completed, error, reference_raw = self._timed_run(
            binary, stdin_bytes, timeout, binary.parent
        )
        if error:
            print(f"警告：{case.name} 的基准程序运行失败：{error}", file=sys.stderr)
            return None

        note = ""
        if completed.stdout != case.expected_stdout.read_bytes():
            note = "基准程序输出与 .out 不一致，计时仅供参考"

        # 扣掉模拟器启动开销；至少保留 1 毫秒，避免除零或放大误差。
        overhead = self.perf_overhead or 0.0
        student = max(student_raw - overhead, 0.001)
        reference = max(reference_raw - overhead, 0.001)
        return PerfSample(
            student=student, reference=reference, student_raw=student_raw, note=note
        )


# ---------------------------------------------------------------------------
# 输出
# ---------------------------------------------------------------------------


def _styled(text: str, code: str, enabled: bool) -> str:
    return f"\033[{code}m{text}\033[0m" if enabled else text


def _tag(result: CaseResult, color: bool) -> str:
    if result.ok:
        return _styled("PASS", "32", color)
    if result.tle:
        return _styled("TLE", "33", color)
    return _styled("FAIL", "31", color)


def _use_color(args: argparse.Namespace) -> bool:
    if args.color == "always":
        return True
    if args.color == "never":
        return False
    return sys.stdout.isatty() and os.environ.get("NO_COLOR") is None


def run_cases(
    cases: Sequence[TestCase],
    runner: Runner,
    jobs: int,
    fail_fast: bool,
    color: bool,
) -> list[CaseResult]:
    results: list[CaseResult] = []

    def report(result: CaseResult) -> None:
        print(f"[{_tag(result, color)}] {result.case.name}", flush=True)
        results.append(result)

    if jobs <= 1 or fail_fast:
        for case in cases:
            result = runner.run_case(case)
            report(result)
            if fail_fast and not result.ok:
                break
        return results

    order = {id(case): index for index, case in enumerate(cases)}
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = {pool.submit(runner.run_case, case): case for case in cases}
        for future in concurrent.futures.as_completed(futures):
            report(future.result())
    results.sort(key=lambda result: order[id(result.case)])
    return results


# ---------------------------------------------------------------------------
# 日志
# ---------------------------------------------------------------------------


def _log_path(args: argparse.Namespace, mode: str) -> Path:
    return Path(args.log_dir).expanduser().resolve() / LOG_NAMES[mode]


def _log_result_line(result: CaseResult) -> str:
    elapsed = f" ({result.elapsed:.2f}s)" if result.case.mode == "asm" else ""
    status = "PASS" if result.ok else ("TLE" if result.tle else "FAIL")
    line = f"[{status}] {result.case.name}{elapsed}"
    if result.perf is not None:
        perf = result.perf
        line += (
            f"  学生 {perf.student:.3f}s / GCC {perf.reference:.3f}s"
            f"  加速比 {perf.speedup:.3f}"
        )
    return line


def perf_summary(
    results: Sequence[CaseResult], overhead: float | None
) -> tuple[list[str], str]:
    """按课程分档规则汇总性能分：全部性能用例正确才参与分档，S 取加速比几何平均。

    返回 (写进日志的若干行, 打到 stdout 的一行结论)；没有性能用例时都为空。
    """
    perf_results = [r for r in results if r.case.mode == "asm" and r.case.suite == "performance"]
    if not perf_results:
        return [], ""

    lines = ["性能评分（基准 GCC -O2，整体加速比 S = 各用例 基准耗时/学生耗时 的几何平均）："]
    if overhead is not None:
        lines.append(f"  每次运行扣除的模拟器启动开销：{overhead:.3f}s")

    failed = [r for r in perf_results if not r.ok]
    if failed:
        timed_out = sum(1 for r in failed if r.tle)
        headline = (
            f"有 {len(failed)} 个性能用例失败（其中 TLE {timed_out}），"
            f"性能项计 0 分（0.00 / {PERF_FULL_POINTS}）"
        )
        lines.append(f"  {headline}")
        return lines, headline

    missing = [r for r in perf_results if r.perf is None]
    if missing:
        headline = f"有 {len(missing)} 个性能用例没有基准计时，无法计算性能分（见 stderr 警告）"
        lines.append(f"  {headline}")
        return lines, headline

    log_sum = sum(math.log(r.perf.speedup) for r in perf_results)
    speedup = math.exp(log_sum / len(perf_results))
    percent = next(p for bound, p in PERF_TIERS if speedup >= bound)
    points = PERF_FULL_POINTS * percent / 100
    headline = (
        f"共 {len(perf_results)} 例，S = {speedup:.3f}，"
        f"性能项 {percent}%（{points:.2f} / {PERF_FULL_POINTS}）"
    )
    lines.append(f"  {headline}")

    slow = [r for r in perf_results if r.perf.student_raw > OFFICIAL_PERF_TIMEOUT]
    if slow:
        names = "、".join(r.case.name for r in slow)
        warning = (
            f"注意：{len(slow)} 例本地耗时超过官方时限 {OFFICIAL_PERF_TIMEOUT:g} 秒"
            f"（{names}），官方评测会判超时、性能项计 0 分"
        )
        lines.append(f"  {warning}")
        headline += f"；{len(slow)} 例超过官方 {OFFICIAL_PERF_TIMEOUT:g} 秒时限"
    notes = [r for r in perf_results if r.perf.note]
    for r in notes:
        lines.append(f"  {r.case.name}：{r.perf.note}")
    return lines, headline


def render_log(
    mode: str,
    compiler: Path,
    results: Sequence[CaseResult],
    elapsed: float,
    stopped_early: bool,
    summary: Sequence[str] = (),
) -> str:
    """生成单个模式的日志正文；纯文本、不带颜色控制符。"""
    passed = sum(1 for result in results if result.ok)
    failed = len(results) - passed
    timed_out = sum(1 for result in results if result.tle)
    tle_text = f"（其中 TLE {timed_out}）" if timed_out else ""
    lines = [
        f"# ToyC 编译器测试日志：{MODE_TITLES[mode]}",
        "# 由 scripts/test.py 生成，可随时删除或覆盖。",
        "",
        f"时间：{datetime.datetime.now().astimezone().strftime('%Y-%m-%d %H:%M:%S %z')}",
        f"命令：{shlex.join([sys.executable, *sys.argv])}",
        f"编译器：{compiler}",
        f"仓库根目录：{REPO_ROOT}",
        "",
        f"结果：共 {len(results)} 个用例，通过 {passed}，失败 {failed}{tle_text}，"
        f"用时 {elapsed:.2f}s",
    ]
    if stopped_early:
        lines.append("说明：--fail-fast 已提前停止，以下仅包含停止前执行的用例。")
    lines.append("")
    lines.append("-" * 72)
    for result in results:
        lines.append(_log_result_line(result))
        if not result.ok:
            detail = result.detail or "（没有更多信息）"
            for line in detail.splitlines():
                lines.append(f"    {line}")
        if result.notes:
            lines.append("    附加信息（不影响判定）：")
            for line in result.notes.splitlines():
                lines.append(f"        {line}")
    lines.append("-" * 72)
    lines.append(
        f"汇总：通过 {passed}，失败 {failed}{tle_text}，共 {len(results)}，用时 {elapsed:.2f}s"
    )
    if summary:
        lines.append("")
        lines.extend(summary)
    return "\n".join(lines) + "\n"


def save_log(
    args: argparse.Namespace,
    mode: str,
    compiler: Path,
    results: Sequence[CaseResult],
    elapsed: float,
    stopped_early: bool,
    summary: Sequence[str] = (),
) -> Path | None:
    """把某个模式的结果写入固定日志；写失败只在 stderr 提示，不影响评测。"""
    if not args.write_log:
        return None
    path = _log_path(args, mode)
    text = render_log(mode, compiler, results, elapsed, stopped_early, summary)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", encoding="utf-8", newline="\n") as handle:
            handle.write(text)
    except OSError as exc:
        print(f"警告：无法写入日志 {path}：{exc}", file=sys.stderr)
        return None
    return path


def main(argv: Sequence[str] | None = None) -> int:
    args = parse_args(argv)
    color = _use_color(args)

    modes = [args.mode] if args.mode else list(MODES)
    discovered: dict[str, list[TestCase]] = {}
    all_errors: list[str] = []
    all_warnings: list[str] = []

    for mode in modes:
        roots = args.paths if args.paths else DEFAULT_ROOTS[mode]
        cases, errors, warnings = collect_cases(mode, roots, args.opt)
        discovered[mode] = cases
        all_errors.extend(errors)
        all_warnings.extend(warnings)

    for warning in all_warnings:
        print(f"警告：{warning}", file=sys.stderr)
    if all_errors:
        for error in all_errors:
            print(f"错误：{error}", file=sys.stderr)
        return 2

    total_cases = sum(len(cases) for cases in discovered.values())
    if total_cases == 0:
        print("错误：没有找到任何测试用例。", file=sys.stderr)
        return 2

    if args.list_only:
        for mode in modes:
            for case in discovered[mode]:
                print(f"{case.mode:5s} {case.name:40s} {case.source}")
        return 0

    compiler = prepare_compiler(args)

    needs_toolchain = any(
        case.mode == "asm" for cases in discovered.values() for case in cases
    )
    runner = Runner(args, compiler, needs_toolchain)
    all_results: list[CaseResult] = []
    stopped_early = False

    try:
        for mode in modes:
            cases = discovered[mode]
            if not cases:
                save_log(args, mode, compiler, [], 0.0, False)
                continue
            mode_started = time.perf_counter()
            results = run_cases(cases, runner, args.jobs, args.fail_fast, color)
            mode_elapsed = time.perf_counter() - mode_started
            all_results.extend(results)

            stopped_early = args.fail_fast and any(
                not result.ok for result in results
            )
            summary: list[str] = []
            if mode == "asm" and args.perf_score:
                summary, headline = perf_summary(results, runner.perf_overhead)
                # 性能分是 -asm 的评测结果之一，stdout 只打一行结论，逐例计时见日志。
                if headline:
                    print(f"[PERF] {headline}", flush=True)
            save_log(args, mode, compiler, results, mode_elapsed, stopped_early, summary)
            if stopped_early:
                break
    finally:
        runner.cleanup()

    failures = [result for result in all_results if not result.ok]
    if args.keep:
        print(f"中间产物保留在：{runner.work_root}", file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
