# PAGX → PAG 迁移残差排查与修复计划（2026-12-06）

> 基线：43/166 完全通过、362/1032 帧、106/166 无可见差异、289 可见帧；60 个样本仍有可见差异。
> 差异归因与证据见 [pagx_to_pag_diff_classification.md](pagx_to_pag_diff_classification.md)。

## 一、原则

1. 按「可见度 × 可修性」排序，先做有明确根因且修复收益可验证的项。
2. 每一项都先在单样本上验证，再跑全量等价 + 全量单测，无回归才提交。
3. 无法在迁移层消除的项（GPU bit 级、规范决策、legacy 缺陷）不再投入，只保留结论。

## 二、任务清单

### P0 TextPathFull 路径布局复刻（5.25%）—— 逐 glyph 数值对齐结果（2026-12-06）

- **两端放置公式其实一致**：探针显示 tgfx 的最终平移正好等于 legacy 公式
  `(curvePoint - tangent.y × normalOffset - halfWidth, curvePoint.y + tangent.x × normalOffset)`；
  差别只在 `normalOffset`（tgfx 73.80 vs legacy 28.00），而该差值等于 TextPath 节点自身的
  renderPosition（路径同时被平移），因此两者在元素空间互相抵消，不是真实位移差。
- **真实残差是步进漂移**：7 个字形上 tgfx 的路径偏移 14 / 25 / 86.15 / 147.30 / 208.45 /
  269.60 / 319.75 / 358.65，legacy 是 14 / 25 / 86 / 147 / 208 / 269 / 319 / 358——每字多
  0.15px，累加到 0.65px。来源是 PAGX 盒文本用 HarfBuzz 步进（61.15 vs legacy 提示步进 61），
  而 `TextLayout` 的 `legacyAdvance` 只在"legacy typesetting 且 boxWidth 为 NaN（点文本）"时开启，
  路径文本多为盒文本，因此拿不到提示步进。
- **第二项差异是旋转模型**：perpendicular=true 的路径层，tgfx 逐字按切线旋转，legacy 渲染时
  整个 run 用首字旋转（`Text::MakeTextRun` 只取平移）。本样本首个文本层的 perpendicular 为
  false（rot 全 0），说明 5.25% 里既有步进漂移也有旋转模型层。
- **B-1 已实现**：`TextLayoutParams` 增加 `legacyPathText`（由 `MakeTextBoxLayoutParams` 检测
  TextBox 下的 TextPath 元素），路径文本也走提示步进。实测路径偏移变为 14 / 25 / 86 / 147 /
  208 / 269 / 319 / 358，与 legacy **完全一致**（此前 86.15 … 358.65）。全语料指标不变
  （110 clean / 275 可见帧），说明这 0.15px/字 的漂移不是可见差异来源，但位置已精确对齐。
- **B-2 已证伪**：把整段 run 的旋转改成首字旋转后，TextPathFull 从 5.25% **恶化到 7.02%**。
  之前的"legacy 全 run 共用一个旋转"是探针误判——`Text::MakeTextRun` 会按字形矩阵把路径文本
  拆成**单字 run**，所以打印出的 run 矩阵各自带旋转，实际仍是逐字旋转（与 tgfx 一致）。已回退。
- **剩余 5.25% 的新方向**：位置与旋转都对齐后仍差 5.25%，说明差异在"法向偏移的坐标系"或
  "平移用的半字宽"上：legacy 用提示步进的 `glyph->getAdvance()/2` 且 y 直接取排版 y；tgfx 用
  `glyph.anchor`（经 rotationScale）且 `normalOffset` 相对 `_baselineOrigin` 计算。下一步需要
  逐字打印两端最终的**设备空间**位置（不是元素空间）来定位亚像素差。

### P0 TextPathFull 路径布局复刻（5.25%）

- **根因**：legacy 的路径文本是 PAG 自有布局（TextPathRender 为每字算 T_i + R_i），渲染时
  Text::MakeTextRun 只取平移、旋转取首个字形的 R_0，最终位置为 (R_i × T_i × R_0⁻¹).translate、
  旋转统一 R_0；迁移走 tgfx::TextPath 的 curvePoint + 逐字切线旋转，位置和旋转都是另一套。
- **已验证（两次失败）**：
  1. 只把旋转改成统一 R_0 → TextPathFull 从 5.25% **恶化到 6.03%**；
  2. 按完整 legacy 公式（统一旋转 R_0，位置 = R_0 · R_i · t_i，t_i 用 PAG 的
     (pos - tan·y - halfWidth, pos + tan·y)）→ **恶化到 6.47%**。
  两次都回退。说明两端的路径布局差异不止「旋转 + 位置公式」：tgfx 的 pathOffset/anchor 与 PAG
  的 x/y 只是近似等价，直接替换公式会放大位置误差。继续投入前需要先用逐 glyph 探针把两端的
  路径偏移量（x）、法向偏移（y）和 advance 对齐，确认哪一项不相等。
- **方案 A（推荐）**：迁移器预烘焙——迁移时用 PAG 的布局算法算出每字的统一旋转与位置，写成
  静态 RSXform；TextPathFull 的 9 条路径全部是内联静态 PathData，可行。
- **方案 B**：tgfx::TextPath 增加 legacy 布局模式 + PAGX 规范字段（影响所有 PAGX 用户）。
- **风险**：预烘焙后路径文本失去 TextPath 语义（路径动画不支持）；需确认语料里路径是否都静态。
- **验证**：TextPathFull 5.25% → 目标 <1%；全量无回归。

### P1 TextAnimators 竖排 modifier 变换空间（约 2pp）—— 两次尝试无效

- **已验证（2026-12-06，两次无效）**：
  1. position 从 transform（父空间）改为 glyph.matrix.postTranslate（字形本地）→ 9.30% 只降到
     9.28%；
  2. tracking 同样改到字形本地 → 仍 9.28%。
  两者都已回退。说明竖排差异**不在 modifier 的应用空间**：竖排汉字是 Upright（glyph matrix
  无旋转），两端的 position/tracking 语义本来就一致。此前"竖排 modifier 在旋转 90° 框架内
  应用"的归因存疑。
- **新判断**：剩余约 2pp 更可能是竖排布局本身的逐字位置/advance 残差被 modifier 放大（与
  test_VerticalText 0.17% 同类）。
- **后续**：逐 glyph 对比竖排的 (x, y, advance) 后再决定；优先级降低。

### P2 TextAnimators 文字背景跟随字形动画（约 7.7pp，规范）

- **根因**：PAGX 的 backgroundColor 背景路径在布局期生成（TextModifier 之前），legacy 每帧用
  变换后的逐字形 bounds 重建。
- **方案**：PAGX 规范扩展「背景跟随」开关 + 运行时按字形矩阵重建背景路径。
- **风险**：规范决策 + 运行时改造，收益依赖产品是否要求。
- **验证**：TextAnimators 9.30% → 约 1.6pp。

### P3 corner_pin_scale 1.30% / cornerpin-bulge 0.35% / cornerpin 0.25%（滤镜输入分辨率）

- **根因（2026-12-06 方案 C 实验确认）**：legacy 的滤镜输入分辨率由
  `FilterRenderer::GetContentScale` 决定：

  ```
  scale        = Π effect.getMaxScaleFactor(contentBounds)   // CornerPin: max(1, 四边形/内容)
  maxScale     = 设备 scale × scale
  contentScale = maxScale > limit ? limit : ceil(maxScale × 20) / 20   // 1/20 网格向上吸附
  limit        = 图层是 Image ? 1.0 : FLT_MAX
  ```

  迁移走 tgfx `OffscreenRenderer::RenderContent`，`density = MakeScale(contentMatrix.getMaxScale())`，
  既没有乘 effect scale、也没有 1/20 吸附和 Image 层钳制：

  - `corner_pin_scale`：设备 0.04，CornerPin 四边形/内容 = 6591/720 = 9.154 →
    0.04 × 9.154 = 0.3662 → ceil(7.32)/20 = **0.40**；迁移用 **0.04**（相差 10 倍）。
  - `cornerpin` / `cornerpin-bulge`：Image 层设备 1.02 → 钳到 **1.00**；迁移用 **1.02**。

- **方案 C 单样本验证（临时强制 density，不改任何生产路径）**：

  | 样本 | 当前 | legacy 规则的 density | 结果 |
  |---|---|---|---|
  | corner_pin_scale | vis 1.30% / max 178 | 0.40 | **vis 0（完全干净）/ max 55 / any 9.34%→5.62%** |
  | cornerpin | vis 0.25% / max 160 / any 22.77% | 1.00 | vis 0.18% / max 102 / any **0.29%** |
  | cornerpin-bulge | vis 0.35% / max 235 / any 22.87% | 1.00 | vis 0.36% / max 235 / any **0.29%** |

  corner_pin_scale 的 24 个可见像素归零、maxDelta 178→55、平均差 3.37→0.12，肉眼已无法区分；
  cornerpin / cornerpin-bulge 的整幅 22.8% 微差（1-3 级）消失，但剩下的 1px 四边形边框覆盖差
  （legacy alpha 212 vs 迁移 147）是另一个原因，未随尺度修正消失。

- **全语料 1/20 吸附实验（临时把吸附设为默认，未含 Image 钳制与 effect 系数）**：
  43 全通过不变、362→**363** 帧、106→**108** clean、289→**285** visible frames。
  改善 6 个：motiontile 0.15→**0.00**、motiontile_blur 0.17→**0.00**、corner_pin_scale 1.30→0.42、
  cornerpin 0.25→0.18、fastblur_norepeat 0.14→0.07、ImageLayerBounds 3/7→4/7；
  轻微变差 4 个：DropShadow 0.06→0.07（max 92→170）、DisplacementMap 0.02→0.03、
  LogoMipmap 0.30→0.32、cornerpin-bulge 0.35→0.36。复查 DropShadow：它的 5 次离屏尺度是
  1.0 x4 + **0.99999994** x1，吸附把最后那个浮点误差值改成精确 1.0，导致离屏像素网格差 1px，
  maxDelta 92→170 是这 1px 的放大效应（0.99999994 的基线值属于偶然偏低），不是策略错误。
  若同时实现 Image 钳制与 CornerPin 系数，corner_pin_scale 也会归零，预计 106→**109** clean。

- **实现成本**：需要把 legacy 的整套滤镜输入尺度策略搬进 tgfx（各 effect 的 getMaxScaleFactor、
  LayerStyle 反向排除图层 scale、Image 层 1.0 钳制、1/20 吸附、Shape/Text 的 useParentSizeInput），
  并由 PAGX 侧把每层/每滤镜的尺度提示传给 tgfx。全语料有 75 次带滤镜的离屏渲染受影响，
  其中 4 个样本会轻微回退（DropShadow 的 maxDelta 92→170 需单独确认原因）。

- **已实现（2026-12-06）**：tgfx `Layer` 增加 `setFilterScale(scale, limit)`，
  `OffscreenRenderer::RenderContent` 的离屏密度按 `clamp(snap_1_20(deviceScale × scale), limit)` 计算；
  分层构图时 CornerPin 的倍数取 `max(1, 四边形/图层)`，"单矩形 + 图像填充"的图层上限取 1.0。

  | 样本 | 修复前 | 修复后 |
  |---|---|---|
  | corner_pin_scale | 1.30% | **0.00%（干净）**，max 178→55 |
  | cornerpin | 0.25% | 0.18%，diff0 22.77%→**0.29%** |
  | cornerpin-bulge | 0.35% | 0.36%，diff0 22.87%→**0.29%** |
  | motiontile | 0.15% | **0.00%**，max 222→2 |
  | motiontile_blur | 0.17% | **0.00%**，max 125→1 |
  | DisplacementMap | 0.02% | **0.00%**，max 163→1 |
  | fastblur_norepeat | 0.14% | 0.07% |
  | ImageLayerBounds | 3/7 帧 | 4/7 帧 |

  全量：43 全通过不变、362→**363** 帧、106→**110** clean、289→**275** visible frames。
  轻微回退 3 个（≤0.02pp）：DropShadow 0.06→0.07（max 92→170，浮点 ε 吸附暴露的 1px 网格差）、
  LogoMipmap 0.30→0.32、cornerpin-bulge 0.35→0.36。全量单测 2771 passed / 1 skipped。

  **未复刻规则核查（2026-12-06，A 项）**：

  | 规则 | 语料影响 | 结论 |
  |---|---|---|
  | LayerStyle 反向排除图层 scale | 样式样本的残差（DropShadow 0.07%、LogoMipmap 0.32%）都是 spread/ring 类，不是尺度类 | 不复刻，无收益 |
  | Shape/Text 的 useParentSizeInput | 语料 115 个带滤镜图层里 13 个是"几何滤镜 + 形状层"；其中 12 个图层尺寸等于画布（规则退化为 no-op），唯一尺寸不同的 grad_15_radial（564x1002）已经 **visibleFrames=0**（maxDelta 54） | 不复刻，无收益 |
  | CornerPin 倍数取关键帧最大值 | 3 个 cornerpin 样本的角点都是静态，运行时值 = 关键帧最大值 | 无差异 |

  即 A 项（补齐滤镜尺度相关 legacy 规则）经证据核查为**零收益**，不实施，避免引入全滤镜路径回归。

### P4 feature_all 3.89%（合成模型）

- **根因**：legacy 逐元素与父画布混合（重叠区累加），tgfx 对非 SrcOver 混合强制离屏隔离。
- **方案**：tgfx 行结构级改造，允许逐元素混合。
- **风险**：大工程，影响所有混合模式；建议在 P0-P3 之后再评估。
- **验证**：feature_all → 目标 <1%；全量无回归。

### P5 NullLayer 补全（报告 cleanliness，无视觉收益）

- **现状**：迁移器 default 分支把 NullLayer 报 unsupported 并跳过；实测 6 个样本里的 NullLayer
  都是空层，无视觉影响，但迁移报告标 partial、文档结构缺层。
- **方案**：NullLayer 转成空 Layer，保留 id/transform/visible/mask/effects/styles。
- **风险**：低；parent 链已独立烘焙，不受影响。
- **验证**：6 个样本报告变 zero-issue；等价指标不变。

## 三、不处理项（已有结论）

| 项 | 原因 |
|---|---|
| TEXT04 2.89% / test_font 2.25% | 字形位图、位置、采样、画笔全一致，GPU 光栅化/混合 bit 级 |
| text_layer_scale_mipmap 0.38% | 两端文本光栅化 scale/时机不同（18.91 矢量 vs 1.34 位图），引擎级缓存行为 |
| dropshadow 5.85% | legacy FeatherMask 负坐标裁剪缺陷，不复刻 |
| TextAnimatorX7 1.73% | wiggly selector 规范无对应节点 |
| data_vector 0.36% | 反向图像遮罩与逐帧 draw 的引擎交互，已多轮排除 |
| 其余 <0.5% 的 AA/采样/取整项 | 引擎级精度差异，随 tgfx 版本受益 |

## 四、四期（平台接入）

Android/iOS/macOS/OHOS/Web/C API 接入（播放统一、对象模型分离、ViewModel、字体注册、三期
新增接口）→ 发版前全量回归。当前未开始。
