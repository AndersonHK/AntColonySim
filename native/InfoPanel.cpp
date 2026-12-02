#include "InfoPanel.h"

namespace antcolonysim {
namespace {
using ui::Rect;
using ui::intersect;
}

InfoPanel::InfoPanel(const Resources &resources, const ui::BitmapFont &body, Colors colors)
    : resources_(resources), body_(body), emphasis_(resources.fontFile(4)), colors_(colors) {}

std::optional<std::string_view> InfoPanel::title() {
    if (!card_)
        card_ = loadInfoCard(resources_, history_.back());
    if (!card_)
        return std::nullopt;
    return card_->title;
}

const IndexedPicture *InfoPanel::picture(std::int16_t id) {
    auto [raw, isNew] = images_.try_emplace(id);
    if (isNew && resources_.record(ResourceKind::Bitmap, id))
        raw->second = resources_.picture(id);
    if (!raw->second)
        return nullptr;
    const auto &source = *raw->second;
    const bool linked = std::ranges::any_of(card_->entries, [id](const CardEntry &entry) {
        const auto *picture = std::get_if<CardImage>(&entry);
        return picture && picture->imageId == id && !picture->links.empty();
    });
    if (!linked)
        return &source;
    auto [readable, fresh] = readableArt_.try_emplace(id);
    // Some two-color control strikes use light ink. Keep a readable copy for linked art.
    if (fresh && std::ranges::all_of(source.pixels, [this](ui::Byte c) {
            return c == colors_.paper || c == 1;
        })) {
        readable->second = source;
        std::ranges::replace(readable->second->pixels, ui::Byte{1}, colors_.emphasis);
    }
    return readable->second ? &*readable->second : &source;
}

const CardText *InfoPanel::text(std::int16_t id) {
    auto [cached, fresh] = text_.try_emplace(id);
    if (fresh)
        cached->second = loadCardText(resources_, id);
    return cached->second ? &*cached->second : nullptr;
}

std::string_view InfoPanel::linkTitle(std::int16_t target) {
    auto [cached, fresh] = linkTitles_.try_emplace(target);
    if (fresh) {
        if (target == 1)
            cached->second = "Back";
        else if (target > 1) {
            if (const auto bytes = resources_.record(ResourceKind::CardTitle, target))
                cached->second = parseCardTitle(*bytes).value_or("");
        }
    }
    return cached->second;
}

void InfoPanel::drawMissingLinks(ui::Canvas &canvas, Rect document, Rect clip) {
    for (const auto &entry : card_->entries) {
        const auto *picture = std::get_if<CardImage>(&entry);
        if (!picture)
            continue;
        const auto cached = images_.find(picture->imageId);
        if (cached == images_.end() || cached->second)
            continue;
        for (const auto &link : picture->links) {
            const auto hit = intersect({{document.left() + link.bounds.left,
                                         document.top() + link.bounds.top,
                                         document.left() + link.bounds.right,
                                         document.top() + link.bounds.bottom}}, clip);
            if (hit.right() <= hit.left() || hit.bottom() <= hit.top())
                continue;
            canvas.outline(hit, 1, colors_.emphasis);
            const int width = hit.right() - hit.left() - 2;
            auto label = linkTitle(link.targetId);
            while (!label.empty() && body_.width(label) > width)
                label.remove_suffix(1);
            if (!label.empty() && hit.bottom() - hit.top() >= body_.height() + 2) {
                const int x = (hit.left() + hit.right() - body_.width(label)) / 2;
                const int y = (hit.top() + hit.bottom() - body_.height()) / 2;
                body_.draw(canvas, x, y, label, colors_.emphasis, std::nullopt, hit);
            }
        }
    }
}

void InfoPanel::drawPopup(ui::Canvas &canvas, Rect document, Rect clip, const CardPaint &paint) {
    if (!popup_)
        return;
    const auto box = intersect({{document.left() + 8, document.top() + 14,
                                 document.right() - 8, document.bottom() - 6}},
                               intersect(clip, canvas.bounds()));
    if (box.right() - box.left() <= 8 || box.bottom() - box.top() <= 8) {
        popupOffset_ = popupLimit_ = 0;
        return;
    }
    canvas.fill(box, colors_.paper);
    canvas.outline(box, 1, colors_.ink);
    const Rect inner{{box.left() + 4, box.top() + 4, box.right() - 4, box.bottom() - 4}};
    popupLimit_ = std::max(0, cardTextHeight(*popup_, inner.right() - inner.left(), paint) -
                                  (inner.bottom() - inner.top()));
    popupOffset_ = std::min(popupOffset_, popupLimit_);
    drawCardText(canvas, *popup_, inner, clip, paint, popupOffset_);
}

void InfoPanel::draw(ui::Canvas &canvas, Rect document, Rect client) {
    if (!card_)
        return;
    const CardViewport view{document.left(), document.top(), intersect(document, client), textOffset_};
    const CardPaint paint{body_, &emphasis_, 0x100, colors_.ink, colors_.emphasis, std::nullopt};
    const auto images = [this](std::int16_t id) { return picture(id); };
    const auto texts = [this](std::int16_t id) { return text(id); };
    canvas.fill(view.clip, colors_.paper);
    textLimit_ = drawCardContent(canvas, card_->entries, view, paint, images, texts);
    textOffset_ = std::min(textOffset_, textLimit_);
    drawMissingLinks(canvas, document, view.clip);
    drawPopup(canvas, document, view.clip, paint);
}

void InfoPanel::click(Rect document, Rect client, int x, int y) {
    if (popup_) {
        popup_.reset();
        return;
    }
    if (!card_)
        return;
    const auto target = cardLinkAt(card_->entries,
                                   {document.left(), document.top(), intersect(document, client)}, x, y);
    if (!target)
        return;
    if (*target < 0) {
        popup_ = loadCardText(resources_, static_cast<std::int16_t>(-*target));
        popupOffset_ = popupLimit_ = 0;
    } else if (*target == 1) {
        if (history_.size() > 1) {
            history_.pop_back();
            card_ = loadInfoCard(resources_, history_.back());
            textOffset_ = textLimit_ = 0;
        }
    } else if (auto selected = loadInfoCard(resources_, *target)) {
        history_.push_back(*target);
        card_ = std::move(selected);
        textOffset_ = textLimit_ = 0;
    }
}

bool InfoPanel::scroll(int delta) {
    auto &offset = popup_ ? popupOffset_ : textOffset_;
    const int limit = popup_ ? popupLimit_ : textLimit_;
    if (limit == 0 || delta == 0)
        return false;
    offset = static_cast<int>(std::clamp<std::int64_t>(std::int64_t{offset} + delta, 0, limit));
    return true;
}

bool InfoPanel::key(int key) {
    if (popup_ && (key == 13 || key == 27)) {
        popup_.reset();
        return true;
    }
    const int line = std::max(body_.height(), emphasis_.height());
    switch (key) {
    case 33: scroll(-10 * line); return true; // Page Up
    case 34: scroll(10 * line); return true; // Page Down
    case 38: scroll(-line); return true; // Up
    case 40: scroll(line); return true; // Down
    default: return false;
    }
}

} // namespace antcolonysim
