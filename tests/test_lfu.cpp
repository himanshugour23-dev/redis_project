#include "../include/LFUPolicy.h"
#include "../include/LRUPolicy.h"
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; failures++; } } while (0)

// 1. empty and single-key behavior
void testEmptyAndSingle() {
    LFUPolicy p;
    std::string k;
    CHECK(!p.evict(k));
    p.onInsert("a");
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

// 2. the lowest frequency is evicted first
void testEvictsLeastFrequent() {
    LFUPolicy p;
    p.onInsert("a"); p.onInsert("b"); p.onInsert("c");
    for (int i = 0; i < 3; i++) p.onAccess("a");   // a: freq 4
    p.onAccess("b");                                // b: freq 2, c: freq 1
    std::string k;
    CHECK(p.evict(k) && k == "c");
    CHECK(p.evict(k) && k == "b");
    CHECK(p.evict(k) && k == "a");
    CHECK(!p.evict(k));
}

// 3. ties on frequency: the oldest key goes first
void testTieBreakOldest() {
    LFUPolicy p;
    p.onInsert("a"); p.onInsert("b"); p.onInsert("c");
    std::string k;
    CHECK(p.evict(k) && k == "a");
    CHECK(p.evict(k) && k == "b");
    CHECK(p.evict(k) && k == "c");
}

// 4. tie-break uses the time a key reached its current frequency
void testTieBreakByArrivalInBucket() {
    LFUPolicy p;
    p.onInsert("a"); p.onInsert("b"); p.onInsert("c");
    p.onAccess("c");                // c reaches freq 2 first
    p.onAccess("a");                // a reaches freq 2 second
    std::string k;
    CHECK(p.evict(k) && k == "b");  // the only freq-1 key
    CHECK(p.evict(k) && k == "c");  // freq 2, arrived earlier than a
    CHECK(p.evict(k) && k == "a");
}

// 5. minFreq resets to 1 when a new key arrives
void testMinFreqResetOnInsert() {
    LFUPolicy p;
    p.onInsert("a"); p.onInsert("b");
    p.onAccess("a");
    std::string k;
    CHECK(p.evict(k) && k == "b");
    p.onInsert("c");
    CHECK(p.evict(k) && k == "c");
    CHECK(p.evict(k) && k == "a");
}

// 6. external removal empties the min bucket: evict must recompute minFreq
void testStaleMinFreq() {
    LFUPolicy p;
    p.onInsert("a"); p.onInsert("b");
    p.onAccess("b"); p.onAccess("b");   // b: freq 3, a: freq 1
    p.onRemove("a");
    std::string k;
    CHECK(p.evict(k) && k == "b");
    CHECK(!p.evict(k));
}

// 7. minFreq jumps correctly when the only min-freq key is accessed
void testMinFreqAdvance() {
    LFUPolicy p;
    p.onInsert("a");
    p.onAccess("a"); p.onAccess("a");   // a: freq 3, min bucket 1 emptied
    p.onInsert("b");                    // b: freq 1
    std::string k;
    CHECK(p.evict(k) && k == "b");
    CHECK(p.evict(k) && k == "a");
}

// 8. re-inserting an existing key counts as an access
void testReinsertCountsAsAccess() {
    LFUPolicy p;
    p.onInsert("a"); p.onInsert("b");
    p.onInsert("a");                    // a: freq 2
    std::string k;
    CHECK(p.evict(k) && k == "b");
}

// 9. unknown keys are harmless; removing twice is harmless
void testUnknownKeysAreNoops() {
    LFUPolicy p;
    p.onInsert("a");
    p.onRemove("nope");
    p.onAccess("nope");
    p.onRemove("a");
    p.onRemove("a");
    std::string k;
    CHECK(!p.evict(k));
}

// 10. a key removed externally is never returned by evict
void testRemovedKeyNeverEvicted() {
    LFUPolicy p;
    for (int i = 0; i < 10; i++) p.onInsert("k" + std::to_string(i));
    p.onRemove("k0"); p.onRemove("k5"); p.onRemove("k9");
    std::set<std::string> seen;
    std::string k;
    while (p.evict(k)) {
        CHECK(k != "k0" && k != "k5" && k != "k9");
        CHECK(seen.insert(k).second);
    }
    CHECK(seen.size() == 7);
}

// 11. clear() resets everything, including minFreq
void testClear() {
    LFUPolicy p;
    p.onInsert("a"); p.onAccess("a"); p.onAccess("a");
    p.clear();
    std::string k;
    CHECK(!p.evict(k));
    p.onInsert("x");
    CHECK(p.evict(k) && k == "x");
}

// 12. randomized differential test against a naive reference model
struct Ref {
    struct E { uint32_t freq; uint64_t last; };
    std::map<std::string, E> m;
    uint64_t tick = 0;
    void insert(const std::string& k) {
        tick++;
        auto it = m.find(k);
        if (it != m.end()) { it->second.freq++; it->second.last = tick; }
        else m[k] = E{1, tick};
    }
    void access(const std::string& k) {
        tick++;
        auto it = m.find(k);
        if (it != m.end()) { it->second.freq++; it->second.last = tick; }
    }
    void remove(const std::string& k) { m.erase(k); }
    bool evict(std::string& out) {
        if (m.empty()) return false;
        auto best = m.begin();
        for (auto it = m.begin(); it != m.end(); ++it)
            if (it->second.freq < best->second.freq ||
                (it->second.freq == best->second.freq && it->second.last < best->second.last))
                best = it;
        out = best->first;
        m.erase(best);
        return true;
    }
};

void testDifferential() {
    LFUPolicy p;
    Ref ref;
    std::mt19937 rng(12345);
    const int KEYSPACE = 50;
    int mismatches = 0;

    for (int i = 0; i < 200000 && mismatches == 0; i++) {
        std::string key = "k" + std::to_string(rng() % KEYSPACE);
        int r = rng() % 100;
        if (r < 40)      { p.onInsert(key); ref.insert(key); }
        else if (r < 75) { p.onAccess(key); ref.access(key); }
        else if (r < 85) { p.onRemove(key); ref.remove(key); }
        else {
            std::string a, b;
            bool ra = p.evict(a), rb = ref.evict(b);
            if (ra != rb || (ra && a != b)) {
                std::cerr << "differential mismatch at op " << i
                          << ": policy=" << (ra ? a : "none")
                          << " ref=" << (rb ? b : "none") << "\n";
                mismatches++;
            }
        }
    }
    CHECK(mismatches == 0);

    // drain both: identical order
    std::string a, b;
    while (true) {
        bool ra = p.evict(a), rb = ref.evict(b);
        CHECK(ra == rb);
        if (!ra || !rb) break;
        CHECK(a == b);
    }
}

// 13. draining returns every key exactly once after heavy random access
void testDrainUnique() {
    LFUPolicy p;
    std::mt19937 rng(7);
    for (int i = 0; i < 1000; i++) p.onInsert("k" + std::to_string(i));
    for (int i = 0; i < 20000; i++) p.onAccess("k" + std::to_string(rng() % 1000));
    std::set<std::string> seen;
    std::string k;
    while (p.evict(k)) CHECK(seen.insert(k).second);
    CHECK(seen.size() == 1000);
}

// 14. a very high frequency does not break anything
void testHighFrequency() {
    LFUPolicy p;
    p.onInsert("hot"); p.onInsert("cold");
    for (int i = 0; i < 100000; i++) p.onAccess("hot");
    std::string k;
    CHECK(p.evict(k) && k == "cold");
    CHECK(p.evict(k) && k == "hot");
}

// 15. documents LFU's known weakness: frequency never decays
void testNoDecayWeakness() {
    LFUPolicy p;
    p.onInsert("old");
    for (int i = 0; i < 1000; i++) p.onAccess("old");   // very hot in the past
    // later, a stream of new keys that are each touched a few times
    std::string k;
    for (int i = 0; i < 100; i++) {
        p.onInsert("n" + std::to_string(i));
        p.onAccess("n" + std::to_string(i));
        p.onAccess("n" + std::to_string(i));
    }
    for (int i = 0; i < 100; i++) {
        CHECK(p.evict(k));
        CHECK(k != "old");              // the stale key outlives all 100 newer ones
    }
    CHECK(p.evict(k) && k == "old");
}

// 16. hot set survives a stream of one-time keys, and beats LRU doing it
double simulate(EvictionPolicy& p, int cap) {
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
    return (double)hits / total;
}

void testBeatsLRUOnScan() {
    LFUPolicy lfu;
    LRUPolicy lru;
    double hl = simulate(lfu, 60), hr = simulate(lru, 60);
    std::cout << "scan-mix hit ratio  LFU=" << hl << "  LRU=" << hr << "\n";
    CHECK(hl > 0.45);          // hot half of the traffic almost always hits
    CHECK(hl > hr + 0.10);     // and LFU clearly beats LRU here
}

// 17. cache stays exactly full and hot keys stay resident
void testHotSetSurvives() {
    LFUPolicy p;
    const int HOT = 50, CAP = 300;
    std::unordered_set<std::string> resident;
    std::mt19937 rng(1);
    int cold = 0;
    for (int i = 0; i < 200000; i++) {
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
    CHECK(alive == HOT);
    CHECK((int)resident.size() == CAP);
}

int main() {
    testEmptyAndSingle();
    testEvictsLeastFrequent();
    testTieBreakOldest();
    testTieBreakByArrivalInBucket();
    testMinFreqResetOnInsert();
    testStaleMinFreq();
    testMinFreqAdvance();
    testReinsertCountsAsAccess();
    testUnknownKeysAreNoops();
    testRemovedKeyNeverEvicted();
    testClear();
    testDifferential();
    testDrainUnique();
    testHighFrequency();
    testNoDecayWeakness();
    testBeatsLRUOnScan();
    testHotSetSurvives();
    if (failures == 0) std::cout << "All LFU tests passed\n";
    return failures ? 1 : 0;
}