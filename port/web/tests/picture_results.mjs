// A negative control must finish the same scene. A crash, missing frame
// or WebGL error alone says nothing about the comparison of the pixels.
export function comparePictures(variants, output = console) {
  let failed = false;
  const fail = (message) => { failed = true; output.error('FAILED: ' + message); };
  const firstDifference = (first, second) => {
    for (let index = 0; index < Math.max(first.length, second.length); index++)
      if (first[index] !== second[index]) return index;
    return -1;
  };
  output.log(variants[0].renderer);
  const [reference, ...others] = variants.filter((variant) => !variant.fault);
  const hashes = new Map();
  for (const variant of variants) {
    const frames = variant.frames.map((line) => /^frame (\d+) pixels ([0-9a-f]{8} [0-9a-f]{8}) covered (\d+) error (\w+)$/.exec(line));
    const expected = Number((/^pictures done: (\d+) frames/.exec(variant.done) || [])[1]);
    if (variant.exit !== 0 || variant.errors.length) fail(`${variant.name}: exit ${variant.exit}\n${variant.errors.join('\n')}`);
    if (!expected || frames.length !== expected || expected !== reference.frames.length ||
        frames.some((frame, index) => !frame || Number(frame[1]) !== index)) {
      fail(`${variant.name}: ${frames.length} frames reported, expected ${reference.frames.length} in order`);
      continue;
    }
    if (frames.some((frame) => frame[4] !== '0')) fail('WebGL error in ' + variant.name);
    hashes.set(variant, frames.map((frame) => frame[2]));
    if (variant.fault) continue;
    const covered = frames.map((frame) => Number(frame[3]));
    const pictures = new Set(hashes.get(variant)).size;
    output.log(`${variant.name}: binary ${variant.binary}, ${frames.length} frames, ${pictures} different pictures, ` +
      `${Math.min(...covered)} to ${Math.max(...covered)} of 65536 pixels drawn on; ${variant.done.replace(/^pictures done: \d+ frames, /, '')}`);
    // (blank or unchanging pictures would compare equal whatever was drawn)
    if (Math.min(...covered) < 2000) fail(`${variant.name}: a frame with next to nothing drawn`);
    if (pictures < frames.length / 2) fail(`${variant.name}: the pictures hardly change`);
  }
  if (failed) return false;
  for (const variant of others) {
    if (variant.binary === reference.binary) output.log(`${variant.name}: the same binary as ${reference.name}, so this compares nothing`);
    const difference = firstDifference(reference.frames, variant.frames);
    if (difference >= 0)
      fail(`${variant.name}: frame ${difference} is not the picture of ${reference.name}\n  ${reference.frames[difference]}\n  ${variant.frames[difference]}`);
    else output.log(`${variant.name}: every frame is the picture of ${reference.name}`);
  }
  for (const variant of variants.filter((variant) => variant.fault)) {
    const difference = firstDifference(hashes.get(reference), hashes.get(variant));
    if (difference < 0) fail(`${variant.name}: the same pictures, so the comparison would not see such a fault`);
    else output.log(`${variant.name}: differs from frame ${difference} on, as it must`);
  }
  if (!failed) output.log('pictures: equal');
  return !failed;
}
