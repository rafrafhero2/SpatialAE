#pragma once

#include <algorithm>
#include <cmath>

// Movement for the setup window. Everything is a function of real time, so
// it looks the same at 60 and at 240 frames per second.
namespace spatialae::setup {

// A value on a spring: it keeps its speed when the target changes midway, so
// nothing ever jumps. damping = 2 * sqrt(stiffness) is the fastest without
// overshoot; less swings a little.
struct Spring
{
    float value = 0, target = 0, velocity = 0;

    void step(float dt, float stiffness, float damping)
    {
        const int parts = std::max(1, static_cast<int>(std::ceil(dt * 480.0f)));
        const float h = dt / static_cast<float>(parts);
        for (int i = 0; i < parts; ++i) {
            velocity += (stiffness * (target - value) - damping * velocity) * h;
            value += velocity * h;
        }
        if (still())
            snap();
    }
    void snap() { value = target, velocity = 0; }
    [[nodiscard]] bool still() const { return std::abs(target - value) < 0.0005f && std::abs(velocity) < 0.005f; }
};

inline float clamp01(float t) { return std::clamp(t, 0.0f, 1.0f); }
inline float easeOut(float t)
{
    const float left = 1.0f - clamp01(t);
    return 1.0f - left * left * left;
}

} // namespace spatialae::setup
