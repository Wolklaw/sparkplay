# n64rec

Step 1 of a static recompiler for Spark Play's N64 core. It turns the game's own CPU code
into C, so the core can run it as native code. Hardware (RSP, RDP, audio, video, the bus)
stays emulated; only the VR4300 instruction stream is replaced, block by block, where a
translation exists. Everything else still runs in the interpreter.

It reads your own ROM. Nothing it produces is shipped.

## What it does

`n64rec.py` finds the boot segment and the `code` segment of Ocarina of Time or Majora's Mask
through the dmadata table (decompressing the `code` file when it is Yaz0), discovers functions
and basic blocks, and writes one C function per block: `static void b_XXXXXXXX(n64 *n)`.

Where `code` sits in RAM is not in the ROM, so it comes from a table per build (game code and
revision), measured by finding the decompressed file in RAM dumps of the running game:

    build                         code file   load address
    OoT GameCube US, Master Quest     27       0x80010EE0
    OoT N64 1.0                       27       0x800110A0
    Majora's Mask N64 US              31       0x800A5AC0

Another build needs `--code-vaddr` and `--code-file`.

- ALU, shifts, hi/lo moves, branches, jumps and delay slots are plain C.
- Loads and stores of RDRAM through kseg0/kseg1 are done in place when the address is aligned
  (`RB_LW` and friends in `core/n64/vr4300_rec.h`). Any other case calls back into the
  interpreter for that one instruction, so exceptions, the TLB and device registers behave
  as they do there.
- COP0, COP1, TLB ops, trapping adds, mult/div, syscall/break and ERET also call the
  interpreter's single-instruction code. There is one definition of what they do.
- Cycle counts match the interpreter exactly (half-cycle accounting included).
- An exception inside a block leaves the same state as the interpreter's.
- Output is deterministic. A table lists each block's address, function, byte length and
  FNV-1a hash.

## Run it

    python3 -I tools/n64rec/n64rec.py game.z64 -o out/c --build out/game.so
    make n64rec ROM=game.z64          # same, into build/n64rec/
    make n64-rec-test                 # converts /tmp/gcoot/zle.z64 (or N64_ROM=...) and compares

Options: `-j N` (compiler jobs), `--per-file N` (blocks per C file), `--cc`, `--opt`,
`--ovl-opt` (overlays, default -O1), `--no-overlays`, `--code-vaddr` and `--code-file` (from
the table above when left out), `--no-boot`, `-q`. The build is gcc `-fPIC -shared`. With overlays, OoT is about 495 C files
(80 MB of source), a 107 MB `.so`, and 1m40s to 2m10s wall with 16 jobs (20+ CPU minutes).
`--no-overlays` gives the small, fast step 1 build.

Use the result from C with `s64_rec_load(core, "game.so", ...)`, then `s64_rec_mode(core, 2)`.
Modes: 0 is the plain interpreter (the default, and as fast as before); 1 is the interpreter
taking interrupts only at block boundaries; 2 is translated blocks plus the interpreter.

## Runtime (`core/n64/rec.c`)

- Blocks apply in kseg0, kernel mode, outside a delay slot. Everything else is interpreted.
- Pages are 4 KB. A page of translated code is verified by hash before a block in it runs, and
  a CPU store or an RSP/PI/SI DMA into the page's code span sends it back for re-checking.
  A changed page is interpreted.
- Interrupts and Count/Compare are taken between blocks, in modes 1 and 2 alike. Blocks end
  after a delay slot, an untaken likely branch, an exception, ERET, MTC0 and at the start of a
  page, so both modes stop at the same places. That is what makes them comparable.

## Overlays

OoT loads actors, the player, game states and the like from the ROM into RDRAM at run-time
addresses. Each overlay file in the ROM is text, data, rodata and bss, followed by a
relocation table. The tool translates each overlay's text once, at its link address, as
position-independent blocks (`o<idx>_<vaddr>`, named with `RBO_BEGIN()`). Every address
inside is `OA(x)`, the link address plus the load delta `d`. Relocated `lui`/`addiu`/`lw`
immediates and `jal` targets are rebuilt from the relocation table, not from the text.
Branch roots come from the relocations and the overlay's own jump targets.

At run time (`rec.c`):

- A block outside the main code and at or above `ovl_min` goes to `find_oblock`. If no
  registered overlay covers it, `ov_discover` scans the slots. A slot is the guest address of
  a descriptor word in the `code` data. The word is either the load address or, for some
  tables, the delta from the link address to the load address. Both are tried.
- An overlay registers only if the whole text in RDRAM equals the ROM text with its
  relocations applied (every word, end to end). Anything else is not run natively.
- A store, DMA or RSP write into a registered overlay's text unregisters it. The pages
  remember a failed attempt (bit 1) until a write touches them, so the scan is not repeated
  each block. A new load over the same RAM replaces the old registration.
- A block that crosses a 4 KB boundary at its load address is interpreted.
- Overlay blocks check only the hooks added with `rec_hook_add_ovl`.

## Hooks

A hook maps a guest function address to a native handler, per game code and revision, and
only installs if the function's first instruction words match. A handler can observe and
continue, or replace the function (set v0/v1, pc = ra). Hooks work in the plain interpreter
too (mode 0), with no cost per instruction (the pages holding them leave the fetch fast path).

The built-in table is `core/n64/rec_hooks.inc`. The one entry is a counter: OoT GC US
(CZLE, revision 15) `0x8002B5D4`, a function the game calls about 30 times per frame. It
was found by counting block entries at function-prologue addresses (`27BDxxxx`) over 1500
frames of the title screen and file select; it is called 45,265 times in that run.

## Checking it

`tests/n64/rec/difftest.c` runs the ROM twice in step, mode 1 and mode 2, with the same
scripted input (START at frames 500, 700 and 900) and compares RDRAM, CPU, COP0, FPU and the
rest of the console state every 60 frames. `tests/n64/rec/run.sh` builds and runs it.

## Limits

- Only OoT-style layouts are found: the boot segment, the one `code` segment and the
  overlay table. Overlays whose slot has not been written, or whose RAM text differs from the
  ROM's (patched, partly loaded), are interpreted.
- Overlay discovery trusts the game's own slot words but checks the text. A slot that goes
  stale just fails the check. The `.so` is large (107 MB).
- Code discovery is heuristic. Sure starts: the entry point and `jal` targets, including the
  overlays' calls into `code`. Guesses: address pairs (`lui` + `addiu`/`ori`), pointers in the
  data after the text and in the overlays' data, and the word after each `jr ra` and its delay
  slot. A guess is kept only if its first block translates and every branch from it stays in
  the text; that drops data and the RSP boot code, which the game patches at run time and which
  would otherwise make its page fail the check. The text ends at the last `jr ra` before a
  64 KB stretch without one, since the data holds that word too. A block stops at a page edge
  and after an MTC0. In front of a branch it can't take (delay slot on the next page, or not
  translatable) it hands the rest of the block to the interpreter, which runs the pair and ends
  the block where mode 1 would, so interrupts land at the same instructions. Missed code is
  interpreted, never wrong. Over the difftest's 3000 frames of play, 99.8% to 100% of the
  instructions run translated (GC US 100.0%, N64 1.0 99.9%, Master Quest and Majora's Mask
  99.8%); most of the rest is the exception handler and overlay code at page edges.
- Self-modifying code inside a block that is already running is not noticed until the block
  ends.
- Hooks are checked at block entry in mode 2, so a hook address in the middle of a block
  does not fire there. Hooks on function entries always fire (in overlay code, when added
  with `rec_hook_add_ovl`).
- Only a ROM whose `code` segment matches the tables built from it (page hashes) runs
  translated code. A different revision just interprets.
- Native instruction counts are approximate for a block cut short by an exception.
- No TLB or user-mode translation; no FP load/store fast paths yet (they take the
  interpreter call).

## Step 2, milestone A: GPU path for F3DZEX2 (experimental, off by default)

A graphics task (OSTask type 1) can be handled in C instead of running the RSP microcode and the
RDP. Audio tasks still run on the RSP core. It is a runtime option: `s64_hle_enable(core,
get_proc, scale, err, errlen)` turns it on, `s64_hle_disable` turns it off, `s64_hle_active`
asks. The interception is in the RSP task-start path (`core/n64/rsp.c`). The microcode is
recognised by hashing its text at the first start of a task; a resumed task has a zero ucode
pointer, so the hash is only checked once. Yield (flag 5) and resume work, and the SP/DP
interrupts and status bits are raised as the hardware would.

Parts:
- `core/n64/hle_gfx.c`: display-list front end. Matrices, projection, vertices, lighting,
  culling, clipping, texgen, branch/call/end, moveword/movemem, geometry mode and the RDP
  pass-through commands. It writes a backend-neutral draw list, and each op keeps the address of
  its display-list command (`dl`) so a later frame interpolator can match ops between frames.
  No interpolation is built.
- `core/n64/hle_gl.c`: OpenGL 3.3 core backend, GL functions loaded at run time through the
  caller's `get_proc`. Combiner and blender run in one shader from uniforms (dual-source
  blend), with depth, fog, alpha compare and the texture filter modes. It renders at 320x240 times
  `scale`. Each finished image is written back to RDRAM at native resolution.
- S2DEX2: OoT's pre-rendered room backgrounds (`0x09`/`0x0A` after a `DD` microcode switch) are
  drawn as a textured quad. RGBA16 only.

Test: `tests/n64/hle/run.sh` (or `hle_test ROM SO FRAMES "f1,f2,.." [threshold]`) runs the game
twice with the same input script, once on the RSP and RDP and once on the GPU path. At each listed
frame it saves `/tmp/hle-out/<tag>_<frame>.png` (reference left, GPU path middle, difference
right) and prints a similarity. `hle_test ROM SO FRAMES fps` times both paths.

Measured (GC US OoT, RX 6800 XT, 320x240, with the recompiled `.so` for all frames):

    frame  similarity   frame  similarity
      400   99.44%       6000   99.90%
      600   99.14%       9000   98.60%
      900   98.25%      12000   99.18%
     1000   98.43%      14800   99.81%
     1200   98.43%      15200   99.86%
     1400   98.05%      16450   98.95%  (pause menu)
     1500   98.05%      16560   99.94%
     1600   99.99%      16700   99.90%
     2500   99.45%
     4000   99.93%

Triangles now take their texture coordinates and shade at the pixel's corner, as the RDP does,
instead of at its centre (GL's default). Texture rectangles already did this. That moved text
and UI drawn as triangles back by half a pixel and took the pause menu from 97.6% to 98.95%.
`HLE_NOCORNER=1` turns it off, for comparing.

Master Quest (before the corner change): 400 99.31%, 1500 97.72%, 2500 99.45%, 3000 99.43%. No unknown display-list
commands were hit in any run.

Speed, frames per second over 3000 frames (interpreter / recompiled): RSP and RDP 96.5 / 99.0;
GPU path 222.3 / 244.9. Before the dispatcher work the recompiled GPU path was slower than the
interpreter (216.1 / 197.0, or 207 on a later build), because `rec_run` was 46.8% of samples and
native blocks only 10.2%. Two changes in `core/n64/rec.c`: a direct-mapped lookup cache of 8192
entries (keyed by PC, holding the static or overlay block, its function and instruction count,
and invalidated by a generation counter that every overlay load/unload and every
`rec_dirty_range` bumps), and inlined boundary and hook-filter checks. The page-state check and
the interpreter fallback are unchanged. This is a lookup cache, not true block chaining: blocks
still return to `rec_run`. Chaining needs generator changes and a re-converted `.so`; `rec_run`
was still about 37% of samples after the change. Checked with `tests/n64/rec/difftest.c`:
zle 1500, zle 19000 (98.9% native) and MQ 4000 all say identical.

What does not work or is not checked:
- The pause menu (frames 16430 to 16500) is at 98.95%, 1.8% of pixels off by more than 24. Earlier
  fixes there: COPY-mode texrects (the backdrop strips) drew black because the combiner state was
  stale; a 1/64 texel bias was missing, which shifted the snapshot the game keeps in the Z-buffer
  area by one pixel diagonally; and images of different widths at the same RDRAM address (a
  64-wide scratch image and the 320-wide frame buffer at 0x3da800) were separate textures that
  did not see each other's writes. Now, when one is selected, an overlapping dirty one is written
  back first and the others reload from RDRAM. Then the corner change above.
- Sync check: the path is deterministic. Three runs to frame 16450 (run side by side) gave the
  same RDRAM hash, image hash, CPU register hash and cycle count at frames 1000, 5000 and 16450.
  With the path on versus off the machine does not match bit for bit, as expected: the GPU path
  charges its own cycle cost (6777 cycles apart at frame 1000, 0.0004%), so timing-dependent game
  state differs. At every checked frame both end on the same idle loop. Of the RDRAM words that
  differ (118 to 138 thousand of 2 million), nearly all lie in the colour frame buffers and the
  Z-buffer and other image areas; a few hundred to a few thousand sit in game state and heap.
  An earlier one-off result of 86.81% instead of 91.06% for frame 16450 did not come back in any
  rerun; I could not reproduce it and think it was a stale binary.
- Frames 900 to 1500 and 9000 are at 98 to 98.6% with 4 to 9% of pixels off by more than 24.
  What is left looks like one-step dither and rounding differences in gradients (the RDP shades in
  16.16 fixed point with a 5-bit dither, the shader in floats) and texture-filter rounding on text
  edges. Z is not shifted to the pixel corner (writing `gl_FragDepth` would lose early-Z).
- Not done: Z readback, LOD and mipmaps, YUV, exact point lights, chroma key, BRANCH_Z, AA
  coverage, dither, prim depth, CPU writes into framebuffers. S2DEX is RGBA16 backgrounds only,
  with no object sprites. The yield cost (30000 + commands*70 + triangles*160 cycles) is a guess.
- Not wired into the Python player. A frontend has to own the window and the GL context, pass
  its `get_proc`, and show the result: today the image is read back with `s64_hle_read_image`,
  and a direct hand-off of the GL texture is not written.

Layout dependency: the prebuilt `.so` indexes `struct n64` by field offset up to the `rec` field.
Fields added after `rec` (the GPU path state) do not break it. Adding or moving anything before
`rec` means converting again.

Next: frontend integration, internal-resolution scaling, widescreen, 60 fps interpolation, true block chaining.
