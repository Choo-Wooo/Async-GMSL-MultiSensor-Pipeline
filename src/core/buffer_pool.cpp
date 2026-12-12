#include "sv/buffer_pool.hpp"

#include <limits>
#include <stdexcept>

namespace sv {

PoolState::PoolState(std::size_t slots, std::size_t slot_bytes) {
    if (!slots || !slot_bytes || slots > storage.max_size() || slots > free_indices.max_size() ||
        slot_bytes > std::vector<std::uint8_t>{}.max_size() ||
        slots > std::numeric_limits<std::size_t>::max() / slot_bytes) {
        throw std::invalid_argument("invalid buffer pool dimensions");
    }

    // Storage never moves after construction. Returning a slot cannot allocate.
    storage.reserve(slots);
    free_indices.reserve(slots);
    for (std::size_t i = 0; i < slots; ++i) {
        storage.emplace_back(slot_bytes);
        free_indices.push_back(i);
    }
}

void PoolState::release_slot(std::size_t index) noexcept {
    std::lock_guard<std::mutex> lock(mutex);
    free_indices.push_back(index);
}

void ReturnSlot::operator()(Slot* slot) const noexcept {
    if (slot) owner->release_slot(index);
}

BufferPool::BufferPool(std::size_t slots, std::size_t slot_bytes)
    : state_(std::make_shared<PoolState>(slots, slot_bytes)) {}

BufferLease BufferPool::try_acquire() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->free_indices.empty()) return {};
    const auto index = state_->free_indices.back();
    state_->free_indices.pop_back();
    return BufferLease(&state_->storage[index], ReturnSlot{state_, index});
}

std::size_t BufferPool::available() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->free_indices.size();
}

std::size_t BufferPool::capacity() const noexcept {
    return state_->storage.size();
}

} // namespace sv
