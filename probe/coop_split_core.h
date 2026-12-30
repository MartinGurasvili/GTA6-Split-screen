#pragma once

#include "coop_split.h"
#include <atomic>
#include <mutex>

namespace coop_split {

// The game can be building frame N+2 when DXGI presents N. Never use
// the current camera, frame parity or an assumed latency to label pixels.
struct Frame {
    std::uint64_t generation{}, serial{};
    unsigned slot{};
    CoopCameraView view{};
};

// Mirror the host's frame-heap flip -> render post -> submit origin ->
// actual presentation handoffs. Empty entries matter: a loading frame
// must occupy its place in the queue. Keep this queue across layout resets.
struct FramePipe {
    Frame built{}, submitting{};
    std::array<Frame, 4> posted{}; // same bound as larp-gpu/reflex.rs
    unsigned head{}, count{};
    bool overflow{};

    void flip(const Frame& frame) {
        // A second heap flip without a new camera in the same game tick
        // must not erase the ticket still waiting for the render thread.
        if (frame.serial) built = frame;
    }

    void post(std::uint64_t token) {
        const Frame frame = built;
        built = {};
        // Only a new token will have a matching submit origin event.
        if (token) return;
        if (count == posted.size()) {
            overflow = true;
            posted = {};
            return;
        }
        posted[(head + count++) % posted.size()] = frame;
    }

    void submit() {
        submitting = {};
        if (!count) return;
        submitting = posted[head];
        head = (head + 1) % posted.size();
        --count;
    }

    Frame present() {
        const auto frame = submitting;
        submitting = {};
        return frame;
    }
};

struct Session {
    Request request{};
    Display display{};
    std::uint64_t generation{}, requestedAt{}, presentedAt{}, appliedAt{}, serial{}, capturedSerial{};
    Frame pending{};
    unsigned nextSlot{}, filled{}, held{};
    std::uint64_t statsSince{};
    std::uint64_t updatedAt[4]{};
    unsigned presents{}, updates[4]{};
    bool failed{};

    void reset() {
        const auto nextGeneration = generation + 1;
        *this = {};
        generation = nextGeneration;
    }

    void publish(const Request& next, std::uint64_t now) {
        if (request.layout.mode != next.layout.mode || request.layout.mask != next.layout.mask ||
            request.framesPerView != next.framesPerView || now - requestedAt > 500 || stalled(now)) reset();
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
        if (frame.generation != generation || frame.serial != serial + 1 || frame.slot != nextSlot) return;
        pending = frame;
        appliedAt = now;
        serial = frame.serial;
    }

    bool stalled(std::uint64_t now) const {
        return serial && now - appliedAt > 500;
    }

    Frame finishBuild() {
        const auto frame = pending;
        pending = {};
        if (frame.serial && ++held >= request.framesPerView) {
            nextSlot = request.layout.after(frame.slot);
            held = 0;
        }
        return frame;
    }

    bool capture(const Frame& frame, std::uint64_t now) {
        if (frame.generation != generation || frame.serial <= capturedSerial ||
            frame.serial > serial || frame.slot >= 4 || !(request.layout.mask & (1u << frame.slot))) return false;
        capturedSerial = frame.serial;
        display.views[frame.slot] = frame.view;
        updatedAt[frame.slot] = now;
        ++updates[frame.slot];
        filled |= 1u << frame.slot;
        return true;
    }

    bool complete() const { return filled && filled == request.layout.mask; }
    bool captureStalled(std::uint64_t now) const {
        for (unsigned slot = 0; slot < 4; ++slot)
            if ((filled & (1u << slot)) && now - updatedAt[slot] > 1500) return true;
        return false;
    }
};

inline std::mutex splitMutex;
inline Session session;
inline FramePipe pipe;
inline thread_local Frame presenting;
inline bool hostTracking{};
inline std::atomic<bool> requested{false};

// Host ABI v1. Keep the tag on the thread entering DXGI until it is
// consumed by the overlay or the host retires an abandoned present.
inline void frameEvent(unsigned stage, std::uint64_t token) noexcept {
    if (stage == 5) { presenting = {}; return; }
    std::lock_guard lock(splitMutex);
    switch (stage) {
    case 0: hostTracking = token == 1; break;
    case 1: pipe.flip(session.finishBuild()); break;
    case 2:
        pipe.post(token);
        if (pipe.overflow) {
            session.failed = true;
            pipe = {};
        }
        break;
    case 3: pipe.submit(); break;
    case 4: presenting = pipe.present(); break;
    }
}

inline void stop() {
    std::lock_guard lock(splitMutex);
    session.reset();
    requested.store(false);
}

} // namespace coop_split
