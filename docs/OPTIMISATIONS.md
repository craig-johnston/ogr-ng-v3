# How the search works, and what OGR-NG v3 adds to FLEGE

Two kinds of improvement are described separately: **pruning** (the search visits fewer nodes) and **engine** work (each node is processed faster, and on more kinds of hardware). The reference
is FLEGE 2.0, the search core of the distributed.net client, in the hand-written assembly version that this repository includes for comparison (`src/asm`). The exact rules of OGR-NG v3 are in [SPEC.md](SPEC.md);
the ideas that did not make it are in [../experiments/EXPERIMENTS.md](../experiments/EXPERIMENTS.md).

## The search in brief

A ruler with n marks is built from left to right, one mark at a time. Placing a mark is a **node**. The search keeps three bit maps over the distances from the last mark:

- the marks already placed, seen from the last mark (LIST);
- every distance already used between two marks (DIST);
- the positions where the next mark would repeat a used distance (COMP, the forward-exclusion map).

A new mark must land on a position that COMP leaves free. Each node also gets an upper **limit** for the next mark: if the remaining marks cannot fit between here and the ceiling (the length of the best
known ruler, at most 623 for OGR-29 and 680 for OGR-30), the branch is cut. The strength of the search depends on how tight those limits are. By symmetry (a ruler and its mirror image are the same
ruler) only one of each pair is searched.

## What FLEGE does

- **Pruning.** The limit for the next mark is the ceiling minus a table value: the shortest possible length of the remaining segments, looked up from the lowest 16 bits of DIST (the 16 smallest distances
  already used). In the first half of the ruler, the symmetry gives a second limit from the middle of the ruler; at the middle, the first free position of DIST is used.
- **Engine.** A shift-register search coded in assembly (generic x86-64, SSE2 and SSE2+LZCNT versions) that runs one search per CPU thread, on work units cut from the tree. There is no GPU version.

## Pruning added by OGR-NG v3

Each item is a way of getting a tighter limit or rejecting a branch earlier. Together they remove 90% to 95% of FLEGE's nodes at OGR-28 to OGR-30.

1. **Use COMP in the limit.** The remaining marks must all land on free positions of COMP. So the last mark cannot lie beyond the highest free position, and the next mark cannot be beyond the k-th highest free
   position when k marks remain. A lookahead rejects a node whose next free position is already beyond its limit, and the last two marks get an exact bound.
2. **Late price rule.** After the middle of the ruler, with 7 to 14 marks still to place, the future gaps are bounded together: a few integer inequalities, each a weighted count of distances that must all be new,
   give an upper limit for the next mark. It replaced a table lookup indexed by both bit maps (a window-energy table), pruning more and costing less.
3. **Central pair test (G1).** At one fixed depth (13), the next two marks must both have a free landing position, create a new distance between them, and respect the symmetry bound. If no such pair exists the
   node is rejected before it is counted. It is exact: it never rejects a node that leads to a ruler.
4. **Work screening.** Before work is handed out, stubs that provably cannot contain a ruler within the ceiling are removed (about 5% of OGR-29 and 2% of OGR-30 placements), at no cost to the workers.
5. **Inclusive ceilings.** The best known length is itself allowed (623 and 680), so a second ruler of that length would be found and the search finds the known ruler as a check.

## Engine work added by OGR-NG v3 (separate from the pruning)

The pruning decides *which* nodes are visited. The engine decides how much time each visit takes. Both engines apply exactly the same rules and return identical node counts, solutions and checksums on every test case, so
everything in this section changes speed only.

### What a node costs

At every node the search places a mark, updates the three bit maps (LIST, DIST and COMP, each 320 or 384 bits wide), finds the next free offset, computes the limit for the next mark and decides whether to go deeper. Written naively,
the bit maps live in memory as arrays of 64-bit words, and every shift and update touches all of them. A node then costs tens of nanoseconds. FLEGE already does this efficiently in hand-written assembly; the work below is about doing the
extra checks of OGR-NG v3 without losing that speed, and about running on a GPU.

### CPU engine

The CPU engine is C++ (not assembly) that uses AVX2, BMI1/2, LZCNT and POPCNT; it builds with MSVC and g++ and runs on Windows and Linux.

- **The bit maps shrink as the search goes deeper.** The maps cover the whole room between the last mark and the ceiling. Late in the ruler, little room is left: once at most 192 (then 128) offsets remain, the search switches to versions of
  the code that keep the maps in processor registers (three 64-bit words per map) instead of arrays in memory, with the shifts written for exactly that width. The cascade is 384 or 320 bits, then 192, then 128, then the last level. Most nodes are
  deep in the tree, so most of the work runs in the register versions.
- **Separate builds for 320 and 384 bits.** Orders up to 29 need maps of 320 bits (five words); OGR-30 needs 384 (six). A single build for both would handle six words everywhere; compiling the two cases separately saves about 6% of the CPU time at OGR-29.
- **The last level is counted, not walked.** The last gap of a ruler has no children, so it needs no bit-map update: the free positions that are still inside the limit are counted with one population-count instruction and counted as the
  nodes of that level. Completed rulers are rare and are checked separately.
- **Selecting the k-th free offset in one instruction.** Several rules need the k-th highest free offset of COMP (for example "the next mark cannot lie beyond the k-th highest free offset"). A loop over the bits would be slow; the BMI2 bit-deposit
  instruction (PDEP) places a single 1 at the position of the k-th set bit of a mask in one step, and the engine uses it to find that offset directly.
- **Eight inequalities in one instruction.** The late price rule is eight integer inequalities with the same shape. They are packed into the eight 32-bit lanes of one AVX2 register and evaluated together, and the tightest of the eight
  becomes the limit.
- **Stops and restarts do not change a single count.** Work is cut into stubs and handed to threads from a queue. A running stub can be stopped at any node: its whole search state (marks, bit maps and the limit at each level, about a kilobyte)
  is written to a checkpoint with a checksum, and a later run continues from that exact node. A run can therefore be interrupted, copied to another machine or resumed after a power failure, and the totals are the same as in an uninterrupted run.
- **Thread placement (a launch option).** A hybrid CPU such as the i5-13500 has fast cores with two hardware threads each, plus slower efficiency cores. If the operating system fills the second thread of the fast cores first, the result is
  slower than using the efficiency cores. A small tool prints the order in which to fill the cores, and starting with the largest stubs avoids having one big stub finish alone at the end.

### GPU engine

A GPU runs thousands of threads in groups of 32 (a *warp*) that execute the same instruction together. A backtracking search is the opposite of what it likes: every search takes a different path and keeps its own stack. The design below follows
from that.

- **Several threads cooperate on one search.** A search is not given to a single GPU thread. A group of 16 threads (or 8) holds one search together: each thread keeps one 32-bit word (or two) of the bit maps, and the shifts and the limit
  computation use the fast thread-to-thread exchange instructions of the GPU. Two searches fit in one warp (four with the 8-thread groups), so the machine is kept busy without a search ever waiting on memory.
- **The search stack lives in fast on-chip (shared) memory.** One stack frame per level holds the mark, the limit and the bit maps; with the stack in shared memory a backtrack costs a few cycles. Shared memory is small, so the number of frames
  is limited: a search can only run to a fixed depth on the device (see tasks below). The number of registers per thread is limited to 48 for the same reason: with fewer registers per thread more groups fit on each multiprocessor, and with more the compiler
  would spill values to slow memory.
- **A persistent kernel.** The GPU program is not started again for each batch of work. A fixed number of thread blocks stays resident, and each group of threads takes a task from a queue, runs it for a fixed number of nodes (a *slice*; about 25 ms),
  saves its state and takes the next one. Slices keep the display of a desktop PC responsive, make a stop request take effect within a slice, and let a long task share the GPU with short ones.
- **Tasks are prefixes that fit the device stack.** The search tree is cut at a depth where the rest of each branch fits into the device stack. Each such prefix, with the state needed to continue from it, is a *task*. A stub (a prefix cut by the
  user at a much shallower depth) is first expanded into many tasks.
- **The expansion into tasks happens on the GPU.** Early versions enumerated the first levels of each stub on the CPU and sent the tasks to the GPU; that enumeration is itself a search (30 ns per node on the host against about 1 ns on the GPU) and
  became the bottleneck, so the whole GPU was waiting for the host. The final engine runs the expansion as another GPU kernel that writes the task records straight into GPU memory. This one change made the whole tree 2.2 times faster.
- **Same answers, same counts.** The device code applies the same limits as the CPU code, written for 32-bit lanes. Solutions are written to a buffer and checked again on the host; the buffer is cleared once when the program starts, so that
  reading it never touches uninitialised memory. Node counts, solutions and checksums are compared with the CPU engine on every test case (384 and 622 sample stubs at OGR-29 and OGR-30 and 85 fixed cases), and with the NVIDIA compute sanitizer
  (memory, synchronisation, initialisation and race checks) on a data-centre GPU. The race check found that reading the shared stack right after another thread of the group wrote it relied on implicit lockstep; an explicit warp synchronisation was added in six places.

**Both engines** count nodes in a way that does not depend on how the work was split: see [SPEC.md](SPEC.md) section 9.
