# PAGX → PAG 迁移项目交接文档（2026-12-06）

> 面向接手的新会话。**先读完本文再动手**，然后按「九、下一步」选任务。
> 更细的证据与逐轮记录见文末「参考文档」。

---

## 一、一句话现状

**编码与迁移开发已完成，效果对齐 66%（严格口径）**；剩余差异全部有归因，其中只有 7 个样本
存在肉眼可见的结构性差异（≥1%），其余 49 个是 ≤0.5% 的边缘/精度级差异。

---

## 二、仓库与分支状态

| 仓库 | 路径 | 分支 | 状态 |
|---|---|---|---|
| libpag | 仓库根 | `feature/henryjpxie_pagx_to_pag` | 本地比 `origin` 多 4 个未推送提交 |
| tgfx | `third_party/tgfx` | `feature/henryjpxie_layer_filter` | 干净，已推送（`fae7dca52`） |

未推送的 4 个提交（全部是文档/路径文本步进）：

```
5daccc914 Record the path text advance hash.
dce36b4ac Use hinted advances for path text so glyph positions match the legacy layout.
ca1b97a7b Record the audit hash.
a0634235f Audit the remaining filter rules and align path text glyphs numerically.
```

工作区里唯一无关改动：`viewer/assets/translation/Chinese.ts`（用户自己的，**不要提交**）。

**注意**：`third_party/tgfx` 是独立的 git 仓库（不是 submodule），libpag 不跟踪它的内容。
改 tgfx 必须在 tgfx 仓库里单独提交；libpag 侧只提交 `src/renderer/LayerBuilder.cpp` 等调用方。

---

## 三、基线指标与口径

最新全量：`test/out/migration_eq/eq_r49_b1only_000724.log`

| 指标 | 数值 | 含义 |
|---|---|---|
| 完全通过 | **43 / 166（25.9%）** | 所有帧逐像素一致 |
| 通过帧 | **363 / 1032（35.2%）** | 同上，按帧计 |
| 无可见差异样本 | **110 / 166（66.3%）** | 任一通道差 ≤64 |
| 可见差异帧 | **275 / 1032（26.6%）** | |
| 可见差异样本 | **56**，其中 **7 个 ≥1%** | |

**口径说明（重要）**：判据是 max-norm——任一像素单通道差 >64 记该帧「可见」，任一帧可见记
该样本「未还原」。这是最严格的一档，**66% 是"零容忍"数字，不代表观感差 34%**。分布：

| 可见度 | 样本数 |
|---|---|
| <0.1% | 15 |
| 0.1–0.3% | 19 |
| 0.3–0.5% | 8 |
| 0.5–1% | 0 |
| ≥1% | 7 |

按阈值放宽的近似口径：≤0.1% ≈ 75%、≤0.3% ≈ 87%。业界同类对比通常用 SSIM/VMAF/分位数而不是
极值（讨论见「八、坑 7」）。

迁移报告（`pagx import --report`，162 个可解码样本）：**148 个 zero-issue**，14 个 partial
（NullLayer 6、text animator colors 5、justified last-line 4、paint stacking 2、wiggly 1、
LegacyMaskClipped 1）。

---

## 四、已完成的工作

| 阶段 | 状态 |
|---|---|
| 一期 PAGX→PAG v4 编码（T1–T11） | 完成（全节点编解码、往返等价、CLI、测试） |
| 二期 PAGX 运行时/渲染 | 完成 |
| 三期 旧 PAG 迁移（P3-0 ~ P3-15） | 完成 |
| 四期 平台接入（Android/iOS/macOS/OHOS/Web/C API） | **未开始** |

本轮（2026-12-06）落地的修复，按时间顺序：

1. **shape group 几何合并**（`MergePath` append）：恢复 legacy「同组几何先合并再填充」导致的内孔。
   `nulllayer` 0.51%→0.23%。
2. **滤镜输入尺度**（tgfx `Layer::setFilterScale` + 1/20 吸附 + CornerPin 倍数 + 图像层上限 1.0）：
   `corner_pin_scale` 1.30%→**0.00%**、`motiontile`/`motiontile_blur`/`DisplacementMap` 归零；
   clean 106→**110**，可见帧 289→**275**。tgfx 侧提交 `fae7dca52`。
3. **路径文本步进（B-1）**：`TextLayoutParams::legacyPathText`，路径文本改用提示步进，
   路径偏移从 86.15/147.30/… 修正为 86/147/…（与 legacy 完全一致）。**无视觉增益**，但位置已精确对齐。

历史修复（本期之前）见 `docs/pagx_to_pag_plan.md` 的 P3-15 记录行，主要类别：序列帧取整、
遮罩先于滤镜、dash 映射、圆角烘焙、文本基线/竖排几何、蒙版扩张、时间锁、matrix3D 烘焙、
可编辑内容等价等。

---

## 五、剩余问题清单（按优先级）

### A. 滤镜 legacy 规则补齐 —— **已核查为零收益，不实施**

| 规则 | 结论 |
|---|---|
| LayerStyle 反向排除图层 scale | 样式残差都是 spread/ring 型，不是尺度型 |
| Shape/Text `useParentSizeInput` | 13 个候选里 12 个图层尺寸=画布（退化 no-op），唯一例外 `grad_15_radial` 已 clean |
| CornerPin 取关键帧最大值 | 3 个样本角点全静态 |

### B. TextPathFull 5.25% —— 进行中

- **B-1 已完成**：位置与 legacy 精确一致。
- **B-2 已证伪并回退**：强制"整段 run 首字旋转"→ 5.25% **恶化到 7.02%**。之前"legacy 共用
  一个旋转"的判断是误读（`Text::MakeTextRun` 按字形矩阵把路径文本拆成**单字 run**，所以探针
  看到每个 run 的矩阵都带旋转，实际仍是逐字旋转，与 tgfx 一致）。
- **剩余方向**：位置和旋转都对齐后仍差 5.25%，怀疑在
  「法向偏移的坐标系」或「平移用的半字宽」：legacy 用提示步进的 `advance/2` 且 y 直接取排版 y；
  tgfx 用 `glyph.anchor`（经 rotationScale）且 `normalOffset` 相对 `_baselineOrigin` 计算。
  **下一步：打印两端最终设备空间（不是元素空间）的逐字位置**，定位亚像素差。

### C. TextAnimators 竖排（≈1.6pp，样本整体 9.30%）

- 已试两次无效：position 从父空间改字形本地 → 9.28%；tracking 同样改 → 9.28%（已回退）。
- 竖排汉字是 Upright，两端 position/tracking 语义本来就一致，**原"变换空间"归因存疑**。
- 下一步：逐 glyph 对比竖排的 (x, y, advance)，同一套方法。

### D. feature_all 3.89%（合成模型）

- legacy 逐元素与父画布混合（重叠区累加），tgfx 对非 SrcOver 混合强制离屏隔离。
- 需要 tgfx 行结构级改造，**大工程**，放最后。

### E. TextAnimators 文字背景（≈7.7pp）

- legacy 每帧用动画后的字形 bounds 重建背景面板；PAGX 的 `Text.backgroundColor` 在布局期生成。
- 需要 **PAGX 规范扩展 + 运行时改造**，属产品决策。

### F. NullLayer 补全（无视觉收益）

- 迁移器 default 分支把 NullLayer 报 unsupported 并跳过；6 个样本里的 NullLayer 都是空层。
- 改成空 Layer（保留 id/transform/visible/mask/effects/styles）即可让报告变 zero-issue。

### 已闭环、不建议再投入

| 项 | 结论 |
|---|---|
| TEXT04 2.89% / test_font 2.25% | 字形位图、位置、采样、画笔全部一致 → GPU 光栅 bit 级 |
| text_layer_scale_mipmap 0.38% | 两端光栅化 scale/时机不同（18.91 矢量 vs 1.34 位图），引擎级缓存行为 |
| dropshadow 5.85% | legacy FeatherMask 负坐标裁剪缺陷，**不复刻**（迁移器有 `LegacyMaskClipped` 告警） |
| TextAnimatorX7 1.73% | wiggly selector，PAGX 规范无对应节点 |
| data_vector 0.36% | 反向图像遮罩与逐帧 draw 的引擎交互，多轮排除 |
| 49 个 ≤0.5% | 图像边界行取整、序列缩放重采样、滤镜核精度、形状 AA、组 alpha 叠加 |

---

## 六、关键代码地图

| 目录/文件 | 作用 |
|---|---|
| `src/pagx/pag/importer/LegacyPAGImporter.cpp`（3392 行） | 旧 PAG → PAGX 文档，迁移逻辑全在这里 |
| `src/pagx/pag/PAGExporter.cpp` / `PAGImporter.cpp` | PAGX 文档 ↔ PAG v4 二进制 |
| `src/renderer/LayerBuilder.cpp` | PAGX 节点 → tgfx 图层；滤镜/文本/遮罩接线 |
| `src/pagx/TextLayout.cpp` / `TextLayoutParams.h` | 文本排版；`legacyAdvance` = 提示步进开关（点文本 / 路径文本） |
| `src/pagx/utils/TextUtils.cpp` | `MakeTextBoxLayoutParams` 等参数构造 |
| `src/rendering/renderers/FilterRenderer.cpp` | **legacy 滤镜尺度策略的权威实现**（`GetContentScale`） |
| `src/rendering/renderers/TextPathRender.cpp` | legacy 路径文本布局 |
| `third_party/tgfx/src/layers/OffscreenRenderer.cpp` | 滤镜离屏密度（已接入 legacy 规则） |
| `third_party/tgfx/src/layers/vectors/TextPath.cpp` | tgfx 路径文本放置 |
| `test/src/PAGMigrationEquivalenceTest.cpp`（993 行） | 等价测试主入口（指标、dump） |

---

## 七、常用命令与调试开关

```bash
# 编译（改 tgfx 后必须 touch 一个 libpag 源文件强制重链，见坑 1）
./codeformat.sh 2>/dev/null; true
cmake --build cmake-build-debug --target PAGFullTest

# 全量等价（约 1 分钟）
./cmake-build-debug/PAGFullTest --gtest_filter='PAGMigrationEquivalenceTest.AllSamples'

# 单样本
PAG_EQ_ONLY=TextPathFull ./cmake-build-debug/PAGFullTest \
  --gtest_filter='PAGMigrationEquivalenceTest.AllSamples'

# 导出两路逐帧 raw（配合 tools/ 下的脚本）
PAG_EQ_ONLY=TEXT04 PAG_DUMP_EQ=/tmp/eq_xxx PAG_DUMP_EQ_ALL=1 ./cmake-build-debug/PAGFullTest \
  --gtest_filter='PAGMigrationEquivalenceTest.AllSamples'

# 导出迁移后的 XML + legacy 层树
PAG_EQ_ONLY=TEXT04 PAG_DUMP_EQ_XML=/tmp/eq_xml ./cmake-build-debug/PAGFullTest \
  --gtest_filter='PAGMigrationEquivalenceTest.AllSamples'

# 全量单测（提交前必须）
./cmake-build-debug/PAGFullTest

# HTML 保真度门禁（约 8.5 分钟，需要 node/浏览器）
cmake --build cmake-build-debug --target HTMLTest
```

| 环境变量 | 作用 |
|---|---|
| `PAG_EQ_ONLY=<name>` | 只跑匹配的样本（支持子串） |
| `PAG_DUMP_EQ=<dir>` | 导出两路渲染 raw（默认只导 frame 0） |
| `PAG_DUMP_EQ_ALL=1` | 导出每个采样帧 |
| `PAG_DUMP_EQ_XML=<dir>` | 导出迁移 XML + legacy 层树 |
| `PAG_DUMP_EQ_STEP=<n>` / `PAG_DUMP_EQ_FILTER=<substr>` | 帧步长 / 样本过滤 |
| `PAG_DUMP_EDITABLE=<dir>` | 可编辑内容等价导出 |

分析脚本在 `test/out/migration_eq/tools/`（**未入库**，本机可用）：

| 脚本 | 用途 |
|---|---|
| `eq_compare2.py base.log new.log` | 两次全量逐样本对比（better/worse） |
| `eq_where.py <dump> <name> <w> <h>` | 差异位置分布 |
| `eq_one.py <dump> <name> <frame> <w> <h> <out.png>` | 单帧 legacy/migrated/热力图 |
| `eq_montage.py` | 多样本拼图 |
| `eq_full_metrics.py` 等 | 其它分析 |

---

## 八、坑与教训（**最重要的一节**）

1. **tgfx 改动的链接陷阱**：只改 `third_party/tgfx` 时，ninja 只重编 `tgfx.a`，**不会重链
   libpag.framework**，探针/改动不会进入 `PAGFullTest`。必须
   `touch src/pagx/LayoutContext.cpp && cmake --build ...`。验证方式：
   `grep -a -c 'PAG_DIAG_XXX' cmake-build-debug/PAGFullTest`（应为 0/非 0 符合预期）。
   本轮曾因这个以为"代码路径没走到"，浪费多轮。

2. **codeformat.sh 的行为**：它对 `include/`、`src/`、`test/`、`viewer/src` 跑
   `clang-format -i`，然后 **`git diff` 非空就报 "Failed to pass coding specification"**——
   包括用户自己的 `viewer/assets/translation/Chinese.ts` 改动。**这个失败不影响编译**，忽略即可。
   注意 clang-format 会重排 include 顺序，`Edit` 的 `old_string` 可能失配。

3. **探针纪律**：探针一律用环境变量守卫（`PAG_DIAG_*/`PAG_TEST_*`），查完**全部回退**，
   回退后 grep 二进制确认干净，再跑一次全量确认基线。不要留"死代码"。

4. **归因不能靠猜（本轮最大教训）**：路径文本旋转、竖排 modifier 空间、legacy 滤镜公式，
   三次都是"看代码推断 → 直接改 → 更差 → 回退"。正确顺序是：**先写逐值探针拿到两端的数字，
   确认哪一项不等，再改一处、单样本验证**。两次"直接换公式"分别恶化到 6.03% / 6.47%。

5. **legacy 探针的误读**：`Text::MakeTextRun` 会按字形矩阵把路径文本拆成**单字 run**，所以
   "run 矩阵带旋转"≠"整段共用一个旋转"。看到 run 级数据先确认 run 的拆分规则。

6. **单样本与全量**：当前 56 个可见样本已逐个用 `PAG_EQ_ONLY` 复测，与全量一致；但历史上有过
   顺序噪声（data_bmp 全量 0.87% / 单独 0%，随序列帧修复消失）。归因前先单样本复测。

7. **指标口径**：max-norm（任一像素）非常严，讨论"还原度"时要说明口径。业界用
   SSIM/PSNR/VMAF/Butteraugli + 分位数。分级建议：
   A 逐像素一致 43（25.9%）/ B 无可见差异 110（66.3%）/ C <0.1% ≈125（75%）/
   D <0.3% ≈144（87%）/ E ≥1% 7（4.2%）。迁移等价测试目前**没有** SSIM/PSNR 输出，
   可以复用 `tools/html-snapshot` 的实现补上。

8. **提交纪律**：
   - **效果必须经用户确认后才能提交**（历史上违反过，产生无效 commit）；
   - 提交前必须跑**全量单测**（2771 passed / 1 skipped 是当前基线）；
   - 用 `git commit --only <files>`，**排除** `viewer/assets/translation/Chinese.ts`；
   - 不手动 `accept_baseline`（只能用户执行 `/accept-baseline`）；
   - commit message：英文、≤120 字符、句号结尾、无其它标点。

9. **构建/测试耗时**：全量等价 ~1 分钟；全量单测 ~2 分钟；HTMLTest ~8.5 分钟。

10. **PAG v4 二进制编码的坑**（更早的工作，见 plan 文档）：`writeByteData` 有长度前缀不能用于
    Tag 内容、内联子 Tag 计入父长度、布尔存在位三分语义、nodeIndices 按引用计数。

11. **legacy 的滤镜尺度策略**（本轮新知识，容易被忽略）：
    `contentScale = clamp(snap_1_20(deviceScale × Π effect.getMaxScaleFactor), limit)`，
    limit 对 Image 层为 1.0，snap 是 **向上取整到 1/20**。tgfx 已按此实现。

12. **迁移器里"看似等价"的假设**：`layer->getBounds()`、`glyph->getAdvance()`、
    `textRun->matrix` 都是 legacy 特有语义，不能想当然映射到 PAGX 字段。

---

## 九、下一步（建议顺序）

1. **B 续**：设备空间逐字对比，定位 TextPathFull 剩余 5.25%（法向偏移/半字宽）。
2. **C**：竖排逐 glyph 对齐（x/y/advance），目标 TextAnimators 的 ≈1.6pp。
3. **D**：feature_all 合成模型（大工程，评估后再动）。
4. **E**：文字背景跟随（需要规范决策，先问用户）。
5. **F**：NullLayer（低风险，无视觉收益，可随时做）。
6. **可选**：给等价测试补 SSIM/PSNR + A–E 分级报表，让"还原度"有更合理的对外口径。

---

## 十、参考文档

| 文档 | 内容 |
|---|---|
| `docs/pagx_to_pag_plan.md` | 主计划与逐轮 P3-15 记录（含每条修复的样本/数值/证据/提交哈希） |
| `docs/pagx_to_pag_diff_classification.md` | 差异分类（A 规范 / B 字体 / C 引擎 / D 旧版缺陷），逐样本归因 |
| `docs/pagx_to_pag_residual_plan.md` | P0–P5 残差排查与修复计划（含 A/B 项的探针结论） |
| `docs/pagx_to_pag_design.md` / `pagx_to_pag_migration_design.md` | 设计与迁移方案 |
| `docs/pagx_to_pag_baseline.md` | 基线说明 |
| `docs/pagx_to_pag_interfaces.md` | 旧接口对照 |
