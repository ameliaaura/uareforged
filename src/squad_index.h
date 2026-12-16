#ifndef SQUAD_INDEX_H_INCLUDED
#define SQUAD_INDEX_H_INCLUDED

// Indexes into the squad list (NC_STACK_ypaworld::_cmdrsRemap). The list is rebuilt every frame and can shrink
// while an index into it is still held (the active squad, a squad being dragged in the squad list), so every
// read goes through these. -1 means "no squad". Pure, no game headers: tests/squad_index_test.cpp.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace SquadIndex
{

inline bool Valid(int idx, size_t count)
{
    return idx >= 0 && (size_t)idx < count;
}

// the entry, or NULL when the index is -1 or past the end of the list
template <class T>
T *At(const std::vector<T *> &list, int idx)
{
    return Valid(idx, list.size()) ? list[idx] : NULL;
}

// The unit a squad-list drag holds, found again in the rebuilt list by its squad's command id and its own id (rows
// shift when a squad above it is lost): the squad leader or one of its members, NULL when it is gone or `alive`
// says it no longer counts. T needs _commandID, _gid and an iterable _kidList of T*.
template <class T, class Alive>
T *ResolveDrag(const std::vector<T *> &squads, uint32_t squadCmd, uint32_t unitGid, Alive alive)
{
    for (T *sq : squads)
    {
        if ( !sq || sq->_commandID != squadCmd )
            continue;
        if ( sq->_gid == unitGid )
            return alive(sq) ? sq : NULL;
        for (T *kid : sq->_kidList)
            if ( kid && kid->_gid == unitGid )
                return alive(kid) ? kid : NULL;
        return NULL;
    }
    return NULL;
}

// an index that is still inside the list is kept, anything else becomes -1
inline int Normalize(int idx, size_t count)
{
    return Valid(idx, count) ? idx : -1;
}

}

#endif
