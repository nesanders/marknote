# Image widths and captions

An image is an ordinary Markdown image. Two things can be added to it, both in
ways other apps know:

```
![A description|300](pictures/lisbon.jpg "The castle, from the tram")
```

- **`|300`** at the end of the description is the **width** in pixels at 100 %
  zoom, as in Obsidian (`|300x200` is read as 300; the height follows from the
  image). Without it an image has its own size, on the desktop at most 512
  pixels. It is never shown wider than the text. In a table the bar is written
  `\|`.
- The **title** in quotes is the **caption**. It is shown under an image that is
  a paragraph of its own (also in a list item, a quote or a callout). For an
  image between words it stays a title.

Both apps read and write this the same way (`src/noteimage.cpp`,
`web/src/images.js`; shared cases in `src/autotests/data/images.json`).

In the editors:

- Drag the handle at the right side of an image to resize it; double-click the
  handle for its original size.
- The menu of the image's handle has *Add Caption…* (*Edit Caption…*) and
  *Original Size*. A click on the caption edits it.

Elsewhere: GitHub shows the image at its own size and the caption as a tooltip,
Obsidian shows the width. In a linked Google Doc the picture is there without
its caption, and at the size it has there; the note keeps its width and caption
(docs/gdocs.md, "Pictures").
