#ifndef LRU_POLICY_H
#define LRU_POLICY_H
#include "EvictionPolicy.h"
#include <unordered_map>
#include <string>
class LRUPolicy : public EvictionPolicy{
private: 
    struct Node{
        std::string key ; 
        Node* next  ; 
        Node *prev ; 

        Node(const std::string & k) : key(k), next(nullptr), prev(nullptr) {}
    } ; 

    Node* head ; 
    Node* tail ; 
    std::unordered_map<std::string, Node*> mp ; 

    void addNode(Node* node){
        node->next = head->next ;
        node->prev = head ; 
        head->next ->prev = node ; 
        head->next = node ;
    }

    void removeNode(Node* node){
        Node* prevNode = node->prev ; 
        Node* nextNode = node->next ; 
        prevNode->next = nextNode ; 
        nextNode->prev = prevNode ; 
        node->next = nullptr ;
        node->prev = nullptr ;
    }
public:
    LRUPolicy(){
        head= new Node("") ; 
        tail = new Node("") ;
        head->next = tail ; 
        tail->prev = head; 
    }

    ~LRUPolicy(){
        clear() ; 
        delete head ; 
        delete tail ; 
    }

    void onInsert(const std::string& key)override{
        onRemove(key);
        Node* node = new Node(key) ; 
        addNode(node) ;
        mp[key] = node ; 
    }

    void onAccess(const std::string &key) override{
        auto it = mp.find(key) ; 
        if(it == mp.end()) return ;
        Node* node = it->second ; 
        removeNode(node)  ; 
        addNode(node) ; 
    }

    void onRemove(const std::string &key) override {
        auto it = mp.find(key) ; 
        if(it == mp.end()) return ; 
        Node* node = it->second ; 
        removeNode(node) ; 
        mp.erase(it) ; 
        delete node ; 
    }

    bool evict(std::string & key)override{
        if(head->next== tail) return false ; 

        Node* lru = tail->prev  ; 
        key = lru->key  ;
        removeNode(lru) ; 
        mp.erase(key) ; 
        delete lru ; 
        return true ; 
    }

    void clear() override {
        Node* current = head->next;

        while (current != tail) {
            Node* nextNode = current->next;
            delete current;
            current = nextNode;
        }

        head->next = tail;
        tail->prev = head;

        mp.clear();
    }
};

#endif