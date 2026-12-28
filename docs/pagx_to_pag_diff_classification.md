# PAGX → PAG 迁移等价差异分类（2026-12-06）

本文汇总 `PAGMigrationEquivalenceTest.AllSamples` 全量语料的剩余差异，按根因分类并给出证据与处置。
逐轮修复过程见 [pagx_to_pag_plan.md](pagx_to_pag_plan.md) 的 P3-15 记录。

## 一、基线与判据

- 语料：282 个样本文件，**166 个可解码**（其余为仅单端可用的素材）。
- 采样：每个样本 6 帧（跨全时长均匀分布），共 1032 帧。
- 判据：
  - **逐像素通过**：单通道差 = 0（`passedFrames`）
  - **干净样本**：整段无"单通道差 > 64"的像素（`cleanSamples`）
  - **可见差异**：存在单通道差 > 64 的像素（`worstVisible` 为其占比）
- 当前基线：

| 指标 | 数值 |
|---|---|
| 完全通过样本 | 43 / 166 |
| 逐像素通过帧 | 363 / 1032 |
| 干净样本 | 110 / 166 |
| 有可见差异的帧 | 275 / 1032 |
| 失败样本 | 123 = **56 有可见差异** + 67 仅亚可见 |

## 二、分类总览

基线 r49（`eq_r49_b1only_000724.log`）：123 个失败样本 = **56 有可见差异** + 67 仅亚可见。
下表逐样本归因，合计与基线精确对齐（56 + 67 = 123）。

| 类别 | 可见 | 亚可见 | 合计 | 最大残差 | 处置 |
|---|---|---|---|---|---|
| A 规范 / 语义差异 | 5 | 0 | 5 | 9.30% | 不复刻，记录 |
| B 字体 / 排版差异 | 7 | 0 | 7 | 2.89% | 保留现状（替代方案经实测更差） |
| C 引擎级栅格化 / 采样 | 41 | 59 | 100 | 3.89% | 接受，随 tgfx 版本受益 |
| D legacy 历史缺陷 | 1 | 0 | 1 | 5.85% | 不复刻 |
| F 已诊断未修复（迁移逻辑） | 0 | 3 | 3 | maxDelta 36 | 待修 |
| G 未逐样本归因（待补） | 2 | 5 | 7 | maxDelta 62 | 待归因 |
| **合计** | **56** | **67** | **123** | | |
| E 已修复（归档） | — | — | — | — | 见 plan 文档 P3-15 |

C 类按子项拆分：

| 子项 | 可见 | 亚可见 | 合计 |
|---|---|---|---|
| C1 合成层次 | 1 | 0 | 1 |
| C2 滤镜输入分辨率（已修复，残余亚可见） | 2 | 2 | 4 |
| C3 图像 / 序列缩放采样 | 10 | 7 | 17 |
| C4 形状 / 路径抗锯齿 | 15 | 4 | 19 |
| C5 模糊 / 发光 / 滤镜核精度 | 12 | 12 | 24 |
| C6 渐变插值精度 | 0 | 31 | 31 |
| C7 mipmap / 滤镜 spread | 1 | 0 | 1 |
| C8 引擎级取整 / 已修复项残余 | 0 | 3 | 3 |
| **C 小计** | **41** | **59** | **100** |

C8 收录 3 个 maxDelta ≤ 62 的纯取整残余：`AlphaTrackMatte`（61，track-matte residual verification 轮次判为
rounding）、`editImageLayers` 与 `texture_bottom_left`（各 1，mask-before-filters 轮次修复后的残余）。

### F 已诊断未修复（3 个，均亚可见）

**嵌套组合时间映射**（`plan.md` P3-15 chaoli diagnosis round 定位，**已诊断未修**）：
`chaoli`（maxDelta 36）、`vt_tianmigaobai`（35）、`vt_shiguangguijifinal`（35）。
根因在子合成 `contentFrame` 映射（PAGX scene clock vs legacy `PAGLayer`/`PAGComposition` layerFrame 链）：
帧 0 与窗口末尾收敛、中段发散；逐个 A/B 移除迁移通道均不改变帧 180 的差异，证明不在任何已迁移通道上。
`vt_shiguangguijifinal` 另有 whole-source filter round 记录的"后续帧仍缺白色照片卡"。
与 chaoli 同机制的 video-family 样本一并挂在此项。

### G 未逐样本归因（7 个，待补）

| 样本 | 可见/亚可见 | 残差 | 已知线索 |
|---|---|---|---|
| replace | 可见 | 0.00%（maxDelta 87） | 可编辑内容等价轮次后残余（`plan.md` L306：11.9% → 0.013%） |
| replace2 | 可见 | 0.00%（maxDelta 85） | 同上（81% → 0.057%） |
| test | 亚可见 | maxDelta 62 | 反相遮罩样本（matte-emptiness / inverted mask 轮次） |
| editableTextLayer | 亚可见 | maxDelta 62 | 同上；可编辑文本轮次后 text edit 已 0 可见像素 |
| error_2 | 亚可见 | maxDelta 44 | 单位修复轮次（1.75% → 0.11%）后残余 |
| error_0 | 亚可见 | maxDelta 28 | 同上（2/6 → 5/6 帧） |
| wz_mvp | 亚可见 | maxDelta 37 | 三份文档均无记录 |

这 7 个样本的**当前残余根因**尚未逐样本确认，上表"已知线索"只记录历史轮次触及过它们，
不等于对当前残差的归因。归因前不要据此外推。

## 三、A 规范 / 语义差异（PAGX 规范与 legacy 行为不同）

### A1 TextAnimators_ScaleRotationOpacity — 9.30%

残差分解为三部分（同一测试帧，1280×720）：

| 子项 | 贡献 | 证据 | 判定 |
|---|---|---|---|
| 文字背景不跟随 TextModifier | ≈3.84pp | f0 白区：legacy y160-293 **x89-723（宽 634）**，迁移 y140-223 **x70-515（宽 445）**；634 ≈ 445×1.5（scale）的水平投影 | 规范：`backgroundColor` 画在 "text block bounds" 内（spec 6.x Text 表），PAGX 为布局期静态几何；legacy 在 `ApplyToGlyphs` 之后用逐字形矩阵重建（`TextRenderer::RenderBackgroundPath`） |
| 竖排 TextModifier 变换空间 | ≈2pp | 同文档**横排框文本 0.00%**（区域），竖排 10.4%；竖排 position 符号变体在 10.6%-19.0% 间摆动 | legacy 竖排排版在旋转 90° 的框架内应用变换，PAGX 在未旋转空间应用 |
| 点文本布局残差 | ≈2pp | 区域 44.8%，但红字形面积只差 10%（legacy 32744 vs 迁移 36219 px），位图偏移仅 25 行 | 静态背景 + 小布局残差 |

排查记录：曾用 tgfx `TextModifier` pivot 探针（绕字形中心 → 绕文本原点）验证，指标无变化，且 `TextModifier::apply` 不在该路径上被调用；探针已还原。

### A2 TextPathFull — 5.25%

路径文本的 **forceAlignment 间距公式两端等价**（legacy 的 `abs(pathLength + lastMargin - firstMargin)` 与倒置区间的负间距分支，展开后与 tgfx 的 `(pathLength + lastMargin - firstMargin - totalAdvance) / gaps` 数值相同），firstBaseLine 也已正确折算（legacy 的 -135.21 → 框相对 39.8）。

逐层删除探针显示残差**均匀分布在 7 个文本层**（每层 0.1-0.26pp，而非集中在单层），因此主因是**字体 advance/字形覆盖差异沿路径被放大**（legacy 提示步进 `getAdvance` vs PAGX HarfBuzz 步进，与 TEXT04/test_VerticalText 同源），叠加每层的基线/亚像素残差。

另有一处**未触发**的实现差异：非闭合路径的字形偏移超界时，legacy 对所有路径做 `fmod` 环绕，tgfx 只对闭合路径环绕、非闭合沿端点切线延伸。tgfx 探针实验（非闭合也环绕）在本样本无变化（字形未超界），已还原。

**旋转模式差异（2026-12-06，新发现）**：探针确认 legacy 的 Text::MakeTextRun 只从每个 glyph 的
totalMatrix 取平移，旋转来自 noTranslateMatrix（第一个 glyph 的矩阵），因此**整个 textRun 共用
一个旋转角**——实测 TextPathFull 的 7 个文本层里有 5 个的 textRun->matrix 带旋转，从轻微
[1.18 0.02; -0.03 1.51] 到 90° [0 -1; 1 0] 和约 120° [-0.50 -0.86; 0.86 -0.50]。迁移后的
路径文本走 tgfx::TextPath，PlaceGlyphOnCurve 按每个 glyph 所在位置的曲线切线**逐字旋转**
（TextBlob 为 RSXform，positioning=2）。弯曲路径上所有字形角度都不同，这是 5.25% 的主因之一
（此前只归为字体 advance 沿路径放大）。复刻需在 PAGX 规范增加旋转模式字段（legacy 用首个
glyph 角度）或由迁移器预烘焙位置，属跨层改动。

### A3 TextAnimatorX7 — 1.73%

wiggly selector 在 PAGX 规范中无对应节点，迁移器告警（`UnsupportedColorSource`，"wiggly text selector not migrated"）并丢弃该 selector；残留差异来自被丢弃 selector 的本应作用。不复刻。

### A4 data_vector — 0.36%

差异只在 **AlphaInverted 图像遮罩 + 逐帧 draw** 时出现：

| 驱动方式 | 黑带（f20） |
|---|---|
| 1 次 advance + 1 次 draw | 113 行（≈ legacy 112） |
| 20 次 advance 无中间 draw + 最终 draw | 113 行 |
| 20 次 advance 每帧 draw | 51 行 |

- 文档与矩阵一致：层 7 的 matrix3D（f20 = scale 1.2003, translate(-107.741, -225.075)）与 legacy matte 矩阵逐位相同。
- 把动画 matrix3D 换成同值静态 2D matrix 结果不变 → 与 3D 通道无关。
- maskType 改 Alpha（clipPath 矢量遮罩）时 stepped 与 single 一致（10 行）→ 只有 inverted 图像遮罩漂移。
- legacy 侧 f20 `matteOn == matteOff == 112`，且非反相 Alpha 变体 band=0（matte 与宿主不重叠），即 legacy 的 matte 光栅落在宿主之外（parented 源层 + anchor 非零的历史行为）。

处置：记为"inverted 图像遮罩与 draw 节奏的交互"已知项。

### A5 LumaTrackMatte — 0.01%

matte 源形状有两个 Fill（纯色 #D4FF44 + 线性渐变），legacy 的 matte 亮度对应纯色（α≈0.866），迁移渲染渐变；全通道恒定 1.61× alpha 比，证明是渐变几何/覆盖差异经 matte 放大。

## 四、B 字体 / 排版差异

### B1 TEXT04 2.89% / B2 test_font 2.25%

**typeface 实例不是差异来源（2026-12-06 实验证伪）**：测试环境的 TestEnvironment 把
resources/font/NotoSansSC-Regular.otf 注册为全局 fallback，探针确认两端实际都用
Noto Sans SC Regular（legacy uid=3 / PAGX uid=1，两份实例）。把 PAGX 的 fallback 改为共享
legacy 已加载的**同一 Typeface 实例**（两端 uid 一致）后，TEXT04 2.89%、test_font 2.25%、
TextPathFull 5.25%、text_layer_scale_mipmap 0.38% 的指标**全部不变**，故实例统一不能改善
等价性，该改动已回退。此前"Noto uniqueID 1 vs 3"的归因只解释了实例重复加载，不解释像素差。

实测改回 legacy 的提示步进后 TEXT04 从 2.89% 恶化到 18.70%，故保留 HarfBuzz 步进。
消除需字形子集嵌入或逐 glyph 位置对齐（数百行级工程），暂不做。

逐像素定位（TEXT04，188×32，带 3.55px 描边）：174 个可见像素中 171 个集中在首字符 "0"（x4-19），其后字符只有 3 个孤立像素。两路 "0" 的墨迹面积（247.0 vs 252.7 px）与 bbox 相同，但质心 x 相差 **0.67 px**（12.08 vs 11.41），其余字符质心差 ≤0.08 px。共享 typeface 后该差值不变，且 alpha 剖面显示同一列顶部覆盖 legacy 18 vs 迁移 135、底部 legacy 到 y25 而迁移止于 y24，即同一实例下字形有约 0.5px 的垂直覆盖差——属文本排版/栅格化的亚像素差（glyph 落点或描边几何），不是字体解析。

**TextBlob 逐 glyph 对比（2026-12-06）**：两端 glyphID、字号（24）、paint 顺序完全一致
（legacy paint0=stroke / paint1=fill；迁移 XML Stroke 先 / Fill 后，等价），但 **advance 策略
不同**：legacy 的 box text 字形间距是整数 13/13/7/24（提示 advance），迁移用 HarfBuzz 浮点
13.32/13.32/6.672。让 box text 也走 hinted advance 后间距完全对齐，但 TEXT04 从 2.89% **恶化
到 18.70%**（test_VerticalText 反而从 0.17% 归零到 0.00%）：legacy 的 TextBlob 位置落在 .5
相位（首个 glyph -88.5），迁移落在 .25 相位（5.25），hinted 后字形覆盖整体错位约 1px。当前的
2.89% 是 HarfBuzz advance 的位置偏差与字形覆盖差**部分抵消**的结果。要真正对齐需复刻 legacy
的 drawX 整数化路径（lineWidth / centerX 的取整规则）并在 tgfx 文本绘制层对齐亚像素 snap，
属文本渲染层改造。

**drawX 整数化实验（2026-12-06，无效）**：legacy 的 drawX 本身没有取整——TEXT04 的
centerX 恒为 0、lineWidth 是提示 advance 的整数和 177，drawX 因此是 -88.5（半像素相位）。
把迁移的居中偏移改成对 line.width 取整（177.312 → 177，起点 5.094 → 5.25，与 legacy 的
box 相对起点完全一致）后，TEXT04 仍为 **2.89%**，test_font / TextPathFull /
test_VerticalText 也都无变化，说明 0.156px 的起点差不是可见差异来源；剩余是**字形覆盖**
（约 1px，迁移更粗），位于 tgfx 文本光栅层，需在 tgfx 内部定位。

**tgfx 文本光栅层探针（2026-12-06，收敛为 GPU bit 级）**：在 tgfx 的 drawTextBlob、
drawGlyphsAsDirectMask、GetGlyphCodec、ComputeGlyphRenderMatrix 四处加探针。注意构建陷阱：
修改 third_party/tgfx 后必须 touch 一个 libpag 源文件强制 libpag.framework 重链，否则探针
不会进入 PAGFullTest（ninja 只重编 tgfx.a，framework 沿用旧对象）。实测 TEXT04：

- 两端都走 DirectMask，没有任何 drawGlyphAsPath 调用；
- 字形位图参数完全一致：'0' 的 stroke 位图 16x22、offset(-1,-20)，fill 位图 12x18、
  offset(1,-18)，全部 9 个 glyph 的宽高与 offset 逐项相同；
- 采样模式都是 Nearest、combinedScale 都是 1.0、atlas brush alpha 都是 1.0；
- 最终 ink bbox 相同（x4..184），glyph device 坐标的 2.85px 差被布局平移抵消。

字形、位置、采样、画笔全部一致，剩余 174 个可见像素差只能来自 **GPU 光栅化/混合的 bit
级差异**，属引擎级不可消除项。

**test_font 归档（2026-12-06，与 TEXT04 同类）**：TTTGBMedium 与 AdobeHeitiStd 都不在系统
字体表（pagx font 查询 not found），两端全部 fallback 到 Noto Sans SC。f80 的差异为纯边缘型
（3x3 腐蚀残留 0%），典型像素两端形状相同、边缘 alpha 相差约 40（左 116 vs 155、右 175 vs
153），即亚像素相位差；f0 的 fauxBold/fauxItalic 段差异 16465 px 但可见仅 11。无独立根因，
走同一条 DirectMask + GPU 混合链路。

### B3 text_layer_scale_mipmap — 0.38%

点文本 tracking=80 在 1.33 缩放下字形覆盖差（边缘为主）。逐像素：两路墨迹 bbox 完全一致
（x292-657 y275-372），但迁移后 alpha>200 像素 4849 vs legacy 4185、半透明像素 3464 vs 4579。

**tgfx 探针修正（2026-12-06）**：整个样本只捕获到**两次**文本绘制，且两次的 maxScale 不同：
一次 maxScale=18.91，7 个 glyph 全部因过大被 DirectMask 拒绝并走 **drawGlyphAsPath（矢量）**；
另一次 maxScale=1.34，7 个 glyph 走 **DirectMask（按 1.34 倍栅格化的位图）**。f10 之后两端
各自复用缓存，不再绘制。即两端文本的光栅化 **scale 和路径都不同**（18.91 矢量 vs 1.34 位图），
这与"迁移 alpha>200 更多、半透明更少"一致（矢量缩放的边缘更锐利）。18.91 只能来自 f0 的缩放，
而 f0 时 layer alpha=0；说明一端在 alpha=0 时仍按 f0 的巨大变换构建文本图形，另一端在首次可见
的 f10 才构建。属引擎级缓存/光栅化时机差异，迁移层不复刻。

### B4 test_VerticalText 0.17% / test_TextDirection 0.01%

竖排排版 advance/列位置的亚像素差。

### B5 rangeSelector-shape 0.11% / RangeSelectorTriangleAnimations 0.04%

RangeSelector 影响下的字形边缘灰阶（字体实例 + AA 叠加）。

## 五、C 引擎级栅格化 / 采样（迁移逻辑正确，两端渲染器不同）

### C1 合成层次 — feature_all 3.89%

legacy 逐元素与父画布混合（重叠区累加），tgfx 对非 SrcOver 混合强制离屏隔离（重叠区不累加）。
属合成模型差异，需 tgfx 行结构级改造，接受。

### C2 滤镜输入分辨率 / 采样 —— 已修复（2026-12-06）

legacy 的滤镜输入尺度是
`clamp(snap_1_20(设备scale × Π effect.getMaxScaleFactor), limit)`，limit 对 Image 层为 1.0；
tgfx 只用设备 scale。现在 tgfx `Layer` 增加 `setFilterScale(scale, limit)`，离屏密度按
legacy 规则计算（1/20 向上吸附 + 上限），PAGX 构图时按 CornerPin 四边形/图层尺寸给倍数、
按"单矩形 + 图像填充"给 1.0 上限。

| 样本 | 修复前 | 修复后 |
|---|---|---|
| corner_pin_scale | 可见 1.30%，max 178 | **可见 0，max 55，diff 9.34%→5.62%** |
| cornerpin | 可见 0.25%，diff0 22.77%，max 160 | 可见 0.18%，**diff0 0.29%**，max 102 |
| cornerpin-bulge | 可见 0.35%，diff0 22.87%，max 235 | 可见 0.36%，**diff0 0.29%**，max 235 |

cornerpin / cornerpin-bulge 剩下的可见差是四边形边框 1px 覆盖差（legacy alpha 212 vs 迁移 147），
属滤镜输出四边形几何的亚像素差，与本项无关。

### C3 图像 / 序列缩放采样

| 样本 | diff0（面积） | 可见 | 说明 |
|---|---|---|---|
| vt_haokan | 60.9% | 0 | 序列位图缩放到画布的重采样 |
| GaussianBlur_NoRepeat_Clip | 87.2% | 0 | 同上（maxDelta 5） |
| video_composition_filter | 30.3% | 0 | 同上（maxDelta 49） |
| complex_test | 15.9% | 0 | 同上（maxDelta 58） |
| scale / repeat / repeatInverted | 37.7% | 0.15 | 序列视频（468x832）缩放到 720x1280 画布的重采样，全屏 52-163 级微差，无结构性错位 |
| RGB / test_scale / test_repeat / test_repeatInverted | 0.28% | 0.33 | 图像 fit 的上下边界行（row 0 / row 720）各 1 行取整差：legacy 把 720 行图铺成 721 行（两端半透明 223），迁移保持 720 行（row 720 全透明）；x 为非整数（641.667）时额外多出 3-5 行边缘抖动 |
| yanzhixiu 0.21 / error_1 0.21 / hb_rixiyixia 0.07 | — | 可见 | 缩放光栅采样，纯边缘型 |

### C4 形状 / 路径抗锯齿

| 样本 | 可见 | 说明 |
|---|---|---|
| nulllayer | 0.23% | 主因已修（shape group 几何合并，见归档）；剩余是 head/eye_L 多组 alpha 叠加的合成差：legacy 的亮蓝 #0E66A8（208 px）在迁移中变为 #21385B，白色高光与眼球层在两端的叠加次数/顺序不同 |
| shape_transform_round_corner | 0.28% | 剩余为图像层边缘 |
| ellipse_to_path 0.21 / round_rect_to_path 0.02 | 可见/亚可见 | tgfx::TrimPath 与 legacy 的闭合路径端点差（约 6° 覆盖） |
| poly_star 0.10 / ShapeType 0.14 / polygon 0.01 / polygon_round_corner 0.01 | — | 路径/描边边缘 AA + motionBlur 采样 |
| hb_xiaoqingxin 0.08 / ImageFillRule 0.03 / ZC2 0.01 | 1-4 帧 | 文本缩放光栅与图像填充边界，均为 1-2 px 边缘（maxDelta 98-171） |
| track_matte_path_union / vt_zhongyudd / replacement_vector | ≤0.01 | 单帧 1-2 px 边缘（matte 并集边界、序列缩放、替换图 fit） |

### C5 模糊 / 发光 / 滤镜核精度

Glow 0.29%、fastblur 0.28%、fastblur_norepeat 0.14%、Bulge 0.28%、MotionBlur 0.28%、displacement_map_shape 0.27%、DefaultFeatherMask（diff0 14.4%，maxDelta 1）、GaussBlur_Static（34.8%，maxDelta 7）、outerglow（13.2%，maxDelta 45）、DropShadow 0.07%（滤镜尺度吸附暴露的 1px 网格差，maxDelta 170）、BrightnessContrast 0.05%、HueSaturation（diff0 24.8%，可见 0）、FeatherMask（diff0 20.1%，可见 0）、dash（maxDelta 105，可见 0，两套 dash 相位差）、guide_hand_drag（diff0 13.5%，可见 0.01%，maxDelta 83：圆形扩展动画的 DropShadowStyle 阴影大范围 52-83 级微差，f0 阴影未出现时逐像素相同）。

**滤镜尺度修复后转为干净**：motiontile（0.15%→**0.00%**，max 222→2）、
motiontile_blur（0.17%→**0.00%**，max 125→1）、DisplacementMap（0.02%→**0.00%**，max 163→1）。

### C6 渐变插值精度

25 个 `grad_*` 样本（含 radial/alpha 变体）：面积 1.6%-7.3%，maxDelta 31-55，全部亚可见。
渐变插值的 1 级量化 + 图形边缘 1-2px。

### C7 mipmap / 滤镜 spread

LogoMipmap 0.32%：matte 源的 DropShadowStyle spread=12，legacy 先扩散再模糊 vs tgfx 近似，ring 边缘 1-2px（滤镜尺度吸附后从 0.30% 微增 0.02pp，maxDelta 不变）。

## 六、D legacy 历史缺陷（迁移不复刻）

| 样本 | 残差 | 说明 |
|---|---|---|
| dropshadow | 5.85% | 旧版只要遮罩带羽化就整层切到 `pag::FeatherMask`，其边界从 (0,0) 起算，负坐标部分被裁掉；迁移后完整可见 |

## 七、已修复项（归档）

以下差异曾出现在 P3-15 基线中，已修复并归档（详见 plan 文档 P3-15 各轮记录）：

| 轮次 | 修复内容 | 效果 |
|---|---|---|
| 竖排背景面板 | 竖排字形未旋转盒经 total matrix 映射 | test_VerticalText 6.72% → 0.17% |
| 序列帧 | `SequencePlayer` 改最近帧（round） | data_bmp 等 4 样本逐像素通过 |
| 遮罩先于滤镜 | mask path 包装内层，滤镜输入为已遮罩光栅 | editImageLayers/texture_bottom_left → maxDelta 1 |
| 描边圆角烘焙 | 组矩阵展平后烘焙圆角进路径（含动画 Path） | poly_star_round_corner 1.40% → 0、shape_transform 1.21% → 0.28% |
| 父级层 opacity | 父级烘焙 matrix3D 时保留动画 alpha | LogoMipmap 1.10% → 0.30% |
| 可编辑内容同操作 | DataBind 作用域链、legacy 索引、图像 fit 语义 | replace 11.9% → 0.013% 等 |
| 蒙版扩张/时间锁/3D 运动模糊 | 通道迁移 + 时钟吸附 + matrix3D 状态 | feature_all 5.80% → 3.90% |
| shape group 几何合并 | 同一 ShapeGroup（及 ShapeLayer contents）内多个几何共享 painter 时，在首个 painter 前插入 `MergePath`(append)，恢复 legacy 的"先合并路径再填充"语义（反向子路径的 winding 内孔） | nulllayer 0.51% → 0.23% |

## 八、维护指引

新增或变化的差异样本按以下顺序定位：

1. **先看形态**：整幅均匀偏移 → 采样/精度；边缘型 → AA；缺内容 → 可见性/通道未迁移；错位 → 变换空间/时间。
2. **再分驱动**：单次 advance 与逐帧 advance+draw 结果是否一致（排除运行时状态类问题，如 data_vector）。
3. **再分文档**：内存文档与 XML 往返文档是否一致（排除迁移器序列化问题）。
4. **最后比对两侧实现**：legacy 在 `src/rendering`，PAGX 在 `src/renderer` + `third_party/tgfx`。
5. **单样本复测**：用 `PAG_EQ_ONLY=<name>` 单独跑一遍交叉验证。样本间共享的渲染状态（字体缓存、序列解码器、GPU 状态）会让个别样本在全量下的指标偏高；当前基线的 60 个可见差异样本已逐个复测，全部与全量一致（早前 data_bmp 全量 0.87% / 单独 0% 的噪声随序列帧修复消失）。
6. 归类结论写入本文档，并在 plan 文档追加 P3-15 记录行（含样本、数值、证据、提交哈希）。

判定标准：规范优先（PAGX spec），引擎级差异接受并记录，legacy 历史缺陷不复刻。
