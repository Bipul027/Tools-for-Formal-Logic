#pragma once
#include "count.h"

struct CacheEntry
{
    uint64_t h1 = 0;
    uint64_t h2 = 0;
    cpp_int count = 0;
    uint32_t cacheKey = 0;
};

#ifdef DEBUG
#include <unordered_set>

inline uint32_t compulsory_misses = 0;
inline uint32_t eviction_misses = 0;

struct Hash128
{
    uint64_t h1;
    uint64_t h2;
    bool operator==(const Hash128 &other) const = default;
};

struct Hasher128
{
    size_t operator()(const Hash128 &h) const noexcept
    {
        return static_cast<size_t>(h.h1 ^ h.h2);
    }
};

inline std::unordered_set<Hash128, Hasher128> seenComponents;
#endif

inline constexpr size_t CACHE_BLOCKS = 1ULL << 19;
inline constexpr size_t CACHE_MASK = CACHE_BLOCKS - 1;
inline std::vector<CacheEntry> compCache(CACHE_BLOCKS * 2);
inline uint32_t curKey = 0;
inline uint32_t cache_hits = 0;
inline uint32_t cache_misses = 0;

inline uint64_t combine64(size_t h)
{
    h += 0x9e3779b97f4a7c15ULL;
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
    return h ^ (h >> 31);
}

inline std::pair<uint64_t, uint64_t> hashComponent(const Component &comp)
{
    uint64_t h1 = combine64(comp.prop.size() ^ (comp.clause_indices.size() << 32));
    uint64_t h2 = combine64(comp.clause_indices.size() ^ (comp.prop.size() << 32) ^ 0xdeadbeefcafebabeULL);
    for (const int &v : comp.prop)
    {
        h1 = combine64(h1 ^ static_cast<uint64_t>(v));
        h2 = combine64(h2 + static_cast<uint64_t>(v) * 0x9e3779b97f4a7c15ULL);
    }
    h1 = combine64(h1 ^ 0x517cc1b727220a95ULL);
    h2 = combine64(h2 ^ 0x2545f4914f6cdd1dULL);
    for (const int &cid : comp.clause_indices)
    {
        h1 = combine64(h1 ^ static_cast<uint64_t>(cid));
        h2 = combine64(h2 + static_cast<uint64_t>(cid) * 0xbf58476d1ce4e5b9ULL);
    }
    return {h1, h2};
}