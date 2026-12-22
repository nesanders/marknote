<!--
SPDX-FileCopyrightText: 2026 Marknote fork contributors
SPDX-License-Identifier: CC-BY-SA-4.0
-->

# Formulas

`$…$` in a line and `$$…$$` on its own are drawn by [MathJax](https://www.mathjax.org)
(Apache-2.0), which runs in a `QJSEngine` on a thread of its own: no TeX, no
browser and no network are needed. It is loaded when the first formula is shown.

- `MathRenderer` turns TeX into an SVG with its size and how far it goes below
  the line, in em. It remembers them in memory only (a formula can be from an
  encrypted note).
- The Markdown's HTML marks formulas with comments (`mddatagenerator.cpp`).
  `MathHelper.renderHtml` puts an image in their place once it is there, and
  leaves the TeX as it is until then, or when it is not valid.
- `MathImageProvider` draws the SVG at the size of the text on this screen.
  The image is made high enough that Qt, which centres it on the middle of the
  letters, has its baseline on the line's.

`mathjax_bundle.js` is made by `./update-mathjax.sh [version]` from
`mathjax_entry.js`, and is in the repository so that a build needs no Node.js.
