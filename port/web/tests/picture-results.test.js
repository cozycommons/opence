// The draw comparison must see different pixels in a working negative control.
'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const results = import('./picture_results.mjs');

async function compare(changes) {
  const { comparePictures } = await results;
  const original = 'frame 0 pixels 11111111 22222222 covered 3000 error 0';
  const build = {
    name: 'scene', exit: 0, errors: [], done: 'pictures done: 2 frames, complete',
    frames: [original, last],
  };
  const control = { ...build, fault: 'first', ...changes };
  return comparePictures([build, { ...build }, control], { log() {}, error() {} });
}

const first = 'frame 0 pixels 55555555 66666666 covered 3000 error 0';
const last = 'frame 1 pixels 33333333 44444444 covered 3500 error 0';

test('a different picture proves the comparison sees the fault', async () => {
  assert.equal(await compare({ frames: [first, last] }), true);
  assert.equal(await compare({}), false);
});

for (const [name, changes] of Object.entries({
  abort: { exit: -1, errors: ['aborted'], frames: [], done: '' },
  truncated: { frames: [first] },
  missing: { frames: [first], done: 'pictures done: 1 frames' },
  malformed: { frames: [first, 'frame 1 pixels ???'] },
  repeated: { frames: [first, first] },
  exception: { frames: [first, last], errors: ['page exception'] },
  'coverage alone': { frames: ['frame 0 pixels 11111111 22222222 covered 4000 error 0', last] },
  'WebGL error alone': { frames: [first.replace('55555555 66666666', '11111111 22222222'), last.replace('error 0', 'error 502')] },
})) {
  test('reject a broken control: ' + name, async () => {
    assert.equal(await compare(changes), false);
  });
}
