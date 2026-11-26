# PAGX → SVG 实现问题与修复验收清单

## 1. 范围、基点与判定口径

- 审查日期：2026-11-26；libpag 基点：`50c8a0a1b`，分支 `feature/lifengdy_svg_export`。
- 权威契约：[开发方案](pagx-svg-export-development-plan.md)；最终职责和对象关系：[目标架构](pagx-svg-export-architecture.md)。本文记录实现问题，不修改两者的契约。
- tgfx 状态：`DEPS` 锁定 `24bcc1109`；审查时 vendor 为 `a3349d9`；本地 `../tgfx-svg-export` 为 `cb838e93e`。三者不能混称同一版本。涉及新增 prepare 接口的源码证据来自本地 feature 源码，不代表正式依赖已交付。
- 证据是生产调用链、源运行语义和已有测试的静态阅读；**本轮未重新构建、运行测试或浏览器采帧**。源码已确认的偏差与尚缺运行证据的能力分别标注。
- 源码路径相对于 `/Users/lifengdy/Desktop/project/libpag`；`../tgfx-svg-export/` 指同级本地 tgfx 开发仓库。行号对应本次基点，修复时按函数重新定位。
- 本轮使用稳定编号 `SVG-01`—`SVG-27`，不复用旧评审的 `R01`—`R08` 或旧架构清单的 `G1`—`G6`。旧结论可能已被部分修复，不能直接当作当前缺陷或完成证据。

**总判断：已有 Session、实例 actors、prepare、Emitter、Compiler 等基础，但当前仍是新 prepare 链与旧作者解释器并存。目标架构未收敛，失败、资源、合成和连续证明也未贯通。**

问题类别：**错误实现**表示源码已能定位的语义或失败传播偏差；**架构缺口**表示目标职责尚未成立；**能力缺口**表示方案承诺的正例/算法尚未闭合；**验收缺口**表示不能据现有证据宣布完成。优先级“阻断”影响干净复现，“高”影响输出或硬契约，“中”侧重能力完整性与验收。

关闭一项必须同时满足：修复实际生产路径、覆盖所有受影响消费者、提供相应源语义与输出证据。标签存在、Supported 计数、编号引用和有限时刻通过，均不能单独关闭问题。

## 2. 已有基础与不应误判为缺失的部分

| 范围 | 已有实现基础 | 仍不能据此宣称 |
|---|---|---|
| 公开入口与 CLI | 新静态/文字/动画选项、默认策略、冲突和非法参数检查 | SDK/CLI 全部资源、损失、失败结果已经一致 |
| Session / 实例 | 独立 actors、每帧重建、root/nested driver、slot pause scope、资源 endpoint fanout | 私有布局、所有宿主判断和所有输出 clock 都已贯通 |
| tgfx prepare | 本地 feature 源码具备共用 prepare sink、owned paint、Base/Overlay 基础分支 | 正式锁定依赖具备接口，或所有 SVG 内容均消费该出口 |
| 编译器 | 标量 Bezier 裁剪、区间计算、整数微秒 Clock、full turns / Matrix shortest-arc 的部分实现与单测 | 组合 transform、动态 d、glyph/topology 均有连续文档空间证明 |
| 资源 | 五态结果、decode/readback helper 和消费者差异已有实现 | 所有旧入口均消费同一个已验证资源结果 |
| 文件 | 随机独占 temp、write/flush/close 检查、rename 已实现 | 所有转换失败已传播，或并发/故障矩阵全部验收 |
| 浏览器 | 固定 Chromium、字体/image 等待、SMIL pause 与 seek 已有入口 | 全时间矩阵、独立 witness 和 CI 门禁已覆盖 |

不要求新增与类图同名的包装类。`InstanceGraph`、`BakeConsumption`、`ExportResult` 是逻辑/数据契约；应核查实际行为，而不是因没有同名类就判缺失。

## 3. 问题总表

| ID | 类别 | 优先级 | 主要归属 | 问题 |
|---|---|---|---|---|
| SVG-01 | 架构缺口 | 阻断 | T00 | 正式 tgfx 依赖未交付新增接口，源码与缓存不可混用 |
| SVG-02 | 架构缺口 | 高 | T02/T04/T11 | prepared 不是唯一绘制出口，旧作者解释器仍在 |
| SVG-03 | 架构缺口 | 高 | T02/T03 | 布局仍写回作者文档，私有布局生命周期未成立 |
| SVG-04 | 错误实现/架构缺口 | 高 | T07/T10 | 动态 Trim/Round 采样改写作者字段再恢复 |
| SVG-05 | 架构缺口/错误实现 | 高 | T05 | bake 没有完整合成消费计划，孤立 PNG 丢背景/blend |
| SVG-06 | 错误实现 | 高 | T01/T05/T11 | PreserveAppearance 的 bake 失败仍回退矢量 |
| SVG-07 | 错误实现 | 高 | T01/T07 | binding 外的动画 target 被静默跳过 |
| SVG-08 | 错误实现 | 高 | T08/T11 | Writer 的部分 false 未锁存失败，Strict 可静默冻结 |
| SVG-09 | 错误实现 | 高 | T07/T09 | nested Layer 的动画宿主判断仍查 root |
| SVG-10 | 错误实现 | 高 | T07/T08/T10 | values/keyTimes、paused 与变体路径未统一 clock/初态 |
| SVG-11 | 错误实现 | 高 | T08 | 尾部 Hold 的真实终点事件被 compact fast path 丢失 |
| SVG-12 | 错误实现/能力缺口 | 高 | T07/T08 | 跨 Animation ordered mix 被拒绝或遗漏 |
| SVG-13 | 错误实现/能力缺口 | 高 | T08/T10 | 动态 d 的中点/逐帧采样不能提供连续证书 |
| SVG-14 | 错误实现 | 高 | T08/T09 | transform 分量误差未完整传播到文档坐标 |
| SVG-15 | 错误实现 | 高 | T02/T05 | Mask 准入、归属和正文排除未按实际实例统一 |
| SVG-16 | 错误实现 | 高 | T05 | Mask/Contour body 漏嵌套、后代过滤和 stroke 覆盖 |
| SVG-17 | 错误实现 | 高 | T05/T09 | Style/filter 阶段、作者顺序和独立输入不正确 |
| SVG-18 | 错误实现 | 高 | T03/T07/T10 | 初始有效空 Text 没有可后续写入的 runtime 身份 |
| SVG-19 | 错误实现 | 高 | T02/T03/T10 | Base/Overlay 重复推进 glyph ordinal，轨道身份错位 |
| SVG-20 | 错误实现 | 高 | T08/T10 | Repeater 副本最大值只看 key，漏区间 overshoot |
| SVG-21 | 错误实现/能力缺口 | 中 | T03/T06 | Native 准入未证明实际字体与浏览器塑形等价 |
| SVG-22 | 架构缺口 | 中 | T02/T05/T06 | owned colorSpace、空间与多类 bounds 契约不完整 |
| SVG-23 | 错误实现/能力缺口 | 高 | T01/T06 | 旧资源/Pattern 入口未统一验证、尺寸、fit 与采样 |
| SVG-24 | 错误实现 | 高 | T01/T05/T08/T11 | 总 raster 预算未累计，部分配额或扩容前检查无效 |
| SVG-25 | 架构缺口 | 高 | T11 | descriptor 未成为全部实际发射点的唯一契约 |
| SVG-26 | 能力缺口 | 中 | T09/T10 | 动态依赖闭合、有限结构/shaping/image/多 Clock 未完成 |
| SVG-27 | 验收缺口 | 中 | T12 | 全时间、独立 witness、故障、CI 与共用消费者证据不足 |

## 4. 架构与正式依赖

### SVG-01 正式 tgfx 依赖未交付新增接口

- **方案：** §2.2、T00、§5 正式依赖前置；目标架构 §4/§11。
- **证据：** `DEPS:15` 锁定 `24bcc1109`，该修订的树中没有 `include/tgfx/layers/VectorDraw.h`；libpag 已在 `src/pagx/svg/SVGExportSession.h:29` include 它，并在 `src/pagx/svg/SVGExportSession.cpp:742` 调用 `prepareDraws()`。`src/renderer/TextHolder.cpp:185`、`:194` 调用新增 `clearTextBlob()`。
- **问题：** 本地 `../tgfx-svg-export` 有新增实现，但正式修订和当前 vendor 不具备同一接口。旧归档/二进制可保留符号，不能证明源码干净构建成功。
- **关闭条件：** 同版本完整 tgfx 源码、所需子依赖、公开头与链接归档均交付并锁定；源码链接和正式依赖两种构建验证同一行为。不能只同步头文件或依靠缓存。
- **验收：** 干净构建 libpag 全测试目标，运行 prepare/clearTextBlob 与 SVG 相关测试；记录实际 tgfx 修订。依赖发布与 DEPS 回填遵守项目既有本地优先流程，不由本文授权自动推送。

### SVG-02 prepared 未成为唯一绘制来源

- **方案：** §2.1/§2.2、T02/T04/T11；目标架构 §4/§6/§10。
- **证据：** `src/pagx/svg/SVGExporter.cpp:6314` 的元素准入与 `:6379` 的 `canEmitPreparedContents()` 仍限制普通字符串 Text、TextBox、Group-only 和部分内容动画；`:9511` 对 Unavailable 记录 fallback，`:9519` 调用旧 `writeLayerContents()`；旧 `processVectorScope()` 在 `:5843`。
- **问题：** 同一输出仍由两套 geometry/Painter/modifier/文字解释链生成；最终 prepare 的 owned 状态不再是唯一权威。
- **关闭条件：** 先补全方案承诺的有效基础与组合正例，再让全部内容走 Session/final prepare/Emitter；删除 SVG 作者作用域解释路径及其永久 fallback。其他格式仍需要的几何工具保留在对应消费者中。
- **验收：** ST8/ST12/ST21/ST22/ST23/ST43、C05/C06/C13/C14、F10/F11。检测真实 draw 来源和最终语义，不用“把所有未支持项拒绝”替代 N/G 能力交付。

### SVG-03 私有布局和字体/glyph 生命周期未成立

- **方案：** §2.3、T02/T03；目标架构 §3.1/§6。
- **证据：** `src/pagx/svg/SVGExporter.cpp:9774` 直接 `doc.applyLayout(effectiveFontConfig)`；`src/pagx/svg/SVGExportSession.cpp:276` 要求借用文档已布局。
- **问题：** actors 私有不等于 layout 私有。作者 layout、Text 派生产物及共享缓存的生命周期仍受导出影响。
- **关闭条件：** Session 持有 export-owned layout、glyph/TextBlob 与本地 Font cache；字体配置贯穿布局、TextHolder、Native 和 bake。不得通过改作者字段再恢复实现隔离。
- **验收：** ST16/ST28/ST36/ST41/ST44、C01/C21。对合法 cold/warm、重复导出、SVG→PPT→SVG 检查作者字段、nodes/索引/cache 不变；0 与未分配 NaN 分开，padding 只减一次。

### SVG-04 动态几何采样直接修改作者 Trim/Round

- **方案：** §4.5/§4.9、T07/T10；目标架构 §7/§10。
- **证据：** `src/pagx/svg/SVGAnimationWriter.cpp:4664` 保存并改写 `TrimPath.start/end/offset`，`:4682` 改写 `RoundCorner.radius`，`:4691` 调用 resolver，随后恢复。
- **问题：** 这条 d 采样链绕过统一私有 FrameOracle；共享输入在导出期间被改写，不能用“最终恢复”证明隔离和所有失败路径安全。
- **关闭条件：** 在实际实例私有 actors 上 ordered apply 后一次 final prepare，复杂 d 与其他动态依赖使用同一帧；删除作者字段 patch/restore 采样。
- **验收：** A14/A15、F11，乱序 probe 与重复 probe 相同；作者 Trim/Path/Layer 及派生产物不变，上一帧快照不被下一帧改写。

### SVG-05 bake 缺完整闭合消费范围

- **方案：** §3.7、T05；目标架构 §8。
- **证据：** `src/pagx/svg/SVGExporter.cpp:5610` 使用单层 `RenderMaskedLayer()`，`:5626` 发 `<image>` 未保留 Layer blend；`:5636` 另有整文档 backdrop bake。未建立可校验的 draw range/closed scope/replacement coverage/halo 消费计划。
- **问题：** 透明底单层 PNG 不能替代依赖背景的 blend/composite；整景 bake 已有，但不等于最小完整作用域替换，也不证明祖先 foreground、prefix 和 halo 被正确消费。
- **关闭条件：** 按源 Layer 阶段和合成栈记录消费范围、闭合作用域、替换覆盖、采样 halo、坐标空间和剩余事件；含背景的 patch 替换原范围，不叠回 prefix；无法封闭时失败。
- **验收：** ST7、C07/C08/C11、F11/A21。半透明 backdrop/blend、祖先 foreground、mask/filter/groupOpacity 组合逐像素对照；root bake 必要时可以使用，但同范围内容不再重复绘制。

## 5. 策略、类型与失败传播

### SVG-06 PreserveAppearance bake 失败仍退回矢量

- **方案：** D4、§2.6/§3.7、T01/T05/T11。
- **证据：** `src/pagx/svg/SVGExporter.cpp:5601` 超 raster 预算只 warning 后 false，`:5611` 渲染无数据同样返回 false；`:9330` 的调用方在 bake 失败后继续矢量输出。编码字节 consume 失败已会锁存 shared budget，不能把所有失败分支混为同一种情况。
- **问题：** 未锁存失败的 GPU/渲染/raster 像素等路径，可在 PreserveAppearance 下输出丢效果的 SVG。`test/src/PAGXSVGTest.cpp:9959` 描述“回退矢量”，只检查无 PNG 和诊断，未要求整体 Failed。
- **关闭条件：** ValidEmpty、能力不等价、资源/执行失败、额度耗尽明确分开；PreserveAppearance 必须完整 bake 或 Failed；非法输入和预算耗尽也不能被 BestEffort 当作普通损失救回。
- **验收：** ST46、C22/C23、F12/A22。注入各失败，ToSVG 空、ToFile false 且旧 bytes 不变、CLI 非零；warnings/diagnostics sink 为 null 不改变成败。修正把错误 fallback 固化为预期的测试。

### SVG-07 binding 外的 target 被静默跳过

- **方案：** §2.4/§4.3/§4.4、T01/T07。
- **证据：** `src/pagx/runtime/AnimationEvaluator.cpp:257` 对存在但 `!binding.contains(target)` 的节点直接 continue；`src/pagx/svg/SVGAnimationPlan.cpp:292` 只明确报告缺失 target，`:302` 从已过滤 targets 建计划。
- **问题：** target 在 contextDoc 中存在，却不属于该实际 slot binding 时，可能既没有轨道，也没有拒绝或损失诊断。
- **关闭条件：** 选中的有效输入先统一校验 contextDoc、目标类型、binding.contains 和 typed payload；不能依赖后续过滤悄悄丢失。合法无贡献须按方案证明，不能用“没有 binding”伪造 no-op。
- **验收：** F2/F13、A02/A10。双 slot、external 同名、定义存在但未绑定、forward reference、Path point 索引与 image payload；Strict 确定失败，允许的 BestEffort 损失逐项报告。

### SVG-08 Writer false 未完整传播到整体结果

- **方案：** D3、§2.6/§4.10、T11。
- **证据：** `src/pagx/svg/SVGAnimationWriter.cpp:4000` 的跨 Animation Path point 分支只 warning + false；`:4063` Text x/y 分支同样；`src/pagx/svg/SVGExporter.cpp:3387` 等 finish 调用点忽略 bool。还有 transform/filter/sampled d 的类似路径需要一并核对。
- **问题：** false 既用于“无贡献”，也用于“有有效依赖但不能输出”；未写入失败状态时，Strict 可静默冻结为静态输出。
- **关闭条件：** 无轨道/ValidEmpty 与编译失败/能力拒绝分离；所有有效 channel 最终有实际输出或确定拒绝。失败独立于 warning sink，BestEffort 明确记录 action、实例和冻结范围/时刻。
- **验收：** F12/F17、A22。逐发射路径注入不可表达/错误，断言不是成功静态文件；诊断首因准确，不把所有非预算失败统一称为 animation-rejected（现状见 `src/pagx/svg/SVGExporter.cpp:10005`）。

## 6. 实例、Clock、ordered mix 与连续证明

### SVG-09 nested Layer 动画宿主仍用 root 查询

- **方案：** §4.4、T07/T09；目标架构 §3.2/§7。
- **证据：** `src/pagx/svg/SVGAnimationPlan.cpp:434` 的无 scope 查询默认 root；`:470`/`:482` 的 transform/alpha predicate 使用它；`src/pagx/svg/SVGExporter.cpp:9407` 和 `:9658` 据此决定 Layer transform 宿主与基线。
- **问题：** Writer FindBinding 可感知当前实例，但外围宿主判断仍查 root。nested Composition 中有内容的 Layer 可能保留 `<g>` 却不发 transform；alpha/visibility 的初态和合成判断也需逐路径统一。
- **关闭条件：** 宿主、初态、filter/mask/defs 与全部 predicate 都使用当前稳定实例身份，不能仅部分查找带 instancePath。
- **验收：** F2/F10、A02/A19。根没有同名轨道、双 slot 不同 phase/playing、external 同名、Mask/Contour 内实例；验证 actual prepare 与浏览器 seek，不只查 binding 表。

### SVG-10 输出表示未统一完整 Clock 与真实初态

- **方案：** §4.5/§4.6、T07/T08/T10。
- **证据：** `src/pagx/svg/SVGAnimationWriter.cpp:314` 计算 phase，`:428` 只在 gated 路径应用；`:630` values/keyTimes 路径不使用 phase；`:410`、`:620` paused 非 transform/values 分支写 `begin="indefinite"`。文本/filter 变体另有发射路径，见 `src/pagx/svg/SVGExporter.cpp:8716`、`:8943`。
- **问题：** 部分轨道从内容第 0 帧而非 contentFrame(0) 开始；paused 的 set 不自动生效，不能替代静态初始属性。源求值 Clock 正确不等于所有 SVG 表示继承了它。
- **关闭条件：** 所有属性、transform、d、glyph 与状态 gate 使用同一 durationUs/loop/offset/playing 契约；初始属性是完整 t=0 求值；paused 只禁 advance，不禁 apply；不靠 indefinite begin 或模板值冒充初态。
- **验收：** F3/F4/F16、A03/A04。t=0、D/2D、第二周期、正负 offset、Once delay 前、同 slot 同 ID 任一 paused、兄弟独立；每种实际表示都测。

### SVG-11 尾部 Hold 的真实终点事件丢失

- **方案：** §4.6、T08。
- **证据：** `src/pagx/svg/SVGTrackCompiler.cpp:691` 把 Hold 段 endValue 保持为起值，真实 duration 事件在 `:711`；`src/pagx/svg/SVGAnimationWriter.cpp:552` 接受 trailingHold compact path，`:567` 只写各 gate.endValue。
- **场景：** Once keys：frame0=10 Linear、frame30=20 Hold、frame60=30。最后连续区间保持20，但 t=60 真值为30；fast path 可能输出末值20并 freeze。
- **关闭条件：** 连续半开区间与真实 event 值分别发射；终点、Loop 接缝、PingPong 镜像端点不能丢失，不使用 epsilon 假渐变。
- **验收：** F7/F15、A08/A09。key 左右、精确 duration、第二周期；混合 Hold/None/Bezier、空/单/duplicate key，typed 与派生轨道均覆盖。

### SVG-12 跨 Animation ordered mix 被拒绝或遗漏

- **方案：** §4.4/§4.7、T07/T08。
- **证据：** `src/pagx/svg/SVGAnimationPlan.cpp:378` 对同 channel 多写入 Strict 拒绝；`src/pagx/svg/SVGAnimationWriter.cpp:3477` 要求 Layer components 同一 Animation；`:3566` 只要有 matrix 就走 matrix 分支，不组合另一个 Animation 的 component 写入。
- **问题：** All 选择下，A 写 matrix、B 后写 x/rotation 应复用实际 ordered pose/decompose；不同 Animation 的 x/y 也不能无条件视为不可表达。当前既有一律拒绝，也有静默遗漏。
- **关闭条件：** 保留实际顺序/mix，使用 FrameOracle 或可证明的结构分解编译完整表达式；独立 Clock 可分解，有界联合周期受 checked 配额限制；真正复杂/开放场景仍按 B/U。
- **验收：** F14/F18、A05/A20。matrix→component 与反序、跨 Object 合并、z/anchor 例外、不同 easing/mix、多 Clock 正例和条件拒绝。

### SVG-13 动态 d 仍以有限探点代替连续证书

- **方案：** D2、§4.7/§4.9、T08/T10。
- **证据：** `src/pagx/svg/SVGAnimationWriter.cpp:4719` 的 `AppendRefinedShapeInterval()` 只检查端/中点，`:4745` 中点误差达标就接受；`:4931` 用整数帧网格探 topology；Polystar 的 Bezier 还存在固定8段/逐帧结构采样，见 `:4283`。
- **问题：** 中点或整数帧同构不能证明整区间误差/topology；短暂结构事件和区间内误差峰值可能遗漏。部分输出已经是连续 d，不应继续沿用旧报告“全部逐帧 discrete”的描述，但仍不满足 CertifiedG。
- **关闭条件：** 相对源 PathMeasure/getSegment、RoundCorner/boolean 实际算法求连续残差和拓扑稳定性证明；key/jump/fold/结构事件分区，额度耗尽 Failed；候选探点不能充当证书。
- **验收：** A14/A15/A16、F11/F17。非整数时刻、曲线、高速/overshoot、接触/退化事件；重建证书，并故意破坏算子/端点让验证失败。

### SVG-14 transform 证书不等于文档空间几何误差

- **方案：** D2、§4.7/§4.8、T08/T09。
- **证据：** `src/pagx/svg/SVGAnimationWriter.cpp:3043`、`:3127`、`:3236` 的 residualBound 主要取 component 残差最大值；`:3331` 的 wrapper bound 仍来自输入 channel，而输出已经过 prefix/delta/decompose。
- **问题：** rotation 的度误差、scale 的无量纲误差不能直接与0.25文档像素比较；大 anchor、远处 geometry、ancestor scale 或 wrapper prefix 可放大误差。需要界定完整 F(t)-SVG(t)，而非各 component 分别达标。
- **关闭条件：** 在实际输出表示和完整 transform chain 下把误差传播到文档坐标；q 覆盖实际序列化、微秒量化、runtime solver/float residual。`FormatNumber()` 把小值钳零的行为也要纳入或消除（`src/pagx/svg/SVGAnimationWriter.cpp:154`），不能制造重复 keyTimes。
- **验收：** A06/A07、ST42、F6/F17。大整数坐标/anchor/scale、不同 easing、singular 区间、长 duration 的近邻时间；检测最终点/轮廓误差与序列化重建，不只检测角度分量。

## 7. Layer、Mask、效果与文字

### SVG-15 Mask 准入和正文排除未按实例统一

- **方案：** §3.1、T02/T05。
- **证据：** `src/pagx/svg/SVGExporter.cpp:3202` 用作者 visible 与 `_doc->nodes` 成员关系判有效，不能证明实际同 root；`:9558` 仅跳过当前 owner 的 child mask，composition/跨父正文路径未统一排除 maskOwner。`src/renderer/LayerBuilder.cpp:1218` 又强制 mask visible；Session missing instance 仍允许后续 native emission，见 `src/pagx/svg/SVGExportSession.cpp:577`。
- **问题：** 同文档但未挂载的 mask 可被导出误应用；跨父/外部实例的 mask 可能漏应用或再次作为正文绘制。作者隐藏语义与 LayerBuilder 强制可见也不一致。
- **关闭条件：** 以实际实例父链、同 root 与源 hasValidMask 规则准入；按 maskOwner 在所有正文路径排除 mask。按方案统一 hidden root 不应用覆盖，不能仅在 SVG 侧保留另一套约定。
- **验收：** ST2/ST3/ST33、C03/C04。hidden root/owner、detached mask、跨父与双实例、external 同名，检查正文无 mask 自身补画以及源参考一致。

### SVG-16 Mask/Contour body 不等价于源 drawLayer/drawContour

- **方案：** §3.1、T05。
- **证据：** `src/pagx/svg/SVGExporter.cpp:2984` 的 mask body 没有处理根自己的嵌套 mask，contents 仍走旧 writer；`:3130` 的 Contour 递归没有 visible/alpha/maskOwner/scroll 等完整过滤；`:9641` 只为纯 stroke 改用 alpha mask，fill+stroke 仍用普通 clipPath。
- **问题：** 后代隐藏/alpha0 的 geometry 可扩大 Contour；fill+stroke 的 stroke 环被漏掉；composition、嵌套 mask、effects/scroll 与最终 prepare 未形成同源路径。
- **关闭条件：** Alpha/Luminance 使用完整源 drawLayer 输入；Contour 使用 OpaqueContext/drawContour 的真实覆盖和后代过滤，stroke/洞保留；Mask 内容也遵守资源/policy/预算/动态宿主契约。
- **验收：** ST3/ST4、C04、A19/F10。彩色 Luma、fill+stroke 环、evenodd 洞、hidden/alpha0 后代、scroll/clip、composition 和嵌套 mask；不只断言 def 存在。

### SVG-17 Style/filter 阶段、顺序与输入错误

- **方案：** §3.7、T05/T09。
- **证据：** `src/pagx/svg/SVGExporter.cpp:2867` 先 filters 再 styles；`:2695` 按 drop/source/above/inner 类型聚合；`:2598`、`:2624` 的 style 固定读取 SourceAlpha，未形成独立阶段输入或完整 style blend。
- **场景：** BlurFilter + DropShadowStyle 应让 blur 作用于包含 style 的完整前一阶段；同属 Above 的 NoiseStyle/InnerShadowStyle 换序也应有源语义差异，不能按类型重排。
- **关闭条件：** Below→content/children→Above→foreground→ordered filters→外层合成；每一步读取完整前 output 并更新 alpha/offset/bounds。style blend/excludeChildEffects 与 filter 独立；spread/behind 复用源 contour/SpreadUtils，不能仅凭 feMorphology 标签宣称等价。
- **验收：** ST6/ST7/ST39/ST40、C08/C09/C10、A12。非交换链、Only/behind 切换、style blend、±spread、child effects 和 foreground；关键区域对照完整源渲染。

### SVG-18 初始有效空 Text 没有 runtime 身份

- **方案：** §3.3/§4.9、T03/T07/T10。
- **证据：** `src/renderer/LayerBuilder.cpp:1953` 若初态 blob 为空直接返回，未执行后面的 TextRuntimeTarget 注册和 wireTextRuntime。
- **问题：** 合法空文本或初态布局无贡献，不等于没有作者 Text。后续 text/font 等动画可能变为非空，却没有 TextHolder/target 接收写入；已有 clearTextBlob 只覆盖“先有后空”，不补“先空后有”。
- **关闭条件：** 保留 Text 身份/position 与真实写入入口；ValidEmpty 清 blob/anchors/invalidate，失败传 Session，不能保旧 glyph 或 fallback 原文。
- **验收：** ST29、A17/F13。空→非空→空、Hidden 全丢与恢复、TextBox 共享 holder、glyph数变化/default anchor、真实字体失败。

### SVG-19 Base/Overlay 重复推进 glyph ordinal

- **方案：** §2.2/§3.4/§4.9、T02/T03/T10。
- **证据：** `src/pagx/svg/SVGPreparedEmitter.cpp:138` 的 TakeGlyphOrdinal 按 geometry 推进整个 blob；`:2222` 每次 emitGlyphs 都调用；`:2395` 按 paint 分支循环，在 `:2427` 再次调用 emitGlyphs。
- **问题：** 0<w<1 时 Base 与 Overlay 应消费同一 glyph 范围，但第二 paint 分支从下一个 ordinal 开始。静态外观可能仍正确，leaf key/data-glyph 与动画匹配已错位。
- **关闭条件：** glyph 序号按源 geometry/run 消费一次，paint role 不推进序号；跨帧身份按实际实例、geometry/copy lineage、paint/role 和 glyph 关联，不能依赖变化的 styled-run 划分。geometryOrdinal 已存在，不机械照搬旧G3“缺字段”的结论。
- **验收：** ST21、A18/F8/F17。Base/Overlay 的同 glyph 身份、多个 Painter、多个 styled run、副本、颜色权重0/0.5/1、逐glyph transform/alpha，实际轨道命中且分支顺序正确。

### SVG-20 Repeater 最大副本数漏 overshoot

- **方案：** §4.8/§4.9、T08/T10。
- **证据：** `src/pagx/svg/SVGAnimationPlan.cpp:406` 的 MaxRepeaterCopies 只 CollectFrames 并求 key/边界值；`src/pagx/svg/SVGExportSession.cpp:495` 用它预建可达副本。
- **问题：** copies 在 key 之间 Bezier overshoot 超过端点最大值时，运行时需要更多副本，SVG 的预建几何/轨道不够。结构事件也应按真实 ceil(copies) 边界处理，不量化为整数帧。
- **关闭条件：** 全区间上界和整数 crossings 由证书确定，受共享额度限制；保真实 fractional ramp、copyOrder、offset/幂和 alpha，与 Painter/color 动画联合编译。
- **验收：** ST24、A16/F17。1→3且区间 overshoot>3 的合法曲线、整数边界两侧、Below/Above、末副本alpha、不同 paint easing、负底非法幂；不能靠增大固定副本数或逐帧字典掩盖问题。

### SVG-21 Native 准入没有完整字体/塑形等价证明

- **方案：** D5、§3.3、T03/T06。
- **证据：** `src/pagx/svg/SVGPreparedEmitter.cpp:1793` 已检查全部 glyph 的平移/advance，因此旧报告“只检查首glyph”不再适用；但未核查实际 Typeface/fallback 与输出 family/style，`:1884` 仍写作者字体，`:1892` 用名称/faux 推断样式。
- **问题：** 一字一glyph、位置匹配只是在源字体下成立；浏览器重新选择字体/塑形后不保证相同 GID、advance 和 faux 语义。
- **关闭条件：** Native 保原文同时满足目标布局/实际字体等价；不能证明时按 staticPolicy 转正确 Fidelity 并诊断或拒绝。真实 face 与 faux 分开，不用拼 family/name 替代 face 选择。
- **验收：** ST18/ST30/ST36、C12/C13。缺字 fallback、真实 style×faux、空白/tab、BiDi/RTL、justify、稀疏位置；同时验证原文和实际布局，不仅查 `<text>`。

## 8. 资源、预算与剩余动态能力

### SVG-22 owned 快照的色彩、空间与 bounds 未完整闭合

- **方案：** §2.2/§3.6/§4.8、T02/T05/T06；目标架构 §5。
- **证据：** 本地 `../tgfx-svg-export/include/tgfx/layers/VectorDraw.h:108` 的颜色快照没有独立 colorSpace 信息；`:191` 的 draw 有 matrix/provenance，但多类 bounds 尚未成为完整关联产物。`src/pagx/svg/SVGPreparedEmitter.cpp:426`、`:573` 为部分 P3 语义回读作者颜色/stop。
- **问题：** 冻结 RGBA 不等于冻结实际色彩语义；layout/paint-fit/ink-coverage/sampling 不可共用一个 bbox。缺完整空间信息时，也不能从 singular final matrix 逆推 captured 空间。
- **关闭条件：** 在源 prepare 冻结实际 typed paint/resource/colorSpace 和所需空间链；多类 bounds 作为 owned 记录或会话关联产物分别保存，不要求全部塞入同一公开类型。shape fit 按含控制点的 Path bounds，glyph fit 按 prepare tight bounds。
- **验收：** ST25/ST42/ST45、C05/C17、A11。先保留frame再求下一frame、P3/mixed/透明内部、远控制点、stroke扩展与fit分离、captured前后零缩放；缓存不后读可变作者paint。

### SVG-23 旧资源/Pattern 入口未消费统一已验证结果

- **方案：** §2.5/§3.6、T01/T06。
- **证据：** `src/pagx/svg/SVGExporter.cpp:386` 的 GetImageHref 有直接嵌入bytes/URI的路径；`:1824` 只取PNG尺寸；`:1830` Repeat分支按原图像素tile，未统一 matrix后fit；`:1873` rotation/skew/负scale可退回未经fit的单图表示。
- **问题：** 已有严格ResourceResult/helper，但旧消费者仍可只按MIME/URI存在判断；href、尺寸和实际runtime资源未总是来自同一结果。Repeat/Decal双轴、非PNG、fit及六sampling尚未全链闭合。
- **关闭条件：** supplier完成后，所有实际消费者按各自优先链获得同一个已验证结果；GPU-only在正确context读回，不回模板假成功；原图片与新增效果patch区分，无法原生等价按policy完整bake或拒绝。
- **验收：** ST14/ST15/ST19/ST37、C18/C19。四真实格式/损坏流、红data蓝runtime、bitmap glyph独立链、external、16tile×4fit×6sampling、透明边/放缩；不能自动联网猜资源或泄漏未供应路径。

### SVG-24 共享预算与分配前消费存在缺口

- **方案：** §2.6、T01/T05/T08/T11。
- **证据：** `src/pagx/svg/SVGExporter.cpp:5601`、`:5653` 只检查单次raster像素上限，不累计consume；`:5617`、`:5668` 在渲染/编码后扣EncodedBytes；`maxCommonPeriodSegments`在`:9731`回填默认值，但没有实际消费点。prepared的`:666`（`src/pagx/svg/SVGPreparedEmitter.cpp`）已有RasterPixels消费，不能把新旧路径混为一谈。
- **问题：** 多次各自达标的bake可累计超过总像素；公开配额可能无效；readback/Base64/输出扩容需要按真实分配计量。XMLBuilder可使用独立预算类型，但必须共享一次会话的额度契约和失败传播。
- **关闭条件：** 所有bake/readback/decode/encode/子Writer/轨道引用统一配额，checked add/multiply，分配前消费；0为有限默认值，不是无限。每个公开预算有真实拒绝站点，提升额度不能放宽误差或截断输出。
- **验收：** ST16、C23/A22。多次bake累计、乘性copies/glyph/points、编码及Base64膨胀、联合周期段数、输出字节、单边/depth、无draw但发生分配；逐站点耗尽必须Failed，不仅检查无PNG。

### SVG-25 descriptor 不是统一实际校验入口

- **方案：** §5/T11、F17；目标架构 §7.1/§10。
- **证据：** `src/pagx/svg/SVGCoverageLedger.cpp:330` 根据note字符串推断部分capability；`:400` 查询时拼descriptor；`src/pagx/svg/SVGAnimationWriter.cpp:3688` 只有部分属性路径调用descriptor，transform/opacity等仍保留独立判断。
- **问题：** 30类/175项登记和ledger自洽不代表每个实际consumer/representation执行同一前置、N/G/B/U及拒绝规则；表外image也不能silent default。
- **关闭条件：** 一份descriptor统一schema、消费者前置、representation、算子条件、能力分类和原因码；Plan与所有实际发射点校验它，能力说明从同源数据生成，不再保留旁路白名单。
- **验收：** ST32、F17/A22。新声明/未分类有效项阻断；逐通道实际apply/prepare/output或条件拒绝双向核对；有效N/G基础与联合正例不以全部拒绝替代。

### SVG-26 动态依赖、有限结构与多 Clock 能力未交付完整正例

- **方案：** §4.8/§4.9、T09/T10。
- **证据入口：** `src/pagx/svg/SVGExporter.cpp:7780` 文字轨道、`:8354` 文字变体、`:8804` filter变体；`src/pagx/svg/SVGAnimationWriter.cpp:4763` 复杂d；`src/pagx/svg/SVGCoverageLedger.cpp:400` 有表外Path处理，没有相应image字典出口。该项是能力闭合清单，不把所有分支一律判未实现。
- **仍需交付：**
  1. source/stop/gradient/effects、最终全部alpha、动态fit/bounds、Mask/foreground/bake的联合dependency closure；static patch内部变化不能冻结。
  2. 稳定d、Polystar/Trim/Round/boolean结构事件，按完整FrameOracle证明连续区间。
  3. 七shaping、13 Modifier、6 Selector、TextPath、glyph数与paint拓扑共同求值；连续fontSize/letterSpacing不能以有限采样认证。
  4. 有限copies/pointCount及已供应image字典；ImageRef和宿主PAGImage payload在源边界真实resolve，不能假设写入成功。
  5. 可分解/有界联合周期的多Clock正例；真正复杂合成B与未知宿主U保留确定拒绝。
- **关闭条件：** 每类承诺N/G提供有效基础和联合正例、完整依赖、实际输出及证书；MB仍禁用，不用PNG帧序列/全部拒绝/逐帧矢量字典偷换连续能力。
- **验收：** A07/A11—A21、F8/F10/F11/F17/F18；与SVG-10/12/13/14/20/22联合验收，不单独按通道名称统计完成率。

## 9. 验收与修复依赖

### SVG-27 完整验收证据未建立

- **方案：** §6、T12。
- **证据：** `CMakeLists.txt:1190` 动画gate主要只采0.5s（少数0.25s），`resources/cli/svg_browser_anim_certified_cases.json:8` 为单时刻；当前 `.github/workflows/autotest.yml:70`/`autotest.sh` 未运行SVG browser custom targets；`test/svg_browser_gate.js:608` 提供从被测SVG seed witness的路径。
- **问题：** 有固定browser/seek入口，不等于有完整时刻矩阵和独立source witness。SVG自seed可用于后续回归线索，不能作为与源对应关系的唯一证据。局部C++证书破坏/预算测试已有，但尚不足以满足全矩阵。
- **关闭条件：**
  - 全部ST1—ST46、F1—F18、C01—C24、A01—A22、TP01—TP16有直接检测；175通道逐项分类并用实际正例/条件拒绝核对，不只增加编号引用。
  - 同状态来源、同根选择/实例/资源/字体/画布/色彩的source reference；固定匹配Chromium、立即pause后seek，等字体/image/绘制提交。
  - t=0、keys左右/内部、终点、接缝、第二周期、offset/paused/topology完整矩阵；预期可见非空、透明真透明，轮廓/glyph/关键区域直接检查。
  - 证书与序列化重建、故意破坏算子/端点/对应关系负例；分配站点预算注入、write/flush/close/rename失败、并发temp归属、null sink成败等价。
  - 共享glyph/layout/resource/modifier同时覆盖tgfx/runtime和SVG/PPT/HTML；独立import/export验证，不只round-trip双方互证；门禁进入实际CI。
- **限制：** 不篡改或接受受保护截图基线制造通过；本文不授权任何基线更新命令。现有ToFile事务应保留，缺少的并发/故障测试不等于temp/atomic rename未实现。

### 建议依赖顺序

| 阶段 | 主问题 | 前置与交付边界 |
|---|---|---|
| 正式依赖与硬边界 | SVG-01、06—08、24 | 同版本源码/链接可复现；先停止假成功和静默丢失，建立失败/预算回归 |
| 统一owned状态与最终绘制 | SVG-02—04、18—19、21—23 | private layout、有效空身份、typed paint/资源/稳定叶子；补正例后删除SVG第二解释器 |
| Layer完整合成 | SVG-05、15—17 | 依赖owned geometry/paint/资源；Mask/effects/3D/bake按源阶段闭合，patch仅替换已消费范围 |
| 实例与完整Clock/mix | SVG-09—12 | 使用前述私有actors和稳定身份；所有表示共享clock，事件与ordered pose一致 |
| 连续证明与有限结构 | SVG-13—14、20、26 | 统一FrameOracle、实际输出、完整空间/依赖；区间证明驱动细分与额度，不能依赖有限探点 |
| 单一能力与统一验收 | SVG-25、27 | descriptor贯穿前述实际路径；结构/源语义/browser/失败和干净依赖验收一起关闭 |

测试随修复补充，最终统一验证完整授权范围；表内阶段是技术依赖，不要求按阶段降级契约或逐项询问是否继续。实际修复范围仍由对应会话用户指令确定。若必须偏离开发方案，应先明确障碍和涉及条款并重新确认，不能静默用简化算法替代。

### 验证命令与记录口径

本轮文档整理不执行下列源码验证。后续修改代码时，按项目规则先格式化再启用全部测试模块构建：

```bash
./codeformat.sh 2>/dev/null; true
cmake -G Ninja -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -B cmake-build-debug
cmake --build cmake-build-debug --target PAGFullTest_OpenGL
./cmake-build-debug/PAGFullTest_OpenGL
```

需调试本地tgfx时使用独立构建目录，保留正式锁定依赖的干净复现验证：

```bash
cmake -G Ninja -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -DTGFX_DIR=../tgfx-svg-export -B cmake-build-debuglocal
cmake --build cmake-build-debuglocal --target PAGFullTest_OpenGL
```

固定浏览器门禁入口：

```bash
cmake --build cmake-build-debug --target SVGBrowserTest
cmake --build cmake-build-debug --target SVGBrowserTextTest
cmake --build cmake-build-debug --target SVGBrowserAnimTest
cmake --build cmake-build-debug --target SVGBrowserAnimCertifiedTest
```

这些目标存在不等于现有用例已覆盖完整方案矩阵。运行前必须完成SVG-01并确认实际源码/二进制版本；不能在同一工作区并行运行不同后端。测试非零返回要读取根因，不重复执行同一失败命令，也不改基准掩盖差异。

每项关闭需记录修复基点、输入、source参考、实际输出、命令与退出状态、连续证书/像素证据和影响的共用消费者；未执行检查明确标为未执行。本文为本次优先发现清单，不是全部潜在缺陷清单；完成这些项仍需按完整开发方案验收。
