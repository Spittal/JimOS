# Issue #66: the de-emphasis comes back after a restart. data/deemphasis-50.setup: the setup as the power switch saved
# it with 50 us chosen on the settings page (this module the input, among the test modules: the session runner's set,
# then `switch off` in a simulator with --store, then its live/setup). Run: jimos module test input_radio.
store put data/deemphasis-50.setup live/setup
wait 8s                                       # past a save's settling: none comes
expect log setup restored
expect log radio: de-emphasis 50 us
expect log sim: radio: de-emphasis 50 us
expect no log setup saved                     # restored as saved: nothing new to save
press mic
down shift
press help
up shift
turn enc4 5
expect ui left.selected == fm radio
press enc4
expect ui right.selected == de-emphasis: 50 us
