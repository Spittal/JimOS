# The modules folder (ADR 0018): modules/*.jmod are read at start and whenever the drive's files change (one folder,
# the owner 2026-12-09). A file that isn't a module file is refused with the reason, in the log and on screen, and not
# tried again while it stays the same; a folder inside it, or a file that isn't a .jmod, is ignored, said at each
# reading. Run: jimos test.

boot seed tests                             # the core's test modules (tests/modules)
store put data/chord.wav modules/broken.jmod
store put data/chord.wav modules/effect/stray.jmod
store put data/chord.wav modules/notes.txt
wait 1500ms
expect log modules/broken.jmod refused: not a module file
expect log modules/effect: a folder: ignored (module files go in modules/ itself)
expect log modules/notes.txt: not a .jmod: ignored
expect ui bar.status == module refused: not a module file

# Another file comes: the folder is read again, the refused one not tried again (it hasn't changed)
store put data/chord.wav modules/other.jmod
wait 1500ms
expect log modules/other.jmod refused: not a module file
