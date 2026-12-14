"""ToyTensor 生成代码的运行时支持: 设备与随机种子, 权重初始化, 形状检查, 优化器, MNIST 读取.

生成的 Python 文件通过 import toytensor_rt as rt 使用本模块, 不依赖编译器本身.
"""

import argparse
import gzip
import math
import os
import struct
import urllib.request
from pathlib import Path

import torch
import torch.nn.functional as F

DATA_URL = "https://ossci-datasets.s3.amazonaws.com/mnist/"
DATA_FILES = {
    ("train", "images"): "train-images-idx3-ubyte.gz",
    ("train", "labels"): "train-labels-idx1-ubyte.gz",
    ("test", "images"): "t10k-images-idx3-ubyte.gz",
    ("test", "labels"): "t10k-labels-idx1-ubyte.gz",
}

device = torch.device("cpu")
source = "mnist"
root = Path(os.environ.get("TT_DATA", Path(__file__).resolve().parent.parent / "data"))
models = []
moments = {}
cache = {}


class ShapeError(RuntimeError):
    """运行时形状检查失败."""


# ---------------------------------------------------------------- 配置


def configure(device_name="cpu", data="mnist", seed=0):
    """设定设备、数据来源与随机种子, 并清空上一次运行留下的状态."""
    global device, source
    device = torch.device(device_name)
    source = data
    models.clear()
    moments.clear()
    cache.clear()
    torch.manual_seed(seed)


def parse_options():
    parser = argparse.ArgumentParser(description="运行 ToyTensor 编译出的程序")
    parser.add_argument("--device", default="cpu", help="cpu / mps / cuda")
    parser.add_argument("--data", default="mnist", choices=["mnist", "random"], help="random 不下载数据, 只用于检查程序能否跑通")
    parser.add_argument("--seed", type=int, default=0)
    args = parser.parse_args()
    configure(args.device, args.data, args.seed)


# ---------------------------------------------------------------- 权重与创建


def weight(dims, init, scale=0.02):
    """按初始化方式建一个可训练权重.

    scale 是 normal 的标准差或 uniform 的半宽. 二维权重约定写成 [输入, 输出], 与 x @ w 对应; 四维权重是 [输出, 输入, 高, 宽].
    """
    if init == "zeros":
        data = torch.zeros(dims)
    elif init == "ones":
        data = torch.ones(dims)
    elif init == "normal":
        data = torch.randn(dims) * scale
    elif init == "uniform":
        data = (torch.rand(dims) * 2 - 1) * scale
    else:
        fan_in = dims[0] if len(dims) <= 2 else math.prod(dims[1:])
        data = torch.randn(dims) * math.sqrt(2.0 / fan_in)
    return torch.nn.Parameter(data.to(device))


def register(model):
    """登记顶层实例, 优化器更新所有登记过的权重."""
    models.append(model)
    return model


def zeros(dims):
    return torch.zeros(dims, device=device)


def ones(dims):
    return torch.ones(dims, device=device)


def randn(dims):
    return torch.randn(dims, device=device)


def conv2d(x, kernel, stride, padding):
    return F.conv2d(x, kernel, stride=stride, padding=padding)


def layer_norm(x):
    return F.layer_norm(x, x.shape[-1:])


def resize(x, height, width):
    return F.interpolate(x, size=(height, width), mode="bilinear", align_corners=False)


def take_rows(x, index):
    """每个批次各取自己的若干行: x[B, V, D], index[B, S] -> [B, S, D]."""
    return x.gather(1, index.unsqueeze(-1).expand(-1, -1, x.shape[2]))


def slice(x, axis, start, end):
    """取 [start, end). PyTorch 的切片越界时会静默截断, 这里改成报错."""
    if not 0 <= start < end <= x.shape[axis]:
        raise ShapeError(f"slice 的范围 [{start}, {end}) 超出 [0, {x.shape[axis]})")
    return x.narrow(axis, start, end - start)


# ---------------------------------------------------------------- 形状检查


def check_rank(x, rank, where):
    if x.dim() != rank:
        raise ShapeError(f"{where}: 应为 {rank} 维, 实际形状是 {list(x.shape)}")


def check(x, dims, where):
    """静态分析证明不了的形状标注在这里检查. None 表示该维任意."""
    check_rank(x, len(dims), where)
    for actual, want in zip(x.shape, dims):
        if want is not None and actual != want:
            raise ShapeError(f"{where}: 实际形状 {list(x.shape)}, 应为 {dims}")
    return x


# ---------------------------------------------------------------- 优化器


def gradients(loss):
    """反向传播, 逐个给出有梯度的权重."""
    loss.backward()
    for model in models:
        for param in model.parameters():
            if param.grad is not None:
                yield param, param.grad
                param.grad = None


def unit_grad(x):
    """前向原样返回, 反向把流回 x 的总梯度缩放到单位长度."""
    if not x.requires_grad:
        return x
    x = x.view_as(x)
    x.register_hook(lambda grad: grad / (grad.norm() + 1e-8))
    return x


def sgd(loss, lr):
    """随机梯度下降. 给 data 换上新张量而不是原地修改, 这样更新前取出的值保持不变."""
    for param, grad in gradients(loss):
        param.data = param.data - lr * grad


def adam(loss, lr, beta1=0.9, beta2=0.999, eps=1e-8):
    for param, grad in gradients(loss):
        step, mean, square = moments.get(param, (0, 0.0, 0.0))
        step += 1
        mean = beta1 * mean + (1 - beta1) * grad
        square = beta2 * square + (1 - beta2) * grad * grad
        moments[param] = (step, mean, square)
        scale = (square / (1 - beta2**step)).sqrt() + eps
        param.data = param.data - lr * (mean / (1 - beta1**step)) / scale


# ---------------------------------------------------------------- 数据


def read_idx(split, kind):
    """读一个 IDX 文件, 本地没有时先下载."""
    path = root / DATA_FILES[(split, kind)]
    if not path.exists():
        root.mkdir(parents=True, exist_ok=True)
        print(f"下载 {DATA_URL}{path.name}")
        partial = path.with_suffix(".part")
        urllib.request.urlretrieve(DATA_URL + path.name, partial)
        partial.rename(path)

    raw = gzip.decompress(path.read_bytes())
    rank = raw[3]
    dims = struct.unpack(f">{rank}I", raw[4 : 4 + 4 * rank])
    return torch.frombuffer(bytearray(raw[4 + 4 * rank :]), dtype=torch.uint8).reshape(dims)


def load(split):
    """返回 (图像, 标签). 训练集按种子打乱一次, 之后按下标顺序取批次即可."""
    if split in cache:
        return cache[split]

    if source == "random":
        images = torch.rand(512, 1, 28, 28)
        labels = torch.randint(0, 10, (512,))
    else:
        images = read_idx(split, "images").float().div(255).sub(0.1307).div(0.3081).unsqueeze(1)
        labels = read_idx(split, "labels").long()
        if split == "train":
            order = torch.randperm(len(labels))
            images, labels = images[order], labels[order]
    cache[split] = (images.to(device), labels.to(device))
    return cache[split]


def take(data, start, count):
    """从 start 起取 count 个样本, 到末尾后从头接上."""
    index = torch.arange(start, start + count, device=device) % len(data)
    return data[index]


def images(split, start, count):
    return take(load(split)[0], start, count)


def labels(split, start, count):
    return take(load(split)[1], start, count)


# ---------------------------------------------------------------- 张量与权重文件


def read_tensor(name, dims):
    """读数据目录下的 name.pt 并检查形状. 读过的留在内存里, 可以在循环里反复调用."""
    key = ("file", name)
    if key not in cache:
        cache[key] = torch.load(root / f"{name}.pt", map_location=device, weights_only=True).float()
    return check(cache[key], dims, f"load {name}")


def write_file(name, data):
    path = root / f"{name}.pt"
    path.parent.mkdir(parents=True, exist_ok=True)
    torch.save(data, path)


def write_tensor(name, x):
    cache.pop(("file", name), None)
    write_file(name, x.detach().cpu().clone())


def save_weights(name):
    write_file(name, [model.state_dict() for model in models])


def load_weights(name):
    states = torch.load(root / f"{name}.pt", map_location=device, weights_only=True)
    for model, state in zip(models, states, strict=True):
        model.load_state_dict(state)


# ---------------------------------------------------------------- 输出


def show(*items):
    """print 的实现. 浮点数保留 4 位小数."""
    words = []
    for item in items:
        if isinstance(item, torch.Tensor):
            item = item.item() if item.dim() == 0 else item.detach()
        words.append(f"{item:.4f}" if isinstance(item, float) else str(item))
    print(" ".join(words), flush=True)
