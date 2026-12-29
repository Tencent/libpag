#!/usr/bin/env node
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { createRequire } from 'node:module';
import { parseArgs } from 'node:util';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { describe, loadReference, pixelExtent } from './frames.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../..');
const cppModes = {
  fidelity: [],
  editable: ['--html-layout', 'infer', '--html-text', 'editable', '--html-semantics', '--html-source-map'],
  d2c: ['--html-profile', 'd2c'],
};
const { values, positionals } = parseArgs({
  allowPositionals: true,
  options: {
    pagx: { type: 'string' },
    mjs: { type: 'string' },
    out: { type: 'string' },
    originals: { type: 'string' },
    threshold: { type: 'string', default: '16' },
    browser: { type: 'string' },
    review: { type: 'string' },
    'svg-icons': { type: 'boolean' },
    help: { type: 'boolean', short: 'h' },
  },
});
const usage = `node tools/pagx2html/evaluate.mjs INPUT [--pagx CLI] [--mjs FILE] [--out EMPTY_DIR]
    [--originals PNG_DIR] [--threshold 0..255] [--svg-icons] [--browser CHROME] [--review JSON]
INPUT is a .pagx file or a directory, searched recursively. See tools/pagx2html/EVALUATION.md.`;
if (values.help) {
  console.log(usage);
  process.exit(0);
}

function command(exe, args, options = {}) {
  const result = spawnSync(exe, args, {
    encoding: 'utf8',
    timeout: 180_000,
    maxBuffer: 64 * 1024 * 1024,
    ...options,
  });
  const output = (result.stdout || '') + (result.stderr || '');
  const problem =
    result.error?.message || (result.status !== 0 && `exit ${result.status ?? result.signal}`);
  return { stdout: result.stdout || '', output, problem };
}

function filesUnder(entry, skip) {
  if (fs.statSync(entry).isFile()) return /\.pagx$/i.test(entry) ? [entry] : [];
  const files = [];
  for (const item of fs.readdirSync(entry, { withFileTypes: true })) {
    const full = path.join(entry, item.name);
    if (full === skip) continue;
    if (item.isDirectory()) files.push(...filesUnder(full, skip));
    else if (item.isFile() && /\.pagx$/i.test(item.name)) files.push(full);
  }
  return files.sort();
}

const sha = (file) => createHash('sha256').update(fs.readFileSync(file)).digest('hex');
const slash = (file) => file.split(path.sep).join('/');
// MJS reports two decimal places and pagx reports six significant digits.
function sameExtent(reported, design) {
  const precision = 0.0051 + 0.5 * 10 ** (Math.floor(Math.log10(design)) - 5);
  return Math.abs(reported - design) <= precision;
}

function exportPages(engine, exe, args, logFile, out) {
  const result = command(exe, args);
  fs.writeFileSync(logFile, JSON.stringify([exe, ...args]) + '\n' + result.output);
  if (result.problem) throw Error(`${engine} ${result.problem}，见导出日志`);
  const mjs = engine === 'mjs';
  const files = [...result.stdout.matchAll(mjs ? /^已生成: (.+)$/gm : /^pagx export: wrote (.+)$/gm)];
  const pattern = mjs
    ? /^画板: (.*?)\s+([\d.+eE-]+)x([\d.+eE-]+)\s+适配: (\w+)/gm
    : /^frame=(.*?) width=(\S+) height=(\S+) fit=(\w+)/gm;
  const reports = [...result.stdout.matchAll(pattern)];
  if (!files.length || files.length !== reports.length) throw Error(`${engine} 的文件清单与画板报告不符`);
  const identities = [];
  const pages = reports.map(([, name, w, h, fit], i) => {
    const html = files[i][1].trimEnd();
    const stat = fs.statSync(html, { bigint: true });
    if (fit !== 'none' || !stat.size) throw Error(`${engine} 的视口配置或输出文件无效`);
    identities.push(`${stat.dev}:${stat.ino}`);
    return { name, width: Number(w), height: Number(h), html: slash(path.relative(out, html)) };
  });
  for (const [i, page] of pages.entries()) {
    if (identities.indexOf(identities[i]) !== identities.lastIndexOf(identities[i])) page.collision = true;
  }
  return pages;
}

async function capture(browser, html, png, width, height) {
  const page = await browser.newPage();
  const warnings = new Set();
  page.on('pageerror', (e) => warnings.add(String(e.message).slice(0, 300)));
  page.on('requestfailed', (r) => warnings.add(`${r.failure()?.errorText} ${r.url().slice(0, 180)}`));
  try {
    await page.setViewport({ width, height, deviceScaleFactor: 1 });
    await page.goto(pathToFileURL(html).href, { waitUntil: 'load', timeout: 60_000 });
    const info = await page.evaluate(async () => {
      await document.fonts.ready;
      await Promise.all([...document.images].map((img) => img.decode().catch(() => {})));
      await new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve)));
      const host = document.querySelector('[data-pagx-version],.page');
      if (!host) throw Error('未找到导出的页面根节点');
      const rect = host.getBoundingClientRect();
      return {
        bounds: [rect.x, rect.y, rect.width, rect.height],
        missingImages: [...document.images].filter((img) => !img.naturalWidth).length,
        failedFonts: [...document.fonts].filter((f) => f.status === 'error').map((f) => f.family),
        editable: host.querySelectorAll('[data-pagx-editable]').length,
        layouts: host.querySelectorAll('[data-pagx-layout]').length,
        slots: host.querySelectorAll('.ph').length,
      };
    });
    // Preserve the design viewport, including any overflow or authored background. Never resize
    // a page to align its content with another engine's output.
    await page.screenshot({ path: png, fullPage: false, omitBackground: true });
    return { ...info, warnings: [...warnings] };
  } finally {
    await page.close();
  }
}

// Pair by unique design name within one input. Keep extra/ambiguous pages in the report.
// MJS can overwrite outputs with the same sanitized filename, including distinct source names.
function pairPages(description, exports) {
  const boards = description.frames.map((frame) => ({ ...frame, engines: {}, errors: [] }));
  const mjs = exports.mjs || [];
  for (const [i, entry] of mjs.entries()) {
    const board = boards[i];
    if (!board || (entry.name !== board.name && !(entry.name === 'null' && !board.name))) {
      throw Error('MJS 画板发现顺序与实际输出不符');
    }
    if (entry.collision) {
      board.errors.push('MJS 多个画板共用同一输出文件，截图无法归属');
    } else board.engines.mjs = entry;
  }
  const unmatched = new Map();
  for (const mode of Object.keys(cppModes)) {
    const entries = exports[mode] || [];
    const occurrences = new Map();
    for (const entry of entries) {
      const occurrence = (occurrences.get(entry.name) || 0) + 1;
      occurrences.set(entry.name, occurrence);
      const whole = !description.design && entry.name === 'page';
      const matches = boards.filter((board) => {
        if (!whole) return board.name === entry.name;
        return (
          boards.length === 1 &&
          board.crop?.[0] === 0 &&
          board.crop?.[1] === 0 &&
          Math.abs(board.width - description.canvas[0]) < 0.01 &&
          Math.abs(board.height - description.canvas[1]) < 0.01
        );
      });
      const sameSize = (other) =>
        sameExtent(entry.width, other.width) && sameExtent(entry.height, other.height);
      const namesakes = entries.filter((other) => other.name === entry.name);
      const candidates =
        namesakes.length === 1 && matches.length === 1 ? matches : matches.filter(sameSize);
      if (!entry.collision && candidates.length === 1 && namesakes.filter(sameSize).length === 1) {
        candidates[0].engines[mode] = entry;
        continue;
      }
      const key = JSON.stringify([entry.name, occurrence]);
      if (!unmatched.has(key)) {
        const extra = {
          name: entry.name,
          width: entry.width,
          height: entry.height,
          engines: {},
          errors: ['C++ 画板缺少唯一对应的 MJS 页面'],
        };
        if (whole) extra.crop = [0, 0, ...description.canvas.map(pixelExtent)];
        unmatched.set(key, extra);
      }
      if (entry.collision) {
        unmatched.get(key).errors.push(`${mode} 的多个画板共用同一输出文件`);
      } else {
        unmatched.get(key).engines[mode] = entry;
      }
    }
  }
  return [...boards, ...unmatched.values()];
}

function saveReport(out, run) {
  fs.writeFileSync(path.join(out, 'results.json'), JSON.stringify(run, null, 2));
  const template = fs.readFileSync(path.join(here, 'report.html'), 'utf8');
  const data = JSON.stringify(run).replaceAll('<', '\\u003c');
  fs.writeFileSync(
    path.join(out, 'index.html'),
    template.replace('/* EVALUATION_DATA */', () => data)
  );
}

function renderOriginal(file, board, run, out) {
  const original = path.join(out, board.folder, 'original.png');
  if (run.originals) {
    if (!board.index) throw Error('无法匹配参考 PNG 的画板序号');
    board.reference = path.join(run.originals, board.file, `${board.index}.png`);
    fs.copyFileSync(board.reference, original);
    return;
  }
  if (!board.crop) throw Error(board.cropError || '缺少可核对的原图裁剪坐标');
  const args = ['render', file, '--crop', board.crop.join(','), '--output', original];
  const result = command(run.pagx, args);
  board.originalLog = `${board.folder}/original.log`;
  fs.writeFileSync(
    path.join(out, board.originalLog),
    JSON.stringify([run.pagx, ...args]) + '\n' + result.output
  );
  if (result.problem) throw Error(`pagx render ${result.problem}，见原图日志`);
}

async function evaluateBoard(file, board, run, out, { browser, python }) {
  const dir = path.join(out, board.folder);
  fs.mkdirSync(dir);
  const size = [pixelExtent(board.width), pixelExtent(board.height)];
  board.size = size;
  board.captures = {};
  board.images = [];
  board.metrics = {};
  if (!size.every((v) => Number.isSafeInteger(v) && v > 0)) {
    board.errors.push('画板尺寸无效');
    return;
  }
  const images = [];
  try {
    renderOriginal(file, board, run, out);
    images.push('original');
  } catch (error) {
    board.errors.push(`原图：${error.message}`);
  }
  for (const mode of ['fidelity', 'editable', 'd2c', 'mjs']) {
    try {
      const page = board.engines[mode];
      if (!page) throw Error('缺少匹配页面');
      if (!sameExtent(page.width, board.width) || !sameExtent(page.height, board.height)) {
        throw Error(`导出报告尺寸 ${page.width} × ${page.height} 与画板不符`);
      }
      board.captures[mode] = await capture(
        browser,
        path.join(out, page.html),
        path.join(dir, `${mode}.png`),
        ...size
      );
      images.push(mode);
    } catch (error) {
      board.errors.push(`${mode}：${error.message}`);
    }
  }
  const result = command(python, [path.join(here, 'measure.py')], {
    input: JSON.stringify({ directory: dir, size, images, threshold: run.threshold }),
  });
  if (result.problem) {
    board.errors.push(`像素比较失败：${result.problem} ${result.output.slice(-500)}`);
    return;
  }
  const measured = JSON.parse(result.stdout);
  board.images = measured.images;
  board.metrics = measured.metrics;
  board.errors.push(...measured.errors);
}

async function evaluateFiles(files, base, out, settings, env) {
  fs.mkdirSync(out, { recursive: true });
  fs.mkdirSync(path.join(out, 'cases'));
  const run = { ...settings, totalFiles: files.length, finished: false, documents: [], cases: [] };
  for (const [n, file] of files.entries()) {
    const relative = slash(path.relative(base, file));
    const folder = `cases/${String(n + 1).padStart(3, '0')}`;
    const directory = path.join(out, folder);
    fs.mkdirSync(directory);
    const doc = { file: relative, logs: {}, errors: [] };
    run.documents.push(doc);
    console.log(`[${n + 1}/${files.length}] ${relative}`);
    try {
      doc.sha256 = sha(file);
      const exports = {};
      for (const mode of [...Object.keys(run.flags), 'mjs']) {
        const dest = path.join(directory, `${mode}.html`);
        const args =
          mode === 'mjs'
            ? [path.join(here, 'reference.mjs'), env.entry, file, dest, ...run.mjsFlags]
            : ['export', '--input', file, '--output', dest, ...run.cppFlags, ...run.flags[mode]];
        doc.logs[mode] = `${folder}/${mode}.log`;
        try {
          exports[mode] = exportPages(
            mode,
            mode === 'mjs' ? process.execPath : run.pagx,
            args,
            path.join(out, doc.logs[mode]),
            out
          );
        } catch (error) {
          doc.errors.push(error.message);
        }
      }
      const description = describe(env.api, file);
      Object.assign(doc, {
        canvas: description.canvas,
        imageCount: description.images,
        hashImages: description.hashImages,
      });
      const boards = pairPages(description, exports);
      if (!boards.length) doc.errors.push('未发现画板');
      for (const [i, board] of boards.entries()) {
        board.file = relative;
        board.folder = `${folder}/board-${i + 1}`;
        run.cases.push(board);
        await evaluateBoard(file, board, run, out, env);
      }
    } catch (error) {
      doc.errors.push(error.message);
    }
    run.finished = n + 1 === files.length;
    saveReport(out, run);
  }
  console.log(path.join(out, 'index.html'));
  if (run.documents.some((d) => d.errors.length) || run.cases.some((c) => c.errors.length))
    process.exitCode = 1;
}

async function main() {
  if (positionals.length !== 1) throw Error(usage);
  const threshold = Number(values.threshold);
  if (!Number.isInteger(threshold) || threshold < 0 || threshold > 255)
    throw Error('阈值必须是 0 至 255 的整数');
  const input = fs.realpathSync(positionals[0]);
  const base = fs.statSync(input).isDirectory() ? input : path.dirname(input);
  const pagx = fs.realpathSync(values.pagx || path.join(repo, 'cmake-build-debug/pagx'));
  const source = fs.realpathSync(values.mjs || path.join(here, 'pagx2html.mjs'));
  const originals = values.originals && fs.realpathSync(values.originals);
  const out = path.resolve(
    values.out || path.join(here, 'out', new Date().toISOString().replace(/:/g, '-'))
  );
  const files = filesUnder(input, out);
  if (!files.length) throw Error('输入中没有 .pagx 文件');
  if (fs.existsSync(out) && fs.readdirSync(out).length) throw Error('请选择新的输出目录，或提供空目录');
  const requireTest = createRequire(path.join(repo, 'test/package.json'));
  const puppeteer = requireTest('puppeteer');
  const python = process.env.PYTHON || 'python3';
  const pillow = command(python, ['-c', 'from PIL import Image; print(Image.__version__)']);
  if (pillow.problem) throw Error(`${python} 需要 Pillow`);
  const revision = command('git', ['-C', repo, 'rev-parse', 'HEAD']).stdout.trim();
  const review = values.review ? JSON.parse(fs.readFileSync(values.review, 'utf8')) : null;
  const browser = await puppeteer.launch({
    headless: true,
    executablePath: values.browser,
    args: ['--allow-file-access-from-files', '--hide-scrollbars', '--force-color-profile=srgb'],
  });
  try {
    fs.mkdirSync(out, { recursive: true });
    const reference = await loadReference(source, out);
    const env = { ...reference, browser, python };
    const settings = {
      created: new Date().toISOString(),
      revision,
      input,
      originals,
      threshold,
      flags: { ...cppModes, d2c: [...cppModes.d2c, ...(values['svg-icons'] ? ['--html-svg-icons'] : [])] },
      mjsFlags: ['--fit', 'none', '--report', ...(values['svg-icons'] ? ['--svg-icons'] : [])],
      cppFlags: ['--html-artboards', '--html-fit', 'none', '--html-report'],
      pagx,
      pagxVersion: command(pagx, ['--version']).stdout.trim(),
      pagxSHA256: sha(pagx),
      mjs: source,
      mjsSHA256: sha(source),
      browser: await browser.version(),
      node: process.version,
      pillow: pillow.stdout.trim(),
      platform: `${os.type()} ${os.release()} ${os.arch()}`,
    };
    if (review) {
      const folder = path.join(out, 'review');
      fs.mkdirSync(folder);
      for (const file of review.files || []) {
        fs.copyFileSync(
          path.resolve(path.dirname(values.review), file),
          path.join(folder, path.basename(file))
        );
      }
      if (review.visualFixture) {
        const fixture = path.join(folder, path.basename(review.visualFixture));
        await evaluateFiles(
          [fixture],
          folder,
          path.join(folder, 'visual'),
          { ...settings, input: fixture, originals: null },
          env
        );
        review.visualReport = 'review/visual/index.html';
      }
    }
    await evaluateFiles(files, base, out, { ...settings, review }, env);
  } finally {
    await browser.close();
  }
}

main().catch((error) => {
  console.error(error.message);
  process.exitCode = 1;
});
