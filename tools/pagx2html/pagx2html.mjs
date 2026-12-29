#!/usr/bin/env node
/**
 * pagx2html.mjs —— 将 PAGX 设计稿（ardot 导出）转译为结构极简、文本可扩展的 H5 页面
 *
 *
 * 用法:
 *   node pagx2html.mjs 落地页@1x.pagx                     # 默认输出到 <项目根>/.d2c/assets/<同名>.html
 *   node pagx2html.mjs in.pagx -o out.html --report       # 指定输出并打印诊断
 *   node pagx2html.mjs in.pagx --frame 落地页              # 指定画板（data-node-type=15）
 *   node pagx2html.mjs in.pagx --svg-icons --webfont google --fit scale
 *
 */
import { readFileSync, writeFileSync, existsSync, statSync, readdirSync } from 'node:fs';
import * as nodePath from 'node:path';
import { createHash } from 'node:crypto';
// .d2c/ 输出位置解析与其他脚本共用同一真相（项目根锚定、分区目录创建），
// 保证阶段一转出的 HTML 工作副本与契约、缓存统一存放在 .d2c/，阶段三可精确定位。
import { ensureD2cPath, displayPath } from './_contract.mjs';

// ------------------------------------------------------------------ 可调参数
const CFG = {
  icon_max: 160,
  illus_min_graphics: 20,
  illus_ratio: 6,
  illus_max_font: 12,
  decor_alpha: 0.7,
  keep_decor: false,
  cull_occluded: true,
  names: false,
  svg_icons: false,
  svg_max_nodes: 1500,
  templates: false,
  fit: 'auto',
  webfont: 'none',
  font_css: null,
  base_font: '"PingFang SC","Microsoft YaHei","Helvetica Neue",Arial,sans-serif',
  assets: null,
};

const WEIGHT = { thin: 100, hairline: 100, ultralight: 200, extralight: 200, light: 300,
  regular: 400, normal: 400, book: 400, medium: 500, semibold: 600,
  demibold: 600, bold: 700, extrabold: 800, heavy: 800, black: 900 };
const BLEND = { multiply: 'multiply', screen: 'screen', overlay: 'overlay', darken: 'darken',
  lighten: 'lighten', colorDodge: 'color-dodge', colorBurn: 'color-burn',
  hardLight: 'hard-light', softLight: 'soft-light', difference: 'difference',
  exclusion: 'exclusion', hue: 'hue', saturation: 'saturation', color: 'color',
  luminosity: 'luminosity' };
const ALIGN = { start: 'flex-start', center: 'center', end: 'flex-end', stretch: 'stretch' };
const JUSTIFY = { center: 'center', end: 'flex-end', spaceBetween: 'space-between',
  spaceAround: 'space-around', spaceEvenly: 'space-evenly' };
const TEXT_CASE = { '1': 'uppercase', '2': 'lowercase', '3': 'capitalize' };
const TEXT_DECO = { '1': 'underline', '2': 'line-through' };
const OBJECT_FIT = { letterBox: 'contain', zoom: 'cover', stretch: 'fill', none: 'none' };
const GEOM = new Set(['Rectangle', 'Ellipse', 'Path']);
const SAFE_PATH = /^[MmLlHhVvCcSsQqTtAaZz0-9eE.,\-\s]+$/;
const SAFE_NUMS = /^[0-9eE.,\-\s]+$/;
const DATA_IMG = /^data:image\/(?:png|jpe?g|gif|webp);base64,[A-Za-z0-9+/=]+$/;
const IMG_EXT = ['.png', '.jpg', '.jpeg', '.gif', '.webp', '.svg', '.avif'];
const COLOR_TOKEN = /#[0-9A-F]{6}\b|rgba\(\d+,\d+,\d+,[\d.]+\)/g;
const GENERIC_NAME = /^(frame|group|rectangle|rect|vector|ellipse|mask|layer|union|subtract|intersect|exclude|path|line|image|img|component|instance|polygon|star|shape|container|auto layout|copy|clip)\b|\d{3,}/i;
const PLACEHOLDER = /^\s*(enter|input|type |search|select|choose|please|e\.g\.|请输入|请选择|输入|搜索|选择)/i;
const COPYRIGHT = /©|copyright|版权所有|all rights reserved/i;
const SYS_FONTS = new Set(['pingfang sc', 'microsoft yahei', 'helvetica neue', 'helvetica', 'arial', 'sans-serif',
  'system-ui', '-apple-system', 'sf pro', 'sf pro text', 'sf pro display', 'hiragino sans gb']);
const KNOWN_TAGS = new Set(['pagx', 'Resources', 'Composition', 'PathData', 'Image', 'Font', 'Glyph', 'Layer', 'Group',
  'Rectangle', 'Ellipse', 'Path', 'Fill', 'Stroke', 'LinearGradient', 'RadialGradient',
  'ColorStop', 'ImagePattern', 'Text', 'GlyphRun', 'TextBox', 'DropShadowStyle',
  'InnerShadowStyle', 'BackgroundBlurStyle', 'BlurFilter', 'ColorMatrixFilter']);
const RESERVED_CLS = new Set(['page', 'page-wrap', 'ph', 'ph-img', 'ph-icon', 'sprite']);

// ------------------------------------------------------------------ 基础工具
function dget(obj, key, def = null) {
  return (key != null && Object.prototype.hasOwnProperty.call(obj, key)) ? obj[key] : def;
}
function isEmpty(o) { for (const _ in o) return false; return true; }
function sum(a) { let s = 0; for (const x of a) s += x; return s; }
function maxBy(arr, fn) { let best, bk; for (const x of arr) { const k = fn(x); if (best === undefined || k > bk) { best = x; bk = k; } } return best; }
function any(arr, fn) { for (const x of arr) if (fn(x)) return true; return false; }
function all(arr, fn) { for (const x of arr) if (!fn(x)) return false; return true; }
function pymod(a, b) { return ((a % b) + b) % b; }
function arrEq(a, b) { if (a.length !== b.length) return false; for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false; return true; }

// Python round + '%.*f' + rstrip 的字节级等价：对 double 精确十进制、half-to-even 正确舍入
function decompose(x) {
  if (x === 0) return { sig: 0n, e2: 0 };
  const buf = new DataView(new ArrayBuffer(8));
  buf.setFloat64(0, x, false);
  const hi = buf.getUint32(0, false), lo = buf.getUint32(4, false);
  const exp = (hi >>> 20) & 0x7ff;
  const mantHi = hi & 0xfffff;
  const mant = (BigInt(mantHi) << 32n) | BigInt(lo >>> 0);
  if (exp === 0) return { sig: mant, e2: -1074 };
  return { sig: mant | (1n << 52n), e2: exp - 1075 };
}
function roundAbs(x, nd) {
  const { sig, e2 } = decompose(x);
  const P = 10n ** BigInt(nd);
  let num, den;
  if (e2 >= 0) { num = sig << BigInt(e2); den = 1n; }
  else { num = sig; den = 1n << BigInt(-e2); }
  const numP = num * P;
  let q = numP / den;
  const r = numP % den;
  const twice = r * 2n;
  if (twice > den) q += 1n;
  else if (twice === den) { if (q % 2n === 1n) q += 1n; }
  let qs = q.toString();
  if (nd === 0) return qs;
  if (qs.length <= nd) qs = '0'.repeat(nd - qs.length + 1) + qs;
  return qs.slice(0, qs.length - nd) + '.' + qs.slice(qs.length - nd);
}
function fmt(v, nd = 2) {
  let neg = v < 0 || Object.is(v, -0);
  let s = roundAbs(Math.abs(v), nd);
  if (s.indexOf('.') >= 0) { s = s.replace(/0+$/, ''); if (s.endsWith('.')) s = s.slice(0, -1); }
  if (s === '0' || s === '') { s = s || '0'; neg = false; }
  return (neg ? '-' : '') + s;
}
function pyRound(x, nd) { // 返回数值（用于集合去重）
  if (x === 0) return 0;
  const neg = x < 0;
  const s = roundAbs(Math.abs(x), nd);
  const v = Number(s);
  return neg ? -v : v;
}

function numn(v) {
  if (v == null) return null;
  const s = String(v).trim();
  if (s === '') return null;
  const n = Number(s);
  return Number.isNaN(n) ? null : n;
}
function num(v, d = 0.0) { const r = numn(v); return r === null ? d : r; }
function px(v) { return Math.abs(v) < 0.005 ? '0' : fmt(v) + 'px'; }
function pair(s) {
  let p = (s || '0,0').split(',').map((x) => num(x));
  p = p.concat([0, 0]).slice(0, 2);
  return p;
}
function parse_mat(s) {
  if (!s) return [1, 0, 0, 1, 0, 0];
  const p = s.split(',').map((x) => num(x));
  return p.length === 6 ? p : [1, 0, 0, 1, 0, 0];
}
function apply(m, x, y) { return [m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]]; }
function is_translate(m) {
  return Math.abs(m[0] - 1) < 1e-3 && Math.abs(m[1]) < 1e-3 && Math.abs(m[2]) < 1e-3 && Math.abs(m[3] - 1) < 1e-3;
}
function hexa(c) {
  if (!c) return null;
  c = String(c).trim().replace(/^#+/, '');
  if (c.length === 3 || c.length === 4) c = c.split('').map((ch) => ch + ch).join('');
  if ((c.length !== 6 && c.length !== 8) || !/^[0-9a-fA-F]+$/.test(c)) return null;
  return ['#' + c.slice(0, 6).toUpperCase(), c.length === 8 ? parseInt(c.slice(6, 8), 16) / 255 : 1.0];
}
function color(c, alpha = 1.0) {
  const h = hexa(c);
  if (!h) return null;
  const a = h[1] * alpha;
  if (a <= 0.004) return null;
  if (a >= 0.996) return h[0];
  const r = parseInt(h[0].slice(1, 3), 16), g = parseInt(h[0].slice(3, 5), 16), b = parseInt(h[0].slice(5, 7), 16);
  return `rgba(${r},${g},${b},${fmt(a, 3)})`;
}
function blur_of(e) {
  const bx = num(e.get('blurX')), by = num(e.get('blurY'));
  return (bx > 0 && by > 0) ? (bx + by) / 2 : Math.max(bx, by);
}
function is_text(L) { return L.get('data-node-type') === '13' || L.find('TextBox') !== null; }
function slug_cls(s) {
  s = (s || '').toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '');
  if (s && /[0-9]/.test(s[0])) s = 'x-' + s;
  return s;
}
function meaningful(name) {
  name = (name || '').trim();
  if (!name || name.length > 24 || !/^[A-Za-z][A-Za-z0-9 _-]*$/.test(name) || GENERIC_NAME.test(name)) return null;
  return slug_cls(name);
}

function htmlEscape(s, quote = true) {
  s = String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  if (quote) s = s.replace(/"/g, '&quot;').replace(/'/g, '&#x27;');
  return s;
}
function urlQuote(s) { // urllib.parse.quote(s, safe='')
  const bytes = Buffer.from(String(s), 'utf8');
  let out = '';
  for (const b of bytes) {
    const c = String.fromCharCode(b);
    if (/[A-Za-z0-9_.~-]/.test(c)) out += c;
    else out += '%' + b.toString(16).toUpperCase().padStart(2, '0');
  }
  return out;
}

class Counter {
  constructor(iter) { this.m = new Map(); if (iter) for (const k of iter) this.inc(k); }
  get(k) { return this.m.get(k) || 0; }
  set(k, v) { this.m.set(k, v); }
  inc(k, n = 1) { const v = (this.m.get(k) || 0) + n; this.m.set(k, v); return v; }
  mostCommon(n) { const arr = [...this.m.entries()]; arr.sort((a, b) => b[1] - a[1]); return n == null ? arr : arr.slice(0, n); }
  items() { return [...this.m.entries()]; }
  get size() { return this.m.size; }
}

// sorted(css.items()) 的签名（用于共享 class 去重）
function sigOf(css) {
  const e = Object.entries(css);
  e.sort((a, b) => (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : (a[1] < b[1] ? -1 : a[1] > b[1] ? 1 : 0)));
  return e.map(([k, v]) => k + '\u0000' + v).join('\u0001');
}
function updateDict(dst, src) { for (const k in src) dst[k] = src[k]; return dst; }

// ------------------------------------------------------------------ XML（ElementTree 等价子集）
class El {
  constructor(tag) { this.tag = tag; this.attrib = new Map(); this.children = []; }
  get(name, def = null) { return this.attrib.has(name) ? this.attrib.get(name) : def; }
  find(path) {
    if (path.startsWith('.//')) {
      const t = path.slice(3);
      for (const e of this._desc()) if (e.tag === t) return e;
      return null;
    }
    for (const c of this.children) if (c.tag === path) return c;
    return null;
  }
  findall(path) {
    const out = [];
    if (path.startsWith('.//')) { const t = path.slice(3); for (const e of this._desc()) if (e.tag === t) out.push(e); return out; }
    for (const c of this.children) if (c.tag === path) out.push(c);
    return out;
  }
  *iter(tag = null) {
    if (tag === null || this.tag === tag) yield this;
    for (const c of this.children) yield* c.iter(tag);
  }
  *_desc() { for (const c of this.children) { yield c; yield* c._desc(); } }
  [Symbol.iterator]() { return this.children[Symbol.iterator](); }
}

function decodeEntities(s) {
  if (s.indexOf('&') < 0) return s;
  return s.replace(/&(#x[0-9a-fA-F]+|#[0-9]+|amp|lt|gt|quot|apos);/g, (m, g) => {
    switch (g) { case 'amp': return '&'; case 'lt': return '<'; case 'gt': return '>'; case 'quot': return '"'; case 'apos': return "'"; }
    if (g[0] === '#') { const code = (g[1] === 'x' || g[1] === 'X') ? parseInt(g.slice(2), 16) : parseInt(g.slice(1), 10); return String.fromCodePoint(code); }
    return m;
  });
}

function parseXMLString(data) {
  if (/<!\s*(DOCTYPE|ENTITY)/i.test(data)) {
    throw new Error('拒绝解析：文件包含 DOCTYPE/ENTITY 声明（可能存在 XXE / 实体膨胀风险）');
  }
  const n = data.length;
  let i = 0;
  const roots = [];
  const stack = [];
  const cur = () => stack[stack.length - 1];
  const nameRe = /[^\s/>]+/y;
  const attrRe = /[^\s=/>]+/y;
  const isSpace = (ch) => ch === ' ' || ch === '\t' || ch === '\n' || ch === '\r' || ch === '\f' || ch === '\v';
  while (i < n) {
    if (data[i] === '<') {
      if (data.startsWith('<?', i)) { const e = data.indexOf('?>', i); i = e < 0 ? n : e + 2; continue; }
      if (data.startsWith('<!--', i)) { const e = data.indexOf('-->', i); i = e < 0 ? n : e + 3; continue; }
      if (data.startsWith('<![CDATA[', i)) { const e = data.indexOf(']]>', i); i = e < 0 ? n : e + 3; continue; }
      if (data.startsWith('<!', i)) { const e = data.indexOf('>', i); i = e < 0 ? n : e + 1; continue; }
      if (data[i + 1] === '/') { const e = data.indexOf('>', i); stack.pop(); i = e + 1; continue; }
      let j = i + 1;
      nameRe.lastIndex = j;
      const nm = nameRe.exec(data);
      const tag = nm[0]; j = nameRe.lastIndex;
      const el = new El(tag);
      while (j < n) {
        while (j < n && isSpace(data[j])) j++;
        if (data[j] === '/' && data[j + 1] === '>') {
          if (stack.length) cur().children.push(el); else roots.push(el);
          j += 2; break;
        }
        if (data[j] === '>') {
          if (stack.length) cur().children.push(el); else roots.push(el);
          stack.push(el); j++; break;
        }
        attrRe.lastIndex = j;
        const am = attrRe.exec(data);
        if (!am || am.index !== j) { j++; continue; }
        const name = am[0]; j = attrRe.lastIndex;
        while (j < n && isSpace(data[j])) j++;
        let value = '';
        if (data[j] === '=') {
          j++;
          while (j < n && isSpace(data[j])) j++;
          const q = data[j];
          if (q === '"' || q === "'") { const e = data.indexOf(q, j + 1); value = data.slice(j + 1, e); j = e + 1; }
          else { let e = j; while (e < n && !isSpace(data[e]) && data[e] !== '/' && data[e] !== '>') e++; value = data.slice(j, e); j = e; }
        }
        el.attrib.set(name, decodeEntities(value));
      }
      i = j;
    } else {
      const e = data.indexOf('<', i);
      i = e < 0 ? n : e;
    }
  }
  return roots[0];
}

function parse_xml(src) {
  const data = readFileSync(src, 'utf8');
  return parseXMLString(data);
}

class TooBig extends Error {}

// ------------------------------------------------------------------ 中间表示节点
class N {
  constructor(kind, name = '') {
    this.kind = kind; this.name = name;
    this.x = this.y = this.w = this.h = 0.0;
    this.flow = false;
    this.wt = this.ht = 'fixed';
    this.grow = this.stretch = false;
    this.paint = {}; this.layout = null; this.kids = [];
    this.clip = false;
    this.opacity = 1.0;
    this.blend = null;
    this.img = false;
    this.transform = null;
    this.flow_text = false;
    this.fits = true;
    this.po = null;
    this.comp = null;
    this.compName = null; // 组件实例名（pagx 实例 Layer 的 name，仅组件实例非空）
    this.static = false;
    this.pad_top = null;
    this.pad_bottom = 0.0;
    this.inferred = false;
    this.stacked = false;
    this.bg_layer = false;
    this.mt = this.ml = 0.0;
    this.aself = null;
    this.z = 0;
    this.tag = null;
    this.role = null;
    this.hint = null;
    this.is_ctx = false;
    this.svg = null;
    this.src = null;
    this.fit = null;
    this.nid = null;
    this.runs = []; this.tcss = {};
    this.base_run = null;
    this.family = '';
    this.fixed_w = null;
    this.wrap = false;
    this.multiline = this.newline = false;
    this.truncate = false;
    this.anchor = null;
    this.input_type = 'text';
  }
}

function plain(n) { return n.runs.map((r) => r.text).join(''); }

function* walk(n, parent = null) {
  yield [n, parent];
  for (const k of n.kids) yield* walk(k, n);
}

// ------------------------------------------------------------------ 解析与构建
class Converter {
  constructor(root, src_dir = '.') {
    this.root = root; this.src_dir = src_dir;
    this.comps = new Map(); this.paths = new Map(); this.byid = new Map(); this.images = new Map();
    const res = root.find('Resources');
    if (res !== null) {
      for (const c of res) {
        if (c.tag === 'Composition') this.comps.set(c.get('id'), c);
        else if (c.tag === 'PathData') this.paths.set(c.get('id'), c.get('data', ''));
        else if (c.tag === 'Image') this.images.set(c.get('id'), c.get('source', ''));
      }
    }
    this.mask_ids = new Set();
    this.occluded = new Set();
    this.diag = { decor: 0, decor_export: 0, occluded: 0, fallback: [], overflow: [], conflict: 0, unsupported: new Counter(), svg: 0, svg_fail: 0, deep_clip: 0 };
    for (const L of root.iter('Layer')) {
      if (L.get('id')) this.byid.set(L.get('id'), L);
      const mk = L.get('mask') || '';
      if (mk.startsWith('@')) this.mask_ids.add(mk.slice(1));
      if (L.get('includeInLayout') === 'false' && L.get('data-stack-positioning') === 'auto') this.diag.conflict += 1;
    }
    for (const el of root.iter()) {
      if (!KNOWN_TAGS.has(el.tag)) this.diag.unsupported.inc(el.tag);
      else if (el.tag === 'ColorMatrixFilter' && Converter.brightness(el.get('matrix')) === null) this.diag.unsupported.inc('ColorMatrixFilter(非亮度矩阵)');
      else if (el.tag === 'ImagePattern' && any([...el.attrib.keys()], (k) => k.startsWith('data-paint-filter'))) this.diag.unsupported.inc('ImagePattern 调色参数(位图占位不处理)');
      else if (el.tag === 'Text' && (el.get('data-text-case') === '4' || el.get('data-text-case') === '5')) this.diag.unsupported.inc('小型大写(近似为 small-caps)');
    }
    this._stats = new Map(); this._rect = new Map(); this._exp = new Map();
    this._svg_ids = 0; this._svg_cnt = 0;
  }

  visible(L) {
    return (L.get('visible') !== 'false' && num(L.get('alpha'), 1) > 0.001
      && !this.mask_ids.has(L.get('id')) && !this.occluded.has(L));
  }

  // 该 Layer 是否在其自身矩形范围内绘制「完全不透明的实心矩形」——即能真正遮住其下方像素。
  // 充分条件（宁可漏判，不可误判，避免误删设计稿中实际可见的元素）：
  //   · 图层整体不透明（alpha≈1）、无混合模式、无模糊（模糊会让边缘半透、缩小有效遮盖面）；
  //   · 几何不是会在矩形内留空的形状：排除椭圆 / 路径 / 带圆角的矩形（圆角四角会漏出下层）；
  //   · 直接填充里至少有一个「铺满整框且完全不透明」的 Fill：纯色 alpha≈1，
  //     或渐变且每个 ColorStop 都 alpha≈1；位图填充（ImagePattern）可能带透明通道，一律不算。
  _solidOpaqueRect(L) {
    if (num(L.get('alpha'), 1) < 0.996) return false;
    if (L.get('blendMode')) return false;
    if (L.find('BlurFilter') !== null) return false;
    let src = L;
    if (L.get('composition')) {
      const comp = this.comps.get(L.get('composition').slice(1));
      if (comp !== undefined && comp.find('Layer') !== null) src = comp.find('Layer');
    }
    let geo = null;
    for (const c of src) if (GEOM.has(c.tag)) { geo = c; break; }
    if (geo !== null) {
      if (geo.tag !== 'Rectangle') return false;      // 椭圆 / 路径：矩形范围内有空隙
      if (num(geo.get('roundness')) > 0.5) return false; // 圆角：四角漏出下层
    }
    for (const c of src) {
      if (c.tag !== 'Fill' || c.get('visible') === 'false') continue;
      if (c.find('ImagePattern') !== null) continue;   // 位图可能含透明通道，不视为遮挡体
      const a = num(c.get('alpha'), 1);
      if (c.get('color')) {
        const h = hexa(c.get('color'));
        if (h && h[1] * a >= 0.996) return true;
      } else {
        const g = c.find('LinearGradient') || c.find('RadialGradient');
        if (g !== null) {
          const stops = g.findall('.//ColorStop');
          if (stops.length && all(stops, (s) => { const h = hexa(s.get('color')); return h && h[1] * a >= 0.996; })) return true;
        }
      }
    }
    return false;
  }

  // 转译前的「遮挡剔除」预处理：若同一父容器内某个层级更高（文档顺序更靠后）的不透明实心矩形
  // 子节点的包围盒，完全盖住了某个层级更低的兄弟子节点，则后者在设计稿里根本不可见
  // （等价于 visible=false），不应被还原为 HTML。按父容器逐组判断，命中者记入 this.occluded，
  // 由统一的 visible() 闸门对下游（expand / build / stats / svg）一并屏蔽。
  // 注：先把命中结果收集到局部集合，全程扫描完毕再一次性赋值，避免剔除结果反向污染本轮几何缓存。
  cull_occluded() {
    if (!CFG.cull_occluded) return;
    const marks = new Set();
    for (const L of this.root.iter('Layer')) {
      const sibs = [];
      for (const c of L) if (c.tag === 'Layer' && this.visible(c)) sibs.push(c);
      if (sibs.length < 2) continue;
      // 父是否为「布局容器」：其 flow 子节点的纵 / 横向位置由 auto-layout 布局引擎按 spacing
      // 累加排布决定，并不写入节点自身的 matrix / left / top。prect 只认 matrix，因此布局容器下
      // 的 flow 子节点包围盒会全部落在父坐标原点、互相虚假重叠——据此做遮挡判定会把同级排开的
      // 区块误判为「被更高的实心兄弟完全盖住」（如上下相邻的两个满宽白底 section）。遮挡判定
      // 只在坐标可信（由 matrix / left / top 或 positioning=absolute 绝对摆放）的兄弟之间进行；
      // 布局容器下随布局流排布的 flow 子节点坐标不可信，既不作被遮挡者、也不作遮挡者。
      const layoutParent = L.get('name') === '__layout'
        || L.get('layout') === 'horizontal' || L.get('layout') === 'vertical'
        || L.get('data-stack-mode') != null;
      const coordTrusted = (c) => !(layoutParent && Converter.is_flow(c));
      // 父容器的裁剪区（父坐标系）：遮挡对象超出此区的部分本就被裁掉、不可见，
      // 因此比较覆盖关系时应先把遮挡对象收缩到它在父裁剪区内的「实际可渲染范围」。
      const clip = this._clipRect(L);
      const boxes = sibs.map((c) => this.prect(c, true));
      for (let i = 0; i < sibs.length; i++) {
        if (!coordTrusted(sibs[i])) continue; // 被遮挡者随布局流排布、坐标不可信，跳过
        let u = boxes[i];
        if (clip) {
          u = [Math.max(u[0], clip[0]), Math.max(u[1], clip[1]), Math.min(u[2], clip[2]), Math.min(u[3], clip[3])];
          if (u[0] >= u[2] - 0.5 || u[1] >= u[3] - 0.5) continue; // 被父裁剪区完全裁掉，交由裁剪本身处理
        }
        for (let j = i + 1; j < sibs.length; j++) {
          if (!coordTrusted(sibs[j])) continue; // 遮挡者随布局流排布、坐标不可信，跳过
          if (!this._solidOpaqueRect(sibs[j])) continue;
          const o = boxes[j];
          if (o[0] <= u[0] + 0.5 && o[1] <= u[1] + 0.5 && o[2] >= u[2] - 0.5 && o[3] >= u[3] - 0.5) {
            marks.add(sibs[i]);
            break;
          }
        }
      }
    }
    this.occluded = marks;
    this.diag.occluded = marks.size;
    // 可见性已变化，清空依赖 visible() 的记忆化缓存（几何 / 展开 / 统计），确保后续重新计算。
    this._exp = new Map();
    this._stats = new Map();
    this._rect = new Map();
    this._sub = new Map();
  }

  // 容器自身的裁剪矩形（父坐标系，[x0,y0,x1,y1]）；无裁剪返回 null。
  // scrollRect 直接给出裁剪框；clipToBounds 则裁剪到容器自身的几何框。
  _clipRect(L) {
    const sr = L.get('scrollRect');
    if (sr) {
      const p = sr.split(',').map((v) => num(v));
      if (p.length === 4 && p[2] > 0 && p[3] > 0) return [p[0], p[1], p[0] + p[2], p[1] + p[3]];
    }
    if (L.get('clipToBounds') === 'true') {
      const r = this.lrect(L);
      return [r[0], r[1], r[2], r[3]];
    }
    return null;
  }


  expand(L) {
    if (this._exp.has(L)) return this._exp.get(L);
    let kids = [], layout = null;
    let clip = (L.get('scrollRect') !== null) || (L.get('clipToBounds') === 'true');
    for (const c of L) {
      if (c.tag !== 'Layer' || !this.visible(c)) continue;
      const name = c.get('name', '');
      if (name === '__layout') {
        layout = c;
        for (const g of c) if (g.tag === 'Layer' && this.visible(g)) kids.push([g, true]);
      } else if (name === '__clip') {
        clip = true;
        let [k2, l2] = this.expand(c);
        if (l2 === null && (c.get('layout') === 'horizontal' || c.get('layout') === 'vertical')) {
          l2 = c;
          k2 = k2.map(([g]) => [g, true]);
        }
        kids = kids.concat(k2);
        layout = layout !== null ? layout : l2;
      } else {
        kids.push([c, false]);
      }
    }
    const r = [kids, layout, clip];
    this._exp.set(L, r);
    return r;
  }

  static is_flow(L) {
    const p = L.get('data-stack-positioning');
    if (p) return p !== 'absolute';
    return L.get('includeInLayout') !== 'false';
  }

  static place(L) {
    let m = parse_mat(L.get('matrix'));
    const lx = numn(L.get('left')), ty = numn(L.get('top'));
    if (lx !== null || ty !== null) m = m.slice(0, 4).concat([m[4] + (lx || 0), m[5] + (ty || 0)]);
    return m;
  }

  text_rect(L) {
    const tb = L.find('TextBox');
    let w = tb !== null ? numn(tb.get('width')) : null;
    let h = tb !== null ? numn(tb.get('height')) : null;
    let bw = 0, bh = 0;
    for (const gr of L.iter('GlyphRun')) {
      const b = gr.get('bounds');
      if (b) {
        const p = b.split(',').map((x) => num(x));
        if (p.length === 4) { bw = Math.max(bw, p[2]); bh = Math.max(bh, p[3]); }
      }
    }
    if (!bw) {
      let txt = '';
      for (const t of L.iter('Text')) txt += t.get('text', '');
      const fsList = [];
      for (const t of L.iter('Text')) fsList.push(num(t.get('fontSize'), 12));
      const fs = Math.max(...(fsList.length ? fsList : [12]));
      bw = txt.length * fs; bh = fs * 1.4;
    }
    return [0, 0, w !== null ? w : bw, h !== null ? h : bh];
  }

  // composition 内单一子几何的本地包围盒（Rectangle/Ellipse 用 position+size，Path 用坐标极值）。
  // 用于甄别节点 width/height 属性的语义：Line 类节点（data-node-type=8）的 width/height 存的是
  // 矩阵变换后的世界包围盒（「本地水平 path + 旋转 90° 矩阵」的竖线，wh = 线粗 × 线长），而非本地值。
  // 若直接当本地包围盒使用，prect() 会再乘一次矩阵（双重变换），导致横竖方向颠倒
  // （12×1 的横线本应转成 1×12 的竖线，却输出成 12×1 横线）。见 lrect() 的交叉验证。
  comp_local_rect(L) {
    const cid = L.get('composition');
    if (!cid) return null;
    const comp = this.comps.get(cid.slice(1));
    if (comp === undefined) return null;
    const lay = comp.find('Layer');
    if (lay === null || lay.get('matrix')) return null;
    const geoms = [...lay].filter((c) => GEOM.has(c.tag));
    if (geoms.length !== 1) return null;
    const g = geoms[0];
    if (g.tag === 'Rectangle' || g.tag === 'Ellipse') {
      const [cx, cy] = pair(g.get('position')), [sw, sh] = pair(g.get('size'));
      if (sw <= 0 && sh <= 0) return null;
      return [cx - sw / 2, cy - sh / 2, cx + sw / 2, cy + sh / 2];
    }
    if (g.tag === 'Path') return this.path_bbox(g);
    return null;
  }

  // 单一 Path 元素的本地包围盒（按坐标极值；仅支持 M/L/Z 的绝对坐标串）。
  path_bbox(g) {
    const d = this.resolve_path(g.get('data'));
    if (!d || !/^[MLZ0-9eE.,\-\s]+$/.test(d)) return null;
    const nums = [...d.matchAll(/-?\d*\.?\d+(?:[eE]-?\d+)?/g)].map((m) => parseFloat(m[0]));
    if (nums.length < 4 || nums.length % 2) return null;
    const xs = nums.filter((_, i) => i % 2 === 0), ys = nums.filter((_, i) => i % 2 === 1);
    return [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)];
  }

  lrect(L) {
    if (this._rect.has(L)) return this._rect.get(L);
    const w = numn(L.get('width')), h = numn(L.get('height'));
    let geo = null;
    for (const c of L) if (c.tag === 'Rectangle' || c.tag === 'Ellipse') { geo = c; break; }
    if (geo === null && (w === null || h === null)) {
      let g0 = null;
      for (const c of L) if (c.tag === 'Group') { g0 = c; break; }
      if (g0 !== null) { for (const c of g0) if (c.tag === 'Rectangle' || c.tag === 'Ellipse') { geo = c; break; } }
    }
    let r;
    if (w !== null && h !== null) {
      r = [0, 0, w, h];
      // 矩阵含旋转/缩放时，wh 属性可能是变换后的世界包围盒（Line 节点即如此）而非本地值。
      // 用 composition 子几何交叉验证：子几何经矩阵变换后与 wh 吻合 → wh 是世界值，
      // 本地包围盒改用子几何，避免 prect() 二次变换；不吻合则维持 wh（本地值，如旋转矩形）。
      const m = Converter.place(L);
      if (!is_translate(m)) {
        const lr = this.comp_local_rect(L);
        if (lr !== null) {
          const pts = [[lr[0], lr[1]], [lr[2], lr[1]], [lr[0], lr[3]], [lr[2], lr[3]]].map(([x, y]) => apply(m, x, y));
          const ww = Math.max(...pts.map((p) => p[0])) - Math.min(...pts.map((p) => p[0]));
          const hh = Math.max(...pts.map((p) => p[1])) - Math.min(...pts.map((p) => p[1]));
          if (Math.abs(ww - w) < 1 && Math.abs(hh - h) < 1) r = lr.slice();
        }
      }
    } else if (geo !== null) {
      const [cx, cy] = pair(geo.get('position')), [sw, sh] = pair(geo.get('size'));
      const x0 = cx - sw / 2, y0 = cy - sh / 2;
      r = [x0, y0, x0 + (w !== null ? w : sw), y0 + (h !== null ? h : sh)];
    } else if (is_text(L)) {
      r = this.text_rect(L);
    } else {
      const boxes = [];
      for (const [c] of this.expand(L)[0]) { const b = this.prect(c, true); if (b) boxes.push(b); }
      r = boxes.length
        ? [Math.min(...boxes.map((b) => b[0])), Math.min(...boxes.map((b) => b[1])),
            Math.max(...boxes.map((b) => b[2])), Math.max(...boxes.map((b) => b[3]))]
        : [0, 0, w || 0, h || 0];
      // 退化盒（宽高皆 <1）再兜底：这类节点典型是分隔线 —— 既无 width/height 属性、
      // 也无子 Layer（expand 只看直接子 Layer），几何只有两种存法：
      // ① 引用的 composition（Line 节点 data-node-type=8，如 FAQ 分隔线 320:515 →
      //   comp54 的 Path「M0 -0.5 L852 -0.5」+ Stroke #E4E8EE）；
      // ② 内联 Path 子节点（如 Line 38 / 320:491 的
      //   「M0 0L0 0.5L852 0.5L852 0L852 -0.5L0 -0.5L0 0Z」+ Fill —— 852×1 细条轮廓）。
      // 原逻辑给出 [0,0,0,0] 空盒，被 node_css 钳成 1×1px 的「点」，852×1 的分隔线不可见。
      if (Math.abs(r[2] - r[0]) < 1 && Math.abs(r[3] - r[1]) < 1) {
        let lr = this.comp_local_rect(L);
        if (lr === null) {
          const paths = [...L].filter((c) => c.tag === 'Path');
          if (paths.length === 1) lr = this.path_bbox(paths[0]);
        }
        if (lr !== null && (Math.abs(lr[2] - lr[0]) >= 1 || Math.abs(lr[3] - lr[1]) >= 1)) r = lr.slice();
      }
      // 单边声明几何（另一轴为 fill 无属性，w/h 只取到其一）：声明轴若为 fixed 尺寸类型，
      // 以声明值为准。stack 子节点不携带自身位移（位置由父布局算法决定，prect 均从局部
      // (0,0) 起），并集丢失 padding/gap/spacing，会把「固定高度 + 宽度自适应」容器撑矮
      // （如 320:4076 声明 height=554 被并集成子图高度 408，盒装不下内容、图片溢出卡底）。
      if (h !== null && L.get('data-cocraft-height-size-type', 'fixed') === 'fixed'
        && Math.abs((r[3] - r[1]) - h) > 1) r[3] = r[1] + h;
      if (w !== null && L.get('data-cocraft-width-size-type', 'fixed') === 'fixed'
        && Math.abs((r[2] - r[0]) - w) > 1) r[2] = r[0] + w;
    }
    this._rect.set(L, r);
    return r;
  }

  prect(L, mask_aware = false) {
    if (mask_aware && L.get('name', '').startsWith('__masked_by') && L.get('mask')) {
      const mk = this.byid.get(L.get('mask').slice(1));
      if (mk !== undefined && mk !== null) L = mk;
    }
    const [x0, y0, x1, y1] = this.lrect(L);
    const m = Converter.place(L);
    const pts = [[x0, y0], [x1, y0], [x0, y1], [x1, y1]].map(([x, y]) => apply(m, x, y));
    const xs = pts.map((p) => p[0]), ys = pts.map((p) => p[1]);
    return [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)];
  }

  // 节点子树（含自身）在其【父坐标系】中的包围盒。自身盒经 place() 变换（等价 prect），
  // 后代盒沿 place 链逐层累积变换：绝对定位后代（includeInLayout=false / positioning=absolute）
  // 携带 left/top/matrix，可精确还原；流内子层的位置由父布局算法决定、place 无位移，按局部
  // 原点近似（与一阶 overflows 检查的既有近似一致，只增不减，不会漏报）。
  // 自带裁剪（scrollRect / clipToBounds）的节点子树收缩为自身盒：其内部溢出在设计里
  // 本就被该节点裁掉，不应外扩祖先的溢出判定（避免误报）。
  subtree_extent(L) {
    if (this._sub.has(L)) return this._sub.get(L);
    let box = this.prect(L, true).slice();
    // 收缩条件与 build/overflows 的裁剪信号对齐：expand()[2] 涵盖 scrollRect 自身 /
    // clipToBounds / __clip 子层三种裁剪来源；_clipRect 只覆盖前两种，漏 __clip 子层形态
    // （如「详情页」审查结果页：其溢出内容本应被自身裁剪窗裁掉，若向上汇报完整子树
    // 会令带裁剪候选的祖先误判溢出 → 假阳性补裁）。自洽性：内容真溢出时该节点自身
    // need_clip=true 已裁剪（收缩正确）；不溢出时收缩到自身盒与实际范围一致（无害）。
    if (!this.expand(L)[2]) {
      const m = Converter.place(L);
      for (const [c] of this.expand(L)[0]) {
        const b = this.subtree_extent(c); // c 子树在 c 的父（即 L 局部）坐标系
        const pts = [[b[0], b[1]], [b[2], b[1]], [b[0], b[3]], [b[2], b[3]]].map(([x, y]) => apply(m, x, y));
        const xs = pts.map((p) => p[0]), ys = pts.map((p) => p[1]);
        box = [
          Math.min(box[0], ...xs), Math.min(box[1], ...ys),
          Math.max(box[2], ...xs), Math.max(box[3], ...ys),
        ];
      }
    }
    this._sub.set(L, box);
    return box;
  }

  overflows(L) {
    const [x0, y0, x1, y1] = this.lrect(L);
    // 一阶检查：直接子层自身盒越界（原有逻辑，保留）。
    for (const [c] of this.expand(L)[0]) {
      const b = this.prect(c, true);
      if (b[0] < x0 - 1 || b[1] < y0 - 1 || b[2] > x1 + 1 || b[3] > y1 + 1) return true;
    }
    // 嵌套检查：直接子层的子树包围盒越界。修复 scrollRect/__clip 裁剪窗的深层内容
    // 溢出漏检（如「详情页」审查结果页：直接子层自身 366+62=428 ≤ 434 不越界，
    // 但其内部右侧操作面板 531 高越界 → 设计按 scrollRect 裁剪、转译漏检不裁）。
    let deep = false;
    for (const [c] of this.expand(L)[0]) {
      const b = this.subtree_extent(c);
      if (b[0] < x0 - 1 || b[1] < y0 - 1 || b[2] > x1 + 1 || b[3] > y1 + 1) { deep = true; break; }
    }
    if (deep) this.diag.deep_clip += 1;
    return deep;
  }

  stats(L) {
    if (this._stats.has(L)) return this._stats.get(L);
    const st = { text: 0, img: 0, graph: 0, font: 0 };
    if (is_text(L)) {
      st.text = 1;
      const fsList = [];
      for (const t of L.iter('Text')) fsList.push(num(t.get('fontSize'), 12));
      st.font = Math.max(...(fsList.length ? fsList : [12]));
    } else {
      if (L.get('composition') || any([...L], (c) => GEOM.has(c.tag) || c.tag === 'Group')) st.graph += 1;
      if (any(L.findall('Fill'), (f) => f.get('visible') !== 'false' && f.find('ImagePattern') !== null)) st.img += 1;
      for (const [c] of this.expand(L)[0]) {
        const s = this.stats(c);
        st.text += s.text; st.img += s.img; st.graph += s.graph;
        st.font = Math.max(st.font, s.font);
      }
    }
    this._stats.set(L, st);
    return st;
  }

  // 单个绘制元素（Fill / Stroke / 阴影）是否会产生可见像素。
  // 不可见（visible="false"）或无实际颜色 / 图案 / 渐变的，一律视为不产生像素。
  _emitsPaint(c) {
    const t = c.tag;
    if (t === 'Fill') {
      if (c.get('visible') === 'false') return false;
      if (c.find('ImagePattern') !== null) return true;
      return this.paint_value(c, 1, 1) !== null;
    }
    if (t === 'Stroke') {
      if (c.get('visible') === 'false') return false;
      return num(c.get('width'), 1) > 0 && this.first_color(c) !== null;
    }
    if (t === 'DropShadowStyle' || t === 'InnerShadowStyle') {
      return color(c.get('color', '#00000040')) !== null;
    }
    return false;
  }

  // 节点子树是否存在任何会产生可见像素的绘制（可见 Fill / Stroke / 阴影 / 位图）。
  // 用于识别「有几何但零绘制」的空节点 —— 例如设计稿关掉了填充、导出后只剩光几何的
  // Rectangle（其 composition 内仅有几何、无任何 Fill/Stroke）。这类节点渲染为完全空白，
  // 不应为其生成资源占位（否则会触发一次导出得到空白 SVG/PNG，污染资源清单）。
  paints_pixels(L, depth = 0) {
    if (depth > 80) return false;
    const scanDirect = (el) => {
      for (const c of el) {
        if (this._emitsPaint(c)) return true;
        if (c.tag === 'Group' && scanDirect(c)) return true;
      }
      return false;
    };
    if (scanDirect(L)) return true;
    if (L.get('composition')) {
      const comp = this.comps.get(L.get('composition').slice(1));
      if (comp !== undefined) {
        for (const ly of comp) if (ly.tag === 'Layer' && this.paints_pixels(ly, depth + 1)) return true;
      }
    }
    for (const [c] of this.expand(L)[0]) if (this.paints_pixels(c, depth + 1)) return true;
    return false;
  }

  panel_like(L, kids) {
    if (!kids.length) return false;
    let src = L;
    if (L.get('composition')) {
      const comp = this.comps.get(L.get('composition').slice(1));
      if (comp !== undefined && comp.find('Layer') !== null) src = comp.find('Layer');
    }
    let hasGeom = false;
    for (const c of src) if (GEOM.has(c.tag)) { hasGeom = true; break; }
    if (!hasGeom) return false;
    const r = this.lrect(L);
    return !isEmpty(this.paint_css(L, r[2] - r[0], r[3] - r[1], false));
  }

  // 「图像槽容器」：内容实质就是一张（可能被蒙版裁剪的）位图、没有结构化子内容的容器。
  // 典型是 PageX 导出的 logo / 配图槽 —— 容器自身可能带白底 Fill（于是被 panel_like 误判为
  // 面板而下探），内部真正承载位图的是虚拟蒙版组 `__masked_by_矩形`（id=__mask_group_*，
  // 非合法导出 id）。若放任下探，占位会落到蒙版组、id 非法被 export 跳过，整张图丢失。
  // 命中本判定的容器应整体走 graphic() 图像化，用容器自身的合法 id 作占位、导出裁剪后的最终呈现。
  //
  // 判据：无文本、子树含位图；expand 可见子节点中剔除「无可见绘制的纯装饰」后，
  // 剩余每个都是蒙版组（__masked_by）或叶子图像节点（本身承载位图、无结构化子节点），
  // 即容器没有需要按结构转译的子内容。
  is_image_slot(L, st, kids) {
    if (st.text !== 0 || st.img < 1 || !kids.length) return false;
    let hasImageChild = false;
    for (const [c] of kids) {
      if (!this.paints_pixels(c)) continue; // 无可见绘制的纯装饰（空几何 / 隐藏板），忽略
      const masked = c.get('name', '').startsWith('__masked_by');
      const leafImage = this.stats(c).img >= 1 && this.expand(c)[0].length === 0;
      if (!masked && !leafImage) return false; // 存在需按结构转译的子内容 → 不是纯图像槽
      if (masked || leafImage) hasImageChild = true;
    }
    return hasImageChild;
  }

  is_illustration(L, st, layout) {
    if (layout !== null || !isEmpty(this.paint_css(L, 1, 1, false))) return false;
    const g = st.graph, t = st.text;
    if (!(g >= CFG.illus_min_graphics && (st.font <= CFG.illus_max_font || g >= CFG.illus_ratio * Math.max(t, 1)))) return false;
    const [x0, y0, x1, y1] = this.lrect(L);
    return !this.has_big_panel(L, (x1 - x0) * (y1 - y0) * 0.5);
  }

  has_big_panel(L, area) {
    for (const [c] of this.expand(L)[0]) {
      if (!this.expand(c)[0].length) continue;
      const r = this.lrect(c);
      if ((r[2] - r[0]) * (r[3] - r[1]) >= area && !isEmpty(this.paint_css(c, 1, 1, false))) return true;
      if (this.has_big_panel(c, area)) return true;
    }
    return false;
  }

  image_src(L) {
    for (const f of L.iter('Fill')) {
      if (f.get('visible') === 'false') continue;
      const ip = f.find('ImagePattern');
      if (ip === null) continue;
      const ref = ip.get('image') || '';
      if (ref.startsWith('@')) return [this.images.get(ref.slice(1)) || null, ip.get('scaleMode')];
    }
    return [null, null];
  }

  resolve_path(d) {
    if (d && d.startsWith('@')) return this.paths.get(d.slice(1)) || '';
    return d || '';
  }

  static brightness(mat) {
    const p = (mat || '').split(',').map((v) => num(v));
    if (p.length !== 20) return null;
    const k = p[0];
    const diag = new Set([0, 6, 12, 18]);
    if (Math.abs(p[6] - k) > 1e-3 || Math.abs(p[12] - k) > 1e-3 || Math.abs(p[18] - 1) > 1e-3) return null;
    for (let i = 0; i < p.length; i++) if (!diag.has(i) && Math.abs(p[i]) > 1e-3) return null;
    return k;
  }

  // ardot 对「矩形派生路径」（平滑圆角 / 四角独立半径）挂有圆角元数据（data-corner-radius 等）。
  // 这类路径因平滑系数把贝塞尔端点拉入对角线内侧，round_rect 的边缘贴点检测必然失败；
  // 故优先读元数据直接生成 border-radius。data-size 与宿主尺寸不符时视为不可信，交回原逻辑。
  // 局限：data-corner-smoothing（连续圆角/超椭圆）CSS 无原生等价，按圆弧 border-radius 近似。
  static path_meta_radius(geo, w, h) {
    const base = num(geo.get('data-corner-radius'));
    if (base <= 0) return null;
    const size = geo.get('data-size');
    if (!size) return null; // 无 data-size 无法核对宿主尺寸（含 1x1 探测调用点），不启用
    const [sw, sh] = pair(size);
    if (Math.abs(sw - w) > 1.5 || Math.abs(sh - h) > 1.5) return null;
    const cap = Math.max(Math.min(w, h) / 2, 0);
    if (geo.get('data-rectangle-corner-radii-independent') === 'true') {
      const tl = num(geo.get('data-rectangle-top-left-corner-radius'), base);
      const tr = num(geo.get('data-rectangle-top-right-corner-radius'), base);
      const br = num(geo.get('data-rectangle-bottom-right-corner-radius'), base);
      const bl = num(geo.get('data-rectangle-bottom-left-corner-radius'), base);
      const rs = [tl, tr, br, bl].map((r) => Math.min(Math.max(r, 0), cap));
      if (Math.max(...rs) - Math.min(...rs) < 0.5) return px(rs[0]);
      return rs.map((r) => px(r)).join(' ');
    }
    return px(Math.min(base, cap));
  }

  static round_rect(d, w, h) {
    const toks = [...d.matchAll(/[A-Za-z]|-?\d*\.?\d+(?:[eE]-?\d+)?/g)].map((m) => m[0]);
    if (!toks.length || any(toks, (t) => /^[A-Za-z]/.test(t) && !'MLCZ'.includes(t))) return null;
    const ends = [], pts = [];
    let cmd = null, buf = [];
    for (const t of toks.concat(['Z'])) {
      if (/^[A-Za-z]/.test(t)) { cmd = t; buf = []; continue; }
      buf.push(parseFloat(t));
      const need = cmd === 'C' ? 6 : 2;
      if (buf.length === need) {
        const ps = [];
        for (let i = 0; i < need; i += 2) ps.push([buf[i], buf[i + 1]]);
        for (const p of ps) pts.push(p);
        ends.push(ps[ps.length - 1]);
        buf = [];
      }
    }
    if (ends.length < 4 || ends.length > 16) return null;
    const tol = 0.6;
    const on_edge = (p) => (Math.abs(p[0]) < tol || Math.abs(p[0] - w) < tol || Math.abs(p[1]) < tol || Math.abs(p[1] - h) < tol);
    if (!all(pts, (p) => on_edge(p) && -tol < p[0] && p[0] < w + tol && -tol < p[1] && p[1] < h + tol)) return null;
    const near = (a, b) => Math.abs(a[0] - b[0]) < tol && Math.abs(a[1] - b[1]) < tol;
    const corner = (cx, cy, edge_y) => {
      if (any(ends, (p) => near(p, [cx, cy]))) return 0.0;
      const xs = ends.filter((p) => Math.abs(p[1] - edge_y) < tol).map((p) => Math.abs(p[0] - cx));
      return xs.length ? Math.min(...xs) : 0.0;
    };
    let rs = [corner(0, 0, 0), corner(w, 0, 0), corner(w, h, h), corner(0, h, h)];
    rs = rs.map((r) => Math.min(r, Math.min(w, h) / 2));
    if (!any(rs, (r) => r)) return '';
    if (Math.max(...rs) - Math.min(...rs) < 0.5) return px(rs[0]);
    return rs.map((r) => px(r)).join(' ');
  }

  static edge_line(d, w, h) {
    if (!d || !/^[MLZ0-9eE.,\-\s]+$/.test(d)) return null;
    const nums = [...d.matchAll(/-?\d*\.?\d+(?:[eE]-?\d+)?/g)].map((m) => parseFloat(m[0]));
    if (nums.length < 4 || nums.length % 2) return null;
    const xs = nums.filter((_, i) => i % 2 === 0), ys = nums.filter((_, i) => i % 2 === 1);
    const x0 = Math.min(...xs), x1 = Math.max(...xs), y0 = Math.min(...ys), y1 = Math.max(...ys);
    if (y1 - y0 <= 2 && x0 <= 1 && x1 >= w - 1) {
      if (Math.abs(y1 - h) <= 1) return ['bottom', y1 - y0];
      if (Math.abs(y0) <= 1) return ['top', y1 - y0];
    }
    if (x1 - x0 <= 2 && y0 <= 1 && y1 >= h - 1) {
      if (Math.abs(x1 - w) <= 1) return ['right', x1 - x0];
      if (Math.abs(x0) <= 1) return ['left', x1 - x0];
    }
    return null;
  }

  group_paint(g, w, h) {
    const geoms = [...g].filter((c) => GEOM.has(c.tag));
    if (geoms.length !== 1) return [[], [], null];
    const geo = geoms[0], fills = g.findall('Fill');
    if (geo.tag === 'Rectangle') {
      const [cx, cy] = pair(geo.get('position')), [sw, sh] = pair(geo.get('size'));
      if (Math.abs(sw - w) <= 1 && Math.abs(sh - h) <= 1 && Math.abs(cx - w / 2) <= 1 && Math.abs(cy - h / 2) <= 1) {
        const rr = num(geo.get('roundness'));
        const bgs = fills.map((f) => this.paint_value(f, w, h)).filter((b) => b);
        return [bgs, [], (rr > 0 ? px(Math.min(rr, Math.min(w, h) / 2)) : null)];
      }
      return [[], [], null];
    }
    if (geo.tag === 'Path') {
      const d = this.resolve_path(geo.get('data'));
      const e = Converter.edge_line(d, w, h);
      const c = fills.length ? this.first_color(fills[fills.length - 1]) : null;
      if (e && c) {
        const t = px(e[1]);
        const off = { bottom: '0 -' + t, top: '0 ' + t, left: t + ' 0', right: '-' + t + ' 0' }[e[0]];
        return [[], ['inset ' + off + ' 0 0 ' + c], null];
      }
      const rr = Converter.round_rect(d, w, h);
      if (rr !== null) {
        return [fills.map((f) => this.paint_value(f, w, h)).filter((b) => b), [], rr || null];
      }
      const meta = Converter.path_meta_radius(geo, w, h); // round_rect 失败（如平滑圆角）时元数据兜底
      if (meta !== null) {
        return [fills.map((f) => this.paint_value(f, w, h)).filter((b) => b), [], meta];
      }
    }
    return [[], [], null];
  }

  grad_stops(g, alpha) {
    return g.findall('ColorStop').map((s) => [num(s.get('offset')), color(s.get('color'), alpha) || 'transparent']);
  }

  linear(g, w, h, alpha) {
    const stops = this.grad_stops(g, alpha);
    if (!stops.length) return null;
    const m = parse_mat(g.get('matrix'));
    const sp = g.get('startPoint') ? pair(g.get('startPoint')) : [0, 0];
    const ep = g.get('endPoint') ? pair(g.get('endPoint')) : [1, 0];
    let [sx, sy] = apply(m, sp[0], sp[1]), [ex, ey] = apply(m, ep[0], ep[1]);
    if (g.get('fitsToGeometry') !== 'false') { sx *= w; sy *= h; ex *= w; ey *= h; }
    const dx = ex - sx, dy = ey - sy;
    const ln = Math.hypot(dx, dy);
    if (ln < 1e-6 || w <= 0 || h <= 0) return stops[0][1];
    const ang = Math.atan2(dx, -dy);
    const L = (Math.abs(w * Math.sin(ang)) + Math.abs(h * Math.cos(ang))) || 1;
    const ux = dx / ln, uy = dy / ln;
    const out = [];
    for (const [t, c] of stops) {
      const p = ((sx + t * dx - w / 2) * ux + (sy + t * dy - h / 2) * uy) / L + 0.5;
      out.push(`${c} ${fmt(p * 100, 1)}%`);
    }
    return `linear-gradient(${fmt(pymod(ang * 180 / Math.PI, 360), 1)}deg, ${out.join(', ')})`;
  }

  radial(g, w, h, alpha) {
    const stops = this.grad_stops(g, alpha);
    if (!stops.length) return null;
    const m = parse_mat(g.get('matrix'));
    let [cx, cy] = apply(m, ...pair(g.get('center')));
    const rad = num(g.get('radius'), 1);
    let rx = Math.hypot(m[0], m[1]) * rad, ry = Math.hypot(m[2], m[3]) * rad;
    if (g.get('fitsToGeometry') !== 'false') { cx *= w; cy *= h; rx *= w; ry *= h; }
    const out = stops.map(([t, c]) => `${c} ${fmt(t * 100, 1)}%`).join(', ');
    return `radial-gradient(${px(Math.max(rx, 1))} ${px(Math.max(ry, 1))} at ${px(cx)} ${px(cy)}, ${out})`;
  }

  paint_value(f, w, h) {
    if (f.get('visible') === 'false') return null;
    const a = num(f.get('alpha'), 1);
    if (f.get('color')) return color(f.get('color'), a);
    let g = f.find('LinearGradient');
    if (g !== null) return this.linear(g, w, h, a);
    g = f.find('RadialGradient');
    if (g !== null) return this.radial(g, w, h, a);
    return null;
  }

  first_color(f) {
    if (f === null || f === undefined) return null;
    if (f.get('visible') === 'false') return null;
    if (f.get('color')) return color(f.get('color'), num(f.get('alpha'), 1));
    const st = f.find('.//ColorStop');
    return st !== null ? color(st.get('color'), num(f.get('alpha'), 1)) : null;
  }

  paint_css(L, w, h, shape) {
    let src = L;
    if (L.get('composition')) {
      const comp = this.comps.get(L.get('composition').slice(1));
      if (comp !== undefined && comp.find('Layer') !== null) src = comp.find('Layer');
    }
    const css = {}; let shadows = [];
    const line = shape && Math.min(w, h) <= 2;
    let radius = null, clip_path = null;
    let geo = null;
    for (const c of src) if (GEOM.has(c.tag)) { geo = c; break; }
    if (geo !== null) {
      if (geo.tag === 'Rectangle') {
        const rr = num(geo.get('roundness'));
        radius = rr > 0 ? px(Math.min(rr, Math.min(w, h) / 2)) : null;
      } else if (geo.tag === 'Ellipse') {
        radius = '50%';
      } else if (geo.tag === 'Path' && !line) {
        const d = this.resolve_path(geo.get('data'));
        const rr = Converter.round_rect(d, w, h);
        if (rr) radius = rr;
        else if (rr === null && shape && d.length < 6000 && SAFE_PATH.test(d)) clip_path = `path("${d.replace(/\s+/g, ' ').trim()}")`;
        // 元数据圆角兜底：仅在 round_rect 失败且 clip-path 不可用时启用（clip-path 用真实
        // 路径裁剪，对平滑圆角的还原比 border-radius 圆弧近似更精确，不得被元数据挤占）。
        else if (rr === null) {
          let meta = Converter.path_meta_radius(geo, w, h);
          if (meta === null) {
            // ardot「圆角矩形裁剪容器」存法：节点自身绘制为背景 Path（带圆角元数据），
            // 内容层经 __clip_mask 蒙版裁剪。此类节点常为自适应（无声明尺寸），lrect
            // 落到内容并集，与路径 data-size 不符导致元数据被误判不可信。蒙版签名可
            // 证实该路径即容器背景，此时以路径 data-size 为基准重取元数据（不影响
            // 上方 round_rect / clip-path 的优先级）。
            const size = geo.get('data-size');
            // 防护 1：节点须有能产出实际绘制的可见背景 Fill（与 paint_value 的真值条件
            // 严格对齐：color 或 LinearGradient/RadialGradient）——本旁路语义是「背景
            // 路径的圆角」，且 isEmpty(paint_css) 在 is_illustration / has_big_panel /
            // 分组折叠（1×1 探测与真实尺寸调用）中被用作分类依据，Fill 不产出绘制
            // （ImagePattern / 空Fill / visible=false）的节点若因此从「无绘制」变
            // 「有绘制」会翻转这些分类，故排除。
            // 防护 2：data-size 两个分量须为正，畸形值（如单数字）pair 会补 0，
            // 导致 cap=0 产出无意义的 border-radius:0。
            // 防护 3：节点放置矩阵须为等比单位缩放（|det|²开方≈1）。缩放实例的组件
            // 路径 data-size 未缩放而实例盒已缩放，covers 判定会失真（缩小恒覆盖），
            // 元数据圆角按原始值输出会偏大，此时跳过本旁路。
            const hasFill = [...src].some((c) => c.tag === 'Fill' && c.get('visible') !== 'false'
              && (c.get('color') || c.find('LinearGradient') !== null || c.find('RadialGradient') !== null));
            const ps = size ? pair(size) : [0, 0];
            const pm = Converter.place(L);
            const k = Math.sqrt(Math.abs(pm[0] * pm[3] - pm[1] * pm[2]));
            const unscaled = Math.abs(k - 1) < 0.02;
            // 旁路 A（强证据）：「圆角矩形裁剪容器」蒙版三件套签名。
            // 旁路 B（路径即背景板）：节点自身绘制为该 Path（首几何）+ 背景覆盖语义成立
            //   ——路径 data-size 覆盖节点内容盒（≥ w/h）。路径盖住全部内容时它是容器
            //   背景板而非内嵌小形状（内嵌形状会小于内容盒，被此条件排除）。注意 1×1
            //   探测调用下 w/h=1 恒被覆盖，但防护 1 已保证探测结果与修改前一致。
            const covers = ps[0] >= w - 0.5 && ps[1] >= h - 0.5;
            if (unscaled && hasFill && ps[0] > 0 && ps[1] > 0
              && (this.is_round_clip_container(L, geo) || covers)) {
              meta = Converter.path_meta_radius(geo, ps[0], ps[1]);
            }
          }
          if (meta) radius = meta;
        }
      }
    }
    let bgs = [], gshadows = [];
    const r0 = this.lrect(L);
    const gw = r0[2] - r0[0], gh = r0[3] - r0[1];
    for (const c of src) {
      if (c.tag === 'Fill') {
        const b = this.paint_value(c, w, h);
        if (b) bgs.push(b);
      } else if (c.tag === 'Group' && geo === null && !shape) {
        const [gb, gs, gr] = this.group_paint(c, gw, gh);
        bgs = bgs.concat(gb);
        gshadows = gs.concat(gshadows);
        radius = radius || gr;
      }
    }
    bgs.reverse();
    if (bgs.length) {
      css.background = bgs.map((b, i) => (i === bgs.length - 1 || b.includes('gradient')) ? b : `linear-gradient(${b},${b})`).join(', ');
    }
    let dashed = false;
    const strokes = src.findall('Stroke').slice().reverse();
    for (const s of strokes) {
      const c = this.first_color(s);
      const sw = num(s.get('width'), 1);
      if (!c || sw <= 0) continue;
      if (line) {
        if (!('background' in css)) css.background = c;
      } else if (s.get('dashes') && !dashed) {
        dashed = true;
        const off = dget({ outside: 0, center: -sw / 2 }, s.get('align'), -sw);
        css.outline = `${px(sw)} dashed ${c}`;
        css['outline-offset'] = px(off);
      } else {
        const spread = dget({ outside: '', center: '' }, s.get('align'), 'inset ');
        shadows.push(`${spread}0 0 0 ${px(s.get('align') === 'center' ? sw / 2 : sw)} ${c}`);
      }
    }
    const effect_src = [L].concat(src !== L ? [src] : []);
    const filters = [];
    for (const s of effect_src) {
      for (const e of s) {
        if (e.tag === 'DropShadowStyle' || e.tag === 'InnerShadowStyle') {
          const c = color(e.get('color', '#00000040'));
          if (c) shadows.push(`${e.tag === 'InnerShadowStyle' ? 'inset ' : ''}${px(num(e.get('offsetX')))} ${px(num(e.get('offsetY')))} ${px(2 * blur_of(e))} ${c}`);
        } else if (e.tag === 'BackgroundBlurStyle' && blur_of(e) > 0) {
          css['backdrop-filter'] = `blur(${px(blur_of(e))})`;
        } else if (e.tag === 'BlurFilter' && blur_of(e) > 0) {
          filters.push(`blur(${px(blur_of(e))})`);
        } else if (e.tag === 'ColorMatrixFilter') {
          const k = Converter.brightness(e.get('matrix'));
          if (k !== null && Math.abs(k - 1) > 1e-3) filters.push(`brightness(${fmt(k, 3)})`);
        }
      }
    }
    if (filters.length) css.filter = filters.join(' ');
    shadows = gshadows.concat(shadows);
    if (shadows.length) css['box-shadow'] = shadows.join(', ');
    if (isEmpty(css)) return {};
    if (radius) css['border-radius'] = radius;
    if (clip_path) css['clip-path'] = clip_path;
    return css;
  }

  base(L, kind, flow, ox, oy) {
    const n = new N(kind, L.get('name', ''));
    n.nid = L.get('id') || null;
    // 布局槽包装层（name=__slot / data-layout-slot）的 id 是合成 id（在合法 id 后追加 __slot
    // 后缀），不是合法导出 id，export_nodes 无法按其导出、apply 会跳过。真实可导出节点是其唯一
    // 可见子层（如含镜像矩阵的小尺寸图标组）；槽与子层同盒，以子层 id
    // 直出。修复须落在转译器源头而非回填时改 HTML（改 HTML 在重转译后会回退）。
    if (n.nid !== null && n.nid.endsWith('__slot')) {
      const kid = [...L].find((c) => c.tag === 'Layer' && this.visible(c)
        && /^[0-9]+:[0-9]+(;[0-9]+:[0-9]+)*$/.test(c.get('id') || ''));
      if (kid) n.nid = kid.get('id');
    }
    n.flow = flow;
    const m = Converter.place(L);
    const r = this.lrect(L);
    if (is_translate(m)) {
      n.x = ox + m[4] + r[0]; n.y = oy + m[5] + r[1]; n.w = r[2] - r[0]; n.h = r[3] - r[1];
    } else {
      const b = this.prect(L);
      n.x = ox + b[0]; n.y = oy + b[1]; n.w = b[2] - b[0]; n.h = b[3] - b[1];
    }
    n.wt = L.get('data-cocraft-width-size-type', 'fixed');
    n.ht = L.get('data-cocraft-height-size-type', 'fixed');
    n.grow = (L.get('flex') !== null) || num(L.get('data-stack-child-primary-grow')) > 0;
    n.stretch = L.get('data-stack-child-align-self') === 'stretch';
    n.opacity = num(L.get('alpha'), 1);
    n.blend = dget(BLEND, L.get('blendMode'));
    n.po = L.get('data-page-offset');
    n.comp = L.get('data-component-id');
    n.compName = n.comp ? (n.name || null) : null; // 实例 Layer 的 name 即组件名（设计师命名，可能为 generic 名，由消费方过滤）
    return n;
  }

  // 蒙版组 → 裁剪容器。mask 属性原本在结构化路径没有任何消费者（prect 的几何代理只影响
  // 尺寸、svg_layer 只在 --svg-icons 路径生效、is_image_slot 只做图像槽判定），蒙版组又是
  // 无 paint / 无 layout 的透明组，走 build() 穿透分支后子节点被提升为兄弟，设计稿的裁剪
  // 语义（元素从卡片探出、超出部分被切平，如手机从卡片底部探出被裁切）彻底丢失。
  // 此处生成 overflow:hidden 的裁剪容器：尺寸与圆角取蒙版几何；蒙版填充不渲染为容器底色
  // （ground truth：ardot 导出的 SVG 中蒙版节点的填充只进 <mask> 定义、不作为可见
  // 层绘制），子节点按蒙版盒原点嵌套其中。
  masked_container(L, flow, ox, oy) {
    const mk = this.byid.get(L.get('mask').slice(1));
    if (mk === undefined || mk === null) return null;
    const m = Converter.place(L), mm = Converter.place(mk);
    // 蒙版或蒙版组自身含旋转/缩放：CSS overflow + border-radius 无法忠实还原，维持原穿透行为
    if (!is_translate(m) || !is_translate(mm)) return null;
    const mlr = this.lrect(mk);
    const w = mlr[2] - mlr[0], h = mlr[3] - mlr[1];
    if (w < 1 || h < 1) return null;
    // 蒙版矩形从父坐标系换算到蒙版组本地坐标系（蒙版与蒙版组各自仅平移）
    const r = [mlr[0] + mm[4] - m[4], mlr[1] + mm[5] - m[5], mlr[2] + mm[4] - m[4], mlr[3] + mm[5] - m[5]];
    const [kids, layout] = this.expand(L);
    if (!kids.length) return null; // 空蒙版组无内容可裁，走原逻辑
    const n = this.base(L, 'box', flow, ox, oy);
    n.x = ox + m[4] + r[0]; n.y = oy + m[5] + r[1];
    n.w = w; n.h = h;
    n.clip = true; // overflow:hidden —— 蒙版裁剪的 CSS 等价物
    // shape 模式取蒙版形状：圆角矩形出 border-radius，平滑圆角 Path（round_rect 无法识别，
    // 如 UIKits 光晕类平滑圆角蒙版）出 clip-path path(...)，避免退化为方角 bbox 裁剪。
    // 蒙版填充/滤镜仍不渲染（只保留裁剪几何）。line 分支仅 min(w,h)≤2 触发，蒙版已 ≥1px 尺寸安全。
    const mp = this.paint_css(mk, w, h, true);
    n.paint = {};
    if (mp['border-radius']) n.paint['border-radius'] = mp['border-radius'];
    if (mp['clip-path']) n.paint['clip-path'] = mp['clip-path'];
    // 空形状（蒙版无圆角无路径）保持空对象而非 null：下游 annotate()/emitter 有 `'x' in n.paint` 判定
    for (const [c, inl] of kids) n.kids = n.kids.concat(this.build(c, inl && layout !== null, -r[0], -r[1], n.w));
    if (!n.kids.length) return null;
    // 蒙版组带 __layout 子层：保留布局供 flow 子节点排版（本文件无此形态，理论兜底）
    if (layout !== null) n.layout = Converter.layout_of(layout);
    n.flow_text = any(n.kids, (k) => k.flow && (k.kind === 'text' || k.flow_text));
    return [n];
  }

  build(L, in_layout, ox = 0.0, oy = 0.0, pw = null) {
    const flow = in_layout && Converter.is_flow(L);
    if (is_text(L)) return [this.text_node(L, this.base(L, 'text', flow, ox, oy), pw)];
    // 蒙版组：__masked_by_* 虚拟组的 mask 属性指向兄弟几何节点，表达「内容被裁剪到蒙版
    // 形状」（如圆角矩形蒙版裁剪探出手机的 Mask group 形态）。
    // 结构化下探时转成「裁剪容器」，避免其作为透明组被穿透、蒙版边界连同裁剪一起丢失。
    // 纯图像蒙版组不受影响：其外层容器在 graphic 阶段被 is_image_slot 整体导出 PNG。
    if (L.get('name', '').startsWith('__masked_by') && L.get('mask')) {
      const mc = this.masked_container(L, flow, ox, oy);
      if (mc !== null) return mc;
    }
    const st = this.stats(L);
    if (st.text === 0) {
      const [k0, lay0] = this.expand(L);
      const icons = k0.filter(([c, inl]) => inl && Converter.is_flow(c));
      // 图像槽容器优先整体图像化（用容器自身合法 id），避免被 panel_like 误判为面板后下探、
      // 把占位落到内部非法 id 的蒙版组（见 is_image_slot）。
      if (this.is_image_slot(L, st, k0)) return this.graphic(L, flow, ox, oy);
      if (!(lay0 !== null && icons.length >= 2) && !this.panel_like(L, k0)) return this.graphic(L, flow, ox, oy);
    }
    const [kids, layout, clip] = this.expand(L);
    if (this.is_illustration(L, st, layout)) {
      const n = this.base(L, 'ph', flow, ox, oy);
      n.img = true;
      [n.src, n.fit] = this.image_src(L);
      return [n];
    }
    const m = Converter.place(L);
    const r = this.lrect(L);
    const paint = this.paint_css(L, r[2] - r[0], r[3] - r[1], false);
    const need_clip = clip && this.overflows(L);
    if (!flow && layout === null && isEmpty(paint) && !need_clip && !L.get('blendMode')
      && num(L.get('alpha'), 1) >= 0.999 && is_translate(m)) {
      let out = [];
      for (const [c] of kids) out = out.concat(this.build(c, false, ox + m[4], oy + m[5], pw));
      return out;
    }
    const n = this.base(L, 'box', flow, ox, oy);
    n.paint = paint; n.clip = need_clip;
    if (layout !== null) {
      n.layout = Converter.layout_of(layout);
    } else {
      n.wt = n.ht = 'fixed';
      n.grow = n.stretch = false;
    }
    const rows = kids.filter(([c, inl]) => inl && c.get('name', '').startsWith('__wrap_row')).map(([c]) => c);
    const flow_kids = kids.filter(([c, inl]) => inl && Converter.is_flow(c)).map(([c]) => c);
    if (layout !== null && rows.length && rows.length === flow_kids.length) {
      Object.assign(n.layout, { dir: 'row', wrap: true, rgap: n.layout.gap, gap: num(rows[0].get('gap')) });
      for (const [c, inl] of kids) {
        if (rows.includes(c)) {
          for (const g of c) if (g.tag === 'Layer' && this.visible(g)) n.kids = n.kids.concat(this.build(g, true, 0, 0, n.w));
        } else {
          n.kids = n.kids.concat(this.build(c, inl, -r[0], -r[1], n.w));
        }
      }
    } else {
      for (const [c, inl] of kids) n.kids = n.kids.concat(this.build(c, inl && layout !== null, -r[0], -r[1], n.w));
    }
    if (!n.kids.length && isEmpty(paint)) return [];
    n.flow_text = any(n.kids, (k) => k.flow && (k.kind === 'text' || k.flow_text));
    if (n.layout === null) this.flowify(n);
    n.fits = Converter.content_fits(n);
    return [this.collapse(n)];
  }

  static content_fits(n) {
    const lay = n.layout, fk = n.kids.filter((k) => k.flow);
    if (n.inferred || !lay || !fk.length || lay.wrap) return true;
    const t = lay.pad[0], b = lay.pad[2];
    let need;
    if (lay.dir === 'column') need = t + b + sum(fk.map((k) => k.h)) + lay.gap * (fk.length - 1);
    else need = t + b + Math.max(...fk.map((k) => k.h));
    return need <= n.h + 0.5;
  }

  collapse(n) {
    if (n.kind !== 'box' || !isEmpty(n.paint) || n.clip || n.opacity < 0.999 || n.blend || n.kids.length !== 1
      || n.inferred || (n.layout && !arrEq(n.layout.pad, [0, 0, 0, 0]))) return n;
    const c = n.kids[0];
    if (n.layout !== null && !c.flow) return n;
    if (n.layout === null && (Math.abs(c.x) > 0.5 || Math.abs(c.y) > 0.5)) return n;
    for (const [t, a, b] of [[n.wt, n.w, c.w], [n.ht, n.h, c.h]]) {
      if (t !== 'hug' && Math.abs(a - b) > 1) return n;
    }
    if (c.kind === 'box' && c.layout === null && (n.flow || n.wt === 'hug' || n.ht === 'hug')) return n;
    if (n.layout === null) { c.x = n.x + c.x; c.y = n.y + c.y; } else { c.x = n.x; c.y = n.y; }
    c.flow = n.flow; c.grow = n.grow; c.stretch = n.stretch;
    c.static = false;
    c.comp = c.comp || n.comp;
    c.compName = c.compName || n.compName; // 折叠时实例标记跟随幸存代表节点（组件实例根被折叠不丢标记）
    if (n.wt === 'fixed' && c.wt !== 'fixed') c.wt = 'fixed';
    if (n.ht === 'fixed' && c.ht !== 'fixed') c.ht = 'fixed';
    if (n.wt === 'fill') c.wt = 'fill';
    if (n.ht === 'fill') c.ht = 'fill';
    return c;
  }

  flowify(n, root = false) {
    if (n.kids.length && n.kids[0].kind === 'shape' && isEmpty(n.paint)) {
      const b = n.kids[0];
      if (Math.abs(b.x) < 1 && Math.abs(b.y) < 1 && Math.abs(b.w - n.w) < 1 && Math.abs(b.h - n.h) < 1
        && !b.transform && !('clip-path' in b.paint) && b.opacity >= 0.999 && !b.blend) {
        n.paint = { ...b.paint };
        n.kids.shift();
      }
    }
    const [ok, why] = this.infer_stack(n, root);
    if (ok) return;
    if (why) this.diag.fallback.push([n.name, why]);
    const cands = n.kids.filter((k) => !k.flow);
    if (!cands.length) return;
    const k = maxBy(cands, (c) => c.y + c.h);
    if (!(k.kind === 'text' || (k.kind === 'box' && (k.flow_text || k.pad_top !== null)))) return;
    if (k.transform || k.anchor || any(n.kids, (o) => o !== k && o.y + o.h > k.y + k.h + 1)) return;
    // 防护：n 是裁剪窗口（__clip/scrollRect + 内容溢出，见 build 的 need_clip）且被选中的
    // 静态子节点自身越出窗口底部——设计意图是按窗口几何裁剪（overflow:hidden 裁掉越界内容），
    // 不能把溢出深度转成 padding：padding 在盒内会把窗口撑大，令裁剪失效、容器被撑高。
    // 此时保持固定 height、子节点按设计坐标绝对定位，由 overflow:hidden 完成裁剪。
    if (n.clip && k.y + k.h > n.h + 1) return;
    k.static = true;
    n.pad_top = Math.max(0.0, k.y);
    n.pad_bottom = Math.max(0.0, n.h - (k.y + k.h));
  }

  static to_flow(k) {
    k.flow = true; k.static = false; k.anchor = null;
    k.grow = k.stretch = false;
    if (k.wt === 'fill') k.wt = 'fixed';
    if (k.ht === 'fill') k.ht = 'fixed';
  }

  static centered(k, W) {
    return k.x > 1 && k.w < W * 0.95 && Math.abs(k.x + k.w / 2 - W / 2) < 2;
  }

  static split(ks, axis) {
    let a0, sz;
    if (axis === 'y') { a0 = (k) => k.y; sz = (k) => k.h; }
    else { a0 = (k) => k.x; sz = (k) => k.w; }
    const groups = [];
    const sorted = ks.slice().sort((A, B) => (a0(A) - a0(B)) || (A.z - B.z));
    for (const k of sorted) {
      if (groups.length && a0(k) < groups[groups.length - 1][1] - 0.5) {
        groups[groups.length - 1][0].push(k);
        groups[groups.length - 1][1] = Math.max(groups[groups.length - 1][1], a0(k) + sz(k));
      } else {
        groups.push([[k], a0(k) + sz(k)]);
      }
    }
    return groups.map((g) => g[0].slice().sort((A, B) => A.z - B.z));
  }

  static absorbable(ks) {
    const o = ks.slice().sort((A, B) => A.z - B.z);
    const bg = o[0];
    if (bg.transform || !(bg.kind === 'shape' || bg.kind === 'ph' || (bg.kind === 'box' && !bg.kids.length && !isEmpty(bg.paint)))) return null;
    for (const k of o.slice(1)) {
      if (k.x < bg.x - 1 || k.y < bg.y - 1 || k.x + k.w > bg.x + bg.w + 1 || k.y + k.h > bg.y + bg.h + 1) return null;
    }
    return bg;
  }

  splittable(ks) {
    return Converter.split(ks, 'x').length >= 2 || Converter.absorbable(ks) !== null;
  }

  infer_stack(n, root = false) {
    const kids = n.kids;
    if (!kids.length) return [false, null];
    if (any(kids, (k) => k.transform)) return [false, '子节点含旋转 / 斜切'];
    for (let i = 0; i < kids.length; i++) kids[i].z = i;
    const layers = kids.filter((k) => (k.kind === 'ph' || k.kind === 'shape') && (k.x < -1 || k.y < -1 || k.x + k.w > n.w + 1 || k.y + k.h > n.h + 1));
    const lid = new Set(layers);
    const rest = kids.filter((k) => !lid.has(k));
    if (!rest.length) return [false, '仅含溢出容器的图形'];
    if (!root && Math.max(...rest.map((k) => k.y + k.h)) > n.h + 0.5) return [false, '内容超出容器（设计上有意溢出）'];
    const bands = Converter.split(rest, 'y');
    if (bands.length === 1 && rest.length > 1 && !this.splittable(rest)) return [false, '子节点整体重叠'];
    let [lay, out] = this.arrange_col(bands, n.w, n.h);
    if (out.length === 1) {
      const b = out[0];
      if (b.name === '__band' && b.layout && isEmpty(b.paint) && Math.abs(b.x) < 0.5 && Math.abs(b.mt) < 0.5
        && Math.abs(b.w - n.w) < 1 && Math.abs(b.h - n.h) < 1 && !b.aself) {
        lay = b.layout; out = b.kids;
      }
    }
    const zmin = Math.min(...rest.map((k) => k.z));
    n.kids = layers.filter((k) => k.z < zmin).concat(out, layers.filter((k) => k.z >= zmin));
    n.layout = lay;
    n.inferred = n.flow_text = true;
    return [true, null];
  }

  arrange_col(bands, W, H) {
    const out = []; let prev = 0.0;
    for (const b of bands) {
      const node = this.region(b);
      node.aself = null;
      if (Converter.centered(node, W)) { node.aself = 'center'; node.ml = 0.0; }
      else node.ml = node.x;
      node.mt = node.y - prev;
      prev = node.y + node.h;
      out.push(node);
    }
    let pad_b = Math.max(0.0, H - prev);
    let justify = null;
    if (out.length === 1 && out[0].mt > 0.5 && Math.abs(out[0].mt - pad_b) < 1) {
      justify = 'center'; out[0].mt = 0.0; pad_b = 0.0;
    } else if (pad_b > 120 && pad_b > prev * 0.6) {
      pad_b = 0.0;
    }
    const grouped = Converter.group_inset(out, W);
    return [{ dir: 'column', gap: 0, pad: [0, 0, pad_b, 0], wrap: false, rgap: 0, align: 'flex-start', justify }, grouped];
  }

  region(ks) {
    if (ks.length === 1) { Converter.to_flow(ks[0]); return ks[0]; }
    const x0 = Math.min(...ks.map((k) => k.x)), y0 = Math.min(...ks.map((k) => k.y));
    const x1 = Math.max(...ks.map((k) => k.x + k.w)), y1 = Math.max(...ks.map((k) => k.y + k.h));
    const w = new N('box', '__band');
    w.flow = true; w.inferred = true;
    w.x = x0; w.y = y0; w.w = x1 - x0; w.h = y1 - y0;
    w.z = Math.min(...ks.map((k) => k.z));
    for (const k of ks) { k.x -= x0; k.y -= y0; }
    w.flow_text = any(ks, (k) => k.kind === 'text' || k.flow_text);
    const bands = Converter.split(ks, 'y');
    if (bands.length >= 2) {
      [w.layout, w.kids] = this.arrange_col(bands, w.w, w.h);
      w.wt = w.ht = 'hug';
      return w;
    }
    const cols = Converter.split(ks, 'x');
    if (cols.length >= 2) { this.arrange_row(w, cols); return w; }
    const bg = Converter.absorbable(ks);
    if (bg !== null) { this.absorb(w, ks, bg); return w; }
    w.wt = w.ht = 'fixed';
    w.stacked = true;
    w.kids = ks.slice().sort((A, B) => A.z - B.z);
    return w;
  }

  arrange_row(w, cols) {
    const nodes = cols.map((c) => this.region(c)).sort((A, B) => A.x - B.x);
    const tops = nodes.map((k) => k.y);
    const mids = nodes.map((k) => k.y + k.h / 2);
    const bots = nodes.map((k) => k.y + k.h);
    const spread = (v) => Math.max(...v) - Math.min(...v) < 1;
    const align = spread(tops) ? 'flex-start' : spread(mids) ? 'center' : spread(bots) ? 'flex-end' : 'flex-start';
    const gaps = [];
    for (let i = 0; i < nodes.length - 1; i++) gaps.push(nodes[i + 1].x - (nodes[i].x + nodes[i].w));
    const uniform = gaps.length >= 2 && all(gaps, (g) => g >= -0.5) && (Math.max(...gaps) - Math.min(...gaps) < 1);
    const gap = uniform ? Math.max(0.0, gaps[0]) : 0;
    w.layout = { dir: 'row', gap, pad: [0, 0, 0, 0], wrap: false, rgap: 0, align, justify: null };
    w.wt = w.ht = 'hug';
    let px_ = 0.0;
    for (let i = 0; i < nodes.length; i++) {
      const k = nodes[i];
      k.aself = null;
      k.ml = uniform ? (i === 0 ? k.x : 0.0) : (k.x - px_);
      px_ = k.x + k.w;
      k.mt = (align === 'flex-start' && !spread(tops)) ? k.y : 0.0;
    }
    w.kids = nodes;
  }

  absorb(w, ks, bg) {
    const rest = ks.filter((k) => k !== bg);
    const mergeable = (bg.kind === 'shape' || bg.kind === 'box') && !('clip-path' in bg.paint) && bg.opacity >= 0.999 && !bg.blend && bg.svg === null;
    let pre = [];
    if (mergeable) {
      w.paint = { ...bg.paint };
    } else {
      bg.flow = false; bg.bg_layer = true;
      bg.x = bg.y = 0.0;
      pre = [bg];
    }
    w.wt = w.ht = 'fixed';
    if (mergeable && this.input_field(w, rest)) return;
    const [lay, kids] = this.arrange_col(Converter.split(rest, 'y'), w.w, w.h);
    w.layout = lay;
    w.kids = pre.concat(kids);
  }

  input_field(w, rest) {
    if (!(28 <= w.h && w.h <= 64 && w.w >= 3 * w.h)) return false;
    if (any(rest, (k) => !(k.kind === 'text' || k.kind === 'ph' || k.kind === 'shape'))) return false;
    const srt = rest.slice().sort((A, B) => A.x - B.x);
    const ph = srt[srt.length - 1];
    if (ph.kind !== 'text' || ph.multiline || !PLACEHOLDER.test(plain(ph))) return false;
    for (let i = 0; i < srt.length - 1; i++) if (srt[i + 1].x < srt[i].x + srt[i].w - 0.5) return false;
    const left = srt[0].x;
    w.layout = { dir: 'row', gap: 0, pad: [0, left, 0, left], wrap: false, rgap: 0, align: 'center', justify: null };
    let prev = left;
    for (const k of srt) {
      Converter.to_flow(k);
      k.aself = null; k.mt = 0.0;
      k.ml = k.x - prev;
      prev = k.x + k.w;
    }
    ph.kind = 'input'; ph.grow = true; ph.ml = Math.max(ph.ml, 0.0);
    ph.input_type = /e-?mail|邮箱/i.test(plain(ph)) ? 'email' : 'text';
    w.tag = 'label'; w.role = 'field'; w.is_ctx = true;
    w.kids = srt;
    return true;
  }

  static group_inset(nodes, W) {
    const out = []; let i = 0;
    while (i < nodes.length) {
      let j = i;
      if (nodes[i].x > 0.5) {
        while (j + 1 < nodes.length && Math.abs(nodes[j + 1].x - nodes[i].x) < 1) j += 1;
      }
      if (j === i) { out.push(nodes[i]); i += 1; continue; }
      const grp = nodes.slice(i, j + 1);
      const left = grp[0].x;
      const right = Math.max(0.0, W - Math.max(...grp.map((k) => k.x + k.w)));
      const c = new N('box', '__content');
      c.flow = true; c.inferred = true; c.flow_text = true;
      c.stretch = true; c.ht = 'hug';
      c.x = 0; c.y = grp[0].y; c.w = W;
      c.h = sum(grp.map((k) => k.mt + k.h)) - grp[0].mt;
      c.mt = grp[0].mt;
      c.layout = { dir: 'column', gap: 0, pad: [0, Math.abs(right - left) > 1 ? right : left, 0, left], wrap: false, rgap: 0, align: 'flex-start', justify: null };
      grp[0].mt = 0;
      for (const k of grp) { k.ml = 0; k.aself = null; }
      c.kids = grp;
      out.push(c);
      i = j + 1;
    }
    return out;
  }

  graphic(L, flow, ox, oy) {
    const st = this.stats(L);
    if (st.img) {
      const n = this.base(L, 'ph', flow, ox, oy);
      n.img = true;
      n.paint = this.ph_paint(L, n);
      [n.src, n.fit] = this.image_src(L);
      return [n];
    }
    const alpha = num(L.get('alpha'), 1);
    const decor = L.find('BlurFilter') !== null || alpha < CFG.decor_alpha || L.get('blendMode');
    if (decor && !flow && !CFG.keep_decor) {
      // 半透明 / 混合模式 / 模糊的装饰效果层，其呈现依赖设计工具的图层合成，
      // 无法用 HTML/CSS 忠实还原。旧实现直接丢弃会永久丢失这层视觉；改为降级为
      // 资源占位（强制 png、带 alpha 通道），交给 export-pagx-assets.mjs 用 ardot
      // export_nodes 导出栅格化的最终呈现——既不丢视觉、也不用 CSS 画错。
      // 仅对有合法节点 id 且有可见像素的节点导出；虚拟组 / 无可见像素的仍丢弃。
      if (!L.get('id') || !this.paints_pixels(L)) { this.diag.decor += 1; return []; }
      const n = this.base(L, 'ph', flow, ox, oy);
      n.img = true;
      n.paint = this.ph_paint(L, n);
      this.diag.decor_export += 1;
      return [n];
    }
    const kids = this.expand(L)[0];
    const simple = !kids.length && L.find('Repeater') === null && (L.get('composition') || any([...L], (c) => GEOM.has(c.tag)));
    if (simple) {
      const n = this.base(L, 'shape', flow, ox, oy);
      const r = this.lrect(L);
      const w = r[2] - r[0], h = r[3] - r[1];
      n.paint = this.paint_css(L, w, h, true);
      if (isEmpty(n.paint)) return [];
      const m = Converter.place(L);
      if (!is_translate(m) && !flow) {
        n.x = ox + r[0]; n.y = oy + r[1]; n.w = w; n.h = h;
        n.transform = `matrix(${m.slice(0, 4).concat([m[4] + ox, m[5] + oy]).map((v) => fmt(v, 4)).join(',')})`;
        n.x = n.y = 0;
      }
      return [n];
    }
    if (st.graph === 0 || !this.paints_pixels(L)) return [];
    const n = this.base(L, 'ph', flow, ox, oy);
    n.img = Math.max(n.w, n.h) > CFG.icon_max;
    n.paint = this.ph_paint(L, n);
    if (CFG.svg_icons) {
      n.svg = this.svg_of(L);
      if (n.svg) { n.paint = {}; this.diag.svg += 1; }
      else this.diag.svg_fail += 1;
    }
    return [n];
  }

  ph_paint(L, n) {
    if (!this.expand(L)[0].length) {
      const full = this.paint_css(L, n.w, n.h, false);
      const out = {};
      for (const k in full) if (k === 'border-radius') out[k] = full[k];
      return out;
    }
    return this.paint_css(L, n.w, n.h, false);
  }

  // ardot「圆角矩形裁剪容器」签名判定：节点含 __clip_mask（不可见蒙版层），且有子层
  // 通过 mask="@…__clip_mask" 引用它，且蒙版路径与给定背景 Path 是同一共享路径引用
  // （data="@pathN" 同值）。三重证据齐全才放行——节点内嵌小圆角形状（无蒙版结构）
  // 不会命中，避免把内嵌形状的圆角误判为容器圆角。
  is_round_clip_container(L, geo) {
    const kids = [...L];
    const cm = kids.find((c) => c.tag === 'Layer' && c.get('name') === '__clip_mask');
    if (!cm) return false;
    const clip = kids.find((c) => c.tag === 'Layer' && c.get('mask') === '@' + (cm.get('id') || ''));
    if (!clip) return false;
    const mp = cm.find('Path');
    const gref = geo.get('data'), mref = mp ? mp.get('data') : null;
    return !!gref && !!mref && gref === mref;
  }

  static layout_of(el) {
    const p = (el.get('padding') || '0').split(',').map((v) => num(v));
    let pad;
    if (p.length === 1) pad = [p[0], p[0], p[0], p[0]];
    else if (p.length === 2) pad = [p[0], p[1], p[0], p[1]];
    else if (p.length === 3) pad = [p[0], p[1], p[2], p[1]];
    else pad = p.slice(0, 4);
    return {
      dir: el.get('layout') === 'horizontal' ? 'row' : 'column',
      gap: num(el.get('gap')), pad, wrap: false, rgap: 0,
      align: dget(ALIGN, el.get('alignment', 'start'), 'flex-start'),
      justify: dget(JUSTIFY, el.get('arrangement')),
    };
  }

  text_node(L, n, pw) {
    let tb = L.find('TextBox');
    tb = tb !== null ? tb : new El('TextBox');
    let runs = [];
    for (const g of L.iter('Group')) {
      const t = g.find('Text');
      if (t === null) continue;
      const gr = t.find('GlyphRun');
      const fs = num(t.get('fontSize')) || (gr !== null ? num(gr.get('fontSize')) : 0) || 12;
      const f = g.find('Fill');
      let grad = null;
      if (f !== null && (f.find('LinearGradient') !== null || f.find('RadialGradient') !== null)) {
        grad = this.paint_value(f, Math.max(n.w, 1), Math.max(n.h, 1));
      }
      runs.push({
        text: t.get('text', ''),
        family: t.get('fontFamily', ''),
        weight: dget(WEIGHT, (t.get('fontStyle') || 'regular').toLowerCase().replace(/[\s_-]/g, ''), 400),
        size: fs, ls: num(t.get('letterSpacing')),
        color: this.first_color(f) || '#000000', grad,
        case: t.get('data-text-case', '0'), deco: t.get('data-text-decoration', '0'),
      });
    }
    if (!runs.length) {
      runs = [{ text: '', family: '', weight: 400, size: 12, ls: 0, color: '#000000', grad: null, case: '0', deco: '0' }];
    }
    n.runs = runs;
    const ys = new Set();
    for (const gr of L.iter('GlyphRun')) ys.add(pyRound(num(gr.get('y')), 1));
    let full = runs.map((r) => r.text).join('');
    n.newline = full.replace(/^\n+|\n+$/g, '').includes('\n');
    n.multiline = ys.size > 1 || n.newline;
    const auto = L.get('data-text-auto-resize');
    if (auto === 'width-and-height' && n.multiline && !n.newline && Converter.relayout_lines(L, runs)) {
      full = runs.map((r) => r.text).join('');
      n.newline = true;
    }
    const base = maxBy(runs, (r) => r.text.trim().length);
    const css = { 'font-size': px(base.size), color: base.color };
    updateDict(css, Converter.run_style(base));
    if (base.weight !== 400) css['font-weight'] = String(base.weight);
    if (base.ls) css['letter-spacing'] = px(base.ls);
    n.family = base.family;
    const lh = numn(tb.get('lineHeight'));
    if (lh) css['line-height'] = px(lh);
    const ta = tb.get('textAlign');
    if (ta === 'center' || ta === 'right' || ta === 'justify') css['text-align'] = ta;
    const sh = [];
    for (const e of L.findall('DropShadowStyle')) {
      const c = color(e.get('color', '#00000040'));
      if (c) sh.push(`${px(num(e.get('offsetX')))} ${px(num(e.get('offsetY')))} ${px(2 * blur_of(e))} ${c}`);
    }
    if (sh.length) css['text-shadow'] = sh.join(', ');
    if (n.opacity < 0.999) css.opacity = fmt(n.opacity, 3);
    n.tcss = css;
    n.base_run = base;
    const tbw = numn(tb.get('width'));
    if (auto !== 'width-and-height' && tbw) {
      n.fixed_w = tbw;
      if (pw && tbw > pw + 1) n.fixed_w = Math.ceil(pw);
    } else if (n.multiline && !n.newline) {
      n.fixed_w = Math.ceil(n.w) + 1;
    }
    n.wrap = Boolean(n.fixed_w) && (n.multiline || auto !== 'none');
    if (tb.get('data-max-lines') === '1' && tb.get('data-text-truncation') === '1') {
      n.truncate = true; n.wrap = false; n.newline = false;
    }
    if (!n.flow && !n.fixed_w) {
      const centered = pw && Math.abs((n.x + n.w / 2) - pw / 2) < 2 && n.w < pw * 0.95;
      if (ta === 'center' || centered) n.anchor = 'center';
    }
    if (!n.wrap && !n.truncate && pw && n.w > pw + 1) {
      this.diag.overflow.push([full.trim().slice(0, 40), fmt(n.w), fmt(pw)]);
    }
    return n;
  }

  static relayout_lines(L, runs) {
    const flat = []; const starts = [];
    let prev = null, idx = 0, ti = 0;
    for (const g of L.iter('Group')) {
      const t = g.find('Text');
      if (t === null) continue;
      const s = t.get('text', '');
      const grs = t.findall('GlyphRun').filter((gr) => gr.get('glyphs'));
      let total = 0;
      for (const gr of grs) total += gr.get('glyphs').split(',').length;
      if (total !== s.length) return false;
      let off = 0;
      for (const gr of grs) {
        const y = num(gr.get('y'));
        if (prev !== null && y > prev + 0.5) starts.push(idx + off);
        prev = y;
        off += gr.get('glyphs').split(',').length;
      }
      for (const ch of s) flat.push([ti, ch]);
      idx += s.length;
      ti += 1;
    }
    if (ti !== runs.length || !starts.length) return false;
    for (let x = starts.length - 1; x >= 0; x--) {
      const b = starts[x];
      if (0 < b && b <= flat.length && ' \u00a0\t'.includes(flat[b - 1][1])) flat[b - 1][1] = '\n';
      else if (b < flat.length) flat.splice(b, 0, [flat[b][0], '\n']);
    }
    const texts = new Array(runs.length).fill('');
    for (const [i, ch] of flat) texts[i] += ch;
    for (let k = 0; k < runs.length; k++) runs[k].text = texts[k];
    return true;
  }

  static run_style(r) {
    const css = {};
    const tt = dget(TEXT_CASE, r.case);
    if (tt) css['text-transform'] = tt;
    else if (r.case === '4' || r.case === '5') css['font-variant'] = 'small-caps';
    if (dget(TEXT_DECO, r.deco)) css['text-decoration'] = TEXT_DECO[r.deco];
    if (r.grad) { css.background = r.grad; css['-webkit-background-clip'] = 'text'; css['background-clip'] = 'text'; css.color = 'transparent'; }
    return css;
  }

  // ---------- 矢量 → 内联 SVG
  svg_of(L) {
    this._svg_ids = 0; this._svg_cnt = 0;
    const defs = [];
    const m = Converter.place(L);
    const sh = (m[0] === 1 && m[1] === 0 && m[2] === 0 && m[3] === 1) ? [m[4], m[5]] : [0.0, 0.0];
    let body;
    try {
      body = this.svg_layer(L, defs, null, true, (sh[0] || sh[1]) ? [-sh[0], -sh[1]] : null);
    } catch (e) {
      if (e instanceof TooBig) return null;
      throw e;
    }
    if (!body) return null;
    const b = this.prect(L);
    const vb = [b[0] - sh[0], b[1] - sh[1], Math.max(b[2] - b[0], 0.01), Math.max(b[3] - b[1], 0.01)];
    return [vb, (defs.length ? `<defs>${defs.join('')}</defs>` : '') + body];
  }

  _sid() { this._svg_ids += 1; return `__ID${this._svg_ids}__`; }
  _tick() { this._svg_cnt += 1; if (this._svg_cnt > CFG.svg_max_nodes) throw new TooBig(); }

  layout_offsets(L, size) {
    const lay = Converter.layout_of(L);
    const [W, H] = size;
    const [t, r, b, l] = lay.pad;
    const row = lay.dir === 'row';
    const items = [];
    for (const c of L) {
      if (c.tag !== 'Layer' || !this.visible(c) || !Converter.is_flow(c)) continue;
      if (c.get('matrix') || c.get('left') !== null || c.get('top') !== null) continue;
      const cr = this.lrect(c);
      items.push([c, cr[2] - cr[0], cr[3] - cr[1], cr[0], cr[1]]);
    }
    if (!items.length) return new Map();
    const main = row ? (W - l - r) : (H - t - b);
    const cross = row ? (H - t - b) : (W - l - r);
    const sizes = items.map((it) => (row ? it[1] : it[2]));
    const nItems = items.length;
    let gap = lay.gap, start = 0.0;
    const free = main - sum(sizes) - gap * (nItems - 1);
    const j = lay.justify;
    if (j === 'center') start = free / 2;
    else if (j === 'flex-end') start = free;
    else if (j === 'space-between' && nItems > 1) gap = (main - sum(sizes)) / (nItems - 1);
    else if (j === 'space-around') { gap = (main - sum(sizes)) / nItems; start = gap / 2; }
    else if (j === 'space-evenly') { gap = (main - sum(sizes)) / (nItems + 1); start = gap; }
    let pos = (row ? l : t) + start;
    const offs = new Map();
    for (let n = 0; n < items.length; n++) {
      const [c, w, h, x0, y0] = items[n];
      const s = sizes[n];
      const cs = row ? h : w;
      const a = lay.align;
      let cp = a === 'center' ? (cross - cs) / 2 : a === 'flex-end' ? (cross - cs) : 0.0;
      cp += row ? t : l;
      const [dx, dy] = row ? [pos, cp] : [cp, pos];
      offs.set(c, [dx - x0, dy - y0]);
      pos += s + gap;
    }
    return offs;
  }

  svg_layer(L, defs, mask = null, top = false, off = null, psize = null) {
    this._tick();
    const parts = [this.svg_scope(L, defs, mask)];
    if (L.get('composition')) {
      const comp = this.comps.get(L.get('composition').slice(1));
      if (comp !== undefined) {
        for (const c of comp) if (c.tag === 'Layer' && c.get('visible') !== 'false') parts.push(this.svg_layer(c, defs, mask));
      }
    }
    const r = this.lrect(L);
    let size = [r[2] - r[0], r[3] - r[1]];
    if (L.get('width') === null && L.get('left') !== null && psize) size = psize;
    const offs = (L.get('layout') === 'horizontal' || L.get('layout') === 'vertical') ? this.layout_offsets(L, size) : new Map();
    for (const c of L) if (c.tag === 'Layer' && this.visible(c)) parts.push(this.svg_layer(c, defs, mask, false, offs.get(c) || null, size));
    let body = parts.filter((p) => p).join('');
    if (!body) return '';
    const sr = (L.get('scrollRect') || '').split(',').filter((v) => v.trim()).map((v) => num(v));
    if (sr.length === 4) {
      const cid = this._sid();
      defs.push(`<clipPath id="${cid}"><rect x="${fmt(sr[0], 3)}" y="${fmt(sr[1], 3)}" width="${fmt(sr[2], 3)}" height="${fmt(sr[3], 3)}"/></clipPath>`);
      body = `<g clip-path="url(#${cid})">${body}</g>`;
    }
    let m = Converter.place(L);
    if (off) m = m.slice(0, 4).concat([m[4] + off[0], m[5] + off[1]]);
    let attrs = '';
    if (!arrEq(m, [1, 0, 0, 1, 0, 0])) attrs += ` transform="matrix(${m.map((v) => fmt(v, 4)).join(',')})"`;
    if (!mask) {
      const a = num(L.get('alpha'), 1);
      if (a < 0.999) attrs += ` opacity="${fmt(a, 3)}"`;
      if (L.get('blendMode') !== null && (L.get('blendMode') in BLEND)) attrs += ` style="mix-blend-mode:${BLEND[L.get('blendMode')]}"`;
    }
    if (attrs) body = `<g${attrs}>${body}</g>`;
    const mk = L.get('mask') || '';
    if (mk.startsWith('@') && !mask) {
      const ML = this.byid.get(mk.slice(1));
      const mt = L.get('maskType') || 'alpha';
      const inner = (ML !== undefined && ML !== null) ? this.svg_layer(ML, defs, mt === 'contour' ? 'contour' : 'alpha') : '';
      if (inner) {
        const mid = this._sid();
        const style = mt === 'luminance' ? '' : ' style="mask-type:alpha"';
        defs.push(`<mask id="${mid}" maskUnits="userSpaceOnUse" x="-100000" y="-100000" width="200000" height="200000"${style}>${inner}</mask>`);
        body = `<g mask="url(#${mid})">${body}</g>`;
      }
    }
    return body;
  }

  svg_scope(el, defs, mask) {
    const geoms = [], out = [];
    for (const c of el) {
      const t = c.tag;
      if (GEOM.has(t)) {
        const g = this.svg_geom(c);
        if (g) geoms.push(g);
      } else if (t === 'Group') {
        const s = this.svg_scope(c, defs, mask);
        if (s) {
          const a = num(c.get('alpha'), 1);
          out.push(a < 0.999 ? `<g opacity="${fmt(a, 3)}">${s}</g>` : s);
        }
      } else if ((t === 'Fill' || t === 'Stroke') && geoms.length) {
        if (c.get('visible') === 'false') continue;
        const p = t === 'Fill' ? this.svg_fill(c, defs, mask) : this.svg_stroke(c, defs, mask);
        if (p) for (const [tag, a] of geoms) out.push(`<${tag} ${a} ${p}/>`);
      }
    }
    return out.join('');
  }

  svg_geom(g) {
    this._tick();
    if (g.tag === 'Rectangle') {
      const [cx, cy] = pair(g.get('position')), [w, h] = pair(g.get('size'));
      const r = Math.min(num(g.get('roundness')), w / 2, h / 2);
      const a = `x="${fmt(cx - w / 2, 3)}" y="${fmt(cy - h / 2, 3)}" width="${fmt(w, 3)}" height="${fmt(h, 3)}"`;
      return ['rect', a + (r > 0 ? ` rx="${fmt(r, 3)}"` : '')];
    }
    if (g.tag === 'Ellipse') {
      const [cx, cy] = pair(g.get('position')), [w, h] = pair(g.get('size'));
      return ['ellipse', `cx="${fmt(cx, 3)}" cy="${fmt(cy, 3)}" rx="${fmt(w / 2, 3)}" ry="${fmt(h / 2, 3)}"`];
    }
    const d = this.resolve_path(g.get('data')).replace(/\s+/g, ' ').trim();
    if (!d || !SAFE_PATH.test(d)) return null;
    return ['path', `d="${d}"`];
  }

  svg_paint(f, defs) {
    const a = num(f.get('alpha'), 1);
    if (f.get('color')) {
      const h = hexa(f.get('color'));
      return h ? [h[0], h[1] * a] : null;
    }
    for (const tag of ['LinearGradient', 'RadialGradient']) {
      const g = f.find(tag);
      if (g === null) continue;
      const gid = this._sid();
      const units = g.get('fitsToGeometry') === 'false' ? 'userSpaceOnUse' : 'objectBoundingBox';
      const m = parse_mat(g.get('matrix'));
      const stops = [];
      for (const s of g.findall('ColorStop')) {
        const h = hexa(s.get('color')) || ['#000000', 0];
        stops.push(`<stop offset="${fmt(Math.min(Math.max(num(s.get('offset')), 0), 1), 4)}" stop-color="${h[0]}"${h[1] < 0.999 ? ` stop-opacity="${fmt(h[1], 3)}"` : ''}/>`);
      }
      const tf = g.get('matrix') ? ` gradientTransform="matrix(${m.map((v) => fmt(v, 4)).join(',')})"` : '';
      let geo, el;
      if (tag === 'LinearGradient') {
        const sp = g.get('startPoint') ? pair(g.get('startPoint')) : [0, 0];
        const ep = g.get('endPoint') ? pair(g.get('endPoint')) : [1, 0];
        geo = `x1="${fmt(sp[0], 4)}" y1="${fmt(sp[1], 4)}" x2="${fmt(ep[0], 4)}" y2="${fmt(ep[1], 4)}"`;
        el = 'linearGradient';
      } else {
        const c = pair(g.get('center'));
        geo = `cx="${fmt(c[0], 4)}" cy="${fmt(c[1], 4)}" r="${fmt(num(g.get('radius'), 1), 4)}"`;
        el = 'radialGradient';
      }
      defs.push(`<${el} id="${gid}" gradientUnits="${units}" ${geo}${tf}>${stops.join('')}</${el}>`);
      return [`url(#${gid})`, a];
    }
    return null;
  }

  svg_fill(f, defs, mask) {
    const p = mask === 'contour' ? ['#FFFFFF', 1.0] : this.svg_paint(f, defs);
    if (!p) return null;
    let s = `fill="${p[0]}"` + (p[1] < 0.999 ? ` fill-opacity="${fmt(p[1], 3)}"` : '');
    if (f.get('fillRule') === 'evenOdd') s += ' fill-rule="evenodd"';
    return s;
  }

  svg_stroke(st, defs, mask) {
    const w = num(st.get('width'), 1);
    const p = mask === 'contour' ? ['#FFFFFF', 1.0] : this.svg_paint(st, defs);
    if (!p || w <= 0) return null;
    let s = `fill="none" stroke="${p[0]}" stroke-width="${fmt(w, 3)}"`;
    if (p[1] < 0.999) s += ` stroke-opacity="${fmt(p[1], 3)}"`;
    const dash = st.get('dashes') || '';
    if (dash && SAFE_NUMS.test(dash)) s += ` stroke-dasharray="${dash.replace(/\s+/g, ' ').trim()}"`;
    const cap = st.get('cap');
    if (cap === 'butt' || cap === 'round' || cap === 'square') s += ` stroke-linecap="${cap}"`;
    const join = st.get('join');
    if (join === 'miter' || join === 'round' || join === 'bevel') s += ` stroke-linejoin="${join}"`;
    if (numn(st.get('miterLimit'))) s += ` stroke-miterlimit="${fmt(num(st.get('miterLimit')), 3)}"`;
    return s;
  }
}

// ------------------------------------------------------------------ 语义标注
function annotate(page) {
  const W = page.w;
  const nodes = [...walk(page)];
  const parent = new Map();
  for (const [n, p] of nodes) parent.set(n, p);

  function* anc(n) {
    let p = parent.get(n);
    while (p !== null && p !== undefined) { yield p; p = parent.get(p); }
  }
  function texts(n) { return [...walk(n)].map(([k]) => k).filter((k) => k.kind === 'text' || k.kind === 'input'); }
  function is_button(n) {
    if (n.kind !== 'box' || !n.kids.length || n.tag) return false;
    const ts = n.kids.filter((k) => k.kind === 'text');
    const others = n.kids.filter((k) => k.kind !== 'text');
    if (ts.length !== 1 || ts[0].multiline || others.length > 2 || any(others, (k) => !(k.kind === 'ph' || k.kind === 'shape'))) return false;
    const p = n.paint;
    const styled = (('background' in p) || ('box-shadow' in p) || ('outline' in p)) && ('border-radius' in p);
    const named = /按钮|button|btn/i.test(n.name || '');
    return Boolean(styled || named) && n.h <= 64 && n.w <= 480;
  }

  for (const [n] of nodes) {
    if (is_button(n) && !any([...anc(n)], (a) => a.tag === 'button')) { n.tag = 'button'; n.role = 'btn'; n.is_ctx = true; }
  }
  const tnodes = nodes.map(([n]) => n).filter((n) => n.kind === 'text');
  const maxfs = Math.max(...(tnodes.length ? tnodes.map((t) => t.base_run.size) : [0]));
  let h1 = false;
  for (const t of tnodes) {
    if (any([...anc(t)], (a) => a.tag === 'button' || a.tag === 'label')) { t.tag = 'span'; t.role = 'text'; continue; }
    const fs = t.base_run.size, wt = t.base_run.weight;
    if (!h1 && fs === maxfs && fs >= 28) { t.tag = 'h1'; t.role = 'title'; h1 = true; }
    else if (fs >= 28) { t.tag = 'h2'; t.role = 'title'; }
    else if (fs >= 20 && wt >= 500) { t.tag = 'h3'; t.role = 'subtitle'; }
    else { t.tag = 'p'; t.role = 'text'; }
  }
  const top = page.kids.filter((k) => k.kind === 'box' && !k.bg_layer);
  let hd = null;
  for (const k0 of top.slice(0, 3)) {
    let k = k0;
    while (k.inferred && isEmpty(k.paint) && k.kids.length && k.kids[0].kind === 'box' && k.h > 120) k = k.kids[0];
    if (k.h <= 120 && k.w >= 0.9 * W && k.y <= 1 && texts(k).length && !k.tag) { hd = k; break; }
  }
  if (hd !== null) {
    hd.tag = 'header'; hd.role = 'header'; hd.is_ctx = true;
    for (const [k] of walk(hd)) {
      if (k !== hd && k.kind === 'box' && k.layout && k.layout.dir === 'row' && k.kids.length >= 3
        && all(k.kids, (c) => texts(c).length) && !k.tag) { k.tag = 'nav'; k.role = 'nav'; k.is_ctx = true; break; }
    }
  }
  const chain = []; let cur = page;
  while (true) {
    const boxes = cur.kids.filter((k) => k.kind === 'box' && !k.bg_layer);
    if (!boxes.length) break;
    cur = boxes[boxes.length - 1];
    chain.push(cur);
  }
  const cands0 = chain.filter((c) => texts(c).length >= 8 && any(texts(c), (t) => COPYRIGHT.test(plain(t))));
  const footer = cands0.length ? cands0[cands0.length - 1] : null;
  if (footer !== null && !footer.tag) { footer.tag = 'footer'; footer.role = 'footer'; footer.is_ctx = true; }
  const cand = nodes.map(([n]) => n).filter((n) => n !== page && n.kind === 'box' && !n.tag && n.w >= 0.95 * W
    && n.h >= 200 && !any([...anc(n)], (a) => a.tag === 'header' || a.tag === 'footer'));
  const cid = new Set(cand);
  const inner = new Set();
  for (const c of cand) for (const a of anc(c)) if (cid.has(a)) inner.add(a);
  if (footer !== null) for (const a of anc(footer)) inner.add(a);
  let hero_done = false;
  for (const c of cand) {
    if (inner.has(c)) continue;
    c.tag = 'section'; c.is_ctx = true;
    const has_h1 = any(texts(c), (t) => t.tag === 'h1');
    if (has_h1 && !hero_done) { c.role = 'hero'; hero_done = true; }
    else c.role = meaningful(c.name) || 'section';
  }
  for (const [n] of nodes) {
    if (n === page) continue;
    if (!n.role) {
      if (n.kind === 'box') {
        if (n.stacked) n.role = 'stack';
        else if (('background' in n.paint) && ('border-radius' in n.paint) && texts(n).length) { n.role = 'card'; n.is_ctx = true; }
        else if (n.layout) n.role = n.layout.dir === 'row' ? 'row' : 'col';
        else n.role = 'box';
      } else if (n.kind === 'input') {
        n.role = 'input';
      } else if (n.kind === 'ph') {
        const nm = meaningful(n.name);
        const kind = n.img ? 'img' : 'icon';
        n.role = nm ? `${kind}-${nm}` : kind;
      } else if (n.kind === 'shape') {
        n.role = Math.min(n.w, n.h) <= 2 ? 'line' : 'shape';
      } else {
        n.role = 'text';
      }
    }
    let ctx = null;
    for (const a of anc(n)) if (a.is_ctx && a !== page) { ctx = a.role; break; }
    const named_ph = n.kind === 'ph' && n.role.includes('-');
    if (n.is_ctx || !ctx || named_ph || n.role.startsWith(ctx)) n.hint = n.role;
    else n.hint = `${ctx}-${n.role}`;
  }
}

// ------------------------------------------------------------------ 输出
class Emitter {
  constructor(origin = null, src_dir = '.', out_dir = '.') {
    this.rules = new Map(); this.order = []; this.names = new Counter();
    this.origin = origin;
    this.src_dir = src_dir; this.out_dir = out_dir;
    this.dominant = '';
    this.fonts = {}; this.weights = new Map();
    this.symbols = new Map();
    this.comp_count = new Counter(); this.tpl = new Map();
    this._hash_map = null;
  }

  prepare(page) {
    const fams = new Counter();
    for (const [n] of walk(page)) if ((n.kind === 'text' || n.kind === 'input') && n.family) fams.inc(n.family);
    this.dominant = fams.size ? fams.mostCommon(1)[0][0] : '';
    this.comp_count = new Counter();
    for (const [n] of walk(page)) if (n.comp && (n.kind === 'box' || n.kind === 'ph')) this.comp_count.inc(n.comp);
  }

  cls(hint, css) {
    if (isEmpty(css)) return '';
    const key = sigOf(css);
    if (!this.rules.has(key)) {
      let base = slug_cls(hint) || 'x';
      if (RESERVED_CLS.has(base)) base = 'c-' + base;
      const cnt = this.names.inc(base);
      const name = cnt === 1 ? base : `${base}-${cnt}`;
      this.rules.set(key, name);
      this.order.push([hint, name, css]);
    }
    return this.rules.get(key);
  }

  font_value(fam, weight = null) {
    fam = (fam || '').replace(/["'\\;{}<>]/g, '').trim();
    if (!fam) return null;
    const key = slug_cls(fam) || 'f';
    this.fonts[key] = fam;
    if (weight) { if (!this.weights.has(fam)) this.weights.set(fam, new Set()); this.weights.get(fam).add(weight); }
    return `var(--ff-${key})`;
  }

  font_decls() {
    const out = [];
    for (const key in this.fonts) {
      const fam = this.fonts[key];
      const val = SYS_FONTS.has(fam.toLowerCase()) ? CFG.base_font : `"${fam}",${CFG.base_font}`;
      out.push(['--ff-' + key, val]);
    }
    return out;
  }

  svg_ref(sv) {
    const [vb, inner] = sv;
    const vbs = vb.map((v) => fmt(v, 3)).join(' ');
    const key = createHash('sha1').update(vbs + '|' + inner, 'utf8').digest('hex');
    if (!this.symbols.has(key)) {
      const sid = `i${this.symbols.size + 1}`;
      const body = inner.replace(/__ID(\d+)__/g, (m, g) => `${sid}-${g}`);
      this.symbols.set(key, [sid, vbs, body]);
    }
    return [this.symbols.get(key)[0], `0 0 ${fmt(vb[2], 3)} ${fmt(vb[3], 3)}`];
  }

  sprite() {
    if (!this.symbols.size) return '';
    let sy = '';
    for (const v of this.symbols.values()) sy += `<symbol id="${v[0]}" viewBox="${v[1]}" style="overflow:visible">${v[2]}</symbol>`;
    return `<svg class="sprite" aria-hidden="true">${sy}</svg>\n`;
  }

  asset(src) {
    if (!src) return null;
    const s = src.replace(/\s+/g, '');
    if (DATA_IMG.test(s)) return s;
    const m = /^hash:([0-9a-fA-F]{6,})$/.exec(s);
    if (m) return this._hash_url(m[1]);
    if (/^[A-Za-z][\w+.-]*:/.test(src) || /^[/\\]/.test(src) || src.split(/[\\/]/).includes('..') || !IMG_EXT.some((e) => src.toLowerCase().endsWith(e))) return null;
    const p = nodePath.normalize(nodePath.join(this.src_dir, src));
    if (!existsSync(p) || !statSync(p).isFile()) return null;
    return nodePath.relative(this.out_dir, p).split(nodePath.sep).join('/');
  }

  _hash_url(h) {
    if (!CFG.assets) return null;
    if (this._hash_map === null) {
      this._hash_map = new Map();
      const d = CFG.assets;
      if (existsSync(d) && statSync(d).isDirectory()) {
        for (const fn of readdirSync(d)) {
          if (IMG_EXT.some((e) => fn.toLowerCase().endsWith(e))) {
            const base = fn.slice(0, fn.length - nodePath.extname(fn).length);
            if (!this._hash_map.has(base)) this._hash_map.set(base, nodePath.join(d, fn));
          }
        }
      }
    }
    const p = this._hash_map.get(h) || this._hash_map.get(h.toLowerCase());
    if (!p || !existsSync(p) || !statSync(p).isFile()) return null;
    return nodePath.relative(this.out_dir, p).split(nodePath.sep).join('/');
  }

  static size_css(n, pdir) {
    if (n.static) {
      const css = { position: 'relative' };
      if (Math.abs(n.x) >= 0.005) css['margin-left'] = px(n.x);
      if (n.wt !== 'hug') css.width = px(n.w);
      if (n.ht !== 'hug') css.height = px(n.h);
      return css;
    }
    const css = {};
    if (n.flow) {
      const main = pdir === 'row' ? 'w' : 'h';
      for (const [ax, t, v] of [['w', n.wt, n.w], ['h', n.ht, n.h]]) {
        const prop = ax === 'w' ? 'width' : 'height';
        if (ax === main) {
          if (n.grow || t === 'fill') { css.flex = '1 1 0'; css['min-' + prop] = '0'; }
          else if (t === 'fixed') css[prop] = px(v);
        } else {
          if (n.stretch || t === 'fill') css['align-self'] = 'stretch';
          else if (t === 'fixed') css[prop] = px(v);
        }
      }
      if (n.aself) css['align-self'] = n.aself;
      if (Math.abs(n.mt) >= 0.005) css['margin-top'] = px(n.mt);
      if (Math.abs(n.ml) >= 0.005) css['margin-left'] = px(n.ml);
    } else {
      css.position = 'absolute';
      css.left = px(n.x); css.top = px(n.y);
      if (n.wt !== 'hug') css.width = px(n.w);
      if (n.ht !== 'hug') css.height = px(n.h);
    }
    return css;
  }

  static pad_css(n) {
    const css = {};
    if (n.pad_top) css['padding-top'] = px(n.pad_top);
    if (n.pad_bottom) css['padding-bottom'] = px(n.pad_bottom);
    return css;
  }

  static fill_size(css, n, pdir) {
    const [main, cross] = pdir === 'row' ? ['width', 'height'] : ['height', 'width'];
    if (!('flex' in css)) { if (!(main in css)) css[main] = px(main === 'width' ? n.w : n.h); }
    if (css['align-self'] !== 'stretch') { if (!(cross in css)) css[cross] = px(cross === 'width' ? n.w : n.h); }
  }

  node_css(n, pdir) {
    if (n.bg_layer) {
      const css = { position: 'absolute', left: '0', top: '0', width: '100%', height: '100%' };
      updateDict(css, n.paint);
      return css;
    }
    const css = Emitter.size_css(n, pdir);
    if (n.blend) css['mix-blend-mode'] = n.blend;
    if (n.kind === 'ph' || n.kind === 'shape') {
      if (n.flow) Emitter.fill_size(css, n, pdir);
      else { css.width = px(n.w); css.height = px(n.h); }
      for (const [ax, prop] of [['w', 'width'], ['h', 'height']]) {
        if ((prop in css) && (ax === 'w' ? n.w : n.h) < 1) css[prop] = '1px';
      }
      if (n.transform) { css.transform = n.transform; css['transform-origin'] = '0 0'; }
      updateDict(css, n.paint);
      if (n.opacity < 0.999 && n.kind === 'shape') css.opacity = fmt(n.opacity, 3);
      if (n.kind === 'ph' && this.asset(n.src) && !n.svg) css['object-fit'] = dget(OBJECT_FIT, n.fit, 'cover');
      return css;
    }
    if (n.kind === 'text' || n.kind === 'input') {
      for (const k of ['width', 'height']) delete css[k];
      const fill = ('flex' in css) || css['align-self'] === 'stretch';
      if (fill) { /* pass */ }
      else if (n.wrap) css.width = px(n.fixed_w);
      else if (n.truncate) {
        if (n.flow) css['max-width'] = '100%';
        else css['min-width'] = px(n.fixed_w);
      } else if (n.fixed_w) css['min-width'] = px(n.fixed_w);
      if (n.kind === 'text') {
        if (n.truncate) { css['white-space'] = 'nowrap'; css.overflow = 'hidden'; css['text-overflow'] = 'ellipsis'; }
        else if (n.newline) css['white-space'] = (n.wrap || fill) ? 'pre-line' : 'pre';
        else if (!(n.wrap || fill)) css['white-space'] = 'nowrap';
      }
      if (n.anchor === 'center' && !n.flow) { css.left = px(n.x + n.w / 2); css.transform = 'translateX(-50%)'; }
      updateDict(css, n.tcss);
      if (n.family && n.family !== this.dominant) css['font-family'] = this.font_value(n.family, n.base_run.weight);
      else this.font_value(n.family, n.base_run.weight);
      return css;
    }
    // box
    if (n.layout === null) {
      if (n.flow) Emitter.fill_size(css, n, pdir);
      else { css.width = px(n.w); css.height = px(n.h); }
    } else if (n.flow_text && n.fits && !n.clip && ('height' in css)) {
      css['min-height'] = css.height; delete css.height;
    }
    if (n.pad_top !== null) {
      // 裁剪窗容器保持固定 height：min-height 会随内容撑大令 overflow:hidden 失效
      // （设计语义是按窗口几何裁掉越界内容，见 flowify 的 n.clip 防护注释）。
      if ('height' in css && !n.clip) { css['min-height'] = css.height; delete css.height; }
      updateDict(css, Emitter.pad_css(n));
    }
    if ((n.flow && any(n.kids, (k) => !k.flow)) || (n.layout === null && n.flow)) css.position = 'relative';
    // 截断文本护栏：流内 truncate 文本的 max-width:100%（见上方 text 分支）依赖父链有
    // 上限钳制；hug 宽横向行在非拉伸上下文下按 max-content 解析，会被 nowrap 文本撑大，
    // 百分比参照随之循环失真，ellipsis 永不触发。给这类行输出 max-width:100% 让父链
    // （列固定宽/裁剪窗）得以钳制行宽。内容本就放得下时为 no-op，不改变 hug 语义；
    // 也仅作用于行本身，不干扰行内非百分比子元素的有意视觉溢出。
    if (n.flow && n.layout !== null && n.layout.dir === 'row' && n.wt === 'hug'
      && any(n.kids, (k) => k.flow && k.truncate)) css['max-width'] = '100%';
    const lay = n.layout;
    if (lay) {
      css.display = 'flex';
      if (lay.dir === 'column') css['flex-direction'] = 'column';
      if (lay.wrap) css['flex-wrap'] = 'wrap';
      const g = Math.max(lay.gap, 0), rg = Math.max(lay.rgap, 0);
      if (lay.wrap && (g || rg)) css.gap = rg !== g ? `${px(rg)} ${px(g)}` : px(g);
      else if (g) css.gap = px(g);
      if (lay.pad.some((v) => v)) {
        const [t, r, b, l] = lay.pad;
        let vals;
        if (t !== b || r !== l) vals = [t, r, b, l];
        else if (t !== r) vals = [t, r];
        else vals = [t];
        css.padding = vals.map((v) => px(v)).join(' ');
      }
      if (lay.align !== 'stretch') css['align-items'] = lay.align;
      if (lay.justify) css['justify-content'] = lay.justify;
    }
    if (n.clip) css.overflow = 'hidden';
    if (n.opacity < 0.999) css.opacity = fmt(n.opacity, 3);
    updateDict(css, n.paint);
    return css;
  }

  run_html(n) {
    const base = n.base_run;
    const bstyle = Converter.run_style(base);
    const parts = [];
    for (const r of n.runs) {
      const d = {};
      if (r.size !== base.size) d['font-size'] = px(r.size);
      if (r.weight !== base.weight) d['font-weight'] = String(r.weight);
      if (r.color !== base.color && !r.grad) d.color = r.color;
      if (r.ls !== base.ls) d['letter-spacing'] = px(r.ls);
      if (r.family !== base.family && r.family) d['font-family'] = this.font_value(r.family, r.weight);
      else if (r.weight !== base.weight) this.font_value(r.family, r.weight);
      const rs = Converter.run_style(r);
      for (const k in rs) { if (bstyle[k] !== rs[k]) d[k] = rs[k]; }
      for (const k in bstyle) {
        if (!(k in rs)) {
          d[k] = dget({ 'text-transform': 'none', 'font-variant': 'normal', 'text-decoration': 'none',
            background: 'none', '-webkit-background-clip': 'border-box', 'background-clip': 'border-box', color: r.color }, k, 'initial');
        }
      }
      let txt = r.text;
      if (n.wrap) txt = txt.replace(/(?<=\S)\u00a0(?=\S)/g, ' ');
      txt = htmlEscape(txt);
      parts.push(!isEmpty(d) ? `<span class="${this.cls('hl', d)}">${txt}</span>` : txt);
    }
    return parts.join('');
  }

  // 组件实例标记：无条件输出（不受 --names 调试门控），供 match-components 组件名精排信号消费。
  // 实例标记随折叠传播（collapse 中 comp/compName 继承到幸存代表），导出为资源占位的实例同样保留。
  comp_attrs(n) {
    if (!n.comp) return '';
    let a = ` data-comp-id="${htmlEscape(n.comp, true)}"`;
    if (n.compName) a += ` data-comp-name="${htmlEscape(n.compName, true)}"`;
    return a;
  }

  debug_attrs(n) {
    if (!CFG.names) return '';
    let a = ` data-name="${htmlEscape(n.name, true)}"`;
    if (n.po && this.origin) {
      const p = pair(n.po);
      a += ` data-po="${fmt(p[0] - this.origin[0])},${fmt(p[1] - this.origin[1])}"`;
    }
    return a;
  }

  emit(n, pdir, depth, out, neg_margin = null, rel = false) {
    const ind = '  '.repeat(depth);
    const start = out.length;
    const css = this.node_css(n, pdir);
    if (neg_margin) css[neg_margin[0]] = px(neg_margin[1]);
    if (rel && !('position' in css)) css.position = 'relative';
    const hint = n.hint || n.kind;
    if (n.kind === 'text') {
      const tag = n.tag || 'p';
      out.push(`${ind}<${tag} class="${this.cls(hint, css)}"${this.comp_attrs(n)}>${this.run_html(n)}</${tag}>`);
    } else if (n.kind === 'input') {
      out.push(`${ind}<input class="${this.cls(hint, css)}"${this.comp_attrs(n)} type="${n.input_type}" placeholder="${htmlEscape(plain(n), true)}">`);
    } else if (n.kind === 'ph') {
      const url = this.asset(n.src);
      if (n.svg) {
        const [sid, vbs] = this.svg_ref(n.svg);
        out.push(`${ind}<svg class="${this.cls(hint, css)}"${this.comp_attrs(n)} viewBox="${vbs}" aria-hidden="true"><use href="#${sid}"/></svg>`);
      } else if (url) {
        out.push(`${ind}<img class="${this.cls(hint, css)}"${this.comp_attrs(n)} src="${htmlEscape(url, true)}" alt="${htmlEscape(n.name, true)}">`);
      } else {
        const tag = n.img ? 'div' : 'i';
        const src = n.src ? ` data-src="${htmlEscape(n.src, true)}"` : '';
        // 占位携带 pagx 原始节点 id 与导出格式标记，供 export-pagx-assets.mjs 用
        // ardot export_nodes 还原设计稿里「加工后」的呈现（裁剪 / 缩放 / 调色滤镜 / 子节点合成）。
        // data-export：有 image fill（n.src）或大图（n.img）→ png；纯矢量小图标 → svg。
        const nid = n.nid ? ` data-node-id="${htmlEscape(n.nid, true)}"` : '';
        const exp = n.nid ? ` data-export="${(n.src || n.img) ? 'png' : 'svg'}"` : '';
        out.push(`${ind}<${tag} class="ph ${n.img ? 'ph-img' : 'ph-icon'} ${this.cls(hint, css)}"${this.comp_attrs(n)} data-ph="${htmlEscape(n.name, true)}"${src}${nid}${exp}></${tag}>`);
      }
    } else if (n.kind === 'shape') {
      out.push(`${ind}<div class="${this.cls(hint, css)}"${this.comp_attrs(n)}></div>`);
    } else {
      const tag = n.tag || 'div';
      const extra = tag === 'button' ? ' type="button"' : '';
      const attrs = this.comp_attrs(n) + this.debug_attrs(n);
      if (!n.kids.length) {
        out.push(`${ind}<${tag} class="${this.cls(hint, css)}"${extra}${attrs}></${tag}>`);
      } else {
        out.push(`${ind}<${tag} class="${this.cls(hint, css)}"${extra}${attrs}>`);
        this.emit_kids(n, depth, out);
        out.push(`${ind}</${tag}>`);
      }
    }
    if (CFG.templates && n.comp && this.comp_count.get(n.comp) >= 2 && !this.tpl.has(n.comp)) {
      this.tpl.set(n.comp, [n.name, out.slice(start).map((ln) => ln.slice(ind.length))]);
    }
  }

  emit_kids(n, depth, out) {
    const lay = n.layout;
    const cdir = lay ? lay.dir : null;
    const mixed = any(n.kids, (k) => !k.flow && !k.static) && any(n.kids, (k) => k.flow);
    let first = true;
    for (const k of n.kids) {
      let nm = null;
      if (lay && !lay.wrap && lay.gap < 0 && k.flow) {
        if (!first) nm = [cdir === 'row' ? 'margin-left' : 'margin-top', lay.gap];
        first = false;
      }
      this.emit(k, cdir, depth + 1, out, nm, mixed && k.flow);
    }
  }

  templates() {
    if (!this.tpl.size) return '';
    const out = [];
    for (const [cid, [name, lines]] of this.tpl.entries()) {
      out.push(`<template data-comp="${htmlEscape(cid, true)}" data-name="${htmlEscape(name, true)}">\n${lines.join('\n')}\n</template>`);
    }
    return out.join('\n') + '\n';
  }

  stylesheet(rules, fit, W) {
    let decl = rules.map(([sel, css]) => [sel, Object.entries(css).map(([k, v]) => `${k}:${v}`).join(';')]);
    const cnt = new Counter();
    for (const [, d] of decl) for (const m of d.matchAll(COLOR_TOKEN)) cnt.inc(m[0]);
    const cvars = {};
    let ci = 0;
    for (const [c, k] of cnt.mostCommon()) { if (k >= 3) { cvars[c] = `--c${ci + 1}`; ci += 1; } }
    if (!isEmpty(cvars)) {
      const sub = (m) => (m in cvars ? `var(${cvars[m]})` : m);
      decl = decl.map(([s, d]) => [s, d.replace(COLOR_TOKEN, sub)]);
    }
    const root = this.font_decls().map(([k, v]) => `${k}:${v}`).concat(Object.entries(cvars).map(([c, v]) => `${v}:${c}`));
    if (fit === 'rem' || fit === 'vw') decl = decl.map(([s, d]) => [s, to_units(d, fit)]);
    if (fit === 'vw') root.push(`--u:min(${fmt(fit_cap(W), 3)}px,calc(100vw / ${fmt(W)}))`);
    const lines = root.length ? [`:root{${root.join(';')}}`] : [];
    for (const [s, d] of decl) lines.push(`${s}{${d}}`);
    return lines.join('\n');
  }
}

function fit_cap(W) { return W > 750 ? 1.0 : Math.max(1.0, 750.0 / W); }

function to_units(d, fit) {
  const rx = /(?<![\w.#-])(-?\d*\.?\d+)px/g;
  if (fit === 'rem') return d.replace(rx, (m, g) => fmt(parseFloat(g) / 100, 4) + 'rem');
  return d.replace(rx, (m, g) => `calc(${g} * var(--u))`);
}

// ------------------------------------------------------------------ 主流程
function find_frames(root) {
  const big = (L) => num(L.get('width')) >= 320 && num(L.get('height')) >= 320;
  const level_kids = (P) => {
    const out = [];
    for (const c of P) {
      if (c.tag !== 'Layer' || c.get('visible') === 'false') continue;
      if (c.get('name') === '__layout') { for (const g of c) if (g.tag === 'Layer' && g.get('visible') !== 'false') out.push(g); }
      else out.push(c);
    }
    return out;
  };
  const parent = new Map();
  for (const p of root.iter()) for (const c of p) parent.set(c, p);
  const marked = [...root.iter('Layer')].filter((L) => L.get('data-node-type') === '15');
  const frames = [], seen = new Set();
  for (const F of marked) {
    let P = parent.has(F) ? parent.get(F) : null;
    if (P !== null && P.get('name') === '__layout') P = parent.has(P) ? parent.get(P) : P;
    const sibs = P !== null ? level_kids(P) : [F];
    for (const S of sibs) {
      if (seen.has(S)) continue;
      const dnt = S.get('data-node-type');
      if (S === F || ((dnt === '4' || dnt === '15' || dnt === '16') && big(S))) { seen.add(S); frames.push(S); }
    }
  }
  if (!frames.length) {
    let top = level_kids(root);
    while (top.length === 1 && level_kids(top[0]).filter((b) => big(b)).length && all(level_kids(top[0]), (b) => big(b))) {
      top = level_kids(top[0]);
    }
    return top.filter((L) => L.get('data-node-type') !== '13');
  }
  return frames;
}

function slug(s) {
  s = (s || 'page').replace(/[\\/:*?"<>|\s]+/g, '-').replace(/^-+|-+$/g, '');
  return s || 'page';
}

function splitext(p) {
  const ext = nodePath.extname(p);
  return [p.slice(0, p.length - ext.length), ext];
}

function convert(src, dst, frame = null, report = false) {
  const root = parse_xml(src);
  const cv = new Converter(root, nodePath.dirname(nodePath.resolve(src)));
  cv.cull_occluded();
  let frames = find_frames(root);
  if (frame) frames = frames.filter((L) => L.get('name') === frame);
  if (!frames.length) { throw new Error('未找到可转译的画板' + (frame ? '：' + frame : '')); }
  const base = dst ? splitext(dst)[0] : splitext(src)[0];
  const outs = [];
  for (const F of frames) {
    const out = frames.length === 1 ? (base + '.html') : `${base}-${slug(F.get('name'))}.html`;
    convert_frame(cv, F, src, out, report);
    outs.push(out);
  }
  return outs;
}

function head_links(em) {
  const out = [];
  if (CFG.webfont === 'google') {
    const fams = [...em.weights.entries()].filter(([f]) => !SYS_FONTS.has(f.toLowerCase())).sort((a, b) => (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0));
    if (fams.length) {
      out.push('<link rel="preconnect" href="https://fonts.googleapis.com">');
      out.push('<link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>');
    }
    for (const [fam, ws] of fams) {
      for (const w of [...ws].sort((a, b) => a - b)) {
        out.push(`<link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=${urlQuote(fam).replace(/%20/g, '+')}:wght@${w}&amp;display=swap">`);
      }
    }
  }
  if (CFG.font_css && /^https?:\/\/[^\s"'<>]+$/.test(CFG.font_css)) {
    out.push(`<link rel="stylesheet" href="${htmlEscape(CFG.font_css, true)}">`);
  }
  return out.map((l) => l + '\n').join('');
}

function fit_assets(fit, W) {
  const w = fmt(W);
  if (fit === 'zoom') {
    const js = `(function(){var p=document.querySelector('.page'),W=${w};function f(){p.style.zoom=Math.min(1,document.documentElement.clientWidth/W)}f();addEventListener('resize',f)})();`;
    return ['', '', '', js];
  }
  if (fit === 'scale') {
    const js = `(function(){var p=document.querySelector('.page'),r=p.parentNode,W=${w};function f(){var k=Math.min(1,document.documentElement.clientWidth/W);p.style.transform=k<1?'scale('+k+')':'';r.style.height=k<1?p.offsetHeight*k+'px':''}f();addEventListener('resize',f);if(window.ResizeObserver)new ResizeObserver(f).observe(p)})();`;
    return ['.page-wrap{overflow:hidden}\n.page{transform-origin:0 0}\n', '<div class="page-wrap">\n', '</div>\n', js];
  }
  if (fit === 'rem') {
    return [`html{font-size:min(${fmt(100 * fit_cap(W), 3)}px,calc(100vw / ${fmt(W / 100, 4)}))}\n`, '', '', ''];
  }
  return ['', '', '', ''];
}

function convert_frame(cv, F, src, dst, report) {
  const [x0, y0, x1, y1] = cv.lrect(F);
  const page = new N('box', F.get('name', 'page'));
  page.w = x1 - x0; page.h = y1 - y0;
  page.paint = cv.paint_css(F, page.w, page.h, false);
  const [kids, layout] = cv.expand(F);
  if (layout !== null) page.layout = Converter.layout_of(layout);
  for (const [c, inl] of kids) page.kids = page.kids.concat(cv.build(c, inl && layout !== null, -x0, -y0, page.w));
  page.flow_text = any(page.kids, (k) => k.flow && (k.kind === 'text' || k.flow_text));
  if (page.layout === null) cv.flowify(page, true);
  annotate(page);

  let fit = CFG.fit;
  if (fit === 'auto') fit = page.w <= 750 ? 'rem' : 'scale';
  const em = new Emitter(F.get('data-page-offset') ? pair(F.get('data-page-offset')) : null,
    cv.src_dir, nodePath.dirname(nodePath.resolve(dst)));
  em.prepare(page);
  const body = [];
  const root_css = em.node_css(page, null);
  for (const k of ['left', 'top']) delete root_css[k];
  if ('height' in root_css) { root_css['min-height'] = root_css.height; delete root_css.height; }
  root_css.position = 'relative'; root_css.margin = '0 auto'; root_css.overflow = 'hidden';
  if (em.dominant) root_css['font-family'] = em.font_value(em.dominant);
  body.push('<div class="page">');
  em.emit_kids(page, 0, body);
  body.push('</div>');

  const title = htmlEscape(F.get('name') || splitext(nodePath.basename(src))[0].split('@')[0]);
  const [fit_css, wrap0, wrap1, js] = fit_assets(fit, page.w);
  const css = em.stylesheet([['.page', root_css]].concat(em.order.map(([, name, c]) => ['.' + name, c])), fit, page.w);
  const doc = renderTemplate({
    title, head: head_links(em), fit_css, base_font: CFG.base_font, css,
    sprite: em.sprite(), body: wrap0 + body.join('\n') + '\n' + wrap1, templates: em.templates(),
    script: js ? `<script>\n/* 设计稿宽 ${fmt(page.w)}px，适配方式 ${fit} */\n${js}\n</script>\n` : '',
  });
  writeFileSync(dst, doc, 'utf8');

  if (report) print_report(cv, F, page, em, fit);
  console.log('已生成: ' + dst);
}

function print_report(cv, F, page, em, fit) {
  const cnt = new Counter(), comps = new Counter();
  for (const [n] of walk(page)) {
    if (n === page) continue;
    let key = n.kind + (n.kind === 'ph' && n.img ? '-img' : n.kind === 'ph' ? '-icon' : '');
    if (n.kind === 'ph' && n.svg) key = 'svg';
    cnt.inc(key);
    if (['h1', 'h2', 'h3', 'button', 'label', 'header', 'nav', 'section', 'footer'].includes(n.tag)) cnt.inc(`<${n.tag}>`);
    if (n.comp) comps.inc(n.name);
  }
  const d = cv.diag;
  console.log(`画板: ${F.get('name')}  ${fmt(page.w)}x${fmt(page.h)}  适配: ${fit}`);
  const sortedCnt = cnt.items().sort((a, b) => (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0));
  console.log('节点统计:', sortedCnt.map(([k, v]) => `${k}=${v}`).join(', '));
  console.log(`CSS 类数量: ${em.order.length}    SVG 符号: ${em.symbols.size}（失败回退 ${d.svg_fail}）`);
  console.log(`装饰效果层 → 占位导出: ${d.decor_export}（export_nodes 还原）  丢弃: ${d.decor}（--keep-decor 改用 CSS/SVG 还原）`);
  if (d.occluded) console.log(`剔除被完全遮挡的不可见元素: ${d.occluded}（--no-cull 保留）`);
  if (d.conflict) console.log(`includeInLayout=false 与 positioning=auto 冲突: ${d.conflict}（以 data-stack-positioning 为准）`);
  if (d.deep_clip) console.log(`嵌套溢出补检出的裁剪窗（overflow:hidden）: ${d.deep_clip}`);
  if (d.fallback.length) {
    console.log(`保留绝对定位的容器: ${d.fallback.length}`);
    for (const [name, why] of d.fallback.slice(0, 12)) console.log(`  - ${name || '(未命名)'}：${why}`);
  }
  if (d.overflow.length) {
    console.log(`可能溢出父容器的单行文本: ${d.overflow.length}`);
    for (const [t, w, pw] of d.overflow.slice(0, 8)) console.log(`  - "${t}"  宽 ${w} > 父宽 ${pw}`);
  }
  if (d.unsupported.size) console.log('未支持的元素 / 属性:', d.unsupported.mostCommon().map(([k, v]) => `${k}×${v}`).join(', '));
  const multi = comps.mostCommon().filter(([, v]) => v >= 2);
  if (multi.length) console.log('复用组件:', multi.slice(0, 10).map(([k, v]) => `${k}×${v}`).join(', '));
  const nonsys = [...em.weights.keys()].filter((f) => f && !SYS_FONTS.has(f.toLowerCase())).sort((a, b) => (a < b ? -1 : a > b ? 1 : 0));
  if (nonsys.length && CFG.webfont === 'none' && !CFG.font_css) {
    console.log(`非系统字体未加载（回退系统字体，可能影响文本宽度 / 换行）: ${nonsys.join(', ')}`);
    console.log('  → 加 --webfont google 或 --font-css <URL> 可还原设计字体');
  }
}

const TEMPLATE = `<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{title}</title>
{head}<style>
*{box-sizing:border-box;margin:0;padding:0}
{fit_css}body{font-family:{base_font};background:#F5F5F5;-webkit-font-smoothing:antialiased}
h1,h2,h3{font-size:inherit;font-weight:400}
button{font:inherit;color:inherit;background:none;border:0;cursor:pointer;text-align:inherit}
input{font:inherit;color:inherit;background:transparent;border:0;outline:0;min-width:0}
input::placeholder{color:inherit;opacity:1}
.page *{flex-shrink:0}
.page svg,.page img{display:block;overflow:visible}
.sprite{position:absolute;width:0;height:0;overflow:hidden}
.ph{display:block;background:rgba(8,168,156,.08);outline:1px dashed rgba(8,168,156,.5);outline-offset:-1px}
.ph-icon{border-radius:4px}
{css}
</style>
</head>
<body>
{sprite}{body}{templates}{script}</body>
</html>
`;

function renderTemplate(vars) {
  return TEMPLATE.replace(/\{(\w+)\}/g, (m, k) => (k in vars ? vars[k] : m));
}

function main(argv) {
  const args = argv || process.argv.slice(2);
  const opts = { input: null, output: null, frame: null, keep_decor: false, cull_occluded: true, icon_max: CFG.icon_max,
    svg_icons: false, assets: null, fit: 'auto', webfont: 'none', font_css: null, templates: false, names: false, report: false };
  const positionals = [];
  for (let i = 0; i < args.length; i++) {
    const a = args[i];
    if (a === '-o' || a === '--output') opts.output = args[++i];
    else if (a === '--frame') opts.frame = args[++i];
    else if (a === '--keep-decor') opts.keep_decor = true;
    else if (a === '--no-cull') opts.cull_occluded = false;
    else if (a === '--icon-max') opts.icon_max = parseFloat(args[++i]);
    else if (a === '--svg-icons') opts.svg_icons = true;
    else if (a === '--assets') opts.assets = args[++i];
    else if (a === '--fit') opts.fit = args[++i];
    else if (a === '--webfont') opts.webfont = args[++i];
    else if (a === '--font-css') opts.font_css = args[++i];
    else if (a === '--templates') opts.templates = true;
    else if (a === '--names') opts.names = true;
    else if (a === '--report') opts.report = true;
    else positionals.push(a);
  }
  if (!positionals.length) { console.error('用法: node pagx2html.mjs <input.pagx> [-o out.html] [--frame NAME] [options]'); process.exit(2); }
  opts.input = positionals[0];
  Object.assign(CFG, {
    keep_decor: opts.keep_decor, icon_max: opts.icon_max, names: opts.names, svg_icons: opts.svg_icons,
    cull_occluded: opts.cull_occluded,
    fit: opts.fit, webfont: opts.webfont, font_css: opts.font_css, templates: opts.templates,
    assets: opts.assets ? nodePath.resolve(opts.assets) : null,
  });
  // 默认输出位置：<项目根>/.d2c/assets/<同名>.html —— 与契约、缓存统一存放在 .d2c/，
  // 让阶段三按固定目录精确获取这份唯一归一化载体；-o 显式指定时不改写。
  const dst = opts.output || ensureD2cPath('assets', splitext(nodePath.basename(opts.input))[0] + '.html');
  if (!opts.output) console.log('默认输出位置: ' + displayPath(dst));
  convert(opts.input, dst, opts.frame, opts.report);
}

// 作为库导出，供测试脚本调用
export {
  CFG, convert, Converter, Emitter, N, color, fmt, px, pair, parse_mat, hexa, parse_xml, parseXMLString,
  find_frames, annotate, walk, plain, slug_cls, meaningful, Counter, htmlEscape, is_text, blur_of,
};

const isMain = (() => {
  try { return process.argv[1] && nodePath.resolve(process.argv[1]) === nodePath.resolve(new URL(import.meta.url).pathname); }
  catch { return false; }
})();
if (isMain) {
  try {
    main();
  } catch (e) { // 对齐 Python 的 SystemExit：打印消息并非零退出，不抛堆栈
    process.stderr.write((e && e.message ? e.message : String(e)) + '\n');
    process.exit(1);
  }
}
