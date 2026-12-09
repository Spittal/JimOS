# The modules folder (ADR 0018): modules/<kind>/*.jmod are read at start and whenever the drive's files change. A
# file that isn't a module file is refused with the reason, in the log and on screen, and not tried again while it
# stays the same; a file outside a kind's folder is ignored, said at each reading. Run: jimos test.

store put data/chord.wav modules/effect/broken.jmod
store put data/chord.wav modules/stray.jmod
wait 1500ms
expect log modules/effect/broken.jmod refused: not a module file
expect log modules/stray.jmod: ignored: module files go in modules/<kind>/
expect ui bar.status == module refused: not a module file

# Another file comes: the folder is read again, the refused one not tried again (it hasn't changed)
store put data/chord.wav modules/effect/other.jmod
wait 1500ms
expect log modules/effect/other.jmod refused: not a module file
