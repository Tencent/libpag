# PAGX Specification

## 1. Introduction

**PAGX** (Portable Animated Graphics XML) is an XML-based markup language for describing animated vector graphics. It provides a unified and powerful representation of vector graphics and animations, designed to be the vector animation interchange standard across all major tools and runtimes.

### 1.1 Design Goals

- **Readable**: Uses a plain-text XML format that is easy to read and edit, with native support for version control and diffing, facilitating debugging as well as AI understanding and generation.

- **Comprehensive**: Fully covers vector graphics, raster images, rich text, filter effects, blending modes, masking, and related capabilities, meeting the requirements for complex animated graphics.

- **Expressive**: Defines a compact yet expressive unified structure that optimizes the description of both static vector content and animations, while reserving extensibility for future interaction and scripting.

- **Interoperable**: Can serve as a common interchange format for design tools such as After Effects, Figma, and Tencent Design, enabling seamless asset exchange across platforms.

- **Deployable**: Design assets can be exported and deployed to production environments with a single action, achieving high compression ratios and excellent runtime performance after conversion to the binary PAG format.

### 1.2 File Structure

PAGX is a plain XML file (`.pagx`) that can reference external resource files (images, videos, audio, fonts, etc.) or embed resources via data URIs. A document and its images can also be packaged as a ZIP archive (see 2.12). PAGX and binary PAG formats are bidirectionally convertible: convert to PAG for optimized loading performance during publishing; use PAGX format for reading and editing during development and review.

### 1.3 Document Organization

This specification is organized in the following order:

- **Basic Data Types**: Defines the fundamental data formats used throughout the document
- **Document Structure**: Describes the overall organization of a PAGX document
- **Auto Layout**: Defines layout size, container layout, and constraint positioning mechanisms
- **Layer System**: Defines layers and their related features (styles, filters, masks)
- **VectorElement System**: Defines vector elements within layers and their processing model
- **Import Directives**: Defines import directives for embedding external content (inline `<svg>` elements and the `import` attribute on Layer)

**Appendices** (for quick reference):

- **Appendix A**: Node hierarchy and containment relationships
- **Appendix B**: Enumeration type reference
- **Appendix C**: Common usage examples

---

## 2. Basic Data Types

This section defines the basic data types and naming conventions used in PAGX documents.

### 2.1 Naming Conventions

| Category | Convention | Examples |
|----------|------------|----------|
| Element names | PascalCase, no abbreviations | `Group`, `Rectangle`, `Fill` |
| Attribute names | camelCase, kept short | `antiAlias`, `blendMode`, `fontSize` |
| Default unit | Pixels (no notation required) | `width="100"` |
| Angle unit | Degrees | `rotation="45"` |

### 2.2 Attribute Table Conventions

This specification uses the "Default" column in attribute tables to describe whether an attribute is required:

| Default Format | Meaning |
|----------------|---------|
| `(required)` | Attribute must be specified; no default value |
| Specific value (e.g., `0`, `true`, `normal`) | Attribute is optional; uses this default when not specified |
| `-` | Attribute is optional; has no effect when not specified |

### 2.3 Common Attributes

The following attributes are available on any element and are not repeated in individual node attribute tables:

| Attribute | Type | Description |
|-----------|------|-------------|
| `id` | string | Unique identifier used for reference by other elements (e.g., masks, color sources). Must be unique within the document and cannot be empty or contain whitespace |
| `data-*` | string | Custom data attributes for storing application-specific private data. `*` can be replaced with any name (e.g., `data-name`, `data-layer-id`); ignored at runtime |

**Custom Attribute Guidelines**:

- Attribute names must begin with `data-` followed by at least one character
- Attribute names may only contain lowercase letters, numbers, and hyphens (`-`), and cannot end with a hyphen
- Attribute values are arbitrary strings interpreted by the creating application
- These attributes are not processed at runtime; used only for passing metadata between tools or storing debug information

**Example**:

```xml
<Layer data-name="Background Layer" data-figma-id="12:34" data-exported-by="PAGExporter">
    <Rectangle width="100" height="100"/>
    <Fill color="#FF0000"/>
</Layer>
```

### 2.4 Basic Value Types

| Type | Description | Examples |
|------|-------------|----------|
| `float` | Floating-point number | `1.5`, `-0.5`, `100` |
| `int` | Integer | `400`, `0`, `-1` |
| `bool` | Boolean | `true`, `false` |
| `string` | String | `"Arial"`, `"myLayer"` |
| `enum` | Enumeration value | `normal`, `multiply` |
| `idref` | ID reference | `@gradientId`, `@maskLayer` |
| `Dimension` | A non-negative floating-point number in pixels, or the same number followed by `%` to denote a percentage of the parent container's corresponding axis (inside padding). | `100`, `0.5`, `50%`, `100%` |

### 2.5 Point

A point is represented by two comma-separated floating-point numbers:

```
"x,y"
```

**Examples**: `"100,200"`, `"0.5,0.5"`, `"-50,100"`

### 2.6 Rect

A rectangle is represented by four comma-separated floating-point numbers:

```
"x,y,width,height"
```

**Examples**: `"0,0,100,100"`, `"10,20,200,150"`

### 2.7 Transform Matrix

#### 2D Transform Matrix

2D transforms use 6 comma-separated floating-point numbers corresponding to a standard 2D affine transformation matrix:

```
"a,b,c,d,tx,ty"
```

Matrix form:
```
| a  c  tx |
| b  d  ty |
| 0  0  1  |
```

**Identity matrix**: `"1,0,0,1,0,0"`

#### 3D Transform Matrix

3D transforms use 16 comma-separated floating-point numbers in column-major order:

```
"m00,m10,m20,m30,m01,m11,m21,m31,m02,m12,m22,m32,m03,m13,m23,m33"
```

### 2.8 Color

PAGX supports two color formats:

#### HEX Format (Hexadecimal)

HEX format represents colors in the sRGB color space using a `#` prefix with hexadecimal values:

| Format | Example | Description |
|--------|---------|-------------|
| `#RGB` | `#F00` | 3-digit shorthand; each digit expands to two (equivalent to `#FF0000`) |
| `#RRGGBB` | `#FF0000` | 6-digit standard format, opaque |
| `#RRGGBBAA` | `#FF000080` | 8-digit with alpha at the end (consistent with CSS) |

#### Floating-Point Format

Floating-point format uses `colorspace(r, g, b)` or `colorspace(r, g, b, a)` to represent colors, supporting both sRGB and Display P3 color spaces:

| Color Space | Format | Example | Description |
|-------------|--------|---------|-------------|
| sRGB | `srgb(r, g, b)` | `srgb(1.0, 0.5, 0.2)` | sRGB color space, components 0.0~1.0 |
| sRGB | `srgb(r, g, b, a)` | `srgb(1.0, 0.5, 0.2, 0.8)` | With alpha |
| Display P3 | `p3(r, g, b)` | `p3(1.0, 0.5, 0.2)` | Display P3 wide color gamut |
| Display P3 | `p3(r, g, b, a)` | `p3(1.0, 0.5, 0.2, 0.8)` | With alpha |

**Notes**:
- Color space identifiers (`srgb` or `p3`) and parentheses **cannot be omitted**
- Wide color gamut (Display P3) component values may exceed the [0, 1] range to represent colors outside the sRGB gamut
- sRGB floating-point format and HEX format represent the same color space; use whichever best suits your needs

#### Color Source Reference

Use `@resourceId` to reference color sources (gradients, patterns, etc.) defined in Resources.

### 2.9 Blend Mode

Blend modes define how source color (S) combines with destination color (D).

| Value | Formula | Description |
|-------|---------|-------------|
| `normal` | S | Normal (overwrite) |
| `multiply` | S × D | Multiply |
| `screen` | 1 - (1-S)(1-D) | Screen |
| `overlay` | multiply/screen combination | Overlay |
| `darken` | min(S, D) | Darken |
| `lighten` | max(S, D) | Lighten |
| `colorDodge` | D / (1-S) | Color Dodge |
| `colorBurn` | 1 - (1-D)/S | Color Burn |
| `hardLight` | multiply/screen reversed combination | Hard Light |
| `softLight` | Soft version of overlay | Soft Light |
| `difference` | \|S - D\| | Difference |
| `exclusion` | S + D - 2SD | Exclusion |
| `hue` | D's saturation and luminosity + S's hue | Hue |
| `saturation` | D's hue and luminosity + S's saturation | Saturation |
| `color` | D's luminosity + S's hue and saturation | Color |
| `luminosity` | S's luminosity + D's hue and saturation | Luminosity |
| `plusLighter` | S + D | Plus Lighter (toward white) |
| `plusDarker` | S + D - 1 | Plus Darker (toward black) |

### 2.10 Path Data Syntax

Path data uses SVG path syntax, consisting of a series of commands and coordinates.

**Path Commands**:

| Command | Parameters | Description |
|---------|------------|-------------|
| M/m | x y | Move to (absolute/relative) |
| L/l | x y | Line to |
| H/h | x | Horizontal line to |
| V/v | y | Vertical line to |
| C/c | x1 y1 x2 y2 x y | Cubic Bézier curve |
| S/s | x2 y2 x y | Smooth cubic Bézier |
| Q/q | x1 y1 x y | Quadratic Bézier curve |
| T/t | x y | Smooth quadratic Bézier |
| A/a | rx ry rotation large-arc sweep x y | Elliptical arc |
| Z/z | - | Close path |

### 2.11 External Resource Reference

External resources are referenced via relative paths or data URIs, applicable to images, videos, audio, fonts, and other files.

```xml
<!-- Relative path reference -->
<Image source="photo.png"/>
<Image source="assets/icons/logo.png"/>

        <!-- Data URI embedding -->
<Image source="data:image/png;base64,iVBORw0KGgo..."/>
```

**Path Resolution Rules**:

- **Relative paths**: Resolved relative to the directory containing the PAGX file; supports `../` to reference parent directories
- **Data URIs**: Begin with `data:`, format is `data:<mediatype>;base64,<data>`; only base64 encoding is supported
- Path separators must use `/` (forward slash); `\` (backslash) is not supported

### 2.12 PAGX Archive

A PAGX archive is a ZIP produced by `PAGXExporter::ToData()`. It packages one document together
with the image payloads embedded in it. The XML inside is exactly what `PAGXExporter::ToXML()`
returns, so an archive introduces no new document semantics.

**Layout**:

| Entry | Required | Description |
|---|---|---|
| `document.pagx` | yes | The root document, stored at the archive root |
| `images/<name>.<ext>` | no | An image payload referenced from `document.pagx` |

**Rules**:

- `document.pagx` is the entry a reader opens; no other entry contains a document.
- Every other entry lives under `images/`, and its path is exactly the value the document uses in
  `source` or `image`, so a reader resolves it with the same relative-path rules as a directory.
- Entry paths never contain an absolute path, a `..` segment or a backslash. Entry names are
  compared case-insensitively, so an archive extracts correctly on case-insensitive filesystems.
- The extension follows the sniffed payload format (`png`, `jpeg`, `webp`, `gif`, `avif`,
  `heic`, `svg`); bytes whose format cannot be identified use `bin` rather than claiming a
  format they are not.
- An archive is not guaranteed to be self-contained: a local file path, a `hash:` reference or a
  remote URL is kept verbatim in the XML. `PAGXExporter::ToData()` reports such references one by
  one through `warnings`, while `errorMsg` only reports a failed export.

---

## 3. Document Structure

This section defines the overall structure of a PAGX document.

### 3.1 Coordinate System

PAGX uses a standard 2D Cartesian coordinate system:

- **Origin**: Located at the top-left corner of the canvas
- **X-axis**: Positive direction points right
- **Y-axis**: Positive direction points down
- **Angles**: Clockwise direction is positive (0° points toward the positive X-axis)
- **Units**: All length values default to pixels; angle values default to degrees

### 3.2 Root Element (pagx)

`<pagx>` is the root element of a PAGX document, defining the canvas dimensions and directly containing the layer list.

> [Sample](samples/document_structure.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `width` | float | (required) | Canvas width |
| `height` | float | (required) | Canvas height |
| `viewModel` | idref | — | ViewModel reference `"@id"` |
| `targetLayer` | idref | — | Default static output target Layer reference `"@id"`; must be paired with `outputBounds` |
| `outputBounds` | rect | — | Default static output window `x,y,width,height` in document-root coordinates; must be paired with `targetLayer` |

**Canvas Clipping**: For whole-canvas rendering, the canvas defined by `width` and `height` acts as the rendering boundary. Any content extending beyond the canvas area is clipped and not rendered.

**Layer Rendering Order**: Layers are rendered sequentially in document order; layers earlier in the document render first (below); later layers render last (above).

**Default Static Output View**: `targetLayer` and `outputBounds` together declare a static snapshot of one Layer as the document's default output. `width` and `height` remain the layout canvas; the output surface is the `outputBounds` rectangle, which may have a negative origin. `outputBounds` follows the schema's `RectType` lexical form: four decimal numbers separated by commas, with no exponent, leading `+`, or whitespace. Consumers that support the view render only the target Layer: its ancestors and earlier siblings supply coordinate context and backdrop pixels for backdrop-dependent styles (for example Glass and BackgroundBlur) but are not delivered as output, and later siblings are excluded. A target Layer inside a Composition resource is not addressable. Both attributes must be present; specifying only one is an error. The target must be a unique Layer reachable through the document's top-level layer tree. This round supports static snapshots only: documents that combine the target view with animations, state machines, or data binds are rejected. Consumers that do not support the view must reject the document explicitly instead of rendering the whole canvas.

The target's output is not clipped by its ancestors or by the root canvas bounds. Content outside the layout canvas can therefore appear within `outputBounds`. The target's own transform, opacity, visibility, mask, and clipping remain in effect, including `scrollRect` and the clip produced by `clipToBounds`; the output window does not replace these target-level properties.

### 3.3 Resources

`<Resources>` defines reusable resources including images, path data, color sources, and compositions. Resources are identified by the `id` attribute and referenced elsewhere in the document using the `@id` syntax.

**Element Position**: The Resources element may be placed anywhere within the root element; there are no restrictions on its position. Parsers must support forward references—elements that reference resources or layers defined later in the document.

> [Sample](samples/resources.pagx)

#### 3.3.1 Image

Image resources define bitmap data for use throughout the document.

```xml
<Image source="photo.png"/>
<Image source="data:image/png;base64,..."/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `source` | string | (required) | File path or data URI |

**Supported Formats**: PNG, JPEG, WebP, GIF

#### 3.3.2 PathData

PathData defines reusable path data for reference by Path elements and TextPath modifiers.

```xml
<PathData id="curvePath" data="M 0 0 C 50 0 50 100 100 100"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `data` | string | (required) | SVG path data |

#### 3.3.3 Color Sources

Color sources define colors that can be used for fills and strokes, supporting two usage patterns:

1. **Shared Definition**: Pre-defined in `<Resources>` and referenced via `@id`. Suitable for color sources **referenced in multiple places**.
2. **Inline Definition**: Nested directly within `<Fill>` or `<Stroke>` elements. Suitable for color sources **used only once**, providing a more concise syntax.

##### SolidColor

```xml
<SolidColor color="#FF0000"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `color` | Color | (required) | Color value |

##### LinearGradient

Linear gradients interpolate along the direction from start point to end point.

> [Sample](samples/linear_gradient.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `startPoint` | Point | `0,0` | Start point |
| `endPoint` | Point | `1,0` | End point |
| `matrix` | Matrix | identity matrix | Transform applied in the selected coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |
| `fitsToGeometry` | boolean | true | Coordinate space for the gradient. When `true`, the geometry's normalized 0-1 bounding box. When `false`, the parent container's (Layer or Group) coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |

**Calculation**: For a point P, its color is determined by the projection position of P onto the line connecting start and end points.

##### RadialGradient

Radial gradients radiate outward from the center.

> [Sample](samples/radial_gradient.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `center` | Point | `0.5,0.5` | Center point |
| `radius` | float | `0.5` | Gradient radius |
| `matrix` | Matrix | identity matrix | Transform applied in the selected coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |
| `fitsToGeometry` | boolean | true | Coordinate space for the gradient. When `true`, the geometry's normalized 0-1 bounding box. When `false`, the parent container's (Layer or Group) coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |

**Calculation**: For a point P, its color is determined by `distance(P, center) / radius`.

##### ConicGradient

Conic gradients (also known as sweep gradients) interpolate along the circumference.

> [Sample](samples/conic_gradient.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `center` | Point | `0.5,0.5` | Center point |
| `startAngle` | float | 0 | Start angle |
| `endAngle` | float | 360 | End angle |
| `matrix` | Matrix | identity matrix | Transform applied in the selected coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |
| `fitsToGeometry` | boolean | true | Coordinate space for the gradient. When `true`, the geometry's normalized 0-1 bounding box. When `false`, the parent container's (Layer or Group) coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |

**Calculation**: For a point P, its color is determined by the ratio of `atan2(P.y - center.y, P.x - center.x)` within the `[startAngle, endAngle]` range.

**Angle convention**: Follows the global coordinate system convention (see §3.1): 0° points to the **right** (positive X-axis), and angles increase **clockwise**. This differs from CSS `conic-gradient` where 0° points to the top. Common reference angles:

| Angle | Direction |
|-------|-----------|
| 0°    | Right (3 o'clock) |
| 90°   | Down (6 o'clock) |
| 180°  | Left (9 o'clock) |
| 270°  | Up (12 o'clock) |

##### DiamondGradient

Diamond gradients radiate from the center toward the four corners.

> [Sample](samples/diamond_gradient.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `center` | Point | `0.5,0.5` | Center point |
| `radius` | float | `0.5` | Gradient radius |
| `matrix` | Matrix | identity matrix | Transform applied in the selected coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |
| `fitsToGeometry` | boolean | true | Coordinate space for the gradient. When `true`, the geometry's normalized 0-1 bounding box. When `false`, the parent container's (Layer or Group) coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |

**Calculation**: For a point P, its color is determined by the Chebyshev distance `max(|P.x - center.x|, |P.y - center.y|) / radius`.

##### ColorStop

```xml
<ColorStop offset="0.5" color="#FF0000"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `offset` | float | (required) | Position 0.0~1.0 |
| `color` | Color | (required) | Stop color |

**Common Gradient Rules**:

- **Stop Interpolation**: Linear interpolation between adjacent color stops
- **Stop Boundaries**:
    - Stops with `offset < 0` are treated as `offset = 0`
    - Stops with `offset > 1` are treated as `offset = 1`
    - If there is no stop at `offset = 0`, the first stop's color is used to fill
    - If there is no stop at `offset = 1`, the last stop's color is used to fill

##### ImagePattern

Image patterns use an image as a color source.

```xml
<ImagePattern image="@img1" tileModeX="repeat" tileModeY="repeat"/>
<ImagePattern image="avatar.png" tileModeX="repeat" tileModeY="repeat"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `image` | string | (required) | Image source: `@id` resource reference, file path, or data URI |
| `tileModeX` | TileMode | decal | X-direction tile mode |
| `tileModeY` | TileMode | decal | Y-direction tile mode |
| `filterMode` | FilterMode | linear | Texture filter mode |
| `mipmapMode` | MipmapMode | linear | Mipmap mode |
| `matrix` | Matrix | identity matrix | Transform matrix applied in the image's local coordinate space. See [Color Source Coordinate System](#color-source-coordinate-system) |
| `scaleMode` | ScaleMode | letterBox | Rule used to fit the transformed image into each geometry's bounding box. When `none`, the image is placed in the parent container's (Layer or Group) coordinate space without per-geometry fitting. See [Color Source Coordinate System](#color-source-coordinate-system) |

**TileMode**: `clamp`, `repeat`, `mirror`, `decal`

**FilterMode**: `nearest`, `linear`

**MipmapMode**: `none`, `nearest`, `linear`

**ScaleMode**: `none`, `stretch`, `letterBox`, `zoom`

**Complete Example**: Demonstrates ImagePattern fill with different tile modes

> [Sample](samples/image_pattern.pagx)

##### Color Source Coordinate System

Except for solid colors, every color source (gradient or image pattern) interprets its geometric parameters in one of two coordinate spaces:

- **Gradient**: `fitsToGeometry` (default `true`).
- **ImagePattern**: `scaleMode` (default `letterBox`); any value other than `none` selects per-geometry fitting, `scaleMode="none"` selects the absolute mode.

**Relative mode (default — per-geometry fit)**:

Gradient parameters (`startPoint`, `endPoint`, `center`, `radius`, etc.) live in a `(0, 0)`-`(1, 1)` space mapped to **each geometry's own bounding box**; ImagePattern images are fitted into each geometry's bounding box according to `scaleMode`. The fill auto-resizes with the geometry, so multiple geometries of different sizes sharing the same color source each get their own properly-fitted fill.

**Absolute mode (opt-in — `fitsToGeometry="false"` / `scaleMode="none"`)**:

Parameters live in **the parent container's (Layer or Group) coordinate space**, with its origin at `(0, 0)`. Multiple geometries inside the same container share one continuous fill; resizing a geometry no longer rescales its fill, but a transform on the parent container moves both together.

The `matrix` attribute composes on top of the above:

- **Gradient**: applied in the selected coordinate space, affecting all gradient parameters uniformly.
- **ImagePattern**: applied in the image's local coordinate space (the original image rect with the origin at its top-left), before the image is placed into the geometry according to `scaleMode`.

**Example**: A linear gradient drawn in absolute mode across a 300×300 rectangle inside a Layer:

> [Sample](samples/color_source_coordinates.pagx)

- `fitsToGeometry="false"` + `scale(2, 2)` on the parent Layer: the rectangle becomes 600×600 and the gradient scales with it.
- `fitsToGeometry="false"` + Rectangle resized to 600×600 directly: the rectangle grows but the gradient stays anchored to the Layer, covering only the top-left quarter.
- Default `fitsToGeometry="true"`: the gradient always re-fits to the rectangle's current bounding box.

#### 3.3.4 Composition

Compositions are used for content reuse (similar to After Effects pre-comps).

> [Sample](samples/composition.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `width` | float | (required) | Composition width |
| `height` | float | (required) | Composition height |
| `viewModel` | idref | — | ViewModel reference `"@id"` |

**Child Elements**:

| Element | Category | Description |
|---------|----------|-------------|
| `<Animations>` | animations | Container wrapping `<Animation>` (keyframe timelines) and `<StateMachine>` (state machines) that drive properties on layers within this Composition |
| `<DataBind>` | dataBinds | Bindings connecting ViewModel properties to render node channels |

#### 3.3.5 Font

Font defines embedded font resources containing subsetted glyph data (vector outlines or bitmaps). Embedding glyph data makes PAGX files fully self-contained, ensuring consistent rendering across platforms.

```xml
<!-- Embedded vector font -->
<Font id="myFont" unitsPerEm="1000">
  <Glyph advance="600" path="M 50 0 L 300 700 L 550 0 Z"/>
  <Glyph advance="550" path="M 100 0 L 100 700 L 400 700 C 550 700 550 400 400 400 Z"/>
</Font>

<!-- Embedded bitmap font (Emoji) -->
<Font id="emojiFont" unitsPerEm="136">
  <Glyph advance="136" image="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAUA..."/>
  <Glyph advance="136" image="emoji/heart.png" offset="0,-5"/>
</Font>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `unitsPerEm` | int | 1000 | Font design space units. Rendering scale = `fontSize / unitsPerEm` |
| `file` | string | — | External font file path. When set, the Font node references an external TTF/OTF file. Relative paths resolve against the PAGX file's directory. `pagx embed` discovers Font nodes with `file`, loads the fonts, and registers them for text shaping. After embed, `file` is preserved for source traceability while embedded glyph data lives in separate Font nodes. |

**Consistency Constraint**: All Glyphs within the same Font must be of the same type—either all `path` or all `image`. Mixing is not allowed.

**GlyphID Rules**:
- **GlyphID starts from 1**: Glyph list index + 1 = GlyphID
- **GlyphID 0 is reserved**: Represents a missing glyph; not rendered

##### Glyph

Glyph defines rendering data for a single glyph. Either `path` or `image` must be specified (but not both).

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `advance` | float | (required) | Horizontal advance width in design space coordinates (unitsPerEm units) |
| `path` | string | - | SVG path data (vector outline) |
| `image` | string | - | Image data (base64 data URI) or external file path |
| `offset` | Point | 0,0 | Glyph offset in design space coordinates (typically used for bitmap glyphs) |

**Glyph Types**:
- **Vector glyph**: Specifies the `path` attribute using SVG path syntax to describe the outline
- **Bitmap glyph**: Specifies the `image` attribute for colored glyphs like emoji; position can be adjusted with `offset`

**Coordinate System**: Glyph paths and offsets use design space coordinates. During rendering, the scale factor is calculated from GlyphRun's `fontSize` and Font's `unitsPerEm`: `scale = fontSize / unitsPerEm`.

### 3.4 Document Hierarchy

PAGX documents organize content in a hierarchical structure:

```
<pagx>                          ← Root element (canvas dimensions)
├── <Layer>*                    ← Content and child layers (recursive)
│   ├── VectorElements          ← Geometry, modifiers, painters, Group, TextBox
│   ├── LayerStyles / Filters   ← Visual effects
│   └── <Layer>*                ← Child layers
└── <Resources>                 ← Optional reusable definitions
    ├── Image, PathData, Font   ← Asset resources
    ├── Color sources           ← Gradients, SolidColor, ImagePattern
    └── <Composition>           ← Reusable layer subtrees
```

For detailed node categories and containment rules, see Appendix A.

---

## 4. Auto Layout

Auto layout enables elements to declare layout intent, and the engine automatically calculates coordinates and sizes. Layout operates at two levels: **container layout** arranges child Layers in rows or columns, and **constraint positioning** positions elements relative to their container's edges or center. They can be used separately or combined. All layout calculations are performed once during parsing; layout attributes are then discarded, and only the computed results remain at runtime.

### 4.1 Layout Size

The `width`/`height` attributes declare a container's layout size — the shared foundation for both layout mechanisms. Container layout uses it to determine available space for child Layers; constraint positioning uses it as the reference frame. Both Layer and Group can have layout sizes.

For child Layers, container layout and constraint positioning are **mutually exclusive** — a child participating in container layout is sized by the container; a child outside the flow (`includeInLayout="false"`) or without container layout is sized by constraints:

**In container layout** (child participates in `layout="horizontal"/"vertical"`):
- Main axis: explicit `width`/`height` → fixed (flex ignored); no explicit size with `flex=0` (default) → content-measured; no explicit size with `flex>0` → proportional share of remaining space by flex weight
- Cross axis: `alignment="stretch"` fills children without explicit cross-axis size (children with explicit cross-axis size keep it)

**With constraint positioning** (no container layout or `includeInLayout="false"`):
1. **Opposite-pair constraints** (`left`+`right` or `top`+`bottom`) derive size from parent container (e.g., `width = parent.width - left - right`), **always overriding** explicit size
2. **Explicit `width`/`height`** (including percentage values): Directly setting `width`/`height` attributes. Percentage values (e.g., `50%`) derive size from the parent container's layout size **inside padding** (e.g., `width = (parent.width - parent.padding.left - parent.padding.right) × 0.5`). If the parent's corresponding axis is still being resolved (pass 1 of a content-measured parent), percentage values cannot be resolved yet and the child falls back to its preferred size for that axis.
3. **Content measurement**: When none of the above are set, the engine automatically computes size from content bounds — the container grows to fit its content.

   For Group and Layer, the measured size spans from the local origin (0,0) to the bottom-right extent of all internal elements' content bounds (including constraint-contributed margins), ensuring the measurement result is independent of how elements are positioned inside. For Text, the measured size is the line-box bounds (advance width sum × font metrics line height).

   This content-driven sizing enables patterns like auto-width buttons (a Layer with `layout="horizontal"` + `padding` wrapping a Text element — the Layer automatically sizes to fit the text content plus padding).

These sources ensure that containers nearly always have a size available during layout calculations. Explicitly setting `width`/`height` is only necessary when a specific design size (different from the natural content size) is needed.

Layout size itself has no direct rendering effect; it only passes size information downward for constraint positioning of child elements. Layout size and constraint calculations are performed in the element's local coordinate system. Transforms (`matrix`/`matrix3D`/`z` and the rotation/scale/skew/perspective components) are applied on top of the computed layout results — they do not participate in layout calculations and do not affect sibling or parent node positions. A Layer's authored `x`/`y` are also part of its local transform: when constraint or container layout generates a position for the Layer, that position is applied outside the local transform (`T(layoutPosition) * local`), so the authored `x`/`y` add to it instead of being replaced (see §5.2 Transform Attribute Priority).

### 4.2 Container Layout

Setting the `layout` attribute to `horizontal` or `vertical` on a parent Layer causes all child Layers to arrange automatically along the specified axis. Semantically, this is a subset of CSS Flexbox.

```xml
<!-- Three equal-width cards arranged horizontally -->
<Layer width="920" height="200" layout="horizontal" gap="14" padding="20">
  <Layer flex="1"><!-- Card A --></Layer>
  <Layer flex="1"><!-- Card B --></Layer>
  <Layer flex="1"><!-- Card C --></Layer>
</Layer>
```

All three child Layers have no `width` set and `flex="1"`, equally sharing available width: `(920 - 40 - 28) / 3 = 284`.

#### Attributes

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `layout` | LayoutMode | none | Container layout mode for child layer arrangement |
| `gap` | float | 0 | Spacing between adjacent child Layers along the main axis |
| `wrap` | bool | false | Whether child Layers wrap onto additional lines when they do not fit on the current line. Only takes effect with `layout="horizontal"` (wraps downward) or `layout="vertical"` (wraps into columns to the right). Static layout input: not animatable and not data-bindable |
| `lineArrangement` | `start` / `spaceBetween` | `start` | Cross-axis distribution of wrapped lines or columns. `start` uses the effective line gap. `spaceBetween` distributes remaining space between adjacent lines. Only applies to wrapping layouts. Static, neither animatable nor data-bindable |
| `lineGap` | float (non-negative) | - (follows `max(0, gap)`) | Cross-axis spacing between adjacent lines or columns when `lineArrangement="start"`. Omitting it follows `max(0, gap)` dynamically; an explicit finite non-negative value (including `0` and a value equal to `gap`) is fixed and is preserved even when `wrap` is false. Counted once between adjacent lines only (never for an empty flow or after the last line). Static layout input: not animatable and not data-bindable |
| `flex` | float | 0 | Flex weight for main-axis sizing. When a child has no explicit main-axis size: `flex=0` (default) uses content-measured size; `flex>0` takes a proportional share of remaining space by weight. Ignored when explicit `width`/`height` is set on the main axis |
| `padding` | float or "t,r,b,l" | 0 | Insets the layout content area and the constraint reference frame for all contents (VectorElements and child Layers). Supports single value (uniform), two values (vertical,horizontal), four values (top,right,bottom,left), consistent with CSS shorthand |
| `alignment` | Alignment | stretch | Cross-axis alignment |
| `arrangement` | Arrangement | start | Main-axis arrangement |
| `includeInLayout` | bool | true | Whether to participate in parent container layout; set to false to leave the layout flow |

**LayoutMode**:

| Value | Description |
|-------|-------------|
| `none` | No container layout; child layers use constraint attributes (`left`/`top`) (default) |
| `horizontal` | Main axis horizontal, cross axis vertical |
| `vertical` | Main axis vertical, cross axis horizontal |

**Alignment (Cross-Axis)**:

| Value | Description |
|-------|-------------|
| `start` | Align to cross-axis start edge |
| `center` | Center along cross-axis |
| `end` | Align to cross-axis end edge |
| `stretch` | Stretch to fill cross-axis available space, i.e. container cross-axis size minus padding (only affects child Layers without explicit cross-axis size) |

**Arrangement (Main-Axis)**:

| Value | Description |
|-------|-------------|
| `start` | Arrange from main-axis start |
| `center` | Center along main-axis |
| `end` | Arrange from main-axis end |
| `spaceBetween` | Distribute evenly between children, flush with edges |
| `spaceEvenly` | Distribute with equal space around all children, including edges |
| `spaceAround` | Distribute with equal space on each side of children, half-size at edges |

When `arrangement` is `spaceBetween`, `spaceEvenly`, or `spaceAround`, `gap` still reduces the space available for flex children, but the actual inter-child spacing is computed solely by the arrangement formula — `gap` is replaced, not added. Combining both can produce unintuitive results; prefer using only one.

#### Child Element Sizing

Child Layer main-axis sizing has three states:

- **Fixed size**: `width`/`height` set on the main axis; does not change with parent container. The `flex` attribute is ignored.
- **Content-measured size**: No explicit main-axis `width`/`height` and `flex=0` (default). Size is determined by the child's own content bounds.
- **Flex size**: No explicit main-axis `width`/`height` and `flex>0`. When the parent has a determined main-axis size, remaining space (after fixed and content-measured children and gaps) is distributed proportionally among flex children by their `flex` weight. When the parent's main-axis size is determined by content measurement, each flex child's main-axis size falls back to its own content bounds, and the parent shrinks to fit all children's content.

Cross-axis: Uses explicit `width`/`height` if set; when the parent has `alignment="stretch"`, child Layers without explicit cross-axis size stretch to fill cross-axis available space (container cross-axis size minus padding on both sides); otherwise determined by content bounds.

Content area is `width × height` minus `padding` on each side.

#### Background with Padding

Since `padding` insets the constraint reference frame for all contents, a background Rectangle with `width="100%" height="100%"` inside a padded Layer will only fill the inset area, not the full Layer bounds. When a background needs to fill the entire Layer, use a two-layer structure: the outer Layer holds the background, and the inner layer carries `padding`:

```xml
<Layer width="300" height="200">
  <Rectangle width="100%" height="100%" roundness="12"/>
  <Fill color="#FFF"/>
  <Layer width="100%" height="100%" layout="horizontal" gap="8" padding="16">
    <!-- content here -->
  </Layer>
</Layer>
```

Choose the inner container type based on need: use `Layer` when container layout (`layout`, `gap`, `alignment`, `arrangement`) is required; use `Group` for a lighter-weight container that only needs `padding` to inset VectorElements.

For content-measured containers (no explicit `width`/`height`), padding is added to the measured size, so a Group wrapping a 100×50 Rectangle with `padding="20"` measures as 140×90.

`gap`, `alignment`, `arrangement`, `wrap`, `lineGap`, and `lineArrangement` still require `layout` to take effect.

When `wrap` is `true` on a `horizontal` or `vertical` container, participating child Layers (`includeInLayout="true"`; `visible="false"` children still occupy space) are partitioned into lines by a single linear scan over the available main-axis length inside `padding` (clamped to non-negative). When the main axis has a real constraint (authored fixed size or a target size allocated by the parent), that inner main length is the line-breaking limit; when the main axis is content-sized (HUG) without an external main constraint, its provisional preferred size is not used as a limit and items stay on a single line until the parent allocates a main size. A non-empty line wraps before an item only when `sum of item main sizes + sum of existing gaps + itemMainSize > line limit`: an exact fit stays on the line, the first item of a new line has no preceding `gap`, and an oversized item starts its own line (never creating an empty line). Line-breaking sums are accumulated in `double` in one fixed order and compared with a narrow tolerance sized to float representation error (never rounded to whole pixels and never a pixel-scale tolerance). Child `x`/`y` offsets, rotation, scale, and shadows do not affect line breaking. Fractional item sizes are preserved during line breaking; explicit percentage main sizes use `ceil` against the current inner main size, and positions are rounded with `round` at placement time.

Each line runs its own `arrangement` along the main axis and `alignment` along the cross axis, and by default the line group stacks from the cross-axis start (`padding` inset). `alignment="stretch"` stretches children without an explicit cross size to their own line's cross size. Cross-axis percentages resolve against a basis chosen by whether the container cross axis is definite: a fixed or parent-allocated cross size resolves percentages against the final inner cross size before line cross sizes and starts are computed; a HUG cross size resolves percentages once against a reference inner cross size (the larger of natural line cross sizes plus `lineGap` and the `contents` inner cross floor) without back-iteration, then re-derives line cross sizes and line starts from actual child cross sizes. Explicit and resolved percentage cross sizes contribute to line cross sizes, and the next line starts from the preceding line's updated cross size. A content-measured cross axis on a horizontal container is `padding` top+bottom plus the sum of line cross sizes plus `(lineCount - 1) × effectiveLineGap` (with zero `lineGap` term when there are no lines), preserving `contents` and `composition` measurement floors; vertical containers swap the axes. A fixed cross-axis size keeps its size, lines still stack by their actual cross sizes, and overflow follows the usual clipping rules. `wrap="false"` (default) leaves all single-line behavior unchanged, and an explicit `lineGap` without wrapping only preserves edit intent.

With `lineArrangement="spaceBetween"`, the authored `lineGap` is preserved but ignored in both measurement and placement. A content-sized cross axis uses the sum of the line heights plus padding, subject to the content floors. For N ≥ 2 lines the gap is `max(0, (inner cross size − sum of line heights) / (N − 1))`. The first line starts at the cross-axis inset. Empty and single-line flows receive no extra spacing. Vertical layouts use column widths and the inner width. Recompute the distribution when sizes or line membership change. Per-line `arrangement` and `alignment` remain independent.

Child Layers with `visible="false"` are not rendered but still participate in layout if `includeInLayout` is `true` (the default). To exclude an invisible child from the layout flow, set `includeInLayout="false"` explicitly.

#### Leaving the Layout Flow

When a Layer has container layout (`layout="horizontal"` or `"vertical"`), all child Layer positions are determined by the layout engine by default; a child's authored `x`/`y` are added on top of the position the layout engine assigns. Setting `includeInLayout="false"` on a child Layer removes it from the layout flow — it does not participate in arrangement, occupies no space, and does not affect container measurement, but remains visible and can use constraint attributes (`left`/`top`) for positioning. This is useful for placing decorations, backgrounds, or badges inside a layout container without affecting the arrangement of other children. Child Layers that have left the layout flow can always use constraint attributes (`left`/`right`/`top`/`bottom`/`centerX`/`centerY`), regardless of the parent container's `layout` mode.

```xml
<Layer width="400" height="300" layout="vertical" gap="12">
  <Layer><!-- Participates in layout --></Layer>
  <Layer><!-- Participates in layout --></Layer>
  <!-- Badge: leaves the layout flow, uses left/top constraint positioning -->
  <Layer left="370" top="10" includeInLayout="false">
    <Ellipse width="24" height="24"/>
    <Fill color="#EF4444"/>
  </Layer>
</Layer>
```

#### Examples

> [Sample](samples/container_layout.pagx)
>
> [Sample](samples/container_layout_include_in_layout.pagx)

### 4.3 Constraint Positioning

Constraint attributes allow content nodes to declare positional relationships with their container, and the engine automatically calculates coordinates. Constraint positioning is a fundamental capability available to all nodes — it is not a layout mode. Supported elements:

- **Layer contents**: Geometry elements (Rectangle, Ellipse, Polystar, Path), Text, TextBox, Group, and TextPath — constraint attributes always take effect
- **Child Layers**: When the parent Layer has no container layout (the default), or the child Layer has `includeInLayout="false"`

```xml
<!-- Rectangle fills container with 10px margins -->
<Layer width="400" height="200">
  <Rectangle left="10" right="10" top="10" bottom="10"/>
  <Fill color="#3B82F6"/>
</Layer>
```

#### Attributes

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `left` | float | - | Distance from left edge to container's left edge |
| `right` | float | - | Distance from right edge to container's right edge |
| `top` | float | - | Distance from top edge to container's top edge |
| `bottom` | float | - | Distance from bottom edge to container's bottom edge |
| `centerX` | float | - | Horizontal offset from container center (0 = horizontally centered) |
| `centerY` | float | - | Vertical offset from container center (0 = vertically centered) |
| `width` | Dimension | - | Layout width; supports pixels (e.g., `100`) or percentage (e.g., `50%`) relative to container |
| `height` | Dimension | - | Layout height; supports pixels (e.g., `100`) or percentage (e.g., `50%`) relative to container |

**Combination rules**: On each axis, only one of the following may be used: a single-edge constraint (`left`, `right`, or `centerX`), or an opposite-edge pair (`left` + `right`). The vertical axis follows the same pattern (`top` / `bottom` / `centerY`, or `top` + `bottom`). If multiple combinations are set on the same axis, the engine resolves conflicts in this priority order: `centerX` > `left`+`right` > `left` > `right` (same for vertical axis: `centerY` > `top`+`bottom` > `top` > `bottom`). Lower-priority constraints are silently ignored.

**Activation**: Constraint attributes reference the **immediate parent container** (Layer or Group)'s layout size, propagating level by level — each container resolves its own size first, then its children's constraints use that size as the reference frame. When the parent has `padding`, the reference frame is inset by the padding amount. Since the engine automatically measures container sizes (see §4.1), constraints can generally always take effect. Different constraints have different levels of dependence on container size: `left`/`top` used alone have positioning formulas that do not involve container size (e.g., `tx = left - bounds.x`) and work correctly in any situation; `right`/`bottom`/`centerX`/`centerY` and opposite-edge constraints need to reference container size to calculate position.

**Content Bounds**: "Edges" in constraints refer to the edges of an element's content bounds. The starting point differs by element type:

- **Frame-aligned nodes** (Rectangle, Ellipse, Polystar, TextBox, Group, Layer): content bounds are [0, width] × [0, height] in local coordinates — the logical frame. For Polystar, the frame is [0, outerRadius×2] × [0, outerRadius×2]. `left="0"` aligns the frame's left edge to the container.
- **Pixel-aligned nodes** (Path, Text, TextPath): content bounds are the actual rendered pixel boundary. `left="0"` shifts content so rendered pixels touch the container edge. For Text, content bounds are the line-box bounds (advance width sum × font metrics line height), providing stable measurement independent of specific glyph shapes.

Both ensure `left="0"` means "content aligns with container edge". For frame-aligned nodes this is the logical frame; for pixel-aligned nodes this is the rendered pixels.

#### The position Attribute

All content nodes have a `position` attribute representing the element's anchor point in the parent coordinate system. Constraint positioning results are written to `position`. Anchor locations differ by element:

| Element | Anchor Location | Description |
|---------|----------------|-------------|
| Rectangle, Ellipse | Geometric center | Defaults to `(size.width/2, size.height/2)`, placing the top-left corner at the origin |
| Polystar | Geometric center | Defaults to `(-bounds.x, -bounds.y)`, placing the top-left pixel at the origin |
| Path, TextPath | Coordinate origin | `position="0,0"` means path data coordinates are used directly |
| Text | Per `textAnchor` | `start`: baseline start; `center`: horizontal midpoint; `end`: end |
| Group, TextBox | Top-left corner | `position="0,0"` means content starts at origin |

#### Single-Edge and Center Constraints

Single-edge constraints position the element's corresponding edge at the specified distance from the container edge; center constraints position the element center at the container center plus an offset. Neither changes element size.

```
left=L:     tx = L - B.left
right=R:    tx = (W - R) - B.right
centerX=C:  tx = (W/2 + C) - B.centerX
```

Where `B` is the element's content bounds and `W`/`H` is the container's layout size. The vertical axis (`top`/`bottom`/`centerY`) follows the same calculation. `centerX="0"` centers horizontally; `centerX="20"` centers then offsets 20px right.

> [Sample](samples/constraint_single_edge_center.pagx)

#### Opposite-Edge Constraints and Percentage Dimensions

Both opposite-edge constraints and percentage dimensions derive a target size from the container:

- **Opposite-edge pair** (`left` + `right` or `top` + `bottom`): `target = container - L - R`
- **Percentage dimension** (`width="N%"` / `height="N%"`): `target = container_inner × N / 100`, where `container_inner` is the container's layout size on that axis minus `padding`

Different node types respond to a derived target differently:

| Element | Behavior | Description |
|---------|----------|-------------|
| Rectangle, Ellipse | Stretch shape | Modify `size` to fill the target area, changing rendered shape |
| TextBox | Stretch typesetting area | Modify `width` and `height` to fill the target area, changing text layout bounds |
| Group, Layer | Derive layout dimensions | Set layout width/height to the target; children re-layout against the new size, no effect on rendering. For child Layers, this overrides any explicit `width`/`height` |
| Polystar, Path, Text, TextPath | Scale to fit | Single-axis: scale to exactly fill that axis, other axis scales proportionally; both-axis: use the smaller scale factor (fit mode), center along the longer axis. Polystar uses its frame bounds (outerRadius×2 × outerRadius×2) for scaling calculations |

When both a percentage dimension and an opposite-edge pair are set on the same axis, the opposite-edge pair wins (see step 1 in §4.1). When only a percentage dimension is set on one axis, the other axis falls back to its preferred size unless a separate constraint sizes it.

**Stretch** (Rectangle, Ellipse, TextBox):

```
left=L, right=R:  new width = W - L - R
                  Rectangle/Ellipse: size.width = new width, position.x = L + width/2 (anchor at geometric center)
                  TextBox: width = new width, position.x = L (anchor at top-left)
```

The vertical axis follows the same pattern.

**Derive layout dimensions** (Group):

```
left=L, right=R:  position.x = L, width = W - L - R
```

The vertical axis follows the same pattern.

**Scale to fit** (Polystar, Path, Text, TextPath):

```
1. Compute scale factor (B = Content Bounds before scaling):

  Horizontal-only opposite-edge constraints (left=L, right=R):
    scale = (W - L - R) / B.width
    Element width exactly fills the target area; height scales proportionally.

  Vertical-only opposite-edge constraints (top=T, bottom=B_):
    scale = (H - T - B_) / B.height
    Element height exactly fills the target area; width scales proportionally.

  Both-axis opposite-edge constraints (left=L, right=R, top=T, bottom=B_):
    scale = min((W - L - R) / B.width, (H - T - B_) / B.height)
    Fit mode: use the smaller scale factor so the element does not exceed the target area on either axis.

2. Scale element: Path rewrites path data, Polystar rewrites parameters, Text rewrites fontSize

3. Position (B' = Content Bounds after scaling):

  Has left+right:
    tx = L + (W - L - R - B'.width) / 2 - B'.left
    Single-axis: B'.width equals W-L-R exactly, so centering offset is zero.
    Both-axis fit: if horizontal is the longer axis, produces a centering offset.

  Has top+bottom:
    ty = T + (H - T - B_ - B'.height) / 2 - B'.top
    Same logic as above.

  Axes without opposite-edge constraints follow normal single-edge or center constraint positioning.
```

**Stretch**:
> [Sample](samples/constraint_opposite_edge_stretch.pagx)

**TextBox and Group**:
> [Sample](samples/constraint_textbox_and_group.pagx)

**Scale to fit**:
> [Sample](samples/constraint_polystar_center.pagx)

#### Child Layer Constraint Positioning

Child Layer constraint attributes determine the child Layer's layout position. The position is applied outside the child's local transform (`T(layoutPosition) * local`), so the child's authored `x`/`y` add to it rather than being replaced. Activation conditions:

1. **Parent Layer has no container layout**: `layout` is `none` (default), or
2. **Child Layer leaves the layout flow**: `includeInLayout="false"`

```xml
<Layer width="400" height="300">
  <!-- Opposite-edge constraints derive width: width = 400 - 20 - 20 = 360 -->
  <Layer left="20" right="20" top="50">
    <!-- ... -->
  </Layer>
  <!-- Center positioning -->
  <Layer centerX="0" bottom="20" width="100" height="40">
    <!-- ... -->
  </Layer>
</Layer>
```

### 4.4 Animation Compatibility

Static layout settings (`layout`, `wrap`, `lineGap`, `lineArrangement`, `gap`, `padding`, `alignment`, `arrangement`, `flex`, `includeInLayout`, and constraint attributes `left`, `right`, `top`, `bottom`, `centerX`, `centerY`) are authoring inputs rather than per-frame visual channels. Layout is solved before the first render into layout positions and sizes, and the same shared solver is re-run per playback instance whenever `Layer.width` or `Layer.height` animation inputs change, without modifying the document's author fields or its static layout results.

Consequently, animations on static layout settings are not supported. Instead, animations apply visual changes on top of layout results. For example, `transform` and `alpha` can be keyframed and are applied on top of layout results without triggering relayout. `wrap`, `lineGap`, and `lineArrangement` cannot be driven by `<Channel>` keyframes or `<DataBind>`, and wrapping never introduces row nodes, layout keyframes, or baked sibling position tracks.

`Layer.width` and `Layer.height` are the two animation-driven layout inputs. An animation write changes only the playback instance's effective size for the authored axis; it never writes the document's author fields or static layout results. The effective size is mixed with the current effective value, non-finite samples are ignored, and the result is clamped to a non-negative number before the shared layout solver runs for that instance. All layout consumers (constraints, percentages, Flex, HUG, alignment, padding, wrap line breaking, `lineGap` and `lineArrangement`, text wrapping, derived clipping, hit testing, and bounds queries) resolve from the same solver pass. Only finite non-negative absolute authored dimensions are valid targets; percentage, HUG, and opposite-edge constrained axes are not directly driveable, though they may respond passively (including passive re-wrapping of a `wrap` container when a child's main-axis size changes its available space, and HUG cross-size updates of ancestor containers and their backgrounds). A document carrying animations cannot declare `targetLayer` / `outputBounds` (see §3).

After layout computation completes, the engine rounds all Layer positions (`x`, `y`) to the nearest integer pixel and ceils content-measured sizes to the next integer pixel, preventing blur from sub-pixel rendering and content clipping at constraint boundaries.

---

## 5. Layer System

Layers are the fundamental organizational units for PAGX content. Each Layer serves two roles: it is a **container** that holds VectorElements (geometry, modifiers, painters) and child Layers in a hierarchical structure, and it is the **application point** for visual effects — styles, filters, blend modes, and masks all operate at the Layer level. For layout mechanics (sizing, positioning, and arrangement of Layers), see §4.

### 5.1 Core Concepts

This section introduces the core concepts of the layer rendering pipeline. These concepts — layer content, layer contour, layer geometry, and layer background — form the foundation for understanding how layer styles, filters, and masks compute their effects.

#### Layer Rendering Pipeline

Painters (Fill, Stroke, etc.) bound to a layer are divided into background content and foreground content via the `placement` attribute, defaulting to background content. A single layer renders in the following order:

1. **Layer Styles (below)**: Render layer styles positioned below content (e.g., drop shadows)
2. **Background Content**: Render Fill and Stroke with `placement="background"`
3. **Child Layers**: Recursively render all child layers in document order
4. **Layer Styles (above)**: Render layer styles positioned above content (e.g., inner shadows)
5. **Foreground Content**: Render Fill and Stroke with `placement="foreground"` (drawn above child layers)
6. **Layer Filters**: Use the combined output of previous steps as input to the filter chain, applying all filters sequentially

#### Layer Content

**Layer content** refers to the complete rendering result of the layer's background content, child layers, and foreground content (steps 2, 3, and 5 in the rendering pipeline). It does not include layer styles or layer filters.

Layer styles compute their effects based on layer content. For example, when fill is placed in background content and stroke is placed in foreground content, the stroke renders above child layers, but drop shadows are still calculated based on the complete layer content including fill, child layers, and stroke.

#### Layer Contour

**Layer contour** is a binary (opaque or fully transparent) mask derived from the layer content. Compared to normal layer content, layer contour has these differences:

1. **Alpha=0 fills are included**: Geometry painted with completely transparent color is still included in the contour
2. **Solid color / gradient fills**: Original colors are replaced with opaque white
3. **Image fills**: Fully transparent pixels remain transparent; all other pixels become fully opaque

Note: Geometry elements without painters (standalone Rectangle, Ellipse, etc.) do not participate in contour.

The **subtree contour** of a layer applies the same construction to the layer and all of its descendants.

#### Layer Geometry

**Layer geometry** is the outline the layer itself covers: the outline of every shape the layer's own fills and strokes draw, including paints that are fully transparent, plus the outline of geometry that no painter draws. It differs from layer contour in two ways:

1. **Descendants never contribute.** Child layers belong to layer content and to the subtree contour, but not to the layer geometry.
2. **Unpainted geometry is included.** A standalone Rectangle or Ellipse that carries no fill or stroke contributes its outline, even though it adds nothing to the contour.

A layer that records no geometry has none to mask with; a style that needs one falls back as its own section describes (§5.3.5 for GlassStyle).

#### Layer Background

**Layer background** refers to the composited result of all rendered content below the current layer, including:
- Rendering results of all sibling layers below the current layer and their subtrees
- Layer styles already drawn below the current layer (excluding BackgroundBlurStyle itself)

Layer background is primarily used for:

- **Layer Styles**: Some layer styles require background as one of their input sources
- **Blend Modes**: Some blend modes require background information for correct rendering

**Background Pass-through**: The `passThroughBackground` attribute controls whether layer background passes through to child layers. When set to `false`, child layers' background-dependent styles cannot access the correct layer background. The following conditions automatically disable background pass-through:
- Layer uses a non-`normal` blend mode
- Layer has filters applied
- Layer uses 3D transforms or projection transforms

### 5.2 Layer

`<Layer>` is the basic container for content and child layers.

> [Sample](samples/layer.pagx)

#### Child Elements

Layer child elements are automatically categorized into five collections by type:

| Child Element Type | Category | Description |
|-------------------|----------|-------------|
| VectorElement | contents | Geometry elements, modifiers, painters (participate in accumulation processing) |
| LayerStyle | styles | DropShadowStyle, InnerShadowStyle, BackgroundBlurStyle, NoiseStyle, GlassStyle |
| LayerFilter | filters | BlurFilter, DropShadowFilter, InnerShadowFilter, BlendFilter, ColorMatrixFilter, NoiseFilter, TextureFilter |
| `<Timelines>` | timelines | Container of `<Animation ref="@id" playing="..."/>` and `<StateMachine ref="@id"/>` entries that drive animations or state machines on the referenced Composition |
| Layer | children | Nested child layers |

**Recommended Order**: Although child element order does not affect parsing results, it is recommended to write them in the order: VectorElement → LayerStyle → LayerFilter → Timeline → child Layer, for improved readability.

#### Layer Attributes

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `name` | string | "" | Display name |
| `visible` | bool | true | Whether visible |
| `alpha` | float | 1 | Opacity 0~1 |
| `blendMode` | BlendMode | normal | Blend mode |
| `x` | float | 0 | X position (prefer constraint attribute `left`) |
| `y` | float | 0 | Y position (prefer constraint attribute `top`) |
| `z` | float | 0 | Z translation; affects rendering depth only, not automatic layout |
| `rotationX` | float | 0 | Rotation around the X axis in degrees |
| `rotationY` | float | 0 | Rotation around the Y axis in degrees |
| `rotationZ` | float | 0 | Rotation around the Z axis in degrees |
| `scaleX` | float | 1 | Scale along the X axis |
| `scaleY` | float | 1 | Scale along the Y axis |
| `scaleZ` | float | 1 | Scale along the Z axis |
| `skewX` | float | 0 | Horizontal skew angle in degrees like CSS `skewX()`, within (-90, 90) |
| `skewY` | float | 0 | Vertical skew angle in degrees like CSS `skewY()`, within (-90, 90) |
| `perspective` | float | 0 | Perspective viewing distance `d`; 0 means none, negative values are invalid |
| `matrix` | Matrix | identity matrix | 2D transform "a,b,c,d,tx,ty" |
| `matrix3D` | Matrix3D | identity matrix | 3D transform (16 values, column-major); must be finite and invertible |
| `anchor` | Point | 0,0 | Pivot of the local transform in layer-local pixels: `"x,y"` or `"x,y,z"`; conjugates the affine part as `M = P * T(t) * T(anchor) * L * T(-anchor)`, so the perspective projection stays outside the pivot. Values must be finite |
| `preserve3D` | bool | false | Preserve 3D transform |
| `antiAlias` | bool | true | Edge anti-aliasing |
| `groupOpacity` | bool | true | Group opacity |
| `passThroughBackground` | bool | true | Whether to pass background through to child layers |
| `scrollRect` | Rect | - | Scroll clipping region "x,y,w,h" |
| `clipToBounds` | bool | false | Clip content to layer bounds (see §5.5.2) |
| `mask` | idref | - | Mask layer reference "@id" |
| `maskType` | MaskType | alpha | Mask type |
| `composition` | idref | - | Composition reference "@id" |
| `vmContext` | string | "" | ViewModel binding context path for resolving DataBind sources |
| `import` | string | - | External file path to import (see §7) |
| `importFormat` | string | - | Force import format (see §7) |

**Layout and constraint attributes**: `width`, `height`, `layout`, `wrap`, `lineGap`, `lineArrangement`, `gap`, `padding`, `alignment`, `arrangement`, `flex`, `includeInLayout`, `left`, `right`, `top`, `bottom`, `centerX`, `centerY` — see §4 for definitions, defaults, and usage. Among these, `wrap`, `lineGap`, and `lineArrangement` are static container settings: they are neither animatable via `<Channel>` nor bindable via `<DataBind>`.

**groupOpacity**: When `true` (default), all layer content is first composited into an offscreen buffer, then `alpha` is applied to the buffer as a whole, producing uniform transparency across the entire layer. When `false`, the layer's `alpha` is applied independently to each child element, which may cause overlapping semi-transparent children to appear darker at intersections.

**preserve3D**: When `false` (default), child layers with 3D transforms are flattened into the parent's 2D plane before compositing. When `true`, child layers retain their 3D positions and are rendered in a shared 3D space, enabling depth-based intersections and correct z-ordering among siblings. Similar to CSS `transform-style: preserve-3d`.

**Transform Attribute Priority**: `x`/`y`/`z`, the transform components (`rotationX`/`rotationY`/`rotationZ`, `scaleX`/`scaleY`/`scaleZ`, `skewX`/`skewY`, `perspective`), `matrix`, and `matrix3D` form the layer's local transform and have an override relationship:
- No `matrix`/`matrix3D` set: the local transform is composed as `P * T * R * K * S` for column vectors, with perspective `P` (projection row `[0, 0, -1/d, 1]`), translation `T(x, y, z)`, rotation `R = Rz * Ry * Rx`, skew `K` (the CSS `skew(skewX, skewY)` shear `[[1, tan(skewX)], [tan(skewY), 1]]`), and scale `S`
- `matrix` set: `matrix` overrides `x`/`y` and the transform components; `z` still applies
- `matrix3D` set: `matrix3D` overrides `matrix`, `x`/`y`/`z`, and the transform components

A skew of ±90° or a negative `perspective` cannot be composed; the transform components are then ignored and only `x`/`y`/`z` apply.

**anchor (local transform pivot)**: `anchor` sets the pivot the local transform rotates and scales around. It conjugates the affine part of the local transform only:

```text
M = P * T(translate) * T(anchor.x, anchor.y, anchorZ) * L * T(-anchor.x, -anchor.y, -anchorZ)
```

where `L` is the linear part of `matrix` / `matrix3D` (or the `R * K * S` composed from the components), `translate` is the translation of the same source, and `P` is the projection: the row built from `perspective` (identity when `perspective` is 0), or the projection row split out of a `matrix3D` that carries one. Expanded, only the translation changes, `t' = t + anchor - L * anchor`, and the linear part stays. The projection stays outside the pivot, so a layer whose linear part is the identity keeps its pose even under perspective, and a 2D matrix is just the `P = I` case. This differs from the CSS `transform-origin`, which conjugates `perspective()` along with the rest.

Two values mean `(ax, ay, 0)`, so the pivot lies in the layer plane; a third value is the pivot depth and moves the rotation centre off the plane. The depth only takes effect once the Z row of the linear part differs from `(0, 0, 1)`, i.e. with a `matrix3D` or a Z component such as `rotationX` / `rotationY` and `scaleZ`. For a purely 2D transform that row is `(0, 0, 1)`, so `t_z' = z + anchorZ - anchorZ = z`: the depth cancels out exactly and changes neither the frame nor the depth ordering, which makes it redundant data. An `anchor.z` channel moves the rotation centre in depth under the same condition, so the ordering may change from frame to frame. A zero `anchor` (the default) reproduces the legacy meaning of `matrix` as the complete transform, so existing documents keep their behavior; with a non-zero `anchor`, `matrix` `tx`/`ty` are a pure translation and must not carry a baked pivot. One document must not use both a baked pivot in `tx`/`ty` and `anchor`, since the two add up.

`anchor` is not an input of the transform priority chain: `matrix3D` / `matrix` / components plus `x`/`y`/`z` decide `L` and `translate` first, and the anchor applies once to the chosen result; it does not revive a `matrix` masked by a higher priority source. Unlike `x`/`y`/`z`, a non-identity static `matrix` / `matrix3D` does not mask `anchor`: `x`/`y` added to the translation would count twice, while the anchor redefines the pivot. Note that `Group.anchor` is a different attribute with the same name: a group subtracts its anchor from the content position, so an identity linear part still moves the content by `-anchor`.

The pivot cannot be recovered from the pose: any anchor can be paired with a translation to produce the same matrix, and only `det(I - L) != 0` gives the unique `a = (I - L)⁻¹ * t`. Therefore `anchor` and `matrix` / `matrix3D` never update each other, and each drives its own state when animated (see Appendix D.1).

An SVG `rotate(θ, cx, cy)` maps to `anchor="cx,cy"` plus matrix keyframes that carry only the linear part (`tx = ty = 0`). That is the recommended authoring form. The HTML importer emits it: `transform-origin` becomes `anchor` / `anchorZ` and matrix or matrix3D keyframes stay un-pivoted. The SVG importer still bakes the transform origin into `matrix` and does not emit `anchor` yet.

**Why this differs from the PAG / Lottie anchor model**: a Layer's local transform is one complete matrix including the translation, while PAG/Lottie model it as two independent attributes, `anchorPoint` and `position`; the abstraction levels differ, so `anchor` does not copy their split. This format makes the pivot a fixed point of the matrix and keeps `tx`/`ty` a pure translation, so matrix keyframes never carry a per-frame pivot compensation and the attribute maps one-to-one onto the CSS `transform-origin` and Ardot's `transformOrigin`. The conversion is `T(t) · T(a) · L · T(-a)`, which equals `T(t + a) · L · T(-a)`, i.e. PAG's and `Group`'s `position = matrix.t + anchor`. Keep the two questions apart: the geometry does not follow PAG, while the animation capability does — `anchorPoint` is a property in PAG too, and so are the `anchor.x` / `anchor.y` / `anchor.z` channels here.

The position generated by constraint or container layout is applied outside the local transform: `T(layoutPosition) * local`.

**Transform animation**: The Layer keeps one current local transform shared by its `x`/`y`/`z`, transform component, `matrix`, and `matrix3D` channels. Each animation write (and each data-bound `x`/`y`/`z` or component write, since a full `matrix` / `matrix3D` cannot be data-bound) mixes only the part it drives into the current value (`current = mix(current, value, weight)`); everything no source drives keeps its current value. `x`/`y`/`z` drive the translation, each component channel drives its own component, and `matrix3D` drives the whole matrix. Component values are kept as written while no matrix is written, so a scale can animate from 0 and a rotation beyond 180° keeps its value; after a `matrix` or `matrix3D` write, the next component write first decomposes the matrix into components (rotation then uses the equivalent Euler angles with the smaller X and Z rotation, and the shear becomes `skewX` with `skewY` 0), and it is rejected if the matrix cannot be decomposed, carries perspective other than a Z-axis distance, or carries a shear involving Z. `matrix` mixes the whole local transform toward the 2D matrix carrying the current Z translation, so at full weight it replaces everything except the Z translation and resets any 3D rotation, scale, skew, or perspective written earlier. Within one animation the priority above applies to the channels it contains, independent of channel order. A non-identity static `matrix` ignores `x`/`y` and component writes, and a non-identity static `matrix3D` ignores `x`/`y`/`z`, component, and `matrix` writes. When the local transform has perspective, an `x`/`y`/`z` write replaces the translation of the decomposed transform, so the translation stays inside the projection; the write is rejected if the transform cannot be decomposed. A finite singular pose is still published. A degenerate projection of the content plane has no drawable area, but a singular 4×4 matrix can still have a non-degenerate planar projection (for example, zero Z scale). Component reads and writes that require decomposition fail while a matrix pose is singular; a later decomposable matrix write restores them.

**MaskType**:

| Value | Description |
|-------|-------------|
| `alpha` | Alpha mask: Uses mask's alpha channel |
| `luminance` | Luminance mask: Uses mask's luminance values |
| `contour` | Contour mask: Uses mask's contour for clipping |

**BlendMode**: See §2.9 for the complete blend mode table.

### 5.3 Layer Styles

Layer styles add visual effects above or below layer content without modifying the original.

**Input Sources for Layer Styles**:

All layer styles compute effects based on **layer content**. During computation, layer content is converted to its opaque counterpart: geometric shapes are rendered with their normal fills, then all semi-transparent pixels are converted to fully opaque (fully transparent pixels are preserved). This means shadows produced by semi-transparent fills appear the same as those from fully opaque fills. GlassStyle is the exception: it uses the layer's own geometry instead of the opaque layer content (see §5.3.5).

Some layer styles additionally use **layer geometry**, **layer contour**, or **layer background** as input (see individual style descriptions). Definitions of these concepts are in §5.1.

> [Sample](samples/layer_styles.pagx)

**Common LayerStyle Attributes**:

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `blendMode` | BlendMode | normal | Blend mode (see §2.9) |
| `excludeChildEffects` | bool | false | Whether to exclude child layer effects |

**excludeChildEffects**: When `false` (default), the layer style computes based on the full layer content including child layers' rendering results. When `true`, child layers' styles and filters are excluded from the layer content used to compute this style, but child layers' base rendering results are still included. GlassStyle is the exception: its mask is the layer's own geometry, so child rendering results never contribute — children only enter through the subtree-contour fallback used when the layer records no geometry (see §5.3.5).

#### 5.3.1 DropShadowStyle

Draws a drop shadow **below** the layer. Computes shadow shape based on opaque layer content.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `offsetX` | float | 0 | X offset |
| `offsetY` | float | 0 | Y offset |
| `blurX` | float | 0 | X blur radius |
| `blurY` | float | 0 | Y blur radius |
| `spread` | float | 0 | Signed layer-local length. Positive expands the shadow shape outward, negative contracts it |
| `color` | Color | #000000 | Shadow color |
| `showBehindLayer` | bool | true | Whether shadow shows behind layer |

**Rendering Steps**:
1. Get opaque layer content. When `spread` is non-zero, spread the content contour by `spread` (positive outward, negative inward) to form the shadow shape; when it is 0, use the layer content raster unchanged
2. Offset the shadow shape by `(offsetX, offsetY)`
3. Apply Gaussian blur `(blurX, blurY)` to the offset shape
4. Fill the shadow region with `color`
5. If `showBehindLayer="false"`, use layer contour as erase mask to cut out occluded portion

**showBehindLayer**:
- `true`: Shadow displays completely, including portion occluded by layer content
- `false`: Portion of shadow occluded by layer content is cut out (using layer contour as erase mask)

**spread**: Measured in layer-local units, the same as `offsetX` and `offsetY`, and scaled together with the layer content. Spread applies to the shadow geometry before offsetting, blurring and clipping, so a positive value can extend the shadow beyond the layer bounds. The default `spread="0"` keeps the plain raster path, so documents that omit the attribute render unchanged.

**Spread geometry**: the shadow shape is rebuilt from the content outline rather than morphed point by point. All distances are layer-local. When a single outline is available (one geometry carrying one fill and/or one stroke):

- **Rectangle**: the rectangle outset by `spread` on all four sides; corners stay sharp.
- **Rounded rectangle**: the bounds outset by `spread`, and every non-zero corner radius becomes `max(0, radius + spread)` per axis, so the corners stay concentric with the outset bounds and a sharp corner stays sharp.
- **Ellipse**: the same rule applied with radii equal to half the width and half the height, so each semi-axis becomes `max(0, semiAxis + spread)`.
- **Stroke without fill**: the shadow shape is the stroke band of width `width + 2 × spread`, centered on the centerline that `align` defines — the outline itself for `center`, the outline displaced outward by `width / 2` for `outside`, and inward by `width / 2` for `inside`. When the band's inner edge collapses, the band becomes solid out to its outer edge.
- **Fill with stroke**: the fill outline is first outset by `spread` plus the stroke's outward extent — `width / 2` for `center`, `width` for `outside`, 0 for `inside` — then the rules above apply.
- **Collapse**: when the resulting shape has zero or negative width or height, the shadow is not drawn; for a stroke this happens at `width + 2 × spread ≤ 0`. `InnerShadowStyle` fills the whole content area instead (§5.3.3).

Content without a single outline is spread from a substitute rectangle:

- **Irregular closed path** (star, freeform outline): its bounding rectangle with sharp corners, first outset by the stroke's outward extent when the path is stroked. Strokes are treated as fills here, so the shadow is rectangular rather than a morphological offset of the outline.
- **Single `Text` element**: the bounds of the rendered glyphs.
- **Content without a single outline** (several geometries, several `Text` elements, text combined with other geometry, a group that only contains child layers): the content image bounds. For text these bounds come from conservative glyph metrics, typically the font bounding box, and can extend well beyond the visible glyphs.

The rules above are the normative behavior of this version: they state exactly how each kind of content is converted into the shadow shape, and do not promise morphological spreading of arbitrary outlines.

**Compatibility**: `spread` defaults to 0, so documents written before this attribute keep their appearance. A reader that predates it may ignore `spread` or reject such documents, and will not show the spread effect. In the C++ API the field is a new member of `DropShadowStyle` and `InnerShadowStyle`, so code built against an older header must be rebuilt.


**Units and PAG conversion**: PAGX `spread` is an absolute pixel distance in layer-local coordinates. The binary PAG `DropShadowStyleV2.spread` is instead a dimensionless proportion of `size`: its stroke extent is `size × spread` and its remaining blur radius is `size × (1 − spread) / 2`. Do not copy the same-named field directly between formats. Converters must account for both spread and blur, and the different geometry algorithms may prevent an exact conversion.

**Export/import limitations**: HTML import currently diagnoses and drops non-zero CSS `box-shadow` spread. HTML and SVG vector export currently render shadow styles with zero spread; HTML reports this degradation on stderr, and SVG reports it through the export API's `warnings` output. These limitations apply to both drop and inner shadows.

**Performance**: Non-zero spread requires generating an additional shadow shape image when the layer is redrawn. Animating it can therefore cost more than using the zero-spread raster path; measure performance with representative content and output scales.

**Example**:

```xml
<Layer>
  <Rectangle position="60,40" size="120,80" roundness="16"/>
  <Fill color="#E6E6E6"/>
  <DropShadowStyle offsetY="4" blurX="3" blurY="3" spread="2" color="#00000040"/>
</Layer>
```

#### 5.3.2 BackgroundBlurStyle

Applies blur effect to layer background **below** the layer. Computes effect based on **layer background**, using opaque layer content as mask for clipping.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `blurX` | float | 0 | X blur radius |
| `blurY` | float | 0 | Y blur radius |
| `tileMode` | TileMode | mirror | Tile mode |

**Rendering Steps**:
1. Get layer background below layer bounds
2. Apply Gaussian blur `(blurX, blurY)` to layer background
3. Clip blurred result using opaque layer content as mask

#### 5.3.3 InnerShadowStyle

Draws an inner shadow **above** the layer, appearing inside the layer content. Computes shadow range based on opaque layer content.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `offsetX` | float | 0 | X offset |
| `offsetY` | float | 0 | Y offset |
| `blurX` | float | 0 | X blur radius |
| `blurY` | float | 0 | Y blur radius |
| `spread` | float | 0 | Signed layer-local length. Positive thickens the inner shadow band inward, negative thins it |
| `color` | Color | #000000 | Shadow color |

**Rendering Steps**:
1. Get opaque layer content as the region the shadow is clipped to
2. Derive the occluder from the content contour, contracted by `spread` when it is positive and expanded when it is negative; when it is 0, use the layer content raster unchanged
3. Offset the occluder by `(offsetX, offsetY)`
4. Apply Gaussian blur `(blurX, blurY)` to the occluder
5. Fill the region inside the content but outside the blurred occluder with `color`

**spread**: Measured in layer-local units, the same as `offsetX` and `offsetY`, and scaled together with the layer content. The value is passed through unchanged: the renderer derives the occluder direction internally, so documents never negate it. The default `spread="0"` keeps the plain raster path. A positive spread large enough to collapse the occluder makes the shadow cover the entire content area. The occluder is derived with the §5.3.1 geometry rules using the opposite sign: a positive `spread` contracts the shape that §5.3.1 would expand by the same amount, so bounds and stroke bands shrink and corner radii decrease, floored at 0.

**Example**:

```xml
<Layer id="panel" left="60" top="40" width="120" height="80">
  <Rectangle width="120" height="80" roundness="16"/>
  <Fill color="#E6E6E6"/>
  <DropShadowStyle id="drop" offsetY="4" blurX="3" blurY="3" spread="2" color="#00000040"/>
  <InnerShadowStyle id="inner" offsetY="8" blurX="4" blurY="4" spread="-6" color="#282828"/>
</Layer>
```

#### 5.3.4 NoiseStyle

Overlays procedural Perlin noise above the layer content. Three noise modes are available: Mono (single color), Duo (two complementary colors), and Multi (preserving original noise RGB with enhanced contrast).

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `mode` | NoiseMode | mono | Noise mode |
| `size` | float | 4 | Noise grain size. Larger values produce coarser grains. Must be positive |
| `density` | float | 0.5 | Noise density in [0, 1]. Controls the proportion of visible noise pixels |
| `seed` | float | 0 | Random seed for the noise pattern |
| `color` | Color | #000000 | Noise color for Mono mode |
| `firstColor` | Color | #000000 | First noise color for Duo mode |
| `secondColor` | Color | #FFFFFF | Second noise color for Duo mode |
| `opacity` | float | 0.15 | Overall noise opacity for Multi mode, in [0, 1] |

#### 5.3.5 GlassStyle

Simulates the physical behavior of light passing through a glass surface, producing refraction, chromatic dispersion, frosted blur, and specular highlights. Computes the effect based on **layer background**, masked by the layer's **own geometry**: the geometry recorded by the layer's own painters — including geometry drawn by painters with alpha = 0 and geometry covered by a `SolidColor` fill whose color alpha is 0 — plus geometry that no painter draws, regardless of whether the layer has any visible fill. If the layer records no geometry, the mask falls back to the layer contour of the subtree: it includes the descendants and paints with alpha = 0, but not geometry that no painter draws. When the layer has neither, nothing is rendered for the style. The mask follows the layer contour's color rules: solid and gradient fills are replaced with opaque white, while an image fill keeps its own shader, so only fully transparent pixels stay uncovered and every other pixel, including semi-transparent ones, becomes fully opaque. The background comes implicitly from the complete PAGX layer tree below the layer; no background reference attribute is used. All seven parameters are animatable float channels matching `tgfx::GlassStyle`.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `refraction` | float | 80 | Optical distortion strength along curved edges, range [0, 100] |
| `depth` | float | 20 | Inward extent of the refraction region from edges, range [1, 100] |
| `frost` | float | 5 | Background blur amount (frosted glass), range [0, 100] |
| `dispersion` | float | 50 | Chromatic aberration intensity (rainbow prism effect), range [0, 100] |
| `splay` | float | 0 | Refraction direction blend factor, range [0, 100]. At 0, refraction follows the curvature of the shape's edges; at 100, it points toward the shape center |
| `lightAngle` | float | 45 | Light source direction in degrees. 0 means light from directly above, positive values rotate clockwise. Range [-179, 180] |
| `lightIntensity` | float | 80 | Edge highlight brightness, range [0, 100] |

**Rendering Steps**:
1. Get layer background below the layer (implicit backdrop of the full PAGX layer tree)
2. Apply frosted blur (`frost`), refraction (`refraction`, `depth`, `splay`), and chromatic dispersion (`dispersion`) to the layer background, masked by the layer's own geometry
3. Add specular edge highlights using `lightAngle` and `lightIntensity`

### 5.4 Layer Filters

Layer filters are the final stage of layer rendering. All previously rendered results (including layer styles) accumulated in order serve as filter input. Filters are applied in chain fashion according to document order, with each filter's output becoming the next filter's input.

Unlike layer styles (§5.3), which **independently render** visual effects above or below layer content, filters **modify** the layer's overall rendering output. Layer styles are applied before filters.

> [Sample](samples/layer_filters.pagx)

#### 5.4.1 BlurFilter

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `blurX` | float | 0 | X blur radius |
| `blurY` | float | 0 | Y blur radius |
| `tileMode` | TileMode | decal | Tile mode |

#### 5.4.2 DropShadowFilter

Generates shadow effect based on filter input. Unlike DropShadowStyle, the filter projects from original rendering content and preserves semi-transparency, whereas the style projects from opaque layer content.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `offsetX` | float | 0 | X offset |
| `offsetY` | float | 0 | Y offset |
| `blurX` | float | 0 | X blur radius |
| `blurY` | float | 0 | Y blur radius |
| `color` | Color | #000000 | Shadow color |
| `shadowOnly` | bool | false | Show shadow only |

**Rendering Steps**:
1. Offset filter input by `(offsetX, offsetY)`
2. Extract alpha channel and apply Gaussian blur `(blurX, blurY)`
3. Fill shadow region with `color`
4. Composite shadow with filter input (`shadowOnly=false`) or output shadow only (`shadowOnly=true`)

#### 5.4.3 InnerShadowFilter

Draws shadow inside the filter input.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `offsetX` | float | 0 | X offset |
| `offsetY` | float | 0 | Y offset |
| `blurX` | float | 0 | X blur radius |
| `blurY` | float | 0 | Y blur radius |
| `color` | Color | #000000 | Shadow color |
| `shadowOnly` | bool | false | Show shadow only |

**Rendering Steps**:
1. Create inverse mask of filter input's alpha channel
2. Offset and apply Gaussian blur
3. Intersect with filter input's alpha channel
4. Composite result with filter input (`shadowOnly=false`) or output shadow only (`shadowOnly=true`)

#### 5.4.4 BlendFilter

Overlays a specified color onto the layer using a specified blend mode.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `color` | Color | (required) | Blend color |
| `blendMode` | BlendMode | normal | Blend mode (see §2.9) |

#### 5.4.5 ColorMatrixFilter

Transforms colors using a 4×5 color matrix.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `matrix` | Matrix | identity matrix | 4x5 color matrix (20 comma-separated floats) |

**Matrix Format** (20 values, row-major):
```
| R' |   | m[0]  m[1]  m[2]  m[3]  m[4]  |   | R |
| G' |   | m[5]  m[6]  m[7]  m[8]  m[9]  |   | G |
| B' | = | m[10] m[11] m[12] m[13] m[14] | × | B |
| A' |   | m[15] m[16] m[17] m[18] m[19] |   | A |
                                            | 1 |
```

#### 5.4.6 NoiseFilter

Overlays procedural Perlin noise on the layer. Accepts the same noise parameters as NoiseStyle (§5.3.4).

Procedural filters anchor to the layer's rendered content bounds. Changing a layout frame alone
does not re-anchor the noise unless the rendered content bounds also change.

#### 5.4.7 TextureFilter

Displaces the layer content with a procedural GPU noise texture.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `sizeX` | float | 0.5 | Horizontal texture cell size in layer-local units in [0, 100]; zero is identity |
| `sizeY` | float | 0.5 | Vertical texture cell size in layer-local units in [0, 100]; zero is identity |
| `radius` | float | 4 | Displacement radius in layer-local units in [0, 100] |
| `seed` | uint32 | 0 | Deterministic texture pattern selector |
| `clipToShape` | boolean | false | Clip displaced output to the input silhouette; transparent displaced samples smoothly converge to the undisplaced input color |

Texture parameters use layer-local units and are serialized 1:1. Animated
`sizeX`, `sizeY`, and `radius` values are resolved before serialization; PAGX does not apply an
additional density or scale conversion. `seed` is a static unsigned 32-bit integer so every
platform selects the same pattern. Only `sizeX`, `sizeY`, and `radius` are animatable.

Deserializers report values outside `[0, 100]` and clamp finite values into that range. Non-finite
numeric literals are invalid and are rejected by HTML and SVG import; PAGX XML import reports the
warning and restores the documented default. Programmatic runtime values use the same finite range
normalization defensively.

SVG and HTML approximations retain an explicit identity Texture primitive when a size is zero or
`radius` is zero, so the filter type and editable parameters survive a round trip. A zero size is
serialized as zero noise frequency; `data-pagx-size-x`, `data-pagx-size-y`, and
`data-pagx-radius` preserve the exact editable values when the approximation cannot infer them.
The standard `baseFrequency` list must contain one or two finite non-negative values.
Valid size and radius metadata takes precedence over the standard attributes and emits a warning
when it materially differs from the standard-derived values. A zero size forces the exported
displacement scale to zero, so radius metadata remains authoritative there without a warning.
Malformed size or radius metadata is ignored with a warning, leaving the standard SVG attributes
authoritative for the imported values.

Within a layer, the `filters` array order is the filter application order. Layer styles are
applied before layer filters; Texture keeps its authored position and is not reordered relative to
other filters.

### 5.5 Clipping and Masking

#### 5.5.1 scrollRect

The `scrollRect` attribute defines the layer's visible region; content outside this region is clipped.

> [Sample](samples/scroll_rect.pagx)

#### 5.5.2 clipToBounds

When `clipToBounds="true"`, the layout engine writes `scrollRect="0,0,width,height"` to the layer during the layout phase, clipping its content to the layer's own bounds (`width` × `height`). This works with auto-layout — the clipping region is determined after layout resolves the layer's dimensions. If the layer also has an explicit `scrollRect`, `scrollRect` takes priority and `clipToBounds` is ignored.

> [Sample](samples/clip_to_bounds.pagx)

#### 5.5.3 Masking

Reference another layer as a mask using the `mask` attribute.

> [Sample](samples/masking.pagx)

**Masking Rules**:
- The mask layer itself is not rendered (the `visible` attribute is ignored)
- The mask layer's transforms do not affect the masked layer

---

## 6. VectorElement System

The VectorElement system defines how vector content within Layers is processed and rendered.

### 6.1 Processing Model

The VectorElement system employs an **accumulate-render** processing model: geometry elements accumulate in a rendering context, modifiers transform the accumulated geometry, and painters trigger final rendering.

#### 6.1.1 Terminology

| Term | Elements | Description |
|------|----------|-------------|
| **Geometry Elements** | Rectangle, Ellipse, Polystar, Path, Text | Renderable geometry (shapes and text); accumulate as a geometry list in the context |
| **Modifiers** | TrimPath, RoundCorner, MergePath, TextModifier, TextPath, TextBox, Repeater | Transform accumulated geometry |
| **Painters** | Fill, Stroke | Perform fill or stroke rendering on accumulated geometry |
| **Containers** | Group | Create isolated scopes and apply matrix transforms; merge upon completion |

#### 6.1.2 Internal Structure of Geometry Elements

Geometry elements have different internal structures when accumulating in the context:

| Element Type | Internal Structure | Description |
|--------------|-------------------|-------------|
| Shape elements (Rectangle, Ellipse, Polystar, Path) | Single Path | Each shape element produces one path |
| Text element (Text) | Glyph list | A Text produces multiple glyphs after shaping |

#### 6.1.3 Processing and Rendering Order

VectorElements are processed sequentially in **document order**; elements appearing earlier are processed first. By default, painters processed earlier are rendered first (appearing below).

Since Fill and Stroke can specify rendering to layer background or foreground via the `placement` attribute, the final rendering order may not exactly match document order. However, in the default case (all content as background), rendering order matches document order.

#### 6.1.4 Unified Processing Flow

```
Geometry Elements        Modifiers              Painters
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
     │ Accumulate          │ Transform           │ Render
     ▼                     ▼                     ▼
┌─────────────────────────────────────────────────────────┐
│ Geometry List [Path1, Path2, GlyphList1, GlyphList2...] │
└─────────────────────────────────────────────────────────┘
```

**Rendering context** accumulates a geometry list where:
- Each shape element contributes one Path
- Each Text contributes a glyph list (containing multiple glyphs)

#### 6.1.5 Modifier Scope

Different modifiers have different scopes over elements in the geometry list:

| Modifier Type | Target | Description |
|---------------|--------|-------------|
| Shape modifiers (TrimPath, RoundCorner, MergePath) | Paths only | Trigger forced conversion for text |
| Text modifiers (TextModifier, TextPath, TextBox) | Glyph lists only | No effect on Paths |
| Repeater | Paths + glyph lists | Affects all geometry simultaneously |

### 6.2 Geometry Elements

Geometry elements provide renderable geometry (shapes and text). All geometry elements, as well as TextPath, TextBox, and Group, support constraint attributes for positioning within their container — see §4.3 for the full attribute list, definitions, and behavior. Constraint attributes are not repeated in individual element tables below.

#### 6.2.1 Rectangle

Rectangles are defined from center point with uniform corner rounding support.

```xml
<Rectangle width="200" height="150" roundness="10" reversed="false"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `position` | Point | (center of bounding box) | Center point coordinate; animatable. Computed from constraint attributes when set. When not set, defaults to `(size.width/2, size.height/2)`, placing the top-left corner at the origin. Prefer constraint attributes for static layout |
| `size` | Size | 0,0 | Dimensions "width,height"; animatable. Prefer `width`/`height` attributes for static layout |
| `roundness` | float | 0 | Corner radius |
| `reversed` | bool | false | Reverse path direction |

Rectangle supports all constraint attributes (see §4.3).

**Calculation Rules**:
```
rect.left   = position.x - size.width / 2
rect.top    = position.y - size.height / 2
rect.right  = position.x + size.width / 2
rect.bottom = position.y + size.height / 2
```

**Corner Rounding**:
- `roundness` value is automatically limited to `min(roundness, size.width/2, size.height/2)`
- When `roundness >= min(size.width, size.height) / 2`, the shorter dimension becomes semicircular

**Path Start Point**: Rectangle path starts from the **top-right corner**, drawn clockwise (`reversed="false"`).

**Example**:

> [Sample](samples/rectangle.pagx)

#### 6.2.2 Ellipse

Ellipses are defined from center point.

```xml
<Ellipse width="100" height="60" reversed="false"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `position` | Point | (center of bounding box) | Center point coordinate; animatable. Computed from constraint attributes when set. When not set, defaults to `(size.width/2, size.height/2)`, placing the top-left corner at the origin. Prefer constraint attributes for static layout |
| `size` | Size | 0,0 | Dimensions "width,height"; animatable. Prefer `width`/`height` attributes for static layout |
| `reversed` | bool | false | Reverse path direction |

Ellipse supports all constraint attributes (see §4.3).

**Calculation Rules**:
```
boundingRect.left   = position.x - size.width / 2
boundingRect.top    = position.y - size.height / 2
boundingRect.right  = position.x + size.width / 2
boundingRect.bottom = position.y + size.height / 2
```

**Path Start Point**: Ellipse path starts from the **top midpoint** (12 o'clock position). The default direction is clockwise; `reversed="true"` walks the contour counter-clockwise from the same start point.

**Example**:

> [Sample](samples/ellipse.pagx)

#### 6.2.3 Polystar

Supports both regular polygon and star modes.

```xml
<Polystar type="star" pointCount="5" outerRadius="100" innerRadius="50" rotation="0" outerRoundness="0" innerRoundness="0" reversed="false"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `position` | Point | (-bounds.x, -bounds.y) | Center point coordinate, computed from constraint attributes when set. When not set, defaults to the negative of the bounding box origin, placing the top-left pixel at the origin. Prefer constraint attributes (`left`/`top`) for positioning |
| `type` | PolystarType | star | Type (see below) |
| `pointCount` | float | 5 | Number of points (supports decimals) |
| `outerRadius` | float | 100 | Outer radius |
| `innerRadius` | float | 50 | Inner radius (star only) |
| `rotation` | float | 0 | Rotation angle |
| `outerRoundness` | float | 0 | Outer corner roundness 0~1 |
| `innerRoundness` | float | 0 | Inner corner roundness 0~1 |
| `reversed` | bool | false | Reverse path direction |

**PolystarType**:

| Value | Description |
|-------|-------------|
| `polygon` | Regular polygon: Uses outer radius only |
| `star` | Star: Alternates between outer and inner radii |

**Polygon Mode** (`type="polygon"`):
- Uses only `outerRadius` and `outerRoundness`
- `innerRadius` and `innerRoundness` are ignored

**Star Mode** (`type="star"`):
- Outer vertices at `outerRadius`
- Inner vertices at `innerRadius`
- Vertices alternate to form star shape

**Vertex Calculation** (i-th outer vertex):
```
angle = rotation + (i / pointCount) * 360°
x = position.x + outerRadius * cos(angle)
y = position.y + outerRadius * sin(angle)
```

**Fractional Point Count**:
- `pointCount` supports decimal values (e.g., `5.5`)
- The fractional part determines how much of the final vertex is drawn, producing an incomplete corner
- `pointCount <= 0` generates no path

**Roundness**:
- `outerRoundness` and `innerRoundness` range from 0~1
- 0 means sharp corners; 1 means fully rounded
- Roundness is achieved by adding Bézier control points at vertices

**Example**:

> [Sample](samples/polystar.pagx)

#### 6.2.4 Path

Defines arbitrary shapes using SVG path syntax, supporting inline data or references to PathData defined in Resources.

```xml
<!-- Inline path data -->
<Path data="M 0 0 L 100 0 L 100 100 Z" reversed="false"/>

<!-- Reference PathData resource -->
<Path data="@curvePath" reversed="false"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `data` | string/idref | (required) | SVG path data or PathData resource reference "@id" |
| `position` | Point | 0,0 | Offset of the path coordinate system origin. Prefer constraint attributes (`left`/`top`) for positioning |
| `reversed` | bool | false | Reverse path direction |

**Example**:

> [Sample](samples/path.pagx)

#### 6.2.5 Text

Text is a geometry element that contributes glyphs (rather than a path) to the geometry list. Unlike shape elements that produce a single Path, Text produces a **glyph list** (multiple glyphs) after shaping, which accumulates in the rendering context's geometry list for subsequent modifier transformation or painter rendering.

```xml
<Text text="Hello World" left="100" top="200" fontFamily="Arial" fontStyle="Regular" fauxBold="true" fauxItalic="false" fontSize="24" letterSpacing="0" textAnchor="start"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `text` | string | "" | Text content |
| `position` | Point | 0,0 | Text start position (y is baseline), computed from constraint attributes when set. Prefer constraint attributes (`left`/`top`) for positioning |
| `fontFamily` | string | "" | Font family (empty string means system default) |
| `fontStyle` | string | "" | Font variant (Regular, Bold, Italic, Bold Italic, etc.). Empty string means the font's default variant |
| `fontSize` | float | 12 | Font size |
| `letterSpacing` | float | 0 | Letter spacing |
| `fauxBold` | bool | false | Faux bold (algorithmically bolded) |
| `fauxItalic` | bool | false | Faux italic (algorithmically slanted) |
| `baseline` | TextBaseline | lineBox | Baseline mode for vertical positioning. `lineBox`: position.y is the linebox top (based on font metrics line height); `alphabetic`: position.y is the alphabetic baseline |
| `textAnchor` | TextAnchor | start | Text anchor alignment relative to the origin (see below). Ignored when a TextBox controls the layout |
| `emitPdfText` | bool | true | Whether this text contributes to the PDF text layer. `false` marks decorative copy that paints glyph outlines only and produces no copyable text; GlyphRun pre-layout data is still retained when pre-layout is enabled |

Child elements: `CDATA` text, `GlyphRun`*

**PDF Text Metadata**: `emitPdfText` and the GlyphRun metadata fields below survive export to and re-import from PAGX XML without changing visual geometry; older XML without these attributes uses default values or empty metadata. PDF text-layer generation combines trusted static glyph-to-Unicode mappings from the font with this metadata and does not infer missing run-level source text from glyph IDs. Glyphs without an available mapping or trusted metadata keep only their visible outlines and contribute no unverifiable text; copy and search support depends on available mappings and is not guaranteed for every script.

**Text Content**: Typically use the `text` attribute to specify text content. When text contains XML special characters (`<`, `>`, `&`, etc.) or needs to preserve multi-line formatting, use a CDATA child node instead of the `text` attribute. Text does not allow direct plain text child nodes; CDATA wrapping is required.

```xml
<!-- Simple text: use text attribute -->
<Text text="Hello World" fontFamily="Arial" fontSize="24"/>

<!-- Contains special characters: use CDATA -->
<Text fontFamily="Arial" fontSize="24"><![CDATA[A < B & C > D]]></Text>

<!-- Multi-line text: use CDATA to preserve formatting -->
<Text fontFamily="Arial" fontSize="24">
<![CDATA[Line 1
Line 2
Line 3]]>
</Text>
```

**Rendering Modes**: Text supports **pre-layout** and **runtime layout** modes. Pre-layout provides pre-computed glyphs and positions via GlyphRun child nodes, rendering with embedded fonts for cross-platform consistency. Runtime layout performs shaping and layout at runtime; due to platform differences in fonts and layout features, minor inconsistencies may occur. For pixel-perfect reproduction of design tool layouts, pre-layout is recommended.

**TextAnchor (Text Anchor Alignment)**:

Controls how text is positioned relative to its origin point.

| Value | Description |
|-------|-------------|
| `start` | The origin is at the start of the text. No offset is applied |
| `center` | The origin is at the center of the text. Text is offset by half its width to center on the origin |
| `end` | The origin is at the end of the text. Text is offset by its full width so it ends at the origin |

**TextBaseline (Baseline Mode)**:

Controls how `position.y` is interpreted for vertical positioning.

| Value | Description |
|-------|-------------|
| `lineBox` | `position.y` is the linebox top (based on font metrics line height) (default) |
| `alphabetic` | `position.y` is the alphabetic baseline. Text is rendered directly at the baseline position |

**Runtime Layout Rendering Flow**:
1. Find system font based on `fontFamily` and `fontStyle`; if unavailable, select fallback font according to runtime-configured fallback list
2. Shape using `text` attribute (or CDATA child node); newlines trigger line breaks (default line height from font metrics: ascent + descent + leading, customizable via TextBox)
3. Apply typography parameters: `fontSize`, `letterSpacing`
4. Construct glyph list and accumulate to rendering context

**Runtime Layout Example**:

> [Sample](samples/text.pagx)

##### GlyphRun (Pre-layout Data)

GlyphRun defines pre-layout data for a group of glyphs, each GlyphRun independently referencing one font resource.

**Coordinate System**: GlyphRun positions (`x`, `y`, `xOffsets`, `positions`) use the **layout coordinate system** — for Text inside a TextBox, coordinates are relative to the TextBox origin; for standalone Text, coordinates are relative to the Text's own origin. During rendering, the engine applies the appropriate inverse transform to convert layout coordinates back to Text-local coordinates.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `font` | idref | (required) | Font resource reference `@id` |
| `fontSize` | float | 12 | Rendering font size. Actual scale = `fontSize / font.unitsPerEm` |
| `glyphs` | string | (required) | GlyphID sequence, comma-separated (0 means missing glyph) |
| `x` | float | 0 | Overall X offset |
| `y` | float | 0 | Overall Y offset |
| `xOffsets` | string | - | Per-glyph X offset, comma-separated |
| `positions` | string | - | Per-glyph (x,y) offset, semicolon-separated |
| `anchors` | string | - | Per-glyph anchor offset (x,y), semicolon-separated. The anchor is the center point for scale, rotation, and skew transforms. Default anchor is (advance×0.5, 0) |
| `scales` | string | - | Per-glyph scale (sx,sy), semicolon-separated. Scaling is applied around the anchor point. Default 1,1 |
| `rotations` | string | - | Per-glyph rotation angle (degrees), comma-separated. Rotation is applied around the anchor point. Default 0 |
| `skews` | string | - | Per-glyph skew angle (degrees), comma-separated. Skewing is applied around the anchor point. Default 0 |
| `bounds` | string | - | Linebox bounds (x,y,w,h) computed during font embedding. Used for layout measurement when original font metrics are unavailable |
| `clusterText` | string | "" | Base64-encoded UTF-8 source text for this run, used by the PDF text layer to associate glyphs with original text; absent means unknown |
| `clusterOffsets` | string | "" | Comma-separated unsigned 32-bit UTF-8 byte offsets parallel to `glyphs`. Each must lie on a code point boundary and be at least 0; glyphs sharing an offset form a contiguous group, and group order is unrestricted. Valid only together with `clusterText`; omitted when unknown |
| `glyphUnicodeSequences` | string | "" | Comma-separated Base64 UTF-8 tokens parallel to `glyphs`; each token is a static glyph-to-Unicode sequence, and an empty token means unknown or unconfirmed. Used for PDF ToUnicode; delimited full source text must not be placed into the font table |

All attributes are optional and can be combined. When an attribute array is shorter than the glyph count, missing values use defaults.

**PDF Text Metadata**: `clusterText`, `clusterOffsets`, and `glyphUnicodeSequences` are persisted across PAGX XML export and import without changing visual geometry; older XML without them yields empty metadata. PDF text-layer generation combines trusted static glyph-to-Unicode mappings from the font with this metadata and does not infer missing run-level source text from glyph IDs. Glyphs without an available mapping or trusted metadata keep only their visible outlines and contribute no unverifiable text; copy and search support depends on available mappings and is not guaranteed for every script.

**Position Calculation**:

```
finalX[i] = x + xOffsets[i] + positions[i].x
finalY[i] = y + positions[i].y
```

- When `xOffsets` is not specified, `xOffsets[i]` is treated as 0
- When `positions` is not specified, `positions[i]` is treated as (0, 0)
- When neither `xOffsets` nor `positions` is specified: First glyph positioned at (x, y), subsequent glyphs positioned by accumulating each Glyph's `advance` attribute

**Transform Application Order**:

When a glyph has scale, rotation, or skew transforms, they are applied in the following order (consistent with TextModifier):

1. Translate to anchor (`translate(-anchor)`)
2. Scale (`scale`)
3. Skew (`skew`, along vertical axis)
4. Rotate (`rotation`)
5. Translate back from anchor (`translate(anchor)`)
6. Translate to position (`translate(position)`)

**Anchor**:

- Each glyph's **default anchor** is at `(advance × 0.5, 0)`, the horizontal center at baseline
- The `anchors` attribute records offsets relative to the default anchor, final anchor = default anchor + anchors[i]

**Pre-layout Example**:

> [Sample](samples/glyph_run.pagx)

### 6.3 Painters

Painters (Fill, Stroke) render all geometry (Paths and glyph lists) accumulated at the **current moment**.

#### 6.3.1 Fill

Fill draws the interior region of geometry using a specified color source.

> [Sample](samples/fill.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `color` | Color/idref | #000000 | Color value or color source reference, default black |
| `alpha` | float | 1 | Opacity 0~1 |
| `blendMode` | BlendMode | normal | Blend mode (see §2.9) |
| `fillRule` | FillRule | winding | Fill rule (see below) |
| `placement` | LayerPlacement | background | Rendering position (see §6.3.3) |

Child elements: May embed one color source (SolidColor, LinearGradient, RadialGradient, ConicGradient, DiamondGradient, ImagePattern)

**FillRule**:

| Value | Description |
|-------|-------------|
| `winding` | Non-zero winding rule: Counts based on path direction; fills if non-zero |
| `evenOdd` | Even-odd rule: Counts based on crossing count; fills if odd |

**Text Fill**:
- Text is filled per glyph
- Supports color override for individual glyphs via TextModifier
- Color override uses alpha blending: `finalColor = lerp(originalColor, overrideColor, overrideAlpha)`

#### 6.3.2 Stroke

Stroke draws lines along geometry boundaries.

> [Sample](samples/stroke.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `color` | Color/idref | #000000 | Color value or color source reference, default black |
| `width` | float | 1 | Stroke width |
| `alpha` | float | 1 | Opacity 0~1 |
| `blendMode` | BlendMode | normal | Blend mode (see §2.9) |
| `cap` | LineCap | butt | Line cap style (see below) |
| `join` | LineJoin | miter | Line join style (see below) |
| `miterLimit` | float | 4 | Miter limit |
| `dashes` | string | - | Dash pattern "d1,d2,..." |
| `dashOffset` | float | 0 | Dash offset |
| `dashAdaptive` | bool | false | Scale dashes to equal length |
| `align` | StrokeAlign | center | Stroke alignment (see below) |
| `placement` | LayerPlacement | background | Rendering position (see §6.3.3) |

**LineCap**:

| Value | Description |
|-------|-------------|
| `butt` | Butt cap: Line does not extend beyond endpoints |
| `round` | Round cap: Semicircular extension at endpoints |
| `square` | Square cap: Rectangular extension at endpoints |

**LineJoin**:

| Value | Description |
|-------|-------------|
| `miter` | Miter join: Extends outer edges to form sharp corner |
| `round` | Round join: Connected with circular arc |
| `bevel` | Bevel join: Fills connection with triangle |

**StrokeAlign**:

| Value | Description |
|-------|-------------|
| `center` | Stroke centered on path (default) |
| `inside` | Stroke inside closed path |
| `outside` | Stroke outside closed path |

Inside/outside stroke is achieved by:
1. Stroking at double width
2. Boolean operation with original shape (intersection for inside, difference for outside)

**Dash Pattern**:
- `dashes`: Defines dash segment length sequence, e.g., `"5,3"` means 5px solid + 3px gap
- `dashOffset`: Dash start offset
- `dashAdaptive`: When true, scales the dash intervals so that the dash segments have the same length

#### 6.3.3 LayerPlacement

The `placement` attribute of Fill and Stroke controls rendering order relative to child layers:

| Value | Description |
|-------|-------------|
| `background` | Render **below** child layers (default) |
| `foreground` | Render **above** child layers |

### 6.4 Shape Modifiers

Shape modifiers perform **in-place transformation** on accumulated Paths; for glyph lists, they trigger forced conversion to Paths.

#### 6.4.1 TrimPath

Trims paths to a specified start/end range.

```xml
<TrimPath start="0" end="0.5" offset="0" type="separate"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `start` | float | 0 | Start position 0~1 |
| `end` | float | 1 | End position 0~1 |
| `offset` | float | 0 | Offset in degrees; 360° equals one full cycle of the path length. For example, 180° shifts the trim range by half the path length |
| `type` | TrimType | separate | Trim type (see below) |

**TrimType**:

| Value | Description |
|-------|-------------|
| `separate` | Separate mode: Each shape trimmed independently with same start/end parameters |
| `continuous` | Continuous mode: All shapes treated as one continuous path, trimmed by total length ratio |

**Edge Cases**:
- `start > end`: The start and end values are mirrored (`start = 1 - start`, `end = 1 - end`) and all path directions are reversed, then normal trimming is applied. The resulting visual is the complementary segment of the path with reversed direction
- Supports wrapping: When trim range exceeds [0,1], automatically wraps to other end of path
- When total path length is 0, no operation is performed

> [Sample](samples/trim_path.pagx)

#### 6.4.2 RoundCorner

Converts sharp corners of paths to rounded corners.

```xml
<RoundCorner radius="10"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `radius` | float | 10 | Corner radius |

**Processing Rules**:
- Only affects sharp corners (non-smooth connected vertices)
- Corner radius is automatically limited to not exceed half the length of adjacent edges
- `radius <= 0` performs no operation

**Example**:

> [Sample](samples/round_corner.pagx)

#### 6.4.3 MergePath

Merges all shapes into a single shape.

```xml
<MergePath mode="append"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `mode` | MergePathMode | append | Merge operation (see below) |

**MergePathMode**:

| Value | Description |
|-------|-------------|
| `append` | Append: Simply merge all paths without boolean operations (default) |
| `union` | Union: Merge all shape coverage areas |
| `intersect` | Intersect: Keep only overlapping areas of all shapes |
| `xor` | XOR: Keep non-overlapping areas |
| `difference` | Difference: Subtract subsequent shapes from first shape |

**Important Behavior**:
- MergePath **clears all previously accumulated Fill and Stroke effects** in the current scope; only the merged path remains in the geometry list
- Current transformation matrices of shapes are applied during merge
- Merged shape's transformation matrix resets to identity matrix

**Example**:

> [Sample](samples/merge_path.pagx)

### 6.5 Text Modifiers

Text modifiers transform individual glyphs within text.

#### 6.5.1 Text Modifier Processing

When a text modifier is encountered, **all glyph lists** accumulated in the context are combined into a unified glyph list for the operation:

```xml
<TextBox left="100" top="50" width="200" height="100" textAlign="center">
  <Text text="Hello " fontFamily="Arial" fontSize="24"/>
  <Text text="World" fontFamily="Arial" fontSize="24"/>
  <TextModifier position="0,-5"/>
  <Fill color="#333333"/>
</TextBox>
```

#### 6.5.2 Text to Shape Conversion

When text encounters a shape modifier, it is forcibly converted to shape paths:

```
Text Element           Shape Modifier          Subsequent Modifiers
┌──────────┐          ┌──────────┐
│   Text   │          │ TrimPath │
└────┬─────┘          │RoundCorn │
     │                │MergePath │
     │ Accumulated    └────┬─────┘
     │ Glyph List          │
     ▼                     │ Triggers Conversion
┌──────────────┐           │
│ Glyph List   │───────────┼──────────────────────┐
│ [H,e,l,l,o]  │           │                      │
└──────────────┘           ▼                      ▼
                  ┌──────────────┐      ┌──────────────────┐
                  │ Merged into  │      │ Emoji Discarded  │
                  │ Single Path  │      │ (Cannot convert) │
                  └──────────────┘      └──────────────────┘
                           │
                           │ Subsequent text modifiers no longer effective
                           ▼
                  ┌──────────────┐
                  │ TextModifier │ → Skipped (Already Path)
                  └──────────────┘
```

**Conversion Rules**:

1. **Trigger Condition**: Conversion triggered when text encounters TrimPath, RoundCorner, or MergePath
2. **Merge into Single Path**: All glyphs of one Text merge into **one** Path, not one independent Path per glyph
3. **Emoji Loss**: Emoji cannot be converted to path outlines; discarded during conversion
4. **Irreversible Conversion**: After conversion becomes pure Path; subsequent text modifiers have no effect on it

**Example**:

```xml
<Group>
  <Text fontFamily="Arial" fontSize="24"><![CDATA[Hello 😀]]></Text>
  <TrimPath start="0" end="0.5"/>
  <TextModifier position="0,-10"/>
  <Fill color="#333333"/>
</Group>
```

#### 6.5.3 TextModifier

Applies transforms and style overrides to glyphs within selected ranges. TextModifier may contain multiple RangeSelector child elements.

```xml
<TextModifier anchor="0,0" position="0,0" rotation="0" scale="1,1" skew="0" skewAxis="0" alpha="1" fillColor="#FF0000" strokeColor="#000000" strokeWidth="1">
  <RangeSelector start="0" end="0.5" shape="rampUp"/>
  <RangeSelector start="0.5" end="1" shape="rampDown"/>
</TextModifier>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `anchor` | Point | 0,0 | Anchor point offset, relative to glyph's default anchor position. Each glyph's default anchor is at `(advance × 0.5, 0)`, the horizontal center at baseline |
| `position` | Point | 0,0 | Position offset |
| `rotation` | float | 0 | Rotation |
| `scale` | Point | 1,1 | Scale |
| `skew` | float | 0 | Skew amount in degrees along the skewAxis direction |
| `skewAxis` | float | 0 | Skew axis angle in degrees; defines the direction along which skewing is applied |
| `alpha` | float | 1 | Opacity |
| `fillColor` | Color | - | Fill color override |
| `strokeColor` | Color | - | Stroke color override |
| `strokeWidth` | float | - | Stroke width override |

**Selector Calculation**:
1. Calculate selection range based on RangeSelector's `start`, `end`, `offset` (supports any decimal value; automatically wraps when exceeding [0,1] range)
2. Calculate raw influence value (0~1) for each glyph based on `shape`, then multiply by `weight`
3. Combine multiple selectors according to `mode`, then clamp the combined result to [-1, 1]

```
factor = clamp(combine(rawInfluence₁ × weight₁, rawInfluence₂ × weight₂, ...), -1, 1)
```

**Transform Application**:

Position and rotation are applied linearly with factor. Transforms are applied in the following order:

1. Translate to negative anchor (`translate(-anchor × factor)`)
2. Scale from identity (`scale(1 + (scale - 1) × factor)`)
3. Skew (`skew(skew × factor, skewAxis)`)
4. Rotate (`rotate(rotation × factor)`)
5. Translate back to anchor (`translate(anchor × factor)`)
6. Translate to position (`translate(position × factor)`)

Opacity uses the absolute value of factor:

```
alphaFactor = 1 + (alpha - 1) × |factor|
finalAlpha = originalAlpha × max(0, alphaFactor)
```

**Color Override**:

Color override uses the absolute value of `factor` for alpha blending:

```
blendFactor = overrideColor.alpha × |factor|
finalColor = blend(originalColor, overrideColor, blendFactor)
```

**Example**:

> [Sample](samples/text_modifier.pagx)

#### 6.5.4 RangeSelector

Range selectors define the glyph range and influence degree for TextModifier.

```xml
<RangeSelector start="0" end="1" offset="0" unit="percentage" shape="square" easeIn="0" easeOut="0" mode="add" weight="1" randomOrder="false" randomSeed="0"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `start` | float | 0 | Selection start |
| `end` | float | 1 | Selection end |
| `offset` | float | 0 | Selection offset |
| `unit` | SelectorUnit | percentage | Unit |
| `shape` | SelectorShape | square | Shape |
| `easeIn` | float | 0 | Ease in amount |
| `easeOut` | float | 0 | Ease out amount |
| `mode` | SelectorMode | add | Combine mode |
| `weight` | float | 1 | Selector weight |
| `randomOrder` | bool | false | Random order |
| `randomSeed` | int | 0 | Random seed |

**SelectorUnit**:

| Value | Description |
|-------|-------------|
| `index` | Index: Calculate range by glyph index |
| `percentage` | Percentage: Calculate range by percentage of total glyphs |

**SelectorShape**:

| Value | Description |
|-------|-------------|
| `square` | Square: 1 within range, 0 outside |
| `rampUp` | Ramp Up: Linear increase from 0 to 1 |
| `rampDown` | Ramp Down: Linear decrease from 1 to 0 |
| `triangle` | Triangle: 1 at center, 0 at edges |
| `round` | Round: Sinusoidal transition |
| `smooth` | Smooth: Smoother transition curve |

**SelectorMode**:

| Value | Description |
|-------|-------------|
| `add` | Add: `result = a + b` |
| `subtract` | Subtract: `result = b ≥ 0 ? a × (1 − b) : a × (−1 − b)` |
| `intersect` | Intersect: `result = a × b` |
| `min` | Min: `result = min(a, b)` |
| `max` | Max: `result = max(a, b)` |
| `difference` | Difference: `result = |a − b|` |

#### 6.5.5 TextPath

Arranges text along a specified path. The path can reference a PathData defined in Resources, or use
inline path data. TextPath uses a baseline (a straight line defined by baselineOrigin and
baselineAngle) as the text's reference line: glyphs are mapped from their positions along this
baseline onto corresponding positions on the path curve, preserving their relative spacing and
offsets. When forceAlignment is enabled, original glyph positions are ignored and glyphs are
redistributed evenly to fill the available path length.

> [Sample](samples/text_path.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `path` | string/idref | (required) | SVG path data or PathData resource reference "@id" |
| `baselineOrigin` | Point | 0,0 | Baseline origin, the starting point of the text reference line |
| `baselineAngle` | float | 0 | Baseline angle in degrees, 0 for horizontal, 90 for vertical |
| `firstMargin` | float | 0 | Start margin |
| `lastMargin` | float | 0 | End margin |
| `perpendicular` | bool | true | Perpendicular to path |
| `reversed` | bool | false | Reverse direction |
| `forceAlignment` | bool | false | Force stretch text to fill path |

**Baseline**:
- `baselineOrigin`: The starting point of the baseline in the TextPath's local coordinate space
- `baselineAngle`: The angle of the baseline in degrees. 0 means a horizontal baseline (text flows left to right along X axis), 90 means a vertical baseline (text flows top to bottom along Y axis)
- Each glyph's distance along the baseline determines where it lands on the curve, and its perpendicular offset from the baseline is preserved as a perpendicular offset from the curve

**Margins**:
- `firstMargin`: Start margin (offset inward from path start)
- `lastMargin`: End margin (offset inward from path end)

**Force Alignment**:
- When `forceAlignment="true"`, glyphs are laid out consecutively using their advance widths, then spacing is adjusted proportionally to fill the path region between firstMargin and lastMargin

**Glyph Positioning**:
1. Calculate glyph center position on path
2. Get path tangent direction at that position
3. If `perpendicular="true"`, rotate glyph perpendicular to path

**Closed Paths**: For closed paths, glyphs exceeding the range wrap to the other end of the path.

#### 6.5.6 TextBox

TextBox is a text layout container that inherits from Group. It applies typography to its child Text elements. TextBox re-layouts all glyph positions according to its layout dimensions (`width`/`height`) and alignment settings. The layout results are written into each Text element's GlyphRun data with inverse-transform compensation, so that Text's own position and parent Group transforms remain effective in the rendering pipeline. The first line is positioned using the line-box model: the line box near edge is aligned to the near edge of the text area, and the baseline is placed at `halfLeading + ascent` from the near edge, where `halfLeading = (lineHeight - metricsHeight) / 2` and `metricsHeight = ascent + descent + leading` from the font metrics. Following CSS Writing Modes conventions, `lineHeight` is a logical property that always applies to the block-axis dimension of a line box. In vertical mode, it controls the column width rather than the line height. Columns are spaced by `lineHeight` (center-to-center distance). When `lineHeight` is 0 (auto), the column width is calculated from font metrics (ascent + descent + leading), same as horizontal auto line height. Columns flow from right to left.

TextBox is a **pre-layout-only** node: it is processed during the typesetting stage before rendering and is not instantiated in the render tree. If all child Text elements already contain embedded GlyphRun data, the TextBox is skipped during typesetting. However, the TextBox node should still be retained even when embedded GlyphRun data and fonts are present, as design tools may read its layout attributes (`width`, `height`, `textAlign`, `paragraphAlign`, `lineHeight`, `wordWrap`, `overflow`, etc.) for editing purposes.

As a container, TextBox processes its child Text elements and text modifiers (TextModifier, TextPath, etc.) in an isolated scope. Text elements inside a TextBox are laid out by the TextBox's typography settings first; subsequent text modifiers within the TextBox then operate on those layout results. TextBox only affects the **initial layout** of Text elements — it determines glyph positions before the text modifier chain begins.

> [Sample](samples/text_box.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `textAlign` | TextAlign | start | Text alignment along the inline direction |
| `paragraphAlign` | ParagraphAlign | near | Paragraph alignment along the block-flow direction |
| `writingMode` | WritingMode | horizontal | Layout direction |
| `lineHeight` | float | 0 | Line height in pixels. 0 means auto (calculated from font metrics: ascent + descent + leading). Following CSS Writing Modes conventions, this is a logical property: in vertical mode it controls column width |
| `wordWrap` | bool | true | Enable automatic word wrapping at the box width boundary (horizontal mode) or height boundary (vertical mode). Has no effect when that dimension is NaN |
| `overflow` | Overflow | visible | Overflow behavior when text exceeds the box height (horizontal mode) or width (vertical mode). Has no effect when that dimension is NaN |

TextBox inherits all Group attributes (`position`, `anchor`, `rotation`, `scale`, `skew`, `skewAxis`, `alpha`, `padding`) and constraint attributes (see §4.3). For TextBox, `width`/`height` default to NaN (no boundary, auto-sizing); NaN means no boundary in that dimension, which may cause `wordWrap` or `overflow` to have no effect. The `padding` attribute insets the text layout area and the constraint reference frame for non-Text child elements. The `position` attribute specifies the top-left corner of the text area in the parent coordinate system. Prefer constraint attributes (`left`/`top`) for positioning — when constraints are set, `position` is computed automatically.

**TextAlign (Text Alignment)**:

| Value | Description |
|-------|-------------|
| `start` | Start alignment |
| `center` | Center alignment |
| `end` | End alignment |
| `justify` | Justified (last line start-aligned) |

**ParagraphAlign (Paragraph Alignment)**:

Aligns text lines or columns along the block-flow direction. Uses direction-neutral names (Near/Far instead of Top/Bottom) that work correctly for both horizontal and vertical writing modes. In horizontal mode this controls vertical positioning; in vertical mode this controls horizontal positioning.

| Value | Description |
|-------|-------------|
| `near` | Near-edge alignment (top in horizontal mode, right in vertical mode) using the line-box model. The first line box's near edge is aligned to the near edge of the text area. The baseline is positioned at `halfLeading + ascent` from the near edge, where `halfLeading = (lineHeight - metricsHeight) / 2`. |
| `middle` | Middle alignment. The total text block size (sum of all line heights/column widths) is centered within the corresponding box dimension. |
| `far` | Far-edge alignment (bottom in horizontal mode, left in vertical mode). The last line box's far edge is aligned to the far edge of the text area. |

**WritingMode (Layout Direction)**:

| Value | Description |
|-------|-------------|
| `horizontal` | Horizontal text |
| `vertical` | Vertical text (columns arranged right-to-left, traditional CJK vertical layout) |

**Overflow (Overflow Behavior)**:

| Value | Description |
|-------|-------------|
| `visible` | Text exceeding box boundaries is still rendered (default) |
| `hidden` | Lines that exceed the box height (horizontal mode) or columns that exceed the box width (vertical mode) are discarded entirely. Partial lines/columns are never shown. Has no effect when that dimension is NaN |

#### 6.5.7 Rich Text

Rich text is achieved through multiple Text elements within a TextBox, each wrapped in a Group with independent Fill/Stroke styles. TextBox provides unified typography.

> [Sample](samples/rich_text.pagx)

**Note**: Each Group's Text + Fill/Stroke defines a text segment with independent styling. TextBox contains all segments as children and treats them as a single unit for typography, enabling auto-wrapping and alignment.

### 6.6 Repeater

Repeater duplicates accumulated content and rendered styles, applying progressive transforms to each copy. Repeater affects both Paths and glyph lists simultaneously, and does not trigger text-to-shape conversion.

```xml
<Repeater copies="5" offset="1" order="belowOriginal" anchor="0,0" position="50,0" rotation="0" scale="1,1" startAlpha="1" endAlpha="0.2"/>
```

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `copies` | float | 3 | Number of copies |
| `offset` | float | 0 | Start offset |
| `order` | RepeaterOrder | belowOriginal | Stacking order |
| `anchor` | Point | 0,0 | Anchor point |
| `position` | Point | 100,100 | Position offset per copy |
| `rotation` | float | 0 | Rotation per copy |
| `scale` | Point | 1,1 | Scale per copy |
| `startAlpha` | float | 1 | First copy opacity |
| `endAlpha` | float | 1 | Last copy opacity |

**Transform Calculation** (i-th copy, i starts from 0):
```
progress = i + offset
```

Transforms are applied in the following order:

1. Translate to negative anchor (`translate(-anchor)`)
2. Scale exponentially (`scale(scale^progress)`)
3. Rotate linearly (`rotate(rotation × progress)`)
4. Translate linearly (`translate(position × progress)`)
5. Translate back to anchor (`translate(anchor)`)

**Opacity Interpolation**:
```
maxCount = ceil(copies)
t = progress / maxCount
alpha = lerp(startAlpha, endAlpha, t)
// For the last copy, alpha is further multiplied by the fractional part of copies (see below)
```

**RepeaterOrder**:

| Value | Description |
|-------|-------------|
| `belowOriginal` | Copies below original. Index 0 on top |
| `aboveOriginal` | Copies above original. Index N-1 on top |

**Fractional Copy Count**:

When `copies` is a decimal (e.g., `3.5`), partial copies are achieved through **semi-transparent blending**:

1. **Geometry copying**: Shapes and text geometry are copied by `ceil(copies)` (i.e., 4); the geometry itself is not scaled or clipped
2. **Opacity adjustment**: The last copy's opacity is multiplied by the fractional part (e.g., 0.5), producing semi-transparent effect
3. **Visual effect**: Simulates partial copies through opacity gradation

**Example**: When `copies="2.3"`:
- Copy 3 complete geometry copies
- Copies 1, 2 render normally
- Copy 3's opacity × 0.3, rendering semi-transparent

**Edge Cases**:
- `copies < 0`: No operation performed
- `copies = 0`: Clear all accumulated content and rendered styles

**Repeater Characteristics**:
- **Simultaneous effect**: Copies all accumulated Paths and glyph lists
- **Preserve text attributes**: Glyph lists retain glyph information after copying; subsequent text modifiers can still affect them
- **Copy rendered styles**: Also copies already rendered fills and strokes

> [Sample](samples/repeater.pagx)

### 6.7 Group

Group is a VectorElement container with transform properties.

> [Sample](samples/group.pagx)

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `anchor` | Point | 0,0 | Anchor point "x,y" |
| `position` | Point | 0,0 | Position "x,y", computed from constraint attributes when set. Prefer constraint attributes (`left`/`top`) for positioning |
| `rotation` | float | 0 | Rotation angle |
| `scale` | Point | 1,1 | Scale "sx,sy" |
| `skew` | float | 0 | Skew amount |
| `skewAxis` | float | 0 | Skew axis angle |
| `alpha` | float | 1 | Opacity 0~1 |
| `padding` | float or "t,r,b,l" | 0 | Insets the constraint reference frame for child elements. Supports single value (uniform), two values (vertical,horizontal), four values (top,right,bottom,left) |

Group supports all constraint attributes (see §4.3).

#### Transform Order

Transforms are applied in the following order:

1. Translate to negative anchor point (`translate(-anchor)`)
2. Scale (`scale`)
3. Skew (`skew` along `skewAxis` direction)
4. Rotate (`rotation`)
5. Translate to position (`translate(position)`)

**Skew Transform**:

Skew is applied in the following order:

1. Rotate to skew axis direction (`rotate(skewAxis)`)
2. Shear along X axis (`shearX(tan(skew))`)
3. Rotate back (`rotate(-skewAxis)`)

#### Scope Isolation

Groups create isolated scopes for geometry accumulation and rendering:

- Geometry elements within the group accumulate only within the group
- Painters within the group only render geometry accumulated within the group
- Modifiers within the group only affect geometry accumulated within the group
- The group's transform matrix applies to all content within the group
- The group's `alpha` property applies to all rendered content within the group

**Geometry Accumulation Rules**:

- **Painters do not clear geometry**: After Fill and Stroke render, the geometry list remains unchanged; subsequent painters can still render the same geometry
- **Child Group geometry propagates upward**: After a child Group completes, its geometry accumulates to the parent scope; painters at the end of the parent can render all child Group geometry
- **Sibling Groups do not affect each other**: Each Group creates an independent accumulation starting point; it cannot see geometry from subsequent sibling Groups
- **Isolate rendering scope**: Painters within a Group can only render geometry accumulated up to the current position, including this group and completed child Groups
- **Layer is accumulation boundary**: Geometry propagates upward until reaching a Layer boundary; it does not pass across Layers

**Example 1 - Basic Isolation**:
> [Sample](samples/group_isolation.pagx)

**Example 2 - Child Group Geometry Propagates Upward**:
> [Sample](samples/group_propagation.pagx)

#### Multiple Fills and Strokes

Since painters do not clear the geometry list, the same geometry can have multiple Fills and Strokes applied consecutively.

**Example 1 - Multiple Fills**:
> [Sample](samples/multiple_fills.pagx)

**Example 2 - Multiple Strokes**:
> [Sample](samples/multiple_strokes.pagx)

**Rendering Order**: Multiple painters render in document order; those appearing earlier are below.

---

## 7. Import Directives

Import directives embed external content (currently SVG) into a PAGX file. They are **not
rendered directly** — they must be resolved into native PAGX nodes by `pagx resolve`
before the file can be rendered or validated.

### 7.1 Inline SVG

A `<Layer>` may contain an `<svg>` element as a direct child. The parser reads only the
`<svg>` root node and treats it as opaque external content — child nodes of `<svg>` are
not expanded or validated as PAGX nodes.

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

### 7.2 External Import

The `import` attribute on a `<Layer>` references an external file to be imported. The format
is inferred from the file extension. When the extension is ambiguous, the `importFormat`
attribute can be used to explicitly specify the format.

#### Attributes

| Attribute | Type | Default | Required | Description |
|-----------|------|---------|----------|-------------|
| `import` | string | — | No | Path to an external file, relative to the PAGX file. |
| `importFormat` | string | — | No | Force input format (e.g., `svg`). When omitted, inferred from the `import` file extension. |

```xml
<Layer id="logoIcon" centerX="0" centerY="0" import="assets/logo.svg"/>

<!-- Explicit format when extension is ambiguous -->
<Layer id="icon" centerX="0" centerY="0" import="assets/drawing.xml" importFormat="svg"/>
```

### 7.3 Resolution

The `pagx resolve` command processes all import directives in a PAGX file:

1. For each Layer with an inline `<svg>` child or an `import` attribute, reads the
   content (inline element or external file)
2. Converts the SVG content into native PAGX nodes (e.g., SVG elements become Rectangle,
   Ellipse, Path, Fill, Stroke, Group nodes)
3. Replaces the `<svg>` element or removes the `import`/`importFormat` attributes, and
   inserts the converted nodes as children of the Layer
4. If the Layer has explicit `width` and `height`, content is uniformly scaled to fit
   within those dimensions (centered, preserving aspect ratio). If the Layer has no explicit
   size, sets `width` and `height` from the source dimensions (e.g., SVG `viewBox`
   or `width`/`height` attributes)
5. Inserts a comment in the Layer's children indicating the original source:
    - Inline SVG: `<!-- Resolved from: inline svg -->`
    - External file: `<!-- Resolved from: assets/logo.svg -->`

After resolution, the file contains only native PAGX nodes — no `<svg>` elements or
`import` attributes remain.

#### Tool Behavior

Tools that process PAGX files handle unresolved import directives as follows:

- **`pagx verify`**: Automatically resolves all imports before checking. If resolve fails, reports the error.
- **`pagx render`**: Reports error — `unresolved import`, refuses to render.

---

## 8. Animation System

PAGX animation system consists of two parts: keyframe-based Animations and input-driven StateMachines. Animations are named timelines composed of objects, channels, and keyframes; StateMachines are state graphs composed of states, transitions, and conditions. Both are declared in the `<Animations>` container and referenced by `<Timelines>` entries on Layers (`<Animation ref="@id"/>` or `<StateMachine ref="@id"/>` drivers) to drive property changes on nodes inside the referenced composition at runtime.

### 8.1 Animation

#### 8.1.1 Animation Overview

`<Animation>` defines a named timeline. It is declared inside an `<Animations>` container (either at the document level or inside a Composition) and identified by `id`, which must be unique within the owning scope. Animations are activated in one of two ways:

- **Top-level scope** — an `<Animations>` container placed directly under the Document or Composition applies its animations to nodes in the same scope without needing `<Timelines>`. This is the simpler pattern when a scope owns its animations.
- **Layer-driven scope** — a Layer references an external Composition via `composition="@id"` and attaches a `<Timelines>` child element to mount a specific Animation or StateMachine on that instance. This is how animations are bound to nested Compositions.

The `ref` attribute on `<Animation ref="@id"/>` (or `<StateMachine ref="@id"/>`) inside `<Timelines>` selects the timeline to mount.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `id` | string | (required) | Unique identifier, referenced from Layer `<Timelines>` |
| `duration` | Frame | 0 | Total animation length in frames |
| `frameRate` | float | 60 | Frame rate (frames per second) |
| `loop` | LoopMode | once | Behavior after reaching the end |

**LoopMode** controls how an Animation repeats after reaching its end:

| Mode | Description |
|------|-------------|
| `once` | Plays once and stops at the final frame |
| `loop` | Restarts from the beginning each time it reaches the end |
| `pingPong` | Plays forward to the end, then backward to the start, and repeats |

**Child Elements**:

| Element | Description |
|---------|-------------|
| `<Object>` | An animation object grouping channels that target a single node |

**Example**: a complete animation definition.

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

#### 8.1.2 Object

`<Object>` groups the animated channels that target a single node. Each object binds to one target node (identified by `target`) and carries a set of `<Channel>` elements whose keyframes drive that node over time.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `target` | string | (required) | The id of the target node, e.g. `"titleLayer"` |

**Child Elements**:

| Element | Description |
|---------|-------------|
| `<Channel>` | A typed channel with keyframes driving a single property on the target node |

**Example**: a typical Object with Channel and Key definitions.

```xml
<Object target="slidingBar">
  <Channel name="x" type="float">
    <Key time="0" value="20" interpolation="bezier"/>
    <Key time="60" value="360" interpolation="bezier"/>
    <Key time="120" value="20"/>
  </Channel>
</Object>
```

#### 8.1.3 Channel (`<Channel>`)

`<Channel>` defines a property that changes over time on a target node. Each channel carries a `name` (the property to drive, e.g. `"x"`, `"y"`, `"alpha"`, `"visible"`, `"size.width"`, `"position.x"`, or painter channels such as `"color"` on a `Fill` / `Stroke` node) and a list of keyframes stored as `<Key>` child elements.

The `type` attribute specifies the value type this channel carries. The schema enumerates the canonical forms below; the importer additionally accepts these aliases for backward compatibility: `number` (→ `float`), `enum` (→ `int`), `text` (→ `string`), `imageRef` (→ `image`).

| `type` value | Description |
|--------------|-------------|
| `float` | Numeric scalar (opacity, scale, rotation, etc.) |
| `bool` | Boolean toggle |
| `int` | Integer value |
| `string` | Text value |
| `image` | Image resource reference |
| `color` | Color value (RGBA) |
| `matrix` | 2D transform matrix |
| `matrix3D` | 4×4 transform matrix (16 values, column-major); keyframes must be finite and invertible |

If `type` is omitted, it is inferred from the first `<Key>` value (color → bool → image → 16-number `matrix3D` → int → float → string).

```xml
<Channel name="alpha" type="float">
  <Key time="0" value="0" interpolation="linear"/>
  <Key time="30" value="1" interpolation="linear"/>
</Channel>
```

#### 8.1.4 Keyframes (Key)

A keyframe holds a property value at a specific time, together with how it transitions to the next keyframe and optional bezier control handles. Supported value types are `float`, `bool`, `int`, `string`, `image`, `color`, `matrix`, and `matrix3D`.

**Frame**: `Frame` is a frame index. `ZeroFrame = 0` is the first frame of any animation.

**KeyframeInterpolationType** determines how a keyframe's value transitions to the next:

| Type | Description |
|------|-------------|
| `None` | No interpolation; holds value until the next keyframe (same as Hold) |
| `Linear` | Linear interpolation between this keyframe and the next |
| `Bezier` | Cubic bezier easing using `bezierOut` and the next keyframe's `bezierIn` handles |
| `Hold` | Holds value until the next keyframe, then jumps |
| `Spring` | Physics-based easing. `normalized-v1` uses `springBounce` with the segment normalized to one time unit; `physical-v1` uses `springStiffness`, `springDamping` and `springMass` over the segment's real duration (frames divided by the animation frame rate) |

**Perspective interpolation**: a `Layer`'s `perspective` reaches the renderer as the projection coefficient `-1/d`, so its keyframes interpolate that coefficient rather than the distance — a distance animating from 1000 to 200 passes through about 333 at the midpoint instead of 600. This is how a browser interpolates the `perspective()` transform function of a CSS keyframe animation, and it keeps the projection tightening at a constant rate. The easing applies to the coefficient, so `Linear`, `Bezier` and `Hold` keep their meaning. A distance of 0 means no projection, which is the coefficient 0, i.e. the infinite-distance end of that space, so it blends continuously with a finite distance: mixing 0 with 200 halfway yields 400 rather than snapping to a near camera. A negative distance is not a projection either: a keyframe holding one reads as no projection. This is a PAGX convention rather than an exact copy of the browser behavior — a browser drops the invalid declaration and falls back to the element's static distance, while PAGX does not read the static attribute here, so a Layer that also sets a static `perspective` still renders without projection while such a keyframe applies. Every other channel interpolates its values.

**Key attributes**:

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `time` | Frame | `0` | The frame position of this keyframe |
| `value` | determined by Channel `type` | type default | The property value at this frame |
| `interpolation` | KeyframeInterpolationType | `Linear` | How the value transitions to the next keyframe |
| `bezierIn` | string | — | Cubic bezier ease-in control point, format `"x,y"`; only used in `Bezier` mode |
| `bezierOut` | string | — | Cubic bezier ease-out control point, format `"x,y"`; only used in `Bezier` mode |
| `springBounce` | decimal | — | Damping control in `[-0.5, 1]`; required for `springModel="normalized-v1"`. Figma exposes `[0, 1]`; negative values are an overdamped extension. `0` is critically damped, positive values overshoot, negative values approach without overshooting |
| `springStiffness` | decimal | — | Spring stiffness, greater than 0; required for `springModel="physical-v1"` |
| `springDamping` | decimal | — | Viscous damping coefficient, greater than or equal to 0; required for `physical-v1`. `0` is undamped |
| `springMass` | decimal | — | Oscillating mass, greater than 0; required for `springModel="physical-v1"` |
| `springModel` | string | `normalized-v1` | `normalized-v1` or `physical-v1`; selects the parameter set and parameter-to-curve mapping. Only used in `Spring` mode |

**ImageRef**: A special value for image-typed properties. It references an image resource by id, allowing keyframes to show different images at different times.

**Example**: keyframes with various interpolation modes.

```xml
<Channel name="alpha" type="float">
  <Key time="0" value="0" interpolation="bezier" bezierOut="0.2,0,0.4,1"/>
  <Key time="30" value="1" interpolation="linear"/>
  <Key time="60" value="0" interpolation="hold"/>
</Channel>
```

Spring parameters belong to the keyframe that starts the eased segment:

```xml
<Channel name="y" type="float">
  <Key time="0" value="100" interpolation="spring" springBounce="0.35"/>
  <Key time="60" value="0"/>
</Channel>
```

Physical springs evaluate over the segment's real duration:

```xml
<Channel name="y" type="float">
  <Key time="0" value="100" interpolation="spring" springModel="physical-v1"
       springStiffness="120" springDamping="18" springMass="1"/>
  <Key time="60" value="0"/>
</Channel>
```

### 8.2 State Machine

#### 8.2.1 State Machine Overview

PAGX state machines provide an alternative to keyframe-based animation for scenarios where the timeline behavior depends on external inputs at runtime. Instead of pre-scripting every transition via keyframes, a state machine defines states (each bound to an Animation or empty), transitions conditioned on input values, and crossfade parameters for smooth switching.

`<StateMachine>` defines the state graph. It is declared inside an `<Animations>` container and identified by `id`, and referenced from a Layer's `<Timelines>` via `<StateMachine ref="@id"/>`. It declares **inputs** (named ports that host code feeds values into) and **regions** (parallel state charts). Each region owns its own states and transitions and advances independently — based on the orthogonal-region concept from UML state machines, this avoids combinatorial state explosion when modeling independent behavioral dimensions. See the code examples in §8.2.5–8.2.6. A playable state machine sample is not yet available (see the note below).

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `id` | string | (required) | Unique identifier, referenced from Layer `<Timelines>` |

**Child Elements**:

| Element | Description |
|---------|-------------|
| `<Inputs>` | Container for input port declarations (§8.2.2) |
| `<StateRegion>` | A parallel orthogonal state region (§8.2.3); may appear multiple times |

#### 8.2.2 Input (`<Input>`)

`<Input>` declares a named input port on the state machine. Inputs are shared by all regions and referenced by `<Condition>` elements in transitions. Host code feeds runtime values into these ports to trigger state changes.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `name` | string | (required) | Input name, referenced by `<Condition>`. Unique within the owning StateMachine |
| `type` | StateMachineInputType | (required) | The value kind of this input |

**StateMachineInputType**:

| Type | Description |
|------|-------------|
| `bool` | Persistent boolean. Used with `equal` / `notEqual` conditions |
| `number` | Persistent numeric. Used with `equal` / `notEqual` / `lessThan` / `lessThanOrEqual` / `greaterThan` / `greaterThanOrEqual` |
| `trigger` | One-shot event. Fired by host code, consumed at most once per region per advance, then cleared |

Type-specific attributes:

| Attribute | Applicable Types | Default | Description |
|-----------|-----------------|---------|-------------|
| `default` | bool, number | `false` / `0` | Initial value; interpreted as boolean for `bool` type, numeric for `number` type |

**Example**: declaring three inputs of different types.

```xml
<StateMachine id="playerControl">
  <Inputs>
    <Input name="isPlaying" type="bool" default="false"/>
    <Input name="speed" type="number" default="1.0"/>
    <Input name="tap" type="trigger"/>
  </Inputs>
</StateMachine>
```

#### 8.2.3 StateRegion (`<StateRegion>`)

`<StateRegion>` is one orthogonal region of a StateMachine. It owns an independent set of states, transitions, and its own initial state. All regions advance in parallel.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `name` | string | — | Region name, unique within the owning StateMachine |
| `initialState` | string | (required) | The name of the state this region enters on start |

**Child Elements**:

| Element | Description |
|---------|-------------|
| `<States>` | Container for the region's states (§8.2.4) |
| `<Transitions>` | Container for the region's transitions (§8.2.5) |

#### 8.2.4 State

`<State>` represents a single state within a `StateRegion`. A state binds to an Animation via the `animation` attribute, or omits it to act as an empty control-flow state.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `name` | string | (required) | State name, unique within the owning StateRegion. Referenced by `from`/`to` in transitions |
| `animation` | idref | — | The id of the Animation to play while active, prefixed with `@`. Omit for an empty control-flow state |

**Example**: an idle state that plays an animation, and an empty waiting state.

```xml
<State name="idle" animation="@animIdle"/>

<State name="waiting"/>
```

#### 8.2.5 Transition

`<Transition>` describes a directed edge between two states, with conditions that gate it and crossfade parameters for switching. All conditions must hold (AND) for the transition to trigger.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `from` | string | (required) | Source state name, or `"any"` to match any state in the region |
| `to` | string | (required) | Destination state name |
| `duration` | Frame | 0 | Crossfade duration in frames; 0 means an immediate cut |
| `frameRate` | float | 60 | Frame rate for converting `duration` to crossfade time |
| `interpolation` | KeyframeInterpolationType | `linear` | Crossfade weight interpolation curve |
| `bezierOut` | string | — | Bezier ease-out handle, format `"x,y"` (only when `interpolation="bezier"`) |
| `bezierIn` | string | — | Bezier ease-in handle, format `"x,y"` (only when `interpolation="bezier"`) |
| `springBounce` | decimal | — | Damping control in `[-0.5, 1]`; required when `interpolation="spring"` and `springModel="normalized-v1"` |
| `springStiffness` | decimal | — | Spring stiffness, greater than 0; required when `interpolation="spring"` and `springModel="physical-v1"` |
| `springDamping` | decimal | — | Viscous damping coefficient, greater than or equal to 0; required for `springModel="physical-v1"` |
| `springMass` | decimal | — | Oscillating mass, greater than 0; required for `springModel="physical-v1"` |
| `springModel` | string | `normalized-v1` | Spring parameter-to-curve mapping: `normalized-v1` or `physical-v1` (only when `interpolation="spring"`) |
| `earlyExit` | bool | false | If `true`, this transition may interrupt an in-progress crossfade |
| `pauseOnExit` | bool | false | If `true`, the source state's animation freezes when the transition begins; otherwise it keeps advancing while fading out |

**Child Elements**:

| Element | Description |
|---------|-------------|
| `<Condition>` | A condition gating this transition (§8.2.6); an empty list means always allowed |

#### 8.2.6 Condition (`<Condition>`)

`<Condition>` tests an input value against a reference value using a comparison operator.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `input` | string | (required) | The name of the input to test |
| `op` | TransitionConditionOp | `equal` | Comparison operator (must be compatible with the input's type) |
| `value` | string | — | Reference value. For `bool` inputs: `"true"` or `"false"`. For `number` inputs: a numeric string (e.g. `"0.5"`). Omitted for `trigger` inputs |

**TransitionConditionOp** and compatible input types:

| Operator | Compatible Types | Description |
|----------|-----------------|-------------|
| `equal` | bool, number | Input equals reference value |
| `notEqual` | bool, number | Input does not equal reference value |
| `lessThan` | number | Input is less than reference value |
| `lessThanOrEqual` | number | Input is less than or equal to reference value |
| `greaterThan` | number | Input is greater than reference value |
| `greaterThanOrEqual` | number | Input is greater than or equal to reference value |
| `trigger` | trigger | Input has been fired and not yet consumed in this region |

**Example**: transitions with crossfade and conditions.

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

> **Note**: A playable state machine sample is not yet available. The playground currently cannot inject input values to advance state machines, so state transitions cannot be triggered in that environment. Once host-side input injection is supported, a complete `state_machine.pagx` sample covering states, transitions, conditions, and all input types will be added.

### 8.3 Layer Timeline References

Using the `composition` attribute, a Layer can import an external PAGX file as a Composition into the current document. A Layer referencing a Composition may declare a `<Timelines>` child element to attach animations or state machines. Each entry selects the timeline kind through the element name:

| Element | Description |
|---------|-------------|
| `<Animation ref="@id"/>` | Attaches a keyframe-driven Animation timeline |
| `<StateMachine ref="@id"/>` | Attaches a state-driven StateMachine timeline |

#### 8.3.1 AnimationTimeline

**Driver attributes** (on `<Animation>` inside `<Timelines>`):

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `ref` | idref | (required) | The id of the referenced Animation, prefixed with `@` |
| `playing` | bool | true | Initial playing state; set to `false` to start paused |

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

#### 8.3.2 StateMachineTimeline

**Driver attributes** (on `<StateMachine>` inside `<Timelines>`):

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `ref` | idref | (required) | The id of the referenced StateMachine, prefixed with `@` |

Unlike an AnimationTimeline, a StateMachineTimeline has no `playing` attribute: the owning Layer enters the state machine's initial states on load, and the state machine advances in response to input changes driven by host code.

```xml
<Layer composition="@controlComp">
  <Timelines>
    <StateMachine ref="@hoverControl"/>
  </Timelines>
</Layer>
```

The referenced `<StateMachine>` is defined in the `<Animations>` container; see §8.2 for its structure. A playable state machine sample is not yet available (see the note at the end of §8.2).

### 8.4 Relationship with Data Binding

If a property is both data-bound (via `DataBind`) and animated, the bound value takes precedence over the animation. You can use this intentionally for state-driven overrides, such as disabling an animated badge through a boolean ViewModel property.

Animations apply on top of layout results, except for `Layer.width` and `Layer.height`, which drive effective size inputs for the playback instance before the shared layout solver runs. Other layout attributes (`layout`, `wrap`, `lineGap`, `lineArrangement`, `gap`, `padding`, `arrangement`, `alignment`, etc.) are resolved before rendering and cannot be animated (and `wrap` / `lineGap` / `lineArrangement` cannot be data-bound either). `Layer.width` / `Layer.height` are not data-bindable: a `DataBind` on either channel is skipped. To change a visible shape size dynamically through data binding, bind a geometry channel such as `Rectangle.size.width`.

### 8.5 Example

The following example demonstrates combining keyframes, channels, and multiple target objects:

> [Sample](samples/animation.pagx)

---

## 9. ViewModel & Data Binding

The ViewModel system lets you drive the UI with data: a ViewModel defines a schema of typed properties, and DataBind connects those properties to node channels. When a ViewModel property value changes, all bound targets are updated automatically.

### 9.1 Overview

A ViewModel is a schema that defines properties with names, types, defaults, and optional constraints. It is typically attached to a Document or Composition (a Document is itself a Composition). Code creates instances from this schema and assigns values. DataBind connects ViewModel properties to node channels using a path syntax (`"$vm.propertyName"`).

Each Layer may set a `vmContext` path to resolve relative DataBind source references within its subtree.

### 9.2 ViewModel

`<ViewModel>` defines a ViewModel schema. It is identified by `id` and can be referenced by Compositions or other ViewModels (a `<Property>` of type `viewModel`). A `<ViewModel>` is declared in `<Resources>` and is attached to a Document or Composition via the `viewModel` attribute. Each container can reference at most one `<ViewModel>`. Multiple `<DataBind>` and `<DataConverter>` elements may appear under the same container.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `id` | string | (required) | Unique identifier |

**Child Elements**:

| Element | Description |
|---------|-------------|
| `<Property>` | A property declaration in declaration order |

**Example**: The following snippet shows how to define ViewModel properties.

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

### 9.3 Property

`<Property>` defines a single property within a ViewModel schema. Its `type` attribute determines which additional attributes are applicable.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `name` | string | (required) | Property name, e.g. `"speed"`, `"title"` |
| `type` | ViewModelPropertyType | (required) | Value type of this property |

**ViewModelPropertyType** values (both PascalCase such as `Number` and lowercase such as `number` are accepted; the exporter always writes PascalCase):

| `type` value | Description |
|--------------|-------------|
| `number` | Numeric value with optional min/max constraints |
| `string` | Text value |
| `boolean` | Boolean value |
| `color` | Color value (RGBA) |
| `image` | Image resource reference |
| `viewModel` | Nested ViewModel instance (references another ViewModel schema via `viewModelRef`) |
| `enum` | Enumerated value with a predefined list of string options |
| `trigger` | Ephemeral trigger (does not support `default`) |

Type-specific attributes:

| Attribute | Applicable Types | Default | Description |
|-----------|-----------------|---------|-------------|
| `default` | number, string, boolean, color, image, enum | see below | Default value; the interpretation depends on `type` (number → float, string → text, boolean → `true`/`false`, color → color literal, image → `@id` reference, enum → option index (starting from 0)) |
| `min` | number | — | Minimum allowed value |
| `max` | number | — | Maximum allowed value |
| `viewModelRef` | viewModel | — | Target ViewModel schema for nested ViewModel properties (must be an `@id` reference) |
| `options` | enum | "" | Allowed string values (comma-separated); each maps to its 0-based index. Literal `,` and `\\` inside an option value must be escaped as `\\,` and `\\\\` |
| `dataConverter` | any | — | Optional `@id` reference to a `<DataConverter>` resource that transforms values before they are applied through a DataBind |

An optional `<DataConverter>` resource can be defined separately and referenced from a `<Property>` via the `dataConverter="@id"` attribute to transform values before they are applied through a DataBind.

### 9.4 DataBind

`<DataBind>` connects a ViewModel property to a channel on a target node. The target should be the concrete node that owns the channel. For example, bind color to a `Fill` node's `color` channel, not to its parent `Layer`.

Each Composition has its own independent binding scope, and only nodes belonging to the same Composition as the DataBind declaration will take effect.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `source` | string | (required) | ViewModel source path, e.g. `"$vm.utilization"`, `"$vm.accent"` |
| `target` | string | (required) | Target node id, e.g. `"@usageFill"`, `"@accentFill"` |
| `channel` | string | (required) | Target channel name, e.g. `"alpha"`, `"visible"`, `"size.width"`, `"color"` |
| `direction` | DataBindDirection | ToTarget | Binding direction |

Use `$vm` as the root of portable binding paths. Do not use a ViewModel schema id as the source root, such as `$playerVM.title`; the `id` identifies the schema resource, while `$vm` identifies the ViewModel instance in use.

**Example: bind status, opacity, width, and color**

The following snippet shows the `$vm` path syntax, the `rangeMapper` converter, and common target-channel combinations.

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

**DataBindDirection** controls the direction in which data flows:

| Direction | Description |
|-----------|-------------|
| `ToTarget` | ViewModel value applied to target node (one-way). Default direction |
| `ToSource` | Target node value written back to ViewModel |
| `TwoWay` | Bidirectional: ViewModel drives target, and target changes sync back |
| `Once` | Applied once on initialization, never updated afterward |

`ToTarget` is the most common pattern. Multiple `ToTarget` bindings sharing one ViewModel property is safe since no write-back occurs. Unless intentional, avoid binding and animating the same channel.

### 9.6 DataConverter

`<DataConverter>` transforms ViewModel property values before they are applied to target nodes. It is declared as a resource with its own `id`, and referenced from a `<Property>` via the `dataConverter="@id"` attribute. Each converter specifies a type and a set of `<Param>` parameters.

| Attribute | Type | Default | Description |
|-----------|------|---------|-------------|
| `id` | string | (required) | Unique identifier |
| `type` | string | (required) | Converter type, e.g. `"secondsToFrames"`, `"priceFormat"` |

**Child Elements**:

| Element | Description |
|---------|-------------|
| `<Param name="..." value="..."/>` | A key-value parameter; interpretation is converter-specific |

Built-in converters:

| Converter | Input | Output | Parameters |
|-----------|-------|--------|------------|
| `secondsToFrames` | number seconds | number frames | `frameRate` (default `30`) |
| `priceFormat` | number | string | `prefix`, `suffix`, `decimals` |
| `rangeMapper` | number | number | `inputMin`, `inputMax`, `outputMin`, `outputMax` |
| `degsToRads` | number degrees | number radians | — |

**Example**: The following snippet shows using `rangeMapper` to map a temperature value to a visible width.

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

### 9.7 Relationship with Animation

When a channel is driven by both a DataBind and an animation, if they fall on the same frame, the animation value is overridden; simultaneous modification should be avoided. Animations apply on top of layout results, except `Layer.width` / `Layer.height`, which are animation-only effective size inputs (not data-bindable). Other layout attributes (`layout`, `wrap`, `lineGap`, `lineArrangement`, `gap`, `padding`, etc.) cannot be animated.

### 9.8 Example

The following example demonstrates ViewModel property definitions, a `rangeMapper` converter, and data bindings for status, opacity, visible width, and color channels.

> [Sample](samples/viewmodel.pagx)

---

## Appendix A. Node Hierarchy

This appendix describes node categorization and nesting rules.

### A.1 Node Categories

| Category | Nodes | Description |
|----------|-------|-------------|
| **Structure** | `pagx`, `Resources` | `pagx`: document entry point (children: `<Layer>`, `<Resources>` only). `Resources`: holds reusable definitions (Image, PathData, Composition, Font, Animation, ViewModel, etc.) |
| **Content Containers** | `Layer` | Accepts VectorElements, child Layers, styles, filters, and Timeline entries. |
| **Element Containers** | `Group`, `TextBox` | Accept VectorElements only. |
| **Resource Types** | `Image`, `PathData`, `Composition`, `Font`, `Glyph` | Reusable assets stored in `<Resources>`. |
| **Animation** | `Animation`, `Object`, `Channel` | Named timelines driving animated properties via keyframes. `Channel` contains `Key` keyframes. |
| **State Machine** | `StateMachine`, `Input`, `StateRegion`, `State`, `Transition`, `Condition` | State-driven behavior: input-conditioned transitions between states, each bound to an Animation or empty. Defined in `<Animations>`, driven via `<StateMachine ref="@id"/>` in Layer `<Timelines>`. |
| **ViewModel** | `ViewModel`, `Property`, `DataBind`, `DataConverter` | ViewModel schema and data binding definitions. |
| **Color Sources** | `SolidColor`, `LinearGradient`, `RadialGradient`, `ConicGradient`, `DiamondGradient`, `ImagePattern`, `ColorStop` | Color definitions used by painters. |
| **Layer Styles** | `DropShadowStyle`, `InnerShadowStyle`, `BackgroundBlurStyle`, `NoiseStyle`, `GlassStyle` | Visual effects applied to Layer content. |
| **Layer Filters** | `BlurFilter`, `DropShadowFilter`, `InnerShadowFilter`, `BlendFilter`, `ColorMatrixFilter`, `NoiseFilter`, `TextureFilter` | Post-processing effects applied to composited Layer. |
| **Geometry Elements** | `Rectangle`, `Ellipse`, `Polystar`, `Path`, `Text`, `GlyphRun` | Drawable geometry (shapes and text). Must be inside Layer/Group. |
| **Modifiers** | `TrimPath`, `RoundCorner`, `MergePath`, `TextModifier`, `RangeSelector`, `TextPath`, `Repeater` | Transform or combine geometry and text. |
| **Painters** | `Fill`, `Stroke` | Apply color/gradient to geometry. Must be inside Layer/Group. |
| **Import Directives** | (inline `<svg>`, `import` attribute) | Import directives on Layer. Inline `<svg>` child elements and the `import`/`importFormat` attributes are resolved by `pagx resolve` into native PAGX nodes. |

### A.2 Document Containment

`<pagx>` accepts `<Layer>`, `<Resources>`, `<Animations>`, and `<DataBind>` as direct children. Geometry elements, painters, and other elements must be nested inside a `<Layer>`.

```
pagx (required attributes: width, height)
├── Layer*                      ← Top-level layers
│   ├── VectorElement* (see A.3)
│   ├── <svg>* (import directive, see §7)
│   ├── Timelines? → Animation* (ref="@id", playing) or StateMachine* (ref="@id")
│   ├── LayerStyle* (DropShadow / InnerShadow / BackgroundBlur / Noise / Glass)
│   ├── LayerFilter* (Blur / DropShadow / InnerShadow / Blend / ColorMatrix / Noise / Texture)
│   └── Layer* (child layers, recursive)
│
├── Resources (optional, reusable definitions)
│   ├── Image
│   ├── PathData
│   ├── SolidColor / LinearGradient / RadialGradient / ConicGradient / DiamondGradient / ImagePattern
│   │   └── ColorStop*
│   ├── Font → Glyph*
│   ├── ViewModel → Property*
│   ├── DataConverter → Param*
│   └── Composition                    ← Reusable composition template
│       ├── Layer*                      ← Contains only Layers
│       │   └── (same as root Layer)
│       ├── Animations?
│       └── DataBind*
│
├── Animations?
│   ├── Animation*
│   │   └── Object* → Channel* → Key*
│   └── StateMachine*
│       ├── Input*
│       └── StateRegion*
│           ├── State* (animation="@id")
│           └── Transition* → Condition*
└── DataBind*
```

**Key rules**:
- `<pagx>` direct children: `<Layer>`, `<Resources>`, `<Animations>`, `<DataBind>`
- `<Composition>` is a template defined in Resources; its body contains `<Layer>`, `<Animations>`, `<DataBind>`; at runtime it instantiates as a PAGLayer
- VectorElements (Rectangle, Ellipse, Path, Text, etc.) **must be inside `<Layer>` or `<Group>`**
- Painters (Fill, Stroke) **must be inside `<Layer>` or `<Group>`**
- `<Group>` or geometry as direct child of `<pagx>` or `<Composition>` causes a parse error

### A.3 VectorElement Containment

`Layer` and `Group` may contain the following VectorElements:

```
Layer / Group
├── Rectangle
├── Ellipse
├── Polystar
├── Path
├── Text → GlyphRun* (pre-layout mode)
├── Fill (may embed color source)
│   └── SolidColor / LinearGradient / RadialGradient / ConicGradient / DiamondGradient / ImagePattern
├── Stroke (may embed color source)
│   └── SolidColor / LinearGradient / RadialGradient / ConicGradient / DiamondGradient / ImagePattern
├── TrimPath
├── RoundCorner
├── MergePath
├── TextModifier → RangeSelector*
├── TextPath
├── TextBox
├── Repeater
└── Group* (recursive)
```

Additionally, `Layer` (but not `Group`) may contain `<svg>` as an import directive (see §7).

---

## Appendix B. Enumeration Types

### Layer Related

| Enum | Values |
|------|--------|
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

### Painter Related

| Enum | Values |
|------|--------|
| **FillRule** | `winding`, `evenOdd` |
| **LineCap** | `butt`, `round`, `square` |
| **LineJoin** | `miter`, `round`, `bevel` |
| **StrokeAlign** | `center`, `inside`, `outside` |
| **LayerPlacement** | `background`, `foreground` |

### Geometry Element Related

| Enum | Values |
|------|--------|
| **PolystarType** | `polygon`, `star` |

### Modifier Related

| Enum | Values |
|------|--------|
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

### Animation Related

| Enum | Values |
|------|--------|
| **KeyframeInterpolationType** | `none`, `linear`, `bezier`, `hold`, `spring` |
| **SpringEasingModel** | `normalized-v1`, `physical-v1` |
| **ChannelValueType** | `float`, `bool`, `int`, `string`, `image`, `color`, `matrix`, `matrix3D` |
| **TimelineType** | `animation`, `stateMachine` |

### State Machine Related

| Enum | Values |
|------|--------|
| **StateMachineInputType** | `bool`, `number`, `trigger` |
| **TransitionConditionOp** | `equal`, `notEqual`, `lessThan`, `lessThanOrEqual`, `greaterThan`, `greaterThanOrEqual`, `trigger` |

> Note: `image` in `ChannelValueType` also accepts the synonym `imageRef` (exports always write `image`). The runtime also uses a `pagImage` value type for decoded `PAGImage` objects, but it exists only in memory and is never serialized to XML; therefore it is not a legal value for the `type` attribute.

### ViewModel Related

| Enum | Values |
|------|--------|
| **ViewModelPropertyType** | `number`, `string`, `boolean`, `color`, `image`, `viewModel`, `enum`, `trigger` (both PascalCase and lowercase accepted; exporter writes PascalCase) |
| **DataBindDirection** | `ToTarget`, `ToSource`, `TwoWay`, `Once` (case-sensitive) |

---

## Appendix C. Common Usage Examples

### C.1 Complete Example

The following example covers all major node types in PAGX, demonstrating complete document structure.

> [Sample](samples/complete_example.pagx)

### C.2 App Icons

A frosted-glass icon grid — 12 multi-color icons on a dark background with soft color fields and backdrop blur cards. Demonstrates icon construction with Path-based vector shapes, Composition reuse, BackgroundBlurStyle, and DropShadowStyle.

> [Sample](samples/app_icons.pagx)

### C.3 Nebula Cadet

A full-screen UI panel with top navigation bar, avatar, progress bars, action buttons, currency chips, and bottom tab bar. Demonstrates typical application interface layout and component composition.

> [Sample](samples/nebula_cadet.pagx)

### C.4 Game HUD

A sci-fi heads-up display with a targeting reticle, arc-shaped health and energy gauges, radar mini-map, ammo counter, and mission objectives bar. Demonstrates Repeater-driven tick marks, TrimPath on arc Strokes, ConicGradient sweeps, and layered mask effects.

> [Sample](samples/game_hud.pagx)

### C.5 PAGX Features Overview

An infographic / presentation slide introducing PAGX capabilities — center title with orbit ring, five feature cards connected by dashed lines, and a conversion pipeline strip. Demonstrates TextBox multi-line layout, card-based information architecture, and decorative connector graphics.

> [Sample](samples/pagx_features.pagx)

### C.6 Space Explorer

An illustrated alien planet scene with an astronaut, exotic flora, alien creatures, and atmospheric effects. Demonstrates complex scene composition with layered backgrounds, hand-drawn Path artwork, procedurally generated grass fields via long Path data, and rich gradient lighting.

> [Sample](samples/space_explorer.pagx)

---

## Appendix D. Channel Reference

The following lists all node channels that can be driven via `<Channel>` (animation) or `<DataBind>` (data binding). Markers marked ^Layout^ require a layout pass after being modified.

### D.1 Layer

| Channel | Value Type | Description |
|---------|------------|-------------|
| `alpha` | number | Opacity |
| `visible` | boolean | Visibility toggle |
| `blendMode` | enum | Blend mode |
| `x` ^Layout^ | float | Local X translation |
| `y` ^Layout^ | float | Local Y translation |
| `width` ^Layout^ | float | Animation-only effective width input. Valid only for an absolute finite non-negative authored `width`; mixed into the instance's effective size and clamped to non-negative before relayout. Not data-bindable; does not modify the document |
| `height` ^Layout^ | float | Animation-only effective height input. Same constraints as `width` |
| `z` | float | Local Z translation |
| `matrix` | matrix | 2D local transform; animation-only |
| `matrix3D` | matrix3D | 4×4 local transform; animation-only. Keyframes must be invertible; interpolates by decomposition with quaternion slerp, falling back to element-wise interpolation. Finite singular poses are still published; content with a degenerate planar projection has no drawable area |
| `rotation.x` / `rotation.y` / `rotation.z` | float | Rotation in degrees (`rotationX`/`rotationY`/`rotationZ`) |
| `scale.x` / `scale.y` / `scale.z` | float | Scale (`scaleX`/`scaleY`/`scaleZ`) |
| `skew.x` / `skew.y` | float | Skew angle in degrees (`skewX`/`skewY`) |
| `perspective` | float | Perspective distance (`perspective`); 0 means none. Keyframes interpolate the projection coefficient `-1/d` instead of the distance, see §8.1.4 |
| `anchor.x` / `anchor.y` | float | Local transform pivot in layer-local pixels, interpolated per component |
| `anchor.z` | float | Pivot depth; needs a Z component, a purely 2D transform cancels it out |

The rotation/scale/skew/perspective channels drive the Layer transform components described in §5.2 and can be animated and data-bound like `x`/`y`/`z`. A write that would compose a skew of ±90° or a negative `perspective` is rejected.

The `anchor` channels drive the pivot itself, which is kept apart from the pose: the pivot cannot be read back from a matrix (different pivots paired with matching translations produce the same matrix, see §5.2), so reading `anchor` returns the pivot state instead of a decomposed value, and `matrix` / `matrix3D` writes do not touch the pivot; a pivot write re-applies the anchor to the current pose. The pivot does not take part in layout, so a write needs no layout pass.

### D.2 Geometry Nodes (Rectangle / Ellipse / Polystar / Path)

| Channel | Value Type | Nodes | Description |
|---------|------------|-------|-------------|
| `position.x` ^Layout^ | float | Rectangle, Ellipse, Polystar | Geometry X position |
| `position.y` ^Layout^ | float | Rectangle, Ellipse, Polystar | Geometry Y position |
| `size.width` ^Layout^ | float | Rectangle, Ellipse, Polystar | Visual width |
| `size.height` ^Layout^ | float | Rectangle, Ellipse, Polystar | Visual height |
| `roundness` | float | Rectangle | Corner radius |
| `pointCount` ^Layout^ | float | Polystar | Point/corner count |
| `type` ^Layout^ | enum | Polystar | Polygon/star type (`star` / `polygon`) |
| `outerRadius` ^Layout^ | float | Polystar | Outer radius |
| `innerRadius` ^Layout^ | float | Polystar | Inner radius |
| `rotation` ^Layout^ | float | Polystar | Rotation angle |
| `outerRoundness` | float | Polystar | Outer roundness |
| `innerRoundness` | float | Polystar | Inner roundness |

> Path's `position.x/y` can only be modified through document editing; animation is not supported.

### D.3 Text / TextBox

| Channel | Value Type | Description |
|---------|------------|-------------|
| `x` ^Layout^ | float | Text anchor X (Text-specific, not `position.x`) |
| `y` ^Layout^ | float | Text anchor Y (Text-specific, not `position.y`) |

> `fontSize`, `letterSpacing` and other text properties can only be modified through document editing; animation is not supported.

### D.4 Painters (Fill / Stroke)

| Channel | Value Type | Nodes | Description |
|---------|------------|-------|-------------|
| `color` | color | Fill, Stroke | Painter color (solid color only) |
| `alpha` | number | Fill, Stroke | Opacity |
| `width` | number | Stroke | Stroke width |
| `miterLimit` | number | Stroke | Miter limit |
| `dashOffset` | number | Stroke | Dash offset |

### D.5 Group / TextBox (Transform Properties)

Group and TextBox share the following transform channels for applying animated transforms to their contents:

| Channel | Value Type | Description |
|---------|------------|-------------|
| `anchor.x` | float | Anchor X |
| `anchor.y` | float | Anchor Y |
| `position.x` ^Layout^ | float | Position X |
| `position.y` ^Layout^ | float | Position Y |
| `rotation` | float | Rotation angle |
| `scale.x` | float | Scale X |
| `scale.y` | float | Scale Y |
| `skew` | float | Skew angle |
| `skewAxis` | float | Skew axis angle |
| `alpha` | number | Group opacity |

### D.6 Modifiers

| Channel | Value Type | Nodes | Description |
|---------|------------|-------|-------------|
| `start` | float | TrimPath, RangeSelector | Start position |
| `end` | float | TrimPath, RangeSelector | End position |
| `offset` | float | TrimPath, RangeSelector, Repeater | Offset |
| `radius` | float | RoundCorner | Corner radius |
| `copies` | float | Repeater | Copy count |

**Repeater transforms**:

| Channel | Value Type | Description |
|---------|------------|-------------|
| `anchor.x`, `anchor.y` | float | Anchor |
| `position.x`, `position.y` | float | Position offset |
| `rotation` | float | Rotation |
| `scale.x`, `scale.y` | float | Scale |
| `startAlpha` | number | First copy opacity |
| `endAlpha` | number | Last copy opacity |

**TextModifier properties**:

| Channel | Value Type | Description |
|---------|------------|-------------|
| `anchor.x`, `anchor.y` | float | Anchor |
| `position.x`, `position.y` | float | Position |
| `rotation` | float | Rotation |
| `scale.x`, `scale.y` | float | Scale |
| `skew`, `skewAxis` | float | Skew |
| `alpha` | number | Opacity |
| `fillColor` | color | Fill color override |
| `strokeColor` | color | Stroke color override |
| `strokeWidth` | float | Stroke width override |

**RangeSelector easing**:

| Channel | Value Type | Description |
|---------|------------|-------------|
| `easeIn` | float | Ease in amount |
| `easeOut` | float | Ease out amount |
| `weight` | float | Weight |

### D.7 Color Sources

| Channel | Value Type | Nodes | Description |
|---------|------------|-------|-------------|
| `color` | color | SolidColor, ColorStop | Color value |
| `offset` | float | ColorStop | Gradient stop position |
| `startPoint.x`, `startPoint.y` | float | LinearGradient | Start point |
| `endPoint.x`, `endPoint.y` | float | LinearGradient | End point |
| `center.x`, `center.y` | float | RadialGradient, ConicGradient, DiamondGradient | Center |
| `radius` | float | RadialGradient, DiamondGradient | Radius |
| `startAngle` | float | ConicGradient | Start angle |
| `endAngle` | float | ConicGradient | End angle |

### D.8 Layer Styles (DropShadow / InnerShadow / BackgroundBlur)

| Channel | Value Type | Description |
|---------|------------|-------------|
| `offsetX`, `offsetY` | float | Shadow offset (DropShadow, InnerShadow) |
| `blurX`, `blurY` | float | Blur radius |
| `spread` | float | Signed shadow spread (DropShadowStyle, InnerShadowStyle only) |
| `color` | color | Shadow / overlay color |
| `showBehindLayer` | boolean | Show behind layer (DropShadowStyle) |

The `spread` channel exists only on `DropShadowStyle` and `InnerShadowStyle`. It is not part of `LayerStyle` in general and is not available on `DropShadowFilter` or `InnerShadowFilter` (§D.9).

**GlassStyle** (all animatable float channels):

| Channel | Value Type | Description |
|---------|------------|-------------|
| `refraction` | float | Optical distortion strength along curved edges [0, 100] |
| `depth` | float | Inward extent of the refraction region from edges [1, 100] |
| `frost` | float | Background blur amount (frosted glass) [0, 100] |
| `dispersion` | float | Chromatic aberration intensity [0, 100] |
| `splay` | float | Refraction direction blend factor [0, 100] |
| `lightAngle` | float | Light source direction in degrees [-179, 180] |
| `lightIntensity` | float | Edge highlight brightness [0, 100] |

### D.9 Filters (Blur / DropShadow / InnerShadow / Blend / Noise / Texture)

| Channel | Value Type | Description |
|---------|------------|-------------|
| `blurX`, `blurY` | float | Blur radius (BlurFilter) |
| `offsetX`, `offsetY` | float | Shadow offset (DropShadowFilter, InnerShadowFilter) |
| `blurX`, `blurY` | float | Shadow blur (DropShadowFilter, InnerShadowFilter) |
| `color` | color | Shadow / blend color (DropShadowFilter, InnerShadowFilter, BlendFilter) |
| `shadowOnly` | boolean | Show shadow only (DropShadowFilter, InnerShadowFilter) |
| `sizeX`, `sizeY` | float | Texture cell size (TextureFilter) |
| `radius` | float | Texture displacement radius (TextureFilter) |

