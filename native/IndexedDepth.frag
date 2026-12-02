#version 450

const uint width = 640;
const uint height = 480;
const uint pixels = width * height;

layout(set = 0, binding = 0, std430) readonly buffer CompositeInput {
    uint ui[pixels / 4];
    uint world[pixels];
    uint palette[256];
} layers;

layout(push_constant) uniform Placement {
    int worldLeft;
    int worldTop;
    uint worldIndex;
    uint alpha;
    uint reverseOrder;
} placement;

layout(location = 0) flat in uint layer;
layout(location = 0) out vec4 result;

void main() {
    ivec2 location = ivec2(gl_FragCoord.xy);
    uint pixel = uint(location.y) * width + uint(location.x);
    uint index = (layers.ui[pixel / 4] >> (8 * (pixel % 4))) & 255;
    ivec2 worldPoint = location - ivec2(placement.worldLeft, placement.worldTop);
    bool inWorld = all(greaterThanEqual(worldPoint, ivec2(0))) &&
                   all(lessThan(worldPoint, ivec2(width, height)));
    uint color;
    if (layer == 0) {
        if (!inWorld)
            discard;
        color = layers.world[uint(worldPoint.y) * width + uint(worldPoint.x)];
    } else {
        if (inWorld && index == placement.worldIndex)
            discard;
        color = layers.palette[index];
    }
    result = unpackUnorm4x8(color | placement.alpha).bgra;
}
