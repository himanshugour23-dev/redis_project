#ifndef REDIS_COMMAND_HANDLER_H ; 
#define REDIS_COMMAND_HANDLER_H ; 
# include<string>

class RedisCommandHandler{
public: 
    RedisCommandHandler() ; 
    // process command for client and return RESP-formatted Response 
    std:: string processCommand(const std::string& commandLine) ; 

};

#endif  