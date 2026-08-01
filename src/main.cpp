#include<iostream> 
#include<string> 
#include<../include/RedisServer.h>
#include <chrono>
#include<thread>
int main(int argc , char* argv[]){
        int port = 6379 ; 
        if(argc>=2){
            port = std::stoi(argv[1]) ; 
        }
        RedisServer server(port) ; 
        // Background Persistance : dum pthe DB every 300 sec
        // multiTasking within process using the thread 
        std::thread persistanceThread([&]{
              while(true){
                  std::this_thread::sleep_for(std::chrono::seconds(300)) ; 
              }
        });
        persistanceThread.detach() ; 
        server.run()  ;
        return 0 ; 
} 