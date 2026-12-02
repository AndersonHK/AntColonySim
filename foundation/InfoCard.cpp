#include "InfoCard.h"
#include "Resources.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace antcolonysim {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::array<std::uint8_t, 4> pictureTag{'P', 'I', 'C', 'T'};
constexpr std::array<std::uint8_t, 4> textTag{'T', 'E', 'X', 'T'};

constexpr std::uint16_t word(Bytes bytes, std::size_t offset) noexcept {
    return static_cast<std::uint16_t>((static_cast<unsigned>(bytes[offset]) << 8) |
                                      bytes[offset + 1]);
}

constexpr std::int16_t signedWord(Bytes bytes, std::size_t offset) noexcept {
    return std::bit_cast<std::int16_t>(word(bytes, offset));
}

constexpr CardRect readRect(Bytes bytes) noexcept {
    return {signedWord(bytes, 2), signedWord(bytes, 0), signedWord(bytes, 6), signedWord(bytes, 4)};
}

constexpr bool ordered(const CardRect &rect) noexcept {
    return rect.left <= rect.right && rect.top <= rect.bottom;
}

Bytes take(Bytes &bytes, std::size_t size) noexcept {
    const auto value = bytes.first(size);
    bytes = bytes.subspan(size);
    return value;
}

std::optional<CardImage> readImage(Bytes &bytes) {
    constexpr std::size_t imageHeaderSize = 12;
    constexpr std::size_t linkSize = 10;
    if (bytes.size() < imageHeaderSize)
        return std::nullopt;
    const auto image = take(bytes, imageHeaderSize);
    const auto count = signedWord(image, 10);
    const auto bounds = readRect(image.subspan(2));
    if (!ordered(bounds) || count < 0 ||
        static_cast<std::size_t>(count) > bytes.size() / linkSize) {
        return std::nullopt;
    }

    CardImage result{signedWord(image, 0), bounds, {}};
    result.links.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        const auto link = take(bytes, linkSize);
        const auto rectangle = readRect(link);
        if (!ordered(rectangle))
            return std::nullopt;
        result.links.push_back({rectangle, signedWord(link, 8)});
    }
    return result;
}

std::optional<CardTextFrame> readTextFrame(Bytes &bytes) {
    constexpr std::size_t textHeaderSize = 10;
    constexpr std::size_t textIdSize = 2;
    if (bytes.size() < textHeaderSize)
        return std::nullopt;
    const auto frame = take(bytes, textHeaderSize);
    const auto count = signedWord(frame, 8);
    const auto bounds = readRect(frame);
    if (!ordered(bounds) || count < 0 ||
        static_cast<std::size_t>(count) > bytes.size() / textIdSize) {
        return std::nullopt;
    }

    CardTextFrame result{bounds, {}};
    result.textIds.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        result.textIds.push_back(signedWord(take(bytes, textIdSize), 0));
    }
    return result;
}

bool readStyles(Bytes bytes, std::size_t textLength, std::vector<CardStyleRun> &styles) {
    constexpr std::size_t countSize = 2;
    constexpr std::size_t runSize = 20;
    if (bytes.empty())
        return true;
    if (bytes.size() < countSize)
        return false;
    const auto count = word(take(bytes, countSize), 0);
    if (bytes.size() != count * runSize)
        return false;

    styles.reserve(count);
    std::size_t lastOffset = 0;
    for (unsigned index = 0; index < count; ++index) {
        const auto run = take(bytes, runSize);
        const auto offset = (static_cast<std::size_t>(word(run, 0)) << 16) | word(run, 2);
        if (offset < lastOffset || offset > textLength)
            return false;
        styles.push_back({offset,
                          word(run, 4),
                          word(run, 6),
                          word(run, 8),
                          word(run, 10),
                          word(run, 12),
                          {word(run, 14), word(run, 16), word(run, 18)}});
        lastOffset = offset;
    }
    return true;
}

} // namespace

std::optional<InfoCard> parseInfoCard(Bytes bytes) {
    constexpr std::size_t headerSize = 4;
    if (bytes.size() < headerSize)
        return std::nullopt;
    const auto header = take(bytes, headerSize);
    InfoCard card{signedWord(header, 2), signedWord(header, 0), {}, {}};
    if (card.width <= 0 || card.height <= 0)
        return std::nullopt;

    while (!bytes.empty()) {
        if (bytes.size() < pictureTag.size())
            return std::nullopt;
        const auto tag = take(bytes, pictureTag.size());
        if (std::ranges::equal(tag, pictureTag)) {
            auto image = readImage(bytes);
            if (!image)
                return std::nullopt;
            card.entries.emplace_back(std::move(*image));
        } else if (std::ranges::equal(tag, textTag)) {
            auto frame = readTextFrame(bytes);
            if (!frame)
                return std::nullopt;
            card.entries.emplace_back(std::move(*frame));
        } else {
            return std::nullopt;
        }
    }
    return card;
}

std::optional<std::string> parseCardTitle(Bytes bytes) {
    const auto end = std::ranges::find(bytes, std::uint8_t{0});
    if (end == bytes.end())
        return std::nullopt;
    std::string title(bytes.begin(), end);
    std::ranges::replace(title, '_', ' ');
    return title;
}

std::optional<CardText> parseCardText(Bytes bytes, Bytes style) {
    if (!bytes.empty() && bytes.back() == 0)
        bytes = bytes.first(bytes.size() - 1);
    CardText result;
    if (!readStyles(style, bytes.size(), result.styles))
        return std::nullopt;

    result.text.reserve(bytes.size());
    auto run = result.styles.begin();
    const auto remapRuns = [&](std::size_t sourceOffset) {
        while (run != result.styles.end() && run->offset == sourceOffset) {
            run->offset = result.text.size();
            ++run;
        }
    };
    bool skipControl = false;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        remapRuns(index);
        const auto value = bytes[index];
        if (!value) {
            skipControl = true;
        } else if (!skipControl || value >= ' ') {
            result.text.push_back(std::bit_cast<char>(value));
            skipControl = false;
        }
    }
    remapRuns(bytes.size());
    return result;
}

std::optional<InfoCard> loadInfoCard(const Resources &resources, std::int16_t cardId) {
    const auto bytes = resources.record(ResourceKind::Card, cardId);
    if (!bytes)
        return std::nullopt;
    auto card = parseInfoCard(*bytes);
    if (!card)
        return std::nullopt;

    if (const auto title = resources.record(ResourceKind::CardTitle, cardId)) {
        auto decoded = parseCardTitle(*title);
        if (!decoded)
            return std::nullopt;
        card->title = std::move(*decoded);
    }
    return card;
}

std::optional<CardText> loadCardText(const Resources &resources, std::int16_t textId) {
    const auto text = resources.record(ResourceKind::Text, textId);
    if (!text)
        return std::nullopt;
    const auto styles = resources.record(ResourceKind::Style, textId);
    if (styles && styles->empty())
        return std::nullopt;
    return parseCardText(*text, styles ? Bytes{*styles} : Bytes{});
}

} // namespace antcolonysim
