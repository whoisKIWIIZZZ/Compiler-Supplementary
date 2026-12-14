# Cells2Pixels 的 ToyTensor 版

用 ToyTensor 复刻 [Neural Cellular Automata: From Cells to Pixels](https://github.com/TheDevilWillBeBee/Cells2Pixels)（SIGGRAPH 2026，参照提交 `83b21b4`）的两个二维任务。网络、渲染器、损失和训练循环都写在 `.tt` 文件里。

| 任务 | 原配置 | 程序 |
|---|---|---|
| 从一个细胞长出一张图 | `configs/nca2d/growing.yaml` | `growing_*.tt` |
| PBR 纹理合成 | `configs/nca2d/pbr_texture.yaml` | `texture_*.tt` |

**没有复刻**：网格任务 MeshNCA、三维纹理，以及原仓库标为探索性的动态纹理、辐射场和体素。它们需要网格光栅化、三维卷积或光流模型。PBR 打光渲染（只用于展示）、mp4 输出和日志后端也没有做。

## 文件

| 文件 | 内容 | 对应原文件 |
|---|---|---|
| `lib/nca.tt` | 感知、更新、`Nca` 层、溢出损失 | `models/nca2d.py`、`losses/loss.py` |
| `lib/growing_nca.tt` | 生死判断、`GrowingNca` 层 | `models/nca2d.py` |
| `lib/siren.tt` | SIREN 解码器 | `models/siren.py` |
| `lib/render.tt` | 细胞网格到像素 | `utils/render.py` 的 `Renderer2D` |
| `lib/vgg.tt` | VGG16 卷积层 | torchvision |
| `lib/lpips.tt` | LPIPS 距离 | `lpips` 包 |
| `lib/style.tt` | 最优传输风格损失 | `losses/appearance_loss.py` |
| `growing.tt`、`texture.tt` | 超参数、训练与测试 | `training/tasks/` |
| `*_train.tt`、`*_smoke.tt`、`*_test.tt` | 入口：完整训练、5 步冒烟、推理 | `train.py` |
| `tools/` | 准备数据、导出图片、与原仓库对照 | — |

## 运行

先构建编译器（见仓库根目录的 README），再准备数据。原始图片用原仓库的 `scripts/download_data.py` 下载。

```sh
python3 tools/prepare.py --image chameleon.png --texture Waffle_001
./run.sh growing_smoke.tt --device cuda --seed 42
./run.sh growing_train.tt --device cuda --seed 42      # 5 轮, 每轮 4000 步
./run.sh growing_test.tt --device cuda                 # 读取训练好的权重
python3 tools/export.py data/out/growing_test.pt data/out/growing_video.pt
```

`prepare.py` 需要 `lpips` 和 `pillow`。`run.sh` 以 `-Werror` 编译，全部形状和越界检查都必须得证，目前两个任务没有警告。

## 验证

`tools/compare.py` 让两边使用相同的权重、起点和随机数，走完整的一步训练，比较损失和每个权重的梯度（单精度，RTX 4090）：

| 任务 | NCA 步数 | ToyTensor 损失 | 原仓库损失 | 梯度最大相对误差 |
|---|---|---|---|---|
| 生长 | 56 | 1.044960 | 1.044960 | 4.9e-5 |
| 纹理 | 123 | 17.311672 | 17.311672 | 7.0e-6 |

冒烟测试使用原配置的分辨率和批大小，只走 5 步。步数固定取上限时，显存峰值为生长 29.3 GiB、纹理 23.2 GiB。日志在 `results/`。

生长任务已完整训练：种子 42，20000 步，一张 RTX 4090 用时 2 小时 10 分，损失从 1.04 降到 0.1 左右。从单个细胞迭代 512 步后，与目标图的 PSNR 为 24.3 dB（768 x 768 整图，含空白背景）。纹理任务只做了冒烟测试，没有完整训练。

## 速度

`tools/bench.py` 固定 NCA 步数（生长 64，纹理 80），在独占的 RTX 4090 上测量一步的中位耗时（毫秒），原始输出在 `results/bench.log`：

| 配置 | 生长: 本项目 / 原仓库 | 纹理: 本项目 / 原仓库 |
|---|---|---|
| 单精度 | 391 / 398 | 387 / 411 |
| 半精度 | 313 / 297 | 377 / 397 |
| 单精度 + `torch.compile` | 349 / 381 | 364 / 372 |
| 半精度 + `torch.compile` | 285 / 268 | 358 / 366 |
| 显存峰值 GiB, 单精度 | 24.3 / 24.6 | 19.0 / 29.3 |

原仓库默认是半精度。本项目的编译器目前只生成单精度代码，半精度与 `torch.compile` 由测试脚本在外面加上，用来估计改进空间。原仓库没有冻结风格损失里的 VGG，冻结后纹理任务单精度降到约 350 毫秒。

## 与原仓库的差别

- 全程单精度，没有半精度训练。
- 纹理任务每步重新计算目标图的 VGG 特征，原仓库算一次后缓存。结果相同，多花一些时间。
- 计算特征向量长度时在根号里加了 1e-20，避免零向量处的梯度变成 NaN。
- 随机数来源不同，所以同一个种子不会得到相同的训练过程。
- 权重只保留最近一轮，原仓库每轮各存一份。

## 为此增加的语言功能

- 内建函数：`sin cos abs positive detach unit_grad argsort max take_rows replace_rows resize rand arange randint load save save_weights load_weights adam_reset`。多数只是一行 PyTorch 模板。
- 权重初始化可以写尺度：`normal(s)`、`uniform(s)`。
- 切片的起点未知但终点是“起点 + k”时，能推出宽度恰好是 k，随机裁剪因此可以静态检查。
- 运行时 `toytensor_rt.py` 新增 8 个小函数，没有任何专属于本项目的代码。
