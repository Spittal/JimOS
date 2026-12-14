# The OP-1's hardware

The original OP-1 is a small computer built around one processor: an Analog Devices Blackfin, with its memory, a
display, a codec for sound, and a bus of small chips for the keys, the lights, the battery and the radio. JimOS was
written from what the processor's manuals say and what the unit shows when measured. This section is what was
learned, for anyone curious about the OP-1 or writing code for it.

On the site, a map of the board follows: each part with the bus that reaches it, how sure we are of it, and the
services a module uses it through. A module never touches the hardware itself; it asks for a service in its
`module.json`, and the core's driver does the rest ([Writing a module](../modules.md)).

How sure we are, part by part:

- **Measured on a unit:** seen on a real OP-1, register by register or pin by pin.
- **From the data sheet:** what the part's manual says, not yet checked on a unit.
- **Inferred:** read from the boot loader's behaviour or other evidence, and drawn dashed on the map. JimOS writes
  to these parts only what the boot loader writes ([SAFETY.md](../../SAFETY.md)).

The pages after this one go deeper: how the unit boots, the display, the codec, the keys, the I²C bus and the
processor's fast memory.
