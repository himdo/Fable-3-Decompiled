// =============================================================
//  The record-array growth chain  (sub_71B980 / sub_71B8C0 /
//  sub_71B3B0 / sub_71ACC0 / sub_71AFA0 / sub_71B630 /
//  sub_71B2C0 / sub_71AAA0 / sub_71B670 / sub_71BAB0 /
//  sub_71B0F0 / sub_71BD50) -- the deep MSVC debug-array
//  growth chain behind RecordArrayWalk: the guarded
//  reallocate/copy helper (sub_71BAB0), the out-slot writer
//  (sub_71B0F0), the LHAlloc wrapper with the bad_alloc throw
//  (sub_71AAA0), the length_error throw (sub_71B980, noreturn), the
//  release/shift/insert leaves, and the growth chain head (sub_71BD50)
//  which re-enters the array growth when the array is full.
//  The original is __thiscall in most shapes (this in ECX); here a plain
//  free function per project convention.  [NOT byte-identical]
//  placement-dependent (the E8 calls + the vtable slot-1/2 dispatches +
//  the __security_cookie prologue).
// =============================================================

//  sub_71B670  (0x71B670 - 0x71B6B3)  -- the per-entry release helper:
//  walk the [a1, a2) range and release each non-null entry through its
//  vtable slot 2 (offset 8) -- stdcall((void *)(unsigned int)obj).
static void sub_71B670(DWORD *a1, DWORD *a2)
{
    for (DWORD *i = a1; i != a2; ++i)
    {
        if (*i != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*i)[2])((void *)(DWORD)*i);   // vt[2] (offset 8)
    }
}


//  sub_71AFA0  (0x71AFA0 - 0x71B0EF)  -- the insert helper: for each slot in
//  [a1, a2), AddRef the new value (vtable slot 1, offset 4, stdcall),
//  release the old value (vtable slot 2, offset 8) and overwrite the slot
//  with the new value.  cdecl, 3 stack args.
static void sub_71AFA0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    for (DWORD *i = a1; i != a2; ++i)
    {
        if (*a3 != 0)
            ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)*a3)[1])((void *)(DWORD)*a3);   // vt[1] (offset 4)
        if (*i != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*i)[2])((void *)(DWORD)*i);      // vt[2] (offset 8)
        *i = *a3;
    }
}


//  sub_71B2C0  (0x71B2C0 - 0x71B2F7)  -- the memmove+release helper: copy
//  the [a1, a2) region into [a3, ...), AddRef'ing each old value through
//  vtable slot 1 (offset 4, stdcall).  If a1 == a2, return a3 as-is.
//  cdecl, 3 stack args, returns the new target pointer.
static DWORD *sub_71B2C0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    DWORD *v3 = a1;
    if (a1 == a2)
        return a3;
    DWORD *v4 = a3;
    for (;;)
    {
        if (v4 != NULL)
        {
            DWORD v5 = *v3;
            *v4 = *v3;
            if (v5 != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v5)[1])((void *)(DWORD)v5);   // vt[1] (offset 4)
        }
        ++v3;
        ++v4;
        if (v3 == a2)
            break;
    }
    return v4;
}


//  sub_71B8C0  (0x71B8C0 - 0x71B8E9)  -- the memmove+release thunk
//  (returns sub_71B2C0(a1, a2, a3)).  stdcall, 3 stack args.
static DWORD *sub_71B8C0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    return sub_71B2C0(a1, a2, a3);
}


//  sub_71ACC0  (0x71ACC0 - 0x71B01F)  -- the reverse shift-back helper:
//  walk [a1, a2) in reverse, releasing the live entries through vtable
//  slot 1 (offset 4, stdcall) and releasing the old values at the target
//  slots through vtable slot 2 (offset 8).  Returns the final target.
//  cdecl, 3 stack args.
static DWORD *sub_71ACC0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    DWORD *v3 = a2;
    if (a1 == a2)
        return a3;
    DWORD *v4 = a3;
    for (;;)
    {
        DWORD v5 = *--v3;
        --v4;
        if (v5 != 0)
            ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v5)[1])((void *)(DWORD)v5);   // vt[1] (offset 4)
        if (*v4 != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*v4)[2])((void *)(DWORD)*v4);  // vt[2] (offset 8)
        *v4 = *v3;
        if (v3 == a1)
            break;
    }
    return v4;
}


//  sub_71B3B0  (0x71B3B0 - 0x71B3FA)  -- the reverse shift-back wrapper:
//  run the reverse shift-back, then return the cursor with the size of
//  the shifted region subtracted (4 * ((a2 - a1) >> 2)).
//  cdecl, 3 stack args.
static DWORD sub_71B3B0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    sub_71ACC0(a1, a2, a3);
    return (DWORD)((int)a3 - 4 * ((int)(a2 - a1) >> 2));
}


//  sub_71B440  (0x71B440 - 0x71B464)  -- the copy helper: write the new
//  value into [a1, a1 + 4*a2), AddRef'ing it (vt slot 1, offset 4) once
//  per slot.  cdecl, 3 stack args.
static void sub_71B440(DWORD *a1, int a2, DWORD *a3)
{
    for (int i = a2; i != 0; ++a1)
    {
        if (a1 != NULL)
        {
            DWORD v5 = *a3;
            *a1 = *a3;
            if (v5 != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v5)[1])((void *)(DWORD)v5);   // vt[1] (offset 4)
        }
        --i;
    }
}


//  sub_71B630  (0x71B630 - 0x71B663)  -- the copy wrapper: run the copy
//  helper, then return the new cursor (a1 + 4 * a2).
//  stdcall, 3 stack args.
static DWORD sub_71B630(DWORD *a1, int a2, DWORD *a3)
{
    sub_71B440(a1, a2, a3);
    return (DWORD)((int)a1 + 4 * a2);
}


//  sub_71AAA0  (0x71AAA0 - 0x71AB0E)  -- the LHAlloc wrapper with the
//  bad_alloc throw: if the element count is non-zero and the unsigned
//  0xFFFFFFFF / count is < 4 (the addressable-limit guard), throw
//  std::bad_alloc; otherwise LHAlloc(4 * count).  cdecl, 1 stack arg.
static DWORD sub_71AAA0(unsigned int a1)
{
    if (a1 != 0 && (unsigned int)(0xFFFFFFFFu / a1) < 4)
        throw std::bad_alloc();
    return (DWORD)LHAlloc(4 * a1);
}


//  sub_71B980  (0x71B980 - 0x71B9A8)  -- the length_error throw (noreturn):
//  the "vector<T> too long" throw fired when the growth would exceed the
//  addressable capacity.  Throw std::length_error with the same message.
static __declspec(noreturn) void sub_71B980(void)
{
    throw std::length_error("vector<T> too long");
}


//  sub_71B0F0  (0x71B0F0 - 0x71B14F)  -- the out-slot writer: validate the
//  new cursor against the record-array ceiling (the +0x10 dword of the
//  object at this_[0]) and the floor (the +0x0C dword of this_[0]), then
//  write the out slot's two DWORDS -- slot[0] = the this_[0] pointer,
//  slot[1] = the new cursor.  __thiscall in the original (this in ECX);
//  here a plain free function.  [NOT byte-identical] placement-dependent.
static DWORD *sub_71B0F0(void *this_, DWORD **a2, int a3)
{
    DWORD *v3 = (DWORD *)*(DWORD **)this_;       // block[0] = this_[0]
    int v4  = (int)*(DWORD **)((char *)this_ + 4);  // block[1] = the start
    int v5;
    if (*(DWORD **)this_ != NULL)
        v5 = (int)*v3;                           // v5 = *(this_[0])
    else
    {
        F3InvalidParam();
        v5 = 0;
    }
    DWORD v6 = (DWORD)(v4 + 4 * a3);              // the new cursor
    if (v6 > *((DWORD *)v5 + 16) ||
        (v3 == NULL
            ? (DWORD)0 < *((DWORD *)0 + 12)          // v7 = 0, v6 < *((DWORD *)0 + 12)
            : (v6 < *((DWORD *)v3 + 12))))
        F3InvalidParam();
    a2[1] = (DWORD *)v6;                          // the out slot's SECOND dword = the new cursor
    *a2 = (DWORD *)v3;                            // the out slot's FIRST dword = this_[0]
    return a2;
}


//  sub_71BAB0  (0x71BAB0 - 0x71BDE6)  -- the reallocate/copy helper behind
//  the growth chain: validate the bounds, grow or insert-in-place.
//  __thiscall in the original (this in ECX); here a plain free function.
//  [NOT byte-identical] placement-dependent (the E8 calls + the vtable
//  slot-1/2 dispatches + the __security_cookie prologue).
static void sub_71BAB0(DWORD *this_, DWORD a2, DWORD a3, unsigned int a4, DWORD *a5)
{
    (void)a2;                                     // the 1st explicit arg (unused)
    DWORD v6 = this_[3];                            // the array start
    unsigned int v7 = 0;
    if (v6 != 0)
        v7 = (unsigned int)((int)(this_[5] - v6) >> 2);   // the capacity in elements
    if (a4 != 0)
    {
        DWORD v8 = this_[4];                        // the cursor
        int   v9 = (int)((int)v8 - (int)v6) >> 2;   // the current entry count
        if (0x3FFFFFFFu - (unsigned int)v9 < a4)
            sub_71B980();                            // throws length_error (noreturn)
        unsigned int v10 = a4 + (unsigned int)v9;   // the new capacity (in elements)
        if (v7 >= v10)
        {
            // in-place insert: spare capacity exists
            DWORD v17 = a3;                          // the cursor (the 2nd explicit arg)
            if ((unsigned int)((int)v8 - (int)a3) >> 2 >= a4)
            {
                DWORD v19 = *a5;                     // the new value
                DWORD v22 = v19;
                if (v19 != 0)
                    ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v19)[1])((void *)(DWORD)v19);   // vt[1] (offset 4)
                DWORD v20 = this_[4];                // the cursor
                DWORD v21 = (DWORD)((int)v20 - 4 * (int)a4);
                this_[4] = (DWORD)(sub_71B8C0(v21, v20, v20));
                sub_71B3B0(a3, v21, v20);
                sub_71AFA0(a3, (DWORD *)((int)a3 + 4 * (int)a4), &v22);
                if (v22 != 0)
                    ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)v22)[2])((void *)(DWORD)v22);   // vt[2] (offset 8)
            }
            else
            {
                DWORD v18 = *a5;
                DWORD v22 = v18;
                if (v18 != 0)
                {
                    ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v18)[1])((void *)(DWORD)v18);   // vt[1] (offset 4)
                    v17 = a3;
                }
                this_[4] = (DWORD)(sub_71B8C0(v17, this_[4], (DWORD)(4 * ((int)a4 + (int)v17))));
                sub_71B630((DWORD *)this_[4], (int)(a4 - ((int)(this_[4] - a3) >> 2)), &v22);
                this_[4] = (DWORD)((int)this_[4] + 4 * (int)a4);
                sub_71AFA0(a3, (DWORD *)((int)this_[4] - 4 * (int)a4), &v22);
                if (v18 != 0)
                    ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)v18)[2])((void *)(DWORD)v18);   // vt[2] (offset 8)
            }
        }
        else
        {
            // grow the array: the capacity is < the new capacity
            unsigned int v11, v22;
            if (0x3FFFFFFFu - (v7 >> 1) >= v7)
            {
                v11 = (v7 >> 1) + v7;                // the 1.5x growth
                v22 = v11;
            }
            else
            {
                v22 = 0;
                v11 = 0;
            }
            if (v11 < v10)
            {
                v22 = v10;
                v11 = v10;
            }
            DWORD v12 = sub_71AAA0(v11);             // the new buffer
            int   v13 = (int)((int)a3 - (int)v6) >> 2;   // the current entry count (in elements)
            sub_71B630((DWORD *)v12 + 4 * v13, a4, a5);
            sub_71B2C0((DWORD *)v6, (DWORD *)a3, (DWORD *)v12);
            sub_71B2C0((DWORD *)a3, (DWORD *)this_[4], (DWORD *)v12 + 4 * (a4 + v13));
            DWORD v14 = this_[3];                    // the old start
            int   v15 = (int)((int)this_[4] - (int)v14) >> 2;   // the new count (before adding)
            v15 = v15 + (int)a4;
            if (v14 != 0)
            {
                sub_71B670((DWORD *)v14, (DWORD *)this_[4]);
                LHFree((void *)v14);
            }
            DWORD v16 = (DWORD)((int)v12 + 4 * (int)v22);   // the new limit
            this_[3] = v12;                         // the new start
            this_[5] = v16;                         // the new limit
            this_[4] = (DWORD)((int)v12 + 4 * v15); // the new cursor
        }
    }
}


//  sub_71BD50  (0x71BD50 - 0x71BDE6)  -- the record-array growth chain
//  head: guard the array, grow it (sub_71BAB0), then run the out-slot
//  writer (sub_71B0F0).  The original is __thiscall (this in ECX, four
//  stack args = &v7, *this, the cursor, the out slot); here a plain free
//  function returning the DWORD the original leaves in EAX.
//  [NOT byte-identical] placement-dependent (the E8 calls).
static DWORD sub_71BD50(DWORD *this_, DWORD *a2, DWORD a3, DWORD a4, DWORD a5)
{
    DWORD v6 = this_[3];                            // the array start
    DWORD v7 = 0;
    if ((int)(this_[4] - v6) & 0xFFFFFFFC != 0)     // (cursor - start) & ~3 != 0
    {
        if (v6 > this_[4])
            F3InvalidParam();
        if (a3 == 0 || a3 != this_[0])
            F3InvalidParam();
        v7 = (DWORD)((int)(a4 - v6) >> 2);          // the current entry count
    }
    sub_71BAB0(this_, a3, a4, 1u, (DWORD *)(DWORD)a5);
    if (this_[3] > this_[4])
        F3InvalidParam();
    sub_71B0F0((void *)&this_[0], (DWORD **)(DWORD *)a2, (int)v7);
    return (DWORD)a2;
}