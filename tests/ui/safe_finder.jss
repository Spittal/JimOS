# The safe-area finder (E42): shift + help opens settings, shift + help again opens the finder (a developer's tool,
# 2026-12-01) with the lines on the safe area's edges; each encoder moves its line a pixel a detent; help closes it
# and its rect becomes the safe area.

down shift
press help
expect ui list.selected == screen timeout
press help
up shift
expect ui finder.left == 0
expect ui finder.top == 0
expect ui finder.right == 316
expect ui finder.bottom == 146
expect log safe: left 0 top 0 right 316 bottom 146 rect 0,0,317,147
expect screen golden/finder-open.png

turn enc1 3
turn enc2 2
turn enc3 2                 # clockwise: right
turn enc4 -10               # anticlockwise: up
expect ui finder.left == 3
expect ui finder.top == 2
expect ui finder.right == 318
expect ui finder.bottom == 136
expect log rect 3,2,319,137
turn enc3 100               # clamps at the screen's last column
expect ui finder.right == 319
press synth                 # other keys do nothing here
expect ui finder.left == 3

press help                  # closes it: the shell, laid out in the new safe area
expect no ui finder.left
expect ui bar.mode == synth
expect log finder closed
expect visible
expect screen golden/finder-applied.png
