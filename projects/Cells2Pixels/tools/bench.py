#!/usr/bin/env python3
"""测量训练一步的耗时与显存峰值, 比较本项目与原仓库. 一个进程只测一种配置.

用法: PYTHONPATH=<工具链>/runtime TT_DATA=data python3 tools/bench.py <任务> <配置> \
          [--repo 原仓库] [--source 目标图或贴图目录] [--program 生成的 Python 文件]
任务: growing 或 texture. 配置由 "-" 连接:
  ours / theirs   本项目 / 原仓库
  fp32 / amp      单精度 / 混合精度 (原仓库用自带的 fp16, 本项目由本脚本把两个网络改成 bf16)
  frozen          只用于原仓库: 冻结损失函数里的 VGG, 不再为它计算梯度
  compile         再用 torch.compile 编译 NCA 的一步与 SIREN
两边的 NCA 步数固定成同一个值, 跑 STEPS 步, 去掉前 WARMUP 步后取中位数. 不写任何文件.
同一张卡上有别的进程时计时不可信, 输出里会注明. 加 --profile 时改为列出最耗时的算子.
"""

import argparse
import os
import re
import statistics
import subprocess
import sys
import time
import types
from pathlib import Path
from unittest.mock import MagicMock

import torch
import yaml
from torch.nn.utils.stateless import _reparametrize_module

STEPS = 30
WARMUP = 10
ROLLOUT = {"growing": 64, "texture": 80}


class Finished(Exception):
    """已经测够步数."""


def count_others():
    """同一张卡上其他计算进程的个数."""
    command = ["nvidia-smi", "-i", os.environ.get("CUDA_VISIBLE_DEVICES", "0"),
               "--query-compute-apps=pid", "--format=csv,noheader"]  # fmt: skip
    pids = subprocess.run(command, capture_output=True, text=True).stdout.split()
    return len([pid for pid in pids if int(pid) != os.getpid()])


others = []
profiler = torch.profiler.profile(activities=[torch.profiler.ProfilerActivity.CUDA, torch.profiler.ProfilerActivity.CPU])


def make_clock(step, profile=False):
    """包住更新权重的函数, 每次更新后记下时刻, 测够后抛出 Finished."""
    marks = []

    def timed(*args, **kwargs):
        result = step(*args, **kwargs)
        torch.cuda.synchronize()
        marks.append(time.perf_counter())
        if len(marks) == WARMUP:
            torch.cuda.reset_peak_memory_stats()
            others.append(count_others())
            marks[-1] = time.perf_counter()
            if profile:
                profiler.start()
        if profile and len(marks) == WARMUP + 3:
            profiler.stop()
            raise Finished
        if len(marks) > STEPS:
            raise Finished
        return result

    return timed, marks


def lower_precision(model):
    """让一个网络以 bf16 计算. 生成的代码把偏置写成单独的加法, 只套 autocast 会被单精度的偏置
    提升回单精度, 所以权重也要一起转换. 梯度经过类型转换后仍以单精度累加到原来的权重上."""
    forward = model.forward

    def wrapped(*inputs):
        weights = {name: value.to(torch.bfloat16) for name, value in model.named_parameters()}
        with torch.autocast("cuda", dtype=torch.bfloat16), _reparametrize_module(model, weights):
            return forward(*inputs).float()

    return wrapped


def run_ours(args, options):
    import toytensor_rt as rt

    rt.configure("cuda", "mnist", 42)
    # 只把决定 NCA 步数的那次 randint 换成常数, 裁剪位置仍然随机.
    code, count = re.subn(r"torch\.randint\(32, \d+, \(\)\)", str(ROLLOUT[args.task]), args.program.read_text())
    assert count == 1
    program = types.ModuleType(args.task)
    exec(compile(code, str(args.program), "exec"), program.__dict__)
    rt.write_tensor = lambda *args: None
    rt.adam, marks = make_clock(rt.adam, args.profile)
    if "compile" in options:
        for name in dir(program):
            if name.endswith(("_update", "_living_mask")):
                setattr(program, name, torch.compile(getattr(program, name)))
        rt.models[1].forward = torch.compile(rt.models[1].forward)
    if "amp" in options:
        for model in rt.models:
            model.forward = lower_precision(model)
    train = next(getattr(program, name) for name in dir(program) if name.endswith("_train"))
    try:
        train(1, STEPS + 5, 1000)
    except Finished:
        pass
    return marks


def run_theirs(args, options):
    sys.path.insert(0, str(args.repo.resolve()))
    for name in ["moviepy", "moviepy.video", "moviepy.video.io", "moviepy.video.io.ffmpeg_writer",
                 "training.tasks.meshnca"]:  # fmt: skip
        sys.modules.setdefault(name, MagicMock())
    name = "growing" if args.task == "growing" else "pbr_texture"
    config = yaml.safe_load((args.repo / "configs" / "nca2d" / f"{name}.yaml").read_text())
    config["precision"] = "float16" if "amp" in options else "float32"
    config["train"]["step_range"] = [ROLLOUT[args.task], ROLLOUT[args.task] + 1]
    # 第 0 步的 PBR 预览图与训练无关, 而且在 fp16 下会因数据类型不一致而报错.
    config["train"]["pbr_training"] = False
    if args.task == "growing":
        import training.tasks.growing_2d as module

        config["loss"]["image_loss_kwargs"]["target_path"] = str(args.source)
        job = module.Growing2DTask(config, MagicMock())
    else:
        import training.tasks.texture_2d as module

        paths = config["loss"]["appearance_loss_kwargs"]["target_images_path"]
        for key in paths:
            paths[key] = str(args.source / f"{key}.jpg")
        job = module.Texture2DTask(config, MagicMock())

    module.optimizer_scheduler_step, marks = make_clock(
        module.optimizer_scheduler_step, args.profile
    )
    module.save_checkpoint = lambda *args, **kwargs: None
    if "frozen" in options:
        build_loss = job._loss_renderer_grid

        def frozen(*args):
            loss, *rest = build_loss(*args)
            # 各项损失放在普通字典里, 对 loss 整体调用 requires_grad_ 不会传到它们.
            for part in loss.loss_mapper.values():
                if isinstance(part, torch.nn.Module):
                    part.requires_grad_(False)
            return loss, *rest

        job._loss_renderer_grid = frozen
    if "compile" in options:
        build = job._build

        def compiled(*args, **kwargs):
            model, siren, *rest = build(*args, **kwargs)
            model.forward = torch.compile(model.forward)
            siren.forward = torch.compile(siren.forward)
            return model, siren, *rest

        job._build = compiled
    try:
        job.train()
    except Finished:
        pass
    return marks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("task", choices=["growing", "texture"])
    parser.add_argument("setup")
    parser.add_argument("--repo", type=Path)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--program", type=Path)
    parser.add_argument("--profile", action="store_true")
    args = parser.parse_args()
    options = args.setup.split("-")

    marks = run_ours(args, options) if "ours" in options else run_theirs(args, options)
    if args.profile:
        print(profiler.key_averages().table(sort_by="self_device_time_total", row_limit=22, max_name_column_width=44))
        return
    others.append(count_others())
    gaps = [b - a for a, b in zip(marks[WARMUP:], marks[WARMUP + 1 :])]
    gaps = sorted(gap * 1000 for gap in gaps)
    peak = torch.cuda.max_memory_allocated() / 2**30
    print(
        f"[bench] {args.task} {args.setup}: 中位数 {statistics.median(gaps):.1f} ms/步, "
        f"范围 {gaps[0]:.1f}-{gaps[-1]:.1f}, 显存峰值 {peak:.1f} GiB"
        + (", 注意: 同卡有其他进程" if any(others) else ""),
        flush=True,
    )


if __name__ == "__main__":
    main()
