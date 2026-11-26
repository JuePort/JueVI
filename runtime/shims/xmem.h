// Internal interface to xmem.cpp's 64 KiB physical-page backing (for DirectStorage DestinationIsPhysicalPages).
#pragma once
#include <windows.h>

#include <cstddef>
#include <cstdint>

namespace rt::xmem {

inline constexpr uint64_t kPhysicalPageSize = 0x10000;  // 64 KiB

// Called once per contiguous mapped run of physical pages. `dst` is writable for `bytes` bytes; `done` is the
// cumulative byte offset already processed in prior runs.
using PhysicalChunkFn = HRESULT (*)(void* ctx, void* dst, size_t bytes, size_t done);

// Validates `page_ids[0 .. needed - 1]` against live XMem physical pages, coalesces consecutive section slices
// (capped at kMaxViewPages), maps each run with MapViewOfFile(FILE_MAP_WRITE), invokes `fn`, unmaps, and calls
// leonida::kernel_writes::reopen on any overlapping mapped title views in g_views.
HRESULT access_physical_pages(const uint64_t* page_ids, size_t page_count, uint16_t page_offset, size_t size,
                              PhysicalChunkFn fn, void* ctx);

}  // namespace rt::xmem
