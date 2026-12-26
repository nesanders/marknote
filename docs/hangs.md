# When the window hangs

The desktop app notes down when its window does not respond for 0.3 seconds or
more, and where in the program it was at the time (`src/hangrecorder.cpp`,
Linux only). **Help › Copy Hang Report** puts the newest ones on the clipboard.

A report holds times, how long each hang took, whether the last input was a
key, a click or scrolling (not which), and function names. It holds no text,
titles or paths of notes, and is never sent anywhere.

The file is `hangs.txt` in the app's data folder; in the Flatpak:
`~/.var/app/io.github.nesanders.marknote/data/marknote/hangs.txt`. It starts
over at 512 KB (the one before is kept as `hangs.txt.old`).
`MARKNOTE_HANG_MS=100` in the environment records shorter ones too.

Lines such as `marknote+0xba6ddc NotesModel::setPath(...)` are places in the app
itself; the ones with a number only are functions private to one file (their
callers, below, have names).

## Looking for them

`editortest longNotes` opens long notes in the real block editor and presses
keys: it fails when a step makes far more blocks than fit the window, or takes
far longer than opening the note did. With `LONG=1` it prints how long each
step takes; for notes of your own, name them in `LONG_FILES` (separated by
`;`) and the keys in `EDIT_STEPS`:

```
LONG=1 LONG_FILES="a.md;b.md" EDIT_STEPS="ctrl+End, Return, type x" editortest longNotes
```

Time an optimized build (`-DCMAKE_BUILD_TYPE=RelWithDebInfo`), as the Flatpak
is one; a debug build is several times slower in places.
