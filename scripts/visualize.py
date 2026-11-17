#!/usr/bin/env python3
"""ToyC 编译器前端可视化.

在 localhost:14112 上启动一个本地网页, 左侧编辑 ToyC 源码, 右侧上方展示
编译器的 stdout, 右侧下方展示 stderr. 顶部一行选择输出模式并触发编译.
启动前先构建一次项目, 构建失败则不启动; --no-build 可以跳过构建.

用法:
    python3 scripts/visualize.py
    python3 scripts/visualize.py --no-build --compiler build/compiler --port 14112
"""

from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Sequence

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD_DIR = REPO_ROOT / "build"

# 页面上的模式键与编译器命令行开关一一对应.
MODE_FLAGS = {
    "token": "-token",
    "ast": "-ast",
    "dump-ast": "-dump-ast",
    "ir": "-ir",
    "asm": "-asm",
}

MAX_REQUEST_BYTES = 1 << 20
COMPILE_TIMEOUT_SECONDS = 15.0
BUILD_TIMEOUT_SECONDS = 600.0

PAGE = r"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ToyC 编译器前端</title>
<style>
:root {
  color-scheme: dark;
  --bg: #0e1117;
  --panel: #161a23;
  --panel-head: #1c2130;
  --border: #2a3040;
  --text: #d8deea;
  --muted: #8b93a7;
  --accent: #4c9aff;
  --ok: #3fb950;
  --err: #f85149;
  --mono: "SFMono-Regular", "JetBrains Mono", "Cascadia Code", Consolas, monospace;
}
* { box-sizing: border-box; }
html, body { height: 100%; }
body {
  margin: 0;
  overflow: hidden;
  background: var(--bg);
  color: var(--text);
  font: 14px/1.5 system-ui, "Segoe UI", "PingFang SC", "Microsoft YaHei", sans-serif;
}
.app {
  display: grid;
  grid-template-rows: auto minmax(0, 1fr);
  height: 100vh;
  height: 100dvh;
}
.toolbar {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 14px;
  padding: 10px 14px;
  border-bottom: 1px solid var(--border);
  background: var(--panel);
}
.brand {
  display: flex;
  align-items: center;
  gap: 8px;
  font-weight: 600;
  letter-spacing: 0.01em;
}
.brand::before {
  content: "";
  width: 9px;
  height: 9px;
  border-radius: 50%;
  background: var(--accent);
  box-shadow: 0 0 12px var(--accent);
}
.modes {
  display: flex;
  gap: 4px;
  margin: 0;
  padding: 2px;
  border: 1px solid var(--border);
  border-radius: 9px;
  background: var(--bg);
}
.modes label { position: relative; cursor: pointer; }
.modes input { position: absolute; opacity: 0; pointer-events: none; }
.modes span {
  display: block;
  padding: 5px 11px;
  border-radius: 7px;
  color: var(--muted);
  font-family: var(--mono);
  font-size: 13px;
  transition: background 0.12s ease, color 0.12s ease;
}
.modes label:hover span { color: var(--text); }
.modes input:checked + span { background: #27324a; color: #fff; }
.modes input:focus-visible + span { outline: 2px solid var(--accent); }
#compile {
  border: 0;
  border-radius: 8px;
  padding: 8px 20px;
  background: var(--accent);
  color: #07111f;
  font: inherit;
  font-weight: 600;
  cursor: pointer;
}
#compile:hover { filter: brightness(1.08); }
#compile:disabled { opacity: 0.6; cursor: progress; }
.status {
  margin-left: auto;
  color: var(--muted);
  font-family: var(--mono);
  font-size: 12px;
  white-space: nowrap;
}
.status[data-kind="ok"] { color: var(--ok); }
.status[data-kind="error"] { color: var(--err); }
.status[data-kind="busy"] { color: var(--accent); }
.workspace {
  display: grid;
  grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
  gap: 10px;
  min-height: 0;
  padding: 10px;
}
.right {
  display: grid;
  grid-template-rows: minmax(0, 3fr) minmax(0, 2fr);
  gap: 10px;
  min-height: 0;
}
.pane {
  display: flex;
  flex-direction: column;
  min-width: 0;
  min-height: 0;
  overflow: hidden;
  border: 1px solid var(--border);
  border-radius: 10px;
  background: var(--panel);
}
.pane-head {
  display: flex;
  justify-content: space-between;
  gap: 8px;
  padding: 7px 12px;
  border-bottom: 1px solid var(--border);
  background: var(--panel-head);
  color: var(--muted);
  font-size: 12px;
}
.pane-head .hint { font-family: var(--mono); opacity: 0.8; }
textarea, pre {
  flex: 1;
  min-height: 0;
  margin: 0;
  padding: 12px;
  border: 0;
  background: transparent;
  color: var(--text);
  font: 13px/1.6 var(--mono);
  tab-size: 4;
}
textarea { resize: none; outline: none; caret-color: var(--accent); }
pre {
  overflow: auto;
  white-space: pre-wrap;
  overflow-wrap: anywhere;
}
pre:empty::before {
  content: attr(data-empty);
  color: var(--muted);
}
#stderr { color: #ffb4ad; }
.sr-only {
  position: absolute;
  width: 1px;
  height: 1px;
  overflow: hidden;
  clip: rect(0 0 0 0);
  white-space: nowrap;
}
@media (max-width: 900px) {
  body { overflow: auto; }
  .app { height: auto; min-height: 100vh; min-height: 100dvh; }
  .workspace { grid-template-columns: 1fr; }
  .source-pane { min-height: 50vh; }
  .right { grid-template-rows: auto auto; }
  .right .pane { min-height: 200px; }
  .status { margin-left: 0; }
}
</style>
</head>
<body>
<div class="app">
  <header class="toolbar">
    <div class="brand">ToyC 编译器前端</div>
    <fieldset class="modes">
      <legend class="sr-only">输出模式</legend>
      <label><input type="radio" name="mode" value="token"><span>-token</span></label>
      <label><input type="radio" name="mode" value="ast" checked><span>-ast</span></label>
      <label><input type="radio" name="mode" value="dump-ast"><span>-dump-ast</span></label>
      <label><input type="radio" name="mode" value="ir"><span>-ir</span></label>
      <label><input type="radio" name="mode" value="asm"><span>-asm</span></label>
    </fieldset>
    <button id="compile" type="button">编译</button>
    <span id="status" class="status" role="status">就绪</span>
  </header>
  <main class="workspace">
    <section class="pane source-pane">
      <div class="pane-head">
        <span>源码</span>
        <span class="hint">stdin · Ctrl+Enter 编译</span>
      </div>
      <textarea id="source" spellcheck="false" autocomplete="off"
        placeholder="在此输入 ToyC 源码…"></textarea>
    </section>
    <div class="right">
      <section class="pane">
        <div class="pane-head">
          <span>标准输出</span>
          <span class="hint">stdout</span>
        </div>
        <pre id="stdout" data-empty="（空）"></pre>
      </section>
      <section class="pane">
        <div class="pane-head">
          <span>标准错误</span>
          <span class="hint">stderr</span>
        </div>
        <pre id="stderr" data-empty="（空）"></pre>
      </section>
    </div>
  </main>
</div>
<script>
const sourceInput = document.getElementById("source");
const stdoutView = document.getElementById("stdout");
const stderrView = document.getElementById("stderr");
const compileButton = document.getElementById("compile");
const statusView = document.getElementById("status");

const STORAGE_KEY = "toyc.frontend.v1";
const SAMPLE_SOURCE = `int abs(int x) {
    if (x < 0) {
        return -x;
    }
    return x;
}

int main() {
    int sum = 0;
    int i = 0;
    while (i <= 3) {
        if (i == 2) {
            i = i + 1;
            continue;
        }
        sum = sum + abs(i - 2);
        i = i + 1;
    }
    putint(sum);
    return 0;
}
`;

function currentMode() {
  const checked = document.querySelector('input[name="mode"]:checked');
  return checked ? checked.value : "ast";
}

function setStatus(text, kind) {
  statusView.textContent = text;
  if (kind) {
    statusView.dataset.kind = kind;
  } else {
    delete statusView.dataset.kind;
  }
}

function persist() {
  try {
    localStorage.setItem(STORAGE_KEY, JSON.stringify({
      source: sourceInput.value,
      mode: currentMode(),
    }));
  } catch (error) {
    // 隐私模式或存储被禁用时忽略, 不影响编译.
  }
}

function restore() {
  sourceInput.value = SAMPLE_SOURCE;
  try {
    const saved = JSON.parse(localStorage.getItem(STORAGE_KEY) || "null");
    if (saved && typeof saved.source === "string") {
      sourceInput.value = saved.source;
    }
    if (saved && typeof saved.mode === "string") {
      const input = document.querySelector(
        `input[name="mode"][value="${saved.mode}"]`
      );
      if (input) {
        input.checked = true;
      }
    }
  } catch (error) {
    // 保存的内容损坏时退回默认示例.
  }
}

async function compile() {
  compileButton.disabled = true;
  setStatus("编译中…", "busy");
  const startedAt = performance.now();
  try {
    const response = await fetch("/compile", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ source: sourceInput.value, mode: currentMode() }),
    });
    const data = await response.json();
    if (!response.ok) {
      throw new Error(data.error || `HTTP ${response.status}`);
    }
    stdoutView.textContent = data.stdout || "";
    stderrView.textContent = data.error || data.stderr || "";
    const elapsed = typeof data.elapsed_ms === "number"
      ? data.elapsed_ms
      : performance.now() - startedAt;
    if (data.error) {
      setStatus(`失败 · ${elapsed.toFixed(0)} ms`, "error");
    } else {
      const kind = data.returncode === 0 ? "ok" : "error";
      setStatus(`退出码 ${data.returncode} · ${elapsed.toFixed(0)} ms`, kind);
    }
    persist();
  } catch (error) {
    stdoutView.textContent = "";
    stderrView.textContent = String(error && error.message ? error.message : error);
    setStatus("请求失败", "error");
  } finally {
    compileButton.disabled = false;
  }
}

compileButton.addEventListener("click", compile);

sourceInput.addEventListener("input", persist);
sourceInput.addEventListener("keydown", (event) => {
  if ((event.ctrlKey || event.metaKey) && event.key === "Enter") {
    event.preventDefault();
    compile();
  }
  if (event.key === "Tab" && !event.shiftKey) {
    event.preventDefault();
    sourceInput.setRangeText("    ", sourceInput.selectionStart,
      sourceInput.selectionEnd, "end");
    persist();
  }
});

document.querySelectorAll('input[name="mode"]').forEach((input) => {
  input.addEventListener("change", persist);
});

restore();
</script>
</body>
</html>
"""


class CompilerServer(ThreadingHTTPServer):
    """保存编译器路径与超时时间, 供每个请求线程读取."""

    daemon_threads = True

    def __init__(self, address: tuple[str, int], compiler: Path, timeout: float) -> None:
        super().__init__(address, RequestHandler)
        self.compiler_path = compiler
        self.compile_timeout = timeout


class RequestHandler(BaseHTTPRequestHandler):
    server: CompilerServer

    def do_GET(self) -> None:
        path = self.path.split("?", 1)[0]
        if path in ("/", "/index.html"):
            self._send(200, PAGE.encode("utf-8"), "text/html; charset=utf-8")
            return
        self._send_json(404, {"error": "not found"})

    def do_POST(self) -> None:
        path = self.path.split("?", 1)[0]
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

        result = self._run_compiler(source, mode)
        self._send_json(200, result)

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

    def _run_compiler(self, source: str, mode: str) -> dict[str, object]:
        command = [str(self.server.compiler_path), MODE_FLAGS[mode]]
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


def build_project(build_dir: Path) -> str | None:
    """构建 CMake 工程. 成功返回 None, 失败返回带构建输出的错误说明.

    构建目录还没有 CMakeCache.txt 时先配置, 再执行增量构建.
    """
    cmake = shutil.which("cmake")
    if cmake is None:
        return "找不到 cmake, 请先安装, 或用 --no-build 跳过构建"

    commands: list[list[str]] = []
    if not (build_dir / "CMakeCache.txt").is_file():
        commands.append([cmake, "-S", str(REPO_ROOT), "-B", str(build_dir)])
    commands.append([cmake, "--build", str(build_dir), "--parallel"])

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
            return f"构建超时（超过 {BUILD_TIMEOUT_SECONDS:.0f} 秒）: {' '.join(command)}"
        except OSError as error:
            return f"无法执行构建命令 {command[0]}: {error}"

        if completed.returncode != 0:
            output = (completed.stdout + completed.stderr).strip()
            return f"构建失败（退出码 {completed.returncode}）:\n{output}"
    return None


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
        error = build_project(build_dir)
        if error is not None:
            print(error, file=sys.stderr)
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
            (args.host, args.port), compiler, COMPILE_TIMEOUT_SECONDS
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
