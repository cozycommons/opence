// What the browser tests do before a page loads (port/web/tests/test_browser.mjs),
// with browsers made here: the machine's script is in every page a test opens
// before the page's own, a test that cannot have it opens no page, and a page
// where it did not take hold is sent no click. Then the browser tests
// themselves: none opens a page another way.
// node --test "port/web/tests/*.test.js"

'use strict';

const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const helper = import('./test_browser.mjs');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'opence-test-browser-'));
const script = path.join(work, 'first.js');
fs.writeFileSync(script, 'window.heldByTheMachine = true;\n');
test.after(() => fs.rmSync(work, { recursive: true, force: true }));

// a browser that records what is done to it, in order
function browserNew() {
  const done = [];
  const pageNew = (context) => {
    // (a page has the scripts its context had when the page was made)
    const page = {
      scripts: [...context.scripts], closed: false,
      url: () => 'http://localhost/',
      evaluate: async (expression) => {
        done.push('evaluate ' + expression);
        if (expression === 'throws') throw new Error('not defined');
        return expression === 'window.heldByTheMachine === true' ? page.scripts.some((source) => source.includes('heldByTheMachine')) : expression;
      },
      click: async (selector) => { done.push('click ' + selector); },
      fill: async (selector, value) => { done.push('fill ' + selector + ' ' + value); },
      close: async () => { page.closed = true; done.push('close page'); },
    };
    context.made.push(page);
    done.push('page');
    return page;
  };
  const contextNew = (options) => {
    const context = {
      options, scripts: [], made: [], closed: false,
      addInitScript: async (given) => { assert.ok(typeof given.content === 'string'); context.scripts.push(given.content); done.push('script'); },
      newPage: async () => pageNew(context),
      pages: () => context.made.filter((page) => !page.closed),
      close: async () => { context.closed = true; done.push('close context'); },
    };
    done.push('context');
    return context;
  };
  return {
    done, contexts: [],
    newContext: async function (options) { const context = contextNew(options); this.contexts.push(context); return context; },
    // (a profile's context opens with a page already there)
    launchPersistentContext: async function (folder, options) {
      const context = contextNew(options);
      this.contexts.push(context);
      pageNew(context);
      return context;
    },
  };
}

const guarded = { TEST_BROWSER_INIT_SCRIPT: script, TEST_BROWSER_READY: 'window.heldByTheMachine === true' };

test('with nothing asked for, a page opens as before', async () => {
  const { newPage, click } = await helper;
  const browser = browserNew();
  const page = await newPage(browser, { viewport: null }, {});
  await click(page, '#play', {}, {});
  assert.deepStrictEqual(browser.done, ['context', 'page', 'click #play']);
  assert.deepStrictEqual(browser.contexts[0].options, { viewport: null });
});

test("the machine's script is in the context before its first page", async () => {
  const { newPage, newContext, click } = await helper;
  const browser = browserNew();
  const page = await newPage(browser, {}, guarded);
  assert.deepStrictEqual(browser.done, ['context', 'script', 'page']);
  assert.deepStrictEqual(page.scripts, ['window.heldByTheMachine = true;\n']);
  await click(page, '#play', {}, guarded);
  assert.deepStrictEqual(browser.done.slice(-2), ['evaluate window.heldByTheMachine === true', 'click #play']);
  const context = await newContext(browser, {}, guarded);
  assert.deepStrictEqual((await context.newPage()).scripts, ['window.heldByTheMachine = true;\n']);
});

test('a script that cannot be read, or is empty, opens no page', async () => {
  const { newPage, persistentContext } = await helper;
  const empty = path.join(work, 'empty.js');
  fs.writeFileSync(empty, ' \n');
  for (const file of [path.join(work, 'missing.js'), empty, work]) {
    const browser = browserNew();
    await assert.rejects(newPage(browser, {}, { TEST_BROWSER_INIT_SCRIPT: file }), /no page is opened/);
    assert.deepStrictEqual(browser.done, ['context', 'close context']);
    const profile = browserNew();
    await assert.rejects(persistentContext(profile, 'profile', {}, { TEST_BROWSER_INIT_SCRIPT: file }), /no page is opened/);
    assert.ok(profile.contexts[0].closed);
    assert.ok(!profile.done.includes('click'));
  }
});

test('a page where the script did not take hold is sent no click', async () => {
  const { newPage, click, ready } = await helper;
  const browser = browserNew();
  // (opened without the script: only the expression is asked for)
  const page = await newPage(browser, {}, {});
  await assert.rejects(click(page, '#play', {}, { TEST_BROWSER_READY: guarded.TEST_BROWSER_READY }), /no click or key is sent/);
  await assert.rejects(ready(page, { TEST_BROWSER_READY: 'throws' }), /no click or key is sent/);
  // (true is asked for, not something that passes for it)
  await assert.rejects(ready(page, { TEST_BROWSER_READY: '1' }), /is not true/);
  assert.ok(!browser.done.some((entry) => entry.startsWith('click')));
});

test('text is typed into a page only where the script took hold', async () => {
  const { newPage, fill } = await helper;
  const browser = browserNew();
  const held = await newPage(browser, {}, guarded);
  await fill(held, '#name', 'somebody', {}, guarded);
  assert.strictEqual(browser.done.at(-1), 'fill #name somebody');
  assert.strictEqual(browser.done.at(-2), 'evaluate window.heldByTheMachine === true');
  const loose = await newPage(browser, {}, {});
  await assert.rejects(fill(loose, '#name', 'somebody', {}, { TEST_BROWSER_READY: guarded.TEST_BROWSER_READY }), /no click or key is sent/);
  assert.strictEqual(browser.done.filter((entry) => entry.startsWith('fill')).length, 1);
});

test("a profile's page is one made after the script, and its first page is closed unused", async () => {
  const { persistentContext } = await helper;
  const browser = browserNew();
  const { context, page } = await persistentContext(browser, 'profile', { headless: true }, guarded);
  assert.deepStrictEqual(page.scripts, ['window.heldByTheMachine = true;\n']);
  assert.deepStrictEqual(context.pages(), [page]);
  assert.deepStrictEqual(context.made[0].scripts, []);
  assert.ok(context.made[0].closed);
});

test('every browser test opens its pages and clicks through test_browser.mjs', () => {
  const tests = fs.readdirSync(__dirname).filter((name) => name.endsWith('.mjs') && name !== 'test_browser.mjs');
  const browsers = tests.filter((name) => /require\('playwright'\)/.test(fs.readFileSync(path.join(__dirname, name), 'utf8')));
  assert.ok(browsers.includes('smoke.mjs') && browsers.includes('rooms.mjs') && browsers.length >= 6, browsers.join(' '));
  // (and the browser tests elsewhere in the tree: every file that asks for Playwright)
  const tools = path.join(__dirname, '../../../tools');
  for (const folder of fs.readdirSync(tools, { withFileTypes: true }).filter((entry) => entry.isDirectory())) {
    for (const name of fs.readdirSync(path.join(tools, folder.name)).filter((file) => /\.m?js$/.test(file))) {
      const file = path.join('../../../tools', folder.name, name);
      if (/require\('playwright'\)/.test(fs.readFileSync(path.join(__dirname, file), 'utf8'))) browsers.push(file);
    }
  }
  assert.ok(browsers.some((name) => name.endsWith(path.join('server_ui_tests', 'browser.mjs'))), browsers.join(' '));
  for (const name of browsers) {
    const source = fs.readFileSync(path.join(__dirname, name), 'utf8');
    assert.match(source, /from '(\.|\.\.\/\.\.\/port\/web\/tests)\/test_browser\.mjs'/, name);
    // (the browser's own ways to a page or a context, and a click or a key sent to a page directly)
    for (const direct of [/\bbrowser\.new(Page|Context)\(/, /\.launchPersistentContext\(/, /\.addInitScript\(/,
      /\.(click|dblclick|tap|press|type|fill)\(/, /\.(keyboard|mouse|touchscreen)\./]) {
      assert.doesNotMatch(source, direct, `${name} goes around test_browser.mjs`);
    }
  }
});
