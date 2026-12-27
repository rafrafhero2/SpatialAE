#include "ShapeScript.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace spatialae::bridge {

namespace {

using ipc::Json;

constexpr std::size_t kMaxGroups = 2, kMaxPaths = 400, kMaxPoints = 12000;
constexpr double kMaxCoordinate = 1.0e6;

struct Refused : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

double number(const Json &j, double lo, double hi, const std::string &path)
{
    const double v = j.isNumber() ? j.asNumber() : std::nan("");
    if (!std::isfinite(v) || v < lo || v > hi)
        throw Refused(path + ": must be a number from " + std::to_string(lo) + " to " + std::to_string(hi));
    return v;
}

std::string text(double v)
{
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, "%.6g", v);
    return buffer;
}

// A string literal in plain ASCII: everything but letters, digits and a few
// harmless signs as \uXXXX, so no name can end the literal.
std::string literal(const std::string &utf8)
{
    std::string out = "\"";
    const auto unit = [&](unsigned v) {
        char buffer[8];
        std::snprintf(buffer, sizeof buffer, "\\u%04X", v & 0xffffu);
        out += buffer;
    };
    for (std::size_t i = 0; i < utf8.size();) {
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' ||
                               c == '_' || c == '-' || c == '.';
            if (plain)
                out += static_cast<char>(c);
            else
                unit(c);
            ++i;
            continue;
        }
        const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : -1;
        if (more < 0 || i + static_cast<std::size_t>(more) >= utf8.size())
            throw Refused("name: must be valid UTF-8");
        unsigned point = c & (0x3fu >> more);
        for (int k = 1; k <= more; ++k) {
            const unsigned char d = static_cast<unsigned char>(utf8[i + static_cast<std::size_t>(k)]);
            if ((d & 0xc0) != 0x80)
                throw Refused("name: must be valid UTF-8");
            point = (point << 6) | (d & 0x3fu);
        }
        if (point > 0xffff) {
            unit(0xd800 + ((point - 0x10000) >> 10));
            unit(0xdc00 + ((point - 0x10000) & 0x3ff));
        } else {
            unit(point);
        }
        i += static_cast<std::size_t>(more) + 1;
    }
    return out + "\"";
}

// ExtendScript (ES3). `data` is written before it. The layer is built the way
// the ImageTo3D script does; what it adds: it stops when After Effects does
// not offer Advanced 3D instead of taking another renderer, checks each
// result, and removes a layer it could not finish.
constexpr const char *kBody = R"JS(
var layer = null;
try {
    var comp = app.project.itemByID(data.comp);
    if (!(comp instanceof CompItem)) { return "ERROR:the composition is gone"; }
    var advanced = "ADBE Advanced 3D", offered = false;
    for (var r = 0; r < comp.renderers.length; r++) {
        if (comp.renderers[r] === advanced) { offered = true; }
    }
    if (!offered) { return "ERROR:this After Effects does not offer the Advanced 3D renderer"; }
    if (comp.renderer !== advanced) { comp.renderer = advanced; }
    if (comp.renderer !== advanced) { return "ERROR:the composition's renderer could not be set to Advanced 3D"; }

    layer = comp.layers.addShape();
    layer.name = data.name;
    layer.threeDLayer = true;
    var root = layer.property("ADBE Root Vectors Group");
    for (var g = 0; g < data.groups.length; g++) {
        var from = data.groups[g];
        var group = root.addProperty("ADBE Vector Group");
        group.name = from.name;
        var contents = group.property("ADBE Vectors Group");
        for (var p = 0; p < from.paths.length; p++) {
            var flat = from.paths[p], points = [];
            for (var k = 0; k < flat.length; k += 2) { points.push([flat[k], flat[k + 1]]); }
            var shape = new Shape();
            shape.vertices = points;
            shape.closed = true;
            var path = contents.addProperty("ADBE Vector Shape - Group");
            path.name = "Path " + (p + 1);
            path.property("ADBE Vector Shape").setValue(shape);
        }
        var fill = contents.addProperty("ADBE Vector Graphic - Fill");
        fill.property("ADBE Vector Fill Color").setValue(from.color);
        fill.property("ADBE Vector Fill Rule").setValue(2);
        if (g === 0 && data.stroke > 0) {
            var stroke = contents.addProperty("ADBE Vector Graphic - Stroke");
            stroke.property("ADBE Vector Stroke Color").setValue([0, 0, 0, 1]);
            stroke.property("ADBE Vector Stroke Width").setValue(data.stroke);
            stroke.property("ADBE Vector Stroke Line Join").setValue(2);
        }
    }

    var effects = layer.property("ADBE Effect Parade");
    var sliders = [["Extrusion Depth", data.depth], ["Bevel Depth", data.bevel], ["Spin Speed (deg/sec)", data.spin]];
    for (var s = 0; s < sliders.length; s++) {
        var slider = effects.addProperty("ADBE Slider Control");
        slider.name = sliders[s][0];
        slider.property("ADBE Slider Control-0001").setValue(sliders[s][1]);
    }

    var drive = function (property, expression) {
        if (!property) { throw new Error("After Effects did not give the layer its 3D geometry options"); }
        property.expression = expression;
        if (property.expressionError !== "") { throw new Error(property.name + ": " + property.expressionError); }
    };
    var transform = layer.property("ADBE Transform Group");
    drive(transform.property("ADBE Anchor Point"), '[0, 0, Math.max(1, effect("Extrusion Depth")("Slider")) / 2];');
    drive(transform.property("ADBE Rotate Y"),
          (data.ownRotationY ? "value + " : "") + 'time * effect("Spin Speed (deg/sec)")("Slider");');
    var geometry = layer.property("ADBE Geometry Options Group");
    if (!geometry) { throw new Error("After Effects did not give the layer its 3D geometry options"); }
    drive(geometry.property("ADBE Extrsn Depth"), 'Math.max(1, effect("Extrusion Depth")("Slider"));');
    geometry.property("ADBE Bevel Style").setValue(2);
    drive(geometry.property("ADBE Bevel Depth"), 'effect("Bevel Depth")("Slider");');

    if (data.above > 0) {
        var image = app.project.layerByID(data.above);
        if (image && image.containingComp.id === comp.id) { layer.moveBefore(image); }
    }
    return "OK:" + layer.id;
} catch (e) {
    if (layer) { try { layer.remove(); } catch (ignored) {} }
    return "ERROR:" + e.toString();
}
)JS";

} // namespace

ShapeScript buildShapeScript(const Json &shape, const std::string &name, std::int64_t compId, std::int64_t aboveLayer)
{
    ShapeScript out;
    try {
        if (!shape.isObject())
            throw Refused("shape: must be an object");
        const Json &groups = shape["groups"];
        if (!groups.isArray() || groups.asArray().empty() || groups.asArray().size() > kMaxGroups)
            throw Refused("shape.groups: must list 1 or 2 groups");
        std::string data = "{comp:" + std::to_string(compId) + ",above:" + std::to_string(aboveLayer) +
                           ",name:" + literal(name) + ",groups:[";
        std::size_t paths = 0, points = 0;
        for (std::size_t g = 0; g < groups.asArray().size(); ++g) {
            const Json &group = groups.asArray()[g];
            const std::string at = "shape.groups[" + std::to_string(g) + "]";
            if (!group.isObject() || !group["name"].isString() || group["name"].asString().empty() ||
                group["name"].asString().size() > 100)
                throw Refused(at + ".name: must have 1-100 characters");
            const Json &color = group["color"];
            if (!color.isArray() || color.asArray().size() != 3)
                throw Refused(at + ".color: must be 3 numbers");
            data += std::string(g ? "," : "") + "{name:" + literal(group["name"].asString()) + ",color:[";
            for (const Json &c : color.asArray())
                data += text(number(c, 0.0, 1.0, at + ".color")) + ",";
            data += "1],paths:[";
            const Json &list = group["paths"];
            if (!list.isArray() || list.asArray().empty())
                throw Refused(at + ".paths: must list at least one path");
            for (std::size_t p = 0; p < list.asArray().size(); ++p) {
                const Json &path = list.asArray()[p];
                const std::string where = at + ".paths[" + std::to_string(p) + "]";
                if (!path.isArray() || path.asArray().size() < 6 || path.asArray().size() % 2 != 0)
                    throw Refused(where + ": must be x, y pairs, three or more");
                points += path.asArray().size() / 2;
                if (++paths > kMaxPaths || points > kMaxPoints)
                    throw Refused("shape.groups: at most " + std::to_string(kMaxPaths) + " paths and " +
                                  std::to_string(kMaxPoints) + " points");
                data += p ? ",[" : "[";
                bool first = true;
                for (const Json &v : path.asArray()) {
                    if (!first)
                        data += ',';
                    first = false;
                    data += text(number(v, -kMaxCoordinate, kMaxCoordinate, where));
                }
                data += "]";
            }
            data += "]}";
        }
        out.depth = number(shape["depth"], 1.0, 10000.0, "shape.depth");
        data += "],depth:" + text(out.depth) + ",bevel:" + text(number(shape["bevel"], 0.0, 1000.0, "shape.bevel")) +
                ",spin:" + text(number(shape["spin"], -100000.0, 100000.0, "shape.spin")) + ",stroke:" +
                text(shape.contains("strokeWidth") ? number(shape["strokeWidth"], 0.1, 1000.0, "shape.strokeWidth") : 0.0) +
                ",ownRotationY:";
        if (shape.contains("ownRotationY") && !shape["ownRotationY"].isBool())
            throw Refused("shape.ownRotationY: must be true or false");
        data += shape["ownRotationY"].asBool() ? "true}" : "false}";
        out.script = "(function () {\nvar data = " + data + ";\n" + kBody + "})();";
    } catch (const Refused &e) {
        out.script.clear();
        out.error = e.what();
    }
    return out;
}

ShapeScriptResult readShapeScriptResult(const std::string &result)
{
    ShapeScriptResult out;
    if (result.rfind("OK:", 0) == 0) {
        char *end = nullptr;
        const long long id = std::strtoll(result.c_str() + 3, &end, 10);
        if (id > 0 && end && *end == '\0') {
            out.layerId = id;
            return out;
        }
    }
    out.error = result.rfind("ERROR:", 0) == 0 ? result.substr(6)
                : result.empty()               ? "After Effects did not run the script (is scripting available?)"
                                               : "an unexpected answer from After Effects' scripting: " + result.substr(0, 200);
    return out;
}

} // namespace spatialae::bridge
