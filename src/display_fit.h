#ifndef DISPLAY_FIT_H_INCLUDED
#define DISPLAY_FIT_H_INCLUDED

// Start at a sensible resolution, and keep the in-mission message lines clear of the
// HUD windows. Header only, no game or SDL headers (tests/display_layout_test.cpp).
//
// Resolution at profile load (UserData::FitResolutionAfterLoad), decided from the profile being opened:
//   - a new player's first start (UA_FIRST_SETUP=1 and no saved graphics settings: the condition of the
//     first-start look choice): the package profile(s) still at 640x480 full screen and never answered get the
//     screen's own size, no question (FIT_APPLY);
//   - a brand-new profile (no completed level, no player statistics or play time, no mission / restart save)
//     whose saved size is the 1998
//     default 640x480, full screen: the screen's own size (desktop, window units) at once (FIT_APPLY);
//   - a profile with progress, saved size 640x480, full screen, never asked: the title screen asks
//     once (FIT_ASK) [USE WxH] [KEEP 640 x 480]; either answer is stored per profile
//     (SAVE/<profile>/resfit.txt, which 0.8.5's profile writer cannot drop, and ";#!resfit = 1");
//   - anything else (another saved size, even one this display does not offer; a window; already
//     asked; a desktop no larger than 640x480; VR; test harnesses): left alone (FIT_NONE).

#include "display_layout.h"

#include <cstdint>
#include <cstdlib>
#include <vector>

namespace DisplayFit
{
enum Action { FIT_NONE = 0, FIT_APPLY = 1, FIT_ASK = 2 };

struct Profile
{
    DisplayLayout::Size saved;  // the size the profile says (exact line, else legacy line, else videomode); 0x0 = none
    bool windowed = false;
    bool hasProgress = false;   // a completed level or non-zero player statistics
    bool asked = false;         // answered before (side file or ";#!resfit"), or a size chosen in Options
    bool firstSetup = false;    // a new player's first start: UA_FIRST_SETUP=1 and no saved graphics settings (the
                                // same condition as the first-start look choice, GfxSettings::NewPlayerStart)
};

// desk = the screen's own size in window units; offered = desk is in the mode list;
// allowed = not a harness / VR session.
inline Action Decide(const Profile &p, DisplayLayout::Size desk, bool offered, bool allowed)
{
    if ( !allowed || !offered || desk.w <= 0 || desk.h <= 0 )
        return FIT_NONE;
    const DisplayLayout::Size classic(DisplayLayout::kMinW, DisplayLayout::kMinH);
    const DisplayLayout::Size saved = (p.saved.w > 0 && p.saved.h > 0) ? p.saved : classic;
    // a recorded answer (KEEP included) is never overridden by anything
    if ( saved != classic || p.windowed || p.asked )
        return FIT_NONE;
    if ( desk.w <= DisplayLayout::kMinW && desk.h <= DisplayLayout::kMinH )
        return FIT_NONE;
    // a new player: the downloaded package's profiles come with progress, but the new player's first start gives
    // them the screen's size without a question (before the first-start benchmark, which measures it)
    if ( p.firstSetup )
        return FIT_APPLY;
    return p.hasProgress ? FIT_ASK : FIT_APPLY;
}

inline bool Overlaps(const DisplayLayout::Box &a, const DisplayLayout::Box &b)
{
    return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 && a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

inline bool Inside(const DisplayLayout::Box &b, const DisplayLayout::Box &area)
{
    return b.x >= area.x && b.y >= area.y && b.x + b.w <= area.x + area.w && b.y + b.h <= area.y + area.h;
}

// A box drawn over the playfield (the F10 hint, the in-mission message lines; their real measured size) that
// must not cover an open HUD window (Map, Squadron, Messages). Tries its own place, then beside / below each
// window, then the bottom and the right of the area, nearest to its own place first; *out = the first spot inside
// area that crosses no window. False = no clear spot (the caller skips or keeps the 1998 place).
inline bool PlaceBox(DisplayLayout::Box want, DisplayLayout::Box area, const DisplayLayout::Box *wins, int n, int gap,
                     DisplayLayout::Box *out)
{
    // each candidate is judged as it is made (the same candidates in the same order as a list of them would give; no
    // allocation, so a box placed every frame costs nothing on the heap)
    bool found = false;
    long long best = 0;
    auto add = [&](int x, int y) {
        const DisplayLayout::Box b(x, y, want.w, want.h);
        if ( !Inside(b, area) )
            return;
        for (int i = 0; i < n; i++)
            if ( Overlaps(b, wins[i]) )
                return;
        const long long d = (long long)std::abs(b.x - want.x) + std::abs(b.y - want.y);
        if ( !found || d < best )
        {
            *out = b;
            best = d;
            found = true;
        }
    };
    add(want.x, want.y);
    for (int i = 0; i < n; i++)
    {
        const DisplayLayout::Box &w = wins[i];
        add(w.x + w.w + gap, want.y);              // beside
        add(want.x, w.y + w.h + gap);              // below
        add(area.x + gap, w.y + w.h + gap);
        add(w.x + w.w + gap, w.y);
        add(w.x - want.w - gap, want.y);           // left of it
    }
    add(want.x, area.y + area.h - want.h - gap);   // bottom of the area
    add(area.x + gap, area.y + area.h - want.h - gap);
    add(area.x + area.w - want.w - gap, want.y);   // right edge
    add(area.x + area.w - want.w - gap, area.y + area.h - want.h - gap);
    return found;
}

// The saving-failed notice on the playfield (yw_DrawSaveNotice draws it, the F10 card keeps clear of it): from two
// text rows below the top border, rows lines of the notice font's height (two, three with the quit-again line), the
// whole width. rows 0 = no notice (an empty box).
inline DisplayLayout::Box NoticeBox(int top, int fontH, int rowH, int rows, int width)
{
    if ( rows <= 0 || width <= 0 )
        return DisplayLayout::Box();
    return DisplayLayout::Box(0, top + 2 * fontH, width, rows * (rowH > 0 ? rowH : (fontH > 0 ? fontH : 1)));
}

// PlaceBox for a box that must also stay clear of the notice: while it is up no spot above its last row (plus gap)
// counts, so the usable area starts below it and the box's own place moves down to there; then the windows as in
// PlaceBox. With no notice and no window the box keeps its place unchecked, as before. False = no clear spot
// (the caller skips the box this frame).
inline bool PlaceClearOfNotice(DisplayLayout::Box want, DisplayLayout::Box area, const DisplayLayout::Box &notice,
                               const DisplayLayout::Box *wins, int n, int gap, DisplayLayout::Box *out)
{
    const bool noticeUp = notice.w > 0 && notice.h > 0;
    if ( noticeUp )
    {
        const int top = notice.y + notice.h + gap;
        if ( top > area.y )
        {
            area.h -= top - area.y;
            area.y = top;
        }
        if ( area.h <= 0 )
            return false;
        if ( want.y < area.y )
            want.y = area.y;
    }
    if ( n <= 0 )
    {
        if ( noticeUp && !Inside(want, area) )
            return false;
        *out = want;
        return true;
    }
    return PlaceBox(want, area, wins, n, gap, out);
}

// The clear spot for a box of want's size nearest to want's place, searched over the whole area: inside it, crossing
// no obstacle. Complete: any clear spot can slide left until it meets the area's left edge or an obstacle's right edge,
// then up until it meets the area's top or an obstacle's bottom edge, staying clear, so trying every such left edge with
// every such top edge finds a clear spot whenever one exists (above a window, between two overlays, anywhere). The same
// edges plus the gap, and the edges on the other side, are tried too; a spot that keeps the gap to every obstacle wins
// over one that touches, then the nearest to want. False = no clear spot of that size anywhere in the area.
inline bool FindClear(const DisplayLayout::Box &want, const DisplayLayout::Box &area, const DisplayLayout::Box *obs, int n,
                      int gap, DisplayLayout::Box *out)
{
    if ( want.w <= 0 || want.h <= 0 || want.w > area.w || want.h > area.h )
        return false;
    std::vector<int> xs = {want.x, area.x, area.x + gap, area.x + area.w - want.w, area.x + area.w - want.w - gap};
    std::vector<int> ys = {want.y, area.y, area.y + gap, area.y + area.h - want.h, area.y + area.h - want.h - gap};
    for (int i = 0; i < n; i++)
    {
        const DisplayLayout::Box &o = obs[i];
        if ( o.w <= 0 || o.h <= 0 )
            continue;
        xs.insert(xs.end(), {o.x + o.w, o.x + o.w + gap, o.x - want.w, o.x - want.w - gap});
        ys.insert(ys.end(), {o.y + o.h, o.y + o.h + gap, o.y - want.h, o.y - want.h - gap});
    }
    bool found = false;
    long long best = 0;
    for (int x : xs)
        for (int y : ys)
        {
            const DisplayLayout::Box b(x, y, want.w, want.h);
            if ( !Inside(b, area) )
                continue;
            bool clear = true, roomy = true;
            for (int i = 0; clear && i < n; i++)
            {
                clear = !Overlaps(b, obs[i]);
                if ( roomy && obs[i].w > 0 && obs[i].h > 0 )
                    roomy = !Overlaps(b, DisplayLayout::Box(obs[i].x - gap, obs[i].y - gap, obs[i].w + 2 * gap, obs[i].h + 2 * gap));
            }
            if ( !clear )
                continue;
            const long long d = (roomy ? 0 : (1LL << 40)) + (long long)std::abs(x - want.x) + std::abs(y - want.y);
            if ( !found || d < best )
            {
                *out = b;
                best = d;
                found = true;
            }
        }
    return found;
}

// A card on the playfield (the F10 hint, a beginner tip card) from frame to frame. Everything it must not cover is one
// list of obstacles worked out for this frame (the open Map / Squadron / Messages windows, the message lines, the frame
// rate, the destruction caption, the tooltip line, the damaged-save line: yw_CardAvoidBoxes; empty boxes are not
// passed) plus the saving-failed notice (nothing above it counts, as PlaceClearOfNotice). The card moves or waits, it
// never jumps back and forth:
//   - its own place (want, moved below a notice) when that is clear: at once the first time, and when it sits
//     elsewhere only after that place has stayed clear for settleMs (an obstacle that comes and goes, or the last one
//     going away, does not pull it back at once);
//   - else where it already is, while that stays clear;
//   - else the nearest clear spot anywhere (FindClear);
//   - else the fallback the caller accepted (legacy: LegacyFallback, already checked against this frame's texts and the
//     notice; null = none); else not drawn this frame (it waits; shown = false, and a hint that waits is not counted).
// With nothing on the playfield every place counts as clear (its own place unchecked, as before). The obstacles never
// depend on the card, so with the same obstacles the answer is the same every frame. The caller keeps one CardSpot per
// card on screen and resets it when the card goes or the mission changes; a card of another size starts afresh too.
struct CardSpot
{
    bool shown = false;           // drawn last frame, at `at`
    DisplayLayout::Box at;
    uint32_t wantClearSince = 0;  // when its own place became clear while it sat elsewhere (0 = not clear)
};

inline bool PlaceCard(CardSpot *st, DisplayLayout::Box want, DisplayLayout::Box area, const DisplayLayout::Box &notice,
                      const DisplayLayout::Box *obs, int n, int gap, uint32_t now, uint32_t settleMs,
                      DisplayLayout::Box *out, const DisplayLayout::Box *legacy = nullptr)
{
    if ( st->shown && (st->at.w != want.w || st->at.h != want.h) )
        *st = CardSpot();
    const bool noticeUp = notice.w > 0 && notice.h > 0;
    const bool open = !noticeUp && n <= 0;   // nothing on the playfield: every place counts as clear
    if ( noticeUp )
    {
        const int top = notice.y + notice.h + gap;
        if ( top > area.y )
        {
            area.h -= top - area.y;
            area.y = top;
        }
        if ( want.y < area.y )
            want.y = area.y;
    }
    auto clear = [&](const DisplayLayout::Box &b) {
        if ( open )
            return true;
        if ( area.h <= 0 || !Inside(b, area) )
            return false;
        for (int i = 0; i < n; i++)
            if ( Overlaps(b, obs[i]) )
                return false;
        return true;
    };
    const bool wantClear = clear(want);
    const bool hereClear = st->shown && clear(st->at);
    if ( wantClear )
    {
        if ( !st->shown || st->at == want || !hereClear )
        {
            st->shown = true;
            st->at = want;
            st->wantClearSince = 0;
            *out = want;
            return true;
        }
        if ( !st->wantClearSince )
            st->wantClearSince = now ? now : 1;
        if ( (uint32_t)(now - st->wantClearSince) >= settleMs )
        {
            st->at = want;
            st->wantClearSince = 0;
        }
        *out = st->at;
        return true;
    }
    st->wantClearSince = 0;
    if ( hereClear )
    {
        *out = st->at;
        return true;
    }
    DisplayLayout::Box spot;
    if ( area.h > 0 && FindClear(want, area, obs, n, gap, &spot) )
    {
        st->shown = true;
        st->at = spot;
        *out = spot;
        return true;
    }
    if ( legacy )
    {
        st->shown = true;
        st->at = *legacy;
        *out = *legacy;
        return true;
    }
    st->shown = false;
    return false;
}

// The fallback for a card with no clear spot (PlaceCard's legacy), one rule for both cards: the place 0.8.6 gave the
// F10 card (its padded panel box clear of the open windows and below the notice, PlaceClearOfNotice; with neither, its
// own place), taken as the visible card (visW x visH at that top-left) and accepted only when it crosses none of this
// frame's texts (the message lines, the frame rate, the destruction caption, the tooltip, the damaged-save line) and
// not the saving-failed notice: text always has priority. False = no fallback: the card waits this frame.
inline bool LegacyFallback(const DisplayLayout::Box &panel, int visW, int visH, const DisplayLayout::Box &area,
                           const DisplayLayout::Box &notice, const DisplayLayout::Box *wins, int nWin,
                           const DisplayLayout::Box *texts, int nText, int gap, DisplayLayout::Box *out)
{
    const bool noticeUp = notice.w > 0 && notice.h > 0;
    DisplayLayout::Box old = panel;
    if ( (nWin > 0 || noticeUp) && !PlaceClearOfNotice(panel, area, notice, wins, nWin, gap, &old) )
        return false;
    const DisplayLayout::Box vis(old.x, old.y, visW, visH);
    if ( noticeUp && Overlaps(vis, notice) )
        return false;
    for (int i = 0; i < nText; i++)
        if ( Overlaps(vis, texts[i]) )
            return false;
    *out = vis;
    return true;
}

// A saved window rectangle (Map / Squadron) brought inside the area it must fit in (the mission's logical
// canvas between the top and bottom bars): shrunk to the area where larger, then moved inside. False when the
// area cannot hold the minimum size (the caller drops the saved place, as before).
inline bool ClampBox(DisplayLayout::Box *b, const DisplayLayout::Box &area, int minW = 1, int minH = 1)
{
    if ( area.w < minW || area.h < minH || b->w <= 0 || b->h <= 0 )
        return false;
    b->w = std::max(minW, std::min(b->w, area.w));
    b->h = std::max(minH, std::min(b->h, area.h));
    b->x = std::max(area.x, std::min(b->x, area.x + area.w - b->w));
    b->y = std::max(area.y, std::min(b->y, area.y + area.h - b->h));
    return true;
}
}

#endif
