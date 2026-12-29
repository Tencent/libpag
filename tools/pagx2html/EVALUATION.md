# PAGX 到 HTML 的评估方法

`evaluate.mjs` 对单个 `.pagx` 或目录内递归发现的文件逐画板评估。每次运行生成可离线打开的 `index.html`、逐项计数的 `results.json`、原尺寸 PNG、导出的 HTML 与执行日志。移动报告时复制整个输出目录。

## 运行

使用启用了 HTML 导出的本机构建、仓库 `test/package.json` 对应的 Puppeteer 和 Chrome，以及带 Pillow 的 Python 3。可用 `PYTHON` 指定 Python 可执行文件。以下命令从仓库根目录构建 CLI，随后运行本轮评估。

```sh
cmake --build cmake-build-debug --target pagx-cli
node tools/pagx2html/evaluate.mjs "$HOME/Downloads/pagxtest" \
  --pagx cmake-build-debug/pagx \
  --review tools/pagx2html/reviews/a26646f21/review.json
```

省略 `--out` 时，每次输出到 `tools/pagx2html/out/` 下新的时间戳目录，命令结束时打印报告路径。也可指定新的目录或已有空目录。按文件保存进度，报告标明完成的文件数。某个导出器失败时继续测量其余可比图像，输出错误原因并以非零状态结束。退出码反映执行和对齐是否完成。像素差异率用于审查，没有预设视觉合格线。

| 参数 | 用途 |
| --- | --- |
| `--pagx FILE` | 指定含 `render` 和 `export --html-artboards` 的 CLI。默认 `cmake-build-debug/pagx`。 |
| `--mjs FILE` | 指定对照脚本，默认同目录 `pagx2html.mjs`。通过脚本公开的 `convert`、`find_frames`、`Converter` 等接口运行。 |
| `--browser FILE` | 指定本地 Chrome 可执行文件。默认使用 `test` 的 Puppeteer 对应版本。 |
| `--originals DIR` | 使用已有的画板原图。给每张画板提供 `DIR/<含 .pagx 的输入相对路径>/<从 1 开始的 MJS 画板序号>.png`，尺寸须与报告的像素视口一致。 |
| `--svg-icons` | 在 C++ D2C 与 MJS 两端同时启用 SVG 图标，保留独立的一轮结果。 |
| `--threshold N` | 任一 RGB 通道绝对差值的阈值，取 0 至 255 的整数，默认 16。 |
| `--review FILE` | 将指定版本的提交审查记录、复核输入和可选补充画板报告附在主报告中。补充样例独立统计。 |

本次指定的根目录脚本在 `98d5851b9` 原样移入了 `tools/pagx2html/`。仓库快照缺少脚本用于解析默认 `.d2c` 输出路径的 `_contract.mjs`。评估器在运行目录保留脚本的逐字节副本，为两个默认路径函数提供适配，并显式传入输出目标。已有配套模块的对照脚本直接从原位置加载。报告记录实际脚本与 CLI 的 SHA-256。

## 画板、参考图与截图

1. C++ 通过 `pagx export --html-artboards --html-report` 枚举所有画板。MJS 使用自身的画板发现与转换接口。工具在每份输入内按名称配对，并核对两个导出器实际报告的宽高。重名时使用能唯一识别的尺寸。输出文件冲突、缺页、尺寸不符或无法归属的页面均留下诊断。
2. 默认原图来自 `pagx render` 对**原 PAGX 文档**的渲染。工具读取 MJS 的画板局部边界，将画板及祖先的平移累加到文档坐标，原样保留小数原点。视口尺寸按设计值保留两位小数后向上取整。这样可以裁出大画布上的单张画板，并保留裁剪区域内原稿的背景、蒙版和绘制顺序。原图日志记录了确切的裁剪命令。
3. 文档裁剪包含区域内所有可见绘制。候选画板相交、画板处于资源定义或坐标依赖旋转、缩放、约束和流式祖先时，可用 `--originals` 提供独立画板 PNG。缺少可用基准时，报告保留 HTML 间的比较，原图指标留空。普通 PAGX 的 C++ 整页回退仅在 MJS 唯一画板覆盖同一画布时直接配对。
4. 两个导出器均设置 `fit=none`。使用同一 Chromium、sRGB、DPR 1 和相同设计视口，等字体就绪、图片解码和连续两次动画帧后截取视口。原始 CSS 的背景、占位符、溢出和字体回退均进入截图。报告记录实际 DOM 根边界、浏览器缺图、字体错误和导出诊断。

| HTML 输出 | 生效选项 |
| --- | --- |
| HTMLExporter 高保真 | 选定画板的默认 Writer，原始布局、保留文本、原图形绘制。 |
| HTMLExporter 可编辑组合 | `--html-layout infer --html-text editable --html-semantics --html-source-map`。用于检验本轮组合选项。 |
| HTMLExporter D2C | `--html-profile d2c`。与 MJS 同时使用 `fit=none` 和相同的 SVG 图标开关。 |
| MJS | 使用原脚本的交付预设及显式输出路径。页面保留交付阶段生成的素材槽。 |

## 指标与复核

每张 PNG 都先检查格式与实际宽高。透明通道统一合成到白色，保存报告内用于比较的原尺寸图。尺寸不匹配会跳过涉及该图片的比较。缩略图仅用于浏览。

- **差异像素**为 `max(|ΔR|, |ΔG|, |ΔB|) > threshold` 的像素数。diff 在第一张图的浅灰上下文中用洋红标记这些像素。
- **差异率**为差异像素数除以画板总像素数。跨画板汇总时分别累加分子和分母，每一组比较注明实际样本数。
- **RGB 平均绝对误差**为全图三个通道的绝对差值总和除以 `3 × 像素数`。低于阈值的细微偏色仍会影响此指标。

报告可在三个 C++ 配置之间切换。每个配置均提供原图、C++、MJS 与三个两两 diff。另有高保真与可编辑组合的直接 diff，可查看开启组合选项后改变的区域。图片覆盖静态设计尺寸下的外观。控件回导、交互和响应式重排需要行为断言，审查记录单列了相关验证。

随附的最小 HTML 保留了本轮 `1111.pagx` 的三个输入框。运行以下命令可以检查回导后生成的图层。

```sh
cmake-build-debug/pagx import tools/pagx2html/reviews/a26646f21/controls.html \
  --html-no-snapshot --output /tmp/pagx-controls-roundtrip.pagx
```

原生渲染和导出器可能同时缺失同一素材。结合报告的 `hash:` 定义数、实际素材槽数和导出日志解读分数。语料补齐后可使用相同参数复测，并保存新报告。

本轮的五个修复提交、逐画板前后指标与两张复现画板的对照图见[分阶段验证报告](reviews/a26646f21/verification.html)。
