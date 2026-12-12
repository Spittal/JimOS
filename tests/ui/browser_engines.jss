# The sound browser's left column lists every instrument of the channel, however many (E402: it held eight, and the
# ninth synth of the default set, hottub, could not be reached). Run: jimos test.
press synth
down shift
press s1
up shift
expect ui columns.active == left
expect ui left.rows == 9
turn enc4 8                                 # orange scrolls the column
expect ui left.selected == hottub
turn enc4 -8
expect ui left.selected == gears
