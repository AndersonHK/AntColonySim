#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace antcolonysim {

struct MenuItem {
    int command{};
    std::string label;
    bool enabled = true;
    bool checked = false;
};

struct MenuGroup {
    std::string label;
    std::vector<MenuItem> items;
};

struct MenuRect {
    int left{}, top{}, right{}, bottom{};

    [[nodiscard]] constexpr bool empty() const noexcept {
        return left >= right || top >= bottom;
    }
    [[nodiscard]] constexpr bool contains(int x, int y) const noexcept {
        return x >= left && x < right && y >= top && y < bottom;
    }
};

struct MenuGroupLayout {
    MenuRect title;
    MenuRect popup;
    // Row indices match MenuGroup::items. Empty rectangles represent clipped rows.
    std::vector<MenuRect> rows;
};

enum class MenuKey { Open, Left, Right, Up, Down, Escape, Enter };

struct MenuInput {
    bool consumed = false;
    std::optional<int> command;
};

class MenuBar final {
  public:
    static constexpr int canvasWidth = 640;
    static constexpr int canvasHeight = 480;
    static constexpr int cellWidth = 7;
    static constexpr int barHeight = 17;
    static constexpr int rowHeight = 15;
    static constexpr int titleTextOffset = 6;
    static constexpr int rowTextOffset = 18;

    explicit MenuBar(std::vector<MenuGroup> groups = {});

    void setGroups(std::vector<MenuGroup> groups);
    void resize(int width, int height);
    void setItemState(int command, bool enabled, bool checked) noexcept;
    [[nodiscard]] const std::vector<MenuGroup> &groups() const noexcept {
        return groups_;
    }
    [[nodiscard]] const std::vector<MenuGroupLayout> &layout() const noexcept {
        return layouts_;
    }
    [[nodiscard]] std::optional<std::size_t> openGroup() const noexcept {
        return opened_;
    }
    [[nodiscard]] std::optional<std::size_t> highlightedItem() const noexcept {
        return highlighted_;
    }
    [[nodiscard]] bool tracksPointer() const noexcept {
        return pointerPressed_;
    }

    [[nodiscard]] bool openIndex(std::size_t index) noexcept;
    [[nodiscard]] MenuInput pointerDown(int x, int y) noexcept;
    [[nodiscard]] MenuInput pointerMove(int x, int y) noexcept;
    [[nodiscard]] MenuInput pointerUp(int x, int y) noexcept;
    [[nodiscard]] MenuInput key(MenuKey key) noexcept;
    void close() noexcept;

  private:
    [[nodiscard]] std::optional<std::size_t> titleAt(int x, int y) const noexcept;
    [[nodiscard]] std::optional<std::size_t> actionableRowAt(int x, int y) const noexcept;
    [[nodiscard]] bool actionable(std::size_t row) const noexcept;
    [[nodiscard]] MenuInput activate(std::size_t row) noexcept;
    void moveTitle(bool forward) noexcept;
    void moveHighlight(bool forward) noexcept;
    void open(std::size_t group) noexcept;
    void dismiss() noexcept;

    std::vector<MenuGroup> groups_;
    std::vector<MenuGroupLayout> layouts_;
    MenuRect bar_{0, 0, canvasWidth, barHeight};
    int height_ = canvasHeight;
    std::optional<std::size_t> opened_;
    std::optional<std::size_t> highlighted_;
    std::optional<std::size_t> closingTitle_;
    bool pointerPressed_ = false;
};

} // namespace antcolonysim
