#include "../include/LRUPolicy.h"
#include "../include/ApproxLRUPolicy.h"
#include "../include/LFUPolicy.h"
#include "../include/ApproxLFUPolicy.h"
#include "../include/WTinyLFUPolicy.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

using Trace = std::vector<uint32_t>;
using Policy = std::unique_ptr<EvictionPolicy>;
using Factory = std::function<Policy(size_t cap, const uint32_t* tick)>;

// one "minute" for ApproxLFU decay = this many requests
static const uint32_t DECAY_REQS = 1000000;

struct NamedPolicy { std::string name; Factory make; };
struct NamedTrace  { std::string name; Trace ids; };

static std::vector<NamedPolicy> allPolicies() {
    return {
        {"LRU",        [](size_t, const uint32_t*) { return Policy(new LRUPolicy()); }},
        {"ApproxLRU-5",[](size_t, const uint32_t* t) { return Policy(new ApproxLRUPolicy(5, [t] { return *t; })); }},
        {"LFU",        [](size_t, const uint32_t*) { return Policy(new LFUPolicy()); }},
        {"ApproxLFU-5",[](size_t, const uint32_t* t) { return Policy(new ApproxLFUPolicy(5, [t] { return *t / DECAY_REQS; })); }},
        {"W-TinyLFU",  [](size_t cap, const uint32_t*) { return Policy(new WTinyLFUPolicy(cap)); }},
    };
}

// ---------- traces ----------
static std::vector<double> zipfCdf(size_t ks, double s) {
    std::vector<double> cdf(ks);
    double sum = 0;
    for (size_t i = 0; i < ks; i++) { sum += 1.0 / std::pow(i + 1.0, s); cdf[i] = sum; }
    return cdf;
}
static uint32_t drawRank(const std::vector<double>& cdf, std::mt19937_64& rng) {
    std::uniform_real_distribution<double> u(0, cdf.back());
    return (uint32_t)(std::lower_bound(cdf.begin(), cdf.end(), u(rng)) - cdf.begin());
}
static Trace zipfTrace(size_t n, size_t ks, double s, uint64_t seed) {
    auto cdf = zipfCdf(ks, s);
    std::mt19937_64 rng(seed);
    Trace t; t.reserve(n);
    for (size_t i = 0; i < n; i++) t.push_back(drawRank(cdf, rng));
    return t;
}
// 20% of requests are one-time keys (ids >= ks)
static Trace scanTrace(size_t n, size_t ks, double s, uint64_t seed) {
    auto cdf = zipfCdf(ks, s);
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> u(0, 1);
    Trace t; t.reserve(n);
    size_t scan = 0;
    for (size_t i = 0; i < n; i++) {
        if (u(rng) < 0.2) t.push_back((uint32_t)(ks + (scan++ % (2 * ks))));
        else t.push_back(drawRank(cdf, rng));
    }
    return t;
}
// popularity shifts: the hot set moves to different keys 10 times
static Trace shiftTrace(size_t n, size_t ks, double s, uint64_t seed) {
    auto cdf = zipfCdf(ks, s);
    std::mt19937_64 rng(seed);
    const size_t phases = 10, per = n / phases, stride = ks / 7 + 13;
    Trace t; t.reserve(n);
    for (size_t i = 0; i < n; i++) {
        size_t phase = std::min(i / per, phases - 1);
        t.push_back((uint32_t)((drawRank(cdf, rng) + phase * stride) % ks));
    }
    return t;
}

// simulator (key "k<id>") 
static double simulate(EvictionPolicy& p, const Trace& t, const std::vector<std::string>& keys,
                       size_t cap, uint32_t& tick) {
    std::vector<uint8_t> in(keys.size(), 0);
    size_t resident = 0, hits = 0;
    for (uint32_t id : t) {
        tick++;
        if (in[id]) { hits++; p.onAccess(keys[id]); continue; }
        p.onInsert(keys[id]);
        in[id] = 1; resident++;
        if (resident > cap) {
            std::string v;
            if (p.evict(v)) { in[std::strtoul(v.c_str() + 1, nullptr, 10)] = 0; resident--; }
        }
    }
    return (double)hits / t.size();
}

static std::vector<std::string> makeKeys(size_t universe) {
    std::vector<std::string> k(universe);
    for (size_t i = 0; i < universe; i++) k[i] = "k" + std::to_string(i);
    return k;
}

static std::vector<NamedTrace> makeTraces(size_t n, size_t ks) {
    std::vector<NamedTrace> v;
    for (double s : {0.6, 0.8, 0.99, 1.2})
        v.push_back({"zipf-" + std::to_string(s).substr(0, 4), zipfTrace(n, ks, s, 1)});
    v.push_back({"scan",  scanTrace(n, ks, 0.99, 2)});
    v.push_back({"shift", shiftTrace(n, ks, 0.99, 3)});
    return v;
}

// modes 
static void modeHit(size_t ks, size_t n) {
    auto keys = makeKeys(3 * ks);
    auto traces = makeTraces(n, ks);
    auto pols = allPolicies();
    const std::vector<double> pcts = {0.1, 0.5, 1, 2, 5, 10};

    struct Job { size_t t, p; double pct; size_t cap; double hr = 0; };
    std::vector<Job> jobs;
    for (size_t t = 0; t < traces.size(); t++)
        for (size_t p = 0; p < pols.size(); p++)
            for (double pct : pcts)
                jobs.push_back({t, p, pct, std::max<size_t>(10, (size_t)(ks * pct / 100.0))});

    std::atomic<size_t> next{0}, done{0};
    std::mutex io;
    auto worker = [&] {
        for (;;) {
            size_t i = next++;
            if (i >= jobs.size()) return;
            Job& j = jobs[i];
            uint32_t tick = 0;
            auto pol = pols[j.p].make(j.cap, &tick);
            j.hr = simulate(*pol, traces[j.t].ids, keys, j.cap, tick);
            std::lock_guard<std::mutex> lk(io);
            std::cerr << "\r" << ++done << "/" << jobs.size() << std::flush;
        }
    };
    std::vector<std::thread> th;
    unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned i = 0; i < hw; i++) th.emplace_back(worker);
    for (auto& t : th) t.join();
    std::cerr << "\n";

    std::ofstream csv("results_full.csv");
    csv << "trace,policy,cap_pct,capacity,hit_ratio\n";
    for (auto& j : jobs)
        csv << traces[j.t].name << "," << pols[j.p].name << "," << j.pct << "," << j.cap << "," << j.hr << "\n";
    std::cout << "wrote results_full.csv\n";
}

// single thread, zipf-0.99, cache = 5% of keyspace; argv[4] = optional policy name filter
static void modePerf(size_t ks, size_t n, const std::string& only) {
    auto keys = makeKeys(3 * ks);
    Trace t = zipfTrace(n, ks, 0.99, 1);
    size_t cap = ks / 20;
    std::ofstream csv("perf.csv");
    csv << "policy,mops,hit_ratio\n";
    for (auto& np : allPolicies()) {
        if (!only.empty() && np.name != only) continue;
        uint32_t tick = 0;
        auto pol = np.make(cap, &tick);
        auto t0 = std::chrono::steady_clock::now();
        double hr = simulate(*pol, t, keys, cap, tick);
        double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        double mops = n / sec / 1e6;
        std::cout << np.name << "\t" << mops << " Mops/s\thit=" << hr << "\n";
        csv << np.name << "," << mops << "," << hr << "\n";
    }
}

static void modeSweep(size_t ks, size_t n) {
    auto keys = makeKeys(3 * ks);
    size_t cap = ks / 20;
    std::vector<NamedTrace> tr;
    tr.push_back({"zipf-0.99", zipfTrace(n, ks, 0.99, 1)});
    tr.push_back({"scan",  scanTrace(n, ks, 0.99, 2)});
    tr.push_back({"shift", shiftTrace(n, ks, 0.99, 3)});
    std::ofstream csv("sweep.csv");
    csv << "sweep,trace,value,hit_ratio\n";
    auto emit = [&](const std::string& sweep, const std::string& trace, double v, double hr) {
        csv << sweep << "," << trace << "," << v << "," << hr << "\n";
        std::cout << sweep << "\t" << trace << "\t" << v << "\t" << hr << "\n";
    };
    for (auto& t : tr) {
        for (size_t s : {1, 2, 3, 5, 10, 20}) {
            uint32_t tick = 0;
            ApproxLRUPolicy p(s, [&tick] { return tick; });
            emit("ApproxLRU samples", t.name, s, simulate(p, t.ids, keys, cap, tick));
        }
        for (size_t s : {1, 2, 3, 5, 10, 20}) {
            uint32_t tick = 0;
            ApproxLFUPolicy p(s, [&tick] { return tick / DECAY_REQS; });
            emit("ApproxLFU samples", t.name, s, simulate(p, t.ids, keys, cap, tick));
        }
        for (uint32_t lf : {1, 3, 10, 30, 100}) {
            uint32_t tick = 0;
            ApproxLFUPolicy p(5, [&tick] { return tick / DECAY_REQS; }, lf);
            emit("ApproxLFU logFactor", t.name, lf, simulate(p, t.ids, keys, cap, tick));
        }
        for (uint32_t d : {1000, 10000, 100000, 1000000}) {
            uint32_t tick = 0;
            ApproxLFUPolicy p(5, [&tick, d] { return tick / d; });
            emit("ApproxLFU decay (requests per minute)", t.name, d, simulate(p, t.ids, keys, cap, tick));
        }
    }
}

int main(int argc, char** argv) {
    std::string mode = argc > 1 ? argv[1] : "hit";
    size_t ks = argc > 2 ? std::stoull(argv[2]) : 1000000;
    size_t n  = argc > 3 ? std::stoull(argv[3]) : 5000000;
    std::string only = argc > 4 ? argv[4] : "";
    if (mode == "hit") modeHit(ks, n);
    else if (mode == "perf") modePerf(ks, n, only);
    else if (mode == "sweep") modeSweep(ks, n);
    else { std::cerr << "usage: bench_full hit|perf|sweep [keyspace] [requests] [policy]\n"; return 1; }
}