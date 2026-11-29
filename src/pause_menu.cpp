#include "pause_menu.h"

namespace PauseMenu
{

std::vector<int> Order(uint32_t offBits, int mainRows, bool replay, int replayId, bool classicOrder)
{
    std::vector<int> ids;
    if ( classicOrder )
    {
        for (int id = ID_EXIT; id < ID_EXIT + mainRows; id++)
            ids.push_back(id);
        if ( replay )
            ids.push_back(replayId);
        return ids;
    }
    // Continue first (the most used), then the look rows, the settings, the mission's
    // own actions, and leaving the mission last.
    static const int kOrder[] = {ID_CONTINUE, ID_LOOK, ID_KEEP, ID_COMPARE, ID_TIP, ID_CONTROLLER, ID_SETTINGS, ID_FEEDBACK,
                                 ID_SAVE, ID_LOAD, ID_RESTART, -1 /* replay */, ID_EXIT};
    for (int id : kOrder)
    {
        if ( id < 0 )
        {
            if ( replay )
                ids.push_back(replayId);
            continue;
        }
        if ( id >= ID_EXIT + mainRows )
            continue;                     // not in this build (e.g. no look rows)
        if ( id != ID_CONTINUE && id != ID_EXIT && (offBits & (1u << (id - 8))) )
            continue;                     // off here: left out, no blank row
        ids.push_back(id);
    }
    return ids;
}

}
