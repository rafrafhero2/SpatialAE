#pragma once

#include <QtCore/QHashFunctions>
#include <QtCore/QtTypes>

#include <compare>
#include <functional>

namespace spatialae::scene {

// Stable identity of a scene object.
//
// Assigned by SceneData from a monotonic counter that is saved with the scene,
// so an id is never reused, not even after the object is deleted or the scene
// is reloaded. A stale id therefore always fails lookups instead of silently
// pointing at a different object. Names are display data and never identity.
// The value 0 is "no object".
struct ObjectId
{
    quint64 value = 0;

    constexpr ObjectId() = default;
    constexpr explicit ObjectId(quint64 v) : value(v) {}

    [[nodiscard]] constexpr bool isValid() const { return value != 0; }
    constexpr auto operator<=>(const ObjectId &) const = default;
};

inline size_t qHash(ObjectId id, size_t seed = 0) noexcept
{
    return ::qHash(id.value, seed);
}

struct ObjectIdHash
{
    size_t operator()(ObjectId id) const noexcept { return std::hash<quint64>{}(id.value); }
};

} // namespace spatialae::scene
