#include "../include/LRUPolicy.h"
#include "../include/ApproxLRUPolicy.h"
#include "../include/LFUPolicy.h"
#include <cmath>
#include <functional>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>
#include <algorithm>
#include "../include/ApproxLFUPolicy.h"

using Trace = std::vector<std::string>;

// ---------- trace generators ----------
static std::string K(size_t i) { return "k" + std::to_string(i); }

// Zipfian: few hot keys get most accesses
Trace zipfTrace(size_t n, size_t keyspace, double s, std::mt19937& rng) {
    std::vector<double> cdf(keyspace);
    double sum = 0;
    for (size_t i = 0; i < keyspace; i++) { sum += 1.0 / std::pow(i + 1, s); cdf[i] = sum; }
    std::uniform_real_distribution<double> u(0, sum);
    Trace t; t.reserve(n);
    for (size_t i = 0; i < n; i++)
        t.push_back(K(std::lower_bound(cdf.begin(), cdf.end(), u(rng)) - cdf.begin()));
    return t;
}

// Scan-heavy: Zipfian hot traffic, with 20% of requests being one-time keys that never repeat
Trace scanTrace(size_t n, size_t keyspace, double s, std::mt19937& rng) {
    Trace hot = zipfTrace(n, keyspace, s, rng);
    std::uniform_real_distribution<double> u(0, 1);
    Trace t; t.reserve(n);
    size_t scanId = 0;
    for (size_t i = 0; i < n; i++)
        t.push_back(u(rng) < 0.2 ? "s" + std::to_string(scanId++) : hot[i]);
    return t;
}

// Loop: cycle through loopSize keys repeatedly
Trace loopTrace(size_t n, size_t loopSize) {
    Trace t; t.reserve(n);
    for (size_t i = 0; i < n; i++) t.push_back(K(i % loopSize));
    return t;
}

// ---------- simulator ----------
// logical clock for ApproxLRU: ticks once per request
static uint32_t g_tick = 0;

// capacity = number of entries
double run(EvictionPolicy& p, const Trace& trace, size_t cap) {
    std::unordered_set<std::string> resident;
    size_t hits = 0;
    for (const auto& key : trace) {
        g_tick++;
        if (resident.count(key)) {
            hits++;
            p.onAccess(key);
        } else {
            p.onInsert(key);
            resident.insert(key);
            if (resident.size() > cap) {
                std::string victim;
                if (p.evict(victim)) resident.erase(victim);
            }
        }
    }
    return (double)hits / trace.size();
}

int main() {
    std::mt19937 rng(42);
    const size_t N = 1000000, KEYSPACE = 10000;

    std::vector<std::pair<std::string, Trace>> traces = {
        {"zipf", zipfTrace(N, KEYSPACE, 0.99, rng)},
        {"scan", scanTrace(N, KEYSPACE, 0.99, rng)},
        {"loop", loopTrace(N, 1500)},
    };

    // add one line here for every new policy
    std::vector<std::pair<std::string, std::function<std::unique_ptr<EvictionPolicy>()>>> policies = {
        {"LRU",          [] { return std::make_unique<LRUPolicy>(); }},
        {"ApproxLRU-5",  [] { return std::make_unique<ApproxLRUPolicy>(5,  [] { return g_tick; }); }},
        {"ApproxLRU-10", [] { return std::make_unique<ApproxLRUPolicy>(10, [] { return g_tick; }); }},
        {"LFU", [] { return std::make_unique<LFUPolicy>(); }},
        
        {"ApproxLFU-5",  [] { return std::make_unique<ApproxLFUPolicy>(5,  [] { return g_tick / 1000; }); }},
        {"ApproxLFU-10", [] { return std::make_unique<ApproxLFUPolicy>(10, [] { return g_tick / 1000; }); }},
        {"ALFU-d1k-f10",   [] { return std::make_unique<ApproxLFUPolicy>(5, [] { return g_tick / 1000;   }, 10); }},
        {"ALFU-d10k-f10",  [] { return std::make_unique<ApproxLFUPolicy>(5, [] { return g_tick / 10000;  }, 10); }},
        {"ALFU-d100k-f10", [] { return std::make_unique<ApproxLFUPolicy>(5, [] { return g_tick / 100000; }, 10); }},
        {"ALFU-d10k-f3",   [] { return std::make_unique<ApproxLFUPolicy>(5, [] { return g_tick / 10000;  }, 3);  }},
        {"ALFU-d10k-f1",   [] { return std::make_unique<ApproxLFUPolicy>(5, [] { return g_tick / 10000;  }, 1);  }},

    };

    std::vector<size_t> capacities = {100, 250, 500, 1000, 2000};

    std::ofstream csv("results.csv");
    csv << "trace,policy,capacity,hit_ratio\n";

    for (auto& [tname, trace] : traces)
        for (auto& [pname, make] : policies)
            for (size_t cap : capacities) {
                auto p = make();
                double hr = run(*p, trace, cap);
                csv << tname << "," << pname << "," << cap << "," << hr << "\n";
                std::cout << tname << "\t" << pname << "\t" << cap << "\t" << hr << "\n";
            }
}