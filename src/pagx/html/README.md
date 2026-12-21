# `HTMLExporter` 执行流程详解与架构图

默认导出整份 PAGX，使用原有 HTML、SVG、WOFF2 和局部栅格化绘制。选板、Flex 推断、Unicode 文本、语义、表单、主题色、来源映射和素材交付均是 HTML 导出选项。CLI 和 C++ 都通过同一个导出会话处理布局、选板、资源和交付。[选项与实稿验收](d2c_integration.md) · [素材交付预设](d2c/README.md)

## 1. 模块定位与核心设计目标

`pagx::HTMLExporter`（声明于 `include/pagx/HTMLExporter.h`，核心实现位于 `src/pagx/html/`）是 `libpag` 原生 C++ 的 **PAGX → HTML/CSS/SVG 高保真导出引擎**，负责将内存中已完成或待执行布局计算的 `PAGXDocument` 转换为独立 HTML 片段、完整 HTML 文档或内存 ZIP。设计尺寸下的画面以同一绘制范围的原生 `tgfx` 渲染为参照。

其在工程链路中的核心特征如下：

1. **HTML 交付形式**：
   - `HTMLExporter::ToHTML()`：输出 HTML 字符串（支持 `Fragment` 裸片段或 `FullDocument` 完整文档），将辅助图像与字体资源写入必选绝对目录 `resourceDir`，通过 `<basename(resourceDir)>/...` 相对路径引用。
   - `HTMLExporter::ToFile()`：用于单页落盘，自动推导同名兄弟资源目录 `<parent>/<stem>/` 并输出完整 HTML 文档。`ToFiles()` 承接 CLI 的单页和批量输出。
   - `HTMLExporter::ToData()`：通过 `MemZipWriter` 在内存中直接打包 `index.html` 与 `assets/*` 资源，零落盘返回 `std::shared_ptr<Data>`。
2. **原生 CSS 优先、SVG 精确兜底、GPU 离线栅格化补齐的三层渲染策略**：
   - 对常规弹性盒/绝对定位图层、纯色/标准渐变矩形与椭圆、常规排版文本优先生成**轻量原生 HTML `<div>` / `<span>` + CSS**；
   - 对复杂路径、`Polystar`、布尔运算（`MergePath`）、修剪路径（`TrimPath`）、内/外对齐描边、异向滤镜及曲线文本生成**内联 `<svg>` 与全局去重 `<defs>`**；
   - 对浏览器 CSS/SVG 无法原生忠实表达的特性（`DiamondGradient`、`Mirror/Clamp` 平铺或带旋转斜切的 `ImagePattern`、`ConicGradient` 填充、`PlusDarker` 背景混合）按需拉起短期 `tgfx` 上下文离线栅格化为 `@2x`（`rasterScale`）PNG。
3. **PAGX 双向往返（Round-Trip）元数据保真**：
   - 将内嵌矢量/位图字体编译为标准 OpenType/WOFF2 字体（`PUA` 私用区码位映射），同时挂载 `data-pagx-text*` 宿主与分片属性、图层 `data-*` 自定义属性及 `data-pagx-version="1.0"` 标记，保障下游 `HTMLImporter` 可无损还原语义。

---

## 2. 全局端到端执行流程图

加载文档后，CLI 把预设和显式选项归一为 `HTMLExportRequest`。默认画板是文档画布。按名称或序号选板时，用画板本地尺寸导出，并保留所属图层的绘制和效果。

```mermaid
flowchart TD
    Entry["CLI 或 HTMLExporter"] --> Session["资源准备、布局、画板选择"]
    Session --> Frame["每页绘制范围和来源索引"]
    Frame --> Structure["按选项识别文本、局部行列和语义"]
    Structure --> Writer["HTMLWriter 按原顺序绘制背景、合成、子层和前景"]
    Frame --> Resources["WOFF2、蒙版与 PlusDarker 实例背景"]
    Resources --> Writer
    Writer --> Rendered["样式提取、组件模板和视口适配"]
    Frame --> Handoff["完整素材交付预设的 DOM、CSS 和回填槽"]
    Rendered --> Page["FinishHTMLPage 组装文档或片段"]
    Handoff --> Page
    Page --> Output["字符串、画板文件或内存 ZIP"]
```

## 3. 核心源码文件与职责划分

| 模块 / 文件路径 | 说明 | 核心职责 |
| :--- | :--- | :--- |
| `include/pagx/HTMLExporter.h` | 公共接口 | `HTMLExportOptions` 按 `structSize` 读取渲染选项。组合导出重载接受 `HTMLExportRequest`、报告和错误参数。 |
| `src/cli/CommandExport.cpp` | CLI | 解析预设和显式选项，调用 `HTMLExporter::ToFiles`。 |
| `src/pagx/html/HTMLExportSession.cpp` | 每次导出 | 布局准备、画板选择、旧 API 适配、资源写入、批量文件命名及 ZIP 归档。 |
| `src/pagx/html/HTMLResourceLocator.cpp` | 每次导出 | 准备内嵌、本地和 hash 素材，以完整键区分变体。 |
| `src/pagx/html/HTMLStructure.cpp` | 每张画板 | 将可编辑文本、布局、标签、模板与素材槽映射到原 Writer 的图层宿主。 |
| `src/pagx/html/HTMLExporter.cpp` | 每张画板 | `BuildHTML`、绘制资源准备、坐标舍入、样式提取和 `FinishHTMLPage`。 |
| `src/pagx/html/HTMLBuilder.h` | `1–311` | 零依赖缩进式 HTML/SVG 文本构建器：维护标签栈、XML/HTML 属性安全转义（含控制字符净化与换行数字实体保真）及文本 `<br>` 提权输出 |
| `src/pagx/html/HTMLWriter.h` | `1–636` | 定义核心上下文 `HTMLWriterContext`、防栈溢出守卫 `RecursionGuard`、重复器偏移守卫 `RepeaterOffsetGuard` 及核心写入器 `HTMLWriter` |
| `src/pagx/html/HTMLWriterLayer.cpp` | `1–2950` | 图层与元素调度中枢：`writeLayer`（Flex/绝对定位、层叠上下文避让、阴影/背景模糊/蒙版/3x3 镜像模糊）、`writeElements` 状态机、`flattenGroup` 扁平化与 `TextBox` 富文本排版 |
| `src/pagx/html/HTMLWriterGroup.cpp` | `1–153` | 容器与重复器发射：`writeGroup`（`.pagx-group` 包装盒）、`writeRepeater`（多副本变换与透明度衰减）、`writeComposition`（预合成递归与环检测） |
| `src/pagx/html/HTMLWriterShape.cpp` | `1–2570` | 几何与路径引擎：圆角路径重构 `ApplyRoundCorner`、绕序校准 `EnsureContoursDirection`、`renderGeo` 六级渲染分流、`renderCSSDiv`、`renderSVG` 与 `<use>` 路径去重 |
| `src/pagx/html/HTMLWriterText.cpp` | `1–2500` | 文本、选择器与路径文本引擎：`writeText`、`writeTextModifier`（含盛金公式三次贝塞尔三角选择器）、`writeTextPath`（弧长查找表 LUT / SVG `<textPath>`）、`TrimPath` 裁剪及 WOFF2 `PUA` 字形渲染 |
| `src/pagx/html/HTMLWriterColor.cpp` | `1–630` | 色彩源转译：线性/径向/锥形/菱形渐变的 CSS 角度色标映射与 SVG `<linearGradient>` / `<radialGradient>` / `<pattern><foreignObject>` 定义生成 |
| `src/pagx/html/HTMLWriterFilter.cpp` | `1–940` | 滤镜与蒙版定义生成：`writeFilterDefs`（纯 CSS 滤镜快径与 SVG 滤镜链合成去重）、`writeMaskCSS`（内联 SVG `mask-image`）与 `writeClipDef`（`<clipPath>`） |
| `src/pagx/html/HTMLWriterUtils.cpp` | `1–702` | 底层通用工具：双通道 `writeResource`、外链图片去重拷贝与 Base64 降级、Display P3 / Hex / RGBA 转换、2D/3D 锚点矩阵分解及 RTL 强方向首字符检测 |
| `src/pagx/html/FontSignature.h/.cpp` | `1–144` | 字体样式上提优化：扫描同图层直属文本的统一字体签名（`CollectUniformSignature`），将公共 `font-*` 属性提至图层 `<div>` 供子 `<span>` 继承 |
| `src/pagx/html/HTMLPlusDarkerRenderer.h/.cpp` | `1–247` | `PlusDarker` 混合预通道：按画板和合成实例用 `tgfx` 离屏渲染该层之前的背景切片 PNG，供 SVG `feComposite` 算术混合像素级复现 |
| `src/pagx/html/HTMLStaticImageRenderer.h/.cpp` | `1–301` | 静态材质离线栅格化器：构造单元素临时 `PAGXDocument` 并通过 `tgfx` 将 `DiamondGradient`、`ConicGradient`、非 CSS 兼容 `ImagePattern` 渲染为 PNG |
| `src/pagx/html/HTMLStyleExtractor.h/.cpp` | `1–1055` | 内部样式表提取器：HTML 标签词法扫描、CSS 属性分组、`Base + Modifier` 双类拆分、单次引用类回退内联及前端规范属性重排 |

---

## 4. 分阶段深度执行流程解析

### 阶段 0　共享会话与交付

`ToHTML` 返回一个片段或整页，要求传入绝对资源目录。资源 URL 的首段使用编码后的目录名。`ToFile` 写单页，`ToFiles` 按场景顺序写出匹配的画板，报告已完成的文件。磁盘文件逐个暂存并发布。`ToData` 返回包含 `index.html` 和所需 `assets/` 条目的 ZIP。资源或页面写入失败时返回错误。[会话实现](HTMLExportSession.cpp)

### 阶段 1　布局、字体与背景采样

会话将素材字节提供给布局和绘制，检查布局状态与未解析的外部引用，并确定每页的绘制根。默认文本沿用内嵌 WOFF2 的私用区字形映射。`text=editable` 可为通过检查的简单字形建立 Unicode 映射，在设计宽度使用原字形位置。改字或改变段落宽度后，页面脚本交由浏览器换行，并更新可增长的祖先和后续兄弟。复杂塑形、字体不可用和特殊画笔保留原绘制。[文本与结构](HTMLStructure.cpp)

`PlusDarker` 在独立的 tgfx 图层树上，按选定画板和完整合成实例路径找到目标，裁出它之前已绘制的背景，再通过 SVG 算术滤镜合成。存在依赖性前景、复杂祖先效果或不可支持的变换时使用 `darken` 近似，报告可指出回退原因。[背景采样](HTMLPlusDarkerRenderer.cpp)

### 阶段 2：根骨架搭建与图层递归渲染流水线（`HTMLWriter::writeLayer`）

`BuildHTML()` 创建三个独立的 `HTMLBuilder` 缓冲区：外层 `html`、全局共享定义区 `defs`（缩进层级 2）以及主体内容区 `body`（缩进层级 1）。先通过 `CollectMaskReferenceLayers()` 收集全文档所有被 `Layer::mask` 引用的图层指针（防止将作为裁剪模具的隐藏/可见图层当普通内容重复画出），随后对顶层图层逐一调用 `writer.writeLayer(body, layer)`。

单图层的完整处理流程如下：

```mermaid
flowchart TD
    Entry(["HTMLWriter::writeLayer(out, layer, ...)"]) --> Guard["RecursionGuard (深度上限 512)<br/>RepeaterOffsetGuard 保存偏移上下文"]
    Guard --> VisCheck{"layer-&gt;visible?"}
    VisCheck -- "否" --> HiddenDiv(["输出 div[style='display:none'] 并返回"])

    VisCheck -- "是" --> PosBranch{"是否为父容器流式子项<br/>isFlexItem?"}
    PosBranch -- "是" --> FlexItemCss["按主轴尺寸是否显式/内容已决议<br/>输出 flex:N 或 flex-shrink:0<br/>写入宽高 + position:relative + transform"]
    PosBranch -- "否" --> AbsCss["position:absolute + LayerPositionForCSS()<br/>累加父层 childLayerOffset 补偿"]
    AbsCss --> HasRep{"contents 含 Repeater?"}
    HasRep -- "是" --> RepBounds["计算所有副本变换后的联合包围盒<br/>若越入负象限 (uL&lt;0 或 uT&lt;0) 则平移外层 div<br/>设置 repeaterOriginOffset 与负向 childLayerOffset"]
    HasRep -- "否" --> NormalBounds["写入 layoutBounds 宽高与 LayerTransformCSS<br/>(支持 2D 锚点矩阵分解与 3D matrix3d)"]

    FlexItemCss --> ContainerProps["容器与合成属性：<br/>1. Flex 容器 → emitFlexContainerStyle (无 scrollRect 时)<br/>2. preserve3D / antiAlias=false 像素化属性<br/>3. emitBlendAndIsolation (PlusDarker SVG 滤镜 / mix-blend-mode / isolation)"]
    RepBounds --> ContainerProps
    NormalBounds --> ContainerProps

    ContainerProps --> FilterStyle["滤镜与图层样式冲突消解：<br/>· 单一 Mirror 模糊且无样式 → 启用 useMirrorTile 3x3 镜像网格<br/>· 其余 layer-&gt;filters → 纯 CSS filter 或全局 defs SVG 滤镜链<br/>· DropShadow + BackgroundBlur 共存 → 改走 box-shadow 并下放透明度<br/>· 常规背投阴影且首形状为矩形/椭圆 → 拆为底层模糊兄弟 div<br/>· 其余阴影 / 内阴影 → 全局去重 SVG filter 或混合层 below/aboveStyles"]

    FilterStyle --> MaskProc["蒙版处理 (layer-&gt;mask)：<br/>· Contour 且子树含背景模糊且为原点矩形/椭圆 → overflow:hidden + border-radius<br/>· 其余 Contour → defs 内生成 clipPath[id=clipN]<br/>· Alpha / Luminance → 双遍扫描包围盒生成内联 SVG data URI mask-image"]

    MaskProc --> FontHoist["字体签名上提 CollectUniformSignature()<br/>若直属文本字体属性完全一致，提至图层 div style<br/>写入 id / data-name / 校验后的 data-* 属性"]

    FontHoist --> EmptyCheck{"存在 contents / children<br/>或 composition?"}
    EmptyCheck -- "否" --> SelfClose(["闭合空 div&gt;&lt;/div&gt; 返回"])
    EmptyCheck -- "是" --> InnerOrder["按画家算法严格顺序输出子 DOM：<br/>1. pendingSiblingShadows 底层独立阴影 div<br/>2. belowStyles 带混合模式的阴影/背景模糊 div<br/>3. 常规 BackgroundBlurStyle 毛玻璃 div (backdrop-filter)<br/>4. 可选 scrollRect 双层裁剪与负偏移包装 div<br/>5. (可选 3x3 Mirror 瓦片包装) → 调用 writeLayerInner()<br/>6. aboveStyles 带混合模式的内阴影 div"]

    subgraph LayerInner ["writeLayerInner() 四步内容发射"]
        direction TB
        StepBG["A. 背景绘制遍：writeLayerContents(Background)"] --> StepComp["B. 预合成引用：writeComposition() (含环检测)"]
        StepComp --> StepKids["C. 递归子图层：遍历 children (跳过蒙版层) 调 writeLayer()"]
        StepKids --> StepFG["D. 前景绘制遍：若 HasForegroundPainter 为真<br/>执行 writeLayerContents(Foreground)"]
    end

    InnerOrder --> StepBG
    StepFG --> CloseLayer(["恢复 fontHoistSignature 并闭合图层 /div"])
```

#### 图层管线中的四项关键浏览器兼容机制

1. **`DropShadowStyle` + `BackgroundBlurStyle` 层叠上下文避让（`HTMLWriterLayer.cpp` 第 2288–2365、2478–2484 行）**：
   - 在 Chromium 中，若父级 `<div>` 携带 `filter` 或 `opacity < 1`，会建立独立层叠上下文（Backdrop Root），导致内部毛玻璃子 `<div>` 的 `backdrop-filter: blur()` 只能采样到空的组内画布，背景模糊完全失效。
   - 当检测到两者共存且图层轮廓可由自身圆角盒表达（`LayerBoxShadowBorderRadius`）时，导出器自动将投影改写为不创建隔离上下文的 `box-shadow`，同时置 `suppressGroupOpacity = true` 将组透明度下放给各子元素分别承担。
2. **嵌套背景模糊下的 `Contour` 蒙版降级（第 1488–1597、2487–2519 行）**：
   - 同理，`clip-path` 也会使祖先成为 Backdrop Root 从而饿死后代的 `backdrop-filter`。`SubtreeHasBackgroundBlur()` 向下探测子树：一旦存在毛玻璃且当前 `Contour` 蒙版为原点对齐的无变换矩形或椭圆（`ContourMaskBorderRadius`），自动用 `overflow: hidden` + `border-radius` + 蒙版尺寸覆盖替代 `clip-path`。
3. **`Repeater` 负象限越界防裁剪补偿（第 2085–2205 行）**：
   - 当图层携带 `mix-blend-mode` 等属性时，浏览器可能裁剪越出外层 `<div>` 左上边界（负坐标象限）的重复器副本。`writeLayer` 预先遍历 `Repeater` 所有副本矩阵求联合包围盒 `[uL, uT, uR, uB]`；若 `uL < 0` 或 `uT < 0`，将图层 `<div>` 左上角平移 `(uL, uT)` 扩大盒体，同时向 `writeRepeater` 注入 `-repeaterOriginOffset`、向子图层注入 `-childLayerOffset`，使视觉世界坐标保持严丝合缝。
4. **`BlurFilter` 镜像边缘模式（`TileMode::Mirror`）的 3x3 网格模拟（第 2259–2276、2708–2784 行）**：
   - SVG `feGaussianBlur` 仅有类似 `Decal` 的透明边缘衰减，无法表达 `Mirror` 边缘采样。当满足 `NeedsMirrorTiling()`（单均匀模糊滤镜且无图层样式）时，导出器构造外扩 `2 * blurRadius` 的裁剪窗，内部放置 `3x3` 共 9 份通过 `scale(±1, ±1)` 镜像翻转的 `writeLayerInner` 副本并统一施加 CSS `filter: blur()`，消除边缘暗晕。

---

### 阶段 3：元素状态机与图形/文本多路渲染分流

在每个图层（及 `.pagx-group`）内部，`writeElements()` 按 `LayerPlacement::Background`（位于子图层之下）和可选的 `LayerPlacement::Foreground`（位于子图层之上）扫描元素列表。

#### 3.1 `writeElements` 状态机与 `renderGeo` 六级图形渲染分流

```mermaid
flowchart TD
    Start(["writeElements(out, elements, ..., targetPlacement)"]) --> PreScan["两项预扫描：<br/>1. CollectRichTextSpans() 检测后续 Repeater 与富文本 Group<br/>2. ComputeFillStrokePairing() 配对同层级 Fill 与后续 Stroke"]
    PreScan --> ElemLoop["顺序遍历每个 Element 更新 ElementDispatchState"]

    ElemLoop --> Dispatch{"Element 节点类型?"}
    Dispatch -- "Rectangle / Ellipse /<br/>Path / Polystar / Text" --> PushGeo["压入 state.geos 几何队列"]
    Dispatch -- "RoundCorner" --> DoRound["将已有几何转为 PathData<br/>调 ApplyRoundCorner() 写入 modifiedPathData"]
    Dispatch -- "MergePath / TrimPath /<br/>TextModifier / TextPath" --> UpdateMod["记录布尔模式 / 修剪参数 / 文本修饰器状态"]
    Dispatch -- "TextBox" --> EmitTB["内联子元素 → renderTextBoxWithSpans()<br/>预扫描兄弟富文本组 → renderTextBoxAsRichText()"]
    Dispatch -- "Group" --> GroupRoute{"(含绘制+含文本+非单位矩阵)<br/>或含 TextBox?"}
    GroupRoute -- "是" --> WriteGrp["writeGroup() 输出 div.pagx-group 独立坐标系"]
    GroupRoute -- "否" --> FlatGrp["flattenGroup() 矩阵烘焙进路径并向上冒泡几何与画笔"]
    Dispatch -- "Repeater" --> WriteRep["决议前置/后置 Fill & Stroke 与透明度衰减<br/>writeRepeater() 循环发射副本 div → 清空状态"]

    Dispatch -- "Fill / Stroke<br/>(匹配 targetPlacement<br/>且无待执行 Repeater)" --> PainterBranch{"存在 TextModifier<br/>或 TextPath?"}
    PainterBranch -- "是" --> EmitModText["若 Fill 已配对后续 Stroke 则延迟合并<br/>否则调 writeTextModifier() / writeTextPath()"]
    PainterBranch -- "否" --> SplitTextShape["分离 Text 与 Shape 几何：<br/>· Text 在配对 Stroke 遍合并单 span 输出 writeText()<br/>· Shape 在 Fill 遍画填充、Stroke 遍仅画无填充描边 → renderGeo()"]

    subgraph GeoStrategy ["renderGeo() 六级图形渲染策略优先级瀑布"]
        direction TB
        SplitTextShape --> S1{"1. hasMerge 布尔运算?"}
        S1 -- "是" --> M1["Intersect → SVG 嵌套 g[clip-path]<br/>Union / Difference → EnsureContoursDirection 校准绕序合并单 path<br/>Xor → fill-rule='evenodd' 合并单 path"]
        S1 -- "否" --> S2{"2. DiamondGradient 填充<br/>(单几何且无描边)?"}
        S2 -- "是" --> M2["renderDiamondCanvas()<br/>tgfx 离线渲染 dgcN.png → 输出 img"]
        S2 -- "否" --> S3{"3. 非 CSS 兼容 ImagePattern?<br/>(Mirror/Clamp 或含旋转斜切)"}
        S3 -- "是" --> M3["renderImagePatternCanvas()<br/>tgfx 离线渲染 ipcN.png → 输出 img"]
        S3 -- "否" --> S4{"4. ConicGradient 填充<br/>(有资源目录且无描边/Trim)?"}
        S4 -- "是" --> M4["renderConicCanvas()<br/>tgfx 渲染 cgcN.png + defs clipPath 裁剪 svg&gt;image"]
        S4 -- "否" --> S5{"5. canCSS() 纯 CSS 可行?<br/>(单矩形/椭圆、无描边/Trim/改路径、<br/>非奇偶规则、非异形拉伸相对渐变)"}
        S5 -- "是" --> M5["renderCSSDiv()<br/>输出轻量 div (支持无内边距全铺 inset:0、<br/>border-radius、CSS 渐变与 background-size)"]
        S5 -- "否" --> M6["6. renderSVG() 通用内联 SVG 兜底：<br/>· 锥形渐变描边 → mask + foreignObject<br/>· 内/外描边 → 2x 线宽 + emitStrokeClipDefs 裁剪<br/>· 普通 Path/Polystar → 全局 defs 注册 path 并用 use 复用<br/>· TrimPath → Simultaneous / Continuous dasharray 映射"]
    end
```

#### 3.2 关键几何与文本保真细节

1. **`Fill` + `Stroke` 文本与图形差异化合并（`HTMLWriterLayer.cpp` 第 223–246、411–494 行）**：
   - 若同一 `Text` 分两次输出两个叠放的 `<span>`（一个画填充、一个画描边），Chromium 的亚像素定位舍入会令两层字形边缘错位，产生毛刺重影。`ComputeFillStrokePairing()` 预扫描配对后，在 `Fill` 遍跳过 `Text`，留到 `Stroke` 遍合并为单 `<span>`（同时携带 `color` 与 `-webkit-text-stroke`）。
   - 反之对于 `Shape`（几何图形），`Fill` 遍已输出独立 `<div>`/`<svg>`，故 `Stroke` 遍必须强制令 `fill = nullptr`（输出 `fill="none"`），避免多 `Fill` 叠加场景下后置 `Fill` 在描边遍被重复绘制而覆盖底层 `Fill`。
2. **`Group` 扁平化冒泡 vs DOM 包装（第 574–598、704–952 行）**：
   - 根据 PAGX 规范 §6.3“子组几何向上传播”，外层画笔应当能绘制内层组未着色的几何。若一概套 `<div>` 会隔断几何流，因此默认走 `flattenGroup()` 将组的 2D 矩阵直接乘入子路径坐标（组内嵌套 `Repeater` 也在路径级直接展开为 `K * copies` 条路径）。
   - 仅当组同时包含画笔、文本且矩阵非单位阵，或包含 `TextBox` 时，才调用 `writeGroup()` 生成 `<div class="pagx-group">` 保留组局部坐标系。
3. **五路文本渲染体系（`HTMLWriterText.cpp` & `HTMLWriterLayer.cpp`）**：
   - **内嵌字体 `GlyphRun`（`writeEmbeddedShapeGlyphsAsFont`）**：将 `glyphId` 映射为私用区码位 `U+E000 + (glyphId - 1)`，绑定预通道生成的 `@font-face` WOFF2 字体；支持整串连续输出与逐字形独立矩阵定位（精确补偿 PAGX 基线锚点与 CSS 盒原点的平移差），并在首节点写入 `data-pagx-text` 等往返恢复元数据，其余节点标记 `data-pagx-text-part="1"`。
   - **多段富文本 `TextBox`（`renderTextBoxWithSpans` / `renderTextBoxAsRichText`）**：自动区分显式定宽（`word-wrap: break-word`）与自适应宽（`width: max-content` 防浏览器字体度量微差意外折行）；支持 `width="0"/height="0"` 锚点百分比平移、竖排 `writing-mode: vertical-rl`、首强字符 RTL 自动 `direction: rtl`，以及空行 `<br>` 按归属 `span` 字号外包行高保护（`EmitBetweenSpanBreaks`）与 PAGX `\n` 前两端对齐拆段（`text-align-last: justify`）。
   - **独立 `Text`（`writeText`）**：当 `baseline == Alphabetic` 且无 `TextBox`/`GlyphRun` 时，直接输出 `<svg><text>` 原生对齐字母基线；其余情况输出 `white-space: pre` 的绝对定位 `<span>`。
   - **文本动画修饰器（`writeTextModifier`）**：完整移植 `tgfx` 的 `RangeSelector` 权重算法（含使用**盛金公式**求解三次方程反演贝塞尔参数的 `Triangle` 缓入缓出曲线、牛顿迭代法 `Smooth` 曲线，以及对齐 After Effects `seed=0` 特例表的 `std::mt19937` 随机序列），按是否有共享渐变分流至 WOFF2 `PUA`、SVG `<text>` 或逐字 `inline-block` `<span>`。
   - **路径文本（`writeTextPath`）**：构建每段 16 采样的弧长查找表 `ArcLengthLUT`；有内嵌字体时逐字计算切线法线偏移与旋转角输出 `<span>`，无内嵌字体时输出原生 `<svg><text><textPath>`（针对显式 `Z` 闭合路径做 `(N - 1) / N` 间距修正，并将连续空格转为 `NBSP` 防 XML 折叠）。

---

### 阶段 4 & 5：坐标舍入、CSS 样式表提取与文档封装

DOM 树与全局 `<svg><defs>` 拼装回根 `<div>` 后，依次执行三道后处理工序：

```mermaid
flowchart TD
    RawHTML(["根 div 原始 HTML 片段<br/>(内嵌 @font-face style + 隐藏 svg defs + 图层 DOM)"]) --> StepRound["1. RoundCoordinatesInHTML()<br/>定位所有 style='...' 属性"]
    StepRound --> RoundDetail["RoundPxInStyle() 逐字符扫描：<br/>· 命中 url(...) (忽略大小写) → 原样跳过，保护 base64 图片不被破坏<br/>· 命中 &lt;number&gt;px → CoordToString 保留最多 2 位小数，0px 简写为 0"]

    RoundDetail --> CheckExtract{"2. options.extractStyleSheet?"}
    CheckExtract -- "false" --> CheckWrap{"3. mode == FullDocument?"}

    CheckExtract -- "true (默认)" --> Tokenize["HTMLStyleExtractor::Extract()<br/>预扫描 &lt;foreignObject&gt; 字节区间并建立跳过保护<br/>Tokenize() 扫描所有开始标签 (跳过 body / style / script)"]
    Tokenize --> Pass1["Pass 1：属性解析与签名分桶<br/>DecodeHTMLEntities() 解码实体 → 按括号深度切分声明<br/>同名属性保留最后一次声明 → 按属性名排序生成 signature 分组"]
    Pass1 --> GroupLoop["按首次出现顺序遍历每个 signature 分组<br/>ClassifyGroupProperties() 划分固定属性 shared 与变化属性 varying"]
    GroupLoop --> CanSplit{"组大小 ≥ 2 且 shared ≥ 2<br/>且 1 ≤ varying ≤ 3<br/>(且无 background 简写重置 clip:text)?"}

    CanSplit -- "是 (Base+Modifier 拆分)" --> EmitPair["推断语义前缀 (text/svg/blend/alpha/bg/flex/layer/div)<br/>生成共享基础类 .baseN + 按变化值去重的修饰类 .modM<br/>标签挂载双类名 class='baseN modM' (标记 isPaired=true)"]
    CanSplit -- "否 (精确全串去重)" --> EmitSingle["首匹配根容器赋前缀 root0 (isRoot=true)<br/>其余按解码样式全串哈希去重生成独立类 .prefixN"]

    EmitPair --> Pass15["Pass 1.5：单次引用体积倒挂回退<br/>统计所有生成类引用频次 classRefCount<br/>若某标签仅引用 1 个类、!isPaired 且 !isRoot →<br/>删除该 CSS 规则，按前端规范排序后写回内联 style='...'"]
    EmitSingle --> Pass15

    Pass15 --> Pass23["Pass 2 & 3：HTML 重建与样式表注入<br/>保留原有类名 (如 pagx-group) 拼接新类名，剔除已提取内联 style<br/>按 CSSPropertyOrder 规范顺序格式化 .class 规则块<br/>注入到 &lt;/head&gt; 前（片段模式下前置到输出首部）"]

    Pass23 --> CheckWrap
    CheckWrap -- "是" --> DoWrap["FinishHTMLPage(page, mode)<br/>生成 DOCTYPE + meta utf-8/viewport + 固定画布尺寸 html/body CSS<br/>外包 div[data-pagx-viewport]"]
    CheckWrap -- "否" --> Done(["返回最终 HTML 内容"])
    DoWrap --> Done
```

#### 后处理阶段的三项工程精巧设计

1. **防 Base64 损坏的 `url(...)` 免疫坐标舍入（`HTMLExporter.cpp` 第 55–144 行）**：
   - 内联图片的 Base64 编码串中极易偶然出现类似 `3px`、`09px` 的字符组合。若用简单正则全局替换 `<number>px` 会直接损毁图像数据。`RoundPxInStyle` 在扫描循环入口优先通过大小写无关的 `CopyUrlToken()` 完整跳过整个 `url(...)` 区间（含引号配对保护），仅对真正的 CSS 像素长度做高精度四舍五入。
2. **`<foreignObject>` 隔离保护与语义化 CSS 类拆分（`HTMLStyleExtractor.cpp` 第 665–864 行）**：
   - SVG `<pattern>` 内的 `<foreignObject>` 处于独立渲染上下文，提取其内联样式会导致样式丢失，因此预扫描其字节区间予以跳过；`<body>` 因画布尺寸每文档唯一也保持内联。
   - 对同属性名签名的元素组（如 `TextPath` 或 `TextModifier` 产生的大量仅 `left`、`top`、`transform` 不同的逐字 `<span>`），自动拆分为共享字号/字体/颜色的 `.text0` 基础类与仅含坐标变换的 `.text1`~`.textN` 修饰类，且专门拦截“变化 `background` 简写覆盖共享 `background-clip: text`”的 CSS 级联陷阱（第 781–788 行），通常可缩减 **10%–25%** 的 HTML 体积。
3. **Pass 1.5 单次类自动回退内联与声明规范化排序（第 534–619、866–908 行）**：
   - 若某个非根、非配对类在全文档仅被 1 个标签使用，写成 `.layer5 { ... }` 加 `class="layer5"` 反而比直接写 `style="..."` 浪费更多字节。Pass 1.5 自动将其重新折叠回内联 `style`（且已按 `position → display/flex → box → transform → visual → background → border → clipping → typography` 的前端工程规范排好属性顺序）。

---

## 5. 资源写出路由总结（图片 / 栅格切片 / 字体）

在不同导出入口与数据源组合下，`HTMLWriterContext` 对三类外部/生成资源的处理策略汇总如下：

| 资源类型 | `ToHTML` / `ToFile`（磁盘目录模式） | `ToData`（内存 ZIP 模式） |
| :--- | :--- | :--- |
| **内嵌二进制图片**（`Image::data` 非空） | 嗅探 MIME 后直接内联为 `data:<mime>;base64,...`（不写盘） | 嗅探 MIME 后写入 ZIP 内 `assets/imgN.<ext>`，按 `Image*` 去重复用 |
| **本地路径图片**（`Image::filePath`） | 清洗文件名（`SanitizeBasename` 防目录穿越）并去重拷贝至 `<resourceDir>/`，冲突自动加 `_1` 后缀；若拷贝失败自动回退为 Base64 内联 | 解码 `data:` URI 或读取磁盘字节，写入 `assets/imgN.<ext>`；无法读取的远端/哈希 URI 安全降级为空并保持归档有效 |
| **离线栅格化图形切片**（`dgcN` / `ipcN` / `cgcN.png`） | 按 `ceil(cssSize * rasterScale)` 经 `tgfx` 渲染 PNG 写入 `<resourceDir>/`，HTML 用 `<stem>/xxx.png` 引用 | 同尺寸渲染 PNG 直接写入内存 ZIP `assets/xxx.png`，HTML 用 `assets/xxx.png` 引用 |
| **`PlusDarker` 背景切片**（`pd_N.png`） | 写出 `<resourceDir>/pd_N.png`，同时在 SVG `<feImage>` 中内联 Base64 Data URL | 跳过独立文件写出，仅在 SVG `<feImage>` 中使用内联 Base64 Data URL |
| **内嵌矢量/位图字体**（`Font` 节点） | 编译为 WOFF2 写入 `<resourceDir>/fonts/font_fN.woff2`，注入 `@font-face` | 编译为 WOFF2 写入内存 ZIP `assets/fonts/font_fN.woff2`，注入 `@font-face` |

---

## 6. 常用调用方式速查

### 6.1 CLI 命令行导出

```bash
# 通过输出后缀自动推断为 HTML 格式（产物为 icon.html，辅助资源自动输出至同级 icon/ 目录）
pagx export --input icon.pagx --output icon.html

# 显式指定 --format html（默认输出至同目录 <同名>.html）
pagx export --format html --input showcase.pagx
```

下面的命令在同一张画板上绘制图形、输出可编辑正文并附加语义和来源。

```bash
pagx export --input page.pagx --output page.html --html-frame-index 1 \
  --html-graphics render --html-layout infer --html-text editable \
  --html-semantics --html-source-map --html-fit none --html-report
```

`--html-profile d2c` 展开为旧素材交付预设。可以叠加 `--html-graphics render --html-text editable`，显式选项的优先级与书写顺序无关。外部图片可用 `--html-assets <目录>` 提供。同一片段嵌入多次时，分别传入不同的 `scopeId`。[交付约定](d2c/README.md)

### 6.2 C++ API 调用示例

```cpp
#include "pagx/HTMLExporter.h"
#include "pagx/PAGXImporter.h"

auto doc = pagx::PAGXImporter::FromFile("design.pagx");

// 1. 直接导出独立 HTML 文件（自动在同级目录按需生成 design/ 资源文件夹）
pagx::HTMLExporter::Options opts;
opts.rasterScale = 2.0f;          // @2x 高清离线栅格化
opts.extractStyleSheet = true;    // 提取并合并 <style> 样式表
std::string errorMsg;
pagx::HTMLExporter::ToFile(*doc, "/tmp/out/design.html", opts, &errorMsg);

// 2. 导出裸 HTML 片段用于嵌入现有 Web 页面
std::string fragment = pagx::HTMLExporter::ToHTML(
    *doc, "/tmp/out/design_assets", pagx::HTMLOutputMode::Fragment, opts, &errorMsg);

// 3. 纯内存导出完整 ZIP 包（含 index.html 与 assets/*）
std::shared_ptr<pagx::Data> zipArchive = pagx::HTMLExporter::ToData(*doc, opts, &errorMsg);
```

使用可组合选项时，显式传入报告和错误参数。

```cpp
pagx::HTMLExportRequest request;
request.frameIndex = 1;
request.layout = pagx::HTMLLayoutMode::Infer;
request.text = pagx::HTMLTextMode::Editable;
request.semantics = true;
request.sourceMap = true;
pagx::HTMLD2CReport report;
std::string error;
bool written = pagx::HTMLExporter::ToFile(*doc, "/tmp/out/page.html", request, &report, &error);
```
