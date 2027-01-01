# Database blocks

A database block is a table whose columns have types (text, number, select,
date, checkbox) and a saved **view**: filters, sorts and group-bys, each of
which can nest. It is stored as an ordinary Markdown table, so it reads well in
any editor and on GitHub, plus one HTML comment above it that holds the column
types and the view. The desktop app and the web app share the format exactly.

```markdown
<!-- marknote-db {"columns":{"Due":{"type":"date"},"Points":{"type":"number"},"Status":{"options":["To do","Doing","Done"],"type":"select"},"Task":{"type":"text"},"Urgent":{"type":"checkbox"}},"view":{"group":["Status"],"sort":[{"col":"Due","dir":"asc"}]}} -->
| Task | Status | Due | Points | Urgent |
| --- | --- | --- | ---: | --- |
| Write spec | Doing | 2026-12-01 | 3 | [x] |
| Fix \| pipe bug | To do | 2026-11-20 | 5 | [ ] |
```

A CSV file attached to a note can be converted to one, see
[File attachments](attachments.md#csv-files).

## Structure

1. **Marker**: a line `<!-- marknote-db {…} -->` whose `{…}` is a JSON object.
   A comment that is not valid JSON is not a database.
2. **Table**, starting on the very next line: a header row, a delimiter row
   (`---`, `:---:` …, as many cells as the header) and the rows that follow,
   up to the first line that does not start with `|`.

The block is the marker plus the table. Markers inside code fences are ignored
(CommonMark fence rules), and Windows line ends are kept.

### The JSON

- `columns`: an object keyed by **column name** (the header text):
  `{"type": "text" | "number" | "select" | "date" | "checkbox"}`; select columns
  also have `"options"`, their choices in order. A header with no entry, or an
  unknown type, is text. Column order is the table's.
  `"width"`, also optional, is the width a column was given by dragging its
  edge: whole pixels at the normal text size, 40 to 2000. Without one (or with
  anything else there) the app chooses a width that fits the type.
- `view`: optional `filter`, `sort` and `group` (below).
- Any other keys, here or in `view`, are kept as they are.

It is written with keys sorted, no spaces, and `<` and `>` as `<` and
`>` (so it cannot end the comment early); other characters are written as
they are. Filter values are always strings.

### Cells

One line each. A `|` inside a cell is written `\|`; line breaks become spaces.

| Type | Written as | Empty |
| --- | --- | --- |
| text | as typed | nothing |
| number | a decimal number (`3`, `-1.5`, `2e3`) | anything that is not a number |
| select | one of the choices (other values are shown, sorted after the choices) | nothing |
| date | `YYYY-MM-DD` | anything that is not a date |
| checkbox | `[x]` or `[ ]` (`[X]` and `true` read as ticked) | never |

Rows with fewer cells than the header are filled with empty cells. Extra cells
(a `|` typed by hand and not written `\|`) are added to the last text column. Number columns are right-aligned (`---:`).

## The view

```json
{
  "filter": {"and": [
    {"col": "Status", "op": "is_not", "value": "Done"},
    {"or": [
      {"col": "Urgent", "op": "is", "value": "true"},
      {"col": "Points", "op": "gte", "value": "5"}
    ]}
  ]},
  "sort": [{"col": "Due", "dir": "asc"}, {"col": "Points", "dir": "desc"}],
  "group": ["Status", "Urgent"]
}
```

### Filter

A tree: `{"and": [...]}` or `{"or": [...]}`, whose items are conditions or
further `and`/`or` groups, to any depth. An empty group lets every row through.
A condition is `{"col", "op", "value"}`:

| Type | Operators |
| --- | --- |
| text | `contains`, `not_contains`, `is`, `is_not` (all ignore case), `empty`, `not_empty` |
| number | `eq`, `ne`, `lt`, `lte`, `gt`, `gte`, `empty`, `not_empty` (an empty cell only matches `ne`) |
| select | `is`, `is_not`, `empty`, `not_empty` |
| date | `is`, `before`, `after`, `on_or_before`, `on_or_after`, `empty`, `not_empty` (an empty cell never matches a comparison) |
| checkbox | `is` with `"true"` or `"false"` |

A condition whose value is not usable yet (a number condition without a number,
a date condition without a full date) and a condition on a column that does not
exist do not filter anything.

### Sort

A list of levels, applied in order; rows that tie on every level keep their
order in the file. `dir` is `asc` (default) or `desc`. Empty values always come
last. Numbers sort by value, dates by date, checkboxes unticked first, select
columns by the order of their choices (other values after them, by text), text
by text ignoring case.

### Group

A list of column names: rows are grouped by the first, each group by the
second, and so on. Groups are ordered like an ascending sort on their column
(select columns by their choices), the empty group last, and only groups with
rows that pass the filter are shown. Rows inside a group keep the sort order.

## Editing

Every change rewrites the whole block in the canonical form above (the
comment, then the table). Renaming a column renames it in the view; deleting
one removes its conditions, sort levels and grouping; changing its type
converts the values (to number or date: values that do not fit become empty; to
checkbox: `[x]`, `x`, `yes`, `true`, `1` and `done` become ticked; from checkbox
to text or select: `Yes` or empty; to select: the values in use become the
choices) and drops filter conditions that no longer fit.

Rows can be added at the end (`addRow`), inserted above or below a row
(`insertRow`, empty), duplicated (`duplicateRow`, the copy goes right below),
moved (`moveRow`) and deleted (`deleteRow`). In both apps a row's handle, at
its left, and a right-click on the row open its menu: Insert Row Above,
Insert Row Below, Duplicate Row, Delete Row.

Enter in a cell goes to the same column of the row that is shown below it, also
when the edit gives its own row another place; in the last one it makes a new
row with the values of the group, unless the view's filter would hide it. Undo
in a cell first takes back what is typed there, then what was done to the note.

A column is resized (`columnWidths`: a width by column name, 0 for none) by
dragging the edge at the end of its header; a double click there, or *Default
Width* in the column's menu, takes the width away again. A column keeps its
width when it is renamed, moved or changes its type. On the desktop the widths
grow with the note's zoom. On the web, where the columns otherwise share the
note's width, the first drag gives all of them the widths they are shown with,
so that only the dragged one changes. A table wider than the note scrolls
sideways.

The view and the widths are part of the note, so they sync with it: everyone sees the same
filters, sorts and groups.

`src/autotests/data/database.json` holds shared cases (input, operation,
expected output; a view, expected rows) run by both the web and desktop tests.
