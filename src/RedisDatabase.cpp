#include "../include/RedisDatabase.h"

RedisDatabase& RedisDatabase::getInstance(){
    static RedisDatabase instance ; 
    return instance ; 
}

bool RedisDatabase::dump(const std::string& filename){
    // Implement the logic to dump the database to a file
    // For demonstration, we'll just print a message
    return true; // Return true if successful
}

bool RedisDatabase::load(const std::string& filename){
    // Implement the logic to load the database from a file
    // For demonstration, we'll just print a message
    return true; // Return true if successful
}