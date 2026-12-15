// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <iterator>
#include <optional>
#include <span>
#include <cstddef>
#include <vector>
namespace VideoCore {
// Called with the import map locked. Return no parts on any hole or alignment error.
template<class Part, class Map, class Make>
std::optional<std::vector<Part>> PlanImportedParts(const Map& views, std::uint64_t address,
    std::uint64_t size, std::uint64_t alignment, std::uint64_t size_alignment, Make make) {
    if (!size || !alignment || !size_alignment || address > UINT64_MAX - size) return std::nullopt;
    std::vector<Part> parts;
    const auto end = address + size;
    for (auto cursor = address; cursor < end;) {
        const auto it = views.upper_bound(cursor);
        if (it == views.begin()) return std::nullopt;
        const auto& view = std::prev(it)->second;
        if (cursor < view.begin || cursor >= view.end || !view.wrapper || !view.lease) return std::nullopt;
        const auto offset = cursor - view.begin, bytes = std::min(end, view.end) - cursor;
        if (offset % alignment || bytes % size_alignment) return std::nullopt;
        parts.push_back(make(view, offset, cursor - address, bytes));
        cursor += bytes;
    }
    return parts;
}

// PERF-SGT-910: validate all requested coverage against the locked map, but
// keep GPU leases only for ranges actually read by a recorded transfer.
struct ImportedPartRequest {
    std::uint64_t address{}, size{};
    bool retain{};
};
struct ImportedPartSlice {
    std::size_t first{}, count{};
};
template<class Part>
struct ImportedPartBatch {
    std::vector<Part> parts;
    std::vector<ImportedPartSlice> slices;
    std::span<const Part> Get(std::size_t request) const {
        const auto slice = slices[request];
        return std::span<const Part>{parts}.subspan(slice.first, slice.count);
    }
};

// Called with the view map locked. Never retain iterators between calls.
// Requests may revisit earlier addresses; reuse the current iterator only
// when it actually contains the new cursor, otherwise perform a fresh lookup.
// A rejected chunk rolls back all its parts and slices.
template<class Part, class Map, class Make>
bool AppendImportedPartBatch(const Map& views, std::span<const ImportedPartRequest> requests,
    std::uint64_t alignment, std::uint64_t size_alignment, ImportedPartBatch<Part>& batch,
    Make make) {
    if (!alignment || !size_alignment) return false;
    const auto initial_parts = batch.parts.size(), initial_slices = batch.slices.size();
    const auto reject = [&] {
        batch.parts.erase(batch.parts.begin() + initial_parts, batch.parts.end());
        batch.slices.erase(batch.slices.begin() + initial_slices, batch.slices.end());
        return false;
    };
    auto cached = views.end();
    for (const auto request : requests) {
        if (!request.size || request.address > UINT64_MAX - request.size) return reject();
        const auto first = batch.parts.size();
        const auto end = request.address + request.size;
        for (auto cursor = request.address; cursor < end;) {
            if (cached == views.end() || cursor < cached->second.begin || cursor >= cached->second.end) {
                const auto upper = views.upper_bound(cursor);
                if (upper == views.begin()) return reject();
                cached = std::prev(upper);
            }
            const auto& view = cached->second;
            if (cursor < view.begin || cursor >= view.end || !view.wrapper || !view.lease) return reject();
            const auto offset = cursor - view.begin, bytes = std::min(end, view.end) - cursor;
            if (offset % alignment || bytes % size_alignment) return reject();
            if (request.retain) batch.parts.push_back(make(view, offset, cursor - request.address, bytes));
            cursor += bytes;
        }
        batch.slices.push_back({first, batch.parts.size() - first});
    }
    return true;
}
}
