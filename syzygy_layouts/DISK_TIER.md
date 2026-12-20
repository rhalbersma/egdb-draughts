# A disk tier for the page layout: where the work stopped

Development of a tier for tables larger than memory is frozen. Nothing of it is built except measurement tools. This
note records what was measured, what was decided on that basis, and what is still open, so the work can be picked up
when a store actually needs it. `REPORT.md` covers the layout study that came before.

All numbers are from one machine (4 virtual cores, 15 GB, a virtual disk, Linux 6.18) and, for the chess tables, the
54 WDL tables of `REPORT.md` in variant c0 (1.05 GiB, 267,382 blocks of 4 KiB). The "game trace" is random play, not an
engine's search. The files named are in `results/`.

## Measured

**Lookups, tables in memory**

| | Result | File |
|---|---|---|
| Lookup in three steps (index searches, header, line), several lookups step by step | uniform 642 to 303 ns, game trace 259 to 182 ns; most of the gain by 4 at a time | `batched_*.txt` |
| Tables copied into anonymous memory on 2 MiB pages, against the file mapping | 15 to 19 % faster one at a time (uniform); little or nothing when batched; 4 KiB anonymous memory equals the mapping | `arena_pages.txt` |
| Blocks reached through a directory too large for the cache | direct-mapped `u32` tags: not distinguishable from no directory; 4 and 8 ways: 50 to 70 ns one at a time, nothing at 8 at a time; a step of its own for the directory gains nothing | `directory_timing.txt`, `directory_timing_u32.txt` |

**The operating system** (`os_*.txt`): a refused `preadv2(RWF_NOWAIT)` has a 99th percentile of 0.1 to 2.8 ms and
itself starts the read; asking for a page costs 13 us and the page is readable after about 30 us; one thread asks for
160,000 to 445,000 scattered pages a second; under memory pressure recently touched pages are already evicted, so the
application cannot rely on the page cache for residency; pinning single scattered pages of a mapping stops at 32,745
pages (the limit on regions per process); pinning a page that is absent reads it synchronously.

**Caches smaller than the tables, game trace**

| | Result | File |
|---|---|---|
| Associativity, least recently used within a set | 8 ways within 0.2 points of fully associative, direct-mapped within 1.5 | `directory_conflicts.csv` |
| Set by block number modulo sets, or multiplicative | equal; a mixing hash is worse (uneven set loads) | same |
| Replacement | first-in-first-out and random gain nothing from more ways; a reference bit per block comes within 0.2 to 0.5 points of least recently used with 8 to 18 % of hits writing | `directory_replacement.csv` |
| Cache filled by a helper, 30 us per read, at most 160,000 reads a second | misses because the block is still on its way dominate (3 to 38 % of probes); retiring a slot costs nothing measurable; a minimum residence time does nothing; taking the old block away before or after the read makes no difference | `async_replay.csv` |
| Asking once or twice before a block is read | twice costs 2 to 4.5 points with bandwidth to spare and gains up to 11 near saturation; the number of earlier requests does not tell used from unused blocks | `async_replay_admission.csv` |
| Queue of requests | 64 entries beats 1,024 by about 8 points under overload; dropping the oldest or the newest: no difference | same |
| A third to a half of the blocks read are never probed before they leave | | both |

**Slot reuse without locks** (`tools/epochtest.cpp`, `epoch_test.txt`): with the protocol below, 100 million blocks
read and checked by 3 to 16 readers, none wrong, no ThreadSanitizer report. Without the helper's wait: thousands
wrong. With the weakened wake-up: none wrong either, so the test does not exercise that part.

## Decided on that basis

- Cached data is compressed 4 KiB blocks copied into one region of anonymous memory, on 2 MiB pages where the kernel
  gives them. Not pinned pages of the mapping, not a cache of decompressed data.
- Direct-mapped. Slot = block number modulo the number of slots (any number of slots, by a precomputed reciprocal);
  a `u32` tag per slot says which block is there. The tags are a plain `std::uint32_t` array in the same anonymous
  memory, read and written through `std::atomic_ref` (as the builds treat their cells): zeroed pages are empty slots,
  no `std::atomic` objects need constructing, and a single-threaded phase may clear them with `memset`. No
  replacement state. More ways with a reference bit is the extension if a search trace shows it is worth a point.
- The lookup keeps its three steps; the tag is read in the first.
- A search thread never waits: a miss puts the block number on the thread's own ring and returns "not available".
  One helper reads blocks and owns every change to tags and slots.
- The old block leaves its slot when the read for the new one starts. No minimum residence.
- Short request queue, new requests dropped when it is full. Ask once; twice when requests are waiting.

## The protocol for reusing a slot

    tags[slot]     u32 through std::atomic_ref: block number + 1, or 0. Written by the helper.
    epoch          atomic u64. Written by the helper.
    seen[thread]   atomic u64 on its own cache line: the epoch read when the thread's batch began; 0: idle.

    search thread  batch:   seen = epoch (acquire, release); tags read with acquire; a block is read only in the
                            batch in which its tag was read
                   idle:    seen = 0 (release)
                   waking:  seen = epoch (seq_cst); every tag read of that first batch seq_cst
    helper         tags of the victims = 0 (seq_cst); epoch = E + 1 (release); start the reads; wait until every
                   thread has seen == 0 or seen >= E + 1 (seq_cst loads); copy the blocks in; tags = number + 1 (release)

The helper overwrites a slot only after every thread has announced an epoch newer than the retirement or is idle.

## Open

- **The protocol is not proven.** The wake-up from idle is the delicate part and the stress test cannot tell the
  specified orderings from weaker ones. To do: a reduced model (one and two slots, one reader, wake-up against
  retirement) in a checker for the C++ memory model, starting with every operation sequentially consistent and
  weakening from there.
- Search traces. Every cache result above is from random play with an imposed clock. Whether an iterative-deepening
  search revisits blocks enough to change the conclusions on replacement, admission and retrying is not known.
- Whether the gain from 2 MiB pages grows on stores of tens of gigabytes.
- Helper throughput: several helpers, requests sorted by file offset. Delivered pages, not submitted ones, are the
  capacity to model (445,000 a second coalesced in the one run made).
- Locked memory: an anonymous region needs `RLIMIT_MEMLOCK` raised to be safe from swap.
- A comparison with zstd blocks at equal total memory, all metadata counted.
- None of this is in `tbgen`; the draughts probe uses the packaged files fully in memory.
