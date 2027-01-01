# Portable performance changes

The public API and C++17 requirement are unchanged. The changes use bounded loads,
unsigned integer arithmetic and standard library facilities; they require neither
CPU-specific flags nor padded input.

## December 13, 2026 fixed-width string roots and output tails

This pass starts at the preceding array writer revision, SHA-256
`4517e913b8cdc02fa0f6ec563fb5d71107fce7adc867c8bed699bd949f0f349b`.
The new header has SHA-256
`abbdda7d6022d691d36de0dcbaa24d2e57c0afffb9158e1ea72c9e12c6969409`.
The public API, document layouts, C++17 requirement and chfloat source are unchanged.

For compact top-level arrays and objects of at least 1 KiB, the parser
checks for plain ASCII string values of equal width up to 128 bytes.
Object keys can vary in length up to 31 bytes. The parser validates the
entire layout before allocating. It then knows both the element count
and how much character storage an owning view needs. Inputs that fail a
check retain the original parser's handling of whitespace, UTF-8,
escapes, nested values and error locations. Long arrays whose first
string exceeds the 4 KiB sizing probe use a sample near the end and
three 1 KiB interior windows to avoid reserving a slot per 64 input bytes.
The interior samples catch short strings between two long ones. This
heuristic only influences allocation and can miss irregular distributions.

For compact arrays of booleans and nulls, the sizing pass already
validates each literal and its separator. When all slots fit, the parser
now reads just the first character per element to choose the value and
advance to the next token. Mixed arrays, incomplete runs and capped
reserves keep the general parsing path.

The writer can check a 16–63 byte remainder with one overlapping 64-byte
block when all preceding blocks are clean. Every byte loaded is within
the current string. An escape still takes the ordinary position search.
Pretty boolean runs now use an eight-byte store and a trailing byte
that only counts toward output for false. This removed a slowdown
in x86_64 value serialization under Rosetta.

### Reproduction

Build both executables with the same updated driver. These measurements
used Apple Clang on an M4 Max with `-std=gnu++17 -O3 -DNDEBUG`.

```sh
python3 benchmark/compare_baseline.py --baseline ./before --candidate ./after \
  --extended --short-scalars --arrays --string-roots --runs 1 --samples 2 \
  --output comparison.json
```

### Throughput

Ratios above 1 indicate higher throughput. The two wall-clock samples
alternate executable order. For a second measurement, the same driver
used process CPU time, including worker threads, with reduced iteration
counts and one warm-up per operation. The candidate and two separately
compiled copies of the baseline ran in all six orders twice in the same
process. Each CPU ratio is the median of 12 candidate throughputs divided
by the geometric mean of that round's two baseline throughputs. The table
uses equal-weight geometric means across operations. Other workloads
ran on the host during testing, so individual wall times can vary widely.

| Release build | Previous 270, CPU | All 320, CPU | Previous 270, wall | All 320, wall | All 320, CPU control |
| --- | ---: | ---: | ---: | ---: | ---: |
| ARM64 | 1.039× | 1.049× | 1.059× | 1.064× | 0.998× |
| x86_64 under Rosetta | 1.045× | 1.051× | 1.038× | 1.046× | 0.993× |
| ARM64 with chfloat | 1.036× | 1.046× | 1.032× | 1.042× | 0.998× |

The median across individual ARM64 operations was 1.003×.
The largest gains were concentrated in string containers. Selected ARM64
process CPU ratios follow.

| Input | DOM | In situ | View, reused | Owning view, reused | Value |
| --- | ---: | ---: | ---: | ---: | ---: |
| 8-byte strings | 2.889× | 3.274× | 2.667× | 2.057× | 1.273× |
| 24-byte strings | 2.171× | 2.174× | 2.472× | 1.951× | 1.129× |
| 64-byte strings | 1.928× | 1.892× | 2.162× | 1.623× | 1.182× |
| 2,048-member object | 1.444× | 1.368× | 1.403× | 1.523× | 1.465× |
| Booleans | 1.294× | 1.193× | 1.221× | 1.182× | 1.108× |
| Nulls | 1.351× | 1.190× | 1.095× | 1.128× | 1.028× |
| 4,096-byte strings | 0.979× | 0.992× | 0.993× | 0.993× | 0.996× |
| Variable widths | 1.019× | 0.994× | 1.020× | 0.978× | 1.018× |
| Late escape | 0.998× | 0.923× | 1.073× | 0.989× | 1.000× |
| Mixed records | 0.960× | 0.964× | 1.026× | 1.001× | 0.980× |

ARM64 mixed UTF-8 serialization with a reused buffer measured 1.147×.
A separate 24-round run measured 1.155×. For the x86_64 pretty boolean
value writer the full run measured 1.248×, and an isolated executable
with unused functions stripped measured 1.095× over 18 rounds.

The additional 24-round run covered 121 operations, including every
CPU ratio below 0.96×. It did not replace the original observations.
Some results depended on the executable. ARM64 pretty value output for
8-byte strings measured 0.908× twice in the shared-library test, 0.998×
in an isolated executable and 1.038× in the wall-time comparison.
The same isolated check gave 0.980× for 24-byte strings and 0.968× for
a late escape. ARM64 in-situ parsing of 256-byte strings measured 0.959×
in both shared-library runs and 0.979× in isolation. The late-escape
in-situ parser recovered to 0.997× on the longer run. In-situ parsing of
the scalar 123 measured 0.953× in isolation, 0.988× on the longer run
and 1.031× in the original CPU test. These results leave some small
regressions possible. None of the averages guarantees a gain per input.

### Memory

Across the three builds, 96 of the 1,311 recorded byte counts decreased
and the rest stayed the same. These include arena usage, allocated
capacity, input buffers and output storage. Peak RSS is reported separately.

The table shows native ARM64 arena capacity in bytes for fresh documents.
The arena excludes the input buffer. The wide object has decimal keys
and 32-byte values.

| Input | Parser | Before | After |
| --- | --- | ---: | ---: |
| 2,000 strings of 24 bytes | `parse` | 162,003 | 48,000 |
| 2,000 strings of 24 bytes | `parse_view` | 141,680 | 48,000 |
| 2,000 strings of 24 bytes | `parse_owning_view` | 303,600 | 96,000 |
| 2,048-member object | `parse_view` | 261,120 | 81,920 |
| 2,048-member object | `parse_owning_view` | 523,264 | 154,538 |
| 128 strings of 4,096 bytes | `parse` | 1,574,019 | 3,072 |
| 512 uneven strings | `parse_view` | 1,131,080 | 17,648 |

Each RSS sample started a fresh process, generated compact input and kept
the input and parsed document alive until the macOS `getrusage` reading.
The table gives the median peak RSS across 12 alternating process pairs.

| Input | Parser | Before (MiB) | After (MiB) |
| --- | --- | ---: | ---: |
| 500,000 strings of 8 bytes | `parse_view` | 35.92 | 24.30 |
| 500,000 strings of 8 bytes | `parse_owning_view` | 54.17 | 28.11 |
| 100,000 strings of 24 bytes | `parse_owning_view` | 16.42 | 11.75 |
| 100,000 strings of 64 bytes | `parse_owning_view` | 23.19 | 23.19 |
| 100,000-member object | `parse_view` | 21.23 | 15.83 |
| 100,000-member object | `parse_owning_view` | 29.27 | 23.19 |

A single contiguous allocation increased peak RSS by about 2.2 MiB for
100,000 strings of 64 bytes when the input grew dynamically. Reserving
the input in advance removed the difference. The retained owning parser
copies large arrays of wider strings in groups so the allocator can reuse
smaller regions. The native benchmark executable grew from 299,240 to
318,192 bytes, including one additional 16 KiB text page.

One of 21 peak RSS medians rose. For 512 uneven strings in an owning
view it grew from 11.562 to 11.594 MiB (32 KiB, about 0.3%) despite
the arena capacity dropping from 7,917,560 to 4,500,240 bytes.
Arena capacity and process RSS measure different costs.

### Validation and stopping point

All seven CTest targets passed in native ARM64 Release, x86_64 Release
under Rosetta, ARM64 Release with chfloat and ARM64 ASan plus UBSan.
The three Release builds each matched the starting revision on 24,199
inputs. Native comparisons also covered 3,600 array cases, 9,600
string-container cases and 4,099 compact literal cases, including
the 2,097,152-slot reserve limit and both adjacent counts. Cases covered
changed widths, repeated keys, malformed input, escapes, depth limits,
reused documents and output after
overwriting the input of an owning parser.

The variable-width two-pass implementation spent too much time locating
the same delimiters again. Extending the fixed-width probe to 4 KiB
slowed long-string arrays by about 20%. Moving the probe into each
container parser also kept it out of the short scalar path.
An extra full sizing pass for long strings reduced throughput by
26–43% in affected cases. The bounded sampling version avoided both
that scan and excess allocation on 28 combinations of middle width
and length, checked across three parsers. The remaining
measurements bound these conclusions to the workloads and builds tested.

## December 13, 2026 array parsing and serialization

The baseline is the previous working header, SHA-256
`62f65c53affba911f8a3418616de62d726fc63c1de4438d06140adbdf686c6bd`.
Both binaries use the current benchmark driver compiled with
`-std=gnu++17 -O3 -DNDEBUG` on an Apple M4 Max. No chfloat code was changed.

`parse_value` counts a run of plain ASCII strings, remembers a common
length when possible and constructs each string directly in the vector.
An escape, non-ASCII byte or type change returns control to the general
parser at the first unconsumed token. When the old reserve estimate would
reach 4,096 elements and the input starts with at least 2 KiB of plain
string content, the parser uses one pass and picks an initial power of
two between 128 and 4,096 slots based on input length. Reading the full
input twice cost about 20% on uneven long strings.

Compact and pretty writers batch runs of literals, short strings and
numbers into bounded stack buffers. The compact DOM writer alternates
between integer runs and runs of preserved number tokens. It copies the
original decimal spelling without a conversion. A run can end in the
middle of an array or parallel chunk. The next element uses the ordinary writer,
including its existing number formatting and indentation rules.
The cold reserve calculation counts separators and indentation and
preserves the 16 MiB limit on initial estimates. In particular, an empty
output buffer passed to compact numeric `dump_to` avoids an extra measuring
pass. Extending the string sizing scan to 4 KiB slowed cold serialization
of long strings, so the scan stops at strings longer than 64 bytes.

### Throughput

Rebuild the baseline and candidate with the same driver, then run

```sh
python3 benchmark/compare_baseline.py --baseline ./before --candidate ./after \
  --extended --short-scalars --arrays --runs 1 --samples 2 --output comparison.json
```

The comparison alternates the process order. For each operation the
report uses the median paired throughput ratio. Every operation has equal
weight in the geometric mean. The first column of results uses just the operations
shared with the previous suite. The expanded suite gives more weight to
the newly optimized array paths. Neither mean predicts a specific workload.

| Release build | Previous 224 operations | Expanded 270 operations |
| --- | ---: | ---: |
| ARM64 | 1.053× | 1.220× |
| x86_64 under Rosetta | 1.155× | 1.335× |
| ARM64 with unchanged chfloat | 1.068× | 1.270× |

The three builds covered 37 workloads each. No recorded capacity increased.
These wall-clock numbers varied substantially under load, particularly
under Rosetta. For ARM64 the median of the 224 individual ratios was
1.002×. Most of the gain came from a subset of array operations.

For a separate CPU cost comparison, three shared libraries ran in the
same process, two built from the baseline and one from the candidate.
The timer used `CLOCK_PROCESS_CPUTIME_ID`, including worker threads.
Each operation ran in all six library orders after warming up. Within each
round the candidate throughput per CPU second was divided by the geometric
mean of the two baseline throughputs. The following tables use the median
of those six ratios per operation.

| CPU throughput | Previous 224, geometric mean | Expanded 270, geometric mean | Expanded 270, median |
| --- | ---: | ---: | ---: |
| ARM64 | 1.053× | 1.201× | 1.002× |
| x86_64 under Rosetta | 1.058× | 1.231× | 1.003× |
| ARM64 with unchanged chfloat | 1.048× | 1.197× | 1.003× |

| ARM64 array | `parse(value)` | `dump(reuse)` | `dump(dom_pretty)` |
| --- | ---: | ---: | ---: |
| Integers | 1.007× | 1.135× | 4.824× |
| Floats | 1.003× | 1.348× | 5.033× |
| Mixed numbers | 1.016× | 1.040× | 3.943× |
| Booleans | 1.051× | 10.863× | 10.720× |
| Nulls | 1.000× | 9.732× | 15.596× |
| Strings of 8 bytes | 1.616× | 5.201× | 5.388× |
| Strings of 24 bytes | 1.296× | 3.221× | 3.829× |
| Strings of 256 bytes | 1.182× | 0.999× | 0.988× |
| Uneven strings | 1.003× | 0.997× | 1.016× |

### Follow-up checks

CPU ratios below 0.96 received 18 additional rounds. Several large
differences depended on how the program was compiled. For example, the
short-string read-only parser with chfloat measured 0.910× in a multi-mode
executable. In a dedicated executable its machine code matched the
baseline and the CPU ratio was 0.992× over 24 rounds. Under Rosetta,
pretty output for 256-byte strings measured 0.956× in the multi-mode
executable and 0.993× in isolation.

Small losses remain possible. On ARM64 the dedicated compact writer for
mixed UTF-8 measured 0.973× in CPU throughput over 24 rounds, compared
with 1.096× over 18 rounds in the multi-mode executable. Compact output
for mixed records using `value` measured 0.983× and 0.997× respectively.
These results do not establish a speedup for every workload or binary.

The last three numeric loop variants were within 0.1 percentage point
of one another on native compact integer output. Optimizing the initial
integer run alone reached 1.30× there but lost most of the float speedup.
Switching between runs retained gains for all three numeric arrays in
the isolated tests. Further changes to the loop exit checks gave no
consistent improvement across both instruction sets.

### Storage

The table lists capacities in bytes for native ARM64. Cold output means
the first compact `dump` on a new thread. Worker storage is the sum of
four retained chunk string capacities after `dump_to_mt` with four workers,
excluding the joined output. The vector rows exclude string payloads.

| Workload | Storage | Before | After |
| --- | --- | ---: | ---: |
| 20,000 integers | Cold output | 1,280,007 | 108,895 |
| 20,000 integers | Worker storage | 1,600,028 | 108,916 |
| 16,000 booleans | Cold output | 1,024,007 | 88,007 |
| 16,000 nulls | Cold output | 1,024,007 | 80,007 |
| 2,000 strings of 8 bytes | Cold output | 128,007 | 22,007 |
| 2,000 strings of 24 bytes | Outer value vector | 192,000 | 128,000 |
| 512 uneven strings | Outer value vector | 262,144 | 65,536 |
| 128 strings of 4,096 bytes | Outer value vector | 262,144 | 16,384 |

In a separate peak RSS check, each fresh process generated a compact array
of ASCII strings and sampled macOS `getrusage(RUSAGE_SELF).ru_maxrss` after
one `parse_value` call with the input and result alive. Over 16 alternating
pairs, medians fell from 75.17 to 43.36 MiB for 500,000 strings of 8 bytes
and from 25.69 to 16.34 MiB for 100,000 strings of 24 bytes. The uneven
string case measured 11.00 and 10.98 MiB. The ARM64 benchmark executable
grew from 280,216 to 299,016 bytes, including one extra 16 KiB text page.

### Validation

All seven CTest targets passed in native Release, x86_64 Release under
Rosetta, native Release with chfloat and native ASan plus UBSan builds.
Each Release build matched its baseline on 24,199 differential inputs.
Another 3,600 native inputs compared error locations and output hashes
for both DOMs, including partial batches, mixed types, nonzero indentation,
parallel chunks and appending to an existing string. A separate check of
integer output lengths matched `std::to_chars` at signed limits, around
powers of ten and for one million pseudorandom values. The regression
suite also compares batched output against element-by-element serialization
for decimal tokens 510 to 513 bytes long, including the 512-byte buffer
boundary.

## December 12, 2026 parallel spans and escaped strings

The baseline is the array parsing revision below, with header SHA-256
`9d9f8b855ed7d0d697b1c726760342b8fd3453c4d3a867e49b477ea9550cc932`.
The measurements use the same driver and flags as the array comparison.

The parallel parser decodes strings inside disjoint spans of the document's
private input copy. Flat inputs need no worker storage for containers.
For small nested records the allocator sizes each worker's slice from the
number of containers and their initial capacities. Errors, including retries
after slice exhaustion, restore the source bytes once all workers have joined.
When a large string array has too few elements to parallelize, serial parsing
uses the count and boundaries already obtained by the span scan.
After a successful flat parallel parse, the parser releases unused arena
blocks and keeps the parallel root out of the serial arena cache. The latter
matters even with just one block left. In a 15-round comparison after
parsing and dumping the uneven string array on the same thread, caching
that block reduced seven-digit integer throughput to 0.70× the baseline.
Preserving the original cache policy restored it to 1.00×.

Cold capacities in bytes on an Apple M4 Max, native ARM64 Release, exclude
the document input buffer. An existing document cache may retain a larger
allocation from an earlier parse.

| Workload | Storage | Before | After | Reduction |
| --- | --- | ---: | ---: | ---: |
| 512 strings of 4,096 bytes | Parallel | 2,359,296 | 0 | 100% |
| 512 uneven strings | Parallel | 3,145,728 | 0 | 100% |
| 2 MiB object array | Parallel | 2,621,440 | 85,504 | 96.7% |
| 8 MiB object array | Parallel | 9,961,472 | 342,016 | 96.6% |
| 8 strings of 150,000 bytes | DOM arena | 3,600,075 | 1,024 | 99.97% |
| 200 strings of 32 Unicode escape groups | View arena | 149,048 | 72,120 | 51.6% |

In the `unicode_escapes` case, both `parse_view` and `parse_owning_view`
reclaim the unused tail of the latest allocation after decoding. Used
arena bytes fell from 81,600 to 56,000. The input remains untouched.

For a separate macOS peak RSS check, a fresh process constructed a compact
array of strings, each containing a JSON newline escape, 4,096 ASCII bytes,
another newline escape, a tab escape and a UTF-16 surrogate pair. It parsed
the input once with `parse` and sampled `getrusage(RUSAGE_SELF).ru_maxrss`
with the input and document alive. Including input generation, the medians
of 32 runs were 10.23 to 7.95 MiB for 512 strings and 42.50 to 34.22 MiB
for 2,048 strings. Plain strings already used views, so removing their
unused worker capacity had little effect on resident memory.

For `mixed_records` with `parse_view`, the same multi-operation executable
showed a 16 KiB increase in median peak RSS, one macOS page on this host.
The arena capacity stayed at 463,080 bytes and usage fell from 271,294 to
270,272 bytes. A separate executable limited to that workload measured
1.984 MiB median peak RSS for both versions over 48 alternating pairs.

Each of the ARM64, x86_64 under Rosetta and ARM64 with chfloat builds
matched its baseline on 24,199 differential cases, comparing output hashes
and error codes, offsets, lines and columns. The native build also matched
commit `e7a97a2` on the same inputs. All seven CTest targets passed in each
of those three configurations and in an ARM64 ASan and UBSan build.

Across 35 workloads and 224 throughput measurements per build, the
geometric mean of the paired ratios was 1.004× on ARM64, 1.020× under
Rosetta and 0.998× with chfloat. The two-pair measurements are sensitive
to scheduler noise. A 12-round ARM64 check of all 140 parsing cases in
sequence measured 1.001× against the geometric mean of two baseline runs.
No recorded storage capacity increased.

For a cumulative comparison, both the current header and `e7a97a2` were
compiled with the same driver and `-std=gnu++17 -O3 -DNDEBUG` on ARM64.
Using the array command below with `--samples 3`, the geometric mean over
all 224 measurements was 1.080×. The table gives the median paired ratios
for individual operations and the capacity of the outer `value` array.

| Input | Count | parse | parse_value | Array bytes before | Array bytes after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Integers | 20,000 | 1.06× | 1.75× | 1,548,288 | 1,280,000 |
| Long integers | 20,000 | 1.33× | 1.56× | 2,097,152 | 1,280,000 |
| Decimals | 20,000 | 1.20× | 1.90× | 2,097,152 | 1,280,000 |
| Mixed numbers | 10,000 | 1.04× | 2.01× | 896,000 | 640,000 |
| Alternating booleans | 16,000 | 2.04× | 2.37× | 1,251,328 | 1,024,000 |
| Nulls | 16,000 | 2.24× | 2.33× | 1,137,664 | 1,024,000 |

The lower readings warrant some caution. Reused owning-view parsing of
`bmp_strings` measured 0.933× against `e7a97a2` in the full benchmark.
A single-operation driver measured 0.998× against that commit and 0.984×
against the preceding working header over 24 rounds. A minimal program
parsing the same 200 strings measured 0.994× against each baseline over
36 rounds, with 19 and 20 slower runs respectively. On Rosetta, lower
readings for mixed-record `dump(value_reuse)` and escaped scalar `dump(dom)`
did not repeat in the isolated drivers (1.022× and 1.000× over 24 rounds).
The measurements cannot rule out small, build-dependent differences.

## December 12, 2026 array parsing and memory

The baseline for this round is the previous working header with SHA-256
`13515a0b88184c811f59305379e883bb4912b2105b95da831f4877727f368566`.
Both executables use the same benchmark source. The optional `--arrays` flag
adds compact boolean and null arrays, uneven strings, and `parse(value)`
measurements for the primitive arrays. Include `--extended` for mixed numbers
and long integers.

```sh
python3 benchmark/compare_baseline.py --baseline ./before --candidate ./after \
  --extended --short-scalars --arrays --samples 2 --runs 1 --output arrays.json
```

On an Apple M4 Max, native ARM64 Release, each ratio below is the median
of two paired throughput ratios with alternating process order. The sample
counts are small, so use repeated runs when comparing small differences.
The last two size columns measure the outer `std::vector<value>` capacity
in bytes, excluding any separate token storage.

| Input | Count | parse_value | Before | After | Reduction |
| --- | ---: | ---: | ---: | ---: | ---: |
| Integers | 20,000 | 1.76× | 1,548,288 | 1,280,000 | 17.3% |
| Long integers | 20,000 | 1.67× | 2,097,152 | 1,280,000 | 39.0% |
| Decimals | 20,000 | 2.13× | 2,097,152 | 1,280,000 | 39.0% |
| Mixed numbers | 10,000 | 2.09× | 896,000 | 640,000 | 28.6% |
| Alternating booleans | 16,000 | 2.04× | 1,251,328 | 1,024,000 | 18.2% |
| Nulls | 16,000 | 2.08× | 1,137,664 | 1,024,000 | 10.0% |

Large flat arrays of numbers and literals in `parse_value` reserve their
final capacity after validating their elements and separators. If a different
type or a syntax error follows the primitive prefix, the general parser
resumes at that boundary with the usual bounded reserve. A malformed run
of commas cannot inflate the estimate. Numbers retain lazy conversion
and raw spelling.

The next table gives cold document storage in bytes for `parse`. The first
two rows measure committed arena capacity. The others measure total parallel
backing capacity, which can remain in the thread cache after parsing.
Neither counter measures resident pages.

| Input | Storage | Before | After | Reduction |
| --- | --- | ---: | ---: | ---: |
| 16,000 booleans | Arena | 1,232,014 | 384,000 | 68.8% |
| 16,000 nulls | Arena | 1,120,014 | 384,000 | 65.7% |
| 512 uneven strings | Parallel | 9,048,576 | 3,145,728 | 65.2% |
| 2 MiB object array | Parallel | 2,883,584 | 2,621,440 | 9.1% |
| 8 MiB object array | Parallel | 10,747,904 | 9,961,472 | 7.3% |

Compact literal arrays need no copied number tokens. Native DOM parsing
reached 1.91× the baseline for booleans and 2.05× for nulls. Worker estimates
use the length of the longest contiguous partition for skewed inputs and
account for the actual container growth policy. The uneven strings case uses
4,096 bytes per string and 32,768 bytes for every sixteenth string.

For a separate peak RSS check, each newly started process generated one
500,000-element input, called `parse_value` once, and sampled macOS
`getrusage(RUSAGE_SELF).ru_maxrss` with the result alive. The median of
five runs, including input generation, went from 73.1 to 41.3 MiB for integers
and from 79.8 to 52.0 MiB for decimals.

Across 35 workloads and 224 throughput measurements per build, the geometric
mean of the paired ratios was 1.066× on ARM64, 1.063× on x86_64 under Rosetta,
and 1.045× on ARM64 with chfloat. No recorded storage counter increased.
These means include the new array workloads. Each operation has equal weight.

Measurements below 0.965× were retested in rotating order alongside a second
baseline build. Further checks used separate processes. In one single-operation
benchmark, parsing `null` into a reusable view was 1.8% slower. A minimal
`parse_view_into` program measured 0.998× over 18 paired runs, with 0.993× for
the repeated baseline. That difference did not reproduce consistently.

The differential check compared successful dump hashes and error codes,
offsets, lines and columns with the baseline. Each build ran 24,024 cases
including malformed suffixes, late changes of element type, long numbers,
UTF-8, trailing input and depth limits. ARM64, x86_64 under Rosetta, and
ARM64 with chfloat produced matching results for their respective baselines.

## December 12, 2026 legacy numeric arrays

The baseline for this round is the preceding worktree header with SHA-256
`56fe5edd08bfcfe148698532ba0586404254ea318f8f6a9726dee5aed8a553f3`.

Compact `value` serialization shares the integer formatter used by the
document writer. It uses a 512-byte stack buffer to group the writes for an
array's numeric prefix, including prefixes of parallel worker chunks. Raw
numeric spelling is copied verbatim. The writer resumes the general traversal
at the first token that exceeds the buffer, needs double formatting, or holds
a nonnumeric value.

The standard driver ran 32 workloads and 200 throughput measurements in each
of three Release builds on an Apple M4 Max. It used two alternating process
pairs per workload. Reported arena, input-buffer and parallel-storage counters
matched the baseline throughout. Subsequent checks revisit slower operations
against a control built from the same baseline header.

The focused measurements use median paired process CPU times for serial arrays
of 16,000 numbers and arrays of 8,000 mixed numbers. Every dump writes into a
reused string.

| Release build | Integers | Long integers | Floating point | Mixed numbers |
| --- | ---: | ---: | ---: | ---: |
| Native ARM64 | 4.234× | 2.022× | 3.567× | 3.145× |
| x86_64 under Rosetta | 5.224× | 2.793× | 5.613× | 4.639× |
| ARM64 with chfloat | 3.895× | 2.247× | 3.675× | 3.505× |

With four workers, compact `value` output for 18,000 integers, long integers
and floating-point numbers reached 2.049×, 1.522× and 1.696× respectively
in native wall-clock measurements.

All seven CTest targets passed in ARM64 Release, Rosetta x86_64 Release,
ARM64 Release with chfloat, and ARM64 ASan/UBSan. In the three Release
configurations, 12,024 deterministic inputs produced the same output digests
and error coordinates as the baseline. The sample includes all five parser
entry points and 24 large inputs sent through `parse_large`.

The executable code sections matched byte-for-byte in eight separately linked
before-and-after pairs for DOM parsing, in-situ parsing, borrowed and owning
views, and document serialization. These pairs cover native ARM64, Rosetta
and chfloat. In 12 independent process comparisons of legacy object arrays,
the median candidate throughput relative to the same-executable control was
1.003×. Each executable was faster in six comparisons. The parallel string
array measured 1.082× on the focused repeat, with a 1.001× control.

A separate mixed-width UTF-8 scanner accelerated borrowed views to 2.29×
for dense input under Rosetta. In the combined experimental build with chfloat,
the independent guard measured 0.776× for fresh output of a short string
and 0.895× for reused integer-array output. The corresponding controls
measured 1.011× and 1.002×. Narrower scanner variants shifted the slowdowns to
other workloads. The selected revision contains the writer changes.

The object lookup, arena reserve, document move and short-key experiments
exposed trade-offs in separate-process checks. Word comparisons accelerated
wide lookups by up to 6.23× and reduced early hits in small objects to about
0.89×. Stopping an arena reserve scan after its first block helped requests that
fit there but slowed requests that span multiple blocks. Moving into an empty
document measured about 0.87× when the move skipped clearing the old arena.
Accepting whitespace in the short-key fast path also slowed some empty-container
parses. These candidates were excluded.

With the entry header saved in `build/next/base/chjson`, the native matrix can
be reproduced with the following commands. Add `-arch x86_64` or the chfloat
include path to both compiler commands for the other configurations.

```sh
c++ -std=gnu++17 -O3 -DNDEBUG -Ibuild/next/base benchmark/benchmark_main.cpp -o build/next/base-bench
c++ -std=gnu++17 -O3 -DNDEBUG -Iinclude benchmark/benchmark_main.cpp -o build/next/ship-bench
python3 benchmark/compare_baseline.py \
  --baseline build/next/base-bench --candidate build/next/ship-bench \
  --extended --short-scalars --runs 1 --samples 2 \
  --output build/next/ship-full-native.json
```

## December 12, 2026 decimal arrays and compact output

The baseline is `e7a97a24bf49844f8c24e7dfedf0a31b988bb983`. The decimal
array scan validates the integer part without accumulating an unused integer
value. It reuses the general fraction and exponent scanner. When the C
conversion backend is selected, the fast path can convert text directly from
the document's backing storage. The large parallel parser reads its terminated
buffer. The serial parser temporarily terminates each validated token in its
private copy and restores the following byte before publishing the value.

Compact output batches plain string members of wide root objects in a
1,024-byte buffer. The wide writer resumes ordinary scalar formatting at the
first field it cannot batch. A nested member hands control back to the
iterative traversal at that member's separator. Parallel compact numeric arrays
use the same buffered number writer as serial output. Error reporting searches
a long suffix for the preceding newline a word at a time.

Each Release build on the Apple M4 Max measured 32 workloads and 200
operations. For each workload, the driver ran two alternating process pairs
with one timed repetition per process. The ratios are medians of the paired
throughputs. The geometric mean gives every operation equal weight.

| Configuration | Floating-point array DOM parse | Wide object compact dump | Wide object compact dump with reuse | Geometric mean |
| --- | ---: | ---: | ---: | ---: |
| Native ARM64 | 1.153× | 3.139× | 3.423× | 1.020× |
| x86_64 under Rosetta | 1.196× | 3.484× | 3.643× | 1.017× |
| ARM64 with chfloat | 1.031× | 3.482× | 3.416× | 1.005× |

The wide object contains a nested value at the end of a long run of string
members. Every arena, input-buffer and parallel-storage metric reported by the
driver matched the baseline.

In separate ARM64 process-CPU measurements, the wide writer reached **1.353×**
with 128-byte string members and **1.000×** with 256-byte members. The small
16-member object measured **0.951×** with 24-byte strings and **0.977×** with
128-byte strings. The corresponding same-executable controls gave **0.955×**
and **0.977×**. The earlier wide writer modified the shared shallow-object
loop and repeatedly slowed the small-object cases. The selected implementation
keeps that loop and enters the wide writer from the root-object branch.

With four workers and a reused output string, compact dumps of 18,000
floating-point and long-integer elements reached **2.786×** and **2.146×**
on ARM64. Selecting the buffered writer inside numeric chunks recovered the
record and empty-container timings seen when all chunks used the general loop.
Error reporting at the end of one million bytes of whitespace reached
**1.971×** with the last newline 300,000 bytes before the error. The
same-executable error control measured **0.999×**.

All seven CTest targets passed in each of four builds. These were native ARM64
Release, x86_64 Release under Rosetta, ARM64 Release with chfloat, and ARM64
ASan/UBSan. Across 24,000 deterministic inputs, all five parser entry points
matched the baseline on serialized output and error positions. Separately,
each architecture matched 8,192 array runs on numeric result digests,
`errno` and exception flags across four rounding modes.

Experiments covered the scheduling queue, batch cutoffs, legacy number
construction, pretty output, error scans, and several decimal converters.
Computing decimal values directly with binary64 arithmetic accelerated conversion
but changed the observable `FE_INEXACT` flag for some inputs. The selected
scanner keeps the configured conversion backend.

```sh
mkdir -p build/dec12/base/chjson
git show e7a97a24:include/chjson/chjson.hpp > build/dec12/base/chjson/chjson.hpp
cmake -S . -B build/dec12/verify -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_BENCHMARKS=ON -DCHJSON_BUILD_CONFIG_TESTS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/dec12/base"
cmake --build build/dec12/verify --parallel
ctest --test-dir build/dec12/verify --output-on-failure
python3 benchmark/compare_baseline.py \
  --baseline build/dec12/verify/chjson_baseline_bench \
  --candidate build/dec12/verify/chjson_bench \
  --extended --short-scalars --runs 1 --samples 2 \
  --output build/dec12/verify/throughput.json
```

## December 2, 2026 arena statistics and document reset

The public header in this round has SHA-256 `a8adf8962c7a4a57375dfcbde87807232dbeb12a43005d5724d277663f03d962`. Its baseline is `62ce79723d73796ba49d6b0cf783e1982e996bc4dfd3e0d4a4e0470905cbd741`, the default retained after the short-string follow-up. A document memory snapshot now accumulates committed and used bytes together while walking the arena blocks once. The two counters follow the field order in each block header. The allocator needs no extra counters or per-allocation updates. A document reset releases worker resources and destroys the arena directly, skipping the pass that marks blocks reusable during a clear.

| Release configuration | Snapshot, 4 blocks | Snapshot, 12 blocks | Snapshot, 20 blocks | Reset, 4 live blocks | Reset, 8 live blocks | Reset, 12 live blocks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| ARM64 | 1.333× | 1.826× | 1.825× | 1.040× | 1.047× | 1.030× |
| x86_64 under Rosetta 2 | 1.239× | 1.523× | 1.965× | 1.047× | 1.087× | 1.093× |
| ARM64 with chfloat | 1.334× | 1.606× | 1.797× | 1.033× | 1.017× | 1.029× |

Each entry is the median paired speedup from 18 balanced fresh-process comparisons on a shared Apple M4 Max. A second copy of the baseline measurement provided a timing control. There were 102 lifecycle cases per build, including empty arenas, partially consumed snapshots, retained empty blocks, and resets after a clear. Every primary median below baseline received 36 further measurements, along with full-snapshot and reset guards. Static callers reading only used bytes, committed bytes or input capacity generated the same instructions before and after the change on all three builds. [Raw timings, source for the lifecycle benchmarks and reconstruction patch](results/2026-12-02-arena-lifecycle.json)

For resets after a prior clear on ARM64 with chfloat, the 8- and 12-block repeat medians were 0.997× and 0.999×. The candidate took longer in 20/36 and 18/36 comparisons respectively. For the weaker single-field readings, separately built dedicated reader executables matched the baseline machine-code section for each tested field and configuration. Shared-host timing still fluctuated between repeated executions of identical code.

All three Release builds ran the standard driver with 32 workloads, 200 throughput cells, three alternating process pairs and three timed repetitions. Their benchmark machine-code sections (`__TEXT,__text`) matched the respective baseline byte-for-byte. In 27 additional native process triples the short-string reuse ratio was 0.996×, with a 0.997× same-binary control. Reusing output for the late nested object gave 1.012×, with a 1.012× control. The existing limitations of those writers remain.

The change passed all seven CTest targets in native Release, ASan/UBSan, Rosetta and ARM64 with chfloat. Regression coverage includes a live block between two unused reserved blocks, releasing a parsed document's parallel storage and parsing another input into it. A separate deterministic sequence exercised 100,000 operations and checked both documents after every operation. Usage and capacity matched the individual arena counters, and the complete sequence matched the baseline digest on all three numeric builds.

Other trials removed the preliminary sizing pass from explicit parallel dumps, skipped the thread pool for single-item containers, grouped short-string bytes, and maintained an eager committed-byte count. Faster parallel array dumps came with slower scalar cases in separate-process checks. Eager accounting reduced native owning-view throughput for a Boolean scalar to 0.73×. Counting the first and last arena blocks separately helped some multi-block snapshots but slowed static reads from a single block. The shipped reduction keeps the individual-field readers intact.

The following commands reconstruct this round's baseline from the shipped header and run the snapshot comparison. Use the reconstructed header when reproducing the earlier December 2 sections below.

```sh
mkdir -p build/lifecycle/base/include/chjson
cp include/chjson/chjson.hpp build/lifecycle/base/include/chjson/
python3 -c 'import json,sys; sys.stdout.write(json.load(open("benchmark/results/2026-12-02-arena-lifecycle.json"))["reverse_patch_from_shipped"])' | patch -s -p1 -d build/lifecycle/base
python3 -c 'import json,pathlib; r=json.load(open("benchmark/results/2026-12-02-arena-lifecycle.json")); pathlib.Path("build/lifecycle/static.cpp").write_text(r["reproduction"]["static.cpp"])'
c++ -std=gnu++17 -O3 -DNDEBUG -Ibuild/lifecycle/base/include build/lifecycle/static.cpp -o build/lifecycle/before
c++ -std=gnu++17 -O3 -DNDEBUG -Iinclude build/lifecycle/static.cpp -o build/lifecycle/after
build/lifecycle/before 12 0 0 180000
build/lifecycle/after 12 0 0 180000
```

## December 2, 2026 follow-up on short strings and late nested objects

At the end of this follow-up, the public header was byte-for-byte identical to the version that entered it (SHA-256 `62ce79723d73796ba49d6b0cf783e1982e996bc4dfd3e0d4a4e0470905cbd741`). The two reported output bottlenecks can both be accelerated. Each candidate also slowed another workload in repeated measurements, so none qualified for the default build. The preceding round's numeric-array, parsing and parallel-memory improvements are still present. Its two reported output regressions remain open in the default build.

The broad candidate scans and copies plain spans during in-situ escape decoding, batches adjacent escapes, reduces arena allocation overhead, and writes consecutive plain string members of a wide object into a bounded buffer. A control byte or nested member returns control to the general writer at the correct separator. The following ratios compare the **experimental patch** with the version entering this follow-up. The mean gives equal weight to each of the 200 workload/operation combinations.

| Release configuration, Apple M4 Max | Short string, reused output | Late nested object, reused output | Geometric mean |
| --- | ---: | ---: | ---: |
| Native ARM64 | 1.152× | 3.263× | 1.065× |
| x86_64 under Rosetta 2 | 1.126× | 3.253× | 1.071× |
| Native ARM64 with chfloat | 1.390× | 3.276× | 1.064× |

In independent native processes timing just the selected operation, the two target ratios were 1.160× and 3.150×. Against the earlier `b8ecc87e…` baseline, the broad candidate's full native matrix gave 1.235× and 3.195× for the targets and 1.114× overall. The independent checks also reproduced losses. Values in the final column compare two measurements of the same previous executable in the same rounds.

| Change evaluated independently | Configuration and operation | Candidate / previous, separate processes | Previous / previous |
| --- | --- | ---: | ---: |
| Broad candidate | Native, mixed UTF-8, reused output | 0.959× | 0.993× |
| Broad candidate | Native, mixed records, DOM parse | 0.967× | 1.000× |
| Broad candidate | Rosetta, empty containers, DOM parse | 0.898× | 0.996× |
| Short quote encoder and wide root-object prefix only | Native, escaped short string, fresh output | 0.956× | 1.000× |
| Wide root-object prefix alone | Native, integer array, reused output | 0.964× | 1.005× |
| Wide root-object prefix, short quote table and dense-escape writer | Rosetta, null scalar, reused output | 0.892× | 0.999× |

The broad candidate improved sparse escaped-string in-situ parsing by 7.5% in the independent native check. Its empty-container DOM parse lost to the previous Rosetta build in all 15 independent CPU-time rounds. Moving the optimization into the short encoder recovered some unrelated scalar output performance, but fresh escaped short strings still lost in 13 of 15 native process rounds. Even the isolated object-prefix change lost integer-array output throughput in 19 of 20 independent native rounds. These changes affect the generated code of a header-only library. The timings establish the executable-level effect on this machine. They do not identify instruction layout as its cause.

**Verification.** Each of the three configurations exercised 32 workloads and 200 distinct operations. For the broad candidate, five rotated fresh-process rounds used three timed repetitions per executable. Every primary cell below either baseline went through an in-process wall-time check, followed by process-CPU-time and separate-process checks for selected losses. All comparisons included a second previous-build measurement. The results file records the ordering method, iteration counts and all raw rates. Five repository JSON files provided another 30 native workload/operation pairs. The native supplemental cases covered four batch sizes, a late error with and without newlines, and an array of 2.4 million floating-point numbers. Across 32 workloads and three configurations the broad candidate did not increase any reported arena, input-buffer or parallel-storage counter versus the previous version.

Both the default header and the broad candidate passed all seven CTest targets under native Release, ASan/UBSan, Rosetta and ARM64 with chfloat. Five parser entry points matched the original baseline on output and error locations across 210,240 differential inputs. Each of the three numeric configurations also matched 2,000,000 integer outputs and 600,000 decimal inputs across four rounding modes. After restoring the default, the repository comparison driver ran the complete matrix again with its original iteration counts and three process pairs per configuration.

The patch applies to the archived 62ce7972 baseline reconstructed above. Its resulting SHA-256 is `614abd84b3d9c92980c68d283243c7f827c0d960e82ac0a38bdcefdb90671cff`. To reproduce its native comparison without changing the checkout's header, build both benchmark executables against separate include directories. [Experimental patch](results/2026-12-02-chjson-candidate.patch) · [Full matrices, repeat measurements and header hashes](results/2026-12-02-chjson-regression-followup.json)

```sh
mkdir -p build/repro-followup/include/chjson
cp build/lifecycle/base/include/chjson/chjson.hpp build/repro-followup/include/chjson/
patch -s -p1 -d build/repro-followup < benchmark/results/2026-12-02-chjson-candidate.patch
c++ -std=gnu++17 -O3 -DNDEBUG -Ibuild/lifecycle/base/include benchmark/benchmark_main.cpp -o build/repro-followup/previous
c++ -std=gnu++17 -O3 -DNDEBUG -Ibuild/repro-followup/include benchmark/benchmark_main.cpp -o build/repro-followup/candidate
python3 benchmark/compare_baseline.py --baseline build/repro-followup/previous \
  --candidate build/repro-followup/candidate --extended --short-scalars --runs 3 \
  --samples 5 --output build/repro-followup/comparison.json
```

## December 2, 2026 incremental measurements

The baseline is the final header from the December 1 follow-up (SHA-256 `b8ecc87ed7c90504450fbbe4cc6402649c6da0920d81488cce4480dc2042f131`). On the shared Apple M4 Max, the equal-weight geometric mean across 32 workloads and 200 operations was **1.046×**. The median was **1.006×** and 120 cells measured at or above baseline. Each cell uses the median of five alternating Release process pairs, with three timed runs per executable. A value above one indicates higher throughput. [Paired readings, memory measurements and header hashes](results/2026-12-02-arm64.json)

| Numeric array | Compact dump | Compact dump, reused output |
| --- | ---: | ---: |
| integers | 1.372× | 1.385× |
| long_integers | 1.071× | 1.105× |
| floats | 1.985× | 2.103× |
| mixed_numbers | 1.827× | 1.915× |

| Workload | DOM parse | Owning view, reused document |
| --- | ---: | ---: |
| objects | 1.002× | 1.145× |
| mixed_records | 1.006× | 1.092× |
| late_nested_object | 0.965× | 1.245× |
| mt_objects_2m | 1.020× | 1.013× |
| mt_objects_8m | 1.033× | 1.053× |

The read-only string parser sizes pairs of adjacent Unicode escapes together, then validates each code point during decoding. On the Unicode-escape workload, the borrowed and owning views measured 1.228× and 1.266×. The parser reads the first eight digits of a long integer together. It switches back to scalar reads for short runs and resumes whole-word loads when long tokens recur. The long-integer array measured 1.263× for DOM parsing and 1.258× for owning-view reuse. The array writer emits decimal digits in groups and preserves the original spelling of raw number tokens. Owning views copy plain strings into available arena space directly. Parallel parsing sizes its initial worker buffers from the spans already found by the splitter. Large slices use a 16 KiB granularity within their previous per-worker budget to reduce the number of partially occupied pages. Parallel dumping reserves the combined output size after the worker strings are ready. For the 8 MiB workload with four workers, fresh compact output measured 1.643× for the arena DOM and 1.435× for the legacy DOM. Reusing the destination measured 1.210× and 1.163× respectively.

| Objects workload | Cold parallel capacity, bytes | Peak RSS, parse only | Peak RSS, parse then four-worker compact dump |
| --- | ---: | ---: | ---: |
| 2 MiB | 6,365,440 → 2,883,584 | 6.44 → 6.27 MiB | 14.95 → 12.30 MiB |
| 8 MiB | 16,777,216 → 10,747,904 | 19.27 → 19.28 MiB | 56.83 → 44.66 MiB |

Peak RSS is the median of 11 independent processes per build and includes input generation. The cold capacity is the document's allocated parallel storage. The release benchmark executable occupied 278,200 bytes before and 278,768 bytes after the change.

### Regression and stopping checks

The lowest primary cell was `scalar_string` / `dump(reuse)` at 0.894×. Both order-paired medians and separate process medians were checked. The 92 cells below baseline by either calculation received 31 warm alternating pairs in a separate driver. Their lowest result was 0.962× for `scalar_float` / `parse(in_situ)`. A longer 41-pair check of every recheck below 0.98 and selected scalar and object operations had a minimum of 0.957× for `scalar_string` / `dump(reuse)`. The four archived JSON inputs measured 0.961–1.153× across 24 operations. The secondary 52-cell comparisons measured 1.099× under Rosetta x86_64 and 1.102× on ARM64 with chfloat.

For each selected operation, 15 further comparisons rotated one candidate process and two baseline processes to estimate run-to-run variation. The lowest selected cell in that check was 0.906× for `late_nested_object` / `dump(reuse)`. For serializing individual JSON values into new strings, the ratios were zero 1.400×, true 2.891×, null 1.215×, exponent 1.090×. No secondary cell fell below 0.95× and no supplemental case fell below 0.97× in their paired medians.

Extending the new integer writer to scalar appends slowed short scalar output, so the final change uses it only for numeric arrays. Key lookup variants accelerated selected key widths but slowed other widths or early hits. An alternative floating-point parser changed the exception flags or `errno` in 47,339 of 800,000 comparisons. Grouping the split spans more tightly cut throughput on the large object parse. An intermediate iteration measured 1.027× on the same matrix and 0.872× on a longer check of borrowed empty containers. A subsequent iteration measured 1.028× overall, but fresh-process checks found that returning zero and null still cost more than the baseline. Moving string and container handling out of the numeric and literal paths addressed this cost. The process-level rechecks are included in the data. Later experiments compared a single escape or four escapes per sizing step with the retained pair. The 768-byte numeric output buffer requires 256 extra stack bytes per call and showed mixed timing results across builds. The accepted implementation keeps the original 512-byte buffer. A two-block check for 17–32 byte strings improved plain text, but an escape at the final byte of a 17-byte value reduced throughput by 8.3% against the retained header. A four-word escape scan improved the medium-width cases and gave 0.952× baseline when returning a short plain string. Neither scan was retained. The individual readings are in the data. These trials and the remaining slower measurements bound the performance conclusion to the tested configurations.

All seven CTest targets passed in native Release, ASan/UBSan, Rosetta x86_64 and ARM64 with chfloat. Five parsing APIs produced matching output signatures and error locations across 159,480 differential inputs, including byte mutations in consecutive Unicode escapes and arrays with changing integer widths. On each of the three numeric builds, 2,000,000 integer outputs matched `std::to_chars` and 600,000 decimal values matched the configured backend bit-for-bit across four rounding modes. A further 800,000 decimal inputs produced matching double bits, exception flags and errno on native ARM64 in both the DOM and owning-view APIs. Regression tests cover integer-width boundaries, raw-token lengths, uneven nested objects, owned string lifetimes, prefixed parallel output and a zero parallelization threshold on empty containers.

To reproduce the primary comparison in this checkout, the saved baseline header is in `build/dec2/base/chjson/chjson.hpp`. Its Git blob is `7b87ee05b4bb2e2b500df94230c7510b12703f1e`. The result file includes a reverse patch for reproducing that baseline from the candidate on another checkout. The commands below reconstruct and verify it in a fresh build directory.

```sh
mkdir -p build/dec2/reproduce-base/chjson
cp build/lifecycle/base/include/chjson/chjson.hpp build/dec2/reproduce-base/chjson/chjson.hpp
python3 -c 'import json,sys; sys.stdout.write(json.load(open("benchmark/results/2026-12-02-arm64.json"))["baseline"]["reverse_patch_from_candidate"])' | patch -s -p1 -d build/dec2/reproduce-base
python3 -c 'import hashlib,json,pathlib; p=pathlib.Path("build/dec2/reproduce-base/chjson/chjson.hpp"); assert hashlib.sha256(p.read_bytes()).hexdigest()==json.load(open("benchmark/results/2026-12-02-arm64.json"))["baseline"]["header_sha256"]'
cmake -S . -B build/dec2/reproduce -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_CONFIG_TESTS=ON -DCHJSON_BUILD_BENCHMARKS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/dec2/reproduce-base"
cmake --build build/dec2/reproduce --config Release --parallel
ctest --test-dir build/dec2/reproduce -C Release --output-on-failure
python3 benchmark/compare_baseline.py --baseline build/dec2/reproduce/chjson_baseline_bench \
  --candidate build/dec2/reproduce/chjson_bench --extended --short-scalars \
  --runs 3 --samples 5 --output build/dec2/reproduce/throughput.json
```

## December 2026 follow-up

The baseline is `237bfcdb840912bdcc762ad6192e30b061c431b8`. Both executables use the same benchmark source and C++17 Release flags. The primary measurements used a shared Apple M4 Max host, macOS 26.1 and Apple Clang 17. Each of the 32 workloads ran in five process pairs with alternating order and three timed runs per process. Each cell below is the median of the five paired throughput ratios. Across the 200 cells the equal-weight geometric mean was **1.172×**, the median was **1.029×**, and 158 cells measured at or above baseline. [All paired samples, storage counts and binary hashes](results/2026-12-01-arm64-followup.json)

| Input | DOM parse | In situ reuse | Borrowed view reuse | Owning view reuse | Compact dump | Compact dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| integers | 1.95× | 1.92× | 1.95× | 2.39× | 2.50× | 2.68× |
| long_integers | 1.23× | 1.23× | 1.23× | 1.36× | 1.89× | 1.89× |
| floats | 1.24× | 1.23× | 1.26× | 1.23× | 1.94× | 2.01× |
| bmp_strings | 13.91× | 14.72× | 16.89× | 12.75× | 1.21× | 1.15× |
| unicode_escapes | 1.24× | 1.27× | 1.17× | 1.17× | 1.10× | 1.16× |
| mixed_utf8 | 1.40× | 1.40× | 1.48× | 1.43× | 1.14× | 1.12× |
| empty_containers | 0.99× | 0.97× | 1.01× | 1.02× | 1.20× | 1.26× |
| mixed_records | 1.02× | 1.00× | 0.98× | 1.01× | 1.06× | 1.06× |
| scalar_seven_digits | 0.99× | 1.00× | 1.03× | 1.02× | 1.07× | 1.04× |
| scalar_exponent | 1.59× | 0.99× | 1.07× | 0.99× | 2.09× | 0.92× |

Integer arrays now fill reserved slots directly. Numeric-array serialization batches digits, raw tokens and separators in a bounded buffer. Object keys and long string arrays need fewer appends. Plain quoted strings of 17–32 bytes are emitted in one append with two bounded 16-byte copies. Short quoted roots construct the returned string directly from the encoded bytes. Short numeric tokens use bounded copies for both stable storage and the conversion scratch buffer. Arena resets visit the blocks reached by the last allocation. Short, exactly representable decimal roots can skip the general floating-point converter. For plain fractions whose final digit already proves inexactness, the parser goes directly to the configured converter. Validation of long runs of three-byte UTF-8 now handles the special second-byte bounds for E0 and ED in groups. The `bmp_strings` generator deliberately alternates those leads. The mixed UTF-8 row includes several byte widths and is a better reference for heterogeneous text.

### Checks on weaker results

For the 44 cells below baseline under either primary median calculation, a second driver ran one benchmark operation at a time, alternating two separately compiled libraries in the same process for 31 pairs. The lowest paired median in this check was **0.966×** for `scalar_float` / `parse(owning_view_reuse)` (primary **0.984×**). The primary run and isolated recheck both remain in the data. On three archived JSON files, 17 pairs for each of six operations gave medians of 0.984–1.119×. A separate 11-pair release-process comparison of 16 decimal roots gave 1.067–1.585× for DOM parsing, with the lowest result on `0.00000000000000000001` (45.1 to 42.3 ns per document, separately measured medians). A longer 41-pair check gave short string dump 1.254×, 7-digit dump 1.001×, 9-digit dump 1.001×, Chinese DOM parse 1.003×, nested-tail owning view 0.987×, scalar_float parse(owning_view_reuse) 1.064×, archived JSON owning view 0.993×.

The secondary matrices used ten workloads and 68 cells apiece with five process pairs. Their geometric means were 1.570× on x86_64 under Rosetta and 1.428× on ARM64 with optional chfloat revision `80bd502`. Native x86 hardware, Windows and Linux were outside this measurement set.

### Batches, errors and large numeric arrays

For the small-object batch workload, 2, 8, 16 and 32 documents per call reached 14.0–39.1× across nine alternating process pairs. The caller can finish up to 1 KiB of input directly, with a cap of 128 documents. Reading the error position after 100,000 bytes of whitespace reached 1.8–2.1× across five newline spacings.

On 1,200,000 floating-point elements, median DOM throughput rose from 528 to 665 MiB/s. On 2,400,000 elements the baseline lost 15 values at the worker boundaries on this host. The revised splitter shares one comma boundary between neighboring ranges, verifies each element count and waits for all workers before fallback. It returned all 2,400,000 at a median of 5211 MiB/s. The benchmark rejects an incorrect count before timing. The Apple strtod path also uses the platform C locale directly to avoid contention between workers.

### Resource use and correctness

All 32 workloads reported matching arena usage, committed storage, input capacity and parallel storage on both revisions. The native benchmark executable measured 280,056 bytes for the baseline and 278,192 bytes for the candidate. Nine pairs of new processes per input measured peak RSS on five workloads. The difference between process medians ranged from -16 KiB on `mixed_records` to +656 KiB on `mt_objects_8m`. The report includes every RSS sample.

The seven CTest targets passed in native ARM64 Release, ARM64 ASan + UBSan, x86_64 Release under Rosetta and ARM64 with optional chfloat. Across five parsing APIs, two 60,000-input differential corpora matched the baseline on error code, offset, line, column and serialized output digests. A further 600,000 decimal inputs per build matched the configured conversion backend bit for bit across four rounding modes on native ARM64, x86_64 under Rosetta and ARM64 with chfloat. Tests also cover negative zero and malformed numeric arrays at partition boundaries.

### Stopping point and reproduction

We retained the 512-byte numeric output buffer. Both 256 and 1,024 bytes improved selected rows and lost throughput on others. Wider UTF-8 groups slowed short ordinary text, and replacing the integer-array scan with `std::from_chars` slowed long-integer arrays. Forcing inlining throughout short-root dispatch also hurt multiple scalar cases. A 64-byte quoted-string buffer slowed some string workloads compared with the preceding candidate. Two bounded word copies for 17–32 bytes improved output for wide objects with a nested tail, so we retained that version. Separately outlining the returned short-string formatter gave smaller gains on short strings and reduced numeric-root dump throughput, so we kept the direct return. The preceding version measured 1.1713× on the same matrix and the final version measured 1.1719× in a separate run. These full-matrix differences are small relative to the variation between processes. The observed trade-offs and the remaining slower cells limit the conclusion to the tested workloads and platforms.

```sh
mkdir -p build/followup-base/chjson
git show 237bfcd:include/chjson/chjson.hpp > build/followup-base/chjson/chjson.hpp
cmake -S . -B build/followup -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_CONFIG_TESTS=ON -DCHJSON_BUILD_BENCHMARKS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/followup-base"
cmake --build build/followup --config Release --parallel
ctest --test-dir build/followup -C Release --output-on-failure
python3 benchmark/compare_baseline.py --baseline build/followup/chjson_baseline_bench \
  --candidate build/followup/chjson_bench --extended --short-scalars \
  --runs 3 --samples 5 --output build/followup/throughput.json
build/followup/chjson_bench 16 5000 3 batch 2
build/followup/chjson_bench 100000 600 3 late_error 80
build/followup/chjson_bench 2400000 5 3 large_floats
```

## December 2026 optimization round

The baseline is the header at `e8404796e3fb2578182fc2869c7b601991507e50`, the revision immediately before this round. Both binaries use the current benchmark source and the same C++17 Release flags. Measurements were made on an Apple M4 Max with Apple Clang 17. Each workload has five independent process pairs with alternating order and three timed runs per process.

The string scanner checks long ASCII runs in fixed-size blocks that the compiler can vectorize. UTF-8 validation groups adjacent scalars of the same width and falls back to individual validation at the first unclassified block. Plain object keys up to 31 bytes can consume their colon in the same scan. A shared read-only escape decoder copies the validated prefix once and reserves a tighter bound on decoded bytes. In-situ decoding skips newline searches in already validated string content while retaining source error positions.

Complete short scalar documents skip recursive dispatch. Number scanning handles short integer prefixes and decimal suffixes separately. Integer output writes groups of decimal digits into a bounded buffer. Compact and pretty scalar output bypass container traversal, short quoted strings use one append, and pretty indentation uses a bulk append. The parallel span splitter scans a single bulk copy in the document buffer. Single-document batches bypass thread-pool submission. Public parse and dump APIs, depth limits, number conversion backends, and the input ownership rules are preserved.

### Local throughput

Each entry is candidate throughput divided by baseline throughput. The complete report includes absolute speeds and every sample for all 30 workloads and 188 operation/workload combinations. [Machine-readable measurements](results/2026-12-01-arm64.json)

| Input | Parse DOM | In situ | Borrowed view | Owning view | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| small_object | 1.08× | 1.10× | 1.12× | 1.16× | 1.07× | 1.09× |
| objects | 1.02× | 1.04× | 1.05× | 1.07× | 1.02× | 1.05× |
| integers | 1.13× | 1.16× | 1.21× | 1.13× | 1.22× | 1.20× |
| floats | 1.09× | 1.11× | 1.12× | 1.09× | 1.06× | 1.08× |
| strings | 1.48× | 1.48× | 1.65× | 1.46× | 1.71× | 1.73× |
| dense_escapes | 1.72× | 1.71× | 1.56× | 1.51× | 3.15× | 3.16× |
| utf8_strings | 4.06× | 4.07× | 4.41× | 3.50× | 1.72× | 1.73× |
| mixed_utf8 | 1.50× | 1.50× | 1.46× | 1.41× | 1.69× | 1.74× |
| mixed_numbers | 1.13× | 1.14× | 1.15× | 1.13× | 1.20× | 1.16× |
| mixed_records | 1.00× | 1.02× | 1.12× | 1.09× | 0.98× | 1.01× |
| mt_objects_8m | 1.18× | 1.23× | 1.29× | 1.34× | 1.12× | 1.61× |

Across the 188 cells, the median throughput ratio was **1.23×** and the equal-weight geometric mean was **1.34×**. The process medians favored the candidate in 185 cells. The host was shared during the measurements. We repeated all 3 cells where either the ratio of medians or the median of five paired ratios was below 1.00, using 21 alternating pairs per operation. The lowest follow-up paired median was 1.007× for `mixed_records` / `parse(dom)`. The JSON includes all primary and follow-up samples.

Two archived JSON reports from this repository added file-based coverage. Eleven alternating pairs per operation across both files gave median ratios of 0.99× to 1.08×. For a one-document batch, five independent samples of 20,000 calls gave a median of 4,953 ns/call on the baseline and 89 ns/call on the candidate.

An additional 11 independent process pairs isolated the empty-container workload, which varied widely during tuning. The borrowed-view parser won 8 of the 11 pairs. Its median paired ratio was 1.065×.

A longer file comparison used 31 pairs of 90 iterations per operation. Median ratios ranged from 0.996× to 1.069×. The weakest result was 2026-10-13-arm64-followup.json / `dump(dom)`. Small differences on these files should be interpreted alongside both sets of raw pairs.

### Stopping point

Doubling the ASCII and UTF-8 block widths gave a median of 0.989× relative to the retained implementation. The slowest cell was `utf8_strings` / `parse(in_situ)` at 0.536×.
Moving read-only escape decoding into one non-templated routine gave a median of 0.998× relative to the retained implementation. The slowest cell was `dense_escapes` / `parse(view_reuse)` at 0.597×.
Scanning indentation in larger words improved parsing the archived files while slowing compact-object and mixed-record paths. Accepting whitespace in the short-key probe also improved some mixed records at a cost to other container inputs.
Trials with unconditional word probes for short integers and a different floating-point converter also produced workload-specific losses. The retained implementation uses the existing floating-point backends.

The native Release benchmark executable grew from 258,248 to 259,520 bytes (+0.49%). The binary contains the benchmark and all exercised library modes. Individual applications instantiate a different set of functions.

### Storage and correctness

For the 2,000-string dense-escape payload with string length parameter 64, both read-only modes used **432,000 arena bytes**, down from **816,000**. The same check on sparse escapes went from 204,000 to 190,000 bytes. These counts describe live arena storage. Process RSS depends on the allocator and the rest of the application.

All seven CTest targets passed on native ARM64 Release, ARM64 ASan + UBSan, x86_64 Release under Rosetta, and ARM64 Release with optional chfloat revision `80bd502`. The configurations exercise allocation failure injection, disabled caches, the internal allocator, strtod, low MT thresholds and disabled RTTI. The primary throughput matrix uses the checkout's default floating-point backend without optional chfloat headers. The JSON includes a separate numeric throughput comparison with the same `80bd502` backend on both sides.

Two deterministic differential corpora contained 60,000 inputs each. Across five parse APIs, both revisions produced the same error codes, offsets, line/column numbers, and serialized-output digests. The corpora cover structured documents, short roots, truncation, malformed tokens, depth limits, trailing data and prefix parsing.

The repository also references optional chfloat revision `c504782`. When explicitly supplied, this dependency returns an incorrect double for some long mantissas, including `0.1333333333333333333`. Both the unmodified baseline and the candidate failed the same five configurations on the existing long-number test. Calling that version of chfloat directly reproduced the discrepancy. These runs are separate from the four passing builds above.

### Reproduce this round

```sh
mkdir -p build/dec-base/include/chjson
git show e8404796:include/chjson/chjson.hpp > build/dec-base/include/chjson/chjson.hpp
cmake -S . -B build/dec-check -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_CONFIG_TESTS=ON -DCHJSON_BUILD_BENCHMARKS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/dec-base/include"
cmake --build build/dec-check --config Release --parallel
ctest --test-dir build/dec-check -C Release --output-on-failure
python3 benchmark/compare_baseline.py --baseline build/dec-check/chjson_baseline_bench \
  --candidate build/dec-check/chjson_bench --extended --short-scalars \
  --runs 3 --samples 5 --output build/dec-check/throughput.json
```

Use the executables under `Release` with a multi-configuration generator. The measurements apply to the listed hardware, toolchain and inputs.

## October 2026 optimization rounds

- Number scanning and integer conversion share a pass. Long integer runs combine
  eight digits at a time and check the signed range after validation; oversized
  integers retain their original tokens. A bounded scalar path handles input
  tails of up to eight bytes, including floats and exponents, without setting up
  word scanning or rescanning a float token. Eager/lazy variants keep numeric
  scratch state outside recursive value dispatch; read-only floats remain lazy.
- Read-only string sizing consumes consecutive escapes together, avoiding repeated
  calls to the ordinary-text/UTF-8 scanner between adjacent backslashes. In-place
  decoding also groups adjacent escapes while retaining source-position tracking
  before writing decoded newlines.
- String scanning uses a 256-byte constant table for scalar classification and
  pairs bounded eight-byte iterations after the first plain word. Compiler inline
  controls keep the small scanner in its caller and isolate parser scratch state
  and error diagnostics from container loops; unsupported compilers use normal
  C++ `inline`. Borrowed-view object string values bypass recursive type dispatch
  while retaining the depth limit and error precedence. Empty borrowed-view
  containers return their empty metadata directly after the same depth check.
- Dense escape runs use a 256-byte stack buffer to batch output appends. Sparse
  escapes retain direct copying of ordinary spans.
- Compact dumping resumes at the first unhandled root member/element when a nested
  value ends the shallow path. It retains the already-written prefix. Scalar roots
  bypass the traversal stack, whose unused frames no longer need initialization.
- Known arena resources can grow the last allocation in place even without RTTI.
- Big-endian scanners use exact masks to prevent cross-byte borrow/carry from
  reporting a match before its actual position. The flat-array sizing pass stops
  at the end of an unpadded input instead of reading an extra byte.

## Reproduce

Both executables must use the current benchmark source, compiler and flags. The
baseline header for this comparison is commit
`2a3f73d8c5585ddeb11e2041d8549d28f0c31bec`.

```sh
mkdir -p build/perf-baseline/include/chjson
git show 2a3f73d:include/chjson/chjson.hpp > build/perf-baseline/include/chjson/chjson.hpp
cmake -S . -B build/perf -DCMAKE_BUILD_TYPE=Release \
  -DCHJSON_BUILD_BENCHMARKS=ON -DCHJSON_BUILD_CONFIG_TESTS=ON \
  -DCHJSON_BASELINE_INCLUDE="$PWD/build/perf-baseline/include"
cmake --build build/perf --config Release --parallel
ctest --test-dir build/perf -C Release --output-on-failure
python3 benchmark/compare_baseline.py \
  --baseline build/perf/chjson_baseline_bench --candidate build/perf/chjson_bench \
  --runs 5 --samples 3 --extended --short-scalars --output build/perf/results.json
```

On multi-configuration generators, use the executables under `build/perf/Release`.
For a separate no-RTTI comparison, configure another build with
`-DCMAKE_CXX_FLAGS=-fno-rtti` (GCC/Clang) or `/GR-` (MSVC), using the same flag for
both baseline and candidate. CPU affinity is optional and supported only where the
operating system exposes the corresponding facility.

## Validation scope

The regression suite covers all five parse modes, exact integer limits, raw float
tokens, UTF-8 validation, error locations, document ownership, allocation failures,
deep/parallel dumps, every escape byte and output-buffer boundary. The additional
endian tests execute both digit-conversion branches and the production big-endian
mask branches on any host. Unpadded heap inputs exercise scanner bounds under ASan. The short-number
regressions compare 7,381 strings drawn from a numeric grammar alphabet against
the general parser, plus signed values, boundary lengths, raw-token reuse and
prefix parsing. Adjacent-escape tests cover every truncation point in strings
mixing ordinary text, simple escapes, Unicode escapes, surrogate pairs and UTF-8.

The CI workflow configures Windows/MSVC, Linux/GCC and Clang, macOS/Clang, Linux
32-bit, and ASan/UBSan builds. A configured CI matrix is not evidence of completed
remote runs; local validation and measured results are recorded below.

Local validation on Apple M4 Max / macOS with Apple Clang 17.0.0:

| Build | Result |
| --- | --- |
| ARM64 Release | 7/7 CTest targets passed |
| ARM64 ASan + UBSan (`-O2 -gline-tables-only`) | 7/7 passed |
| x86_64 Release, executed through Rosetta | 7/7 passed |

Each group includes default parsing, allocation-failure injection, disabled caches,
internal allocator, `strtod` fallback, low MT thresholds and disabled RTTI. The x86_64
run validates a separately compiled architecture but is not a native x86 performance
measurement. Windows, Linux, 32-bit and a physical big-endian host were not executed
locally.

## Measured results (2026-10-13, follow-up)

Apple M4 Max, macOS ARM64, Apple Clang 17.0.0 / libc++, `-O3 -DNDEBUG
-std=gnu++17 -arch arm64`. Both binaries use identical flags and benchmark source.
Each full-matrix result is the median of three process samples, each using five
timed runs; baseline/candidate process order alternates. No affinity was applied.
[Follow-up machine-readable results](results/2026-10-13-arm64-followup.json) include
all 27 workloads against both the original and previous-round headers, absolute
throughput, every process sample, arena sizes, arguments, and source/binary hashes.
The [first-round results](results/2026-10-13-arm64.json) remain available separately.

Ratios below are candidate throughput / baseline throughput: **higher is faster**.
`parse(in_situ)` and the two read-only modes reuse a document; `dump(reuse)` reuses
its output buffer. Other modes construct their results on each iteration.

### Against the original header

| Workload | Parse DOM | In situ | View reuse | Owning view reuse | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| scalar | 1.06x | 1.13x | 1.20x | 1.14x | 8.54x | 10.63x |
| small_object | 1.04x | 1.06x | 1.02x | 1.07x | 0.95x | 0.98x |
| objects | 1.06x | 1.11x | 1.03x | 1.07x | 1.00x | 0.98x |
| integers | 1.08x | 1.13x | 1.08x | 1.07x | 0.96x | 1.03x |
| floats | 1.00x | 0.98x | 1.01x | 1.03x | 0.97x | 0.98x |
| empty_containers | 1.04x | 1.05x | 1.09x | 1.00x | 0.99x | 0.99x |
| strings | 1.02x | 1.04x | 1.06x | 1.00x | 0.97x | 0.95x |
| large_objects | 1.07x | 1.09x | 1.11x | 1.14x | 0.99x | 0.98x |
| escaped_strings | 1.06x | 1.06x | 1.06x | 1.04x | 0.97x | 0.97x |
| dense_escapes | 1.17x | 1.17x | 1.32x | 1.30x | 1.75x | 1.70x |
| utf8_strings | 0.94x | 0.92x | 1.16x | 1.03x | 0.98x | 0.95x |
| mt_objects_2m | 1.02x | 1.09x | 1.09x | 1.11x | 0.99x | 0.99x |
| mt_objects_8m | 1.00x | 1.09x | 1.11x | 1.11x | 1.01x | 0.99x |
| long_integers | 1.80x | 1.81x | 1.84x | 1.74x | 0.95x | 0.94x |
| late_nested_array | 1.05x | 1.04x | 1.00x | 1.08x | 2.02x | 2.03x |
| late_nested_object | 0.98x | 0.98x | 0.93x | 1.00x | 1.98x | 2.00x |
| scalar_zero | 1.05x | 1.07x | 1.16x | 1.11x | 9.17x | 12.58x |
| scalar_negative | 1.16x | 1.16x | 1.23x | 1.20x | 7.98x | 10.35x |
| scalar_seven_digits | 1.24x | 1.23x | 1.32x | 1.27x | 7.68x | 9.72x |
| scalar_eight_digits | 1.28x | 1.22x | 1.38x | 1.26x | 8.20x | 10.86x |
| scalar_nine_digits | 1.27x | 1.35x | 1.36x | 1.21x | 8.23x | 10.78x |
| scalar_float | 1.03x | 1.05x | 1.07x | 1.00x | 10.23x | 14.17x |
| scalar_exponent | 1.04x | 1.11x | 1.07x | 1.03x | 9.54x | 12.72x |
| scalar_true | 0.95x | 1.20x | 1.26x | 1.18x | 10.42x | 14.64x |
| scalar_null | 1.01x | 1.26x | 1.35x | 1.15x | 10.53x | 14.79x |
| scalar_string | 1.00x | 1.06x | 1.08x | 1.04x | 7.15x | 8.56x |
| scalar_escaped | 0.97x | 1.04x | 1.06x | 1.02x | 5.41x | 6.18x |

The previously regressed `scalar` workload (`123`) now improves by 6% in DOM,
13% in situ and 14–20% in the read-only modes relative to the original header.
Dense-escape read-only parsing improves by 30–32%. The short-scalar extension
covers zero, signed integers, the seven/eight/nine-digit boundaries, decimals,
exponents, literals and ordinary/escaped strings; its read-only ratios are all
at least 1.00x in this run.

The earlier major gains remain: long-integer parsing is 1.73–1.84x, dense-escape
serialization is 1.70–1.75x, and serialization with late nesting is about 2.00x.
Empty-container borrowed-view parsing is 1.09x after bypassing recursive dispatch
for adjacent `[]` and `{}` while preserving the depth check.

### Against the previous optimization round

Both headers were rebuilt with the current benchmark source and identical flags.
The previous-round header SHA-256 is
`ff6363a73644c38795419e5ec3cd3662a9916e983506def9929c5722e527ee72`.
The full raw report also includes the 11 extra short-scalar workloads.

| Workload | Parse DOM | In situ | View reuse | Owning view reuse | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| scalar | 1.11x | 1.17x | 1.37x | 1.27x | 1.02x | 1.02x |
| small_object | 1.03x | 1.05x | 0.99x | 1.06x | 1.01x | 1.00x |
| objects | 1.08x | 1.08x | 1.01x | 1.05x | 1.02x | 0.99x |
| integers | 1.19x | 1.16x | 1.17x | 1.15x | 0.99x | 0.97x |
| floats | 0.95x | 0.96x | 0.94x | 0.96x | 0.99x | 1.00x |
| empty_containers | 1.04x | 1.04x | 1.09x | 0.98x | 1.00x | 1.01x |
| strings | 1.02x | 1.07x | 1.06x | 1.00x | 0.96x | 0.95x |
| large_objects | 1.04x | 1.03x | 1.13x | 1.12x | 1.00x | 1.00x |
| escaped_strings | 1.06x | 1.07x | 1.04x | 1.03x | 0.98x | 0.98x |
| dense_escapes | 1.06x | 1.04x | 1.17x | 1.14x | 1.00x | 0.99x |
| utf8_strings | 1.10x | 0.82x | 1.02x | 1.02x | 0.97x | 0.97x |
| mt_objects_2m | 0.99x | 1.07x | 1.11x | 1.14x | 0.99x | 0.99x |
| mt_objects_8m | 1.00x | 1.06x | 1.13x | 1.13x | 1.04x | 0.99x |
| long_integers | 1.07x | 1.08x | 1.07x | 1.07x | 0.97x | 0.96x |
| late_nested_array | 1.06x | 1.07x | 1.01x | 1.06x | 0.98x | 1.01x |
| late_nested_object | 1.01x | 0.99x | 0.99x | 1.01x | 0.99x | 1.00x |

Relative to that round, the original short scalar gains 11% in DOM and 27–37%
in read-only parsing; dense-escape read-only parsing gains 14–17%. Long integers
gain another 7–8%. Dense-escape and late-nesting serialization retain approximately
the previous throughput.

### Variability and remaining tradeoffs

These are measurements on a shared workstation. The full matrix includes smaller
regressions: for example `scalar_true` DOM is 0.95x and `scalar_escaped` DOM is
0.97x against the original. Some ordinary dump workloads measure 0.94–0.98x.
Against the previous round, float parsing measures 0.94–0.96x and UTF-8 in-situ
parsing measures 0.82x. All of these results are retained in the report; the data
supports the targeted scalar/escape improvements and the large existing gains,
but does not establish a speedup for every workload or compiler.

UTF-8 and late-nested-object parsing showed substantial variation between process
samples, so both were repeated against the original header with **nine** process
pairs and five timed runs per process. The original three-sample matrix and this
additional measurement are both recorded:

| Workload | Parse DOM | In situ | View reuse | Owning view reuse | Dump | Dump reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| utf8_strings | 1.05x | 1.00x | 0.96x | 1.00x | 0.96x | 0.97x |
| late_nested_object | 0.98x | 0.98x | 0.98x | 1.03x | 1.97x | 1.98x |

Recheck on the target compiler, hardware and payloads before treating differences
of a few percent as stable. The portability validation scope is listed above;
these throughput ratios apply only to the local ARM64 build.

### RTTI disabled

The same original-header comparison with `-fno-rtti` on both binaries:

| Workload | Parse DOM ratio | Cold arena committed, before | After |
| --- | ---: | ---: | ---: |
| objects | 1.11x | 1,310,805 | 436,935 |
| integers | 1.12x | 480,000 | 480,000 |
| empty_containers | 0.99x | 1,680,021 | 1,680,021 |

The object workload still commits 67% less arena storage because growth can reuse
the last arena allocation without RTTI. Default-configuration arena figures are
unchanged across the measured cases. These storage counters are not process RSS.
