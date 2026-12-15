#include<iostream> 
#include<string> 
#include "../include/RedisDatabase.h"
#include"../include/RedisServer.h"
#include <chrono>
#include<thread>
int main(int argc , char* argv[]){
        int port = 6379 ; 
        if(argc>=2){
            port = std::stoi(argv[1]) ; 
        }

        size_t maxMemory = 0 ;                       // 0 = unlimited
        if(argc>=3){
            maxMemory = std::stoull(argv[2]) ;       // bytes
        }

        std::string policyName = "wtinylfu" ;
        if(argc>=4){
            policyName = argv[3] ; 
        }

        if(!RedisDatabase::getInstance().setPolicy(policyName)){
            std::cerr<<"Invalid Policy Name : "<<policyName<<"\n" ; 
            std::cerr<<"Valid Policy Names : lru | approx-lru | lfu | approx-lfu | wtinylfu\n" ; 
            return 1 ; 
        }

        if(RedisDatabase::getInstance().load("dump.my_rdb"))
            std::cout<<"Database Loaded from dump.my_rdb\n" ; 
        else std::cout<<"No dump found or load failed : starting with fresh Database\n" ; 

        RedisDatabase::getInstance().setMaxMemory(maxMemory) ;
        std::cout<<"maxMemory = "<<maxMemory<<" bytes, policy = " << policyName << "\n" ;

        RedisServer server(port) ; 
        // Background Persistance : dum pthe DB every 300 sec
        // multiTasking within process using the thread 
        std::thread persistanceThread([&]{
              while(true){
                  std::this_thread::sleep_for(std::chrono::seconds(300)) ; 
                  if(!RedisDatabase::getInstance().dump("dump.my_rdb"))
                      std::cerr<<"Error Dumping Database\n" ; 
                  else
                      std::cout<<"Dumped Database to dump.my_rdb\n" ;
              }
        });
        persistanceThread.detach() ; 
        server.run()  ;
        return 0 ; 
}