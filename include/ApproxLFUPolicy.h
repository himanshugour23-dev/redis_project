#ifndef APPROX_LFU_POLICY_H
#define APPROX_LFU_POLICY_H

#include "EvictionPolicy.h"
#include <unordered_map>
#include <vector>
#include <string>
#include <random>
#include <chrono>
#include <cstdint>
#include <functional>
#include <algorithm>

class ApproxLFUPolicy : public EvictionPolicy{
public:
    static constexpr uint32_t CLOCK_MAX = 0xFFFF ;   // 16 bit clock (minutes)
    static constexpr uint32_t INIT_VAL = 5 ;         // new keys start at 5 insted pf 0 for avoiding being evicted too soon
    static constexpr uint32_t COUNTER_MAX = 255 ;    // 8 bit counter
    static constexpr size_t POOL_SIZE = 16 ;     

    using ClockFn = std::function<uint32_t()> ;      // Function Type  Say Fake Clock to Advance Time as we don't want to wait for real time to pass in tests

    // default clock : wall clock minutes
    static uint32_t realClock(){
        using namespace std::chrono ;
        return static_cast<uint32_t>(
            duration_cast<minutes>(steady_clock::now().time_since_epoch()).count()) ;
    }

private:
    struct Node{
        std::string key ;
        uint32_t ldt : 16 ;        // last decrement time (minutes)
        uint32_t counter : 8 ;     // Morris (logarithmic) counter For Frequency Approximation
        uint32_t idx ;             // position in keys vector
        Node(const std::string& k, uint32_t t, uint32_t i)
            : key(k), ldt(t & CLOCK_MAX), counter(INIT_VAL), idx(i) {}
    };

    // Say A-> gives the Key in ops1
    //Another ops removes A 
    //it's Node Gets Deleted but the Pool Entry for A is still there
    //So we need to check if the Node is still present in the keyNode map before
    struct PoolEntry{
        uint32_t score ;           // 255 - counter : higher = better victim
        std::string key ;          // a copy, so it can outlive the node
    };

    size_t samples ;        // How many random Kets we Inspect When Searching fir Evictions
    ClockFn clock ;         
    uint32_t logFactor ;         // How Quickly the Morris Counter Increments (1 per logFactor accesses)
    uint32_t decayTime ;           // minutes per -1 decay
    std::mt19937 rng ;      // Random Number Generator for Sampling
    std::uniform_real_distribution<double> dist ;  //Genrates a Random Number between 0 and 1 for Morris Increment

    std::unordered_map<std::string, Node*> keyNode ;
    std::vector<Node*> keys ;              // for O(1) random sampling
    std::vector<PoolEntry> pool ;          // sorted ascending by score it's hear we decide which key to evict

    uint32_t now() const { return clock() & CLOCK_MAX ; }

    // counter after applying decay (does not modify the node) As Lazy Decay is Used to Avoid Updating All Counters on Every Tick
    uint32_t decayed(const Node* node) const {
        uint32_t elapsed = (now() - node->ldt) & CLOCK_MAX ;
        uint32_t periods = elapsed / decayTime ;
        uint32_t c = static_cast<uint32_t>(node->counter) ;
        return c > periods ? c - periods : 0 ;
    }

    // decay first, then Morris increment
    void touch(Node* node){
        uint32_t c = decayed(node) ;
        node->ldt = now() ;
        uint32_t base = c > INIT_VAL ? c - INIT_VAL : 0 ;
        // Diffrent Formula Than My Derived One But This One Works Better in Practice
        double p = 1.0 / (base * logFactor + 1) ;
        if(c < COUNTER_MAX && dist(rng) < p) c++ ;
        node->counter = c ;
    }


    // Swap-With-Last Deletion 
    void removeNode(Node* node){
        uint32_t i = node->idx ;
        Node* last = keys.back() ;
        keys[i] = last ;
        last->idx = i ;
        keys.pop_back() ;
        keyNode.erase(node->key) ;
        delete node ;
    }


    //Finding to Populate the Pool of Candidates for Eviction
    void populatePool(){
        std::uniform_int_distribution<size_t> pick(0, keys.size() - 1) ;
        for(size_t s = 0 ; s < samples ; s++){
            Node* node = keys[pick(rng)] ;  // Getting Random Node 
            uint32_t score = COUNTER_MAX - decayed(node) ;

            bool dup = false ;
            for(const auto& e : pool) if(e.key == node->key){ 
                dup = true ; break ; 
            }
            if(dup) continue ;

            if(pool.size() == POOL_SIZE){
                if(score <= pool.front().score) continue ;   // not a better victim than the worst one
                pool.erase(pool.begin()) ;
            }
            auto pos = std::find_if(pool.begin(), pool.end(), [&](const PoolEntry& e){ 
                return e.score > score ;
             }) ;
            pool.insert(pos, PoolEntry{score, node->key}) ;
        }
    }

public:
    explicit ApproxLFUPolicy(size_t samples = 5, ClockFn clk = realClock, uint32_t logFactor = 10, uint32_t decayTime = 1,unsigned seed = 42)
        : samples(samples), clock(std::move(clk)), logFactor(logFactor),
          decayTime(decayTime == 0 ? 1 : decayTime), rng(seed), dist(0.0, 1.0) {}

    ApproxLFUPolicy(const ApproxLFUPolicy&) = delete ;
    ApproxLFUPolicy& operator=(const ApproxLFUPolicy&) = delete ;
    ~ApproxLFUPolicy() { clear() ; }

    void onInsert(const std::string& key) override {
        if(keyNode.count(key)){ onAccess(key) ; return ; }   // already tracked: count as access
        Node* node = new Node(key, now(), static_cast<uint32_t>(keys.size())) ;
        keyNode[key] = node ;
        keys.push_back(node) ;
    }

    void onAccess(const std::string& key) override {
        auto it = keyNode.find(key) ;
        if(it == keyNode.end()) return ;
        touch(it->second) ;
    }

    void onRemove(const std::string& key) override {
        auto it = keyNode.find(key) ;
        if(it == keyNode.end()) return ;
        removeNode(it->second) ;                              // a pool copy (if any) goes stale
    }

    bool evict(std::string& out) override {
        while(!keyNode.empty()){
            populatePool() ;
            while(!pool.empty()){
                PoolEntry e = std::move(pool.back()) ;        // best victim
                pool.pop_back() ;
                auto it = keyNode.find(e.key) ;
                if(it == keyNode.end()) continue ;            // stale, skip
                out = it->first ;
                removeNode(it->second) ;
                return true ;
            }
        }
        return false ;
    }

    void clear() override {
        for(auto& kv : keyNode) delete kv.second ;
        keyNode.clear() ;
        keys.clear() ;
        pool.clear() ;
    }

    // for tests : current (decayed) counter, 0 if the key is unknown
    uint32_t counterOf(const std::string& key) const {
        auto it = keyNode.find(key) ;
        return it == keyNode.end() ? 0 : decayed(it->second) ;
    }
};

#endif