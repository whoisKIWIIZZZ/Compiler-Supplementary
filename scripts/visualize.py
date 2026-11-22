#!/usr/bin/env python3
"""ToyC 编译器前端可视化.

在 localhost:14112 上启动一个本地网页, 左侧编辑 ToyC 源码, 右侧上方展示
编译器的 stdout, 右侧下方展示 stderr. 顶部一行选择输出模式, 构建按钮重新构建,
编译按钮触发编译, 评测按钮调用 test.py 跑对应模式, -ast 模式下的树形图标按钮
可视化语法树, 窗口可拖动和缩放. 启动前先构建一次项目, 构建失败则不启动;
--no-build 跳过构建. 页面本身放在同目录的 page.html, 本文件只负责 HTTP 服务与
编译器调用.

用法:
    python3 scripts/visualize.py
    python3 scripts/visualize.py --no-build --compiler build/compiler --port 14112
"""

from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
import threading
import time
from dataclasses import dataclass
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Sequence

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD_DIR = REPO_ROOT / "build"
PAGE_PATH = Path(__file__).resolve().parent / "page.html"
TESTS_ROOT = REPO_ROOT / "tests"

# 页面上的模式键与编译器命令行开关一一对应.
MODE_FLAGS = {
    "token": "-token",
    "ast": "-ast",
    "ir": "-ir",
    "asm": "-asm",
}

# 语法树可视化不是独立模式, 由 -ast 模式下的 -dump 按钮单独触发.
DUMP_AST_FLAG = "-dump-ast"

# 评测模式与同目录 test.py 的模式开关对应; -ir 没有对应的测试集.
TEST_FLAGS = {
    "token": "-token",
    "ast": "-ast",
    "asm": "-asm",
}
TEST_SCRIPT = Path(__file__).resolve().parent / "test.py"

MAX_REQUEST_BYTES = 1 << 20
COMPILE_TIMEOUT_SECONDS = 15.0
BUILD_TIMEOUT_SECONDS = 600.0
EVALUATE_TIMEOUT_SECONDS = 1800.0


class CompilerServer(ThreadingHTTPServer):
    """保存编译器路径、构建目录与超时时间, 供每个请求线程读取."""

    daemon_threads = True

    def __init__(self, address: tuple[str, int], compiler: Path, build_dir: Path,
                 timeout: float) -> None:
        super().__init__(address, RequestHandler)
        self.compiler_path = compiler
        self.build_dir = build_dir
        self.compile_timeout = timeout
        # 同一构建目录只允许一个 cmake 构建在执行.
        self.build_lock = threading.Lock()


class RequestHandler(BaseHTTPRequestHandler):
    server: CompilerServer

    def do_GET(self) -> None:
        path = self.path.split("?", 1)[0]
        if path in ("/", "/index.html"):
            try:
                body = PAGE_PATH.read_bytes()
            except OSError as error:
                self._send_json(500, {"error": f"无法读取页面文件: {error}"})
                return
            self._send(200, body, "text/html; charset=utf-8")
            return
        self._send_json(404, {"error": "not found"})

    def do_POST(self) -> None:
        path = self.path.split("?", 1)[0]
        if path == "/build":
            self._handle_build()
            return
        if path == "/dump":
            self._handle_dump()
            return
        if path == "/evaluate":
            self._handle_evaluate()
            return
        if path == "/load-case":
            self._handle_load_case()
            return
        if path != "/compile":
            self._send_json(404, {"error": "not found"})
            return

        payload = self._read_payload()
        if payload is None:
            return

        source = payload.get("source")
        mode = payload.get("mode")
        if not isinstance(source, str) or not isinstance(mode, str):
            self._send_json(400, {"error": "source 与 mode 必须是字符串"})
            return
        if mode not in MODE_FLAGS:
            self._send_json(400, {"error": f"未知的输出模式: {mode}"})
            return

        result = self._run_compiler(source, [MODE_FLAGS[mode]])
        self._send_json(200, result)

    def _handle_dump(self) -> None:
        payload = self._read_payload()
        if payload is None:
            return

        source = payload.get("source")
        if not isinstance(source, str):
            self._send_json(400, {"error": "source 必须是字符串"})
            return

        self._send_json(200, self._run_compiler(source, [DUMP_AST_FLAG]))

    def _handle_evaluate(self) -> None:
        payload = self._read_payload()
        if payload is None:
            return

        mode = payload.get("mode")
        if not isinstance(mode, str):
            self._send_json(400, {"error": "mode 必须是字符串"})
            return
        if mode not in TEST_FLAGS:
            self._send_json(400, {"error": f"该模式没有对应的评测: {mode}"})
            return

        # 评测与构建互斥, 避免测试期间编译器被重新链接.
        with self.server.build_lock:
            result = self._run_evaluation(mode)
        self._send_json(200, result)

    def _run_evaluation(self, mode: str) -> dict[str, object]:
        started_at = time.perf_counter()
        if not TEST_SCRIPT.is_file():
            return self._evaluate_failure(f"找不到评测脚本: {TEST_SCRIPT}", started_at)

        command = [
            sys.executable,
            str(TEST_SCRIPT),
            TEST_FLAGS[mode],
            "--no-build",
            "--compiler",
            str(self.server.compiler_path),
        ]
        try:
            completed = subprocess.run(
                command,
                cwd=REPO_ROOT,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=EVALUATE_TIMEOUT_SECONDS,
                check=False,
            )
        except FileNotFoundError:
            return self._evaluate_failure(f"找不到评测脚本: {TEST_SCRIPT}", started_at)
        except subprocess.TimeoutExpired:
            timeout = EVALUATE_TIMEOUT_SECONDS
            return self._evaluate_failure(f"评测运行超过 {timeout:.0f} 秒, 已终止", started_at)
        except OSError as error:
            return self._evaluate_failure(f"无法启动评测脚本: {error}", started_at)

        elapsed_ms = (time.perf_counter() - started_at) * 1000
        return {
            "ok": completed.returncode == 0,
            "stdout": completed.stdout,
            "stderr": completed.stderr,
            "returncode": completed.returncode,
            "elapsed_ms": round(elapsed_ms, 1),
            "error": None,
        }

    @staticmethod
    def _evaluate_failure(message: str, started_at: float) -> dict[str, object]:
        elapsed_ms = (time.perf_counter() - started_at) * 1000
        return {
            "ok": False,
            "stdout": "",
            "stderr": "",
            "returncode": None,
            "elapsed_ms": round(elapsed_ms, 1),
            "error": message,
        }

    def _handle_load_case(self) -> None:
        payload = self._read_payload()
        if payload is None:
            return

        name = payload.get("name")
        if not isinstance(name, str) or not name:
            self._send_json(400, {"error": "name 必须是非空字符串"})
            return

        source_path = self._case_source(name)
        if source_path is None:
            self._send_json(404, {"error": f"找不到测试用例: {name}"})
            return

        try:
            source = source_path.read_text(encoding="utf-8")
        except OSError as error:
            self._send_json(500, {"error": f"无法读取测试用例: {error}"})
            return

        self._send_json(200, {
            "name": name,
            "path": str(source_path.relative_to(REPO_ROOT)),
            "source": source,
        })

    @staticmethod
    def _case_source(name: str) -> Path | None:
        # 性能用例名可能带 .1/.2/.3 输入编号, 源码是不带编号的 .c 文件.
        candidates = [name]
        variant = re.match(r"^(.*)\.\d+$", name)
        if variant:
            candidates.append(variant.group(1))

        tests_root = TESTS_ROOT.resolve()
        for candidate in candidates:
            path = (tests_root / (candidate + ".c")).resolve()
            if path.is_file() and tests_root in path.parents:
                return path
        return None

    def _handle_build(self) -> None:
        with self.server.build_lock:
            result = build_project(self.server.build_dir)
        self._send_json(200, {
            "ok": result.ok,
            "stdout": result.stdout,
            "stderr": result.stderr,
            "error": result.error,
            "elapsed_ms": result.elapsed_ms,
        })

    def _read_payload(self) -> dict[str, object] | None:
        raw_length = self.headers.get("Content-Length")
        if raw_length is None:
            self._send_json(411, {"error": "缺少 Content-Length"})
            return None
        try:
            length = int(raw_length)
        except ValueError:
            self._send_json(400, {"error": "Content-Length 不合法"})
            return None
        if length < 0 or length > MAX_REQUEST_BYTES:
            self._send_json(413, {"error": "请求体过大"})
            return None

        try:
            payload = json.loads(self.rfile.read(length))
        except (json.JSONDecodeError, UnicodeDecodeError):
            self._send_json(400, {"error": "请求体不是合法的 JSON"})
            return None
        if not isinstance(payload, dict):
            self._send_json(400, {"error": "请求体必须是 JSON 对象"})
            return None
        return payload

    def _run_compiler(self, source: str, flags: list[str]) -> dict[str, object]:
        command = [str(self.server.compiler_path), *flags]
        started_at = time.perf_counter()
        try:
            completed = subprocess.run(
                command,
                input=source,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=self.server.compile_timeout,
                check=False,
            )
        except FileNotFoundError:
            return self._failure(f"找不到编译器: {self.server.compiler_path}", started_at)
        except subprocess.TimeoutExpired:
            timeout = self.server.compile_timeout
            return self._failure(f"编译器运行超过 {timeout:.0f} 秒, 已终止", started_at)
        except OSError as error:
            return self._failure(f"无法启动编译器: {error}", started_at)

        elapsed_ms = (time.perf_counter() - started_at) * 1000
        return {
            "stdout": completed.stdout,
            "stderr": completed.stderr,
            "returncode": completed.returncode,
            "elapsed_ms": round(elapsed_ms, 1),
            "error": None,
        }

    @staticmethod
    def _failure(message: str, started_at: float) -> dict[str, object]:
        elapsed_ms = (time.perf_counter() - started_at) * 1000
        return {
            "stdout": "",
            "stderr": "",
            "returncode": None,
            "elapsed_ms": round(elapsed_ms, 1),
            "error": message,
        }

    def _send_json(self, status: int, payload: dict[str, object]) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self._send(status, body, "application/json; charset=utf-8")

    def _send(self, status: int, body: bytes, content_type: str) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass


@dataclass
class BuildResult:
    """一次构建的结果. error 非空表示没有构建成功, stdout 与 stderr 是原始输出."""

    ok: bool
    stdout: str
    stderr: str
    error: str | None
    elapsed_ms: float


def build_project(build_dir: Path) -> BuildResult:
    """构建 CMake 工程, 记录耗时与命令输出. 失败时在 error 里说明原因.

    构建目录还没有 CMakeCache.txt 时先配置, 再执行增量构建.
    """
    started_at = time.perf_counter()
    cmake = shutil.which("cmake")
    if cmake is None:
        return _build_failure(
            "找不到 cmake, 请先安装, 或用 --no-build 跳过构建", "", "", started_at
        )

    commands: list[list[str]] = []
    if not (build_dir / "CMakeCache.txt").is_file():
        commands.append([cmake, "-S", str(REPO_ROOT), "-B", str(build_dir)])
    commands.append([cmake, "--build", str(build_dir), "--parallel"])

    stdout_parts: list[str] = []
    stderr_parts: list[str] = []
    for command in commands:
        print(f"构建: {' '.join(command)}", flush=True)
        try:
            completed = subprocess.run(
                command,
                cwd=REPO_ROOT,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=BUILD_TIMEOUT_SECONDS,
                check=False,
            )
        except subprocess.TimeoutExpired:
            message = f"构建超时（超过 {BUILD_TIMEOUT_SECONDS:.0f} 秒）: {' '.join(command)}"
            return _build_failure(
                message, "".join(stdout_parts), "".join(stderr_parts), started_at
            )
        except OSError as error:
            message = f"无法执行构建命令 {command[0]}: {error}"
            return _build_failure(
                message, "".join(stdout_parts), "".join(stderr_parts), started_at
            )

        stdout_parts.append(completed.stdout)
        stderr_parts.append(completed.stderr)
        if completed.returncode != 0:
            message = f"构建失败（退出码 {completed.returncode}）: {' '.join(command)}"
            return _build_failure(
                message, "".join(stdout_parts), "".join(stderr_parts), started_at
            )

    elapsed_ms = (time.perf_counter() - started_at) * 1000
    return BuildResult(
        True, "".join(stdout_parts), "".join(stderr_parts), None, round(elapsed_ms, 1)
    )


def _build_failure(message: str, stdout: str, stderr: str,
                   started_at: float) -> BuildResult:
    elapsed_ms = (time.perf_counter() - started_at) * 1000
    return BuildResult(False, stdout, stderr, message, round(elapsed_ms, 1))


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="ToyC 编译器前端可视化: 在 localhost:14112 上提供源码编辑与编译结果展示.",
    )
    parser.add_argument(
        "--build-dir", default=str(DEFAULT_BUILD_DIR),
        help="CMake 构建目录（默认 build/）",
    )
    parser.add_argument(
        "--no-build", action="store_true",
        help="跳过启动前的构建",
    )
    parser.add_argument(
        "--compiler", default=None,
        help="编译器可执行文件路径（默认 <构建目录>/compiler）",
    )
    parser.add_argument(
        "--host", default="127.0.0.1",
        help="监听地址（默认 127.0.0.1, 仅本机可访问）",
    )
    parser.add_argument(
        "--port", type=int, default=14112,
        help="监听端口（默认 14112）",
    )
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    args = parse_args(argv)
    build_dir = Path(args.build_dir).expanduser().resolve()

    if not args.no_build:
        result = build_project(build_dir)
        if not result.ok:
            print(result.error or "构建失败", file=sys.stderr)
            output = (result.stdout + result.stderr).strip()
            if output:
                print(output, file=sys.stderr)
            return 2
        print("构建完成.", flush=True)

    if args.compiler is not None:
        compiler = Path(args.compiler).expanduser().resolve()
    else:
        compiler = build_dir / "compiler"

    if not compiler.is_file():
        print(f"警告: 找不到编译器 {compiler}", file=sys.stderr)
        print("页面仍会启动, 但编译请求会返回错误.", file=sys.stderr, flush=True)

    try:
        server = CompilerServer(
            (args.host, args.port), compiler, build_dir, COMPILE_TIMEOUT_SECONDS
        )
    except OSError as error:
        print(f"无法监听 {args.host}:{args.port}: {error}", file=sys.stderr)
        return 2

    display_host = "localhost" if args.host in ("127.0.0.1", "::1") else args.host
    print(f"ToyC 编译器前端: http://{display_host}:{args.port}/")
    print(f"编译器: {compiler}")
    print("按 Ctrl+C 停止.", flush=True)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print()
        print("已停止.")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
