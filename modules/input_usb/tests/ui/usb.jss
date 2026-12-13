# The usb in as a module (E212; the owner, 2026-12-08): the input in use here (the only input here). The mic key: heard,
# its page, its gain on white. Run: jimos module test input_usb. Golden: golden/usb.png, looked at before committing.

wait 700ms
expect log os: input: usb in
press mic
wait 50ms
expect log os: input on
expect ui bar.crumbs == input / usb in
expect ui input.monitor == on
expect ui input.gain == 0 dB
expect ui block.enc3.label == gain
turn enc3 6
wait 50ms
expect ui input.gain == +6 dB
expect ui bar.status == usb in
expect screen golden/usb.png

down help                                      # help: gain, then what it is
expect ui help == input / usb in
up help
