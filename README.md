
# Tools for Formal Logic

**An exact #SAT model counter in C++23, built on a from-scratch CDCL SAT solver, a Tseitin encoder and a propositional-logic toolkit.**

![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus&logoColor=white)
![Build: GNU Make](https://img.shields.io/badge/build-GNU%20Make-427819)
![Boost.Multiprecision](https://img.shields.io/badge/Boost-Multiprecision-blue)
![Platform: POSIX](https://img.shields.io/badge/platform-POSIX-lightgrey)

## Overview

Given a CNF formula in DIMACS format, the program reports the **exact number of satisfying assignments** (model counting, or #SAT) using arbitrary-precision arithmetic, together with search and cache statistics.

Model counting generalises satisfiability: instead of asking *whether* a solution exists, it asks *how many* exist. It is the engine behind probabilistic inference and quantitative verification. The counter belongs to the DPLL-with-component-caching family of exact counters popularised by Cachet and sharpSAT: DPLL-style search, dynamic decomposition into independent sub-problems, and caching of solved sub-problems.

## Highlights

- **Exact counts**: results use Boost.Multiprecision `cpp_int`, so counts of any size are exact.
- **Dynamic component decomposition**: after every propagation the residual formula is split into connected components, which are counted independently and multiplied.
- **Component caching**: solved components are stored in a 2-way set-associative cache keyed by a 128-bit hash.
- **Watched-literal propagation** with blocking literals, shared in design by the counter and the CDCL solver.
- **CDCL SAT solver**: first-UIP clause learning, non-chronological backjumping, a VSIDS binary-heap decision order and phase saving.
- **Tseitin encoder** that turns formulas with `~ & | > ^` into equisatisfiable CNF of linear size.
- **Measurement tooling**: a cross-checker against reference counters, compulsory-vs-eviction cache-miss classification, and a perf/FlameGraph profiling harness.

## Quick start

### Requirements

- A C++23 compiler (the Makefile uses `g++`; override with `make CXX=...`)
- GNU Make
- Boost headers (Boost.Multiprecision), e.g. `sudo apt install libboost-dev`
- A POSIX system (the program uses `setrlimit`)
- Python 3.10+ (only for the helper scripts)

### Build

```bash
git clone https://github.com/Bipul027/Tools-for-Formal-Logic.git
cd Tools-for-Formal-Logic
make            # optimised build  -> ./program
make debug      # adds cache-miss classification -> ./program_debug
```

### Run

The program reads a DIMACS CNF from standard input.

```bash
cat > example.cnf <<'EOF'
c two independent sub-problems over {x1,x2,x3} and {x4,x5,x6}, plus an unused variable x7
p cnf 7 4
1 2 0
-1 3 0
4 -5 0
5 6 0
EOF

./program < example.cnf
```

```
===============MODEL COUNTING============
SATISFIABLE
SAT assignments: 32
Conflicts: ...
Decisions: ...
Model Counting Time: ... seconds
Cache Hits: ...
Cache Misses: ...
```

The count is 4 × 4 × 2: each independent component has 4 models, and the unused variable doubles the total. The remaining statistics depend on the instance and the machine.

| Field | Meaning |
| --- | --- |
| `SATISFIABLE` / `UNSAT` | Whether the count is non-zero |
| `SAT assignments` | Exact model count over all declared variables |
| `Conflicts` | Propagation conflicts encountered during search |
| `Decisions` | Branching decisions made |
| `Model Counting Time` | Wall-clock seconds spent counting (parsing excluded) |
| `Cache Hits` / `Cache Misses` | Component-cache statistics |
| `Compulsory misses` / `Eviction misses` | Debug build only: first-time components vs. entries that were seen but evicted |

## How the model counter works

The implementation lives in `count/`.

```mermaid
flowchart TD
    A["DIMACS CNF on stdin"] --> B["Preprocess and propagate at level 0"]
    B --> S["Split residual formula into connected components"]
    S --> K{"Component in cache?"}
    K -- "hit" --> R["Reuse stored count"]
    K -- "miss" --> D["Branch on the best variable: x = true, x = false"]
    D --> P["Unit propagation"]
    P -- "conflict: branch counts 0" --> M["Combine counts"]
    P -- "no conflict" --> S
    R --> M
    M --> Z["Exact model count"]
```

For a component *C* with branching variable *x*:

```
count(C) = Σ over x ∈ {true, false} of  [ Π over child components c of count(c) ] × 2^(free variables)
```

**Preprocessing and data layout.** Literals are encoded as `2v` (positive) and `2v+1` (negative), so negation is `lit ^ 1`. Clauses are sorted and deduplicated, tautologies are dropped, unit clauses are propagated immediately, and the remaining clauses are ordered by length. Two watched literals (each with a blocker) and per-variable occurrence lists are built once.

**Propagation and search.** Assignments go on a trail, so backtracking is a pop-to-mark rather than a copy of the state. Branching uses a dynamic occurrence count: within the current component, the variable that occurs in the most unsatisfied clauses is chosen. A branch that hits a conflict contributes 0 to the count.

**Component decomposition.** A breadth-first search over the occurrence lists groups unassigned variables connected through unsatisfied clauses. Variables left with no clause are free and contribute a factor of 2 each. Components are processed smallest first, and counting stops as soon as one component has no models. Visited marks use per-call timestamps, so no array is cleared between calls.

**Component caching.** Components with at least 3 variables and 2 clauses are cached.

- *Key*: a 128-bit hash built from two independent 64-bit streams over the component's sorted variables and clause indices.
- *Table*: 2²⁰ entries organised as 2¹⁹ buckets of 2 ways, with LRU replacement inside a bucket.
- *Invalidation*: entries carry a generation tag, so a new run invalidates the table without clearing it.
- *Debug statistics*: the debug build records every hash it has seen, which splits cache misses into compulsory misses (never seen before) and eviction misses (seen but displaced).

Recursion depth scales with the number of decisions, so the program raises the soft stack limit to the hard limit at startup.

## SAT solving stack

| Component | What it does |
| --- | --- |
| `cdcl/` | CDCL solver: two watched literals with blockers, first-UIP conflict analysis, clause learning, backjumping to the second-highest level in the learnt clause, a VSIDS binary max-heap with multiplicative decay and rescaling, and phase saving. |
| `dpll/` | A straightforward recursive DPLL (unit propagation plus chronological backtracking) kept as a readable reference. |
| `tseiten/` | Tseitin encoding: one fresh variable per internal node and a full equivalence per gate. Auxiliary variables are fully determined by the inputs, so the encoding preserves model counts. |

Tseitin clauses for a gate `a ⇔ (p op q)`:

| Gate | Clauses |
| --- | --- |
| `a ⇔ p ∨ q` | `(¬a ∨ p ∨ q) (a ∨ ¬p) (a ∨ ¬q)` |
| `a ⇔ p ∧ q` | `(¬a ∨ p) (¬a ∨ q) (a ∨ ¬p ∨ ¬q)` |
| `a ⇔ p → q` | `(¬a ∨ ¬p ∨ q) (a ∨ p) (a ∨ ¬q)` |
| `a ⇔ p ⊕ q` | `(¬a ∨ ¬p ∨ ¬q) (¬a ∨ p ∨ q) (a ∨ p ∨ ¬q) (a ∨ ¬p ∨ q)` |
| `a ⇔ ¬p` | `(¬a ∨ ¬p) (a ∨ p)` |

The root's variable is asserted with a unit clause.

## Formula toolkit

Around the solvers sits a small propositional-logic library: a parser (`wff/`), evaluation under a truth assignment (`evaluator/`), implication/XOR elimination, NNF and CNF conversion (`cnf/`), and a CNF-based validity check (`validity/`).

Formulas use fully parenthesised binary operators:

| Symbol | Meaning |
| --- | --- |
| `~` | negation |
| `&` | conjunction |
| `\|` | disjunction |
| `>` | implication |
| `^` | exclusive or |

For example: `((p&q)|(~r>s))`.

## Repository layout

```
.
├── main.cpp          CLI: DIMACS CNF in, exact model count out
├── count/            Model counter (count.cpp/.h) and component cache (cache.h)
├── cdcl/             CDCL solver and VSIDS heap
├── dpll/             Reference DPLL solver
├── tseiten/          Tseitin encoder
├── cnf/              CNF container, NNF/CNF conversion
├── wff/              Formula AST, parser, serialiser
├── evaluator/        Truth assignments and formula evaluation
├── validity/         Validity (tautology) checking
├── check_mc.py       Correctness and speed checker against reference counters
├── profile.sh        perf + FlameGraph profiling harness
└── gen_formula.py    Random formula / k-SAT generator (emits formula strings, not DIMACS)
```

Main entry points: `CountClauses`, `CountCNF` and `Count` (count); `CDCLClauses`, `CDCLCNF` and `CDCL` (cdcl); `DPLLCNF` and `DPLL` (dpll); `TseitinEncodedCNF` (tseiten); `isFormulaValid` and `isCNFValid` (validity).

## Verification and profiling

**Checking counts.** `check_mc.py` runs `./program` on an instance and compares the count with a reference. The reference can be a counter found on `PATH` (Ganak, sharpSAT, sharpSAT-TD, D4 or GPMC), a directory of precomputed outputs matched by SHA-256, or exhaustive enumeration with PySAT for small instances. It reports an exact-match verdict and the speed ratio.

```bash
python3 check_mc.py path/to/instance.cnf.xz --ref /path/to/ganak -t 60
```

Plain, `.gz` and `.xz` inputs are supported. An integer argument resolves to a Model Counting Competition 2024 Track 1 path under `benchmarks/` (the instances are not included in this repository).

**Profiling.** `profile.sh` builds with profiling flags, records with `perf`, and produces flame graphs that show only this project's functions, with `std::` and libc time charged to the calling function.

```bash
./profile.sh instance.cnf     # outputs go to profile_out/
```

It needs `perf`, `binutils`, Python 3 and a checkout of [FlameGraph](https://github.com/brendangregg/FlameGraph); set `FLAMEGRAPH_DIR` at the top of the script.

## Current scope

- The CLI reads DIMACS CNF only. The DPLL, CDCL, Tseitin and validity modules are compiled into the binary and callable from C++, but `main.cpp` does not invoke them.
- Counting is exact only, with no approximate, projected or weighted variants. Preprocessing is limited to clause cleanup and unit propagation, and the counter does not learn clauses.
- Cache entries are identified by their 128-bit hash alone, without a full-key comparison.
- The CDCL solver has no restarts, clause-database reduction or learned-clause minimisation.