#include "ordering.h"
#include <algorithm>
#include <cstring>

namespace Saherator::Ordering
{
    void History::clear()
    {
        std::memset(killers, 0, sizeof(killers));
        std::memset(quiet, 0, sizeof(quiet));
        std::memset(capture, 0, sizeof(capture));
        std::fill(continuation.begin(), continuation.end(), 0);
    }

    void History::begin_search()
    {
        std::memset(killers, 0, sizeof(killers));

        // age quiet and capture history but keep continuation history intact
        for (auto &side : quiet)
            for (auto &from : side)
                for (int &entry : from) entry /= 2;

        for (auto &piece : capture)
            for (auto &to : piece)
                for (S16 &entry : to) entry /= 2;
    }

} // namespace Saherator::Ordering
