#version 450

layout(push_constant) uniform Placement {
    int worldLeft;
    int worldTop;
    uint worldIndex;
    uint alpha;
    uint width;
    uint height;
    uint reverseOrder;
} placement;

layout(location = 0) flat out uint layer;

void main() {
    const vec2 corners[3] = vec2[3](vec2(-1, -1), vec2(3, -1), vec2(-1, 3));
    layer = uint(gl_InstanceIndex) ^ placement.reverseOrder;
    gl_Position = vec4(corners[gl_VertexIndex], layer == 0 ? 0.75 : 0.25, 1.0);
}
