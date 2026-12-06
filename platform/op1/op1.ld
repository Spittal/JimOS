/*
 * Memory layout for JimOS images on the OP-1's ADSP-BF524 (emulator only
 * until the emulator gate exists, SAFETY.md S5).
 *
 *   code        L1 instruction SRAM  0xFFA00000, 48 KB (32 KB and 16 KB, contiguous; the stock image uses all 48)
 *   (cache)     L1 instruction       0xFFA10000, 16 KB: the instruction cache (E95, op1_cache.h), for .text_sdram.
 *                                    Nothing is loaded there (TE-BOOT's INIT loads its own code there, as SRAM:
 *                                    the cache is off at every reset and before every hand-over)
 *   .text_sdram SDRAM                0x00040000, 768 KB (E95): code off the audio path, through the cache. Low
 *                                    SDRAM, so a CALL reaches it from L1 and back (24-bit PC-relative, +-16 MB,
 *                                    addresses wrapping at 32 bits). TE-BOOT runs from 0x00000004-0x00029294 while
 *                                    it loads an image and its data is at 0x01000000 and up (its LDR): this lies
 *                                    between. Its checksum is checked at start (code_sum.py, os_main.c)
 *   data, bss   L1 data bank A       0xFF800000, 16 KB
 *   rodata      L1 data bank B       0xFF900000, 16 KB
 *   .l1a_hi     L1 data bank A       0xFF804000, 16 KB (E88), and .l1b_hi, bank B 0xFF904000, 16 KB: the halves
 *                                    that are SRAM or the data cache (DMEM_CONTROL 0x00001001 on the unit: SRAM).
 *                                    Nothing loaded there, only zeroed by crt0 or filled by its owner, so the
 *                                    boot ROM never writes them
 *   stack       scratchpad           0xFFB00000, 4 KB (grows down from the top)
 *   .sdram_bss  L1 data bank A       its second half (E88), zeroed by crt0: the JimOS core's state
 *                                    (core/gfx, hal, ui, os). Named for where it was until
 *                                    E63: in SDRAM, uncached, the core's traffic to it made
 *                                    the video underrun
 *   .bulk       SDRAM                0x00100000, 31 MB, not loaded: the big memory modules ask for (the
 *                                    tape's tracks, tape.md), cleared by memory DMA (bulk.c)
 *   .sdram      SDRAM                after it, not loaded (buffers)
 *   .persist    SDRAM                0x02400000, not loaded, never zeroed: what outlives an image
 *                                    run from RAM (E45): the frame buffer, the video's DMA
 *                                    descriptor, the hand-off record
 *   (staging)   SDRAM                0x02800000, 1 MB: an image received over USB (ramrun.c)
 *   .slow       SDRAM                0x02C10000 to 64 MB, ~20 MB, not loaded (ADR 0009): the slow arena
 *   .ramrun_text SDRAM               loaded at 0x02C01000, run at 0x02C08000: the loader that
 *                                    replaces L1 with a received image, so it must not live in L1
 *                                    itself; copied to where it runs first, which no image loads
 *                                    into (E63: SOUND2's loader, run where it was loaded, overwrote
 *                                    itself with a changed loader and hung)
 *
 * The loader (TE-BOOT, or op1emu's host loader) puts the sections in place
 * by DMA; nothing ever writes L1 instruction memory with core stores
 * (docs/hardware/l1-memory.md). 0x02000000 is where the stock firmware keeps
 * its frame buffers, so TE-BOOT has the SDRAM there set up.
 */
ENTRY(start)

MEMORY
{
    l1_code    (rx)  : ORIGIN = 0xFFA00000, LENGTH = 48K
    sdram_code (rx)  : ORIGIN = 0x00040000, LENGTH = 768K
    l1_data_a  (rw)  : ORIGIN = 0xFF800000, LENGTH = 16K
    l1_data_a2 (rw)  : ORIGIN = 0xFF804000, LENGTH = 16K
    l1_data_b  (rw)  : ORIGIN = 0xFF900000, LENGTH = 16K
    l1_data_b2 (rw)  : ORIGIN = 0xFF904000, LENGTH = 16K
    scratch    (rw)  : ORIGIN = 0xFFB00000, LENGTH = 4K
    bulk       (rw)  : ORIGIN = 0x00100000, LENGTH = 31M
    sdram      (rw)  : ORIGIN = 0x02000000, LENGTH = 4M
    persist    (rw)  : ORIGIN = 0x02400000, LENGTH = 4M
    ramrun_ld  (rx)  : ORIGIN = 0x02C01000, LENGTH = 28K
    ramrun_run (rx)  : ORIGIN = 0x02C08000, LENGTH = 32K
    slow       (rw)  : ORIGIN = 0x02C10000, LENGTH = 0x013F0000 /* to 64 MB (ADR 0009: EBIU_SDBCTL 0x25) */
}

SECTIONS
{
    /* E95: code off the audio path, in SDRAM through the instruction cache: the shell, the UI kit and drawing, the
     * drivers polled from the main loop, and anything any module marks cold (JIM_COLD: .text.unlikely). Not here:
     * the audio path (the audio interrupt, the core's audio.c, the default engines' processing, the DSP library, libgcc;
     * optional modules are here since E109),
     * the crash report, the restart, the cache's own code and the RAM run (they turn the cache off), and the clocks:
     * anomaly 05000475, the PLL changed by code in external memory can lock the part up (clocks.c stays in L1). */
    .text_sdram : {
        ___text_sdram_start = .;
        *(.text.unlikely .text.unlikely.*)
        *libjim_os.a:os.c.obj(.text .text.*)
        *libjim_os.a:safe_finder.c.obj(.text .text.*)
        *libjim_os.a:voice_page.c.obj(.text .text.*)
        *libjim_os.a:storage_page.c.obj(.text .text.*)
        *libjim_os.a:sound.c.obj(.text .text.*)
        *libjim_os.a:browser.c.obj(.text .text.*)
        *libjim_os.a:store.c.obj(.text .text.*)
        *libjim_ui.a:*(.text .text.*)
        *libjim_gfx.a:*(.text .text.*)
        *libjim_hal.a:*(.text .text.*)
        *libjim_scenarios.a:*(.text .text.*)
        *libjim_dsp.a:fft.c.obj(.text .text.*)
        /* E109: optional modules' code, the audio path included, runs from here through the instruction cache at no
         * measurable cost (the EQ 140 per mille from L1 and from SDRAM; sub too, help drawing meanwhile). L1 keeps the
         * core's audio path; every module's code is here, the defaults' too (the owner, 2026-12-05: no module placed by
         * name, docs/memory.md). Each new module joins this list. */
        *libjim_engine_sub.a:*(.text .text.*)
        *libjim_engine_tape.a:*(.text .text.*)
        *libjim_engine_eq.a:*(.text .text.*)
        *libjim_engine_drive.a:*(.text .text.*)
        *libjim_engine_drumsynth.a:*(.text .text.*)
        *libjim_engine_sine.a:*(.text .text.*)
        *libjim_engine_sampler.a:*(.text .text.*)
        *libjim_engine_drumsampler.a:*(.text .text.*)
        *libjim_engine_library.a:*(.text .text.*)
        *libjim_engine_endless.a:*(.text .text.*)
        *libjim_engine_arp.a:*(.text .text.*)
        *libjim_engine_metronome.a:*(.text .text.*)
        *libjim_engine_mixer.a:*(.text .text.*)
        *libjim_engine_recorder.a:*(.text .text.*)
        *libjim_engine_delay.a:*(.text .text.*)
        *libjim_engine_reverb.a:*(.text .text.*)
        *libjim_engine_lfo.a:*(.text .text.*)
        *libjim_dsp.a:sample.c.obj(.text .text.*)
        *libjim_dsp.a:groove.c.obj(.text .text.*) /* ADR 0014: a note's groove, read once a note (not a sample) */
        *os_main.c.obj(.text .text.*)
        *nand_read.c.obj(.text .text.*) /* ADR 0011: the NAND and the storage, main loop only */
        *nand_write.c.obj(.text .text.*)
        *yaffs_format.c.obj(.text .text.*)
        *yaffs_fs.c.obj(.text .text.*)
        *store_nand.c.obj(.text .text.*)
        *store_usb.c.obj(.text .text.*) /* the files over USB */
        *hal_op1.c.obj(.text .text.*)
        *keys.c.obj(.text .text.*)
        *keys_decode.c.obj(.text .text.*)
        *keys_scan.c.obj(.text .text.*)
        *gauge.c.obj(.text .text.*)
        *rtc.c.obj(.text .text.*)
        *accel.c.obj(.text .text.*)
        *volume.c.obj(.text .text.*)
        *leds.c.obj(.text .text.*)
        *bulk.c.obj(.text .text.*)
        *panel.c.obj(.text .text.*)
        *twi.c.obj(.text .text.*)
        *usb.c.obj(.text .text.*)
        *codec.c.obj(.text .text.*)
        *op1_display.c.obj(.text .text.*)
        *screen_text.c.obj(.text .text.*)
        . = ALIGN(32);
        ___text_sdram_end = .;
    } > sdram_code
    ASSERT(___text_sdram_end <= 0x00100000, "E95: .text_sdram must end below .bulk (and within a CALL's reach of L1)")
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    } > l1_code
    /* E99: L1 data is nearly full, so read-only data read off the audio path goes to SDRAM with .sdram_rodata: that
     * of the code in .text_sdram (its strings: log lines, labels), and tables read only when something moves (the
     * EQ's coefficients). Not the FFT's twiddles: an FFT reads them
     * in bursts, and in SDRAM that shifted the picture (E101). Not the font (libjim_gfx): drawing reads it all the time. */
    .rodata : {
        *(EXCLUDE_FILE(*libjim_os.a:os.c.obj *libjim_os.a:safe_finder.c.obj *libjim_os.a:voice_page.c.obj *libjim_os.a:storage_page.c.obj *libjim_os.a:sound.c.obj *libjim_os.a:browser.c.obj *libjim_os.a:store.c.obj *libjim_os.a:audio.c.obj *libjim_ui.a:* *libjim_hal.a:* *libjim_scenarios.a:* *os_main.c.obj *hal_op1.c.obj *keys.c.obj *keys_decode.c.obj *keys_scan.c.obj *gauge.c.obj *rtc.c.obj *accel.c.obj *volume.c.obj *leds.c.obj *bulk.c.obj *panel.c.obj *twi.c.obj *usb.c.obj *codec.c.obj *op1_display.c.obj *screen_text.c.obj *coefs.c.obj *libjim_dsp.a:groove.c.obj *libjim_engine_sub.a:* *libjim_engine_eq.a:* *libjim_engine_drive.a:* *libjim_engine_drumsynth.a:* *libjim_engine_sine.a:* *libjim_engine_sampler.a:* *libjim_engine_drumsampler.a:* *libjim_engine_library.a:* *libjim_engine_endless.a:* *libjim_engine_arp.a:* *libjim_engine_metronome.a:* *libjim_engine_mixer.a:* *libjim_engine_recorder.a:* *libjim_engine_delay.a:* *libjim_engine_reverb.a:* *libjim_engine_lfo.a:* *libjim_engine_tape.a:* ) .rodata
          EXCLUDE_FILE(*libjim_os.a:os.c.obj *libjim_os.a:safe_finder.c.obj *libjim_os.a:voice_page.c.obj *libjim_os.a:storage_page.c.obj *libjim_os.a:sound.c.obj *libjim_os.a:browser.c.obj *libjim_os.a:store.c.obj *libjim_os.a:audio.c.obj *libjim_ui.a:* *libjim_hal.a:* *libjim_scenarios.a:* *os_main.c.obj *hal_op1.c.obj *keys.c.obj *keys_decode.c.obj *keys_scan.c.obj *gauge.c.obj *rtc.c.obj *accel.c.obj *volume.c.obj *leds.c.obj *bulk.c.obj *panel.c.obj *twi.c.obj *usb.c.obj *codec.c.obj *op1_display.c.obj *screen_text.c.obj *coefs.c.obj *libjim_dsp.a:groove.c.obj *libjim_engine_sub.a:* *libjim_engine_eq.a:* *libjim_engine_drive.a:* *libjim_engine_drumsynth.a:* *libjim_engine_sine.a:* *libjim_engine_sampler.a:* *libjim_engine_drumsampler.a:* *libjim_engine_library.a:* *libjim_engine_endless.a:* *libjim_engine_arp.a:* *libjim_engine_metronome.a:* *libjim_engine_mixer.a:* *libjim_engine_recorder.a:* *libjim_engine_delay.a:* *libjim_engine_reverb.a:* *libjim_engine_lfo.a:* *libjim_engine_tape.a:* ) .rodata.*)
    } > l1_data_b
    /* L1 data bank B's free space, not loaded or zeroed: buffers their owners fill (the audio ring, E48). */
    .l1b (NOLOAD) : { *(.l1b .l1b.*) } > l1_data_b
    /* E88: bank B's second half, not loaded or zeroed: more buffers their owners fill. */
    .l1b_hi (NOLOAD) : { *(.l1b_hi .l1b_hi.*) } > l1_data_b2
    /* E99: the fast half of the slot graph's arena (ADR 0008), after the core's state in bank A's second half. */
    .l1a_hi (NOLOAD) : { *(.l1a_hi .l1a_hi.*) } > l1_data_a2
    .data : { *(.data .data.*) } > l1_data_a
    .bss (NOLOAD) : {
        __bss_start = .;
        *(EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:*) .bss
          EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:*) .bss.*
          EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:*) COMMON)
        *(.l1a_bss) /* the core's audio-path arrays that don't fit bank A2 (E99's .sdram_bss): zeroed with the rest */
        . = ALIGN(4);
        __bss_end = .;
    } > l1_data_a
    .sdram_bss (NOLOAD) : {
        . = ALIGN(4);
        __sdram_bss_start = .;
        *libjim_gfx.a:*(.bss .bss.* COMMON)
        *libjim_hal.a:*(.bss .bss.* COMMON)
        *libjim_ui.a:*(.bss .bss.* COMMON)
        *libjim_os.a:*(.bss .bss.* COMMON)
        . = ALIGN(4);
        __sdram_bss_end = .;
    } > l1_data_a2 /* E88: in bank A's second half, zeroed by crt0. E63: in L1 after all. In SDRAM the core's uncached traffic to it (the UI kit's 5.6 KB record of
                   * what is drawn, rewritten at every tile of every redraw) starved the video while keys were
                   * played: PPI underruns, the picture shifted (E40's cause again) */
    .sdram (NOLOAD) : { *(.sdram .sdram.*) } > sdram
    /* tape.md T1: the big memory modules ask for, not loaded; cleared by memory DMA (bulk.c) */
    .bulk (NOLOAD) : { *(.bulk .bulk.*) } > bulk
    /* ADR 0009: the slow arena (effects' and samplers' big memory), not loaded, above everything an image or the
     * RAM-run loader uses, to the 64 MB TE-BOOT sets the SDRAM controller up for */
    .slow (NOLOAD) : { *(.slow .slow.*) } > slow
    /* Read-only data used rarely, loaded into SDRAM (E59): the panel's start-up script, read once at power-on. */
    .sdram_rodata : {
        *(.sdram_rodata .sdram_rodata.*)
        *libjim_os.a:os.c.obj(.rodata .rodata.*)
        *libjim_os.a:voice_page.c.obj(.rodata .rodata.*) /* M5: the shell's pages and stores, main loop only */
        *libjim_os.a:storage_page.c.obj(.rodata .rodata.*)
        *libjim_os.a:sound.c.obj(.rodata .rodata.*)
        *libjim_os.a:browser.c.obj(.rodata .rodata.*)
        *libjim_os.a:store.c.obj(.rodata .rodata.*)
        *libjim_os.a:audio.c.obj(.rodata .rodata.*) /* its log lines and set-up tables; the audio path reads none */
        *libjim_os.a:safe_finder.c.obj(.rodata .rodata.*)
        /* M5: the optional modules' names, labels and tables, in SDRAM with their code (E109); L1 bank B is full */
        *libjim_engine_sub.a:*(.rodata .rodata.*) /* the owner, 2026-12-05: no module placed by name (docs/memory.md) */
        *libjim_engine_eq.a:*(.rodata .rodata.*)
        *libjim_engine_drive.a:*(.rodata .rodata.*)
        *libjim_engine_drumsynth.a:*(.rodata .rodata.*)
        *libjim_engine_sine.a:*(.rodata .rodata.*)
        *libjim_engine_sampler.a:*(.rodata .rodata.*)
        *libjim_engine_drumsampler.a:*(.rodata .rodata.*)
        *libjim_engine_library.a:*(.rodata .rodata.*)
        *libjim_engine_endless.a:*(.rodata .rodata.*)
        *libjim_engine_arp.a:*(.rodata .rodata.*)
        *libjim_engine_metronome.a:*(.rodata .rodata.*)
        *libjim_engine_mixer.a:*(.rodata .rodata.*)
        *libjim_engine_tape.a:*(.rodata .rodata.*) /* its screen's and help's (2026-12-04: the lanes, two banks' key
                                                    * help); its audio path reads none: its descriptor, as the mixer's */
        *libjim_engine_recorder.a:*(.rodata .rodata.*)
        *libjim_engine_delay.a:*(.rodata .rodata.*)
        *libjim_engine_reverb.a:*(.rodata .rodata.*)
        *libjim_engine_lfo.a:*(.rodata .rodata.*)
        *libjim_ui.a:*(.rodata .rodata.*)
        *libjim_hal.a:*(.rodata .rodata.*)
        *libjim_scenarios.a:*(.rodata .rodata.*)
        *os_main.c.obj(.rodata .rodata.*)
        *hal_op1.c.obj(.rodata .rodata.*)
        *keys.c.obj(.rodata .rodata.*)
        *keys_decode.c.obj(.rodata .rodata.*)
        *keys_scan.c.obj(.rodata .rodata.*)
        *gauge.c.obj(.rodata .rodata.*)
        *rtc.c.obj(.rodata .rodata.*)
        *accel.c.obj(.rodata .rodata.*)
        *volume.c.obj(.rodata .rodata.*)
        *leds.c.obj(.rodata .rodata.*)
        *bulk.c.obj(.rodata .rodata.*)
        *panel.c.obj(.rodata .rodata.*)
        *twi.c.obj(.rodata .rodata.*)
        *usb.c.obj(.rodata .rodata.*)
        *codec.c.obj(.rodata .rodata.*)
        *op1_display.c.obj(.rodata .rodata.*)
        *screen_text.c.obj(.rodata .rodata.*)
        *coefs.c.obj(.rodata .rodata.*)
        *libjim_dsp.a:groove.c.obj(.rodata .rodata.*) /* ADR 0014: the grooves' tables */
    } > sdram
    /* In a fixed order, so every image finds each at the same address (E45): the hand-off record, then the
     * frame buffer (a fixed size), then the video's DMA descriptor. */
    .persist (NOLOAD) : {
        KEEP(*(.persist.0record))
        KEEP(*(.persist.1frame))
        KEEP(*(.persist.2desc))
        KEEP(*(.persist.3log))
        /* E69: the crash record and `alive`, after the log so earlier addresses stay. First 32 bytes kept clear:
         * images before E69 (SOUND4) put their loader's `zero` word (ramrun.c) right after the log, and a RAM run
         * from them writes it. */
        . = ALIGN(32);
        . += 32;
        KEEP(*(.persist.4crash))
        KEEP(*(.persist.5stack))
        *(.persist .persist.*)
    } > persist
    /* Loaded at 0x02C01000, run from 0x02C08000 once copied there (ramrun.c, E63): the running loader's own
     * address is never a block of the image it loads, so a changed loader cannot overwrite itself mid-copy.
     * Images before E63 (SOUND2) run their loader from 0x02C00000: 0x02C01000 is clear of it. */
    .ramrun_text : {
        ___ramrun_text_start = .;
        *(.ramrun_text .ramrun_text.*)
        ___ramrun_text_end = .;
    } > ramrun_run AT> ramrun_ld
    ___ramrun_text_load = LOADADDR(.ramrun_text);
    __stack_top = ORIGIN(scratch) + LENGTH(scratch) - 16;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
