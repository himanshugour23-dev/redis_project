#include "../include/WTinyLFUPolicy.h"
#include "../include/LRUPolicy.h"
#include "../include/LFUPolicy.h"
#include <iostream>
#include <random>
#include <set>
#include <string>
#include <unordered_set>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; failures++; } } while (0)

// ================= part 1: the frequency filter =================

void testDoorkeeper() {
    Doorkeeper d(1024);
    CHECK(!d.contains(12345));
    d.add(12345);
    CHECK(d.contains(12345));
    d.clear();
    CHECK(!d.contains(12345));
}

void testSketchCountsAndCaps() {
    CountMinSketch s(1024);
    CHECK(s.estimate(7) == 0);
    for (int i = 0; i < 5; i++) s.increment(7);
    CHECK(s.estimate(7) == 5);
    for (int i = 0; i < 100; i++) s.increment(7);
    CHECK(s.estimate(7) == CountMinSketch::MAX_COUNT);   // saturates at 15
}

void testSketchHalve() {
    CountMinSketch s(1024);
    for (int i = 0; i < 8; i++) s.increment(7);
    s.halve();
    CHECK(s.estimate(7) == 4);
    s.clear();
    CHECK(s.estimate(7) == 0);
}

void testFilterCountsSightings() {
    TinyLFU f(1000);
    CHECK(f.frequency("a") == 0);
    for (int n = 1; n <= 10; n++) {
        f.record("a");
        CHECK(f.frequency("a") == (uint32_t)n);   // doorkeeper gives the first one, sketch the rest
    }
}

void testFilterResetHalves() {
    TinyLFU f(1000);
    for (int i = 0; i < 8; i++) f.record("a");    // frequency 8
    f.reset();                                    // sketch 7 -> 3, doorkeeper cleared
    CHECK(f.frequency("a") == 3);
}

void testFilterAutoAges() {
    TinyLFU f(100);                               // resets every 1000 records
    for (int i = 0; i < 8; i++) f.record("a");
    uint32_t before = f.frequency("a");
    for (int i = 0; i < 1000; i++) f.record("x" + std::to_string(i));
    CHECK(f.frequency("a") < before);             // old popularity faded
}

// ================= part 2: the policy =================

void testEmptyAndSingle() {
    WTinyLFUPolicy p(1000);
    std::string k;
    CHECK(!p.evict(k));
    p.onInsert("a");
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

// a..e inserted: window=[e], probation front->back = d, c, b, a
// access(a) promotes a to protected. Eviction order: probation oldest first,
// then protected, then window.
void testSegmentsAndPromotion() {
    WTinyLFUPolicy p(1000);
    for (const char* key : {"a", "b", "c", "d", "e"}) p.onInsert(key);
    p.onAccess("a");
    std::string k;
    CHECK(p.evict(k) && k == "b");
    CHECK(p.evict(k) && k == "c");
    CHECK(p.evict(k) && k == "d");
    CHECK(p.evict(k) && k == "a");
    CHECK(p.evict(k) && k == "e");
    CHECK(!p.evict(k));
}

// candidate more popular than the oldest probation key: the rival is evicted
void testCandidateWins() {
    WTinyLFUPolicy p(1000);
    p.onInsert("r");
    p.onInsert("a");                              // r moves to probation
    for (int i = 0; i < 4; i++) p.onAccess("a");  // a is in the window, frequency 5
    p.onInsert("b");                              // a overflows: candidate a vs rival r
    std::string k;
    CHECK(p.evict(k) && k == "r");
}

// rival more popular than the candidate: the candidate is evicted
void testCandidateLoses() {
    WTinyLFUPolicy p(1000);
    p.onInsert("r");
    for (int i = 0; i < 4; i++) p.onAccess("r");  // r frequency 5, still in the window
    p.onInsert("a");                              // r moves to probation
    p.onInsert("b");                              // a overflows: candidate a (freq 1) vs rival r (freq 5)
    std::string k;
    CHECK(p.evict(k) && k == "a");
}

// tie: the candidate loses (this is what protects against scans)
void testTieEvictsCandidate() {
    WTinyLFUPolicy p(1000);
    p.onInsert("r");
    p.onInsert("a");
    p.onInsert("b");                              // candidate a (freq 1) vs rival r (freq 1)
    std::string k;
    CHECK(p.evict(k) && k == "a");
}

void testReinsertCountsAsAccess() {
    WTinyLFUPolicy p(1000);
    for (const char* key : {"a", "b", "c", "d", "e"}) p.onInsert(key);
    p.onInsert("a");                              // same as access: a is promoted
    std::string k;
    CHECK(p.evict(k) && k == "b");
}

void testRemove() {
    WTinyLFUPolicy p(1000);
    p.onInsert("a"); p.onInsert("b"); p.onInsert("c");   // candidate is b
    p.onRemove("b");
    std::string k;
    CHECK(p.evict(k) && k == "a");                // b is gone, no stale candidate
    CHECK(p.evict(k) && k == "c");
    CHECK(!p.evict(k));
}

void testUnknownKeysAreNoops() {
    WTinyLFUPolicy p(1000);
    p.onInsert("a");
    p.onRemove("nope");
    p.onAccess("nope");
    p.onRemove("a");
    p.onRemove("a");
    std::string k;
    CHECK(!p.evict(k));
}

void testClear() {
    WTinyLFUPolicy p(1000);
    for (int i = 0; i < 50; i++) p.onInsert("k" + std::to_string(i));
    p.clear();
    std::string k;
    CHECK(!p.evict(k));
    p.onInsert("x");
    CHECK(p.evict(k) && k == "x");
}

// random operations against a shadow set: evict only returns live keys, drain returns each once
void testRandomInvariants() {
    WTinyLFUPolicy p(1000);
    std::set<std::string> live;
    std::mt19937 rng(99);
    for (int i = 0; i < 200000; i++) {
        std::string key = "k" + std::to_string(rng() % 300);
        int r = rng() % 100;
        if (r < 40)      { p.onInsert(key); live.insert(key); }
        else if (r < 75) { p.onAccess(key); }
        else if (r < 85) { p.onRemove(key); live.erase(key); }
        else {
            std::string v;
            bool ok = p.evict(v);
            CHECK(ok == !live.empty());
            if (ok) { CHECK(live.count(v) == 1); live.erase(v); }
        }
    }
    std::string v;
    while (p.evict(v)) CHECK(live.erase(v) == 1);
    CHECK(live.empty());
}

void testDrainUnique() {
    WTinyLFUPolicy p(2000);
    std::mt19937 rng(7);
    for (int i = 0; i < 1000; i++) p.onInsert("k" + std::to_string(i));
    for (int i = 0; i < 20000; i++) p.onAccess("k" + std::to_string(rng() % 1000));
    std::set<std::string> seen;
    std::string k;
    while (p.evict(k)) CHECK(seen.insert(k).second);
    CHECK(seen.size() == 1000);
}

// ================= part 3: behaviour on a realistic mix =================
// half the requests hit 50 hot keys, half are one-time keys that never repeat
double simulate(EvictionPolicy& p, int cap, int* hotAlive) {
    const int HOT = 50;
    std::unordered_set<std::string> resident;
    std::mt19937 rng(1);
    size_t hits = 0, total = 0;
    int cold = 0;
    for (int i = 0; i < 200000; i++) {
        std::string key = (i % 2 == 0) ? "hot" + std::to_string(rng() % HOT)
                                       : "cold" + std::to_string(cold++);
        total++;
        if (resident.count(key)) { hits++; p.onAccess(key); continue; }
        p.onInsert(key);
        resident.insert(key);
        if ((int)resident.size() > cap) {
            std::string v;
            if (p.evict(v)) resident.erase(v);
        }
    }
    if (hotAlive) {
        *hotAlive = 0;
        for (int i = 0; i < HOT; i++) *hotAlive += resident.count("hot" + std::to_string(i));
    }
    return (double)hits / total;
}

void testScanResistance() {
    // roomy cache (300 slots): every policy keeps the 50 hot keys, so only check W-TinyLFU does
    WTinyLFUPolicy roomy(300);
    int alive = 0;
    double hr = simulate(roomy, 300, &alive);
    std::cout << "roomy cache (300): W-TinyLFU hit ratio=" << hr << "   hot keys resident: " << alive << " / 50\n";
    CHECK(alive >= 45);

    // tight cache (60 slots for 50 hot keys): one-time keys push hot keys out of LRU
    WTinyLFUPolicy w(300);
    LRUPolicy lru;
    LFUPolicy lfu;
    double hw = simulate(w, 60, nullptr);
    double hl = simulate(lru, 60, nullptr);
    double hf = simulate(lfu, 60, nullptr);
    std::cout << "tight cache (60):  W-TinyLFU=" << hw << "  LFU=" << hf << "  LRU=" << hl << "\n";
    CHECK(hw > hl + 0.10);
}

int main() {
    testDoorkeeper();
    testSketchCountsAndCaps();
    testSketchHalve();
    testFilterCountsSightings();
    testFilterResetHalves();
    testFilterAutoAges();
    testEmptyAndSingle();
    testSegmentsAndPromotion();
    testCandidateWins();
    testCandidateLoses();
    testTieEvictsCandidate();
    testReinsertCountsAsAccess();
    testRemove();
    testUnknownKeysAreNoops();
    testClear();
    testRandomInvariants();
    testDrainUnique();
    testScanResistance();
    if (failures == 0) std::cout << "All W-TinyLFU tests passed\n";
    return failures ? 1 : 0;
}