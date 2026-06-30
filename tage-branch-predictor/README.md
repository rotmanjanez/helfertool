# Software TAGE branch predictor

A compact, readable C++ implementation of a **TAGE** (TAgged GEometric history
length) branch predictor, plus a small harness that pits it against simpler
predictors on a **pseudo-random walk** target.

The headline experiment answers the question *"how well can TAGE predict a pure
coin-flip random walk?"* — and the honest answer is **~50%, exactly chance**.
The interesting part is *demonstrating that this is the right answer*: a
high-capacity predictor like TAGE has more than enough state to "memorize" two
million outcomes, so a naive implementation could fool itself into looking
predictive. The comparison below shows TAGE stays at 50% on noise **while still
hitting ~100% on genuinely learnable sequences** — i.e. it generalizes, it
doesn't overfit.

## Build & run

```sh
make                       # builds ./tage  (g++ -O2 -std=c++17)
./tage                     # default: coin-flip walk, all predictors
./tage --suite             # the full comparison table (below)
./tage --mode biased --p 0.9
./tage --mode periodic --period 40
./tage --mode coinflip --n 10000000 --seed 42
```

Flags: `--mode {coinflip,biased,periodic}`, `--n` branches, `--seed`,
`--p` (bias for `biased`), `--period` (length for `periodic`),
`--warmup` (branches excluded from the steady-state column).

## What's implemented

`tage.hpp` is a full TAGE, not a toy:

* a **base bimodal** predictor for branches no tagged component has seen;
* **7 tagged components** indexed with **geometrically increasing** global
  history lengths (4, 8, 13, ... up to 256 bits — short banks catch local
  patterns, long banks catch distant correlations);
* each tagged entry holds a **signed prediction counter**, a **partial tag**,
  and a **useful (`u`) counter**;
* **folded/compressed global history** updated incrementally for both indexing
  and tagging;
* **provider / alternate** prediction selection with a `use_alt_on_newalloc`
  policy so freshly allocated (low-confidence) entries defer to the alternate;
* **useful-bit maintenance** and **on-misprediction allocation** on a
  longer-history component, with `u`-bit aging when no entry is free.

`predictors.hpp` adds the baselines used for comparison — `static-taken`
(always taken), `bimodal` (per-PC bias only), and `gshare` (PC ⊕ fixed-length
global history). `generators.hpp` produces the outcome streams. Every predictor
sees the *same* outcome stream, so the comparison is apples-to-apples.

### The target sequence

The branch site is a single static PC. Its outcome each cycle is the step
direction of a 1-D walk: `taken` = step up. With `p = 0.5` the steps are
independent unbiased pseudo-random bits (Mersenne-Twister, seeded for
reproducibility), so **nothing in the observable branch history correlates with
the next outcome** and the Bayes-optimal accuracy is exactly 50%.

## Results

`./tage --suite` (2,000,000 branches each, seed shown in output):

| sequence        | static-taken | bimodal | gshare  | **TAGE**  | notes |
|-----------------|:------------:|:-------:|:-------:|:---------:|-------|
| `walk(p=0.5)`   | 49.99%       | 49.97%  | 49.99%  | **49.99%**| pure noise → chance, as it must be |
| `walk(p=0.9)`   | 89.99%       | 89.01%  | 88.46%  | **89.64%**| memoryless bias |
| `walk(p=0.7)`   | 70.00%       | 63.77%  | 62.02%  | **68.24%**| memoryless bias |
| `periodic(N=16)`| 50.00%       | 31.25%  | 100.0%  | **100.0%**| needs history |
| `periodic(N=40)`| 52.50%       | 37.50%  | 100.0%  | **100.0%**| needs longer history |

Reading the table:

* **Pure coin flip → 49.99% for everyone.** TAGE, despite ~115k entries of
  state, gains nothing over a coin flip. It is structurally incapable of
  predicting a random walk, which is the correct and desired outcome — there is
  no signal, so there is nothing to learn. This is the direct answer to the
  task.
* **The learnable rows prove TAGE actually works.** On the periodic patterns
  TAGE reaches ~100% while plain `bimodal` does *worse than chance* (it can only
  track a single bias, so it thrashes). A broken predictor that simply returned
  ~50% everywhere would be indistinguishable from "robust to noise" on the
  coin-flip row alone — these rows rule that out.
* **On a memoryless *bias*, always-predict-majority is optimal**, which is why
  `static-taken` edges out the adaptive predictors on `walk(p=0.9)` /
  `walk(p=0.7)`: the adaptive predictors occasionally allocate/flip on the
  random minority outcomes. TAGE still clearly beats `bimodal` and `gshare`
  there because its confidence counters and provider selection damp that noise.

**Takeaway:** a correctly built TAGE predicts a pseudo-random walk at exactly
chance (~50%). That isn't a weakness of the predictor — it's a property of the
target. The value of the experiment is showing TAGE reaches chance on noise
*and* ~100% on structure with the same configuration, i.e. it learns real
correlation without hallucinating patterns in randomness.

## Notes / simplifications

This favors clarity over championship-grade tuning. Allocation picks the
nearest free longer-history bank deterministically (real TAGE randomizes the
choice and may use a periodic global `u`-bit reset); there is no statistical
corrector or loop predictor (the "SC-L" of TAGE-SC-L). None of these affects
the random-walk conclusion. Counter/useful widths, table sizes, and history
lengths are compile-time constants at the top of `tage.hpp`.
