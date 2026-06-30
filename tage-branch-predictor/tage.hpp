// tage.hpp - A software TAGE (TAgged GEometric history length) branch predictor.
//
// This is a faithful-but-compact implementation of the TAGE design introduced by
// Andre Seznec and Pierre Michaud ("A case for (partially) TAgged GEometric
// history length branch prediction", JILP 2006). It is meant to be readable and
// self-contained rather than to win a championship, but it implements all of the
// pieces that make TAGE work:
//
//   * a base bimodal predictor (used when no tagged component matches),
//   * N tagged components indexed with *geometrically* increasing global-history
//     lengths, each entry holding a signed prediction counter, a partial tag and
//     a "useful" counter,
//   * folded (compressed) global history for indexing and tagging,
//   * provider / alternate-prediction selection with a use_alt_on_newalloc policy,
//   * useful-bit maintenance and on-misprediction allocation with u-bit aging.
//
// The predictor is driven through the uniform Predictor interface (see
// predictors.hpp) so it can be compared head-to-head with simpler predictors.

#pragma once

#include <array>
#include <cstdint>
#include <cmath>
#include <vector>

#include "predictors.hpp"

class Tage : public Predictor {
public:
    // ---- Geometry / sizing -------------------------------------------------
    static constexpr int NHIST   = 7;        // number of tagged components
    static constexpr int LOGG    = 11;       // log2(entries) per tagged table
    static constexpr int GSIZE   = 1 << LOGG;
    static constexpr int LOGB    = 13;       // log2(entries) of base bimodal
    static constexpr int BSIZE   = 1 << LOGB;
    static constexpr int CWIDTH  = 3;        // tagged counter width (signed)
    static constexpr int UWIDTH  = 2;        // useful-counter width (unsigned)
    static constexpr int MINHIST = 4;        // shortest tagged history length
    static constexpr int MAXHIST = 256;      // longest tagged history length

    // Global-history ring buffer capacity (power of two, > MAXHIST).
    static constexpr int CAP = 512;

    Tage() {
        // Geometric history lengths: L(i) = MINHIST * (MAXHIST/MINHIST)^(i/(N-1)).
        for (int i = 0; i < NHIST; ++i) {
            double frac = (NHIST == 1) ? 0.0 : double(i) / double(NHIST - 1);
            histLen_[i] = int(MINHIST * std::pow(double(MAXHIST) / MINHIST, frac) + 0.5);
            // Monotonically increasing tag widths reduce aliasing on the long banks.
            tagWidth_[i] = 8 + (i * 5) / (NHIST - 1);   // 8 .. 13 bits
        }

        for (int i = 0; i < NHIST; ++i) {
            tab_[i].assign(GSIZE, GEntry{});
            chIdx_[i].init(histLen_[i], LOGG);
            chTag0_[i].init(histLen_[i], tagWidth_[i]);
            chTag1_[i].init(histLen_[i], tagWidth_[i] - 1);
        }
        base_.assign(BSIZE, 1);   // weakly not-taken
        ghist_.assign(CAP, 0);
    }

    bool predict(uint32_t pc) override {
        for (int i = 0; i < NHIST; ++i) {
            gi_[i]   = gindex(pc, i);
            gtag_[i] = gtag(pc, i);
        }

        // Longest matching component is the provider; next longest is the alt.
        hitBank_ = -1;
        for (int i = NHIST - 1; i >= 0; --i)
            if (tab_[i][gi_[i]].tag == gtag_[i]) { hitBank_ = i; break; }
        altBank_ = -1;
        for (int i = hitBank_ - 1; i >= 0; --i)
            if (tab_[i][gi_[i]].tag == gtag_[i]) { altBank_ = i; break; }

        basePred_ = basePredict(pc);
        if (hitBank_ >= 0) {
            int8_t c   = tab_[hitBank_][gi_[hitBank_]].ctr;
            longestPred_ = (c >= 0);
            altPred_     = (altBank_ >= 0) ? (tab_[altBank_][gi_[altBank_]].ctr >= 0)
                                           : basePred_;
            bool weak = (c == 0 || c == -1);          // freshly allocated / low confidence
            finalPred_ = (weak && useAltOnNa_ >= 0) ? altPred_ : longestPred_;
        } else {
            longestPred_ = altPred_ = finalPred_ = basePred_;
        }
        return finalPred_;
    }

    void update(uint32_t pc, bool taken) override {
        bool alloc;
        if (hitBank_ >= 0) {
            GEntry &e = tab_[hitBank_][gi_[hitBank_]];
            bool weak = (e.ctr == 0 || e.ctr == -1);

            // When the provider was newly allocated and disagrees with the alt
            // prediction, learn whether trusting the alt would have been better.
            if (weak && longestPred_ != altPred_)
                sctr(useAltOnNa_, /*inc=*/(altPred_ == taken), -8, 7);

            // Useful bit: reward the provider when it was right *and* it mattered
            // (i.e. it disagreed with the alternate prediction).
            if (longestPred_ != altPred_) {
                if (longestPred_ == taken) { if (e.u < (1 << UWIDTH) - 1) e.u++; }
                else                       { if (e.u > 0)                  e.u--; }
            }

            alloc = (longestPred_ != taken) && (hitBank_ < NHIST - 1);
            ctrupdate(e.ctr, taken, CWIDTH);
        } else {
            alloc = (basePred_ != taken);
            baseUpdate(pc, taken);
        }

        // On a provider misprediction, try to allocate one new entry on a
        // component with a *longer* history than the provider.
        if (alloc) {
            int start = hitBank_ + 1;
            bool allocated = false;
            for (int j = start; j < NHIST; ++j) {
                GEntry &e = tab_[j][gi_[j]];
                if (e.u == 0) {                       // free / aged-out entry
                    e.tag = gtag_[j];
                    e.ctr = taken ? 0 : -1;           // weak in the right direction
                    e.u   = 0;
                    allocated = true;
                    break;
                }
            }
            if (!allocated)                            // nothing free: age candidates
                for (int j = start; j < NHIST; ++j)
                    if (tab_[j][gi_[j]].u > 0) tab_[j][gi_[j]].u--;
        }

        pushHistory(taken);
    }

    const char *name() const override { return "TAGE"; }

private:
    // ---- One tagged-table entry -------------------------------------------
    struct GEntry {
        int8_t   ctr = 0;   // signed prediction counter, taken iff ctr >= 0
        uint16_t tag = 0;   // partial tag
        uint8_t  u   = 0;   // useful counter
    };

    // ---- Folded (compressed) global history -------------------------------
    // Compresses CLENGTH history bits into OLENGTH bits, updated incrementally.
    struct Folded {
        uint32_t comp = 0;
        int CLENGTH = 0, OLENGTH = 0, OUTPOINT = 0;
        void init(int clen, int olen) {
            comp = 0; CLENGTH = clen; OLENGTH = olen;
            OUTPOINT = olen ? (CLENGTH % OLENGTH) : 0;
        }
        inline void update(int newbit, int outbit) {
            comp = (comp << 1) | (newbit & 1);
            comp ^= uint32_t(outbit & 1) << OUTPOINT;
            comp ^= (comp >> OLENGTH);
            comp &= (OLENGTH >= 32) ? 0xFFFFFFFFu : ((1u << OLENGTH) - 1);
        }
    };

    int gindex(uint32_t pc, int b) const {
        uint32_t idx = pc ^ (pc >> (LOGG - b)) ^ chIdx_[b].comp;
        return idx & (GSIZE - 1);
    }
    uint16_t gtag(uint32_t pc, int b) const {
        uint32_t t = pc ^ chTag0_[b].comp ^ (chTag1_[b].comp << 1);
        return uint16_t(t & ((1u << tagWidth_[b]) - 1));
    }

    bool basePredict(uint32_t pc) const { return base_[pc & (BSIZE - 1)] >= 2; }
    void baseUpdate(uint32_t pc, bool taken) {
        int8_t &c = base_[pc & (BSIZE - 1)];
        if (taken) { if (c < 3) c++; } else { if (c > 0) c--; }
    }

    static void ctrupdate(int8_t &c, bool taken, int nbits) {
        int hi = (1 << (nbits - 1)) - 1, lo = -(1 << (nbits - 1));
        if (taken) { if (c < hi) c++; } else { if (c > lo) c--; }
    }
    static void sctr(int &c, bool inc, int lo, int hi) {
        if (inc) { if (c < hi) c++; } else { if (c > lo) c--; }
    }

    void pushHistory(bool taken) {
        ptr_ = (ptr_ - 1 + CAP) & (CAP - 1);
        ghist_[ptr_] = taken ? 1 : 0;
        int nb = ghist_[ptr_];
        for (int i = 0; i < NHIST; ++i) {
            chIdx_[i].update(nb,  ghist_[(ptr_ + chIdx_[i].CLENGTH)  & (CAP - 1)]);
            chTag0_[i].update(nb, ghist_[(ptr_ + chTag0_[i].CLENGTH) & (CAP - 1)]);
            chTag1_[i].update(nb, ghist_[(ptr_ + chTag1_[i].CLENGTH) & (CAP - 1)]);
        }
    }

    // ---- State -------------------------------------------------------------
    std::array<std::vector<GEntry>, NHIST> tab_;
    std::vector<int8_t> base_;
    std::array<int, NHIST> histLen_{};
    std::array<int, NHIST> tagWidth_{};
    std::array<Folded, NHIST> chIdx_, chTag0_, chTag1_;
    std::vector<uint8_t> ghist_;
    int ptr_ = 0;
    int useAltOnNa_ = 0;

    // Per-prediction scratch (set by predict(), consumed by update()).
    std::array<int, NHIST>      gi_{};
    std::array<uint16_t, NHIST> gtag_{};
    int  hitBank_ = -1, altBank_ = -1;
    bool basePred_ = false, longestPred_ = false, altPred_ = false, finalPred_ = false;
};
