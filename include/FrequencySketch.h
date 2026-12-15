#ifndef FREQUENCY_SKETCH_H
#define FREQUENCY_SKETCH_H

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>


// turns one hash into many different well-mixed hashes (splitmix64)
//Overall a hash Mix 
inline uint64_t mix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;    // Large Constant Added 
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}


// smallest power of two >= n (and at least 64)
inline size_t nextPow2(size_t n) {
    size_t p = 64;
    while (p < n) p <<= 1;
    return p;
}

// ---------- Doorkeeper (a tiny Bloom filter) ----------
// Remembers "I have seen this key once".
class Doorkeeper {
private:
    std::vector<uint64_t> words;
    size_t mask;

    size_t pos1(uint64_t h) const { return mix64(h) & mask; }
    size_t pos2(uint64_t h) const { return mix64(h ^ 0xA5A5A5A5DEADBEEFULL) & mask; }
    bool getBit(size_t i) const { return (words[i >> 6] >> (i & 63)) & 1ULL; }
    void setBit(size_t i) { words[i >> 6] |= (1ULL << (i & 63)); }

public:
    explicit Doorkeeper(size_t numBits) {
        size_t bitCount = nextPow2(numBits);
        mask = bitCount - 1;
        words.assign(bitCount / 64, 0);
    }

    bool contains(uint64_t h) const { return getBit(pos1(h)) && getBit(pos2(h)); }

    void add(uint64_t h) {
        setBit(pos1(h));
        setBit(pos2(h));
    }

    void clear() { std::fill(words.begin(), words.end(), uint64_t(0)); }
};

// ----------  Count-Min Sketch (small counters, 0..15) ----------
// 4 rows. A key owns one counter in every row. Estimate = the smallest of its 4 counters.
// This Because we Want to Avoid HAshCollison As mihc as passible 
class CountMinSketch {
public:
    static constexpr int ROWS = 4;
    static constexpr uint8_t MAX_COUNT = 15;

private:
    size_t width;
    size_t mask;
    std::vector<uint8_t> table[ROWS];

    size_t indexOf(int row, uint64_t h) const {
        return mix64(h + static_cast<uint64_t>(row + 1) * 0x9E3779B97F4A7C15ULL) & mask;
    }

public:
    explicit CountMinSketch(size_t w) {
        width = nextPow2(w);
        mask = width - 1;
        for (int r = 0; r < ROWS; r++) table[r].assign(width, 0);
    }

    void increment(uint64_t h) {
        for (int r = 0; r < ROWS; r++) {
            uint8_t& c = table[r][indexOf(r, h)];
            if (c < MAX_COUNT) c++;
        }
    }

    uint8_t estimate(uint64_t h) const {
        uint8_t m = MAX_COUNT;
        for (int r = 0; r < ROWS; r++) m = std::min(m, table[r][indexOf(r, h)]);
        return m;
    }

    // aging: every counter is divided by 2
    void halve() {
        for (int r = 0; r < ROWS; r++)
            for (auto& c : table[r]) c >>= 1;
    }

    void clear() {
        for (int r = 0; r < ROWS; r++) std::fill(table[r].begin(), table[r].end(), uint8_t(0));
    }
};

// ---------- TinyLFU = Doorkeeper + Sketch + aging ----------
class TinyLFU {
private:
    Doorkeeper door;
    CountMinSketch sketch;
    size_t additions;
    size_t sampleSize;

    static uint64_t hashKey(const std::string& key) { return std::hash<std::string>{}(key); }

public:
    // expectedEntries = roughly how many keys the cache will hold
    explicit TinyLFU(size_t expectedEntries)
        : door(expectedEntries * 16),
          sketch(expectedEntries * 4),
          additions(0),
          sampleSize(expectedEntries * 10) {}

    // call on every insert and every access
    void record(const std::string& key) {
        uint64_t h = hashKey(key);
        if (!door.contains(h)) door.add(h);    // first sighting: doorkeeper only
        else sketch.increment(h);              // repeat sighting: count it
        if (++additions >= sampleSize) reset();
    }

    // estimated number of times the key was seen (max 16)
    uint32_t frequency(const std::string& key) const {
        uint64_t h = hashKey(key);
        return sketch.estimate(h) + (door.contains(h) ? 1u : 0u);
    }

    // aging: halve all counters, forget the doorkeeper
    void reset() {
        sketch.halve();
        door.clear();
        additions = 0;
    }

    void clear() {
        sketch.clear();
        door.clear();
        additions = 0;
    }
};

#endif