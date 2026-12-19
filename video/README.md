# ToyTensor 演示视频

**[打开完整视频](renders/ToyTensor-Qwen3.mp4)** · [下载 MP4](https://github.com/whoisKIWIIZZZ/Compiler-Supplementary/raw/refs/heads/main/video/renders/ToyTensor-Qwen3.mp4) · [阅读研究报告](../main.pdf)

全片 4 分 58 秒，约 32 MB，1080p、30 fps。视频自带中文旁白和字幕。若 GitHub 文件页没有显示播放器，可直接下载到本地观看。

## 章节

| 时间 | 内容 |
| --- | --- |
| 00:00 | 注意力计算中少写一次转置，为什么程序还能运行？ |
| 00:40 | 从词法分析、语法树到带形状信息的中间表示 |
| 01:29 | 生成 PyTorch 代码，用相同输入验证结果 |
| 01:42 | [跨文件下标检查](../examples/bounds/check.tt)，把表从 10 行缩到 5 行 |
| 02:01 | [矩阵链优化](../examples/lowrank.tt)，比较中间矩阵大小和实际耗时 |
| 03:01 | 对照 5000 个变异程序的静态检查与运行结果 |
| 03:30 | [Cells2Pixels](../projects/Cells2Pixels/README.md) 的图像生长与 PBR 纹理合成 |
| 03:57 | 变色龙从单个细胞逐步长成，与目标图对照 |
| 04:30 | 为什么指令减少了，训练却没有明显加速？ |
| 04:43 | 形状相同、轴的含义不同，编译器能发现吗？ |

[独立字幕（SRT）](ToyTensor.srt) · [旁白稿](旁白稿.txt) · [逐句时间表（CSV）](逐句时间表.csv)
