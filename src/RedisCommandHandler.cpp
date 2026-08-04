#include "../include/RedisCommandHandler.h"
#include "../include/RedisDatabase.h"
#include<vector>
#include<sstream>
#include<algorithm>
#include <iostream>
//Redis serialization protocol (RESP) is the wire protocol that clients implement
//RESP parser 
//*2\r\n$4\r\n\PING\r\n$4\r\nTEST\r\n
//*2 -> array of 2 elements
//$4 -> bulk string of length 4

std::vector<std::string>parseResCommand(const std::string &input){
      std::vector<std::string>tokens ; 
      if(input.empty()){
          return tokens ; 
      }
      // Not find * fallback to splitting by whitespace
      if(input[0]!='*'){
          std::istringstream iss(input) ; 
          std::string token ; 
          while(iss>>token) tokens.push_back(token) ; 
          return tokens ; 
      }
      size_t pos = 0 ;
      // except * then for all 
      if(input[pos]!='*')return tokens ; 
      pos++  ;   // skipping * 
      // crlf = carriage return (\r) and line feed (\n)
      size_t crlf = input.find("\r\n",pos) ;
      // no valid crlf found, return empty tokens
      if(crlf==std::string::npos)return tokens ; 

      int  numElements = std::stoi(input.substr(pos,crlf-pos)) ; 
      pos = crlf+2 ; 

      for(int i=0 ; i < numElements ; i++){
        if(pos>=input.size() || input[pos]!='$') break ; 
        pos++ ; // skipping $
        crlf = input.find("\r\n",pos) ;
        if(crlf==std::string::npos) break ;
        int len =  std::stoi(input.substr(pos,crlf-pos)) ;
        pos = crlf+2 ;
        if(pos+len>input.size()) break ;

        std::string token = input.substr(pos,len) ;
        tokens.push_back(token) ;
        pos += len+2 ; // skipping token and crlf
    }
    return tokens ;
}

RedisCommandHandler::RedisCommandHandler() {
    // Constructor implementation (if needed)
}

std::string RedisCommandHandler::processCommand(const std::string& commandLine) {
    auto tokens = parseResCommand(commandLine) ;
    if(tokens.empty()) return "-Error: Empty command\r\n" ; 
    for(auto &t : tokens){
        std::cout<<t<<"\n" ; 
    }

    std::string cmd = tokens[0] ;
    std:: transform(cmd.begin(),cmd.end(),cmd.begin(),::toupper) ;
    std::ostringstream response ;

    RedisDatabase&db = RedisDatabase::getInstance() ;

    // connect command 
    if(cmd=="PING") response<<"+PONG\r\n" ; 
    else if(cmd=="ECHO"){
        // 
    }
    else{
        response<<"-Error: Unknown command '"<<cmd<<"'\r\n" ;
    }
    // check commands 
    return response.str() ;
}




