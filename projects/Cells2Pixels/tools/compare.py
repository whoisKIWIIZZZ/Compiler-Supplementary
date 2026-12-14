#!/usr/bin/env python3
"""与原仓库逐项对照: 相同的权重、起点和随机数下, 比较训练一步的损失与全部权重的梯度.

用法 (先编译出 build/growing_smoke.py 与 build/texture_smoke.py, 并运行 tools/prepare.py):
    PYTHONPATH=<工具链>/runtime TT_DATA=data python3 tools/compare.py <原仓库> \
        --image chameleon.png --texture Waffle_001 [--device cuda]

ToyTensor 这边运行的就是生成的 train 函数, 只把 rt.adam 换成记录梯度后退出.
原仓库那边按 training/tasks 里训练循环的写法调用它自己的模型、渲染器和损失, 精度取 float32.
"""

import argparse
import copy
import importlib.util
import sys
from pathlib import Path
from unittest.mock import MagicMock

import numpy as np
import torch
import yaml

import toytensor_rt as rt

HERE = Path(__file__).resolve().parent.parent
SEED = 7


class Finished(Exception):
    """已经拿到一步的梯度."""


def load_program(task):
    spec = importlib.util.spec_from_file_location(task, HERE / "build" / f"{task}_smoke.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def run_ours(task, device):
    """运行生成的 train, 返回 (损失, 步数, 初始权重, 梯度)."""
    rt.configure(device, "mnist", SEED)
    program = load_program(task)
    nca, siren = rt.models
    with torch.no_grad():
        # 原本的初值是 0, 换成随机值, 否则第一步大部分梯度都是 0.
        nca.project.normal_(0, 0.002)
    weights = {name: value.clone() for model in rt.models for name, value in model.state_dict().items()}
    record = {}

    def before(module, inputs):
        # 采样起点之后重新播种, 两边从这里开始消耗同样的随机数.
        record["steps"] = inputs[1]
        torch.manual_seed(SEED)

    def capture(loss, rate):
        loss.backward()
        record["loss"] = loss.item()
        raise Finished

    nca.register_forward_pre_hook(before)
    train = next(getattr(program, name) for name in dir(program) if name.endswith("_train"))
    original, rt.adam = rt.adam, capture
    try:
        train(1, 1, 1)
    except Finished:
        pass
    rt.adam = original
    grads = {name: value.grad for model in rt.models for name, value in model.named_parameters()}
    return record["loss"], record["steps"], weights, grads


def copy_weights(weights, model, siren):
    """把我们的权重放进原仓库的模型. 线性层的权重两边互为转置."""
    with torch.no_grad():
        model.w1.weight.copy_(weights["expand"])
        model.w1.bias.copy_(weights["bias"])
        model.w2.weight.copy_(weights["project"])
        linears = [getattr(layer, "linear", layer) for layer in siren.net]
        for name, linear in zip(["first", "second", "third", "last"], linears, strict=True):
            linear.weight.copy_(weights[f"{name}.w"].T)
            linear.bias.copy_(weights[f"{name}.b"])
    return linears


def run_theirs(task, config, steps, weights, device):
    from training.common import normalize_model_grads
    from utils.misc import process_output_channels

    config = copy.deepcopy(config)
    config["precision"] = "float32"
    config["device"] = device
    if task == "growing":
        from training.tasks.growing_2d import Growing2DTask

        job = Growing2DTask(config, None)
        model, siren, _ = job._build()
        with torch.no_grad():
            loss_fn, renderer, grid = job._loss_renderer_grid()
    else:
        from training.tasks.texture_2d import Texture2DTask

        job = Texture2DTask(config, None)
        model, siren, channels, _ = job._build()
        with torch.no_grad():
            loss_fn, renderer, grid = job._loss_renderer_grid(channels)
        assert process_output_channels(config["num_channels"])[1] == channels
    loss_fn.requires_grad_(False)
    linears = copy_weights(weights, model, siren)

    x = model.seed(config["train"]["batch_size"], grid[0], grid[1])
    torch.manual_seed(SEED)
    for _ in range(steps):
        x, _ = model(x)
    image = renderer.render(x.permute(0, 2, 3, 1), siren, None, fs_shader="vanilla").permute(0, 3, 1, 2)
    if task == "growing":
        large = torch.nn.functional.interpolate(x, scale_factor=renderer.scale_factor, mode="bilinear")
        image = image * model.get_living_mask(large).float()
        # 原仓库用 randperm 逐张图选通道, 换成同一批 rand 的排序结果.
        orders = iter(torch.rand([len(x), 4], device=device).argsort(1))
        original, torch.randperm = torch.randperm, lambda *args, **kwargs: next(orders)
        loss, _, _ = loss_fn({"generated_images": image, "alpha": large[:, 3:4], "nca_state": x}, return_summary=False)
        torch.randperm = original
    else:
        # 原仓库用 numpy 选伪目标, 换成 torch 的同一个随机数流.
        original, np.random.randint = np.random.randint, lambda high: int(torch.randint(0, high, ()))
        loss, _, _ = loss_fn({"rendered_images": image, "nca_state": x}, return_summary=False)
        np.random.randint = original
    loss.backward()
    normalize_model_grads(model)

    grads = {"expand": model.w1.weight.grad, "bias": model.w1.bias.grad, "project": model.w2.weight.grad}
    for name, linear in zip(["first", "second", "third", "last"], linears, strict=True):
        grads[f"{name}.w"] = linear.weight.grad.T
        grads[f"{name}.b"] = linear.bias.grad
    return loss.item(), grads


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("--image", type=Path)
    parser.add_argument("--texture", type=Path)
    parser.add_argument("--device", default="cuda:0")
    args = parser.parse_args()
    sys.path.insert(0, str(args.repo.resolve()))
    # 原仓库会一并导入网格任务和写视频的模块, 这里用不到, 换成空模块, 免得安装它们的依赖.
    for name in ["moviepy", "moviepy.video", "moviepy.video.io", "moviepy.video.io.ffmpeg_writer",
                 "training.tasks.meshnca"]:  # fmt: skip
        sys.modules.setdefault(name, MagicMock())
    torch.backends.cuda.matmul.allow_tf32 = False

    for task, source in [("growing", args.image), ("texture", args.texture)]:
        if source is None:
            continue
        name = "growing" if task == "growing" else "pbr_texture"
        config = yaml.safe_load((args.repo / "configs" / "nca2d" / f"{name}.yaml").read_text())
        if task == "growing":
            config["loss"]["image_loss_kwargs"]["target_path"] = str(source)
        else:
            paths = config["loss"]["appearance_loss_kwargs"]["target_images_path"]
            for key in paths:
                paths[key] = str(source / f"{key}.jpg")

        ours, steps, weights, grads = run_ours(task, args.device)
        torch.cuda.empty_cache()
        theirs, wanted = run_theirs(task, config, steps, weights, args.device)
        print(f"== {task}: {steps} 步, 损失 {ours:.6f} / 原仓库 {theirs:.6f}")
        for key, grad in grads.items():
            gap = (grad - wanted[key]).norm() / wanted[key].norm()
            print(f"   {key:10s} 梯度相对误差 {gap.item():.2e}")
        torch.cuda.empty_cache()


if __name__ == "__main__":
    main()
