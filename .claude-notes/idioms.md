# uOFW idioms and matching lessons: read once per session instead of grepping include/ and LOG.md

Distilled from sessions 1-7 (the transcripts). Keep it short; add a line when a lesson recurs.

## Per-module workflow (the fast path)

1. `fwmod <m>` (once), then `modbrief <m> [kd/<dir>]`: module info + SCE_MODULE_INFO line, variants, exports
   (draft exports.exp), imports (missing stub libs / prototypes), LIBS line, every function with size/callers/calls,
   strings, other data refs, error codes with their names. Output also in ~/dev/psp-fw/work/<m>/brief.md.
2. `fwfunc <m> A B C... [c|asm]` (several at once, `0x100-0x800` ranges, `all`): compact C/asm, with errors named.
   Don't `sed -n` / `awk` ranges of the .dis / .ghidra.c: fwfunc gives the same in ~40% fewer tokens.
3. Tables: `fwdata <m> START END [--const] [--split A,B]` as C arrays. Pointer tables: `fwrelocs <m> --data`.
4. Write the C (or hand function batches to the `re-drafter` subagent, see CLAUDE.md), build:
   `.claude-notes/scripts/build kd/<dir>`.
5. `modcheck kd/<dir>`: oldbuild + fwcmp + SEM summaries + prxcmp. Read every "only in" line; must say prxcmp identical.
   Mechanical match improving: `re-matcher` subagent.
6. Top Makefile MODULES, `rebuild-check`, commit, LOG.md + modules.md lines.
Pipeline alternative (Sonnet does steps 1-5, Opus only reviews; runbook .claude-notes/pilot.md):
`pipeline <m> kd/<dir> prep plan draft gate [match] review cost audit`. Pieces usable alone: `modprep <m> [kd/<dir>]`
(manifest.md: Ghidra-merged starts found from relocations/j targets/prologues, pointer tables, data in code,
import stubs; rewrites the .dis so fwfunc/fwcmp see the new starts), `plancheck <m>`, `gate <m> kd/<dir>`
(report.md), `sesscost runs-dir|session-id` (tokens per session).

## Module skeleton

```c
/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* What the module is, in a few lines. */

#include <common_imp.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceFoo_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);   /* modbrief prints this line */
SCE_SDK_VERSION(SDK_VERSION);

/* Imports without a header yet. */
s32 sceFoo_driver_12345678(s32 arg0);
```
Makefile:
```make
# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = foo
OBJS = foo.o

LIBS = -lThreadManForKernel ...   # modbrief prints this line

include $(ROOT_DIR)/lib/build.mak
```
- build.mak sets CFLAGS with `:=`: add `CFLAGS += -DX` AFTER the include. Other dirs' sources: `vpath f.c ../x`.
- build.mak adds -lIoFileMgrForKernel only for DEBUG=1: modules calling sceIo* need it in LIBS.
- exports.exp: `PSP_EXPORT_START(lib, ver, attr)` with ver = flags & 0xFFFF, attr = flags >> 16 EXACTLY (0x0009
  stays 0x0009; build-exports ORs 0x8 only into import stubs). manifest.md "Scaffolding" prints the lines. syslib uses `_HASH`, the rest `PSP_EXPORT_FUNC_NID(name, 0xNID)`. An export that
  is module_start too: `PSP_EXPORT_FUNC_NID(module_start, 0x39B14120)`. modbrief drafts the whole file.
- Missing stub lib: `mkstubs kd/<mod-that-exports-it> <Lib>` (temporary module dir + exports.exp if no module has
  it, then delete it). Stub attr comes out 0x0009 like the rest of lib/; prxcmp prints import flags as notes only.
- LIBS: the lib/*.a that has every imported NID, not -l<import lib name> (libsemaphore.a lacks ByPolling; the
  full one is libpspsemaphore.a). `libmap <fwmodule> [kd/<dir>]` prints the line and checks it.
- Unknown NID names: `nidguess -p <prefix> 0xNID...`.
- SCE_MODULE_INFO attributes = the original's Attrib exactly, KIRK bits included (SCE_MODULE_KIRK_MEMLMD_LIB 0x2000,
  SCE_MODULE_KIRK_SEMAPHORE_LIB 0x4000; loadcore/chnnlsv do). manifest.md "Scaffolding" prints the line.
- prxcmp was blind until 2026-12-17 (prxtool writes to stderr, prxcmp dropped it): "identical" before then means
  nothing. It now counts module info + exports + imports as sets (prxnorm.py); GP, import flags, link order are notes.
- Kernel modules import kernel libs: -lThreadManForKernel / -lInterruptManagerForKernel / -lIoFileMgrForKernel,
  sceKernelLoadModuleForKernel, not the user ones (led, clockgen, init had them; user NIDs differ). A NID that
  differs from the original with the same function = renamed/aliased export: keep the C name, use the 6.60 NID.
- `strlen("lit")` is NOT folded here (no builtins): the original has the constant; write `sizeof("lit") - 1`.

## K1 / user exports (include/common/registers.h, via common_imp.h)

```c
s32 sceFoo(void *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();          /* k1 <<= 11, returns old */
    if (!pspK1DynBufOk(buf, size)) {   /* size from the args; pspK1StaBufOk for a fixed size; pspK1PtrOk(ptr) */
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;  /* check what the original returns */
    }
    ...
    pspSetK1(oldK1);
    return ret;
}
```
pspK1IsUserMode() = k1 >> 31. In the asm: `sll $k1,$k1,11` on entry, `and x,$k1` + `bltz` for the checks.

## Error codes
- fwfunc / modbrief name them (`0x80000023 /* SCE_ERROR_... */`). Generic ones are in include/common/errors.h,
  module-specific ones go in the module's header. Ghidra prints small negative codes as `0xffffff37` = -201.

## GCC 3.3.6 matching lessons (oldbuild / fwdiff)
- `if (f() < 0) return 1; return 0;` gives slti; `return f() < 0;` gives srl 31.
- `cond ? A : B` picks movn vs movz by which arm is the base: swap with `!cond` to flip.
- `abs(x) < c` gets range-folded: `#define ABS(x) (((x)<0)?-(x):(x))` on an s32 gives bltz+subu.
- A static inline defined after its caller is NOT inlined. Two identical exports: write both out (a shared static
  helper isn't inlined).
- Switch: explicit no-op cases (`case 44100:`, `default: case 0:` fallthrough) reproduce the compare tree;
  switch on an unsigned value gives sltiu.
- Write each error path out in full (set fields + return) instead of a shared tail: GCC cross-jumps them into the
  original's layout.
- 16-byte struct assignment gives lwl/lwr pairs (memcpy doesn't); some templates need `__builtin_memcpy`.
- Fields addressed with separate %hi/%lo per access = separate globals, not a struct.
- Byte compares: `s8 c1 = *a++, c2 = *b++; if (c1 != c2) { diff = c1 - c2; break; }`.
- Index a ctype table as `(g_ctype + 1)[c]`, not `g_ctype[c + 1]`.
- Volatile HW registers read through ONE volatile stack local (fwdiff stack-slot map shows it).
- Anything that moves $sp (pspSetSp) must not have spillable values live across it.
- Left alone (not worth chasing): the original keeping &global or 0xBExx0000 in an s-reg, mult vs shifts for
  struct-array indexing, loop rotation / counting direction, net libs (libparse_*) compiled with other options.

## Editing hazards (each cost a session time)
- Several include/*.h and some .c are CRLF: `file X` first; Python edits must read/write bytes or newline=''.
- Python slice edits: anchor on the `/* Subroutine ... */` comment or the full signature + `{`, never on
  `'static s32 f('` (hits the forward declaration: once deleted 0x0-0x900).
- zsh doesn't word-split `$var` in `for f in $var`: use bash -c or arrays.
- Ghidra misses functions only reached through tables (driver callbacks, function at 0x0): fwrelocs --data.
