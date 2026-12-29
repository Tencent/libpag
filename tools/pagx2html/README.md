# `pagx2html.mjs` 执行流程详解与架构图

用原生 PAGX 渲染、HTMLExporter 和本脚本生成逐画板对照图及 HTML 报告，见[评估工具与复现方法](EVALUATION.md)。

## 1. 脚本定位与核心设计目标

`pagx2html.mjs`（共 2757 行，零第三方 NPM 依赖）是 D2C（Design-to-Code）流水线**阶段一**的核心转译器，负责将 ardot / PageX 导出的 `.pagx`（XML 格式设计稿）转译为**结构极简、语义清晰、文本可扩展的响应式 H5 HTML 页面**。

其在工程链路中的角色与核心特征如下：

1. **D2C 阶段一归一化载体**：默认通过 `./_contract.mjs` 的 `ensureD2cPath('assets', ...)` 将产物输出至 `<项目根>/.d2c/assets/<同名>.html`（第 18、2731–2735 行），供后续阶段统一消费。
2. **下游工具契约透传**：
   - **资源导出占位契约**：对位图、复杂插画、蒙版图像槽、半透明/模糊装饰层生成 `.ph` 占位节点，挂载 `data-node-id` 与 `data-export="png|svg"`（第 1600–1609、2417–2422 行），交由下游 `export-pagx-assets.mjs` 调用 `export_nodes` 栅格化或导出矢量。
   - **组件匹配契约**：无条件保留并穿透继承组件实例属性 `data-comp-id` 与 `data-comp-name`（第 1208–1209、1342–1343、2378–2383 行），供下游 `match-components` 做组件名精排。
3. **双入口支持**：既可作为 CLI 脚本直接运行（`isMain` -> `main()`，第 2702–2756 行），也作为 ES Module 导出 `convert`、`Converter`、`Emitter`、`N` 等核心类与工具函数供测试或上层流水线调用（第 2740–2743 行）。

---

## 2. 全局端到端执行流程图

整个脚本从命令行入口到落盘 `.html` 共经历 **7 个核心阶段**：

```mermaid
flowchart TD
    Start(["CLI 入口 main(argv)<br/>或库调用 convert()"]) --> Step0["阶段 0：参数解析与配置初始化<br/>解析 CLI 参数并合并至全局 CFG<br/>推导默认输出路径 .d2c/assets/*.html"]
    Step0 --> Step1["阶段 1：XML 安全解析与资源建表<br/>parse_xml() 拦截 DOCTYPE/ENTITY 防 XXE<br/>new Converter() 索引 Composition / PathData / Image<br/>登记 mask_ids 与不支持特性诊断"]
    Step1 --> Step2["阶段 2：遮挡剔除预处理<br/>cv.cull_occluded()<br/>同父且坐标可信兄弟间检测实心不透明矩形完全覆盖<br/>标记 this.occluded 并清空几何/统计缓存"]
    Step2 --> Step3["阶段 3：目标画板发现与过滤<br/>find_frames(root) 识别 data-node-type=15 画板<br/>支持 --frame 按名称精确筛选"]
    Step3 --> LoopFrame{"遍历每个画板 F<br/>convert_frame()"}

    subgraph FramePipeline ["单画板转译流水线 convert_frame()"]
        direction TB
        Step4A["阶段 4A：画板展开与递归 IR 构建<br/>cv.lrect(F) + cv.expand(F)<br/>递归 cv.build() 分流生成中间节点树 class N<br/>穿透透明组 + 单子节点折叠 collapse()"]
        Step4B["阶段 4B：无布局容器流式逆向推断<br/>cv.flowify() / infer_stack()<br/>背景吸收 + Y/X 轴切分 + Flex 行列还原 + input 识别<br/>失败则回退静态锚点 padding 撑高或绝对定位"]
        Step5["阶段 5：HTML 语义与角色标注<br/>annotate(page)<br/>推断 button / h1~h3 / p / header / nav / section / footer<br/>生成上下文感知类名提示 n.hint"]
        Step6A["阶段 6A：DOM 发射与样式去重<br/>new Emitter() → prepare() 统计主字体与复用组件<br/>node_css() 生成样式 + sigOf() 签名合并同名 CSS 类<br/>生成内联 SVG symbol 精灵图与 template 模板"]
        Step6B["阶段 6B：全局样式优化与视口适配<br/>stylesheet() 提取高频颜色变量 --c* 与字体变量 --ff-*<br/>按 fit 模式转换 rem / vw 或注入 scale / zoom 脚本<br/>renderTemplate() 拼装完整 HTML"]

        Step4A --> Step4B --> Step5 --> Step6A --> Step6B
    end

    LoopFrame --> Step4A
    Step6B --> Step7["阶段 7：文件落盘与诊断报告<br/>writeFileSync() 写入目标 HTML<br/>--report 打印节点/样式/回退/溢出/字体诊断"]
    Step7 --> NextFrame{"是否还有<br/>下一个画板?"}
    NextFrame -- "是" --> LoopFrame
    NextFrame -- "否" --> End(["返回输出文件路径列表 outs"])
```

---

## 3. 核心数据结构与模块划分

| 模块 / 类 | 代码行范围 | 核心职责 |
| :--- | :--- | :--- |
| 全局配置与常量表 `CFG` / `WEIGHT` / `BLEND` 等 | `21–69` | 控制图标尺寸阈值、插画判定阈值、遮挡剔除开关、适配模式及 PAGX 到 CSS 枚举映射 |
| 精确数值与基础工具 (`decompose` / `fmt` / `sigOf`) | `71–215` | 基于 `BigInt` 拆解 IEEE-754 双精度浮点数实现字节级对齐 Python 的银行家舍入（half-to-even），以及矩阵、颜色与 CSS 签名计算 |
| 零依赖 XML 解析器 (`El` / `parseXMLString`) | `217–313` | 防御 XXE 攻击的状态机式 XML 解析器，提供 `get` / `find` / `findall` / `iter` 等类 ElementTree 接口 |
| 中间表示节点 `class N` | `318–370` | 承载统一 IR 树（`box` / `text` / `input` / `shape` / `ph`），解耦 PAGX 原始结构与最终 HTML/CSS 发射 |
| 解析与构建器 `class Converter` | `373–2007` | 资源索引、遮挡剔除、几何包围盒计算、绘制样式提取、递归 IR 构建、自动布局逆向推断、矢量转内联 SVG |
| 语义标注器 `annotate(page)` | `2010–2110` | 基于字号、尺寸、位置与文本特征赋予 HTML5 语义标签（`header`/`nav`/`section`/`footer`/`button`/`h1`~`h3`）与上下文类名提示 |
| 代码生成器 `class Emitter` | `2113–2484` | CSS 规则签名去重、高频颜色与字体 CSS 变量提取、SVG `<symbol>` 精灵表合并、响应式单位换算与 HTML 树序列化 |
| 画板调度与 CLI 入口 (`find_frames` / `convert` / `main`) | `2486–2756` | 画板发现、多画板文件命名、视口缩放脚本注入、HTML 模板渲染、诊断报告打印与命令行参数解析 |

---

## 4. 分阶段深度执行流程解析

### 阶段 0：CLI 参数解析与输出路径锚定（`main`，第 2702–2737 行）

1. **参数扫描**：解析输入 `.pagx` 文件及可选参数（`-o/--output`、`--frame`、`--keep-decor`、`--no-cull`、`--icon-max`、`--svg-icons`、`--assets`、`--fit`、`--webfont`、`--font-css`、`--templates`、`--names`、`--report`）。
2. **配置合并**：通过 `Object.assign(CFG, ...)` 更新运行时全局参数。
3. **默认路径决议**：若未显式传入 `-o`，调用 `ensureD2cPath('assets', '<同名>.html')` 将输出定位到项目根目录 `.d2c/assets/` 下，随后调用 `convert(opts.input, dst, opts.frame, opts.report)`。

---

### 阶段 1：XML 安全解析与 `Converter` 资源索引（第 252–402、2541–2543 行）

1. **安全检查与 DOM 构建（`parse_xml` -> `parseXMLString`）**：
   - 首行使用正则 `/<!\s*(DOCTYPE|ENTITY)/i` 检测文档声明；一旦命中立即抛错拒绝解析，阻断 XXE 与实体膨胀风险（第 253–255 行）。
   - 单遍字符扫描跳过处理指令 `<?...?>`、注释 `<!--...-->` 与 `<![CDATA[...]]>`，解析标签层级与属性实体编码（`decodeEntities`），构建轻量 `El` 树。
2. **构建全局索引表（`new Converter`）**：
   - 遍历 `<Resources>` 建立三张核心字典：`this.comps`（`id -> Composition`）、`this.paths`（`id -> PathData`）、`this.images`（`id -> Image.source`）。
   - 遍历全树 `<Layer>` 建立 `this.byid`（`id -> Layer`），并将所有被 `mask="@..."` 引用的目标图层 ID 记入 `this.mask_ids`——后续 `visible(L)` 会自动屏蔽蒙版定义层本身，防止把蒙版几何当普通可见图层重复渲染。
   - 预扫描不支持的标签与滤镜（如非纯亮度缩放的 `ColorMatrixFilter`、位图调色参数、小型大写文本），计入 `this.diag.unsupported` 供 `--report` 诊断。

---

### 阶段 2：遮挡剔除预处理（`Converter.cull_occluded`，第 404–499 行）

设计稿中常见“底层残留旧元素、上层直接盖一块不透明白底背景板”的画法。若原样转译，底层死节点会污染 DOM 甚至破坏流式布局推断。`cull_occluded()` 在正式构建前做保守剔除：

1. **坐标可信护栏（`coordTrusted`）**：检查父容器是否为自动布局容器（`__layout`、`layout="horizontal|vertical"` 或含 `data-stack-mode`）。布局容器内的流式子节点坐标由排版引擎按间距累加决定，其自身 `matrix` 均停留在原点 `(0,0)`。因此**流式子节点既不作为被遮挡者，也不作为遮挡者**，避免将上下排开的两个白底区块误判为互相重叠遮挡（第 460–469 行）。
2. **父裁剪窗收缩**：若父容器带 `scrollRect` 或 `clipToBounds="true"`，先将被比较的底层包围盒收缩至父裁剪区内部（第 472–480 行）。
3. **实心不透明矩形判定（`_solidOpaqueRect`）**：仅当高层兄弟满足 `alpha >= 0.996`、无 `blendMode`、无 `BlurFilter`、几何为无圆角 `Rectangle`（排除椭圆、路径、圆角矩形四角漏空），且存在完全不透明纯色或全不透明色标渐变 `Fill`（排除可能带透明通道的 `ImagePattern`）时，才具备遮挡资格（第 415–446 行）。
4. **全扫描后一次性提交**：收集所有被完全覆盖（容差 `0.5px`）的底层节点赋给 `this.occluded`，并清空 `_exp`、`_stats`、`_rect`、`_sub` 记忆化缓存，确保下游统一由 `visible(L)` 闸门屏蔽。

---

### 阶段 3：目标画板发现（`find_frames`，第 2495–2555 行）

1. 优先查找所有 `data-node-type="15"`（ardot 画板标记）的 `<Layer>`，并收集其同级满足尺寸 `>= 320x320` 且 `data-node-type` 为 `4 / 15 / 16` 的兄弟画板（自动穿透 `__layout` 包装层）。
2. 若全文件无 `data-node-type="15"` 标记，则从根节点逐层剥离单子节点大容器包装，取顶层非文本（`data-node-type !== '13'`）层作为画板。
3. 若指定了 `--frame <name>`，按名称过滤；多画板输出时自动拼接 `-${slug(name)}.html` 后缀，逐个送入 `convert_frame()`。

---

### 阶段 4：递归 IR 树构建与自动流式布局推断（核心引擎）

#### 4.1 虚拟层展开与几何计算（`expand` / `lrect` / `overflows`）

- **`expand(L)`（第 516–543 行）**：剥离 ardot 导出的内部辅助层——遇到 `__layout` 提取布局描述并将其子层标记为 `in_layout = true`；遇到 `__clip` 标记 `clip = true` 并递归展开其内部子层。
- **`lrect(L)`（第 615–680 行）**：计算节点本地坐标系包围盒，内置多重几何校准：
  - **旋转/缩放线段双重变换防护**：Line 节点的 `width/height` 常存储变换后的世界包围盒，通过 `comp_local_rect(L)` 交叉验证避免 `prect()` 二次乘矩阵导致横竖颠倒（第 628–640 行）。
  - **0 尺寸退化细线兜底**：针对既无 `width/height` 又无子 `Layer` 的 1px 分隔线，回退读取引用 `Composition` 或内联 `Path` 的极值包围盒（第 654–668 行）。
- **`overflows(L)`（第 724–741 行）**：不仅检查直接子层 `prect` 是否越界（一阶检查），还通过 `subtree_extent(L)` 递归检查后代绝对定位子树是否越界（嵌套检查），精准决定 `clip` 容器是否真正需要输出 `overflow: hidden`。

#### 4.2 `Converter.build()` 七路分流决策树（第 1252–1349 行）

`build(L, in_layout, ox, oy, pw)` 对每个可见图层按严格优先级分流，构建 `class N` 中间节点树：

```mermaid
flowchart TD
    Entry(["cv.build(L, in_layout, ox, oy, pw)"]) --> CalcFlow["计算 flow = in_layout && is_flow(L)"]
    CalcFlow --> IsText{"1. is_text(L)?<br/>node-type=13 或含 TextBox"}
    IsText -- "是" --> TextNode["text_node()<br/>提取富文本 runs / 字重 / 渐变字<br/>relayout_lines 还原软换行<br/>判定 wrap / truncate / anchor"]
    TextNode --> RetText(["返回 [N(text)]"])

    IsText -- "否" --> IsMask{"2. 蒙版组?<br/>__masked_by* 且含 mask"}
    IsMask -- "是" --> MaskBox["masked_container()<br/>若仅平移变换则构建 overflow:hidden 盒<br/>提取蒙版圆角或 clip-path 并递归构建子层"]
    MaskBox --> MaskOk{"构建成功?"}
    MaskOk -- "是" --> RetMask(["返回 [N(box, clip=true)]"])
    MaskOk -- "否 (含旋转/空内容)" --> CalcStats

    IsMask -- "否" --> CalcStats["计算子树统计 st = stats(L)<br/>{text, img, graph, font}"]
    CalcStats --> ZeroText{"3. 无文本子树?<br/>st.text === 0"}

    ZeroText -- "是" --> ImgSlot{"is_image_slot?<br/>含位图且子层皆为蒙版组/叶图"}
    ImgSlot -- "是 (防非法蒙版 id 丢图)" --> GraphicCall["graphic(L, flow, ox, oy)"]
    ImgSlot -- "否" --> PanelOrToolbar{"是 ≥2 图标工具栏<br/>或是带绘制面板 panel_like?"}
    PanelOrToolbar -- "否" --> GraphicCall
    PanelOrToolbar -- "是 (需保留容器结构)" --> ExpandKids

    subgraph GraphicSub ["graphic() 图形与资源分流"]
        direction TB
        GraphicCall --> GImg{"st.img > 0?"}
        GImg -- "是" --> EmitImgPh["N(ph, img=true)<br/>绑定 ImagePattern src 与 fit"]
        GImg -- "否" --> GDecor{"非流式装饰层?<br/>模糊 / alpha &lt; 0.7 / 混合模式<br/>且未开 --keep-decor"}
        GDecor -- "是" --> ExportDecor["有效 id 且有像素 → N(ph, img=true) 导出 PNG<br/>否则丢弃 (diag.decor++)"]
        GDecor -- "否" --> GSimple{"无子层简单几何?<br/>Rectangle / Ellipse / Path"}
        GSimple -- "是" --> EmitShape["N(shape)<br/>纯 CSS 圆角 / 线段 / 阴影 / clip-path / matrix"]
        GSimple -- "否" --> GVector["复杂矢量 / 图标 → N(ph)<br/>按 icon_max(160px) 区分 img 或 icon<br/>若开 --svg-icons 则调 svg_of() 生成内联 SVG"]
    end

    ZeroText -- "否 (含文本)" --> ExpandKids["expand(L) 展开 __layout / __clip"]
    ExpandKids --> IsIllus{"4. 复杂插画?<br/>is_illustration()<br/>无布局 + graph ≥ 20 + 小字或高图字比"}
    IsIllus -- "是" --> RetIllus(["整体折叠为 [N(ph, img=true)]"])

    IsIllus -- "否" --> CheckTrans{"5. 透明无语义包装组?<br/>!flow && 无 layout && 无 paint<br/>&& !need_clip && 纯平移 && 不透明"}
    CheckTrans -- "是 (穿透包装层)" --> Penetrate(["累加偏移 (ox+tx, oy+ty)<br/>直接递归提升子节点列表"])

    CheckTrans -- "否" --> MakeBox["6. 构建容器 N(box)<br/>若子层全为 __wrap_row* 则合并为 flex-wrap:wrap<br/>否则常规递归 build() 子节点"]
    MakeBox --> EmptyCheck{"无子节点且无 paint?"}
    EmptyCheck -- "是" --> RetEmpty(["丢弃返回 []"])
    EmptyCheck -- "否" --> NeedFlowify{"7. n.layout === null?"}
    NeedFlowify -- "是" --> DoFlowify["flowify(n) 逆向推断流式布局"]
    NeedFlowify -- "否" --> CalcFits["content_fits(n) 校验内容高度<br/>collapse(n) 折叠冗余单子无绘制盒"]
    DoFlowify --> CalcFits --> RetBox(["返回 [折叠后节点]"])
```

#### 4.3 无布局容器的流式逆向推断引擎（`flowify` / `infer_stack`，第 1351–1584 行）

设计师在画板中经常不使用 Auto Layout（此时 `n.layout === null`，所有子元素仅带绝对坐标 `x, y`）。若全部输出 `position: absolute`，一旦业务文案变长就会重叠破版。`flowify(n, root)` 通过**二维投影切分（Guillotine Split）+ 背景吸收**将其逆向还原为标准 Flexbox 布局：

```mermaid
flowchart TD
    Start(["flowify(n, root)"]) --> AbsorbFirst["预处理：若首子节点 kids[0] 是同尺寸纯背景 shape<br/>将其 paint 吸收到容器 n.paint 并移除 kids[0]"]
    AbsorbFirst --> Infer["调用 infer_stack(n, root)"]

    Infer --> CheckTransform{"存在含旋转/斜切<br/>transform 的子节点?"}
    CheckTransform -- "是" --> Fail["推断失败：记录 diag.fallback"]
    CheckTransform -- "否" --> SplitOverflow["分离越出容器边界的装饰图形 layers<br/>保留容器内主体节点 rest"]
    SplitOverflow --> CheckRest{"rest 非空且<br/>(root 或未越出底边)?"}
    CheckRest -- "否" --> Fail
    CheckRest -- "是" --> SplitY["沿 Y 轴投影切分水平条带<br/>bands = Converter.split(rest, 'y')"]
    SplitY --> OverlapCheck{"仅 1 个条带但含多节点<br/>且不可 X 切分也无可吸收背景?"}
    OverlapCheck -- "是 (子节点整体重叠)" --> Fail

    OverlapCheck -- "否" --> ArrangeCol["arrange_col(bands, n.w, n.h)<br/>逐条带调用 region(b) 递归规约"]

    subgraph RegionRecurse ["region(ks) 区域递归规约"]
        direction TB
        RStart["输入同条带节点组 ks"] --> RSingle{"ks.length === 1?"}
        RSingle -- "是" --> RToFlow["to_flow(ks[0]) 转为流式节点"]
        RSingle -- "否" --> RSubY{"子区域可沿 Y 轴<br/>二次切分 ≥2 带?"}
        RSubY -- "是" --> RRecCol["构建 __band 列容器递归 arrange_col"]
        RSubY -- "否" --> RSubX{"可沿 X 轴切分<br/>≥2 列?"}
        RSubX -- "是" --> RRow["arrange_row() 构建横向 Flex 行<br/>自动识别顶/中/底对齐与等距 gap"]
        RSubX -- "否" --> RBg{"存在包络全组的底层背景<br/>absorbable(ks)?"}
        RBg -- "是" --> RAbsorb["absorb() 吸收背景 paint 或设为绝对背景层 bg_layer<br/>若符合输入框特征 input_field() 则转为 label + input<br/>否则对前景节点继续切分 arrange_col"]
        RBg -- "否" --> RStack["降级为局部固定尺寸堆叠盒 w.stacked = true"]
    end

    ArrangeCol --> RegionRecurse
    RegionRecurse --> GroupInset["group_inset(out, W)<br/>合并连续同左边距缩进条带为带左右 padding 的 __content 盒"]
    GroupInset --> MergeLayers["按 z 序插回越界装饰层 layers<br/>标记 n.inferred = true"]
    MergeLayers --> Done(["完成流式化"])

    Fail --> StaticFallback["回退兜底：在绝对定位子节点中选最靠下的文本盒 k<br/>若不破坏裁剪窗，设 k.static=true (position:relative)<br/>用容器 pad_top / pad_bottom 锚定使高度仍可随文案撑开"]
    StaticFallback --> Done
```

**流式推断中的两项精巧机制**：
- **表单输入框自动识别（`input_field`，第 1537–1558 行）**：在背景吸收（`absorb`）阶段，若容器高度在 `28~64px`、宽高比 `>= 3`、内部元素水平不重叠且最右侧文本匹配占位词正则（如 `请输入`、`搜索`、`Enter`、`Email` 等），自动将外层盒升级为 `<label>`（`role="field"`），并将占位文本升级为 `<input type="text|email" placeholder="...">` 且赋予 `flex: 1 1 0`。
- **失败兜底的静态撑高锚点（第 1363–1376 行）**：即便因局部重叠导致 `infer_stack` 失败（保留绝对定位），仍会挑选底部最深的可扩展文本节点设为 `position: relative`（`k.static = true`），配合容器 `padding-top` 与 `padding-bottom`，使得容器在文案折行时依然能向下自然撑高（裁剪窗口 `n.clip` 且内容越界时除外）。

---

### 阶段 5：语义化标注与类名上下文生成（`annotate`，第 2010–2110 行）

在输出 HTML 之前，`annotate(page)` 全树扫描一次中间表示，赋予语义标签 `n.tag`、角色 `n.role` 以及语义上下文 `n.is_ctx`：

1. **交互按钮识别（`is_button`）**：宽高不超过 `480x64`、未嵌套在其他 `button` 内、恰含 1 个单行文本及 `<= 2` 个图标/图形兄弟，且具备背景/边框/阴影+圆角样式（或图层名含 `按钮/button/btn`）的容器 -> `<button type="button">`（`role="btn"`）。
2. **标题与段落层级划分**：
   - 位于 `<button>` 或 `<label>` 内部的文本 -> `<span>`。
   - 全页最大字号（且 `>= 28px`）的首个文本 -> `<h1>`（唯一主标题，`role="title"`）。
   - 其余 `>= 28px` 文本 -> `<h2>`；`>= 20px` 且字重 `>= 500` -> `<h3>`（`role="subtitle"`）；其余常规文本 -> `<p>`。
3. **页面地标结构识别**：
   - **`<header>` 与 `<nav>`**：顶层前 3 个盒中满足高度 `<= 120px`、宽度 `>= 90%` 画板宽、贴顶（`y <= 1`）且含文本的盒标为 `<header>`；其内部首个含 `>= 3` 个带文本子项的横向行标为 `<nav>`。
   - **`<footer>`**：沿页面底部最后一个子盒链向下追踪，满足含 `>= 8` 段文本且命中版权正则（`© / copyright / 版权所有`）的最深容器标为 `<footer>`。
   - **`<section>`**：排除 `header` 与 `footer` 后，宽度 `>= 95%` 画板宽且高度 `>= 200px` 的最外层大区块标为 `<section>`；首个包含 `<h1>` 的区块赋予 `role="hero"`。
4. **语义化短类名提示（`n.hint`）**：向上查找最近的语义上下文祖先（`is_ctx = true`，如 `hero`、`header`、`card`、`btn`、`footer`），拼接出如 `.hero-title`、`.card-btn`、`.header-nav` 的高可读 CSS 类名基础词。

---

### 阶段 6：CSS 去重、响应式适配与 HTML 代码发射（`Emitter`，第 2113–2700 行）

```mermaid
flowchart LR
    PageIR["标注完成的 page IR 树"] --> FitMode["决议视口适配模式 fit<br/>auto: 宽 ≤ 750 选 rem, 宽 &gt; 750 选 scale"]
    FitMode --> Prepare["em.prepare(page)<br/>1. 统计最高频字体 dominant 挂到 .page<br/>2. 统计组件实例频次 comp_count"]
    Prepare --> EmitTree["递归 em.emit_kids() / em.emit()<br/>1. node_css() 计算节点精确样式与弹性盒属性<br/>2. cls(hint, css) 按 sigOf() 签名合并同样式类<br/>3. 富文本差异片段生成 span.hl<br/>4. 矢量图标 SHA-1 去重写入 SVG symbol<br/>5. 未就绪图形输出 .ph[data-node-id][data-export]"]
    EmitTree --> StyleSheet["em.stylesheet()<br/>1. 出现 ≥ 3 次的颜色抽为 :root 变量 --c1, --c2...<br/>2. 非系统字体生成 --ff-* 变量与 Google Fonts 链接<br/>3. rem / vw 模式全局换算 px 单位"]
    StyleSheet --> Assemble["fit_assets() + renderTemplate()<br/>拼装 Reset CSS + 精灵图 sprite + DOM body<br/>+ 可选复用组件 template + 缩放监听脚本"]
    Assemble --> WriteDisk(["writeFileSync 落盘 HTML<br/>可选 print_report() 输出诊断"])
```

`Emitter` 阶段包含多项保障“代码极简”与“文本可扩展”的关键细节：

1. **容器高度弹性化（`min-height` 替代死 `height`）**：
   - 在 `node_css()` 中，对于内部含流式文本且内容未故意溢出的非裁剪容器（`n.flow_text && n.fits && !n.clip`），自动将固定 `height` 改写为 `min-height`（第 2306–2313 行）；画板根 `.page` 同样采用 `min-height`（第 2614 行），确保文案增多时页面和卡片平滑拉长。
2. **单行省略号死锁护栏**：
   - 流内单行截断文本（`truncate = true`）使用 `max-width: 100%; overflow: hidden; text-overflow: ellipsis`。若其父级是 `hug` 宽度的横向 Flex 行，浏览器默认按 `max-content` 解析会导致百分比失效、省略号永不触发；`node_css()` 专门为该类横向行补上 `max-width: 100%` 钳制（第 2316–2322 行）。
3. **负间距兼容处理**：
   - CSS `gap` 不支持负值（如头像重叠排列）。`emit_kids()` 检测到 `lay.gap < 0` 时，自动在除首个外的流式兄弟上改用负 `margin-left` / `margin-top` 还原重叠效果（第 2450–2453 行）。
4. **基于签名的样式类合并与设计 Token 提炼**：
   - `cls(hint, css)` 对样式字典按键名与键值排序生成唯一签名 `sigOf(css)`，全页完全相同的样式共享同一个 CSS 类（第 209–213、2133–2145 行）。
   - `stylesheet()` 统计所有规则中的颜色字面量，出现 **3 次及以上**的色值自动提炼为 `:root` 下的 `--c1, --c2, ...` CSS 变量（第 2469–2477 行）。
5. **五种视口适配策略（`--fit`）**：
   - `auto`（默认）：画板宽 `<= 750px` 自动选 `rem`（移动端 H5），`> 750px` 自动选 `scale`（PC/宽屏落地页）。
   - `rem`：`1rem = 100px` 基准换算所有 `px`，配合 `:root` 动态 `html { font-size: min(..., calc(100vw / (W/100))) }`。
   - `vw`：注入 `--u: min(..., calc(100vw / W))`，所有像素值转为 `calc(N * var(--u))`。
   - `scale`：外包 `.page-wrap`，注入轻量 JS + `ResizeObserver` 在窄屏下按 `transform: scale(k)` 等比缩小并同步外框高度。
   - `zoom` / `none`：使用 `style.zoom` 缩放或保持原始 `px` 不缩放。

---

### 阶段 7：文件落盘与 `--report` 诊断体系（第 2628–2670 行）

`writeFileSync(dst, doc, 'utf8')` 写入最终 HTML 后，若开启 `--report`，`print_report()` 会输出完整的转译质量体检报告：
- 画板尺寸、选用的视口适配方式、各类节点与语义标签数量统计；
- 生成的去重 CSS 类总数、内联 SVG `<symbol>` 数量及超节点上限（`> 1500`）回退数；
- 装饰效果层转为 PNG 导出占位的数量 vs 被丢弃数量、遮挡剔除元素数、嵌套溢出补检裁剪窗数量；
- **布局回退原因明细**（如“子节点整体重叠”、“子节点含旋转 / 斜切”、“内容超出容器”）与**潜在单行文本溢出预警**；
- 未支持的 PAGX 元素/属性统计、高频复用组件列表，以及未配置 `--webfont` 时的非系统字体回退提示。

---

## 5. 常用命令行参数速查

以下示例从仓库根目录运行，需要在脚本同目录提供 `_contract.mjs`。使用仓库现有文件复现的步骤见[实稿参考基线](../../src/pagx/html/d2c/README.md#5-实稿参考基线)。

```bash
# 1. 默认转译（输出至 <项目根>/.d2c/assets/<同名>.html，自动根据画板宽度选择 rem 或 scale）
node tools/pagx2html/pagx2html.mjs 落地页@1x.pagx

# 2. 指定输出路径并打印详细转译诊断报告
node tools/pagx2html/pagx2html.mjs in.pagx -o out.html --report

# 3. 多画板文件中仅转译指定名称的画板
node tools/pagx2html/pagx2html.mjs in.pagx --frame 落地页

# 4. 将小尺寸纯矢量图标直接转为内联 SVG 精灵图 + 自动接入 Google Fonts + 强制 scale 适配
node tools/pagx2html/pagx2html.mjs in.pagx --svg-icons --webfont google --fit scale

# 5. 关联本地哈希图片目录 + 输出复用组件 <template> + 保留调试图层名属性 data-name
node tools/pagx2html/pagx2html.mjs in.pagx --assets ./images --templates --names
```
