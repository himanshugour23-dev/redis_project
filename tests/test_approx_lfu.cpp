#include "../include/ApproxLFUPolicy.h"
#include <iostream>
#include <random>
#include <set>
#include <string>
#include <unordered_set>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; failures++; } } while (0)

static uint32_t t = 0;                  // test-controlled clock (minutes)
static uint32_t clk() { return t; }

//  empty and single key
void testEmptyAndSingle() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    std::string k;
    CHECK(!p.evict(k));
    p.onInsert("a");
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

//  new keys start at INIT_VAL; unknown keys report 0
void testInitialCounter() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    p.onInsert("a");
    CHECK(p.counterOf("a") == ApproxLFUPolicy::INIT_VAL);
    CHECK(p.counterOf("missing") == 0);
}

//  logFactor 0 = every hit counts exactly (deterministic check of increment path)
void testExactCounting() {
    t = 0;
    ApproxLFUPolicy p(5, clk, 0);
    p.onInsert("a");
    for (int i = 0; i < 10; i++) p.onAccess("a");
    CHECK(p.counterOf("a") == 15);
}

//  8-bit counter saturates at 255 and never wraps
void testSaturation() {
    t = 0;
    ApproxLFUPolicy p(5, clk, 0);
    p.onInsert("a");
    for (int i = 0; i < 1000; i++) p.onAccess("a");
    CHECK(p.counterOf("a") == 255);
    for (int i = 0; i < 1000; i++) p.onAccess("a");
    CHECK(p.counterOf("a") == 255);
}

//  Morris counter is logarithmic: hits grow it slowly
void testMorrisGrowth() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    p.onInsert("a");
    for (int i = 0; i < 100; i++) p.onAccess("a");
    uint32_t c100 = p.counterOf("a");
    for (int i = 0; i < 900; i++) p.onAccess("a");
    uint32_t c1000 = p.counterOf("a");
    for (int i = 0; i < 199000; i++) p.onAccess("a");
    uint32_t c200k = p.counterOf("a");
    std::cout << "counter after 100 / 1000 / 200000 hits: "
              << c100 << " / " << c1000 << " / " << c200k << "\n";
    CHECK(c100 >= 6 && c100 <= 16);          // theory: about 10
    CHECK(c1000 > c100 && c1000 < 40);       // theory: about 19, nowhere near 1000
    CHECK(c200k > c1000 && c200k <= 255);    // theory: about 205
}

//  average counter over many seeds matches the theory (~19.6 after 1000 hits)
void testMorrisMean() {
    t = 0;
    double sum = 0;
    const int RUNS = 200;
    for (int s = 1; s <= RUNS; s++) {
        ApproxLFUPolicy p(5, clk, 10, 1, s);
        p.onInsert("a");
        for (int i = 0; i < 1000; i++) p.onAccess("a");
        sum += p.counterOf("a");
    }
    double mean = sum / RUNS;
    std::cout << "mean counter after 1000 hits over " << RUNS << " seeds: " << mean << "\n";
    CHECK(mean > 16.0 && mean < 23.0);
}

//  the key with the lowest counter is evicted first
void testEvictsLowestCounter() {
    t = 0;
    ApproxLFUPolicy p(200, clk);        // 200 samples over 3 keys: all get sampled
    p.onInsert("a"); p.onInsert("b"); p.onInsert("c");
    for (int i = 0; i < 20000; i++) p.onAccess("a");
    for (int i = 0; i < 200; i++) p.onAccess("b");
    std::string k;
    CHECK(p.evict(k) && k == "c");      // never accessed
    CHECK(p.evict(k) && k == "b");
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

//  decay: -1 per decayTime minutes, computed lazily
void testDecayRate() {
    t = 0;
    ApproxLFUPolicy p(5, clk, 0, 2);    // exact counting, decay 1 per 2 minutes
    p.onInsert("a");
    for (int i = 0; i < 20; i++) p.onAccess("a");   // counter 25
    CHECK(p.counterOf("a") == 25);
    t = 1;  CHECK(p.counterOf("a") == 25);          // 0 full periods
    t = 5;  CHECK(p.counterOf("a") == 23);          // 2 periods
    t = 6;  CHECK(p.counterOf("a") == 22);          // 3 periods
    p.onAccess("a");                                // decay applied, then +1, ldt reset
    CHECK(p.counterOf("a") == 23);
}

//  a key that was hot long ago loses to a fresh key (plain LFU keeps it forever)
void testDecayBeatsStale() {
    t = 0;
    ApproxLFUPolicy p(200, clk);
    p.onInsert("old");
    for (int i = 0; i < 20000; i++) p.onAccess("old");
    uint32_t before = p.counterOf("old");
    t = 1000;                           // 1000 minutes later
    p.onInsert("fresh");
    for (int i = 0; i < 3; i++) p.onAccess("fresh");
    std::cout << "old counter " << before << " -> " << p.counterOf("old")
              << ", fresh counter " << p.counterOf("fresh") << "\n";
    CHECK(p.counterOf("old") < before);
    CHECK(p.counterOf("old") < p.counterOf("fresh"));
    std::string k;
    CHECK(p.evict(k) && k == "old");
}

//  the 16-bit decay clock wraps around correctly (deterministic)
void testWraparound() {
    t = 65530;
    ApproxLFUPolicy p(200, clk, 0);
    p.onInsert("a");
    for (int i = 0; i < 200; i++) p.onAccess("a");  // counter 205
    CHECK(p.counterOf("a") == 205);
    t = 65536 + 5;                      // masks to 5: 11 minutes passed
    CHECK(p.counterOf("a") == 194);
    p.onInsert("b");                    // fresh, counter 5
    std::string k;
    CHECK(p.evict(k) && k == "b");
}

//  decay never goes below zero and does not underflow
void testDecayFloor() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    p.onInsert("a");
    t = 60000;
    CHECK(p.counterOf("a") == 0);
    p.onAccess("a");
    CHECK(p.counterOf("a") <= 1);       // 0, +1 at most (base 0 => p = 1)
}

//  re-inserting an existing key counts as an access, no duplicate entry
void testReinsert() {
    t = 0;
    ApproxLFUPolicy p(200, clk, 0);
    p.onInsert("a"); p.onInsert("a");
    CHECK(p.counterOf("a") == 6);
    std::string k;
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

//  removed keys never come back, even with stale pool copies
void testRemoveAndStalePool() {
    t = 0;
    ApproxLFUPolicy p(10, clk);
    for (int i = 0; i < 50; i++) p.onInsert("k" + std::to_string(i));
    std::string first;
    CHECK(p.evict(first));              // fills the pool with leftover candidates
    p.onRemove("does-not-exist");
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
        CHECK(removed.count(k) == 0);
        CHECK(drained.insert(k).second);
    }
    CHECK(drained.size() == 50 - 1 - removed.size());
}

//  draining returns every key exactly once (swap-and-pop index bookkeeping)
void testDrainUnique() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    for (int i = 0; i < 1000; i++) p.onInsert("k" + std::to_string(i));
    for (int i = 0; i < 20000; i++) p.onAccess("k" + std::to_string(i % 1000));
    std::set<std::string> seen;
    std::string k;
    while (p.evict(k)) CHECK(seen.insert(k).second);
    CHECK(seen.size() == 1000);
    CHECK(!p.evict(k));
}

//  clear() resets everything
void testClear() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    for (int i = 0; i < 10; i++) p.onInsert("k" + std::to_string(i));
    p.clear();
    std::string k;
    CHECK(!p.evict(k));
    p.onInsert("x");
    CHECK(p.evict(k) && k == "x");
}

//  random operations: evict only returns tracked keys, and stops tracking them
void testRandomInvariants() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    std::set<std::string> shadow;
    std::mt19937 rng(99);
    for (int i = 0; i < 200000; i++) {
        t = i / 1000;
        std::string key = "k" + std::to_string(rng() % 300);
        int r = rng() % 100;
        if (r < 40)      { p.onInsert(key); shadow.insert(key); }
        else if (r < 75) { p.onAccess(key); }
        else if (r < 85) { p.onRemove(key); shadow.erase(key); }
        else {
            std::string v;
            bool ok = p.evict(v);
            CHECK(ok == !shadow.empty());
            if (ok) CHECK(shadow.erase(v) == 1);
        }
    }
    std::string v;
    while (p.evict(v)) CHECK(shadow.erase(v) == 1);
    CHECK(shadow.empty());
}

//  hot keys survive a stream of one-time keys
void testHotSetSurvives() {
    t = 0;
    ApproxLFUPolicy p(5, clk);
    const int HOT = 50, CAP = 300;
    std::unordered_set<std::string> resident;
    std::mt19937 rng(1);
    int cold = 0;
    for (int i = 0; i < 200000; i++) {
        t = i / 1000;                   // one "minute" per 1000 requests
        std::string key = (i % 2 == 0) ? "hot" + std::to_string(rng() % HOT)
                                       : "cold" + std::to_string(cold++);
        if (resident.count(key)) { p.onAccess(key); continue; }
        p.onInsert(key);
        resident.insert(key);
        if ((int)resident.size() > CAP) {
            std::string v;
            if (p.evict(v)) resident.erase(v);
        }
    }
    int alive = 0;
    for (int i = 0; i < HOT; i++) alive += resident.count("hot" + std::to_string(i));
    std::cout << "hot keys resident: " << alive << " / " << HOT << "\n";
    CHECK(alive >= 45);
    CHECK((int)resident.size() == CAP);
}

int main() {
    testEmptyAndSingle();
    testInitialCounter();
    testExactCounting();
    testSaturation();
    testMorrisGrowth();
    testMorrisMean();
    testEvictsLowestCounter();
    testDecayRate();
    testDecayBeatsStale();
    testWraparound();
    testDecayFloor();
    testReinsert();
    testRemoveAndStalePool();
    testDrainUnique();
    testClear();
    testRandomInvariants();
    testHotSetSurvives();
    if (failures == 0) std::cout << "All ApproxLFU tests passed\n";
    return failures ? 1 : 0;
}