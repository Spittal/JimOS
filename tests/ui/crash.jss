# The crash page (E69): the platform found that the last run crashed; the page shows until the first input, which
# only closes it.

crash misaligned data access | at 00A01234, 12 s in | jimos crash: the details
wait 100ms
expect ui crash == misaligned data access
expect ui bar.mode == crashed
expect visible
expect screen golden/crash.png
press drum                  # closes the page, and nothing else
expect no ui crash
expect ui bar.mode == synth
press drum
expect ui bar.mode == drum
