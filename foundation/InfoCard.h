#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace antcolonysim {

class Resources;

struct CardRect {
    int left{}, top{}, right{}, bottom{};

    [[nodiscard]] constexpr bool contains(int x, int y) const noexcept {
        return x >= left && x < right && y >= top && y < bottom;
    }
};

struct CardLink {
    CardRect bounds;
    std::int16_t targetId{};
};

struct CardImage {
    std::int16_t imageId{};
    CardRect bounds;
    std::vector<CardLink> links;
};

struct CardTextFrame {
    CardRect bounds;
    std::vector<std::int16_t> textIds;
};

using CardEntry = std::variant<CardImage, CardTextFrame>;

struct InfoCard {
    int width{}, height{};
    std::string title;
    std::vector<CardEntry> entries;
};

struct CardStyleRun {
    std::size_t offset{};
    std::uint16_t height{}, ascent{}, font{}, face{}, size{};
    std::array<std::uint16_t, 3> color{};
};

struct CardText {
    std::string text;
    std::vector<CardStyleRun> styles;
};

[[nodiscard]] std::optional<InfoCard> parseInfoCard(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<std::string> parseCardTitle(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<CardText> parseCardText(std::span<const std::uint8_t> text,
                                                    std::span<const std::uint8_t> style = {});
[[nodiscard]] std::optional<InfoCard> loadInfoCard(const Resources &resources, std::int16_t cardId);
[[nodiscard]] std::optional<CardText> loadCardText(const Resources &resources, std::int16_t textId);

} // namespace antcolonysim
