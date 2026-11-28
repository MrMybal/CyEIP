import assert from 'node:assert/strict';
import { readFile, readdir } from 'node:fs/promises';
import { dirname, resolve, relative, isAbsolute, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';
import { createDocumentation, hasAnchor, parseLink } from 'cydoc';

// Validate the shipped classic-script data without a browser, server or network.
const source = dirname(fileURLToPath(import.meta.url));
const output = resolve(source, '../Documentation');
const dataRoot = join(output, 'DocData');
const read = path => readFile(path, 'utf8');
const manifest = JSON.parse(await read(join(dataRoot, 'manifest.json')));
const context = vm.createContext({});
vm.runInContext(await read(join(dataRoot, 'data.js')), context, { timeout: 3000 });
assert.deepEqual(JSON.parse(JSON.stringify(context.CYDOC_DATA)), manifest);
assert.deepEqual(Array.from(context.CYDOC_OPTIONS.modules), ['graph']);
assert.equal(manifest.name, 'CyEIP');
assert.equal(manifest.version, '0.1.0'); // The application version is independent of CyDoc.
assert.equal(manifest.defaultLocale, 'en');
const docs = createDocumentation(manifest);
assert.deepEqual(docs.availableLocales().map(item => item.code).sort(), ['en', 'fr']);
const sequence = ['overview', 'quickstart', 'integration', 'capabilities', 'jobs', 'resources',
  'routing', 'engine-integration', 'network', 'services', 'cli', 'api', 'troubleshooting', 'license'];
assert.equal(manifest.pages.length, sequence.length * 2);
for (const [index, id] of sequence.entries()) {
  const en = docs.resolve(id, 'en').page, fr = docs.resolve(id, 'fr').page;
  assert.deepEqual(en.headings.map(h => h.id), fr.headings.map(h => h.id), id);
  assert.equal(en.parent, fr.parent, id);
  assert.equal(en.kind, fr.kind, id);
  assert.notEqual(en.text, fr.text, id);
  assert.equal(fr.sourceRevision, en.revision, id);
  for (const page of [en, fr]) {
    assert.equal(page.previous, sequence[index - 1] || '', id);
    assert.equal(page.next, sequence[index + 1] || '', id);
    for (const match of page.html.matchAll(/href="(#[^"]+)"/g)) {
      const route = parseLink(match[1].replaceAll('&amp;', '&'));
      const target = docs.resolve(route.pageId, route.locale);
      assert.ok(target, `${id}: ${match[1]}`);
      if (route.anchor) assert.ok(hasAnchor(target.page, route.anchor), `${id}: ${match[1]}`);
    }
    assert.ok(!page.text.includes('Documentation integration notes for coding assistants'));
  }
}
const report = JSON.parse(await read(join(dataRoot, 'translation-report.json')));
for (const key of ['missing', 'outdated', 'untracked']) assert.deepEqual(report[key], []);
assert.equal(report.current, sequence.length);
assert.ok((await read(join(output, 'DocAI.md'))).includes('coding assistants'));
assert.ok(!manifest.pages.some(page => /docai|translation-report|source-files/i.test(page.id)));

async function localReference(base, value) {
  assert.ok(!/^(?:[a-z][\w+.-]*:|\/\/)/i.test(value), `Remote runtime dependency: ${value}`);
  const path = resolve(base, decodeURIComponent(value.split(/[?#]/)[0]));
  const delta = relative(output, path);
  assert.ok(delta && !delta.startsWith('..') && !isAbsolute(delta), value);
  await readFile(path);
}
const html = await read(join(output, 'Documentation.html'));
assert.ok(!/<script[^>]*type=["']module/i.test(html), 'The file export needs classic scripts.');
assert.ok(!/<iframe|http-equiv=["']refresh/i.test(html), 'The entry must be the actual reader.');
for (const match of html.matchAll(/(?:src|href)="([^"]+)"/g)) await localReference(output, match[1]);
assert.ok(!(await read(join(dataRoot, 'viewer.css'))).match(/@import|url\(\s*['"]?https?:/i));
for (const file of ['viewer.js', 'data.js', 'media-graph.js']) new vm.Script(await read(join(dataRoot, file)));
const files = await readdir(dataRoot);
assert.deepEqual(files.filter(file => /^media-.*\.js$/.test(file)), ['media-graph.js']);
for (const value of Object.values(context.CYDOC_OPTIONS.assets || {})) await localReference(dataRoot, value);
for (const locale of ['en', 'fr']) {
  const page = docs.resolve('overview', locale).page;
  assert.ok(page.html.includes('data-cydoc-id="module-map"'));
  assert.ok(docs.search(locale === 'en' ? 'cancel' : 'annulation', locale).length);
}
console.log('Verified 28 localized pages, reading paths, anchors/links, AI separation and local classic-script export.');
