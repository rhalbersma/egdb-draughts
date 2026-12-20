//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// The process's resident memory, now and at its peak, for the memory reports and the calibration of the memory
// estimates: with mapped_file.hpp, durable_file.hpp and positional_file.hpp, the platform-specific code of the pipeline.
//
//   resident_bytes()           the resident set now
//   peak_resident_bytes()      the highest resident set since the start, or since the last reset_peak_resident()
//   reset_peak_resident()      start a new peak; false where the system cannot, and the peak then stays the peak
//                              since the start of the process
//
//                      Linux                   macOS                           Windows
//   now                /proc/self/statm        task_info (resident_size)       GetProcessMemoryInfo (WorkingSetSize)
//   peak               getrusage (KiB)         getrusage (bytes)               GetProcessMemoryInfo (PeakWorkingSetSize)
//   reset              /proc/self/clear_refs   no                              no

#include <cstdint>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/resource.h>
#else
#include <fstream>
#include <sys/resource.h>
#include <unistd.h>
#endif

#if defined(_WIN32)
namespace process_memory_detail {
inline PROCESS_MEMORY_COUNTERS counters() noexcept
{
        PROCESS_MEMORY_COUNTERS c{};
        c.cb = sizeof c;
        ::K32GetProcessMemoryInfo(::GetCurrentProcess(), &c, sizeof c);      // in kernel32: no psapi library to link
        return c;
}
}       // namespace process_memory_detail
#endif

inline std::uint64_t resident_bytes() noexcept
{
#if defined(_WIN32)
        return process_memory_detail::counters().WorkingSetSize;
#elif defined(__APPLE__)
        mach_task_basic_info_data_t info{};
        mach_msg_type_number_t n = MACH_TASK_BASIC_INFO_COUNT;
        if (::task_info(::mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &n) != KERN_SUCCESS) return 0;
        return info.resident_size;
#else
        std::uint64_t pages = 0, resident = 0;
        std::ifstream("/proc/self/statm") >> pages >> resident;
        return resident * std::uint64_t(::sysconf(_SC_PAGESIZE));
#endif
}

inline std::uint64_t peak_resident_bytes() noexcept
{
#if defined(_WIN32)
        return process_memory_detail::counters().PeakWorkingSetSize;
#else
        rusage r{};
        ::getrusage(RUSAGE_SELF, &r);
#if defined(__APPLE__)
        return std::uint64_t(r.ru_maxrss);                      // bytes on macOS
#else
        return std::uint64_t(r.ru_maxrss) * 1024;               // KiB on Linux
#endif
#endif
}

inline bool reset_peak_resident() noexcept
{
#if defined(__linux__)
        std::ofstream f("/proc/self/clear_refs");               // 5: reset the peak resident set
        return bool(f << "5");
#else
        return false;
#endif
}
