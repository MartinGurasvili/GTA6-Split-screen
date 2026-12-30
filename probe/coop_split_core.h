#pragma once

#include "coop_split.h"
#include <atomic>
#include <mutex>

namespace coop_split {

// Advance only when the game publishes its main viewport. Repeated
// presents reuse the assembled picture without overwriting another pane.
struct Frame {
    std::uint64_t generation{}, serial{};
    unsigned slot{};
    CoopCameraView view{};
};

struct Session {
    Request request{};
    Display display{};
    std::uint64_t generation{}, requestedAt{}, presentedAt{}, appliedAt{}, serial{}, copied{};
    Frame history[4]{};
    unsigned nextSlot{}, filled{};
    bool failed{};

    void reset() {
        const auto nextGeneration = generation + 1;
        *this = {};
        generation = nextGeneration;
    }

    void publish(const Request& next, std::uint64_t now) {
        if (request.layout.mode != next.layout.mode || request.layout.mask != next.layout.mask ||
            request.delay != next.delay || now - requestedAt > 500 || stalled(now)) reset();
        request = next;
        requestedAt = now;
    }

    bool fresh(std::uint64_t now) const {
        return request.layout.valid() && !failed && now - requestedAt <= 500;
    }

    Frame begin(std::uint64_t now) const {
        if (!fresh(now) || !presentedAt || now - presentedAt > 500) return {};
        return {generation, serial + 1, nextSlot, request.views[nextSlot]};
    }

    void applied(const Frame& frame, std::uint64_t now) {
        if (frame.generation != generation || frame.serial != serial + 1) return;
        history[frame.serial % 4] = frame;
        appliedAt = now;
        serial = frame.serial;
        nextSlot = request.layout.after(frame.slot);
    }

    bool stalled(std::uint64_t now) const {
        return serial && now - appliedAt > 500;
    }

    Frame capture() const {
        if (serial <= request.delay || serial - request.delay == copied) return {};
        return history[(serial - request.delay) % 4];
    }

    void captured(const Frame& frame) {
        if (frame.generation != generation || !frame.serial) return;
        display.views[frame.slot] = frame.view;
        copied = frame.serial;
        filled |= 1u << frame.slot;
    }

    bool complete() const { return filled && filled == request.layout.mask; }
};

inline std::mutex splitMutex;
inline Session session;
inline std::atomic<bool> requested{false};

inline void stop() {
    std::lock_guard lock(splitMutex);
    session.reset();
    requested.store(false);
}

} // namespace coop_split
