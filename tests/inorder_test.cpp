// Speed-ups that must not change anything (src/common/inorder.h), checked against the old code:
//  - particles: one compaction pass vs erasing dead ones from a deque one by one (same survivors,
//    same order, same random draws, frame after frame with new particles added in between);
//  - solid render queues: vector + std::stable_sort vs std::list::sort with the old comparator
//    (same draw order, many nodes sharing separately allocated textures, null textures);
//  - transparent queue: same check for distances with ties, +-0 and +-inf; NaN distances go last in
//    queue order (checked against an order built independently, the old comparator had no defined
//    order for them).
// No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/inorder_test.cpp -o inorder_test
#include "common/inorder.h"

#include <cstdio>
#include <cstdint>
#include <deque>
#include <list>
#include <vector>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

// small deterministic generator for the test inputs
static uint32_t g_seed = 12345;
static uint32_t Next() { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }

// stands in for the particle random table: the draw order is part of the result
struct Table { uint32_t idx = 0; float Rand() { return float((idx++ * 2654435761u) % 1000u) / 1000.0f; } };

struct Frak { int gen; int age; int life; float pos; uint32_t id; };

static bool Step(Frak &f, int delta, Table &t)
{
    if ( f.gen == 0 ) // no generator
        return false;
    f.age += delta;
    if ( f.age >= f.life )
        return false;
    f.pos += float(delta) * 0.001f + t.Rand();
    return true;
}

static bool SameFraks(const std::deque<Frak> &a, const std::vector<Frak> &b)
{
    if ( a.size() != b.size() )
        return false;
    for (size_t i = 0; i < a.size(); i++)
        if ( a[i].id != b[i].id || a[i].age != b[i].age || a[i].pos != b[i].pos )
            return false;
    return true;
}

static void TestParticles()
{
    std::deque<Frak> oldList;
    std::vector<Frak> newList;
    Table tOld, tNew;
    uint32_t nextId = 1;
    bool same = true, drawsSame = true;
    size_t peak = 0;

    for (int frame = 0; frame < 3000 && same; frame++)
    {
        // a burst now and then, as in a battle; some without a generator
        const int adds = (frame % 97 == 0) ? 800 : int(Next() % 40);
        for (int i = 0; i < adds; i++)
        {
            Frak f{ (Next() % 50) ? 1 : 0, 0, int(100 + Next() % 4000), 0.0f, nextId++ };
            oldList.push_back(f);
            newList.push_back(f);
        }
        const int delta = 10 + int(Next() % 40);

        // the old loop (nparticle.cpp before)
        for (auto it = oldList.begin(); it != oldList.end(); )
        {
            if ( !Step(*it, delta, tOld) )
                it = oldList.erase(it);
            else
                ++it;
        }
        Common::UpdateCompact(newList, [&](Frak &f) { return Step(f, delta, tNew); });

        same = SameFraks(oldList, newList);
        drawsSame = drawsSame && tOld.idx == tNew.idx;
        peak = std::max(peak, newList.size());
    }
    Check(same, "particles: same survivors in the same order with the same state every frame");
    Check(drawsSame, "particles: same number of random draws every frame");
    Check(peak > 1000, "particles: the run reached a battle-sized list");

    std::vector<Frak> empty;
    Common::UpdateCompact(empty, [](Frak &) { return true; });
    Check(empty.empty(), "particles: empty list stays empty");
    std::vector<Frak> allDead(5, Frak{1, 0, 1, 0.0f, 0});
    Common::UpdateCompact(allDead, [](Frak &) { return false; });
    Check(allDead.empty(), "particles: all dead -> empty");
}

struct MeshT {};
struct Node { MeshT *Mesh; const void *Tex; int id; float Distance; };

// the comparator before the change (gfx.cpp TRenderNode::CompareSolid)
static bool OldCompareSolid(Node *a, Node *b)
{
    if ( !a->Mesh )
        return true;
    if ( !b->Mesh )
        return false;
    return a->Tex < b->Tex;
}

static void TestRenderQueues()
{
    static MeshT meshes[4];
    // textures as the game has them: separate allocations
    std::vector<std::unique_ptr<int>> texStore;
    for (int i = 0; i < 24; i++)
        texStore.emplace_back(new int(i));
    bool same = true;

    for (int round = 0; round < 300 && same; round++)
    {
        std::vector<Node> nodes(1 + Next() % 2500);
        for (size_t i = 0; i < nodes.size(); i++)
            nodes[i] = Node{ &meshes[Next() % 4], (Next() % 9) ? texStore[Next() % 24].get() : nullptr, int(i), 0.0f };

        std::list<Node *> oldQueue;
        std::vector<Node *> newQueue;
        for (Node &n : nodes)
        {
            oldQueue.push_back(&n);
            newQueue.push_back(&n);
        }
        oldQueue.sort(OldCompareSolid);
        std::stable_sort(newQueue.begin(), newQueue.end(), Common::TexOrderLess<Node>);

        same = std::equal(oldQueue.begin(), oldQueue.end(), newQueue.begin());
    }
    Check(same, "render queues: stable_sort draws in the same order as the old list sort");

    Node a{ nullptr, nullptr, 0, 0.0f }, b{ nullptr, nullptr, 1, 0.0f }, c{ &meshes[0], nullptr, 2, 0.0f };
    Check(!Common::TexOrderLess(&a, &a), "render queues: comparator is irreflexive without a mesh");
    Check(!Common::TexOrderLess(&a, &b) && !Common::TexOrderLess(&b, &a), "render queues: two mesh-less nodes are equal");
    Check(Common::TexOrderLess(&a, &c) && !Common::TexOrderLess(&c, &a), "render queues: mesh-less nodes first");
}

// the transparent comparator before the change (gfx.cpp TRenderNode::CompareTransparent)
static bool OldCompareTransparent(Node *a, Node *b)
{
    return a->Distance > b->Distance;
}

static std::vector<int> Ids(const std::vector<Node *> &q)
{
    std::vector<int> r;
    for (Node *n : q)
        r.push_back(n->id);
    return r;
}

// expected order with NaNs, built without the new comparator: numbers far to near
// (stable), then the NaNs in queue order
static std::vector<int> ExpectedWithNan(std::vector<Node> &nodes)
{
    std::vector<Node *> nums, nans;
    for (Node &n : nodes)
        (std::isnan(n.Distance) ? nans : nums).push_back(&n);
    std::list<Node *> l(nums.begin(), nums.end());
    l.sort(OldCompareTransparent); // valid here: no NaN in it
    std::vector<Node *> out(l.begin(), l.end());
    out.insert(out.end(), nans.begin(), nans.end());
    return Ids(out);
}

static std::vector<int> NewSort(std::vector<Node> &nodes)
{
    std::vector<Node *> q;
    for (Node &n : nodes)
        q.push_back(&n);
    std::stable_sort(q.begin(), q.end(), Common::DistanceOrderGreater<Node>);
    return Ids(q);
}

static void TestTransparentQueue()
{
    static MeshT mesh;
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float specials[] = { 0.0f, -0.0f, inf, -inf, 1.0f, 1.0f, 2.5f, 1e30f, -1e30f, 1e-30f };

    // numbers only (ties, +-0, +-inf): exactly the old list sort
    bool same = true;
    for (int round = 0; round < 300 && same; round++)
    {
        std::vector<Node> nodes(1 + Next() % 1500);
        for (size_t i = 0; i < nodes.size(); i++)
        {
            float d = (Next() % 4 == 0) ? specials[Next() % 10] : float(Next() % 300) * 0.5f; // many ties
            nodes[i] = Node{ &mesh, nullptr, int(i), d };
        }
        std::list<Node *> oldQueue;
        for (Node &n : nodes)
            oldQueue.push_back(&n);
        oldQueue.sort(OldCompareTransparent);
        same = Ids(std::vector<Node *>(oldQueue.begin(), oldQueue.end())) == NewSort(nodes);
    }
    Check(same, "transparent: numbers (ties, +-0, +-inf) draw in the same order as the old list sort");

    // with NaNs: numbers far to near, then NaNs in queue order
    std::vector<Node> four = { {&mesh, nullptr, 0, 1.0f}, {&mesh, nullptr, 1, nan}, {&mesh, nullptr, 2, 2.0f}, {&mesh, nullptr, 3, 3.0f} };
    Check(NewSort(four) == std::vector<int>({3, 2, 0, 1}), "transparent: [1, NaN, 2, 3] -> [3, 2, 1, NaN]");

    bool nanOk = true;
    for (int round = 0; round < 300 && nanOk; round++)
    {
        std::vector<Node> nodes(1 + Next() % 1500);
        for (size_t i = 0; i < nodes.size(); i++)
        {
            const uint32_t k = Next() % 10;
            float d = (k == 0) ? nan : (k == 1) ? specials[Next() % 10] : float(Next() % 300) * 0.5f;
            nodes[i] = Node{ &mesh, nullptr, int(i), d };
        }
        nanOk = ExpectedWithNan(nodes) == NewSort(nodes);
    }
    Check(nanOk, "transparent: NaN distances go last in queue order, the rest as before");

    Node n1{ &mesh, nullptr, 0, nan }, n2{ &mesh, nullptr, 1, nan }, z{ &mesh, nullptr, 2, 0.0f }, mz{ &mesh, nullptr, 3, -0.0f };
    Check(!Common::DistanceOrderGreater(&n1, &n1) && !Common::DistanceOrderGreater(&n1, &n2), "transparent: NaN vs NaN is equal");
    Check(Common::DistanceOrderGreater(&z, &n1) && !Common::DistanceOrderGreater(&n1, &z), "transparent: a number comes before NaN");
    Check(!Common::DistanceOrderGreater(&z, &mz) && !Common::DistanceOrderGreater(&mz, &z), "transparent: +0 and -0 are equal (stable)");
}

int main()
{
    TestParticles();
    TestRenderQueues();
    TestTransparentQueue();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
