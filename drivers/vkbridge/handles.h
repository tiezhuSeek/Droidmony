// Compact table for one Vulkan worker. Tokens are local to the worker.
// A freed slot may be reused immediately but a previously returned token
// never names a new object. The caller owns the lock for every operation.
#pragma once
#include <stdint.h>
#include <vector>

template<class T, uint32_t MaxGeneration = UINT32_MAX> class HandleTable {
    static_assert(MaxGeneration > 0);
    static constexpr uint32_t busy = UINT32_MAX;
    struct Slot {
        T value{};
        uint32_t generation = 0, next = 0;
        uint64_t token(uint32_t index) const {
            return (uint64_t(generation) << 32) | index;
        }
    };
    std::vector<Slot> slots;
    uint32_t freeHead = 0;
    void release(uint32_t index) {
        auto& s = slots[index - 1];
        s.value = {};
        if (s.generation < MaxGeneration) {
            s.next = freeHead;
            freeHead = index;
        } else s.next = 0;
    }
public:
    uint64_t add(T item) {
        uint32_t index = freeHead;
        if (!index) {
            if (slots.size() >= busy - 1) return 0;
            slots.emplace_back();
            index = static_cast<uint32_t>(slots.size());
        } else freeHead = slots[index - 1].next;
        auto& s = slots[index - 1];
        ++s.generation;
        s.value = item;
        s.next = busy;
        return s.token(index);
    }
    const T* get(uint64_t token) const {
        uint32_t index = static_cast<uint32_t>(token);
        if (!index || index > slots.size()) return nullptr;
        const auto& s = slots[index - 1];
        return s.next == busy && s.generation == uint32_t(token >> 32) ? &s.value : nullptr;
    }
    bool erase(uint64_t token) {
        if (!get(token)) return false;
        release(static_cast<uint32_t>(token));
        return true;
    }
    template<class Match> uint64_t find(Match predicate) const {
        for (uint32_t i = 0; i < slots.size(); i++) {
            const auto& s = slots[i];
            if (s.next == busy && predicate(s.value)) return s.token(i + 1);
        }
        return 0;
    }
    template<class Match> void drop(Match predicate) {
        for (uint32_t i = 0; i < slots.size(); i++) {
            const auto& s = slots[i];
            if (s.next == busy && predicate(s.value)) release(i + 1);
        }
    }
};
