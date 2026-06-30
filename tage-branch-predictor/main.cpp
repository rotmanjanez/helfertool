// main.cpp - Drive every predictor over a chosen outcome sequence and report
// prediction accuracy. The default experiment is the pure coin-flip walk.
//
//   Build:  make           (or: g++ -O2 -std=c++17 main.cpp -o tage)
//   Run:    ./tage                       # coin-flip walk, all predictors
//           ./tage --mode biased --p 0.9
//           ./tage --mode periodic --period 40
//           ./tage --suite               # run the whole comparison table
//
// For every predictor we measure overall accuracy and "steady-state" accuracy
// (ignoring an initial warm-up window) so a learnable sequence isn't penalised
// for the time spent learning it.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "predictors.hpp"
#include "generators.hpp"
#include "tage.hpp"

namespace {

constexpr uint32_t kPC = 0x400a3c;   // a single static branch site

struct Result {
    std::string predictor;
    long long correct = 0;
    long long total = 0;
    long long warmCorrect = 0;        // accuracy after the warm-up window
    long long warmTotal = 0;
};

std::vector<std::unique_ptr<Predictor>> makePredictors() {
    std::vector<std::unique_ptr<Predictor>> v;
    v.emplace_back(new StaticTaken());
    v.emplace_back(new Bimodal(13));
    v.emplace_back(new Gshare(16, 16));
    v.emplace_back(new Tage());
    return v;
}

std::unique_ptr<Sequence> makeSequence(const std::string &mode, uint64_t seed,
                                       double p, int period) {
    if (mode == "coinflip")  return std::make_unique<CoinFlipWalk>(seed, 0.5);
    if (mode == "biased")    return std::make_unique<CoinFlipWalk>(seed, p);
    if (mode == "periodic")  return std::make_unique<PeriodicPattern>(seed, period);
    fprintf(stderr, "unknown mode '%s'\n", mode.c_str());
    return nullptr;
}

// Run one sequence against all predictors. The *same* outcome stream is fed to
// every predictor so the comparison is apples-to-apples.
void run(const std::string &mode, long long n, uint64_t seed, double p,
         int period, long long warmup) {
    auto seq = makeSequence(mode, seed, p, period);
    if (!seq) return;
    auto preds = makePredictors();
    std::vector<Result> res(preds.size());
    for (size_t i = 0; i < preds.size(); ++i) res[i].predictor = preds[i]->name();

    long long taken = 0;
    for (long long t = 0; t < n; ++t) {
        bool outcome = seq->next();
        taken += outcome;
        for (size_t i = 0; i < preds.size(); ++i) {
            bool guess = preds[i]->predict(kPC);
            bool ok = (guess == outcome);
            res[i].correct += ok;
            res[i].total   += 1;
            if (t >= warmup) { res[i].warmCorrect += ok; res[i].warmTotal += 1; }
            preds[i]->update(kPC, outcome);
        }
    }

    printf("\n== sequence: %s   branches: %lld   taken: %.2f%%   seed: %llu ==\n",
           seq->name().c_str(), n, 100.0 * double(taken) / double(n),
           (unsigned long long)seed);
    printf("  %-14s  %10s  %16s\n", "predictor", "accuracy", "steady-state");
    printf("  %-14s  %10s  %16s\n", "---------", "--------", "------------");
    for (const auto &r : res) {
        double acc  = 100.0 * double(r.correct) / double(r.total);
        double wacc = (r.warmTotal ? 100.0 * double(r.warmCorrect) / double(r.warmTotal) : 0.0);
        printf("  %-14s  %9.3f%%  %15.3f%%\n", r.predictor.c_str(), acc, wacc);
    }
}

} // namespace

int main(int argc, char **argv) {
    std::string mode = "coinflip";
    long long n = 2'000'000;
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    double p = 0.9;
    int period = 40;
    long long warmup = -1;     // default: 5% of the run
    bool suite = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto val = [&](const char *def) { return (i + 1 < argc) ? argv[++i] : def; };
        if      (a == "--mode")    mode = val("coinflip");
        else if (a == "--n")       n = std::stoll(val("2000000"));
        else if (a == "--seed")    seed = std::stoull(val("0"));
        else if (a == "--p")       p = std::stod(val("0.9"));
        else if (a == "--period")  period = std::stoi(val("40"));
        else if (a == "--warmup")  warmup = std::stoll(val("-1"));
        else if (a == "--suite")   suite = true;
        else if (a == "--help") {
            printf("usage: %s [--mode coinflip|biased|periodic] [--n N] [--seed S]\n"
                   "          [--p P] [--period K] [--warmup W] [--suite]\n", argv[0]);
            return 0;
        } else {
            fprintf(stderr, "unknown arg '%s' (try --help)\n", a.c_str());
            return 1;
        }
    }
    if (warmup < 0) warmup = n / 20;

    if (suite) {
        printf("TAGE branch predictor - comparison suite (%lld branches each)\n", n);
        run("coinflip", n, seed, 0.5, 0,  warmup);   // the headline: pure noise
        run("biased",   n, seed, 0.9, 0,  warmup);   // learnable bias
        run("biased",   n, seed, 0.7, 0,  warmup);   // weaker bias
        run("periodic", n, seed, 0.0, 16, warmup);   // needs short history
        run("periodic", n, seed, 0.0, 40, warmup);   // needs long history
        return 0;
    }

    run(mode, n, seed, p, period, warmup);
    return 0;
}
