// Browser adapter for the native exporter's image slots. The editor bridge supplies
// exportNodes(requests) and returns a Map from request key to a ready-to-place image URL.
// No editor credentials, transport, or source-image fallbacks belong in the exported page.
const selector = '.ph[data-node-id][data-export="png"],.ph[data-node-id][data-export="svg"]';
const pending = new WeakSet();

function describe(slot, page, index, revision, scale) {
  const d = slot.dataset;
  const style = getComputedStyle(slot);
  return {
    key: String(index), nodeId: d.nodeId, name: d.ph || '', format: d.export,
    frame: page.dataset?.nodeId, instancePath: d.pagxInstancePath || '',
    owner: d.pagxOwner, sourceRef: d.pagxSourceRef, revision, scale,
    width: parseFloat(style.width), height: parseFloat(style.height),
    // Native layer hosts retain their own transform. D2C assets occupy the projected box.
    space: page.classList?.contains('page') ? 'bounds' : 'local',
  };
}

async function place(slot, request, url) {
  if (typeof url !== 'string' || !url) throw Error('No exported image');
  const image = new Image();
  image.alt = request.name;
  image.style.cssText = 'display:block;width:100%;height:100%;pointer-events:none';
  image.src = url;
  await image.decode();
  if (!slot.isConnected || !slot.matches(selector) || slot.dataset.nodeId !== request.nodeId ||
      slot.dataset.export !== request.format || slot.dataset.pagxSourceRef !== request.sourceRef ||
      (slot.dataset.pagxInstancePath || '') !== request.instancePath ||
      slot.childElementCount || slot.textContent.trim())
    throw Error('Slot changed during export');
  // Leave ownership, positioning, z-order and hit testing on the existing host.
  const display = getComputedStyle(slot).display;
  slot.classList.remove('ph', 'ph-img', 'ph-icon');
  if (getComputedStyle(slot).display !== display) slot.style.display = display;
  slot.replaceChildren(image);
}

/**
 * Fill a page or retry one failed slot. Calling again ignores successful and pending slots.
 * Deduplication is local to this call, and requires a revision and an explicit appearance key.
 */
export async function fillHandoff(root, exportNodes, {
  revision, scale = 1, batchSize = 32, appearanceKey,
} = {}) {
  if (!Number.isFinite(scale) || scale <= 0 || !Number.isSafeInteger(batchSize) || batchSize <= 0)
    throw RangeError('Invalid handoff scale or batch size');
  const start = performance.now();
  const slots = root.matches?.(selector) ? [root] : [...root.querySelectorAll(selector)];
  const groups = new Map(), pages = new Map();
  for (const [i, slot] of slots.entries()) {
    if (pending.has(slot) || !slot.dataset.nodeId) continue;
    const page = slot.closest('.page,[data-pagx-version]') || root;
    const r = describe(slot, page, i, revision, scale);
    if (!pages.has(page)) pages.set(page, pages.size);
    const appearance = appearanceKey?.(slot);
    const key = revision && typeof appearance === 'string' && appearance
      ? JSON.stringify([revision, pages.get(page), r.frame, r.nodeId, r.instancePath, r.sourceRef, r.format,
        r.scale, r.width, r.height, r.space, appearance])
      : r.key;
    if (!groups.has(key)) groups.set(key, { request: r, targets: [] });
    groups.get(key).targets.push(slot);
  }
  const queue = [...groups.values()];
  const result = { requests: queue.length, batches: 0, filled: 0, failed: [], exportMs: 0, totalMs: 0 };
  for (const group of queue) for (const slot of group.targets) pending.add(slot);
  try {
    for (let i = 0; i < queue.length; i += batchSize) {
      const batch = queue.slice(i, i + batchSize);
      const batchStart = performance.now();
      result.batches++;
      let urls, error;
      try {
        urls = await exportNodes(batch.map(g => g.request));
      } catch (e) {
        error = e;
      }
      result.exportMs += performance.now() - batchStart;
      await Promise.all(batch.flatMap(({ request, targets }) => targets.map(async slot => {
        try {
          if (error) throw error;
          await place(slot, request, urls?.get(request.key));
          result.filled++;
        } catch (e) {
          result.failed.push({ slot, request, reason: String(e) });
        }
      })));
    }
  } finally {
    for (const group of queue) for (const slot of group.targets) pending.delete(slot);
  }
  result.totalMs = performance.now() - start;
  return result;
}
