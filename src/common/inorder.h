#ifndef COMMON_INORDER_H_INCLUDED
#define COMMON_INORDER_H_INCLUDED

#include <cmath>
#include <cstddef>
#include <functional>
#include <utility>

namespace Common
{

// Update every element of a vector in order and drop the ones the step rejects,
// in one pass. step(elem) may change the element and returns false to drop it.
// Survivors keep their order and step runs once per element, in the same order as
// an erase-as-you-go loop, but nothing is erased from the middle one by one
// (quadratic when many elements go at once). tests/inorder_test.cpp checks it
// against that loop on a deque.
// Approach from DroidUA by eightiesjapan (GPL-2).
template <typename Vec, typename Step>
void UpdateCompact(Vec &v, Step step)
{
    size_t out = 0;
    const size_t total = v.size();
    for (size_t i = 0; i < total; ++i)
    {
        if ( !step(v[i]) )
            continue;
        if (out != i)
            v[out] = std::move(v[i]);
        ++out;
    }
    v.erase(v.begin() + out, v.end());
}

// Texture grouping for the solid render queues: nodes without a mesh first, then by
// texture. A strict weak ordering (std::stable_sort needs one); for nodes that all
// have a mesh it orders exactly like the old list comparator. std::less gives the
// texture pointers a total order even when they come from separate allocations
// (the same order as the built-in < on the flat address spaces we build for).
template <typename Node>
bool TexOrderLess(const Node *a, const Node *b)
{
    if ( !a->Mesh || !b->Mesh )
        return a->Mesh == nullptr && b->Mesh != nullptr;
    return std::less<const void *>()(a->Tex, b->Tex);
}

// Back-to-front order for the transparent queue (desktop and both VR eyes): far
// first, equal distances keep their queue order (stable sort). A distance that is
// not a number (a broken custom emitter can make one) goes last, in queue order:
// a raw "a > b" is not a strict weak ordering with NaN, and the sort result would
// then depend on the sort algorithm. For numbers (including +-0 and +-inf) this is
// exactly the old a > b.
template <typename Node>
bool DistanceOrderGreater(const Node *a, const Node *b)
{
    const bool aNan = std::isnan(a->Distance), bNan = std::isnan(b->Distance);
    if ( aNan || bNan )
        return !aNan && bNan;
    return a->Distance > b->Distance;
}

}

#endif
