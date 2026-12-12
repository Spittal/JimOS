# The sound browser's left column lists every instrument of the channel, however many (E402: it held eight, and a
# ninth synth could not be reached): orange scrolls it. Run: jimos test.
boot seed tests-many                        # nine test synths (tests/modules): tone, tone 2 .. tone 9
press synth
down shift
press s1
up shift
expect ui columns.active == left
expect ui left.rows == 9
expect ui left.selected == tone
turn enc4 8                                 # orange scrolls the column
expect ui left.selected == tone 9
expect ui bar.crumbs == synth / sound 1 / tone 9
expect visible
press enc4                                  # the ninth can be chosen
expect log loaded tone 9 / init
press enc1
turn enc4 -9
expect ui left.selected == tone
