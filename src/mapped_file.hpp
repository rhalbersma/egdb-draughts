//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// Memory mappings: with durable_file.hpp, positional_file.hpp and process_memory.hpp, the platform-specific code of
// the pipeline. Two kinds of memory:
//
//   MappedFile::open(path)              a file, read-only, followed by at least zero_tail bytes of zeros (a decoder
//                                       may read a line in pieces that run a few bytes past its end)
//     .advise_random(from)              no read-ahead from offset `from` on: a fault reads only its own page
//     .prefetch(offset, n)              start reading these bytes into the page cache, without waiting
//
//   AnonymousMemory::allocate(n, opt)   n bytes of private memory that read as zero until written, and take physical
//                                       memory only for the pages that are written
//
// Both are move-only and release their memory on destruction. Failure is a std::unexpected with the reason.
//
//                      Linux                   macOS                   Windows
//   file               mmap over a reserved    as Linux                CreateFileMapping + MapViewOfFile; a file
//                      anonymous region (the                           whose last page leaves fewer than zero_tail
//                      zero tail)                                      bytes is read into private memory instead
//   advise_random      madvise(MADV_RANDOM)    madvise(MADV_RANDOM)    no such hint: returns false
//   prefetch           madvise(MADV_WILLNEED)  madvise(MADV_WILLNEED)  PrefetchVirtualMemory (Windows 8)
//   noreserve          MAP_NORESERVE: no swap  ignored: always         ignored: the whole size is charged to the
//                      is reserved             overcommits             commit limit (RAM plus page file)
//   PageHint::huge     2 MiB aligned, and      ignored: no such pages  MEM_LARGE_PAGES if the process holds the
//                      madvise(MADV_HUGEPAGE)                          SeLockMemoryPrivilege, else normal pages
//   PageHint::base     madvise(MADV_NOHUGE-    (base pages anyway)     (base pages anyway)
//                      PAGE)
//
// Pages are 4 KiB on Linux and Windows on x86, and 16 KiB on macOS on Apple silicon: a fault there reads 16 KiB.

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if !defined(MAP_ANONYMOUS) && defined(MAP_ANON)
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif

namespace mapped_file_detail {

inline std::size_t page_size() noexcept
{
#ifdef _WIN32
        static std::size_t const p = [] { SYSTEM_INFO s; ::GetSystemInfo(&s); return std::size_t(s.dwPageSize); }();
#else
        static std::size_t const p = std::size_t(::sysconf(_SC_PAGESIZE));
#endif
        return p;
}

constexpr std::size_t align_down(std::size_t n, std::size_t a) noexcept { return n / a * a; }
constexpr std::size_t align_up(std::size_t n, std::size_t a) noexcept { return align_down(n + a - 1, a); }

inline std::string why(std::string const& what, std::filesystem::path const& path = {})
{
#ifdef _WIN32
        int const e = int(::GetLastError());
#else
        int const e = errno;
#endif
        return what + (path.empty() ? "" : " " + path.string()) + ": " + std::system_category().message(e);
}

}       // namespace mapped_file_detail

class MappedFile
{
public:
        static constexpr std::size_t zero_tail = 64;

        MappedFile() noexcept = default;
        MappedFile(MappedFile&& o) noexcept : base_(std::exchange(o.base_, nullptr)), size_(std::exchange(o.size_, 0)), span_(std::exchange(o.span_, 0)), copied_(o.copied_) {}
        MappedFile& operator=(MappedFile&& o) noexcept
        {
                if (this != &o) { release(); base_ = std::exchange(o.base_, nullptr); size_ = std::exchange(o.size_, 0); span_ = std::exchange(o.span_, 0); copied_ = o.copied_; }
                return *this;
        }
        ~MappedFile() { release(); }

        std::uint8_t const* data() const noexcept { return base_; }
        std::size_t size() const noexcept { return size_; }
        bool copied() const noexcept { return copied_; }        // Windows: read into private memory, not mapped

        static std::expected<MappedFile, std::string> open(std::filesystem::path const& path)
        {
                using namespace mapped_file_detail;
                MappedFile f;
                std::size_t const page = page_size();
#ifdef _WIN32
                HANDLE const h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h == INVALID_HANDLE_VALUE) return std::unexpected(why("cannot open", path));
                LARGE_INTEGER n;
                if (!::GetFileSizeEx(h, &n)) { auto const e = why("cannot size", path); ::CloseHandle(h); return std::unexpected(e); }
                f.size_ = std::size_t(n.QuadPart);
                if (f.size_ % page != 0 && page - f.size_ % page >= zero_tail) {
                        // the zeros after the end of the file in its last page are the tail
                        HANDLE const m = ::CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
                        if (!m) { auto const e = why("cannot map", path); ::CloseHandle(h); return std::unexpected(e); }
                        void const* const v = ::MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
                        auto const e = v ? std::string() : why("cannot map", path);
                        ::CloseHandle(m);
                        ::CloseHandle(h);
                        if (!v) return std::unexpected(e);
                        f.base_ = static_cast<std::uint8_t const*>(v);
                        f.span_ = align_up(f.size_, page);
                        return f;
                }
                // a view cannot be followed by zeros of our own (that needs placeholders and 64 KiB alignment): read
                // the file into private memory, whose pages past the end are zero
                f.span_ = align_up(f.size_ + zero_tail, page);
                auto* const p = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, f.span_, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
                if (!p) { auto const e = why("cannot allocate for", path); ::CloseHandle(h); return std::unexpected(e); }
                f.base_ = p;
                f.copied_ = true;
                for (std::size_t done = 0; done < f.size_; ) {
                        DWORD const want = DWORD(std::min<std::size_t>(f.size_ - done, std::size_t(1) << 30));
                        DWORD got = 0;
                        if (!::ReadFile(h, p + done, want, &got, nullptr) || got == 0) { auto const e = why("cannot read", path); ::CloseHandle(h); return std::unexpected(e); }
                        done += got;
                }
                ::CloseHandle(h);
                DWORD old;
                ::VirtualProtect(p, f.span_, PAGE_READONLY, &old);
                return f;
#else
                int const fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
                if (fd < 0) return std::unexpected(why("cannot open", path));
                struct stat st;
                if (::fstat(fd, &st) != 0) { auto const e = why("cannot stat", path); ::close(fd); return std::unexpected(e); }
                f.size_ = std::size_t(st.st_size);
                // reserve the file and its tail as zeros, then map the file over the front: the zeros after the end of
                // the file in its last page and the reserved pages after that form the tail
                f.span_ = align_up(f.size_ + zero_tail, page);
                void* const r = ::mmap(nullptr, f.span_, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (r == MAP_FAILED) { auto const e = why("cannot reserve for", path); ::close(fd); return std::unexpected(e); }
                f.base_ = static_cast<std::uint8_t const*>(r);
                if (f.size_ != 0 && ::mmap(r, f.size_, PROT_READ, MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED) {
                        auto const e = why("cannot map", path);
                        ::close(fd);
                        return std::unexpected(e);
                }
                ::close(fd);
                return f;
#endif
        }

        // no read-ahead from `from` (rounded up to a page) to the end; true if the hint was given
        bool advise_random([[maybe_unused]] std::size_t from) const noexcept
        {
#ifdef _WIN32
                return false;
#else
                using namespace mapped_file_detail;
                std::size_t const a = align_up(from, page_size());
                if (a >= size_) return true;
                return ::madvise(const_cast<std::uint8_t*>(base_) + a, size_ - a, MADV_RANDOM) == 0;
#endif
        }

        // start reading [offset, offset + n) into memory, without waiting; true if the request was made
        bool prefetch(std::size_t offset, std::size_t n) const noexcept
        {
                using namespace mapped_file_detail;
                if (copied_ || offset >= size_ || n == 0) return true;
                std::size_t const a = align_down(offset, page_size()), b = std::min(offset + n, size_);
#ifdef _WIN32
#if _WIN32_WINNT >= 0x0602
                WIN32_MEMORY_RANGE_ENTRY r{ const_cast<std::uint8_t*>(base_) + a, b - a };
                return ::PrefetchVirtualMemory(::GetCurrentProcess(), 1, &r, 0) != 0;
#else
                return false;
#endif
#else
                return ::madvise(const_cast<std::uint8_t*>(base_) + a, b - a, MADV_WILLNEED) == 0;
#endif
        }

private:
        void release() noexcept
        {
                if (!base_) return;
#ifdef _WIN32
                if (copied_) ::VirtualFree(const_cast<std::uint8_t*>(base_), 0, MEM_RELEASE);
                else ::UnmapViewOfFile(base_);
#else
                ::munmap(const_cast<std::uint8_t*>(base_), span_);
#endif
                base_ = nullptr;
        }

        std::uint8_t const* base_ = nullptr;
        std::size_t size_ = 0;
        std::size_t span_ = 0;
        bool copied_ = false;
};

enum class PageHint { any, base, huge };       // the system's choice, base pages only, or huge pages (2 MiB on x86)

// outside AnonymousMemory: a nested class with default member initializers cannot be the default argument of a member
struct AnonymousOptions
{
        bool noreserve = false;         // most pages will never be written: reserve no swap for them
        PageHint pages = PageHint::any;
};

class AnonymousMemory
{
public:
        using Options = AnonymousOptions;

        AnonymousMemory() noexcept = default;
        AnonymousMemory(AnonymousMemory&& o) noexcept : base_(std::exchange(o.base_, nullptr)), size_(std::exchange(o.size_, 0)), span_(std::exchange(o.span_, 0)) {}
        AnonymousMemory& operator=(AnonymousMemory&& o) noexcept
        {
                if (this != &o) { release(); base_ = std::exchange(o.base_, nullptr); size_ = std::exchange(o.size_, 0); span_ = std::exchange(o.span_, 0); }
                return *this;
        }
        ~AnonymousMemory() { release(); }

        std::uint8_t* data() const noexcept { return base_; }
        std::size_t size() const noexcept { return size_; }

        static std::expected<AnonymousMemory, std::string> allocate(std::size_t n, [[maybe_unused]] Options opt = {})
        {
                using namespace mapped_file_detail;
                AnonymousMemory m;
                m.size_ = n;
                m.span_ = align_up(std::max<std::size_t>(n, 1), page_size());
#ifdef _WIN32
                if (opt.pages == PageHint::huge) {
                        if (std::size_t const lp = ::GetLargePageMinimum(); lp != 0) {
                                std::size_t const span = align_up(m.span_, lp);
                                if (void* const p = ::VirtualAlloc(nullptr, span, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES, PAGE_READWRITE)) {
                                        m.base_ = static_cast<std::uint8_t*>(p);
                                        m.span_ = span;
                                        return m;
                                }
                        }
                }
                void* const p = ::VirtualAlloc(nullptr, m.span_, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
                if (!p) return std::unexpected(why("cannot allocate " + std::to_string(n) + " bytes"));
                m.base_ = static_cast<std::uint8_t*>(p);
#else
                int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#ifdef MAP_NORESERVE
                if (opt.noreserve) flags |= MAP_NORESERVE;
#endif
#ifdef MADV_HUGEPAGE
                if (opt.pages == PageHint::huge) {
                        // a huge page needs a 2 MiB aligned 2 MiB range: map 2 MiB more, then cut off the ends
                        constexpr std::size_t huge = std::size_t(1) << 21;
                        m.span_ = align_up(m.span_, huge);
                        void* const r = ::mmap(nullptr, m.span_ + huge, PROT_READ | PROT_WRITE, flags, -1, 0);
                        if (r == MAP_FAILED) return std::unexpected(why("cannot allocate " + std::to_string(n) + " bytes"));
                        auto* const lo = static_cast<std::uint8_t*>(r);
                        auto* const p = lo + (align_up(reinterpret_cast<std::uintptr_t>(lo), huge) - reinterpret_cast<std::uintptr_t>(lo));
                        if (p != lo) ::munmap(lo, std::size_t(p - lo));
                        if (std::size_t const tail = huge - std::size_t(p - lo); tail != 0) ::munmap(p + m.span_, tail);
                        m.base_ = p;
                        ::madvise(p, m.span_, MADV_HUGEPAGE);           // a hint: base pages if it fails
                        return m;
                }
#endif
                void* const p = ::mmap(nullptr, m.span_, PROT_READ | PROT_WRITE, flags, -1, 0);
                if (p == MAP_FAILED) return std::unexpected(why("cannot allocate " + std::to_string(n) + " bytes"));
                m.base_ = static_cast<std::uint8_t*>(p);
#ifdef MADV_NOHUGEPAGE
                if (opt.pages == PageHint::base) ::madvise(p, m.span_, MADV_NOHUGEPAGE);
#endif
#endif
                return m;
        }

private:
        void release() noexcept
        {
                if (!base_) return;
#ifdef _WIN32
                ::VirtualFree(base_, 0, MEM_RELEASE);
#else
                ::munmap(base_, span_);
#endif
                base_ = nullptr;
        }

        std::uint8_t* base_ = nullptr;
        std::size_t size_ = 0;
        std::size_t span_ = 0;
};
