# Iteration 1 work log

Entries that happened on `iteration-1` only. `master`'s work log stays in `.agents/LOG.md`.
Newest first.

---

## 2026-12-03 — queue: fix and test `queue_push_overwrite`

Review found that the new function copied `queue_push` without the full check: on a full
queue it wrote over the oldest slot but left `pop_idx` unchanged and incremented `size`
past capacity (a `uint8_t` wrap at 255). Fixed in `src/queue.c` by advancing `pop_idx`
when full and capping `size` at capacity; `src/queue.h` now states the drop-oldest
semantics.

Four tests were added to `test_queue`: non-full overwrite behaves like `queue_push`,
repeated overwrites on a full queue drop the oldest and keep FIFO order, capacity one
keeps the newest item, and maximum capacity does not wrap the occupancy. `test_queue`
now has 18 tests and passes on debug, asan, tsan, valgrind and helgrind. The two
`test_router_policies` failures in the full debug suite are from the stage tests commit
and were not touched here.

---

## 2026-12-03 — work logs split

`.agents/LOG.md` is now byte-for-byte the master version (verified with
`git diff master -- .agents/LOG.md`), and the two iteration-only entries were moved here.
No code or tests changed.

---

## 2026-11-30 — git: stage work moved to `iteration-1`

The two latest commits on `master` (`b6e2abd`, stub flight/passenger headers, and
`5a86722`, rough stage module) were kept intact: created `iteration-1` at 5a86722, then
moved the local `master` ref back to `8049844`. No reset or cherry-pick — the working tree
was untouched because the new branch pointed at the old tip.

On request, pushed `iteration-1` (new branch, upstream set) and force-pushed `master` to
8049844 with `--force-with-lease`. `ls-remote` confirms origin/iteration-1 = 5a86722 and
origin/master = 8049844. `src/main.c` remains untracked; no code or tests changed.

---

## 2026-11-30 — docs: iteration-1 plan brought in line with the stage module

The user had added `src/stage.[ch]` (staged, not yet in a CMake target). Added it to the
repository baseline with its three descriptors, static lane buffers, router pointer and
the fact that `stages_init()` only initialises queues. Updated the tests baseline (five
clock/log targets now exist; stage has none), the SRS-F-10 confirmation item and the lane
open item with what is still missing plus the two router defects visible in the code.

Classification matters here: architecture owns responsibilities and interactions, design
owns data and algorithms. Added SAD-07 for the stage module boundary (stage owns lanes and
routing, router may be limited to a lane subset) and amended SAD-06 with the router's
direct read of the tick count. Added SDD-18 for the concrete `stage_t`/`lane_t`/
`router_params_t` fields and static arrays, SDD-19 for the three router policies and
status codes, and amended SDD-17 to separate the intended pool-index FIFOs from the
implemented `passenger_t` buffers. No source code or tests changed in this session.
