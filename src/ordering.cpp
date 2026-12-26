#include "ordering.h"
#include <algorithm>
#include <cstring>

namespace Saherator::Ordering
{
    void History::clear()
    {
        std::memset(killers, 0, sizeof(killers));
        std::memset(quiet, 0, sizeof(quiet));
        std::fill(continuation.begin(), continuation.end(), 0);
    }

    void History::begin_search()
    {
        std::memset(killers, 0, sizeof(killers));

        // halve quiet history between searches
        for (auto &side : quiet)
            for (auto &from : side)
                for (int &entry : from) entry /= 2;
    }

} // namespace Saherator::Ordering
