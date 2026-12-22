// Bridge for the Ardot export_nodes MCP tool. The caller owns the MCP session and
// maps returned artifact paths into browser-readable URLs. Never fetch a local path
// from tool output directly in the exported document.
async function exportFiles(callTool, args, signal, maxPolls) {
  let taskId;
  for (let i = 0; i <= maxPolls; ++i) {
    signal?.throwIfAborted();
    const result = await callTool({ name: 'export_nodes', arguments: taskId ? { ...args, taskId } : args });
    signal?.throwIfAborted();
    const text = result?.content?.find(c => c.type === 'text')?.text || '';
    if (result?.isError) throw Error(text || 'Ardot export failed');
    if (/^status: pending\r?$/m.test(text)) {
      // The gateway long-polls when it has assigned an ID. A busy gateway instead
      // asks us to wait before resubmitting the same arguments.
      const next = /^taskId: (\S+)\s*$/m.exec(text)?.[1];
      if (taskId && taskId !== next) throw Error('Unexpected Ardot task ID');
      taskId = next;
      if (!taskId && i < maxPolls) await new Promise(resolve => setTimeout(resolve, 1000));
      continue;
    }
    const files = result?.structuredContent?.exportedFiles ?? result?.exportedFiles;
    if (files && typeof files === 'object') return new Map(Object.entries(files));
    // Current gateway returns "Exported N file(s):" followed by indented ID → path lines.
    const lines = text.trimEnd().split(/\r?\n/);
    const count = /^Exported (\d+) file\(s\):$/.exec(lines.shift())?.[1];
    if (Number(count) !== lines.length) throw Error('Unexpected Ardot export response');
    const paths = new Map();
    for (const line of lines) {
      const match = /^\s+(\S+) → (.+)$/.exec(line);
      if (!match || paths.has(match[1])) throw Error('Ambiguous Ardot export result');
      paths.set(match[1], match[2]);
    }
    return paths;
  }
  throw Error('Ardot export polling limit reached');
}

const instanceType = '16'; // Ardot Schema::NodeType::INSTANCE in the PAGX source graph.

// Editor IDs consist of uint32 GUID pairs, including the complete virtual instance path.
// Reject aliases such as leading zeros and the editor's INVALID_GUID sentinel.
function validId(id) {
  return typeof id === 'string' && id.split(';').every(pair =>
    pair !== '4294967295:4294967295' && /^\d+:\d+$/.test(pair) &&
    pair.split(':').every(n => n === String(Number(n)) && Number(n) <= 0xffffffff));
}

// Only layer ownership edges participate in scope resolution. Paint contributors,
// masks and shared compositions are not ordinary parents of the referring layer.
function indexSources(template, allowLegacyScopedIds, frameId) {
  if (!template?.matches?.('template[data-pagx-source-map]'))
    throw TypeError('Expected the source map of one D2C page');
  const definitions = new Map(), parents = new Map(), ids = new Map(), roots = [];
  function add(map, key, value) {
    if (key) map.set(key, map.has(key) ? null : value);
  }
  for (const node of template.content.children) {
    const d = node.dataset;
    const ref = d.pagxSourceDef;
    if (!ref) {
      if (d.pagxSourceRef) roots.push(d.pagxSourceRef);
      add(parents, d.pagxSourceRef, '');
      continue;
    }
    add(definitions, ref, d);
    for (const child of node.children) add(parents, child.dataset.pagxSourceRef, ref);
    const id = d.ardotNodeId ?? d.nodeId?.split('__').at(-1);
    if (validId(id)) add(ids, id, ref);
  }

  const root = definitions.get(roots[0]);
  if (frameId && (roots.length !== 1 || root?.nodeId !== frameId ||
      (root.ardotNodeId !== undefined && root.ardotNodeId !== frameId)))
    throw Error('Unexpected Ardot frame');

  return request => {
    const { sourceRef, nodeId, frame, frameRef, nodeType } = request;
    const source = definitions.get(sourceRef);
    if (!source || !nodeId || source.nodeId !== nodeId || (nodeType && source.nodeType !== nodeType))
      throw Error('Ardot slot does not match its source definition');
    const path = request.instancePath ? request.instancePath.split(' ') : [];
    const ancestors = [];
    const seen = new Set();
    let ref = sourceRef;
    while (true) {
      if (seen.has(ref) || !definitions.get(ref) || parents.get(ref) === null)
        throw Error('Missing or ambiguous Ardot source ancestry');
      seen.add(ref);
      let parent = parents.get(ref);
      if (parent === undefined) {
        parent = path.pop();
        if (!parent || definitions.get(parent)?.pagxCompositionRef !== ref)
          throw Error('Missing or invalid Ardot instance path');
      }
      if (!parent) break;
      ref = parent;
      const ancestor = definitions.get(ref);
      if (ancestor?.nodeType === instanceType) ancestors.push(ancestor);
    }
    // The visible page can be an inner clipping layer of the exported frame.
    if (path.length || (frameRef && !seen.has(frameRef)) ||
        (frame && definitions.get(frameRef || ref)?.nodeId !== frame))
      throw Error('Ardot source belongs to a different frame');
    // A shared definition cannot identify the rendered occurrence. The host must
    // resolve the instance path against the active editor, even with a raw ID.
    if (request.instancePath) return undefined;
    const raw = source.ardotNodeId;
    const parts = nodeId.split('__');
    if (parts.length > 1 && raw === undefined && !allowLegacyScopedIds)
      throw Error('Unconfirmed legacy Ardot source');
    if (parts.length !== ancestors.length + 1 || !parts.every(validId))
      throw Error('Invalid Ardot instance scope');
    let prefix = parts[0];
    for (let i = 1; i < parts.length; ++i) {
      const ancestor = ancestors.pop();
      if (ancestor.nodeId !== prefix || !parts[i].startsWith(parts[i - 1] + ';') ||
          (ancestor.ardotNodeId !== undefined && ancestor.ardotNodeId !== parts[i - 1]))
        throw Error('Ardot instance scope conflicts with source ancestry');
      prefix += '__' + parts[i];
    }
    const id = raw ?? parts.at(-1);
    if (id !== parts.at(-1) || ids.get(id) !== sourceRef)
      throw Error('Conflicting or ambiguous Ardot node ID');
    return id;
  };
}

// Only retry when the adapter names an offending member of this batch. A timeout,
// permission failure or unknown server error must never trigger a retry fan-out.
async function exportBatch(callTool, args, signal, maxPolls) {
  const errors = new Map();
  let nodeIds = args.nodeIds;
  while (nodeIds.length) {
    try {
      const files = await exportFiles(callTool, { ...args, nodeIds }, signal, maxPolls);
      return new Map([...files, ...errors]);
    } catch (e) {
      const message = e?.message || '';
      const id = /(?:^|\s)Node ([\d:;]+) not found or has been removed\b/.exec(message)?.[1] ??
        /(?:^|\s)Failed to export node ([\d:;]+): No image data returned\b/.exec(message)?.[1];
      if (!nodeIds.includes(id) || signal?.aborted) throw e;
      errors.set(id, e);
      nodeIds = nodeIds.filter(other => other !== id);
    }
  }
  return errors;
}

/** Request the PAGX of one real frame through the same MCP session used for its images. */
export async function exportArdotPAGX({ callTool, frameId, fileUrl, outputDir, signal, maxPolls = 120 }) {
  if (!validId(frameId) || !Number.isSafeInteger(maxPolls) || maxPolls < 0)
    throw TypeError('Invalid Ardot frame or polling limit');
  const args = { nodeIds: [frameId], format: 'pagx' };
  if (fileUrl) args.fileUrl = fileUrl;
  if (outputDir) args.outputDir = outputDir;
  const files = await exportFiles(callTool, args, signal, maxPolls);
  const file = files.get(frameId);
  if (typeof file !== 'string' || !file || files.size !== 1) throw Error('Missing or ambiguous Ardot PAGX');
  return file;
}

/**
 * Return an exportNodes callback for fillHandoff. Requests for instance-specific or
 * local-space artwork require explicit resolution. Page-local source references are
 * not editor IDs. assetURL can supply a verified render rectangle in design units
 * relative to the slot via {url, bounds: {x, y, width, height}}.
 */
export function createArdotExporter({ callTool, assetURL, resolveNodeId, fileUrl, outputDir,
  stepPurpose, signal, maxPolls = 120, sourceMap, frameId, allowLegacyScopedIds = false }) {
  if (typeof callTool !== 'function' || typeof assetURL !== 'function' ||
      !Number.isSafeInteger(maxPolls) || maxPolls < 0) throw TypeError('Invalid Ardot bridge');
  const lookup = sourceMap && indexSources(sourceMap, allowLegacyScopedIds, frameId);
  return async requests => {
    const batches = new Map(), results = new Map();
    for (const r of requests) {
      try {
        const candidate = lookup ? lookup(r) : r.instancePath ? undefined : r.nodeId;
        const id = resolveNodeId ? await resolveNodeId(r, candidate) :
          r.space === 'bounds' ? candidate : undefined;
        if (!validId(id) || (lookup && candidate && id !== candidate))
          throw Error('Unresolved Ardot node or coordinate space');
        if (!['png', 'svg'].includes(r.format)) throw Error('Unsupported Ardot image format');
        const key = JSON.stringify([r.format, r.scale, r.frame, r.revision]);
        if (!batches.has(key)) batches.set(key, []);
        // One result per editor ID. Do not collapse distinct occurrences by coincident ID.
        const queue = batches.get(key);
        let batch = queue.find(b => !b.has(id));
        if (!batch) queue.push(batch = new Map());
        batch.set(id, r);
      } catch (e) { results.set(r.key, e); }
    }
    for (const queue of batches.values()) for (const batch of queue) {
      const { format, scale } = batch.values().next().value;
      const args = { nodeIds: [...batch.keys()], format };
      if (format === 'png') args.scale = scale;
      if (fileUrl) args.fileUrl = fileUrl;
      if (outputDir) args.outputDir = outputDir;
      if (stepPurpose) args.stepPurpose = stepPurpose;
      let files;
      try {
        files = await exportBatch(callTool, args, signal, maxPolls);
      } catch (e) {
        for (const r of batch.values()) results.set(r.key, e);
        continue;
      }
      for (const [id, r] of batch) {
        try {
          const file = files.get(id);
          if (file instanceof Error) throw file;
          if (typeof file !== 'string' || !file) throw Error('Missing export for ' + id);
          const asset = await assetURL(file, { ...r, editorNodeId: id });
          const url = typeof asset === 'string' ? asset : asset?.url;
          if (format === 'png' && r.designWidth && r.designHeight && url &&
              asset.width == null && asset.height == null && asset.bounds == null) {
            results.set(r.key, { url, width: Math.round(r.designWidth * scale),
              height: Math.round(r.designHeight * scale) });
          } else results.set(r.key, asset);
        } catch (e) { results.set(r.key, e); }
      }
    }
    return results;
  };
}
