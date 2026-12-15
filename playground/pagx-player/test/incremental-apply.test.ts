/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
///////////////////////////////////////////////////////////////////////////////////////////////

import assert from 'node:assert/strict';
import { hasMatchingSpanBoundaries } from '../src/incremental-apply.ts';

assert.equal(hasMatchingSpanBoundaries('<Layer id="a">\n  <Fill color="#FF0000"/>\n</Layer>'), true);
assert.equal(hasMatchingSpanBoundaries('<Layer><Layer></Layer>'), false);
assert.equal(hasMatchingSpanBoundaries('<Layer title="a>b">\n  <Fill/>\n</Layer>'), true);

console.log('hasMatchingSpanBoundaries: 3 assertions passed');
