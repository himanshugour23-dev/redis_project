#ifndef LFU_POLICY_H
#define LFU_POLICY_H

#include "EvictionPolicy.h"
#include <unordered_map>
#include <string>
#include<cstdint>
#include<algorithm>

class LFUPolicy : public EvictionPolicy{
    private:
    struct Node{
        std::string key ;
        uint32_t cnt ; 
        Node* next ;
        Node* prev ;
        Node(const std::string & k) : key(k), cnt(1), next(nullptr), prev(nullptr) {}
    };

    struct DLL{
        int size ; 
        Node* head ;
        Node* tail ;

        DLL() : size(0) {
            head= new Node("") ;
            tail = new Node("") ;
            head->next = tail ;
            tail->prev = head ;
        }

        ~DLL(){
            delete head ;
            delete tail ;
        }

        void addNode(Node* node){
            node->next = head->next ; 
            node->prev = head ;
            head->next->prev = node ;
            head->next = node ;
            size++ ; 
        }

        void removeNode(Node* node){
            Node*prevNode = node->prev ;
            Node* nextNode = node->next ;
            prevNode->next = nextNode ;
            nextNode->prev = prevNode ;
            node->next = nullptr ;
            node->prev = nullptr ;
            size-- ;
        }
        
        Node* removeLRU() {
            if (size == 0) return nullptr;
            Node* node = tail->prev;
            removeNode(node);
            return node;
        }

    };

    uint32_t minFreq ; 
    std::unordered_map <std::string, Node*> keyNode ;
    std::unordered_map <uint32_t, DLL*> freqList ;

    DLL* getList(uint32_t f) {
        auto it = freqList.find(f);
        if (it != freqList.end()) return it->second;
        DLL* d = new DLL();
        freqList[f] = d;
        return d;
    }


    // Deleting Empty Ones 
    void dropIfEmpty(uint32_t f , DLL* d){
        if(d->size!=0){
            return ;
        }
        delete d ;
        freqList.erase(f) ;
    }


    void increaseFreq(Node* node) {
        uint32_t oldFreq = node->cnt;
        DLL* oldList = freqList[oldFreq];
        oldList->removeNode(node);
        bool emptied = (oldList->size == 0);
        dropIfEmpty(oldFreq, oldList);
        if (emptied && oldFreq == minFreq) minFreq = oldFreq + 1;
        node->cnt++;
        uint32_t newFreq = node->cnt;
        getList(newFreq)->addNode(node);
    }
public:
    LFUPolicy() : minFreq(0) {}
    LFUPolicy(const LFUPolicy&) = delete;
    LFUPolicy& operator=(const LFUPolicy&) = delete;
    ~LFUPolicy() { clear(); }

    void onInsert(const std::string& key) override {
        if (keyNode.count(key)) { onAccess(key); return; }   // already tracked: count as access
        Node* node = new Node(key);
        keyNode[key] = node;
        minFreq = 1;
        getList(1)->addNode(node);
    }

    void onAccess(const std::string& key) override {
        auto it = keyNode.find(key);
        if (it == keyNode.end()) return;
        increaseFreq(it->second);
    }

    void onRemove(const std::string& key) override {
        auto it = keyNode.find(key);
        if (it == keyNode.end()) return;
        Node* node = it->second;
        DLL* d = freqList[node->cnt];
        d->removeNode(node);
        dropIfEmpty(node->cnt, d);       // minFreq may now be stale; evict() handles it
        keyNode.erase(it);
        delete node;
    }

    bool evict(std::string& out) override {
        if (keyNode.empty()) return false;

        auto lst = freqList.find(minFreq);
        if (lst == freqList.end()) {     // minFreq went stale: recompute (few distinct frequencies)
            minFreq = freqList.begin()->first;
            for (const auto& kv : freqList) minFreq = std::min(minFreq, kv.first);
            lst = freqList.find(minFreq);
        }

        DLL* d = lst->second;
        Node* victim = d->removeLRU();
        out = victim->key;
        dropIfEmpty(minFreq, d);
        keyNode.erase(out);
        delete victim;
        return true;
    }

    void clear() override {
        for (auto& kv : keyNode) delete kv.second;
        keyNode.clear();
        for (auto& kv : freqList) delete kv.second;
        freqList.clear();
        minFreq = 0;
    }
};

#endif