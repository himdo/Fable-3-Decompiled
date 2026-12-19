# Fable 3 — what to implement next (the game runs, the screen is black)

**Date:** 2026-12-09 · **Build:** `Debug\Win32\Fable3.exe` (post crash #17) ·
**Symptom:** no crash, the window stays up, the client area is black.

This supersedes the "still to implement" lists in
`Documents/RenderImplementationPlan.md` (several of its unchecked items have
since landed — see **Corrections** at the end). Every claim below is either
measured under `cdb` on the current build or read out of
`orig/Fable3.exe.i64`.

---

## 1. Measured state of a running game

Probed with `run_and_debug.bat cdb_probe2.txt cdb_probe2.log`
(breakpoints on `EnsureWorkerWindow`, `ResetGraphicsSurfaces`, `RunGameLoop`)
and `cdb_probe4.txt` (file-open logger).

| thing | value | meaning |
| --- | --- | --- |
| `g_hWndParent` | `0x00080d8a` | the worker window exists |
| `g_dword_1E2EEF8` | `0x0180e540` | a live `IDirect3D9` factory |
| `g_dword_1E2EEF4` | `0x0886bd40` | a live `IDirect3DDevice9` |
| `g_dword_1E2ED80` (caps / present params) | `{1280, 720, fmt 22, …, 3, 0x80d8a, 1, …, 0x80000000}` | a 1280×720 windowed device |
| `ResetGraphicsSurfaces` | hit from `RunFrontEnd+0x3e7` | the front end's step-7 graphics reset runs |
| `InitFrontendData` | hit from `RunFrontEnd+0x99c` | the front-end data step runs |
| `RunGameLoop` | hit on its own thread | the frame loop is alive |
| main thread | `PumpWorker → win32u!NtUserWaitMessage` | the message pump is healthy |
| threads | 15 at `ResetGraphicsSurfaces`, incl. `GameThread` | the engine is fully up |

So **the window, the D3D9 device, the present path and the frame loop are all
live.** The device dispatch is faithful to the original: `PresentFrame` →
`[vtable+0xAC]`, `BeginFrame` → `+0xA4`, `EndFrame` → `+0xA8`,
`SetDeviceViewport` → `+0xBC`, and `CreateD3D9DisplayObject` /
`CreateXloDeviceFromAdapter` use the same stock slots the original uses
(`0x18F21A0`: release `+8`, `GetAdapterCount` `+0x10`, `GetDeviceCaps`
`+0x38`; `0x18F04B0`: `CreateDeviceEx` `+0x50`, `CreateDevice` `+0x40`).
The 56-byte block passed to `CreateDevice` really is the caps block — the
original copies it back with `rep movsd` (`0x18F1D50`), which is what
`BuildXloDeviceFromRequest`'s `memcpy(g_dword_1E2ED80, caps, …)` reproduces.

**Black therefore means "nothing was drawn", not "nothing was presented".**

---

## 2. The three gaps

### Gap A — nothing is ever written into the back buffer

The only measured write to the surface is `ResetGraphicsSurfaces`
(`engine/gamemain_graphics.cpp`), which builds a 1×1 texture and clears the
surfaces with `rec = {0, fmt, 1, 1}` — a **near-black clear**. Everything that
would put pixels on top of it (the GUI/NUI draw chain, model and texture
submission) sits downstream of the stubs below. `XLiveRender` is a real
`xlive.dll` import but nothing is ever registered with it.

The graphics *state* layer is done: `BuildGraphicsEntityPool` fills 265
descriptor records and `SyncGraphicsEntities` commits them to the device
vtable slot 57 / `SetGraphicsProperty`. That is shader-and-state plumbing, not
geometry.

### Gap B — the content layer never resolves a single asset

Per run the process makes **seven** `CreateFileW` calls, six of them with a
readable path (logger on `CreateFileW`, `cdb_probe4.log`; the seventh prints a
non-path pointer):

```
streaming.bnk
dir.manifest
build_version.txt
data\art\videos\microsoft_logo.bik     <- not on disk
data\art\videos\lionhead_logo.bik      <- not on disk
particle_bank.bnk                      <- not on disk
```

(`Win32FileSystemOpen` had not been reached yet at the `InitFrontendData`
breakpoint, so these are the raw Win32 opens; the VFS wrapper's own opens come
after it.)

**No `.dat` archive is ever opened.** That is the whole story of the black
screen: the assets the front end wants live inside archives
(`art\gui\gui_models.bnk` is really `data\art\gui\gui_models.bnk.dat`,
`fable2_anims.bnk` is `fable2_anims.bnk.dat`, …), and the layer that maps a
requested name onto an archive is stubbed:

| function | original | size | state |
| --- | --- | --- | --- |
| `LookupBnk` | `sub_1806060` | 171 B | **stub** — a 7-byte stand-in that returns 0 |
| `FileSubsysVecGrow` | `sub_1803F80` | 175 B | **stub** — no-op |
| `VfsCollectionTreeInit` | `sub_180F350` | 116 B | partial — sentinel built, nothing ever inserted |
| `VfsCollectionVecInit` | `sub_180F3D0` | 116 B | partial — same |
| `CreateStreamingManager84` | `sub_18A9970` | 48 B | **done** — real 84-byte `CVirtualFileSystem` (ctor + vt[1] AddRef); `InitFrontendData` uses the page-sized `CreateStreamingManager` wrapper |
| `VirtualFileSystemReindexArchives` hash-merge tail | (inside `sub_18A9C60`) | 1313 B + 1712 B cluster | **done** — the whole routine is ported (`engine/gamemain_vfs.cpp`), including the name-index cluster (`VfsNameKeyReserve` 0x5B2750 / `VfsNameKeyEnsureRoom` 0x5B2F30 / `VfsNameKeyAppend` 0x5B2890 / `VfsNameKeyLowerBound` 0x5B42E0 / `VfsNameKeySlot` 0x5B29C0 / `VfsNameKeySort` 0x5B43B0 / `VfsNameKeyMerge` 0x5B4490 / `VfsEntryVectorSwap` 0x5B2940 / `VfsArchiveNameJoin` 0x5B20E0 …) |
| `CFileDataInputStream` member `sub_1893DA0` | `sub_1893DA0` | 262 B | **done** — `PumpStreamChunksToMemoryOutput` (`engine/gamemain_gui.cpp`), together with the CMemoryDataOutputStream append (`MemoryDataOutputStreamWrite` 0x1893710) and the whole `F3ChunkBuffer` family (`ChunkBufferAlloc` 0x464050 / `ChunkBufferInit` 0x4640F0 / `ChunkBufferFill` 0x4052D0 / `ChunkBufferOverflow` 0x405350 / `ChunkBufferMoveSpan` 0x5C77A0 / `ChunkBufferMoveSpanBack` 0x4F3100 / `ChunkBufferRebase` 0x5C74A0 / `ChunkBufferReserve` 0x5C74E0 / `ChunkBufferGrow` 0x5C7220) |
| bank header/lookup | `sub_626AA0` | 405 B | implemented as `BankCacheTreeInsertHinted` + the bank-cache tree cluster (`BankCacheTreeInsert` 0x626510 / `BankCacheTreeLocateOrInsert` 0x626910 / `BankCacheTreeIterNext` 0x61E430 / `BankCacheTreeIterPrev` 0x61E610 / `BankCacheTreeIterEq` 0x61E160 / `BankCacheTreeRotateLeft` 0x620380 / `BankCacheTreeRotateRight` 0x61DFC0) |

`ResolveDirManifest` (`sub_180A240`), `MemoryFileReadFromSource`
(`sub_18A9440`), `CreateFileSystemFromPath` (`sub_18AB910`),
`Win32FileSystemGetFileList` (`sub_18AB010`),
`VirtualFileSystemAddArchive` (`sub_18AA190`) and
`VirtualFileSystemReindexArchives` (`sub_18A9C60`) are all implemented — the
plumbing exists, the *resolution* does not.

### Gap C — the Lua engine bindings are all no-ops

The front-end UI is script-driven. `CLuaManagerImplRegisterWorld`,
`…RegisterGdb`, `…RegisterVector2`, `…RegisterPlatform` and the serialise
initialisers are implemented as *dispatchers over documented no-op leaves*
(`engine/luavm.cpp`), so no UI object is ever built. Largest Lua leaves:
`sub_627A30` (983 B — done, `FormatScriptObjectMemoryStats`), `sub_19C1690`
(452 B — done, `ResourceInfoMeshAcquire` + the resource-context /
CResourceInfoMesh cluster).

---

## 3. Remaining stub inventory

175 distinct `[remaining stub]` callees, **111,996 bytes** of original code,
rolled up by module:

| module | stub # | original bytes | note |
| --- | ---: | ---: | --- |
| `gamemain_filesys.cpp` | 9 | 464 | the Win32-device status-name fill `sub_18B17E0` (75,858 B) is **done** — the rest is the `BankFileSystemOpen` chain |
| `gamemain_gui.cpp` | 133 | 26,656 | the GUI / pause-debug / NUI manager chain — the real bulk |
| `luavm.cpp` | 7 | 1,790 | engine Lua bindings |
| `gamemain_package.cpp` | 4 | 1,766 | the package / XML deep chains |
| `gamemain_videopts.cpp` | 3 | 1,458 | `sub_776BF0` / `sub_776DE0` / `sub_75EE80`, 486 B each |
| `gamemain_banks.cpp` | 7 | 1,451 | bank header + stream members |
| `XLip.cpp` | 1 | 824 | `sub_17BFC20` |
| `gamemain_xml.cpp` | 2 | 633 | `sub_17E6660` (519 B) + one more |
| `gamethread.cpp` | 2 | 581 | |
| `gamemain_audio.cpp` | 4 | 262 | |
| `gamemain_videos.cpp` | 1 | 249 | |
| `netinit.cpp` | 1 | 4 | |

Largest individual leaves (excluding the 75 KB string table):

```
BankFileSystemOpen (sub_1805950)   1800   gamemain_filesys.cpp   <- the LookupBnk chain (sub_1804D50's 1655 B is its own leaf)
sub_B83380    1599   gamemain_gui.cpp
sub_EECE70    1251   gamemain_package.cpp   <- the deep parse validator
sub_84AD90    1085   gamemain_gui.cpp -- implemented as GuiPauseSubBlockRelease
sub_627A30     983   luavm.cpp
sub_17BFC20    824   XLip.cpp
sub_6B6670     764   gamemain_gui.cpp -- implemented as CGuiSubObjectTeardown (+ its release cluster)
sub_76DEF0     856   gamemain_package.cpp   <- list erase-range helper
sub_72C5F0     647   gamemain_gui.cpp -- implemented as SyncBankStringCollection (+ its deep cluster)
sub_D2FCC0     631   gamemain_gui.cpp
sub_BB38D0     614   gamemain_gui.cpp -- implemented as GuiMapTreeInsert (+ the GuiMapFindOrInsert insert cluster)
sub_455170     579   gamemain_gui.cpp -- implemented as OptionMapTreeInsert (+ the OptionMapFindOrInsert get-or-insert cluster)
(sub_10D6160, 525 B, gamemain_gui.cpp -- implemented as GuiPersistentTargetSpriteUpdate.)
sub_17E6660    519   gamemain_xml.cpp
sub_D30170     510   gamemain_gui.cpp -- implemented as ManagerTickA (+ the MenuIndexSelectElement / MenuIndexDefaultSelected / SuggestionFlagBlockBuildA record cluster)
sub_776BF0/DE0/75EE80  486 each  gamemain_videopts.cpp
(sub_190F9D0, 460 B, gamemain_gui.cpp — implemented as WideLoadElementFactory.)
sub_626AA0     405   gamemain_banks.cpp -- implemented as BankCacheTreeInsertHinted (+ the tree cluster)
(sub_19C1690, 452 B, luavm.cpp — implemented as ResourceInfoMeshAcquire.)
```

---

## 4. Suggested order

### Step 0 — a 10-minute diagnostic (do this first)

`ResetGraphicsSurfaces` clears with `rec = {0, fmt, 1, 1}`. Temporarily set the
clear colour to something unmistakable (e.g. `rec[2] = 0xFF00FF00`) and run
`run_and_debug.bat`:

* the client area turns that colour → the **present path is proven alive** and
  100 % of the black screen is content (Gap B/C);
* it stays black → the device/present dispatch is wrong and that is the first
  thing to fix, before any content work.

Worth recording the answer here either way; it decides where the next hour goes.

### Step 1 — make one asset resolve end to end (~630 B, 5 functions)

The shortest path from "black" to "a resolved bank":

1. `LookupBnk` (`sub_1806060`, 171 B) — the bank-name lookup behind the
   `levels.bnk` / `streaming.bnk` rdata wide string; the reconstruction has a
   7-byte stand-in that returns 0.
2. `FileSubsysVecGrow` (`sub_1803F80`, 175 B) — grow the dir-handle vector and
   append the handle.
3. `VfsCollectionTreeInit` / `VfsCollectionVecInit` (`sub_180F350` /
   `sub_180F3D0`, 116 B each) — finish the collection containers so archives
   can actually be inserted.
4. ~~`CreateStreamingManager` (`sub_18A9970`, 48 B) — the real 84-byte
   `CVirtualFileSystem` instead of a zeroed block.~~ **Done** —
   `CreateStreamingManager84` (`engine/gamemain_filesys.cpp`) runs the real
   `VirtualFileSystemCtor` over the 0x54 allocation + the vt[1] AddRef; the
   `InitFrontendData` path takes the page-sized `CreateStreamingManager`
   wrapper instead (0x300 allocation so the original's `manager+0x161` flag
   write stays in the block).
5. ~~The `VirtualFileSystemReindexArchives` hash-merge tail — unblocked now that
   `Win32FileSystemGetFileList` (`sub_18AB010`) is real.~~ **Done** —
   `VirtualFileSystemReindexArchives` (`engine/gamemain_vfs.cpp`) is fully
   ported: the name join + `GetWideStringHash` per record, the sorted-index
   lower bound with the flags-priority overwrite rule, and the
   sort + reserve + merge + swap tail over the 8-byte {hash, key} name index.
   Covered by the `NameIndexProbe` in `test_engine.cpp`.

Success criterion: `CreateFileW` opens an `art\gui\gui_models.bnk.dat` (or any
`.dat`) during a run, and `VirtualFileSystemAddArchive` (`sub_18AA190`, already
implemented) gets a non-null archive.

### Step 2 — the package / XML chain (~2.9 KB, 4 functions)

`sub_EECE70` (1,251 B, the deep parse validator), `sub_76DEF0` (856 B, the list
erase-range helper), `sub_76E8A0` (216 B, `PackageEntryAdvance`),
`sub_EEC9F0` (111 B, the deep sub-object dtor), plus `sub_17E6660` (519 B, XML).
These are what turn an opened `.dat`/`.xml` into structured content.

### Step 3 — the Lua engine bindings (~2.2 KB, 8 leaves)

Enough of `sub_627A30` / `sub_19C1690` (both now implemented) and the
registration-target no-ops to build one real UI object. This is what gives the front end something to draw.

### Step 4 — the GUI manager chain (26.7 KB, 133 leaves)

The long tail. Start from the leaves with the most call sites
(`sub_7D5650`, 3 sites; `sub_145E6A0`, 3 sites) rather
than the largest, since several of them gate whole frame steps.

### Deliberately last

`sub_18B17E0` (75,858 B) — the Win32-device status-name fill. It was 68 % of all
remaining stub bytes but only produces status/error strings. **Done:** it is now
`Win32DeviceFillStatusNames` (a 1204-entry table loop replacing the original's
fully unrolled body), driven by the newly implemented name-map
`NameMapTreeFindOrInsert` (sub_5AA1A0) + `NameMapTreeHintSearch` (sub_5AAB20).

---

## 5. Data gaps (independent of code)

| missing | asked for by |
| --- | --- |
| `data\art\videos\microsoft_logo.bik` | `RunFrontEnd`'s video open |
| `data\art\videos\lionhead_logo.bik` | `RunFrontEnd`'s video open |
| `particle_bank.bnk` | `MountPermanentBanks` |

`data\art\videos\` contains only `shipwreck.bik`, and `particle_bank.bnk`
exists nowhere under `Debug\Win32`. So even a perfect archive layer leaves the
two logo movies and the particle bank unopenable — expect the front end to skip
them, not to hang.

The rest of the data is present and large: `data` holds 111 `.bnk`, 413 `.dat`,
19 `.bik`, `dir.manifest` (530 lines) and `startup.vfsconfig`, including
`data\art\gui\gui_models.bnk.dat`, `data\art\gui\gui_textures.bnk.dat`,
`data\levels.bnk.dat` (2.0 GB) and `data\streaming.bnk.dat` (1.9 GB).

Note also that `run_and_debug.bat` does `pushd %~dp0`, so the CWD is the
`Fable 3` folder, not `Debug\Win32` — the six logged opens are all *relative*
names, so confirm the root-path resolution before blaming the archive layer for
a miss.

---

## 6. Corrections to `RenderImplementationPlan.md`

Verified against the current source; these listed items are **done**:

| plan item | now |
| --- | --- |
| `sub_18AB010` (Group 3, "absent") | implemented as `Win32FileSystemGetFileList` |
| `sub_84A090` (Group 5) | implemented as `PauseDebugSubUpdate` |
| `sub_72AD70` (Group 5) | implemented (`OutIteratorAdvance` / `CursorTreeInsertHinted`) |
| `sub_91A200` (Group 5) | implemented as `IsCutsceneInEffect` |
| `sub_DA8DB0` (Group 5) | implemented as `CornerBoxUpdate` |
| `sub_7536B0` (Group 5) | implemented as `NetSaveGameBusyRelease` |
| `sub_BBD4D0` (Group 5) | implemented as `PausePairCurrentEntryId` |
| `sub_673BD0` (Group 5) | implemented as `CoreNetSaveGame` |

`nullsub_3628` (Group 5) has since been implemented as `GuiSlot28FrameNoop` --
the byte-identical empty per-frame step of the CGUI +0x28 sub-object, run from
`CGuiFrameUpdate`'s shared tail (`FrameUpdateTail`).

Still open from that document: the Group 2 archive items listed in Gap B and the
Group 6 package items in Step 2.

Also new since that document: `CreateFileSystemWrapper` /
`Win32FileSystemCtor` / `GetWin32DeviceSlot` / `GetRequestManagerSlot` are all
real (Group 1 complete), and crashes #13–#17 in `FoundCrashes.md` are fixed.

---

## 7. Reproducing the measurements

```bat
:: runtime state (window / D3D9 device / ResetGraphicsSurfaces / RunGameLoop)
run_and_debug.bat cdb_probe2.txt cdb_probe2.log

:: the six files a run opens, with counts
run_and_debug.bat cdb_probe4.txt cdb_probe4.log

:: crash hunt / clean pass
run_and_debug.bat cdb_cmds53.txt cdb_session53.log
```

`cdb` gotchas worth keeping: `L14` on a `d` command is **hex** (0x14 = 20
words), and `SetNetManager`'s first stack slot is *not* the object — the
`CNetManager` travels in `EDI` and is published as `[SEHblock+8]`.