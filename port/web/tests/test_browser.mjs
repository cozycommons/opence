// What every browser test here does to a browser before a page loads in it,
// for a machine whose test browsers must be held to something: one that a
// person is using too, where a page that takes pointer lock (the game does,
// on a click in its picture) would take that person's mouse.
//
//     TEST_BROWSER_INIT_SCRIPT=<file>   a script every page and frame runs
//                                       before its own, for example one that
//                                       plays pointer lock itself
//     TEST_BROWSER_READY=<expression>   JavaScript that is true in a page
//                                       where that script took hold
//
// With neither set, nothing changes. A test opens its pages with newPage, and
// calls ready before it sends a page a click or a key (click and fill do
// both). It
// stops, with no page opened and no click sent, when the script cannot be
// read or the expression is not true: a guard that is asked for and missing
// fails the test, it is never skipped.
import fs from 'node:fs/promises';

async function guard(context, environment) {
  const script = environment.TEST_BROWSER_INIT_SCRIPT;
  if (!script) return;
  const source = await fs.readFile(script, 'utf8').catch((error) => {
    throw new Error(`TEST_BROWSER_INIT_SCRIPT (${script}) cannot be read, so no page is opened: ${error.message}`);
  });
  if (!source.trim()) throw new Error(`TEST_BROWSER_INIT_SCRIPT (${script}) is empty, so no page is opened`);
  // (the source, not the path: what was read and checked is what runs)
  await context.addInitScript({ content: source });
}

// A context of the browser whose every page runs the machine's script first.
export async function newContext(browser, options = {}, environment = process.env) {
  const context = await browser.newContext(options);
  try {
    await guard(context, environment);
  } catch (error) {
    await context.close();
    throw error;
  }
  return context;
}

// A persistent context (a profile folder), the same way. Its first page is
// there before the script can be added, so it is closed unused, and the page
// returned is one made after.
export async function persistentContext(browserType, folder, options = {}, environment = process.env) {
  const context = await browserType.launchPersistentContext(folder, options);
  try {
    await guard(context, environment);
    const page = await context.newPage();
    for (const other of context.pages()) if (other !== page) await other.close();
    return { context, page };
  } catch (error) {
    await context.close();
    throw error;
  }
}

// A page in a context of its own, as browser.newPage() gives.
export async function newPage(browser, options = {}, environment = process.env) {
  return (await newContext(browser, options, environment)).newPage();
}

// The page may be sent a click or a key: the machine's expression is true in
// it. (A page that loaded without the script, or after it was undone.)
export async function ready(page, environment = process.env) {
  const expression = environment.TEST_BROWSER_READY;
  if (!expression) return;
  let value;
  try {
    value = await page.evaluate(expression);
  } catch (error) {
    throw new Error(`TEST_BROWSER_READY (${expression}) failed in ${page.url()}, so no click or key is sent: ${error.message}`);
  }
  if (value !== true)
    throw new Error(`TEST_BROWSER_READY (${expression}) is not true in ${page.url()}, so no click or key is sent`);
}

export async function click(page, selector, options = {}, environment = process.env) {
  await ready(page, environment);
  await page.click(selector, options);
}

// Text typed into a field of the page, which is keys sent to it.
export async function fill(page, selector, value, options = {}, environment = process.env) {
  await ready(page, environment);
  await page.fill(selector, value, options);
}
