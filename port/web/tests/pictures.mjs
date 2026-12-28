// The pictures the draw path makes, compared between two builds of it:
//
//     node port/web/tests/pictures.mjs <a tree or a revision to compare this one with>
//
// (needs emcc, python3 with pytest, and Playwright where Node finds it:
// .github/workflows/build.yml). tools/harness/tests/indexed_draws.c makes scenes
// (index arrays that stay and arrays made again each frame, shaders of several
// passes, streams from the mirror and uploaded ones, unindexed quads and
// triangles from many first vertices, enough frames to fill the vertex arrays'
// cache and the kept index arrays') and draws
// them with the renderer's own functions between a Direct3D draw and the GL
// (port/linux/src/d3d8_gl.c), here with WebGL 2 in a headless Chromium with
// software graphics. Each frame's pixels are read back and hashed. The scenes
// are built with those functions as they are in the other tree, as they are in
// this one, and in this one with debug.gpu_stable_vertex_arrays on: every frame
// must be the same picture in all of them. Builds with a deliberate fault
// (one for each way the setting changes a draw) must not be.
//
// It compares the draw path, not the game: the whole web build cannot draw
// without the game's data.
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import fs from 'node:fs/promises';
import http from 'node:http';
import { createRequire } from 'node:module';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const RENDERER = 'port/linux/src/d3d8_gl.c';
const SOURCES = [RENDERER, 'port/linux/src/xgpu.h', 'port/include/xdk/xdk_d3d8.h', 'port/include/xdk/xdk_pdb.h'];
const other = process.argv[2];
assert(other, 'usage: node port/web/tests/pictures.mjs <a tree or a revision to compare this one with>');

function run(command, args, options = {}) {
  const result = spawnSync(command, args, { cwd: root, encoding: 'utf8', timeout: 300000, maxBuffer: 1 << 28, ...options });
  assert.equal(result.status, 0, `${command} ${args.join(' ')}\n${result.error || ''}${result.stdout}${result.stderr}`);
  return result.stdout;
}

const work = await fs.realpath(await fs.mkdtemp(path.join(os.tmpdir(), 'halo-pictures-')));
let server, browser, failed = false;
try {
  // the other tree: a directory, or the sources as a revision has them
  let otherTree = other;
  const isDirectory = await fs.stat(other).then((stat) => stat.isDirectory(), () => false);
  if (!isDirectory) {
    otherTree = path.join(work, 'other-tree');
    for (const source of SOURCES) {
      await fs.mkdir(path.dirname(path.join(otherTree, source)), { recursive: true });
      await fs.writeFile(path.join(otherTree, source), run('git', ['show', `${other}:${source}`], { encoding: 'latin1' }), 'latin1');
    }
  }
  const renderer = await fs.readFile(path.join(root, RENDERER), 'latin1');
  const hasSetting = renderer.includes('debug.gpu_stable_vertex_arrays');
  // (unindexed draws that say where their first vertex is)
  const hasFirstVertices = hasSetting && renderer.includes('(GLint)back, (GLsizei)vertex_count)');
  const variants = [
    { name: `the other (${other})`, tree: otherTree, stable: 0 },
    { name: 'this tree', tree: root, stable: 0 },
  ];
  if (hasSetting) variants.push({ name: 'this tree, debug.gpu_stable_vertex_arrays on', tree: root, stable: 1 });
  variants.push({ name: 'control: indices rebased by one too few', tree: root, stable: 0, fault: 'rebase' });
  if (hasSetting) variants.push({ name: 'control: indices as they are, attributes not stepped back', tree: root, stable: 1, fault: 'step-back' });
  if (hasFirstVertices) {
    variants.push({ name: 'control: unindexed triangles from vertex 0 of their buffer', tree: root, stable: 1, fault: 'first' });
    variants.push({ name: 'control: unindexed quads from the first quad of their buffer', tree: root, stable: 1, fault: 'first-quad' });
  }

  for (const [index, variant] of variants.entries()) {
    const directory = path.join(work, String(index));
    await fs.mkdir(directory);
    run(process.env.PYTHON || 'python3', ['tools/harness/tests/test_indexed_draws.py', 'write', variant.tree, directory,
      ...(variant.fault ? [variant.fault] : [])]);
    run(process.env.WEB_EMCC || 'emcc', ['tools/harness/tests/indexed_draws.c', '-Itools/harness/include', `-I${directory}`,
      '-std=gnu99', '-O2', '-Wall', '-Wno-unused-function', '-Wno-unused-variable', '-DPICTURES', `-DPICTURES_STABLE=${variant.stable}`,
      '-sMIN_WEBGL_VERSION=2', '-sMAX_WEBGL_VERSION=2', '-sINITIAL_MEMORY=134217728', '-sEXIT_RUNTIME=1',
      '-sENVIRONMENT=web', '-o', path.join(directory, 'pictures.js')]);
    // (each build in a folder of its own; its hash shows that two trees were not one build drawn twice)
    variant.binary = createHash('sha256').update(await fs.readFile(path.join(directory, 'pictures.wasm'))).digest('hex').slice(0, 16);
    await fs.writeFile(path.join(directory, 'index.html'), `<!doctype html><meta charset="utf-8">
<canvas id="canvas" width="256" height="256"></canvas><script>
window.result={output:[],errors:[],exit:null};
window.addEventListener('error',event=>{result.errors.push(String(event.message));if(result.exit===null)result.exit=-2;});
window.addEventListener('unhandledrejection',event=>{result.errors.push(String(event.reason));if(result.exit===null)result.exit=-3;});
var Module={print:line=>result.output.push(String(line)),printErr:line=>result.errors.push(String(line)),
 onAbort:reason=>{result.errors.push(String(reason));result.exit=-1;},onExit:code=>{result.exit=code;}};
</script><script src="pictures.js"></script>`);
  }

  server = http.createServer(async (request, response) => {
    const match = /^\/(\d+)\/(index\.html|pictures\.js|pictures\.wasm)$/.exec(new URL(request.url, 'http://localhost').pathname);
    try {
      const data = await fs.readFile(path.join(work, match[1], match[2]));
      response.writeHead(200, { 'Content-Type': match[2].endsWith('.wasm') ? 'application/wasm' :
        match[2].endsWith('.js') ? 'text/javascript' : 'text/html' }).end(data);
    } catch { response.writeHead(404).end(); }
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));

  // software graphics, so that the pictures do not depend on the machine's GPU
  // (PICTURES_CHROMIUM_FLAGS: other flags, for a machine that needs them)
  browser = await chromium.launch({ headless: true, args: (process.env.PICTURES_CHROMIUM_FLAGS ||
    '--use-angle=swiftshader --enable-unsafe-swiftshader --ignore-gpu-blocklist --disable-gpu-watchdog').split(/\s+/).filter(Boolean) });
  const context = await browser.newContext();
  // (a script every page runs first, if the machine has one for its test browsers)
  if (process.env.TEST_BROWSER_INIT_SCRIPT) await context.addInitScript({ path: process.env.TEST_BROWSER_INIT_SCRIPT });

  for (const [index, variant] of variants.entries()) {
    const page = await context.newPage();
    const pageErrors = [];
    page.on('pageerror', (error) => pageErrors.push(String(error)));
    await page.goto(`http://127.0.0.1:${server.address().port}/${index}/index.html`);
    await page.waitForFunction(() => window.result.exit !== null, null, { timeout: 600000 });
    const result = await page.evaluate(() => window.result);
    await page.close();
    variant.errors = [...result.errors, ...pageErrors];
    variant.exit = result.exit;
    variant.frames = result.output.filter((line) => /^frame \d+ pixels /.test(line));
    variant.done = result.output.find((line) => line.startsWith('pictures done')) || '';
    variant.renderer = result.output.find((line) => line.startsWith('renderer: ')) || '';
  }

  const fail = (message) => { failed = true; console.error('FAILED: ' + message); };
  const firstDifference = (first, second) => {
    for (let index = 0; index < Math.max(first.length, second.length); index++)
      if (first[index] !== second[index]) return index;
    return -1;
  };
  console.log(variants[0].renderer);
  const [reference, ...others] = variants.filter((variant) => !variant.fault);
  for (const variant of [reference, ...others]) {
    const frames = variant.frames.map((line) => /^frame (\d+) pixels (\w+ \w+) covered (\d+) error (\w+)$/.exec(line));
    const expected = Number((/^pictures done: (\d+) frames/.exec(variant.done) || [])[1]);
    if (variant.exit !== 0 || variant.errors.length) fail(`${variant.name}: exit ${variant.exit}\n${variant.errors.join('\n')}`);
    if (!expected || frames.length !== expected || frames.some((frame) => !frame)) {
      fail(`${variant.name}: ${frames.length} frames reported, not ${expected}`);
      continue;
    }
    const covered = frames.map((frame) => Number(frame[3]));
    const pictures = new Set(frames.map((frame) => frame[2])).size;
    console.log(`${variant.name}: binary ${variant.binary}, ${frames.length} frames, ${pictures} different pictures, ` +
      `${Math.min(...covered)} to ${Math.max(...covered)} of 65536 pixels drawn on; ${variant.done.replace(/^pictures done: \d+ frames, /, '')}`);
    if (frames.some((frame) => frame[4] !== '0')) fail(`${variant.name}: WebGL reported an error`);
    // (blank or unchanging pictures would compare equal whatever was drawn)
    if (Math.min(...covered) < 2000) fail(`${variant.name}: a frame with next to nothing drawn`);
    if (pictures < frames.length / 2) fail(`${variant.name}: the pictures hardly change`);
  }
  for (const variant of others) {
    if (variant.binary === reference.binary) console.log(`${variant.name}: the same binary as ${reference.name}, so this compares nothing`);
    const difference = firstDifference(reference.frames, variant.frames);
    if (difference >= 0)
      fail(`${variant.name}: frame ${difference} is not the picture of ${reference.name}\n  ${reference.frames[difference]}\n  ${variant.frames[difference]}`);
    else console.log(`${variant.name}: every frame is the picture of ${reference.name}`);
  }
  const mine = variants.find((variant) => variant.tree === root && !variant.fault && !variant.stable);
  for (const variant of variants.filter((variant) => variant.fault)) {
    const difference = firstDifference(mine.frames, variant.frames);
    if (difference < 0) fail(`${variant.name}: the same pictures, so the comparison would not see such a fault`);
    else console.log(`${variant.name}: differs from frame ${difference} on, as it must`);
  }
  if (!failed) console.log('pictures: equal');
} finally {
  if (browser) await browser.close();
  if (server) server.close();
  await fs.rm(work, { recursive: true, force: true });
}
process.exitCode = failed ? 1 : 0;
