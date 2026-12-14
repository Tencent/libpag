# `HTMLExporter` 原生 D2C 模块执行流程详解与架构图

## 目录

1. [模块定位与核心设计目标](#1-模块定位与核心设计目标)
2. [全局端到端执行流程图](#2-全局端到端执行流程图)
3. [目录文件划分与核心数据结构](#3-目录文件划分与核心数据结构)
4. [分阶段深度执行流程解析](#4-分阶段深度执行流程解析)
   - [阶段 0：多态入口、会话校验与文档准备（`HTMLExportSession.cpp`）](#阶段-0多态入口会话校验与文档准备htmlexportsessioncpp)
   - [阶段 1：文档建索引、模式探测与保守遮挡剔除（`D2CConverter.cpp`）](#阶段-1文档建索引模式探测与保守遮挡剔除d2cconvertercpp)
   - [阶段 2：画板发现、包装层展开与多坐标系几何解算（`D2CConverter.cpp` / `D2CGeometry.cpp`）](#阶段-2画板发现包装层展开与多坐标系几何解算d2cconvertercpp--d2cgeometrycpp)
   - [阶段 3：逐画板递归构建 IR 树与单子折叠（`D2CTree.cpp` / `D2CGraphics.cpp` / `D2CText.cpp` / `D2CSvg.cpp`）](#阶段-3逐画板递归构建-ir-树与单子折叠d2ctreecpp--d2cgraphicscpp--d2ctextcpp--d2csvgcpp)
   - [阶段 4：自底向上与整页布局推断（`D2CFlowLayout.cpp`）](#阶段-4自底向上与整页布局推断d2cflowlayoutcpp)
   - [阶段 5：整页语义标注与类名上下文传播（`D2CSemantics.cpp`）](#阶段-5整页语义标注与类名上下文传播d2csemanticscpp)
   - [阶段 6：源码映射、样式去重、资源解析与响应式封装（`D2CSourceMap.cpp` / `D2CEmitter.cpp` / `D2CStyle.cpp` / `D2CAssets.cpp`）](#阶段-6源码映射样式去重资源解析与响应式封装d2csourcemapcpp--d2cemittercpp--d2cstylecpp--d2cassetscpp)
5. [高保真模式（`fidelity`）与 D2C 模式（`d2c`）核心差异对照](#5-高保真模式fidelity与-d2c-模式d2c核心差异对照)
6. [常用调用方式速查](#6-常用调用方式速查)

---

## 1. 模块定位与核心设计目标

`src/pagx/html/d2c/`（公共接口声明于 `include/pagx/HTMLExporter.h` 与 `include/pagx/HTMLD2COptions.h`）是 `libpag` 原生 C++ 的 **PAGX → 可编辑响应式 HTML（Design-to-Code）导出引擎**。与默认高保真导出路径（`--html-profile fidelity`，追求与 `tgfx` 像素级一致的静态视觉复刻）不同，D2C 模块面向前端二次开发与 AI 代码生成下游，将内存中的 `PAGXDocument`（兼容携带 `Node::customData` 设计元数据的设计稿及原生程序化 PAGX 文档）转译为**结构精简、Flex 优先、文案可伸缩、语义标签清晰**的 HTML/CSS 代码。

其核心工程特征可概括为以下四点：

1. **中间表示（IR）多遍编译架构**：不直接从 `pagx::Layer` 拼接 HTML 字符串，而是先构建一棵由 6 类节点（`Box / Text / Input / Shape / Placeholder / Slot`）组成的内存 `D2CNode` 树，依次在同一棵 IR 树上完成**子树构建与折叠 → 流式布局推断（`Flowify`） → 整页语义标注（`Annotate`） → 样式签名去重与 DOM 发射（`Emitter`）**。
2. **多层次 Flex 布局还原与编辑韧性**：优先消费显式 `LayoutMode` 与 `__layout` / `__wrap_row*` 辅助层；对无显式布局的绝对定位容器，通过 Y/X 投影切分恢复行列、内边距与输入框（`<label><input>`）；整体推断失败时自动回退至**叠加区局部穿透 Flex 条带（`GroupLocalRun`）**与**底部文本撑高锚点（`staticAnchor`）**，确保文案增删后版面可自然伸缩。
3. **主题变量保真与样式表提纯**：原生识别画笔及渐变色标上的 `data-css-color` 绑定（`var(--brand, ...)` 及独立透明度 `color-mix(...)`），自动避让用户自定义变量名，对生成样式提取出现 `>= 3` 次的高频色变量（`--c1`、`--c2`）与字体族变量（`--ff-*`），并支持 `Rem / Vw / Scale / Zoom / None` 五种视口响应式适配及可隔离嵌入的 `Fragment` 容器查询（`100cqw`）。
4. **完整的下游工具链契约**：
   - **资源交付与占位契约**：可用位图直接落盘（内容哈希命名 + 原子重命名发布）或写入内存 ZIP；缺失哈希图或复杂图形输出 `.ph`（`.ph-img` / `.ph-icon`）占位标签并挂载 `data-node-id`、`data-export="png|svg"` 供下游导图工具回填。
   - **组件与源码溯源契约**：保留折叠继承后的 `data-comp-id` / `data-comp-name`、可选重复组件 `<template data-comp>`，并无条件附带 `<template data-pagx-source-map>` 记录完整原始图层树、共享 `Composition` / `Mask` 引用及剔除原因（`hidden / zero-opacity / mask / covered`）。

---

## 2. 全局端到端执行流程图

从 CLI 或 C++ 静态接口进入，至最终产物交付，D2C 模块共经历 **7 个核心阶段（阶段 0 ～ 阶段 6）**：

```mermaid
flowchart TD
    subgraph Stage0 ["阶段 0：多态入口、会话校验与文档准备 (HTMLExportSession.cpp)"]
        direction TB
        CLI(["CLI: pagx export --format html --html-profile d2c<br/>CommandExport::ExportToHTML()"]) --> Load["PAGXImporter::FromFile()<br/>PrepareDocumentForRendering()"]
        Load --> API_Files(["HTMLExporter::ToD2CFiles(doc, filePath, opts)"])
        API_HTML(["HTMLExporter::ToD2CHTML(doc, resourceDir, mode, opts)"]) --> OpenSingle["Session::open(single=true)"]
        API_Data(["HTMLExporter::ToD2CData(doc, opts)"]) --> OpenSingle
        API_Files --> OpenBatch["Session::open(single=false)"]

        OpenSingle --> Validate["参数校验 (iconMax / scopeId / fontCSS)<br/>按需 applyLayout() 并检查未解析导入"]
        OpenBatch --> Validate
    end

    subgraph Stage1_2 ["阶段 1 & 2：建立文档索引并选择画板 (D2CConverter.cpp)"]
        direction TB
        Validate --> InitConv["构造 d2c::Converter(doc, opts)：<br/>1. CollectMaskReferenceLayers() 标记蒙版引用层<br/>2. 探测 design 设计稿标志与 staticLayout 静态布局门禁<br/>3. 记录唯一 sourceParents 与定位标记冲突数 conflicts"]
        InitConv --> FindFrames["Converter::frames() 筛选画板<br/>单页入口检查唯一匹配，批量入口生成文件名"]
    end

    subgraph Stage3_5 ["阶段 3 ~ 5：逐画板 IR 构建、流式布局推断与语义标注"]
        direction TB
        FindFrames --> FrameLoop["按场景顺序遍历每个选中画板 Frame → Session::render()"]
        FrameLoop --> SelectPage["selectPage 按绘制根执行静态遮挡分析<br/>sourceRoot 只决定来源图范围"]
        SelectPage --> BuildIR["阶段 3：Converter::buildPage(frame, stats)<br/>扣除一次画板原点偏移 (-bounds.x, -bounds.y)<br/>递归调用 build() 构建六类 D2CNode 子树 (穿透包装层 + Collapse 单子折叠)"]
        BuildIR --> SubFlow["阶段 4a 容器布局<br/>静态、无显式布局的普通容器使用 Flowify<br/>绘制分段的容器单独推断真实内容"]
        SubFlow --> PageFlow["阶段 4b 整页布局<br/>有绘制分段时复用内容推断<br/>普通静态画板使用 Flowify(page, root=true)"]
        PageFlow --> SemPass["阶段 5：Annotate(page) 整页语义标注<br/>识别 button / h1~h3~p~span / header / nav / footer / section<br/>沿树向下传播 semanticContext 生成语义类名提示 hint"]
    end

    subgraph Stage6 ["阶段 6：源码映射、样式去重、资源解析与产物封装 (D2CEmitter.cpp)"]
        direction TB
        SemPass --> BuildMap["构造 SourceMap：BFS 遍历原始图层与预合成<br/>生成 &lt;template data-pagx-source-map&gt; 定义图"]
        BuildMap --> EmitPrep["Emitter::prepare(page)：<br/>收集自定义 var(--*) 防命名冲突、统计主字体与重复组件频次"]
        EmitPrep --> EmitDOM["Emitter::emitChildren(page)：<br/>解析可用图片资源 (Assets::resolve) 或输出 .ph 占位<br/>按属性集去重分配 CSS 类、登记 SVG symbol 精灵图与组件模板"]
        EmitDOM --> BuildCSS["Emitter::stylesheet()：<br/>提取 &gt;=3 次高频色为 --cN、字体为 --ff-*<br/>按 Rem / Vw / Scale / Zoom 重写单位并拼装 FullDocument 或作用域 Fragment"]
    end

    BuildCSS --> Deliver{"按入口交付产物"}
    Deliver -- "ToD2CHTML" --> OutStr(["写出资源目录文件 + 返回 HTML 字符串"])
    Deliver -- "ToD2CFiles" --> OutDisk(["临时目录 .pagx-stage-N 写盘校验<br/>fs::rename 原子发布 HTML 与图片 + 记录 writtenFiles"])
    Deliver -- "ToD2CData" --> OutZip(["MemZipWriter 写入 assets/* 与 index.html<br/>zip.finish() 返回内存 Data"])
```

---

## 3. 目录文件划分与核心数据结构

### 3.1 `src/pagx/html/d2c/` 源码职责矩阵

| 文件路径 | 行数 | 核心类 / 函数 | 职责与阶段产物 |
| :--- | ---: | :--- | :--- |
| `include/pagx/HTMLD2COptions.h` | 71 | `HTMLD2CFit`、`HTMLD2COptions`、`HTMLD2CReport` | 定义视口适配枚举、选板/剔除/图标/资源目录/作用域/字体等配置项，以及文档级与画板级诊断报告结构 |
| `include/pagx/HTMLExporter.h` | 210 | `ToD2CHTML`、`ToD2CFiles`、`ToD2CData` | 在 `HTMLExporter` 上声明三态 D2C 静态导出入口，保持原有 `HTMLExportOptions` 二进制 ABI 兼容 |
| `HTMLExportSession.cpp` | 316 | `Session`、`Destinations`、`Publish` | 会话生命周期管理、选项正则校验、多画板重名安全落盘路径推导、临时目录原子发布（`rename`）与内存 ZIP 编排 |
| `D2CNode.h` | 153 | `D2CNode`、`Layout`、`TextRun`、`SvgContent`、`Frame` | 定义 6 类 IR 节点（`Box/Text/Input/Shape/Placeholder/Slot`）、Flex 和 Grid 描述、富文本分片与 SVG 载荷 |
| `D2CConverter.h` / `D2CConverter.cpp` | 578 | `Converter::Converter`、`expand`、`cull`、`frames`、`sourceRoot` | 文档级索引初始化、`design`/`staticLayout` 判定、`__layout`/`__clip` 透明展开、保守遮挡剔除及画板发现过滤 |
| `D2CGeometry.cpp` | 260 | `placement`、`localBounds`、`parentBounds`、`subtreeExtent` | 区分设计稿作者矩阵与布局解算坐标、计算本地包围盒/父系包围盒/未裁剪子树外延，提供 CSS 数值格式化工具 |
| `D2CTree.cpp` | 696 | `buildPage`、`build`、`graphic`、`Collapse`、`SelectPaint` | 递归将 `Layer` 子树编译为 `D2CNode` 树：分流槽位、纯文本、蒙版组、图形/占位、复杂插画、四阶段混合绘制容器与单子折叠 |
| `D2CGraphics.cpp` | 355 | `Converter::paint`、`PaintValue`、`RoundRect` | 将填充、线性/径向渐变、三次贝塞尔圆角路径、细线、虚线/实线描边、内外阴影、背景模糊与亮度滤镜转译为 CSS 属性表 |
| `D2CText.cpp` | 220 | `Converter::textNode`、`RestoreLines` | 提取富文本 `TextRun`（含渐变字、描边字、大小写、阴影），从 `GlyphRun` 基线恢复隐式换行，判定定宽折行与单行省略 |
| `D2CSvg.cpp` | 324 | `Converter::svg`、`SvgWriter` | 在 `--html-svg-icons` 开启时将复杂矢量层（含 `MergePath`/`RoundCorner`/`TrimPath`/`Polystar` 修饰器与蒙版）转为内联 SVG 载荷（上限 1500 步） |
| `D2CFlowLayout.cpp` | 574 | `Flowify`、`flowPaintedContent`、`Infer`、`Region`、`GroupLocalRun` | 恢复行列 Flex 和输入框，单独处理绘制分段的容器及需要保持绘制顺序的 Grid 行 |
| `D2CSemantics.cpp` | 227 | `Annotate`、`Button`、`Meaningful` | 整页布局定型后标注 `button`、`h1~h3/p/span`、`header`、`nav`、`footer`、`section`，并向下传播语义上下文生成类名提示 |
| `D2CColorBinding.h/.cpp` | 187 | `ColorBinding::Read`、`cssValue`、`cssProperty` | 解析画笔与共享色源上的 `data-css-color` 主题变量绑定（支持嵌套 `var()` 与颜色函数 fallback，以及 `color-mix` 独立透明度合成） |
| `D2CSourceMap.h/.cpp` | 224 | `SourceMap` | 构建画板级 `<template data-pagx-source-map>` 原始节点图，并为可见 DOM 元素生成 `data-pagx-owner/source-ref/instance-path` 属性 |
| `D2CEmitter.h/.cpp` | 451 | `Emitter::prepare`、`emit`、`symbol`、`write` | 预扫描自定义变量与主字体，遍历 IR 生成 HTML 标签、`<svg class="sprite">` 精灵图、组件 `<template>` 及缩放脚本 |
| `D2CStyle.cpp` | 421 | `Emitter::nodeStyle`、`stylesheet`、`Units` | 计算节点级盒模型/Flex/Grid/文本/图片适配 CSS，提取高频调色板 `--cN` 与字体 `--ff-*`，在保护 `var()` 前提下执行响应式单位换算 |
| `D2CAssets.cpp` | 124 | `Assets::resolve`、`Assets::pathFor` | 按优先级解析内存 `Image::data`、`data:` URI、`hash:` 资源目录与相对路径图片，防目录穿越并写出磁盘或 ZIP 资源 |

### 3.2 核心 IR 结构 `D2CNode`

后续所有阶段共享同一棵由 `D2CNode`（`D2CNode.h` 第 62–128 行）构成的值语义树：

- **节点种类（`Kind`）**：
  - `Box`：通用容器节点（对应显式 Flex 容器、推断出的 `__band`/`__content` 行列容器、语义区段、按钮或输入框外层 `<label>`）。
  - `Text`：富文本节点，持有 `std::vector<TextRun> runs` 与最长非空主分片下标 `baseRun`。
  - `Input`：由 `Flowify -> InputField` 几何与占位词规则识别出的表单输入控件（渲染为 `<input type="text|email">`）。
  - `Shape`：纯 CSS 即可完整表达的几何叶子节点（矩形、圆角路径、椭圆、细分割线或 `<6000` 字符 `clip-path: path(...)`）。
  - `Placeholder`：位图、复杂插画、非流式半透明装饰或图标载荷；发射阶段根据 `svg` / 可解析 `image` / 未就绪资源三路分流为 `<svg>`、`<img>` 或 `.ph` 占位符。
  - `Slot`：显式 Flex 容器中被隐藏、零透明度、遮挡剔除或作为蒙版的流内参与层，渲染为 `<div aria-hidden="true">` 空槽以保留主轴间距与 `flex-grow` 比例。
- **关键几何与布局字段**：
  - `box`（父坐标系布局框）与可选 `inkBounds`（设计稿未测高路径越出零尺寸 Flex 槽时的真实墨迹范围，发射为 `::before` 伪元素）；
  - `layout`（可选 `Layout`：方向 `row`、`gap`、`rowGap`、`padding`、`wrap`、`align`、`justify`）；
  - 子项约束：`widthType / heightType`（`Fixed / Hug / Fill`）、`flow`、`grow`、`stretch`、`marginLeft / marginTop`、`alignSelf`；
  - 推断回退标记：`inferred`、`stacked`、`backgroundLayer`、`staticAnchor`（相对定位撑高锚点）、`passThrough`（局部合成容器 `pointer-events: none`）、`fits`（流内文本未超出设计高度，允许 `height` 转为 `min-height`）。

---

## 4. 分阶段深度执行流程解析

### 阶段 0：多态入口、会话校验与文档准备（`HTMLExportSession.cpp`）

三个公共入口共用 [HTMLExportSession.cpp](../HTMLExportSession.cpp) 的 `Session`。导出会话校验选项并准备资源，按需执行 `applyLayout()` 和检查外部导入。选板、来源映射、布局推断或 Handoff 等功能需要分析设计树时，会话建立一次 `Converter` 索引。

1. `open` 按配置选择画板或整个文档画布。
2. `render` 为每页区分选定视口、绘制根与来源根。绘制根限定遮挡分析范围，来源根决定 `SourceMap` 的定义范围，报告仍使用选定画板的名称、ID 和尺寸。
3. `BuildHTML` 生成页面，`completed` 汇总每页的遮挡数量和诊断。

- **单画板与批量导出**
  - `ToD2CHTML` / `ToD2CData` 传入 `single = true`，若匹配画板多于 1 张则返回候选序号与名称提示调用方显式指定 `frameName` 或 `frameIndex`。
  - `ToD2CFiles` 传入 `single = false`，只建立一次 `Converter` 文档索引，通过 `Destinations()` 为多画板生成 `<stem>-<清洗后画板名>.html`（对 `Board/A` 与 `Board:A` 等清洗后同名路径自动追加 `-2`、`-3` 大小写不敏感去重后缀），每张画板拥有独立同名资源目录。
- **写入磁盘**　`Publish` 先把页面或单个资源完整写入目标父目录中的临时文件，再通过 `fs::rename` 替换目标文件。

---

### 阶段 1：文档建索引、模式探测与保守遮挡剔除（`D2CConverter.cpp`）

`Converter` 与导出会话分别负责文档索引和逐页分析。

1. **蒙版定义层隔离**：调用 `CollectMaskReferenceLayers(doc, &masks)` 收集所有被 `Layer::mask` 引用的图层；此后 `Converter::omitted(layer)` 按优先级区分四类省略原因：`"hidden"`（`!visible`）、`"zero-opacity"`（`alpha <= 0`）、`"mask"`（作为蒙版被引用）、`"covered"`（被上层完全遮挡）。
2. **双模式与静态性门禁**：
   - **`design` 模式**：只要任一图层带有 `customData["node-type"]` 或存在 `__layout` 辅助包装层，即置 `design = true`，启用设计稿元数据语义（如 `stack-positioning`、`cocraft-width-size-type`、画板搜索规则与布局偏移剥离）。
   - **`staticLayout` 门禁**：当文档包含动画（`Animation` / `timelines`）、数据绑定（`DataBind` / `ViewModel` / `vmContext`）、状态机（`StateMachine`）或外部挂载合成（`isMountedComposition` / `externalDoc`）时置 `staticLayout = false`，**自动跳过静态遮挡剔除与启发式 `Flowify` 布局重构**，防止破坏运行时动态属性。
3. **逐页遮挡剔除**（`Converter::selectPage` 和 `Converter::cull`）
   - 当 `options.cullOccluded && staticLayout` 时触发，按同父子列表逆序考察上层 `upper` 对下层兄弟 `lower` 的覆盖关系：
   - **上层不透明矩形证明（`Cover(upper)`）**：要求 `upper` 无圆角（`roundness == 0`）、`alpha == 1`、`BlendMode::Normal`、无蒙版/滤镜/图层样式/3D 变换/约束，且画笔为无 `ColorBinding` 主题变量绑定的纯不透明实色或全不透明色标渐变（防止主题切换为半透明色时漏出底层）；矩阵仅允许平移、缩放、镜像或 90° 整倍旋转。
   - **中间采样屏障（`backdrop`）**：若某兄弟子树含非 `Normal` 混合模式或 `BackgroundBlurStyle`（毛玻璃需采样底层画布），立即中断（`break`）越过该层的向下剔除。
   - **亚像素抗锯齿边缘保护（`Covers`）**：要求上层边沿满足 `b >= a + 1`（至少外扩 1px）或**精确落在同一整数像素边界**（`a == b && a == floor(a)`），共享非整数亚像素边沿时保留下层以防抗锯齿漏边。
   - 收集完毕后一次性提交 `occluded` 集合，并清空依赖可见性的 `expanded / bounds / extents` 缓存。

---

### 阶段 2：画板发现、包装层展开与多坐标系几何解算（`D2CConverter.cpp` / `D2CGeometry.cpp`）

1. **画板发现与回退（`Converter::frames`）**：
   - **设计稿模式（`design == true`）**：按层级扫描可见层（自动穿透顶层 `__layout`）。若某级出现 `node-type == "15"`（标准画板），选取该级所有 `15` 以及宽高均 `>= 320` 的 `4 / 16` 大容器层；若全树无 `15`，则从顶层沿仅含大尺寸候选（`>= 320×320`）的单层包装链向下剥离，取该级所有非文本层（`node-type != "13"`）。
   - **普通画布回退**：若仍无候选（普通 PAGX 文档，或设计稿顶层仅有纯文本），推入 `layer = nullptr`（名称 `"page"`，尺寸 `doc.width × doc.height`）。
2. **透明辅助层展开（`Converter::expand`）**：
   - 在 `design` 模式下穿透两类编译器/设计器生成的透明包装层：
     - `__layout`：将子层的 `LayoutMode` 提升赋给当前容器 `result.layout`，并直接提升孙层为流内候选；
     - `__clip`：当满足透明无变换且 `scrollRect` 原点为 `(0, 0)` 时，标记 `result.clip = true` 并递归拍平其子层列表。
   - **隐藏流内项保位**：对于 `!visible(c)` 的子层，若父层具有显式布局且 `c->includeInLayout && FlowItem(c)`，仍将其保留在 `expand` 结果中，后续在 `build()` 中转化为匿名 `Kind::Slot` 占位槽。
3. **作者矩阵与解算坐标剥离（`Converter::placement`，`D2CGeometry.cpp` 第 159–177 行）**：
   - 设计工具导出的图层在 `applyLayout()` 后，`BuildLayerMatrix` 中已混入自动布局解算出的平移 `layoutPosition()`。由于 D2C 输出的 CSS Flex 会由浏览器重新排布流内位置，`placement()` 会先减去自动解算偏移，仅在作者显式指定了 `left / right / centerX` 或 `top / bottom / centerY` 的轴向上加回对应位移，彻底消除二次叠加平移。

---

### 阶段 3：逐画板递归构建 IR 树与单子折叠（`D2CTree.cpp` / `D2CGraphics.cpp` / `D2CText.cpp` / `D2CSvg.cpp`）

阶段 1 ～ 阶段 3 的完整判定与递归分流逻辑如下：

```mermaid
flowchart TD
    Start(["Converter::build(out, layer, flow, offset, parentWidth)"]) --> VisCheck{"visible(layer)?"}
    VisCheck -- "否" --> IsFlowSlot{"flow 且<br/>includeInLayout?"}
    IsFlowSlot -- "是" --> EmitSlot(["生成 Kind::Slot 空布局槽<br/>Hug 降级为 Fixed，保留解算尺寸与 grow"])
    IsFlowSlot -- "否" --> RetEmpty(["直接忽略返回"])

    VisCheck -- "是" --> CycleGuard{"深度 &lt; 512 且<br/>当前递归栈未成环?"}
    CycleGuard -- "否" --> DiagCycle(["记录诊断 cyclic/deep layer 并返回"])
    CycleGuard -- "是" --> InitBase["base() 初始化 D2CNode + expand(layer) 展开包装层<br/>(__slot 层提取首个合法数字编辑器子 ID)"]

    InitBase --> BranchText{"1. 纯文本叶节点?<br/>(node-type=13 / TextBox /<br/>无几何纯文本，且无子层与合成)"}
    BranchText -- "是" --> BuildText(["textNode() (D2CText.cpp)：<br/>收集富文本 TextRun + 渐变字/描边/阴影<br/>按 GlyphRun 恢复隐式换行 → 输出 Kind::Text"])

    BranchText -- "否" --> BranchMask{"2. 简单平移蒙版组?<br/>(layer-&gt;mask 且本层与蒙版<br/>均为纯平移且含子层)"}
    BranchMask -- "是" --> BuildMask(["以 mask 包围盒为容器 box，置 clip=true<br/>提取蒙版 border-radius / clip-path<br/>按蒙版原点偏移递归构建子层 → 输出 Kind::Box"])

    BranchMask -- "否" --> CalcStats["stats(layer) 统计子树 {text, images, graphics, font}"]
    CalcStats --> BranchGraphic{"3. 无文本且无展开合成<br/>且无隐藏布局槽，满足 imageSlot<br/>或非多图标面板容器?"}

    BranchGraphic -- "是" --> GraphicDispatch["Converter::graphic() (D2CTree.cpp / D2CGraphics.cpp)：<br/>· 含图片或非流式重装饰 → Kind::Placeholder (校验纯矩形/椭圆单图置 useImageAsset)<br/>· 无子层且 SimpleShape → 调 paint() 转 CSS (圆角/渐变/阴影/clip-path) → Kind::Shape<br/>  (零尺寸槽外溢路径记入 inkBounds 供 ::before 绘制)<br/>· 其余图形 → Kind::Placeholder (max &gt; iconMax 判大图)<br/>· 若开启 --html-svg-icons 且非位图装饰 → SvgWriter::write() 生成矢量 SvgContent"]

    BranchGraphic -- "否" --> BranchIllus{"4. 复杂插画合并?<br/>(!layout 且 graphics &gt;= 20<br/>且字小/图多且无底板)"}
    BranchIllus -- "是" --> MergeIllus(["整棵子树合并为单个大图 Kind::Placeholder"])

    BranchIllus -- "否" --> WrapperPenetrate{"5. 无绘制透明包装层?<br/>(!flow 且无 layout/paint/clip/mask/<br/>blend/component 且 alpha=1 纯平移)"}
    WrapperPenetrate -- "是" --> PassKids(["不建当前 Box，累加平移 offset<br/>直接将子层递归输出至父级 out"])

    WrapperPenetrate -- "否" --> BuildContainer["6. 构建普通容器 Kind::Box：<br/>· 仅当子项 subtreeExtent 越出裁剪窗或负原点 scrollRect 时置 clip=true<br/>· 全 __wrap_row 横向辅助行自动拍平为 row+wrap 容器<br/>· 原生混合层按 Background → Composition(压入 instances) → Text/Children → Foreground 四阶段保序构建"]
    BuildContainer --> SubFlowify["若 staticLayout 且无显式 layout 且无前景绘制阶段：<br/>执行自底向上 Flowify(n, root=false)<br/>计算 Fits(n) 并在满足无损条件时执行 Collapse(n) 单子折叠"]
```

#### 子树构建中的四项关键细节

1. **`GlyphRun` 隐式换行恢复（`D2CText.cpp::RestoreLines`）**：设计稿中宽度自适应文本若由排版引擎产生折行但原文未含 `\n`，D2C 会比对 `GlyphRun::y` 基线跳变（`> 0.5px`）。**仅当字形总数与 UTF-8 码点数严格 1:1 对齐时**（排除连字、复杂合字或单字符多字形 Emoji），才在精确字符边界插入 `\n`（或将行尾空格替换为 `\n`），否则保留原文并交由 `fixedWidth` 引导浏览器自然折行。
2. **三次贝塞尔圆角矩形逆向还原（`D2CGraphics.cpp::RoundRect`）**：许多设计工具会将圆角矩形导出为由直线与三次贝塞尔曲线组成的 `Path`。`RoundRect()` 检测路径顶点（`<= 18` 个动作）是否紧贴四边容差带（`0.6px`）并反推四角独立半径，将其还原为原生 CSS `border-radius` 而非退化为不可缩放的 `clip-path: path(...)` 或资源占位。
3. **带修饰器的独立沙盒 SVG 编译（`D2CSvg.cpp::SvgWriter`）**：开启 `--html-svg-icons` 时，若图层组内含 `MergePath`（布尔运算）、`RoundCorner`、`TrimPath` 或 `Polystar`，`SvgWriter` 会在惰性创建的临时 `scratch` 文档中调用 `ModifierResolver` 解算几何，并遵循 PAGX“子组未完结几何向父级后续画笔传递”规则，避免污染原文档共享节点；单图标指令数超过 `1500` 步时自动中止并安全回退为 `.ph` 占位。
4. **无损单子容器折叠（`D2CTree.cpp::Collapse`）**：容器返回前，若当前 `Box` 无背景绘制、无裁剪、不透明、无混合/变换、无内边距且仅有 1 个非 `Slot` 子节点（尺寸与组件标识兼容），自动将该包装盒折叠消除，把坐标偏移、`flow / grow / stretch` 及外层 `component-id` 无损下沉至唯一子节点（`SourceMap` 同时通过 `data-pagx-component-ref` 保留原组件实例溯源）。

---

### 阶段 4：自底向上与整页布局推断（`D2CFlowLayout.cpp`）

静态容器优先使用原稿中的显式布局。无显式布局时，推断方式取决于容器是否拆分自身绘制。

- `buildContents` 在背景和前景之间标记真实子层的范围。`flowPaintedContent` 验证坐标系、父层、合成实例、变换和几何范围。绘制顺序与行列顺序一致时复用 `MakeRun` 生成 Flex 行。每行只有一个内容项、行间互不重叠且顺序不同时，`Layout::gridRows` 和 `D2CNode::gridRow` 指定视觉位置，DOM 保持原有顺序。固定绘制边界内的内容不会触发外层的 `staticAnchor`。
- 无法完整分行时，仅在确认独立的连续兄弟范围内尝试局部 Flex。合成展开、显式绝对定位、三维变换或跨蒙版的候选保留原定位。前景纯描边允许指针穿透，正文、填充与资源占位保留命中能力。
- 普通容器在子节点几何齐备后调用 `Flowify(node, root, report)`，下图描述这条路径。

```mermaid
flowchart TD
    Entry(["Flowify(node, root, report)"]) --> HasKids{"children 非空?"}
    HasKids -- "否" --> EndFlow(["返回"])
    HasKids -- "是" --> AbsorbRootBG["1. 全铺背景吸收：<br/>若首子项为无变换 Mergeable Shape 且与容器等大 (±1px)<br/>将其 paint 提升至容器自身并移除首子项"]

    AbsorbRootBG --> TryInfer["2. 调用 Infer(node, root) 尝试整容器流式重构"]
    TryInfer --> GuardCheck{"前置门禁校验：<br/>· 无带 transform 的子项?<br/>· 非根容器无内容向下越界?<br/>· 不全为越界装饰图?<br/>· 越界装饰未与后续流内项交错重叠?"}

    GuardCheck -- "任一不满足 (返回原因)" --> FallbackPath["记录诊断 reason → 进入两级局部回退"]
    GuardCheck -- "全部通过" --> SplitY["分离越界装饰至 under / over<br/>对流内候选 rest 执行 Y 轴投影切分 Split(rest, row=false)"]

    SplitY --> CanSplit{"Y 轴切出多行<br/>或 X 轴切出多列<br/>或存在全包围底层 Background?"}
    CanSplit -- "否 (overlapping children)" --> RestoreKids["按原 z 序恢复 children"] --> FallbackPath

    CanSplit -- "是" --> BuildCol["Column(node, rest, bands) 递归分区：<br/>每个多元素分带进入 Region(subset)"]

    subgraph RegionRecurse ["Region(subset) 递归切分与控件识别"]
        direction TB
        RegStart["计算子集包围盒并归零局部坐标"] --> RegY{"Y 轴 Split &gt; 1 行?"}
        RegY -- "是" --> RegCol["Column() 纵向排布 + GroupInset() 合并同缩进连续段"]
        RegY -- "否" --> RegX{"X 轴 Split &gt; 1 列?"}
        RegX -- "是" --> RegRow["Row() 横向排布：<br/>探测顶/中/底对齐 (&lt;1px) 与均匀 gap (&gt;=2 间距误差 &lt;1px)"]
        RegX -- "否" --> RegBG{"存在全包含底层<br/>Background(nodes)?"}
        RegBG -- "否" --> RegStack["标记 stacked=true 保留局部绝对层叠"]
        RegBG -- "是" --> MergeBG["剥离底板：若 Mergeable 则吸收 paint 至容器<br/>否则置 backgroundLayer=true 全铺底层"]
        MergeBG --> CheckInput{"Mergeable 且满足<br/>InputField() 输入框几何与占位词?"}
        CheckInput -- "是" --> MakeInput["容器设为 tag='label', role='field' 横向居中 Flex<br/>末尾文本转为 Kind::Input (grow=1, 识别 email/text)"]
        CheckInput -- "否" --> StripRec["对其余前景节点再次执行 Y 轴 Split + Column()"]
    end

    BuildCol --> RegStart
    RegCol --> UnwrapBand["若仅生成单个等大无背景 __band 则拍平至当前容器<br/>前后拼回 under / over 越界装饰层 → 完成整容器推断"]
    RegRow --> UnwrapBand
    RegStack --> UnwrapBand
    MakeInput --> UnwrapBand
    StripRec --> UnwrapBand

    subgraph Fallbacks ["推断失败时的两级编辑韧性回退"]
        direction TB
        FallbackPath --> LocalRun["回退 1：GroupLocalRun(node) 叠加区局部 Flex<br/>寻找同源父层、同合成实例、主轴单调前进、交叉轴重叠、<br/>且与外部兄弟无部分相交的最长含文本连续序列 (&gt;=2 项)<br/>封装为 pointer-events:none 局部 Hug Flex 容器<br/>(非末尾文本套 min-width/height 保护槽)"]
        LocalRun --> StaticAnchor["回退 2：staticAnchor 底部撑高锚点<br/>取最底部非流式子项 anchor，若为无变换非居中文本/流式盒<br/>置 anchor.staticAnchor=true (position:relative)<br/>将上下留白转为容器 paddingTop / paddingBottom"]
    end
```

---

### 阶段 5：整页语义标注与类名上下文传播（`D2CSemantics.cpp`）

当 `buildPage` 完成整棵树的构建与顶层 `Flowify` 后，`Annotate(page)`（第 92–226 行）先把全树按前序遍历线性化为带子树区间 `[i, end)`、文本计数 `texts` 与版权词标记 `copyright` 的数组，随后分五步完成语义化：

1. **按钮识别（`Button`）**：尺寸 `<= 480×64`、子项 `<= 3` 个、仅含 1 个单行文本（其余仅限图标/形状）且具备圆角视觉特征（`border-radius` + `background / box-shadow / outline`）或图层名含 `按钮|button|btn` 的 `Box` → 标为 `<button type="button">`，`role = "btn"`，`semanticContext = true`。
2. **文本层级映射**：`<button>` 或 `<label>` 内部文本强制使用 `<span>`；其余文本按主分片字号与字重映射为页面首个最大字号 `<h1>`（`>= 28px`）、其余大标题 `<h2>`（`>= 28px`）、中标题 `<h3>`（`>= 20px` 且 `weight >= 500`）及正文 `<p>`。
3. **页眉与导航（`<header>` / `<nav>`）**：检查前 3 个顶层非背景块（自动穿透无绘制推断包装层），将贴顶（`y <= 1`）、宽 `>= 90%` 页宽、高 `<= 120px` 且含文本的容器标为 `<header>`；进一步将其内部首个含 `>= 3` 个有字子项的横向 Flex 容器标为 `<nav>`。
4. **页脚与内容区段（`<footer>` / `<section>`）**：沿最末非背景块链向下查找，若满足 `texts >= 8` 且含 `© / copyright / 版权所有` 则标为 `<footer>`；其余页眉页脚之外宽 `>= 95%` 页宽、高 `>= 200px` 的最内层大块标为 `<section>`（包裹 `<h1>` 的首屏区段赋予 `role = "hero"`）。
5. **角色兜底与上下文类名合成**：未命中特定标签的节点按形态赋予默认 `role`（如 `card`、`row`、`col`、`stack`、`spacer`、`img`、`icon`、`line`、`shape`），并将最近一层 `semanticContext` 祖先的 `role` 作为前缀拼接出 `n.hint`（例如 `header-nav`、`card-title`、`btn-text`），直接驱动后续样式表生成人类可读的语义类名。

---

### 阶段 6：源码映射、样式去重、资源解析与响应式封装（`D2CSourceMap.cpp` / `D2CEmitter.cpp` / `D2CStyle.cpp` / `D2CAssets.cpp`）

`Session::render()` 保留选定画板的名称和视口，对绘制根执行 `selectPage`。启用来源映射时，`sourceRoot` 从绘制根沿可确认归属的匿名裁剪层向上查找所属设计容器。扩大来源范围只影响定义图，绘制与遮挡分析仍限于原来的范围。

```mermaid
flowchart TD
    RenderIn(["Session::render(frame, mode, ctx, stats)"]) --> GenMap["1. SourceMap 构造 (D2CSourceMap.cpp)：<br/>从 sourceRoot 或 doc.layers 出发 BFS 编码原始图层与预合成<br/>记录 data-pagx-omitted 与画笔/滤镜元数据节点<br/>产出 &lt;template data-pagx-source-map&gt;"]

    GenMap --> Prepare["2. Emitter::prepare(page) (D2CEmitter.cpp)：<br/>· 扫描全部 var(--*) 记入 authoredVariables 防命名冲突<br/>· 选出自适应单位变量名 (--u / --u2...)<br/>· 统计出现最多的主字体 dominant 与组件复用次数 components"]

    Prepare --> FitMode["3. 决议视口适配模式 report.fit：<br/>Auto 模式下画板宽 &lt;= 750 选 Rem，&gt; 750 选 Scale"]

    FitMode --> WalkEmit["4. Emitter::emitChildren(page) 递归生成 DOM"]

    subgraph NodeEmit ["单节点发射流水线 Emitter::emit()"]
        direction TB
        NStart["若 useImageAsset 且无 svg → Assets::resolve(image)<br/>(优先级: Image::data → data: URI → assetsDirectory 哈希图 → 本地相对路径)"] --> CalcCSS["nodeStyle() 计算盒模型 / Flex 或 Grid / 文本折行省略 / object-fit<br/>classFor(hint, css) 以规范化 Style 映射去重分配类名<br/>(inkBounds 外溢路径额外生成 ::before 伪元素规则)"]
        CalcCSS --> KindDispatch{"按 D2CNode::Kind<br/>分流标签与内容"}
        KindDispatch -- "Box" --> TagBox["输出 div / header / nav / section / footer / button / label<br/>递归调用 emitChildren()"]
        KindDispatch -- "Text" --> TagText["输出 h1~h3 / p / span + runHTML() 富文本内联分片<br/>(含显式换行时挂载 .pagx-lines 保护末尾空行)"]
        KindDispatch -- "Input / Slot / Shape" --> TagLeaf["Input → input[type, placeholder]<br/>Slot → div[aria-hidden='true']<br/>Shape → div"]
        KindDispatch -- "Placeholder" --> PhRoute{"载荷可用性三路分流"}
        PhRoute -- "含 SvgContent" --> EmitSvg["含 var(--*) 主题变量 → 内联 svg 实例化渐变 ID<br/>静态矢量 → 按 viewBox+body 去重注册 &lt;symbol&gt; 并输出 &lt;use&gt;"]
        PhRoute -- "图片 URL 已解析" --> EmitImg["输出 &lt;img src='...' alt='...'&gt;"]
        PhRoute -- "未解析资源 / 复杂图形" --> EmitPh["输出 div.ph.ph-img 或 i.ph.ph-icon<br/>挂载 data-ph / data-src / data-export='png|svg'"]
        TagBox --> AttachMeta["挂载 data-comp-id/name + SourceMap::attributes()<br/>若开启 templates 且组件出现 &gt;=2 次，首次输出追加 &lt;template data-comp&gt;"]
        TagText --> AttachMeta
        TagLeaf --> AttachMeta
        EmitSvg --> AttachMeta
        EmitImg --> AttachMeta
        EmitPh --> AttachMeta
    end

    WalkEmit --> NStart
    AttachMeta --> GenCSS["5. Emitter::stylesheet() 生成样式表 (D2CStyle.cpp)：<br/>· OutsideVariables() 跳过作者 var(...) 统计颜色频次<br/>· 出现 &gt;=3 次的颜色提权为 --c1, --c2...，字体提权为 --ff-*<br/>· Rem / Vw 模式重写非引号数值 px 为 rem 或 calc(v * var(--u))"]

    GenCSS --> WrapOut{"6. mode 输出封装"}
    WrapOut -- "FullDocument" --> OutDoc(["拼装 &lt;!DOCTYPE html&gt; + Google/自定义字体 link + &lt;style&gt;<br/>+ 隐藏 svg.sprite + (.page-wrap) .page + 组件与源码 template + FitScript"])
    WrapOut -- "Fragment" --> OutFrag(["自动生成内容哈希作用域 ID (若未传 scopeId) 并命名空间化 SVG ID<br/>输出 &lt;div data-pagx-d2c='id'&gt; (container-type:inline-size, 100cqw) 隔离片段"])
```

#### 发射与样式阶段的三项精巧设计

1. **`OutsideVariables` 作者主题变量保护（`D2CStyle.cpp` 第 151–172、347–381 行）**：
   - 当节点携带 `data-css-color="color: var(--brand, #334455)"` 时，fallback 中的 `#334455` 属于用户主题定义的一部分。`OutsideVariables()` 通过括号深度平衡扫描，跳过整段 `var(...)` 及其嵌套 fallback，确保高频色变量提取（`--cN`）与 `px → rem / var(--u)` 单位换算**绝不篡改用户手写的 CSS 变量表达式**。
2. **主题感知 SVG 渐变作用域隔离（`D2CEmitter.cpp` 第 260–269 行）**：
   - SVG 规范中 `<symbol>` 内部的 `<linearGradient>` 继承的是定义处（隐藏 `<svg class="sprite">`）的 CSS 变量而非 `<use>` 实例处的局部变量。因此 `Emitter` 自动检测 `n.svg->body` 是否包含 `var(`：静态图标走全局去重 `<symbol>` + `<use>` 节省体积；依赖主题变量的图标则直接内联展开 `<svg>` 并重命名实例级渐变 ID（`v<scope>-N-...`），使单个组件实例覆盖 CSS 变量时仅改变自身配色。
3. **编辑态末尾空行与富文本行盒保护（`D2CEmitter.cpp` 第 181–187 行、`D2CStyle.cpp` 第 324–328 行）**：
   - 浏览器中若一段 `white-space: pre-line` 文本以 `\n` 结尾，CSS 默认会吞掉最后一个空行盒；D2C 专门注入 `.pagx-lines:not(:empty):not(:has(>.pagx-lines:not(:empty)))::after { content: "\a"; white-space: pre }` 保证修改 `textContent` 后末尾换行依然撑高段落。同时在显式 `line-height` 段落内为局部异号 `<span>` 设置 `line-height: 0`，防止内联后备字体撑大整行行距。

---

## 5. 高保真模式（`fidelity`）与 D2C 模式（`d2c`）核心差异对照

| 维度 | 高保真模式（`HTMLExporter::ToHTML / ToFile / ToData`） | D2C 模式（`HTMLExporter::ToD2CHTML / ToD2CFiles / ToD2CData`） |
| :--- | :--- | :--- |
| **核心目标** | 与原生 `tgfx` 渲染器像素级视觉等价，支持 `HTMLImporter` 往返还原 | 生成结构干净、语义清晰、文案增删可自适应重排的响应式前端代码 |
| **画板模型** | 整份 `PAGXDocument` 原样作为单一固定尺寸画布导出 | 自动发现设计稿画板（`node-type=15` 等），支持单选或一次索引批量输出多页 |
| **架构管线** | 流式直接写出 HTML + SVG `<defs>` → 像素坐标舍入 → `HTMLStyleExtractor` 提取样式 | 构建 `D2CNode` IR 树 → 单子折叠 → `Flowify` 布局推断 → `Annotate` 语义标注 → `Emitter` 发射 |
| **布局策略** | 严格遵循原文档显式布局或绝对坐标，不做启发式行列重构 | 显式 Flex + 投影切分恢复行列/输入框 + 局部穿透 Flex 条带 + 底部静态撑高锚点 |
| **复杂图形与特效** | 内联 SVG 滤镜链 + 短期拉起 `tgfx` GPU/CPU 离线栅格化 `@2x` PNG（含 `PlusDarker`、WOFF2 字体生成） | 零 GPU 依赖；CSS 优先，可选 `--html-svg-icons` 导出矢量精灵图，其余输出 `.ph` 契约占位供下游导图 |
| **视口响应式** | 固定设计像素宽高，小视口下产生页面滚动条 | 支持 `Auto / Rem / Vw / Scale / Zoom / None` 及基于 `container-type: inline-size`（`100cqw`）的隔离片段 |
| **溯源元数据** | 元素内联挂载 `data-pagx-*` 往返恢复属性 | 集中输出不占布局流的 `<template data-pagx-source-map>` 完整源码定义与实例路径图 |

---

## 6. 常用调用方式速查

### 6.1 CLI 命令行导出

```bash
# 1. 默认 D2C 导出（自动选板、开启保守遮挡剔除、auto 视口适配并打印诊断报告）
pagx export --format html --html-profile d2c \
  --input '落地页@1x.pagx' \
  --output out/page.html \
  --html-report

# 2. 开启矢量图标精灵图、重复组件 <template>、调试名称及 hash 资源目录回填
pagx export --format html --html-profile d2c \
  --input '详情页.pagx' \
  --output out/detail.html \
  --html-svg-icons \
  --html-templates \
  --html-names \
  --html-assets ./assets_cache \
  --html-fit rem

# 3. 多画板文档按名称或 1-based 序号精确选择单个画板
pagx export --format html --html-profile d2c \
  --input multi_boards.pagx \
  --html-frame-index 2 \
  --output out/board2.html
```

### 6.2 C++ API 调用示例

```cpp
#include "pagx/HTMLExporter.h"
#include "pagx/PAGXImporter.h"

auto doc = pagx::PAGXImporter::FromFile("landing.pagx");

pagx::HTMLD2COptions opts;
opts.fit = pagx::HTMLD2CFit::Auto;  // <=750px 用 Rem，>750px 用 Scale
opts.svgIcons = true;               // 复杂小图标转 <svg><symbol> 精灵图
opts.templates = true;              // 复用 >=2 次的组件输出 <template data-comp>
opts.assetsDirectory = "/path/to/hash_assets";

pagx::HTMLD2CReport report;
std::string errorMsg;

// 1. 批量/单页落盘导出（多画板自动拆分为 landing-<画板名>.html 及同名资源目录）
std::vector<std::string> writtenFiles;
bool ok = pagx::HTMLExporter::ToD2CFiles(*doc, "/tmp/out/landing.html", opts,
                                         &writtenFiles, &report, &errorMsg);

// 2. 导出可嵌入同一宿主页面的隔离 HTML 片段（使用 100cqw 容器查询缩放）
opts.frameIndex = 1;
opts.scopeId = "hero_card";
std::string fragment = pagx::HTMLExporter::ToD2CHTML(
    *doc, "/tmp/out/hero_assets", pagx::HTMLOutputMode::Fragment, opts, &report, &errorMsg);

// 3. 纯内存导出完整 ZIP 包（内含 index.html 与 assets/*）
std::shared_ptr<pagx::Data> zipData =
    pagx::HTMLExporter::ToD2CData(*doc, opts, &report, &errorMsg);
```
