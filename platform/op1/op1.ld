/*
 * Memory layout for JimOS images on the OP-1's ADSP-BF524.
 *
 *   code        L1 instruction SRAM  0xFFA00000, 48 KB (32 KB and 16 KB, contiguous; the stock image uses all 48)
 *   (cache)     L1 instruction       0xFFA10000, 16 KB: the instruction cache (E95, op1_cache.h), for .text_sdram.
 *                                    Nothing is loaded there (TE-BOOT's INIT loads its own code there, as SRAM:
 *                                    the cache is off at every reset and before every hand-over)
 *   .text_sdram SDRAM                0x00040000, to 4 MB (E95, E414): code off the audio path, through the cache, then
 *                                    the module files' code (ADR 0018). Low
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
 *   .bulk       SDRAM                0x00400000, 24 MB, not loaded: the big memory modules ask for (the
 *                                    tape's tracks, tape.md), cleared by memory DMA (bulk.c)
 *   .sdram      SDRAM                with .sdram_bss, zeroed by crt0 (buffers; E188)
 *   .persist    SDRAM                0x02400000, not loaded, never zeroed: what outlives an image
 *                                    run from RAM (E45): the frame buffer, the video's DMA
 *                                    descriptor, the hand-off record
 *   (staging)   SDRAM                0x02800000, 1 MB: an image received over USB (ramrun.c)
 *   .disk       SDRAM                0x02900000, 3 MB, not loaded: disk mode's memory (disk_mode.c)
 *   .slow       SDRAM                0x02C10000 to 60 MB, ~16 MB, not loaded (ADR 0009): the slow arena; SDRAM's last
 *                                    4 MB (0x03C00000) is the isolation arena (ADR 0019)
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
    sdram_code (rx)  : ORIGIN = 0x00040000, LENGTH = 0x003C0000 /* E414: to 4 MB, the module files' code after the image's */
    l1_data_a  (rw)  : ORIGIN = 0xFF800000, LENGTH = 16K
    l1_data_a2 (rw)  : ORIGIN = 0xFF804000, LENGTH = 16K
    l1_data_b  (rw)  : ORIGIN = 0xFF900000, LENGTH = 16K
    l1_data_b2 (rw)  : ORIGIN = 0xFF904000, LENGTH = 16K
    scratch    (rw)  : ORIGIN = 0xFFB00000, LENGTH = 4K
    bulk       (rw)  : ORIGIN = 0x00400000, LENGTH = 24M /* E235: 0x01C00000-0x01FFFFFF is the isolation arena's */
    sdram      (rw)  : ORIGIN = 0x02000000, LENGTH = 4M
    persist    (rw)  : ORIGIN = 0x02400000, LENGTH = 4M
    ramrun_ld  (rx)  : ORIGIN = 0x02C01000, LENGTH = 28K
    ramrun_run (rx)  : ORIGIN = 0x02C08000, LENGTH = 32K
    disk       (rw)  : ORIGIN = 0x02900000, LENGTH = 3M /* disk mode's memory (disk_mode.c): after the staging's 1 MB */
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
        *libjim_os.a:voice_page.c.obj(.text .text.*)
        *libjim_os.a:storage_page.c.obj(.text .text.*)
        *libjim_os.a:sound.c.obj(.text .text.*)
        *libjim_os.a:browser.c.obj(.text .text.*)
        *libjim_os.a:albumname.c.obj(.text .text.*)
        *libjim_os.a:album.c.obj(.text .text.*) /* the album on the storage, main loop only */
        *libjim_os.a:store.c.obj(.text .text.*)
        *libjim_os.a:modules.c.obj(.text .text.*) /* ADR 0018: module files (checked, linked, loaded), main loop only */
        *libjim_os.a:modfile.c.obj(.text .text.*)
        *libjim_os.a:isolate.c.obj(.text .text.*) /* ADR 0019: an isolated module's calls, through the cache as its code */
        *libjim_os.a:log.c.obj(.text .text.*) /* ADR 0020: the log service; from process() rarely, only queued there */
        *libjim_os.a:services.c.obj(.text .text.*) /* ADR 0020: the other services' requests: rare, only queued */
        *libjim_os.a:song.c.obj(.text .text.*) /* E302: the song on the storage: the main loop's */
        *libjim_os.a:privilege.c.obj(.text .text.*)
        *libjim_op1_isolate_ops.a:*(.text .text.*)
        *libjim_ui.a:*(.text .text.*)
        *libjim_gfx.a:gfx.c.obj(.text .text.*) /* E170: not path.c and list.c: drawing's hot code runs from L1, the
                                                 * screen being the priority after audio (the owner); 1.2 ms of Gears' 27 */
        *libjim_hal.a:*(.text .text.*)
        *libjim_dsp.a:fft.c.obj(.text .text.*)
        /* E109: optional modules' code, the audio path included, runs from here through the instruction cache at no
         * measurable cost (the EQ 140 per mille from L1 and from SDRAM; sub too, help drawing meanwhile). L1 keeps the
         * core's audio path; every module's code is here, the defaults' too (the owner, 2026-12-05: no module placed by
         * name, docs/memory.md). Each new module joins this list. */
        *libjim_engine_*.a:*(.text .text.*) /* every module's code, those to come too: none lands in L1
                                              * by default (ADR 0013; docs/memory.md, "Where your code lands") */
        *libjim_dsp.a:sample.c.obj(.text .text.*)
        *libjim_dsp.a:groove.c.obj(.text .text.*) /* ADR 0014: a note's groove, read once a note (not a sample) */
        *os_main.c.obj(.text .text.*)
        *nand_read.c.obj(.text .text.*) /* ADR 0011: the NAND and the storage, main loop only */
        *nand_write.c.obj(.text .text.*)
        *yaffs_format.c.obj(.text .text.*)
        *yaffs_fs.c.obj(.text .text.*)
        *store_nand.c.obj(.text .text.*)
        *store_usb.c.obj(.text .text.*) /* the files over USB */
        *disk.c.obj(.text .text.*) /* disk mode (issue #53): main loop only */
        *disk_scsi.c.obj(.text .text.*)
        *disk_mode.c.obj(.text .text.*)
        *hal_op1.c.obj(.text .text.*)
        *keys.c.obj(.text .text.*)
        *keys_decode.c.obj(.text .text.*)
        *keys_scan.c.obj(.text .text.*)
        *gauge.c.obj(.text .text.*)
        *radio.c.obj(.text .text.*) /* E210: the FM receiver, main loop only */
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
        *isolate_test.c.obj(.text .text.*) /* E220: the isolation test's modules run from here, as a module file's do */
        . = ALIGN(32);
        ___text_sdram_end = .;
    } > sdram_code
    ___sdram_code_end = ORIGIN(sdram_code) + LENGTH(sdram_code); /* ADR 0018: module files' code from
                                                                   * ___text_sdram_end to here (os_main.c) */
    /* E414: module code to 4 MB, within a CALL's reach of L1 (24-bit PC-relative, +-16 MB: anything below 10 MB) and
     * all in the 4 MB page that holds the core's code, which is never lent to a module (E286) */
    ASSERT(___sdram_code_end <= 0x00400000 && ___sdram_code_end <= ORIGIN(bulk), "E414: module code must end at .bulk, by 4 MB")
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    } > l1_code
    /* E99: L1 data is nearly full, so read-only data read off the audio path goes to SDRAM with .sdram_rodata: that
     * of the code in .text_sdram (its strings: log lines, labels), and tables read only when something moves (the
     * EQ's coefficients). Not the FFT's twiddles: an FFT reads them
     * in bursts, and in SDRAM that shifted the picture (E101). Not the font (libjim_gfx): drawing reads it all the time. */
    .rodata : {
        *(EXCLUDE_FILE(*libjim_os.a:os.c.obj *libjim_os.a:voice_page.c.obj *libjim_os.a:storage_page.c.obj *libjim_os.a:sound.c.obj *libjim_os.a:browser.c.obj *libjim_os.a:albumname.c.obj *libjim_os.a:album.c.obj *libjim_os.a:store.c.obj *libjim_os.a:audio.c.obj *libjim_os.a:modules.c.obj *libjim_os.a:modfile.c.obj *libjim_ui.a:* *libjim_hal.a:* *os_main.c.obj *hal_op1.c.obj *keys.c.obj *keys_decode.c.obj *keys_scan.c.obj *gauge.c.obj *radio.c.obj *rtc.c.obj *accel.c.obj *volume.c.obj *leds.c.obj *bulk.c.obj *panel.c.obj *twi.c.obj *usb.c.obj *codec.c.obj *op1_display.c.obj *coefs.c.obj *libjim_engine_*.a:* *libjim_dsp.a:groove.c.obj *disk.c.obj *disk_scsi.c.obj *disk_mode.c.obj *isolate_test.c.obj *libjim_os.a:isolate.c.obj *libjim_os.a:log.c.obj *libjim_os.a:services.c.obj *libjim_os.a:song.c.obj *libjim_os.a:privilege.c.obj *libjim_os.a:live.c.obj *libjim_os.a:memory.c.obj *libjim_os.a:splash.c.obj *libjim_op1_isolate_ops.a:* ) .rodata
          EXCLUDE_FILE(*libjim_os.a:os.c.obj *libjim_os.a:voice_page.c.obj *libjim_os.a:storage_page.c.obj *libjim_os.a:sound.c.obj *libjim_os.a:browser.c.obj *libjim_os.a:albumname.c.obj *libjim_os.a:album.c.obj *libjim_os.a:store.c.obj *libjim_os.a:audio.c.obj *libjim_os.a:modules.c.obj *libjim_os.a:modfile.c.obj *libjim_ui.a:* *libjim_hal.a:* *os_main.c.obj *hal_op1.c.obj *keys.c.obj *keys_decode.c.obj *keys_scan.c.obj *gauge.c.obj *radio.c.obj *rtc.c.obj *accel.c.obj *volume.c.obj *leds.c.obj *bulk.c.obj *panel.c.obj *twi.c.obj *usb.c.obj *codec.c.obj *op1_display.c.obj *coefs.c.obj *libjim_engine_*.a:* *libjim_dsp.a:groove.c.obj *disk.c.obj *disk_scsi.c.obj *disk_mode.c.obj *isolate_test.c.obj *libjim_os.a:isolate.c.obj *libjim_os.a:log.c.obj *libjim_os.a:services.c.obj *libjim_os.a:song.c.obj *libjim_os.a:privilege.c.obj *libjim_os.a:live.c.obj *libjim_os.a:memory.c.obj *libjim_os.a:splash.c.obj *libjim_op1_isolate_ops.a:* ) .rodata.*)
    } > l1_data_b
    /* L1 data bank B's free space, not loaded or zeroed: buffers their owners fill (the audio ring, E48). */
    .l1b (NOLOAD) : { *(.l1b .l1b.*) } > l1_data_b
    /* E88: bank B's second half, not loaded or zeroed: more buffers their owners fill. */
    .l1b_hi (NOLOAD) : { *(.l1b_hi .l1b_hi.*) } > l1_data_b2
    /* E156: bank A's second half is the data cache (cache.c): nothing may be placed there. */
    .l1a_hi (NOLOAD) : { *(.l1a_hi .l1a_hi.*) } > l1_data_a2
    ASSERT(SIZEOF(.l1a_hi) == 0, "E156: L1 bank A's second half is the data cache: nothing goes in .l1a_hi")
    /* ADR 0019: the UI kit's and the path filler's initialised state (where their working state is: an isolated
     * draw's goes in its window) in SDRAM with .sdram_rodata, main loop only: L1 bank A is full */
    .data : { *(EXCLUDE_FILE(*libjim_ui.a:* *libjim_gfx.a:path.c.obj) .data
                EXCLUDE_FILE(*libjim_ui.a:* *libjim_gfx.a:path.c.obj) .data.*) } > l1_data_a
    .bss (NOLOAD) : {
        __bss_start = .;
        *(EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:* *libjim_engine_*.a:* *usb.c.obj *disk.c.obj *disk_scsi.c.obj *disk_mode.c.obj ) .bss
          EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:* *libjim_engine_*.a:* *usb.c.obj *disk.c.obj *disk_scsi.c.obj *disk_mode.c.obj ) .bss.*
          EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:* *libjim_engine_*.a:* *usb.c.obj *disk.c.obj *disk_scsi.c.obj *disk_mode.c.obj ) COMMON)
        *(.l1a_bss) /* the core's audio-path arrays that don't fit bank A2 (E99's .sdram_bss): zeroed with the rest */
        *libjim_os.a:audio.c.obj(.bss .bss.* COMMON) /* E156: the audio path's state (the graph, the queue, its
                                                       * buffers) in L1; the rest of the core's in cached SDRAM */
        . = ALIGN(4);
        __bss_end = .;
    } > l1_data_a
    /* tape.md T1: the big memory modules ask for, not loaded; cleared by memory DMA (bulk.c) */
    .bulk (NOLOAD) : { *(.bulk .bulk.*) } > bulk
    /* ADR 0009: the slow arena (effects' and samplers' big memory), not loaded, above everything an image or the
     * RAM-run loader uses, to the 64 MB TE-BOOT sets the SDRAM controller up for */
    /* E286: in name order: .slow.0store (the storage's index and queue), .slow.1pool (shared), .slow.2album (the
     * album's share, the last 6 MB: SDRAM's 4 MB page at 0x03800000 is whole inside it, the page lent to an isolated
     * recorder: os_main.c) */
    .slow (NOLOAD) : { *(.slow) *(SORT_BY_NAME(.slow.*)) ___slow_end = .; } > slow
    /* ADR 0019 (E221): SDRAM's last 4 MB is the isolation arena (isolate_ops.c, docs/memory.md): .slow stops below it. */
    ASSERT(___slow_end <= 0x03C00000, "op1.ld: .slow runs into the isolation arena (0x03C00000-0x03FFFFFF)")
    .disk (NOLOAD) : { *(.disk .disk.*) } > disk
    /* Read-only data used rarely, loaded into SDRAM (E59): the panel's start-up script, read once at power-on. */
    .sdram_rodata : {
        *(.sdram_rodata .sdram_rodata.*)
        *libjim_ui.a:*(.data .data.*) /* written: entry 1's page is the core's, write-back (cache.c) */
        *libjim_gfx.a:path.c.obj(.data .data.*)
        *libjim_os.a:os.c.obj(.rodata .rodata.*)
        *libjim_os.a:voice_page.c.obj(.rodata .rodata.*) /* M5: the shell's pages and stores, main loop only */
        *libjim_os.a:storage_page.c.obj(.rodata .rodata.*)
        *libjim_os.a:sound.c.obj(.rodata .rodata.*)
        *libjim_os.a:browser.c.obj(.rodata .rodata.*)
        *libjim_os.a:albumname.c.obj(.rodata .rodata.*) /* E360: the album's name entry, main loop only */
        *libjim_os.a:album.c.obj(.rodata .rodata.*) /* the album on the storage: its log lines, main loop only */
        *libjim_os.a:store.c.obj(.rodata .rodata.*)
        *libjim_os.a:audio.c.obj(.rodata .rodata.*) /* its log lines and set-up tables; the audio path reads none */
        *libjim_os.a:modules.c.obj(.rodata .rodata.*) /* ADR 0018: module files, main loop only */
        *libjim_os.a:modfile.c.obj(.rodata .rodata.*)
        *libjim_os.a:privilege.c.obj(.rodata .rodata.*)
        *libjim_os.a:live.c.obj(.rodata .rodata.*) /* issue #125: main loop only (the setup kept, its memory shares, the */
        *libjim_os.a:memory.c.obj(.rodata .rodata.*) /* start screen): bank B's room for the USB out's streams */
        *libjim_os.a:splash.c.obj(.rodata .rodata.*)
        *libjim_op1_isolate_ops.a:*(.rodata .rodata.*)
        /* M5: the optional modules' names, labels and tables, in SDRAM with their code (E109); L1 bank B is full */
        *libjim_engine_*.a:*(.rodata .rodata.*) /* every module's constants (the owner, 2026-12-05: no module
                                                  * placed by name; their screens' and help's strings too) */
        *libjim_ui.a:*(.rodata .rodata.*)
        *libjim_hal.a:*(.rodata .rodata.*)
        *os_main.c.obj(.rodata .rodata.*)
        *hal_op1.c.obj(.rodata .rodata.*)
        *keys.c.obj(.rodata .rodata.*)
        *keys_decode.c.obj(.rodata .rodata.*)
        *keys_scan.c.obj(.rodata .rodata.*)
        *gauge.c.obj(.rodata .rodata.*)
        *radio.c.obj(.rodata .rodata.*) /* E210: the FM receiver's commands and lines, main loop only (a test image) */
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
        *isolate_test.c.obj(.rodata .rodata.*) /* E220 */
        *libjim_os.a:isolate.c.obj(.rodata .rodata.*) /* E220: the stopped module's words, main loop only */
        *libjim_os.a:log.c.obj(.rodata .rodata.*) /* ADR 0020: the log service's lines, main loop only */
        *libjim_os.a:services.c.obj(.rodata .rodata.*) /* ADR 0020: the services' tables (a module reads one at a request) */
        *libjim_os.a:song.c.obj(.rodata .rodata.*)
        *coefs.c.obj(.rodata .rodata.*)
        *libjim_dsp.a:groove.c.obj(.rodata .rodata.*) /* ADR 0014: the grooves' tables */
        *disk.c.obj(.rodata .rodata.*) /* disk mode: main loop only */
        *disk_scsi.c.obj(.rodata .rodata.*)
        *disk_mode.c.obj(.rodata .rodata.*)
    } > sdram
    /* E188: the zeroed and unloaded sections after the loaded read-only data, so they end the segment and its zeros
     * aren't in the image (before, .sdram_rodata after them put .sdram_bss's zeros in the file: 100 KB of a screen
     * buffer took the image past the 1 MB a RAM run accepts) */
    .sdram_bss (NOLOAD) : {
        . = ALIGN(4);
        __sdram_bss_start = .;
        *libjim_gfx.a:*(.bss .bss.* COMMON)
        *libjim_hal.a:*(.bss .bss.* COMMON)
        *libjim_ui.a:*(.bss .bss.* COMMON)
        *libjim_os.a:*(.bss .bss.* COMMON)
        *libjim_engine_*.a:*(.bss .bss.* COMMON) /* E170: a module's own statics (drawing's, main loop): its state is
                                                   * the core's to place (ADR 0013), so none is on the audio path */
        *usb.c.obj(.bss .bss.* COMMON) /* polled from the main loop */
        *disk.c.obj(.bss .bss.* COMMON) /* disk mode: main loop only */
        *disk_scsi.c.obj(.bss .bss.* COMMON)
        *disk_mode.c.obj(.bss .bss.* COMMON)
        /* E188: .sdram's buffers zeroed with them: they were in the image as zeros until E188 put these sections after
         * .sdram_rodata, and some expect zeros (the display's `copied`, disk mode's and the store's state) */
        *(.sdram .sdram.*)
        . = ALIGN(4);
        __sdram_bss_end = .;
    } > sdram /* zeroed by crt0. E156: in SDRAM, cached (write-through), since bank A's second half became the data cache.
               * E63 put it in L1: uncached, the UI kit's 5.6 KB record of what is drawn, rewritten at every tile, starved
               * the video (E40's cause again); E103's DMA-first order and the cache answer that now (the bursttest) */
    .sdram_end (NOLOAD) : {
        . = ALIGN(32);
        ___sdram_used_end = .; /* E171: the write-back page's used part ends here (cache.c flushes it) */
    } > sdram
    ASSERT(___sdram_used_end <= 0x02400000, "E171: .sdram_bss, .sdram and .sdram_rodata must share the write-back page")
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
        . = ALIGN(32);
        KEEP(*(.persist.6frame)) /* E169: the second frame, after everything older images placed here */
        KEEP(*(.persist.7usb)) /* issue #125: USB audio's ring, uncached for its DMA; after everything older */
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
