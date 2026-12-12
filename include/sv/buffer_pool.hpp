#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <type_traits>
#include <vector>

namespace sv {

struct Slot {
    explicit Slot(std::size_t size) : bytes(size) {}
    [[nodiscard]] std::uint8_t* data() noexcept { return bytes.data(); }
    [[nodiscard]] const std::uint8_t* data() const noexcept { return bytes.data(); }
    [[nodiscard]] std::size_t size() const noexcept { return bytes.size(); }
    std::vector<std::uint8_t> bytes;
};

struct PoolState {
    PoolState(std::size_t slots, std::size_t slot_bytes);
    void release_slot(std::size_t index) noexcept;
    std::mutex mutex;
    std::vector<Slot> storage;
    std::vector<std::size_t> free_indices;
};

struct ReturnSlot {
    std::shared_ptr<PoolState> owner;
    std::size_t index{};
    void operator()(Slot* slot) const noexcept;
};
using BufferLease = std::unique_ptr<Slot, ReturnSlot>;
static_assert(!std::is_copy_constructible_v<BufferLease>);
static_assert(!std::is_copy_assignable_v<BufferLease>);
static_assert(std::is_nothrow_move_constructible_v<BufferLease>);

class BufferPool {
public:
    BufferPool(std::size_t slots, std::size_t slot_bytes);
    BufferPool(const BufferPool&) = delete;
    BufferPool& operator=(const BufferPool&) = delete;
    [[nodiscard]] BufferLease try_acquire();
    [[nodiscard]] std::size_t available() const;
    [[nodiscard]] std::size_t capacity() const noexcept;
private:
    std::shared_ptr<PoolState> state_;
};

} // namespace sv
