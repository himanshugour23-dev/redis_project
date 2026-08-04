#ifndef REDIS_DATABASE_H
#define REDIS_DATABASE_H
#include<string>
class RedisDatabase{
public: 
    //Get singeton instance of RedisDatabase
    static RedisDatabase& getInstance() ;
    // persistance : Dump / load the database from the file 
    bool dump(const std::string& filename) ;
    bool load(const std::string& filename) ;

private: 
    RedisDatabase() = default ;
    ~RedisDatabase() = default ;
    RedisDatabase& operator=(const RedisDatabase&) = delete ;
};

#endif 