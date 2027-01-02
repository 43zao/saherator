#include "tt.h"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <new>
#if defined(__linux__)
#include <sys/mman.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Saherator::TT
{
    // =========================================
    // MEMORY ALLOCATION
    // =========================================

#if defined(_WIN32)
    static void *try_large_pages(std::size_t bytes)
    {
        const SIZE_T pageSize = GetLargePageMinimum();
        if (!pageSize || !bytes || bytes % pageSize != 0) return nullptr;

        // temporarily enable the lock pages privilege if available
        TOKEN_PRIVILEGES requested{};
        requested.PrivilegeCount = 1;
        requested.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (!LookupPrivilegeValue(nullptr, SE_LOCK_MEMORY_NAME, &requested.Privileges[0].Luid))
            return nullptr;

        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &token))
            return nullptr;

        void *ptr = nullptr;
        TOKEN_PRIVILEGES previous{};
        DWORD size = 0;
        if (AdjustTokenPrivileges(token, FALSE, &requested, sizeof(previous), &previous, &size) &&
            GetLastError() == ERROR_SUCCESS)
        {
            ptr = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES, PAGE_READWRITE);
            if (previous.PrivilegeCount)
                AdjustTokenPrivileges(token, FALSE, &previous, 0, nullptr, nullptr);
        }
        CloseHandle(token);
        return ptr;
    }
#endif

#if defined(__linux__) || defined(_WIN32)
    template<class T>
    T *Table::TableAllocator<T>::allocate(std::size_t count)
    {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T))
            throw std::bad_alloc();

        const std::size_t bytes = count * sizeof(T);
#if defined(_WIN32)
        void *ptr = try_large_pages(bytes);
        if (!ptr) ptr = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        void *ptr = nullptr;
#ifdef MADV_HUGEPAGE
        constexpr std::size_t alignment = 2 * 1024 * 1024;
        if (bytes >= alignment && posix_memalign(&ptr, alignment, bytes) == 0)
        {
            // fall back to regular pages if the kernel ignores the hint
            madvise(ptr, bytes, MADV_HUGEPAGE);
            return static_cast<T *>(ptr);
        }
#endif
        ptr = std::malloc(bytes);
#endif
        if (!ptr) throw std::bad_alloc();
        return static_cast<T *>(ptr);
    }

    template<class T>
    void Table::TableAllocator<T>::deallocate(T *ptr, std::size_t) noexcept
    {
#if defined(_WIN32)
        VirtualFree(ptr, 0, MEM_RELEASE);
#else
        std::free(ptr);
#endif
    }

    // instantiate the TT allocator here to keep OS headers out of tt.h
    template struct Table::TableAllocator<TTEntry>;
#endif

    // =========================================
    // TABLE MANAGEMENT
    // =========================================

    void Table::set_shared(bool shared)
    {
        if (!shared) stripes.reset();
        else if (!stripes) stripes = std::make_unique<Stripe[]>(STRIPES);
    }

    void Table::clear()
    {
        std::fill(entries.begin(), entries.end(), TTEntry{});
    }

    int Table::resize(int hashSizeMB)
    {
        hashSizeMB = std::clamp(hashSizeMB, MIN_HASH_SIZE, MAX_HASH_SIZE);
        // round down to a power of two so we can mask the key to get the bucket
        int sizeMB = 1;
        while (sizeMB * 2 <= hashSizeMB) sizeMB *= 2;

        const std::size_t count = static_cast<std::size_t>(sizeMB) * 1024 * 1024 / sizeof(TTEntry);
        if (count == entries.size()) clear();
        else
        {
            // keep the old table until allocation succeeds
            decltype(entries) newTable(count);
            entries.swap(newTable);
        }
        return sizeMB;
    }

} // namespace Saherator::TT
