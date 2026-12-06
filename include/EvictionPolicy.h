#ifndef EVICTION_POLICY_H
#define EVICTION_POLICY_H
#include<string>

class EvictionPolicy{
    public: 
       virtual ~EvictionPolicy() = default;
       virtual void onInsert(const std::string& key)=0 ; 
       virtual void onRemove(const std::string& key)=0 ; 
       virtual void onAccess(const std::string& key)=0 ; 
        // pick a victim, stop tracking it, return false if nothing to evict
        virtual bool evict(std::string& key) = 0;
        virtual void clear() = 0;
};

#endif