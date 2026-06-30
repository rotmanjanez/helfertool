// predictors.hpp - Uniform predictor interface plus simple baselines.
//
// Every predictor follows the same two-step protocol per dynamic branch:
//   1. pred = p.predict(pc);      // guess before the outcome is known
//   2. p.update(pc, outcome);     // learn from the resolved outcome
// update() is also where a predictor advances any internal history register.

#pragma once

#include <cstdint>
#include <vector>

struct Predictor {
    virtual ~Predictor() = default;
    virtual bool predict(uint32_t pc) = 0;
    virtual void update(uint32_t pc, bool taken) = 0;
    virtual const char *name() const = 0;
};

// Always predicts "taken" - the trivial reference point.
struct StaticTaken : Predictor {
    bool predict(uint32_t) override { return true; }
    void update(uint32_t, bool) override {}
    const char *name() const override { return "static-taken"; }
};

// A single adaptive saturating counter per PC: it can only ever learn the
// branch's *bias* (which way it goes more often), nothing about history.
struct Bimodal : Predictor {
    explicit Bimodal(int logSize = 13) : tab_(size_t(1) << logSize, 1),
                                         mask_((1u << logSize) - 1) {}
    bool predict(uint32_t pc) override { return tab_[pc & mask_] >= 2; }
    void update(uint32_t pc, bool taken) override {
        uint8_t &c = tab_[pc & mask_];
        if (taken) { if (c < 3) c++; } else { if (c > 0) c--; }
    }
    const char *name() const override { return "bimodal"; }
private:
    std::vector<uint8_t> tab_;
    uint32_t mask_;
};

// Classic gshare: index a table of 2-bit counters with PC XOR global history.
// Unlike bimodal it can exploit correlation, but only over a *fixed* number of
// recent outcomes (here `histBits`).
struct Gshare : Predictor {
    explicit Gshare(int logSize = 16, int histBits = 16)
        : tab_(size_t(1) << logSize, 1),
          mask_((1u << logSize) - 1),
          histMask_((histBits >= 32) ? 0xFFFFFFFFu : ((1u << histBits) - 1)) {}
    bool predict(uint32_t pc) override { return tab_[idx(pc)] >= 2; }
    void update(uint32_t pc, bool taken) override {
        uint8_t &c = tab_[idx(pc)];
        if (taken) { if (c < 3) c++; } else { if (c > 0) c--; }
        ghr_ = ((ghr_ << 1) | (taken ? 1u : 0u)) & histMask_;
    }
    const char *name() const override { return "gshare"; }
private:
    uint32_t idx(uint32_t pc) const { return (pc ^ ghr_) & mask_; }
    std::vector<uint8_t> tab_;
    uint32_t mask_, histMask_, ghr_ = 0;
};
