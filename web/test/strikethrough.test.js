// "~struck~" and "~~struck~~": the same in the reading view, the editor and the linked
// Google Doc as on the desktop, whose tests have the same cases.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { markdownLanguage } from '@codemirror/lang-markdown';
import { FakeDocs } from '../src/gdocs/fakedocs.js';
import { project } from '../src/gdocs/project.js';
import { linkOf, publish, syncNote } from '../src/gdocs/sync.js';
import { renderUnsafeForTests as render } from '../src/markdown.js';
import * as Review from '../src/review.js';
import { strikethroughSyntax } from '../src/tildes.js';

const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/strikethrough.json', import.meta.url)));

test('the reading view strikes through what is between tildes', () => {
    for (const { md, struck } of cases) {
        const html = render(`- ${md}\n`).replaceAll('&quot;', '"');
        assert.deepEqual([...html.matchAll(/<s>(.*?)<\/s>/g)].map((m) => m[1]), struck, md);
        assert.equal(html.replace(/<[^>]*>/g, '').trim(), struck.length ? strip(md, struck) : md.replaceAll('\\', ''), md);
    }
    assert.match(render('~a **b ~~c~~ d** e~'), /<s>a <strong>b <s>c<\/s> d<\/strong> e<\/s>/);
    assert.match(render('[~a~](https://example.com) `~b~`'), /><s>a<\/s><\/a> <code>~b~<\/code>/);
});

const strip = (md, struck) => struck.reduce((s, x) => s.replace(`~~${x}~~`, x).replace(`~${x}~`, x), md);

test('the editor strikes through the same', () => {
    const parser = markdownLanguage.parser.configure(strikethroughSyntax);
    for (const { md, struck } of cases) {
        const text = `- ${md}\n`;
        const found = [];
        parser.parse(text).iterate({ enter: (n) => {
            assert.notEqual(n.name, 'Subscript');
            if (n.name === 'Strikethrough') found.push(text.slice(n.node.firstChild.to, n.node.lastChild.from));
        } });
        assert.deepEqual(found, struck, md);
    }
});

test('the linked Doc strikes through the same', () => {
    for (const { md, struck } of cases) {
        const p = project(`- ${md}\n`);
        assert.deepEqual(p.spans.filter((s) => s.strike).map((s) => p.text.slice(s.start, s.end)), struck, md);
    }
});

test('a Doc that has the tildes as text gets struck-through text', async () => {
    const opts = { author: 'Ann', now: () => '2026-12-23T12:00:00Z' };
    const api = new FakeDocs();
    const { text } = await publish('One\n\n- \\~two\\~ three\n', 'Note', api, opts);
    const { docId } = linkOf(text);
    assert.equal(api.text(docId), 'One\n~two~ three\n');
    const r = await syncNote(text.replaceAll('\\', ''), api, opts);
    assert.equal(r.status, 'synced');
    assert.equal(api.text(docId), 'One\ntwo three\n');
    assert.equal(Review.split(r.text).body.trim(), 'One\n\n- ~two~ three');
    const runs = JSON.stringify(await api.get(docId));
    assert.match(runs, /"content":"two","textStyle":\{[^}]*"strikethrough":true/);
    const again = await syncNote(r.text, api, opts);
    assert.ok(!again.docChanged && !again.noteChanged);
});
