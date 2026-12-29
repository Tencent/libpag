# PAGX 的高保真 HTML 与 D2C 选项

同一份 HTML 可以在设计尺寸下绘制原图形、蒙版和字形，同时提供可编辑的 Unicode 正文、可重排的局部布局和设计来源。`pagx export` 默认导出整个文档。以下组合选中第一张画板，适合做设计尺寸对照。

```sh
pagx export --input page.pagx --output page.html --html-frame-index 1 \
  --html-layout infer --html-text editable --html-semantics --html-source-map \
  --html-graphics render --html-fit none --html-report
```

`--html-profile d2c` 默认逐画板导出。要保留文档画布内已有的留白、画板偏移、外描边和阴影，使用 `--html-document`。此模式将所有画板写入同一页，保留各图层的裁剪规则。它与 `--html-artboards`、`--html-frame`、`--html-frame-index` 互斥。

C++ 调用方可以对 `HTMLExportRequest::D2C()` 设置 `artboards = false`，保持 `frameName` 为空字符串且 `frameIndex` 为 0。`--html-report` 中的 `selection` 标识选板策略，`frame` 行列出实际页面尺寸。

```sh
pagx export --input page.pagx --output full.html --html-profile d2c \
  --html-document --html-svg-icons --html-report
```

## 共享导出流程

1. **资源与选板。** 每次调用创建一个会话。会话解析可用的图片字节、计算布局、检查导入，按需建立文档索引，然后生成每页的来源图层、绘制根和本地边界。由内部 `__clip` 识别出的画板可保留拥有它的外层填充和阴影。相对文件和完整 `hash:…#cc=…` 变体经同一个资源解析器进入布局、原生绘制和导出。磁盘和 ZIP 共享资源写入接口。[会话](HTMLExportSession.cpp) · [资源](HTMLResourceLocator.cpp) · [选板](d2c/D2CConverter.cpp)
2. **结构与绘制。** `HTMLStructure` 在原图层上选择宿主标签、文本策略及可转为 Flex 的连续兄弟区间。原生显式布局优先，静态局部行列只能接管同一父层的原序兄弟。小数像素几何、非平移变换、蒙版、裁剪和特效等会限制推断。背景、引用合成、子层、前景仍按原顺序绘制。显式 Flex 保留隐藏流内项占用的尺寸，并用相邻流内项的边距表达负 gap。[结构分析](HTMLStructure.cpp) · [图层绘制](HTMLWriterLayer.cpp)
3. **文本。** 简单预排字形经过字数、阅读顺序、字体、字符与字形映射、画笔和变换检查后，内嵌 WOFF2 同时提供原私用区和 Unicode 映射。设计尺寸以真实 Unicode 字符和原字形位置绘制。改变文案或段落宽度后，页面脚本释放逐字定位，由浏览器重新换行，并将高度变化传递给允许增长的容器。复杂塑形、位图字形、映射冲突或特殊定位继续由原文本 Writer 绘制。HTML 回导读取可编辑宿主的当前文案。[结构与文本](HTMLStructure.cpp) · [WOFF2 字体](../utils/Woff2FontGenerator.cpp) · [回导](importer/HTMLParserContext.cpp)
4. **效果与交付。** `PlusDarker` 使用当前画板、合成实例路径与绘制顺序采样背景。常规外阴影支持正负 spread，内阴影的非零 spread 仍沿用已有降级。整页、片段和归档复用同一个页面封装。完整旧素材交付预设由专用内容生成器提供原有类名、响应式 CSS、组件模板和回填槽。普通高保真绘制和组合选项均由原 Writer 输出。[背景采样](HTMLPlusDarkerRenderer.cpp) · [画板内容与封装](HTMLExporter.cpp) · [旧交付约定](d2c/README.md)

## 选项

| 能力 | 默认行为 | 可选行为 |
| --- | --- | --- |
| 页面、视口 | 整份文档，`fit=none` | `--html-artboards` 按场景顺序逐板写文件。`--html-frame` 精确匹配名称，`--html-frame-index` 从 1 起算。`--html-fit auto/rem/vw/scale/zoom/none` 独立控制视口，auto 按设计宽度在 750/751 px 处分界。 |
| 布局与语义 | `--html-layout source`，原生布局 | `--html-layout infer` 启用保守推断，`--html-semantics` 启用语义标签，`--html-controls` 独立识别表单等控件。可编辑模式保留可能因编辑而露出的图层。 |
| 文本 | `--html-text preserve` | `editable` 使用可以复现的 Unicode 文本，`authored` 优先使用设计原文，字体替代可能改变度量。 |
| 动画 | 静态画面 | `--html-animations` 将动画导出为 CSS 关键帧。完整 D2C 素材交付预设仅输出静态页面，同时启用动画时会返回警告。 |
| 图形与素材 | `--html-graphics render` 绘制原内容 | `handoff` 按素材规则输出回填槽。`--html-assets` 指定精确 hash 素材目录。`--html-svg-icons` 复用兼容的矢量，`--html-icon-max` 和 `--html-keep-decor` 控制交付分类。 |
| 来源、组件、主题 | 原有往返元数据和画笔 | `--html-source-map` 生成来源图和实例引用，`--html-templates` 输出重复组件模板，`--html-names` 附加设计名称信息，`--html-color-bindings` 使用设计颜色变量。`handoff`在完整预设与组合配置下均保留合法`data-css-color`声明的变量及回退值。`render`以画笔源色作为变量链末端的回退。独立画笔透明度只应用一次。缺少绑定时沿用原色，非法声明会在报告中列出。 |
| 嵌入与诊断 | 原有字体和样式提取 | `--html-scope` 指定片段作用域。`--html-webfont` 和 `--html-font-css` 提供可选字体样式。`--html-report` 打印画板、推断范围、文本策略和缺失素材等信息。 |

`--html-profile d2c` 和 C++ 的 `ToD2C*` 使用同一预设，保留 `.ph`、`data-export` 等交付约定。在预设上显式指定 `--html-graphics render --html-text editable` 即可组合原绘制与可编辑文本。显式取值优先，书写顺序不影响结果。C++ 新增 `HTMLExportRequest` 和带报告、错误参数的重载。单页选板有歧义时会列出候选，批量失败时会返回已完成页。`HTMLExportOptions` 新增了 `structSize` 和 `version`，使用旧版头文件的 C++ 调用方需重新编译。[公共 API](../../../include/pagx/HTMLExporter.h) · [CLI](../../cli/CommandExport.cpp)

## 实稿验收

输入为 `/Users/yucong/Downloads/pagxtest` 的 10 个 PAGX，每份取第一张画板。在同一台机器的 Chromium 146、DPR 1、设计宽度、字体加载完成后截图。对照输出依次采用选板后的原 Writer、仅附来源映射、上面的组合。下表的像素差异以白底合成后任一 RGB 通道相差超过 16/255 为阈值。最后两列使用相同裁剪范围的 `pagx render` 原生图作独立参照，统计包含浏览器与 tgfx 原有的差异。

| 画板 | 原图裁剪 x, y, w, h | 可编辑文本 | Flex 推断 | 组合相对原 Writer 的差异像素 | 原 Writer 相对 tgfx | 组合相对 tgfx |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 1111 | 2000, 24, 1920, 4061 | 33 | 8 | 0 | 1.3164% | 1.3164% |
| Group 2147239001 | 0, 10238, 1920, 8648 | 83 | 26 | 68 | 2.1236% | 2.1235% |
| Group 2147239002 | 2260, 10238, 1920, 6206 | 93 | 5 | 0 | 3.3213% | 3.3213% |
| Group 2147239238 | 40, 24, 800, 1628 | 48 | 0 | 0 | 3.1762% | 3.1762% |
| 官网首页 | 4390, 10250, 1920, 4582 | 210 | 1 | 6,577 | 2.0648% | 2.0596% |
| 已登录 | 4000, 4541, 1920, 1494 | 62 | 3 | 0 | 6.5560% | 6.5561% |
| 落地页@1x | 0, 24, 1920, 3997 | 120 | 1 | 0 | 3.8967% | 3.8967% |
| 行业-零售 | 2000, 4541, 1920, 3645 | 50 | 12 | 0 | 12.0823% | 12.0823% |
| 角色分配弹窗 | 18, 14, 1080, 750 | 18 | 0 | 0 | 0.9820% | 0.9820% |
| 详情页 | 0, 4541, 1920, 5241 | 415 | 8 | 10,839 | 4.4279% | 4.4038% |

- **画面。** 共 1,132 个可编辑文本宿主、64 个推断布局、零个素材占位。7 张画板的组合输出没有超过阈值的像素，最大差异为「详情页」的 0.1077%。逐项打开选项后，「详情页」和「官网首页」的差异均来自文字。在这两页上，组合与 tgfx 的差异占比均小于只选板的原 Writer。「Group 2147239001」重复截图时为 10 至 68 个，表中记末次的 68 个。
- **来源。** 单开来源映射时 10 张均无超过阈值的像素。移除模板和来源属性后，10 张的可见 DOM 与原 Writer 对照一致。在同一已加载页面中移除来源模板、owner、定义引用和实例路径后，10 张截图的 PNG 字节全部相同。独立导航截图在小量像素上仍有阈值以内的通道波动。
- **编辑。** 在同一份「行业-零售」HTML 上，将正文 `301:4546` 的 `textContent` 设为三倍。段落高度从 78 增至 182 px，标题 `301:4572` 的顶边由 1076 变为 1180 px。还原文案后两处都回到初始位置。「1111」独立启用控件识别后，三个输入框均可填写，业务邮箱使用 `type=email`。
- **素材范围。** 8 份稿件共 260 个图片定义只有 hash 引用，其中含 80 个带变体后缀的引用。本次无对应位图字节。这些位置验证了缺图诊断、完整引用和布局。补齐素材后可按原命令复核图片内容。仓库夹具另覆盖了真实字节、精确变体、磁盘与 ZIP 的交付。[素材与选板回归](../../../test/src/PAGXHTMLD2CTest.cpp)

### 分阶段验证

| 提交 | 验证 |
| --- | --- |
| `383241070`　共享会话、选板和交付 | 67 个用例通过。对照 10 份实稿的默认与原 D2C 导出，核对资源 URL 编码。 |
| `bf1be64e9`　素材与实例来源 | 69 个用例通过。覆盖不同 hash 变体、磁盘与 ZIP、合成实例来源以及裁剪画板外层绘制。 |
| `04f84da4b`　可组合的绘制、文本、布局和设计选项 | 194 个用例通过。覆盖单项开关、预设覆盖顺序、Unicode 文案回导和归档。 |
| `ef0f0513f`　局部布局、作用域与有序背景采样 | SwiftShader 完整运行 21 个 HTML 测试套件，1,107 个用例全部通过，包含 79 张默认导出的截图基线。另验收 10 张实稿、两份独立片段及新旧共 36 组视口配置。 |

在 10 份实稿上分别运行旧 D2C 默认预设与 SVG、模板、名称增强配置，共 20 份 HTML。与合并前对照，差异只涉及文档标签之间的空白。

### 复现

在仓库根目录构建 `pagx-cli` 与 `PAGFullTest_OpenGL`，使用 `test/package.json` 对应的 Puppeteer。完整回归使用与仓库基线匹配的 SwiftShader 构建，其中 `PAGXHtmlTest.HtmlScreenshotCompare` 逐张核对 79 张默认导出截图。以下浏览器测试把 HTML、PNG 和逐画板统计写入调用者指定的目录。

```sh
./build/PAGFullTest_OpenGL --gtest_filter='HTMLStyleExtractorTest.*:PAGXHTML*.*:PAGXHtml*.*'
./cmake-build-debug/PAGFullTest_OpenGL --gtest_filter='PAGXHTMLD2CTest.*'
node test/d2c_browser.js integrated cmake-build-debug/pagx \
  test/out/HTMLRenderedFragments/pair.html /tmp/pagx-html-integrated "$HOME/Downloads/pagxtest"
node test/d2c_browser.js responsive cmake-build-debug/pagx \
  test/out/D2CFragments/pair.html /tmp/pagx-html-responsive
node test/d2c_browser.js fidelity cmake-build-debug/pagx \
  "$HOME/Downloads/pagxtest" /tmp/pagx-html-artboards
```

`fidelity` 输出每页的 HTML、诊断、完整画板 PNG 和 `summary.json`。`integrated` 验证两个片段的主题、符号、组件、宿主宽度、12 组视口配置和实稿改字。`responsive` 验证旧交付预设的点击命中、裁剪、换行及 24 组视口配置。原生对照可按表中的矩形运行 `pagx render INPUT --output REF.png --crop x,y,w,h`。[浏览器验证](../../../test/d2c_browser.js) · [默认截图与往返](../../../test/src/PAGXHtmlTest.cpp)

## `pagxtest` 的迁移前基线

在 `/Users/yucong/Downloads/pagxtest` 的 10 份原稿上，用 `cmake-build-debug/pagx export --format html` 分别运行现有高保真、`--html-profile d2c` 和 D2C 加 `--html-svg-icons --html-templates --html-names` 三种配置。30 次全部写出 HTML。后两列是两种 D2C 配置的画板报告，运行时未传入外部素材目录。

| 输入 | D2C 选板尺寸（CSS px） | 默认占位 | 启用 SVG 后的占位 |
| --- | ---: | ---: | ---: |
| 1111 | 1920 × 4061 | 39 | 7 |
| Group 2147239001 | 1920 × 8648 | 122 | 32 |
| Group 2147239002 | 1920 × 6205.86 | 102 | 39 |
| Group 2147239238 | 800 × 1628 | 22 | 0 |
| 官网首页 | 1920 × 4582 | 69 | 20 |
| 已登录 | 1920 × 1494 | 42 | 1 |
| 落地页@1x | 1920 × 3997 | 55 | 31 |
| 行业-零售 | 1920 × 3645 | 35 | 12 |
| 角色分配弹窗 | 1080 × 750 | 7 | 0 |
| 详情页 | 1920 × 5241 | 171 | 14 |
| **合计** | **10 张画板** | **664** | **156** |

- **范围。** 8 份文件的文档画布都是 6310 × 18886。以「落地页@1x」为例，高保真入口输出整个画布，D2C 选择 1920 × 3997 的「落地页」。在「角色分配弹窗」里，旧选板算法选中的是内部 `__clip`，父层带阴影。比较时必须记录画板来源、绘制根、原点及裁剪范围。
- **文字。** XML 中 1,884 个 `Text` 定义全部同时带原文和 `GlyphRun`，共有 5,892 个 run。原 Writer 可以使用内嵌 WOFF2 的私用区码点复现字形。若把所有带 run 的文本都固定为逐字定位，这批稿件的正文就失去了编辑入口。决定哪些段落使用 Unicode 时，需要同时检查原文、可用字体和断行结果。[字形模型](../../../include/pagx/nodes/GlyphRun.h) · [高保真文本写出](HTMLWriterText.cpp)
- **图形。** 8 份稿件的 260 个显式 `Image` 定义均引用 `hash:`，该目录没有配套位图。其中 80 个引用带 `#cc=` 后缀。另两份稿件「Group 2147239238」与「角色分配弹窗」均无 `Image` 定义，旧 D2C 默认仍分别产生 22 和 7 个占位。应将素材缺失与导出器主动将可绘图形改为占位分别计数。增强配置共输出 340 个 SVG symbol 和 44 个组件模板。
- **视觉抽查。** 对无外部图片的「Group 2147239238」用 `pagx render --crop 40,24,800,1628` 生成 tgfx 参考图。原高保真 HTML 按 880 × 1708 截图后裁同一矩形，旧 D2C 开启 SVG、`fit=none`，按 800 × 1628 截图。使用同机 Chrome 146.0.7680.153、DPR 1，等字体加载完成，在白底合成后按任一 RGB 通道差值大于 16/255 计数。两份旧 HTML 相对 tgfx 的差异像素分别为 **3.23%**、**7.16%**。前者导出时还报告忽略非零阴影 spread。发布时应分别核对文本、图标和边缘的局部差异。[现有截图工具](../../../test/screenshot.js)
- **编辑抽查。** 在「行业-零售」旧 D2C 增强配置的 1920 px 视口，把正文 `301:4546`（“冲破纸质流转……”）的 `textContent` 改为原文的三倍。行高为 26 px，段落由 78 px 增至 182 px，后续标题 `301:4572` 的顶边由 1076 px 移至 1180 px。两者增量均为 **104 px**。这个实例可以同时检查真实 Unicode 文案、段落测高和后续区块移动。
