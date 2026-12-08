#include "../include/ApproxLRUPolicy.h"
#include <iostream>
#include <set>
#include<random>
#include<unordered_set>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; failures++; } } while (0)

static uint32_t t = 0;                 // test-controlled clock
static uint32_t clk() { return t; }

// 1. empty and single-key behavior
void testEmptyAndSingle() {
    t = 0;
    ApproxLRUPolicy p(5, clk);
    std::string k;
    CHECK(!p.evict(k));
    p.onInsert("a");
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

// 2. the idlest key is evicted first; access refreshes a key
void testEvictsIdlest() {
    t = 0;
    ApproxLRUPolicy p(200, clk);       // 200 samples over 3 keys: all get sampled
    t = 1; p.onInsert("a");
    t = 2; p.onInsert("b");
    t = 3; p.onInsert("c");
    t = 4; p.onAccess("a");            // a is now the most recent
    t = 5;
    std::string k;
    CHECK(p.evict(k) && k == "b");
    CHECK(p.evict(k) && k == "c");
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

// 3. re-inserting an existing key counts as an access
void testReinsertRefreshes() {
    t = 0;
    ApproxLRUPolicy p(200, clk);
    t = 1; p.onInsert("a");
    t = 2; p.onInsert("b");
    t = 3; p.onInsert("a");
    t = 4;
    std::string k;
    CHECK(p.evict(k) && k == "b");
}

// 4. the 24-bit clock wraps around correctly
void testWraparound() {
    t = 0;
    ApproxLRUPolicy p(200, clk);
    const uint32_t M = ApproxLRUPolicy::CLOCK_MAX;
    t = M - 1; p.onInsert("a");        // oldest
    t = M;     p.onInsert("b");
    t = M + 3; p.onInsert("c");        // masks to 2: clock has wrapped
    std::string k;
    CHECK(p.evict(k) && k == "a");     // idle a=4, b=3, c=0
    CHECK(p.evict(k) && k == "b");
    CHECK(p.evict(k) && k == "c");
}

// 5. removed keys are never returned, even if a copy sits in the pool
void testRemoveAndStalePool() {
    t = 0;
    ApproxLRUPolicy p(10, clk);
    for (int i = 0; i < 50; i++) { t = i + 1; p.onInsert("k" + std::to_string(i)); }
    t = 100;

    std::string first;
    CHECK(p.evict(first));             // fills the pool with leftover candidates

    p.onRemove("does-not-exist");      // must be a harmless no-op

    std::set<std::string> removed;
    for (int i = 0; i < 20; i++) {
        std::string key = "k" + std::to_string(i);
        if (key == first) continue;
        p.onRemove(key);
        removed.insert(key);
    }

    std::set<std::string> drained;
    std::string k;
    while (p.evict(k)) {
        CHECK(removed.count(k) == 0);  // no stale pool entry leaks out
        CHECK(drained.insert(k).second); // no duplicates
    }
    CHECK(drained.size() == 50 - 1 - removed.size());
}

// 6. draining returns every key exactly once
void testDrainUnique() {
    t = 0;
    ApproxLRUPolicy p(5, clk);
    for (int i = 0; i < 1000; i++) { t = i + 1; p.onInsert("k" + std::to_string(i)); }
    t = 2000;
    std::set<std::string> seen;
    std::string k;
    while (p.evict(k)) CHECK(seen.insert(k).second);
    CHECK(seen.size() == 1000);
    CHECK(!p.evict(k));
}

// 7. clear() resets everything
void testClear() {
    t = 0;
    ApproxLRUPolicy p(5, clk);
    for (int i = 0; i < 10; i++) { t = i + 1; p.onInsert("k" + std::to_string(i)); }
    p.clear();
    std::string k;
    CHECK(!p.evict(k));
    t = 50; p.onInsert("x");
    CHECK(p.evict(k) && k == "x");
}

// 8. quality: more samples should evict idler keys on average
double meanIdlePercentile(size_t samples) {
    t = 0;
    ApproxLRUPolicy p(samples, clk);
    const int N = 1000, E = 50;
    for (int i = 0; i < N; i++) { t = i + 1; p.onInsert("k" + std::to_string(i)); }
    t = N + 1;
    double sum = 0;
    std::string k;
    for (int e = 0; e < E; e++) {
        p.evict(k);
        int i = std::stoi(k.substr(1));
        sum += 1.0 - (double)i / N;    // 1.0 = oldest key, 0.0 = newest
    }
    return sum / E;
}

void testQuality() {
    double m1 = meanIdlePercentile(1);
    double m10 = meanIdlePercentile(10);
    std::cout << "mean idle percentile  samples=1: " << m1
              << "   samples=10: " << m10 << "\n";
    CHECK(m10 > 0.85);
    CHECK(m1 < 0.70);
    CHECK(m10 > m1 + 0.2);
}

void testQualityDefaultSamples() {
    double m1 = meanIdlePercentile(1);
    double m5 = meanIdlePercentile(5);
    std::cout << "mean idle percentile  samples=5: " << m5 << "\n";
    CHECK(m5 > 0.78);      // the max of 5 random draws averages about 0.83 or higher
    CHECK(m5 > m1 + 0.15); // clearly better than a single random sample
}

void testHotSetSurvives() {
    t = 0;
    ApproxLRUPolicy p(5, clk);
    const int HOT = 50, CAP = 300;
    std::unordered_set<std::string> resident;
    std::mt19937 rng(1);

    auto touch = [&](const std::string& k) {
        t++;
        if (resident.count(k)) { p.onAccess(k); return; }
        p.onInsert(k);
        resident.insert(k);
        if (resident.size() > CAP) {
            std::string v;
            if (p.evict(v)) resident.erase(v);
        }
    };

    int cold = 0;
    for (int i = 0; i < 200000; i++) {
        if (i % 2 == 0) touch("hot" + std::to_string(rng() % HOT));
        else            touch("cold" + std::to_string(cold++));
    }

    int alive = 0;
    for (int i = 0; i < HOT; i++) alive += resident.count("hot" + std::to_string(i));
    std::cout << "hot keys resident: " << alive << " / " << HOT << "\n";
    CHECK(alive >= 45);
    CHECK(resident.size() == CAP);   // the cache is exactly full
}

int main() {
    testEmptyAndSingle();
    testEvictsIdlest();
    testReinsertRefreshes();
    testWraparound();
    testRemoveAndStalePool();
    testQualityDefaultSamples();
   testHotSetSurvives();
    testDrainUnique();
    testClear();
    testQuality();
    if (failures == 0) std::cout << "All tests passed\n";
    return failures ? 1 : 0;
}