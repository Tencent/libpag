# PAGX → SVG 导出开发方案

## 1. 目标与边界

### 1.1 导出目标

以 PAGX 已保存的数据及其真实运行语义为权威，先建立完整静态导出，再在同一实例、资源和最终绘制准备链上编译动效。

下列目标分别验收，不能互相替代：

| 目标 | 保证与边界 |
|---|---|
| 合法 XML | 可解析、唯一 ID、引用完整、数值和时间合法，失败不产生部分成功文件 |
| 绘制外观 | 与同状态来源、同资源、同画布和色彩环境的 PAGX 绘制一致 |
| 可编辑矢量 | 等价时保留原语、路径、文字及独立 paint；必要的栅格表示明确标注 |
| 可读原文 | Native 保留 Unicode；Fidelity 的 PUA 字形编码不承诺原文复制或搜索 |
| 源 SVG 结构恢复 | 只恢复 PAGX 实际保留的信息，不凭空重建源 DOM、CSS 或脚本 |

声明覆盖包含 55 个 NodeType / 335 个自有字段、31 个基类或附属结构 / 111 个字段、40 类 enum / 155 个值；动效包含 30 类 / 175 个反射通道，并单列动态路径点及图片 payload。全集分类不等于全部内容均可原生表达。

### 1.2 范围与默认决策

| ID | 契约 |
|---|---|
| D1 | Default 取 `getDefaultTimeline()` 的首项；Named 只选指定顶层 Animation；All 按声明顺序选全部顶层 Animation，不包含顶层 StateMachine。Default 首项为 StateMachine 时 Strict 拒绝，不跳过；根先 apply，再驱动实际挂载的 nested timelines |
| D2 | 动效几何误差不超过 0.25 文档像素，alpha / 颜色分量不超过 1/255；N/G 必须具备连续时刻等价或误差证明，不能证明或额度不足时 Strict 拒绝 |
| D3 | 动效默认 Strict；BestEffort 必须显式选择，冻结或丢弃逐项诊断，不用静态 PNG 冒充保留动画 |
| D4 | 静态默认 PreserveAppearance：原生优先，必要时完整上下文 bake，失败拒绝；VectorOnly 禁止新增效果位图但允许原 Image / bitmap glyph；BestEffort 显式报告损失 |
| D5 | 文字默认 Fidelity，以实际布局字形为准，选择 WOFF2、轮廓或原 bitmap；Native 保留原文，但重新塑形差异仍受静态 policy 约束 |
| D6 | 固定画布、背景、色彩、匹配的 Chromium、缩放和分辨率；PNG 不承诺任意缩放无损，其他浏览器不自动继承此保证 |
| D7 | 静态默认 TemplateStatic：模板、明确供应的资源和布局，不执行动画、StateMachine、VM 默认 DataBind；宿主初始化及已有 scene 快照是独立状态来源 |
| D8 | MB 有限场景动效烘焙禁用。真正 B 场景在 Strict 下拒绝；开放宿主历史为 U，不因禁用 MB 而省略拒绝契约 |

未保存的响应式行为、foreignObject、链接、独立渐变 focus / spreadMethod 等不属于结构恢复保证。line / polyline / polygon 可以等价 Path 表达；已展开的 use / symbol / marker 按 PAGX Layer 导出。

任意已有 scene 的播放历史、trigger / Once 状态、平台绑定和未来宿主输入不能从模板逆推。本方案不新增这类快照入口，也不隐式执行 StateMachine 或 VM。

N/G 是应提供算法和正例的能力承诺，不能以全部拒绝、统一 bake 或只登记通道名代替。一般 3D 输入在完整作用域内可证为仿射或常量 w 时仍准入 N/G，不按字段名一律拒绝。

## 2. 共用架构与公开契约

### 2.1 职责与数据流

```text
PAGX template + supplied resources + export options
  → reachable-input validation and consumer resource resolution
  → export-owned layout products and instance graph
  → isolated instance actors and typed bindings
  → source-shared final prepare
  → owned PreparedDraw / FrameSnapshot
  → static PreparedEmitter or animated TrackCompiler
  → validated XML bytes
  → ToSVG result or atomic ToFile replacement
```

模板负责声明和身份；布局负责约束及字体产物；runtime 负责实例 binding、时间和 ordered apply；源 prepare 负责最终 geometry / glyph / Painter；SVG 编译层只选择等价表示、证明近似及序列化，不补另一套运行语义。

沿用 `SVGExporter::ToSVG / ToFile`、Plan / Writer 分工及已有共用工具，不引入第二套场景解释器。引用安全校验必须先于递归布局、Mask、Composition 和资源遍历。

引用环检测按当前祖先路径进行，允许兄弟合法复用；只遍历有效可达输入。未选择且未挂载的定义不激活，也不因其中不可达资源使整份导出失败。

```text
ExportSession:
  sourceIdentity, effectiveOptions, effectiveFontConfig
  exportOwnedLayout, instanceGraph, isolatedActors, driverGraph
  consumerResourceResults, localFontAndGlyphCache
  preparedDraws, diagnostics, sharedBudget, exportResult
InstanceKey = (ownerDocument, stableInstancePath, sourceNode)
DriverKey = (compositionInstancePath, timelineOrdinal)
PausedKey = (compositionInstance, animationId)
```

SourceId 标识作者节点；RenderId 标识实例、绘制分支及副本。ID / defs 缓存包含影响结果的实例、消费者、空间、模式、依赖和 generation，不能仅按模板 Node 指针全局共享。

### 2.2 内部接口与所有权

```text
ValidateReachableInput(document, options, budget) → Valid / Failed
BuildInstanceGraph(document, resources, budget) → InstanceGraph / Failed
BuildExportActors(instanceGraph, stateSource) → isolated actors / Failed
PrepareDraws(actor, mode, sink, budget) → Prepared / ValidEmpty / Failed
SampleEffectiveFrame(driverGraph, timeUs, budget) → FrameSnapshot / Failed
CompileTrack(expression, clock, budget) → Native / CertifiedG / Rejected
EmitPreparedDraw(draw, options, budget) → Output / ValidEmpty / Failed
BakeScope(sourceActors, consumptionPlan, budget) → Raster / Failed
WriteAtomicFile(bytes, target) → Success / Failed
```

`VectorLayer::onUpdateContent` 与导出共用“全部 element apply → surviving Painter prepare”的出口，原 Recorder 和导出 sink 接受同一最终准备结果；不从 Shader / Picture 反解，也不在 SVG 内重新模拟 VectorContext。

```text
context = apply enabled elements in author order
for surviving painter in actual draw order:
  for captured geometry and contiguous styled glyph run:
    prepare through source shape / glyph methods exactly once
    forward owned geometry, paint and provenance to the sink
record uncaptured surviving geometry as own-geometry, not stage paint
```

PreparedDraw 必须在源 prepare 时生成 owned、typed 快照：

- primitive 参数、Path verbs / points、shape、TextBlob、glyph 顺序、图片及各自空间；不能让临时 Geometry 指针超出 VectorContext 生命周期。
- captured inner matrices、final geometry matrices、geometry-to-Painter、Painter-to-Layer、完整 transform chain，不能只保存最终矩阵再求 inverse 恢复。
- SolidColor / Gradient / Pattern 参数、RGBA / colorSpace、实际 resource endpoint 身份和不可变值；endpoint 只用于 mapping，不延后读取已被下一探测帧改写的 paint。
- Base / Overlay role、各自 alphaFactors、实际 blend、stroke style / pathEffect、placement、drawOrder、copyOrder。
- 创建、替换、Text→Shape、Merge 清除、Repeater 复制 / 重绑定的 provenance，以及最终 draw 的有效动态依赖。
- layout bounds、paint-fit bounds、ink / coverage、bake sampling bounds 分开保存。

shape fit 使用包含全部 Bezier 控制点的 `Path.getBounds()`；glyph fit 使用 prepare 时 `TextBlob.getTightBounds()`。布局、轮廓覆盖和采样裁剪不能借用同一个 bounds。

Writer 只消费 PreparedDraw / CompiledTrack；close tag 时不再补优先级、alpha、资源或插值。`ValidEmpty` 是成功的无贡献，不是资源、塑形或 prepare 失败。

局部 arena 持有临时产物，不向 `document.nodes` 追加后再依赖删尾恢复。draw records 依赖的 actors / holders / resources 在其消费结束前有效；所有失败路径按依赖次序释放 GPU 和 CPU 产物。

### 2.3 状态来源、布局与字体生命周期

| 状态来源 | 定义及范围 |
|---|---|
| TemplateStatic | 不执行 timeline / SM / VM / 默认 DataBind，静态绘制 modifier 仍有效；参考图和 bake 也使用这一来源 |
| DefaultHostInitialization | 独立契约：先连接所有 VM / DataContext / referenceInstance，再统一 bind 和首次 flush；不是直接对原模板调用 ToSVG |
| ExistingSceneSnapshot | 需要业务值、clock、trigger / Once 历史和资源的显式快照；不能由 TemplateStatic 代替，本方案不新增入口 |

状态、资源与缓存按以下边界分离：
- 宿主初始化保留父 slot / Composition 共用 VM 身份及 open slot 回填，全部链接后 bind，避免漏跨层 source 或改变共享值。
- 每个实际 slot 建独立 actors / bindings，保留父链后连接 Mask；Session 持有 private layout、glyph / TextBlob 和 Font cache，不写回 `Text.glyphData`、`Font.renderCache` 或作者字段。
- 不可变 Typeface / 编码资源可共享，非导出 runtime 保持原契约；Font.glyphs 首次 render 后不热改，`built` 可能缓存失败，cold / warm 仅比较合法同输入、新对象或既定清理流程。
- 有效 FontConfig 为 `options.fontConfig != nullptr ? options.fontConfig : &doc.fontConfig()`，布局、TextHolder、Native、external Font 和 bake 共用。
- 局部树不代表 API 线程安全；共享布局、索引、PathData / Font cache 和外部调用仍串行，调用方不得持有导出可能再次获取的同一 GPU context 锁。

### 2.4 API、CLI 与类型 schema

```text
SVGExportOptions:
  exportAnimation
  staticPolicy = PreserveAppearance
    VectorOnly | PreserveAppearance | BestEffort
  textMode = Fidelity
    Fidelity | Native
  embedFontsAsWoff2, fontConfig
  includeProvenance = false
  animation:
    selection = Default
      Default | All | Named
    animationId
    policy = Strict
      Strict | BestEffort
    maxPositionError = 0.25 document pixels
    maxAlphaError = 1/255
    maxSamplesPerTrack = 4096
  budget
```

静态 policy 与动效 policy 正交：静态 bake 不授权 Strict 动画冻结，动画 BestEffort 不授权 VectorOnly 新增效果 PNG。WOFF2 仅为字形编码偏好，不改变 Fidelity 的实际字形权威性。

公开接口删除 `bakeUnsupported`、`convertTextToPath`、`resolveModifiers` 及其 optional 兼容映射，不保留 V2 / 双轨字段。必要 modifier 总是求值；表示偏好不能关闭效果。其他格式的 text-to-path 保留自身含义，PPT 专用补偿只留在 PPT 输出端。

| SVG CLI 参数 | 语义 |
|---|---|
| `--svg-no-animation` | TemplateStatic，无 SMIL，也不执行 nested driver |
| `--svg-animation <id>` | Named，只选指定顶层 Animation |
| `--svg-all-animations` | All，全部顶层 Animation 声明序 |
| `--svg-animation-policy strict\|best-effort` | 动效失败策略 |
| `--svg-static-policy vector-only\|preserve-appearance\|best-effort` | 静态表示策略 |
| `--svg-text-mode fidelity\|native` | 文字表示模式 |
| `--svg-provenance` | 输出内部 source identity，仅用于固定 browser gate 与诊断 |

Named / All 互斥，关闭动画与选择参数互斥；未知 ID、非法值及冲突失败，不 fallback。SVG 不使用 `--text-to-path`。SDK / CLI 使用相同有效选项、资源、状态来源和失败结果；warnings 输出到 stderr，不以成功提示遮蔽损失。

typed schema 的解析和准入统一在边界完成：
- 作者编辑类型与 payload 分开：float / bool / int / string / Color / Matrix / Matrix3D / ImageRef / 宿主 PAGImage；TypedChannel 八种不含 PAGImage，KeyValue 九 alternative 不混称。
- 未显式 type 按目标 schema 推断，整数文本可进入 float；显式 mismatch 拒绝。enum 作者名在解析边界转确定 runtime 枚举，不在 Writer 强取 variant / 强转。
- forward reference 待节点 / ID 完成后校验 contextDoc、类型和 binding.contains；Path 点索引检查数字溢出、N 范围、payload 和 verb 点数。
- Layout NaN 表示 unset / unallocated，不被全局 finite 校验误拒；作者非法和最终非有限值失败。画布 0 按尺寸契约判合法空或无效，不与 NaN 混同。

### 2.5 资源结果与消费者链

```text
ResourceResult = Ready | ValidEmpty | Missing | Invalid | Failed
  decodedImage, actualWidth, actualHeight
  encodedBytes, mime, colorSpace, samplingInput
  sourceKind, ownerDocument, generation
```

href、尺寸、色彩和实际绘制资源必须来自同一结果；MIME 识别不能替代解码、尺寸及 readback 验证。缺失、损坏、GPU / 编码失败与有效空分别处理。

| 消费者 | 来源优先级 |
|---|---|
| ImagePattern | runtimeImage → data → dataURI → filePath |
| 默认 VM 图片 | data → dataURI → filePath，不读 runtimeImage |
| bitmap Glyph | codec data → dataURI → filePath，不读 runtimeImage |
| WOFF2 bitmap 编码内部 | 只读 Image.data；bitmap Font 使用逐 glyph image，不以此绕过其他消费者链 |

decode / encode 工具可共用，消费者优先级不可合并。GPU-only runtimeImage 在正确设备上下文中读回和编码，不回退模板图片假成功。

资源 supplier 完成后才布局和 prepare；未供应的外部文档、图片、字体和 import 先诊断。不得自动联网猜资源；已有 source / inline import 必须 resolve，`resolvedFrom` 仅为来源元数据。

### 2.6 诊断、共享预算与文件输出

```text
Diagnostic:
  reasonCode, instancePath, nodeId, sourceLine
  channelOrAffectedOutput, reason
  action = exact | approximated | frozen | dropped | rejected
  outputClass, stateSource, consumedRangeOrFreezeTime
ExportResult:
  success or failure, validatedBytes, diagnostics
```

类型 / 目标非法、资源缺失 / 无效、prepare 失败、无等价映射、误差不达标、额度耗尽、开放宿主分别使用原因码。失败状态独立于诊断 sink；`warnings=nullptr` 只影响收集，不改变成败。

所有实例、Mask、defs、glyph、子 Writer、decode / encode、轨道编译和 bake 引用同一个预算，不因进入子对象重新获得额度。

| 额度 | 内建有限默认值 |
|---|---:|
| 引用深度 | 128 |
| 实例总数 | 10000 |
| 几何点总数 | 1000000 |
| 最终 glyph 总数 | 1000000 |
| 生成绘制元素 | 200000 |
| 每轨采样 | 4096 |
| 整图采样 | 65536 |
| 证明细分深度 | 24 |
| 联合周期展开段数 | 10000 |
| 总 bake 像素 | 67108864 |
| 栅格单边 | 8192 |
| 编码字节 | 67108864 |
| 输出字节 | 67108864 |

预算字段为 0 表示使用内建有限默认值，不表示无限。计数采用 checked add / multiply；按真实 `ceil(copies)`、实际 points / glyphs / encoded bytes 计量，decode、glyph 构建、复制、Surface 和 XML 扩容之前消费。

每次静态 patch 还受总绘制元素和像素额度限制；MB 禁用，不生成动画位图帧序列。提升额度不等于放宽误差；耗尽必须 Failed，不能截断、清空 scope 或降采样后成功。

ToSVG 严格失败返回空结果，ToFile 返回 false，CLI 非零；转换、能力、资源或编译失败不打开目标文件。

ToFile 采用同目录随机、不可预测、独占创建且由本次写入持有的临时文件；检查真实 write、flush 和 close 结果，全部成功后 atomic rename。任何步骤失败保留目标旧 bytes，只清理自己持有的 temp，不覆盖或删除其他临时文件。

不能满足原子替换前置条件时失败，不直接截断目标；并发调用使用不同 temp。该契约不承诺断电或崩溃 durability。

## 3. 静态导出方案

### 3.1 Layer、Group、Composition、Mask 与合成

- Layer 分层求 layout / transform / anchor / scroll：非恒等 matrix3D 覆 matrix / components，matrix 覆 x/y / components 但保留 z；anchor 后作用、layout 外部。Group 上行 geometry 带 final matrix 不带 alpha，只有内部 Painter 用 Group alpha；captured inner / final matrix 和 opacity 分开。
- Composition 按实际 slot、所属 doc 和父链展开，有效 composition 不同时画 contents；intrinsic 用于内部约束，slot 尺寸不自动拉伸 / clip，children / placement 保序。普通 owner hidden 不画，Mask 不作为 child 再画，持有 mask 不改变 owner 可见性。
- **Mask 根准入以 `hasValidMask()` 为准：** 存在、同 root 且 mask 自身 visible 才有效；hidden root / 不同 root 不应用 mask，不生成透明覆盖。`getMaskData()` 无额外可见性特例。依据 `third_party/tgfx/src/layers/Layer.cpp:1203`、`third_party/tgfx/src/layers/Layer.cpp:2112`。
- 有效 Alpha / Luminance mask 用源 drawLayer，保 root alpha、composition、children、scroll、effects 和嵌套 mask；Luminance 做真实 Luma，不固定黑白。
- Contour 用 OpaqueContext / drawContour 排 effects、提真实 paint 覆盖，stroke 环 / 洞用 clip-rule；root 不乘传入 alpha，后代按 visible / alpha>0 / maskOwner 过滤，不统一忽略 alpha。依据 `third_party/tgfx/src/layers/Layer.cpp:1226`、`third_party/tgfx/src/layers/Layer.cpp:1641`、`third_party/tgfx/src/layers/Layer.cpp:1722`。
- 相对矩阵来自实际实例父链和 getRelativeMatrix3D / getMatrixWithScrollRect，仅等价时用 2D 简式；cache 含 owner / mask 实例、mode / space / generation，不可逆按源空 / 失败，不返回 identity。
- scroll 视口 / 负 offset、clipToBounds 和 Mask 空间各一次；作者 scroll 优先，生成 scroll 随布局失效重建，不覆写作者 rect。
- Layer 按源 needsOffscreen 决定整体 / 逐项 alpha：blend / 隔离 / groupOpacity / 有效 filters / pixel mask；style 或动画存在不自动选择 `<g opacity>`，preserve3D 优先级同源。

### 3.2 几何、Stroke 与 modifier 生命周期

- Rectangle / Ellipse 仅轮廓 / 方向 / 起点 / paint 等价时用原语，Ellipse 顶部起点和 reversed / Trim / dash 必要时用源 Path。零 / 负轴微轮廓≠MatrixShape singular 的 null；Fill / Stroke、捕获前后零缩放及恢复分别按源规则，不 inverse。
- Path 保 M/L/Q/C/Z、renderScale / position；Polystar 复用 Polygon floor / Star 分数点、radius / roundness / direction。layout scale 不改变 Painter 空间 strokeWidth 或 fit。
- Center 保原轮廓，Inside / Outside 用原轮廓倍宽 stroke+clip / mask 或等价交 / 差，不缩非圆 ellipse 半径；fit 仍用 stroke 前 shape bounds。cap / join / miter、奇数 dash、Square 短 gap、adaptive / offset 复用源 PathEffect，覆盖厚描边 / open / 洞 / glyph / direction。
- Trim Separate 逐有效 geometry、Continuous 用完整累积范围；RoundCorner 必要时 Text→Shape。作者序 modifier 更新已捕获引用，不遇 Painter 即 emit。
- Merge 在 final matrix 空间 Append / boolean，清旧 geometry / Painter 再放 merged；Append 不 Union，PPT 补偿只在 PPT 端。无 Painter 不画黑，uncaptured own geometry 仍供 Glass / contour。
- Repeater 复制 / 重绑定实际 capture，保 Below / Above、整数 / 分数 copies、offset / 幂 / 末 alpha；不造 SignedPow，非法幂 / 溢出先按源有效副本规则，不能形成合法动态表达则拒绝，NaN 不进 XML。
- 最终绘制使用后置 modifier 后 geometry；数字可 roundtrip 并允许 SVG 科学计数法，不固定小数抹小值。conic→quad 用控制多边形 / 几何误差界和额度细分，误差传至文档空间。

### 3.3 文字、Fidelity、Native 与 TextBox

所有文字出口消费同一最终 glyph / styled run，不按原字符串另造简化布局：authored glyphRuns 与 shaping layoutRuns、多 Font / size、blank glyph、GID0 / 越界和 vector / bitmap 全覆盖。

Fidelity 以实际 Typeface / glyph ID / 位置为准；WOFF2 编码与真实字形 mapping 一致，不把系统字体重新塑形当保真。Native 使用真实 family / style 和 Unicode，仅在目标布局可证等价时保留；否则正确转 Fidelity 并诊断或按 policy 拒绝。

真实 Typeface 样式与 fauxBold / fauxItalic 分开处理；轮廓、advance、bounds、WOFF2、Native 和 bitmap 都保留真实合成样式，不能拼 family 字符串替代 face 选择。

GlyphRun 的 positions 优先，再加 xOffsets；两者缺失时用源 default cursor / advance。七数组 empty / short / full / extra 按索引规则处理，不强制等长；anchor、scale、rotation、skew 和 vector offset 只施加一次。

使用带 glyph 序号的统一 draw-item 列表保持 vector / bitmap 遮挡顺序，不能先画全部 path 再画 image。scope / Painter / glyph alpha 在实际分支施加，bitmap 不漏 opacity。

TextBox 有 elements 为容器，无 elements 为 modifier；非 Text geometry、多 Painter、run transform / alpha、Background / Foreground 和 children 都通过同一最终 prepare。

有效空布局、空文本或 Hidden 丢光所有行直接无绘制，不 fallback 重画原文；缺 metadata、缺资源和塑形失败与有效空区分。

Native 保留 space / tab、CJK justify、BiDi / RTL、logical align 和竖排语义。`<text>/<tspan>` 内不插入可见格式化空白，即使外层 XML 允许缩进，也不能让 `xml:space="preserve"` 将缩进渲染出来。

#### 3.3.1 TextBox 继承尺寸与逐轴有效性

TextBox 继承 Group → LayoutNode 的 width / height，不新增 TextBox 尺寸或 Native 作者字段。最终尺寸优先级为双边约束 → percent → author → 内容测量。

- 已布局的容器 TextBox 读取该次有效外框，包括合法 0；`MakeTextBoxParams` 只减自身 padding 一次，不重新优先读取 author。
- modifier-only TextBox 的显式 author 轴可用于测量；percent / 双边轴必须真正完成分配后读取 resolved。没有尺寸来源的轴保留 NaN / unbounded，测量空盒的 0 不代表已分配。
- 空 modifier-only 子 TextBox 参与对应布局收集：先 updateSize，再约束分配；普通 Text 仍由 typesetting 处理，不将未测量 NaN 直接传入分配。
- `resolvedLayoutSize()` 按轴返回原始布局产物，保留未分配 NaN；不能仅用将未知轴显示成 0 的 layoutBounds 或 document.layoutApplied 判断。
- SVG、PPT、TextHolder / LayerBuilder 消费相同 helper；未布局测量仍走测量入口，最终 helper 不回退低优先级 author。

整数参考：父框 300×200，无父 padding，author 100×60，left=20 / right=30 / top=10 / bottom=20，自身四边 padding=10：author 不变，resolved 为 250×170，text params 为 230×150。

改 percentWidth=80 / percentHeight=50 且无双边约束时，为 240×100 → 220×80；仅 author 时为 100×60 → 80×40。Horizontal wrap 看有效 width，Vertical wrap 看有效 height。

嵌套空 modifier-only 盒也须实际分配 240×100；left=170 / right=130 的 width=0 保留合法 0；无来源轴保持 NaN。重布局、Hidden 全丢及各输出格式不得各选一套尺寸。

### 3.4 TextModifier、Selector 与最终 paint

Selector 针对当前 scope 存活 glyph 总数，不按原文字符数。直接复用源 factor / shuffle：Index 先 start/end 归一再加 offset，start/end swap、六 shape、ease、首 selector / 六 mode、最终 clamp、uint16 seed 和 mt19937 排序同源，不另写 LCG。

TextModifier transform 使用有符号 factor `f`；alpha / color 权重使用 `u=abs(f)`，scale 使用 `1+(scale-1)*f`。索引跨 Text / run 连续，后置 modifier 影响已捕获 Painter 最终看到的 glyph。

设旧 override 权重 w=0，不含源 Fill / Stroke 颜色；旧 RGB=C，新 override RGB=U、alpha=a。逐 modifier 累积：

```text
t = a * abs(f)
if t <= 0: keep previous override
wNext = w + (1 - w) * t
if t >= 1: CNext = U
else: CNext = (C * w * (1 - t) + U * t) / wNext
glyphAlphaNext = glyphAlpha * max(0, 1 + (modifier.alpha - 1) * abs(f))
```

wNext=0 时不除法；transparent 或 optional unset 不清已有覆盖。strokeWidthFactor 独立求值，最终宽度复用 `BlendStrokeWidth`。

令 `r=effectivePainterAlpha*glyphStyle.alpha`，Layer 整体 alpha 保留在原合成位置；原 ColorSource alpha 已在 base shader 内，不重复乘 r。最终 prepare 生成以下排他分支：

| 权重 | Base | Overlay |
|---|---|---|
| w=0 | 原 shader、原 blend、paint alpha=r，画一次 | 不画 |
| 0<w<1 | 完整原 shader、原 blend、paint alpha=r，不乘 1-w | 紧接该 run：纯色 C，shader alpha=w，paint alpha=r，SrcOver |
| w=1 | 不画 | 仅纯色 C，shader alpha=1，paint alpha=r，SrcOver |

每个有效 Painter、每个连续 styled run 保留这一顺序，不整段 base 后再全部 overlay。两分支 Stroke 使用相同最终 width、cap / join / align 和 pathEffect；没有有效源 Painter 时不新增上色，原 width<=0 的 Stroke 不被 override 复活。

最终叶子替换该来源 `(Painter, geometry, run, placement)` 的旧 draw；不保旧整段 Fill 再加局部 Fill，也不将发射叶子重新交给祖先 Painter 捕获。其他合法消费同一源 geometry 的 Painter 各保留一次，不能全局删外部 Fill。

若使用临时 Group，须重建 capture 列表及同下标 innerMatrices 并排除输出克隆的再次消费；普通 Group 包装不是隔离证明。部分覆盖 base / overlay 各施加 r，不能套统一 `<g opacity=r>` 改变合成。

SRGB、透明背景、边长 20 的满覆盖 glyph，蓝色不透明 base、红 override 的预乘 RGBA 参考：

| 输入 | 预期 |
|---|---|
| w=0，r=1 | (0,0,1,1) |
| w=1/2，r=1 | (1/2,0,1/2,1) |
| w=1/2，r=1/2 | (1/4,0,3/8,5/8)，非预乘 RGB=(2/5,0,3/5) |
| w=1，r=1/2 | (1/2,0,0,1/2)，Base 不存在 |
| 红、绿依次 a=1、u=1/2 | w=3/4，C=(1/3,2/3,0) |
| 后续 a=0 或 unset | 已有 w / C 不变，不多画 |

gradient / pattern base、非 Normal blend、多 Painter、后置 modifier、bitmap / vector、Stroke 和 AA 边缘另外对照完整源渲染，不用内部满覆盖公式替代。

### 3.5 TextPath 公式与坐标参考

八个作者字段为 path、baselineOrigin、baselineAngle、firstMargin、lastMargin、perpendicular、reversed、forceAlignment；闭合、超端、字距和法向行为由路径 / 算法表达，不新增同名字段。

设 L>0，M 为 geometry 到 TextPath 共同空间的矩阵，G 为旧 glyph matrix，A 为去掉 G 平移的线性部分，a 为实际 anchor，p=M*G*a，baseline origin=O，angle=beta：

```text
Normal:
  d = dot(p - O, (cos(beta), sin(beta)))
  h = dot(p - O, (-sin(beta), cos(beta)))
  s = firstMargin + d
  lastMargin has no contribution
ForceAlignment:
  extraGap = 0
  if N > 1 and sum(fontAdvance) > 0:
    extraGap = (L + lastMargin - firstMargin - sum(fontAdvance)) / (N - 1)
  s[i] = firstMargin + fontAdvance[i]/2 + sum(previous fontAdvance) + i*extraGap
  h = 0
```

force 使用字体水平 advance，不再乘 glyph.scale，不拉伸字形；忽略旧 position、O / beta 及旧法向偏移。不同 advance 的 anchor 不等距。lastMargin 是终点方向有符号偏移，负值留白、正值扩出；负 extraGap 保留，不夹零。

先 reversed：s=L-s；闭合仅在 s<0 或 s>L 时正模，恰好 s=L 保留末端切线。开放超端沿首 / 末切线延伸，不裁字或 clamp；只测第一 contour。

normal 的 q=P(s)+h*(-tangent.y,tangent.x)，force 的 q=P(s)。reversed 改距离和旋转方向，不把法向再次取负。

perpendicular=true 时 `R=Rotate(arg(reversed ? -tangent : tangent)-beta)`，force 使用 beta=0；false 时 R=I。`GNext=inverse(M)*Translate(q-R*A*a)*R*A`，须满足 `M*GNext*a=q`；不可逆 M 不强行恢复。

布局先求 uniform scale k 和平移 T：path'=k*path+T、O'=k*O+T；first / last、advance、glyph 线性矩阵和 angle 不跟 k 再缩放。Text.letterSpacing 先塑形为旧 G；normal 投影它，force 自行重排。

统一向量 Font：unitsPerEm=fontSize=100，三个 glyph advance=20、anchor=(10,0)，轮廓 (0,-8) 到 (20,2)，旧 G 平移 (0,10)/(20,10)/(40,10)，旧 anchor=(10,10)/(30,10)/(50,10)。M=I、O=(0,0)、beta=0。

H100=`M0 0 L100 0`，H200 为长度 200 的水平线；V100 / V200 为对应竖线；Q=`M0 0 L50 0 L50 50 L0 50 Z`，L=200。Q 参考令 h=0，以 firstMargin 设置 s。

| ID / 语义 | 输入变化 | anchor / 旋转参考 |
|---|---|---|
| TP01 起点 / normal | H100，first=10 或 -20 | x=20/40/60 或 -10/10/30，y=10；改 H200 不自动铺满 |
| TP02 normal 尾偏移 | first=10，last=-10/0/20 | 始终 (20,10)/(40,10)/(60,10) |
| TP03 法向 / perpendicular | V100，true / false | (-10,10)/(-10,30)/(-10,50)；true 加 +90°，false 保留 A |
| TP04 reversed | H100 / V100，reversed=true | H=(90,10)/(70,10)/(50,10)，true 加 180°；V=(-10,90)/(-10,70)/(-10,50)，true 加 -90°；false 不追加 |
| TP05 真反向 path | `M100 0 L0 0`，reversed=false | (90,-10)/(70,-10)/(50,-10)，加 180°，不沿用 TP04 的 y |
| TP06 基准投影 | 单 glyph 旧 anchor=(15,30)，O=(5,0)，beta=90°，H100 | d=30、h=-10、q=(30,-10)，true 加 -90° |
| TP07 force 铺排 | H100 / H200 / V100 | (10,0)/(50,0)/(90,0)；(10,0)/(100,0)/(190,0)；(0,10)/(0,50)/(0,90)，旧 y 消失 |
| TP08 force 首尾符号 | H100，first=10、last=-10 | extraGap=10，x=20/50/80，y=0 |
| TP09 超端 / 负间距 | force H100，first=-20,last=20；或 first=80,last=-80 | x=-10/50/110；或 extraGap=-60、x=90/50/10，不 clamp |
| TP10 非等 advance | force H200，advance=20/40/60，anchor=10/20/30 | extraGap=40，x=10/80/170，不拉伸 glyph |
| TP11 单字 / 空路径 | force 单 glyph advance20，first=10，任意 last/O/beta | s=20；N=0、空 path 或 L<=0 不修改 glyph |
| TP12 闭合 / 终点 | Q，s=-10/210/0/200 | -10→190→(0,10)，210→10→(10,0)；0/200 均 (0,0)，0 切线右、200 末切线上 |
| TP13 reverse 后回绕 | Q，reversed=true，原 s=-10/210 | L-s=210/-10，模为 10/190，q=(10,0)/(0,10)，旋转用反向切线 |
| TP14 多 contour | H100 后接远处 V200，normal s=110、h=0 | 第一 H 延伸到 (110,0)，不进入 V |
| TP15 布局单位 | H100，width=200、left=30、top=40，force 三 glyph | path=(30,40)→(230,40)，O=(30,40)，q=(40,40)/(130,40)/(220,40)，advance 仍 20 |
| TP16 force 保留 A | TP07 改旧 position/O/beta，或已有 90° A | q 同 TP07，旧基准不参与，A 不清除，R 用 beta=0 |

TP03 首 glyph 的 true matrix 为 `{a=0,b=1,c=-1,d=0,tx=-10,ty=0}`，false 为 Translate(-20,10)。非恒等可逆 M 直接检测 `M*GNext*a=q`。

anchor 位置误差和矩阵分量误差均不超过 1e-4，数值有限；另对照曲线、尖角、TextModifier 前后顺序、Painter / override、裁剪和像素。曲线路径复用 tgfx PathMeasure，不用另一套真弧长算法替换。

### 3.6 渐变、图案、图片与色彩

- Gradient 空 stops 用源默认黑白；单 stop / 重复 / 缺边界 / 无序按源规范化。Linear / Conic 近等首色，Radial / Diamond 近零末色，单 stop 自身色、负 radius 无效；正常 / 阈值两侧 / 退化复用源谓词。
- Radial 非圆 fit 可形成 ellipse gradient，不新增 focus；Conic / Diamond 不以 radial 冒充，PreserveAppearance 完整 bake、VectorOnly 拒绝、BestEffort 才明确损失。空间 colorSpace / 转换 / alpha / premultiply 与时间 LerpColor 分开，保 SRGB / P3 / mixed、透明内部及 PNG / WebP ICC。
- ImagePattern 先 matrix 变换 imageRect，再 getFitMatrix，四 fit 对全部 16 双轴 tile 一致。等价 pattern / coverage 保矢量；Mirror / Clamp / 采样不等价用源 shader 有限 patch，仍受 policy / 额度约束，defs 不绕过 VectorOnly。
- 六 sampling 透传 native / bake，`image-rendering` 只在固定目标等价时用，不证明 mipmap。四真实格式检查 decode / 尺寸 / 纹理 / 透明边 / 损坏流，缺 codec 失败，MIME 头不代替解码，href 不泄漏未供应本机路径。

### 3.7 有序 effects、闭合背景替换与 3D

按 Layer 真实阶段构图：Below → default content / children → Above → foreground → ordered filters → 外层合成，位置内保持作者顺序，不按 Style 类型重排。

每个 filter 读取前一步完整 output，重新提取 alpha 并更新 outputOffset / bounds；ShadowOnly 的结果也是后续输入，不固定 SourceAlpha，也不在最后一次性 merge 全部阴影。

excludeChildEffects 使用源 content / contour / own-geometry 的独立输入，不从最终 SourceGraphic 事后删 child effects。style blend 与 filter blend 的字段、输入和处理不能混同。

普通零 spread shadow、ColorMatrix、Blur 及可证等价 Blend 使用原生；spread / behind 先按源 SpreadUtils、contour 和 bounds 准备，不自动等于 morphology。Plus 不 silently Normal。

Noise 三 mode 的活跃字段、density0、phase / 上游 offset、Duo 分次 blend 同源；feTurbulence 标签存在不证明算法等价。Glass 保留 own geometry、SDF / UDF、背景、七参数和光照，不用普通 blur 代替。

bake 选最小但完整闭合的合成范围，记录 Layer 阶段事件和合成栈：

```text
BakeConsumption:
  consumedDrawRange, closedCompositeScope
  replacementRegion, samplingHalo, coordinateSpace
  appliedAlphaMaskScrollEffects, remainingForeground
```

- patch 在所属合成空间替换原 draw 范围，不叠回已含背景的 PNG，避免双 alpha。
- 不切开尚未闭合的 groupOpacity / filter / mask；必须扩大到完整 scope，合并重叠消费范围，包含同 scope 原本应共同合成的内部后续事件。
- 范围外 ancestor Above / foreground 和 sibling 不提前消费；仅合成栈允许独立切分时才渲染 prefix+目标后继续余下事件。
- 外部背景依赖上移至能封闭它的祖先，必要时根；不直接整棵 root bake 后又另画内部内容。
- samplingHalo 与 replacement coverage 分开；只烘目标 bounds 不能丢 prefix 远处内容，局部裁剪优化必须证明等价。
- 后续背景效果从 source actors 重建范围，不从已输出 patch 逆推；alpha、Mask、scroll、effect 和 flatten 各一次。

3D 采用源 depth / flatten 规则构成完整 island；仿射 / 常量 w 可证等价时保矢量。一般透视、有效 preserve3D 交叉及背景需完整上下文，不能全部按独立 Layer PNG 简化。

资源、GPU、采样、色彩、额度、编码或闭合范围失败均传失败；PreserveAppearance 不回错误 vector 成功。有效动态依赖按第 4 节处理，静态 bake 不授权冻结。

## 4. 动效导出方案

### 4.1 分类与有效贡献

| 类别 | 准入条件 |
|---|---|
| N | 原生属性 / SMIL 等价，包含合法离散属性；插值、操作链、色彩和宿主结构均可证 |
| G | 完整属性表达式、geometry 或 glyph 的有界展开；连续误差有证书，拓扑事件显式分区且满足额度 |
| B | 需要有限场景完整合成或位图时间计划；MB 禁用，Strict 确定拒绝 |
| U | 无有效 writer / payload、非法目标、未知资源或开放宿主历史，不能闭合状态和时间，确定拒绝 |

inactive、no-op、priority-masked 是经证明的无有效贡献，不伪造轨道；同节点其他有效消费者仍独立判定。N/G 条件必须在实例、资源、完整依赖和输出表示上成立。

### 4.2 全部反射通道（30 类 / 175 项）

下表是方案分类，不是实现进度。每类列完整 channel 名；资源引用和无 writer 静态字段不混入此计数。styles / filters 合计 51 项。

| NodeType | 数 | 完整 channel 名 | N/G/B/U 条件 |
|---|---:|---|---|
| Layer | 20 | `visible, alpha, blendMode, x, y, z, rotation.x, rotation.y, rotation.z, scale.x, scale.y, scale.z, skew.x, skew.y, perspective, matrix, matrix3D, anchor.x, anchor.y, anchor.z` | N/G：visible、alpha、x/y、rotation.z、scale.x/y、skew.x/y、matrix、anchor.x/y；深度分量一般 B，整段可证 affine / 常量 w 时 N/G；blendMode typed int 且离散合成等价才 N/G，mismatch U |
| Group | 10 | `anchor.x, anchor.y, position.x, position.y, rotation, scale.x, scale.y, skew, skewAxis, alpha` | N 操作链；多 easing、alpha、捕获矩阵组合 G；复杂合成 B |
| TextBox | 10 | `anchor.x, anchor.y, position.x, position.y, rotation, scale.x, scale.y, skew, skewAxis, alpha` | 同 Group，但容器 / modifier 和所有实际 glyph 出口有效；复杂动态文本 B |
| Rectangle | 5 | `position.x, position.y, size.width, size.height, roundness` | N 参数；原轮廓、align / dash / modifier 组合 G；无法闭合拓扑 B |
| Ellipse | 4 | `position.x, position.y, size.width, size.height` | N 参数，不按首态正圆锁宿主；退化和描边组合 G，否则 B |
| Polystar | 8 | `position.x, position.y, pointCount, outerRadius, innerRadius, rotation, outerRoundness, innerRoundness` | G 最终 geometry；pointCount 按真实拓扑事件分区，无法闭合 B |
| Text | 9 | `text, x, y, fontFamily, fontStyle, fontSize, letterSpacing, fauxBold, fauxItalic` | G TextHolder / flush / reshape 后最终 glyph；x/y 可证纯位移 N；string / bool 离散，连续尺寸需证书；复杂布局 B，缺字体 U |
| Fill | 2 | `color, alpha` | N 单属性；scope / color alpha 乘积、P3 / 多 paint G，否则 B |
| Stroke | 5 | `color, width, alpha, miterLimit, dashOffset` | N 属性；align / dash / fit / glyph overlay G，不能等价 B |
| TrimPath | 3 | `start, end, offset` | G 源 Separate / Continuous geometry；跳变及拓扑显式分区，否则 B |
| RoundCorner | 1 | `radius` | G 最终 corner geometry、Text→Shape 或 no-op；无法闭合 B |
| Repeater | 11 | `copies, offset, anchor.x, anchor.y, position.x, position.y, rotation, scale.x, scale.y, startAlpha, endAlpha` | G 有限副本、transform、fractional alpha；copies 分区；非法幂按源有效性判定或 U，复杂合成 B |
| TextModifier | 13 | `anchor.x, anchor.y, position.x, position.y, rotation, scale.x, scale.y, skew, skewAxis, alpha, fillColor, strokeColor, strokeWidth` | G 最终 glyph matrix、signed factor、Base / Overlay；复杂 paint / effect B |
| RangeSelector | 6 | `start, end, offset, easeIn, easeOut, weight` | G 实际 glyph factor、活跃 shape / mode；inactive 无贡献，无法闭合 B |
| SolidColor | 1 | `color` | N 颜色；P3、alpha、共享资源表达式 G，否则 B |
| LinearGradient | 4 | `startPoint.x, startPoint.y, endPoint.x, endPoint.y` | N 端点；matrix / fit / dynamic bounds / 退化 G，否则 B |
| RadialGradient | 3 | `center.x, center.y, radius` | N 参数；fit / 退化 / bounds G；负 radius 无效 U，不能闭合 B |
| ConicGradient | 4 | `center.x, center.y, startAngle, endAngle` | 一般 sweep 合成 B；全区间可证退化常量 N/G |
| DiamondGradient | 3 | `center.x, center.y, radius` | 一般 diamond 合成 B；全区间退化常量 N/G，负 radius U |
| ColorStop | 2 | `offset, color` | N stop；重排 / 退化 / mixed space / alpha G，否则 B |
| DropShadowStyle | 7 | `offsetX, offsetY, blurX, blurY, spread, color, showBehindLayer` | N/G 等价 Below 链、离散 behind、有界 contour / spread；完整输入不能等价 B |
| InnerShadowStyle | 6 | `offsetX, offsetY, blurX, blurY, spread, color` | N/G Above 链、有界 spread / contour；复杂来源 B |
| BackgroundBlurStyle | 2 | `blurX, blurY` | 动态 backdrop / draw prefix 为 B；全区间双零无贡献 |
| GlassStyle | 7 | `refraction, depth, frost, dispersion, splay, lightAngle, lightIntensity` | 背景、own geometry、SDF / UDF、光照完整合成为 B |
| NoiseStyle | 7 | `size, density, seed, color, firstColor, secondColor, opacity` | 活跃 noise 算法 B；Mono color、Duo 两色、Multi opacity 之外按无 writer / 无贡献判定；零 density 无贡献 |
| BlurFilter | 2 | `blurX, blurY` | N/G 双轴、tile、region 可证等价；采样差异或复杂链 B |
| DropShadowFilter | 6 | `offsetX, offsetY, blurX, blurY, color, shadowOnly` | N/G 前一步完整输入、离散 Only；非等价链 / 色彩 B |
| InnerShadowFilter | 6 | `offsetX, offsetY, blurX, blurY, color, shadowOnly` | N/G 内侧 mask、完整 output、离散 Only；复杂合成 B |
| BlendFilter | 1 | `color` | N/G 真实 ColorFilter source / dest / alpha 和固定 mode；Plus / 非等价合成 B |
| NoiseFilter | 7 | `size, density, seed, color, firstColor, secondColor, opacity` | 活跃三 mode、input offset / phase 为 B；inactive 无 writer / 无贡献，density0 返回 input |

### 4.3 表外路径与 typed 准入

Path `point{N}.x / point{N}.y` 是动态 writer 族，nonnull data 才安装：原始 unscaled 点求值后再走 renderScale、布局、fit 和 modifier。N<size、verb / data 长度和数字溢出先校验，最终 geometry 准入 G，不改变反射 175 计数。

ImagePattern.image 的 writer 需要 `shared_ptr<PAGImage>`；XML ImageRef 不是该 payload。先在源 typed 解析 / 资源边界 resolve，再 actual apply；有限已供应图片字典可 G 离散 image，未闭合 payload 为 U，不由 Exporter 假设换图成功。

无 writer 的 Path.position、Text anchor / baseline、gradient matrix / tile / mode、ColorMatrix 20 项等只保留静态语义，不因字段存在而新增隐藏动画。

Layer.blendMode 的作者 enum 和实际 int writer 必须一致；unknown channel / target、跨 binding scope、非法非有限 payload 拒绝，不能把无写入后的静止模板标为动画成功。

### 4.4 根选择、slot、pause scope 与 ordered priority

根按 D1 选择；无根 Animation 仍检查实际 Composition 挂载，不因 document.animations 为空提前返回。普通无 Composition 的 Layer 不 spawn timeline；根选择不覆盖 nested offset / playing。

每 slot 使用所属 contextDoc 查目标，再校验 binding.contains；external 同名不能解析到根文档。兄弟实例独立资源 endpoint 和 pose。

DriverKey 的 ordinal 区分 driver，PausedKey 的 animationId 表示共享 playing 范围：同 slot 同 ID 任一 driver 初始 paused，就禁该 ID 全部 advance，但全部 apply；兄弟 slot 独立。

| priority 层 | 规则 |
|---|---|
| 静态初 pose | 非恒等 matrix3D 覆 matrix / components；matrix 覆 x/y / components 但保留 z；anchor 后作用，layout 外部 |
| 同一 Animation | 先 merge 同 target 跨 Object channels，再按通道存在过滤；matrix3D 屏 matrix / x/y/z / components；matrix 屏 x/y / components，不屏 z / anchor |
| 跨 Animation / writer | 按实际顺序和 mix 写共享 pose；后 component write 可能 decompose 已动画 matrix，不能只按 channel last-wins 去重 |

资源 ColorSource / stop writer 扇出到该 RuntimeBinding 实例的全部实际 endpoint，去重后每 endpoint mix 一次；Painter.color 只写自身对象，不无条件共享 ColorSource 改局部语义。

stop 映射实际 gradient / index；解绑、重建和 reverse 索引一起维护。读回资源值仅在全部消费者一致时返回；分歧返回明确 Disagreed，不任取最后消费者用于 TwoWay。

### 4.5 独立 FrameOracle 与精确 Clock

每个探测时刻从同一 private 初态新建或完整重置 actors：所有 pose、endpoint、TextHolder 属性 / dirty / anchors、clock / playing、glyph 和 prepare 产物都恢复，不能只 reset 时间。

```text
EvaluateExportFrame(timeUs):
  restore the complete private initial state
  apply selected root animations in declaration order
  advance / apply mounted nested drivers using slot pause scopes
  flush effective text after all ordered writers
  run the source-shared final prepare
  capture an owned FrameSnapshot
```

不累计上一 probe 的 mix，也不额外先 apply(0) 再 apply(t) 改初值；不临时修改作者 Layer / Trim / Path 字段后还原。乱序 probe 必须得到相同快照。

Clock 保存 durationUs、frameRate、loopMode、evaluationOffsetUs、initialElapsedUs；content 复用 `PAGAnimation.apply` 的整数微秒 fold / subtract 顺序，不能用 playbackPosition 或 SMIL begin 代替。

Loop 在 t=D 内容回 0，progress 可以报告 D；Once clamp，PingPong 唯一周期 2D。周期只求一次，transform / color / visibility 等不反复翻倍。

paused 只禁 advance，不禁 apply；SVG 初始属性为完整 t=0 求值，包括 offset 和 delay 前真实值。Once 正 offset 前保正确首值，Loop 正 offset 在原点模回绕，不用 begin=indefinite 或模板值冒充。

duration / frameRate 非法、period 倍乘和 offset 溢出、非有限时间在边界拒绝；合法单帧和 duration=1 不能误作无效。T0、Loop 接缝、PingPong 镜像端点和第二周期都按 content clock 定义。

### 4.6 CompiledTrack、事件与精确 N

```text
CompiledTrack:
  actualOutputTarget, attributeOrTransformOperation
  initialValue, sharedClock, orderedSegments
  interpolationMode, representation, certificate
```

单属性和 SVG 插值等价才 N。Group / Layer 标量 rotation 保留操作链、anchor、skewAxis 和完整圈数；0→360 / 720 不先 matrix 化。Matrix 段复用分解 shortestArc，170→190 的中点为 180，不交给 SMIL 长弧。

多 easing、alpha 乘积、动态 fit / bounds、非线性 effects 计算完整表达式，不只连端点。跨 writer pose 使用 FrameOracle，singular 区间不借 inverse(static) 增量恢复。

Hold / None 和复合跳变记录左右完整值；连续区间与离散事件分开，以互斥半开 gate 承载连续 SMIL 或定值。终点 / 接缝有真实 event 值，不 epsilon 假渐变，也不把混合连续段全部 discrete。

key 边界真求值：keys `[-10,0]`、`[10,100]` 在 t=0 为 50，不能先 clamp key time 改值。空 Channel 的 T{} 与无 channel 保模板不同；单 key、duplicate ordered key、跨 duration 和首尾截取共用入口。

Bezier 裁剪隔离 X(u)=边界的根，de Casteljau 截取并归一化 handles，不将新边界硬设 Linear。float 保 overshoot；Color 按真实空间转换及分量 clamp，不能统一 clamp easing factor。

SMIL 不接受的 handle 不夹控制点，转 G。clamp / abs / min / max 交点、时间 folds 和结构变化都是分区事件，端点、镜像和初态共用编译规则。

### 4.7 CertifiedG 连续误差算法

表达式支持常量、时间映射、标量 keyframe、加 / 乘 / 除、clamp / abs / min / max、sin / cos、合法正底幂、固定 topology 控制点和矩阵组合。每算子返回向外舍入 interval 及可用一 / 二阶界。

```text
queue = split at keys, jumps, clock folds and structural events
for interval I:
  candidate = Linear interpolation of serialized endpoint values
  if a valid smooth second-derivative bound exists:
    errorBound = sup(abs(F_second_derivative))*width(I)^2/8 + q
  else:
    errorBound = bound F(t)-SVG(t) by parameter subdivision,
                 interval arithmetic or Bernstein hull
  if errorBound <= tolerance:
    accept with certificate
  else:
    split I and consume shared budget
  if invalid input or budget exhausted:
    reject with operator, interval, residual bound and budget
```

h²F''/8 只认证 Linear 候选；q 包含两端序列化残差、时间微秒量化、runtime 求解误差和 float round。若保非线性 SVG 候选，必须直接界定 R=F-SVG，不能以 F''=0 接受错误曲线。

Bezier X' 下界为 0 时不除法求导，也不直接拒绝整类：转参数根隔离、残差 interval 细分或 Bernstein hull。固定 path 控制点误差用凸包界，完整矩阵传播至文档坐标。

有限探点、单中点、固定 8 段或逐帧 sample 仅是候选 / 验证，不能认证全区间；证书决定接受、增加细分或额度拒绝，不删中间 key / 跳变来满足点数上限。

独立属性保独立 Clock；跨 Clock 表达式优先结构分解，有界公周期用 checked 有理 frame / fps 时间合并并限制段数。不无界 LCM；真正无法受控表达的合成归 B，未知状态归 U，不全部多 Clock 拒绝。

### 4.8 最终 paint、动态资源与完整 bounds

- 最终 draw 编译全部 scope / Painter / color / glyph alphaFactors、ordered resource / Painter 写入和第 3.4 节分支；零起点不退出，不以静态 alpha 比率除零恢复。
- endpoint 图服务 source / stop→linear / radial→effects；ColorStop 不依赖 SolidColor 或端点动画，静态 gradient 可承载，Conic / Diamond 不借错误宿主。实际 consumer / def 的 stop、geometry bounds / fit 和退化转换联合分区，不首态退化全拒或自换 stops。
- effects 按第 3.7 节有序输入编译 blur / offset / shadow color、Only / behind 事件及可等价 spread / Blend；full-time region 用证书 bounds，包含 overshoot，不仅 max key。
- dependency closure 覆盖 shape / Group / Painter / source / consumer / modifier / Mask / Composition / effects / foreground / 资源。bake 内部有动态即 N/G 或 B/U；仅可证外 transform / alpha 可与静态 patch 分解，内部变化不冻结。Noise 活跃算法 B 不因标签轨道改变。

### 4.9 动态 d、glyph 与有限结构变化

同一 FrameOracle 一次求所有有效 source / dependency，再运行最终 prepare；Merge、Repeater、多 shape、多 Trim / Round 和所有 binding 共同作用，不为单 Path 另建局部采样器绕链。

固定 topology 的 Path 点 / primitive / Polystar / Trim / Round 控制点、原空间、renderScale 和 paint-fit 一起编译；d 命令数相同只是必要条件，还要连续形状证书。

Trim 的证书对象是源 tgfx PathMeasure / getSegment 实际输出，包含其测长近似、截段、阈值和舍入。de Casteljau 弦长下界 / 控制多边形上界可帮助隔离区间，不能以数学真弧长偷换源算法；最终控制点残差相对源截段求界。

RoundCorner 保留源退化 / 截断阈值，对角度、半径、分母和几何分支提供保守界。boolean 需隔离交点 / 接触事件并证明区间 topology 稳定，不能仅同构 key 样本即放行。

Text.x/y 无沿线且可证整体位移时 N；normal 沿曲线重新投影为 G，force 对该消费者旧位置无贡献，其他 consumer 独立保留。TextBox 实际 glyph 出口不统一拒绝。

七 shaping 通道 text / fontFamily / fontStyle / fontSize / letterSpacing / fauxBold / fauxItalic 通过 TextHolder，在全部 writer 后只 flush 一次，使用有效 TextGlyphParams 强制真实塑形，不改作者 glyphRuns。

非空成功保留显式 anchors，按新 glyph 数截断 / 补零，默认 anchor 用新 advance/2；有效空通过真实 `clearTextBlob()` 清 blob / anchors、invalidate，保 Text 身份与 position。失败传 Session，不保旧 glyph 假成功，也不调用 no-op 的 setTextBlob(nullptr) 代替空入口。

string / font / faux 离散状态可预构造有限 glyph 字典，用互斥矢量 gate；连续 fontSize / letterSpacing 在固定 Font / GID 区间形成轮廓 / advance 表达式，隔离换行、替换和 hint / backend 稳定性事件，不以有限采样认证。

TextModifier 13 项和 RangeSelector 6 项复用第 3 节 factor / 最终 paint；glyph 数变化重算 index 域。TextPath 对整个 scope glyph 列表求值，静态 path 字段引用的动态数据仍构成依赖，不给无 writer 字段新增通道。

Repeater copies 按 n=ceil(copies) 分区。每区副本 alpha 使用源 progress=i+offset、ramp 分母 n，末副本再乘 copies-i；整数边界连已有副本也可能跳，不只是新增副本淡入。

在证书上界和额度内预建有限实际副本，保 copyOrder、Painter 重绑定和全部 offset / transform / startAlpha / endAlpha 通道；副本 alpha 与 Painter / color 动画编译同一完整表达式，不争用同属性后统一拒绝。

正底幂使用 interval 界；负底非整数幂不自造新语义。Polygon floor 与 Star 分数 pointCount 按源分支隔离区间，每区连续 geometry 正确，事件用互斥矢量 scope 和真实边界值，不用逐帧静态 key 图替代连续区间。

glyph / path 状态副本是 prepared 绘制叶子，不再次给祖先 Painter 捕获。ImageRef 有效有限资源字典可 G 离散 image；无资源 / 未知 future 为 U。

### 4.10 B/U 与 BestEffort 边界

MB 禁用：一般动态 3D、非等价 Conic / Diamond、Noise、backdrop / Glass、复杂 shape / text / effect 合成，以及不能有界表达的多 Clock 场景，Strict 按 B 拒绝。

有限场景 bake 若作为独立扩展，必须另定义时间窗、各实例初态 / offset / playing、可重放有序事件、共享 VM 身份、资源集合、分辨率 / 色彩、采样 / 时间误差、尾帧和 repeat 接缝；本方案不输出这类帧序列。

开放宿主历史、未知 payload / future 资源无法有限化，为 U。BestEffort 冻结须报告实例、依赖范围、真实求值时刻和动效损失，仍满足 staticPolicy；非法类型、资源执行失败和额度耗尽不能当正常损失成功。

## 5. 模块划分与依赖

T 标识技术职责，不另设重复的静态 / 动效阶段表。静态依赖验证、实例准备和资源，再进入共用动效编译；功能可独立组合，但每条输出须满足所需证明和预算契约。

| 标识 | 模块职责 | 入口 / 主要文件 | 硬依赖 |
|---|---|---|---|
| T00 | 源依赖完整性：清空 glyph 与共用 prepare 在正式 tgfx 修订中具备真实行为 | `DEPS`；tgfx `Text.h/.cpp`、`VectorLayer`、`Painter`、prepare sink | 同版本依赖源码及其所需子依赖 |
| T01 | typed schema、reachable preflight、policy、诊断、共享预算 | `include/pagx/SVGExporter.h`、`PAGXImporter`、`PAGXNodeChannel`、`LayerBuilder`、`SVGAnimationPlan`、`CommandExport` | 公开契约 |
| T02 | Session / 实例 actors、局部 layout / Font cache、owned final prepare、provenance | `SVGExportSession`、`SVGPreparedEmitter`、`SVGExporter`、`LayerBuilder`、`ModifierResolver`；tgfx VectorContext / Painter / FillStyle / StrokeStyle | T00、T01 |
| T03 | 完整 glyph、Selector、TextPath、Native TextBox、逐轴尺寸与有效空 | `TextUtils`、`TextPaintUtils`、`TextPathUtils`、`TextSelectorUtils`、`TextLayout`、`GlyphRunRenderer`、`TextHolder` | T02、有效字体资源 |
| T04 | shape / stroke / dash、modifier lifecycle、路径精度与 PPT 专用边界 | `StrokeGeometryUtils`、`ModifierResolver`、`PolystarPath`、`SVGPathParser`、相关 PPT / HTML 消费者 | T02、文字几何依赖 T03 |
| T05 | Mask、effect graph、closed composite replacement、3D / AA | `SVGFeatureProbe`、`RasterUtils`、`SVGExporter`、源 Layer / LayerRecorder | T02、T04、T06 资源 |
| T06 | 消费者资源快照、Gradient / Pattern / colorSpace / sampling | `ImageFormatUtils`、`RasterUtils`、`LayerBuilder`、`SVGPreparedEmitter`、`Woff2FontGenerator` | 资源解析依 T01 并供 T02/T03；paint / glyph fit 消费 T02/T03 产物 |
| T07 | DriverGraph、slot pause、ordered priority / mix、FrameOracle、endpoint fanout | `SVGAnimationPlan`、共用 `AnimationEvaluator` / `PAGAnimation`、`PAGComposition`、`SVGExportSession`、`LayerBuilder` | T02、T03、T06 |
| T08 | Clock / events、精确 N、CertifiedG、序列化残差与周期额度 | `SVGTrackCompiler`、`SVGAnimationWriter`、源 keyframe / Bezier / Matrix 求值器 | T01、T07 |
| T09 | source / stop / gradient / effects、最终 alpha、full-time fit / bounds / closure | `SVGAnimationPlan`、`SVGTrackCompiler`、`SVGAnimationWriter`、`SVGPreparedEmitter`、`LayerBuilder` | T05—T08 |
| T10 | 稳定 d、动态 shaping / Selector / Modifier、有限 copies / pointCount / image 字典 | `ModifierResolver`、`TextLayout`、`TextHolder`、最终 prepare 与 `SVGTrackCompiler` | T03、T04、T07、T08；跨 paint 组合 T09 |
| T11 | 一套 capability descriptor、实际 output 校验、SDK / CLI 和文件事务 | `SVGCoverageLedger`、`SVGAnimationPlan`、`SVGExporter`、`CommandExport`、既有能力生成工具 | T01—T10 的真实契约 |
| T12 | 声明、结构、源语义、固定 browser 和共享消费者验收 | `test/src/` 相关 PAGX / SVG / CLI / 资源测试、既有 browser / HTML / PPT 评测入口、`CMakeLists.txt` | 全部相关模块及固定参考环境 |

颜色依赖链为 endpoint→全部实际 consumer / defs→SolidColor→ColorStop→linear / radial→可等价 effects。ColorStop 与 SolidColor 输出逻辑独立，gradient 参数不作为 stop 的硬前置；动态 fit 与 geometry / text 最后联合闭合。

d 和文字共用 final prepare / FrameOracle：稳定 d、Text.x/y、七 shaping 的基础输出各自建立，再联合 modifier / topology / alpha / bounds。无 effect 的基础输出不依赖复杂 effect，但不得省略其完整组合。

一套 descriptor 同时服务 Plan、ledger、Writer 和能力说明：目标 schema、consumer 前置、N/G/B/U、representation、算子条件和拒绝原因一致。实际发射点校验 descriptor，不另留硬编码白名单或仅描述性表。

表外 point / image 独立维护；新声明或未分类有效项阻断，不 silent default。结构性 clone 通过 provenance 回到 source identity，但输出 paint 值仍来自 owned snapshot，不后读作者节点。

正式依赖前置是 tgfx 窄接口与 libpag 使用同版本、完整源码和子依赖可干净复现；源码链接与锁定依赖构建验证同一行为。不能仅缓存头文件具备方法，实际静态归档 / 链接仍使用旧实现。

## 6. 验收设计

### 6.1 三层验证与同源参考

| 层 | 检测对象 |
|---|---|
| 结构 | 合法 XML、唯一 ID、引用 / defs、实际轨道宿主、分支数量和次序、有限有序时间；TemplateStatic 无 SMIL |
| 源语义 | typed XML→Channel evaluate→ordered actual apply→有效 text flush→final prepare，与序列化轨道重建逐项对照 |
| 固定 browser | 匹配 Chromium、画布 / 色彩 / 资源和确定 seek 后的轮廓、glyph、关键像素及透明状态 |

静态参考使用 TemplateStatic 的局部 renderer，不传时间或初始化默认 VM；动画参考使用相同 Default / Named / All 根集合及实际 nested driver，不能直接拿任意 render CLI 集合作 oracle。

每个 probe 使用完整初态重置；不得 scene.apply 后再导出原模板假装读到了运行值。源 SVG→PAGX 与 PAGX→SVG 分段验证，round-trip 只补充，不能双方同错互相抵消。

固定仓库锁定的 Playwright 与匹配 browser binary，记录实际 revision、GPU backend、字体指纹、画布、背景、scale / resolution 和色彩；无匹配环境不回宿主 Chrome。

加载后立即 `svg.pauseAnimations()`，再 `svg.setCurrentTime(timeSeconds)`；等待字体、image decode 和实际绘制提交完成后采帧，不用 WAAPI 或墙钟。静态和动画 metadata 使用相同 mode / time / selection / fonts / 环境协议，值来自真实资源与实例。

### 6.2 精度与证据类型

几何连续误差不超过 0.25 文档像素，alpha / color 分量不超过 1/255；TextPath anchor 和 matrix 分量为 1e-4。数值参考尽量使用整数几何和独立向量 Font，避免系统字体不确定性。

连续 CertifiedG 证明是区间保证；单时刻 geometry / text witness 只是该时刻身份、矩阵、字体 / 字形、paint、bounds 等对应关系，不能替代连续证书。

browser 几何与面积容差仍按 0.25 文档像素建立，带外颜色分量仍不超过 1/255；带内检测轮廓位移和面积与证书相符。仅「带外每通道 ≤1/255」检查额外排除 0.75px 的 AA ramp（抗锯齿过渡带约 1 device px，0.25px 排除半径覆盖不了），排除半径上限为 `maxEdgeDistance + 0.75px = 1.0px`，不得继续加宽或再叠加其它设备像素豁免。

AA、虚线和 stroke 依据认证的真实中心线、半宽及覆盖规则比较；complex effects / dependent paint 不能借孤立 geometry witness 豁免。Native 字体差异不以低 SSIM 自动接受，应改用正确 Fidelity 或拒绝。

预期可见帧须非空，预期透明帧须透明；几何、glyph 和关键区域直接检测，整图 pixelDiff / RGB / SSIM 仅辅助，不以宽容均值替代产品契约。

等价表示允许 hex / rgb、objectBoundingBox / userSpaceOnUse、纯色折叠或等价 Path；不固定旧 DOM 拼写、生成 ID 前缀或单一 verb。只在可编辑目标确有语义要求时限定原语，不能靠字符串断言保证像素。

### 6.3 完整矩阵与正反例

附录 D 的 C01—C24 / A01—A22、附录 E 的 ST1—ST46 / F1—F18、第 3.5 节 TP01—TP16 都须有直接检测，不能只编号齐全。

175 通道逐项分类和代表实际输出 / 条件拒绝双向核对；每类 N/G 的有效基础和联合正例有 typed apply、实际 prepare、重建和 browser 证据，每个 B/U / inactive / masked / no-op 有有意义反例。

动画时刻包括 t=0、keys 左右、区间内部、终态、Loop / PingPong 接缝、第二周期、正负 offset 和 paused；混合 Hold / Bezier、多 easing、full turns、多 Clock 及 topology events 不只测一个中点。

闭合 enum 逐值，bool 双值，optional unset / 0 / 非 0，数组 empty / short / full / extra / 超额度；连续参数用合法边界、性质与区间证明，不承诺无限笛卡尔积。

故意破坏序列化、误差算子、端点或对应关系应触发失败；预算逐分配站点注入耗尽，不能仅数 sample 分隔符或输出标签。

### 6.4 资源、生命周期和输出故障

- 资源：四真实格式、16tile×4fit×6sampling、P3 / ICC、GPU-only、external 同名、红 data / 蓝 runtime 消费链，不能只查 MIME / URI。
- 生命周期：源 Font / Fill / PathData / nodes / 索引 / cache 不变，重复及 SVG→PPT→SVG 的 ID / 资源 / metadata 确定，冷热遵守合法生命周期。
- 输出故障：转换 / write / flush / close / rename 各失败保旧 bytes，owned temp 清理有界、并发不碰撞，无 sink 不改结果，部分拒绝不落成功文件。
- 共用回归：prepare / glyph / layout / resource / modifier 覆盖 tgfx、runtime、SVG、PPT / HTML 运行与视觉验证；同版本锁定依赖干净复现，编译不代替运行。

### 6.5 策略可用性与完整性门禁

真实语料按三静态 policy 和文字 / 动效策略分别统计 native、完整 bake、reject 和首因；原 Image / bitmap glyph 与新增效果 bake 分开，不以“含 PNG”统一计 raster fallback。

拒绝率用于发现资源或算法缺口，不通过放宽几何 / 颜色误差、改 policy 默认值或篡改基准制造通过。不得修改基准替代保真验证。

最终验收同时满足：声明集合完整、所有有效 draw / channel 有输出或确定拒绝、N/G 连续证书可重建、B/U 边界诚实、实例 / Clock / resource / paint 同源、完整背景替换正确、额度和文件失败闭合。

## 7. 覆盖附录

### A. 声明、继承与值数据

#### A.1 基类、附属结构与派生产物（31 类 / 111 项）

字段均为自有成员，直接基类递归继承；`—` 表示无自有成员。方法、静态常量和前置声明不计字段，反射 flags 不代表声明全集。

| 声明类 / 结构 | 声明位置 | 直接基类 | 自有字段（完整） | 处理 |
|---|---|---|---|---|
| Node | `include/pagx/nodes/Node.h` | — | `id, customData, sourceLine` | 全节点身份、转义、确定性和 metadata；sourceLine 用于诊断 |
| Element | `include/pagx/nodes/Element.h` | Node | — | 不将 tgfx VectorElement 的开关当作者字段 |
| LayoutNode | `include/pagx/nodes/LayoutNode.h` | — | `left, right, top, bottom, centerX, centerY, percentWidth, percentHeight, width, height, preferredX, preferredY, preferredWidth, preferredHeight, layoutX, layoutY, layoutWidth, layoutHeight` | 前 10 项作者输入，后 8 项测量 / 布局；NaN unset 保留 |
| ColorSource | `include/pagx/nodes/ColorSource.h` | Node | — | inline / resource 身份，不等于 SolidColor |
| Gradient | `include/pagx/nodes/Gradient.h` | ColorSource | `matrix, colorStops, fitsToGeometry` | 四 gradient 共用空间、ordered stops 和消费者 fit |
| LayerFilter | `include/pagx/nodes/LayerFilter.h` | Node | — | 不继承 style blend / exclude |
| LayerStyle | `include/pagx/nodes/LayerStyle.h` | Node | `blendMode, excludeChildEffects` | 各 style 真实 blend 和输入来源 |
| TextSelector | `include/pagx/nodes/TextSelector.h` | Node | — | 实际 glyph 域，不另造字符 / 单词 / 行字段 |
| ImportDirective | `include/pagx/nodes/Layer.h` | — | `source, format, content, resolvedFrom` | resolve 与来源 metadata 分开 |
| Timeline | `include/pagx/nodes/Timeline.h` | — | — | 非 Node，按 TimelineType 分类 |
| AnimationTimeline | `include/pagx/nodes/AnimationTimeline.h` | Timeline | `animationId, playing, evaluationOffset` | 实例驱动及真实初态 |
| StateMachineTimeline | `include/pagx/nodes/StateMachineTimeline.h` | Timeline | `stateMachineId` | 宿主行为，TemplateStatic 不执行 |
| AnimationState | `include/pagx/nodes/State.h` | State | `animationId` | NodeType 仍 State，空引用是逻辑空状态 |
| TypedChannel | `include/pagx/nodes/Channel.h` | Channel | `keyframes` | 实际八类型有序 key，非额外 NodeType |
| Keyframe | `include/pagx/nodes/Keyframe.h` | — | `time, value, interpolation, bezierOut, bezierIn` | 段、边界和初态求值 |
| ImageRef | `include/pagx/nodes/Keyframe.h` | — | `id` | 所属文档 Image 引用，非 PAGImage |
| FontRenderCache | `src/pagx/nodes/FontRenderCache.h` | — | `typeface, built` | 含失败构建 cache，合法生命周期 |
| TextLayoutGlyphRun | `src/pagx/TextLayout.h` | — | `font, glyphs, positions, xforms` | 实际 font / GID 的 shaping 结果 |
| Text::GlyphData | `src/pagx/TextLayout.h` | — | `textBlob, anchors, layoutRuns` | 与 authored glyphRuns 都覆盖 |
| TextLayoutLineInfo | `src/pagx/TextLayout.h` | — | `baselineY, startX, lineWidth, byteStart, byteEnd` | 实际分行、位置、字节范围 |
| TextElement | `src/pagx/TextLayout.h` | — | `node, glyph` | 实际有效塑形属性，不只模板 |
| PositionedGlyph | `src/pagx/TextLayout.h` | — | `glyphID, font, x, y` | 水平字形结果 |
| VerticalPositionedGlyph | `src/pagx/TextLayout.h` | — | `glyphID, font, useRSXform, position, xform` | 竖排字形和变换模式 |
| TextGlyphParams | `src/pagx/TextLayoutParams.h` | — | `text, fontFamily, fontStyle, fontSize, letterSpacing, fauxBold, fauxItalic` | 七 shaping 输入 |
| TextLayoutParams | `src/pagx/TextLayoutParams.h` | — | `boxWidth, boxHeight, textAlign, paragraphAlign, writingMode, lineHeight, wordWrap, overflow, baseline, textScale` | 有效布局投影 |
| tgfx::Geometry | `third_party/tgfx/src/layers/vectors/Geometry.h` | — | `matrix, shape, textBlob, textAnchors, glyphs, glyphRuns` | runtime geometry / glyph 与 cache |
| tgfx::Glyph | `third_party/tgfx/src/layers/vectors/Geometry.h` | — | `glyphID, font, anchor, matrix, style` | 运行 glyph，不等于 Font Glyph 资源 |
| tgfx::GlyphStyle | `third_party/tgfx/src/layers/vectors/Geometry.h` | — | `fillColor, strokeColor, strokeWidth, strokeWidthFactor, alpha` | 最终 override、宽度和 alpha |
| tgfx::StyledGlyphRun | `third_party/tgfx/src/layers/vectors/Geometry.h` | — | `textBlob, matrix, style` | 连续同样式 run，保次序 |
| tgfx::Geometry::TextBlobResult | `third_party/tgfx/src/layers/vectors/Geometry.h` | — | `blob, commonMatrix` | common matrix 只施加一次 |
| TextLayoutResult | `src/pagx/TextLayout.h` | — | `bounds, horizontalGlyphs, verticalGlyphs, perTextBounds, layoutGlyphRuns, textLines` | 整体 / 每 Text 结果及有效空 |

#### A.2 值分量、开放输入与缓存投影

| 类型 | 完整分量 / 存储 | 验收 |
|---|---|---|
| Point | `x, y` | 消费者单位、position / anchor / scale 默认 |
| Size | `width, height` | primitive size 与 LayoutNode 尺寸分开 |
| Rect | `x, y, width, height` | layout / ink / viewport / sampling 分开 |
| Padding | `top, right, bottom, left` | XML 1 / 2 / 4 值和两容器路径 |
| Matrix | `a, b, c, d, tx, ty` | identity、finite、invertible 按消费者 |
| Matrix3D | `values[16]` | column-major、全部分量、affine / 常量 w / 深度 |
| Color | `red, green, blue, alpha, colorSpace` | 默认不透明黑，alpha / 色域和插值 |
| ColorMatrixFilter.matrix | `matrix[20]` | 四行五项 RGBA+bias，逐项 one-hot |
| DataConverter.params | 开放 string→string map | 内建参数与宿主注册边界 |
| Data / PAGImage / FontConfig | 编码、宿主图片、字体供应接口 | 来源、尺寸、readback、选字体和生命周期 |

Document._fontConfig 是输入；layoutApplied 是流程产物；nodeMap / nodeSet 是索引，liveScenes 是生命周期，layersByImageFilePath / Built 是 cache。Font.renderCache、Text.glyphData / textBounds / textScale、PathData._cachedBounds / _boundsDirty 是派生状态；Image.runtimeImage 和 private PathData._verbs / _points 仍是可观察输入。

PropertyData 是 runtime 投影：基类 `propertyType, propertyName, customDataMap`；Number `defaultValue, minValue, maxValue`；String / Boolean / Color `defaultValue`；ViewModel `viewModelId`；Enum `options, defaultValue`；Image / Trigger 无附加字段。投影未暴露 defaultImage 不表示默认图片依赖不存在。

#### A.3 Node inventory（55 NodeType / 335 自有字段）

每 NodeType 一行，直接基类按 A.1 递归。42 类静态图形 / 资源 / 布局，13 类动画 / SM / 绑定定义；附属 AnimationState / TypedChannel 不另造 NodeType。

| NodeType | 声明类 | 声明文件 | 直接基类 | 自有字段（完整） | 导出职责 |
|---|---|---|---|---|---|
| Document | PAGXDocument | `include/pagx/PAGXDocument.h` | Node | `width, height, layers, animations, viewModel, dataBinds, nodes, errors, _fontConfig, layoutApplied, nodeMap, nodeSet, liveScenes, layersByImageFilePath, layersByImageFilePathBuilt` | 画布、结构、资源、宿主与缓存分类 |
| PathData | PathData | `include/pagx/nodes/PathData.h` | Node | `_verbs, _points, _cachedBounds, _boundsDirty` | 几何结构和精度 |
| Image | Image | `include/pagx/nodes/Image.h` | Node | `data, filePath, runtimeImage` | 消费者资源结果 |
| Composition | Composition | `include/pagx/nodes/Composition.h` | Node | `width, height, layers, animations, viewModel, dataBinds` | 实例、布局、所属宿主 |
| SolidColor | SolidColor | `include/pagx/nodes/SolidColor.h` | ColorSource | `color` | RGBA / 色彩空间 |
| LinearGradient | LinearGradient | `include/pagx/nodes/LinearGradient.h` | Gradient | `startPoint, endPoint` | 原生 / 退化 |
| RadialGradient | RadialGradient | `include/pagx/nodes/RadialGradient.h` | Gradient | `center, radius` | radial / ellipse fit / 退化 |
| ConicGradient | ConicGradient | `include/pagx/nodes/ConicGradient.h` | Gradient | `center, startAngle, endAngle` | sweep / 完整 bake / 常量 |
| DiamondGradient | DiamondGradient | `include/pagx/nodes/DiamondGradient.h` | Gradient | `center, radius` | diamond / 完整 bake / 常量 |
| ImagePattern | ImagePattern | `include/pagx/nodes/ImagePattern.h` | ColorSource | `image, tileModeX, tileModeY, filterMode, mipmapMode, matrix, scaleMode` | 独立轴、fit、sampling |
| ColorStop | ColorStop | `include/pagx/nodes/ColorStop.h` | Node | `offset, color` | ordered stops、空间和 alpha |
| Font | Font | `include/pagx/nodes/Font.h` | Node | `unitsPerEm, file, fileOriginal, glyphs, renderCache` | 字体资源与合法 cache |
| Glyph | Glyph | `include/pagx/nodes/Font.h` | Node | `path, image, offset, advance` | design-space glyph |
| Animation | Animation | `include/pagx/nodes/Animation.h` | Node | `duration, frameRate, loop, objects` | 选择、驱动和 Clock |
| AnimationObject | AnimationObject | `include/pagx/nodes/AnimationObject.h` | Node | `target, channels` | 目标 scope 与通道 merge |
| Channel | Channel | `include/pagx/nodes/Channel.h` | Node | `name` | typed 目标与求值 |
| StateMachine | StateMachine | `include/pagx/nodes/StateMachine.h` | Node | `inputs, regions` | 宿主边界 |
| StateRegion | StateRegion | `include/pagx/nodes/StateRegion.h` | Node | `name, initialState, states, transitions` | 并行 region 和初态 |
| State | State | `include/pagx/nodes/State.h` | Node | `name` | AnimationState 附属定义 |
| StateTransition | StateTransition | `include/pagx/nodes/StateTransition.h` | Node | `from, to, duration, frameRate, interpolation, bezierOut, bezierIn, enableEarlyExit, pauseOnExit, conditions` | 有序转场、事件和 mix |
| TransitionCondition | TransitionCondition | `include/pagx/nodes/TransitionCondition.h` | Node | `inputName, op, valueBool, valueNumber` | typed 条件 |
| StateMachineInput | StateMachineInput | `include/pagx/nodes/StateMachineInput.h` | Node | `name, type, defaultBool, defaultNumber` | persistent / trigger |
| Layer | Layer | `include/pagx/nodes/Layer.h` | Node, LayoutNode | `name, visible, alpha, blendMode, x, y, z, rotationX, rotationY, rotationZ, scaleX, scaleY, scaleZ, skewX, skewY, perspective, matrix, matrix3D, anchor, anchorZ, preserve3D, antiAlias, groupOpacity, passThroughBackground, scrollRect, hasScrollRect, clipToBounds, mask, maskType, composition, compositionFilePath, externalDoc, timelines, vmContext, contents, styles, filters, children, layout, gap, flex, padding, alignment, arrangement, includeInLayout, importDirective, scrollRectFromLayout` | 47 自有字段，完整 stage / layout / composite |
| DropShadowStyle | DropShadowStyle | `include/pagx/nodes/DropShadowStyle.h` | LayerStyle | `offsetX, offsetY, blurX, blurY, color, showBehindLayer, spread` | Below、contour 和输入 |
| InnerShadowStyle | InnerShadowStyle | `include/pagx/nodes/InnerShadowStyle.h` | LayerStyle | `offsetX, offsetY, blurX, blurY, color, spread` | Above 与 spread |
| BackgroundBlurStyle | BackgroundBlurStyle | `include/pagx/nodes/BackgroundBlurStyle.h` | LayerStyle | `blurX, blurY, tileMode` | backdrop 和 no-op |
| NoiseStyle | NoiseStyle | `include/pagx/nodes/NoiseStyle.h` | LayerStyle | `mode, size, density, seed, color, firstColor, secondColor, opacity` | 三 mode 活跃字段 |
| GlassStyle | GlassStyle | `include/pagx/nodes/GlassStyle.h` | LayerStyle | `refraction, depth, frost, dispersion, splay, lightAngle, lightIntensity` | own geometry、SDF / UDF、背景 |
| BlurFilter | BlurFilter | `include/pagx/nodes/BlurFilter.h` | LayerFilter | `blurX, blurY, tileMode` | 双轴采样 / region |
| DropShadowFilter | DropShadowFilter | `include/pagx/nodes/DropShadowFilter.h` | LayerFilter | `offsetX, offsetY, blurX, blurY, color, shadowOnly` | 有序 output |
| InnerShadowFilter | InnerShadowFilter | `include/pagx/nodes/InnerShadowFilter.h` | LayerFilter | `offsetX, offsetY, blurX, blurY, color, shadowOnly` | 内侧及有序 output |
| BlendFilter | BlendFilter | `include/pagx/nodes/BlendFilter.h` | LayerFilter | `color, blendMode` | 真 ColorFilter source / dest |
| ColorMatrixFilter | ColorMatrixFilter | `include/pagx/nodes/ColorMatrixFilter.h` | LayerFilter | `matrix` | 20 项 RGBA+bias |
| NoiseFilter | NoiseFilter | `include/pagx/nodes/NoiseFilter.h` | LayerFilter | `mode, size, density, seed, blendMode, color, firstColor, secondColor, opacity` | input phase / mode |
| Rectangle | Rectangle | `include/pagx/nodes/Rectangle.h` | Element, LayoutNode | `position, size, roundness, reversed` | 轮廓、原语、退化 |
| Ellipse | Ellipse | `include/pagx/nodes/Ellipse.h` | Element, LayoutNode | `position, size, reversed` | 起点、方向、描边 |
| Polystar | Polystar | `include/pagx/nodes/Polystar.h` | Element, LayoutNode | `position, type, pointCount, outerRadius, innerRadius, rotation, outerRoundness, innerRoundness, reversed` | 真实分数点及拓扑 |
| Path | Path | `include/pagx/nodes/Path.h` | Element, LayoutNode | `data, position, reversed` | 数据、scale、方向 |
| Text | Text | `include/pagx/nodes/Text.h` | Element, LayoutNode | `text, position, fontFamily, fontStyle, fontSize, letterSpacing, fauxBold, fauxItalic, textAnchor, glyphRuns, baseline, glyphData, textBounds, textScale` | authored / layout glyph、原文边界 |
| Fill | Fill | `include/pagx/nodes/Fill.h` | Element | `color, alpha, blendMode, fillRule, placement` | 实际捕获 Painter |
| Stroke | Stroke | `include/pagx/nodes/Stroke.h` | Element | `color, width, alpha, blendMode, cap, join, miterLimit, dashes, dashOffset, dashAdaptive, align, placement` | 轮廓、dash、align 和 fit |
| TrimPath | TrimPath | `include/pagx/nodes/TrimPath.h` | Element | `start, end, offset, type` | 真实 Separate / Continuous |
| RoundCorner | RoundCorner | `include/pagx/nodes/RoundCorner.h` | Element | `radius` | 最终 corner geometry |
| MergePath | MergePath | `include/pagx/nodes/MergePath.h` | Element | `mode` | Append / boolean、清 Painter |
| TextModifier | TextModifier | `include/pagx/nodes/TextModifier.h` | Element | `anchor, position, rotation, scale, skew, skewAxis, alpha, fillColor, strokeColor, strokeWidth, selectors` | signed transform 和最终 paint |
| TextPath | TextPath | `include/pagx/nodes/TextPath.h` | Element, LayoutNode | `path, baselineOrigin, baselineAngle, firstMargin, lastMargin, perpendicular, reversed, forceAlignment` | 共同 scope 沿线 glyph |
| TextBox | TextBox | `include/pagx/nodes/TextBox.h` | Group | `textAlign, paragraphAlign, writingMode, lineHeight, wordWrap, overflow` | 容器 / modifier 双模式 |
| Group | Group | `include/pagx/nodes/Group.h` | Element, LayoutNode | `anchor, position, rotation, scale, skew, skewAxis, alpha, elements, padding` | geometry / Painter 分离 |
| Repeater | Repeater | `include/pagx/nodes/Repeater.h` | Element | `copies, offset, order, anchor, position, rotation, scale, startAlpha, endAlpha` | 副本 / 重绑定 / alpha |
| RangeSelector | RangeSelector | `include/pagx/nodes/RangeSelector.h` | TextSelector | `start, end, offset, unit, shape, easeIn, easeOut, mode, weight, randomOrder, randomSeed` | glyph factor、稳定随机 |
| GlyphRun | GlyphRun | `include/pagx/nodes/GlyphRun.h` | Node | `font, fontSize, glyphs, x, y, xOffsets, positions, anchors, scales, rotations, skews, bounds` | 12 项、七数组和真实 glyph |
| ViewModel | ViewModel | `include/pagx/nodes/ViewModel.h` | Node | `properties` | schema、默认宿主边界 |
| ViewModelProperty | ViewModelProperty | `include/pagx/nodes/ViewModelProperty.h` | Node | `name, propertyType, dataConverter, viewModelRef, defaultNumber, minValue, maxValue, defaultString, defaultBoolean, defaultColor, defaultImage, enumOptions, defaultEnum` | 八类型、默认值和 nested scope |
| DataBind | DataBind | `include/pagx/nodes/DataBind.h` | Node | `source, target, channel, direction` | Once、持续、回写和 scope |
| DataConverter | DataConverter | `include/pagx/nodes/DataConverter.h` | Node | `converterType, params` | 内建 / 开放注册边界 |

### B. 逐字段运行语义与验收

下表按消费路径归组，继承字段依 A.1 补齐；正文定义算法，附录保留每类字段的有效语义和边界。

#### B.1 文档、布局、Layer 与资源

| 字段组 | 语义与直接验收 |
|---|---|
| Node.id | 身份、generated 避让、external 同名、双实例、Mask 后缀，全引用重写 |
| Node.customData / sourceLine；Layer.name | 保留或明确排除非视觉 metadata，根 / resource / bake 一致，转义、排序、sourceLine=-1；不能补从未保存的根身份 |
| Document.width / height / layers | 固定画布、顺序、有效空与非法尺寸分开，顶层 percent 和重叠换序 |
| Document.nodes / errors | nodes 是所有权不是舞台；errors 与可达性 preflight，不以有 SVG bytes 遮蔽严格错误 |
| Document._fontConfig / layoutApplied | 字体输入同源、合法重布局，不以流程状态证明每子轴已分配 |
| Document.nodeMap / nodeSet / liveScenes / layersByImageFilePath / layersByImageFilePathBuilt | 索引、归属、生命周期、缓存不输出；notifyChange 归属 doc，外部串行化 |
| LayoutNode.left / right / top / bottom / centerX / centerY | 普通位置 center→双边→起边→末边，尺寸双边优先；flow 另按源算法，非零 origin / padding / 冲突 |
| LayoutNode.percentWidth / percentHeight / width / height | percent 解析、双边→percent→author / preferred，primitive size 独立，Path / Text uniform scale |
| LayoutNode.preferredX / preferredY / preferredWidth / preferredHeight / layoutX / layoutY / layoutWidth / layoutHeight | 测量 / 布局产物，尺寸 ceil、位置 round；0≠NaN，render 只消费一次，先 bounds 后改及重布局 |
| Layer.visible | hidden owner 不绘制；mask 根按第 3.1 节有效性，不能 hidden+mask 漏 stage |
| Layer.alpha / groupOpacity / blendMode / passThroughBackground | 真实 offscreen / direct、背景隔离、两级 alpha 和 18 blend；半透明重叠逐像素 |
| Layer.x / y / z / rotationX / rotationY / rotationZ / scaleX / scaleY / scaleZ / skewX / skewY / perspective / matrix / matrix3D / anchor / anchorZ | 3D / 2D priority、matrix 保 z、anchor 后、layout 外，零 / 负 / singular 与常量 w / 透视 |
| Layer.preserve3D / antiAlias | effect / mask / scroll flatten；深度交叉及 AA=false 斜边 / clip，不凭 hint 判等价 |
| Layer.scrollRect / hasScrollRect / clipToBounds / scrollRectFromLayout | 视口、负 offset、作者优先和生成失效，首次 / 二次尺寸，不双裁剪 |
| Layer.mask / maskType | 三覆盖、相对实例空间、root 可见性 / alpha、composition / scroll / effects、stroke / 洞，外父 Mask 不额外画 |
| Layer.composition / contents / children | composition 有效优先，不双画；child / placement / foreground 保序 |
| Layer.compositionFilePath / externalDoc | 已供应 / 缺失、所属 doc、同名和递归、Font / Image / VM，不只根 nodes 扫资源 |
| Layer.styles / filters | Below / Above 和完整 ordered input，依 B.3 |
| Layer.layout / gap / flex / padding / alignment / arrangement / includeInLayout | 3×4×6 flow、0/1/多 child、explicit / percent / flex1:2；exclude flow 仍画，hidden include 可占位 |
| Layer.importDirective.source / format / content / resolvedFrom | source / inline resolve 前置、source+content 冲突、无扩展名+format、metadata，不 raw passthrough |
| Document / Composition.animations / viewModel / dataBinds；Layer.timelines / vmContext | 定义≠挂载，模板≠首 key≠默认绑定；两 vmContext、nested / unknown、按状态来源 |
| Composition.width / height / layers | intrinsic / 内部约束，模板100 / slot200 不自动拉伸或 clip；双父空间、right/bottom 和 Mask |
| Image.data / filePath / runtimeImage | bytes / dataURI / 路径 / 宿主 image，各消费者链，四格式、GPU-only、missing / invalid，禁止猜网络 |
| Font.unitsPerEm / file / fileOriginal / glyphs / renderCache | design scale、源路径、实际子集和 cache；empty / blank / null / mixed、6400 PUA 边界、external、合法冷热，不热改 glyphs |
| Glyph.path / image / offset / advance | vector / bitmap、design offset / advance，blank 可有 advance；path+image、GID0 / 越界、类型和 WOFF2 量化 |
| PathData._verbs / _points / _cachedBounds / _boundsDirty | 每 verb 点数、多 contour、全控制点 bounds 与 coverage 分离，大数小差 / shared / 先 bounds 后 transform |

#### B.2 几何、Painter、文字与颜色

| 字段组 | 语义与直接验收 |
|---|---|
| Group.anchor / position / rotation / scale / skew / skewAxis / alpha / elements / padding | geometry 上行 final matrix、alpha 仅内部 Painter；padding 不自动 clip，capture / final 和内外 paint 分离 |
| Rectangle.position / size / roundness / reversed | 中心、resolved size、源圆角 / 起点 / 方向；position 默认 NaN 由布局解析，不当非法数值；零 / 负轴微轮廓、厚 stroke / Trim / dash |
| Ellipse.position / size / reversed | 顶部起点、测长 / dash 方向，圆 / 非圆 / 零轴、constraint、内外 stroke / cap |
| Path.data / position / reversed | uniform layout scale、data origin、Painter 空间 stroke，Q/C fit / coverage、空 / shared |
| Polystar.position / type / pointCount / outerRadius / innerRadius / rotation / outerRoundness / innerRoundness / reversed | Polygon floor / Star 分数点，两 type、少点 / 整数 / 分数、半径 / round / layout / 方向 |
| Fill.color / alpha / blendMode / fillRule / placement | 捕获 Painter、null 黑；多 Fill、两 placement / rule、18 blend、后 modifier；missing pattern 不黑占位 |
| Stroke.color / width / alpha / blendMode / cap / join / miterLimit / dashes / dashOffset / dashAdaptive / align / placement | width<=0 无 Painter，dash 复制 / cap 简化、倍宽 clip、原 fit；open / 洞 / glyph / 多 paint / scale |
| TrimPath.start / end / offset / type | start/end 归一、offset 度、Separate / Continuous 真范围，空 / 零长 / reversed range、Text / Group / Repeater / 后捕获 |
| RoundCorner.radius | <=0 no-op，存活 geometry 含 Text→Shape；open 端、已圆角及 Trim / Merge 顺序 |
| MergePath.mode | final matrix Append / boolean、清 geometry / Painter；五 mode / 方向 / 非交换序，Merge 后无 Painter 不画 |
| Repeater.copies / offset / order / anchor / position / rotation / scale / startAlpha / endAlpha | ceil、progress=i+offset、scale 幂、末 fractional alpha、重绑定；两 order、0/负/分数、整数负幂、连续 Repeater |
| Text.text / position / fontFamily / fontStyle / fontSize / letterSpacing / textAnchor / baseline | Unicode / shaping / baseline，layout / authored glyph 优先；space / tab / 空行 / CJK / BiDi、两 baseline / 三 anchor |
| Text.fauxBold / fauxItalic | 真 face≠合成样式；四 faux×真实 style，outline / advance / bounds / Mask，各文字出口 |
| Text.glyphRuns / glyphData / textBounds / textScale | authored 与 layoutRuns、派生 bounds / scale，无 embed Fidelity 仍用实际 glyph；重布局 / constraint / valid empty |
| GlyphRun.font / fontSize / glyphs / x / y / bounds | 多 Font / size；GID0 / 越界 / blank；首 run 的 bounds 通常表示整个 Text 的 linebox，非首 bounds 另测；linebox / constraint scale，不首 font 覆全 |
| GlyphRun.xOffsets / positions | positions 优先再加 offset，缺项用源 cursor；七数组 empty / short / full / extra 和后续 advance |
| GlyphRun.anchors / scales / rotations / skews | advance center / pivot、glyph 原点组合；非零 run origin、负 scale、vector offset，bitmap / vector 顺序 |
| TextBox.textAlign / paragraphAlign / writingMode / lineHeight / wordWrap / overflow | 双模式 / logical axes、resolved 优先、Hidden 行列；非 Text / foreground / glyph-only，有效空不重画 |
| TextPath.path / baselineOrigin / baselineAngle / firstMargin / lastMargin / perpendicular / reversed / forceAlignment | 第 3.5 节全部公式和 TP 参考，第一 contour、normal 尾无贡献、force 符号、layout 单位 |
| TextModifier.anchor / position / rotation / scale / skew / skewAxis / alpha | scope glyph index，signed transform / abs alpha，scale=1+(scale-1)*f，modifier 序与捕获后更新 |
| TextModifier.fillColor / strokeColor / strokeWidth / selectors | optional unset≠0、累积覆盖和独立 strokeWidthFactor，排他 Base / Overlay，不复活 Painter |
| RangeSelector.start / end / offset / unit / shape / easeIn / easeOut / mode / weight / randomOrder / randomSeed | 实际 glyph 数、Index 归一再 offset、Triangle ease、首 mode、uint16 seed / 同源 shuffle；连字 / combining / RTL |
| SolidColor.color | RGBA / ColorSpace，P3 不当 SRGB；转换 / 量化、三 alpha、blend 底色 |
| Gradient.matrix / colorStops / fitsToGeometry | Painter 空间和消费者 fit，默认 / 单 / 重复 / 乱序 / missing ends、mixed space / premultiply；shape 全控制点、glyph tight |
| LinearGradient.startPoint / endPoint | 相等 / 近端首色、正常和阈值两侧、default stops、matrix / fit |
| RadialGradient.center / radius | 非圆 fit、近零末色、单 stop 自身色、负无效；不新增 focus |
| ConicGradient.center / startAngle / endAngle | 正 / 反 / 部分 sweep、近等首色、单 stop、matrix / fit / Mask，非退化不用 radial 冒充 |
| DiamondGradient.center / radius | 四角 / 空间、近零末色 / 负无效、matrix / fit / Mask，损失径向近似仅 BestEffort |
| ImagePattern.image / matrix / scaleMode | 变换后 imageRect / fit，四 fit×rotation / skew / 负 scale，所有 tile 同规则 |
| ImagePattern.tileModeX / tileModeY / filterMode / mipmapMode | 16 独立轴×6 sampling，放大 / 缩小 / 高频 / alpha 边，原生 / bake 同源 |
| ColorStop.offset / color | 规范化、有序位置、各颜色空间 / alpha，重复 / 边界 / 乱序和内部透明渐变 |

#### B.3 全部 effect 字段

Style 继承 LayerStyle，filter 不继承 style blend / exclude；inactive、no-op、invalid 和无等价表示分开。

| 字段组 | 语义与直接验收 |
|---|---|
| LayerStyle.blendMode / excludeChildEffects | 18 blend×exclude，own / child-only / 子 effects，content / contour / geometry 三输入，不统一 SourceAlpha |
| BlurFilter.blurX / blurY / tileMode | 双轴、contentScale、默认 Decal，四 tile、单 / 双 / 零、巨大 halo / 连续 blur |
| DropShadowFilter.offsetX / offsetY / blurX / blurY / color / shadowOnly | 上一步完整输入 / output、±offset、异向 blur、两 Only、半透明 / P3、Blur↔Shadow / 后 Matrix / Noise |
| InnerShadowFilter.offsetX / offsetY / blurX / blurY / color / shadowOnly | 当前输入内侧 / 洞 / alpha 边、Only、与 Drop 换序；没有 spread 或 style blend |
| ColorMatrixFilter.matrix | 20 one-hot / bias、RGBA 换、alpha bias / 透明黑 / nonfinite、前后非交换链和 region |
| BlendFilter.color / blendMode | 真常量 source / pixel dest 和 alpha；18×source/dest 0/0.5/1、非交换颜色 / P3 / 洞，Plus 不 Normal |
| NoiseFilter.mode / size / density / seed / blendMode | 三 mode、1/(size*scale)、center phase / 上游 offset、density0 返回 input；阈值 / seed / 前 blur 后不漂和 18 blend |
| NoiseFilter.color / firstColor / secondColor / opacity | Mono color、Duo 两色、Multi opacity，inactive 扰动无贡献；Duo SrcOver 非 screen、alpha0 和 Mask |
| DropShadowStyle.offsetX / offsetY / blurX / blurY / color / showBehindLayer / spread | Below；behind=false 剔 contour 内 shadow；源 spread / bounds、±/塌陷、不规则 / Text / child-only / align / exclude |
| InnerShadowStyle.offsetX / offsetY / blurX / blurY / color / spread | Above、反向 spread / 塌陷可整块，无 Only / behind；洞、Noise 顺序、foreground / 后 filters |
| BackgroundBlurStyle.blurX / blurY / tileMode | 真实 backdrop、默认 Mirror、双零 no-op，源 onDraw Src；四 tile、Mask / scroll、半透明背景和 prefix 消费 |
| NoiseStyle.mode / size / density / seed / color / firstColor / secondColor / opacity | Above、density0 不画，Duo dark 后 bright 各 style blend；center phase、同位置双 Style、Inner 顺序 / exclude / P3 / 后 filters |
| GlassStyle.refraction / depth / frost / dispersion / splay / lightAngle / lightIntensity | 默认 80/20/5/50/0/45/80、frost0 sigma 下限、own geometry / SDF-UDF / 背景 / 光照；alpha0 geometry、bitmap 孔、child-only / scale / blend / exclude |

#### B.4 时间、宿主与 converter 全字段

| 字段组 | 语义与直接验收 |
|---|---|
| Animation.duration / frameRate / loop / objects | 三 loop、时间合法性、首末保持、空 Channel T{}；模板不 apply 首 key |
| AnimationObject.target / channels；Channel.name / TypedChannel.keyframes | binding scope、八 TypedChannel，unknown / external / 跨域和实际 typed apply；ImageRef≠PAGImage |
| Keyframe.time / value / interpolation / bezierOut / bezierIn；AnimationTimeline.animationId / playing / evaluationOffset；StateMachineTimeline.stateMachineId | 左 interpolation、当前 out / 下一 in；playing 只 advance、offset phase，四插值 / 同 ID pause / duplicate 边界 |
| StateMachine.inputs / regions | 并行 region / 共享输入，根 / Composition / external 定义和有效宿主范围 |
| StateRegion.name / initialState / states / transitions；State.name / AnimationState.animationId | name 初态、未命中可首 state、空 animation 空状态；模板不 initial apply |
| StateTransition.from / to / duration / frameRate / interpolation / bezierOut / bezierIn / enableEarlyExit / pauseOnExit / conditions | any 优先、条件 AND、zero 可即时、new-over-old mix；无 exitTime，advance(0) 不假定 no-op |
| TransitionCondition.inputName / op / valueBool / valueNumber；StateMachineInput.name / type / defaultBool / defaultNumber | 活跃 typed 默认，Bool 仅 Equal / NotEqual、Number 六比较 op、Trigger 事件；persistent≠Trigger，inactive 扰动 |
| ViewModel.properties | schema 非 values，empty / multi / nested cycle，metadata 与宿主影响分开 |
| ViewModelProperty.name / propertyType / dataConverter / viewModelRef | 八 type、nested scope、全 referenceInstance 链后 bind，父 slot / Composition 共用 VM，open slot 回填、跨层 source |
| ViewModelProperty.defaultNumber / defaultString / defaultBoolean / defaultColor / defaultImage / defaultEnum | 活跃默认可改 alpha / text / visible / color / image / enum；null image 清空，inactive、Once / reshape；模板排除 |
| ViewModelProperty.minValue / maxValue / enumOptions | 范围 metadata，setter 不自动 clamp；enum index 非 string，越界和 converter 后 type |
| DataBind.source / target / channel / direction | ToTarget / TwoWay dirty、Once、ToSource 回写、matrix / 3D 绑定拒绝；一源多目标、syncBack→update、nested / shared |
| DataConverter.converterType / params | 开放注册、四内建、unknown passthrough；mismatch / nonfinite / 输出额度，不擅执行无界回调 |

| converter | 全内建参数 / 默认 | 正反语义 |
|---|---|---|
| secondsToFrames | `frameRate=30` | 秒×fps / 帧÷fps，解析 0 回退 30，float mismatch passthrough，非法 / 非有限边界 |
| priceFormat | `prefix="", suffix="", decimals=0` | float / int→string；去前后缀解析 float，转义 / 负数 / precision 额度 |
| rangeMapper | `inputMin=0, inputMax=1, outputMin=0, outputMax=100` | 正反线性不 clamp，zero 区间取对应 min，范围外 / 反向 |
| degsToRads | 无 | float 度 / 弧互转，mismatch passthrough |

AnyStateName="any" 是保留字符串；converterType / params 是开放集，不能标为闭合 enum 穷举。开放历史为 U，TemplateStatic 不初始化这些定义。

### C. 完整 enum（40 类 / 155 值）

NodeType 另见 A.3；映射字符串存在不代表视觉等价。

| 枚举 | 完整值 | 直接验收 |
|---|---|---|
| LayoutMode | `None, Horizontal, Vertical` | 0/1/多 child、intrinsic / explicit / flex |
| Alignment | `Start, Center, End, Stretch` | 交叉轴 explicit / percent / unset |
| Arrangement | `Start, Center, End, SpaceBetween, SpaceEvenly, SpaceAround` | 剩余空间 / gap / 单 child |
| MaskType | `Alpha, Luminance, Contour` | root visible / alpha、stroke / 洞 / 跨父 |
| BlendMode | `Normal, Multiply, Screen, Overlay, Darken, Lighten, ColorDodge, ColorBurn, HardLight, SoftLight, Difference, Exclusion, Hue, Saturation, Color, Luminosity, PlusLighter, PlusDarker` | Layer / Painter / Filter / Style 真实 source / dest alpha |
| FillRule | `Winding, EvenOdd` | contour 方向 / boolean / clip-rule |
| LayerPlacement | `Background, Foreground` | children / composition / style / TextBox |
| LineCap | `Butt, Round, Square` | open / zero segment / dash |
| LineJoin | `Miter, Round, Bevel` | miter 临界 / 厚 stroke |
| StrokeAlign | `Center, Inside, Outside` | primitive / path / glyph / 洞 / dash |
| PolystarType | `Polygon, Star` | floor / 分数点 / radius / round |
| TrimType | `Separate, Continuous` | 源测长 / 多 contour / scope |
| MergePathMode | `Append, Union, Intersect, Xor, Difference` | 清 Painter、Append 子路径、非交换序 |
| RepeaterOrder | `BelowOriginal, AboveOriginal` | 重叠和 copy alpha |
| PathVerb | `Move, Line, Quad, Cubic, Close` | 点数 1/1/2/3/0，多 contour / 精度 |
| TextAlign | `Start, Center, End, Justify` | CJK / tab / space / 末行 / logical axis |
| ParagraphAlign | `Near, Middle, Far` | 两 writing axes / padding / resolved |
| WritingMode | `Horizontal, Vertical` | CJK / Latin / 标点 / BiDi |
| Overflow | `Visible, Hidden` | none / some / all lines 丢弃 |
| TextAnchor | `Start, Center, End` | standalone / TextBox / RTL |
| TextBaseline | `LineBox, Alphabetic` | 同 position 两 baseline |
| SelectorUnit | `Index, Percentage` | 归一和 offset |
| SelectorShape | `Square, RampUp, RampDown, Triangle, Round, Smooth` | 各 shape 活跃 ease |
| SelectorMode | `Add, Subtract, Intersect, Min, Max, Difference` | 首 selector、双 selector 顺序 |
| ColorSpace | `SRGB, DisplayP3` | single / mixed / alpha / 空间渐变 |
| TileMode | `Clamp, Repeat, Mirror, Decal` | image16axis、blur / backdrop4 |
| FilterMode | `Nearest, Linear` | 放大 / 旋转 / alpha 边 |
| MipmapMode | `None, Nearest, Linear` | 缩小高频、六 sampling |
| ScaleMode | `None, Stretch, LetterBox, Zoom` | matrix 后 fit、各 tile 同源 |
| NoiseMode | `Mono, Duo, Multi` | color / 两色 / opacity 活跃和 inactive |
| LoopMode | `Once, Loop, PingPong` | content clock / 接缝 / 初态 |
| TimelineType | `Animation, StateMachine` | 定义 / 挂载 / pause / nested |
| KeyframeInterpolationType | `None, Linear, Bezier, Hold` | 连续 / 离散 / 镜像 / 裁剪 |
| ChannelValueType | `Float, Bool, Int, String, ImageRef, Color, Matrix, PAGImage, Matrix3D` | 九 alternative，PAGImage 非 TypedChannel |
| StateType | `Animation` | AnimationState / 空 state |
| StateMachineInputType | `Bool, Number, Trigger` | persistent default / event |
| TransitionConditionOp | `Equal, NotEqual, LessThan, LessThanOrEqual, GreaterThan, GreaterThanOrEqual, Trigger` | typed 合法子集 / AND / any |
| ViewModelPropertyType | `Number, String, Boolean, Color, Image, ViewModel, Enum, Trigger` | 八 type / 默认 / 资源 |
| DataBindDirection | `ToTarget, ToSource, TwoWay, Once` | 初始化 / 回写 / Once |
| ChannelFlags | `None, Animatable, RequiresLayout` | flags 正交；未反射仍可静态有效 |

### D. 组合矩阵

逐字段测试不能替代下列交互；正例、无贡献和拒绝均检测源实际行为。

#### D.1 静态组合（24 项）

| ID | 必测交互 | 检测 |
|---|---|---|
| C01 | LayoutNode 派生×约束 / percent / explicit / intrinsic×padding×合法冷热 / 重布局 | position / size / scale 一次，0≠NaN |
| C02 | Layer matrix3D / matrix / components×anchor×layout×scroll | priority、保 z、flatten、全部分量 |
| C03 | 双 Composition slot×跨父 Mask×external 同名×ID | 实例、相对空间、引用和 ID |
| C04 | owner / mask root / 后代 visible×alpha×三 Mask×scroll / effect / composition | hidden root 不应用 mask，Contour alpha / stroke / 洞同源 |
| C05 | Group 上行 geometry×内外 Painter×scale / skew×gradient / pattern / Stroke | captured inner / final、paint / width / fit |
| C06 | geometry→Painter→modifier→Painter×Group / Text / Repeater / Merge | 生命周期、引用更新、清除和重绑定 |
| C07 | 两级 groupOpacity×18 blend×filter / pixel mask / 背景隔离 | direct / offscreen、半透明重叠 |
| C08 | Below / Above 作者序×children×foreground×后 filter | bucket / 来源不重排 |
| C09 | Blur / Drop / Inner / Matrix / Blend / Noise 链×Only×outputOffset | 前 output→后 input、bounds / 非交换序 |
| C10 | excludeChildEffects×own / child-only×child effects×spread / behind | 三输入、实际 spread |
| C11 | Glass / backdrop×alpha0 own / bitmap 孔 / SDF-UDF×祖先 foreground×bake | halo / coverage、闭合消费、不叠回背景 |
| C12 | layout / authored runs×多 Font / size×短数组×faux / anchor | Font / GID / advance / bounds / paint |
| C13 | TextBox 双模式×Group / Painter / foreground×resolved×overflow | 非 Text / glyph-only / 有效空 |
| C14 | TextPath normal / force×open / closed×margin×Selector / Modifier 序 | 最终 anchor / matrix / paint |
| C15 | 2unit×6shape×6mode×连字 / RTL / 多 Text×seed / weight | glyph factor、首 selector、shuffle |
| C16 | primitive / path / glyph×cap / join / align×dash / reversed / 退化 / fit | 原轮廓、Stroke、起点和 bounds |
| C17 | 四 gradient×空 / 单 / 重复 / 边界 stops×matrix / fit×space / alpha | 默认 / 退化 / premultiply |
| C18 | data / dataURI / file / runtimeImage×四格式×16tile×4fit×6sampling | 链、解码、纹理和额度 |
| C19 | vector / bitmap 交错×overlap×scope / Painter alpha×失败 | 顺序、opacity、missing≠blank |
| C20 | template / host-init / snapshot×VM 八 type×四 direction×converter×共享 / open slot | TemplateStatic 排除；已有 VM 身份 / 两阶段 bind；独立来源不冒充 |
| C21 | SVG→PPT→SVG / 重复导出×shared Fill / PathData / Font×合法 cache | 源输入 / nodes / metadata / ID 稳定 |
| C22 | 三 staticPolicy×两 textMode×动画策略×bake 失败 | 正交、Strict 不冻、VectorOnly 无新增 patch |
| C23 | 深引用 / cycle×乘性 Repeater×glyph / points / pixels / bytes | 分配前 checked、确定失败、NaN sentinel |
| C24 | source SVG→PAGX 与 PAGX→SVG×未保存参数 | import / export 损失分离，不抵消同错 |

#### D.2 动态组合（22 项）

| ID | 必测交互 | 检测 / 分类 |
|---|---|---|
| A01 | Default / Named / All×首 SM / unknown×无根仅 Composition | 不暗跳、定义≠激活 |
| A02 | 双 slot×external 同名×contains×普通 Layer timeline | contextDoc / 独立 binding，不误激活 |
| A03 | 同 slot 同 ID 多 driver×任一 paused×兄弟 slot | 共享 advance 禁止、全部 apply、兄弟独立 |
| A04 | 三 loop×正负 offset / paused×fps×D / 2D / 第二周期 | content≠progress，唯一周期 / 初态 |
| A05 | 静态 masked pose×同 Animation 跨 Object×跨 Animation matrix / component / mix | merge 后 filter、z / anchor 例外、ordered pose |
| A06 | scalar full turns×Matrix shortestArc×anchor / skewAxis / 负零 scale | 全圈、连续角、singular 不 inverse |
| A07 | 多 easing×scope / Painter / color / glyph alpha×零起点×groupOpacity | 完整乘积 / 合成、N 或 CertifiedG |
| A08 | 跨 duration / 空 / 单 / duplicate key×单帧 / D1 / D0 | t0=50、T{}≠无 channel、真实边界 |
| A09 | 四插值×float / Color overshoot×镜像 | 无 epsilon、clamp 分歧和裁剪 |
| A10 | XML int / float / string / enum / ImageRef×writer | schema→evaluate→actual apply，非法 U |
| A11 | shared color / gradient / stop×实例 / Clock×dynamic fit / space / alpha | fanout、defs、全区间退化 / bounds |
| A12 | blur / shadow / behind / Only / spread×有序链×region / offset | 完整来源 / halo / 非线性表达 |
| A13 | Noise 活跃 / inactive / density0×backdrop / Glass×动态背景 | 无贡献≠B，MB 禁用拒绝 |
| A14 | 动态 Rect / Ellipse / Polystar×静态 Trim / Round / Merge×Painter | provenance、最终形变 / topology / lifecycle |
| A15 | Path pointN×renderScale×verb / index / overflow×fit / dash | 原始点→完整 geometry，非法 U |
| A16 | Repeater copies / offset / 幂 / alpha×order×外 Painter | 有限结构、完整表达式、真实分数 ramp |
| A17 | Text 九 channel×字体×TextBox / overflow×glyph 数切换 | 一次 flush / reshape、空 / 失败分开 |
| A18 | Selector 六×Modifier 十三×TextPath×Base / Overlay | index / factor / matrix / paint / topology |
| A19 | Mask / Contour / TextBox / WOFF2 / path / bitmap×祖先 / 实例动画 | 实际宿主、共用上下文、coverage / alpha |
| A20 | 多 Clock×组合依赖×有界分解 / 有限 window / repeat | 可证 N/G 保留；真正 B / 未知 U 拒绝 |
| A21 | 有限事件 / Once / 初态 / 资源×3D / conic / diamond / noise / backdrop / fallback×policy | MB 禁用，VectorOnly 不隐式改策略，不生成帧序列 |
| A22 | 175 分类×实际 output×policy×额度 / 写失败 | descriptor / 发射一致、Strict 不冻、旧 bytes 保留 |

### E. 专项验收目录

#### E.1 静态（46 项）

| ID | 方案要求 | 直接验收 |
|---|---|---|
| ST1 | 全局 ID / 实例引用正确 | 作者 grad0、双实例内部同名、Mask 后缀 / external 碰撞 |
| ST2 | Mask 完整相对空间 | 祖先平移 / 旋转 / scroll、子 Mask、双实例 |
| ST3 | 有效 Alpha / Luminance Mask 完整 prepare | root alpha0/0.5、composition、filters / scroll / TextPath、真实彩色 Luma |
| ST4 | Contour 真实覆盖及后代过滤 | stroke 环 / evenodd 洞 / hidden child，Mask 不额外 stage 绘制 |
| ST5 | Layer 整体 / 逐项 alpha 同源 | 两级 groupOpacity=false 重叠、filter / blend / pixel mask / 隔离 |
| ST6 | effect region、顺序和 output 闭合 | 小 bbox 大 blur / offset、非交换链、style 后 filter、Mask scale |
| ST7 | spread / Glass / backdrop 完整上下文 | ±spread / tile / noise、半透明 Glass / ancestor foreground，非孤立 PNG |
| ST8 | TextBox 全 geometry / Painter / run | glyph-only、Rect、多 Painter、transform / alpha、foreground 一次 |
| ST9 | WOFF2 和 glyph placement 正确 | 双 Font、无 positions / offsets、advance、anchor / rotate / scale / skew / vector offset |
| ST10 | glyph / bitmap alphaFactors 完整 | 真实 PNG / WebP glyph、scope / Painter alpha、缺资源失败 |
| ST11 | 原轮廓 Stroke / dash / direction | 厚非圆 ellipse、open / closed / glyph 内外 align、adaptive / cap / reversed / 原 fit |
| ST12 | 共享 modifier 语义与 PPT 边界 | Append overlap Stroke、Group 外 Trim / Merge、Repeater 幂、shared Fill 不污染 |
| ST13 | 默认 stops、零轴 fit、Painter 空间 | 黑白默认、geometry 外部 user-space Painter、退化 bounds |
| ST14 | 图片格式和全 tile / fit | 真实 JPEG / WebP / GIF、Repeat / Decal、Mirror+LetterBox、rotate / 负 scale |
| ST15 | 消费者资源优先链 | dataURI、红 data / 蓝 runtime、missing、GPU-only，不泄本机路径 |
| ST16 | owned 产物与乘性额度 | 重复 SVG→PPT→SVG、源 Fill / nodes / PathData、deep / copies / pixels |
| ST17 | antiAlias 保真 | AA=false 斜边 / rotation / clip、固定 scale，不只 hint |
| ST18 | 真实 face 与 faux 完整 | style×四 faux、outline / advance / bounds / Mask，各文字出口 |
| ST19 | 六 sampling 原生 / bake 同源 | 16tile×放缩 / 旋转高频和透明边缘 |
| ST20 | Selector factor / shuffle 同源 | Index offset、六 shape / mode、首 selector、glyph 数 / seed |
| ST21 | 累积 override、排他 Base / Overlay | 第 3.4 节公式 / RGBA、gradient / pattern / blend / Stroke、多 Painter、后 modifier |
| ST22 | TextPath 全字段 / scope / 单位 | 第 3.5 节完整坐标参考、曲线 / 尖角、共同 M、多 Text / Font |
| ST23 | Merge 清旧 Painter | Rect→Fill→Rect→Merge→Stroke、Merge 无 Painter、Text→Shape |
| ST24 | Repeater 源顺序 / 幂 / 重绑定 | 重叠不同 alpha、Below / Above、负底分数幂和有效空 |
| ST25 | 空间渐变 / premultiply | 透明红蓝内部、P3 / mixed，不用时间 LerpColor |
| ST26 | 源退化谓词与常量 | linear / conic 近等首色、radial / diamond 近零末色、单 stop / 阈值 / 无效 |
| ST27 | primitive 微轮廓与奇异几何分开 | 零 / 负轴 Stroke / cap / dash / Trim，Fill 独立 |
| ST28 | 继承尺寸和逐轴 0 / NaN | 第 3.3.1 节 250×170→230×150、percent / author / 空子盒，SVG / PPT / TextHolder 同源 |
| ST29 | 有效空不重画原文 | all / some / none Hidden 行、空文本、missing metadata 区分 |
| ST30 | Native 空白 / BiDi / justify | space / tab / CJK / RTL 数字 / rich text，text / tspan 无格式化可见空白 |
| ST31 | vector / bitmap 遮挡顺序 | 先 bitmap 后 vector 真实重叠，多 Font / run |
| ST32 | 全声明分类 | A.1 / A.3 / C 逐名称 / 继承，private 输入 / derived / None 不漏 |
| ST33 | hidden owner 和 Mask 准入分开 | hidden owner 不画；hidden mask root 不应用覆盖，不漏 stage |
| ST34 | composition 优先级 | composition / contents 相交颜色不双画，children / placement 保序 |
| ST35 | 生成 scroll 失效 | width100→200、explicit scroll 优先、再次布局 |
| ST36 | 有效 FontConfig 同源 | doc-only 字体、首次 layout 后 export、Native / bake / TextHolder |
| ST37 | external 资源闭合 | embed / bitmap / nested Font / Image、未供应失败、SDK / CLI 同前置 |
| ST38 | Noise no-op / phase / input | 三 mode、density0 input、无效 size、上游 offset / Duo 分次合成 |
| ST39 | Style 继承字段与输入 bucket | behind / exclude / blend、Below / Above 顺序、spread contour 塌陷 |
| ST40 | 真 BlendFilter alpha 语义 | 18 mode×source / dest alpha / 洞，Plus 不 Normal，不加错误 clip |
| ST41 | TemplateStatic 与宿主来源分开 | 关闭动画不初始化默认 VM / Once，bake / reference 同源 |
| ST42 | 精度和三类 bounds | 大数小差、Q/C 远控制点、LetterBox fit，layout / fit / coverage 分开 |
| ST43 | modifier 必要求值与 policy | 无关闭效果开关，Polystar / Group / Text / Mask 静动同源 |
| ST44 | 合法 Font / cache 生命周期 | cold / warm、新对象 / 既定清理、失败 cache、源 cache 不写回 |
| ST45 | 捕获前后 singular | 零 scale / 恢复、Fill / Stroke / Mask，null geometry 不 inverse |
| ST46 | 文件事务真实失败 | owned exclusive temp、write / flush / close / rename 注入、旧 bytes、并发归属 |

#### E.2 动效（18 项）

| ID | 方案要求 | 直接验收 |
|---|---|---|
| F1 | 根选择及实际 nested 激活 | 无 Layer driver 的根、无根仅 Composition，不提前返回 |
| F2 | slot / external / contains | 不同 phase / playing 的双 slot、同名外部目标、不按 pointer 去重 |
| F3 | PingPong 唯一 2D 周期 | transform / color / visibility 同周期及镜像，不重复倍乘 |
| F4 | offset / paused 初态真实 | delay 前、正负 offset、Loop 原点折回，不仅 begin |
| F5 | identity pose 下 position override | 默认 Group position.x 0→100，中点 50 |
| F6 | scalar full turns / Matrix shortestArc | 0→360 / 720，Matrix170→190 中点180，多分量组合 |
| F7 | 插值和首尾真求值 | width100 Hold→200 中点100、15/45 key duration60、不同 easing 内部 |
| F8 | 最终全部 alphaFactors | 零起淡入、0.5³=0.125、3+因子不同 easing、Base / Overlay |
| F9 | 动画不改静态合成规则 | groupOpacity=false、alpha0.5、仅 matrix 动，重叠仍逐项 |
| F10 | 所有实际宿主承载轨道 | Mask / Contour / Native TextBox / 祖先，defs 空间与实例 |
| F11 | modifier / bake 依赖闭合 | 内 Group / Rect / Fill 动态不单 PNG 冻，替换 geometry 保来源 |
| F12 | CLI 与 SDK 损失 / 失败一致 | stderr、Strict 非零、无部分成功文件，不遮蔽诊断 |
| F13 | typed parsing→actual writer | int / float / enum / ImageRef、forward / external、Path index / overflow，源 resolve 或 U |
| F14 | 三层 priority / ordered mix | 静态 masked、同 Animation 跨 Object、跨 Animation pose / decompose，z / anchor 例外 |
| F15 | key 边界 / 空 / overshoot | t0=50、空≠无、单 / 单帧 / D1 / D0 / duplicate、float / Color clamp，无 epsilon |
| F16 | ordinal 与 pause scope 分开 | 同 slot 同 ID 任一 paused 禁 advance 但全 apply，兄弟独立 |
| F17 | 通道、descriptor 和真实 output 一致 | 30/175、point / image 表外、source / stop / d / Text 依赖，实际正例 / 拒绝双向校验 |
| F18 | 多 Clock 与 B/U 有限性边界 | 可分解 N/G 不全拒；真正复杂合成 MB 禁用，开放历史 U，额度拒绝无冻结 |
