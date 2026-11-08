# 课程组提供的原始材料

本目录装课程组发的原始文件，逐字未改。**不是我们写的，改动请去源头改。**

## 来源

| 子目录 | 是什么 | 从哪来 |
|---|---|---|
| `site/` | 课程实验站点各页的 markdown 源文件 | GitHub 仓库 <https://github.com/lightsmilew/compiler-principles> 的 `docs/` 目录，浅克隆取 `guide/`、`labs/`、`reference/`、`optim/` 四个子目录 |
| `attachments/` | 站点「资源下载」页的附件 | <https://lightsmilew.github.io/compiler-principles/docs/reference/downloads> |

站点地址 <https://lightsmilew.github.io/compiler-principles/>，`site/` 下的目录结构和路径一一对应：
`site/guide/workflow.md` 就是站点 `/docs/guide/workflow`，`site/labs/part1-lexer.md` 就是 `/docs/labs/part1-lexer`。

抓取日期 2026-11-08。

## 更新方法

站点内容会变（已有的例子：`NUMBER` 正则改过，PDF 版还是旧的）。要更新就整份重取，不要手工挑着改：

```sh
cd /tmp && rm -rf cp-src
git clone --depth 1 https://github.com/lightsmilew/compiler-principles.git cp-src
rm -rf ~/Compiler-Practice/docs/course/site
cp -r cp-src/docs/{guide,labs,reference,optim} ~/Compiler-Practice/docs/course/site/
rm -f ~/Compiler-Practice/docs/course/site/*/_category_.json
```

`attachments/` 里有五个文件，从站点「资源下载」页的链接直接下：

| 文件 | 用处 |
|---|---|
| `武汉大学计算机学院课程设计报告书写规范.doc` | 报告模板，写报告必须按这个格式 |
| `QEMU本地调试指南.pdf` | 单步调试生成的 RISC-V 三编 |
| `SysY2022语言定义-V1.pdf`、`SysY2022运行时库-V1.pdf`、`Sysy2026.pdf` | 竞赛参考，ToyC 实验的语言规则以站点 `site/reference/grammar.md` 为准，不是这几份 |
| `编译系统实践-任务介绍.pdf` | 课程 PPT 导出件，46 页。**已知是旧版**，与站点冲突处以站点为准 |

## 不入库

除本文件外全部被同级 `.gitignore` 挡住，只在各自机器上保留：
体积 3.5 MB（多是 PDF 和 `optim/` 的插图），而且不是我们写的东西，放进仓库没有意义。

新来的人按上面的「更新方法」自己拉一份，两分钟的事。