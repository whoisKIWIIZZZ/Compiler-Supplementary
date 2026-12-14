#!/usr/bin/env python3
"""把目标图片与感知损失的权重转换成 ToyTensor 的 load 能读取的 .pt 文件.

用法: python3 tools/prepare.py --image chameleon.png --texture Waffle_001/
图片处理与原仓库一致: losses/image_loss.py 的 imread 与 utils/misc.py 的 load_texture_image.
VGG16 权重来自 torchvision, LPIPS 的通道权重来自 lpips 包.
"""

import argparse
from pathlib import Path

import lpips
import numpy as np
import torch
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parent.parent / "data"
VGG_URL = "https://download.pytorch.org/models/vgg16-397923af.pth"
SIZE = 512
MARGIN = 128
TEXTURE_SIZE = 1024


def write(name, tensor):
    path = ROOT / f"{name}.pt"
    path.parent.mkdir(parents=True, exist_ok=True)
    torch.save(tensor.clone(), path)
    print(f"{name}.pt {list(tensor.shape)}")


def to_tensor(image):
    """PIL 图像 -> [1, C, H, W], 取值 [0, 1]."""
    return torch.from_numpy(np.float32(image) / 255.0).permute(2, 0, 1).unsqueeze(0)


def prepare_weights(vgg_path):
    if vgg_path:
        state = torch.load(vgg_path, map_location="cpu", weights_only=True)
    else:
        state = torch.hub.load_state_dict_from_url(VGG_URL, map_location="cpu")
    for key, value in state.items():
        if key.startswith("features."):
            write(f"vgg16/{key.removeprefix('features.')}", value)

    weights = Path(lpips.__file__).parent / "weights" / "v0.1" / "vgg.pth"
    for key, value in torch.load(weights, map_location="cpu", weights_only=True).items():
        write(f"lpips/{key.split('.')[0]}", value.flatten())


def prepare_image(path):
    """缩小到 512 以内, 补成正方形, 四周再留 128 像素空白. RGB 没有预乘 alpha."""
    image = Image.open(path)
    image.thumbnail((SIZE, SIZE), Image.LANCZOS)
    width, height = image.size
    gap = abs(width - height)
    if width > height:
        image = ImageOps.expand(image, (0, gap // 2, 0, (gap + 1) // 2), fill=(255, 255, 255, 0))
    elif height > width:
        image = ImageOps.expand(image, (gap // 2, 0, (gap + 1) // 2, 0), fill=(255, 255, 255, 0))
    tensor = to_tensor(image.convert("RGBA"))
    write("growing/target", torch.nn.functional.pad(tensor, [MARGIN] * 4))


def load_map(path, mode="RGB"):
    image = Image.open(path).convert(mode)
    width, height = image.size
    if width != height:
        cut = abs(width - height) // 2
        box = (cut, 0, width - cut, height) if width > height else (0, cut, width, height - cut)
        image = image.crop(box)
    return image.resize((TEXTURE_SIZE, TEXTURE_SIZE))


def prepare_texture(folder):
    """通道顺序是 albedo, hra, normal. hra 由高度、粗糙度、环境光遮蔽三张灰度图拼成."""
    folder = Path(folder)
    if (folder / "hra.jpg").exists():
        hra = load_map(folder / "hra.jpg")
    else:
        names = ["height", "roughness", "ambient_occlusion"]
        hra = Image.merge("RGB", [load_map(folder / f"{name}.jpg", "L") for name in names])
    maps = [load_map(folder / "albedo.jpg"), hra, load_map(folder / "normal.jpg")]
    write("texture/target", torch.cat([to_tensor(image) for image in maps], dim=1))


def prepare_pseudo(count=10):
    """与原仓库 _create_pseudo_targets 相同的随机序列, 写成独热矩阵."""
    np.random.seed(42)
    picks = torch.zeros(count, 3, 9)
    for pseudo in range(count):
        chosen = []
        while len(chosen) < 3:
            channel = np.random.randint(3) * 3 + np.random.randint(3)
            if channel not in chosen:
                picks[pseudo, len(chosen), channel] = 1.0
                chosen.append(channel)
    write("texture/pseudo", picks)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", help="透明背景的 PNG, 作为生长任务的目标")
    parser.add_argument("--texture", help="PBR 贴图目录, 含 albedo / normal / height / roughness 等")
    parser.add_argument("--vgg", help="本地的 vgg16-397923af.pth, 不写就下载")
    args = parser.parse_args()

    prepare_weights(args.vgg)
    if args.image:
        prepare_image(args.image)
    if args.texture:
        prepare_texture(args.texture)
        prepare_pseudo()


if __name__ == "__main__":
    main()
