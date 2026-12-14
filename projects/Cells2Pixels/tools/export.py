#!/usr/bin/env python3
"""把 ToyTensor 程序 save 出来的图像张量转成 PNG 或 GIF.

用法: python3 tools/export.py data/out/growing_test.pt ...
[1, C, H, W] 存成 PNG: 4 通道当作预乘过 alpha 的 RGBA, 叠到白底; 9 通道拆成三张贴图横向排列.
[N, 3, H, W] 且 N > 1 时存成 GIF.
"""

import sys
from pathlib import Path

import torch
from PIL import Image


def to_image(x):
    """[3, H, W] -> PIL 图像."""
    return Image.fromarray((x.clamp(0, 1) * 255).byte().permute(1, 2, 0).numpy())


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    for name in sys.argv[1:]:
        path = Path(name)
        x = torch.load(path, map_location="cpu", weights_only=True)
        if len(x) > 1:
            frames = [to_image(frame) for frame in x]
            target = path.with_suffix(".gif")
            frames[0].save(target, save_all=True, append_images=frames[1:], duration=33, loop=0)
        else:
            x = x[0]
            if len(x) == 4:
                x = x[:3] + (1 - x[3:])
            target = path.with_suffix(".png")
            to_image(torch.cat(list(x.split(3)), dim=2)).save(target)
        print(target)


if __name__ == "__main__":
    main()
