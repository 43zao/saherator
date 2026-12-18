#include "tt.h"
#include <algorithm>

namespace Saherator::TT
{
    void Table::set_shared(bool shared)
    {
        if (!shared) stripes.reset();
        else if (!stripes) stripes = std::make_unique<Stripe[]>(STRIPES);
    }

    void Table::clear()
    {
        std::fill(entries.begin(), entries.end(), TTEntry{});
    }

    void Table::resize(int hashSizeMB)
    {
        hashSizeMB = std::clamp(hashSizeMB, MIN_HASH_SIZE, MAX_HASH_SIZE);

        const std::size_t bytes = static_cast<std::size_t>(hashSizeMB) * 1024 * 1024;
        const std::size_t maxEntries = bytes / sizeof(TTEntry);

        // Calculate the largest power-of-two bucket count that fits.
        // Each bucket contains exactly two adjacent entries.
        std::size_t bucketCount = 1;

        while (bucketCount <= (maxEntries / 4)) bucketCount <<= 1;

        const std::size_t newSize = bucketCount * 2;

        // Replace the old table with the new one.
        std::vector<TTEntry> newTable(newSize);
        entries.swap(newTable);
    }
} // namespace Saherator::TT
