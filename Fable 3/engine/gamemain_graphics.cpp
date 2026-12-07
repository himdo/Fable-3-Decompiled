// =============================================================
//  Fable 3 (Fable3.exe) - frontend run module (RunFrontEnd, 0x61CB70)
//
//  This file is part of the gamemain.cpp split: each file owns one
//  functional area (see engine/gamemain.h for the public API).
// =============================================================


#include <stdio.h>
#include "gamemain.h"
#include "gamemain_internal.h"
#include "luavm.h"
#include "xlip.h"
#include "banktree.h"
#include "namemap.h"
#include "subnode.h"
#include "common/common.h"
#include "engine/engine.h"
#include "gameengine.h"
#include "gamethread.h"
#include "manager.h"
#include "netinit.h"
#include "save/save.h"
#include "worker.h"
#include "xlive.h"
#include <windows.h>
#include <objbase.h>
#include <process.h>
#include <wchar.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <setjmp.h>
#include <wctype.h>
#include <mbstring.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <intrin.h>
#include <time.h>
#include <direct.h>
#include <stdexcept>
#include <d3d9.h>


// 0x1D9B040: surface param passed to device vtable[25].
static DWORD g_dword_1D9B040  = 0;

// 0x1DB12F8 / 0x1DB1314: global 32-byte CSurface records {vtable, surface,
// type, fmtInfo[4]} used as surface-wrapper source slots.
static DWORD g_off_1DB12F8[8] = {0};

static DWORD g_off_1DB1314[8] = {0};

// 0x1DB1318: the device-acquired frontend surface (device vtable[25]).
static void *g_dword_1DB1318  = 0;

// 0x1DB1334: the frontend CSurface created from a texture source-descriptor
// table row (CreateCsurface, device vtable[3]); released on re-create.
static void *g_dword_1DB1334  = 0;

// 0x1E2EF10 / 0x1E2EF60: 0x40-byte surface state blocks zeroed on reset.
static DWORD g_dword_1E2EF10[16] = {0};

static DWORD g_dword_1E2EF60[16] = {0};

// 0x1E2EF50 / 0x1E2EF58: two qwords between the two state blocks.
static DWORD g_qword_1E2EF50[2]  = {0, 0};


// --- Frontend graphics-entity subsystem globals (ResetGraphicsEntities) ---
// 0x2120420: base of the frontend graphics-entity pool; the first 0x1DF8
// bytes are the entity-pool region (zeroed on reset, then re-initialised by
// the pool builder BuildGraphicsEntityPool).  RegisterGraphicsEntities
// (0x18D04D0) additionally reads 28-byte descriptor records at pool offsets
// up to ~0x3608 (the second-loop table bases 0x2120A08..0x2121DB8 plus the
// high offsets 0x1C24..0x1C58); that tail sits past the 0x1DF8 memset region
// and stays zero (BSS) between resets, so the buffer is sized to cover it.
// Modelled as one static at the original high VA (the memset target).
static DWORD g_dword_2120420[0x3800/4] = {0};

// 0x2073938: count of dirty resource registrations (reset to 0 on reset).
static DWORD g_dword_2073938 = 0;

// 0x2063134: count of entities in the pool (reset to 0 on reset).
static DWORD g_dword_2063134 = 0;

// 0x2073134: the entity index list - 266 DWORD slots, each a pointer into
// the entity pool.  Slot 0 is unused (zero).  BuildGraphicsEntityPool
// (0x18CFA70) fills slots 1..265 (265 entries) and sets g_dword_2063134.
// (In the binary the list is accessed through three overlapping views:
// dword_2073134 / dword_2073138 / dword_207313C.)
static void *g_dword_2073134[266] = {0};

static F3GraphicsEntityObj g_objPool[256];

// 0x2073940: the dirty-registration pointer list appended by
// RegisterGraphicsEntities; its length is g_dword_2073938 (224 slots max, one
// per descriptor, so 256 is a safe bound).
static DWORD g_dword_2073940[256] = {0};

// 0x211C402: graphics-entity subsystem state byte (set to 3 on reset).
static BYTE  g_byte_211C402  = 0;

// 0x2075F54: the device object the entities are synced to (vtable-backed).
static void *g_dword_2075F54 = 0;

// 0x2075F4D: entity-sync flag (cleared on reset).
static BYTE  g_byte_2075F4D  = 0;

// 0x1DB4B58: the type-1 graphics-entity value table (indexed by the
// descriptor's +0x14 id; a slot whose value changes notifies the device via
// vtable[57], offset 0xE4).  Sized past the largest id (195) the pool builder
// writes.
static DWORD g_dword_1DB4B58[0x200] = {0};

// 0x1DB4F58: the type-2 graphics-entity value table (indexed 16*slot + code;
// a changed slot notifies the device via vtable[69], offset 0x114).  Sized
// past the largest reachable index (16*260 + 11) the pool builder writes.
static DWORD g_dword_1DB4F58[0x1400] = {0};


// The remaining graphics-surface subsystem callees (unimplemented in this
// build; their real bodies live at the original addresses) are stubbed to
// no-ops / trivial returns: the index-wrap (sub_1A046D0) has no visible
// effect (the 2x1x1x1 surface create, CreateCsurface 0x1A042B0, is
// implemented below).  The surface clear
// (ClearCsurface, 0x18D2940), RefreshCsurfaceSlot (0x18D36C0) and its
// format helper QueryCsurfaceFormat (0x5A2EF0) are implemented below: the
// wrap refreshes the
// record (vtable, surface, type 3, the 5-word format block) but leaves the
// wrapped surface null pre-device (the resource is uncreated), so the format
// block stays 0.
// 0x207393C: index of the next state descriptor to write (the pending
// batch's current length).  0x2075F58: the record global the pending
// batch belongs to.
static DWORD g_stateDescCount = 0;

static void *g_stateDescOwner = 0;

static F3StateDescriptor g_stateDescTable[128] = {{0}};


// --- rdata class tables (the original reads these at their high VAs) ---
// 0x1D9ACD8: descriptor code1 per size class a1.
static const BYTE  g_byte_1D9ACD8[] = { 0x00, 0x04, 0x01, 0x08, 0x02, 0x0C, 0x03 };

// 0x1D9ACDC: value delta per size class a1, added to a4 when the record's
// field slot is written.
static const DWORD g_dword_1D9ACDC[] = { 0x04, 0x01, 0x08, 0x02, 0x0C, 0x03, 0x10 };

// 0x1D9AD60: descriptor code3 per format class a5.
static const BYTE  g_byte_1D9AD60[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 0xA, 0xB, 0xC, 0xD };


// ============================================================
//  AddStateRegistration  (0x18CDB70 - 0x18CDC3C)  -- append one field
//  descriptor to the pending state-registration batch.
//  [NOT byte-identical] the original is a register-parameter hybrid
//  (a1 in EDI, a2 in ESI, four stack args, retn 0x10) with a security
//  cookie, and refs the high-VA globals descriptor table word_2074140,
//  count dword_207393C, owner pointer dword_2075F58, and the class tables
//  byte_1D9ACBC / byte_1D9ACD8 / byte_1D9AD60 / dword_1D9ACDC.
//
//  int AddStateRegistration(int a1, DWORD *a2, int a3, int a4, int a5, int a6)
//
//  The device keeps a table of "state field" descriptors that bind global
//  state records to device state.  A2 is the address of a 36-byte state
//  record ({state object, field cursor, ...}); the record's state object is
//  the pending registration's owner.  Behavior:
//    1. If the record's state object (record+0) is nonzero, flush the
//       previous owner first: obj->vt[4](obj, table, &count) with count
//       pre-loaded with the table capacity 0x80 (128), set the descriptor
//       count to count-1, obj->vt[2](obj), then clear record+0.
//    2. Append one descriptor at index dword_207393C: {a3, a4,
//       g_byte_1D9ACD8[a1], 0 (byte_1D9ACBC), g_byte_1D9AD60[a5], a6}.
//    3. Write the record's field slot record[a3+1] = a4 +
//       g_dword_1D9ACDC[a1] (a running registration cursor when a3 == 0),
//       set the owner pointer dword_2075F58 = a2, and increment the
//       count, which is returned.
//
//  ~33 call sites (AddStateRegistration is the batch's field-adder; the
//  state object's vt[4]/vt[2] slots are called with the object as the first
//  stack argument, matching this codebase's device-method convention).
// ============================================================
static int AddStateRegistration(int a1, DWORD *a2, int a3, int a4, int a5, int a6)
{
    void *obj = (void *)a2[0];
    if (obj != 0)
    {
        int count = 0x80;
        ((void (STDMETHODCALLTYPE *)(void *, F3StateDescriptor *, int *))(*(void ***)obj)[4])
            (obj, g_stateDescTable, &count);
        obj = (void *)a2[0];          // the original re-reads it after vt[4]
        g_stateDescCount = (DWORD)(count - 1);
        ((ULONG (STDMETHODCALLTYPE *)(void *))(*(void ***)obj)[2])(obj);
        a2[0] = 0;
    }

    int idx = (int)g_stateDescCount;
    F3StateDescriptor *e = &g_stateDescTable[idx];
    e->code1 = g_byte_1D9ACD8[a1];
    e->code2 = 0;                          // the constant byte_1D9ACBC (0)
    e->code3 = g_byte_1D9AD60[a5];
    e->flags = (BYTE)a6;
    e->field = (WORD)a3;
    e->value = (WORD)a4;
    a2[a3 + 1] = (DWORD)(a4 + g_dword_1D9ACDC[a1]);
    g_stateDescOwner = (void *)a2;
    g_stateDescCount = (DWORD)(idx + 1);
    return (int)g_stateDescCount;
}


// ============================================================
//  SubmitStateRegistration  (0x18CDE00 - 0x18CDE63)  -- append the
//  terminator entry and hand the pending state-registration batch to the
//  device's state method.
//  [NOT byte-identical] refs the high-VA globals descriptor table
//  word_2074140, count dword_207393C, owner pointer dword_2075F58, and the
//  device object dword_1E2EEF4.  A null-guard on the device object is added
//  where the original would fault (pre-device slot).
//
//  int SubmitStateRegistration(void *record)
//
//  1. Writes the terminator descriptor {0x00FF, 0, 0x11, 0, 0, 0} at the
//     current index (one past the last field entry; the device reads the
//     table until it).
//    2. Calls the device state method, device vtable slot 86 (offset
//       0x158): result = vt[86](device, table, record) with the device
//       object (dword_1E2EEF4) as the first stack argument.
//    3. Resets the batch: owner pointer dword_2075F58 = 0, descriptor
//       count dword_207393C = 0; returns the device method's result.
//
//  ~33 call sites (one per registered state record, paired with its
//  AddStateRegistration fields).
// ============================================================
static int SubmitStateRegistration(void *record)
{
    int idx = (int)g_stateDescCount;
    F3StateDescriptor *e = &g_stateDescTable[idx];
    e->field = 0xFF;
    e->value = 0;
    e->code1 = 0x11;
    e->code2 = 0;
    e->code3 = 0;
    e->flags = 0;

    int result = 0;
    if (g_dword_1E2EEF4 != 0)   // null-guard; the original would fault pre-device
        result = ((int (STDMETHODCALLTYPE *)(void *, F3StateDescriptor *, void *))
            (*(void ***)g_dword_1E2EEF4)[86])(g_dword_1E2EEF4, g_stateDescTable, record);
    g_stateDescOwner = 0;
    g_stateDescCount = 0;
    return result;
}

static F3StateRecord g_dword_212223C;

static F3StateRecord g_dword_2122260;

static F3StateRecord g_dword_2122284;

static F3StateRecord g_dword_21222A8;

static F3StateRecord g_dword_21222CC;

static F3StateRecord g_unk_21222F0;

static F3StateRecord g_unk_2122314;

static F3StateRecord g_dword_2122338;

static F3StateRecord g_dword_212235C;


// ============================================================
//  ReRegisterGraphicsState  (0x18CF6E0 - 0x18CF957)  -- re-register the
//  nine frontend graphics state records with the device after a device
//  create / reset.
//  [NOT byte-identical] placement-dependent (33 relative calls to
//  AddStateRegistration + 9 relative calls to SubmitStateRegistration)
//  and refs the nine high-VA state records (dword_212223C ..
//  dword_212235C) at their original addresses.
//
//  int ReRegisterGraphicsState(void)
//
//  For each of the nine records: the first AddStateRegistration call
//  (size class 2, field 0, value 0, format class 0, flags 0) flushes any
//  pending batch by committing the previously registered state object
//  (record+0), appends the record's header descriptor (writing the field
//  cursor record+4 = 8), the remaining calls append the record's field
//  descriptors (all at field 0, advancing the record+4 cursor to a4 +
//  the size-class delta), and the group ends with
//  SubmitStateRegistration(&record), which terminates the batch and
//  submits it to the device's state method (vtable slot 86).  Returns the
//  last submit's device-method result (ignored by the caller).
//
//  Sole caller: ResetGraphicsSurfaces (0x18E6D40), right after
//  ResetGraphicsEntities -- the "reset render state" step of the
//  frontend graphics-surface re-init.  Replaces the sub_18CF6E0 no-op
//  stub in ResetGraphicsSurfaces.
// ============================================================
static int ReRegisterGraphicsState(void)
{
    AddStateRegistration(2, (DWORD *)&g_dword_2122260, 0, 0,  0, 0);
    AddStateRegistration(4, (DWORD *)&g_dword_2122260, 0, 12, 9, 0);
    SubmitStateRegistration(&g_dword_2122260);

    AddStateRegistration(2, (DWORD *)&g_dword_212223C, 0, 0,  0, 0);
    AddStateRegistration(4, (DWORD *)&g_dword_212223C, 0, 12, 9, 0);
    AddStateRegistration(1, (DWORD *)&g_dword_212223C, 0, 16, 5, 0);
    SubmitStateRegistration(&g_dword_212223C);

    AddStateRegistration(2, (DWORD *)&g_dword_21222A8, 0, 0, 0, 0);
    SubmitStateRegistration(&g_dword_21222A8);

    AddStateRegistration(2, (DWORD *)&g_dword_2122284, 0, 0,  0, 0);
    AddStateRegistration(1, (DWORD *)&g_dword_2122284, 0, 12, 5, 0);
    SubmitStateRegistration(&g_dword_2122284);

    AddStateRegistration(2, (DWORD *)&g_dword_21222CC, 0, 0,  0, 0);
    AddStateRegistration(1, (DWORD *)&g_dword_21222CC, 0, 12, 5, 0);
    AddStateRegistration(1, (DWORD *)&g_dword_21222CC, 0, 20, 5, 1);
    SubmitStateRegistration(&g_dword_21222CC);

    AddStateRegistration(2, (DWORD *)&g_unk_21222F0, 0, 0,  0, 0);
    AddStateRegistration(2, (DWORD *)&g_unk_21222F0, 0, 12, 3, 0);
    AddStateRegistration(3, (DWORD *)&g_unk_21222F0, 0, 24, 5, 0);
    AddStateRegistration(1, (DWORD *)&g_unk_21222F0, 0, 40, 5, 1);
    AddStateRegistration(1, (DWORD *)&g_unk_21222F0, 0, 48, 5, 2);
    SubmitStateRegistration(&g_unk_21222F0);

    AddStateRegistration(2, (DWORD *)&g_unk_2122314, 0, 0,  0, 0);
    AddStateRegistration(2, (DWORD *)&g_unk_2122314, 0, 12, 3, 0);
    AddStateRegistration(3, (DWORD *)&g_unk_2122314, 0, 24, 5, 0);
    AddStateRegistration(1, (DWORD *)&g_unk_2122314, 0, 40, 5, 1);
    AddStateRegistration(1, (DWORD *)&g_unk_2122314, 0, 48, 5, 2);
    AddStateRegistration(1, (DWORD *)&g_unk_2122314, 0, 56, 5, 3);
    SubmitStateRegistration(&g_unk_2122314);

    AddStateRegistration(2, (DWORD *)&g_dword_2122338, 0, 0,  0, 0);
    AddStateRegistration(2, (DWORD *)&g_dword_2122338, 0, 12, 3, 0);
    AddStateRegistration(4, (DWORD *)&g_dword_2122338, 0, 24, 9, 0);
    SubmitStateRegistration(&g_dword_2122338);

    AddStateRegistration(2, (DWORD *)&g_dword_212235C, 0, 0,  0, 0);
    AddStateRegistration(2, (DWORD *)&g_dword_212235C, 0, 12, 3, 0);
    AddStateRegistration(2, (DWORD *)&g_dword_212235C, 0, 24, 6, 0);
    AddStateRegistration(2, (DWORD *)&g_dword_212235C, 0, 36, 7, 0);
    AddStateRegistration(1, (DWORD *)&g_dword_212235C, 0, 48, 5, 0);
    AddStateRegistration(1, (DWORD *)&g_dword_212235C, 0, 56, 5, 1);
    AddStateRegistration(0, (DWORD *)&g_dword_212235C, 0, 64, 5, 2);
    AddStateRegistration(4, (DWORD *)&g_dword_212235C, 0, 68, 9, 0);
    return SubmitStateRegistration(&g_dword_212235C);
}


// ============================================================
//  CreateTexture  (0x18D33B0 - 0x18D346A)  -- create (load) the
//  underlying texture of an NGraphics::CTexture record from the frontend
//  texture source-descriptor table.  [NOT byte-identical] refs the device
//  object (dword_1E2EEF4) and the texture source-descriptor table
//  (dword_1D9AF60, 0x70-byte rows) at their original high VAs, and
//  dispatches two vtable methods: the record's old-texture release (vt[2],
//  offset 8) and the device's create method (vt[23], offset 0x5C).
//
//  The record (obj, 32 bytes, NGraphics::CTexture / CTextureBase):
//    +0  vtable
//    +4  the created texture resource (the device writes here)
//    +8  prop (a6)
//    +12 texture-table row index
//    +16 width
//    +20 height
//    +24 (zeroed)
//
//  bool CreateTexture(void *obj, const unsigned int *dims, int mips,
//                     unsigned int *index, int flags, int prop)
//    1. Release the record's current texture (+4) through vt[2] and clear
//       it, if any.
//    2. If mips <= 0 and !(flags & 0x400), auto-compute the level: halve
//       {width, height} until either reaches <= 4; level = count + 1.
//    3. Device vtable[23] (offset 0x5C), passing the table row
//       &table[*index] and writing the resource into +4:
//         (device, width, height, level, flags, &table[*index], prop,
//          &obj->tex, 0).  A null-guard skips the dispatch pre-device (the
//       original reads the device vtable unconditionally).
//    4. Store prop (+8), *index (+12), width (+16), height (+20); zero +24.
//    5. Return device result >= 0.
// ============================================================

// 0x1D9AF60: texture source-descriptor table (0x70 bytes = 28 DWORDs per
// row, 110 rows ending at off_1D9DF80; the array is sized past that so any
// index the callers use stays in bounds).  Row layout (the fields the
// frontend surface-clear / create paths read):
//   +0x00 format type (the match key QueryCsurfaceFormat looks up)
//   +0x04 element divisor (always 1)
//   +0x08 bits per element (ClearCsurfacePacked: size / this / this)
//   +0x0C..+0x0F bits used per component c0..c3
//   +0x3C..+0x43 left shift per component c0..c3
//   +0x6C clear flags (bit 2 = element-conversion clear mode: 58 = 4x u16,
//         63 = 4x float, handled by ClearCsurface)
DWORD g_dword_1D9AF60[0x200 * 28] = {
   0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 0
   0x00000014, 0x00000001, 0x00000018, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 1
   0x00000015, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 2
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 3
   0x00000016, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 4
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 5
   0x00000017, 0x00000001, 0x00000010, 0x00000005, 0x00000006, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000B, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 6
   0x00000000, 0x00000001, 0x00000010, 0x00000005, 0x00000006, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000B, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 7
   0x00000018, 0x00000001, 0x00000010, 0x00000005, 0x00000005, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 8
   0x00000019, 0x00000001, 0x00000010, 0x00000005, 0x00000005, 0x00000005, 0x00000001, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000005, 0x00000000, 0x0000000F, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 9
   0x0000001A, 0x00000001, 0x00000010, 0x00000004, 0x00000004, 0x00000004, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000004, 0x00000000, 0x0000000C, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 10
   0x0000001B, 0x00000001, 0x00000008, 0x00000003, 0x00000003, 0x00000002, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000005, 0x00000002, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 11
   0x0000001C, 0x00000001, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 12
   0x0000001D, 0x00000001, 0x00000010, 0x00000003, 0x00000003, 0x00000002, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000005, 0x00000002, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 13
   0x0000001E, 0x00000001, 0x00000010, 0x00000004, 0x00000004, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 14
   0x00000023, 0x00000001, 0x00000020, 0x0000000A, 0x0000000A, 0x0000000A, 0x00000002, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000014, 0x0000001E, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 15
   0x00000000, 0x00000001, 0x00000020, 0x0000000A, 0x0000000A, 0x0000000A, 0x00000002, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000014, 0x0000001E, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 16
   0x00000020, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 17
   0x00000021, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 18
   0x00000022, 0x00000001, 0x00000020, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 19
   0x00000024, 0x00000001, 0x00000040, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 20
   0x00000028, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 21
   0x00000029, 0x00000001, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 22
   0x00000032, 0x00000001, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 23
   0x00000051, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 24
   0x00000033, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 25
   0x00000034, 0x00000001, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000004, 0x00000000, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 26
   0x0000003C, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000002,  // row 27
   0x0000003F, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000010, 0x00000018, 0x00000000, 0x00000000, 0x00000002,  // row 28
   0x00000040, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000002,  // row 29
   0x0000006E, 0x00000001, 0x00000040, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000002,  // row 30
   0x00000075, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000002,  // row 31
   0x0000003D, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000006, 0x00000005, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000000, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000002,  // row 32
   0x0000003E, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000002,  // row 33
   0x00000043, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000002, 0x00000000, 0x00000000, 0x0000000A, 0x0000000A, 0x0000000A, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000001E, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000014, 0x00000000, 0x00000000, 0x00000000, 0x00000002,  // row 34
   0x31545844, 0x00000004, 0x00000040, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 35
   0x32545844, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 36
   0x33545844, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 37
   0x34545844, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 38
   0x35545844, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 39
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 40
   0x00000000, 0x00000004, 0x00000040, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 41
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 42
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 43
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 44
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 45
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 46
   0x00000046, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 47
   0x00000047, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 48
   0x00000049, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000F, 0x00000001, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000000, 0x00000000,  // row 49
   0x0000004B, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000018, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000,  // row 50
   0x0000004D, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000,  // row 51
   0x0000004F, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000018, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000,  // row 52
   0x00000052, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 53
   0x00000053, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000018, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 54
   0x00000050, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 55
   0x0000006F, 0x00000001, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 56
   0x00000070, 0x00000001, 0x00000020, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 57
   0x00000071, 0x00000001, 0x00000040, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 58
   0x00000000, 0x00000001, 0x00000040, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000C,  // row 59
   0x00000072, 0x00000001, 0x00000020, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 60
   0x00000000, 0x00000001, 0x00000020, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000C,  // row 61
   0x00000073, 0x00000001, 0x00000040, 0x00000020, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 62
   0x00000074, 0x00000001, 0x00000080, 0x00000020, 0x00000020, 0x00000020, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000020, 0x00000040, 0x00000060, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000004,  // row 63
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010,  // row 64
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010,  // row 65
   0x00000000, 0x00000001, 0x00000020, 0x0000000A, 0x0000000A, 0x0000000A, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000014, 0x0000000A, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010,  // row 66
   0x00000000, 0x00000001, 0x00000020, 0x0000000A, 0x0000000A, 0x0000000A, 0x00000002, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000014, 0x0000000A, 0x00000000, 0x0000001E, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010,  // row 67
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 68
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 69
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 70
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 71
   0x00000000, 0x00000001, 0x00000010, 0x00000005, 0x00000006, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000B, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 72
   0x00000000, 0x00000001, 0x00000010, 0x00000005, 0x00000006, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000B, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 73
   0x00000000, 0x00000001, 0x00000010, 0x00000005, 0x00000005, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000005, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 74
   0x00000000, 0x00000001, 0x00000010, 0x00000005, 0x00000005, 0x00000005, 0x00000001, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000005, 0x00000000, 0x0000000F, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 75
   0x00000000, 0x00000001, 0x00000010, 0x00000004, 0x00000004, 0x00000004, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000004, 0x00000000, 0x0000000C, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 76
   0x00000000, 0x00000001, 0x00000010, 0x00000004, 0x00000004, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 77
   0x00000000, 0x00000001, 0x00000020, 0x0000000A, 0x0000000A, 0x0000000A, 0x00000002, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000014, 0x0000001E, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 78
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 79
   0x00000000, 0x00000001, 0x00000020, 0x00000008, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 80
   0x00000000, 0x00000001, 0x00000020, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 81
   0x00000000, 0x00000001, 0x00000040, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 82
   0x00000000, 0x00000004, 0x00000040, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 83
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 84
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 85
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 86
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 87
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 88
   0x00000000, 0x00000004, 0x00000040, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 89
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 90
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 91
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 92
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 93
   0x00000000, 0x00000004, 0x00000080, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000009,  // row 94
   0x00000000, 0x00000001, 0x00000020, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 95
   0x00000000, 0x00000001, 0x00000040, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 96
   0x00000000, 0x00000001, 0x00000040, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 97
   0x00000000, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 98
   0x00000000, 0x00000004, 0x00000040, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 99
   0x00000000, 0x00000004, 0x00000040, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001,  // row 100
   0x00000000, 0x00000001, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 101
   0x00000000, 0x00000001, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 102
   0x00000000, 0x00000001, 0x00000010, 0x00000008, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008,  // row 103
   0x00000000, 0x00000001, 0x00000040, 0x00000010, 0x00000010, 0x00000010, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000020, 0x00000030, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000C,  // row 104
   0x00000000, 0x00000001, 0x00000020, 0x0000000A, 0x0000000A, 0x0000000A, 0x00000002, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000A, 0x00000014, 0x0000001E, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 105
   0x5A544E49, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000018, 0x00000008, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000,  // row 106
   0x4C4C554E, 0x00000001, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000008, 0x00000000, 0x00000000,  // row 107
   0x36314644, 0x00000001, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000010, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 108
   0x34324644, 0x00000001, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000018, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,  // row 109
};


// The device's texture-create method (device vtable slot 23, offset 0x5C).
typedef int (__stdcall *F3DeviceCreateTexture)(
    void *device, unsigned int width, unsigned int height, int level,
    int flags, void *srcDesc, int prop, void **outTex, int extra);


static bool CreateTexture(void *objPtr, const unsigned int *dims, int mips,
                          unsigned int *index, int flags, int prop)
{
    DWORD *obj = (DWORD *)objPtr;

    // Release any existing texture resource (vt[2] / offset 8).
    void *old = (void *)obj[1];   // [this+4]
    if (old != 0)
    {
        void **vt = *(void ***)old;
        ((ULONG (STDMETHODCALLTYPE *)(void *))vt[2])(old);
        obj[1] = 0;
    }

    // Auto-compute the level from the dimensions when requested.
    int level = mips;
    if (mips <= 0 && (flags & 0x400) == 0)
    {
        unsigned int w = dims[0];
        unsigned int h = dims[1];
        int i = 0;
        while (w > 4)
        {
            if (h <= 4)
                break;
            w >>= 1;
            h >>= 1;
            ++i;
        }
        level = i + 1;
    }

    // Create the texture on the device from the table row; the device
    // writes the created resource into [this+4].
    int result = 0;
    if (g_dword_1E2EEF4 != 0)   // null-guard; the original would fault pre-device
    {
        DWORD *src = &g_dword_1D9AF60[(size_t)(*index) * 28];
        F3DeviceCreateTexture create =
            (F3DeviceCreateTexture)((*(void ***)g_dword_1E2EEF4)[23]);
        result = create(g_dword_1E2EEF4, dims[0], dims[1], level, flags,
                        src, prop, (void **)(obj + 1), 0);
    }

    obj[2] = prop;       // [this+8]
    obj[3] = *index;     // [this+12]
    obj[4] = dims[0];    // [this+16] width
    obj[5] = dims[1];    // [this+20] height
    obj[6] = 0;          // [this+24]
    return result >= 0;
}

// ============================================================
//  RefreshCsurfaceSlot  (0x18D36C0 - 0x18D374C)  -- wrap a source
//  record's texture surface into a 32-byte NGraphics::CSurface wrapper.
//  [NOT byte-identical] placement-dependent (the relative call to
//  QueryCsurfaceFormat below and the __security_check_cookie IAT slot) and
//  refs the high-VA CSurface vtable (??_7CSurface@NGraphics@@6B@,
//  0x01BE384C) at its original address.
//
//  The original is a register/stack hybrid (the wrapper record in EDI, the
//  source-record pointer and the slot index on the stack, retn 8, the record
//  returned in EAX); this build calls it as a plain C function (the record
//  first).
//
//  F3CsurfaceSlot *RefreshCsurfaceSlot(F3CsurfaceSlot *obj, const void *src, int slot)
//
//  1. Pull the surface from the source record's resource (src+4) through its
//     vtable slot 18 (offset 0x48): surface = res->vt[18](res, slot, &surface)
//     (the surface is returned in the out-parameter).  A null-guard skips the
//     dispatch on an uncreated resource, as pre-device in this build.
//  2. Zero the 32-byte wrapper record and set its vtable to
//     NGraphics::CSurface::`vftable'.
//  3. (The original's "release the previous surface" block reads obj->surface,
//     which step 2 just zeroed, so it is dead here.)
//  4. Store the surface (+4) and the wrapper type (3, +8), then refresh the
//     5-word format block (+12 .. +28) from the surface (QueryCsurfaceFormat).
//  5. Return the wrapper record.
//
//  ~45 call sites across the graphics / frontend code (ResetGraphicsSurfaces
//  0x18E6D40, the CTexture ctors sub_18CC4C0 / sub_18CCD40, sub_192C040, ...);
//  its near-identical sibling sub_1A046D0 wraps a texture slot by index with
//  one extra argument to the surface-get.  Replaces the sub_18D36C0 no-op
//  stub in ResetGraphicsSurfaces.
// ============================================================

// NGraphics::CSurface::`vftable' (0x1BE384C in the original) -- a 13-slot
// vtable.  RTTI (the ??_R4CTexture / ??_R4CTextureBase Type descriptors) is
// kept null in this build (no RTTI support); slots 9-12 point at the
// nullsub_162 (0x6148C0) bare-`retn` stub (an empty no-op).  The remaining
// slots are implemented below; the vtable is never dispatched in this build
// (RefreshCsurfaceSlot / sub_1A046D0 only install it), so the helpers are
// documented here and shipped for faithful behaviour.
//
// 0x2075B24: the global "Stream" object the slot 0 / 2 / 8 functions reach
// via [dword_2075B24 + 0x10] -- the stream-release hook invoked when bit 0
// of the flags argument is set.  The original image holds the uninitialized
// 0xFFFFFFFF marker there, so the hook is never dispatched in this build;
// the guard mirrors that (skipped when unset).
static F3CsurfaceSlot *ResetCsurfaceRecord(F3CsurfaceSlot *obj, char flags);

static F3CsurfaceSlot *ResetCsurfaceRecordCTexture(F3CsurfaceSlot *obj, char flags);

static F3CsurfaceSlot *ResetCsurfaceRecordCTextureBase(F3CsurfaceSlot *obj, char flags);

static int CSurfaceReturnZero(void);

static int CSurfaceTotalArea(F3CsurfaceSlot *obj);

static int CSurfaceVt2PlusFour(F3CsurfaceSlot *obj);

static int CSurfaceGetType(F3CsurfaceSlot *obj);

static void CSurfaceNoop(void);


static void *g_surfaceCleanupOwner = 0;


static void *g_CSurfaceVtable[13] = {
    (void *)ResetCsurfaceRecord,         // slot 0
    0,                                   // slot 1 (RTTI; no RTTI in this build)
    (void *)ResetCsurfaceRecordCTexture, // slot 2
    (void *)CSurfaceReturnZero,          // slot 3
    (void *)CSurfaceTotalArea,           // slot 4
    (void *)CSurfaceVt2PlusFour,         // slot 5
    (void *)CSurfaceGetType,             // slot 6
    0,                                   // slot 7 (RTTI; no RTTI in this build)
    (void *)ResetCsurfaceRecordCTextureBase, // slot 8
    (void *)CSurfaceNoop,                // slot 9
    (void *)CSurfaceNoop,                // slot 10
    (void *)CSurfaceNoop,                // slot 11
    (void *)CSurfaceNoop                 // slot 12
};


static void CSurfaceCallCleanupHook(F3CsurfaceSlot *obj)
{
    void *owner = g_surfaceCleanupOwner;
    if (owner == 0 || owner == (void *)0xFFFFFFFFu)
        return;
    ((void (*)(F3CsurfaceSlot *))((void **)owner)[4])(obj);   // [owner + 0x10]
}


//  CSurfaceRowDims  (0x18D3480 - 0x18D36FC)  -- per-row {width, height}: the
//  record's +16 / +20 words shifted right by the row index, with a width /
//  height of 1 when the shifted value would be 0.
static void CSurfaceRowDims(int out[2], int row, F3CsurfaceSlot *obj)
{
    int v3 = obj->fmtInfo[1] >> row;
    int w  = (v3 == 0) ? 1 : v3;
    int v7 = obj->fmtInfo[2] >> row;
    int h  = (v7 == 0) ? 1 : v7;
    out[0] = w;
    out[1] = h;
}


//  CSurfaceAreaForRow  (0x18D3520 - 0x18D356E)  -- one row's area contribution:
//  dims[0] * dims[1] * (row bits / divisor / divisor) >> 3.  [NOT byte-identical]
//  placement-dependent (the __security_check_cookie IAT slot) and refs the
//  high-VA texture source-descriptor table dword_1D9AF60 (0x01D9AF60).
static unsigned int CSurfaceAreaForRow(F3CsurfaceSlot *obj, int row)
{
    int dims[2];
    CSurfaceRowDims(dims, row, obj);

    int index    = obj->fmtInfo[0];   // [this+12]: the row index
    int divisor  = (int)g_dword_1D9AF60[(size_t)index * 28 + 1];   // +0x04
    int bits     = (int)g_dword_1D9AF60[(size_t)index * 28 + 2];   // +0x08
    int perElem  = (bits / divisor) / divisor;
    return (unsigned int)((dims[0] * dims[1] * perElem) >> 3);
}


//  ResetCsurfaceRecord  (0x414F40 - 0x414F81)  -- slot 0.  Release the wrapped
//  surface through vt[2] (stdcall), zero the surface / type words, reinstall
//  the CSurface vtable, and (bit 0 of flags) call the stream-cleanup hook.
//  [NOT byte-identical] placement-dependent (the __security_check_cookie IAT
//  slot and the call to the surface's vt[2]) and refs the high-VA stream
//  object dword_2075B24 at its original address.
static F3CsurfaceSlot *ResetCsurfaceRecord(F3CsurfaceSlot *obj, char flags)
{
    void *surface = obj->surface;
    obj->vt = (void *)g_CSurfaceVtable;      // NGraphics::CSurface::`vftable'
    if (surface != 0)
    {
        void **res = (void **)surface;
        ((ULONG (STDMETHODCALLTYPE *)(void *))res[2])(surface);  // vt[2]: release the surface
        obj->surface = 0;
        obj->type    = 0;
    }
    if (flags & 1)
        CSurfaceCallCleanupHook(obj);
    return obj;
}


//  ResetCsurfaceRecordCTexture  (0x415190 - 0x4151E6)  -- slot 2.  Release the
//  wrapped surface, zero it, and (bit 0 of flags) call the stream-cleanup hook.
//  The original also re-points the record's vtable at the CTexture / CTextureBase
//  vtables (which this build does not have); the record keeps its CSurface
//  vtable, matching the post-call state of the CSurface records in this build.
//  [NOT byte-identical] placement-dependent (the __security_check_cookie IAT
//  slot and the call to the surface's vt[2]) and refs the high-VA stream
//  object dword_2075B24 at its original address.
static F3CsurfaceSlot *ResetCsurfaceRecordCTexture(F3CsurfaceSlot *obj, char flags)
{
    void *surface = obj->surface;
    obj->vt = (void *)g_CSurfaceVtable;
    if (surface != 0)
    {
        void **res = (void **)surface;
        ((ULONG (STDMETHODCALLTYPE *)(void *))res[2])(surface);
        obj->surface = 0;
    }
    // The original's second stage (re-reading the now-zeroed surface and
    // re-switching the record to the CTextureBase vtable) is dead here.
    obj->vt = (void *)g_CSurfaceVtable;
    if (flags & 1)
        CSurfaceCallCleanupHook(obj);
    return obj;
}


//  CSurfaceReturnZero  (0x4151F0 - 0x4151F3)  -- slot 3: return 0.
static int CSurfaceReturnZero(void)
{
    return 0;
}


//  CSurfaceTotalArea  (0x18D3680 - 0x18D36BC)  -- slot 4.  Sum one row's area
//  for every row of the wrapped surface, via the surface's vt[13] (offset
//  0x34) count query.  Returns 0 when the record has no wrapped surface.
//  [NOT byte-identical] placement-dependent (the __security_check_cookie IAT
//  slot) and refs the high-VA texture source-descriptor table dword_1D9AF60.
static int CSurfaceTotalArea(F3CsurfaceSlot *obj)
{
    int v2 = 0;
    void *surface = obj->surface;
    if (surface == 0)
        return 0;
    void **vt = *(void ***)surface;
    int rows = ((int (*)(void *))vt[13])(surface);   // vt[13] (offset 0x34)
    for (int i = 0; i < rows; ++i)
        v2 += (int)CSurfaceAreaForRow(obj, i);
    return v2;
}


//  CSurfaceVt2PlusFour  (0x415200 - 0x41520B)  -- slot 5.  Return the record's
//  own vtable slot 2 (vt[2], offset 8) plus 4.  Never dispatched in this build.
//  [NOT byte-identical] placement-dependent (the __security_check_cookie IAT
//  slot and the vtable dispatch).
static int CSurfaceVt2PlusFour(F3CsurfaceSlot *obj)
{
    void **vt = (void **)obj->vt;
    int (*vt2)(F3CsurfaceSlot *) = (int (*)(F3CsurfaceSlot *))vt[2];
    return vt2(obj) + 4;
}


//  CSurfaceGetType  (0x18D33A0 - 0x18D33A4)  -- slot 6: return the record's
//  type word ([this+8]).
static int CSurfaceGetType(F3CsurfaceSlot *obj)
{
    return obj->type;
}


//  ResetCsurfaceRecordCTextureBase  (0x415120 - 0x41515A)  -- slot 8.  Like
//  slot 2 but the original switches the record to the CTextureBase vtable;
//  this build keeps the CSurface vtable (no CTextureBase vtable exists).
//  [NOT byte-identical] placement-dependent (the __security_check_cookie IAT
//  slot and the call to the surface's vt[2]) and refs the high-VA stream
//  object dword_2075B24 at its original address.
static F3CsurfaceSlot *ResetCsurfaceRecordCTextureBase(F3CsurfaceSlot *obj, char flags)
{
    void *surface = obj->surface;
    obj->vt = (void *)g_CSurfaceVtable;
    if (surface != 0)
    {
        void **res = (void **)surface;
        ((ULONG (STDMETHODCALLTYPE *)(void *))res[2])(surface);
        obj->surface = 0;
    }
    if (flags & 1)
        CSurfaceCallCleanupHook(obj);
    return obj;
}


//  CSurfaceNoop  (nullsub_162 at 0x6148C0)  -- slots 9-12: bare `retn` no-op.
static void CSurfaceNoop(void) { }


// ============================================================
//  QueryCsurfaceFormat  (0x5A2EF0 - 0x5A2F60)  -- refresh a CSurface wrapper's
//  5-word format block from a surface's description.
//  [NOT byte-identical] placement-dependent (the __security_check_cookie IAT
//  slot) and refs the high-VA texture source-descriptor table
//  dword_1D9AF60 (0x01D9AF60, 0x70-byte rows) and its end (off_1D9DF80) at
//  their original addresses.
//
//  The original is a register/stack hybrid (the format block in ESI, the
//  surface on the stack, retn 4); this build calls it as a plain C function
//  (the format block first).
//
//  DWORD QueryCsurfaceFormat(int *fmt, void *surface)
//
//  1. Query the surface's description through its vtable slot 12 (offset
//     0x30): desc[8] = surface->vt[12](surface, desc).  Null-guarded
//     pre-device (desc stays zero).
//  2. Find the texture source-descriptor row whose first word matches desc[0]
//     (dword_1D9AF60, 0x70-byte rows); the row index is fmt[0], or 0 when no
//     row matches.
//  3. Write the format block: fmt[0]=index, fmt[1]=desc[6], fmt[2]=desc[7],
//     fmt[3]=desc[4], fmt[4]=desc[2]; return desc[6].
// ============================================================
DWORD QueryCsurfaceFormat(int *fmt, void *surface)
{
    D3DSURFACE_DESC desc = { };
    if (surface != 0)   // null-guard; the original would fault pre-device
        ((IDirect3DSurface9 *)surface)->GetDesc(&desc);

    int index = 0;
    for (DWORD *row = g_dword_1D9AF60; row < &g_dword_1D9AF60[110 * 28]; row += 28)
    {
        if (row[0] == (DWORD)desc.Format)
            break;
        ++index;
    }
    if (index >= 110)   // not found -> the original resets to row 0
        index = 0;

    fmt[0] = index;
    fmt[1] = desc.Width;             // was desc[6]
    fmt[2] = desc.Height;            // was desc[7]
    fmt[3] = desc.MultiSampleType;   // was desc[4]
    fmt[4] = desc.Usage;             // was desc[2]
    return desc.Width;               // was desc[6]
}


static F3CsurfaceSlot *RefreshCsurfaceSlot(F3CsurfaceSlot *obj, const void *src, int slot)
{
    if (obj == 0)
        return 0;

    // The source record's resource is at +4; pull the surface through its
    // vtable slot 18 (offset 0x48), returned in the out-parameter.
    const DWORD *srcD = (const DWORD *)src;
    void *res = (void *)srcD[1];
    DWORD surface = 0;
    if (res != 0)   // null-guard; the original would fault on an uncreated resource
        ((DWORD (STDMETHODCALLTYPE *)(void *, int, DWORD *))(*(void ***)res)[18])(res, slot, &surface);

    // Zero the 32-byte wrapper record and set its vtable.
    for (int i = 0; i < 8; ++i)
        ((DWORD *)obj)[i] = 0;
    obj->vt = (void *)g_CSurfaceVtable;      // NGraphics::CSurface::`vftable'

    // (The original's "release the previous surface" block reads obj->surface,
    // which the zeroing above just cleared, so it never runs.)
    obj->surface = (void *)surface;
    obj->type    = 3;
    QueryCsurfaceFormat(obj->fmtInfo, (void *)surface);
    return obj;
}

// ============================================================
//  CsurfaceGetReadData  (0x18D1FA0 - 0x18D202E)  -- fetch the readable
//  row data of a CSurface wrapper record for the surface-clear paths.
//  [NOT byte-identical] placement-dependent (the original is a stdcall /
//  retn 8 helper with the __security_check_cookie IAT slot).
//
//  DWORD *CsurfaceGetReadData(const F3CsurfaceSlot *rec, DWORD out[4])
//    out[0] = rec->fmtInfo[1]  (+0x10, elements per row)
//    out[1] = rec->fmtInfo[2]  (+0x14, row count)
//    out[2] = row pitch (bytes), out[3] = row buffer.
//
//    The wrapped surface (+4) is locked through its vtable slot 13 (offset
//    0x34): (surface, &pitchBuf[2] (zeroed), &(elements/rows), 0) >= 0;
//    the two out words become out[2] / out[3] on success.  A null-guard
//    leaves out[2] = out[3] = 0 pre-device (the original would fault);
//    the same holds when the lock dispatch fails (the original leaves its
//    caller's out words untouched).
// ============================================================
static DWORD *CsurfaceGetReadData(const F3CsurfaceSlot *rec, DWORD out[4])
{
    DWORD width  = (DWORD)rec->fmtInfo[1];   // +0x10: elements per row
    DWORD height = (DWORD)rec->fmtInfo[2];   // +0x14: row count

    out[0] = width;
    out[1] = height;
    out[2] = 0;
    out[3] = 0;

    void *surface = rec->surface;            // +0x04: the wrapped surface
    if (surface != 0)   // null-guard; the original would fault pre-device
    {
        void **vt  = *(void ***)surface;
        D3DLOCKED_RECT locked = { 0, 0 };
        RECT rect = { 0, 0, (LONG)width, (LONG)height };
        if (((HRESULT (STDMETHODCALLTYPE *)(void *, D3DLOCKED_RECT *, const RECT *, DWORD))vt[13])
                (surface, &locked, &rect, 0) >= 0)
        {
            out[2] = (DWORD)locked.Pitch;
            out[3] = (DWORD)locked.pBits;
        }
    }
    return out;
}


// One color component of the packed clear: (c >> (8 - bits)) << shift, with
// the subtraction wrapping through a byte (bits > 8 -> 0) and the left
// shift masked like the x86 `shl` (mod 32).
static DWORD F3PackColorComponent(unsigned char c, DWORD bits, DWORD shift)
{
    unsigned v = ((bits & 0xFF) <= 8) ? (unsigned)(c >> (8 - (int)(bits & 0xFF))) : 0u;
    return (v << (shift & 0x1F));
}


// ============================================================
//  ClearCsurfacePacked  (0x18D2180 - 0x18D22E6)  -- clear a CSurface
//  wrapper record to a color by repacking the four color bytes into the
//  format's native packed value and filling the rows with it.
//  [NOT byte-identical] placement-dependent (relative calls to
//  CsurfaceGetReadData / the surface commit dispatch and the memset IAT
//  slot) and refs the texture source-descriptor table g_dword_1D9AF60 and
//  the high-VA globals at their original addresses.
//
//  The original is __fastcall (a1 = unused, a2 = the record in EDX,
//  a3 = the color bytes on the stack); this build calls it as a plain C
//  function with the unused fastcall word first.
//
//  int ClearCsurfacePacked(DWORD fmtFlags, const F3CsurfaceSlot *rec,
//                          const unsigned char *color)
//    1. row = &g_dword_1D9AF60[28 * rec->fmtInfo[0]];  pack the color:
//       packed = (color[3] >> (8-n3) << s3) | (color[1] >> (8-n1) << s1)
//                | (color[2] >> (8-n2) << s2) | (color[0] >> (8-n0) << s0),
//       n0..n3 = the row's bits-per-component (+0x0C..+0x0F), s0..s3 = the
//       row's left shifts (+0x3C..+0x43) (c0 = the record's R, ...).
//    2. out = CsurfaceGetReadData(rec)  (elements/row, rows, pitch, buffer);
//       bits-per-element = row[+8] / row[+4] / row[+4] (the original
//       divides straight through row 0's zeros; guarded here).
//    3. Per row (advancing the buffer by the pitch): 8-bit -> memset the
//       row with the packed byte; 16-bit -> fill (elements/2) dwords with
//       the 16-bit value repeated, plus one trailing WORD for the odd
//       element; 32-bit -> fill the row's dwords with the packed value.
//    4. return surface->vt[14](surface)  (the commit / unlock dispatch).
//       Null-guarded pre-device (the original would fault).
// ============================================================
static int ClearCsurfacePacked(DWORD fmtFlags, const F3CsurfaceSlot *rec,
                               const unsigned char *color)
{
    (void)fmtFlags;   // the original's unused fastcall word

    const DWORD *row = &g_dword_1D9AF60[(size_t)rec->fmtInfo[0] * 28];
    DWORD packed =
        F3PackColorComponent((unsigned char)color[3], row[6], row[18]) |
        F3PackColorComponent((unsigned char)color[1], row[4], row[16]) |
        F3PackColorComponent((unsigned char)color[2], row[3], row[17]) |
        F3PackColorComponent((unsigned char)color[0], row[5], row[15]);

    DWORD out[4];
    CsurfaceGetReadData(rec, out);

    int bits = 0;   // bits per element (row+8 / row+4 / row+4)
    if (row[1] != 0)   // guard the zero-size row 0; the original divides by zero
        bits = (int)(row[2] / row[1] / row[1]);

    char *buf = (char *)out[3];
    if (bits == 8)
    {
        for (DWORD r = out[1]; r != 0; --r)
        {
            if (out[0] > 0)
                memset(buf, (int)(packed & 0xFF), out[0]);
            buf += out[2];
        }
    }
    else if (bits == 16)
    {
        for (DWORD r = out[1]; r != 0; --r)
        {
            if (out[0] > 0)
            {
                WORD  w  = (WORD)packed;
                DWORD pat = ((DWORD)w << 16) | (DWORD)w;
                DWORD *p32 = (DWORD *)buf;
                for (DWORD i = out[0] >> 1; i != 0; --i)
                    p32[i - 1] = pat;
                WORD *p16 = (WORD *)&p32[out[0] >> 1];
                for (DWORD i = out[0] & 1; i != 0; --i)
                    *p16++ = w;
            }
            buf += out[2];
        }
    }
    else if (bits == 32)
    {
        for (DWORD r = out[1]; r != 0; --r)
        {
            if (out[0] > 0)
            {
                DWORD *p32 = (DWORD *)buf;
                for (DWORD i = out[0]; i != 0; --i)
                    p32[i - 1] = packed;
            }
            buf += out[2];
        }
    }

    void *surface = rec->surface;            // +0x04: the wrapped surface
    if (surface != 0)   // null-guard; the original would fault pre-device
        return ((int (STDMETHODCALLTYPE *)(void *))(*(void ***)surface)[14])(surface);
    return 0;
}


// The d3dx9_42.dll import used by the element-conversion clear below
// (bound through the d3dx9_42 import lib, like the other game imports).
extern "C" void D3DXFloat32To16Array(WORD *pOutOut, const float *pInput,
                                     DWORD Count);


// ============================================================
//  ClearCsurface  (0x18D2940 - 0x18D2BF1)  -- clear a CSurface wrapper
//  record to a color and commit the write through the surface's vtable.
//  [NOT byte-identical] placement-dependent (relative calls to
//  CsurfaceGetReadData / ClearCsurfacePacked / the SSE vec setter / the
//  D3DXFloat32To16Array IAT slot / the surface commit dispatch and the
//  __security_check_cookie IAT slot) and refs the high-VA globals the
//  texture source-descriptor table g_dword_1D9AF60 (the row+0x6C clear
//  flags) and the 1/255 float dword_1BF93BC at their original addresses.
//
//  The original is __fastcall (a1 = the color bytes in ECX, a2 = the record
//  in EDX); this build calls it as a plain C function.  The caller passes
//  a 4-word record; only the low byte of each word is read.
//
//  int ClearCsurface(const int *color, const F3CsurfaceSlot *rec)
//    1. row = &g_dword_1D9AF60[28 * rec->fmtInfo[0]];  when the row's
//       clear-flag (row+0x6C) bit 2 is clear, delegate to ClearCsurfacePacked
//       (the packed memset clear) and return its result.
//    2. Build the float color vec = {color[2], color[1], color[0],
//       color[3]} * (1/255)  (the SSE setter sub_41A200).
//    3. out = CsurfaceGetReadData(rec).  Per row (advancing the buffer by
//       the pitch): format index 58 (4x u16 element, e.g. A16B16G16R16)
//       converts the four vec components once with
//       D3DXFloat32To16Array and writes {x, y, z, w} to every element;
//       format index 63 (4x float element, e.g. A32B32G32R32) writes the
//       four floats to every element.
//    4. return surface->vt[14](surface)  (the commit / unlock dispatch).
//       Null-guarded pre-device (the original would fault).
//
//  Callers: ResetGraphicsSurfaces (0x18E6D40, the two near-black clears),
//  sub_19A2D20 (the shadow-map surface init, 21 wrapped surfaces),
//  sub_19B0410 / sub_19B05D0 (the per-frame surface clears with a
//  caller-supplied color).
// ============================================================
static int ClearCsurface(const int *color, const F3CsurfaceSlot *rec)
{
    const DWORD *row = &g_dword_1D9AF60[(size_t)rec->fmtInfo[0] * 28];

    if (((row[27] >> 2) & 1) == 0)   // clear-flag bit 2 not set
        return ClearCsurfacePacked(0, rec, (const unsigned char *)color);

    // 0x1BF93BC: the 1/255 float (0.0039215689f) the color bytes scale by.
    const float S = 0.0039215689f;
    float vec[4] = {
        (float)(color[2] & 0xFF) * S,
        (float)(color[1] & 0xFF) * S,
        (float)(color[0] & 0xFF) * S,
        (float)(color[3] & 0xFF) * S
    };

    DWORD out[4];
    CsurfaceGetReadData(rec, out);

    if (rec->fmtInfo[0] == 58)   // 4x u16 element format
    {
        WORD e[4];
        D3DXFloat32To16Array(&e[0], &vec[0], 1);
        D3DXFloat32To16Array(&e[1], &vec[1], 1);
        D3DXFloat32To16Array(&e[2], &vec[2], 1);
        D3DXFloat32To16Array(&e[3], &vec[3], 1);
        for (DWORD r = out[1]; r != 0; --r)
        {
            if (out[0] > 0)
            {
                WORD *dst = (WORD *)out[3];
                for (DWORD el = out[0]; el != 0; --el)
                {
                    dst[0] = e[0]; dst[1] = e[1];
                    dst[2] = e[2]; dst[3] = e[3];
                    dst += 4;
                }
            }
            out[3] += out[2];
        }
    }
    else if (rec->fmtInfo[0] == 63)   // 4x float element format
    {
        for (DWORD r = out[1]; r != 0; --r)
        {
            if (out[0] > 0)
            {
                float *dst = (float *)out[3];
                for (DWORD el = out[0]; el != 0; --el)
                {
                    dst[0] = vec[0]; dst[1] = vec[1];
                    dst[2] = vec[2]; dst[3] = vec[3];
                    dst += 4;
                }
            }
            out[3] += out[2];
        }
    }

    void *surface = rec->surface;            // +0x04: the wrapped surface
    if (surface != 0)   // null-guard; the original would fault pre-device
        return ((int (STDMETHODCALLTYPE *)(void *))(*(void ***)surface)[14])(surface);
    return 0;
}

// ============================================================
//  CreateCsurface  (0x1A042B0 - 0x1A0430A)  --  create the frontend CSurface
//  from a texture source-descriptor table row.
//  [NOT byte-identical] the original is a register/stack hybrid (the 3-word
//  dims record in ESI, the format flag in EDI, the index pointer + create
//  flags on the stack, retn 8); this build calls it as a plain C function.
//
//  BOOL CreateCsurface(int flags, int fmt, int *dims, int index)
//
//  1. Release the existing cached surface (dword_1DB1334) through its
//     vtable slot 2 and clear the global.
//  2. Look up row `index` of the texture source-descriptor table
//     (dword_1D9AF60, 0x70-byte rows) and create the surface through device
//     vtable[24] (offset 0x60, the volume-texture create): (device,
//     dims[0], dims[1], dims[2], 1, flags, &row, fmt, &dword_1DB1334, 0) --
//     the surface is returned in the out parameter; null-guarded pre-device
//     (the original would fault).
//
//     [FIXED] this used to dispatch slot [3] (the status query) with `1` and
//     dims[2] swapped.  Slot [3] takes one argument, so it cleaned only 4 of
//     the 40 bytes pushed here; the trailing `ret` then popped dims[0] (= 1)
//     as the return address and jumped to 0x00000001 (AV c0000005, execute
//     non-executable address 1) on the GameThread.
//  3. Return success (the device result >= 0).
//
//  Sole caller: ResetGraphicsSurfaces (0x18E6D40), with dims {1,1,1}, row 2,
//  the 0x200 create flag and the byte_2075F05 format flag (return discarded).
//  The cached surface is released by the frontend teardowns (sub_18E6870,
//  sub_1AC1090) and zeroed by the frontend reset (sub_5857D0).
// ============================================================
static BOOL CreateCsurface(int flags, int fmt, int *dims, int index)
{
    if (g_dword_1DB1334 != 0)
    {
        ((ULONG (STDMETHODCALLTYPE *)(void *))((void **)(*(void **)g_dword_1DB1334))[2])(g_dword_1DB1334);
        g_dword_1DB1334 = 0;
    }

    const DWORD *row = &g_dword_1D9AF60[(size_t)index * 28];
    int r = 0;
    if (g_dword_1E2EEF4 != 0)   // null-guard; the original would fault pre-device
        r = ((int (STDMETHODCALLTYPE *)(void *, int, int, int, int, int, const void *, int, void **, int))
                (*(void ***)g_dword_1E2EEF4)[24])(
                g_dword_1E2EEF4, dims[0], dims[1], dims[2], 1, flags, row, fmt,
                &g_dword_1DB1334, 0);
    return r >= 0;
}

static F3CsurfaceSlot *sub_1A046D0(F3CsurfaceSlot *slot, const F3CsurfaceSlot *src, int idx)
    { (void)src; (void)idx; if (slot != 0) slot->surface = 0; return slot; } // wrap texture slot idx


// BuildGraphicsEntityPool  (0x18CFA70 - 0x18D02D5)  --  Rebuild the contents
// of the frontend graphics-entity pool and the entity index list.
// [NOT byte-identical] 2149-byte straight-line constant initializer: it
// writes the high-VA globals (the 0x2120420 pool, the 0x2073134 index list
// and the 0x2063134 counter) through absolute memory operands
// (mov [ecx*4+0x2073138h], ...), which MSVC inline asm cannot emit.  The
// write set (739 non-zero pool writes + 265 index entries) was extracted by
// instruction-level simulation of the original disassembly.
//
// Original body (no calls; two fixed-stride loops):
//   1. 29 pre-loop pool records (24 bytes, 0x18 stride): {+0x00=0, +0x04=0,
//      +0x0E=1, +0x14=id, +0x18=0}, one index entry each.
//   2. Loop 1: four 0x70-byte records (0x70 stride, base pool+0x3B8) with
//      flag bytes +0x0E/+0x2A/+0x46 = 1 and the t0/t1/t2 dwords +0x14/+0x30/
//      +0x4C from the rdata table at 0x1D9DF98 (0x80..0x87, 0xC6..0xCD -
//      one triple per record), four index entries each.
//   3. Loop 2: twenty 0x1C-byte records (0x1C stride, base pool+0xCD8),
//      each associated with eleven 0x230-byte sub-structures (code at
//      +0x0C, k+2 at +0x0E, a value at +0x14), eleven index entries each.
//   4. Index slots 1..265 end up filled and the counter := 265.
//
// The sole caller, ResetGraphicsEntities (0x18D1960), memsets the pool to
// zero first, so only the non-zero field writes are reproduced here
// (memset + non-zero writes == the original's full constant write set).
// The original's return value (a leftover loop-boundary EAX) is discarded
// by the caller.
//
// The remaining graphics-entity callees: RegisterGraphicsEntities
// (0x18D04D0, the dirty registration) and SyncGraphicsEntities
// (sub_18D02E0, the tail-called sync step that commits the descriptor values
// to the device tables, calls SetGraphicsProperty (sub_5A3080) for type-2
// entities and clears the dirty-registration counter) are implemented below.
// Non-zero pool field writes (offset from pool base, size, value).
// The pool is zeroed by ResetGraphicsEntities before the builder runs,
// so only the non-zero writes are listed.  Sizes: 4 = dword, 2 = word,
// 1 = byte (some dword writes are unaligned, hence byte-level application).
static const struct { int off; int sz; unsigned val; } sPoolFieldWrites[] =
{
    {0x000E, 4, 0x00000001},{0x0014, 4, 0x00000008},{0x002A, 4, 0x00000001},{0x0030, 4, 0x000000A8},{0x0046, 4, 0x00000001},
    {0x004C, 4, 0x0000000E},{0x0062, 4, 0x00000001},{0x0068, 4, 0x00000007},{0x007E, 4, 0x00000001},{0x0084, 4, 0x00000017},
    {0x009A, 4, 0x00000001},{0x00A0, 4, 0x00000016},{0x00B6, 4, 0x00000001},{0x00BC, 4, 0x00000019},{0x00D2, 4, 0x00000001},
    {0x00D8, 4, 0x0000001B},{0x00EE, 4, 0x00000001},{0x00F4, 4, 0x0000000F},{0x010A, 4, 0x00000001},{0x0110, 4, 0x00000018},
    {0x0126, 4, 0x00000001},{0x012C, 4, 0x00000013},{0x0142, 4, 0x00000001},{0x0148, 4, 0x00000014},{0x0196, 4, 0x00000001},
    {0x019C, 4, 0x0000009C},{0x01B2, 4, 0x00000001},{0x01B8, 4, 0x0000009A},{0x01CE, 4, 0x00000001},{0x01D4, 4, 0x0000009B},
    {0x01EA, 4, 0x00000001},{0x01F0, 4, 0x000000A6},{0x0222, 4, 0x00000001},{0x0228, 4, 0x000000C3},{0x023E, 4, 0x00000001},
    {0x0244, 4, 0x000000AF},{0x025A, 4, 0x00000001},{0x0260, 4, 0x00000034},{0x0276, 4, 0x00000001},{0x027C, 4, 0x00000035},
    {0x0292, 4, 0x00000001},{0x0298, 4, 0x00000036},{0x02AE, 4, 0x00000001},{0x02B4, 4, 0x00000037},{0x02CA, 4, 0x00000001},
    {0x02D0, 4, 0x00000038},{0x02E6, 4, 0x00000001},{0x02EC, 4, 0x00000039},{0x0302, 4, 0x00000001},{0x0308, 4, 0x0000003A},
    {0x031E, 4, 0x00000001},{0x0324, 4, 0x0000003B},{0x0356, 4, 0x00000001},{0x035C, 4, 0x000000AB},{0x038E, 4, 0x00000001},
    {0x0394, 4, 0x000000C1},{0x03AA, 4, 0x00000001},{0x03B0, 4, 0x000000C2},{0x03C6, 1, 0x00000001},{0x03CC, 4, 0x00000080},
    {0x03E2, 1, 0x00000001},{0x03E8, 4, 0x00000081},{0x03FE, 1, 0x00000001},{0x0404, 4, 0x00000082},{0x041A, 1, 0x00000001},
    {0x0420, 4, 0x00000083},{0x0436, 1, 0x00000001},{0x043C, 4, 0x00000084},{0x0452, 1, 0x00000001},{0x0458, 4, 0x00000085},
    {0x046E, 1, 0x00000001},{0x0474, 4, 0x00000086},{0x048A, 1, 0x00000001},{0x0490, 4, 0x00000087},{0x04A6, 1, 0x00000001},
    {0x04AC, 4, 0x000000C6},{0x04C2, 1, 0x00000001},{0x04C8, 4, 0x000000C7},{0x04DE, 1, 0x00000001},{0x04E4, 4, 0x000000C8},
    {0x04FA, 1, 0x00000001},{0x0500, 4, 0x000000C9},{0x0516, 1, 0x00000001},{0x051C, 4, 0x000000CA},{0x0532, 1, 0x00000001},
    {0x0538, 4, 0x000000CB},{0x054E, 1, 0x00000001},{0x0554, 4, 0x000000CC},{0x056A, 1, 0x00000001},{0x0570, 4, 0x000000CD},
    {0x05F6, 4, 0x00000002},{0x05FC, 2, 0x0000000A},{0x0610, 4, 0x00000001},{0x0612, 4, 0x00000002},{0x0618, 2, 0x0000000A},
    {0x062C, 4, 0x00000002},{0x062E, 4, 0x00000002},{0x0634, 2, 0x0000000A},{0x0648, 4, 0x00000003},{0x064A, 4, 0x00000002},
    {0x0650, 2, 0x0000000A},{0x0664, 4, 0x00000004},{0x0666, 4, 0x00000002},{0x066C, 2, 0x0000000A},{0x0680, 4, 0x00000005},
    {0x0682, 4, 0x00000002},{0x0688, 2, 0x0000000A},{0x069C, 4, 0x00000006},{0x069E, 4, 0x00000002},{0x06A4, 2, 0x0000000A},
    {0x06B8, 4, 0x00000007},{0x06BA, 4, 0x00000002},{0x06C0, 2, 0x0000000A},{0x06D4, 4, 0x00000008},{0x06D6, 4, 0x00000002},
    {0x06DC, 2, 0x0000000A},{0x06F0, 4, 0x00000009},{0x06F2, 4, 0x00000002},{0x06F8, 2, 0x0000000A},{0x070C, 4, 0x0000000A},
    {0x070E, 4, 0x00000002},{0x0714, 2, 0x0000000A},{0x0728, 4, 0x0000000B},{0x072A, 4, 0x00000002},{0x0730, 2, 0x0000000A},
    {0x0744, 4, 0x0000000C},{0x0746, 4, 0x00000002},{0x074C, 2, 0x0000000A},{0x0760, 4, 0x0000000D},{0x0762, 4, 0x00000002},
    {0x0768, 2, 0x0000000A},{0x077C, 4, 0x0000000E},{0x077E, 4, 0x00000002},{0x0784, 2, 0x0000000A},{0x0798, 4, 0x0000000F},
    {0x079A, 4, 0x00000002},{0x07A0, 2, 0x0000000A},{0x07B4, 4, 0x00000010},{0x07B6, 4, 0x00000002},{0x07BC, 2, 0x0000000A},
    {0x07D0, 4, 0x00000011},{0x07D2, 4, 0x00000002},{0x07D8, 2, 0x0000000A},{0x07EC, 4, 0x00000012},{0x07EE, 4, 0x00000002},
    {0x07F4, 2, 0x0000000A},{0x0808, 4, 0x00000013},{0x080A, 4, 0x00000002},{0x0810, 2, 0x0000000A},{0x0826, 4, 0x00000002},
    {0x082C, 2, 0x00000008},{0x0840, 4, 0x00000001},{0x0842, 4, 0x00000002},{0x0848, 2, 0x00000008},{0x085C, 4, 0x00000002},
    {0x085E, 4, 0x00000002},{0x0864, 2, 0x00000008},{0x0878, 4, 0x00000003},{0x087A, 4, 0x00000002},{0x0880, 2, 0x00000008},
    {0x0894, 4, 0x00000004},{0x0896, 4, 0x00000002},{0x089C, 2, 0x00000008},{0x08B0, 4, 0x00000005},{0x08B2, 4, 0x00000002},
    {0x08B8, 2, 0x00000008},{0x08CC, 4, 0x00000006},{0x08CE, 4, 0x00000002},{0x08D4, 2, 0x00000008},{0x08E8, 4, 0x00000007},
    {0x08EA, 4, 0x00000002},{0x08F0, 2, 0x00000008},{0x0904, 4, 0x00000008},{0x0906, 4, 0x00000002},{0x090C, 2, 0x00000008},
    {0x0920, 4, 0x00000009},{0x0922, 4, 0x00000002},{0x0928, 2, 0x00000008},{0x093C, 4, 0x0000000A},{0x093E, 4, 0x00000002},
    {0x0944, 2, 0x00000008},{0x0958, 4, 0x0000000B},{0x095A, 4, 0x00000002},{0x0960, 2, 0x00000008},{0x0974, 4, 0x0000000C},
    {0x0976, 4, 0x00000002},{0x097C, 2, 0x00000008},{0x0990, 4, 0x0000000D},{0x0992, 4, 0x00000002},{0x0998, 2, 0x00000008},
    {0x09AC, 4, 0x0000000E},{0x09AE, 4, 0x00000002},{0x09B4, 2, 0x00000008},{0x09C8, 4, 0x0000000F},{0x09CA, 4, 0x00000002},
    {0x09D0, 2, 0x00000008},{0x09E4, 4, 0x00000010},{0x09E6, 4, 0x00000002},{0x09EC, 2, 0x00000008},{0x0A00, 4, 0x00000011},
    {0x0A02, 4, 0x00000002},{0x0A08, 2, 0x00000008},{0x0A1C, 4, 0x00000012},{0x0A1E, 4, 0x00000002},{0x0A24, 2, 0x00000008},
    {0x0A38, 4, 0x00000013},{0x0A3A, 4, 0x00000002},{0x0A40, 2, 0x00000008},{0x0A56, 4, 0x00000002},{0x0A5C, 2, 0x00000009},
    {0x0A70, 4, 0x00000001},{0x0A72, 4, 0x00000002},{0x0A78, 2, 0x00000009},{0x0A8C, 4, 0x00000002},{0x0A8E, 4, 0x00000002},
    {0x0A94, 2, 0x00000009},{0x0AA8, 4, 0x00000003},{0x0AAA, 4, 0x00000002},{0x0AB0, 2, 0x00000009},{0x0AC4, 4, 0x00000004},
    {0x0AC6, 4, 0x00000002},{0x0ACC, 2, 0x00000009},{0x0AE0, 4, 0x00000005},{0x0AE2, 4, 0x00000002},{0x0AE8, 2, 0x00000009},
    {0x0AFC, 4, 0x00000006},{0x0AFE, 4, 0x00000002},{0x0B04, 2, 0x00000009},{0x0B18, 4, 0x00000007},{0x0B1A, 4, 0x00000002},
    {0x0B20, 2, 0x00000009},{0x0B34, 4, 0x00000008},{0x0B36, 4, 0x00000002},{0x0B3C, 2, 0x00000009},{0x0B50, 4, 0x00000009},
    {0x0B52, 4, 0x00000002},{0x0B58, 2, 0x00000009},{0x0B6C, 4, 0x0000000A},{0x0B6E, 4, 0x00000002},{0x0B74, 2, 0x00000009},
    {0x0B88, 4, 0x0000000B},{0x0B8A, 4, 0x00000002},{0x0B90, 2, 0x00000009},{0x0BA4, 4, 0x0000000C},{0x0BA6, 4, 0x00000002},
    {0x0BAC, 2, 0x00000009},{0x0BC0, 4, 0x0000000D},{0x0BC2, 4, 0x00000002},{0x0BC8, 2, 0x00000009},{0x0BDC, 4, 0x0000000E},
    {0x0BDE, 4, 0x00000002},{0x0BE4, 2, 0x00000009},{0x0BF8, 4, 0x0000000F},{0x0BFA, 4, 0x00000002},{0x0C00, 2, 0x00000009},
    {0x0C14, 4, 0x00000010},{0x0C16, 4, 0x00000002},{0x0C1C, 2, 0x00000009},{0x0C30, 4, 0x00000011},{0x0C32, 4, 0x00000002},
    {0x0C38, 2, 0x00000009},{0x0C4C, 4, 0x00000012},{0x0C4E, 4, 0x00000002},{0x0C54, 2, 0x00000009},{0x0C68, 4, 0x00000013},
    {0x0C6A, 4, 0x00000002},{0x0C70, 2, 0x00000009},{0x0C86, 4, 0x00000002},{0x0C8C, 2, 0x00000007},{0x0CA0, 4, 0x00000001},
    {0x0CA2, 4, 0x00000002},{0x0CA8, 2, 0x00000007},{0x0CBC, 4, 0x00000002},{0x0CBE, 4, 0x00000002},{0x0CC4, 2, 0x00000007},
    {0x0CD8, 4, 0x00000003},{0x0CDA, 4, 0x00000002},{0x0CE0, 2, 0x00000007},{0x0CF4, 4, 0x00000004},{0x0CF6, 4, 0x00000002},
    {0x0CFC, 2, 0x00000007},{0x0D10, 4, 0x00000005},{0x0D12, 4, 0x00000002},{0x0D18, 2, 0x00000007},{0x0D2C, 4, 0x00000006},
    {0x0D2E, 4, 0x00000002},{0x0D34, 2, 0x00000007},{0x0D48, 4, 0x00000007},{0x0D4A, 4, 0x00000002},{0x0D50, 2, 0x00000007},
    {0x0D64, 4, 0x00000008},{0x0D66, 4, 0x00000002},{0x0D6C, 2, 0x00000007},{0x0D80, 4, 0x00000009},{0x0D82, 4, 0x00000002},
    {0x0D88, 2, 0x00000007},{0x0D9C, 4, 0x0000000A},{0x0D9E, 4, 0x00000002},{0x0DA4, 2, 0x00000007},{0x0DB8, 4, 0x0000000B},
    {0x0DBA, 4, 0x00000002},{0x0DC0, 2, 0x00000007},{0x0DD4, 4, 0x0000000C},{0x0DD6, 4, 0x00000002},{0x0DDC, 2, 0x00000007},
    {0x0DF0, 4, 0x0000000D},{0x0DF2, 4, 0x00000002},{0x0DF8, 2, 0x00000007},{0x0E0C, 4, 0x0000000E},{0x0E0E, 4, 0x00000002},
    {0x0E14, 2, 0x00000007},{0x0E28, 4, 0x0000000F},{0x0E2A, 4, 0x00000002},{0x0E30, 2, 0x00000007},{0x0E44, 4, 0x00000010},
    {0x0E46, 4, 0x00000002},{0x0E4C, 2, 0x00000007},{0x0E60, 4, 0x00000011},{0x0E62, 4, 0x00000002},{0x0E68, 2, 0x00000007},
    {0x0E7C, 4, 0x00000012},{0x0E7E, 4, 0x00000002},{0x0E84, 2, 0x00000007},{0x0E98, 4, 0x00000013},{0x0E9A, 4, 0x00000002},
    {0x0EA0, 2, 0x00000007},{0x0EB6, 4, 0x00000002},{0x0EBC, 2, 0x00000001},{0x0ED0, 4, 0x00000001},{0x0ED2, 4, 0x00000002},
    {0x0ED8, 2, 0x00000001},{0x0EEC, 4, 0x00000002},{0x0EEE, 4, 0x00000002},{0x0EF4, 2, 0x00000001},{0x0F08, 4, 0x00000003},
    {0x0F0A, 4, 0x00000002},{0x0F10, 2, 0x00000001},{0x0F24, 4, 0x00000004},{0x0F26, 4, 0x00000002},{0x0F2C, 2, 0x00000001},
    {0x0F40, 4, 0x00000005},{0x0F42, 4, 0x00000002},{0x0F48, 2, 0x00000001},{0x0F5C, 4, 0x00000006},{0x0F5E, 4, 0x00000002},
    {0x0F64, 2, 0x00000001},{0x0F78, 4, 0x00000007},{0x0F7A, 4, 0x00000002},{0x0F80, 2, 0x00000001},{0x0F94, 4, 0x00000008},
    {0x0F96, 4, 0x00000002},{0x0F9C, 2, 0x00000001},{0x0FB0, 4, 0x00000009},{0x0FB2, 4, 0x00000002},{0x0FB8, 2, 0x00000001},
    {0x0FCC, 4, 0x0000000A},{0x0FCE, 4, 0x00000002},{0x0FD4, 2, 0x00000001},{0x0FE8, 4, 0x0000000B},{0x0FEA, 4, 0x00000002},
    {0x0FF0, 2, 0x00000001},{0x1004, 4, 0x0000000C},{0x1006, 4, 0x00000002},{0x100C, 2, 0x00000001},{0x1020, 4, 0x0000000D},
    {0x1022, 4, 0x00000002},{0x1028, 2, 0x00000001},{0x103C, 4, 0x0000000E},{0x103E, 4, 0x00000002},{0x1044, 2, 0x00000001},
    {0x1058, 4, 0x0000000F},{0x105A, 4, 0x00000002},{0x1060, 2, 0x00000001},{0x1074, 4, 0x00000010},{0x1076, 4, 0x00000002},
    {0x107C, 2, 0x00000001},{0x1090, 4, 0x00000011},{0x1092, 4, 0x00000002},{0x1098, 2, 0x00000001},{0x10AC, 4, 0x00000012},
    {0x10AE, 4, 0x00000002},{0x10B4, 2, 0x00000001},{0x10C8, 4, 0x00000013},{0x10CA, 4, 0x00000002},{0x10D0, 2, 0x00000001},
    {0x10E6, 4, 0x00000002},{0x10EC, 4, 0x00000002},{0x1100, 4, 0x00000001},{0x1102, 4, 0x00000002},{0x1108, 4, 0x00000002},
    {0x111C, 4, 0x00000002},{0x111E, 4, 0x00000002},{0x1124, 4, 0x00000002},{0x1138, 4, 0x00000003},{0x113A, 4, 0x00000002},
    {0x1140, 4, 0x00000002},{0x1154, 4, 0x00000004},{0x1156, 4, 0x00000002},{0x115C, 4, 0x00000002},{0x1170, 4, 0x00000005},
    {0x1172, 4, 0x00000002},{0x1178, 4, 0x00000002},{0x118C, 4, 0x00000006},{0x118E, 4, 0x00000002},{0x1194, 4, 0x00000002},
    {0x11A8, 4, 0x00000007},{0x11AA, 4, 0x00000002},{0x11B0, 4, 0x00000002},{0x11C4, 4, 0x00000008},{0x11C6, 4, 0x00000002},
    {0x11CC, 4, 0x00000002},{0x11E0, 4, 0x00000009},{0x11E2, 4, 0x00000002},{0x11E8, 4, 0x00000002},{0x11FC, 4, 0x0000000A},
    {0x11FE, 4, 0x00000002},{0x1204, 4, 0x00000002},{0x1218, 4, 0x0000000B},{0x121A, 4, 0x00000002},{0x1220, 4, 0x00000002},
    {0x1234, 4, 0x0000000C},{0x1236, 4, 0x00000002},{0x123C, 4, 0x00000002},{0x1250, 4, 0x0000000D},{0x1252, 4, 0x00000002},
    {0x1258, 4, 0x00000002},{0x126C, 4, 0x0000000E},{0x126E, 4, 0x00000002},{0x1274, 4, 0x00000002},{0x1288, 4, 0x0000000F},
    {0x128A, 4, 0x00000002},{0x1290, 4, 0x00000002},{0x12A4, 4, 0x00000010},{0x12A6, 4, 0x00000002},{0x12AC, 4, 0x00000002},
    {0x12C0, 4, 0x00000011},{0x12C2, 4, 0x00000002},{0x12C8, 4, 0x00000002},{0x12DC, 4, 0x00000012},{0x12DE, 4, 0x00000002},
    {0x12E4, 4, 0x00000002},{0x12F8, 4, 0x00000013},{0x12FA, 4, 0x00000002},{0x1300, 4, 0x00000002},{0x1316, 4, 0x00000002},
    {0x131C, 2, 0x00000003},{0x1330, 4, 0x00000001},{0x1332, 4, 0x00000002},{0x1338, 2, 0x00000003},{0x134C, 4, 0x00000002},
    {0x134E, 4, 0x00000002},{0x1354, 2, 0x00000003},{0x1368, 4, 0x00000003},{0x136A, 4, 0x00000002},{0x1370, 2, 0x00000003},
    {0x1384, 4, 0x00000004},{0x1386, 4, 0x00000002},{0x138C, 2, 0x00000003},{0x13A0, 4, 0x00000005},{0x13A2, 4, 0x00000002},
    {0x13A8, 2, 0x00000003},{0x13BC, 4, 0x00000006},{0x13BE, 4, 0x00000002},{0x13C4, 2, 0x00000003},{0x13D8, 4, 0x00000007},
    {0x13DA, 4, 0x00000002},{0x13E0, 2, 0x00000003},{0x13F4, 4, 0x00000008},{0x13F6, 4, 0x00000002},{0x13FC, 2, 0x00000003},
    {0x1410, 4, 0x00000009},{0x1412, 4, 0x00000002},{0x1418, 2, 0x00000003},{0x142C, 4, 0x0000000A},{0x142E, 4, 0x00000002},
    {0x1434, 2, 0x00000003},{0x1448, 4, 0x0000000B},{0x144A, 4, 0x00000002},{0x1450, 2, 0x00000003},{0x1464, 4, 0x0000000C},
    {0x1466, 4, 0x00000002},{0x146C, 2, 0x00000003},{0x1480, 4, 0x0000000D},{0x1482, 4, 0x00000002},{0x1488, 2, 0x00000003},
    {0x149C, 4, 0x0000000E},{0x149E, 4, 0x00000002},{0x14A4, 2, 0x00000003},{0x14B8, 4, 0x0000000F},{0x14BA, 4, 0x00000002},
    {0x14C0, 2, 0x00000003},{0x14D4, 4, 0x00000010},{0x14D6, 4, 0x00000002},{0x14DC, 2, 0x00000003},{0x14F0, 4, 0x00000011},
    {0x14F2, 4, 0x00000002},{0x14F8, 2, 0x00000003},{0x150C, 4, 0x00000012},{0x150E, 4, 0x00000002},{0x1514, 2, 0x00000003},
    {0x1528, 4, 0x00000013},{0x152A, 4, 0x00000002},{0x1530, 2, 0x00000003},{0x1546, 4, 0x00000002},{0x154C, 2, 0x00000006},
    {0x1560, 4, 0x00000001},{0x1562, 4, 0x00000002},{0x1568, 2, 0x00000006},{0x157C, 4, 0x00000002},{0x157E, 4, 0x00000002},
    {0x1584, 2, 0x00000006},{0x1598, 4, 0x00000003},{0x159A, 4, 0x00000002},{0x15A0, 2, 0x00000006},{0x15B4, 4, 0x00000004},
    {0x15B6, 4, 0x00000002},{0x15BC, 2, 0x00000006},{0x15D0, 4, 0x00000005},{0x15D2, 4, 0x00000002},{0x15D8, 2, 0x00000006},
    {0x15EC, 4, 0x00000006},{0x15EE, 4, 0x00000002},{0x15F4, 2, 0x00000006},{0x1608, 4, 0x00000007},{0x160A, 4, 0x00000002},
    {0x1610, 2, 0x00000006},{0x1624, 4, 0x00000008},{0x1626, 4, 0x00000002},{0x162C, 2, 0x00000006},{0x1640, 4, 0x00000009},
    {0x1642, 4, 0x00000002},{0x1648, 2, 0x00000006},{0x165C, 4, 0x0000000A},{0x165E, 4, 0x00000002},{0x1664, 2, 0x00000006},
    {0x1678, 4, 0x0000000B},{0x167A, 4, 0x00000002},{0x1680, 2, 0x00000006},{0x1694, 4, 0x0000000C},{0x1696, 4, 0x00000002},
    {0x169C, 2, 0x00000006},{0x16B0, 4, 0x0000000D},{0x16B2, 4, 0x00000002},{0x16B8, 2, 0x00000006},{0x16CC, 4, 0x0000000E},
    {0x16CE, 4, 0x00000002},{0x16D4, 2, 0x00000006},{0x16E8, 4, 0x0000000F},{0x16EA, 4, 0x00000002},{0x16F0, 2, 0x00000006},
    {0x1704, 4, 0x00000010},{0x1706, 4, 0x00000002},{0x170C, 2, 0x00000006},{0x1720, 4, 0x00000011},{0x1722, 4, 0x00000002},
    {0x1728, 2, 0x00000006},{0x173C, 4, 0x00000012},{0x173E, 4, 0x00000002},{0x1744, 2, 0x00000006},{0x1758, 4, 0x00000013},
    {0x175A, 4, 0x00000002},{0x1760, 2, 0x00000006},{0x1776, 4, 0x00000002},{0x177C, 2, 0x00000005},{0x1790, 4, 0x00000001},
    {0x1792, 4, 0x00000002},{0x1798, 2, 0x00000005},{0x17AC, 4, 0x00000002},{0x17AE, 4, 0x00000002},{0x17B4, 2, 0x00000005},
    {0x17C8, 4, 0x00000003},{0x17CA, 4, 0x00000002},{0x17D0, 2, 0x00000005},{0x17E4, 4, 0x00000004},{0x17E6, 4, 0x00000002},
    {0x17EC, 2, 0x00000005},{0x1800, 4, 0x00000005},{0x1802, 4, 0x00000002},{0x1808, 2, 0x00000005},{0x181C, 4, 0x00000006},
    {0x181E, 4, 0x00000002},{0x1824, 2, 0x00000005},{0x1838, 4, 0x00000007},{0x183A, 4, 0x00000002},{0x1840, 2, 0x00000005},
    {0x1854, 4, 0x00000008},{0x1856, 4, 0x00000002},{0x185C, 2, 0x00000005},{0x1870, 4, 0x00000009},{0x1872, 4, 0x00000002},
    {0x1878, 2, 0x00000005},{0x188C, 4, 0x0000000A},{0x188E, 4, 0x00000002},{0x1894, 2, 0x00000005},{0x18A8, 4, 0x0000000B},
    {0x18AA, 4, 0x00000002},{0x18B0, 2, 0x00000005},{0x18C4, 4, 0x0000000C},{0x18C6, 4, 0x00000002},{0x18CC, 2, 0x00000005},
    {0x18E0, 4, 0x0000000D},{0x18E2, 4, 0x00000002},{0x18E8, 2, 0x00000005},{0x18FC, 4, 0x0000000E},{0x18FE, 4, 0x00000002},
    {0x1904, 2, 0x00000005},{0x1918, 4, 0x0000000F},{0x191A, 4, 0x00000002},{0x1920, 2, 0x00000005},{0x1934, 4, 0x00000010},
    {0x1936, 4, 0x00000002},{0x193C, 2, 0x00000005},{0x1950, 4, 0x00000011},{0x1952, 4, 0x00000002},{0x1958, 2, 0x00000005},
    {0x196C, 4, 0x00000012},{0x196E, 4, 0x00000002},{0x1974, 2, 0x00000005},{0x1988, 4, 0x00000013},{0x198A, 4, 0x00000002},
    {0x1990, 2, 0x00000005},{0x19A6, 4, 0x00000002},{0x19AC, 2, 0x00000004},{0x19C0, 4, 0x00000001},{0x19C2, 4, 0x00000002},
    {0x19C8, 2, 0x00000004},{0x19DC, 4, 0x00000002},{0x19DE, 4, 0x00000002},{0x19E4, 2, 0x00000004},{0x19F8, 4, 0x00000003},
    {0x19FA, 4, 0x00000002},{0x1A00, 2, 0x00000004},{0x1A14, 4, 0x00000004},{0x1A16, 4, 0x00000002},{0x1A1C, 2, 0x00000004},
    {0x1A30, 4, 0x00000005},{0x1A32, 4, 0x00000002},{0x1A38, 2, 0x00000004},{0x1A4C, 4, 0x00000006},{0x1A4E, 4, 0x00000002},
    {0x1A54, 2, 0x00000004},{0x1A68, 4, 0x00000007},{0x1A6A, 4, 0x00000002},{0x1A70, 2, 0x00000004},{0x1A84, 4, 0x00000008},
    {0x1A86, 4, 0x00000002},{0x1A8C, 2, 0x00000004},{0x1AA0, 4, 0x00000009},{0x1AA2, 4, 0x00000002},{0x1AA8, 2, 0x00000004},
    {0x1ABC, 4, 0x0000000A},{0x1ABE, 4, 0x00000002},{0x1AC4, 2, 0x00000004},{0x1AD8, 4, 0x0000000B},{0x1ADA, 4, 0x00000002},
    {0x1AE0, 2, 0x00000004},{0x1AF4, 4, 0x0000000C},{0x1AF6, 4, 0x00000002},{0x1AFC, 2, 0x00000004},{0x1B10, 4, 0x0000000D},
    {0x1B12, 4, 0x00000002},{0x1B18, 2, 0x00000004},{0x1B2C, 4, 0x0000000E},{0x1B2E, 4, 0x00000002},{0x1B34, 2, 0x00000004},
    {0x1B48, 4, 0x0000000F},{0x1B4A, 4, 0x00000002},{0x1B50, 2, 0x00000004},{0x1B64, 4, 0x00000010},{0x1B66, 4, 0x00000002},
    {0x1B6C, 2, 0x00000004},{0x1B80, 4, 0x00000011},{0x1B82, 4, 0x00000002},{0x1B88, 2, 0x00000004},{0x1B9C, 4, 0x00000012},
    {0x1B9E, 4, 0x00000002},{0x1BA4, 2, 0x00000004},{0x1BB8, 4, 0x00000013},{0x1BBA, 4, 0x00000002},{0x1BC0, 2, 0x00000004},
    {0x1BD6, 4, 0x00000002},{0x1BDC, 2, 0x0000000B},{0x1BF0, 4, 0x00000001},{0x1BF2, 4, 0x00000002},{0x1BF8, 2, 0x0000000B},
    {0x1C0C, 4, 0x00000002},{0x1C0E, 4, 0x00000002},{0x1C14, 2, 0x0000000B},{0x1C28, 4, 0x00000003},{0x1C2A, 4, 0x00000002},
    {0x1C30, 2, 0x0000000B},{0x1C44, 4, 0x00000004},{0x1C46, 4, 0x00000002},{0x1C4C, 2, 0x0000000B},{0x1C60, 4, 0x00000005},
    {0x1C62, 4, 0x00000002},{0x1C68, 2, 0x0000000B},{0x1C7C, 4, 0x00000006},{0x1C7E, 4, 0x00000002},{0x1C84, 2, 0x0000000B},
    {0x1C98, 4, 0x00000007},{0x1C9A, 4, 0x00000002},{0x1CA0, 2, 0x0000000B},{0x1CB4, 4, 0x00000008},{0x1CB6, 4, 0x00000002},
    {0x1CBC, 2, 0x0000000B},{0x1CD0, 4, 0x00000009},{0x1CD2, 4, 0x00000002},{0x1CD8, 2, 0x0000000B},{0x1CEC, 4, 0x0000000A},
    {0x1CEE, 4, 0x00000002},{0x1CF4, 2, 0x0000000B},{0x1D08, 4, 0x0000000B},{0x1D0A, 4, 0x00000002},{0x1D10, 2, 0x0000000B},
    {0x1D24, 4, 0x0000000C},{0x1D26, 4, 0x00000002},{0x1D2C, 2, 0x0000000B},{0x1D40, 4, 0x0000000D},{0x1D42, 4, 0x00000002},
    {0x1D48, 2, 0x0000000B},{0x1D5C, 4, 0x0000000E},{0x1D5E, 4, 0x00000002},{0x1D64, 2, 0x0000000B},{0x1D78, 4, 0x0000000F},
    {0x1D7A, 4, 0x00000002},{0x1D80, 2, 0x0000000B},{0x1D94, 4, 0x00000010},{0x1D96, 4, 0x00000002},{0x1D9C, 2, 0x0000000B},
    {0x1DB0, 4, 0x00000011},{0x1DB2, 4, 0x00000002},{0x1DB8, 2, 0x0000000B},{0x1DCC, 4, 0x00000012},{0x1DCE, 4, 0x00000002},
    {0x1DD4, 2, 0x0000000B},{0x1DE8, 4, 0x00000013},{0x1DEA, 4, 0x00000002},{0x1DF0, 2, 0x0000000B},
};


// The 265 entity index-list entries (dword_2073134[1..265]); each is an
// offset from the pool base (dword_2120420).  Index 0 is unused (zero).
static const unsigned int sEntityIndexOffsets[265] =
{
    0x0000u,0x001Cu,0x0038u,0x0070u,0x0054u,0x008Cu,0x0118u,0x0134u,0x00C4u,0x00E0u,
    0x00A8u,0x00FCu,0x039Cu,0x0188u,0x01A4u,0x01C0u,0x01DCu,0x0348u,0x0380u,0x024Cu,
    0x0268u,0x0284u,0x02A0u,0x02BCu,0x02D8u,0x02F4u,0x0310u,0x0214u,0x0230u,0x03B8u,
    0x03D4u,0x03F0u,0x040Cu,0x0428u,0x0444u,0x0460u,0x047Cu,0x0498u,0x04B4u,0x04D0u,
    0x04ECu,0x0508u,0x0524u,0x0540u,0x055Cu,0x0C78u,0x0EA8u,0x10D8u,0x1308u,0x1768u,
    0x1538u,0x0818u,0x0A48u,0x1998u,0x05E8u,0x1BC8u,0x0C94u,0x0EC4u,0x10F4u,0x1324u,
    0x1784u,0x1554u,0x0834u,0x0A64u,0x19B4u,0x0604u,0x1BE4u,0x0CB0u,0x0EE0u,0x1110u,
    0x1340u,0x17A0u,0x1570u,0x0850u,0x0A80u,0x19D0u,0x0620u,0x1C00u,0x0CCCu,0x0EFCu,
    0x112Cu,0x135Cu,0x17BCu,0x158Cu,0x086Cu,0x0A9Cu,0x19ECu,0x063Cu,0x1C1Cu,0x0CE8u,
    0x0F18u,0x1148u,0x1378u,0x17D8u,0x15A8u,0x0888u,0x0AB8u,0x1A08u,0x0658u,0x1C38u,
    0x0D04u,0x0F34u,0x1164u,0x1394u,0x17F4u,0x15C4u,0x08A4u,0x0AD4u,0x1A24u,0x0674u,
    0x1C54u,0x0D20u,0x0F50u,0x1180u,0x13B0u,0x1810u,0x15E0u,0x08C0u,0x0AF0u,0x1A40u,
    0x0690u,0x1C70u,0x0D3Cu,0x0F6Cu,0x119Cu,0x13CCu,0x182Cu,0x15FCu,0x08DCu,0x0B0Cu,
    0x1A5Cu,0x06ACu,0x1C8Cu,0x0D58u,0x0F88u,0x11B8u,0x13E8u,0x1848u,0x1618u,0x08F8u,
    0x0B28u,0x1A78u,0x06C8u,0x1CA8u,0x0D74u,0x0FA4u,0x11D4u,0x1404u,0x1864u,0x1634u,
    0x0914u,0x0B44u,0x1A94u,0x06E4u,0x1CC4u,0x0D90u,0x0FC0u,0x11F0u,0x1420u,0x1880u,
    0x1650u,0x0930u,0x0B60u,0x1AB0u,0x0700u,0x1CE0u,0x0DACu,0x0FDCu,0x120Cu,0x143Cu,
    0x189Cu,0x166Cu,0x094Cu,0x0B7Cu,0x1ACCu,0x071Cu,0x1CFCu,0x0DC8u,0x0FF8u,0x1228u,
    0x1458u,0x18B8u,0x1688u,0x0968u,0x0B98u,0x1AE8u,0x0738u,0x1D18u,0x0DE4u,0x1014u,
    0x1244u,0x1474u,0x18D4u,0x16A4u,0x0984u,0x0BB4u,0x1B04u,0x0754u,0x1D34u,0x0E00u,
    0x1030u,0x1260u,0x1490u,0x18F0u,0x16C0u,0x09A0u,0x0BD0u,0x1B20u,0x0770u,0x1D50u,
    0x0E1Cu,0x104Cu,0x127Cu,0x14ACu,0x190Cu,0x16DCu,0x09BCu,0x0BECu,0x1B3Cu,0x078Cu,
    0x1D6Cu,0x0E38u,0x1068u,0x1298u,0x14C8u,0x1928u,0x16F8u,0x09D8u,0x0C08u,0x1B58u,
    0x07A8u,0x1D88u,0x0E54u,0x1084u,0x12B4u,0x14E4u,0x1944u,0x1714u,0x09F4u,0x0C24u,
    0x1B74u,0x07C4u,0x1DA4u,0x0E70u,0x10A0u,0x12D0u,0x1500u,0x1960u,0x1730u,0x0A10u,
    0x0C40u,0x1B90u,0x07E0u,0x1DC0u,0x0E8Cu,0x10BCu,0x12ECu,0x151Cu,0x197Cu,0x174Cu,
    0x0A2Cu,0x0C5Cu,0x1BACu,0x07FCu,0x1DDCu
};

static int BuildGraphicsEntityPool(void)
{
    BYTE *pool = (BYTE *)g_dword_2120420;

    // Pool field initialisation: apply the non-zero field writes (the pool
    // was just zeroed by the caller).  Byte-level copy: some of the
    // original dword writes are unaligned.
    DWORD i;
    for (i = 0; i < sizeof(sPoolFieldWrites) / sizeof(sPoolFieldWrites[0]); i++)
        memcpy(&pool[sPoolFieldWrites[i].off], &sPoolFieldWrites[i].val,
               (size_t)sPoolFieldWrites[i].sz);

    // Entity index list: slot i+1 -> pool + sEntityIndexOffsets[i].
    for (i = 0; i < 265; i++)
        g_dword_2073134[i + 1] = &pool[sEntityIndexOffsets[i]];

    // Entity count (last valid index).
    g_dword_2063134 = 265;
    return 0;
}

// ============================================================
//  RegisterGraphicsEntities  (0x18D04D0 - 0x18D195E)  -- register the
//  frontend graphics-entity descriptors (built by BuildGraphicsEntityPool)
//  into the per-object lists of the graphics-entity object pool (0x211A408)
//  and append each newly-registered descriptor to the dirty list
//  (dword_2073940 / count dword_2073938).
//  [NOT byte-identical] refs the high-VA object pool (0x211A408), the
//  descriptor pool (0x2120420), the dirty list (dword_2073940) and the rdata
//  source values (0x1D9DF8C..0x1D9E0CC) at their original addresses.  No
//  function calls (pure data registration): a straight-line run of 20
//  descriptors, a 4x4 do-while over 16 descriptors, a 20x9 second loop over
//  the descriptor tables, and a final 8-descriptor tail.
//
//  Each descriptor is a 28-byte record in the descriptor pool:
//     +0x00  ptr (self: the record base, stored in the object list / dirty list)
//     +0x04  key   (compared to the expected value; written to expected)
//     +0x08  mask  (OR'd with the object's mask source)
//     +0x0E  idx   (index byte into the object pool)
//     +0x18  flag  (one-shot "already registered" byte)
//  A descriptor is (re)registered when its key != expected: if
//  (object.maskSrc & mask) == 0 the {ptr, key} entry is appended to the
//  object's list (object.maskSrc is NOT modified, only the descriptor's mask
//  field accumulates it), the key is set to expected, and if the flag was
//  clear the ptr is pushed onto the dirty list and the flag set.
//
//  The object pool is only referenced via indices 0..2 at run time, so the
//  {ptr,key} list never overflows (max 112 entries observed).  Return value
//  (the last descriptor's object base) is discarded by the sole caller
//  ResetGraphicsEntities, so 0 is returned.
// ============================================================
static void RegGraphicsEntity(BYTE *pool, int off, DWORD expected)
{
    BYTE *rec = pool + off;
    DWORD key = *(DWORD *)(rec + 4);
    if (key != expected)
    {
        F3GraphicsEntityObj *obj = &g_objPool[rec[14]];   // idx is a byte < 256
        DWORD maskSrc = obj->maskSrc;
        DWORD mask    = *(DWORD *)(rec + 8);
        if ((maskSrc & mask) == 0)
        {
            *(DWORD *)(rec + 8) = maskSrc | mask;
            int c = (int)obj->count;
            obj->list[c * 2]     = (DWORD)rec;
            obj->list[c * 2 + 1] = key;
            obj->count = (DWORD)(c + 1);
        }
        *(DWORD *)(rec + 4) = expected;
        if (rec[24] == 0)
        {
            g_dword_2073940[g_dword_2073938] = (DWORD)rec;
            rec[24] = 1;
            g_dword_2073938++;
        }
    }
}

static int RegisterGraphicsEntities(void)
{
    BYTE *pool = (BYTE *)g_dword_2120420;

    // Straight-line descriptors (order == the original's execution order).
    RegGraphicsEntity(pool, 0x0054, 1);             // 0x2120474
    RegGraphicsEntity(pool, 0x0038, 1);             // 0x2120458
    RegGraphicsEntity(pool, 0x0070, 4);             // 0x2120490  (dword_1D9E004)
    RegGraphicsEntity(pool, 0x0000, 3);             // 0x2120420  (dword_1D9E0C0)
    RegGraphicsEntity(pool, 0x00E0, 0);             // 0x2120500
    RegGraphicsEntity(pool, 0x00FC, 0x80);          // 0x212051C
    RegGraphicsEntity(pool, 0x00A8, 8);             // 0x21204C8  (dword_1D9DFF4)
    RegGraphicsEntity(pool, 0x0118, 2);             // 0x2120538  (dword_1D9E088)
    RegGraphicsEntity(pool, 0x0134, 1);             // 0x2120554  (dword_1D9E084)
    RegGraphicsEntity(pool, 0x008C, 3);             // 0x21204AC  (dword_1D9E0CC)
    RegGraphicsEntity(pool, 0x00C4, 0);             // 0x21204E4
    RegGraphicsEntity(pool, 0x001C, 15);            // 0x212043C
    RegGraphicsEntity(pool, 0x0214, 0);             // 0x2120634
    RegGraphicsEntity(pool, 0x0230, 0);             // 0x2120650
    RegGraphicsEntity(pool, 0x0188, 0);             // 0x21205A8
    RegGraphicsEntity(pool, 0x01A4, 0x42800000);    // 0x21205C4
    RegGraphicsEntity(pool, 0x01C0, 0x3F800000);    // 0x21205E0
    RegGraphicsEntity(pool, 0x01DC, 0x42800000);    // 0x21205FC
    RegGraphicsEntity(pool, 0x0348, 1);             // 0x2120768  (dword_1D9E050)
    RegGraphicsEntity(pool, 0x0380, 0xFFFFFFFF);    // 0x21207A0

    // Do-while: 4 iterations x 112-byte blocks == 16 contiguous 28-byte
    // descriptors starting at 0x21207D8 (expected key 0 for all).
    RegGraphicsEntity(pool, 0x03B8, 0);
    RegGraphicsEntity(pool, 0x03D4, 0);
    RegGraphicsEntity(pool, 0x03F0, 0);
    RegGraphicsEntity(pool, 0x040C, 0);
    RegGraphicsEntity(pool, 0x0428, 0);
    RegGraphicsEntity(pool, 0x0444, 0);
    RegGraphicsEntity(pool, 0x0460, 0);
    RegGraphicsEntity(pool, 0x047C, 0);
    RegGraphicsEntity(pool, 0x0498, 0);
    RegGraphicsEntity(pool, 0x04B4, 0);
    RegGraphicsEntity(pool, 0x04D0, 0);
    RegGraphicsEntity(pool, 0x04EC, 0);
    RegGraphicsEntity(pool, 0x0508, 0);
    RegGraphicsEntity(pool, 0x0524, 0);
    RegGraphicsEntity(pool, 0x0540, 0);
    RegGraphicsEntity(pool, 0x055C, 0);

    // Second loop: 20 iterations x 9 descriptor tables.  The iteration
    // offset is 28*i for i<16 and 28*i+0x1A5C for i>=16 (the 4 high blocks).
    int i;
    for (i = 0; i < 20; i++)
    {
        int off = 28 * i + (i >= 16 ? 0x1A5C : 0);
        RegGraphicsEntity(pool, 0x1538 + off, 2);   // 0x2121958 (dword_1D9E03C)
        RegGraphicsEntity(pool, 0x1768 + off, 2);   // 0x2121B88 (dword_1D9E03C)
        RegGraphicsEntity(pool, 0x0EA8 + off, 3);   // 0x21212C8 (dword_1D9DF8C)
        RegGraphicsEntity(pool, 0x10D8 + off, 3);   // 0x21214F8 (dword_1D9DF8C)
        RegGraphicsEntity(pool, 0x1308 + off, 3);   // 0x2121728 (dword_1D9DF8C)
        RegGraphicsEntity(pool, 0x0818 + off, 0);   // 0x2120C38 (xmm1 == 0)
        RegGraphicsEntity(pool, 0x0C78 + off, 2);   // 0x2121098 (dword_1D9E048)
        RegGraphicsEntity(pool, 0x05E8 + off, 1);   // 0x2120A08
        RegGraphicsEntity(pool, 0x1998 + off, 0);   // 0x2121DB8
    }

    // Tail descriptors.
    RegGraphicsEntity(pool, 0x024C, 0);             // 0x212066C
    RegGraphicsEntity(pool, 0x0268, 1);             // 0x2120688  (dword_1D9E064)
    RegGraphicsEntity(pool, 0x0284, 1);             // 0x21206A4  (dword_1D9E064)
    RegGraphicsEntity(pool, 0x02A0, 1);             // 0x21206C0  (dword_1D9E064)
    RegGraphicsEntity(pool, 0x02BC, 8);             // 0x21206DC  (dword_1D9E034)
    RegGraphicsEntity(pool, 0x02D8, 0);             // 0x21206F8
    RegGraphicsEntity(pool, 0x02F4, 0xFFFFFFFF);    // 0x2120714
    RegGraphicsEntity(pool, 0x0310, 0xFFFFFFFF);    // 0x2120730

    return 0;   // original returns the last descriptor's object base (ignored)
}

// ============================================================
//  SetGraphicsProperty  (sub_5A3080, 0x5A3080 - 0x5A30C6)  -- record a
//  type-2 frontend graphics-entity property value in the per-(slot,code)
//  value table and, on change, notify the device.
//  [NOT byte-identical] refs the high-VA globals device object
//  (dword_2075F54) and the value table (dword_1DB4F58) at their original
//  addresses, and null-guards the device vtable dereference (the original
//  faults on an unbound device).
//
//  int SetGraphicsProperty(int value, unsigned int slot, int code)
//
//  slot is the entity id (a full WORD; a value >= 0x101 wraps by -241 for the
//  table write, matching the device-slot tables in worker.cpp), code is the
//  sub-field index.  Behavior:
//    1. If the compare slot table[16*slot + code] already equals value,
//       return 0.
//    2. Else write table[16*slot' + code] = value (slot' = slot if slot <
//       0x101 else slot - 241) and return the device's property setter, device
//       vtable slot 69 (offset 0x114): vt[69](device, slot, code, value) with
//       the device object as the first stack argument.
//
//  Called from the type-2 branch of SyncGraphicsEntities below (and, in the
//  original, from the sibling committers sub_18D0360 / sub_18D03E0).  Returns
//  the device-method result (ignored by the caller here).
// ============================================================
static int SetGraphicsProperty(int value, unsigned int slot, int code)
{
    void *dev = g_dword_2075F54;
    unsigned int cmpIdx = 16u * slot + (unsigned)code;
    if (g_dword_1DB4F58[cmpIdx] == (DWORD)value)
        return 0;
    unsigned int writeSlot = (slot >= 0x101) ? (slot - 241) : slot;
    g_dword_1DB4F58[16u * writeSlot + (unsigned)code] = (DWORD)value;
    int result = 0;
    if (dev != 0)   // null-guard; the original would fault pre-device
        result = ((int (STDMETHODCALLTYPE *)(void *, unsigned int, int, int))
            (*(void ***)dev)[69])(dev, slot, code, value);
    return result;
}


// ============================================================
//  SyncGraphicsEntities  (sub_18D02E0, 0x18D02E0 - 0x18D0357)  -- commit
//  every frontend graphics-entity descriptor's value to its device table and
//  notify the device of any change.
//  [NOT byte-identical] refs the high-VA globals the entity index list
//  (dword_2073138), the pool count (dword_2063134), the device object
//  (dword_2075F54), the type-1 value table (dword_1DB4B58) and the
//  dirty-registration counter (dword_2073938) at their original addresses,
//  makes a relative call to SetGraphicsProperty (sub_5A3080), and
//  null-guards the device vtable dereference (the original faults on an
//  unbound device).
//
//  int SyncGraphicsEntities(void)
//
//  The index list (dword_2073138 == g_dword_2073134 + 1) is 0-indexed in the
//  original, so entity k sits at g_dword_2073134[k + 1]; iterate k = 0..
//  count-1.  For each entity, keyed by the descriptor's type byte (+0x0E):
//    - type 1: if the type-1 table slot (+0x14) differs from the descriptor
//      value (+0x04), write it and notify the device, device vtable slot 57
//      (offset 0xE4): vt[57](device, index, value).
//    - type 2: record the value through SetGraphicsProperty (the per- (slot,
//      code) table + device vtable slot 69).
//    In every case clear the descriptor's dirty byte (+0x18) and copy the
//    value (+0x04) into the applied-value slot (+0x00).  Finally clear the
//    dirty-registration counter (dword_2073938).
//
//  Tail-called / called from ResetGraphicsEntities (0x18D1960) and, in the
//  original, sub_19CE6E0 (end) and sub_19D8510 (per-frame commit).  Returns a
//  value the callers ignore (the original returns a leftover loop EAX), so 0.
//  Replaces the sub_18D02E0 no-op stub that only cleared the counter.
// ============================================================
static int SyncGraphicsEntities(void)
{
    DWORD count = g_dword_2063134;
    DWORD i;
    for (i = 1; i <= count; i++)
    {
        BYTE  *d     = (BYTE *)g_dword_2073134[i];
        int    type  = d[0x0E];
        DWORD  value = *(DWORD *)(d + 0x04);
        DWORD  index = *(DWORD *)(d + 0x14);
        d[0x18] = 0;
        if (type == 1)
        {
            if (g_dword_1DB4B58[index] != value)
            {
                g_dword_1DB4B58[index] = value;
                if (g_dword_2075F54 != 0)   // null-guard; fault pre-device
                    ((void (STDMETHODCALLTYPE *)(void *, DWORD, DWORD))
                        (*(void ***)g_dword_2075F54)[57])(g_dword_2075F54, index, value);
            }
        }
        else if (type == 2)
        {
            SetGraphicsProperty((int)value, (unsigned)(*(unsigned short *)(d + 0x0C)),
                                (int)index);
        }
        *(DWORD *)d = value;
    }
    g_dword_2073938 = 0;
    return 0;
}


// ============================================================
//  ResetGraphicsEntities  (0x18D1960 - 0x18D19AE)  -- reset and rebuild the
//  frontend graphics-entity pool and rebind it to the device.
//  [NOT byte-identical] placement-dependent (relative calls to the
//  graphics-entity subsystem callees BuildGraphicsEntityPool /
//  RegisterGraphicsEntities / SyncGraphicsEntities
//  below and the memset IAT slot) and refs the high-VA globals (the
//  dword_2120420 pool, the dword_2073938 / dword_2063134 counters, byte_211C402,
//  dword_2075F54, byte_2075F4D) at their original addresses.
//
//  Flow (exactly the original 78-byte body):
//    1. memset(&dword_2120420, 0, 0x1DF8)  -- zero the entity pool.
//    2. dword_2073938 = 0; dword_2063134 = 0;  -- reset the two counters.
//    3. BuildGraphicsEntityPool();  -- rebuild the pool + index list.
//    4. byte_211C402 = 3;  -- set the subsystem state.
//    5. dword_2075F54 = device;  -- bind the device object.
//    6. byte_2075F4D = 0;  -- clear the sync flag.
//    7. RegisterGraphicsEntities();  -- register the dirty entities.
//    8. return SyncGraphicsEntities();  -- sync/commit the entities to the
//       device (tail-called in the original).
//
//  Called by ResetGraphicsSurfaces (0x18E6D40) with the current device object
//  (dword_1E2EEF4) as the argument.  The return value is forwarded from the
//  tail-called sync step (SyncGraphicsEntities) and ignored by the caller.  Replaces
//  the sub_18D1960 no-op stub in ResetGraphicsSurfaces.
// ============================================================
static int ResetGraphicsEntities(void *device)
{
    memset(&g_dword_2120420, 0, 0x1DF8);
    g_dword_2073938 = 0;
    g_dword_2063134 = 0;
    BuildGraphicsEntityPool();
    g_byte_211C402  = 3;
    g_dword_2075F54 = device;
    g_byte_2075F4D  = 0;
    RegisterGraphicsEntities();
    return SyncGraphicsEntities();
}


extern void ResetGraphicsSurfaces(void)
{
    int  flags = 0;
    BOOL fmt   = 0;

    ResetGraphicsEntities(g_dword_1E2EEF4);
    ReRegisterGraphicsState();
    flags = g_byte_2075F05 != 0 ? 0x200 : 0;
    fmt   = (g_byte_2075F05 == 0);

    // Create a 1x1 texture (texture-table row 2) into the global CTexture
    // record off_1DB12F8 (CreateTexture, 0x18D33B0).
    unsigned int texDims[2] = { 1, 1 };
    unsigned int texIndex   = 2;
    CreateTexture((void *)g_off_1DB12F8, texDims, /*mips*/1, &texIndex,
                  flags, fmt);

    // {2, fmt, 1, 1, extra} record reused in place as the near-black clear
    // color {0, fmt, 1, 1} once the first element is zeroed.
    int rec[5] = { 2, fmt, 1, 1, 0 };

    F3CsurfaceSlot slot;
    slot.vt = 0; slot.surface = 0; slot.type = 0;
    slot.fmtInfo[0] = slot.fmtInfo[1] = slot.fmtInfo[2] = slot.fmtInfo[3] = slot.fmtInfo[4] = 0;

    rec[0] = 0;
    F3CsurfaceSlot *v1 = RefreshCsurfaceSlot(&slot, g_off_1DB12F8, /*slot*/0);
    ClearCsurface(rec, v1);
    if (slot.surface != 0)
        ((ULONG (STDMETHODCALLTYPE *)(void *))((void **)(*(void **)slot.surface))[2])(slot.surface);

    int csurfDims[3] = { 1, 1, 1 };
    CreateCsurface(flags, fmt, csurfDims, /*index*/2);
    if (g_dword_1DB1318 != 0)
    {
        ((ULONG (STDMETHODCALLTYPE *)(void *))((void **)(*(void **)g_dword_1DB1318))[2])(g_dword_1DB1318);
        g_dword_1DB1318 = 0;
    }
    if (g_dword_1E2EEF4 != 0)   // null-guard; the original would fault pre-device
        ((void (STDMETHODCALLTYPE *)(void *, int, int, int, DWORD, BOOL, void **, int))
            (*(void ***)g_dword_1E2EEF4)[25])(
            g_dword_1E2EEF4, 1, 1, flags, g_dword_1D9B040, fmt, &g_dword_1DB1318, 0);

    for (int i = 0; i < 6; ++i)
    {
        rec[0] = 0;
        F3CsurfaceSlot *v2 = sub_1A046D0(&slot, (const F3CsurfaceSlot *)g_off_1DB1314, i);
        ClearCsurface(rec, v2);
        if (slot.surface != 0)
            ((ULONG (STDMETHODCALLTYPE *)(void *))((void **)(*(void **)slot.surface))[2])(slot.surface);
    }

    memset(&g_dword_1E2EF10, 0, 0x40);
    memset(&g_dword_1E2EF60, 0, 0x40);
    g_qword_1E2EF50[0] = 0;
    g_qword_1E2EF50[1] = 0;
}


// ============================================================
//  Game-frame steps driven by RunGameLoop (0x619D70), the frontend's
//  per-frame device pump.
//
//  The XLO device vtable slots used here (device in ECX, stdcall-style push
//  args): [3]  = status query (0x88760868 / 0x88760869 == device lost),
//  [17] = frame flush/submit, [41] = begin (first frame only),
//  [42] = end (when the frame counter wraps to 0),
//  [43] = present (the 4-byte device-slot state packed little-endian + a
//  trailing zeroed 8-byte float slot).
// ============================================================
extern DWORD g_unk_1DB12B4   = 0xFF000000;  // 0x1DB12B4  device-slot state (worker.cpp keeps its own copy)
