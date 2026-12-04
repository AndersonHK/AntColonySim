#version 450

layout(set = 0, binding = 0, std430) readonly buffer CompositeInput {
    uint words[];
} layers;

#include "IndexedPixels.glsl"

layout(push_constant) uniform Placement {
    int worldLeft;
    int worldTop;
    uint worldIndex;
    uint alpha;
    uint width;
    uint height;
    uint reverseOrder;
} placement;

layout(location = 0) flat in uint layer;
layout(location = 0) out vec4 result;

void main() {
    uint width = placement.width;
    uint height = placement.height;
    uint pixels = width * height;
    ivec2 location = ivec2(gl_FragCoord.xy);
    uint pixel = uint(location.y) * width + uint(location.x);
    uint index = uiToken(pixel);
    ivec2 worldPoint = location - ivec2(placement.worldLeft, placement.worldTop);
    bool inWorld = all(greaterThanEqual(worldPoint, ivec2(0))) &&
                   all(lessThan(worldPoint, ivec2(width, height)));
    uint color;
    if (layer == 0) {
        if (!inWorld)
            discard;
        color = shadeWorld(pixels, uint(worldPoint.y) * width + uint(worldPoint.x));
    } else {
        if (inWorld && index == placement.worldIndex)
            discard;
        color = shadeUi(pixels, index, location);
    }
    result = unpackUnorm4x8(color | placement.alpha).bgra;
}
