// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';
const fs = require('node:fs');
const path = require('node:path');

module.exports = function resolvePagxBinary(override) {
  const selected = override || process.env.PAGX_TEST_BIN;
  if (!selected) {
    return path.resolve(__dirname, '../../../cmake-build-debug', process.platform === 'win32' ? 'pagx.exe' : 'pagx');
  }
  const file = path.resolve(selected);
  if (!fs.statSync(file, { throwIfNoEntry: false })?.isFile()) {
    throw new Error('Configured pagx test binary is missing: ' + file);
  }
  return file;
};
