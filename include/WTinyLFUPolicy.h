#ifndef WTINYLFU_POLICY_H
#define WTINYLFU_POLICY_H

#include "EvictionPolicy.h"
#include "FrequencySketch.h"
#include <algorithm>
#include <string>
#include <unordered_map>

class WTinyLFUPolicy : public EvictionPolicy {
private:
    // Our Three Segments 
    enum Segment { 
        WINDOW_SEG, PROBATION_SEG, PROTECTED_SEG
    };

    struct Node {
        std::string key;
        Segment seg;
        Node* next;
        Node* prev;
        Node(const std::string& k) : key(k), seg(WINDOW_SEG), next(nullptr), prev(nullptr) {}
    };

    // same list as in LFUPolicy: sentinels head/tail, newest at the front, oldest at the back
    struct DLL {
        size_t size;
        Node* head;
        Node* tail;

        DLL() : size(0) {
            head = new Node("");
            tail = new Node("");
            head->next = tail;
            tail->prev = head;
        }
        DLL(const DLL&) = delete;
        DLL& operator=(const DLL&) = delete;
        ~DLL() { delete head; delete tail; }

        void addNode(Node* node) {
            node->next = head->next;
            node->prev = head;
            head->next->prev = node;
            head->next = node;
            size++;
        }

        void removeNode(Node* node) {
            node->prev->next = node->next;
            node->next->prev = node->prev;
            node->prev = nullptr;
            node->next = nullptr;
            size--;
        }

        // oldest node, left in the list (nullptr if empty)
        Node* getLRU() {
            if (size == 0) return nullptr;
            return tail->prev;
        }
    };

    TinyLFU filter;                                 // how often was each key seen
    DLL window;                                     // new keys (about 1% of all keys)
    DLL probation;                                  // main area: keys that have not proven themselves
    DLL protectedList;                              // main area: keys that were hit again (about 80% of main)
    std::unordered_map<std::string, Node*> keyNode; // owns every Node
    Node* candidate;                                // key that just left the window (valid until the next evict)

    // sizes, derived from how many keys are tracked 
    size_t windowLimit() const {
        return std::max<size_t>(1, keyNode.size() / 100);
    }
    size_t protectedLimit() const {
        size_t mainSize = keyNode.size() - window.size;
        return std::max<size_t>(1, mainSize * 80 / 100);
    }

    // ---------- list helpers ----------
    DLL& listOf(Segment seg) {
        if (seg == WINDOW_SEG) return window;
        if (seg == PROBATION_SEG) return probation;
        return protectedList;
    }

    void moveToFront(Node* node) {
        DLL& list = listOf(node->seg);
        list.removeNode(node);
        list.addNode(node);
    }

    void moveTo(Node* node, Segment seg) {
        listOf(node->seg).removeNode(node);
        node->seg = seg;
        listOf(seg).addNode(node);
    }

    // take a node out of everything and free it
    void dropNode(Node* node) {
        if (candidate == node) candidate = nullptr;
        listOf(node->seg).removeNode(node);
        std::string key = node->key;
        keyNode.erase(key);
        delete node;
    }

public:
    // expectedEntries sizes the frequency filter (about 2.3 MB at the default)
    explicit WTinyLFUPolicy(size_t expectedEntries = 100000)
        : filter(expectedEntries), candidate(nullptr) {}
    WTinyLFUPolicy(const WTinyLFUPolicy&) = delete;
    WTinyLFUPolicy& operator=(const WTinyLFUPolicy&) = delete;
    ~WTinyLFUPolicy() { clear(); }

    void onInsert(const std::string& key) override {
        if (keyNode.count(key)) { onAccess(key); return; }

        candidate = nullptr;
        filter.record(key);

        Node* node = new Node(key);
        keyNode[key] = node;
        window.addNode(node);

        // window too big: its oldest key moves to probation and becomes the candidate
        while (window.size > windowLimit()) {
            Node* oldest = window.getLRU();
            moveTo(oldest, PROBATION_SEG);
            candidate = oldest;
        }
    }

    void onAccess(const std::string& key) override {
        auto it = keyNode.find(key);
        if (it == keyNode.end()) return;

        candidate = nullptr;
        filter.record(key);
        Node* node = it->second;

        if (node->seg == PROBATION_SEG) {
            moveTo(node, PROTECTED_SEG);                       // proved itself: promote
            if (protectedList.size > protectedLimit()) {       // protected is full:
                moveTo(protectedList.getLRU(), PROBATION_SEG); // its oldest key goes back to probation
            }
        } else {
            moveToFront(node);                                 // window or protected: just refresh
        }
    }

    void onRemove(const std::string& key) override {
        auto it = keyNode.find(key);
        if (it == keyNode.end()) return;
        dropNode(it->second);
    }

    bool evict(std::string& out) override {
        if (keyNode.empty()) return false;

        Node* victim = nullptr;

        if (candidate != nullptr && candidate->seg == PROBATION_SEG) {
            // the candidate fights the oldest key of the main area
            Node* rival = probation.getLRU();
            if (rival == candidate) rival = protectedList.getLRU();   // candidate is alone in probation

            if (rival == nullptr) {
                victim = candidate;
            } else if (filter.frequency(candidate->key) > filter.frequency(rival->key)) {
                victim = rival;           // candidate is more popular: it stays
            } else {
                victim = candidate;       // tie or less popular: the candidate loses
            }
        } else {
            // no fight: evict the oldest key of the main area
            victim = probation.getLRU();
            if (victim == nullptr) victim = protectedList.getLRU();
            if (victim == nullptr) victim = window.getLRU();
        }

        candidate = nullptr;
        out = victim->key;
        dropNode(victim);
        return true;
    }

    void clear() override {
        for (auto& kv : keyNode) {
            Node* node = kv.second;
            listOf(node->seg).removeNode(node);
            delete node;
        }
        keyNode.clear();
        candidate = nullptr;
        filter.clear();
    }
};

#endif