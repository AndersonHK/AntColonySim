#include "MenuBar.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace antcolonysim {
namespace {

constexpr int border = 1;
constexpr int rightPadding = 10;

int textWidth(std::string_view label) noexcept {
    const auto visibleCells =
        std::min(label.size(), static_cast<std::size_t>(MenuBar::canvasWidth / MenuBar::cellWidth));
    return static_cast<int>(visibleCells) * MenuBar::cellWidth;
}

std::vector<MenuGroupLayout> buildLayout(const std::vector<MenuGroup> &groups, int width, int height) {
    const auto maxVisibleRows = static_cast<std::size_t>(
        std::max(0, height - MenuBar::barHeight - 2 * border) / MenuBar::rowHeight);
    std::vector<MenuGroupLayout> layouts;
    layouts.reserve(groups.size());
    int left = 0;
    for (const auto &group : groups) {
        auto &layout = layouts.emplace_back();
        layout.rows.resize(group.items.size());
        if (group.label.empty() || left >= width)
            continue;

        const int titleWidth = std::min(width - left,
                                        textWidth(group.label) + 2 * MenuBar::titleTextOffset);
        layout.title = {left, 0, left + titleWidth, MenuBar::barHeight};
        left += titleWidth;

        const auto visibleRows = std::min(group.items.size(), maxVisibleRows);
        if (!visibleRows)
            continue;

        int popupWidth = titleWidth;
        for (std::size_t row = 0; row < visibleRows; ++row) {
            popupWidth = std::max(popupWidth, textWidth(group.items[row].label) +
                                                  MenuBar::rowTextOffset + rightPadding);
        }
        popupWidth = std::min(popupWidth, width);
        const int popupLeft = std::min(layout.title.left, width - popupWidth);
        int top = MenuBar::barHeight + border;
        for (std::size_t row = 0; row < visibleRows; ++row) {
            layout.rows[row] = {popupLeft + border, top, popupLeft + popupWidth - border,
                                top + MenuBar::rowHeight};
            top += MenuBar::rowHeight;
        }
        layout.popup = {popupLeft, MenuBar::barHeight, popupLeft + popupWidth, top + border};
    }
    return layouts;
}

std::size_t nextIndex(std::size_t current, std::size_t count, bool forward) noexcept {
    if (forward)
        return current + 1 == count ? 0 : current + 1;
    return current == 0 ? count - 1 : current - 1;
}

} // namespace

MenuBar::MenuBar(std::vector<MenuGroup> groups) {
    setGroups(std::move(groups));
}

void MenuBar::setGroups(std::vector<MenuGroup> groups) {
    auto layouts = buildLayout(groups, bar_.right, height_);
    groups_ = std::move(groups);
    layouts_ = std::move(layouts);
    close();
}

void MenuBar::resize(int width, int height) {
    if (width <= 0 || height <= 0 || (bar_.right == width && height_ == height))
        return;
    layouts_ = buildLayout(groups_, width, height);
    bar_.right = width;
    height_ = height;
    close();
}

void MenuBar::setItemState(int command, bool enabled, bool checked) noexcept {
    for (auto &group : groups_) {
        for (auto &item : group.items) {
            if (!item.label.empty() && item.command == command) {
                item.enabled = enabled;
                item.checked = checked;
            }
        }
    }
    if (highlighted_ && !actionable(*highlighted_))
        highlighted_.reset();
}

std::optional<std::size_t> MenuBar::titleAt(int x, int y) const noexcept {
    for (std::size_t index = 0; index < layouts_.size(); ++index) {
        if (layouts_[index].title.contains(x, y))
            return index;
    }
    return std::nullopt;
}

bool MenuBar::actionable(std::size_t row) const noexcept {
    const auto &item = groups_[*opened_].items[row];
    return item.enabled && !item.label.empty() && !layouts_[*opened_].rows[row].empty();
}

std::optional<std::size_t> MenuBar::actionableRowAt(int x, int y) const noexcept {
    const auto &layout = layouts_[*opened_];
    if (!layout.popup.contains(x, y))
        return std::nullopt;
    for (std::size_t row = 0; row < layout.rows.size(); ++row) {
        if (layout.rows[row].contains(x, y) && actionable(row))
            return row;
    }
    return std::nullopt;
}

MenuInput MenuBar::activate(std::size_t row) noexcept {
    const int command = groups_[*opened_].items[row].command;
    dismiss();
    return {true, command};
}

void MenuBar::open(std::size_t group) noexcept {
    opened_ = group;
    highlighted_.reset();
    closingTitle_.reset();
}

void MenuBar::dismiss() noexcept {
    opened_.reset();
    highlighted_.reset();
    closingTitle_.reset();
}

void MenuBar::close() noexcept {
    dismiss();
    pointerPressed_ = false;
}

bool MenuBar::openIndex(std::size_t index) noexcept {
    if (index >= layouts_.size() || layouts_[index].title.empty())
        return false;
    open(index);
    moveHighlight(true);
    return true;
}

MenuInput MenuBar::pointerDown(int x, int y) noexcept {
    if (pointerPressed_)
        return {true, {}};
    if (const auto title = titleAt(x, y)) {
        pointerPressed_ = true;
        if (opened_ == title)
            closingTitle_ = title;
        else
            open(*title);
        highlighted_.reset();
        return {true, {}};
    }
    if (!opened_ && !bar_.contains(x, y))
        return {};

    pointerPressed_ = true;
    if (opened_ && layouts_[*opened_].popup.contains(x, y))
        highlighted_ = actionableRowAt(x, y);
    else
        dismiss();
    return {true, {}};
}

MenuInput MenuBar::pointerMove(int x, int y) noexcept {
    if (!opened_)
        return {pointerPressed_ || bar_.contains(x, y), {}};
    if (const auto title = titleAt(x, y)) {
        if (opened_ != title)
            open(*title);
        highlighted_.reset();
    } else {
        closingTitle_.reset();
        highlighted_ = actionableRowAt(x, y);
    }
    return {true, {}};
}

MenuInput MenuBar::pointerUp(int x, int y) noexcept {
    if (!std::exchange(pointerPressed_, false))
        return {opened_.has_value() || bar_.contains(x, y), {}};
    if (!opened_)
        return {true, {}};

    const auto closingTitle = std::exchange(closingTitle_, std::nullopt);
    if (const auto title = titleAt(x, y)) {
        if (title == closingTitle)
            dismiss();
        else if (title != opened_)
            open(*title);
    } else if (const auto row = actionableRowAt(x, y)) {
        return activate(*row);
    } else if (!layouts_[*opened_].popup.contains(x, y)) {
        dismiss();
    } else {
        highlighted_.reset();
    }
    return {true, {}};
}

void MenuBar::moveTitle(bool forward) noexcept {
    const auto count = layouts_.size();
    if (!count)
        return;
    auto group = opened_.value_or(forward ? count - 1 : 0);
    for (std::size_t visited = 0; visited < count; ++visited) {
        group = nextIndex(group, count, forward);
        if (openIndex(group))
            return;
    }
}

void MenuBar::moveHighlight(bool forward) noexcept {
    const auto count = layouts_[*opened_].rows.size();
    if (!count)
        return;
    auto row = highlighted_.value_or(forward ? count - 1 : 0);
    for (std::size_t visited = 0; visited < count; ++visited) {
        row = nextIndex(row, count, forward);
        if (actionable(row)) {
            highlighted_ = row;
            return;
        }
    }
    highlighted_.reset();
}

MenuInput MenuBar::key(MenuKey key) noexcept {
    if (!opened_) {
        if (key != MenuKey::Open)
            return {};
        moveTitle(true);
        return {opened_.has_value(), {}};
    }

    switch (key) {
    case MenuKey::Open:
        break;
    case MenuKey::Left:
        moveTitle(false);
        break;
    case MenuKey::Right:
        moveTitle(true);
        break;
    case MenuKey::Up:
        moveHighlight(false);
        break;
    case MenuKey::Down:
        moveHighlight(true);
        break;
    case MenuKey::Escape:
        dismiss();
        break;
    case MenuKey::Enter:
        if (highlighted_)
            return activate(*highlighted_);
        break;
    }
    return {true, {}};
}

} // namespace antcolonysim
