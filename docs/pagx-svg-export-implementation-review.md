# PAGX → SVG 实现覆盖与预期偏差评审

## 1. 评审范围与结论

- libpag 评审基点：`c7f60bb26`，分支 `feature/lifengdy_svg_export`，跟踪文件无未提交改动。
- tgfx 本地开发基点：`ebf1543b7`，有未提交补丁；`DEPS`仍锁定`24bcc1109601c3dc849f9b0bba3bda2ee21e439c`。当前行为包含本地依赖补丁，不能仅由libpag提交复现。
- 预期依据：[完整技术方案](pagx-svg-export-development-plan.md)；目标结构见[架构说明](pagx-svg-export-architecture.md)及[类图](pagx-svg-export-architecture.html)。本文独立记录实现评审，不改变方案契约。
- 证据层级：读取实际生产调用链及源渲染语义，**未重新构建、运行测试或浏览器采帧**。下列偏差是源码推导，不是本轮实测结果。
- 源码引用相对于`/Users/lifengdy/Desktop/project/libpag`；行号对应上述基点，后续修订须按函数重新定位。

**结论：导出覆盖已较广，但“存在输出路径”不等于“组合语义正确”或“连续保真通过”。** Prepared与旧作者解释路径仍共存，文字与几何动效的完整clock、paint依赖和连续误差要求尚未闭合。

当前反射账本175项中，148项Supported、27项Planned。该统计包含采样输出和条件限制；不能解释成148项完整验收通过，也不能以类型级Supported掩盖实例级失败。

## 2. 已接通的主要能力

| 范围 | 生产代码已有能力 | 尚不能据此保证 |
|---|---|---|
| 会话与准备链 | `ToSVG`创建Session，准备初态，部分内容交PreparedEmitter；实例、draw和资源有独立记录 | 全部内容均经唯一prepare出口，或布局完全私有 |
| 基础静态图形 | Rectangle、Ellipse、Path、Polystar、多Painter、部分Group组合 | 任意嵌套、modifier顺序及全部paint组合正确 |
| 静态文字 | Native原文、WOFF2、轮廓、bitmap、TextBox，以及TextModifier/TextPath出口 | 全scope沿线求值、全部字形位置、后置paint modifier及Native容差 |
| 描边和modifier | 内外描边clip/mask或band、adaptive dash、Trim/Round/Merge、预整形文字转几何、Repeater副本 | 所有静动组合共用相同最终draw |
| 图片与颜色 | 五态资源、runtimeImage快照、gradient/stop、Pattern采样与fit、P3处理 | 所有旧入口遵守policy、资源和预算契约 |
| Mask与效果 | Alpha/Luminance/Contour、scroll、常规模糊与阴影、背景效果静态整景bake | 所有相对空间、filter链输入、最小闭合作用域和动态bounds正确 |
| 实例与时间 | Default/Named/All、Composition独立binding、offset/pause、有序apply、随机访问帧及文字flush | 所有输出轨道继承同一clock，而不是只求值阶段正确 |
| 基础动效 | 变换、可见性、alpha、颜色、线宽、渐变参数、部分effect及CompiledTrack | 全部轨道均有连续证书 |
| 动态几何和副本 | 多源d、Merge与Trim/Round/Polystar组合、Repeater变换和alpha、pointCount变化 | 连续拓扑事件、复杂副本与Painter同时动画 |
| 动态文字 | 七shaping、13 TextModifier、6 Selector已有采帧轨道或状态字典 | 跨零paint拓扑、多clock和全部混合组合 |
| 工程接口 | typed校验、共享预算、descriptor、CLI策略、独占临时文件与原子替换 | 全站点预算及故障矩阵、干净依赖复现和全量验收 |

主要入口：
- 内容选择与发射：`src/pagx/svg/SVGExporter.cpp:8995`。
- PreparedEmitter构建：`src/pagx/svg/SVGExporter.cpp:6112`。
- 实例帧求值：`src/pagx/svg/SVGExportSession.cpp:748`。
- Native准入与发射：`src/pagx/svg/SVGPreparedEmitter.cpp:1465`。
- 复杂d轨道：`src/pagx/svg/SVGAnimationWriter.cpp:4674`。
- 反射能力账本：`src/pagx/svg/SVGCoverageLedger.cpp:31`。

以下近期修复不再作为缺陷：glyph跨run身份、整shaped-run输出、Native输出原文、aligned glyph band及glyph重复平移。

## 3. 尚未闭合的功能

| 缺口 | 方案目标 | 当前边界 |
|---|---|---|
| 唯一绘制出口 | 全部文字、Group、Mask和动效消费源最终prepare，删除SVG第二套作用域解释器 | `canEmitPreparedContents`仍限制节点和内容动画；未命中时走旧`processVectorScope` |
| 私有布局 | 导出布局、字体及glyph状态由会话持有，不写共享作者/cache | `ToSVG`仍调用原document布局，私有actors不能代替私有布局 |
| 完整文字组合 | shaping、Modifier、Selector、TextPath、paint和字形数变化共同求值 | 状态字典与逐glyph轨道仍有组合限制，Base/Overlay变化未完全支持 |
| 多clock与副本组合 | 有界多clock表达式、Repeater与Painter动画完整组合 | 部分路径要求兼容clock，嵌套动画Repeater及同属性组合仍拒绝 |
| 连续几何与拓扑证明 | 源Trim/Round/boolean输出误差、结构事件及区间内稳定性均有证书 | 复杂d仍以逐帧discrete输出；有限样本不能证明连续误差 |
| 有限换图 | 已供应ImageRef字典的正确payload、资源与离散image输出 | 完整换图字典出口尚未闭合 |
| 效果与背景范围 | ordered effects、独立输入、完整bounds、最小完整闭合作用域替换 | 整景bake已有，但不等于局部阶段消费计划；部分阴影和Noise仍是近似路径 |
| 正式依赖与验收 | 同版本tgfx源码/锁定依赖、全部结构/语义/browser矩阵可复现 | 依赖仍靠dirty补丁，本轮无新全量验收证据 |

定位：`src/pagx/svg/SVGExporter.cpp:6099`、`:9305`；完整要求见方案第2、3.7、4.5—4.9、6节。

**不属于本方案缺失承诺的内容：** MB位图帧序列明确禁用；真正动态Glass/backdrop、非等价Noise等B场景在Strict下拒绝，开放宿主历史为U。另一方面，合法N/G输入的算法未实现或组合被一律拒绝，仍是需要补齐的功能，不能重新归为B/U交差。

## 4. 已实现但不符合预期的行为

### R01：旧文字出口未消费后置paint modifier

- **位置：** `src/pagx/svg/SVGExporter.cpp:5791`、`:5885`；旧入口选择见`:6099`、`:9049`。
- **场景：** 有完整glyph数据的`Text → 蓝色Fill → 红色TextModifier`，在旧文字路径导出。
- **实际逻辑：** 遇Fill立即`emitGeometryWithFs`，随后Modifier才调用`ApplyTextModifierPaint`；已经写出的draw不能更新，后置覆盖失效。
- **预期：** 方案第3.4节要求所有modifier完成后，由存活Painter准备最终Base/Overlay分支；不能先输出旧整段Fill。
- **验收：** 权重0/0.5/1，Fill前后各有Modifier，多Painter与gradient/pattern base；直接对照tgfx分支顺序及预乘RGBA。

### R02：TextPath force按每个Text分别排版

- **位置：** `src/pagx/svg/SVGExporter.cpp:5892`、`:5911`。
- **场景：** 同scope两个Text，各一个glyph、advance=20；水平路径长100，force=true，首尾margin=0。
- **实际逻辑：** 循环中为每个Text单独构造glyph列表并调用`ApplyTextPathToGlyphs`，两个单glyph都排到anchor x=10。
- **预期：** 方案第3.5节要求整个scope一次求值，两glyph参考anchor为10/90。
- **验收：** 多Text、多Font、不同advance、非恒等M和后置Painter，并复用TP01—TP16。

### R03：Native准入没有验证全部实际glyph布局

- **位置：** `src/pagx/svg/SVGPreparedEmitter.cpp:1482`、`:1551`。
- **场景：** 单run原文`AB`，实际glyph平移位置为0/100，Native模式。
- **实际逻辑：** 仅检查首glyph的线性变换和部分轨道条件，随后发射整段原文；第二字由浏览器重新塑形/排版，实际位置未保留。
- **预期：** Native保原文本身是正确行为，但方案第3.3节还要求布局差异满足所选policy；超过容差应转正确Fidelity并诊断或拒绝。
- **验收：** 稀疏positions、后glyph旋转/缩放、多run及字体替换；检查原文保留与实际位置，不仅断言`<text>`存在。

### R04：逐glyph动画没有贯通源clock

- **位置：** `src/pagx/svg/SVGPreparedEmitter.cpp:882`、`:947`、`:1027`。
- **场景：** TextModifier位置动画使用Loop，或所在实例带非零offset、paused。
- **实际逻辑：** glyph轨道主要保存keyTimes/values/duration，直接发射`fill="freeze"`；没有完整loop/phase/paused编排。Loop播放一遍后停在末值，不随源clock重复。
- **预期：** 方案第4.5—4.6节要求真实t=0、offset、Once/Loop/PingPong接缝及暂停求值贯穿所有轨道。
- **验收：** 第二周期、D/2D接缝、正负offset、paused；另检查filter变体的PingPong时长和事件方向（`src/pagx/svg/SVGExporter.cpp:8513`）。

### R05：文字动效分支漏掉有效Painter动画

- **位置：** `src/pagx/svg/SVGExporter.cpp:7503`、`:7652`、`:7792`。
- **场景：** glyph旋转动画与同一Fill.alpha从1到0.5同时生效，进入prepared文字轨道分支。
- **实际逻辑：** hasPaint主要由TextModifier paint字段设置；采集opacity只取glyphAlpha。源帧已经应用的Painter因子没有完整进入输出表达式，可能只输出旋转而fill-opacity不变。
- **预期：** 方案第4.8节要求scope/Painter/color/glyph全部alphaFactors和ordered writer联合编译。
- **验收：** 三种alpha因子不同easing同时变化、零起点、资源颜色alpha、Base/Overlay和副本alpha；不能仅检查FrameOracle值正确。

### R06：连续Trim/Round变化以逐帧离散成功输出

- **位置：** `src/pagx/svg/SVGAnimationWriter.cpp:4674`、`:4881`。
- **场景：** 长100直线，Trim.end从0.2到1，duration=60、线性插值。首个半帧的连续端点应前进约0.67像素。
- **实际逻辑：** topologySensitive轨道每整数帧求值，再整体`discrete`。半帧仍使用上一帧路径，误差约0.67像素，超过方案0.25像素要求。
- **预期：** 方案第4.7—4.9节要求结构事件分区，区间内连续输出并证明相对源截段的误差；逐帧成功不能冒充CertifiedG。
- **验收：** 非整数时刻、长路径、高速参数、曲线及boolean接触事件，并核验区间证书。超预算已改为明确拒绝，不再报告旧“增大步长后成功”问题。

### R07：串联阴影固定读取原SourceAlpha

- **位置：** `src/pagx/svg/SVGExporter.cpp:1880`、`:2445`、`:2455`。
- **场景：** 连续两个DropShadowFilter，均shadowOnly=true、blur=0、offsetX=20。
- **实际逻辑：** currentSource虽推进，生成后一个阴影仍固定读取`SourceAlpha`，第二次没有作用在第一次的输出上，最终偏移20而不是40。
- **预期：** 方案第3.7节要求每个filter消费前一步完整output，重新提取alpha，并累计outputOffset和bounds。
- **验收：** 两个ShadowOnly、Blur→Shadow与Shadow→Blur、Only切换、累积offset及overshoot；关键区域与源renderer对照。

### R08：VectorOnly被旧pattern入口绕过

- **位置：** `src/pagx/svg/SVGExporter.cpp:1680`、`:1699`、`:1734`。
- **场景：** 非对称图片的Mirror/Clamp图案，VectorOnly且GPU可用；该paint走旧writer。
- **实际逻辑：** 分支未先按policy拒绝新增效果位图，仍调用`RenderTiledPattern`并写新PNG。bake失败还可能告警后继续Repeat/单图近似。
- **预期：** 方案第2.4、3.6节允许原bitmap，但禁止VectorOnly通过defs新增效果PNG；PreserveAppearance执行失败不能变成错误近似成功。
- **验收：** 三policy×Mirror/Clamp/Repeat/Decal、GPU/资源失败及像素/编码耗尽；区分原图片和新bake，不仅检查输出含PNG。

## 5. 修复优先级

| 优先级 | 范围 | 收口方向 |
|---|---|---|
| 先修可观察错误 | R01/R02/R03/R05/R07/R08 | 统一最终draw/paint消费，补真实场景回归；策略旁路和失败传播从入口修 |
| 再闭合时间与连续性 | R04/R06、动态bounds与多clock/拓扑组合 | 共用完整clock和FrameOracle；输出与证书一致，不以逐帧采样代替连续算法 |
| 同时完成结构收口 | 全量prepared、私有布局、完整Mask/effect/资源出口 | 删除第二套作者作用域路径，而不是长期能力分流；保留正确已有实现 |
| 最后完整验收 | tgfx正式修订、descriptor/SDK/CLI、组合与文件故障矩阵 | 同版本干净依赖复现，运行源语义和固定browser门禁；编译或账本统计不代替验收 |

主方案中的完整覆盖基准仍为ST46/F18、C24/A22、TP16及175反射通道。本文的R01—R08是本次优先发现，不是全部潜在问题清单，也不重新定义主方案范围。

## 6. 验证记录与后续评审口径

本次只读检查包括实际主链、相关writer/emitter、源tgfx、能力账本及依赖锁定；未修改源码，未运行新的构建、单测或浏览器。历史测试成功不计作当前基点的完整通过结果。

后续修复应对每项登记：代码基点、实际输入、源参考、导出结果、命令与退出状态、连续证书或渲染证据。输出存在、Supported标记、标签数量或有限时刻通过，都不能单独关闭连续保真问题。

应分别报告：输入/结构正确、实际语义正确、连续误差合格、目标环境像素验证、策略与故障行为、依赖可复现。受保护基准的差异不得通过改基准或放宽断言代替根因分析。
