#include "coop_awards.h"

#include <algorithm>
#include <functional>

namespace CoopAwards
{
namespace
{
bool IsPlayer(const CoopReport::Row &w)
{
    return w.slot != KillCredit::kNoSlot && w.participant != 0;
}

uint32_t StationKills(const CoopReport::Row &w)
{
    uint32_t n = 0;
    for ( const CoopReport::TypeCount &t : w.types )
        if ( IsStationType(t.type) )
            n += t.count;
    return n;
}

// kinds of victim; the report's catch-all bucket for types past its limit is not a kind of its own
uint32_t Kinds(const CoopReport::Row &w)
{
    uint32_t n = 0;
    for ( const CoopReport::TypeCount &t : w.types )
        if ( t.count > 0 && t.type != CoopReport::kOtherTypes )
            n++;
    return n;
}

struct Pick
{
    const CoopReport::Report &r;
    std::vector<bool> used;
    std::vector<Award> out;
    int cap;

    // the unused player with the highest metric (> 0), ties to the lower seat, then the lower participant; -1 none
    int Best(const std::function<uint32_t(const CoopReport::Row &)> &metric) const
    {
        int best = -1;
        uint32_t bestV = 0;
        for ( size_t i = 0; i < r.rows.size(); i++ )
        {
            const CoopReport::Row &w = r.rows[i];
            if ( used[i] || !IsPlayer(w) )
                continue;
            const uint32_t v = metric(w);
            if ( v == 0 )
                continue;
            if ( best < 0 || v > bestV ||
                 (v == bestV && (w.slot < r.rows[best].slot ||
                                 (w.slot == r.rows[best].slot && w.participant < r.rows[best].participant))) )
            {
                best = (int)i;
                bestV = v;
            }
        }
        return best;
    }

    bool Full() const { return (int)out.size() >= cap; }

    void Give(uint8_t title, int row, uint32_t value)
    {
        if ( Full() || row < 0 )
            return;
        Award a;
        a.title = title;
        a.row[0] = row;
        a.value = value;
        used[row] = true;
        out.push_back(a);
    }
};
}

std::vector<Award> Choose(const CoopReport::Report &r)
{
    int players = 0;
    bool fought = false;
    uint32_t kills = 0;
    bool anyLoss = false;
    for ( const CoopReport::Row &w : r.rows )
    {
        if ( !IsPlayer(w) )
            continue;
        players++;
        kills += w.kills;
        anyLoss = anyLoss || w.losses > 0;
        fought = fought || w.kills > 0 || w.losses > 0;
    }
    if ( !fought )
        return std::vector<Award>();
    Pick p{r, std::vector<bool>(r.rows.size(), false), std::vector<Award>(), std::min(kMaxAwards, players)};

    // the top of the kill count; the same count twice at the top is shared
    const int top = p.Best([](const CoopReport::Row &w) { return w.kills; });
    if ( top >= 0 )
    {
        p.used[top] = true;
        const int second = p.Best([](const CoopReport::Row &w) { return w.kills; });
        p.used[top] = false;
        if ( second >= 0 && r.rows[second].kills == r.rows[top].kills && r.rows[top].kills >= 2 && p.cap >= 2 )
        {
            Award a;
            a.title = T_NECK_AND_NECK;
            a.row[0] = top;
            a.row[1] = second;
            a.value = r.rows[top].kills;
            p.used[top] = p.used[second] = true;
            p.out.push_back(a);
        }
        else
            p.Give(T_TOP_GUN, top, r.rows[top].kills);
    }
    // the crew's title names nobody: it takes a place but no player
    if ( !anyLoss && kills > 0 && players >= 2 && !p.Full() )
    {
        Award a;
        a.title = T_CLEAN_MISSION;
        p.out.push_back(a);
    }
    {
        const int i = p.Best(StationKills);
        p.Give(T_STATION_BREAKER, i, i >= 0 ? StationKills(r.rows[i]) : 0);
    }
    {
        const int i = p.Best([](const CoopReport::Row &w) { return w.losses == 0 ? w.kills : 0u; });
        p.Give(T_IRON_HULL, i, i >= 0 ? r.rows[i].kills : 0);
    }
    {
        // kills per loss compared exactly (64-bit cross products), so 5:2 beats 4:2; ties as everywhere else
        int i = -1;
        for ( size_t j = 0; j < r.rows.size(); j++ )
        {
            const CoopReport::Row &w = r.rows[j];
            if ( p.used[j] || !IsPlayer(w) || w.losses == 0 || (uint64_t)w.kills < 2 * (uint64_t)w.losses )
                continue;
            if ( i < 0 )
            {
                i = (int)j;
                continue;
            }
            const CoopReport::Row &b = r.rows[i];
            const uint64_t lhs = (uint64_t)w.kills * b.losses, rhs = (uint64_t)b.kills * w.losses;
            if ( lhs > rhs || (lhs == rhs && (w.slot < b.slot || (w.slot == b.slot && w.participant < b.participant))) )
                i = (int)j;
        }
        p.Give(T_SHARPSHOOTER, i, i >= 0 ? r.rows[i].kills / r.rows[i].losses : 0);
    }
    {
        const int i = p.Best([](const CoopReport::Row &w) { return w.kills; });
        p.Give(T_WINGMAN, i, i >= 0 ? r.rows[i].kills : 0);
    }
    {
        auto kinds = [](const CoopReport::Row &w) { return Kinds(w) >= 3 ? Kinds(w) : 0u; };
        const int i = p.Best(kinds);
        p.Give(T_ALL_ROUNDER, i, i >= 0 ? Kinds(r.rows[i]) : 0);
    }
    {
        const int i = p.Best([](const CoopReport::Row &w) { return w.losses >= 3 && w.kills >= 1 ? w.losses : 0u; });
        p.Give(T_SCRAP_COLLECTOR, i, i >= 0 ? r.rows[i].losses : 0);
    }
    return p.out;
}

Page PageAt(const std::vector<int> &lines, int room, uint32_t nowMs)
{
    Page out;
    if ( room <= 0 || lines.empty() )
        return out;
    // the pages' first awards
    std::vector<int> starts;
    int used = 0;
    for ( size_t i = 0; i < lines.size(); i++ )
    {
        const int h = std::max(1, lines[i]);
        if ( starts.empty() || used + h > room )
        {
            starts.push_back((int)i);
            used = 0;
        }
        used += h;
    }
    out.pages = (int)starts.size();
    out.page = out.pages > 1 ? (int)((nowMs / kPageMs) % (uint32_t)out.pages) : 0;
    out.first = starts[out.page];
    out.end = out.page + 1 < out.pages ? starts[out.page + 1] : (int)lines.size();
    return out;
}

const char *TitleKey(int title)
{
    static const char *const kKeys[T_COUNT] = {"top_gun",  "neck_and_neck", "clean_mission",  "station_breaker", "iron_hull",
                                               "sharpshooter", "wingman",   "all_rounder", "scrap_collector"};
    return title >= 0 && title < T_COUNT ? kKeys[title] : "";
}

std::string LogText(const Award &a, const CoopReport::Report &r)
{
    std::string s = TitleKey(a.title);
    for ( int k = 0; k < 2; k++ )
        if ( a.row[k] >= 0 && a.row[k] < (int)r.rows.size() )
            s += " seat " + std::to_string((int)r.rows[a.row[k]].slot) + " participant " + std::to_string(r.rows[a.row[k]].participant);
    s += " value " + std::to_string(a.value);
    return s;
}
}
