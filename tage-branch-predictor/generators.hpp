// generators.hpp - Branch-outcome sequence generators.
//
// The headline experiment is a *pure coin-flip pseudo-random walk*: a 1-D walk
// whose step direction each cycle is an unbiased pseudo-random bit. The branch
// "outcome" is the step direction (taken = step up). Because the bits are
// independent of any history a predictor can observe, the best achievable
// accuracy is 50% - this is the case that shows a high-capacity predictor like
// TAGE does *not* overfit noise.
//
// The other generators exist to validate that the predictor actually works:
// a biased walk should be predicted at ~max(p, 1-p), and a fixed (but
// pseudo-random-looking) periodic pattern requires real history correlation,
// so TAGE/gshare should crush bimodal on it. A predictor that scored ~50% on
// everything - including the learnable sequences - would be broken, not robust.

#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

struct Sequence {
    virtual ~Sequence() = default;
    virtual bool next() = 0;                 // produce the next branch outcome
    virtual std::string name() const = 0;
};

// SplitMix64 -> we just use std::mt19937_64 seeded deterministically so runs
// are fully reproducible from (mode, seed).

// Unbiased / biased pseudo-random walk. p = P(step up = taken).
class CoinFlipWalk : public Sequence {
public:
    CoinFlipWalk(uint64_t seed, double p = 0.5) : rng_(seed), p_(p) {}
    bool next() override {
        bool up = dist_(rng_) < p_;
        pos_ += up ? 1 : -1;
        return up;
    }
    std::string name() const override {
        return "walk(p=" + trim(p_) + ")";
    }
    long long position() const { return pos_; }
private:
    static std::string trim(double v) {
        std::string s = std::to_string(v);
        while (s.size() > 1 && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
        return s;
    }
    std::mt19937_64 rng_;
    std::uniform_real_distribution<double> dist_{0.0, 1.0};
    double p_;
    long long pos_ = 0;
};

// A fixed pseudo-random pattern of length `period`, then repeated forever.
// Learnable only by predictors that key on enough global history to tell the
// positions apart - the perfect foil for a pure-bias predictor.
class PeriodicPattern : public Sequence {
public:
    PeriodicPattern(uint64_t seed, int period) : period_(period) {
        std::mt19937_64 rng(seed);
        std::uniform_int_distribution<int> bit(0, 1);
        pat_.reserve(period_);
        for (int i = 0; i < period_; ++i) pat_.push_back(bit(rng) != 0);
    }
    bool next() override { bool b = pat_[i_ % pat_.size()]; ++i_; return b; }
    std::string name() const override {
        return "periodic(N=" + std::to_string(period_) + ")";
    }
private:
    int period_;
    std::vector<bool> pat_;
    size_t i_ = 0;
};
