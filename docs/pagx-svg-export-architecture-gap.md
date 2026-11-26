# PAGX → SVG 架构收敛清单

本文保留早期对照[目标架构](pagx-svg-export-architecture.md)整理的差距、关闭判据与迁移批次。完整功能契约仍以[开发方案](pagx-svg-export-development-plan.md)为准。

**当前修复入口：[实现问题与修复验收清单](pagx-svg-export-implementation-review.md)，审查基点为 `50c8a0a1b`，问题编号为 `SVG-01`—`SVG-27`。** 本文下列旧行号、计数、P2 实测叙述和“保持现状”判断只作为历史线索，不代表该基点已经验收。尤其不能据此认定 descriptor、预算或私有布局已完整闭合，也不能以编号引用率替代直接行为检测；具体修复以最新清单的源码证据和主方案条款为准。

## 判定口径

一条差距关闭需同时满足三条，缺一不计：

1. 并行的两套实现只保留目标那一套，不是新增一条更快的旁路。
2. 失败语义按架构 §9 传播：prepare / 编译 / 编码失败不回退到另一套解释器。
3. 行为由测试固定，并标注开发方案的验收编号（ST / A / C / F）。

## 差距项

| ID | 架构条款 | 现状 | 关闭判据 |
|---|---|---|---|
| G1 | §5、§10 单一源准备路径 | prepared 只覆盖「无内容动画 + 白名单元素」的静态场景，其余仍由作者节点遍历器输出 | `processVectorScope` / `writeElements` 删除；未命中 prepared 的内容按 policy 拒绝 |
| G2 | §9 失败不回旧路径 | `PreparedWriteResult::Unavailable` 记 `Dropped` 警告后继续 authored 输出 | 改为 Rejected，`ToSVG` 返回空 |
| G3 | §3.2 RenderId 维度 | 叶子键缺几何副本、copy lineage、draw 序号 | 键覆盖 §3.2 全部维度，多字形 per-glyph 动画能建立轨道 |
| G4 | §7.1 证书归 Compiler | 副本 alpha 证书在 Writer，文字三证在 Writer 层编排对象 | 证书与区间证明统一由 `SVGTrackCompiler` 持有 |
| G5 | §8 BakeConsumption | 只有整文档 backdrop bake，无局部 patch 消费范围 | 有消费范围 / 闭合 scope / replacement coverage / sampling halo 的记录与校验 |
| G6 | §11 验收矩阵 | 方案 110 个验收编号，`test/` 引用 42 个 | 每个编号至少一个用例，或在方案中显式改判为不适用 |

### G1 双解释器仍在

`canEmitPreparedContents`（`src/pagx/svg/SVGExporter.cpp:6091`）在以下任一条件成立时关闭 prepared：

- layer 有 composition；
- `HasContentAnimation` 为真（任意内容节点带动画）；
- 内容不是 `CanEmitPreparedPathElements` 白名单（`SVGExporter.cpp:6034`：Rectangle / Ellipse / Polystar / TrimPath / RoundCorner / MergePath / Repeater / Path / Group / Fill / Stroke）；
- 没有顶层 prepared geometry（`HasTopLevelPreparedGeometry`，`SVGExporter.cpp:6073`）。

不满足时走 `writeLayerContents` → `writeElements`（`SVGExporter.cpp:5980`）→ `processVectorScope`（`SVGExporter.cpp:5742`），由作者节点自行解释 painter 作用域、modifier 顺序与文字布局。结果是静态 Text、任意内容动画、效果与填充链、ImagePattern 都落在第二套解释器里；已有动画几何用例断言的 `d` 轨道来自这条路径，而不是 prepared 快照（`test/src/PAGXSVGTest.cpp:5836`）。

当前边界（prepared 文本编码器落地后）：

- Fidelity + 作者已整形 GlyphRun 的 Text 已走 prepared：整 run 合并成一个 `<text>`，带 `x/y` 列表、`@font-face`、faux 的 `font-weight`/`font-style`、含空白时的 `xml:space`；逐字形 track 存在时退回逐字形元素。
- 字形对齐描边已由 prepared 处理：`prepareGeometry` 把 `strokeAlign` 展开成 band contour（inside 取交、outside 取差），`fill-rule="evenodd"` 填充，与 shape 同一路径，不再需要 clip/双倍宽度。
- `textMode=Native` 且作者有 GlyphRun 的 Text 已由 prepared 发射：一个 `<text>` 带原文、`font-family`、`renderFontSize`、faux、`xml:space`、`direction`，位置取首字形原点，不再依赖文本编码器。
- 仍留在文本编码器的只有「Text 没有作者 GlyphRun」这一种：此时源 prepare 不产出字形（系统字体未解析），prepared 无内容可发射，文本编码器按原文输出以保持可读。这与运行时「无字形即不绘制」不一致，是否保留待定。

关闭动作：

1. 决定「无字形文本」的输出契约：与运行时一致（不发射）还是保留可读原文；据此删除文本编码器或把它降级为独立文档化例外。
2. 内容动画的 `d` 轨道改由 prepared 快照生成，删除动画 authored 分支。
3. 删除 `processVectorScope`、`writeElements`、`writeLayerContents` 及其调用点（`SVGExporter.cpp:9019`、`:9088`）。
4. 失败改按 G2 处理，不保留「作者向量兜底」。

### G2 prepared 失败静默回退

`writeLayerBody` 在 `Unavailable` 时写入 `prepared-draw-fallback`（`SVGDiagnosticAction::Dropped`，`SVGExporter.cpp:9015`）并继续导出，与 §9「prepare 失败向上传播，不回旧路径假成功」相反。

关闭动作：

- `Unavailable` 与 `Failed` 合并为 Rejected；`BestEffort` 允许的损失只有「冻结为静态」，不允许换解释器。
- 诊断码保留 `prepared-draw-failed`，不再产出 `prepared-draw-fallback`。

### G3 RenderId 不完整

`SVGPreparedLeafKey`（`src/pagx/svg/SVGPreparedEmitter.h:58`）当前为 sourceTag / painterTag / runOrdinal / paintOrdinal / glyphOrdinal / role。

缺：

- `geometryOrdinal`：同一 source 的多个 geometry（Merge、Text→Shape、副本展开）会撞键；
- copy lineage：Repeater 副本与合并来源无法区分；
- draw 序号：同一 run 的多个 draw 分支无法区分。

已观察到的后果：多字形文本叠加 per-glyph 样式差异时，tgfx 按样式拆分的 run 数量随帧变化，`runOrdinal` 失配导致采样轨道建不起来，整层被拒绝（`SVGExporter.cpp:7589` 的 `layerSnapshot == nullptr`、`:7748` 的 `!present` 路径）。

关闭动作：

1. 键补齐 `geometryOrdinal`、`copyProvenance` 摘要、`drawOrdinal`。
2. 轨道装配改为「按稳定身份聚合」，不再按单帧的 run 划分做全等匹配。
3. 用例：多字形 + 滑动 selector + per-glyph alpha，断言轨道存在且段数远小于帧数。

### G4 证书不在 Compiler

现状分布：

- `SVGAnimationWriter::WriteRepeaterCopyOpacityAnimates`（`src/pagx/svg/SVGAnimationWriter.cpp:2553`）自行构造区间证书；
- `SVGWriter::buildTextAlphaCertificate`（`SVGExporter.cpp:7072`）与 `buildTextTransformCertificate`（`:7227`）在编排对象里完成因子模型、区间细分和矩阵分解；
- `SVGTrackCompiler` + `SVGNumericTrackEvaluator` 只承担几何/矩阵数值轨道。

与 §7.1「Compiler 持有完整表达式、初值、事件、精确插值与连续误差界；Writer 只序列化已编译轨道」不符：现在 Writer 与编排对象各自决定运行语义，证书无法统一复用到 authored 路径。

关闭动作：

1. 抽出 `SVGNumericTrackEvaluator` 的文字/副本实现，含 `evaluate(frame)` 与 `residualBound(start, end)`。
2. Writer 只接收 `SVGCompiledTrack` / `SVGCompiledNumericTrack`，不再计算残差与细分。
3. 关闭后 `SVGExporter.cpp` 内的 `CompileText*` 一族函数删除。

### G5 局部 bake 缺失

`bakeBackdropDocument`（`SVGExporter.cpp:9368`）只在 backdrop 依赖样式时整文档烘焙（`writeDocumentBackdropBake`，`SVGExporter.cpp:5535`），没有 §8 要求的局部 patch 记录：消费 draw 范围、闭合作用域、replacement coverage、sampling halo。

关闭动作：

- 增加 `BakeConsumption` 记录（可为内部结构，不必新增公开类）：consumed draws、closed scope、replacement coverage、halo、coordinate space；
- 未闭合的 groupOpacity / filter / mask 扩大到闭合祖先，不切 prefix；
- 用例：局部 filter 的 patch 覆盖范围与 halo 分离，祖先 foreground 不被二次消费。

### G6 验收矩阵缺口

方案附录 D/E 共 110 个编号，`test/` 命中 42 个。缺口集中在 A01–A22、C01–C24 多数、F1/F2/F4/F11/F13–F18、ST2/3/12/13/14/23/24/25/32/35/36/38/39/41/42/44。

关闭动作：逐编号补用例或在方案中改判，不留「隐式覆盖」。

## P2 删除计划

删除 `processVectorScope` 前必须让所有内容都能由 prepared 表达。实测（PAGXSVGTest + PAGXPreparedSVGTest + PAGXSVGAnimationTest + PAGXSVGSessionTest，为每层首个拒绝原因计数）：

| 触发点 | 命中层数 | 原因 | 归属 |
|---|---:|---|---|
| `HasTopLevelPreparedGeometry` 为假 | 648 | 只认顶层 Rectangle/Ellipse/Path/Polystar/Text，Group/TextBox 内的几何全部被拒 | P2a |
| `HasContentAnimation` 为真 | 51 | prepared 侧没有几何轨道 | P2b |
| 白名单拒绝 `TextBox` | 19 | 容器未递归 | P2a |
| 白名单拒绝 `TextModifier` | 10 | modifier 元素本身不产 draw | P2a |
| 白名单拒绝 `TextPath` | 1 | 同上 | P2a |

### P2a 机械放开（已实测，未落地）

改动：几何判定改为递归（Group / TextBox），白名单接受 `TextBox`（递归）、`TextModifier`、`TextPath`（两者只影响 prepare，不产 draw）。

实测结果：fallback 从约 730 层降到 3 层，新增 5 例失败。逐条判定后分三类：

| 用例 | 实测差异 | 性质 | 归属 |
|---|---|---|---|
| `SVGExport_SingularGroupKeepsEmptyGeometry` | prepared 输出 `<rect transform="matrix(0 0 0 0 0 0)" ... fill="#FF0000"/>`，元素与 fill 都在；断言查的是逗号形式 `matrix(0,0,0,0` | 契约 + 序列化 | P2a-1 |
| `SVGExport_SingularGroupKeepsFillAndStroke` | 同上，fill/stroke 断言已通过，只差矩阵分隔符 | 契约 + 序列化 | P2a-1 |
| `SVGExport_TextBoxRunKeepsGroupTransform` | prepared 输出 `matrix(1 0 0 1 50 0)`，断言查 `matrix(1,0,0,1,50,0)` | 序列化 | P2a-1 |
| `SVGExport_TextModifierAppliesPerGlyphRange` | 像素断言失败：第一个字形应为红、第二个应为蓝，prepared 输出颜色不对 | **真实回归** | P2a-2 |
| `SVGExport_TextPathEmitsPlacedGlyphs` | prepared 输出 `<text>` 且 `<path>` 数为 0（断言要求无 `<text>`、3 个 `<path>`）——TextPath 在 prepared 侧未生效 | **真实回归** | P2a-3 |

因此 P2a 拆成三步：

1. **P2a-1**：递归几何 + TextBox 容器；`TextModifier` / `TextPath` 暂时继续拒绝；更新三例的矩阵序列化断言。不引入回归。
2. **P2a-2**：修静态 TextModifier 的逐字形颜色（prepared Base/Overlay 分支），通过像素用例后再允许 `TextModifier`。
3. **P2a-3**：TextPath 必须先进入 tgfx prepared（当前 `LayerBuilder` 没有把 TextPath 转成 tgfx 元素，prepared 拿到的是未沿路径布局的字形）。完成前 `TextPath` 保持拒绝。

### 奇异与退化变换契约

- 判定：内容变换矩阵行列式为 0（scale 为 0、singular skew 等）时，几何没有可见面积。
- 输出：**不裁剪**。仍然发射元素与其变换 `matrix(a b c d e f)`，让 SVG→PAGX 往返保留原始内容与结构；禁止用极小非零 scale、`opacity="0"` 或删元素来「修复」退化输出。
- 空 coverage 与奇异不同：空 coverage 是 ValidEmpty，不发射元素也不判失败；奇异变换仍发射退化元素。
- 序列化：矩阵参数用空格分隔。prepared 已统一为 `matrix(0 0 0 0 0 0)`；authored 仍是逗号形式，P2c 前两者并存，断言只对走 prepared 的层要求空格形式。
- 诊断：奇异不是错误，不产生 `SVGDiagnostic`。

### P2b 内容动画的几何轨道

51 层受影响。需要 prepared 侧的 path data 数值轨道：复用 `SVGCompiledNumericTrack`，从同一 FrameOracle 采样最终 `d`，证书针对源 PathMeasure 的近似与阈值。完成前不能删除动画 authored 分支。

### P2c 删除动作

1. 删 `processVectorScope`、`writeElements`、`writeLayerContents` 及声明（`SVGExporter.cpp:1127`、`:5742`、`:5980`、`:8592`）。
2. 删 `prepared-draw-fallback`（`:9015`），`Unavailable` 按 G2 记为 Rejected。
3. 删 `CanEmitPreparedPathElements` 白名单，prepared 成为唯一内容路径。
4. `ModifierResolver` 退出 SVG 调用，只保留其他消费者的几何工具职责。

### P2 验收

- `processVectorScope` / `writeElements` / `prepared-draw-fallback` 符号不存在。
- 未命中 prepared 的内容返回空 SVG 并带 `prepared-draw-failed`，不产出部分结果。
- 全量 PAGX* 用例通过；奇异矩阵、空几何按运行时语义断言。

## 迁移批次

每批可独立提交、独立回归；后一批依赖前一批的键与路径稳定。

| 批次 | 内容 | 关闭 | 依赖 | 验收 |
|---|---|---|---|---|
| P0 | 叶子键补齐 RenderId 维度，轨道按稳定身份聚合 | G3 | — | 多字形 per-glyph 动画建轨道；既有 leaf 相关用例不变 |
| P1 | Text 与内容动画纳入 prepared；`writePreparedContents` 成为默认 | G1 | P0 | 静态 Text 与动画几何用例改为断言 prepared 快照来源 |
| P2 | 删除 authored 遍历器与 `prepared-draw-fallback` | G1、G2 | P1 | `processVectorScope` 等符号不存在；失败用例返回空 SVG |
| P3 | 证书下沉到 `SVGTrackCompiler` | G4 | P1 | 文字/副本用例通过；Writer 不再含残差计算 |
| P4 | 局部 bake 与消费范围记录 | G5 | P2 | filter/mask patch 用例 |
| P5 | 补附录 D/E 验收编号 | G6 | P2–P4 | 编号 100% 有引用或改判 |

## 保持现状的部分

以下已与目标一致，不在迁移范围：

- 单一 channel descriptor：`SVGAnimationPlan::SupportsChannel` → `IsSVGChannelSupported`，Plan / ledger / 文档共用一张表（`src/pagx/svg/SVGCoverageLedger.h:125`）。
- Session / FrameOracle：每次探测重建私有 actors，快照不可变（`src/pagx/svg/SVGExportSession.cpp`）。
- 预算与文件事务：checked 分配、失败传播（`src/pagx/svg/SVGExporter.cpp:9499`）、temp + atomic rename（`src/pagx/svg/SVGExporter.cpp:9518` 起）。
- `ModifierResolver` 作为通用几何工具保留，只退出 SVG 解释器职责（架构 §10 允许）。
