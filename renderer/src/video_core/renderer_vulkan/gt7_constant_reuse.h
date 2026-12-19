// SPDX-License-Identifier: GPL-2.0-or-later
// PERF-GT7-929: immutable small constants in one GT7 command stream.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Vulkan {

template <class Binding>
class Gt7ConstantReuse {
public:
    static constexpr std::size_t MaxBytes = 4096;

    // Keep one-off ranges on the original path. Only the second reference
    // captures a CPU shadow. Each subsequent hit proves ALL bytes still match.
    // A missing answer always means "take the original snapshot".
    template <class Readable, class Equal, class Capture, class Upload>
    std::optional<Binding> Try(std::uint64_t list, std::uint64_t address, std::size_t size,
                               Readable readable, Equal equal, Capture capture, Upload upload) {
        if (!list || !address || !size || size > MaxBytes) {
            return std::nullopt;
        }
        const auto index = ((address ^ size) * 0x9e3779b97f4a7c15ULL) >> 58;
        auto& slot = slots[index];
        if (slot.list != list || slot.address != address || slot.size != size) {
            slot = {list, address, size, std::nullopt};
            return std::nullopt;
        }
        if (!readable()) {
            slot.binding.reset();
            return std::nullopt;
        }
        auto* bytes = shadows[index].bytes;
        if (slot.binding) {
            bool match = false;
            if (!equal(bytes, match)) {
                slot.binding.reset();
                return std::nullopt;
            }
            if (match) {
                return slot.binding;
            }
            slot.binding.reset();
        }
        // A guarded capture can modify a prefix and then fail. Never reuse it.
        // Upload from the shadow, avoiding a second read of mutable guest bytes.
        if (capture(bytes)) {
            slot.binding = upload(bytes);
        }
        return slot.binding;
    }

private:
    struct Slot {
        std::uint64_t list{}, address{};
        std::size_t size{};
        std::optional<Binding> binding;
    };
    // Offset adjacent shadows by one extra cache line to spread aligned constants.
    struct alignas(64) Shadow {
        unsigned char bytes[MaxBytes + 64];
    };
    std::array<Slot, 64> slots{};
    std::array<Shadow, 64> shadows;
};

} // namespace Vulkan
