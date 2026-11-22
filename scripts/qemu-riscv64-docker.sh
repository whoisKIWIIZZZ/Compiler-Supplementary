#!/bin/sh
# macOS 上 qemu-riscv64 的替身: 借 Docker Desktop 自带的跨架构模拟运行静态链接的 RISC-V ELF.
#
# 用法 (与 qemu-riscv64 相同, 第一个参数是可执行文件):
#   scripts/qemu-riscv64-docker.sh ./a.out < input
#   python3 scripts/test.py --qemu scripts/qemu-riscv64-docker.sh
#   TOYC_QEMU=scripts/qemu-riscv64-docker.sh python3 scripts/test.py -asm
#
# 原理: Docker Desktop 的虚拟机注册了 QEMU 用户态模拟, 在任意 arm64 容器里直接执行
# RISC-V 程序就会被自动转给模拟器. 测试程序以 -nostdlib -static 链接 libtoyc.a,
# 直接发 Linux 系统调用, 所以普通的 ubuntu 镜像即可, 不需要 RISC-V 的库.
# stdin / stdout / 退出码经 docker exec -i 原样透传.
#
# 前提:
#   · Docker Desktop 已启动; 首次使用前 docker pull ubuntu:24.04.
#   · 可执行文件与当前目录在 /Users 或 /private 下 (macOS 的 /var、/tmp 都在 /private 下).
#   · 若报 exec format error, 先注册一次模拟器:
#       docker run --privileged --rm tonistiigi/binfmt --install riscv64
#
# 常驻容器名为 rvq, 用完可以 docker rm -f rvq 删掉.
# 环境变量 TOYC_RUN_TIMEOUT (秒) 限制程序在容器内的运行时间, test.py 会自动设置.

if [ $# -lt 1 ]; then
    echo "usage: $0 <riscv64-elf> [args...]" >&2
    exit 2
fi

container=rvq
image=ubuntu:24.04

# 容器不在运行就新建一个. 目录按原路径挂进去, 宿主机路径在容器里同样有效.
if ! docker ps --format '{{.Names}}' | grep -qx "$container"; then
    docker rm -f "$container" >/dev/null 2>&1
    docker run -d --init --name "$container" \
        -v /private:/private -v /Users:/Users \
        "$image" sleep infinity >/dev/null || exit 125
fi

# 换成不含符号链接的绝对路径: /var/folders/... 实际是 /private/var/folders/....
binary=$(cd "$(dirname "$1")" && pwd -P)/$(basename "$1")
shift

# test.py 超时只能杀掉 docker 客户端, 容器里的程序要靠 timeout 自己结束.
# 时限由调用方经 TOYC_RUN_TIMEOUT (秒) 传入, 默认 600 秒兜底.
limit=${TOYC_RUN_TIMEOUT:-600}

exec docker exec -i -w "$(pwd -P)" "$container" timeout -s KILL "$limit" "$binary" "$@"
