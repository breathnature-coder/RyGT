// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <limits>
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_semaphore.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"

#include "common/assert.h"
#include "ryty_gpu/native/timeline_poll.h"

namespace Vulkan {

constexpr u64 WAIT_TIMEOUT = std::numeric_limits<u64>::max();

Semaphore::Semaphore(const Instance& instance_) : instance{instance_} {
    const vk::StructureChain semaphore_chain = {
        vk::SemaphoreCreateInfo{},
        vk::SemaphoreTypeCreateInfo{
            .semaphoreType = vk::SemaphoreType::eTimeline,
            .initialValue = 0,
        },
    };
    auto [semaphore_result, sem] =
        instance.GetDevice().createSemaphoreUnique(semaphore_chain.get());
    ASSERT_MSG(semaphore_result == vk::Result::eSuccess, "Failed to create master semaphore: {}",
               vk::to_string(semaphore_result));
    semaphore = std::move(sem);
}

Semaphore::~Semaphore() = default;

void Semaphore::Refresh() {
    // PERF-SGT-914: query the driver once. If the recorder and the submit/
    // completion threads race, merge their observations instead of re-querying
    // the Vulkan semaphore on every failed/spurious CAS.
    const auto [counter_result, counter] = instance.GetDevice().getSemaphoreCounterValue(*semaphore);
    if (counter_result == vk::Result::eErrorDeviceLost) {
        instance.LogDeviceFault(); // DIAG-206
    }
    ASSERT_MSG(counter_result == vk::Result::eSuccess,
               "Failed to get master semaphore value: {}", vk::to_string(counter_result));
    Native::PublishCompletedTick(gpu_tick, counter);
}

void Semaphore::Wait(u64 tick) {
    // No need to wait if the GPU is ahead of the tick
    if (IsFree(tick)) {
        return;
    }
    // Update the GPU tick and try again
    Refresh();
    if (IsFree(tick)) {
        return;
    }

    // If none of the above is hit, fallback to a regular wait
    const vk::SemaphoreWaitInfo wait_info = {
        .semaphoreCount = 1,
        .pSemaphores = &semaphore.get(),
        .pValues = &tick,
    };

    {
        const DeviceWaitWatch watched{"wait for GPU work", true}; // FIX-SGT-292
        while (instance.GetDevice().waitSemaphores(&wait_info, WAIT_TIMEOUT) !=
               vk::Result::eSuccess) {
        }
    }
    Refresh();
}

} // namespace Vulkan
