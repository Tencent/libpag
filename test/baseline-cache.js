// Copyright (C) 2026 Tencent. All rights reserved.
const fs = require('node:fs');
const path = require('node:path');

function FlattenStrings(value, prefix = '', result = new Map()) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) {
    throw new Error(`Invalid baseline object: ${prefix}`);
  }
  for (const [key, child] of Object.entries(value)) {
    if (!key || key === '__proto__' || key === 'constructor' || key === 'prototype') {
      throw new Error('Invalid baseline key');
    }
    const name = prefix ? `${prefix}/${key}` : key;
    if (typeof child === 'string' && child.length > 0) result.set(name, child);
    else FlattenStrings(child, name, result);
  }
  return result;
}

// Validates a nonempty cache whose MD5 keys are a subset of its accepted version ledger.
function ValidateCache(cache) {
  const versions = FlattenStrings(JSON.parse(cache.version));
  const md5 = FlattenStrings(JSON.parse(cache.md5));
  if (!versions.size || !md5.size) throw new Error('Baseline cache is empty');
  for (const [key, digest] of md5) {
    if (!/^[a-f0-9]{32}$/i.test(digest) || !versions.has(key)) {
      throw new Error(`Incomplete baseline cache: ${key}`);
    }
  }
}

module.exports = { ValidateCache };

if (require.main === module) {
  try {
    if (process.argv.length !== 3) throw new Error('Usage: baseline-cache.js <cache-directory>');
    const directory = process.argv[2];
    ValidateCache({
      version: fs.readFileSync(path.join(directory, 'version.json'), 'utf8'),
      md5: fs.readFileSync(path.join(directory, 'md5.json'), 'utf8'),
    });
  } catch (error) {
    console.error(error.message);
    process.exitCode = 1;
  }
}
