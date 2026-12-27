#pragma once

// The script that makes an extruded shape layer from an image's shapes
// (ae.applyEdits "createLayer", kind "extrusion"). The C SDK has no call that
// sets a comp's renderer, and none that adds a shape group's paths in one
// go; After Effects' scripting has both, so the Bridge runs this fixed
// script (AEGP_ExecuteScript). The request only fills in numbers, checked
// here, and names, escaped here: it never supplies script text.
//
// No SDK types here: tested without After Effects.

#include "Json.h"

#include <cstdint>
#include <string>

namespace spatialae::bridge {

// The new layer's Y Rotation expression with "ownRotationY": the spin is
// added to the property's own value, so that value may still be written.
inline constexpr const char *kSpinOnOwnRotation =
    "value + time * effect(\"Spin Speed (deg/sec)\")(\"Slider\");";

struct ShapeScript
{
    std::string script; // ASCII; empty when refused
    std::string error;  // "path: why"
    double depth = 0.0;
};

// `shape`: {"groups": [{"name", "color": [r, g, b], "paths": [[x, y, ...]]}],
// "depth", "bevel", "spin", "strokeWidth"?, "ownRotationY"?}. `name`: UTF-8.
// `aboveLayer`: the layer the new one goes right above, 0 for the top.
ShapeScript buildShapeScript(const ipc::Json &shape, const std::string &name, std::int64_t compId,
                             std::int64_t aboveLayer);

struct ShapeScriptResult
{
    std::int64_t layerId = 0;
    std::string error; // what After Effects said, when it failed
};
// Reads what the script returned: "OK:<layer id>" or "ERROR:<why>".
ShapeScriptResult readShapeScriptResult(const std::string &text);

} // namespace spatialae::bridge
