// Browser adapter for the native exporter's image slots. The editor bridge supplies
// exportNodes(requests) and returns a Map from request key to a ready-to-place image URL.
// No editor credentials, transport, or source-image fallbacks belong in the exported page.
const selector = '.ph[data-node-id][data-export="png"],.ph[data-node-id][data-export="svg"]';
const pending = new WeakMap();

function describe(slot, page, index, revision, scale) {
  const d = slot.dataset;
  const style = getComputedStyle(slot);
  return {
    key: String(index), nodeId: d.nodeId, nodeType: d.nodeType, name: d.ph || '', format: d.export,
    frame: page.dataset?.nodeId, frameRef: page.dataset?.pagxSourceRef,
    instancePath: d.pagxInstancePath || '',
    owner: d.pagxOwner, sourceRef: d.pagxSourceRef, revision, scale,
    designWidth: Number(d.pagxAssetWidth) || undefined,
    designHeight: Number(d.pagxAssetHeight) || undefined,
    width: parseFloat(style.width), height: parseFloat(style.height),
    // Native layer hosts retain their own transform. D2C assets occupy the projected box.
    space: page.classList?.contains('page') ? 'bounds' : 'local',
  };
}

async function place(target, asset, isCurrent) {
  const { slot, request } = target;
  if (asset instanceof Error) throw asset;
  const url = typeof asset === 'string' ? asset : asset?.url;
  if (typeof url !== 'string' || !url) throw Error('No exported image');
  const image = new Image();
  image.alt = request.name;
  image.style.cssText = 'display:block;width:100%;height:100%;pointer-events:none';
  image.src = url;
  await image.decode();
  if ((asset.width != null || asset.height != null) &&
      (asset.width !== image.naturalWidth || asset.height !== image.naturalHeight))
    throw Error('Exported image has unexpected dimensions');
  // A shadow or outside stroke may extend past the layout box asymmetrically.
  // Only an explicit render rectangle can tell us the origin of those pixels.
  if (asset.bounds != null) {
    const { x, y, width, height } = asset.bounds;
    const { designWidth: w, designHeight: h, scale } = request;
    if (request.space !== 'bounds' || ![x, y, width, height, w, h].every(Number.isFinite) ||
        w <= 0 || h <= 0 || width <= 0 || height <= 0 ||
        image.naturalWidth !== Math.round(width * scale) ||
        image.naturalHeight !== Math.round(height * scale))
      throw Error('Invalid exported image bounds');
    Object.assign(image.style, {
      position: 'absolute', left: 100 * x / w + '%', top: 100 * y / h + '%',
      width: 100 * width / w + '%', height: 100 * height / h + '%',
      maxWidth: 'none', maxHeight: 'none',
    });
  }
  if (!isCurrent(target) || slot.childElementCount || slot.textContent.trim())
    throw Error('Slot changed during export');
  // Leave ownership, positioning, z-order and hit testing on the existing host.
  const display = getComputedStyle(slot).display;
  slot.classList.remove('ph', 'ph-img', 'ph-icon');
  if (getComputedStyle(slot).display !== display) slot.style.display = display;
  if (asset.bounds != null && getComputedStyle(slot).position === 'static')
    slot.style.position = 'relative';
  slot.replaceChildren(image);
}

/**
 * Fill a page or retry one failed slot. Calling again ignores successful and pending slots.
 * Deduplication is local to this call, and requires a revision and an explicit appearance key.
 */
export async function fillHandoff(root, exportNodes, {
  revision, scale = 1, batchSize = 32, appearanceKey, signal,
} = {}) {
  if (!Number.isFinite(scale) || scale <= 0 || !Number.isSafeInteger(batchSize) || batchSize <= 0)
    throw RangeError('Invalid handoff scale or batch size');
  const start = performance.now();
  const version = () => typeof revision === 'function' ? revision() : revision;
  const snapshot = version();
  const host = slot => slot.closest('.page,[data-pagx-version]') || root;
  const isCurrent = target => {
    const { slot, page, request, appearance } = target;
    if (signal?.aborted || pending.get(slot) !== target || !slot.isConnected ||
        !slot.matches(selector) || host(slot) !== page || appearanceKey?.(slot) !== appearance)
      return false;
    const current = describe(slot, page, request.key, version(), scale);
    return Object.keys(current).every(k => Object.is(request[k], current[k]));
  };
  const slots = root.matches?.(selector) ? [root] : [...root.querySelectorAll(selector)];
  const groups = new Map(), pages = new Map();
  for (const [i, slot] of slots.entries()) {
    if (!slot.dataset.nodeId || signal?.aborted) continue;
    const previous = pending.get(slot);
    if (previous && previous.request.scale === scale && isCurrent(previous)) continue;
    const page = host(slot);
    const r = describe(slot, page, i, snapshot, scale);
    if (!pages.has(page)) pages.set(page, pages.size);
    const appearance = appearanceKey?.(slot);
    const key = snapshot && typeof appearance === 'string' && appearance
      ? JSON.stringify([snapshot, pages.get(page), r.frame, r.nodeId, r.instancePath, r.sourceRef, r.format,
        r.scale, r.width, r.height, r.designWidth, r.designHeight, r.space, appearance])
      : r.key;
    if (!groups.has(key)) groups.set(key, { request: r, targets: [] });
    groups.get(key).targets.push({ slot, request: r, page, appearance });
  }
  const queue = [...groups.values()];
  const result = { requests: queue.length, batches: 0, filled: 0, failed: [], exportMs: 0,
    decodeMs: 0, totalMs: 0 };
  for (const group of queue) for (const target of group.targets) pending.set(target.slot, target);
  try {
    for (let i = 0; i < queue.length; i += batchSize) {
      const batch = queue.slice(i, i + batchSize);
      const batchStart = performance.now();
      result.batches++;
      let urls, error;
      try {
        if (signal?.aborted || version() !== snapshot) throw Error('Export was superseded');
        urls = await exportNodes(batch.map(g => ({ ...g.request })));
      } catch (e) {
        error = e;
      }
      const decodeStart = performance.now();
      result.exportMs += decodeStart - batchStart;
      await Promise.all(batch.flatMap(({ request, targets }) => targets.map(async target => {
        try {
          if (error) throw error;
          await place(target, urls?.get(request.key), isCurrent);
          result.filled++;
        } catch (e) {
          result.failed.push({ slot: target.slot, request: target.request, reason: String(e) });
        }
      })));
      result.decodeMs += performance.now() - decodeStart;
    }
  } finally {
    for (const group of queue) for (const target of group.targets)
      if (pending.get(target.slot) === target) pending.delete(target.slot);
  }
  result.totalMs = performance.now() - start;
  return result;
}
