import { readFile, writeFile, mkdir, stat } from 'node:fs/promises';
import { dirname, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { Marked } from 'marked';

const workspace = dirname(fileURLToPath(import.meta.url));
const root = resolve(workspace, '..');
const output = resolve(workspace, 'internal/readme');
await mkdir(output, { recursive: true });
const parser = new Marked({ gfm: true });
const css = `:root{color-scheme:light dark;font:16px/1.6 system-ui,sans-serif;background:#fff;color:#1f2328}body{margin:0}nav{padding:16px 24px;border-bottom:1px solid #d1d9e0}main{max-width:1012px;margin:auto;padding:32px}a{color:#0969da}h1,h2{line-height:1.25;border-bottom:1px solid #d1d9e0;padding-bottom:.3em}h1{font-size:2em}h2{margin-top:1.6em}table{border-collapse:collapse;max-width:100%;margin:16px 0}td,th{border:1px solid #d1d9e0;padding:10px 13px}th{font-weight:600}tr:nth-child(2n){background:#f6f8fa}pre{padding:16px;background:#f6f8fa;border-radius:6px;overflow:auto;font-size:13px;line-height:1.5}code{font-family:ui-monospace,Consolas,monospace}p>code,li>code,td>code{background:#818b981f;padding:.15em .3em;border-radius:4px}blockquote{margin-left:0;padding:0 1em;border-left:4px solid #d1d9e0;color:#59636e}hr{border:0;height:3px;background:#d1d9e0;margin:28px 0}summary{cursor:pointer}footer{padding:20px 24px;border-top:1px solid #d1d9e0;color:#59636e}.markdown-scroll{overflow-x:auto}@media(prefers-color-scheme:dark){:root{background:#0d1117;color:#f0f6fc}a{color:#4493f8}td,th,h1,h2,nav,footer{border-color:#3d444d}pre,tr:nth-child(2n){background:#151b23}blockquote{color:#9198a1;border-color:#3d444d}hr{background:#3d444d}}@media(max-width:600px){main{padding:16px}td,th{padding:8px}nav{padding:12px 16px}}`;
for (const locale of ['en', 'fr']) {
    const name = locale === 'fr' ? 'README.fr' : 'README';
    const markdown = await readFile(resolve(root, name + '.md'), 'utf8');
    const html = parser.parse(markdown).replace(/(href|src)="([^"\n]+)"/g, (whole, attr, url) => {
        if (/^(?:https?:|mailto:|#)/.test(url)) return whole;
        if (url === 'README.md') return `${attr}="README.html"`;
        if (url === 'README.fr.md') return `${attr}="README.fr.html"`;
        const hash = url.indexOf('#');
        const target = hash < 0 ? url : url.slice(0, hash);
        return `${attr}="${pathToFileURL(resolve(root, target)).href}${hash < 0 ? '' : url.slice(hash)}"`;
    });
    const note = locale === 'fr'
        ? 'Aperçu local du même tableau HTML à bordures visibles. Le rendu publié sur GitHub reste à vérifier séparément.'
        : 'Local preview of the same native HTML table with visible borders. Published GitHub rendering must be checked separately.';
    await writeFile(resolve(output, name + '.html'), `<!doctype html><html lang="${locale}"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>CyEIP · README · ${locale}</title><style>${css}</style></head><body><nav><a href="README.html">English</a> · <a href="README.fr.html">Français</a></nav><main><div class="markdown-scroll">${html}</div></main><footer>${note}</footer></body></html>\n`);
}
for (const name of ['README.html', 'README.fr.html']) {
    const html = await readFile(resolve(output, name), 'utf8');
    for (const [, url] of html.matchAll(/(?:href|src)="(file:[^"]+)"/g)) {
        const target = new URL(url);
        target.hash = '';
        if (!(await stat(fileURLToPath(target)))) throw new Error(`Missing preview link: ${url}`);
    }
}
console.log(pathToFileURL(resolve(output, 'README.html')).href);
console.log(pathToFileURL(resolve(output, 'README.fr.html')).href);
