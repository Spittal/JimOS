boot seed bundled   # TODO: among the bundled set still
# The safe-area finder (E42), a utility module (ABI 7 amendment, the owner, 2026-12-07): settings' "utilities" row,
# an orange click, then its row in the list and an orange click. It opens with the lines on the safe area's edges; each
# encoder moves its line a pixel a detent, and the core applies the safe area they enclose as they move (logged); a
# blue click goes back to the utilities list, a mode key leaves settings, laid out in the new safe area.

down shift
press help
up shift
turn enc4 4                      # orange scrolls every list
expect ui list.selected == utilities
expect ui list.value == >        # it opens something
press enc4
expect ui bar.crumbs == settings / utilities
expect ui list.selected == safe area
press enc4
expect ui finder.left == 0
expect ui finder.top == 0
expect ui finder.right == 316
expect ui finder.bottom == 146
expect log utilities: open safe area
expect log safe: left 0 top 0 right 316 bottom 146 rect 0,0,317,147
expect no ui bar.mode            # it draws the whole screen, the bar's rows too: the bar may be what is hidden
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
down help                   # help: its encoders, blue's click back
expect ui help == utilities / safe area
expect ui hint.0 == blue turn: left
expect ui hint.1 == blue click: back
expect ui hint.2 == green turn: top
expect ui hint.3 == white turn: right
expect ui hint.4 == orange turn: bottom
expect ui hint.5 == lines on the last pixels you can see
expect ui bar.crumbs == utilities / safe area   # under help the host's bar: the finder's own page has none
up help
expect ui finder.left == 3   # help covered it; it is still open

expect ui finder.back == blue   # "back to utilities", in the middle
press enc1                  # a blue click: back to the utilities list
expect no ui finder.left
expect ui bar.crumbs == settings / utilities
expect log utilities: closed
expect visible
press synth                 # a mode key: back to the shell, in the new safe area
expect ui bar.mode == synth
expect visible
expect screen golden/finder-applied.png
