//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {

/**
 * Counts the copies of a value that share its content until one of them changes.
 *
 * So a copy costs the same for a short text and for a large array. Copies can
 * be used on different threads, as if they had nothing in common.
 */
class Counted {
public:
    void addOwner() { m_owners.fetch_add(1, std::memory_order_relaxed); }
    /// Gives whether this was the last owner.
    [[nodiscard]] auto removeOwner() -> bool {
        // The only owner needs no locked instruction, which takes longer than all the rest.
        return !isShared() || m_owners.fetch_sub(1, std::memory_order_acq_rel) == 1;
    }
    [[nodiscard]] auto isShared() const -> bool { return m_owners.load(std::memory_order_acquire) != 1; }

private:
    std::atomic<std::uint32_t> m_owners = 1;
};

/// What the copies share.
template<typename T>
struct Box final : Counted {
    explicit Box(T value)
    : content(std::move(value)) {}
    T content;
};

/// Bytes that the heap adds to each block, roughly.
inline constexpr std::size_t kBlockMemory = 16;
/// Bytes of a box, without what its content allocates.
template<typename T>
inline constexpr std::size_t kBoxMemory = sizeof(Box<T>) + kBlockMemory;

} // namespace fbide::script
