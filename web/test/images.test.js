import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { imageMarkdown, parseImage } from '../src/images.js';
import { renderUnsafeForTests as render } from '../src/markdown.js';

test('the width and caption of images, as on the desktop', () => {
    const cases = JSON.parse(readFileSync(new URL('../../src/autotests/data/images.json', import.meta.url)));
    for (const { text, ...image } of cases.parse) assert.deepEqual(parseImage(text), image, text);
    for (const text of cases.not) assert.equal(parseImage(text), null, text);
    for (const { text, made, ...to } of cases.write) assert.equal(imageMarkdown({ ...parseImage(text), ...to }), made, text);
});

test('images with a width and a caption in a shown note', () => {
    const html = (text) => render(text).replace(/ data-sl="[^"]*"/g, '').trim();
    assert.equal(html('![A photo|300](a.png)'), '<p><img data-src="a.png" alt="A photo" width="300" loading="lazy"></p>');
    assert.equal(html('![A photo](a.png "The <b>caption</b>")'), '<p><img data-src="a.png" alt="A photo" loading="lazy"><span class="image-caption">The &lt;b&gt;caption&lt;/b&gt;</span></p>');
    // In a text it is no picture with a caption, but one in a line.
    assert.equal(html('See ![x|20](a.png "One") here'), '<p>See <img data-src="a.png" alt="x" title="One" width="20" loading="lazy"> here</p>');
    assert.match(html('| a |\n| - |\n| ![x\\|50](a.png) |'), /<td><img data-src="a.png" alt="x" width="50" loading="lazy"><\/td>/);
});
