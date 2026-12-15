#ifndef REDIS_DATABASE_H
#define REDIS_DATABASE_H
#include<string>
#include<mutex>
#include<unordered_map>
#include<vector>
#include "LFUPolicy.h"
#include<chrono>
#include<memory>
#include"LRUPolicy.h"
#include"ApproxLRUPolicy.h"
#include<deque>
#include"ApproxLFUPolicy.h"
#include"WTinyLFUPolicy.h"
class RedisDatabase{
public: 
    //Get singeton instance of RedisDatabase
    static RedisDatabase& getInstance() ;
    // persistance : Dump / load the database from the file 
    //common commands ; 
    bool flushAll() ; 
    //key value
    void set(const std::string&key, const std::string&value) ;
    bool get(const std::string&key, std::string&value) ;
    std::vector<std::string> keys() ; 
    std::string type(const std::string&key) ;
    bool del(const std::string&key) ;
    bool expire(const std::string&key , int seconds) ; 
    void purgeExpired() ; 
    bool rename(const std::string& oldKey , const std::string& newKey) ; 
    
    // List Opreations
    std::vector<std::string> lget(const std::string& key);
    ssize_t llen(const std::string& key);
    void lpush(const std::string& key, const std::string& value);
    void rpush(const std::string& key, const std::string& value);
    bool lpop(const std::string& key, std::string& value);
    bool rpop(const std::string& key, std::string& value);
    int lrem(const std::string& key, int count, const std::string& value);
    bool lindex(const std::string& key, int index, std::string& value);
    bool lset(const std::string& key, int index, const std::string& value);

    //Hash Operations 
    bool hset(const std::string& key, const std::string& field, const std::string& value);
    bool hget(const std::string& key, const std::string& field, std::string& value);
    bool hexists(const std::string& key, const std::string& field);
    bool hdel(const std::string& key, const std::string& field);
    std::unordered_map<std::string, std::string> hgetall(const std::string& key);
    std::vector<std::string> hkeys(const std::string& key);
    std::vector<std::string> hvals(const std::string& key);
    ssize_t hlen(const std::string& key);
    bool hmset(const std::string& key, const std::vector<std::pair<std::string, std::string>>& fieldValues);

    void setMaxMemory(size_t bytes) ;   
    bool dump(const std::string& filename) ;
    bool load(const std::string& filename) ;
private: 
    RedisDatabase() = default ;
    ~RedisDatabase() = default ;
    RedisDatabase& operator=(const RedisDatabase&) = delete ;
    std::mutex db_mutex ; // Mutex for thread safety
    std::unordered_map<std::string,std::string> kv_store ;
    std::unordered_map<std::string,std::vector<std::string>> list_store ;
    std::unordered_map<std::string,std::unordered_map<std::string,std::string>> hash_store ;

    std::unordered_map<std::string,std::chrono::steady_clock::time_point>expiry_map ; 

    size_t max_memory = 0 ; 
    size_t used_memory = 0 ; 
    // std::unique_ptr<EvictionPolicy>policy = std::make_unique<LRUPolicy>() ;  checks for LRU
    // std::unique_ptr<EvictionPolicy>policy = std::make_unique<ApproxLRUPolicy>() ; // checks for ApproxLRU
    // std::unique_ptr<EvictionPolicy> policy = std::make_unique<LFUPolicy>();
    // std::unique_ptr<EvictionPolicy> policy = std::make_unique<ApproxLFUPolicy>(100);    
    // std::unique_ptr<EvictionPolicy> policy = std::make_unique<ApproxLFUPolicy>();  
    std::unique_ptr<EvictionPolicy> policy = std::make_unique<WTinyLFUPolicy>();
    static size_t entrySize(const std::string& k ,const std::string &v) {
        return k.size() + v.size() ; 
    }

    bool removeKv(const std:: string&key)  ; 
    void evictIfNeeded() ;
};

#endif 