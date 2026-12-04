// Composite input uses 16-bit UI entries packed two per word, followed by
// R32 world pixels, a byte-indexed RGB palette, and IndexedDisplayData.
uint worldOffset(uint pixels) {
    return (pixels + 1u) / 2u;
}

uint paletteOffset(uint pixels) {
    return worldOffset(pixels) + pixels;
}

uint uiToken(uint pixel) {
    return (layers.words[pixel / 2u] >> (16u * (pixel % 2u))) & 65535u;
}

uint shadeWorld(uint pixels, uint pixel) {
    uint sampleBits = layers.words[worldOffset(pixels) + pixel];
    if ((sampleBits & 0x80000000u) == 0u)
        return sampleBits;
    // Heat bands select original terrain pixels before the sprite's planar XOR.
    uint strength = sampleBits & 511u;
    uint band = strength < 34u ? 0u : strength / 32u;
    uint atlasPixel = band * 256u + ((sampleBits >> 9u) & 255u);
    uint atlas = paletteOffset(pixels) + 256u + 512u;
    uint color = (layers.words[atlas + atlasPixel / 4u] >> (8u * (atlasPixel % 4u))) & 255u;
    if ((sampleBits & (1u << 17u)) != 0u)
        color = (sampleBits >> 18u) & 15u;
    color ^= (sampleBits >> 22u) & 15u;
    return layers.words[paletteOffset(pixels) + color];
}

bool onHistorySegment(ivec2 point, ivec2 first, ivec2 last) {
    ivec2 offset = point - first;
    if (offset.x < 0 || point.x > last.x || point.y < min(first.y, last.y) ||
        point.y > max(first.y, last.y))
        return false;
    int dx = last.x - first.x;
    int dy = abs(last.y - first.y);
    int y = abs(offset.y);
    if (dx >= dy)
        return dx == 0 || y == (2 * offset.x * dy + dx) / (2 * dx);
    return offset.x == (2 * y * dx + dy) / (2 * dy);
}

uint historyColor(uint graph, ivec2 point) {
    int x = point.x - int(layers.words[graph]);
    int baseline = int(layers.words[graph + 1u]);
    int extent = int(layers.words[graph + 2u]);
    uint height = layers.words[graph + 3u];
    int samples = int(layers.words[graph + 4u]);
    uint peak = max(1u, layers.words[graph + 5u]);
    uint seriesCount = layers.words[graph + 6u];
    uint color = layers.words[graph + 7u];
    if (samples < 2 || x < 0 || x > extent || point.y > baseline || point.y < baseline - int(height))
        return color;
    int first = extent == 0 ? 1 : max(1, (119 * x + extent - 1) / extent);
    int last = extent == 0 ? samples - 1 : min(samples - 1, 1 + (119 * (x + 1) - 1) / extent);
    for (uint line = 0u; line < seriesCount; ++line) {
        uint values = graph + 12u + line * 120u;
        for (int i = first; i <= last; ++i) {
            uint a = layers.words[values + uint(i - 1)];
            uint b = layers.words[values + uint(i)];
            ivec2 start = ivec2((i - 1) * extent / 119, baseline - int(a * height / peak));
            ivec2 end = ivec2(i * extent / 119, baseline - int(b * height / peak));
            if (onHistorySegment(ivec2(x, point.y), start, end)) {
                color = layers.words[graph + 8u + line];
                break;
            }
        }
    }
    return color;
}

uint shadeUi(uint pixels, uint token, ivec2 point) {
    uint palette = paletteOffset(pixels);
    uint display = palette + 256u;
    if (token < 256u)
        return layers.words[palette + token];
    if ((token & 0x0200u) != 0u) {
        uint strength = token & 511u;
        return layers.words[palette + (strength >= 258u ? 8u : strength >= 2u ? 2u : 15u)];
    }
    if (token >= 0x0400u && token < 0x0405u) {
        uint meter = display + (token - 0x0400u) * 4u;
        uint length = layers.words[meter + 2u];
        uint filled = min(layers.words[meter], 25600u) * length / 25600u;
        int origin = int(layers.words[meter + 1u]);
        uint style = layers.words[meter + 3u];
        int offset = (style & 0x10000u) == 0u ? point.x - origin : origin - point.y;
        uint color = (style >> (offset >= 0 && uint(offset) < filled ? 0u : 8u)) & 255u;
        return layers.words[palette + color];
    }
    return layers.words[palette + historyColor(display + 20u, point)];
}
