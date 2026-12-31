# HTMLExporter 原生 D2C 模块

`src/pagx/html/d2c/` 将内存中的 `PAGXDocument` 转换为可编辑的响应式 HTML。C++ 实现沿用 MJS 的选板、节点模型、布局推断、语义标注、样式去重与资源占位契约。第 5 节列出 MJS 参考基线，第 6 节给出原生验收结果和复现方法。[脚本源码](../../../../tools/pagx2html/pagx2html.mjs) · [脚本流程说明](../../../../tools/pagx2html/README.md)

## 1. 接入 HTML exporter

CLI 与 C++ 客户端使用同一个 HTML 导出会话。`HTMLExportRequest` 可以在原图形、文本和蒙版 Writer 上单独开启选板、推断布局、可编辑正文、语义、控件、来源、主题或视口适配。完整的旧素材交付预设继续生成约定的 DOM 类、响应式样式与回填槽，复用选板、资源目标、整页／片段封装与 ZIP。第 2 至 4 节描述这一交付预设的内部规则。[通用选项与示例](../README.md) · [共享导出会话](../HTMLExportSession.cpp) · [画板内容与封装](../HTMLExporter.cpp)

```sh
pagx export --format html --html-profile d2c --input '落地页@1x.pagx' --output out/page.html --html-report
```

旧 C++ 入口将 `HTMLD2COptions` 展开为 `HTMLExportRequest::D2C(options)`。通用 CLI 直接调用 `ToFiles`。新增重载显式接收报告和错误，D2C 预设沿用 `HTMLD2COptions`。[公共 API](../../../../include/pagx/HTMLExporter.h) · [CLI 入口](../../../cli/CommandExport.cpp)

| 入口 | 画板选择与交付 |
| --- | --- |
| `ToD2CHTML` | 选中一张画板，返回片段或完整 HTML。沿用必选绝对 `resourceDir` 及其目录名作为资源 URL 前缀的约定。 |
| `ToD2CFiles` | 适配通用 `ToFiles`。一次建立文档索引，按场景顺序输出所有匹配画板，返回成功状态及已写完的文件列表。单张使用指定的 HTML 路径。多张使用 `<stem>-<画板名>.html`，每页使用自己的同名资源目录。 |
| `ToD2CData` | 选中一张画板，通过 `MemZipWriter` 返回含完整 `index.html` 及所需 `assets/` 条目的 ZIP。资源条目写入失败时返回空指针和具体错误。 |

名称选择器沿用 MJS 的精确匹配，另提供从 1 起算的画板序号处理重名。单页入口在候选多于一张时返回名称与序号供选择，零匹配返回错误。批量入口先生成完整文件名清单，对空名、路径分隔符以及清理后重名的情况使用稳定名称与顺序后缀。实测 `Board/A` 和 `Board:A` 在 MJS 中会写到同一路径，C++ 为后一个文件加顺序后缀，两份文件都已通过回归验证。磁盘图片按内容命名，每个资源和页面在写完后发布。批量中途失败时返回已完成的页面清单及错误。

`CFG` 映射为每次调用的选项和内部常量。基线采用 `fit=auto`、遮挡剔除开启、`iconMax=160`、单图 SVG 上限 1500、`webfont=none`，`keepDecor`、`svgIcons`、`templates`、`names` 默认关闭。CLI 对应提供 `--html-frame`、`--html-frame-index`、`--html-fit`、`--html-no-cull`、`--html-keep-decor`、`--html-icon-max`、`--html-svg-icons`、`--html-assets`、`--html-templates`、`--html-names`、`--html-webfont`、`--html-font-css` 和 `--html-report`。可选报告由库返回结构化数据，由 CLI 打印。当前 CMake 在 `PAG_BUILD_PAGX` 内递归收集 `src/pagx/html/`，其中包含 `d2c/` 的 C++ 文件。ZIP 入口沿用现有 HTML/PPT 编译条件。[构建配置](../../../../CMakeLists.txt#L456)

### 有显示范围约束的遮挡剔除

自由嵌入的 HTML 没有最小显示比例，响应式输出默认保留遮挡候选。若宿主能保证页面缩放、祖先变换、浏览器缩放和设备像素比合成后，每个设计单位在两个轴上始终至少占 0.25 个光栅像素，可传入 `--html-min-raster-scale 0.25`。C++ 使用带 `HTMLRasterBounds` 的 `ToHTML`、`ToFiles` 或 `ToData` 重载。该值是宿主保证，导出器不会限制实际视口，不能用一次预览测量代替。

仅完整 D2C 的 scale 模式（含自动选中的 scale）使用此优化。按原绘制顺序收集候选，完成布局和语义标注后再核验相邻的绝对定位纯色矩形。要求同一坐标系、整数设计边界、无交互或绘制依赖。四边净余量在设计网格和最小光栅比例下都至少保留两个像素，分别用于边缘取整与缩放采样。共享实例、重排单位和无法证明的情况保留。报告与来源映射反映最终结果。`--html-no-cull` 可生成对照页。

## 2. 执行流程与目录划分

```mermaid
flowchart LR
  Doc["PAGXDocument"] --> Index["建索引与遮挡剔除"]
  Index --> Frames["发现和选择画板"]
  Frames --> Build["逐画板递归构建 IR"]
  Build --> Flow["在容器返回前推断布局、折叠"]
  Flow --> Sem["标注整页语义"]
  Sem --> Emit["prepare → emit → stylesheet"]
  Emit --> Out["封装 HTML、交付资源和报告"]
```

| `d2c/` 内的文件 | 对应 MJS | 职责与阶段产物 |
| --- | --- | --- |
| [HTMLExportSession](../HTMLExportSession.cpp) 和 [BuildHTML](../HTMLExporter.cpp) | `convert`、`find_frames`、`convert_frame`、`fit_assets` | 共享会话调度布局、选择画板并交付结果。完整预设的 emitter 提供该页专用的 DOM、样式和模板。 |
| `D2CNode.h` | `N`、`walk`、`plain` | 定义五类 IR 节点、布局、富文本 run 与图形载荷。后续阶段在同一棵树上工作。 |
| `D2CConverter.h/.cpp`、`D2CGeometry.cpp`、`D2CTree.cpp` | `Converter`、`visible/cull_occluded/expand`、`lrect/prect/subtree_extent/stats/build/collapse` | 从类型化节点建立索引、计算几何和可见性，处理辅助层、绘制顺序及子树分类。`build` 返回零到多个节点，允许穿透无绘制的包装层。 |
| `D2CGraphics.cpp`、`D2CText.cpp`、`D2CSvg.cpp` | `graphic/paint_css`、`text_node/relayout_lines`、`svg_of/svg_layer` | 实现 converter 的叶节点构建。分别产出形状样式、带样式的文本 run、图片或带 viewBox 的 SVG 载荷。 |
| `D2CFlowLayout.cpp` | `flowify/infer_stack/region/arrange_col/arrange_row/absorb/input_field` | 在子节点几何齐备时还原行列、背景、换行和输入框。推断失败时保留局部定位，记录重叠、变换或越界原因。 |
| `D2CSemantics.cpp` | `annotate(page)` | 在整页布局确定后识别按钮、标题、页眉、导航、区段、页脚，设置 `tag/role/hint`。 |
| `D2CEmitter.h/.cpp`、`D2CStyle.cpp`、`D2CAssets.cpp` | `Emitter.prepare/emit/cls/stylesheet/sprite/templates/asset` | 先统计字体与组件频次，遍历 IR 时登记 CSS 类和 SVG 符号，最后生成样式表、精灵图及模板。资源解析接入 exporter 的输出上下文。 |

几何、图形、文本和 SVG 文件分开实现同一个内部 converter。输入框由 `input_field` 的几何判定形成，语义阶段据此处理内部文本，发射阶段负责生成标签。

## 3. 核心数据结构

| C++ 数据 | 需要表达的内容 |
| --- | --- |
| 文档索引与 `Frame` | converter 只读借用 Layer、Composition、Image、PathData，复用已解析的引用和 `CollectMaskReferenceLayers`。`Frame` 保存场景序号、名字、源 ID、本地边界及画板来源，可以代表一个 Layer 或文档画布。 |
| `D2CNode` | `Box / Text / Input / Shape / Placeholder` 对应 `box/text/input/shape/ph`。每个节点拥有有序子节点，保存源节点标识、父坐标系几何、局部变换、绘制顺序、paint、clip、opacity 和 blend。可用 `inkBounds` 单独记录伸出布局槽的路径绘制范围。记录组件 ID/name、设计坐标 `po` 和语义 `tag/role/hint/isContext`。合成的行列节点可无源 ID。 |
| `Layout` 与节点布局字段 | 可选布局描述方向、主轴与行间距、可换行、四边 padding、align 和 justify。子项分别记录宽高的 fixed/hug/fill、flow/grow/stretch、推断边距、背景层、局部堆叠、静态撑高锚点及内容是否装得下。 |
| `TextRun` 与图形载荷 | run 保存原文、字体族、字号、字重、字距、颜色或渐变、大小写、装饰。节点保存主 run 下标、换行、截断、锚点及输入类型。图形保存来源、缩放模式、占位种类和可选 SVG 内容，直到发射时决定具体标签。 |
| 每次调用和每张画板的状态 | 文档级保存遮挡集合、展开结果、本地边界、子树范围和统计缓存。MJS 的 `stats` 四项分别为文本、位图、图形数量和最大字号。依赖实例或父变换的结果按实例计算。每页独立保存 CSS 签名、分配顺序、符号、模板及布局回退记录。报告将文档级冲突数与当前画板计数分别列出。 |

节点通过 `Node::customData` 读取设计工具元数据，键已去掉 `data-` 前缀，例如 `node-type`、`stack-positioning`、`component-id`。普通 PAGX 或内存创建的文档直接使用类型化字段。MJS 用 XML 中是否写了 `flex` 判定 grow，且在缺少 `alignment` 时取 start。C++ 模型已将这两个字段的缺省值落实为 0 和 Stretch。原生适配层采用正 flex 权重、显式设计元数据和模型的对齐值。导入时发现的问题沿用 `doc.errors`，转换报告补充当前模型中可观察到的回退。这个读取方式同时适用于 `FromFile`、`FromXML` 和程序创建的文档。[节点数据](../../../../include/pagx/nodes/Node.h) · [导入处理](../../PAGXImporter.cpp#L282)

## 4. 转换规则与回退

1. **遮挡剔除。** 在同父、坐标可信的兄弟之间按绘制顺序比较。上层矩形的填充必须完全不透明。矩形覆盖下层全部可见范围或整个父裁剪窗时，才将下层加入剔除集合。下层的可见范围包含外伸的后代和效果，并与父裁剪窗相交。自动布局中的流内子项跳过比较。圆角、透明位图、蒙版、旋转或背景混合使覆盖范围存疑时保留两个节点。先收集再提交标记，同时清除所有依赖可见性的缓存。
2. **选板与几何。** 从场景树识别设计图层类型和有结构证据的辅助层，合成资源定义只供实例引用。按 `find_frames` 顺序选择可见的 `node-type=15` 层及同级符合尺寸条件（宽高均至少 320）的 `4/15/16` 层。设计稿缺少 15 时展开 `__layout`，沿仅含大尺寸候选的单层包装向下查找，再取该级非文本候选。普通 PAGX 缺少设计画板线索或仅有直接绘制的文本时，以 `doc.width × doc.height` 建立一张画布，将顶层可见内容按序送入 `build`。画板局部原点 `(x0,y0)` 只扣除一次。区分作者尺寸、本地几何、父系矩形和布局解算位置。百分比及约束使用解算值，带矩阵的线段使用局部路径交叉验证，避免二次叠加平移或旋转。非正或非有限画板尺寸返回包含所选画板的错误。
3. **子树构建。** 先检查可见正文、独立布局、交互和主题画笔，再决定能否整组交付。图形数量和字号不能单独决定是否合图。对 `__layout`、`__clip`、`__masked_by*`、`__wrap_row*` 和 `__slot` 同时核对结构或对应元数据。只在能保留裁剪、变换、透明度、绘制顺序及组件身份时展开或折叠。`scrollRect` 携带的原点参与内容偏移，深层越界也要保留裁剪。引用合成按实例处理，以当前递归路径判环，重复使用同一合成的兄弟都可输出。无法用 CSS 表达的图形进入 SVG 或资源占位并记录原因。混合文本与图形的原生 Layer 保留其背景、合成、子层、前景的绘制顺序。
4. **布局与文案。** 优先采用显式横纵布局和有效辅助层。设计稿中 `stack-positioning` 优先于 `includeInLayout`，冲突进入报告。无布局容器先吸收满足条件的底层背景，再沿 Y、X 投影切分行列。切分须保留重叠内容的先后关系。不可分的区块保留局部层叠或绝对坐标，满足底部文本锚定条件时允许撑高。裁剪窗保持设计高度。负 gap 用后续流内兄弟的负 margin 表达。文本内容取 `Text::text`，保留富文本、显式换行及省略号。由 `GlyphRun` 恢复行界只在能对应原文字符边界时执行，连字、emoji 或多个 glyph 对一个字符时保留原文交给浏览器换行。
5. **语义与样式。** `annotate` 使用位置、结构、文本、字号及字重判定 HTML 标签，按钮内文使用 `span`，可识别输入保留 `label/input` 与 placeholder。`role` 和 `hint` 用于类名。发射器以规范化属性键值作为去重签名，按首次遇见的顺序分配类名。复现脚本的高频颜色变量（至少三次）、字体变量、重复组件模板及按 viewBox 和内容去重的 SVG 符号。几何计算保留精度，到 CSS 序列化时按脚本的 `fmt/px` 规则舍入。
6. **资源与下游契约。** 优先消费 `Image::data`（含调用方 `loadFileDataMap` 提供的字节），其次解析可读本地图片及显式 `assets` 目录中的哈希文件。`FromFile` 已处理输入文件相对路径，内存文档可显式给出资源基目录。对已确认可用的图片复用 `GetImageSrc`、MIME 检测和 `HTMLWriterContext::writeResource`。需要保留裁剪或组合效果的资源以整个节点为单位。未解析的哈希、待导出的复杂图形输出 `.ph` 及 `.ph-img/.ph-icon`、`data-ph`、可用的 `data-src`。只有完整资源节点可以使用 `data-node-id` 和 `data-export="png|svg"` 申请素材。局部绘制不能申请整个宿主节点，辅助布局槽逐个处理真实子节点。无 ID 的内容保留占位尺寸并记入报告。有组件标识的幸存节点输出 `data-comp-id` 及可用的 `data-comp-name`，独立于调试选项 `names`。源图缺失产生占位，已选资源无法交付则返回写入错误。[脚本发射契约](../../../../tools/pagx2html/pagx2html.mjs#L2375)
7. **视口与片段。** 整页支持 `auto/rem/vw/scale/zoom/none`。auto 按选中画板宽度取值，宽度 ≤ 750 走 rem，其余走 scale。Fragment 的 reset、CSS 变量、SVG ID 和缩放目标限制在片段根内，默认作用域由内容决定，同一片段在同页重复使用时给每份传不同的 `scopeId`。片段的 rem 等比换算使用局部长度变量，scale/zoom 测量嵌入容器，在与整页相同的可用宽度下得到相同几何。D2C 的响应式样式由 emitter 一次生成。

## 5. 实稿参考基线

对 `/Users/yucong/Downloads/pagxtest` 的 10 个文件执行了两轮。第一轮采用 MJS 默认选项并开启 `--report`，第二轮增加 `--svg-icons --templates --names`。两轮各得到 10 个 HTML。表中的画板尺寸取自脚本实际选中的画板，单位为设计像素。

| 输入 | 选中画板尺寸 | 默认 CSS 类 | 默认资源占位 | 第二轮 SVG 符号 | 第二轮模板 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1111.pagx | 1920 × 4061 | 119 | 39 | 24 | 2 |
| Group 2147239001.pagx | 1920 × 8648 | 297 | 123 | 49 | 4 |
| Group 2147239002.pagx | 1920 × 6205.86 | 355 | 108 | 49 | 2 |
| Group 2147239238.pagx | 800 × 1628 | 54 | 22 | 19 | 2 |
| 官网首页.pagx | 1920 × 4582 | 305 | 69 | 39 | 5 |
| 已登录.pagx | 1920 × 1494 | 145 | 42 | 29 | 3 |
| 落地页@1x.pagx | 1920 × 3997 | 170 | 48 | 21 | 2 |
| 行业-零售.pagx | 1920 × 3645 | 110 | 35 | 17 | 5 |
| 角色分配弹窗.pagx | 1080 × 750 | 26 | 7 | 3 | 0 |
| 详情页.pagx | 1920 × 5241 | 535 | 171 | 84 | 19 |

只有“已登录”和“落地页@1x”含 `node-type=15`。后者的文档尺寸为 6310 × 18886，实际选中的“落地页”画板为 1920 × 3997。“角色分配弹窗”实际选中名为 `__clip` 的层。10 张实稿在 auto 下全选 scale。原始文档共含 260 个 `Image`，来源全部为 `hash:`。未提供资源目录时默认输出共 664 个占位，包含位图、图标及效果层。报告还记录了 2405 处流式定位标记冲突。第二轮共生成 334 个 SVG 符号和 44 个模板。

实稿基线使用 `f3b5c14be` 引入的脚本，现位于 `tools/pagx2html/pagx2html.mjs`。该版本导入的同目录 `_contract.mjs` 未随仓库提供。以下命令在临时目录运行脚本原件的副本，两项默认输出路径函数只作导入占位，调用即报错。显式传入 `-o` 的两轮均未调用它们。从仓库根目录执行

```sh
(
  set -eu
  corpus="${PAGX_TEST_DIR:-/Users/yucong/Downloads/pagxtest}"
  work="$(mktemp -d /tmp/pagx-d2c.XXXXXXXX)"
  work="$(cd "$work" && pwd -P)"
  cp tools/pagx2html/pagx2html.mjs "$work/"
  cat > "$work/_contract.mjs" <<'JS'
export function ensureD2cPath() { throw new Error('Pass an explicit -o'); }
export const displayPath = ensureD2cPath;
JS
  mkdir "$work/default" "$work/svg"
  for input in "$corpus"/*.pagx; do
    name="$(basename "$input" .pagx)"
    node "$work/pagx2html.mjs" "$input" -o "$work/default/$name.html" --report > "$work/default/$name.log"
    node "$work/pagx2html.mjs" "$input" -o "$work/svg/$name.html" --report --svg-icons --templates --names > "$work/svg/$name.log"
    test -s "$work/default/$name.log" && test -s "$work/svg/$name.log" || exit 1
  done
  echo "$work"
)
```

## 6. 迁移前的原生实现验收（43fcbfc40）

使用上表的 10 份输入，各导出默认配置和 `--html-svg-icons --html-templates --html-names` 配置。两轮的画板名称、尺寸和适配模式均与 MJS 一致。默认配置逐页的占位数量、源 ID 和定位冲突数一致。

| 对照项目 | 默认配置 | SVG、模板和命名配置 |
| --- | ---: | ---: |
| 成功导出的画板 | 10/10 | 10/10 |
| 原生资源占位 | 664 | 156 |
| 原生 SVG 符号 / 模板 | 0 / 0 | 340 / 44 |
| 标签、父子关系、文案及占位属性一致的页面 | 8/10 | 7/10 |
| 全部对应文本、占位和组件边界误差 ≤ 0.5 CSS px 的页面 | 9/10 | 9/10 |

浏览器验收使用 Chrome 158.0.8127.109、DPR 1、本机相同字体，在设计宽度和 375 CSS px 视口检查两轮共 40 对页面。各页的文案、输入框提示及出现次数一致，原生输出中的图片链接、SVG 符号及其内部引用全部有效。80 张整页截图按对具有相同尺寸。把任一 RGB 通道相差超过 16/255 的像素计为差异，单对页面的最高差异占比为默认配置 0.21%、SVG 配置 0.41%。每对页面的截图、DOM、选取的计算样式和几何差异均可从脚本输出目录检查。[浏览器对照脚本](../../../../test/d2c_browser.js)

- `Group 2147239001` 的手机画面使用负原点裁剪窗，原生按 `scrollRect` 保留内容偏移，设计宽度下最大差异为 4 CSS px，375 视口下约为 0.78 CSS px。原生还保留了源稿中两个嵌套组件的 ID。最小测试单独断言裁剪窗尺寸和子项坐标。
- `Group 2147239002` 含有穿插在内容之间的越界装饰。原生保留相交图层的绘制顺序。默认配置的全部对应元素边界均在 0.5 CSS px 内。
- SVG 配置中，`Group 2147239002` 和“落地页”共有七个 MJS 占位在原生解析布尔路径后生成矢量。`Group 2147239001` 的 `320:899` 引用了位图蒙版，原生保留整组资源占位并报告回退。两种实现最终输出的 SVG 符号分别为原生 340、MJS 334，组件模板均为 44。

**原生与高保真回归。** 本次通过 185 个测试，包括 16 个 D2C 专项，以及原有高保真截图、内存 ZIP 与样式提取测试。D2C 专项覆盖多画板与重名、普通内存文档、遮挡、裁剪、组件复用和引用环、原生绘制顺序、布尔运算与父级填充、资源、片段与 CLI。浏览器另测同页两个片段、文案加长、固定裁剪窗、单行省略和负 gap。750 与 751 两种画板宽度在六种适配模式和两个视口下共执行 24 个几何断言。[原生测试](../../../../test/src/PAGXHTMLD2CTest.cpp)

## 7. 当前交付预设的回归验证

使用原 MJS 参考输出和修复前的原生导出作三方对照。`D2C_PREVIOUS_NATIVE` 指向用同一批输入、同样的下方命令从 `a88686dd5` 导出的 `native` 目录，包含 `default` 和 `svg` 子目录。旧版输出保留 MJS 参照的文本出现顺序。

从仓库根目录执行以下命令。`BUILD` 可以指向已配好测试与 SwiftShader 截图基线的构建目录。`D2C_MJS_OUTPUT` 指向第 5 节命令打印的参考输出目录。首次运行浏览器对照可用 `npm ci --prefix test` 安装测试目录的 Puppeteer。可以用 `PUPPETEER_EXECUTABLE_PATH` 指定已安装的 Chrome。

```sh
(
  set -eu
  build_dir="${BUILD:-build}"
  corpus="${PAGX_TEST_DIR:-$HOME/Downloads/pagxtest}"
  out="${D2C_OUTPUT:-test/out/D2CAcceptance}"
  cmake --build "$build_dir" --target pagx-cli PAGFullTest_OpenGL
  "$build_dir/PAGFullTest_OpenGL" \
    --gtest_filter='HTMLStyleExtractorTest.*:PAGXHTML*.*:PAGXHtml*.*'

  for mode in default svg; do
    mkdir -p "$out/native/$mode"
    set --
    if [ "$mode" = svg ]; then set -- --html-svg-icons --html-templates --html-names; fi
    for input in "$corpus"/*.pagx; do
      stem="$(basename "$input" .pagx)"
      "$build_dir/pagx" export --format html --html-profile d2c \
        --input "$input" --output "$out/native/$mode/$stem.html" --html-report "$@" \
        > "$out/native/$mode/$stem.log"
    done
  done

  node test/d2c_browser.js compare "$out/native" "$D2C_MJS_OUTPUT" "$out/comparison" \
    --baseline "$D2C_PREVIOUS_NATIVE" "$corpus"
  node test/d2c_browser.js responsive "$build_dir/pagx" test/out/D2CFragments/pair.html "$out/responsive"
  node test/d2c_browser.js handoff "$build_dir/pagx" "$out/handoff"
)
```

`comparison/summary.json` 汇总每页每个视口的差异。`--baseline` 按来源 ID、实例路径和出现顺序对应两次原生导出，再关联旧版与 MJS 的匹配项。`audit` 列出消失和新增的资源、组件及文本。新增文字必须逐字匹配 PAGX，且原先确实位于合并素材之内。旧文字只允许按源稿恢复不换行空格。旧文本或组件丢失、引用失效、计划外定位变更或相对旧版偏移超过 0.5 CSS px 均会失败。

固定容器内子层重叠时，可以把同一来源父级、同一实例内连续且不重叠的换行段落及后续内容放入 `data-pagx-layout="bounded-column"`。背景裁剪组内的控件仍限制可用高度。仅推断出的空白可以收缩，真实内容保留最小高度和内部布局。空间耗尽时通过 ResizeObserver 仅对该列启用纵向滚动。禁用脚本时仍有 Flex 重排，无法自动切换滚动。对照报告将这一列内同一来源从绝对定位变为相对定位的项单列为 `reflowed`，继续检查几何和来源。浏览器专项覆盖编辑、溢出、点击与恢复。

`retained`、`restored`、`unexpected`、`repositioned` 和 `moved` 分别统计保留的匹配项、恢复的正文、意外差异、定位变化和几何变化。原始 `diff` 仍按文本值与出现次数直接比较 MJS，新出现的同名文案可引起后续匹配错位。去掉 `--baseline` 及其两个参数可进行原始严格对照并选用 `--screenshots`，此时增减文案均会失败。

`matchedElements` 按参考端和原生端的元素下标对去重，同一组件同时匹配文本或占位时只计一次。`extraAbsolute` 和 `missingAbsolute` 分别统计只有原生端或只有参考端使用绝对定位的元素对。具体差异见 `diff.positioning`。未匹配的文本、组件和资源锚点单列在 `missing`、`extra`，不参与定位统计。

### 设计节点来源（#4908）

实例上的 `data-component-properties` 保留上游 JSON。Ardot 以属性定义 ID 为键，条目可含 `name`、`type`、`value`、`source`、`variableId` 或 `variableKey`。`instance` 表示实例赋值，`default` 表示继承的默认值。按字段是否存在判断缺失，保留空字符串、零与布尔假值。共享 Composition 不能代替具体实例的属性。

选板结果决定画板标识、原点和尺寸。绘制和遮挡分析使用当前模式的绘制根。若选中的是无独立设计身份的 `__clip`，来源映射会沿无变换的透明辅助层逐级核对唯一父级及同级蒙版，把所属设计容器纳入定义图。遇到其他画板、可见兄弟、循环或归属不明确时停止向上扩展。这样可以保留「角色分配弹窗」的外层设计节点，同时维持裁剪窗口内的原始内容和坐标。

每个导出画板附带一个不参与布局的 `<template data-pagx-source-map>`。从模板的直接子元素读取根引用与定义，按定义里的 `data-pagx-source-ref` 子元素顺序遍历子层。`data-pagx-composition-ref` 和 `data-pagx-mask-ref` 指向引用合成与蒙版。共享定义只存一次，有环时按定义编号去重。定义保留设计方提供的 `data-node-id`、`data-name`、`data-node-type` 和自定义字段。没有设计字段时采用 PAGX 层的 id、name 和节点类型，缺失的 ID 留空缺。带标识或元数据的绘制元素列在所属层定义内。折叠、资源合并和过滤之后均可从图中读取原始层级。

可见元素通过 `data-pagx-source-ref` 关联定义，`data-pagx-owner` 标识该画板内的输出出现位置，`data-pagx-instance-path` 按外到内记录展开合成的实例。组件的实例层名称见 `data-name`，主组件名称见 `data-component-name`（未提供时保留缺失状态，非空时同步写入 `data-comp-name`），属性取值见 `data-component-properties`。折叠到子元素上的组件可通过 `data-pagx-component-ref` 找到原实例。回填图片时读取占位上的 `data-node-id` 和 `data-export`，原始插槽标识从其来源定义读取。源码映射在默认 HTML、片段和 ZIP 中均可用。

例如，下列两个可见元素分别对应组件实例和文本图层。组件实例携带主组件名称和当前属性值。

```html
<div data-node-id="12:11" data-name="Toolbar instance" data-node-type="4"
     data-component-id="12:80" data-component-name="Toolbar master"
     data-component-properties="{&quot;kind&quot;:&quot;primary&quot;}">
  <p data-node-id="12:23" data-name="Brand label" data-node-type="13">Brand</p>
</div>
```

### 复合图片回填（#4906）

`handoff` 用本地 `pagx render` 生成两张有真实像素的素材，需要可用的渲染设备。用例要求两层叠加后只输出一个 PNG 占位，保留父节点名称、导出 ID、两个子层的来源定义和独立正文。随后按占位 ID 渲染一张合成图，浏览器验证回填前后的尺寸、正文坐标、圆形边界与半透明叠色。回填目标由 `data-node-id` 和 `data-export` 决定，`data-src` 仅供可直接复用的单张原图提供来源提示，复合图不会暴露首张子图作为回填来源。线上 `export_nodes` 的实际资源与耗时仍需在编辑器环境核验。

[浏览器回填模块](../../../../tools/pagx2html/handoff.mjs) 提供 `fillHandoff(root, exportNodes, options)`。`root` 可以是整页、一个画板或单个失败占位。模块按 `data-export` 与 `data-node-id` 取图，默认每批最多 32 项。传入的编辑器适配函数接收请求数组，将 `export_nodes` 的结果转换为以 `request.key` 为键、可供 `img` 解码的 URL 为值的 `Map`。适配函数负责鉴权、导出和结果对应，模块不会使用子图的 `data-src` 代替整张素材。

- 请求包含画板、真实节点 ID、名称、来源引用、实例路径、出现位置、格式、倍率和目标尺寸。`space=bounds` 表示按投影后的占位框交付已合成图片，`space=local` 表示保留原生宿主变换。适配方按目标空间准备图片，避免重复应用旋转或透明度。宽高取自当前页面的 CSS 布局。
- 默认独立请求。仅在提供 `revision` 与 `appearanceKey(slot)` 并返回相同的非空外观标识时，才合并同一次调用中画板、节点、实例、来源、空间、尺寸、格式和倍率一致的请求。
- 返回值包含 `requests`、`batches`、`filled`、`failed`、`exportMs` 和 `totalMs`。导出或解码失败时保留原占位。可对 `failed[i].slot` 重试，重复调用会跳过已成功或仍在处理的占位。

### Ardot 单画板交付

[画板入口](../../../../tools/pagx2html/ardot-page.mjs) 把 PAGX 和图片请求绑定到同一个 MCP 会话。编辑器按其仓库锁定的依赖生成 PAGX。宿主使用支持 D2C 的独立 CLI 转换，并在可信环境内加载 HTML。常规 HTML 导出、文档打包和动效导出继续使用原入口。

```js
import { exportArdotPage } from './ardot-page.mjs';

const result = await exportArdotPage({
  frameId, fileUrl, outputDir,
  callTool: request => client.callTool(request),
  revision: () => editor.revisionWithTheme(),
  openPage: async pagx => {
    const html = await host.convert(pagx, ['--html-profile', 'd2c']);
    return host.mountPage(html);
  },
  resolveNodeId: (request, candidate) => editor.verifyOccurrence(request, candidate),
  assetURL: (file, request) => host.persistAsset(file, request),
});
if (!result.failed.length) await host.savePage(result.page);
```

示例中的 `editor` 和 `host` 由接入方实现。`openPage` 接受本次导出的文件句柄，执行 `pagx export --input frame.pagx --output frame.html --html-profile d2c`，返回已挂载的单个 `.page` 元素。保留该页后的组件模板和来源模板。一次调用只处理一个画板。版本函数应返回包含文档版本、实例状态和主题的稳定值。没有版本接口时，仅在同一次导出会话内使用结果，内容变化时取消会话并重新导出。

| 字段 | 含义 |
| --- | --- |
| `data-node-id` | 导出作用域内的 PAGX 身份，原值保留 |
| `data-ardot-node-id` | 来源定义中的完整编辑器 ID，含分号分隔的虚拟节点路径 |
| `data-pagx-source-ref`、`data-pagx-instance-path`、`data-pagx-owner` | 当前页的来源定义、共享实例链和出现位置 |
| `data-component-id`、`data-component-name` | 主组件 ID 和名称，实例自己的名称在 `data-layer-name` |
| `data-component-properties` | 按定义 ID 索引的 JSON，保存可用的 `name`、`type`、`value`、`source`、`variableId` 和 `variableKey`。缺值与 false、0、空字符串分别表示 |
| `data-component-unresolved` | 主组件缺失时记录 `id` 或 `master` |
| `data-css-color-source` | `web` 为原始声明，`name` 为项目命名规则生成的表达式 |

已有 HTML 使用 `fillArdotPage(page, options)`。宿主确认旧稿确实来自当前 Ardot 文档后才能设置 `allowLegacyScopedIds: true`。适配器沿真实实例祖先校验每一级作用域、完整 GUID 段、数值范围和唯一性。共享定义须由宿主按实例路径解析。宿主可通过 `resolveNodeId(request, candidate)` 对照当前文档的节点索引、画板和类型，返回已确认的编辑器 ID 或拒绝。文件、节点或坐标空间不明时保留原占位。旧稿中缺失的变量和组件属性需要从编辑器重新导出。

画板入口默认每批 5 个资源。网关明确指出无效节点时，将该节点记入失败项，剩余批次每次至少缩小一项。权限、网络、超时等失败直接返回。`assetURL` 接收原始请求和已确认的 `editorNodeId`。应限定到当前会话的导出目录，保存可长期访问的资源，并校正合成边界。PNG 默认按设计尺寸乘倍率检查。裁切后的结果需同时指定宽高。

阴影、外描边等效果可能向四周扩展不同距离。宿主拿到与本次 PNG 对应的实际渲染矩形时，可返回 `{url, bounds: {x, y, width, height}}`。使用与占位相同的投影坐标和设计单位，原点为占位框左上角，向左、向上取负值。渲染矩形乘倍率必须与解码尺寸一致。图片在占位内按比例偏移，保留原布局、父级裁切和命中区域。拿不到准确原点时不要用宽高差猜测居中，也不要将带外扩的图片直接缩到占位大小。

`failed` 中保留请求、占位元素和失败原因。重试同一页会跳过已经填充的槽位。交付前检查失败清单，避免写入临时路径或会话凭据。计时单位为毫秒。`toolMs` 包括 PAGX 和图像工具调用，`convertMs` 包括转换与挂载，`assetMs` 记录资源处理，`decodeMs` 包括解码与放置，`totalMs` 为整条流程耗时。图片阶段的 `exportMs` 与部分工具及资源处理时间重叠。

### CSS 颜色变量（#4907）

Ardot 的 `RenderWithData` 在 Fill、Stroke 或渐变色标上写入 `data-css-color`。变量缺失或名称不可用时，保留解析色。上游可写入 `data-css-color-unresolved="variable"` 或 `"name"`，启用颜色绑定和 `--html-report` 后可查看对应诊断。变量自身的透明度属于颜色值，独立画笔透明度另存为 `alpha`。

D2C 按画笔、共享颜色源的优先级读取 `data-css-color`，渐变色标可单独绑定。支持 `var(--name)`、带颜色或嵌套变量的 fallback，以及单条 `color`、`background-color`、`fill`、`stroke` 或 `stop-color` 声明。例如文本画笔的 `data-css-color="color: var(--brand, #334455)"` 在样式表中输出 `color: var(--brand, #334455)`。独立画笔透明度与变量解析后的颜色透明度相乘。依赖主题的 SVG 在实例中定义渐变，修改某一实例上的变量只影响该实例。

当变量链没有显式回退时，导出器在最后一个变量处补入当前画笔或色标的解析色。比如填充色为 `#FFFFFF` 时，`var(--a, var(--b))` 输出为 `var(--a, var(--b, #FFFFFF))`。同名变量在不同画笔上可有不同的回退色，外部主题仍可覆盖。

文字按绘制阶段和组作用域收集画笔。后绘制的普通不透明实色可覆盖较早的填充。需要保留下层的透明色、主题色或渐变通过多层背景和文字裁剪叠加，富文本分片各自绘制。Ardot 标记的 `data-text-stroke-overlay` 仅提供描边，复制的字形不会重复写入正文。多重文字描边当前只保留最上方一笔，导出报告中会给出提示。

### 可见性和布局（#4905）

隐藏层和总层透明度为零的层在可见 DOM 中省略，正透明度保留。被引用的蒙版只参与蒙版绘制。参与显式 Flex 容器的省略层保留匿名、不可交互的布局项，使用该层的已测尺寸、权重和交叉轴约束，父容器继续处理间距与内边距。脱离布局的省略层无需占位。若设计元数据标记 auto 而 PAGX 显式指定 includeInLayout=false，省略层按原生布局排除。模板中的源定义通过 `data-pagx-omitted` 区分 hidden、zero-opacity、mask、covered。

同一绘制栈内，后绘制的普通不透明直角矩形须完全覆盖前层的可证明绘制范围或裁剪窗口，才能剔除前层。固定尺寸下只按可确认的像素范围剔除，未知最小宽度的响应式页面保留遮挡候选。共享的亚像素边缘、依赖主题的画笔、未知绘制范围，以及会采样后景的中间效果均保留。动画、数据绑定及挂载导入文档跳过静态遮挡优化。比较 `--html-no-cull` 与默认输出可单独检查遮挡剔除。

当宿主提供最小栅格化比例且页面使用 `scale` 时，导出器会在布局与语义确定后复核相邻层。无变换的固定组可以逐级传递覆盖区域，只省略已确认完全被遮住的独立矩形。实际填充范围须与输出框一致，渐变色标须全部静态不透明，四边在最小比例下都至少留出两个像素。组自身的背景、流内项和共享定义保留。若上层的后代依赖背景取样或混合，即使其底色不透明也保留下层。

### 带绘制层的布局推断（#4910）

父层的背景和前景绘制始终留在原来的绘制阶段。静态容器没有显式布局时，`flowPaintedContent` 只对中间的真实兄弟层切分行列。顺序一致的内容使用 Flex，按原坐标计算间距和非对称边距。单列各行独立且视觉顺序不同于绘制顺序时，使用 CSS Grid 指定行号，维持 DOM 顺序、焦点顺序和背景采样关系。负裁剪原点只转换一次。固定绘制区域中的文本不会把外层容器撑高。单独的前景描边允许点击穿透。

显式绝对定位、跨实例、变换、蒙版或无法确定归属的内容保留原有定位，回退原因可从 `--html-report` 查看。

整体推断失败时，可在同一来源父层、同一合成实例内寻找含文本的连续兄弟。候选需要共同的交叉轴区间，且各项完整落在容器内。若绘制顺序与视觉顺序一致，使用局部 Flex。若水平排列的各项互不重叠但视觉顺序不同，使用 Grid 显式列号，沿用原 DOM 顺序。列宽保留设计间距，并允许文案加长时扩展。包装层的空隙允许指针穿透。与其他内容冲突或无法确认绘制范围时保留原始定位。

单段水平或竖直的平头居中实色描边可以有零尺寸的布局槽。伪元素沿路径中心绘制，保留线宽、坐标偏移和原始间距。虚线、圆头或多画笔可沿用 SVG 绘制。自适应容器的平滑圆角先核对实际尺寸与闭合轮廓，再用 CSS 圆角近似，报告会记录该近似。

显式换行参与段落测高，末尾换行产生的空行继承最后一段文字的样式。单行省略仍按一行布局。固定文本框使用 PAGX 指定的高度和段落对齐方式，自动高度文本随内容重排。`hug` 容器由子项和内边距撑高。「行业-零售」的说明段落为三行，每行 24 px。「完成签署」的文本框为 50 px，加上上下各 11 px 内边距，组件高 72 px。

### 10 份实稿复测（2026-12-14）

每种配置分别在设计宽度和 375 CSS px 下测试。下表为每个视口下 10 份稿件的合计，两种视口的计数相同。改动前使用 `a487b6c20`，参考输出使用第 5 节的 MJS。两轮均无文案增减、失效的资源引用或可比元素减少。

| 配置 | 可比元素对 | 原生多用绝对定位，改动前 → 后 | 仅参考端有的锚点 | 仅原生端有的锚点 |
| --- | ---: | ---: | ---: | ---: |
| 默认 | 2,199 | 21 → 0 | 14 | 19 |
| SVG、模板、命名 | 1,798 | 15 → 0 | 20 | 19 |

- **来源与过滤**　默认、SVG、带来源映射的 Handoff 和 Render 输出均匹配 12,083 条设计记录，包含 506 个组件 ID。两种 D2C 配置均省略 267 个隐藏、51 个零透明度、5 个完全遮挡节点，来源定义仍可查询。实稿缺少组件主名称、属性值及 `data-css-color`，这些字段用构造样例验证。
- **原生版本对照**　同一台机器、DPR 1、关闭浏览器 GPU 加速，修改前后 40 组配对截图逐像素一致。6 张角色卡的 18 个内容节点进入 Flex，负原点裁剪窗口中的 3 个组件按原绘制顺序进入 Grid。
- **单独开关遮挡剔除**　含三种省略原因及四种反例的构造样例截图一致。对有遮挡标记的 3 份实稿分别加上 `--html-no-cull`，12 组中 7 组完全一致，5 组有差异。任一 RGB 通道相差超过 16/255 的像素只出现在「行业-零售」和「详情页」375 px 视口横幅的单行边缘，每组最多 375 个。设计宽度下「详情页」SVG 配置的通道差值不超过 2/255。该现象在改动前也能复现。
- **参考脚本差异**　定位分类一致仍允许几何差异。「行业-零售」的原生 Flex 为七个透明项留位，三个可见行起点为 208、344、448 px，与 `pagx layout --id 301:4600` 一致。「Group 2147239001」保留负原点裁剪产生的 4 px 偏移。固定文本框、CSS 图形及保守遮挡判定也会影响边界或占位集合。
