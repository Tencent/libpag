# PAGX → SVG 方案实施后的目标架构

本文解释[开发方案](pagx-svg-export-development-plan.md)完整实施后的对象关系和代码逻辑；配套[HTML 类图](pagx-svg-export-architecture.html)可离线打开。**这是目标架构，不是当前实现完成情况。** 现有类型名称用于说明最终职责，图中的成员与接口只展示关键契约，不是逐字复制的 C++ 声明。

核心变化只有一个：**先由 PAGX runtime 和 tgfx 求出真实最终绘制，再把它转换为 SVG；静态与动效不再各自解释一遍作者节点。**

## 1. 五层职责

| 层 | 主要类型或模块 | 输入 → 输出 | 不负责什么 |
|---|---|---|---|
| 模板与输入 | `PAGXDocument`、`SVGExportOptions`、channel schema、`ResourceResult` | 作者节点、供应资源、选项 → 已验证输入 | 不保存实例实时播放值 |
| 会话与求值 | `SVGExportSession`、`SVGExportInstance`、`LayerBuilder`、`RuntimeBinding`、AnimationEvaluator、`TextHolder` | 模板与实例驱动 → 私有 runtime actors | 不生成 SVG 标签，不初始化未授权宿主历史 |
| 源绘制准备 | tgfx `VectorLayer`、`VectorContext`、`Painter`、`Geometry` | 完整 element 序列 → owned `VectorDrawOp` | 不推断 SVG 表示，也不读取下一帧状态 |
| 表示与编译 | `SVGAnimationPlan`、`SVGPreparedEmitter`、`SVGTrackCompiler`、`SVGAnimationWriter` | 最终 draw、依赖、表达式 → SVG 叶子与已编译轨道 | 不复刻另一套 modifier、布局或时间语义 |
| 输出与事务 | `SVGWriter`、`XMLBuilder`、`SVGExporter`、`SVGExportBudget` | 叶子、defs、轨道、合成范围 → 验证后的 XML / 文件 | 不在失败时输出部分成功结果 |

`SVGWriter`是导出内部的编排对象，不是新公开 API。AnimationEvaluator、图像工具和 RasterUtils 是函数模块，不应为了画类图再包装成无必要的新类。

## 2. 核心类图

```mermaid
classDiagram
  class PAGXDocument
  class SVGExportOptions
  class SVGExporter {
    ToSVG()
    ToFile()
  }
  class SVGExportSession {
    Make()
    PrepareFrame(timeUs)
  }
  class SVGAnimationPlan {
    instance scoped ordered bindings
    dependency closure
  }
  class SVGExportBudget {
    consume(kind, amount)
    failure state
  }
  class SVGFrameSnapshot {
    elapsedUs
    instances
    layers
  }
  class SVGExportInstance {
    instancePath
    contextDoc
    actors
    drivers
  }
  class SVGInstanceLayerSnapshot {
    layerPath
    composite attributes
    draws
  }
  class LayerBuildResult
  class RuntimeBinding
  class RuntimeTarget
  class SVGPreparedEmitter {
    Emit(draw)
    emittedLeaves()
  }
  class SVGPreparedLeaf {
    id
    draw run paint identity
  }
  class SVGTrackCompiler {
    Compile()
    CompileLinear()
  }
  class SVGNumericTrackEvaluator {
    <<interface>>
    evaluate()
    residualBound()
  }
  class SVGCompiledTrack
  class SVGCompiledNumericTrack
  class SVGAnimationWriter
  class SVGWriter
  class XMLBuilder
  class VectorDrawOp
  class VectorPaintSnapshot
  class ResourceResult
  class SVGChannelDescriptor

  SVGExporter ..> PAGXDocument : borrows input
  SVGExporter ..> SVGExportOptions : reads
  SVGExporter ..> SVGExportSession : creates
  SVGExporter ..> SVGWriter : orchestrates
  SVGExportSession --> PAGXDocument : borrows template
  SVGExportSession --> SVGExportBudget : shared quota
  SVGExportSession *-- SVGAnimationPlan
  SVGExportSession --> SVGFrameSnapshot : prepares and retains
  SVGFrameSnapshot *-- SVGExportInstance : instances
  SVGFrameSnapshot *-- SVGInstanceLayerSnapshot : layer records
  SVGExportInstance *-- LayerBuildResult : actors
  LayerBuildResult *-- RuntimeBinding
  RuntimeBinding *-- RuntimeTarget : targets
  SVGInstanceLayerSnapshot *-- VectorDrawOp : draw records
  VectorDrawOp *-- VectorPaintSnapshot : frozen paint values
  SVGWriter ..> SVGFrameSnapshot : reads
  SVGWriter ..> SVGPreparedEmitter : static leaves
  SVGWriter ..> SVGAnimationWriter : track emission
  SVGPreparedEmitter *-- SVGPreparedLeaf : output identities
  SVGPreparedEmitter --> SVGFrameSnapshot : borrows
  SVGPreparedEmitter ..> ResourceResult : resolved assets
  SVGPreparedEmitter ..> XMLBuilder : writes leaves and defs
  SVGAnimationPlan ..> SVGChannelDescriptor : capability rules
  SVGAnimationWriter ..> SVGChannelDescriptor : validates representation
  SVGAnimationWriter ..> SVGTrackCompiler : compiles
  SVGTrackCompiler ..> SVGNumericTrackEvaluator : evaluates and bounds
  SVGTrackCompiler ..> SVGCompiledTrack : produces typed tracks
  SVGTrackCompiler ..> SVGCompiledNumericTrack : produces derived tracks
  SVGAnimationWriter ..> XMLBuilder : writes SMIL
  XMLBuilder --> SVGExportBudget : same session limits contract
```

图例：`*--`是拥有的组成数据；`-->`是关联，可能为借用或共享持有；`..>`是调用、使用或生成关系，不是继承。`XMLBuilder`可使用自身的预算记录，但必须与导出会话共享同一额度契约和失败传播，不要求其实际成员直接使用 `SVGExportBudget` 类型。

`InstanceGraph`、`DriverGraph`是 Session 内部节点和边的逻辑集合；`PreparedDraw`对应 `VectorDrawOp`及其会话级身份；`CompiledTrack`对应两种编译轨道。`BakeConsumption`、`ExportResult`是方案数据契约，按现有模块落地，不意味着必须新增同名类。

## 3. 对象所有权与实例身份

### 3.1 一次导出是一段封闭生命周期

1. 调用方持有 `PAGXDocument`及供应的图片、字体；导出过程中其身份有效。
2. 导出创建会话预算、私有布局产物、实例拓扑和能力计划。
3. Session 为每个实际 Composition slot 创建独立的 `LayerBuildResult`、`RuntimeBinding`和驱动状态。
4. 每个 FrameSnapshot 持有该帧 actors 及 layer/draw 快照。下一次探测不得改写上一帧的可观察值。
5. Emitter、Writer只在对应快照有效期间消费它；CPU/GPU产物在最后一个消费者结束后释放。

actors 私有不等于所有资源都复制：不可变 Typeface、TextBlob 和编码数据可以共享；作者字段、共享 Font 构建缓存和可写资源 endpoint 不能被导出采样改写。私有布局也不得通过“修改作者节点后恢复”实现。

### 3.2 三种身份不能混为一谈

```text
InstanceKey = (ownerDocument, stableInstancePath, sourceNode)
DriverKey   = (compositionInstance, timelineOrdinal)
PausedKey   = (compositionInstance, animationId)
```

- `sourceNode`标识模板，不标识独立副本。两个 slot 引用同一 Composition，仍有两个 binding 和 clock。
- RenderId进一步包含几何副本、draw、run、paint分支及必要 glyph 身份；不能仅按 sourceTag 合并不同 Painter 或 Repeater 副本。
- runtime endpoint 指针只能识别**本帧**对象，不能直接作为跨帧匹配键。跨帧关联使用稳定实例路径、来源、复制 lineage 和输出角色。
- 同一个 slot 中同ID多个driver共享暂停范围，但仍保持独立ordinal和全部apply顺序；兄弟slot独立。

Mask的归属和相对矩阵来自实际实例父链。defs和ID分配同时考虑instance、consumer、space、mode与generation，不只缓存模板节点指针。

## 4. tgfx内部为何仍需要Painter和Geometry

```mermaid
classDiagram
  Layer <|-- VectorLayer
  LayerProperty <|-- VectorElement
  VectorElement <|-- FillStyle
  VectorElement <|-- StrokeStyle
  VectorElement <|-- VectorGroup
  VectorElement <|-- Text
  VectorElement <|-- TrimPath
  VectorElement <|-- Repeater
  VectorElement <|-- MergePath
  Painter <|-- FillPainter
  Painter <|-- StrokePainter
  VectorLayer o-- VectorElement : shared contents
  VectorGroup o-- VectorElement : shared elements
  VectorLayer ..> VectorContext : traversal local
  VectorContext *-- Geometry
  VectorContext *-- Painter
  FillStyle ..> FillPainter : creates
  StrokeStyle ..> StrokePainter : creates
  Painter --> Geometry : captured references
  VectorLayer ..> VectorDrawSink : delivers
  VectorLayer ..> LayerRecorder : normal rendering
  VectorDrawOp *-- VectorPaintSnapshot
```

此图使用tgfx名称，与PAGX模板的 `Layer/Group/Fill/Stroke/Text`不是同一个类型。其余modifier与TextPath/TextModifier同属VectorElement，不另列全部子类。

最终prepare顺序：

```text
全部enabled element按作者顺序apply
  → 收集/变换geometry，创建Painter并捕获引用及inner matrix
  → 后置modifier更新存活geometry
  → Merge清旧Painter；Repeater复制并重绑定capture
  → 存活Painter按实际顺序prepare shape和styled glyph runs
  → 生成VectorDrawOp与owned paint快照
  → 普通renderer交LayerRecorder；导出交VectorDrawSink
```

Emitter不继承VectorDrawSink：sink负责把源准备结果转成可持有的帧记录，Emitter负责选择SVG表示。二者分开，才能反复采帧、关联轨道并保持上一帧不变。

没有Painter捕获的own geometry不默认画黑，但仍供Glass、contour等源语义消费。不存在“碰到Fill立即发SVG”的第二套作用域解释器。

## 5. PreparedDraw保存什么

| 数据 | 保存时机与原因 |
|---|---|
| 最终shape / blob / 图片 | prepare时持有，防临时Geometry销毁后悬挂 |
| captured inner / final matrix与空间 | 区分几何变换和Painter空间，不从奇异最终矩阵反推 |
| typed颜色、gradient、pattern参数及资源值 | prepare时冻结，不逆解Shader，也不后读已被下一probe改写的对象 |
| Base/Overlay角色、alphaFactors、stroke/pathEffect | 每个实际绘制分支独立保持透明度和合成次序 |
| draw/run/paint序号、copy/source provenance | 防多Painter、副本、Text→Shape、Merge来源被合并或丢失 |
| dependency closure | 关联动画通道、动态fit、Mask、effect和背景范围 |
| layout/fit/coverage/sampling bounds | 四类目的不同，不能一张bbox包办 |

shape的paint-fit使用含全部控制点的Path bounds，glyph使用prepare时的tight bounds。stroke扩展覆盖不改变原paint-fit区域。

## 6. 静态导出路径

```text
ToSVG(document, exportAnimation=false)
  → 解析有效policy、textMode、fontConfig和有限预算
  → 校验可达引用、类型、资源与循环
  → 完成私有布局和实例actors
  → 不执行timeline / StateMachine / 默认DataBind
  → 源共用prepare
  → 按Layer阶段和实际合成边界编排
  → Emitter输出叶子与defs，必要时完整闭合作用域bake
  → XML和结果验证
```

这是TemplateStatic，不是动画t=0，也不是PAGScene默认宿主初始化后的第一帧。静态TextModifier/TextPath等绘制modifier仍正常生效。

Emitter消费最终几何和paint，在等价条件下选择原语、path、WOFF2或原bitmap；Native仅在原文与实际字体布局可证一致时保留，否则按policy回到正确Fidelity或拒绝。

TextBox读取继承的resolved尺寸，双边约束→percent→author→内容测量；合法0不回退，未分配轴保持NaN。padding只减一次，不能在Native入口重算低优先级尺寸。

### 6.1 例：Text → Fill → TextModifier

Painter先捕获Text geometry，后置modifier改变最终glyph样式；prepare为每个styled run生成分支：

- `w=0`：原Base一次。
- `0<w<1`：完整Base后再画SrcOver Overlay，不把Base乘`1-w`。
- `w=1`：只画Overlay。

每分支独立应用Painter/glyph alpha。发射叶子替换原draw，不再进入祖先Painter累计几何；普通Group包装不构成隔离。

Groupalpha只影响内部Painter。Group内仅有geometry、外部Fill消费它时，不继承该Groupalpha。

### 6.2 例：TextPath

先汇集整个scope存活glyph和真实advance，再用源算法求最终matrix：normal投影实际anchor且lastMargin无贡献；force统一计算间距，负lastMargin留白、正值扩出终点。反向、闭合回绕及开放切线延伸保持源顺序。Emitter只消费结果，不再逐Text重新做沿线布局。

## 7. 动效导出路径

静态与动效共享模板验证、资源、布局、actors和prepare，只在**状态求值与输出编译**处分叉。

```text
选择root Animation集合并建立实际nested drivers
  → 形成instance-scoped有序bindings与有效依赖
  → 为输出表达式划分clock、插值及拓扑事件
  → Session提供同初态随机访问FrameOracle
  → Compiler选择精确N或连续CertifiedG
  → Emitter建立实际叶子与defs的稳定ID
  → AnimationWriter把编译轨道写到这些宿主
  → 同一XML输出与失败事务
```

root采用Default/Named/All契约；仅真实挂载的Composition创建nested driver。目标先在contextDoc查找，再检查binding.contains；静态matrix优先级、同Animation跨Object合并过滤、跨Animation ordered mix分别处理。

每次求帧恢复完整私有初态：根按声明序apply→nested按offset/paused求content并apply→TextHolder在全部写入后flush一次→final prepare。不能累计上一probe的mix。

Clock保存durationUs、frameRate、loopMode、evaluationOffsetUs和initialElapsedUs，复用源整数微秒fold/subtract顺序；Once正offset之前保持真实首值，Loop正offset在原点模回绕。Loop内容在D回0、PingPong周期2D；paused只禁advance，不禁apply。SVG初始属性来自真实t=0求值，不用模板值、进度报告值或begin属性代替。

### 7.1 Compiler和Writer的分工

| 类型 | 责任 |
|---|---|
| SVGAnimationPlan / SVGChannelDescriptor | 哪些实际binding有效、对应何种consumer/representation、完整动态依赖与拒绝条件 |
| SVGTrackCompiler | 完整表达式、初值、左右事件、精确插值、连续误差界及预算细分 |
| SVGCompiledTrack | typed属性轨道：clock、initialValue、segments、events和certificate |
| SVGCompiledNumericTrack | 派生几何/矩阵等数值向量轨道，不继承typed轨道 |
| SVGNumericTrackEvaluator | 提供真实evaluate与连续residualBound，而非只返回有限样本 |
| SVGAnimationWriter | 序列化已编译SMIL、宿主/gate/clock，不重新决定运行语义 |

N要求真实SVG插值等价；G要求完整区间证明。例如Linear端点候选满足：

```text
errorBound = sup(abs(F'')) * intervalWidth^2 / 8 + q
```

q包括端点、求值、时间及序列化误差；不能对非线性SVG候选直接套此式。Bezier裁剪、Hold事件、X'为0、scalar完整圈数与Matrix最短弧分别使用正确源规则。

复杂d采用同一个FrameOracle，所有source/Trim/Round/Merge/Repeater同时求值。证书针对源PathMeasure实际近似/阈值/舍入结果；拓扑变化隔离事件、区间内证明稳定。固定8段或逐帧离散不能代替这些保证。

七shaping、13 TextModifier、6 Selector在同一最终glyph链上编译；copies/pointCount按事件预建有限矢量状态。副本alpha、Painter颜色及opacity组成同一表达式，不因争用属性而放弃原定支持。

## 8. Layer合成与bake不属于普通叶子转换

Layer仍是合成边界：Below→content/children→Above→foreground→ordered filters→外层alpha/mask/blend。SVGWriter按这一阶段计划组织输出；Emitter负责叶子，不单独决定整个背景消费范围。

`BakeConsumption`逻辑记录包含消费draw范围、闭合作用域、replacement coverage、sampling halo和坐标空间。RasterUtils/GPUContext使用同一source actors及实际输入生成patch：

- groupOpacity/filter/mask未闭合时，不把prefix切开；扩大到能封闭依赖的祖先作用域。
- patch替换已消费范围，不叠回原半透明背景。
- 不提前消费范围外祖先foreground；同范围内容不再发射第二遍。
- halo影响采样，不等于替换覆盖。

每个bake单元先检查完整动态依赖。可证静态patch加外部transform/alpha可分解；内部真的变化不能冻结。动态B需要的MB位图帧序列在本方案中禁用，Strict拒绝；未知宿主历史为U。

## 9. 预算、错误和文件事务如何贯通

所有组件共享一次导出的额度与失败状态，诊断只是该状态的可读投影，不决定success。

| 结果 | 整体处理 |
|---|---|
| ValidEmpty | 成功但无贡献，不伪造黑色或旧文字 |
| Missing / Invalid资源或payload | 明确失败，携带实际实例/node/channel原因 |
| prepare / GPU / encode / 编译失败 | 向上传播，不回旧路径假成功 |
| 预算耗尽 | 分配前checked拒绝，不截断、删key或降采样成功 |
| 原定B/U限制 | 按policy拒绝；显式BestEffort损失仍满足静态policy |

预算0取内建有限默认值；实例、glyph、点、XML、采样、编码及像素额度都在扩容前检查。子Writer不能重新领取全额。

ToSVG成功才返回完整XML；ToFile先完成转换，再独占创建同目录随机temp，检查write/flush/close后atomic rename。失败只清自己的temp，目标旧bytes不变；不承诺崩溃或断电durability。

## 10. 目标结构中不再保留的逻辑

- SVG内自行遍历作者元素、遇Painter立即发射的`processVectorScope`语义路径。
- 文字、动画、Mask或效果永久按能力fallback到另一套解释器。
- 改作者Path/Trim/Layer字段再恢复的逐帧模拟。
- 按sourceNode合并不同draw、靠静态alpha除法恢复动画因子。
- 仅按本层有无动画判bake、仅取关键帧最大值算完整动态bounds。
- Plan/ledger/Writer三套白名单，以及旧布尔导出开关兼容映射。

`ModifierResolver`可保留给其他消费者使用的几何工具职责，但不能继续充当SVG第二套VectorContext。共用算法的格式特例只留在对应输出端。

## 11. 代码位置与验收边界

| 责任 | 代码位置 |
|---|---|
| 公开入口及选项 | `include/pagx/SVGExporter.h` |
| 导出编排、XML和Layer组合 | `src/pagx/svg/SVGExporter.cpp` |
| 实例、帧和私有状态 | `src/pagx/svg/SVGExportSession.h/.cpp` |
| 源runtime构建与绑定 | `src/renderer/LayerBuilder.h/.cpp` |
| 共用动画求值函数 | `src/pagx/runtime/AnimationEvaluator.h/.cpp` |
| TextHolder与最终glyph供应 | `src/renderer/TextHolder.h/.cpp`、`GlyphRunRenderer.h/.cpp` |
| 源共用prepare及typed快照 | `third_party/tgfx/include/tgfx/layers/VectorDraw.h`、`src/layers/VectorLayer.cpp`、`src/layers/vectors/Painter.h/.cpp` |
| 静态叶子 | `src/pagx/svg/SVGPreparedEmitter.h/.cpp` |
| 能力计划与descriptor | `src/pagx/svg/SVGAnimationPlan.h/.cpp`、`SVGCoverageLedger.h/.cpp` |
| 区间编译与SMIL | `src/pagx/svg/SVGTrackCompiler.h/.cpp`、`SVGAnimationWriter.h/.cpp` |
| 资源和完整范围栅格化 | `src/pagx/utils/ImageFormatUtils.h/.cpp`、`RasterUtils.h/.cpp` |
| 额度与XML写入 | `src/pagx/svg/SVGExportBudget.h`、`src/pagx/xml/XMLBuilder.h` |

这些名称复用现有模块；方案要求的是职责和行为闭合，不强制把每个逻辑图或记录变成新公开类。最终应验证完整声明/175通道、ST46/F18、C24/A22、TP16，以及源runtime/prepare、静态与动效SVG、文件事务、固定浏览器和同版本tgfx依赖。**类图表达结构；测试及连续证书才证明目标已经实现。**
