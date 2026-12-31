# GameCube calls XD makes outside graphics and sound

From the undefined names of the 517 compiled game files, and reading the callers. This layer supplies 156 names. "Wait" means the caller stands still until it is done.

## Memory and cache

`OSGetArenaLo/Hi`, `OSSetArenaLo/Hi`, `OSGetPhysicalMemSize`, `OSGetConsoleSimulatedMemSize`, `DCFlushRange`, `DCInvalidateRange`, `DCStoreRange`, `DCStoreRangeNoSync`, `PPCSync`, `LCEnable`, `LCStoreData`, `LCQueueLength`, `LCQueueWait`

- Callers: `main.cpp`, the heap code, 20 graphics and file sources for the flushes, `GSscratch.cpp` for the locked cache.
- The game takes the whole arena for its own heaps and expects 32-byte alignment at both ends.
- `GSscratch` tells its memory from others by the top bits of the address, so the locked cache must not sit near address 0.
- `LCStoreData` is a copy that must be complete after `LCQueueWait`.

## Threads and interrupts

`OSCreateThread`, `OSResumeThread`, `OSSuspendThread`, `OSYieldThread`, `OSGetCurrentThread`, `OSSetIdleFunction`, `OSDisableInterrupts`, `OSEnableInterrupts`, `OSRestoreInterrupts`, `PortGSthread_Create/Run/SwitchToScheduler/SetArg/Destroy`

- XD uses **no** OS messages and **no** OS mutexes. The layer has both, tested, for the sound library or a later need.
- Three OS threads: an idle thread, and two short ones at start-up with priority 16. The rest are the game's own coroutines, up to 0x2000 bytes of stack asked for each.
- Interrupts off is the game's only lock, taken in 17 files, and nested.

## Time and alarms

`OSGetTime`, `OSGetTick`, `OSTicksToCalendarTime`, `OSCreateAlarm`, `OSSetAlarm`

- Ticks are 40.5 MHz. The random seed, play time, save date and frame timing use them.
- Alarms are used by the GBA link only, and their callback runs with interrupts off.

## Screen timing

`VIInit`, `VIConfigure`, `VIFlush`, `VISetNextFrameBuffer`, `VISetBlack`, `VIWaitForRetrace`, `VIGetNextField`, `VIGetTvFormat`, `VIGetDTVStatus`, `VISetPreRetraceCallback`, `VISetPostRetraceCallback`

- The callbacks run once per field with interrupts off, before and after the registers change. The picture given last before `VIFlush` appears at the next field.
- `VIWaitForRetrace` waits.

## Disc

`DVDInit`, `DVDOpen`, `DVDClose`, `DVDConvertPathToEntrynum`, `DVDReadPrio`, `DVDReadAsyncPrio`, `DVDSeekAsyncPrio`, `DVDGetCommandBlockStatus`, `DVDGetDriveStatus`, `DVDGetCurrentDiskID`, `DVDSetAutoFatalMessaging`

- One caller, `GSdvd.cpp`. `DVDReadPrio` waits, the rest return at once.
- The callback starts the next read, so it must be able to call `DVDReadAsyncPrio`. Priority 2.
- Address, length and offset are multiples of 32, 32 and 4. The length is rounded up past the end of the file. The result is the byte count, −3 after a cancel.
- The first file opened is `gsfsys.toc`.

## Sound memory

`ARInit`, `ARGetDMAStatus`, `ARQInit`, `ARQPostRequest`, `ARQSetChunkSize`, `ARQGetChunkSize`

- File blocks are parked there too, so this is needed without sound. Chunk size 0x8000. The callback must not run inside `ARQPostRequest`.

## Controller

`PADInit`, `PADRead`, `PADReset`, `PADRecalibrate`, `PADSetAnalogMode`, `PADSetSamplingCallback`, `PADControlAllMotors`, `SISetSamplingRate`, `SIProbe`

- `PADRead` is called from the sampling callback, every 11 ms, twice per field. Rumble time is counted in those calls.
- Triggers reach the game as buttons and as values; it uses only the buttons.
- The 3DS has no rumble motor. The state is kept and nothing shakes.

## Memory card

`CARDInit`, `CARDProbeEx`, `CARDMountAsync`, `CARDCheckAsync`, `CARDFormatAsync`, `CARDUnmount`, `CARDCreateAsync`, `CARDFastOpen`, `CARDClose`, `CARDDeleteAsync`, `CARDReadAsync`, `CARDWriteAsync`, `CARDGetStatus`, `CARDSetStatusAsync`, `CARDGetAttributes`, `CARDSetAttributesAsync`, `CARDGetSerialNo`, `CARDFreeBlocks`, `CARDGetResultCode`, `CARDCancel`

- One caller, `memcard.cpp`. It starts one operation and asks `CARDGetResultCode` every frame.
- File `PokemonXD`, 0x56000 bytes, blocks of 0x2000. The card's serial number is stored in the save. A game being played is not saved over a file with another number.
- The callback given to `CARDMountAsync` means "card pulled out" and never fires here.

## Modules

`OSLinkFixed`, `OSUnlink`

- The modules' start code stores table addresses into the main program. The portable branches skip it, and without those stores the flag and move code read address 0. `os_rel.c` carries them out.

## Console

`OSReport`, `OSPanic`, `OSGetResetCode`, `OSGetResetButtonState`, `OSResetSystem`, `OSGetSoundMode`, `OSSetSoundMode`, `OSGetProgressiveMode`, `OSSetProgressiveMode`, `OSSetErrorHandler`, `DBIsDebuggerPresent`

- Soft reset restarts the program and must give the same reset code back.

## GBA link

`GBAInit`, `GBAGetStatus`, `GBARead`, `GBAWrite`, `GBAReset` and the `Async` forms: all answer "nothing connected".

## Portable branch hooks

19 `PortXD_...` names in `hooks/portxd_original.c`, `PortXD_GetDolTable`, `PortXD_GameAddress` and `PortXD_GameAddressOf` in `dvd/dol.c`, two size checks, and `__cntlzw`, `__fabs`, `stricmp`, `__float_nan`, `__float_min`, `__float_epsilon`.
