#include "../foundation/InfoCard.h"
#include "../foundation/Resources.h"
#include "../native/CardViewer.h"

#include <array>
#include <bit>
#include <initializer_list>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace {

using namespace antcolonysim;
using Bytes = std::vector<std::uint8_t>;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void appendWords(Bytes &bytes, std::initializer_list<std::uint16_t> words) {
    for (const auto word : words) {
        bytes.push_back(static_cast<std::uint8_t>(word >> 8));
        bytes.push_back(static_cast<std::uint8_t>(word));
    }
}

void checkSyntheticCard() {
    Bytes bytes;
    appendWords(bytes, {10, 20});
    bytes.insert(bytes.end(), {'P', 'I', 'C', 'T'});
    appendWords(bytes, {100, 9, std::bit_cast<std::uint16_t>(std::int16_t{-2}), 23, 16, 1});
    appendWords(bytes, {2, 3, 5, 7, std::bit_cast<std::uint16_t>(std::int16_t{-125})});
    bytes.insert(bytes.end(), {'T', 'E', 'X', 'T'});
    appendWords(bytes, {3, 5, 9, 18, 2, 700, 701});

    const auto card = parseInfoCard(bytes);
    require(card && card->width == 20 && card->height == 10 && card->entries.size() == 2,
            "Synthetic mixed card dimensions or records did not decode");
    const auto *image = std::get_if<CardImage>(&card->entries[0]);
    require(image && image->imageId == 100 && image->bounds.left == -2 &&
                image->bounds.bottom == 23 && image->links.size() == 1 &&
                image->links[0].targetId == -125 && image->links[0].bounds.contains(3, 2) &&
                !image->links[0].bounds.contains(7, 2) && !image->links[0].bounds.contains(3, 5),
            "Picture positions, signed link target or half-open link bounds changed");
    const auto *frame = std::get_if<CardTextFrame>(&card->entries[1]);
    require(frame && frame->bounds.left == 5 && frame->bounds.top == 3 &&
                frame->textIds == std::vector<std::int16_t>{700, 701},
            "Text frame order or IDs did not decode");

    const auto raw = std::span<const std::uint8_t>(bytes);
    for (const std::size_t end : {3, 7, 15, 22, 34, 43}) {
        require(!parseInfoCard(raw.first(end)), "A truncated card record was accepted");
    }
    auto malformed = bytes;
    malformed[18] = 0xff;
    require(!parseInfoCard(malformed), "A negative picture link count was accepted");
    malformed = bytes;
    malformed[16] = 0xff;
    require(!parseInfoCard(malformed), "An inverted picture rectangle was accepted");
    malformed = bytes;
    malformed[5] = 'X';
    require(!parseInfoCard(malformed), "An unsupported card record tag was accepted");
}

void checkSyntheticText() {
    constexpr std::array<std::uint8_t, 8> text{'A', 0, 1, '\r', 'B', '\r', 'C', 0};
    Bytes styles;
    appendWords(styles, {3});
    appendWords(styles, {0, 0, 12, 9, 2, 0, 12, 4, 5, 6});
    appendWords(styles, {0, 4, 12, 9, 2, 0x100, 12, 7, 8, 9});
    appendWords(styles, {0, 7, 12, 9, 2, 0, 12, 40, 50, 60});
    const auto decoded = parseCardText(text, styles);
    require(decoded && decoded->text == "AB\rC" && decoded->styles.size() == 3 &&
                decoded->styles[0].offset == 0 && decoded->styles[1].offset == 1 &&
                decoded->styles[1].face == 0x100 && decoded->styles[1].color[2] == 9 &&
                decoded->styles[2].offset == 4,
            "Text cleanup or style offset adjustment did not decode");

    auto malformed = styles;
    malformed.pop_back();
    require(!parseCardText(text, malformed), "Truncated style run was accepted");
    malformed = styles;
    malformed[25] = 8;
    require(!parseCardText(text, malformed), "Style offset beyond the payload was accepted");
    malformed = styles;
    malformed[45] = 2;
    require(!parseCardText(text, malformed), "Unordered style offsets were accepted");

    constexpr std::array<std::uint8_t, 8> title{'A', '_', 't', 'i', 't', 'l', 'e', 0};
    require(parseCardTitle(title) == "A title" && !parseCardTitle(std::span(title).first(7)),
            "Card title normalization or termination failed");
    const auto unterminated = parseCardText(std::span(title).first(7));
    require(unterminated && unterminated->text == "A_title",
            "Bounded text without a NUL was rejected");
}

} // namespace

void checkInfoCards(const antcolonysim::Resources &resources) {
    checkSyntheticCard();
    checkSyntheticText();

    std::size_t pictures = 0;
    std::size_t frames = 0;
    std::size_t links = 0;
    std::set<std::int16_t> textIds;
    const ui::BitmapFont body(resources.fontFile(1));
    const ui::BitmapFont emphasis(resources.fontFile(4));
    const CardPaint paint{body, &emphasis, 0x100, 15, 6, std::nullopt};
    std::map<std::int16_t, std::optional<IndexedPicture>> bitmapCache;
    std::map<std::int16_t, std::optional<CardText>> textCache;
    const auto picture = [&](std::int16_t id) -> const IndexedPicture * {
        auto [at, added] = bitmapCache.try_emplace(id);
        if (added && resources.record(ResourceKind::Bitmap, id))
            at->second = resources.picture(id);
        return at->second ? &*at->second : nullptr;
    };
    const auto text = [&](std::int16_t id) -> const CardText * {
        auto [at, added] = textCache.try_emplace(id);
        if (added)
            at->second = loadCardText(resources, id);
        return at->second ? &*at->second : nullptr;
    };
    for (std::int16_t id = 127; id <= 179; ++id) {
        const auto card = loadInfoCard(resources, id);
        require(card && card->width == 320 && card->height == 200 && !card->title.empty(),
                "Shipped card or title did not decode");
        for (const auto &entry : card->entries) {
            if (const auto *image = std::get_if<CardImage>(&entry)) {
                ++pictures;
                static_cast<void>(picture(image->imageId));
                links += image->links.size();
                for (const auto &link : image->links) {
                    if (link.targetId < 0)
                        textIds.insert(static_cast<std::int16_t>(-link.targetId));
                }
            } else {
                ++frames;
                const auto &frame = std::get<CardTextFrame>(entry);
                textIds.insert(frame.textIds.begin(), frame.textIds.end());
            }
        }
        const CardViewport view{0, 0, {{0, 0, card->width, card->height}}};
        ui::Canvas first(0);
        const int overflow = drawCardContent(first, card->entries, view, paint, picture, text);
        if (overflow > 0) {
            auto end = view;
            end.textOffset = overflow;
            ui::Canvas scrolled(0);
            drawCardContent(scrolled, card->entries, end, paint, picture, text);
            require(scrolled.data() != first.data(),
                    "An overflowing installed card did not scroll");
        }
    }
    require(pictures == 117 && frames == 50 && links == 253, "Shipped card entry census changed");
    require(std::ranges::count_if(bitmapCache,
                                  [](const auto &item) { return item.second.has_value(); }) == 35 &&
                bitmapCache.size() == 53,
            "Installed picture coverage or missing-picture behavior changed");
    bool foundNormalText = false, foundEmphasis = false;
    for (const auto id : textIds) {
        const auto *content = text(id);
        if (!content || content->text.empty())
            throw std::runtime_error("Referenced card text failed to load for ID " +
                                     std::to_string(id));
        require(
            content->text.find('\0') == std::string::npos &&
                (content->styles.empty() || content->styles.back().offset <= content->text.size()),
            "Shipped text produced an invalid decoded payload or style offset");
        ui::Canvas frame(0);
        drawCardText(frame, *content, {{20, 20, 300, 200}}, ui::screen, paint);
        foundNormalText |= std::ranges::find(frame.data(), paint.foreground) != frame.data().end();
        foundEmphasis |=
            std::ranges::find(frame.data(), paint.emphasisForeground) != frame.data().end();
    }
    require(foundNormalText && foundEmphasis, "Installed card text lost body or emphasis ink");
    require(!loadInfoCard(resources, -1) && !loadCardText(resources, -1),
            "Missing card resources did not return empty");
}
