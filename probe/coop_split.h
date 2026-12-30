#pragma once

#include "coop_camera_view.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace coop_split {

enum class Mode : unsigned { Dynamic, Horizontal, Vertical };
inline constexpr std::array<const char*, 3> keys{"dynamic", "horizontal", "vertical"};
inline constexpr std::array<const char*, 3> labels{"Dynamic", "Horizontal", "Vertical"};
inline constexpr auto setting = "camera_layout";

inline Mode parse(std::string_view value) {
    for (unsigned i = 0; i < keys.size(); ++i)
        if (value == keys[i]) return static_cast<Mode>(i);
    return Mode::Dynamic;
}

struct Rect {
    unsigned x, y, width, height;
};

// Slots are permanent player numbers, even if e.g. P2 leaves before P3.
struct Layout {
    Mode mode{};
    unsigned mask{};

    bool valid() const {
        return (mode == Mode::Horizontal || mode == Mode::Vertical) && (mask & 1) && mask > 1 && mask < 16;
    }

    unsigned after(unsigned slot) const {
        do { slot = (slot + 1) % 4; } while (!(mask & (1u << slot)));
        return slot;
    }

    Rect pane(unsigned slot, unsigned width, unsigned height) const {
        unsigned count = 0, index = 0;
        for (unsigned i = 0; i < 4; ++i) {
            if (!(mask & (1u << i))) continue;
            ++count;
            if (i < slot) ++index;
        }
        const bool horizontal = mode == Mode::Horizontal;
        const bool second = count == 4 ? index >= 2 : index != 0;
        const bool subdivide = count == 4 || (count == 3 && second);
        const bool last = count == 4 ? index % 2 != 0 : index == 2;
        const unsigned x = (horizontal ? subdivide && last : second) ? width / 2 : 0;
        const unsigned y = (horizontal ? second : subdivide && last) ? height / 2 : 0;
        return {x, y, horizontal && !subdivide ? width : (x ? width - x : width / 2),
                      !horizontal && !subdivide ? height : (y ? height - y : height / 2)};
    }
};

struct Request {
    Layout layout{};
    unsigned framesPerView{1};
    CoopCameraView views[4]{}; // P1 always passes through the native gameplay camera.
};

struct Display {
    unsigned width{}, height{};
    CoopCameraView views[4]{};
};

struct Orbit {
    float yaw{}, pitch{-0.12f};

    void rotate(float right, float up, float dt, bool aiming) {
        const float speed = aiming ? 1.65f : 3.0f;
        yaw = std::remainder(yaw - right * speed * dt, 6.28318531f);
        pitch = std::clamp(pitch + up * speed * dt * .65f, -1.05f, .85f);
    }

    CoopCameraView view(float x, float y, float z, bool vehicle, bool aiming) const {
        const float s = std::sin(yaw), c = std::cos(yaw);
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        const float distance = vehicle ? 7.5f : aiming ? 2.9f : 4.6f;
        const float shoulder = vehicle ? 0.f : aiming ? .65f : .36f;
        return {{{c, s, 0, 0}, {-s * cp, c * cp, sp, 0}, {s * sp, -c * sp, cp, 0},
                 {x + s * cp * distance + c * shoulder, y - c * cp * distance + s * shoulder,
                  z + std::max(.2f, (vehicle ? 1.35f : .68f) - sp * distance), 1}},
                vehicle ? 75.f : aiming ? 56.f : 70.f};
    }
};

// The compositor takes an unscaled, centered crop. Project using the original
// vertical FOV and buffer height, then translate to the destination pane.
inline bool project(const CoopCameraView& view, Rect pane, unsigned height,
                    float x, float y, float z, float& sx, float& sy) {
    const auto dot = [&](const float* axis) {
        return (x - view.pose[3][0]) * axis[0] + (y - view.pose[3][1]) * axis[1] +
               (z - view.pose[3][2]) * axis[2];
    };
    const float depth = dot(view.pose[1]);
    if (!(depth > .05f && view.fovDegrees > 0.f && view.fovDegrees < 180.f)) return false;
    const float scale = .5f * height / (depth * std::tan(view.fovDegrees * .00872664626f));
    sx = pane.x + pane.width * .5f + scale * dot(view.pose[0]);
    sy = pane.y + pane.height * .5f - scale * dot(view.pose[2]);
    return sx >= pane.x && sx < pane.x + pane.width && sy >= pane.y && sy < pane.y + pane.height;
}

} // namespace coop_split
