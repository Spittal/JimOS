# The safe-area finder (E42): a row in settings (shift + help), opened with an orange click on it, with the lines
# on the safe area's edges; each encoder moves its line a pixel a detent; a blue click (or help) closes it, its rect
# becomes the safe area, and settings shows again.

down shift
press help
up shift
turn enc4 2                      # orange scrolls every list
expect ui list.selected == safe area finder
press enc4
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

expect ui finder.back == blue   # "back to settings", in the middle
press enc1                  # a blue click closes it (help too), back to settings, laid out in the new safe area
expect no ui finder.left
expect ui bar.mode == settings
expect log finder closed
expect visible
press synth                 # a mode key: back to the shell, in the new safe area
expect ui bar.mode == synth
expect visible
expect screen golden/finder-applied.png
