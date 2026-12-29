import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

// The standalone reference imports two helpers for its implicit .d2c output directory.
// Keep the converter byte-for-byte intact and always supply an explicit destination.
export async function loadReference(source, out) {
  try {
    return { entry: source, api: await import(pathToFileURL(source).href) };
  } catch (error) {
    const contract = pathToFileURL(path.join(path.dirname(source), '_contract.mjs')).href;
    if (error.code !== 'ERR_MODULE_NOT_FOUND' || error.url !== contract) throw error;
  }
  const dir = path.join(out, 'reference-runner');
  fs.mkdirSync(dir);
  const entry = path.join(dir, 'pagx2html.mjs');
  fs.copyFileSync(source, entry);
  fs.writeFileSync(
    path.join(dir, '_contract.mjs'),
    "export function ensureD2cPath() { throw Error('The evaluator requires explicit output paths'); }\n" +
      'export { ensureD2cPath as displayPath };\n'
  );
  return { entry, api: await import(pathToFileURL(entry).href) };
}

// Use the reference report's centipixel precision for the common integer viewport.
export function pixelExtent(size) {
  return Math.ceil(Math.round(size * 100) / 100);
}

function translation(layer, parent, size) {
  // Dynamic placement and transforms need a board-local reference PNG. A bounding box of a
  // rotated/scaled frame is in a different coordinate system from its exported HTML.
  const unsupported = [
    'matrix3D',
    'rotation',
    'rotationX',
    'rotationY',
    'rotationZ',
    'scaleX',
    'scaleY',
    'scaleZ',
    'skew',
    'skewX',
    'skewY',
    'perspective',
    'right',
    'bottom',
    'centerX',
    'centerY',
  ];
  const padded = parent
    ?.get('padding', '0')
    .split(/[ ,]+/)
    .some((v) => Number(v) !== 0);
  const scroll = parent
    ?.get('scrollRect', '0,0')
    .split(',')
    .slice(0, 2)
    .some((v) => Number(v) !== 0);
  if (
    unsupported.some((key) => layer.get(key) !== null) ||
    padded ||
    scroll ||
    (parent?.get('layout', 'none') !== 'none' && layer.get('includeInLayout') !== 'false') ||
    ['left', 'top'].some((k) => layer.get(k, '').includes('%'))
  ) {
    throw Error('画板或祖先使用约束、流式布局或变换，需要本地坐标的参考 PNG');
  }
  const m = layer.get('matrix', '1,0,0,1,0,0').split(',').map(Number);
  if (
    m.length !== 6 ||
    !m.every(Number.isFinite) ||
    (Math.abs(m[0] - 1) + Math.abs(m[1]) + Math.abs(m[2]) + Math.abs(m[3] - 1)) * size > 0.01
  ) {
    throw Error('画板或祖先的矩阵无法用文档裁剪表示，需要本地坐标的参考 PNG');
  }
  const useMatrix = m.some((v, i) => v !== [1, 0, 0, 1, 0, 0][i]);
  return [
    (useMatrix ? m[4] : Number(layer.get('x', 0))) + Number(layer.get('left', 0)),
    (useMatrix ? m[5] : Number(layer.get('y', 0))) + Number(layer.get('top', 0)),
  ];
}

export function describe(api, file) {
  const root = api.parse_xml(file);
  const converter = new api.Converter(root, path.dirname(file));
  converter.cull_occluded();
  const parents = new Map();
  for (const parent of root.iter()) for (const child of parent) parents.set(child, parent);
  const images = [...root.iter('Image')].map((i) => i.get('source', ''));
  const frames = api.find_frames(root).map((frame, i) => {
    const [left, top, right, bottom] = converter.lrect(frame);
    const width = right - left,
      height = bottom - top;
    const result = {
      index: i + 1,
      name: frame.get('name', ''),
      id: frame.get('id', ''),
      width,
      height,
      local: [left, top, width, height],
    };
    let x = left,
      y = top;
    try {
      for (let layer = frame; layer !== root; layer = parents.get(layer)) {
        if (layer.tag !== 'Layer') throw Error('画板位于资源定义中，未指定场景实例');
        const [dx, dy] = translation(layer, parents.get(layer), Math.max(width, height));
        x += dx;
        y += dy;
      }
      if (![x, y].every(Number.isFinite)) throw Error('画板原点无效');
      result.crop = [x, y, pixelExtent(width), pixelExtent(height)];
    } catch (error) {
      result.cropError = error.message;
    }
    return result;
  });
  // A document crop at an overlap can contain paint from a different artboard.
  const overlapping = frames.filter(
    (a) =>
      a.crop &&
      frames.some((b) => {
        if (a === b || !b.crop) return false;
        const [x, y, w, h] = a.crop;
        const [u, v, s, t] = b.crop;
        return x < u + s && u < x + w && y < v + t && v < y + h;
      })
  );
  for (const board of overlapping) {
    delete board.crop;
    board.cropError = '源文档中的画板相交，需要各画板独立的参考 PNG';
  }
  const scene = [...root.findall('Layer')];
  let design = false;
  while (scene.length) {
    const layer = scene.pop();
    if (layer.get('data-node-type') || layer.get('name') === '__layout') design = true;
    scene.push(...layer.findall('Layer'));
  }
  return {
    frames,
    design,
    canvas: [Number(root.get('width')), Number(root.get('height'))],
    images: images.length,
    hashImages: images.filter((s) => s.startsWith('hash:')).length,
  };
}
