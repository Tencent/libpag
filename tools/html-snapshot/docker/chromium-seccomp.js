// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';
const { createHash } = require('node:crypto');
const fs = require('node:fs');

// Keep Moby's default deny policy and architecture-specific argument positions.
// The optional local copy makes profile generation possible on offline hosts.
const url = 'https://raw.githubusercontent.com/moby/profiles/8c7b0d245fcc96dcb12ded02e1c2a976933cda90/seccomp/default.json';
const sha256 = '3320527d4568265ac97a077609b1bfd4cfd0d789eeb9239b7e094b1526675406';

async function download() {
  const response = await fetch(url, { signal: AbortSignal.timeout(30000) });
  if (!response.ok) throw new Error('Cannot fetch the Moby seccomp profile, HTTP ' + response.status);
  return Buffer.from(await response.arrayBuffer());
}

async function profile() {
  const bytes = process.argv[2] ? fs.readFileSync(process.argv[2]) : await download();
  if (createHash('sha256').update(bytes).digest('hex') !== sha256) {
    throw new Error('Unexpected Moby seccomp profile digest');
  }
  const policy = JSON.parse(bytes.toString('utf8'));
  // The zygote and its children request user, PID and network namespaces in separate calls.
  const NEWUSER = 0x10000000, NEWPID = 0x20000000, NEWNET = 0x40000000;
  for (const rule of policy.syscalls.filter(r => r.names[0] === 'clone' && r.args)) {
    const flags = rule.args[0];
    policy.syscalls.push({ ...rule, args: [{ ...flags, value: flags.value & ~(NEWUSER | NEWPID | NEWNET) }] });
  }
  policy.syscalls.push({ names: ['unshare'], action: 'SCMP_ACT_ALLOW',
    args: [{ index: 0, value: NEWUSER, op: 'SCMP_CMP_EQ' }] });
  process.stdout.write(JSON.stringify(policy) + '\n');
}

profile().catch(error => { console.error(error.message); process.exitCode = 1; });
