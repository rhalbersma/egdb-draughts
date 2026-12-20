//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// Files read and written at offsets: with mapped_file.hpp, durable_file.hpp and process_memory.hpp, the
// platform-specific code of the pipeline. Two kinds:
//
//   PositionalFile::create(path)        a new file, read-write (an old one of that name is truncated)
//   PositionalFile::scratch(dir, stem)  a new file under a fresh name in dir, which disappears when it is closed or the
//                                       process ends
//     .read_at(p, n, offset)            read all n bytes, or return false
//     .write_at(p, n, offset)           write all n bytes, or return false
//     .resize(n)                        make the file n bytes long
//   read_at and write_at may be called from several threads at once.
//
//   ReadBackFile::create(path, n)       a new file of n bytes (zeros), written at offsets and read through memory that
//                                       sees every write that has returned; the file is removed on destruction
//     .write_at(p, n, offset)           write all n bytes, or return false
//     .data()                           the file's bytes
//
// All are move-only and close their file on destruction. Failure is a std::unexpected with the reason.
//
//                      POSIX (Linux, macOS)                    Windows
//   read_at/write_at   pread/pwrite                            ReadFile/WriteFile at an OVERLAPPED offset, in pieces of
//                                                              at most 1 GiB (a synchronous handle serializes them)
//   resize             ftruncate                               SetFileInformationByHandle(FileEndOfFileInfo)
//   scratch            O_EXCL, then unlink at once             CREATE_NEW with FILE_FLAG_DELETE_ON_CLOSE
//   ReadBackFile       pwrite, and a read-only shared mapping: sized up front (NTFS allocates it then: a full disk
//                      one page cache serves both              fails create), CreateFileMapping + a writable view; the
//                                                              writes are copies into the view: Windows does not
//                                                              promise that a view sees WriteFile's writes
//                                                              (MapViewOfFile, Remarks)

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
#include <unistd.h>
#endif

namespace positional_file_detail {

inline std::string why(std::string const& what, std::filesystem::path const& path = {})
{
#ifdef _WIN32
        int const e = int(::GetLastError());
#else
        int const e = errno;
#endif
        return what + (path.empty() ? "" : " " + path.string()) + ": " + std::system_category().message(e);
}

inline unsigned long process_id() noexcept
{
#ifdef _WIN32
        return ::GetCurrentProcessId();
#else
        return static_cast<unsigned long>(::getpid());
#endif
}

#ifdef _WIN32
using Handle = HANDLE;
inline Handle const no_handle = INVALID_HANDLE_VALUE;
inline void close(Handle h) noexcept { ::CloseHandle(h); }
#else
using Handle = int;
inline constexpr Handle no_handle = -1;
inline void close(Handle h) noexcept { ::close(h); }
#endif

}       // namespace positional_file_detail

class PositionalFile
{
        using Handle = positional_file_detail::Handle;

public:
        PositionalFile() noexcept = default;
        PositionalFile(PositionalFile&& o) noexcept : h_(std::exchange(o.h_, positional_file_detail::no_handle)) {}
        PositionalFile& operator=(PositionalFile&& o) noexcept
        {
                if (this != &o) { release(); h_ = std::exchange(o.h_, positional_file_detail::no_handle); }
                return *this;
        }
        ~PositionalFile() { release(); }

        explicit operator bool() const noexcept { return h_ != positional_file_detail::no_handle; }

        static std::expected<PositionalFile, std::string> create(std::filesystem::path const& path)
        {
                using namespace positional_file_detail;
                PositionalFile f;
#ifdef _WIN32
                f.h_ = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
                f.h_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
#endif
                if (!f) return std::unexpected(why("cannot create", path));
                return f;
        }

        // dir/stem-<process>-<n>.tmp for the first n whose name is free
        static std::expected<PositionalFile, std::string> scratch(std::filesystem::path const& dir, std::string const& stem)
        {
                using namespace positional_file_detail;
                for (int n = 0; n < 1000; ++n) {
                        std::filesystem::path const path = dir / (stem + "-" + std::to_string(process_id()) + "-" + std::to_string(n) + ".tmp");
                        PositionalFile f;
#ifdef _WIN32
                        f.h_ = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                             FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
                        if (f) return f;
                        if (::GetLastError() != ERROR_FILE_EXISTS) return std::unexpected(why("cannot create", path));
#else
                        f.h_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
                        if (f) {
                                if (::unlink(path.c_str()) != 0) return std::unexpected(why("cannot unlink", path));
                                return f;
                        }
                        if (errno != EEXIST) return std::unexpected(why("cannot create", path));
#endif
                }
                return std::unexpected("cannot create a scratch file in " + dir.string() + ": every name is taken");
        }

        bool read_at(void* p, std::size_t n, std::uint64_t offset) const noexcept
        {
                auto* b = static_cast<char*>(p);
                for (std::size_t done = 0; done < n;) {
#ifdef _WIN32
                        DWORD const want = DWORD(std::min<std::size_t>(n - done, std::size_t(1) << 30));
                        OVERLAPPED o{};
                        o.Offset = DWORD(offset + done);
                        o.OffsetHigh = DWORD((offset + done) >> 32);
                        DWORD got = 0;
                        if (!::ReadFile(h_, b + done, want, &got, &o) || got == 0) return false;
#else
                        ssize_t const got = ::pread(h_, b + done, n - done, off_t(offset + done));
                        if (got <= 0) { if (got < 0 && errno == EINTR) continue; return false; }
#endif
                        done += std::size_t(got);
                }
                return true;
        }

        bool write_at(void const* p, std::size_t n, std::uint64_t offset) const noexcept
        {
                auto const* b = static_cast<char const*>(p);
                for (std::size_t done = 0; done < n;) {
#ifdef _WIN32
                        DWORD const want = DWORD(std::min<std::size_t>(n - done, std::size_t(1) << 30));
                        OVERLAPPED o{};
                        o.Offset = DWORD(offset + done);
                        o.OffsetHigh = DWORD((offset + done) >> 32);
                        DWORD put = 0;
                        if (!::WriteFile(h_, b + done, want, &put, &o) || put == 0) return false;
#else
                        ssize_t const put = ::pwrite(h_, b + done, n - done, off_t(offset + done));
                        if (put <= 0) { if (put < 0 && errno == EINTR) continue; return false; }
#endif
                        done += std::size_t(put);
                }
                return true;
        }

        bool resize(std::uint64_t n) const noexcept
        {
#ifdef _WIN32
                FILE_END_OF_FILE_INFO e{};
                e.EndOfFile.QuadPart = LONGLONG(n);
                return ::SetFileInformationByHandle(h_, FileEndOfFileInfo, &e, sizeof e) != 0;
#else
                return ::ftruncate(h_, off_t(n)) == 0;
#endif
        }

        Handle native_handle() const noexcept { return h_; }

private:
        void release() noexcept
        {
                if (*this) positional_file_detail::close(h_);
                h_ = positional_file_detail::no_handle;
        }

        Handle h_ = positional_file_detail::no_handle;
};

class ReadBackFile
{
public:
        ReadBackFile() noexcept = default;
        ReadBackFile(ReadBackFile&& o) noexcept
        :
                file_(std::move(o.file_)), path_(std::move(o.path_)), base_(std::exchange(o.base_, nullptr)), size_(std::exchange(o.size_, 0))
        {
                o.path_.clear();
        }
        ReadBackFile& operator=(ReadBackFile&& o) noexcept
        {
                if (this != &o) {
                        release();
                        file_ = std::move(o.file_);
                        path_ = std::move(o.path_); o.path_.clear();
                        base_ = std::exchange(o.base_, nullptr);
                        size_ = std::exchange(o.size_, 0);
                }
                return *this;
        }
        ~ReadBackFile() { release(); }

        std::uint8_t const* data() const noexcept { return base_; }
        std::size_t size() const noexcept { return size_; }

        static std::expected<ReadBackFile, std::string> create(std::filesystem::path const& path, std::size_t n)
        {
                using namespace positional_file_detail;
                ReadBackFile r;
                auto f = PositionalFile::create(path);
                if (!f) return std::unexpected(f.error());
                r.file_ = std::move(*f);
                r.path_ = path;
                r.size_ = n;
                if (n == 0) return r;
#ifdef _WIN32
                // the size first: NTFS allocates the clusters of a file that is not sparse when it grows, so a full disk
                // is this error, not a fault in a later copy into the view
                if (!r.file_.resize(n)) return std::unexpected(why("cannot size", path));
                HANDLE const m = ::CreateFileMappingW(r.file_.native_handle(), nullptr, PAGE_READWRITE, DWORD(std::uint64_t(n) >> 32), DWORD(n), nullptr);
                if (!m) return std::unexpected(why("cannot map", path));
                void* const v = ::MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, n);
                auto const e = v ? std::string() : why("cannot map", path);
                ::CloseHandle(m);
                if (!v) return std::unexpected(e);
#else
                if (!r.file_.resize(n)) return std::unexpected(why("cannot size", path));
                void* const v = ::mmap(nullptr, n, PROT_READ, MAP_SHARED, r.file_.native_handle(), 0);
                if (v == MAP_FAILED) return std::unexpected(why("cannot map", path));
#endif
                r.base_ = static_cast<std::uint8_t*>(v);
                return r;
        }

        bool write_at(void const* p, std::size_t n, std::uint64_t offset) const noexcept
        {
                if (offset > size_ || n > size_ - offset) return false;
#ifdef _WIN32
                std::memcpy(base_ + offset, p, n);
                return true;
#else
                return file_.write_at(p, n, offset);
#endif
        }

private:
        void release() noexcept
        {
                if (base_) {
#ifdef _WIN32
                        ::UnmapViewOfFile(base_);
#else
                        ::munmap(base_, size_);
#endif
                }
                base_ = nullptr;
                size_ = 0;
                file_ = PositionalFile();
                if (!path_.empty()) { std::error_code ec; std::filesystem::remove(path_, ec); }
                path_.clear();
        }

        PositionalFile file_;
        std::filesystem::path path_;
        std::uint8_t* base_ = nullptr;
        std::size_t size_ = 0;
};
