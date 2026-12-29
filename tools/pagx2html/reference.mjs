import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

// The reference CLI compares argv[1] to a URL pathname, which stays percent-encoded for
// paths with spaces or CJK. Use its public API in a fresh process with the same CLI defaults.
const [modulePath, source, destination, ...flags] = process.argv.slice(2);
const { CFG, convert } = await import(pathToFileURL(modulePath).href);
const { values } = parseArgs({
  args: flags,
  options: {
    fit: { type: 'string', default: 'auto' },
    'svg-icons': { type: 'boolean' },
    report: { type: 'boolean' },
  },
});
CFG.fit = values.fit;
CFG.svg_icons = Boolean(values['svg-icons']);
convert(source, destination, null, values.report);
