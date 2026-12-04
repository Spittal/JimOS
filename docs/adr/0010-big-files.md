# ADR 0010: Big files, kept in the stock storage area only

**Status:** superseded by [ADR 0011](0011-jimos-owns-the-storage.md)
(2026-12-04): every file is a file on the NAND, big or small; the streaming
calls it introduced stay in `jim/hal.h`.

## The problem

The store is a RAM copy (6 MB on the unit) saved whole to the stock storage
area as `/jimos/store` (E126, E127). That holds presets and short samples. It
can't hold an album side (6 minutes of 16-bit stereo is 63 MB) or a long
sample. Those should live only in the stock area: written there as they are
made, read from there when needed, never all in RAM.

Two facts shape the design:
- **Writing and reading are slow.** About 4 ms a 2 KB page to write (a read back
  first, by the driver's guards; the program), and 3 ms to read (E120, E126). So
  a few hundred KB/s either way.
- **The main loop services the audio** (E116's stall net restarts the unit after
  2 s without it). So no storage call may run long: big transfers must go in
  steps.

## Proposal

1. **A file is big when it's written as one** (`jim_hal_store_write_begin`), not
   by its size. Big files go straight to the stock area (`/jimos/files/<path>`,
   TE's YAFFS2, JimOS's mark), outside the store's snapshot. Listing shows both
   kinds alike.
2. **Big writes go in steps** (`jim/hal.h`):
   - `jim_hal_store_write_begin(path, bytes)`, a handle or -1;
   - `jim_hal_store_write_part(handle, data, n)` from the main loop, a page or so
     a call, each returning at once;
   - `jim_hal_store_write_end(handle)`.

   Cut anywhere, the file is absent or whole (yaffs_write.c's header-first,
   header-last, E121), and a file replaced keeps its old copy until the new one
   is whole. The album writes its recording this way a chunk a pass after it
   stops. A new recording can't start until that's done: the recorder's memory
   is being read. The screen says "saving".
3. **Big reads go in pieces:** `jim_hal_store_read(path, offset, buf, max)`
   already takes an offset. Its contract gains "at most a few pages a call for a
   big file", and callers loop over passes.
4. **Modules: the sample library's `read` becomes step-wise** (ABI 6 amendment
   or ABI 7). Today `config.samples->read` fills a module's memory in one
   synchronous call. For a big sample the host would read it in the background
   into the module's memory and tell the module when it's there: a new event,
   `JIM_EVENT_SAMPLE_READY`, or `read` returning "pending" until done. Modules
   that only load short samples keep working.
5. **Speed later:** the controller's page-read DMA would be far faster than the
   core's loop, but its channel is the audio's (SPORT0, DMA 3), so that's an
   experiment of its own (`docs/plans/m7-full-hardware.md`).

## Questions for the owner

- Is "a new album recording waits while the last one saves" acceptable, as on a
  tape machine that has to rewind? Or should recording stream to storage as it
  records, which is harder and slower?
- For long samples: an ABI 6 amendment (the event) or wait for ABI 7?
