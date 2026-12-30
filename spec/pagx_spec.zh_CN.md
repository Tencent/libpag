# PAGX 格式规范

## 1. 介绍（Introduction）

**PAGX**（Portable Animated Graphics XML）是一种基于 XML 的矢量动画标记语言。它提供了统一且强大的矢量图形与动画描述能力，旨在成为跨所有主要工具与运行时的矢量动画交换标准。

### 1.1 设计目标

- **开放可读**：纯文本 XML 格式，易于阅读和编辑，天然支持版本控制与差异对比，便于调试及 AI 理解与生成。

- **特性完备**：完整覆盖矢量图形、图片、富文本、滤镜效果、混合模式、遮罩等能力，满足复杂动效的描述需求。

- **精简高效**：提供简洁且强大的统一结构，兼顾静态矢量与动画的优化描述，同时预留未来交互和脚本的扩展能力。

- **生态兼容**：可作为 After Effects、Figma、腾讯设计等设计工具的通用交换格式，实现设计资产无缝流转。

- **高效部署**：设计资产可一键导出并部署到研发环境，转换为二进制 PAG 格式后获得极高压缩比和运行时性能。

### 1.2 文件结构

PAGX 是纯 XML 文件（`.pagx`），可引用外部资源文件（图片、视频、音频、字体等），也支持通过数据 URI 内嵌资源。文档也可以与图片一起打包为 ZIP 归档（见 2.12）。PAGX 与二进制 PAG 格式可双向互转：发布时转换为 PAG 以优化加载性能；开发、审查或编辑时可使用 PAGX 格式以便阅读和修改。

### 1.3 文档组织

本规范按以下顺序组织：

- **基础数据类型**：定义文档中使用的基本数据格式
- **文档结构**：描述 PAGX 文档的整体组织方式
- **自动布局**：定义布局尺寸、容器布局和约束定位机制
- **图层系统**：定义图层及其相关功能（样式、滤镜、遮罩）
- **矢量元素系统**：定义图层内的矢量元素及其处理模型
- **导入指令**：定义嵌入外部内容的导入指令（内联 `<svg>` 和 `import` 属性）

**附录**（方便速查）：

- **附录 A**：节点层级与包含关系
- **附录 B**：枚举类型速查
- **附录 C**：常见用法示例

---

## 2. 基础数据类型（Basic Data Types）

本节定义 PAGX 文档中使用的基础数据类型和命名规范。

### 2.1 命名规范

| 类别 | 规范 | 示例 |
|------|------|------|
| 元素名 | PascalCase，不缩写 | `Group`、`Rectangle`、`Fill` |
| 属性名 | camelCase，尽量简短 | `antiAlias`、`blendMode`、`fontSize` |
| 默认单位 | 像素（无需标注） | `width="100"` |
| 角度单位 | 度 | `rotation="45"` |

### 2.2 属性表格约定

本规范中的属性表格统一使用"默认值"列描述属性的必填性：

| 默认值格式 | 含义 |
|------------|------|
| `(必填)` | 属性必须指定，没有默认值 |
| 具体值（如 `0`、`true`、`normal`） | 属性可选，未指定时使用该默认值 |
| `-` | 属性可选，未指定时不生效 |

### 2.3 通用属性

以下属性可用于任意元素，不在各节点的属性表中重复列出：

| 属性 | 类型 | 说明 |
|------|------|------|
| `id` | string | 唯一标识符，用于被其他元素引用（如遮罩、颜色源）。在文档中必须唯一，不能为空或包含空白字符 |
| `data-*` | string | 自定义数据属性，用于存储应用特定的私有数据。`*` 可替换为任意名称（如 `data-name`、`data-layer-id`），运行时忽略这些属性 |

**自定义属性说明**：

- 属性名必须以 `data-` 开头，后跟至少一个字符
- 属性名只能包含小写字母、数字和连字符（`-`），不能以连字符结尾
- 属性值为任意字符串，由创建该属性的应用自行解释
- 运行时不处理这些属性，仅用于工具间传递元数据或存储调试信息

**示例**：

```xml
<Layer data-name="背景图层" data-figma-id="12:34" data-exported-by="PAGExporter">
    <Rectangle width="100" height="100"/>
    <Fill color="#FF0000"/>
</Layer>
```

### 2.4 基本数值类型

| 类型 | 说明 | 示例 |
|------|------|------|
| `float` | 浮点数 | `1.5`、`-0.5`、`100` |
| `int` | 整数 | `400`、`0`、`-1` |
| `bool` | 布尔值 | `true`、`false` |
| `string` | 字符串 | `"Arial"`、`"myLayer"` |
| `enum` | 枚举值 | `normal`、`multiply` |
| `idref` | ID 引用 | `@gradientId`、`@maskLayer` |
| `Dimension` | 非负浮点数（像素），或其后跟 `%` 表示相对父容器对应轴（内缩 padding 后）的百分比。 | `100`、`0.5`、`50%`、`100%` |

### 2.5 点（Point）

点使用逗号分隔的两个浮点数表示：

```
"x,y"
```

**示例**：`"100,200"`、`"0.5,0.5"`、`"-50,100"`

### 2.6 矩形（Rect）

矩形使用逗号分隔的四个浮点数表示：

```
"x,y,width,height"
```

**示例**：`"0,0,100,100"`、`"10,20,200,150"`

### 2.7 变换矩阵（Matrix）

#### 2D 变换矩阵

2D 变换使用 6 个逗号分隔的浮点数表示，对应标准 2D 仿射变换矩阵：

```
"a,b,c,d,tx,ty"
```

矩阵形式：
```
| a  c  tx |
| b  d  ty |
| 0  0  1  |
```

**单位矩阵**：`"1,0,0,1,0,0"`

#### 3D 变换矩阵

3D 变换使用 16 个逗号分隔的浮点数表示，列优先顺序：

```
"m00,m10,m20,m30,m01,m11,m21,m31,m02,m12,m22,m32,m03,m13,m23,m33"
```

### 2.8 颜色（Color）

PAGX 支持两种颜色表示方式：

#### HEX 格式（十六进制）

HEX 格式用于表示 sRGB 色域的颜色，使用 `#` 前缀的十六进制值：

| 格式 | 示例 | 说明 |
|------|------|------|
| `#RGB` | `#F00` | 3 位简写，每位扩展为两位（等价于 `#FF0000`） |
| `#RRGGBB` | `#FF0000` | 6 位标准格式，不透明 |
| `#RRGGBBAA` | `#FF000080` | 8 位带 Alpha，Alpha 在末尾（与 CSS 一致） |

#### 浮点数格式

浮点数格式使用 `色域(r, g, b)` 或 `色域(r, g, b, a)` 的形式表示颜色，支持 sRGB 和 Display P3 两种色域：

| 色域 | 格式 | 示例 | 说明 |
|------|------|------|------|
| sRGB | `srgb(r, g, b)` | `srgb(1.0, 0.5, 0.2)` | sRGB 色域，各分量 0.0~1.0 |
| sRGB | `srgb(r, g, b, a)` | `srgb(1.0, 0.5, 0.2, 0.8)` | 带透明度 |
| Display P3 | `p3(r, g, b)` | `p3(1.0, 0.5, 0.2)` | Display P3 广色域 |
| Display P3 | `p3(r, g, b, a)` | `p3(1.0, 0.5, 0.2, 0.8)` | 带透明度 |

**注意**：
- 色域标识符（`srgb` 或 `p3`）和括号**不能省略**
- 广色域颜色（Display P3）的分量值可以超出 [0, 1] 范围，以表示超出 sRGB 色域的颜色
- sRGB 浮点格式与 HEX 格式表示相同的色域，可根据需要选择

#### 颜色源引用

使用 `@resourceId` 引用 Resources 中定义的颜色源（渐变、图案等）。

### 2.9 混合模式（Blend Mode）

混合模式定义源颜色（S）如何与目标颜色（D）组合。

| 值 | 公式 | 说明 |
|------|------|------|
| `normal` | S | 正常（覆盖） |
| `multiply` | S × D | 正片叠底 |
| `screen` | 1 - (1-S)(1-D) | 滤色 |
| `overlay` | multiply/screen 组合 | 叠加 |
| `darken` | min(S, D) | 变暗 |
| `lighten` | max(S, D) | 变亮 |
| `colorDodge` | D / (1-S) | 颜色减淡 |
| `colorBurn` | 1 - (1-D)/S | 颜色加深 |
| `hardLight` | multiply/screen 反向组合 | 强光 |
| `softLight` | 柔和版叠加 | 柔光 |
| `difference` | \|S - D\| | 差值 |
| `exclusion` | S + D - 2SD | 排除 |
| `hue` | D 的饱和度和亮度 + S 的色相 | 色相 |
| `saturation` | D 的色相和亮度 + S 的饱和度 | 饱和度 |
| `color` | D 的亮度 + S 的色相和饱和度 | 颜色 |
| `luminosity` | S 的亮度 + D 的色相和饱和度 | 亮度 |
| `plusLighter` | S + D | 相加（趋向白色） |
| `plusDarker` | S + D - 1 | 相加减一（趋向黑色） |

### 2.10 路径数据语法（Path Data Syntax）

路径数据使用 SVG 路径语法，由一系列命令和坐标组成。

**路径命令**：

| 命令 | 参数 | 说明 |
|------|------|------|
| M/m | x y | 移动到（绝对/相对） |
| L/l | x y | 直线到 |
| H/h | x | 水平线到 |
| V/v | y | 垂直线到 |
| C/c | x1 y1 x2 y2 x y | 三次贝塞尔曲线 |
| S/s | x2 y2 x y | 平滑三次贝塞尔 |
| Q/q | x1 y1 x y | 二次贝塞尔曲线 |
| T/t | x y | 平滑二次贝塞尔 |
| A/a | rx ry rotation large-arc sweep x y | 椭圆弧 |
| Z/z | - | 闭合路径 |

### 2.11 外部资源引用（External Resource Reference）

外部资源通过相对路径或数据 URI 引用，适用于图片、视频、音频、字体等文件。

```xml
<!-- 相对路径引用 -->
<Image source="photo.png"/>
<Image source="assets/icons/logo.png"/>

        <!-- 数据 URI 内嵌 -->
<Image source="data:image/png;base64,iVBORw0KGgo..."/>
```

**路径解析规则**：

- **相对路径**：相对于 PAGX 文件所在目录解析，支持 `../` 引用父目录
- **数据 URI**：以 `data:` 开头，格式为 `data:<mediatype>;base64,<data>`，仅支持 base64 编码
- 路径分隔符统一使用 `/`（正斜杠），不支持 `\`（反斜杠）

### 2.12 PAGX 归档（PAGX Archive）

PAGX 归档是 `PAGXExporter::ToData()` 产出的 ZIP 包，用于把一份文档与内嵌图片一起打包。包内的
XML 与 `PAGXExporter::ToXML()` 的输出完全一致，因此归档不引入任何新的文档语义。

**目录结构**：

| 条目 | 必需 | 说明 |
|---|---|---|
| `document.pagx` | 是 | 根文档，位于归档根目录 |
| `images/<name>.<ext>` | 否 | `document.pagx` 引用的图片数据 |

**规则**：

- `document.pagx` 是读取方打开的第一个条目，其他条目都不包含文档。
- 其余条目全部位于 `images/` 下，其路径与文档中 `source` 或 `image` 属性的取值完全一致，
  读取方按目录文档相同的相对路径规则解析。
- 条目路径不得包含绝对路径、`..` 段或反斜杠。条目名按大小写不敏感比较，保证在不区分大小写
  的文件系统上也能正确解包。
- 扩展名跟随嗅探出的实际格式（`png`、`jpeg`、`webp`、`gif`、`avif`、`heic`、`svg`）；
  无法识别的字节使用 `bin`，不会标成它并不是的格式。
- 归档不保证自包含：本地文件路径、`hash:` 引用和远程 URL 会原样保留在 XML 中，
  `PAGXExporter::ToData()` 通过 `warnings` 逐条报告这些引用；`errorMsg` 只表示导出失败。

---

## 3. 文档结构（Document Structure）

本节定义 PAGX 文档的整体结构。

### 3.1 坐标系统

PAGX 使用标准的 2D 笛卡尔坐标系：

- **原点**：位于画布左上角
- **X 轴**：向右为正方向
- **Y 轴**：向下为正方向
- **角度**：顺时针方向为正（0° 指向 X 轴正方向）
- **单位**：所有长度值默认为像素，角度值默认为度

### 3.2 根元素（pagx）

`<pagx>` 是 PAGX 文档的根元素，定义画布尺寸并直接包含图层列表。

> [Sample](samples/document_structure.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `width` | float | (必填) | 画布宽度 |
| `height` | float | (必填) | 画布高度 |
| `viewModel` | idref | — | ViewModel 引用 `"@id"` |
| `targetLayer` | idref | — | 默认静态输出目标 Layer 引用 `"@id"`，必须与 `outputBounds` 成对出现 |
| `outputBounds` | rect | — | 文档根坐标下的默认静态输出窗口 `x,y,width,height`，必须与 `targetLayer` 成对出现 |

**画布裁剪**：渲染整个画布时，由 `width` 和 `height` 定义的画布作为渲染边界，超出画布区域的内容会被裁剪，不参与渲染。

**图层渲染顺序**：图层按文档顺序依次渲染，文档中靠前的图层先渲染（位于下方），靠后的图层后渲染（位于上方）。

**默认静态输出视图**：`targetLayer` 与 `outputBounds` 共同声明以某个 Layer 的静态快照作为文档默认输出。`width` 与 `height` 仍然是布局画布；输出 Surface 是 `outputBounds` 矩形，允许负原点。`outputBounds` 采用 schema 的 `RectType` 词法：四个以逗号分隔的十进制数，不允许指数、前导 `+` 或空白。支持该视图的消费者只渲染目标 Layer：其祖先与前序兄弟仅提供坐标上下文和背景采样像素（供 Glass、BackgroundBlur 等依赖背景的样式使用），不作为输出交付；后序兄弟不参与。Composition 资源内部的 Layer 不可寻址。两个属性必须同时出现，只指定其一是错误。目标必须是可通过文档顶层图层树唯一到达的 Layer。本期仅支持静态快照：目标视图与动画、状态机或数据绑定同时出现的文档会被拒绝。不支持该视图的消费者必须显式拒绝该文档，不能退化为渲染整页。

目标的输出不受祖先裁剪或根画布边界的裁剪，因此布局画布之外的内容也可以出现在 `outputBounds` 窗口内。目标自身的变换、不透明度、可见性、蒙版和裁剪仍然生效，包括 `scrollRect` 以及 `clipToBounds` 产生的裁剪；输出窗口不会替代这些目标层属性。

### 3.3 资源区（Resources）

`<Resources>` 定义可复用的资源，包括图片、路径数据、颜色源和 Composition。资源通过 `id` 属性标识，在文档其他位置通过 `@id` 形式引用。

**元素位置**：Resources 元素可放置在根元素内的任意位置，对位置没有限制。解析器必须支持元素引用在文档后面定义的资源或图层（即前向引用）。

> [Sample](samples/resources.pagx)

#### 3.3.1 图片（Image）

图片资源定义可在文档中引用的位图数据。

```xml
<Image source="photo.png"/>
<Image source="data:image/png;base64,..."/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `source` | string | (必填) | 文件路径或数据 URI |

**支持格式**：PNG、JPEG、WebP、GIF

#### 3.3.2 路径数据（PathData）

PathData 定义可复用的路径数据，供 Path 元素和 TextPath 修改器引用。

```xml
<PathData id="curvePath" data="M 0 0 C 50 0 50 100 100 100"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `data` | string | (必填) | SVG 路径数据 |

#### 3.3.3 颜色源（Color Source）

颜色源定义可用于填充和描边的颜色，支持两种使用方式：

1. **共享定义**：在 `<Resources>` 中预定义，通过 `@id` 引用。适用于**被多处引用**的颜色源。
2. **内联定义**：直接嵌套在 `<Fill>` 或 `<Stroke>` 元素内部。适用于**仅使用一次**的颜色源，更简洁。

##### 纯色（SolidColor）

```xml
<SolidColor color="#FF0000"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `color` | Color | (必填) | 颜色值 |

##### 线性渐变（LinearGradient）

线性渐变沿起点到终点的方向插值。

> [Sample](samples/linear_gradient.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `startPoint` | Point | `0,0` | 起点 |
| `endPoint` | Point | `1,0` | 终点 |
| `matrix` | Matrix | 单位矩阵 | 在所选坐标空间中叠加的变换矩阵，详见[颜色源坐标系统](#颜色源坐标系统) |
| `fitsToGeometry` | boolean | true | 渐变的坐标空间。`true` 时为几何元素自身包围盒的归一化 0-1 坐标系；`false` 时为父级容器（Layer 或 Group）的坐标系。详见[颜色源坐标系统](#颜色源坐标系统) |

**计算**：对于点 P，其颜色由 P 在起点-终点连线上的投影位置决定。

##### 径向渐变（RadialGradient）

径向渐变从中心向外辐射。

> [Sample](samples/radial_gradient.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `center` | Point | `0.5,0.5` | 中心点 |
| `radius` | float | `0.5` | 渐变半径 |
| `matrix` | Matrix | 单位矩阵 | 在所选坐标空间中叠加的变换矩阵，详见[颜色源坐标系统](#颜色源坐标系统) |
| `fitsToGeometry` | boolean | true | 渐变的坐标空间。`true` 时为几何元素自身包围盒的归一化 0-1 坐标系；`false` 时为父级容器（Layer 或 Group）的坐标系。详见[颜色源坐标系统](#颜色源坐标系统) |

**计算**：对于点 P，其颜色由 `distance(P, center) / radius` 决定。

##### 锥形渐变（ConicGradient）

锥形渐变（也称扫描渐变）沿圆周方向插值。

> [Sample](samples/conic_gradient.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `center` | Point | `0.5,0.5` | 中心点 |
| `startAngle` | float | 0 | 起始角度 |
| `endAngle` | float | 360 | 结束角度 |
| `matrix` | Matrix | 单位矩阵 | 在所选坐标空间中叠加的变换矩阵，详见[颜色源坐标系统](#颜色源坐标系统) |
| `fitsToGeometry` | boolean | true | 渐变的坐标空间。`true` 时为几何元素自身包围盒的归一化 0-1 坐标系；`false` 时为父级容器（Layer 或 Group）的坐标系。详见[颜色源坐标系统](#颜色源坐标系统) |

**计算**：对于点 P，其颜色由 `atan2(P.y - center.y, P.x - center.x)` 在 `[startAngle, endAngle]` 范围内的比例决定。

**角度约定**：遵循全局坐标系约定（见 §3.1）：0° 指向**右侧**（X 轴正方向），角度沿**顺时针**递增。这与 CSS `conic-gradient`（0° 指向顶部）不同。常用参考角度：

| 角度 | 方向 |
|------|------|
| 0°   | 右 (3 点钟) |
| 90°  | 下 (6 点钟) |
| 180° | 左 (9 点钟) |
| 270° | 上 (12 点钟) |

##### 菱形渐变（DiamondGradient）

菱形渐变从中心向四角辐射。

> [Sample](samples/diamond_gradient.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `center` | Point | `0.5,0.5` | 中心点 |
| `radius` | float | `0.5` | 渐变半径 |
| `matrix` | Matrix | 单位矩阵 | 在所选坐标空间中叠加的变换矩阵，详见[颜色源坐标系统](#颜色源坐标系统) |
| `fitsToGeometry` | boolean | true | 渐变的坐标空间。`true` 时为几何元素自身包围盒的归一化 0-1 坐标系；`false` 时为父级容器（Layer 或 Group）的坐标系。详见[颜色源坐标系统](#颜色源坐标系统) |

**计算**：对于点 P，其颜色由切比雪夫距离 `max(|P.x - center.x|, |P.y - center.y|) / radius` 决定。

##### 渐变色标（ColorStop）

```xml
<ColorStop offset="0.5" color="#FF0000"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `offset` | float | (必填) | 位置 0.0~1.0 |
| `color` | Color | (必填) | 色标颜色 |

**渐变通用规则**：

- **色标插值**：相邻色标之间使用线性插值
- **色标边界**：
    - `offset < 0` 的色标被视为 `offset = 0`
    - `offset > 1` 的色标被视为 `offset = 1`
    - 如果没有 `offset = 0` 的色标，使用第一个色标的颜色填充
    - 如果没有 `offset = 1` 的色标，使用最后一个色标的颜色填充

##### 图片填充（ImagePattern）

图片图案使用图片作为颜色源。

```xml
<ImagePattern image="@img1" tileModeX="repeat" tileModeY="repeat"/>
<ImagePattern image="avatar.png" tileModeX="repeat" tileModeY="repeat"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `image` | string | (必填) | 图片来源：`@id` 资源引用、文件路径或 data URI |
| `tileModeX` | TileMode | decal | X 方向平铺模式 |
| `tileModeY` | TileMode | decal | Y 方向平铺模式 |
| `filterMode` | FilterMode | linear | 纹理过滤模式 |
| `mipmapMode` | MipmapMode | linear | Mipmap 模式 |
| `matrix` | Matrix | 单位矩阵 | 作用于图片本地坐标系的变换矩阵，详见[颜色源坐标系统](#颜色源坐标系统) |
| `scaleMode` | ScaleMode | letterBox | 将变换后的图片适配到每个几何元素包围盒时使用的缩放规则。为 `none` 时图片直接放置在父级容器（Layer 或 Group）的坐标系中、不做适配，详见[颜色源坐标系统](#颜色源坐标系统) |

**TileMode（平铺模式）**：`clamp`（钳制）、`repeat`（重复）、`mirror`（镜像）、`decal`（贴花）

**FilterMode（纹理过滤模式）**：`nearest`（最近邻）、`linear`（双线性插值）

**MipmapMode（Mipmap 模式）**：`none`（禁用）、`nearest`（最近级别）、`linear`（线性插值）

**ScaleMode（缩放模式）**：`none`（不适配）、`stretch`（拉伸）、`letterBox`（等比缩放留白）、`zoom`（等比缩放裁剪）

**完整示例**：演示不同平铺模式的图片填充

> [Sample](samples/image_pattern.pagx)

##### 颜色源坐标系统

除纯色外，所有颜色源（渐变、图片填充）都通过自己的属性，在两种坐标空间之间二选一：

- **渐变**：由 `fitsToGeometry` 控制（默认 `true`）。
- **ImagePattern**：由 `scaleMode` 控制（默认 `letterBox`）；任何非 `none` 的取值都启用按几何元素适配，`scaleMode="none"` 切换到绝对坐标。

**相对坐标（默认 — 按几何元素适配）**：

渐变参数（`startPoint`、`endPoint`、`center`、`radius` 等）位于 `(0, 0)`-`(1, 1)` 的归一化空间，映射到**每个几何元素自身的包围盒**；ImagePattern 图片按 `scaleMode` 适配每个几何元素的包围盒。填充随几何尺寸自动伸缩，多个不同尺寸的几何元素共用同一颜色源时，每个几何元素都获得自己适配后的填充。

**绝对坐标（可选 — `fitsToGeometry="false"` / `scaleMode="none"`）**：

参数位于**父级容器（Layer 或 Group）的坐标系**中，原点在 `(0, 0)`。同一容器下的多个几何元素共用一份连续填充；改几何尺寸不会再缩放填充，但对父级容器施加变换会让两者一起移动。

`matrix` 属性在上述坐标之上叠加：

- **渐变**：在所选坐标空间下叠加，对所有渐变参数统一生效。
- **ImagePattern**：作用于图片本地坐标系（原始图片 rect，原点在左上），先对图片做变换，然后再按 `scaleMode` 放进几何元素。

**示例**：在 Layer 内的 300×300 矩形上以绝对坐标绘制线性渐变：

> [Sample](samples/color_source_coordinates.pagx)

- `fitsToGeometry="false"` + 给父 Layer 设 `scale(2, 2)`：矩形变为 600×600，渐变随之放大。
- `fitsToGeometry="false"` + 直接把 Rectangle 的 `width`/`height` 改为 600×600：矩形放大，但渐变仍锚定在 Layer，只覆盖左上四分之一。
- 默认 `fitsToGeometry="true"`：渐变始终按矩形当前包围盒重新适配。

#### 3.3.4 合成（Composition）

合成用于内容复用（类似 After Effects 的 Pre-comp）。

> [Sample](samples/composition.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `width` | float | (必填) | 合成宽度 |
| `height` | float | (必填) | 合成高度 |
| `viewModel` | idref | — | ViewModel 引用 `"@id"` |

**子元素**：

| 元素 | 类别 | 说明 |
|------|------|------|
| `<Animations>` | animations | `<Animation>`（关键帧时间线）和 `<StateMachine>`（状态机）的容器，用于驱动此 Composition 内图层上的属性动画 |
| `<DataBind>` | dataBinds | 数据绑定，将 ViewModel 属性连接到渲染节点通道 |

#### 3.3.5 字体（Font）

Font 定义嵌入字体资源，包含子集化的字形数据（矢量轮廓或位图）。PAGX 文件通过嵌入字形数据实现完全自包含，确保跨平台渲染一致性。

```xml
<!-- 嵌入矢量字体 -->
<Font id="myFont" unitsPerEm="1000">
  <Glyph advance="600" path="M 50 0 L 300 700 L 550 0 Z"/>
  <Glyph advance="550" path="M 100 0 L 100 700 L 400 700 C 550 700 550 400 400 400 Z"/>
</Font>

<!-- 嵌入位图字体（Emoji） -->
<Font id="emojiFont" unitsPerEm="136">
  <Glyph advance="136" image="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAUA..."/>
  <Glyph advance="136" image="emoji/heart.png" offset="0,-5"/>
</Font>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `unitsPerEm` | int | 1000 | 字体设计空间单位。渲染时按 `fontSize / unitsPerEm` 缩放 |
| `file` | string | — | 外部字体文件路径。设置后，Font 节点引用外部 TTF/OTF 文件。相对路径基于 PAGX 文件所在目录解析。`pagx embed` 会扫描带 `file` 的 Font 节点，加载字体并注册用于文本排版。嵌入后，`file` 仍被保留以便溯源，嵌入的字形数据则存放在独立的 Font 节点中。 |

**一致性约束**：同一 Font 内的所有 Glyph 必须使用相同类型（全部 `path` 或全部 `image`），不允许混用。

**GlyphID 规则**：
- **GlyphID 从 1 开始**：Glyph 列表的索引 + 1 = GlyphID
- **GlyphID 0 保留**：表示缺失字形，不渲染

##### 字形（Glyph）

Glyph 定义单个字形的渲染数据。`path` 和 `image` 二选一必填，不能同时指定。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `advance` | float | (必填) | 水平步进宽度，设计空间坐标（unitsPerEm 单位） |
| `path` | string | - | SVG 路径数据（矢量轮廓） |
| `image` | string | - | 图片数据（base64 数据 URI）或外部文件路径 |
| `offset` | Point | 0,0 | 字形偏移量，设计空间坐标（通常用于位图字形） |

**字形类型**：
- **矢量字形**：指定 `path` 属性，使用 SVG 路径语法描述轮廓
- **位图字形**：指定 `image` 属性，用于 Emoji 等彩色字形，可通过 `offset` 调整位置

**坐标系说明**：字形路径、偏移和步进均使用设计空间坐标。渲染时根据 GlyphRun 的 `fontSize` 和 Font 的 `unitsPerEm` 计算缩放比例：`scale = fontSize / unitsPerEm`。

### 3.4 文档层级结构

PAGX 文档采用层级结构组织内容：

```
<pagx>                          ← 根元素（画布尺寸）
├── <Layer>*                    ← 内容与子图层（递归）
│   ├── VectorElements          ← 几何、修改器、绘制器、Group、TextBox
│   ├── LayerStyles / Filters   ← 视觉效果
│   └── <Layer>*                ← 子图层
└── <Resources>                 ← 可选的可复用定义
    ├── Image, PathData, Font   ← 资源
    ├── 颜色源                  ← 渐变、SolidColor、ImagePattern
    └── <Composition>           ← 可复用的图层子树
```

详细的节点分类和包含规则见附录 A。

---

## 4. 自动布局（Auto Layout）

自动布局让元素声明布局意图，由引擎自动计算坐标和尺寸。布局分两层：**容器布局**控制 Layer 之间的排列，**约束定位**控制元素相对于容器的定位。两者可以单独使用，也可以组合使用。所有布局计算在解析阶段一次性完成，之后布局属性即被丢弃，运行时只保留计算结果。

### 4.1 布局尺寸（Layout Size）

`width`/`height` 属性声明容器的布局尺寸，是两种布局机制的共同基础——容器布局用它确定子 Layer 的可用空间，约束定位用它作为定位的参考系。Layer 和 Group 都可以拥有布局尺寸。

对于子 Layer，容器布局和约束定位是**互斥**的——参与容器布局的子 Layer 由容器控制尺寸，不参与的由约束控制：

**容器布局中**（子 Layer 参与 `layout="horizontal"/"vertical"`）：
- 主轴：有显式 `width`/`height` → 固定（忽略 flex）；无显式尺寸且 `flex=0`（默认）→ 内容测量；无显式尺寸且 `flex>0` → 按 flex 权重按比例分配剩余空间
- 交叉轴：`alignment="stretch"` 为未设交叉轴尺寸的子元素拉伸填满（已设交叉轴尺寸的保持不变）

**约束定位中**（无容器布局或子 Layer 设 `includeInLayout="false"`）：
1. **对边约束**：对边同设约束（`left`+`right` 或 `top`+`bottom`）从父容器推导尺寸（如 `width = 父.width - left - right`），**始终覆盖**显式尺寸
2. **显式 `width`/`height`**（包括百分比值）：直接设置 `width`/`height` 属性。百分比值（如 `50%`）从父容器**内缩 padding 后**的布局尺寸推导（如 `width = (父.width - 父.padding.left - 父.padding.right) × 0.5`）。如果父容器对应轴仍在解析中（内容测量型父容器的第一轮），百分比值此时无法求解，子元素在该轴上回退到自身的首选尺寸。
3. **内容测量**：当以上都未设置时，引擎自动从内容边界计算尺寸——容器会被内容撑大。

   对 Group 和 Layer，测量值从本地原点 (0,0) 到所有内部元素内容边界（含约束贡献的边距）的右下角坐标，确保测量结果不受内部元素排放位置的影响。对 Text，测量值为行盒边界（字形推进宽度之和 × 字体指标行高）。

   这种内容驱动尺寸的机制支持自适应布局模式，例如自动宽度按钮（一个带 `layout="horizontal"` + `padding` 的 Layer 包裹 Text 元素，Layer 自动根据文本内容加内边距计算尺寸）。

这些来源确保容器在布局计算时几乎总有尺寸可用。显式设置 `width`/`height` 只在需要特定设计尺寸（不等于内容自然尺寸）时才必要。

布局尺寸本身不产生直接的渲染效果，仅向下传递尺寸信息供子元素的约束定位使用。布局尺寸和约束计算在元素的本地坐标系中完成。变换（`matrix`/`matrix3D`/`z` 以及旋转/缩放/剪切/透视分量）在布局计算结果之上叠加——不参与布局计算，也不影响兄弟节点或父节点的位置。Layer 显式设置的 `x`/`y` 同样属于其局部变换：当约束或容器布局为 Layer 生成位置时，该位置在局部变换之外叠加（`T(layoutPosition) * local`），因此 `x`/`y` 会与之相加，而不是被覆盖（见 §5.2 变换属性优先级）。

### 4.2 容器布局（Container Layout）

将父 Layer 的 `layout` 属性设为 `horizontal` 或 `vertical` 后，所有子 Layer 沿指定轴自动排列。语义上是 CSS Flexbox 的子集。

```xml
<!-- 三个等宽卡片水平排列 -->
<Layer width="920" height="200" layout="horizontal" gap="14" padding="20">
  <Layer flex="1"><!-- 卡片 A --></Layer>
  <Layer flex="1"><!-- 卡片 B --></Layer>
  <Layer flex="1"><!-- 卡片 C --></Layer>
</Layer>
```

三个子 Layer 均未设 `width` 且 `flex="1"`，等分可用宽度：`(920 - 40 - 28) / 3 = 284`。

#### 属性

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `layout` | LayoutMode | none | 子图层容器布局模式 |
| `gap` | float | 0 | 相邻子 Layer 沿主轴方向的间距 |
| `wrap` | bool | false | 子 Layer 放不下的情况下是否换行排列。仅在 `layout="horizontal"`（向下换行）或 `layout="vertical"`（向右换列）时生效。静态布局输入：不可作为动画目标，不支持数据绑定 |
| `lineArrangement` | `start` / `spaceBetween` | `start` | 换行后的行组或列组沿交叉轴的排列。`start` 使用有效行距，`spaceBetween` 在相邻行或列之间均分剩余空间。仅在启用换行的布局中生效，不支持动画和数据绑定 |
| `lineGap` | float（非负） | -（跟随 `max(0, gap)`） | `lineArrangement="start"` 时相邻两行或两列之间的交叉轴间距。缺省时动态跟随 `max(0, gap)`；显式指定非负有限值（包括 `0` 以及恰好等于 `gap` 的值）则为固定行距，即使 `wrap` 为 false 也原样保留。只在相邻行/列之间计一次（空流或最后一行之后不计）。静态布局输入：不可作为动画目标，不支持数据绑定 |
| `flex` | float | 0 | 主轴弹性权重。子元素无显式主轴尺寸时：`flex=0`（默认）使用内容测量尺寸；`flex>0` 按权重按比例分配剩余空间。设置了显式 `width`/`height` 时忽略此属性 |
| `padding` | float 或 "t,r,b,l" | 0 | 内缩布局内容区域和所有内容（VectorElements 和子 Layers）的约束参考系。支持单值（四边均匀）、两值（垂直,水平）、四值（上,右,下,左），与 CSS shorthand 一致 |
| `alignment` | Alignment | stretch | 交叉轴对齐方式 |
| `arrangement` | Arrangement | start | 主轴排布方式 |
| `includeInLayout` | bool | true | 是否参与父容器的布局排列，设为 false 时脱离布局流 |

**LayoutMode**：

| 值 | 说明 |
|------|------|
| `none` | 无容器布局，子图层使用约束属性（`left`/`top`）定位（默认值） |
| `horizontal` | 主轴水平方向，交叉轴垂直方向 |
| `vertical` | 主轴垂直方向，交叉轴水平方向 |

**Alignment（交叉轴对齐）**：

| 值 | 说明 |
|------|------|
| `start` | 交叉轴起始端对齐 |
| `center` | 交叉轴居中对齐 |
| `end` | 交叉轴末尾端对齐 |
| `stretch` | 拉伸填满交叉轴可用空间，即容器交叉轴尺寸减去两侧 padding（仅对未设交叉轴尺寸的子 Layer 生效） |

**Arrangement（主轴排布）**：

| 值 | 说明 |
|------|------|
| `start` | 主轴起始端排布 |
| `center` | 主轴居中排布 |
| `end` | 主轴末尾端排布 |
| `spaceBetween` | 子元素之间均匀分布，首尾贴边 |
| `spaceEvenly` | 所有间距完全相等，包括首尾两端 |
| `spaceAround` | 每个子元素两侧等间距，首尾间距为元素间距的一半 |

当 `arrangement` 为 `spaceBetween`、`spaceEvenly` 或 `spaceAround` 时，`gap` 仍会减少弹性子元素的可分配空间，但实际子元素间距完全由 arrangement 公式决定——`gap` 被替换而非叠加。同时设置两者可能产生不直观的结果，建议只使用其中之一。

#### 子元素尺寸

子 Layer 的主轴尺寸有三种状态：

- **固定尺寸**：主轴方向设了 `width`/`height`，不随父容器变化。`flex` 属性被忽略。
- **内容测量尺寸**：主轴方向未设显式 `width`/`height` 且 `flex=0`（默认）。尺寸由子元素自身内容 bounds 决定。
- **弹性尺寸**：主轴方向未设显式 `width`/`height` 且 `flex>0`。当父容器有确定的主轴尺寸时，剩余空间（减去固定和内容测量子元素及间距后）按 `flex` 权重在弹性子元素之间按比例分配。当父容器主轴尺寸由内容测量决定时，弹性子元素退化为内容测量尺寸，父容器收缩到恰好容纳所有子元素。

交叉轴尺寸：有显式 `width`/`height` 则使用；当父容器 `alignment="stretch"` 时，未设交叉轴尺寸的子 Layer 拉伸填满交叉轴可用空间（容器交叉轴尺寸减去两侧 padding）；否则由内容 bounds 决定。

内容区域为 `width × height` 减去各边 `padding`。

#### 背景填充与 Padding

由于 `padding` 会内缩所有内容的约束参考系，在有 padding 的 Layer 中使用 `width="100%" height="100%"` 的背景 Rectangle 只会填满内缩后的区域。如果背景需要铺满整个 Layer，应使用双层结构：外层放置背景，内层承载 `padding`：

```xml
<Layer width="300" height="200">
  <Rectangle width="100%" height="100%" roundness="12"/>
  <Fill color="#FFF"/>
  <Layer width="100%" height="100%" layout="horizontal" gap="8" padding="16">
    <!-- 内容 -->
  </Layer>
</Layer>
```

内层容器的选择：需要容器布局（`layout`、`gap`、`alignment`、`arrangement`）时使用 `Layer`；仅需 `padding` 内缩 VectorElements 时使用更轻量的 `Group`。

对内容测量的容器（未显式设置 `width`/`height`），padding 会加到测量值上，例如一个包裹 100×50 Rectangle 且 `padding="20"` 的 Group 测量尺寸为 140×90。

`gap`、`alignment`、`arrangement`、`wrap`、`lineGap` 和 `lineArrangement` 仍然需要 `layout` 才能生效。

当容器为 `horizontal` 或 `vertical` 且 `wrap` 为 `true` 时，参与布局的子 Layer（`includeInLayout="true"`；`visible="false"` 仍占位）按可用主轴长度（去除首尾 `padding` 后，下限为 0）做单次线性扫描分行。主轴有真实约束（容器固定尺寸或父级已分配的目标尺寸）时以该内主轴长度作为分行上限；主轴为内容自适应（HUG）且尚未获得外部主轴约束时不以临时首选宽/高作为上限，保持单行，待父级分配后再分行。仅当当前非空行满足 `当前行已占主轴尺寸之和 + 当前行已有间距之和 + 本项主轴尺寸 > 分行上限` 时才在本项前换行：恰好相等留在原行，换行后首项不加前置 `gap`，超宽首项单独成行且不产生空行。分行累加使用双精度并保持统一累加顺序，边界比较使用与浮点表示误差相称的窄容差（不按整数像素取整，也不使用像素级大容差）。分行只看布局尺寸，忽略子层绘制用的 `x`/`y` 偏移、旋转、缩放和阴影。分行过程保留小数尺寸；显式百分比主轴尺寸以当前内主轴为基准按 `ceil` 计算，最终定位沿用 `round`。

每行独立处理主轴 `arrangement` 和行内交叉轴 `alignment`，默认行组从交叉轴起点（`padding` 内缩处）堆叠。`alignment="stretch"` 把无显式交叉尺寸的子项拉伸到本行高度。交叉轴百分比的解析基准按交叉轴是否已定区分：容器交叉轴固定或由父级分配时，先按最终内交叉尺寸解析百分比，再统计各行行高与起点；容器交叉轴为 HUG 时，先以自然行交叉总和加行距与 `contents` 内交叉下限的较大值作为一次参考内交叉尺寸解析百分比（不做反向迭代），再按子项实际交叉尺寸重新确定各行行高和每行起点。显式交叉尺寸及已解析的百分比交叉尺寸参与行高计算，下一行起点使用上一行确定后的行高。横排自适应高度为上下 `padding` 加各行交叉尺寸之和，再加 `(行数 - 1) × 有效行距`（无行时不计行距项），并保留 `contents` 和 `composition` 的测量下限；竖排交换两轴。固定交叉轴保持原尺寸，各行仍按实际行高堆叠，超出固定交叉尺寸时沿用原有裁剪规则。`wrap="false"`（默认）保持原单行行为完全不变；未开启换行时显式 `lineGap` 仅保留编辑意图。

当 `lineArrangement="spaceBetween"` 时，保留 `lineGap` 的作者值，测量和定位均忽略固定行距。交叉轴自适应时，先按各行实际高度之和、内边距和内容下限确定高度。排版时，若有 N ≥ 2 行，行间距为 `max(0, (内交叉尺寸 − 各行高度之和) / (N − 1))`。首行从交叉轴起点开始，单行和空流不分配额外空间。竖排按列宽和可用内宽计算。尺寸或行数变化时重新分配，行内 `arrangement` 和 `alignment` 独立生效。

`visible="false"` 的子 Layer 不会渲染，但如果 `includeInLayout` 为 `true`（默认值），仍然参与布局计算。若需将不可见的子 Layer 排除出布局流，需显式设置 `includeInLayout="false"`。

#### 脱离布局流

设了容器布局（`layout="horizontal"` 或 `"vertical"`）的 Layer，默认所有子 Layer 的位置由布局引擎决定；子 Layer 显式设置的 `x`/`y` 叠加在布局引擎分配的位置之上。设置 `includeInLayout="false"` 的子 Layer 脱离布局流——不参与排列、不占用空间、不影响容器测量，但仍然可见，可使用约束属性（`left`/`top`）定位。适用于在布局容器内放置装饰层、背景层或角标等不应参与排列的元素。脱离布局流的子 Layer 始终可以使用约束属性（`left`/`right`/`top`/`bottom`/`centerX`/`centerY`），不受父容器 `layout` 模式的限制。

```xml
<Layer width="400" height="300" layout="vertical" gap="12">
  <Layer><!-- 参与布局 --></Layer>
  <Layer><!-- 参与布局 --></Layer>
  <!-- 角标：脱离布局流，使用 left/top 约束定位 -->
  <Layer left="370" top="10" includeInLayout="false">
    <Ellipse width="24" height="24"/>
    <Fill color="#EF4444"/>
  </Layer>
</Layer>
```

#### 示例

> [Sample](samples/container_layout.pagx)
>
> [Sample](samples/container_layout_include_in_layout.pagx)

### 4.3 约束定位（Constraint Positioning）

约束定位让元素声明与所属容器的位置关系，引擎自动计算坐标。约束定位是所有节点的基础能力，不是一种布局模式。支持约束属性的元素包括：

- **图层内容节点**：几何元素（Rectangle、Ellipse、Polystar、Path）、Text、TextBox、Group 和 TextPath——约束属性始终生效
- **子 Layer**：当父 Layer 无容器布局（默认），或子 Layer 设了 `includeInLayout="false"` 时

```xml
<!-- Rectangle 铺满容器并留出 10px 边距 -->
<Layer width="400" height="200">
  <Rectangle left="10" right="10" top="10" bottom="10"/>
  <Fill color="#3B82F6"/>
</Layer>
```

#### 属性

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `left` | float | - | 左边缘到容器左边缘的距离 |
| `right` | float | - | 右边缘到容器右边缘的距离 |
| `top` | float | - | 上边缘到容器上边缘的距离 |
| `bottom` | float | - | 下边缘到容器下边缘的距离 |
| `centerX` | float | - | 相对容器水平中心的偏移（0 = 水平居中） |
| `centerY` | float | - | 相对容器垂直中心的偏移（0 = 垂直居中） |
| `width` | Dimension | - | 布局宽度；支持像素（如 `100`）或相对容器的百分比（如 `50%`） |
| `height` | Dimension | - | 布局高度；支持像素（如 `100`）或相对容器的百分比（如 `50%`） |

**组合规则**：每个轴上只能使用以下组合之一：单边定位（`left`、`right`、`centerX` 任选其一），或对边约束（`left` + `right`）。垂直轴同理（`top` / `bottom` / `centerY`，或 `top` + `bottom`）。如果同一轴上设置了多种组合，引擎按以下优先级解决冲突：`centerX` > `left`+`right` > `left` > `right`（垂直轴同理：`centerY` > `top`+`bottom` > `top` > `bottom`）。低优先级的约束被静默忽略。

**生效条件**：约束属性参照元素的**直接父容器**（Layer 或 Group）的布局尺寸，逐层向下传递——每层容器先确定自身尺寸，其子元素的约束再以该尺寸为参考系。当父容器有 `padding` 时，参考系按 padding 量内缩。由于引擎会自动测量容器尺寸（见 §4.1），约束通常都能生效。不同约束对容器尺寸的依赖程度不同：`left`/`top` 单独使用时，定位公式不涉及容器尺寸（如 `tx = left - bounds.x`），在任何情况下都能正确工作；`right`/`bottom`/`centerX`/`centerY` 以及对边约束需要引用容器尺寸来计算位置。

**Content Bounds**：约束中的「边缘」指元素的 content bounds 边缘。不同元素类型的起点不同：

- **框对齐节点**（Rectangle、Ellipse、Polystar、TextBox、Group、Layer）：content bounds 为本地坐标系中 [0, width] × [0, height] 的逻辑框。对 Polystar，框为 [0, outerRadius×2] × [0, outerRadius×2]。`left="0"` 将框的左边缘对齐到容器左边缘。
- **像素对齐节点**（Path、Text、TextPath）：content bounds 为实际渲染像素边界。`left="0"` 将内容平移使渲染像素紧贴容器边缘。对 Text，content bounds 为行盒边界（字形推进宽度之和 × 字体指标行高），提供不依赖于具体字形形状的稳定测量。

两种方式确保了 `left="0"` 对所有元素的语义一致：「内容紧贴容器边缘」。对框对齐节点指逻辑框，对像素对齐节点指渲染像素。

#### position 属性

所有图层内容节点拥有 `position` 属性，表示元素锚点在父坐标系中的绝对坐标。约束定位的计算结果写入 `position`。各元素的锚点位置不同：

| 元素 | 锚点位置 | 说明 |
|------|---------|------|
| Rectangle、Ellipse | 几何中心 | 默认为 `(size.width/2, size.height/2)`，使左上角对齐原点 |
| Polystar | 几何中心 | 默认为 `(-bounds.x, -bounds.y)`，使像素左上角对齐原点 |
| Path、TextPath | 坐标系原点 | `position="0,0"` 时路径数据坐标直接作为绘制坐标 |
| Text | 由 `textAnchor` 决定 | `start`：基线起点；`center`：水平中点；`end`：末尾 |
| Group、TextBox | 左上角 | `position="0,0"` 时内容从原点开始 |

#### 单边与居中约束

单边约束将元素的对应边缘定位到距容器边缘指定距离处；居中约束将元素中心定位到容器中心加偏移量处。都不改变元素尺寸。

```
left=L:     tx = L - B.left
right=R:    tx = (W - R) - B.right
centerX=C:  tx = (W/2 + C) - B.centerX
```

其中 `B` 为元素的 content bounds，`W`/`H` 为容器布局尺寸。垂直轴（`top`/`bottom`/`centerY`）计算方式相同。`centerX="0"` 水平居中，`centerX="20"` 居中后偏右 20px。

> [Sample](samples/constraint_single_edge_center.pagx)

#### 对边约束与百分比尺寸

对边约束与百分比尺寸都是从父容器推导目标尺寸：

- **对边约束**（`left` + `right` 或 `top` + `bottom`）：`target = 容器尺寸 - L - R`
- **百分比尺寸**（`width="N%"` / `height="N%"`）：`target = 容器内缩尺寸 × N / 100`，其中「容器内缩尺寸」为父容器该轴布局尺寸减去 `padding`

不同节点类型对推导出的目标尺寸响应方式不同：

| 元素 | 行为 | 说明 |
|------|------|------|
| Rectangle、Ellipse | 拉伸形状 | 修改 `size` 填满目标区域，改变渲染形状 |
| TextBox | 拉伸排版区域 | 修改 `width` 和 `height` 填满目标区域，改变文字排版范围 |
| Group、Layer | 推导布局尺寸 | 将布局宽/高设为目标尺寸，内部子元素按新尺寸重新布局，不影响渲染。子 Layer 的情况下，该推导覆盖显式 `width`/`height` |
| Polystar、Path、Text、TextPath | 等比缩放适配 | 单轴设置时紧贴该轴边界等比缩放；双轴设置时取两轴中较小的缩放因子（fit 模式），在较长轴方向居中。Polystar 使用其外框尺寸（outerRadius×2 × outerRadius×2）参与缩放计算 |

同一轴上同时设置百分比尺寸与对边约束时，对边约束优先（见 §4.1 第 1 步）。仅在单轴上设置百分比尺寸时，另一轴回退到首选尺寸，除非另有约束指定其尺寸。

**拉伸**（Rectangle、Ellipse、TextBox）：

```
left=L, right=R:  新 width = W - L - R
                  Rectangle/Ellipse: position.x = L + width/2（锚点在几何中心）
                  TextBox: position.x = L（锚点在左上角）
```

垂直轴同理。

**推导布局尺寸**（Group）：

```
left=L, right=R:  position.x = L, width = W - L - R
```

垂直轴同理。

**等比缩放适配**（Polystar、Path、Text、TextPath）：

```
1. 计算缩放因子（B 为缩放前的 Content Bounds）:

  仅水平对边约束 (left=L, right=R):
    scale = (W - L - R) / B.width
    元素宽度恰好铺满目标区域，高度等比跟随缩放。

  仅垂直对边约束 (top=T, bottom=B_):
    scale = (H - T - B_) / B.height
    元素高度恰好铺满目标区域，宽度等比跟随缩放。

  双轴对边约束 (left=L, right=R, top=T, bottom=B_):
    scale = min((W - L - R) / B.width, (H - T - B_) / B.height)
    fit 模式：取较小的缩放因子，保证两个轴都不超出目标区域。

2. 缩放元素: Path 改写路径数据，Polystar 改写参数值，Text 改写 fontSize

3. 定位（B' 为缩放后的 Content Bounds）:

  有 left+right:
    tx = L + (W - L - R - B'.width) / 2 - B'.left
    单轴时 B'.width 恰好等于 W-L-R，居中偏移为零；
    双轴 fit 时若水平轴为较长轴，则产生居中偏移。

  有 top+bottom:
    ty = T + (H - T - B_ - B'.height) / 2 - B'.top
    同理。

  无对边约束的轴按常规单边或居中约束定位。
```

**拉伸**：
> [Sample](samples/constraint_opposite_edge_stretch.pagx)

**TextBox 与 Group**：
> [Sample](samples/constraint_textbox_and_group.pagx)

**等比缩放适配**：
> [Sample](samples/constraint_polystar_center.pagx)

#### 子 Layer 约束定位

子 Layer 的约束属性决定其布局位置。该位置在子 Layer 的局部变换之外叠加（`T(layoutPosition) * local`），因此子 Layer 显式设置的 `x`/`y` 会与之相加，而不是被覆盖。生效条件：

1. **父 Layer 无容器布局**：`layout` 为 `none`（默认值），或
2. **子 Layer 脱离布局流**：`includeInLayout="false"`

```xml
<Layer width="400" height="300">
  <!-- 对边约束推导宽度：width = 400 - 20 - 20 = 360 -->
  <Layer left="20" right="20" top="50">
    <!-- ... -->
  </Layer>
  <!-- 居中定位 -->
  <Layer centerX="0" bottom="20" width="100" height="40">
    <!-- ... -->
  </Layer>
</Layer>
```

### 4.4 与动画的关系

静态布局设置（`layout`、`wrap`、`lineGap`、`lineArrangement`、`gap`、`padding`、`alignment`、`arrangement`、`flex`、`includeInLayout`，以及约束属性 `left`、`right`、`top`、`bottom`、`centerX`、`centerY`）是编排输入，不是逐帧视觉通道。布局在首次渲染前求解并写入布局位置与尺寸；当 `Layer.width` 或 `Layer.height` 动画输入变化时，同一共享求解器会针对每个播放实例重新求解，不修改文档的作者字段与静态布局结果。

因此，静态布局设置不支持动画。动画作用于布局结果之上叠加视觉变化，例如 `transform`、`alpha` 等属性可设置关键帧，作用于布局结果而不触发重新布局。`wrap`、`lineGap` 和 `lineArrangement` 不能通过 `<Channel>` 关键帧或 `<DataBind>` 驱动；换行排版本身也不会引入行节点、布局关键帧或烘焙的兄弟位移轨。

`Layer.width` 与 `Layer.height` 是两个由动画驱动的布局输入。动画写入只改变播放实例在该轴上的有效尺寸，不修改文档的作者字段与静态布局结果。有效尺寸先与当前有效值混合，非有限采样被忽略，并在共享布局求解前钳制为非负数。约束、百分比、Flex、HUG、对齐、padding、`wrap` 分行、`lineGap` 和 `lineArrangement`、文本换行、派生裁剪、命中与边界查询均使用同一次求解结果。只有有限非负的绝对作者尺寸可直接驱动；百分比轴、HUG 轴与双边约束轴不可直接驱动，但仍可被动响应（包括子项主轴尺寸改变可用空间时 `wrap` 容器被动重新分行，以及 HUG 祖先容器交叉轴尺寸及其背景的同步更新）。含动画的文档不能声明 `targetLayer` / `outputBounds`（见 §3）。

布局引擎在计算完成后，将所有 Layer 的位置（`x`、`y`）四舍五入到最近的整数像素，内容测量的尺寸向上取整到整数像素，避免亚像素渲染带来的模糊和约束边界处的内容裁剪。

---

## 5. 图层系统（Layer System）

图层（Layer）是 PAGX 内容组织的基本单元。每个 Layer 承担两种角色：作为**容器**，它持有 VectorElement（几何元素、修改器、绘制器）和子 Layer，构成层级结构；作为**效果载体**，样式、滤镜、混合模式和遮罩均在 Layer 级别生效。有关布局机制（尺寸、定位和排列），见 §4。

### 5.1 核心概念

本节介绍图层渲染流程的核心概念。图层内容、图层轮廓、图层几何、图层背景这四个概念贯穿整个渲染流程，是理解图层样式、滤镜和遮罩如何计算效果的基础。

#### 图层渲染流程

图层绑定的绘制器（Fill、Stroke 等）通过 `placement` 属性分为下层内容和上层内容，默认为下层内容。单个图层渲染时按以下顺序处理：

1. **图层样式（下方）**：渲染位于内容下方的图层样式（如投影阴影）
2. **下层内容**：渲染 `placement="background"` 的 Fill 和 Stroke
3. **子图层**：按文档顺序递归渲染所有子图层
4. **图层样式（上方）**：渲染位于内容上方的图层样式（如内阴影）
5. **上层内容**：渲染 `placement="foreground"` 的 Fill 和 Stroke（绘制在子图层之上）
6. **图层滤镜**：将前面步骤的整体输出作为滤镜链的输入，依次应用所有滤镜

#### 图层内容（Layer Content）

**图层内容**是指图层的下层内容、子图层和上层内容的完整渲染结果（渲染流程中的步骤 2、3 和 5），不包含图层样式和图层滤镜。

图层样式基于图层内容计算效果。例如，当填充位于下层内容、描边位于上层内容时，描边会绘制在子图层之上，但投影阴影仍然基于包含填充、子图层和描边的完整图层内容计算。

#### 图层轮廓（Layer Contour）

**图层轮廓**是基于图层内容生成的一个二值（不透明或完全透明）遮罩。与普通图层内容相比，图层轮廓有以下区别：

1. **包含 alpha=0 的填充**：填充透明度完全为 0 的几何形状也会加入轮廓计算
2. **纯色填充和渐变填充**：原始颜色替换为不透明白色
3. **图片填充**：完全透明的像素保留透明；其余像素均转为完全不透明

注意：没有绘制器的几何元素（独立的 Rectangle、Ellipse 等）不参与轮廓计算。

**子树轮廓**是对一个图层及其全部后代图层应用同一构造得到的结果。

#### 图层几何（Layer Geometry）

**图层几何**是图层自身覆盖的轮廓：本层所有填充与描边绘制出的形状轮廓——包括完全透明的绘制——加上没有任何绘制器绘制的几何轮廓。它与图层轮廓有两处区别：

1. **子图层不参与**：子图层属于图层内容和子树轮廓，但不属于本层几何。
2. **包含无绘制器的几何**：没有填充或描边的独立 Rectangle、Ellipse 也会贡献轮廓，尽管它不进入轮廓计算。

图层没有记录到任何几何时，遮罩无内容可用；需要它的样式按各自小节回退（GlassStyle 见 5.3.5 节）。

#### 图层背景（Layer Background）

**图层背景**是指当前图层下方所有已渲染内容的合成结果，包括：
- 当前图层下方的所有兄弟图层及其子树的渲染结果
- 当前图层已绘制的下方图层样式（不包括 BackgroundBlurStyle 本身）

图层背景主要用于：

- **图层样式**：部分图层样式需要背景作为其中一个输入源
- **混合模式**：部分混合模式需要背景信息才能正确渲染

**背景透传**：通过 `passThroughBackground` 属性控制是否允许图层背景透传给子图层。当设置为 `false` 时，子图层的背景依赖样式将无法获取到正确的图层背景。以下情况会自动禁用背景透传：
- 图层使用了非 `normal` 的混合模式
- 图层应用了滤镜
- 图层使用了 3D 变换或投影变换

### 5.2 图层（Layer）

`<Layer>` 是内容和子图层的基本容器。

> [Sample](samples/layer.pagx)

#### 子元素

Layer 的子元素按类型自动归类为五个集合：

| 子元素类型 | 归类 | 说明 |
|-----------|------|------|
| VectorElement | contents | 几何元素、修改器、绘制器（参与累积处理） |
| LayerStyle | styles | DropShadowStyle、InnerShadowStyle、BackgroundBlurStyle、NoiseStyle、GlassStyle |
| LayerFilter | filters | BlurFilter、DropShadowFilter、InnerShadowFilter、BlendFilter、ColorMatrixFilter、NoiseFilter、TextureFilter |
| Timeline | timelines | `<Timelines>` 容器内的 `<Animation ref="@id" playing="..."/>` 和 `<StateMachine ref="@id"/>` 条目，用于驱动引用合成上的动画或状态机 |
| Layer | children | 嵌套子图层 |

**建议顺序**：虽然子元素顺序不影响解析结果，但建议按 VectorElement → LayerStyle → LayerFilter → Timeline → 子Layer 的顺序书写，以提高可读性。

#### 图层属性

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `name` | string | "" | 显示名称 |
| `visible` | bool | true | 是否可见 |
| `alpha` | float | 1 | 透明度 0~1 |
| `blendMode` | BlendMode | normal | 混合模式 |
| `x` | float | 0 | X 位置（推荐使用约束属性 `left`） |
| `y` | float | 0 | Y 位置（推荐使用约束属性 `top`） |
| `z` | float | 0 | Z 平移；仅影响渲染深度，不参与自动布局 |
| `rotationX` | float | 0 | 绕 X 轴的旋转角，单位为度 |
| `rotationY` | float | 0 | 绕 Y 轴的旋转角，单位为度 |
| `rotationZ` | float | 0 | 绕 Z 轴的旋转角，单位为度 |
| `scaleX` | float | 1 | X 方向缩放 |
| `scaleY` | float | 1 | Y 方向缩放 |
| `scaleZ` | float | 1 | Z 方向缩放 |
| `skewX` | float | 0 | 水平剪切角，单位为度，同 CSS `skewX()`，范围 (-90, 90) |
| `skewY` | float | 0 | 垂直剪切角，单位为度，同 CSS `skewY()`，范围 (-90, 90) |
| `perspective` | float | 0 | 透视距离 `d`；0 表示无透视，负数无效 |
| `matrix` | Matrix | 单位矩阵 | 2D 变换 "a,b,c,d,tx,ty" |
| `matrix3D` | Matrix3D | 单位矩阵 | 3D 变换（16 个值，列优先）；必须有限且可逆 |
| `anchor` | Point 或 Point3 | 0,0 | 局部变换的支点 "x,y" 或 "x,y,z"（图层本地像素，不随尺寸缩放，不参与布局）；第三个值只在 3D 变换下有意义 |
| `preserve3D` | bool | false | 保持 3D 变换 |
| `antiAlias` | bool | true | 边缘抗锯齿 |
| `groupOpacity` | bool | true | 组透明度 |
| `passThroughBackground` | bool | true | 是否允许背景透传给子图层 |
| `scrollRect` | Rect | - | 滚动裁剪区域 "x,y,w,h" |
| `clipToBounds` | bool | false | 将内容裁剪到图层边界（见 §5.5.2） |
| `mask` | idref | - | 遮罩图层引用 "@id" |
| `maskType` | MaskType | alpha | 遮罩类型 |
| `composition` | idref | - | Composition 引用 "@id" |
| `vmContext` | string | "" | ViewModel 绑定上下文路径，用于解析 DataBind 源路径 |
| `import` | string | - | 待导入的外部文件路径（见 §7） |
| `importFormat` | string | - | 强制指定导入格式（见 §7） |

**布局和约束属性**：`width`、`height`、`layout`、`wrap`、`lineGap`、`lineArrangement`、`gap`、`padding`、`alignment`、`arrangement`、`flex`、`includeInLayout`、`left`、`right`、`top`、`bottom`、`centerX`、`centerY` —— 定义、默认值和用法见 §4。其中 `wrap`、`lineGap` 和 `lineArrangement` 是静态容器设置：既不能用 `<Channel>` 做动画，也不能用 `<DataBind>` 绑定。

**groupOpacity**：当值为 `true`（默认）时，所有图层内容先合成到离屏缓冲区，再将 `alpha` 整体应用到缓冲区，使整个图层呈现均匀的透明效果。当值为 `false` 时，图层的 `alpha` 独立应用到每个子元素，重叠的半透明子元素在交叉处可能显得更深。

**preserve3D**：当值为 `false`（默认）时，具有 3D 变换的子图层在合成前会被压平到父级的 2D 平面。当值为 `true` 时，子图层保留其 3D 位置，在共享的 3D 空间中渲染，实现基于深度的交叉和正确的兄弟层 Z 排序。类似于 CSS 的 `transform-style: preserve-3d`。

**变换属性优先级**：`x`/`y`/`z`、变换分量（`rotationX`/`rotationY`/`rotationZ`、`scaleX`/`scaleY`/`scaleZ`、`skewX`/`skewY`、`perspective`）、`matrix`、`matrix3D` 组成图层的局部变换，存在覆盖关系：
- 未设置 `matrix`/`matrix3D`：局部变换按列向量约定组合为 `P * T * R * K * S`，其中透视 `P`（投影行 `[0, 0, -1/d, 1]`）、平移 `T(x, y, z)`、旋转 `R = Rz * Ry * Rx`、剪切 `K`（即 CSS `skew(skewX, skewY)` 的剪切矩阵 `[[1, tan(skewX)], [tan(skewY), 1]]`）、缩放 `S`
- 设置 `matrix`：`matrix` 覆盖 `x`/`y` 和变换分量，`z` 仍然生效
- 设置 `matrix3D`：`matrix3D` 覆盖 `matrix`、`x`/`y`/`z` 和变换分量

剪切角为 ±90° 或 `perspective` 为负数时无法组合，此时忽略变换分量，只应用 `x`/`y`/`z`。

**anchor（局部变换支点）**：`anchor` 指定局部变换的旋转 / 缩放支点，它只共轭局部变换的仿射部分：

```text
M = P * T(translate) * T(anchor.x, anchor.y, anchorZ) * L * T(-anchor.x, -anchor.y, -anchorZ)
```

其中 `L` 是 `matrix` / `matrix3D` 的线性部分（或分量组合出的 `R * K * S`），`translate` 是同一来源的平移量，`P` 是投影：`perspective` 构造的投影行（`perspective` 为 0 时为单位阵），或从 `matrix3D` 自带的投影行拆出的投影。展开后只有平移改变，`t' = t + anchor - L * anchor`，线性部分不变。投影留在支点之外，因此线性部分为单位阵时 `anchor` 不改变姿态（即使图层带透视），2D 矩阵只是 `P = I` 的特例——这与 CSS `transform-origin` 不同，后者把 `perspective()` 一起共轭。

`anchor` 写两个值时等价于 `(ax, ay, 0)`，支点落在图层平面内；写三个值时第三个值是支点深度，旋转中心随之移到图层平面之外。3D 支点只在 `matrix3D` 或带 Z 向分量的变换（`rotationX` / `rotationY`、`scaleZ` 等）下生效：纯 2D 变换的线性部分 Z 行是 `(0,0,1)`，代入 `t' = t + a - L·a` 得 `t_z' = z + anchorZ - anchorZ = z`，支点深度被精确抵消，画面和深度排序都不变，属于无效果的冗余数据。`anchor.z` 通道动画会让旋转中心沿深度移动（同样要求存在 Z 向分量），前后排序可能逐帧变化。`anchor` 为 `0,0`（默认）时退化为“矩阵即完整变换”，与既有文档完全兼容；`anchor` 非零时，`matrix` 的 `tx`/`ty` 只表示纯平移，不应再包含支点补偿。同一份数据里不允许同时存在“烘焙进 tx/ty 的支点补偿”和 `anchor`，两者叠加会导致整体偏移。

`anchor` 不是变换优先级链的输入：`matrix3D` / `matrix` / 分量加 `x`/`y`/`z` 先决定 `L` 和 `translate`，`anchor` 只对选中的结果施加一次，也不会让被高优先级屏蔽的 `matrix` 复活。与 `x`/`y`/`z` 的规则相反，非单位的静态 `matrix` / `matrix3D` 不屏蔽 `anchor`，因为 `x`/`y` 加到平移上会重复计数，而 `anchor` 是重新定义支点。注意与 `Group.anchor` 同名不同义：Group 的 `anchor` 从内容位置中减去，线性部分为单位阵时内容仍整体位移 `-anchor`。

**为什么与 PAG / Lottie 的锚点模型不同**：Layer 的局部变换是一个完整矩阵（含平移），PAG/Lottie 的 `anchorPoint` + `position` 是两个独立属性，抽象层不同，所以 `anchor` 不照搬它们的分工。本格式要把支点做成矩阵的不动点、让 `tx`/`ty` 保持纯平移，矩阵关键帧才不会逐帧夹带支点补偿，也才能与 CSS `transform-origin` / Ardot `transformOrigin` 一一对应。换算式：`T(t) · T(a) · L · T(-a)` 等价于 `T(t + a) · L · T(-a)`，即 PAG / `Group` 的 `position = matrix.t + anchor`。两件事要分开看：几何语义上不对齐 PAG，可动画能力反而更贴近 PAG——`anchorPoint` 在 PAG 里本来就是可动画属性，这里的 `anchor.x` / `anchor.y` / `anchor.z` 通道同理。

支点不能从姿态反解：任意支点都能配一个平移得到同一个矩阵，只有 `det(I - L) != 0` 时才有唯一解 `a = (I - L)⁻¹ * t`。所以 `anchor` 与 `matrix` / `matrix3D` 互不影响，动画里也各自驱动自己的状态（见附录 D.1）。

SVG 的 `rotate(θ, cx, cy)` 可以用 `anchor="cx,cy"` 加只含线性部分（`tx = ty = 0`）的矩阵关键帧等价表达——这是推荐的作者写法。HTML 导入器已经按此输出：`transform-origin` 落到 `anchor` / `anchorZ`，`matrix` 或 `matrix3D` 关键帧不带支点补偿；SVG 导入器仍把 transform-origin 烘焙进 `matrix`，尚未产出 `anchor`。

约束或容器布局生成的位置在局部变换之外叠加：`T(layoutPosition) * local`。

**变换动画**：Layer 维护一个由 `x`/`y`/`z`、变换分量、`matrix`、`matrix3D` 通道共享的当前局部变换。每次动画写入（以及 DataBind 对 `x`/`y`/`z` 或分量的写入，完整的 `matrix`/`matrix3D` 不支持 DataBind）只把它驱动的部分混合进当前值（`current = mix(current, value, weight)`），没有被驱动的部分保持当前值不变。`x`/`y`/`z` 驱动平移，各分量通道驱动各自的分量，`matrix3D` 驱动整个矩阵。在没有写入矩阵期间，分量按写入值保存，因此缩放可以从 0 开始动画，超过 180° 的旋转也会保持原值；写入 `matrix` 或 `matrix3D` 之后，下一次分量写入会先把矩阵分解为分量（旋转取 X、Z 旋转较小的等价欧拉角，剪切变为 `skewX`，`skewY` 为 0），矩阵无法分解、带有 Z 轴距离以外的透视或带有涉及 Z 轴的剪切时，该次写入会被拒绝。`matrix` 把整个局部变换向携带当前 Z 平移的 2D 矩阵混合，因此在完全权重下会替换 Z 平移以外的全部内容，之前写入的 3D 旋转、缩放、剪切或透视都会被重置。同一个动画内，其包含的通道按上述优先级生效，与通道顺序无关。非单位的静态 `matrix` 会忽略 `x`/`y` 和分量写入，非单位的静态 `matrix3D` 会忽略 `x`/`y`/`z`、分量和 `matrix` 写入。局部变换带有透视时，`x`/`y`/`z` 写入会替换分解后的平移分量，使平移位于投影之内；局部变换无法分解时，该次写入会被拒绝。有限的奇异姿态仍然发布。内容平面的投影退化时没有可绘制面积，但四维矩阵奇异并不代表平面投影退化（例如 Z 缩放为零）。矩阵姿态奇异时，需要分解的分量读写会失败，后续写入可分解矩阵后恢复。

**MaskType（遮罩类型）**：

| 值 | 说明 |
|------|------|
| `alpha` | Alpha 遮罩：使用遮罩的 alpha 通道 |
| `luminance` | 亮度遮罩：使用遮罩的亮度值 |
| `contour` | 轮廓遮罩：使用遮罩的轮廓进行裁剪 |

**BlendMode**：见 2.9 节混合模式完整表格。

### 5.3 图层样式（Layer Styles）

图层样式在图层内容的上方或下方添加视觉效果，不会替换原有内容。

**图层样式的输入源**：

所有图层样式都基于**图层内容**计算效果。计算时，图层内容会被转换为对应的不透明版本：使用正常的填充方式渲染几何形状，然后将所有半透明像素转换为完全不透明（完全透明的像素保留）。这意味着半透明填充产生的阴影效果与完全不透明填充相同。GlassStyle 是例外：它使用本层几何，而不是不透明的图层内容（见 5.3.5 节）。

部分图层样式还会额外使用**图层几何**、**图层轮廓**或**图层背景**作为输入（详见各样式说明）。这些概念的定义参见 5.1 节。

> [Sample](samples/layer_styles.pagx)

**所有 LayerStyle 共有属性**：

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `blendMode` | BlendMode | normal | 混合模式（见 2.9 节） |
| `excludeChildEffects` | bool | false | 是否排除子图层效果 |

**excludeChildEffects**：当值为 `false`（默认）时，图层样式基于完整的图层内容计算，包含子图层的渲染结果。当值为 `true` 时，子图层的图层样式和图层滤镜不参与该样式的计算，但子图层的基础渲染结果仍然包含在内。GlassStyle 是例外：其遮罩为本层几何，子图层的渲染结果不参与；子层仅在本层没有可录制几何时，通过子树轮廓兜底进入（见 5.3.5 节）。

#### 5.3.1 投影阴影（DropShadowStyle）

在图层**下方**绘制投影阴影。基于不透明图层内容计算阴影形状。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `offsetX` | float | 0 | X 偏移 |
| `offsetY` | float | 0 | Y 偏移 |
| `blurX` | float | 0 | X 模糊半径 |
| `blurY` | float | 0 | Y 模糊半径 |
| `spread` | float | 0 | 带符号的图层局部长度。正值向外扩张阴影形状，负值向内收缩 |
| `color` | Color | #000000 | 阴影颜色 |
| `showBehindLayer` | bool | true | 图层后面是否显示阴影 |

**渲染步骤**：
1. 获取不透明图层内容。`spread` 非零时按 `spread` 扩张（正值）或收缩（负值）内容轮廓，得到阴影形状；为零时直接使用图层内容栅格
2. 将阴影形状偏移 `(offsetX, offsetY)`
3. 对偏移后的形状应用高斯模糊 `(blurX, blurY)`
4. 使用 `color` 的颜色填充阴影区域
5. 如果 `showBehindLayer="false"`，使用图层轮廓作为擦除遮罩挖空被遮挡部分

**showBehindLayer**：
- `true`：阴影完整显示，包括被图层内容遮挡的部分
- `false`：阴影被图层内容遮挡的部分会被挖空（使用图层轮廓作为擦除遮罩）

**spread**：单位为图层局部坐标长度，与 `offsetX`、`offsetY` 一致，并随图层内容一同缩放。扩散作用于阴影几何，发生在偏移、模糊和裁剪之前，因此正值可以把阴影扩展到图层边界之外。默认值 `spread="0"` 沿用原栅格路径，省略该属性的文档渲染结果不变。

**扩散几何**：阴影形状由内容轮廓重建，而不是逐点做形态学偏移。以下距离均为图层局部长度。存在单一轮廓时（一个几何图形带一个填充和/或一个描边）：

- **矩形**：四边各向外扩 `spread`；直角保持直角。
- **圆角矩形**：包围盒向外扩 `spread`，每个非零圆角半径按 `max(0, radius + spread)` 逐轴调整，使其与外扩后的边界保持同心；零半径保持直角。
- **椭圆**：按同一规则作用于半径等于半宽、半高的圆角矩形，每个半轴变为 `max(0, semiAxis + spread)`。
- **只有描边**：阴影形状为宽度 `width + 2 × spread` 的描边带，其中心线由 `align` 决定——`center` 为轮廓本身，`outside` 为轮廓向外偏移 `width / 2`，`inside` 为向内偏移 `width / 2`。描边带的内缘收缩到消失时，整条带一直填充到外缘。
- **填充加描边**：先把填充轮廓向外扩 `spread` 加上描边的外扩量——`center` 为 `width / 2`，`outside` 为 `width`，`inside` 为 0——再套用上面的规则。
- **塌陷**：结果形状的宽或高小于等于 0 时不绘制阴影；描边情况下即 `width + 2 × spread ≤ 0`。`InnerShadowStyle` 改为填充整个内容区域（§5.3.3）。

没有单一轮廓的内容改用替代矩形扩散：

- **不规则闭合路径**（星形、自由曲线轮廓）：取其包围矩形，直角；该路径带描边时先向外扩描边的外扩量。此处描边按填充处理，因此阴影是矩形，而不是轮廓的形态学偏移。
- **单个 `Text` 元素**：取实际渲染字形的包围盒。
- **没有单一轮廓的内容**（多个几何图形、多个 `Text` 元素、文本与其他几何混合、仅含子图层的组）：取内容图像包围盒。对文本而言该包围盒来自保守的字形度量，通常为字体包围盒，可能远超出可见字形。

以上规则是本版本的规范性行为：它明确了各类内容如何换算为扩散形状，并不承诺对任意轮廓做通用形态学扩散。

**兼容性**：`spread` 默认值为 0，因此早于该属性的文档外观保持不变。不支持该属性的旧版读取器可能忽略 `spread` 或拒绝该文档，不会呈现扩散效果。C++ API 中该字段是 `DropShadowStyle` 与 `InnerShadowStyle` 的新增成员，按旧头文件编译的代码需要重新编译。


**单位与 PAG 转换**：PAGX 的 `spread` 是图层局部坐标中的绝对像素距离。PAG 二进制格式的 `DropShadowStyleV2.spread` 则是相对于 `size` 的无量纲比例：描边扩展量为 `size × spread`，剩余模糊半径为 `size × (1 − spread) / 2`。不同格式之间不可直接复制同名字段，转换时必须同时处理扩散与模糊；几何算法的差异也可能使转换无法完全保真。

**导入导出限制**：HTML 导入当前会提示并忽略 CSS `box-shadow` 的非零 spread。HTML 和 SVG 矢量导出当前按零 spread 渲染阴影样式；HTML 在 stderr 中报告降级，SVG 通过导出 API 的 `warnings` 输出报告。上述限制同时适用于投影和内阴影。

**性能**：非零 spread 在图层重绘时需要额外生成阴影形状图像，因此扩散动画的开销可能高于零值的栅格路径。应使用实际内容和输出缩放比例评估性能。

**示例**：

```xml
<Layer>
  <Rectangle position="60,40" size="120,80" roundness="16"/>
  <Fill color="#E6E6E6"/>
  <DropShadowStyle offsetY="4" blurX="3" blurY="3" spread="2" color="#00000040"/>
</Layer>
```

#### 5.3.2 背景模糊（BackgroundBlurStyle）

在图层**下方**对图层背景应用模糊效果。基于**图层背景**计算效果，使用不透明图层内容作为遮罩裁剪。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `blurX` | float | 0 | X 模糊半径 |
| `blurY` | float | 0 | Y 模糊半径 |
| `tileMode` | TileMode | mirror | 平铺模式 |

**渲染步骤**：
1. 获取图层边界下方的图层背景
2. 对图层背景应用高斯模糊 `(blurX, blurY)`
3. 使用不透明图层内容作为遮罩裁剪模糊结果

#### 5.3.3 内阴影（InnerShadowStyle）

在图层**上方**绘制内阴影，效果呈现在图层内容之内。基于不透明图层内容计算阴影范围。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `offsetX` | float | 0 | X 偏移 |
| `offsetY` | float | 0 | Y 偏移 |
| `blurX` | float | 0 | X 模糊半径 |
| `blurY` | float | 0 | Y 模糊半径 |
| `spread` | float | 0 | 带符号的图层局部长度。正值使内阴影向内加厚，负值使其变薄 |
| `color` | Color | #000000 | 阴影颜色 |

**渲染步骤**：
1. 获取不透明图层内容，作为阴影的裁剪区域
2. 由内容轮廓推导遮挡形状：`spread` 为正时收缩，为负时扩张；为零时直接使用图层内容栅格
3. 将遮挡形状偏移 `(offsetX, offsetY)`
4. 对遮挡形状应用高斯模糊 `(blurX, blurY)`
5. 使用 `color` 的颜色填充内容内部、模糊后遮挡形状之外的区域

**spread**：单位为图层局部坐标长度，与 `offsetX`、`offsetY` 一致，并随图层内容一同缩放。数值原样传递，遮挡形状的方向由渲染器内部推导，文档中不需要取反。默认值 `spread="0"` 沿用原栅格路径。正值大到使遮挡形状完全收缩时，阴影覆盖整个内容区域。遮挡形状按 §5.3.1 的几何规则取反号推导：正值 `spread` 收缩 §5.3.1 中会同等扩张的形状，包围盒与描边带收缩、圆角半径减小并在 0 处截断。

**示例**：

```xml
<Layer id="panel" left="60" top="40" width="120" height="80">
  <Rectangle width="120" height="80" roundness="16"/>
  <Fill color="#E6E6E6"/>
  <DropShadowStyle id="drop" offsetY="4" blurX="3" blurY="3" spread="2" color="#00000040"/>
  <InnerShadowStyle id="inner" offsetY="8" blurX="4" blurY="4" spread="-6" color="#282828"/>
</Layer>
```

#### 5.3.4 噪声样式（NoiseStyle）

在图层内容上方叠加程序化柏林噪声。提供三种噪声模式：Mono（单色）、Duo（双互补色）和 Multi（保留原始噪声 RGB 并增强对比度）。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `mode` | NoiseMode | mono | 噪声模式 |
| `size` | float | 4 | 噪声颗粒大小，值越大颗粒越粗，必须为正数 |
| `density` | float | 0.5 | 噪声密度 [0, 1]，控制可见噪声像素的比例 |
| `seed` | float | 0 | 噪声图案的随机种子 |
| `color` | Color | #000000 | Mono 模式下的噪声颜色 |
| `firstColor` | Color | #000000 | Duo 模式下的第一种噪声颜色 |
| `secondColor` | Color | #FFFFFF | Duo 模式下的第二种噪声颜色 |
| `opacity` | float | 0.15 | Multi 模式下的整体噪声透明度 [0, 1] |

#### 5.3.5 玻璃样式（GlassStyle）

模拟光穿过玻璃表面的物理行为，产生折射、色散（色差）、磨砂模糊和镜面高光。基于**图层背景**计算效果，以**本层几何**作为遮罩：即本层画笔记录的几何——包括由 alpha 为 0 的画笔绘制的几何和由颜色 alpha 为 0 的 `SolidColor` 填充的几何——加上没有被任何画笔绘制的几何，与图层是否有可见填充无关。本层没有记录到几何时，遮罩回退到子树的**图层轮廓**：它包含子层与 alpha = 0 的绘制，但不包含没有绘制器的几何。两者都不存在时，该样式不渲染任何内容。遮罩沿用图层轮廓的颜色规则：纯色填充与渐变填充替换为不透明白色，图片填充保留自身的 shader，因此只有完全透明的像素不被覆盖，其余像素（包括半透明像素）均变为完全不透明。背景来自完整 PAGX 图层树的隐式 backdrop，不使用背景引用属性。七个参数均为可动画的 float 通道，字段与 `tgfx::GlassStyle` 一致。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `refraction` | float | 80 | 沿曲线边缘的光学畸变强度，范围 [0, 100] |
| `depth` | float | 20 | 折射区域从边缘向内的延伸程度，范围 [1, 100] |
| `frost` | float | 5 | 背景模糊量（磨砂玻璃），范围 [0, 100] |
| `dispersion` | float | 50 | 色散（彩虹棱镜效果）强度，范围 [0, 100] |
| `splay` | float | 0 | 折射方向混合因子，范围 [0, 100]。为 0 时折射沿形状边缘曲率方向；为 100 时指向形状中心 |
| `lightAngle` | float | 45 | 光源方向（角度）。0 表示光源位于正上方，正值顺时针旋转。范围 [-179, 180] |
| `lightIntensity` | float | 80 | 边缘高光亮度，范围 [0, 100] |

**渲染步骤**：
1. 获取图层下方的图层背景（完整 PAGX 图层树的隐式 backdrop）
2. 以本层几何为遮罩，对图层背景应用磨砂模糊（`frost`）、折射（`refraction`、`depth`、`splay`）和色散（`dispersion`）
3. 使用 `lightAngle` 和 `lightIntensity` 添加镜面边缘高光

### 5.4 图层滤镜（Layer Filters）

图层滤镜是图层渲染的最后一个环节，所有之前按顺序渲染的结果（包含图层样式）累积起来作为滤镜的输入。滤镜按文档顺序链式应用，每个滤镜的输出作为下一个滤镜的输入。

与图层样式（5.3 节）的关键区别：图层样式在图层内容的上方或下方**独立渲染**视觉效果，而滤镜**修改**图层的整体渲染输出。图层样式先于滤镜应用。

> [Sample](samples/layer_filters.pagx)

#### 5.4.1 模糊滤镜（BlurFilter）

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `blurX` | float | 0 | X 模糊半径 |
| `blurY` | float | 0 | Y 模糊半径 |
| `tileMode` | TileMode | decal | 平铺模式 |

#### 5.4.2 投影阴影滤镜（DropShadowFilter）

基于滤镜输入生成阴影效果。与 DropShadowStyle 的核心区别：滤镜基于原始渲染内容投影，支持半透明度；而样式基于不透明图层内容投影。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `offsetX` | float | 0 | X 偏移 |
| `offsetY` | float | 0 | Y 偏移 |
| `blurX` | float | 0 | X 模糊半径 |
| `blurY` | float | 0 | Y 模糊半径 |
| `color` | Color | #000000 | 阴影颜色 |
| `shadowOnly` | bool | false | 仅显示阴影 |

**渲染步骤**：
1. 将滤镜输入偏移 `(offsetX, offsetY)`
2. 提取 alpha 通道并应用高斯模糊 `(blurX, blurY)`
3. 使用 `color` 的颜色填充阴影区域
4. 将阴影与滤镜输入合成（`shadowOnly=false`）或仅输出阴影（`shadowOnly=true`）

#### 5.4.3 内阴影滤镜（InnerShadowFilter）

在滤镜输入的内部绘制阴影。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `offsetX` | float | 0 | X 偏移 |
| `offsetY` | float | 0 | Y 偏移 |
| `blurX` | float | 0 | X 模糊半径 |
| `blurY` | float | 0 | Y 模糊半径 |
| `color` | Color | #000000 | 阴影颜色 |
| `shadowOnly` | bool | false | 仅显示阴影 |

**渲染步骤**：
1. 创建滤镜输入 alpha 通道的反向遮罩
2. 偏移并应用高斯模糊
3. 与滤镜输入的 alpha 通道求交集
4. 将结果与滤镜输入合成（`shadowOnly=false`）或仅输出阴影（`shadowOnly=true`）

#### 5.4.4 混合滤镜（BlendFilter）

将指定颜色以指定混合模式叠加到图层上。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `color` | Color | (必填) | 混合颜色 |
| `blendMode` | BlendMode | normal | 混合模式（见 2.9 节） |

#### 5.4.5 颜色矩阵滤镜（ColorMatrixFilter）

使用 4×5 颜色矩阵变换颜色。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `matrix` | Matrix | 单位矩阵 | 4x5 颜色矩阵（20 个逗号分隔的浮点数） |

**矩阵格式**（20 个值，行优先）：
```
| R' |   | m[0]  m[1]  m[2]  m[3]  m[4]  |   | R |
| G' |   | m[5]  m[6]  m[7]  m[8]  m[9]  |   | G |
| B' | = | m[10] m[11] m[12] m[13] m[14] | × | B |
| A' |   | m[15] m[16] m[17] m[18] m[19] |   | A |
                                            | 1 |
```

#### 5.4.6 噪声滤镜（NoiseFilter）

在图层上叠加程序化柏林噪声。接受与 NoiseStyle（§5.3.4）相同的噪声参数。

程序化滤镜以图层的实际渲染内容边界作为锚点。仅修改布局框宽高不会重新锚定噪声，除非渲染
内容边界也发生变化。

#### 5.4.7 纹理滤镜（TextureFilter）

使用程序化 GPU 噪声纹理对图层内容进行位移。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `sizeX` | float | 0.5 | 图层局部坐标中的水平纹理单元尺寸，范围 [0, 100]；0 表示恒等 |
| `sizeY` | float | 0.5 | 图层局部坐标中的垂直纹理单元尺寸，范围 [0, 100]；0 表示恒等 |
| `radius` | float | 4 | 图层局部坐标中的位移半径，范围 [0, 100] |
| `seed` | uint32 | 0 | 确定纹理图案的随机种子 |
| `clipToShape` | boolean | false | 将位移输出裁剪到输入轮廓；透明区域中的位移采样会平滑收敛到未位移的原始输入颜色 |

纹理参数使用图层局部单位，并按 1:1 序列化。动画中的 `sizeX`、`sizeY` 和
`radius` 在导出前完成数值解析，PAGX 不再执行额外的密度或缩放换算。`seed` 是静态的无符号
32 位整数，用于保证不同平台选择相同图案。仅 `sizeX`、`sizeY`、`radius` 可动画。

反序列化器会报告 `[0, 100]` 之外的数值，并将有限值限制到该范围。非有限数值字面量属于非法
输入：HTML 和 SVG 导入会拒绝该滤镜；PAGX XML 导入会输出 warning 并恢复文档规定的默认值。程序运行时
传入的数值也会执行相同的有限范围规范化作为防御。

当任一尺寸或 `radius` 为零时，SVG 与 HTML 近似输出仍保留一个显式的恒等纹理原语，使滤镜类型
和可编辑参数能够往返保存。size 为 0 时序列化为 0 noise frequency；
`data-pagx-size-x`、`data-pagx-size-y` 和 `data-pagx-radius` 用于保存近似格式无法自行推导的
精确可编辑值。标准 `baseFrequency` 列表必须包含一个或两个 finite 非负值。size 或 radius
metadata 有效时优先于标准属性，并在与标准推导值存在实质差异时输出 warning。size 为 0 会强制
导出的 displacement scale 为 0，此时 radius metadata 仍是权威值且不报告差异。metadata 非法时
输出 warning 并忽略该 metadata，标准 SVG 属性仍是导入值的推导依据。

图层内的 `filters` 数组顺序就是滤镜应用顺序。图层样式先于图层滤镜应用；纹理保持其原始
位置，不会相对其他滤镜重排。

### 5.5 裁剪与遮罩（Clipping and Masking）

#### 5.5.1 scrollRect（滚动裁剪）

`scrollRect` 属性定义图层的可视区域，超出该区域的内容会被裁剪。

> [Sample](samples/scroll_rect.pagx)

#### 5.5.2 clipToBounds

当 `clipToBounds="true"` 时，布局引擎在布局阶段将 `scrollRect="0,0,width,height"` 写入该图层，将内容裁剪到图层自身的边界（`width` × `height`）。此功能与自动布局兼容——裁剪区域在布局引擎解析出图层尺寸之后确定。如果图层同时设置了显式 `scrollRect`，则 `scrollRect` 优先，`clipToBounds` 被忽略。

> [Sample](samples/clip_to_bounds.pagx)

#### 5.5.3 遮罩（Masking）

通过 `mask` 属性引用另一个图层作为遮罩。

> [Sample](samples/masking.pagx)

**遮罩规则**：
- 遮罩图层自身不渲染（`visible` 属性被忽略）
- 遮罩图层的变换不影响被遮罩图层

---

## 6. 矢量元素系统（VectorElement System）

矢量元素系统定义了 Layer 内的矢量内容如何被处理和渲染。

### 6.1 处理模型（Processing Model）

VectorElement 系统采用**累积-渲染**的处理模型：几何元素在渲染上下文中累积，修改器对累积的几何进行变换，绘制器触发最终渲染。

#### 6.1.1 术语定义

| 术语 | 包含元素 | 说明 |
|------|----------|------|
| **几何元素** | Rectangle、Ellipse、Polystar、Path、Text | 可渲染的几何（形状和文本），在上下文中累积为几何列表 |
| **修改器** | TrimPath、RoundCorner、MergePath、TextModifier、TextPath、TextBox、Repeater | 对累积的几何进行变换 |
| **绘制器** | Fill、Stroke | 对累积的几何进行填充或描边渲染 |
| **容器** | Group | 创建独立作用域并应用矩阵变换，处理完成后合并 |

#### 6.1.2 几何元素的内部结构

几何元素在上下文中累积时，内部结构有所不同：

| 元素类型 | 内部结构 | 说明 |
|----------|----------|------|
| 形状元素（Rectangle、Ellipse、Polystar、Path） | 单个 Path | 每个形状元素产生一个路径 |
| 文本元素（Text） | 字形列表 | 一个 Text 经过塑形后产生多个字形 |

#### 6.1.3 处理与渲染顺序

VectorElement 按**文档顺序**依次处理，文档中靠前的元素先处理。默认情况下，先处理的绘制器先渲染（位于下方）。

由于 Fill 和 Stroke 可通过 `placement` 属性指定渲染到图层的背景或前景，因此最终渲染顺序可能与文档顺序不完全一致。但在默认情况下（所有内容均为背景），渲染顺序与文档顺序一致。

#### 6.1.4 统一处理流程

```
几何元素                修改器                  绘制器
┌──────────┐          ┌──────────┐          ┌──────────┐
│Rectangle │          │ TrimPath │          │   Fill   │
│ Ellipse  │          │RoundCorn │          │  Stroke  │
│ Polystar │          │MergePath │          └────┬─────┘
│   Path   │          │TextModif │               │
│   Text   │          │ TextPath │               │
└────┬─────┘          │TextBox   │               │
     │                │ Repeater │               │
     │                └────┬─────┘               │
     │                     │                     │
     │ 累积几何            │ 变换几何             │ 渲染
     ▼                     ▼                     ▼
┌─────────────────────────────────────────────────────────┐
│ 几何列表 [Path1, Path2, 字形列表1, 字形列表2...]          │
└─────────────────────────────────────────────────────────┘
```

**渲染上下文**累积的是一个几何列表，其中：
- 每个形状元素贡献一个 Path
- 每个 Text 贡献一个字形列表（包含多个字形）

#### 6.1.5 修改器的作用范围

不同修改器对几何列表中的元素有不同的作用范围：

| 修改器类型 | 作用对象 | 说明 |
|------------|----------|------|
| 形状修改器（TrimPath、RoundCorner、MergePath） | 仅 Path | 对文本触发强制转换 |
| 文本修改器（TextModifier、TextPath、TextBox） | 仅字形列表 | 对 Path 无效 |
| 复制器（Repeater） | Path + 字形列表 | 同时作用于所有几何 |

### 6.2 几何元素（Geometry Elements）

几何元素提供可渲染的几何（形状和文本）。所有几何元素以及 TextPath、TextBox 和 Group 都支持约束属性用于容器内定位——完整属性列表、定义和行为见 §4.3。各元素属性表中不再重复列出约束属性。

#### 6.2.1 矩形（Rectangle）

矩形从中心点定义，支持统一圆角。

```xml
<Rectangle width="200" height="150" roundness="10" reversed="false"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `position` | Point | (bounding box 中心) | 中心点坐标，可动画。设置约束属性时由约束系统自动计算。未设置时默认为 `(size.width/2, size.height/2)`，使左上角对齐原点。静态布局推荐使用约束属性 |
| `size` | Size | 0,0 | 尺寸 "width,height"，可动画。静态布局建议使用 `width`/`height` 属性 |
| `roundness` | float | 0 | 圆角半径 |
| `reversed` | bool | false | 反转路径方向 |

矩形支持所有约束属性（见 §4.3）。

**计算规则**：
```
rect.left   = position.x - size.width / 2
rect.top    = position.y - size.height / 2
rect.right  = position.x + size.width / 2
rect.bottom = position.y + size.height / 2
```

**圆角处理**：
- `roundness` 值自动限制为 `min(roundness, size.width/2, size.height/2)`
- 当 `roundness >= min(size.width, size.height) / 2` 时，短边方向呈半圆形

**示例**:

> [Sample](samples/rectangle.pagx)

**路径起点**：矩形路径从**右上角**开始，顺时针方向绘制（`reversed="false"` 时）。

#### 6.2.2 椭圆（Ellipse）

椭圆从中心点定义。

```xml
<Ellipse width="100" height="60" reversed="false"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `position` | Point | (bounding box 中心) | 中心点坐标，可动画。设置约束属性时由约束系统自动计算。未设置时默认为 `(size.width/2, size.height/2)`，使左上角对齐原点。静态布局推荐使用约束属性 |
| `size` | Size | 0,0 | 尺寸 "width,height"，可动画。静态布局建议使用 `width`/`height` 属性 |
| `reversed` | bool | false | 反转路径方向 |

椭圆支持所有约束属性（见 §4.3）。

**计算规则**：
```
boundingRect.left   = position.x - size.width / 2
boundingRect.top    = position.y - size.height / 2
boundingRect.right  = position.x + size.width / 2
boundingRect.bottom = position.y + size.height / 2
```

**示例**:

> [Sample](samples/ellipse.pagx)

**路径起点**：椭圆路径从**顶部中点**（12 点钟方向）开始。默认方向为顺时针；`reversed="true"` 时，从同一起点沿逆时针方向绘制。

#### 6.2.3 多边形/星形（Polystar）

支持正多边形和星形两种模式。

```xml
<Polystar type="star" pointCount="5" outerRadius="100" innerRadius="50" rotation="0" outerRoundness="0" innerRoundness="0" reversed="false"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `position` | Point | (-bounds.x, -bounds.y) | 中心点坐标，设置约束属性时由约束系统自动计算。未设置时默认为像素边界框原点的负值，使像素左上角对齐原点。推荐使用约束属性（`left`/`top`）进行定位 |
| `type` | PolystarType | star | 类型（见下方） |
| `pointCount` | float | 5 | 顶点数（支持小数） |
| `outerRadius` | float | 100 | 外半径 |
| `innerRadius` | float | 50 | 内半径（仅星形） |
| `rotation` | float | 0 | 旋转角度 |
| `outerRoundness` | float | 0 | 外角圆度 0~1 |
| `innerRoundness` | float | 0 | 内角圆度 0~1 |
| `reversed` | bool | false | 反转路径方向 |

**PolystarType（类型）**：

| 值 | 说明 |
|------|------|
| `polygon` | 正多边形：只使用外半径 |
| `star` | 星形：使用外半径和内半径交替 |

**多边形模式** (`type="polygon"`):
- 只使用 `outerRadius` 和 `outerRoundness`
- `innerRadius` 和 `innerRoundness` 被忽略

**星形模式** (`type="star"`):
- 外顶点位于 `outerRadius` 处
- 内顶点位于 `innerRadius` 处
- 顶点交替连接形成星形

**顶点计算**（第 i 个外顶点）：
```
angle = rotation + (i / pointCount) * 360°
x = position.x + outerRadius * cos(angle)
y = position.y + outerRadius * sin(angle)
```

**小数点数**：
- `pointCount` 支持小数值（如 `5.5`）
- 小数部分表示最后一个顶点的"完成度"，产生不完整的最后一个角
- `pointCount <= 0` 时不生成任何路径

**圆度处理**：
- `outerRoundness` 和 `innerRoundness` 取值范围 0~1
- 0 表示尖角，1 表示完全圆滑
- 圆度通过在顶点处添加贝塞尔控制点实现

**示例**:

> [Sample](samples/polystar.pagx)

#### 6.2.4 路径（Path）

使用 SVG 路径语法定义任意形状，支持内联数据或引用 Resources 中定义的 PathData。

```xml
<!-- 内联路径数据 -->
<Path data="M 0 0 L 100 0 L 100 100 Z" reversed="false"/>

<!-- 引用 PathData 资源 -->
<Path data="@curvePath" reversed="false"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `data` | string/idref | (必填) | SVG 路径数据或 PathData 资源引用 "@id" |
| `position` | Point | 0,0 | 路径坐标系原点的偏移。推荐使用约束属性（`left`/`top`）进行定位 |
| `reversed` | bool | false | 反转路径方向 |

**示例**:

> [Sample](samples/path.pagx)

#### 6.2.5 文本（Text）

Text 是一种几何元素，向几何列表贡献字形（而非路径）。与形状元素产生单一 Path 不同，Text 经过塑形后会产生**字形列表**（多个字形）并累积到渲染上下文的几何列表中，供后续修改器变换或绘制器渲染。

```xml
<Text text="Hello World" left="100" top="200" fontFamily="Arial" fontStyle="Regular" fauxBold="true" fauxItalic="false" fontSize="24" letterSpacing="0" textAnchor="start"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `text` | string | "" | 文本内容 |
| `position` | Point | 0,0 | 文本起点位置（y 为基线），设置约束属性时由约束系统自动计算。推荐使用约束属性（`left`/`top`）进行定位 |
| `fontFamily` | string | "" | 字体族（空字符串表示系统默认字体） |
| `fontStyle` | string | "" | 字体变体（Regular, Bold, Italic, Bold Italic 等）。空字符串表示该字体的默认变体 |
| `fontSize` | float | 12 | 字号 |
| `letterSpacing` | float | 0 | 字间距 |
| `fauxBold` | bool | false | 仿粗体效果 |
| `fauxItalic` | bool | false | 仿斜体效果 |
| `baseline` | TextBaseline | lineBox | 垂直定位基线模式。`lineBox`：position.y 是 linebox 顶部（基于字体指标行高）；`alphabetic`：position.y 是字母基线 |
| `textAnchor` | TextAnchor | start | 文本锚点对齐——控制文本相对原点的位置（见下方）。有 TextBox 排版时忽略 |
| `emitPdfText` | bool | true | 是否向 PDF 文本层贡献文字。`false` 表示装饰性文案，只绘制字形轮廓、不生成可复制文字；启用预排版时仍保留 GlyphRun 预排版数据 |

子元素：`CDATA` 文本、`GlyphRun`*

**PDF 文本元数据**：`emitPdfText` 与下方 GlyphRun 元数据字段随 PAGX XML 导出导入往返持久化，不改变视觉几何；旧 XML 缺少这些属性时使用默认值或空元数据。PDF 文本层组合使用字体中可信的字形到 Unicode 静态映射与这些元数据，不从字形 ID 推断缺失的 run 级原文。缺少某个映射或可信元数据时，相应字形仅保留可见轮廓、不写入不可验证的文字；复制与搜索能力取决于可用映射，不保证覆盖所有脚本。

**文本内容**：通常使用 `text` 属性指定文本内容。当文本包含 XML 特殊字符（`<`、`>`、`&` 等）或需要保留多行格式时，可使用 CDATA 子节点替代 `text` 属性。Text 不允许直接包含纯文本子节点，必须用 CDATA 包裹。

```xml
<!-- 简单文本：使用 text 属性 -->
<Text text="Hello World" fontFamily="Arial" fontSize="24"/>

<!-- 包含特殊字符：使用 CDATA -->
<Text fontFamily="Arial" fontSize="24"><![CDATA[A < B & C > D]]></Text>

<!-- 多行文本：使用 CDATA 保留格式 -->
<Text fontFamily="Arial" fontSize="24">
<![CDATA[Line 1
Line 2
Line 3]]>
</Text>
```

**渲染模式**：Text 支持**预排版**和**运行时排版**两种模式。预排版通过 GlyphRun 子节点提供预计算的字形和位置，使用嵌入字体渲染，确保跨平台完全一致。运行时排版在运行时进行塑形和排版，因各平台字体和排版特性差异，可能存在细微不一致。如需精确还原设计工具的排版效果，建议使用预排版。

**TextAnchor（文本锚点对齐）**：

控制文本相对其原点的定位方式。

| 值 | 说明 |
|------|------|
| `start` | 原点位于文本起始位置，不做偏移 |
| `center` | 原点位于文本中心位置，文本偏移半个宽度使其居中于原点 |
| `end` | 原点位于文本结束位置，文本偏移整个宽度使其终点对齐原点 |

**TextBaseline（基线模式）**：

控制 `position.y` 在垂直定位中的解释方式。

| 值 | 说明 |
|------|------|
| `lineBox` | `position.y` 是 linebox 顶部（基于字体指标行高）（默认值） |
| `alphabetic` | `position.y` 是字母基线。文本直接在基线位置渲染 |

**运行时排版渲染流程**：
1. 根据 `fontFamily` 和 `fontStyle` 查找系统字体，不可用时按运行时配置的回退列表选择替代字体
2. 使用 `text` 属性（或 CDATA 子节点）进行塑形，换行符触发换行（默认行高取自字体指标：ascent + descent + leading，可通过 TextBox 自定义）
3. 应用 `fontSize`、`letterSpacing` 等排版参数
4. 构造字形列表累积到渲染上下文

**运行时排版示例**：

> [Sample](samples/text.pagx)

##### 预排版数据（GlyphRun）

GlyphRun 定义一组字形的预排版数据，每个 GlyphRun 独立引用一个字体资源。

**坐标系**：GlyphRun 的位置属性（`x`、`y`、`xOffsets`、`positions`）使用**排版坐标系** —— 对于 TextBox 内的 Text，坐标相对于 TextBox 原点；对于独立 Text，坐标相对于 Text 自身原点。渲染时，引擎会应用相应的逆变换将排版坐标转换回 Text 本地坐标。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `font` | idref | (必填) | 引用 Font 资源 `@id` |
| `fontSize` | float | 12 | 渲染字号。实际缩放比例 = `fontSize / font.unitsPerEm` |
| `glyphs` | string | (必填) | GlyphID 序列，逗号分隔（0 表示缺失字形） |
| `x` | float | 0 | 总体 X 偏移 |
| `y` | float | 0 | 总体 Y 偏移 |
| `xOffsets` | string | - | 每字形 X 偏移，逗号分隔 |
| `positions` | string | - | 每字形 (x,y) 偏移，分号分隔 |
| `anchors` | string | - | 每字形锚点偏移 (x,y)，分号分隔。锚点是缩放、旋转和斜切变换的中心点。默认锚点为 (advance×0.5, 0) |
| `scales` | string | - | 每字形缩放 (sx,sy)，分号分隔。缩放围绕锚点进行。默认 1,1 |
| `rotations` | string | - | 每字形旋转角度（度），逗号分隔。旋转围绕锚点进行。默认 0 |
| `skews` | string | - | 每字形斜切角度（度），逗号分隔。斜切围绕锚点进行。默认 0 |
| `bounds` | string | - | 行框边界（x,y,w,h），在字体嵌入时计算。用于原始字体指标不可用时的布局测量 |
| `clusterText` | string | "" | Base64 编码的 UTF-8 源文本，供 PDF 文字层将字形关联到原文；缺失表示未知 |
| `clusterOffsets` | string | "" | 与 `glyphs` 平行的逗号分隔无符号 32 位 UTF-8 字节偏移，每项须位于码点边界且最小为 0；相同 offset 的字形构成连续组，组顺序不限。仅与 `clusterText` 成对有效，未知时不写 |
| `glyphUnicodeSequences` | string | "" | 与 `glyphs` 平行的逗号分隔 Base64 UTF-8 token，每项为静态 glyph→Unicode 序列，空 token 表示未知或未确认。用于 PDF ToUnicode，不得将带分隔符的整段原文填入字体表 |

所有属性均为可选，可任意组合使用。当属性数组长度小于字形数量时，缺失的值使用默认值。

**PDF 文本元数据**：`clusterText`、`clusterOffsets` 与 `glyphUnicodeSequences` 随 PAGX XML 导出导入往返持久化，不改变视觉几何；旧 XML 缺少这些属性时为空元数据。PDF 文本层组合使用字体中可信的字形到 Unicode 静态映射与这些元数据，不从字形 ID 推断缺失的 run 级原文。缺少某个映射或可信元数据时，相应字形仅保留可见轮廓、不写入不可验证的文字；复制与搜索能力取决于可用映射，不保证覆盖所有脚本。

**位置计算**：

```
finalX[i] = x + xOffsets[i] + positions[i].x
finalY[i] = y + positions[i].y
```

- 未指定 `xOffsets` 时，`xOffsets[i]` 视为 0
- 未指定 `positions` 时，`positions[i]` 视为 (0, 0)
- 不指定 `xOffsets` 和 `positions` 时：首个字形位于 (x, y)，后续字形依次累加 advance

**变换应用顺序**：

当字形有 scale、rotation 或 skew 变换时，按以下顺序应用（与 TextModifier 一致）：

1. 平移到锚点（`translate(-anchor)`）
2. 缩放（`scale`）
3. 斜切（`skew`，沿垂直轴方向）
4. 旋转（`rotation`）
5. 平移回锚点（`translate(anchor)`）
6. 平移到位置（`translate(position)`）

**锚点**：

- 每个字形的**默认锚点**位于 `(advance × 0.5, 0)`，即字形水平中心的基线位置
- `anchors` 属性记录的是相对于默认锚点的偏移，最终锚点 = 默认锚点 + anchors[i]

**预排版示例**：

> [Sample](samples/glyph_run.pagx)

### 6.3 绘制器（Painters）

绘制器（Fill、Stroke）对**当前时刻**累积的所有几何（Path 和字形列表）进行渲染。

#### 6.3.1 填充（Fill）

填充使用指定的颜色源绘制几何的内部区域。

> [Sample](samples/fill.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `color` | Color/idref | #000000 | 颜色值或颜色源引用，默认黑色 |
| `alpha` | float | 1 | 透明度 0~1 |
| `blendMode` | BlendMode | normal | 混合模式（见 2.9 节） |
| `fillRule` | FillRule | winding | 填充规则（见下方） |
| `placement` | LayerPlacement | background | 绘制位置（见 6.3.3 节） |

子元素：可内嵌一个颜色源（SolidColor、LinearGradient、RadialGradient、ConicGradient、DiamondGradient、ImagePattern）

**FillRule（填充规则）**：

| 值 | 说明 |
|------|------|
| `winding` | 非零环绕规则：根据路径方向计数，非零则填充 |
| `evenOdd` | 奇偶规则：根据交叉次数，奇数则填充 |

**文本填充**：
- 文本以字形（glyph）为单位填充
- 支持通过 TextModifier 对单个字形应用颜色覆盖
- 颜色覆盖采用 alpha 混合：`finalColor = lerp(originalColor, overrideColor, overrideAlpha)`

#### 6.3.2 描边（Stroke）

描边沿几何边界绘制线条。

> [Sample](samples/stroke.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `color` | Color/idref | #000000 | 颜色值或颜色源引用，默认黑色 |
| `width` | float | 1 | 描边宽度 |
| `alpha` | float | 1 | 透明度 0~1 |
| `blendMode` | BlendMode | normal | 混合模式（见 2.9 节） |
| `cap` | LineCap | butt | 线帽样式（见下方） |
| `join` | LineJoin | miter | 线连接样式（见下方） |
| `miterLimit` | float | 4 | 斜接限制 |
| `dashes` | string | - | 虚线模式 "d1,d2,..." |
| `dashOffset` | float | 0 | 虚线偏移 |
| `dashAdaptive` | bool | false | 等长虚线段缩放 |
| `align` | StrokeAlign | center | 描边对齐（见下方） |
| `placement` | LayerPlacement | background | 绘制位置（见 6.3.3 节） |

**LineCap（线帽样式）**：

| 值 | 说明 |
|------|------|
| `butt` | 平头：线条不超出端点 |
| `round` | 圆头：以半圆形扩展端点 |
| `square` | 方头：以方形扩展端点 |

**LineJoin（线连接样式）**：

| 值 | 说明 |
|------|------|
| `miter` | 斜接：延伸外边缘形成尖角 |
| `round` | 圆角：以圆弧连接 |
| `bevel` | 斜角：以三角形填充连接处 |

**StrokeAlign（描边对齐）**：

| 值 | 说明 |
|------|------|
| `center` | 描边居中于路径（默认） |
| `inside` | 描边在闭合路径内侧 |
| `outside` | 描边在闭合路径外侧 |

内侧/外侧描边通过以下方式实现：
1. 以双倍宽度描边
2. 与原始形状进行布尔运算（内侧用交集，外侧用差集）

**虚线模式**：
- `dashes`：定义虚线段长度序列，如 `"5,3"` 表示 5px 实线 + 3px 空白
- `dashOffset`：虚线起始偏移量
- `dashAdaptive`：为 true 时，缩放虚线间隔使各虚线段保持等长

#### 6.3.3 绘制位置（LayerPlacement）

Fill 和 Stroke 的 `placement` 属性控制相对于子图层的绘制顺序：

| 值 | 说明 |
|------|------|
| `background` | 在子图层**下方**绘制（默认） |
| `foreground` | 在子图层**上方**绘制 |

### 6.4 形状修改器（Shape Modifiers）

形状修改器对累积的 Path 进行**原地变换**，对字形列表则触发强制转换为 Path。

#### 6.4.1 路径裁剪（TrimPath）

裁剪路径到指定的起止范围。

```xml
<TrimPath start="0" end="0.5" offset="0" type="separate"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `start` | float | 0 | 起始位置 0~1 |
| `end` | float | 1 | 结束位置 0~1 |
| `offset` | float | 0 | 偏移量（度），360 度表示完整路径长度的一个周期。例如，180 度将裁剪范围偏移半个路径长度 |
| `type` | TrimType | separate | 裁剪类型（见下方） |

**TrimType（裁剪类型）**：

| 值 | 说明 |
|------|------|
| `separate` | 独立模式：每个形状独立裁剪，使用相同的 start/end 参数 |
| `continuous` | 连续模式：所有形状视为一条连续路径，按总长度比例裁剪 |

**边界情况**：
- `start > end`：对 start 和 end 值取镜像（`start = 1 - start`，`end = 1 - end`）并反转所有路径方向，然后执行正常裁剪。视觉效果为路径的互补段且方向相反
- 支持环绕：当裁剪范围超出 [0,1] 时，自动环绕到路径另一端
- 路径总长度为 0 时，不执行任何操作

> [Sample](samples/trim_path.pagx)

#### 6.4.2 圆角（RoundCorner）

将路径的尖角转换为圆角。

```xml
<RoundCorner radius="10"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `radius` | float | 10 | 圆角半径 |

**处理规则**：
- 只影响尖角（非平滑连接的顶点）
- 圆角半径自动限制为不超过相邻边长度的一半
- `radius <= 0` 时不执行任何操作

**示例**:

> [Sample](samples/round_corner.pagx)

#### 6.4.3 路径合并（MergePath）

将所有形状合并为单个形状。

```xml
<MergePath mode="append"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `mode` | MergePathMode | append | 合并操作（见下方） |

**MergePathMode（路径合并操作）**：

| 值 | 说明 |
|------|------|
| `append` | 追加：简单合并所有路径，不进行布尔运算（默认） |
| `union` | 并集：合并所有形状的覆盖区域 |
| `intersect` | 交集：只保留所有形状的重叠区域 |
| `xor` | 异或：保留非重叠区域 |
| `difference` | 差集：从第一个形状中减去后续形状 |

**重要行为**：
- MergePath 会**清空当前作用域中之前累积的所有 Fill 和 Stroke 效果**，几何列表中仅保留合并后的路径
- 合并时应用各形状的当前变换矩阵
- 合并后的形状变换矩阵重置为单位矩阵

**示例**：

> [Sample](samples/merge_path.pagx)

### 6.5 文本修改器（Text Modifiers）

文本修改器对文本中的独立字形进行变换。

#### 6.5.1 文本修改器处理

遇到文本修改器时，上下文中累积的**所有字形列表**会汇总为一个统一的字形列表进行操作：

```xml
<TextBox left="100" top="50" width="200" height="100" textAlign="center">
  <Text text="Hello " fontFamily="Arial" fontSize="24"/>
  <Text text="World" fontFamily="Arial" fontSize="24"/>
  <TextModifier position="0,-5"/>
  <Fill color="#333333"/>
</TextBox>
```

#### 6.5.2 文本转形状

当文本遇到形状修改器时，会强制转换为形状路径：

```
文本元素              形状修改器              后续修改器
┌──────────┐          ┌──────────┐
│   Text   │          │ TrimPath │
└────┬─────┘          │RoundCorn │
     │                │MergePath │
     │ 累积字形列表    └────┬─────┘
     ▼                     │
┌──────────────┐           │ 触发转换
│ 字形列表     │───────────┼──────────────────────┐
│ [H,e,l,l,o]  │           │                      │
└──────────────┘           ▼                      ▼
                  ┌──────────────┐      ┌──────────────────┐
                  │ 合并为单个   │      │ Emoji 被丢弃     │
                  │   Path       │      │ (无法转为路径)    │
                  └──────────────┘      └──────────────────┘
                           │
                           │ 后续文本修改器不再生效
                           ▼
                  ┌──────────────┐
                  │ TextModifier │ → 跳过（已是 Path）
                  └──────────────┘
```

**转换规则**：

1. **触发条件**：文本遇到 TrimPath、RoundCorner、MergePath 时触发转换
2. **合并为单个 Path**：一个 Text 的所有字形合并为**一个** Path，而非每个字形产生一个独立 Path
3. **Emoji 丢失**：Emoji 无法转换为路径轮廓，转换时被丢弃
4. **不可逆转换**：转换后成为纯 Path，后续的文本修改器对其无效

**示例**：
```xml
<Group>
  <Text fontFamily="Arial" fontSize="24"><![CDATA[Hello 😀]]></Text>
  <TrimPath start="0" end="0.5"/>
  <TextModifier position="0,-10"/>
  <Fill color="#333333"/>
</Group>
```

#### 6.5.3 文本变换器（TextModifier）

对选定范围内的字形应用变换和样式覆盖。TextModifier 可包含多个 RangeSelector 子元素，用于定义不同的选择范围和影响因子。

```xml
<TextModifier anchor="0,0" position="0,0" rotation="0" scale="1,1" skew="0" skewAxis="0" alpha="1" fillColor="#FF0000" strokeColor="#000000" strokeWidth="1">
  <RangeSelector start="0" end="0.5" shape="rampUp"/>
  <RangeSelector start="0.5" end="1" shape="rampDown"/>
</TextModifier>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `anchor` | Point | 0,0 | 锚点偏移，相对于字形默认锚点位置。每个字形的默认锚点位于 `(advance × 0.5, 0)`，即字形水平中心的基线位置 |
| `position` | Point | 0,0 | 位置偏移 |
| `rotation` | float | 0 | 旋转 |
| `scale` | Point | 1,1 | 缩放 |
| `skew` | float | 0 | 倾斜角度（度），沿 skewAxis 方向应用 |
| `skewAxis` | float | 0 | 倾斜轴角度（度），定义倾斜的作用方向 |
| `alpha` | float | 1 | 透明度 |
| `fillColor` | Color | - | 填充颜色覆盖 |
| `strokeColor` | Color | - | 描边颜色覆盖 |
| `strokeWidth` | float | - | 描边宽度覆盖 |

**选择器计算**：
1. 根据 RangeSelector 的 `start`、`end`、`offset` 计算选择范围（支持任意小数值，超出 [0,1] 范围时自动环绕）
2. 根据 `shape` 计算每个字形的原始影响值（0~1），然后乘以 `weight`
3. 多个选择器按 `mode` 组合，组合结果限制到 [-1, 1]

```
factor = clamp(combine(rawInfluence₁ × weight₁, rawInfluence₂ × weight₂, ...), -1, 1)
```

**变换应用**：

位置和旋转线性应用 factor。变换按以下顺序应用：

1. 平移到锚点的负方向（`translate(-anchor × factor)`）
2. 从单位矩阵插值缩放（`scale(1 + (scale - 1) × factor)`）
3. 倾斜（`skew(skew × factor, skewAxis)`）
4. 旋转（`rotate(rotation × factor)`）
5. 平移回锚点（`translate(anchor × factor)`）
6. 平移到位置（`translate(position × factor)`）

透明度使用 factor 的绝对值：

```
alphaFactor = 1 + (alpha - 1) × |factor|
finalAlpha = originalAlpha × max(0, alphaFactor)
```

**颜色覆盖**：

颜色覆盖使用 `factor` 的绝对值进行 alpha 混合：

```
blendFactor = overrideColor.alpha × |factor|
finalColor = blend(originalColor, overrideColor, blendFactor)
```

**示例**：

> [Sample](samples/text_modifier.pagx)

#### 6.5.4 范围选择器（RangeSelector）

范围选择器定义 TextModifier 影响的字形范围和影响程度。

```xml
<RangeSelector start="0" end="1" offset="0" unit="percentage" shape="square" easeIn="0" easeOut="0" mode="add" weight="1" randomOrder="false" randomSeed="0"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `start` | float | 0 | 选择起始 |
| `end` | float | 1 | 选择结束 |
| `offset` | float | 0 | 选择偏移 |
| `unit` | SelectorUnit | percentage | 单位（见下方） |
| `shape` | SelectorShape | square | 形状（见下方） |
| `easeIn` | float | 0 | 缓入量 |
| `easeOut` | float | 0 | 缓出量 |
| `mode` | SelectorMode | add | 组合模式（见下方） |
| `weight` | float | 1 | 选择器权重 |
| `randomOrder` | bool | false | 随机顺序 |
| `randomSeed` | int | 0 | 随机种子 |

**SelectorUnit（单位）**：

| 值 | 说明 |
|------|------|
| `index` | 索引：按字形索引计算范围 |
| `percentage` | 百分比：按字形总数的百分比计算范围 |

**SelectorShape（形状）**：

| 值 | 说明 |
|------|------|
| `square` | 矩形：范围内为 1，范围外为 0 |
| `rampUp` | 上升斜坡：从 0 线性增加到 1 |
| `rampDown` | 下降斜坡：从 1 线性减少到 0 |
| `triangle` | 三角形：中心为 1，两端为 0 |
| `round` | 圆形：正弦曲线过渡 |
| `smooth` | 平滑：更平滑的过渡曲线 |

**SelectorMode（组合模式）**：

| 值 | 说明 |
|------|------|
| `add` | 相加：`result = a + b` |
| `subtract` | 相减：`result = b ≥ 0 ? a × (1 − b) : a × (−1 − b)` |
| `intersect` | 交集：`result = a × b` |
| `min` | 最小：`result = min(a, b)` |
| `max` | 最大：`result = max(a, b)` |
| `difference` | 差值：`result = |a − b|` |

#### 6.5.5 路径文本（TextPath）

将文本沿指定路径排列。路径可以通过引用 Resources 中定义的 PathData，也可以内联路径数据。TextPath 使用
基线（由 baselineOrigin 和 baselineAngle 定义的直线）作为文本的参考线：字形从基线上的位置映射到路径曲线上
的对应位置，保持相对间距和偏移。当 forceAlignment 启用时，忽略原始字形位置，将字形均匀分布以填满可用路径长度。

> [Sample](samples/text_path.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `path` | string/idref | (必填) | SVG 路径数据或 PathData 资源引用 "@id" |
| `baselineOrigin` | Point | 0,0 | 基线原点，文本参考线的起点坐标 |
| `baselineAngle` | float | 0 | 基线角度（度），0 为水平，90 为垂直 |
| `firstMargin` | float | 0 | 起始边距 |
| `lastMargin` | float | 0 | 结束边距 |
| `perpendicular` | bool | true | 垂直于路径 |
| `reversed` | bool | false | 反转方向 |
| `forceAlignment` | bool | false | 强制拉伸文本填满路径 |

**基线**：
- `baselineOrigin`：基线的起点坐标，相对于 TextPath 的本地坐标空间
- `baselineAngle`：基线的角度（度数），0 表示水平基线（文本从左到右沿 X 轴），90 表示垂直基线（文本从上到下沿 Y 轴）
- 字形沿基线的距离决定其在曲线上的位置，字形垂直于基线的偏移量保持为垂直于曲线的偏移量

**边距**：
- `firstMargin`：起点边距（从路径起点向内偏移）
- `lastMargin`：终点边距（从路径终点向内偏移）

**强制对齐**：
- 当 `forceAlignment="true"` 时，字形按其推进宽度依次排列，然后按比例调整间距以填满 firstMargin 和 lastMargin 之间的路径区域

**字形定位**：
1. 计算字形中心在路径上的位置
2. 获取该位置的路径切线方向
3. 如果 `perpendicular="true"`，旋转字形使其垂直于路径

**闭合路径**：对于闭合路径，超出范围的字形会环绕到路径另一端。

#### 6.5.6 文本框（TextBox）

TextBox 是文本框排版器，对其内部的 Text 元素应用排版。它根据自身的排版尺寸（`width`/`height`）和对齐设置重新排版所有字形位置，排版结果通过反向变换补偿写入每个 Text 元素的 GlyphRun 数据，因此 Text 自身的 position 和父级 Group 变换在渲染管线中仍然有效。首行使用行框模型定位：行框近端贴齐文本区域近端边缘，基线位于近端下方 `halfLeading + ascent` 处，其中 `halfLeading = (lineHeight - metricsHeight) / 2`，`metricsHeight = ascent + descent + leading`。遵循 CSS Writing Modes 的惯例，`lineHeight` 是逻辑属性，始终作用于行框的块轴方向尺寸。竖排模式下，它控制的是列宽而非行高。列间距为 `lineHeight`（中心到中心的距离）。当 `lineHeight` 为 0（自动）时，列宽根据字体 metrics 计算（ascent + descent + leading），与横排自动行高的算法一致。列从右往左排列。

TextBox 是**仅参与预排版**的节点：它在渲染前的排版阶段被处理，不会在渲染树中实例化。如果内部所有 Text 元素都已包含嵌入的 GlyphRun 数据，则排版阶段会跳过 TextBox。但即使已填写嵌入的 GlyphRun 数据和字体，仍建议保留 TextBox 节点，因为设计工具导入时需要读取其排版属性（`width`、`height`、`textAlign`、`paragraphAlign`、`lineHeight`、`wordWrap`、`overflow` 等）用于编辑展示。

作为容器，TextBox 在独立的作用域中处理其内部的 Text 元素和文本修改器（TextModifier、TextPath 等）。TextBox 内的 Text 元素首先按 TextBox 的排版设置完成排版；TextBox 内的后续文本修改器在排版结果的基础上工作。TextBox 只影响 Text 元素的**初始排版**——它在文本修改器链开始之前确定字形位置。

> [Sample](samples/text_box.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `textAlign` | TextAlign | start | 文本对齐——沿行内方向对齐文本（见下方） |
| `paragraphAlign` | ParagraphAlign | near | 段落对齐——沿块流方向对齐文本行/列（见下方） |
| `writingMode` | WritingMode | horizontal | 排版方向（见下方） |
| `lineHeight` | float | 0 | 行高（像素值）。0 表示自动（根据字体 metrics 计算：ascent + descent + leading）。遵循 CSS Writing Modes 的逻辑属性惯例，竖排模式下控制列宽 |
| `wordWrap` | bool | true | 是否启用自动换行，在盒子宽度边界（横排）或高度边界（竖排）处换行。当该维度为 NaN 时无效果 |
| `overflow` | Overflow | visible | 文本超出盒子高度（横排）或宽度（竖排）时的溢出行为。当该维度为 NaN 时无效果 |

TextBox 继承 Group 的所有属性（`position`、`anchor`、`rotation`、`scale`、`skew`、`skewAxis`、`alpha`、`padding`）和约束属性（见 §4.3）。TextBox 的 `width`/`height` 默认为 NaN（无边界，自动尺寸）；NaN 表示该维度上无边界，可能导致 `wordWrap` 或 `overflow` 无效果。`padding` 属性内缩文本排版区域和非 Text 子元素的约束参考系。`position` 属性指定文本区域左上角在父坐标系中的坐标。推荐使用约束属性（`left`/`top`）进行定位——设置约束属性时，`position` 由约束系统自动计算。

**TextAlign（文本对齐）**：

| 值 | 说明 |
|------|------|
| `start` | 起始对齐 |
| `center` | 居中对齐 |
| `end` | 结束对齐 |
| `justify` | 两端对齐（最后一行起始对齐） |

**ParagraphAlign（段落对齐）**：

沿块流方向（block-flow direction）对齐文本行或列。使用方向中立的 Near/Far 而非 Top/Bottom，在横排和竖排模式下语义一致。横排模式下控制垂直定位，竖排模式下控制水平定位。

| 值 | 说明 |
|------|------|
| `near` | 近端对齐（横排时为顶部，竖排时为右侧）。使用行框模型，首行行框近端贴齐文本区域近端边缘。基线位于近端下方 `halfLeading + ascent` 处，其中 `halfLeading = (lineHeight - metricsHeight) / 2`。 |
| `middle` | 居中对齐。整体文本块尺寸（所有行高/列宽之和）在对应维度内居中。 |
| `far` | 远端对齐（横排时为底部，竖排时为左侧）。末行行框远端对齐文本区域远端边缘。 |

**WritingMode（排版方向）**：

| 值 | 说明 |
|------|------|
| `horizontal` | 横排文本 |
| `vertical` | 竖排文本（列从右到左排列，传统中日文竖排） |

**Overflow（溢出行为）**：

| 值 | 说明 |
|------|------|
| `visible` | 超出盒子边界的文本仍然渲染（默认） |
| `hidden` | 超出盒子高度（横排）或宽度（竖排）的整行/整列被丢弃，不会显示被截断的半行/半列。当该维度为 NaN 时无效果 |

#### 6.5.7 富文本

富文本通过 TextBox 内的多个 Text 元素组合，每个 Text 可以包裹在 Group 中拥有独立的 Fill/Stroke 样式。TextBox 提供统一排版。

> [Sample](samples/rich_text.pagx)

**说明**：每个 Group 内的 Text + Fill/Stroke 定义一段样式独立的文本片段，TextBox 将所有片段作为子元素进行统一排版，实现自动换行和对齐。

### 6.6 复制器（Repeater）

复制累积的内容和已渲染的样式，对每个副本应用渐进变换。Repeater 对 Path 和字形列表同时生效，且不会触发文本转形状。

```xml
<Repeater copies="5" offset="1" order="belowOriginal" anchor="0,0" position="50,0" rotation="0" scale="1,1" startAlpha="1" endAlpha="0.2"/>
```

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `copies` | float | 3 | 副本数 |
| `offset` | float | 0 | 起始偏移 |
| `order` | RepeaterOrder | belowOriginal | 堆叠顺序（见下方） |
| `anchor` | Point | 0,0 | 锚点 |
| `position` | Point | 100,100 | 每个副本的位置偏移 |
| `rotation` | float | 0 | 每个副本的旋转 |
| `scale` | Point | 1,1 | 每个副本的缩放 |
| `startAlpha` | float | 1 | 首个副本透明度 |
| `endAlpha` | float | 1 | 末个副本透明度 |

**变换计算**（第 i 个副本，i 从 0 开始）：
```
progress = i + offset
```

变换按以下顺序应用：

1. 平移到锚点的负方向（`translate(-anchor)`）
2. 指数缩放（`scale(scale^progress)`）
3. 线性旋转（`rotate(rotation × progress)`）
4. 线性位移（`translate(position × progress)`）
5. 平移回锚点（`translate(anchor)`）

**透明度插值**：
```
maxCount = ceil(copies)
t = progress / maxCount
alpha = lerp(startAlpha, endAlpha, t)
// 最后一个副本的 alpha 还需乘以 copies 的小数部分（见下文）
```

**RepeaterOrder（堆叠顺序）**：

| 值 | 说明 |
|------|------|
| `belowOriginal` | 副本在原件下方。索引 0 在最上 |
| `aboveOriginal` | 副本在原件上方。索引 N-1 在最上 |

**小数副本数**：

当 `copies` 为小数时（如 `3.5`），采用**叠加半透明**的方式实现部分副本效果：

1. **几何复制**：形状和文本几何按 `ceil(copies)` 个复制（即 4 个），几何本身不做缩放或裁剪
2. **透明度调整**：最后一个副本的透明度乘以小数部分（如 0.5），产生半透明效果
3. **视觉效果**：通过透明度渐变模拟"部分存在"的副本

**示例**：`copies="2.3"` 时
- 复制 3 个完整的几何副本
- 第 1、2 个副本正常渲染
- 第 3 个副本透明度 × 0.3，呈现半透明效果

**边界情况**：
- `copies < 0`：不执行任何操作
- `copies = 0`：清空所有累积的内容和已渲染的样式

**Repeater 特性**：
- **同时作用**：复制所有累积的 Path 和字形列表
- **保留文本属性**：字形列表复制后仍保留字形信息，后续文本修改器仍可作用
- **复制已渲染样式**：同时复制已渲染的填充和描边

> [Sample](samples/repeater.pagx)

### 6.7 容器（Group）

Group 是带变换属性的矢量元素容器。

> [Sample](samples/group.pagx)

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `anchor` | Point | 0,0 | 锚点 "x,y" |
| `position` | Point | 0,0 | 位置 "x,y"，设置约束属性时由约束系统自动计算。推荐使用约束属性（`left`/`top`）进行定位 |
| `rotation` | float | 0 | 旋转角度 |
| `scale` | Point | 1,1 | 缩放 "sx,sy" |
| `skew` | float | 0 | 倾斜量 |
| `skewAxis` | float | 0 | 倾斜轴角度 |
| `alpha` | float | 1 | 透明度 0~1 |
| `padding` | float 或 "t,r,b,l" | 0 | 内缩子元素的约束参考系。支持单值（四边均匀）、两值（垂直,水平）、四值（上,右,下,左） |

Group 支持所有约束属性（见 §4.3）。

#### 变换顺序

变换按以下顺序应用：

1. 平移到锚点的负方向（`translate(-anchor)`）
2. 缩放（`scale`）
3. 倾斜（`skew` 沿 `skewAxis` 方向）
4. 旋转（`rotation`）
5. 平移到位置（`translate(position)`）

**倾斜变换**：

倾斜变换按以下顺序应用：

1. 旋转到倾斜轴方向（`rotate(skewAxis)`）
2. 沿 X 轴剪切（`shearX(tan(skew))`）
3. 旋转回原方向（`rotate(-skewAxis)`）

#### 作用域隔离

Group 创建独立的作用域，用于隔离几何累积和渲染：

- 组内的几何元素只在组内累积
- 组内的绘制器只渲染组内累积的几何
- 组内的修改器只影响组内累积的几何
- 组的变换矩阵应用到组内所有内容
- 组的 `alpha` 属性应用到组内所有渲染内容

**几何累积规则**：

- **绘制器不清空几何**：Fill 和 Stroke 渲染后，几何列表保持不变，后续绘制器仍可渲染相同的几何
- **子 Group 几何向上累积**：子 Group 处理完成后，其几何会累积到父作用域，父级末尾的绘制器可以渲染所有子 Group 的几何
- **同级 Group 互不影响**：每个 Group 创建独立的累积起点，不会看到后续兄弟 Group 的几何
- **隔离渲染范围**：Group 内的绘制器只能渲染到当前位置已累积的几何，包括本组和已完成的子 Group
- **Layer 是累积终止点**：几何向上累积直到遇到 Layer 边界，不会跨 Layer 传递

**示例 1 - 基本隔离**：
> [Sample](samples/group_isolation.pagx)

**示例 2 - 子 Group 几何向上累积**：
> [Sample](samples/group_propagation.pagx)

#### 多重填充与描边

由于绘制器不清空几何列表，同一几何可连续应用多个 Fill 和 Stroke。

**示例 1 - 多重填充**：
> [Sample](samples/multiple_fills.pagx)

**示例 2 - 多重描边**：
> [Sample](samples/multiple_strokes.pagx)

**渲染顺序**：多个绘制器按文档顺序渲染，先出现的位于下方。

---

## 7. 导入指令（Import Directives）

导入指令用于将外部内容（目前支持 SVG）嵌入到 PAGX 文件中。它们**不会被直接渲染** —— 必须通过
`pagx resolve` 解析为原生 PAGX 节点后，文件才能被渲染或验证。

### 7.1 内联 SVG（Inline SVG）

`<Layer>` 可以直接包含一个 `<svg>` 元素作为子节点。解析器只读取 `<svg>` 根节点，将其视为
不透明的外部内容 —— `<svg>` 的子节点不会被展开或作为 PAGX 节点验证。

```xml
<Layer id="shareIcon" centerX="0" centerY="0">
  <svg viewBox="0 0 24 24">
    <path d="M4 12v8a2 2 0 002 2h12a2 2 0 002-2v-8" fill="none"
          stroke="#7F8C8D" stroke-width="1.5" stroke-linecap="round"/>
    <polyline points="16,6 12,2 8,6" fill="none"
             stroke="#7F8C8D" stroke-width="1.5" stroke-linecap="round"
             stroke-linejoin="round"/>
    <line x1="12" y1="2" x2="12" y2="15" fill="none"
          stroke="#7F8C8D" stroke-width="1.5" stroke-linecap="round"/>
  </svg>
</Layer>
```

### 7.2 外部导入（External Import）

Layer 的 `import` 属性引用要导入的外部文件。格式从文件扩展名推断。当扩展名不明确时，
可以使用 `importFormat` 属性显式指定格式。

#### 属性

| 属性 | 类型 | 默认值 | 必需 | 说明 |
|------|------|--------|------|------|
| `import` | string | — | 否 | 外部文件路径，相对于 PAGX 文件所在位置。 |
| `importFormat` | string | — | 否 | 强制指定输入格式（如 `svg`）。省略时从 `import` 文件扩展名推断。 |

```xml
<Layer id="logoIcon" centerX="0" centerY="0" import="assets/logo.svg"/>

<!-- 扩展名不明确时显式指定格式 -->
<Layer id="icon" centerX="0" centerY="0" import="assets/drawing.xml" importFormat="svg"/>
```

### 7.3 解析（Resolution）

`pagx resolve` 命令处理 PAGX 文件中所有导入指令：

1. 对于每个包含内联 `<svg>` 子节点或 `import` 属性的 Layer，读取内容（内联元素或外部文件）
2. 将 SVG 内容转换为原生 PAGX 节点（如 SVG 元素转为 Rectangle、Ellipse、Path、Fill、Stroke、
   Group 节点）
3. 替换 `<svg>` 元素或移除 `import`/`importFormat` 属性，并将转换后的节点插入 Layer 的子节点
4. 如果 Layer 已显式设置了 `width` 和 `height`，内容将等比缩放以适应这些尺寸（居中，保持宽高比）。
   如果 Layer 未设置显式尺寸，则从源文件尺寸设置 `width` 和 `height`（如 SVG 的 `viewBox` 或
   `width`/`height` 属性）
5. 在 Layer 的子节点中插入注释以标注原始来源：
    - 内联 SVG：`<!-- Resolved from: inline svg -->`
    - 外部文件：`<!-- Resolved from: assets/logo.svg -->`

解析完成后，文件仅包含原生 PAGX 节点 —— 不再有 `<svg>` 元素或 `import` 属性。

#### 工具行为

处理 PAGX 文件的工具对未解析的导入指令的处理方式：

- **`pagx verify`**：自动解析所有导入后再进行检查。如果解析失败，报告错误。
- **`pagx render`**：报告错误 —— `unresolved import`，拒绝渲染。

---

## 8. 动画系统（Animation System）

PAGX 动画系统由关键帧动画（Animation）和状态机（StateMachine）两部分组成。动画是由对象、通道和关键帧组成的命名时间线；状态机是由状态、转换和条件组成的状态图。在 `<Animations>` 容器中定义，然后在 Layer 的 `<Timelines>` 中引用（`<Animation ref="@id"/>` 或 `<StateMachine ref="@id"/>`），随时间改变或根据输入驱动引用 Composition 中节点的属性。

### 8.1 动画（Animation）

#### 8.1.1 动画概述

`<Animation>` 定义一个命名的时间线。它在 `<Animations>` 容器中声明（放在 Document 或 Composition 内部均可），通过 `id` 标识，且 id 在所属作用域内必须唯一。动画有两种激活方式：

- **顶层作用域** — 在 Document 或 Composition 之下直接放置 `<Animations>` 容器，动画会自动作用于同作用域内的节点，无需 `<Timelines>`。当一个作用域自己拥有动画时，这是最简洁的写法。
- **图层驱动作用域** — 图层通过 `composition="@id"` 引用外部 Composition，并使用 `<Timelines>` 子元素挂载特定的 Animation 或 StateMachine。这是将动画绑定到嵌套 Composition 实例的方式。

`<Timelines>` 内的 `<Animation ref="@id"/>`（或 `<StateMachine ref="@id"/>`）通过 `ref` 属性选中要挂载的时间线。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `id` | string | (必填) | 唯一标识符，供 Layer 的 `<Timelines>` 引用 |
| `duration` | Frame | 0 | 动画总帧数 |
| `frameRate` | float | 60 | 帧率（每秒帧数） |
| `loop` | LoopMode | once | 播放结束后的行为 |

**LoopMode** 控制动画到达末尾后的行为：

| 模式 | 说明 |
|------|------|
| `once` | 播放一次后在最后一帧停止 |
| `loop` | 每次到达末尾时从头重新开始 |
| `pingPong` | 正向播放到末尾后反向播放，如此往复 |

**子元素**：

| 元素 | 说明 |
|------|------|
| `<Object>` | 动画对象，将针对单个节点的通道分组到一起 |

**示例**：以下是一个完整的动画定义。

```xml
<Animations>
  <Animation id="fadePulse" duration="60" frameRate="60" loop="loop">
    <Object target="statusDot">
      <Channel name="alpha" type="float">
        <Key time="0" value="0.35" interpolation="linear"/>
        <Key time="30" value="1" interpolation="linear"/>
        <Key time="60" value="0.35" interpolation="linear"/>
      </Channel>
    </Object>
  </Animation>
</Animations>
```

#### 8.1.2 动画对象（Object）

`<Object>` 将针对单个节点的动画通道分组在一起。每个对象通过 `target` 绑定到一个目标节点，并携带一组 `<Channel>` 元素，其中的关键帧随时间驱动该节点的属性变化。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `target` | string | (必填) | 目标节点的 id，例如 `"titleLayer"` |

**子元素**：

| 元素 | 说明 |
|------|------|
| `<Channel>` | 带关键帧的通道，驱动目标节点上的单个属性 |

**示例**：以下为 Object 及其中 Channel 的典型写法。

```xml
<Object target="slidingBar">
  <Channel name="x" type="float">
    <Key time="0" value="20" interpolation="bezier"/>
    <Key time="60" value="360" interpolation="bezier"/>
    <Key time="120" value="20"/>
  </Channel>
</Object>
```

#### 8.1.3 通道（Channel）

`<Channel>` 定义目标节点上一个随时间变化的属性。每个通道通过 `name` 指定要驱动的属性（例如 `"x"`、`"y"`、`"alpha"`、`"visible"`、`"size.width"`、`"position.x"`，或 `Fill` / `Stroke` 上的 `"color"`），并通过 `<Key>` 子元素定义属性在各帧的值。

`type` 属性指定通道值类型。Schema 仅枚举下表的规范形式；为兼容历史文档，importer 也接受这些别名：`number`（→ `float`）、`enum`（→ `int`）、`text`（→ `string`）、`imageRef`（→ `image`）。

| `type` 值 | 说明 |
|-----------|------|
| `float` | 数值（透明度、缩放、旋转等） |
| `bool` | 布尔值（开/关） |
| `int` | 整数值 |
| `string` | 文本值 |
| `image` | 图片资源引用 |
| `color` | 颜色值（RGBA） |
| `matrix` | 2D 变换矩阵 |
| `matrix3D` | 4×4 变换矩阵（16 个值，列优先）；关键帧必须为有限且可逆的矩阵 |

若省略 `type`，系统会根据第一个 `<Key>` 的 `value` 自动推断类型（color → bool → image → 16 个数值的 `matrix3D` → int → float → string）。

**示例**：驱动透明度的通道。

```xml
<Channel name="alpha" type="float">
  <Key time="0" value="0" interpolation="linear"/>
  <Key time="30" value="1" interpolation="linear"/>
</Channel>
```

#### 8.1.4 关键帧（Key / Keyframe）

关键帧保存特定时刻的属性值，以及如何过渡到下一个关键帧的插值方式和可选的贝塞尔控制柄。支持的值类型包括 `float`、`bool`、`int`、`string`、`image`、`color`、`matrix` 和 `matrix3D`。

**Frame**：`Frame` 是帧索引。`ZeroFrame = 0` 是动画的第一帧。

**KeyframeInterpolationType** 决定关键帧值如何过渡到下一帧：

| 类型 | 说明 |
|------|------|
| `None` | 无插值；保持当前值直到下一个关键帧（等同于 Hold） |
| `Linear` | 当前关键帧与下一关键帧之间线性过渡 |
| `Bezier` | 使用 `bezierOut` 和下一个关键帧的 `bezierIn` 控制柄进行三次贝塞尔缓动 |
| `Hold` | 保持当前值直到下一个关键帧，然后跳变 |
| `Spring` | 物理弹簧缓动。`normalized-v1` 使用 `springBounce`，区间归一化为一个时间单位；`physical-v1` 使用 `springStiffness`、`springDamping`、`springMass`，按区间真实时长（帧数除以动画帧率）求值 |

**透视插值**：图层的 `perspective` 最终以投影系数 `-1/d` 进入渲染，因此它的关键帧插值的是该系数而不是距离——从 1000 变化到 200 的透视距离在中点经过约 333 而不是 600。这与浏览器对 CSS 关键帧动画中 `perspective()` 变换函数的插值方式一致，也让投影以恒定速率收紧。缓动作用于该系数，因此 `Linear`、`Bezier`、`Hold` 的含义不变。距离 0 表示无透视，即系数 0、该空间里"无穷远"的一端，因此与有限距离连续衔接：0 与 200 各取一半得到 400，而不会跳到近处镜头。负值同样不是投影：持有负值的关键帧按无透视处理。这是 PAGX 的约定，并非严格复制浏览器行为——浏览器会丢弃该非法声明并回退到元素的静态距离，而 PAGX 在此不读取静态属性，因此即使图层设置了非零的静态 `perspective`，在该关键帧生效期间也按无透视渲染。其余通道仍插值数值本身。

**Key 属性**：

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `time` | Frame | `0` | 关键帧所在的帧位置 |
| `value` | 由 Channel 的 `type` 决定 | 该类型的默认值 | 该帧时刻的属性值 |
| `interpolation` | KeyframeInterpolationType | `Linear` | 当前关键帧到下一关键帧的插值方式 |
| `bezierIn` | string | — | 三次贝塞尔缓入控制点，格式为 `"x,y"`，仅 `Bezier` 模式生效 |
| `bezierOut` | string | — | 三次贝塞尔缓出控制点，格式为 `"x,y"`，仅 `Bezier` 模式生效 |
| `springBounce` | decimal | — | 阻尼控制，范围 `[-0.5, 1]`；`springModel="normalized-v1"` 时必填。Figma 仅暴露 `[0, 1]`，负值是过阻尼扩展。`0` 为临界阻尼，正值过冲，负值不过冲 |
| `springStiffness` | decimal | — | 弹簧刚度，大于 0；`springModel="physical-v1"` 时必填 |
| `springDamping` | decimal | — | 粘性阻尼系数，大于等于 0；`physical-v1` 时必填。`0` 表示无阻尼 |
| `springMass` | decimal | — | 振子质量，大于 0；`springModel="physical-v1"` 时必填 |
| `springModel` | string | `normalized-v1` | `normalized-v1` 或 `physical-v1`；选择参数集合与参数到曲线的映射。仅 `Spring` 模式生效 |

**ImageRef**：图片类型的特殊值，通过 id 引用图片资源，允许关键帧在不同时刻显示不同图片。

**示例**：以下片段展示了各种插值方式的用法。

```xml
<Channel name="alpha" type="float">
  <Key time="0" value="0" interpolation="bezier" bezierOut="0.2,0,0.4,1"/>
  <Key time="30" value="1" interpolation="linear"/>
  <Key time="60" value="0" interpolation="hold"/>
</Channel>
```

Spring 参数由区间起始关键帧携带：

```xml
<Channel name="y" type="float">
  <Key time="0" value="100" interpolation="spring" springBounce="0.35"/>
  <Key time="60" value="0"/>
</Channel>
```

物理弹簧按区间真实时长求值：

```xml
<Channel name="y" type="float">
  <Key time="0" value="100" interpolation="spring" springModel="physical-v1"
       springStiffness="120" springDamping="18" springMass="1"/>
  <Key time="60" value="0"/>
</Channel>
```

### 8.2 状态机（State Machine）

#### 8.2.1 状态机概述

PAGX 状态机为需要根据运行时外部输入来控制时间线行为的场景提供了替代关键帧动画的方案。状态机不通过关键帧预设所有状态转换，而是定义一组状态（每个状态绑定一个 Animation 或为空）、基于输入值条件的转换规则以及实现平滑切换的过渡/交叉淡入淡出 (crossfade)参数。

`<StateMachine>` 定义状态图。它在 `<Animations>` 容器中声明并通过 `id` 标识，由 Layer 的 `<Timelines>` 通过 `<StateMachine ref="@id"/>` 引用。它声明 **输入**（宿主代码用来推送值的命名端口）和 **区域**（并行状态图）。每个区域拥有自己的状态和转换集合，独立推进 — 这借鉴了 UML 状态机的正交区域概念，可在建模独立行为维度时避免组合状态爆炸。代码示例见 §8.2.5–8.2.6。可播放的状态机 sample 尚未提供（见 §8.2 末尾的说明）。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `id` | string | (必填) | 唯一标识符，供 Layer 的 `<Timelines>` 引用 |

**子元素**：

| 元素 | 说明 |
|------|------|
| `<Inputs>` | 输入端口的容器 (§8.2.2) |
| `<StateRegion>` | 并行正交状态区域 (§8.2.3)；可多次出现 |

#### 8.2.2 状态机输入（Input）

`<Input>` 在状态机上声明一个命名的输入端口。所有区域共享输入，并由转换中的 `<Condition>` 元素引用。宿主代码向这些端口推送运行时值来触发状态变化。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `name` | string | (必填) | 输入名称，由 `<Condition>` 引用。在所属 StateMachine 内唯一 |
| `type` | StateMachineInputType | (必填) | 输入值类型 |

**StateMachineInputType**：

| 类型 | 说明 |
|------|------|
| `bool` | 持久布尔值。配合 `equal` / `notEqual` 条件使用 |
| `number` | 持久数值。配合 `equal` / `notEqual` / `lessThan` / `lessThanOrEqual` / `greaterThan` / `greaterThanOrEqual` 使用 |
| `trigger` | 一次性事件。由宿主代码触发，每个区域每次推进最多消费一次，无论是否被消费都在推进结束时清除 |

类型特定属性：

| 属性 | 适用类型 | 默认值 | 说明 |
|------|---------|--------|------|
| `default` | bool, number | `false` / `0` | 初始值；`bool` 类型按布尔解析，`number` 类型按数值解析 |

**示例**：声明三种不同类型的输入。

```xml
<StateMachine id="playerControl">
  <Inputs>
    <Input name="isPlaying" type="bool" default="false"/>
    <Input name="speed" type="number" default="1.0"/>
    <Input name="tap" type="trigger"/>
  </Inputs>
</StateMachine>
```

#### 8.2.3 状态区域（StateRegion）

`<StateRegion>` 是 StateMachine 的一个正交区域。它拥有独立的状态、转换集合和自身的初始状态。所有区域并行推进。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `name` | string | — | 区域名称，在所属 StateMachine 内唯一 |
| `initialState` | string | (必填) | 状态机启动时该区域进入的状态名称 |

**子元素**：

| 元素 | 说明 |
|------|------|
| `<States>` | 该区域状态的容器 (§8.2.4) |
| `<Transitions>` | 该区域转换的容器 (§8.2.5) |

#### 8.2.4 状态（State）

`<State>` 表示 `StateRegion` 内的单个状态。通过 `animation` 属性绑定 Animation，省略则表示空控制流状态。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `name` | string | (必填) | 状态名称，在所属 StateRegion 内唯一。由 Transition 的 `from`/`to` 引用 |
| `animation` | idref | — | 该状态激活时播放的 Animation 的 id，需以 `@` 开头。省略则为不产生任何输出的空控制流状态 |

**示例**：播放动画的空闲状态和一个空等待状态。

```xml
<State name="idle" animation="@animIdle"/>

<State name="waiting"/>
```

#### 8.2.5 状态转换（Transition）

`<Transition>` 描述两个状态之间的有向边，以及控制该转换的条件和切换时使用的过渡/交叉淡入淡出 (crossfade)参数。所有条件必须同时满足（AND 逻辑），转换才会触发。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `from` | string | (必填) | 源状态名称，或 `"any"` 匹配区域内的任何状态 |
| `to` | string | (必填) | 目标状态名称 |
| `duration` | Frame | 0 | 过渡/交叉淡入淡出 (crossfade)持续帧数；0 表示立即切换 |
| `frameRate` | float | 60 | 将 `duration` 转换为过渡/交叉淡入淡出 (crossfade)时间的帧率 |
| `interpolation` | KeyframeInterpolationType | `linear` | 过渡/交叉淡入淡出 (crossfade)权重插值曲线 |
| `bezierOut` | string | — | 贝塞尔缓出控制柄，格式 `"x,y"`（仅 `interpolation="bezier"` 时生效） |
| `bezierIn` | string | — | 贝塞尔缓入控制柄，格式 `"x,y"`（仅 `interpolation="bezier"` 时生效） |
| `springBounce` | decimal | — | 阻尼控制，范围 `[-0.5, 1]`；`interpolation="spring"` 且 `springModel="normalized-v1"` 时必填 |
| `springStiffness` | decimal | — | 弹簧刚度，大于 0；`interpolation="spring"` 且 `springModel="physical-v1"` 时必填 |
| `springDamping` | decimal | — | 粘性阻尼系数，大于等于 0；`springModel="physical-v1"` 时必填 |
| `springMass` | decimal | — | 振子质量，大于 0；`springModel="physical-v1"` 时必填 |
| `springModel` | string | `normalized-v1` | 弹簧参数到曲线的映射：`normalized-v1` 或 `physical-v1`（仅 `interpolation="spring"` 时生效） |
| `earlyExit` | bool | false | 若为 `true`，此转换可中断正在进行的过渡/交叉淡入淡出 (crossfade) |
| `pauseOnExit` | bool | false | 若为 `true`，源状态动画在转换开始时冻结；否则在淡出过程中继续播放 |

**子元素**：

| 元素 | 说明 |
|------|------|
| `<Condition>` | 控制此转换的条件 (§8.2.6)；列表为空表示无条件允许 |

#### 8.2.6 转换条件（Condition）

`<Condition>` 使用比较运算符将输入值与参考值进行比对。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `input` | string | (必填) | 要测试的输入名称 |
| `op` | TransitionConditionOp | `equal` | 比较运算符（需与输入类型兼容） |
| `value` | string | — | 参考值。`bool` 输入用 `"true"` / `"false"`，`number` 输入用数值字符串（如 `"0.5"`）。`trigger` 输入省略此属性 |

**TransitionConditionOp** 及兼容的输入类型：

| 运算符 | 兼容类型 | 说明 |
|--------|---------|------|
| `equal` | bool, number | 输入等于参考值 |
| `notEqual` | bool, number | 输入不等于参考值 |
| `lessThan` | number | 输入小于参考值 |
| `lessThanOrEqual` | number | 输入小于或等于参考值 |
| `greaterThan` | number | 输入大于参考值 |
| `greaterThanOrEqual` | number | 输入大于或等于参考值 |
| `trigger` | trigger | 输入已被触发且在本区域尚未消费 |

**示例**：带过渡/交叉淡入淡出 (crossfade)和多条件的转换。

```xml
<Transition from="idle" to="hovered" duration="12" frameRate="60"
            interpolation="bezier" bezierOut="0.2,0" bezierIn="0.4,1"
            earlyExit="true">
  <Condition input="isHovered" op="equal" value="true"/>
</Transition>

<Transition from="any" to="error">
  <Condition input="errorTrigger" op="trigger"/>
</Transition>
```

> **说明**：状态机暂未提供可播放的 sample。由于 playground 无法注入输入值来触发状态推进，因此状态转换在 playground 环境中无法被驱动。待 playground 支持宿主端输入注入后，将补充完整的 `state_machine.pagx` 示例，覆盖状态、转换、条件及各类输入类型。

### 8.3 Layer 中的时间线引用

通过 `composition` 属性，Layer 可将外部 PAGX 文件作为 Composition 引入到当前文档中。引用 Composition 的 Layer 可在 `<Timelines>` 中挂载动画或状态机。每种驱动器通过元素名称区分：

| 元素 | 说明 |
|------|------|
| `<Animation ref="@id"/>` | 挂载关键帧驱动的动画时间线 |
| `<StateMachine ref="@id"/>` | 挂载状态驱动的状态机时间线 |

#### 8.3.1 动画时间线（AnimationTimeline）

**驱动器属性**（`<Timelines>` 内的 `<Animation>`）：

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `ref` | idref | (必填) | 被引用 Animation 的 id，需以 `@` 开头 |
| `playing` | bool | true | 初始播放状态；设为 `false` 则加载时暂停 |

**示例**：以下片段展示如何在资源中声明动画，并在引用 Composition 的 Layer 上挂载驱动器。

```xml
<Resources>
  <Composition id="badgeComp" width="120" height="40">
    <Layer id="statusDot" width="16" height="16">
      <Ellipse width="16" height="16"/>
      <Fill color="#14B8A6"/>
    </Layer>
  </Composition>

  <Animations>
    <Animation id="pulse" duration="60" frameRate="60" loop="loop">
      <Object target="statusDot">
        <Channel name="alpha" type="float">
          <Key time="0" value="0.4" interpolation="linear"/>
          <Key time="30" value="1" interpolation="linear"/>
          <Key time="60" value="0.4" interpolation="linear"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</Resources>

<Layer composition="@badgeComp">
  <Timelines>
    <Animation ref="@pulse" playing="true"/>
  </Timelines>
</Layer>
```

#### 8.3.2 状态机时间线（StateMachineTimeline）

**驱动器属性**（`<Timelines>` 内的 `<StateMachine>`）：

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `ref` | idref | (必填) | 被引用 StateMachine 的 id，需以 `@` 开头 |

与 AnimationTimeline 不同，StateMachineTimeline 没有 `playing` 属性：加载时 Layer 立即进入状态机的初始状态，状态机根据宿主代码驱动的输入变化来推进。

```xml
<Layer composition="@controlComp">
  <Timelines>
    <StateMachine ref="@hoverControl"/>
  </Timelines>
</Layer>
```

被引用的 `<StateMachine>` 定义在 `<Animations>` 容器中；其结构见 §8.2。可播放的状态机 sample 尚未提供（见 §8.2 末尾的说明）。

### 8.4 与数据绑定的关系

如果同一属性同时通过数据绑定（`DataBind`）和动画来控制，数据绑定的值优先于动画。您可以利用这一点实现状态覆盖，例如用布尔型 ViewModel 属性来关闭正在播放的动画。

动画作用于布局计算之后的视觉效果，但 `Layer.width` 与 `Layer.height` 例外：它们在共享布局求解前驱动播放实例的有效尺寸输入。其他布局属性（`layout`、`wrap`、`lineGap`、`lineArrangement`、`gap`、`padding`、`arrangement`、`alignment` 等）在布局阶段确定，不能作为动画目标（其中 `wrap`、`lineGap` 和 `lineArrangement` 也不支持数据绑定）。`Layer.width` / `Layer.height` 不支持数据绑定，相关 `DataBind` 会被跳过；如需通过数据绑定动态改变形状尺寸，应绑定 `Rectangle.size.width` 等几何通道。

### 8.5 示例

以下示例展示了关键帧、通道、多个目标对象的组合方式：

> [Sample](samples/animation.pagx)

---

## 9. ViewModel 与数据绑定（ViewModel & Data Binding）

ViewModel 系统让您可以用数据来驱动界面：ViewModel 定义属性模式，DataBind 将这些属性连接到节点的通道。当 ViewModel 属性值发生变化时，所有绑定目标会自动更新。

### 9.1 概述

ViewModel 是属性的模式定义，包含名称、类型、默认值和可选的约束。它通常挂载到 Document 或 Composition 上（Document 本质也是一种 Composition）。代码根据此模式创建实例并赋值。DataBind 使用路径语法（`"$vm.propertyName"`）将 ViewModel 属性连接到节点通道。

每个 Layer 可设置 `vmContext` 路径，用于指定其内部 DataBind 的相对源路径。

### 9.2 ViewModel

`<ViewModel>` 定义 ViewModel 模式。通过 `id` 标识，可被 Composition 或其他 ViewModel（类型为 `viewModel` 的 `<Property>`）引用。`<ViewModel>` 在 `<Resources>` 中声明，通过 `viewModel` 属性引用后挂载到 Document 或 Composition 上。每个容器最多引用一个 `<ViewModel>`。DataBind 与 DataConverter 则可在同一容器下放置多个。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `id` | string | (必填) | 唯一标识符 |

**子元素**：

| 元素 | 说明 |
|------|------|
| `<Property>` | 按声明顺序排列的属性声明 |

**示例**：以下片段展示 ViewModel 的属性定义方式。

```xml
<ViewModel id="deviceVM">
  <Property name="accent" type="color" default="#14B8A6"/>
  <Property name="online" type="boolean" default="true"/>
  <Property name="panelOpacity" type="number" default="0.96" min="0" max="1"/>
  <Property name="utilization" type="number" default="0.68" min="0" max="1"
            dataConverter="@usageToWidth"/>
  <Property name="temperature" type="number" default="24" min="16" max="32"
            dataConverter="@temperatureToWidth"/>
</ViewModel>
```

### 9.3 属性声明（Property）

`<Property>` 在 ViewModel 模式中定义一个属性。`type` 属性决定哪些额外属性适用。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `name` | string | (必填) | 属性名称，例如 `"speed"`、`"title"` |
| `type` | ViewModelPropertyType | (必填) | 属性的值类型 |

**ViewModelPropertyType** 取值（PascalCase 如 `Number` 与小写如 `number` 均可；导出时统一写作 PascalCase）：

| `type` 值 | 说明 |
|-----------|------|
| `number` | 有可选 min/max 约束的数值 |
| `string` | 文本值 |
| `boolean` | 布尔值 |
| `color` | 颜色值（RGBA） |
| `image` | 图片资源引用 |
| `viewModel` | 嵌套 ViewModel 实例（通过 `viewModelRef` 引用另一个 ViewModel 模式） |
| `enum` | 枚举值，带预定义的字符串选项列表 |
| `trigger` | 临时触发器（不支持 `default`） |

类型特定属性：

| 属性 | 适用类型 | 默认值 | 说明 |
|------|---------|--------|------|
| `default` | number、string、boolean、color、image、enum | 见下 | 默认值，含义由 `type` 决定（number → 浮点数，string → 文本，boolean → `true`/`false`，color → 颜色字面量，image → `@id` 引用，enum → 选项序号（从 0 开始）） |
| `min` | number | — | 最小允许值 |
| `max` | number | — | 最大允许值 |
| `viewModelRef` | viewModel | — | 嵌套 ViewModel 属性的目标 ViewModel 模式（需为 `@id` 引用） |
| `options` | enum | "" | 允许的字符串值（逗号分隔）；每个选项按顺序从 0 开始编号。选项文本中的 `,` 与 `\` 需使用反斜杠转义（`\,` 和 `\\`） |
| `dataConverter` | 任意 | — | 可选的 `@id` 引用，指向一个独立声明的 `<DataConverter>` 资源，在通过 DataBind 应用值之前对其进行转换 |

可将 `<DataConverter>` 作为独立资源声明，并通过 `<Property>` 上的 `dataConverter="@id"` 属性引用它，在通过 DataBind 应用值之前对其进行转换。

### 9.4 DataBind

`<DataBind>` 将 ViewModel 属性连接到目标节点的通道。目标应是实际拥有该通道的具体节点。例如颜色应绑定到 `Fill` 节点的 `color` 通道，而不是绑定到父级 `Layer`。

每个 Composition 拥有独立的绑定作用域，只有属于当前 DataBind 所在 Composition 内部的节点才会生效。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `source` | string | (必填) | ViewModel 源路径，例如 `"$vm.utilization"`、`"$vm.accent"` |
| `target` | string | (必填) | 目标节点 id，例如 `"@usageFill"`、`"@accentFill"` |
| `channel` | string | (必填) | 目标通道名，例如 `"alpha"`、`"visible"`、`"size.width"`、`"color"` |
| `direction` | DataBindDirection | ToTarget | 绑定方向 |

可移植示例应使用 `$vm` 作为绑定路径的根。不要把 ViewModel 模式 id 当作 source 根路径，例如 `$playerVM.title`；`id` 用于标识资源中的模式，`$vm` 才表示当前绑定使用的 ViewModel 实例。

**示例：绑定状态、透明度、宽度和颜色**

以下片段展示 `$vm` 路径、`rangeMapper` 转换器和常见 target-channel 组合的用法。

```xml
<Resources>
  <DataConverter id="usageToWidth" type="rangeMapper">
    <Param name="inputMin" value="0"/>
    <Param name="inputMax" value="1"/>
    <Param name="outputMin" value="0"/>
    <Param name="outputMax" value="288"/>
  </DataConverter>

  <ViewModel id="deviceVM">
    <Property name="accent" type="color" default="#14B8A6"/>
    <Property name="online" type="boolean" default="true"/>
    <Property name="panelOpacity" type="number" default="0.96" min="0" max="1"/>
    <Property name="utilization" type="number" default="0.68" min="0" max="1"
              dataConverter="@usageToWidth"/>
  </ViewModel>
</Resources>

<Layer id="deviceCard" width="344" height="336">
  <Rectangle width="344" height="336" roundness="28"/>
  <Fill color="#111827"/>
</Layer>

<Layer id="onlineBadge" width="78" height="26">
  <Rectangle width="78" height="26" roundness="13"/>
  <Fill id="badgeFill" color="#14B8A6"/>
</Layer>

<Layer width="288" height="18">
  <Rectangle id="usageFill" width="196" height="18" roundness="9"/>
  <Fill id="usageFillColor" color="#14B8A6"/>
</Layer>

<DataBind source="$vm.panelOpacity" target="@deviceCard" channel="alpha"/>
<DataBind source="$vm.online" target="@onlineBadge" channel="visible"/>
<DataBind source="$vm.utilization" target="@usageFill" channel="size.width"/>
<DataBind source="$vm.accent" target="@badgeFill" channel="color"/>
<DataBind source="$vm.accent" target="@usageFillColor" channel="color"/>
```

### 9.5 DataBindDirection

**DataBindDirection** 控制数据流向：

| 方向 | 说明 |
|------|------|
| `ToTarget` | ViewModel 属性值应用到目标节点（单向）。默认方向 |
| `ToSource` | 目标节点的值写回 ViewModel |
| `TwoWay` | 双向：ViewModel 驱动目标，目标变化也同步回 ViewModel |
| `Once` | 初始化时应用一次，之后不再更新 |

`ToTarget` 是最常用的模式。多个 `ToTarget` 绑定共享同一个 ViewModel 属性是安全的，因为没有写回。如果不是刻意为之，建议避免同时对同一通道做数据绑定和动画。

### 9.6 DataConverter

`<DataConverter>` 在 ViewModel 属性值应用到目标节点之前对其进行转换。它作为资源声明，拥有自己的 `id`，在 `<Property>` 上通过 `dataConverter="@id"` 引用。每个转换器指定一个类型和一组 `<Param>` 参数。

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `id` | string | (必填) | 唯一标识符 |
| `type` | string | (必填) | 转换器类型，例如 `"secondsToFrames"`、`"priceFormat"` |

**子元素**：

| 元素 | 说明 |
|------|------|
| `<Param name="..." value="..."/>` | 键值参数，含义由转换器类型决定 |

内置转换器：

| 转换器 | 输入 | 输出 | 参数 |
|--------|------|------|------|
| `secondsToFrames` | 秒数 number | 帧数 number | `frameRate`（默认 `30`） |
| `priceFormat` | number | string | `prefix`、`suffix`、`decimals` |
| `rangeMapper` | number | number | `inputMin`、`inputMax`、`outputMin`、`outputMax` |
| `degsToRads` | 角度 number | 弧度 number | — |

**示例**：以下片段展示使用 `rangeMapper` 将温度值映射为可见宽度。

```xml
<DataConverter id="temperatureToWidth" type="rangeMapper">
  <Param name="inputMin" value="16"/>
  <Param name="inputMax" value="32"/>
  <Param name="outputMin" value="0"/>
  <Param name="outputMax" value="288"/>
</DataConverter>
<ViewModel id="deviceVM">
  <Property name="temperature" type="number" default="24" min="16" max="32"
            dataConverter="@temperatureToWidth"/>
</ViewModel>
<DataBind source="$vm.temperature" target="@temperatureFill" channel="size.width"/>
```

### 9.7 与动画的关系

当同一通道同时被 DataBind 和动画驱动时，若落在同一帧上，动画会被覆盖，建议不要共同修改。动画作用于布局结果之上，但 `Layer.width` / `Layer.height` 是仅用于动画的有效尺寸输入（不支持数据绑定）。其他布局属性（`layout`、`wrap`、`lineGap`、`lineArrangement`、`gap`、`padding` 等）不能作为动画目标。

### 9.8 示例

以下完整示例展示了 ViewModel 属性定义、`rangeMapper` 转换器，以及状态、透明度、可见宽度和颜色通道的数据绑定用法。

> [Sample](samples/viewmodel.pagx)

---

## 附录 A. 节点层级与包含关系（Node Hierarchy）

本附录描述节点的分类和嵌套规则。

### A.1 节点分类

| 分类 | 节点 | 说明 |
|------|------|------|
| **结构节点** | `pagx`, `Resources` | `pagx`：文档入口（子节点仅限：`<Layer>`、`<Resources>`）。`Resources`：存放可复用定义（Image、PathData、Composition、Font、Animation、ViewModel 等） |
| **内容容器** | `Layer` | 接纳 VectorElement、子 Layer、样式、滤镜和 Timeline 条目。 |
| **元素容器** | `Group`, `TextBox` | 仅接纳 VectorElement。 |
| **资源类型** | `Image`, `PathData`, `Composition`, `Font`, `Glyph` | 存储在 `<Resources>` 中的可复用资源。 |
| **动画** | `Animation`, `Object`, `Channel` | 通过关键帧驱动动画属性的命名时间线。`Channel` 内包含 `Key` 关键帧。 |
| **状态机** | `StateMachine`, `Input`, `StateRegion`, `State`, `Transition`, `Condition` | 状态驱动行为：由输入条件触发状态间转换，每个状态可绑定 Animation 或为空。在 `<Animations>` 中定义，通过 `<StateMachine ref="@id"/>` 在 Layer `<Timelines>` 中驱动。 |
| **ViewModel** | `ViewModel`, `Property`, `DataBind`, `DataConverter` | ViewModel 模式与数据绑定定义。 |
| **颜色源** | `SolidColor`, `LinearGradient`, `RadialGradient`, `ConicGradient`, `DiamondGradient`, `ImagePattern`, `ColorStop` | 绘制器使用的颜色定义。 |
| **图层样式** | `DropShadowStyle`, `InnerShadowStyle`, `BackgroundBlurStyle`, `NoiseStyle`, `GlassStyle` | 应用于图层内容的视觉效果。 |
| **图层滤镜** | `BlurFilter`, `DropShadowFilter`, `InnerShadowFilter`, `BlendFilter`, `ColorMatrixFilter`, `NoiseFilter`, `TextureFilter` | 应用于合成图层的后期处理效果。 |
| **几何元素** | `Rectangle`, `Ellipse`, `Polystar`, `Path`, `Text`, `GlyphRun` | 可绘制的几何（形状和文本）。必须在 Layer/Group 内。 |
| **修改器** | `TrimPath`, `RoundCorner`, `MergePath`, `TextModifier`, `RangeSelector`, `TextPath`, `Repeater` | 变换或组合几何图形和文本。 |
| **绘制器** | `Fill`, `Stroke` | 对几何图形应用颜色/渐变。必须在 Layer/Group 内。 |
| **导入指令** | （内联 `<svg>`、`import` 属性） | 导入指令。Layer 的内联 `<svg>` 子元素和 `import`/`importFormat` 属性通过 `pagx resolve` 解析为原生 PAGX 节点。 |

### A.2 文档包含关系

`<pagx>` 的直接子节点为 `<Layer>`、`<Resources>`、`<Animations>`、`<DataBind>`。几何元素、绘制器等其他元素必须嵌套在 `<Layer>` 内。

```
pagx（必需属性：width、height）
├── Layer*                      ← 顶层图层
│   ├── VectorElement*（见 A.3）
│   ├── <svg>*（导入指令，见 §7）
│   ├── Timelines? → Animation* (ref="@id", playing) 或 StateMachine* (ref="@id")
│   ├── LayerStyle*（DropShadow / InnerShadow / BackgroundBlur / Noise / Glass）
│   ├── LayerFilter*（Blur / DropShadow / InnerShadow / Blend / ColorMatrix / Noise / Texture）
│   └── Layer*（子图层，递归）
│
├── Resources（可选，可复用定义）
│   ├── Image
│   ├── PathData
│   ├── SolidColor / LinearGradient / RadialGradient / ConicGradient / DiamondGradient / ImagePattern
│   │   └── ColorStop*
│   ├── Font → Glyph*
│   ├── ViewModel → Property*
│   ├── DataConverter → Param*
│   └── Composition                    ← 定义可复用的模板
│       ├── Layer*                      ← 内部仅能是 Layer
│       │   └──（同根级 Layer）
│       ├── Animations？
│       └── DataBind*
│
├── Animations？
│   ├── Animation*
│   │   └── Object* → Channel* → Key*
│   └── StateMachine*
│       ├── Input*
│       └── StateRegion*
│           ├── State* (animation="@id")
│           └── Transition* → Condition*
└── DataBind*
```

**关键规则**：
- `<pagx>` 直接子节点：`<Layer>`、`<Resources>`、`<Animations>`、`<DataBind>`
- `<Composition>` 是 Resources 中的模板定义，内部可含 `<Layer>`、`<Animations>`、`<DataBind>`；实例化后表现为 PAGLayer
- VectorElement（Rectangle、Ellipse、Path、Text 等）**必须在 `<Layer>` 或 `<Group>` 内**
- 绘制器（Fill、Stroke）**必须在 `<Layer>` 或 `<Group>` 内**
- `<Group>` 或几何元素作为 `<pagx>` 或 `<Composition>` 直接子节点会导致解析错误

### A.3 VectorElement 包含关系

`Layer` 和 `Group` 可包含以下 VectorElement：

```
Layer / Group
├── Rectangle
├── Ellipse
├── Polystar
├── Path
├── Text → GlyphRun*（预排版模式）
├── Fill（可内嵌颜色源）
│   └── SolidColor / LinearGradient / RadialGradient / ConicGradient / DiamondGradient / ImagePattern
├── Stroke（可内嵌颜色源）
│   └── SolidColor / LinearGradient / RadialGradient / ConicGradient / DiamondGradient / ImagePattern
├── TrimPath
├── RoundCorner
├── MergePath
├── TextModifier → RangeSelector*
├── TextPath
├── TextBox
├── Repeater
└── Group*（递归）
```

此外，`Layer`（不含 `Group`）可包含 `<svg>` 作为导入指令（见 §7）。

---

## 附录 B. 枚举类型（Enumeration Types）

### 图层相关

| 枚举 | 值 |
|------|------|
| **BlendMode** | `normal`, `multiply`, `screen`, `overlay`, `darken`, `lighten`, `colorDodge`, `colorBurn`, `hardLight`, `softLight`, `difference`, `exclusion`, `hue`, `saturation`, `color`, `luminosity`, `plusLighter`, `plusDarker` |
| **MaskType** | `alpha`, `luminance`, `contour` |
| **TileMode** | `clamp`, `repeat`, `mirror`, `decal` |
| **FilterMode** | `nearest`, `linear` |
| **MipmapMode** | `none`, `nearest`, `linear` |
| **ScaleMode** | `none`, `stretch`, `letterBox`, `zoom` |
| **LayoutMode** | `none`, `horizontal`, `vertical` |
| **Alignment** | `start`, `center`, `end`, `stretch` |
| **Arrangement** | `start`, `center`, `end`, `spaceBetween`, `spaceEvenly`, `spaceAround` |
| **NoiseMode** | `mono`, `duo`, `multi` |
| **LoopMode** | `once`, `loop`, `pingPong` |

### 绘制器相关

| 枚举 | 值 |
|------|------|
| **FillRule** | `winding`, `evenOdd` |
| **LineCap** | `butt`, `round`, `square` |
| **LineJoin** | `miter`, `round`, `bevel` |
| **StrokeAlign** | `center`, `inside`, `outside` |
| **LayerPlacement** | `background`, `foreground` |

### 几何元素相关

| 枚举 | 值 |
|------|------|
| **PolystarType** | `polygon`, `star` |

### 修改器相关

| 枚举 | 值 |
|------|------|
| **TrimType** | `separate`, `continuous` |
| **MergePathMode** | `append`, `union`, `intersect`, `xor`, `difference` |
| **SelectorUnit** | `index`, `percentage` |
| **SelectorShape** | `square`, `rampUp`, `rampDown`, `triangle`, `round`, `smooth` |
| **SelectorMode** | `add`, `subtract`, `intersect`, `min`, `max`, `difference` |
| **TextAlign** | `start`, `center`, `end`, `justify` |
| **TextAnchor** | `start`, `center`, `end` |
| **TextBaseline** | `lineBox`, `alphabetic` |
| **ParagraphAlign** | `near`, `middle`, `far` |
| **WritingMode** | `horizontal`, `vertical` |
| **RepeaterOrder** | `belowOriginal`, `aboveOriginal` |
| **Overflow** | `visible`, `hidden` |

### 动画相关

| 枚举 | 值 |
|------|------|
| **KeyframeInterpolationType** | `none`, `linear`, `bezier`, `hold`, `spring` |
| **SpringEasingModel** | `normalized-v1`, `physical-v1` |
| **ChannelValueType** | `float`, `bool`, `int`, `string`, `image`, `color`, `matrix`, `matrix3D` |
| **TimelineType** | `animation`, `stateMachine` |

### 状态机相关

| 枚举 | 值 |
|------|------|
| **StateMachineInputType** | `bool`, `number`, `trigger` |
| **TransitionConditionOp** | `equal`, `notEqual`, `lessThan`, `lessThanOrEqual`, `greaterThan`, `greaterThanOrEqual`, `trigger` |

> 注：`ChannelValueType` 中 `image` 亦接受同义写法 `imageRef`（导出时统一写作 `image`）。运行时另有 `pagImage` 类型用于承载已解码的 `PAGImage` 对象，仅在内存中存在，不参与 XML 序列化，因此不作为 `type` 属性的合法取值。

### ViewModel 相关

| 枚举 | 值 |
|------|------|
| **ViewModelPropertyType** | `number`, `string`, `boolean`, `color`, `image`, `viewModel`, `enum`, `trigger`（PascalCase 与小写均可，导出为 PascalCase） |
| **DataBindDirection** | `ToTarget`, `ToSource`, `TwoWay`, `Once`（大小写敏感） |

---

## 附录 C. 常见用法示例（Examples）

### C.1 完整示例

以下示例涵盖 PAGX 的所有主要节点类型，展示完整的文档结构。

> [Sample](samples/complete_example.pagx)

### C.2 应用图标

毛玻璃风格的图标网格 — 12 个多色图标位于深色背景上，配合柔和色场和背景模糊卡片。展示了基于 Path 的矢量图标构建、Composition 复用、BackgroundBlurStyle 和 DropShadowStyle。

> [Sample](samples/app_icons.pagx)

### C.3 星云学员

全屏 UI 面板，包含顶部导航栏、头像、进度条、操作按钮、货币组件和底部 Tab 栏。展示了典型应用界面的布局方式和组件组合。

> [Sample](samples/nebula_cadet.pagx)

### C.4 游戏 HUD

科幻风格的游戏平视显示器，包含瞄准十字线、弧形生命值和能量仪表、雷达小地图、弹药计数器和任务目标栏。展示了 Repeater 驱动的刻度线、弧形 Stroke 上的 TrimPath、ConicGradient 扫描效果和多层 Mask 叠加。

> [Sample](samples/game_hud.pagx)

### C.5 PAGX 特性概览

信息图/演示幻灯片风格的 PAGX 能力介绍 — 中心标题搭配轨道环、五张特性卡片通过虚线连接、底部转换流程条。展示了 TextBox 多行排版、卡片式信息架构和装饰性连接线图形。

> [Sample](samples/pagx_features.pagx)

### C.6 太空探索者

一幅外星球探险插画，包含宇航员、奇异植物、外星生物和大气效果。展示了复杂场景合成、分层背景、手绘风格 Path 图形、通过超长 Path 数据程序化生成的草地纹理以及丰富的渐变光效。

> [Sample](samples/space_explorer.pagx)

---

## 附录 D. 通道速查表（Channel Reference）

以下列出所有可通过 `<Channel>`（动画）或 `<DataBind>`（数据绑定）驱动的节点通道。`Layout` 标记表示修改该通道后需要重新布局才能生效。

### D.1 Layer

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `alpha` | number | 透明度 |
| `visible` | boolean | 可见性开关 |
| `blendMode` | enum | 混合模式 |
| `x` ^Layout^ | float | 局部 X 平移 |
| `y` ^Layout^ | float | 局部 Y 平移 |
| `width` ^Layout^ | float | 仅用于动画的有效宽度输入。仅当作者 `width` 为有限非负绝对值时有效；与实例当前有效值混合并钳制为非负后参与重排。不支持数据绑定，不修改文档 |
| `height` ^Layout^ | float | 仅用于动画的有效高度输入，约束同 `width` |
| `z` | float | 局部 Z 平移 |
| `matrix` | matrix | 2D 局部变换；仅用于动画 |
| `matrix3D` | matrix3D | 4×4 局部变换；仅用于动画。关键帧必须可逆；通过矩阵分解和四元数球面插值进行插值，无法分解时逐项插值。有限的奇异姿态仍然发布；内容平面投影退化时没有可绘制面积 |
| `rotation.x` / `rotation.y` / `rotation.z` | float | 旋转角，单位为度（`rotationX`/`rotationY`/`rotationZ`） |
| `scale.x` / `scale.y` / `scale.z` | float | 缩放（`scaleX`/`scaleY`/`scaleZ`） |
| `skew.x` / `skew.y` | float | 剪切角，单位为度（`skewX`/`skewY`） |
| `perspective` | float | 透视距离（`perspective`）；0 表示无透视。关键帧插值的是投影系数 `-1/d` 而不是距离，见 §8.1.4 |
| `anchor.x` / `anchor.y` | float | 局部变换支点（图层本地像素），按分量线性插值 |
| `anchor.z` | float | 支点深度；需要 Z 向分量，纯 2D 下被精确抵消 |

旋转/缩放/剪切/透视通道驱动 §5.2 所述的 Layer 变换分量，可以像 `x`/`y`/`z` 一样做动画和数据绑定。组合后剪切角为 ±90° 或 `perspective` 为负数的写入会被拒绝。

`anchor` 通道驱动支点本身，它与姿态分开保存：支点无法从矩阵回读（同一个矩阵可由不同支点配平移得到，见 §5.2），所以 `anchor` 的读取返回支点状态而不是分解结果，`matrix` / `matrix3D` 的写入也不会改动支点；写入 `anchor` 后按当前姿态重新套用支点。`anchor` 不参与布局，写入不需要重新布局。

### D.2 几何节点（Rectangle / Ellipse / Polystar / Path）

| 通道 | 值类型 | 适用节点 | 说明 |
|------|--------|----------|------|
| `position.x` ^Layout^ | float | Rectangle, Ellipse, Polystar | 几何位置 X |
| `position.y` ^Layout^ | float | Rectangle, Ellipse, Polystar | 几何位置 Y |
| `size.width` ^Layout^ | float | Rectangle, Ellipse, Polystar | 可见宽度 |
| `size.height` ^Layout^ | float | Rectangle, Ellipse, Polystar | 可见高度 |
| `roundness` | float | Rectangle | 圆角半径 |
| `pointCount` ^Layout^ | float | Polystar | 角/边数 |
| `type` ^Layout^ | enum | Polystar | 多边形/星形类型（star / polygon） |
| `outerRadius` ^Layout^ | float | Polystar | 外半径 |
| `innerRadius` ^Layout^ | float | Polystar | 内半径 |
| `rotation` ^Layout^ | float | Polystar | 旋转角度 |
| `outerRoundness` | float | Polystar | 外圆角 |
| `innerRoundness` | float | Polystar | 内圆角 |

> Path 的 `position.x/y` 仅可通过文档编辑修改，不支持动画驱动。

### D.3 Text / TextBox

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `x` ^Layout^ | float | Text 锚点 X（Text 特有，非 `position.x`） |
| `y` ^Layout^ | float | Text 锚点 Y（Text 特有，非 `position.y`） |

> `fontSize`、`letterSpacing` 等文本属性仅可通过文档编辑修改，不支持动画驱动。

### D.4 绘制器（Fill / Stroke）

| 通道 | 值类型 | 适用节点 | 说明 |
|------|--------|----------|------|
| `color` | color | Fill, Stroke | 绘制颜色（仅纯色时生效） |
| `alpha` | number | Fill, Stroke | 透明度 |
| `width` | number | Stroke | 描边宽度 |
| `miterLimit` | number | Stroke | 尖角限制 |
| `dashOffset` | number | Stroke | 虚线偏移 |

### D.5 Group / TextBox（变换属性）

Group 和 TextBox 共享以下变换通道，可对内部元素整体施加动画变换：

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `anchor.x` | float | 锚点 X |
| `anchor.y` | float | 锚点 Y |
| `position.x` ^Layout^ | float | 位置 X |
| `position.y` ^Layout^ | float | 位置 Y |
| `rotation` | float | 旋转角度 |
| `scale.x` | float | 缩放 X |
| `scale.y` | float | 缩放 Y |
| `skew` | float | 倾斜角度 |
| `skewAxis` | float | 倾斜轴角度 |
| `alpha` | number | 组透明度 |

### D.6 修改器

| 通道 | 值类型 | 适用节点 | 说明 |
|------|--------|----------|------|
| `start` | float | TrimPath, RangeSelector | 起始位置 |
| `end` | float | TrimPath, RangeSelector | 结束位置 |
| `offset` | float | TrimPath, RangeSelector, Repeater | 偏移量 |
| `radius` | float | RoundCorner | 圆角半径 |
| `copies` | float | Repeater | 副本数量 |

**Repeater 变换**：

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `anchor.x`, `anchor.y` | float | 锚点 |
| `position.x`, `position.y` | float | 位置偏移 |
| `rotation` | float | 旋转角度 |
| `scale.x`, `scale.y` | float | 缩放 |
| `startAlpha` | number | 首副本透明度 |
| `endAlpha` | number | 末副本透明度 |

**TextModifier 属性**：

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `anchor.x`, `anchor.y` | float | 锚点 |
| `position.x`, `position.y` | float | 位置 |
| `rotation` | float | 旋转 |
| `scale.x`, `scale.y` | float | 缩放 |
| `skew`, `skewAxis` | float | 倾斜 |
| `alpha` | number | 透明度 |
| `fillColor` | color | 填充颜色覆盖 |
| `strokeColor` | color | 描边颜色覆盖 |
| `strokeWidth` | float | 描边宽度覆盖 |

**RangeSelector 缓动**：

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `easeIn` | float | 缓入 |
| `easeOut` | float | 缓出 |
| `weight` | float | 权重 |

### D.7 颜色源

| 通道 | 值类型 | 适用节点 | 说明 |
|------|--------|----------|------|
| `color` | color | SolidColor, ColorStop | 颜色值 |
| `offset` | float | ColorStop | 渐变位置 |
| `startPoint.x`, `startPoint.y` | float | LinearGradient | 渐变起点 |
| `endPoint.x`, `endPoint.y` | float | LinearGradient | 渐变终点 |
| `center.x`, `center.y` | float | RadialGradient, ConicGradient, DiamondGradient | 渐变中心 |
| `radius` | float | RadialGradient, DiamondGradient | 渐变半径 |
| `startAngle` | float | ConicGradient | 起始角度 |
| `endAngle` | float | ConicGradient | 结束角度 |

### D.8 图层样式（DropShadow / InnerShadow / BackgroundBlur）

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `offsetX`, `offsetY` | float | 阴影偏移（DropShadow, InnerShadow） |
| `blurX`, `blurY` | float | 模糊半径 |
| `spread` | float | 带符号的阴影扩散（仅 DropShadowStyle、InnerShadowStyle） |
| `color` | color | 阴影/覆盖颜色 |
| `showBehindLayer` | boolean | 是否显示在图层后方（DropShadowStyle） |

`spread` 通道只存在于 `DropShadowStyle` 和 `InnerShadowStyle`，不属于通用的 `LayerStyle`，`DropShadowFilter` 与 `InnerShadowFilter` 也不提供（§D.9）。

**GlassStyle**（全部为可动画 float 通道）：

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `refraction` | float | 沿曲线边缘的光学畸变强度 [0, 100] |
| `depth` | float | 折射区域从边缘向内的延伸程度 [1, 100] |
| `frost` | float | 背景模糊量（磨砂玻璃）[0, 100] |
| `dispersion` | float | 色散强度 [0, 100] |
| `splay` | float | 折射方向混合因子 [0, 100] |
| `lightAngle` | float | 光源方向（角度）[-179, 180] |
| `lightIntensity` | float | 边缘高光亮度 [0, 100] |

### D.9 滤镜（Blur / DropShadow / InnerShadow / Blend / Noise / Texture）

| 通道 | 值类型 | 说明 |
|------|--------|------|
| `blurX`, `blurY` | float | 模糊半径（BlurFilter） |
| `offsetX`, `offsetY` | float | 阴影偏移（DropShadowFilter, InnerShadowFilter） |
| `blurX`, `blurY` | float | 阴影模糊（DropShadowFilter, InnerShadowFilter） |
| `color` | color | 阴影/混合颜色（DropShadowFilter, InnerShadowFilter, BlendFilter） |
| `shadowOnly` | boolean | 仅显示阴影（DropShadowFilter, InnerShadowFilter） |
| `sizeX`, `sizeY` | float | 纹理单元尺寸（TextureFilter） |
| `radius` | float | 纹理位移半径（TextureFilter） |

