// Bridge for the Ardot export_nodes MCP tool. The caller owns the MCP session and
// maps returned artifact paths into browser-readable URLs. Never fetch a local path
// from tool output directly in the exported document.
async function exportFiles(callTool, args, signal, maxPolls) {
  let taskId;
  for (let i = 0; i <= maxPolls; ++i) {
    signal?.throwIfAborted();
    const result = await callTool({ name: 'export_nodes', arguments: taskId ? { ...args, taskId } : args });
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

/**
 * Return an exportNodes callback for fillHandoff. Requests for instance-specific or
 * local-space artwork require explicit resolution. Page-local source references are
 * not editor IDs. assetURL may also return {url, width, height} for a cropped asset.
 */
export function createArdotExporter({ callTool, assetURL, resolveNodeId, fileUrl, outputDir,
  stepPurpose, signal, maxPolls = 120 }) {
  if (typeof callTool !== 'function' || typeof assetURL !== 'function' ||
      !Number.isSafeInteger(maxPolls) || maxPolls < 0) throw TypeError('Invalid Ardot bridge');
  return async requests => {
    const batches = new Map(), results = new Map();
    for (const r of requests) {
      try {
        const id = resolveNodeId ? await resolveNodeId(r) :
          r.instancePath || r.space !== 'bounds' ? undefined : r.nodeId;
        if (typeof id !== 'string' || !id.trim()) throw Error('Unresolved Ardot node or coordinate space');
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
        files = await exportFiles(callTool, args, signal, maxPolls);
      } catch (e) {
        for (const r of batch.values()) results.set(r.key, e);
        continue;
      }
      for (const [id, r] of batch) {
        try {
          const file = files.get(id);
          if (typeof file !== 'string' || !file) throw Error('Missing export for ' + id);
          const asset = await assetURL(file, r);
          if (format === 'png' && r.designWidth && r.designHeight && typeof asset === 'string') {
            results.set(r.key, { url: asset, width: Math.round(r.designWidth * scale),
              height: Math.round(r.designHeight * scale) });
          } else results.set(r.key, asset);
        } catch (e) { results.set(r.key, e); }
      }
    }
    return results;
  };
}
