// xg_xs.dll: console texture layout library (XGCreateTextureComputer, XGSuggestSwizzleMode).
// Implements XGSuggestSwizzleMode and a real TextureComputer with GetResourceLayout (slot 2),
// GetTexelElementOffsetBytes (slot 6), CopyIntoSubresource (slot 8), CopyFromSubresource (slot 9),
// and GetResourceTiling (slot 10).
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "shims.h"

namespace {

constexpr HRESULT kNotImpl = static_cast<HRESULT>(rt::shims::kENotImpl);
constexpr size_t kSlots = 32;
constexpr uint32_t kSwizzled = 0x100;
constexpr uint32_t kRowMajor = 1;
constexpr uint32_t kAllowRenderTarget = 1;
constexpr uint32_t kAllowDepthStencil = 2;
constexpr uint32_t kTexture1D = 2;
constexpr uint32_t kTexture2D = 3;
constexpr uint32_t kTexture3D = 4;
constexpr size_t kMaxMips = 15;
constexpr uint64_t kTile64K = 64ull << 10;

struct ResourceDesc {
    uint32_t dimension;
    uint64_t alignment;
    uint64_t width;
    uint32_t height;
    uint16_t depth_or_array;
    uint16_t mips;
    uint32_t format;
    uint32_t samples;
    uint32_t quality;
    uint32_t layout;
    uint32_t flags;
};
static_assert(sizeof(ResourceDesc) == 0x38, "ResourceDesc must match D3D12_RESOURCE_DESC");

struct MipOut {
    uint64_t size;
    uint64_t offset;
    uint64_t slice_size;
    uint32_t pitch_texels;
    uint32_t pitch_bytes;
    uint32_t alignment;
    uint32_t padded[3];
    uint32_t elements[2];
    uint32_t texels[2];
    uint32_t depth_or_array;
    uint32_t samples;
    uint32_t swizzle;
    uint64_t bank_rotation[2];
    uint32_t slice_depth;
    uint32_t in_tail;
    uint32_t tail_position;
};
static_assert(sizeof(MipOut) == 0x70, "MipOut must be 0x70 bytes");

struct PlaneOut {
    uint32_t usage;
    uint64_t size;
    uint64_t slice_size;
    uint64_t offset;
    uint64_t alignment;
    uint32_t element_bytes;
    uint32_t standard_mips;
    uint32_t tail_mips;
    MipOut mips[kMaxMips];
};
static_assert(sizeof(PlaneOut) == 0x6c8, "PlaneOut must be 0x6c8 bytes");

struct LayoutOut {
    uint64_t size;
    uint64_t alignment;
    uint32_t mips;
    uint32_t planes;
    PlaneOut plane[4];
    uint32_t dimension;
};
static_assert(sizeof(LayoutOut) == 0x1b40, "LayoutOut must be 0x1b40 bytes");

struct PackedMips {
    uint8_t standard;
    uint8_t packed;
    uint32_t tiles;
    uint32_t start;
};

struct SubresourceTiling {
    uint32_t width;
    uint16_t height;
    uint16_t depth;
    uint32_t start;
};

struct FormatLayoutInfo {
    uint32_t block;
    uint32_t element_bytes;
    bool has_stencil;
};

FormatLayoutInfo format_info(uint32_t f) {
    if (f >= 1 && f <= 4) return {1, 16, false};        // R32G32B32A32
    if (f >= 5 && f <= 8) return {1, 12, false};        // R32G32B32
    if (f >= 9 && f <= 18) return {1, 8, false};        // R16G16B16A16, R32G32
    if (f >= 19 && f <= 22) return {1, 4, true};        // R32G8X24 (depth 4B + stencil 1B)
    if (f >= 23 && f <= 43) return {1, 4, false};       // R10G10B10A2..R32
    if (f >= 44 && f <= 47) return {1, 4, true};        // R24G8 (depth 4B + stencil 1B)
    if (f >= 48 && f <= 59) return {1, 2, false};       // R8G8, R16
    if (f >= 60 && f <= 65) return {1, 1, false};       // R8, A8
    if (f == 67) return {1, 4, false};                  // R9G9B9E5
    if (f >= 70 && f <= 72) return {4, 8, false};       // BC1
    if (f >= 73 && f <= 78) return {4, 16, false};      // BC2, BC3
    if (f >= 79 && f <= 81) return {4, 8, false};       // BC4
    if (f >= 82 && f <= 84) return {4, 16, false};      // BC5
    if (f == 85 || f == 86 || f == 115) return {1, 2, false};  // B5G6R5, B5G5R5A1, B4G4R4A4
    if (f >= 87 && f <= 93) return {1, 4, false};       // B8G8R8A8/X8
    if (f >= 94 && f <= 99) return {4, 16, false};      // BC6H, BC7
    if (f == 116 || f == 117) return {1, 4, false};     // R10G10B10_7E3/6E4_A2
    if (f >= 118 && f <= 120) return {1, 2, true};      // D16_UNORM_S8_UINT
    return {1, 4, false};
}

uint32_t suggested_swizzle(const ResourceDesc& d) {
    if (d.dimension == kTexture1D) return 0;          // LINEAR
    if (d.flags & kAllowDepthStencil) return 0x18;    // SW_64KB_Z_X
    if (d.flags & kAllowRenderTarget) return 0x1B;    // SW_64KB_R_X
    return 0x05;                                      // SW_4KB_S
}

uint64_t align_up(uint64_t v, uint64_t a) {
    return a ? ((v + a - 1) & ~(a - 1)) : v;
}

uint64_t swizzle_alignment(uint32_t sw) {
    if (sw == 0) return 256;
    if (sw >= 0x04 && sw <= 0x07) return 4096;
    if (sw >= 0x08) return kTile64K;
    return 256;
}

struct Computer {
    const void* const* vtable;
    std::atomic<uint32_t> refs{1};
    ResourceDesc desc{};
    uint32_t swizzle = 0;
    uint32_t mips = 1;
    uint32_t block = 1;
    LayoutOut layout{};
};

void build_layout(Computer& c) {
    std::memset(&c.layout, 0, sizeof(c.layout));
    const ResourceDesc& d = c.desc;
    const FormatLayoutInfo fi = format_info(d.format);
    c.block = fi.block;
    const uint32_t w0 = static_cast<uint32_t>(std::max<uint64_t>(1, d.width));
    const uint32_t h0 = std::max<uint32_t>(1, d.height);
    const uint32_t d0 = std::max<uint32_t>(1, d.depth_or_array);
    const bool is_3d = d.dimension == kTexture3D;
    const uint32_t array_slices = is_3d ? 1u : d0;
    uint32_t max_dim = std::max(w0, h0);
    if (is_3d) max_dim = std::max(max_dim, d0);
    uint32_t full_mips = 1;
    for (uint32_t v = max_dim; v > 1; v >>= 1) ++full_mips;
    c.mips = d.mips == 0 ? full_mips : std::min<uint32_t>(d.mips, full_mips);
    c.mips = std::clamp<uint32_t>(c.mips, 1u, static_cast<uint32_t>(kMaxMips));

    const uint64_t plane_align = swizzle_alignment(c.swizzle);
    const uint32_t num_planes = fi.has_stencil ? 2u : 1u;
    const uint32_t samples = std::max<uint32_t>(1u, d.samples);

    uint64_t total_offset = 0;
    for (uint32_t p = 0; p < num_planes; ++p) {
        PlaneOut& po = c.layout.plane[p];
        const bool is_stencil = (p == 1);
        const uint32_t bpe = is_stencil ? 1u : fi.element_bytes;
        const bool is_depth = (d.flags & kAllowDepthStencil) != 0 && (num_planes > 1 || c.mips == 1);
        po.usage = is_stencil ? 8u : (is_depth ? 7u : 1u);
        po.offset = align_up(total_offset, plane_align);
        po.alignment = plane_align;
        po.element_bytes = bpe;
        po.standard_mips = c.mips;
        po.tail_mips = 0;

        uint64_t slice_offset = 0;
        for (uint32_t m = 0; m < c.mips; ++m) {
            MipOut& mo = po.mips[m];
            const uint32_t tw = std::max(1u, w0 >> m);
            const uint32_t th = std::max(1u, h0 >> m);
            const uint32_t td = is_3d ? std::max(1u, d0 >> m) : array_slices;
            const uint32_t ew = (tw + fi.block - 1) / fi.block;
            const uint32_t eh = (th + fi.block - 1) / fi.block;
            const uint32_t pitch_bytes = static_cast<uint32_t>(align_up(uint64_t(ew) * bpe, 256));
            const uint32_t pitch_elems = pitch_bytes / bpe;
            const uint64_t mip_slice = uint64_t(pitch_bytes) * eh * samples;
            const uint64_t mip_size = align_up(mip_slice * (is_3d ? td : 1u), 256);

            mo.offset = slice_offset;
            mo.slice_size = mip_slice;
            mo.size = mip_size;
            mo.pitch_texels = pitch_elems * fi.block;
            mo.pitch_bytes = pitch_bytes;
            mo.alignment = static_cast<uint32_t>(plane_align);
            mo.padded[0] = pitch_elems;
            mo.padded[1] = eh;
            mo.padded[2] = td;
            mo.elements[0] = ew;
            mo.elements[1] = eh;
            mo.texels[0] = tw;
            mo.texels[1] = th;
            mo.depth_or_array = td;
            mo.samples = samples;
            mo.swizzle = c.swizzle;
            mo.slice_depth = 1;
            mo.in_tail = 0;
            mo.tail_position = 0;
            slice_offset += mip_size;
        }
        po.slice_size = align_up(slice_offset, plane_align);
        po.size = align_up(po.slice_size * array_slices, plane_align);
        total_offset = po.offset + po.size;
    }

    c.layout.size = align_up(total_offset, plane_align);
    c.layout.alignment = plane_align;
    c.layout.mips = c.mips;
    c.layout.planes = num_planes;
    c.layout.dimension = d.dimension;
}

void warn_once(std::atomic<bool>& warned, const char* what, int slot, const void* caller) {
    if (warned.exchange(true, std::memory_order_relaxed)) return;
    char name[64];
    if (slot < 0) std::snprintf(name, sizeof(name), "%s", what);
    else std::snprintf(name, sizeof(name), "%s%d", what, slot);
    std::fprintf(stderr, "[rt] xg_xs: %s: unimplemented (caller %s, logged once)\n",
                 name, rt::shims::module_offset(reinterpret_cast<uint64_t>(caller)).c_str());
}

ULONG __stdcall computer_add_ref(Computer* self) {
    return self ? self->refs.fetch_add(1, std::memory_order_relaxed) + 1 : 0;
}

ULONG __stdcall computer_release(Computer* self) {
    if (!self) return 0;
    const uint32_t left = self->refs.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (left == 0) delete self;
    return left;
}

HRESULT __stdcall computer_get_layout(Computer* self, LayoutOut* out) {
    if (!self || !out) return E_INVALIDARG;
    *out = self->layout;
    return S_OK;
}

uint64_t __stdcall computer_element_offset(Computer* self, uint32_t plane, uint32_t mip, uint64_t x, uint32_t y,
                                           uint32_t z, uint32_t /*sample*/, uint32_t* bit) {
    if (bit) *bit = 0;
    if (!self || plane >= self->layout.planes || mip >= self->mips) return 0;
    const PlaneOut& po = self->layout.plane[plane];
    const MipOut& mo = po.mips[mip];
    const bool is_3d = self->desc.dimension == kTexture3D;
    const uint64_t slice_off = is_3d ? (uint64_t(z) * mo.slice_size) : (uint64_t(z) * po.slice_size);
    return po.offset + slice_off + mo.offset + uint64_t(y) * mo.pitch_bytes + x * po.element_bytes;
}

HRESULT __stdcall computer_copy_into(Computer* self, uint8_t* tiled, uint32_t plane, uint32_t subresource,
                                     const uint8_t* linear, uint32_t row_pitch, uint32_t depth_pitch) {
    if (!self || !tiled || !linear || plane >= self->layout.planes) return E_INVALIDARG;
    const uint32_t mip = subresource % self->mips;
    const uint32_t slice = subresource / self->mips;
    const PlaneOut& po = self->layout.plane[plane];
    const MipOut& mo = po.mips[mip];
    const bool is_3d = self->desc.dimension == kTexture3D;
    const uint32_t depths = is_3d ? mo.depth_or_array : 1u;
    const uint32_t copy_bytes = std::min<uint32_t>(mo.elements[0] * po.element_bytes,
                                                   std::min<uint32_t>(mo.pitch_bytes, row_pitch ? row_pitch : mo.pitch_bytes));
    uint8_t* dst_base = tiled + po.offset + (is_3d ? 0ull : uint64_t(slice) * po.slice_size) + mo.offset;
    for (uint32_t z = 0; z < depths; ++z) {
        for (uint32_t y = 0; y < mo.elements[1]; ++y) {
            const uint8_t* src = linear + uint64_t(z) * depth_pitch + uint64_t(y) * row_pitch;
            uint8_t* dst = dst_base + uint64_t(z) * mo.slice_size + uint64_t(y) * mo.pitch_bytes;
            std::memcpy(dst, src, copy_bytes);
        }
    }
    return S_OK;
}

HRESULT __stdcall computer_copy_from(Computer* self, uint8_t* linear, uint32_t plane, uint32_t subresource,
                                     uint32_t /*sample*/, const uint8_t* tiled, uint32_t row_pitch,
                                     uint32_t depth_pitch) {
    if (!self || !tiled || !linear || plane >= self->layout.planes) return E_INVALIDARG;
    const uint32_t mip = subresource % self->mips;
    const uint32_t slice = subresource / self->mips;
    const PlaneOut& po = self->layout.plane[plane];
    const MipOut& mo = po.mips[mip];
    const bool is_3d = self->desc.dimension == kTexture3D;
    const uint32_t depths = is_3d ? mo.depth_or_array : 1u;
    const uint32_t copy_bytes = std::min<uint32_t>(mo.elements[0] * po.element_bytes,
                                                   std::min<uint32_t>(mo.pitch_bytes, row_pitch ? row_pitch : mo.pitch_bytes));
    const uint8_t* src_base = tiled + po.offset + (is_3d ? 0ull : uint64_t(slice) * po.slice_size) + mo.offset;
    for (uint32_t z = 0; z < depths; ++z) {
        for (uint32_t y = 0; y < mo.elements[1]; ++y) {
            const uint8_t* src = src_base + uint64_t(z) * mo.slice_size + uint64_t(y) * mo.pitch_bytes;
            uint8_t* dst = linear + uint64_t(z) * depth_pitch + uint64_t(y) * row_pitch;
            std::memcpy(dst, src, copy_bytes);
        }
    }
    return S_OK;
}

HRESULT __stdcall computer_get_tiling(Computer* self, uint32_t* tiles, PackedMips* packed, uint32_t (*shape)[3],
                                      uint32_t* count, uint32_t first, SubresourceTiling* out) {
    if (!self) return E_INVALIDARG;
    const PlaneOut& po = self->layout.plane[0];
    if (po.alignment != kTile64K) return E_FAIL;
    if (self->desc.dimension == kTexture3D) return kNotImpl;

    const uint32_t bpe = std::max<uint32_t>(1u, po.element_bytes);
    const uint32_t elems_per_tile = static_cast<uint32_t>(kTile64K / bpe);
    uint32_t tw = 1, th = 1;
    while (tw * th < elems_per_tile) {
        if (tw <= th) tw *= 2;
        else th *= 2;
    }
    if (shape) {
        (*shape)[0] = tw * self->block;
        (*shape)[1] = th * self->block;
        (*shape)[2] = 1;
    }

    // Standard mips are those at least one 64 KiB tile wide and tall; smaller mips go into the packed mip tail.
    uint32_t standard = 0;
    while (standard < self->mips && standard < 6u) {
        const MipOut& mo = po.mips[standard];
        if (mo.elements[0] < tw || mo.elements[1] < th) break;
        ++standard;
    }
    const uint32_t tail_mips = self->mips - standard;
    const uint32_t tail_tiles = tail_mips > 0 ? 1u : 0u;

    uint32_t slice_tiles = tail_tiles;
    uint32_t mip_tile_start[kMaxMips] = {};
    uint32_t mip_tw[kMaxMips] = {};
    uint32_t mip_th[kMaxMips] = {};
    for (uint32_t m = 0; m < standard; ++m) {
        const MipOut& mo = po.mips[m];
        mip_tw[m] = std::max<uint32_t>(1u, (mo.elements[0] + tw - 1) / tw);
        mip_th[m] = std::max<uint32_t>(1u, (mo.elements[1] + th - 1) / th);
        mip_tile_start[m] = slice_tiles;
        slice_tiles += mip_tw[m] * mip_th[m];
    }
    const uint32_t slices = std::max<uint32_t>(1u, self->desc.depth_or_array);
    if (tiles) *tiles = slice_tiles * slices;
    if (packed) {
        packed->standard = static_cast<uint8_t>(standard);
        packed->packed = static_cast<uint8_t>(tail_mips);
        packed->tiles = tail_tiles;
        packed->start = 0;
    }
    if (count) {
        const uint32_t listed_slices = tail_mips > 0 ? std::min<uint32_t>(slices, 2u) : slices;
        const uint32_t total_subs = standard * listed_slices;
        const uint32_t avail = total_subs > first ? (total_subs - first) : 0u;
        const uint32_t wanted = std::min<uint32_t>(avail, *count);
        for (uint32_t i = 0; i < wanted && out; ++i) {
            const uint32_t idx = first + i;
            const uint32_t slice = standard ? (idx / standard) : 0u;
            const uint32_t mip = standard ? (idx % standard) : 0u;
            if (tail_mips > 0 && slice > 0) {
                out[i] = {0, 0, 0, 0};
            } else {
                out[i].width = mip_tw[mip];
                out[i].height = static_cast<uint16_t>(mip_th[mip]);
                out[i].depth = 1;
                out[i].start = slice * slice_tiles + mip_tile_start[mip];
            }
        }
        *count = wanted;
    }
    return S_OK;
}

template <size_t Slot>
HRESULT __stdcall computer_slot(void*) {
    static std::atomic<bool> warned{false};
    warn_once(warned, "texture computer slot ", static_cast<int>(Slot), _ReturnAddress());
    return kNotImpl;
}

template <size_t... Slot>
constexpr auto make_vtable(std::index_sequence<Slot...>) {
    return std::array<void*, sizeof...(Slot)>{
        (Slot == 0    ? reinterpret_cast<void*>(&computer_add_ref)
         : Slot == 1  ? reinterpret_cast<void*>(&computer_release)
         : Slot == 2  ? reinterpret_cast<void*>(&computer_get_layout)
         : Slot == 6  ? reinterpret_cast<void*>(&computer_element_offset)
         : Slot == 8  ? reinterpret_cast<void*>(&computer_copy_into)
         : Slot == 9  ? reinterpret_cast<void*>(&computer_copy_from)
         : Slot == 10 ? reinterpret_cast<void*>(&computer_get_tiling)
                      : reinterpret_cast<void*>(&computer_slot<Slot>))...};
}

const auto kVtable = make_vtable(std::make_index_sequence<kSlots>{});

HRESULT __stdcall XGCreateTextureComputer(const ResourceDesc* desc, void** out) {
    if (!desc || !out) return E_INVALIDARG;
    *out = nullptr;
    if (desc->dimension != kTexture1D && desc->dimension != kTexture2D && desc->dimension != kTexture3D)
        return E_INVALIDARG;
    uint32_t sw = 0;
    if (desc->layout == 0) sw = suggested_swizzle(*desc);
    else if (desc->layout == kRowMajor) sw = 0;
    else if ((desc->layout & ~0xffu) == kSwizzled) sw = desc->layout & 0xffu;
    else return E_INVALIDARG;

    auto* c = new Computer{kVtable.data(), {1}, *desc, sw, 1, 1, {}};
    build_layout(*c);
    *out = c;
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true, std::memory_order_relaxed)) {
        std::fprintf(stderr, "[rt] xg_xs: XGCreateTextureComputer active (first: %llux%u fmt=%u sw=0x%x size=%llu)\n",
                     static_cast<unsigned long long>(desc->width), desc->height, desc->format, sw,
                     static_cast<unsigned long long>(c->layout.size));
    }
    return S_OK;
}

HRESULT __stdcall XGSuggestSwizzleMode(const ResourceDesc* desc, uint32_t /*flags*/, uint32_t* mode) {
    if (!desc || !mode) return E_INVALIDARG;
    *mode = kSwizzled | suggested_swizzle(*desc);
    return S_OK;
}

}  // namespace

SHIM_TABLE(xg_xs,
    {"xg_xs.dll", "XGCreateTextureComputer", reinterpret_cast<void*>(&XGCreateTextureComputer)},
    {"xg_xs.dll", "XGSuggestSwizzleMode", reinterpret_cast<void*>(&XGSuggestSwizzleMode)},
);
