#include "../native/MenuBar.h"

#include <stdexcept>
#include <string>

namespace {

using antcolonysim::MenuBar;
using antcolonysim::MenuKey;
using antcolonysim::MenuRect;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

MenuBar makeBar() {
    return MenuBar({
        {"Project", {{0, "Open"}, {0, ""}, {20, "Unavailable", false}, {17, "Close"}}},
        {"Options", {{34, "Preview", true, true}, {35, "Preferences"}}},
    });
}

void clickTitle(MenuBar &bar, std::size_t index) {
    const auto &title = bar.layout()[index].title;
    require(bar.pointerDown(title.left + 2, title.top + 2).consumed && bar.tracksPointer(),
            "Title pointer down did not capture the press");
    require(bar.pointerUp(title.left + 2, title.top + 2).consumed && !bar.tracksPointer(),
            "Title pointer up did not finish the press");
}

void checkMouse() {
    auto bar = makeBar();
    const auto &group = bar.layout().front();
    const MenuRect outside{300, 200, 301, 201};
    require(group.title.left == 0 && group.title.bottom == MenuBar::barHeight &&
                group.popup.top == MenuBar::barHeight && group.popup.left == 0 &&
                group.rows[0].bottom - group.rows[0].top == MenuBar::rowHeight,
            "Menu layout did not apply the software desktop metrics");
    require(!bar.pointerDown(outside.left, outside.top).consumed,
            "Closed menu intercepted desktop content");

    clickTitle(bar, 0);
    require(bar.openGroup() == 0 && !bar.highlightedItem(), "Title click did not open the popup");
    for (const auto inactive : {group.rows[1], group.rows[2]}) {
        const auto hover = bar.pointerMove(inactive.left, inactive.top);
        const auto down = bar.pointerDown(inactive.left, inactive.top);
        const auto up = bar.pointerUp(inactive.left, inactive.top);
        require(hover.consumed && down.consumed && up.consumed && !up.command &&
                    bar.openGroup() == 0 && !bar.highlightedItem(),
                "Separator or disabled row activated an action");
    }

    const auto first = group.rows.front();
    require(bar.pointerMove(first.left, first.top).consumed && bar.highlightedItem() == 0,
            "Hover did not select the first actionable row");
    require(bar.pointerDown(first.left, first.top).consumed,
            "Action row did not capture the pointer");
    const auto click = bar.pointerUp(first.left, first.top);
    require(click.consumed && click.command == 0 && !bar.openGroup(),
            "Click-open/click-choice failed");

    require(bar.pointerDown(group.title.left + 2, group.title.top + 2).consumed,
            "Drag did not start over the title");
    const auto &other = bar.layout()[1];
    require(bar.pointerMove(other.title.left + 2, other.title.top + 2).consumed &&
                bar.openGroup() == 1,
            "Hover did not switch the active title");
    require(bar.pointerMove(other.rows[1].left, other.rows[1].top).consumed &&
                bar.highlightedItem() == 1,
            "Dragging across a different menu did not highlight the new row");
    const auto drag = bar.pointerUp(other.rows[1].left, other.rows[1].top);
    require(drag.consumed && drag.command == 35 && !bar.openGroup(), "Press-drag-release failed");

    clickTitle(bar, 0);
    clickTitle(bar, 0);
    require(!bar.openGroup(), "Clicking the active title did not close it");

    clickTitle(bar, 0);
    require(bar.pointerDown(outside.left, outside.top).consumed && !bar.openGroup() &&
                bar.tracksPointer(),
            "Clicking away did not dismiss and consume the pointer down");
    require(bar.pointerUp(outside.left, outside.top).consumed && !bar.tracksPointer(),
            "Clicking away leaked the pointer up after dismissing");
    require(!bar.pointerDown(outside.left, outside.top).consumed,
            "The next outside click remained captured");
}

void checkKeyboard() {
    auto bar = makeBar();
    require(!bar.key(MenuKey::Enter).consumed && !bar.key(MenuKey::Escape).consumed,
            "Closed menus swallowed keyboard input");
    require(bar.key(MenuKey::Open).consumed && bar.openGroup() == 0 && bar.highlightedItem() == 0,
            "Keyboard activation did not choose the first actionable item");
    require(bar.key(MenuKey::Down).consumed && bar.highlightedItem() == 3,
            "Down arrow did not skip separator and disabled rows");
    require(bar.key(MenuKey::Down).consumed && bar.highlightedItem() == 0 &&
                bar.key(MenuKey::Up).consumed && bar.highlightedItem() == 3,
            "Row navigation did not wrap");

    bar.setItemState(17, false, true);
    require(!bar.groups()[0].items[3].enabled && bar.groups()[0].items[3].checked &&
                !bar.highlightedItem() && !bar.key(MenuKey::Enter).command,
            "State update left a disabled action selectable");
    require(bar.key(MenuKey::Left).consumed && bar.openGroup() == 1 && bar.highlightedItem() == 0 &&
                bar.key(MenuKey::Right).consumed && bar.openGroup() == 0,
            "Horizontal navigation did not wrap across titles");
    const auto enter = bar.key(MenuKey::Enter);
    require(enter.consumed && enter.command == 0 && !bar.openGroup(),
            "Enter did not dispatch exactly one row");
    require(!bar.key(MenuKey::Enter).command, "Enter dispatched after the menu closed");

    const auto &title = bar.layout().front().title;
    require(bar.pointerDown(title.left + 2, title.top + 2).consumed &&
                bar.key(MenuKey::Escape).consumed && !bar.openGroup() &&
                bar.pointerUp(-1, -1).consumed,
            "Escape did not dismiss while preserving ownership of an active press");
}

void checkClipping() {
    auto bar = MenuBar({
        {std::string(85, 'X'), {{7, "Test"}}},
        {"Title", std::vector<antcolonysim::MenuItem>(40, {9, std::string(80, 'Y')})},
        {"Offscreen", {{10, "Hidden"}}},
    });
    const auto &edge = bar.layout()[1];
    require(edge.popup.right == MenuBar::canvasWidth &&
                edge.popup.bottom <= MenuBar::canvasHeight && edge.popup.left < edge.title.left &&
                edge.rows.size() == 40 && !edge.rows[29].empty() && edge.rows[30].empty() &&
                bar.layout()[2].title.empty(),
            "Popup layout overran the software desktop");
    require(bar.key(MenuKey::Open).consumed && bar.key(MenuKey::Right).consumed &&
                bar.openGroup() == 1 && bar.key(MenuKey::Up).consumed &&
                bar.highlightedItem() == 29,
            "Keyboard offered a row outside the visible popup");
    require(bar.key(MenuKey::Right).consumed && bar.openGroup() == 0,
            "Keyboard opened a title outside the visible bar");

    bar.setGroups({{"Empty", {}}, {"Disabled", {{20, "Item", false}}}});
    require(!bar.openGroup() && bar.key(MenuKey::Open).consumed && !bar.highlightedItem() &&
                bar.key(MenuKey::Right).consumed && !bar.key(MenuKey::Enter).command,
            "Empty or entirely disabled menu offered an action");
}

void checkMnemonic() {
    auto bar = makeBar();
    bar.setItemState(34, false, true);
    require(bar.openIndex(1) && bar.openGroup() == 1 && bar.highlightedItem() == 1 &&
                !bar.tracksPointer(),
            "Opening a mnemonic did not focus the first actionable row in the named group");
    require(!bar.openIndex(2) && bar.openGroup() == 1 && bar.highlightedItem() == 1,
            "An unknown mnemonic replaced the current menu");
    require(bar.key(MenuKey::Enter).command == 35 && !bar.openGroup(),
            "Enter did not execute the row focused by mnemonic activation");
    require(bar.openIndex(0) && bar.key(MenuKey::Escape).consumed && bar.openIndex(1) &&
                bar.groups()[1].items[0].checked && !bar.groups()[1].items[0].enabled,
            "Switching menus discarded checked or enabled state");

    bar.setGroups({{"", {{1, "Hidden"}}},
                   {std::string(MenuBar::canvasWidth, 'A'), {{2, "Visible"}}},
                   {"Clipped", {{3, "Hidden"}}}});
    require(!bar.openIndex(0) && !bar.openIndex(2) && !bar.openGroup() && bar.openIndex(1),
            "A mnemonic opened a title outside the visible menu bar");
}

} // namespace

void checkMenuBar() {
    checkMouse();
    checkKeyboard();
    checkClipping();
    checkMnemonic();
}
