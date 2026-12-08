#ifndef APPROX_LRU_POLICY_H
#define APPROX_LRU_POLICY_H

#include "EvictionPolicy.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

class ApproxLRUPolicy : public EvictionPolicy {
public:
    static constexpr uint32_t LRU_BITS = 24;
    static constexpr uint32_t CLOCK_MAX = (1u << LRU_BITS) - 1;
    static constexpr size_t POOL_SIZE = 16;

    using ClockFn = std::function<uint32_t()>;

    // clock: wall-clock seconds, truncated to 24 bits
    static uint32_t realClock() {
        using namespace std::chrono;
        return static_cast<uint32_t>(
            duration_cast<seconds>(steady_clock::now().time_since_epoch()).count());
    }

    explicit ApproxLRUPolicy(size_t samples = 5, ClockFn clk = realClock)
        : samples_(samples), clock_(std::move(clk)), rng_(42) {}

    void onInsert(const std::string& key) override {
        auto res = meta_.emplace(key, Meta(now(), static_cast<uint32_t>(keys_.size())));
        if (!res.second) {              // already tracked: treat as access
            res.first->second.lru = now();
            return;
        }
        keys_.push_back(&res.first->first);
    }

    void onAccess(const std::string&key) override{
        auto it = meta_.find(key) ; 
        if(it != meta_.end()) it->second.lru = now() ;
    }

    void onRemove(const std::string& key) override {
        auto it = meta_.find(key);
        if (it != meta_.end()) removeEntry(it);   // pool copy (if any) goes stale
    }


    bool evict(std::string & out) override{
        while(!meta_.empty()){
            populatePool() ;
            while(!pool_.empty()){
                PoolEntry e = pool_.back() ; 
                pool_.pop_back() ;
                auto it = meta_.find(e.key) ;
                if(it == meta_.end()) continue ; // stale entry

                out = it->first ; 

                removeEntry(it) ;
                return true ;
            }
        }
        return false ;
    }

    void clear() override {
        keys_.clear();
        meta_.clear();
        pool_.clear();
    }

private:
    struct Meta {
        uint32_t lru : LRU_BITS;   // last access time (24 bits)
        uint32_t idx;              // position in keys_
        Meta(uint32_t l, uint32_t i) : lru(l), idx(i) {}
    };
    
    struct PoolEntry {
        uint32_t idle;
        std::string key;           // a copy, so it can outlive the key
    };

    size_t samples_;
    ClockFn clock_;
    std::mt19937 rng_;
    std::unordered_map<std::string, Meta> meta_;
    std::vector<const std::string*> keys_;   // for O(1) random sampling
    std::vector<PoolEntry> pool_;            // sorted ascending by idle

    uint32_t now() const { return clock_() & CLOCK_MAX; }
    uint32_t idleOf(const Meta& m) const { return (now() - m.lru) & CLOCK_MAX; }

    void removeEntry(std::unordered_map<std::string, Meta>::iterator it) {
        uint32_t i = it->second.idx;
        const std::string* last = keys_.back();
        keys_[i] = last;
        meta_.find(*last)->second.idx = i;
        keys_.pop_back();
        meta_.erase(it);
    }

    void populatePool() {
        std::uniform_int_distribution<size_t> pick(0, keys_.size() - 1);
        for (size_t s = 0; s < samples_; s++) {
            const std::string& k = *keys_[pick(rng_)];
            uint32_t idle = idleOf(meta_.find(k)->second);

            bool dup = false;
            for (const auto& e : pool_) if (e.key == k) { dup = true; break; }
            if (dup) continue;

            if (pool_.size() == POOL_SIZE) {
                if (idle <= pool_.front().idle) continue;   // not idler than worst candidate
                pool_.erase(pool_.begin());
            }
            auto pos = std::find_if(pool_.begin(), pool_.end(),
                                    [&](const PoolEntry& e) { return e.idle > idle; });
            pool_.insert(pos, PoolEntry{idle, k});
        }
    }
};

#endif