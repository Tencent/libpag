# PAGX → PAG 迁移残差排查与修复计划（2026-12-06）

> 基线：43/166 完全通过、362/1032 帧、106/166 无可见差异、289 可见帧；60 个样本仍有可见差异。
> 差异归因与证据见 [pagx_to_pag_diff_classification.md](pagx_to_pag_diff_classification.md)。

## 一、原则

1. 按「可见度 × 可修性」排序，先做有明确根因且修复收益可验证的项。
2. 每一项都先在单样本上验证，再跑全量等价 + 全量单测，无回归才提交。
3. 无法在迁移层消除的项（GPU bit 级、规范决策、legacy 缺陷）不再投入，只保留结论。

## 二、任务清单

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

### P3 corner_pin_scale 1.30% / cornerpin-bulge 0.35% / cornerpin 0.25%（滤镜重采样）

- **根因（2026-12-06 探针确认）**：cornerpin 每帧有两次 CornerPinLayerFilter::onCreateImageFilter，
  一次 scale=1.0000（legacy），一次 scale=1.0200（迁移）。legacy 的滤镜在图层**原始分辨率**
  （1280x720）执行，再应用图层变换；迁移走 tgfx 的 Layer 离屏管线，drawOffscreen 按
  canvas 矩阵的设备尺寸（1280*1.02 = 1306）建离屏缓冲，滤镜输入被缩放并在裁剪后光栅化，
  多一次重采样 → 整幅 3 级 RGB 偏移 + 变形边缘大误差。
- **修复方案**：让滤镜的离屏缓冲用**图层本地 bounds**（不含图层自身 scale，仅含父级 scale），
  滤镜执行后再用图层变换绘制。改动点是 tgfx Layer::drawOffscreen 的尺寸/矩阵计算。
- **风险**：tgfx 渲染管线级改动，影响**所有**滤镜（Blur/Glow/DropShadow/CornerPin 等）样本，
  必须全量对比；且需要「父级 matrix 不含自身」的变换拆分，tgfx 目前只暴露合成后的 canvas matrix。
- **验证**：三个 cornerpin 样本下降；全量滤镜样本无回归。
- **状态**：根因已确认，修复未开始（等待是否投入 tgfx 管线改造的决策）。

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
