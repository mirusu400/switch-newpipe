#pragma once

#include <algorithm>
#include <borealis.hpp>

namespace newpipe {

// Let Borealis decide which row to visit, including scrolling, hidden buttons
// and the edges of the grid. Only replace its default card within that row.
class GridRow final : public brls::Box {
public:
    GridRow() : brls::Box(brls::Axis::ROW) {}

    size_t columnOf(brls::View* card) {
        const auto& cards = getChildren();
        const auto it = std::find(cards.begin(), cards.end(), card);
        return it == cards.end() ? 0 : static_cast<size_t>(it - cards.begin());
    }

    brls::View* cardAt(size_t column) {
        const auto& cards = getChildren();
        if (cards.empty()) return nullptr;
        return cards[std::min(column, cards.size() - 1)]->getDefaultFocus();
    }

    brls::View* getNextFocus(brls::FocusDirection direction, brls::View* current) override {
        auto* target = brls::Box::getNextFocus(direction, current);
        if (direction != brls::FocusDirection::UP && direction != brls::FocusDirection::DOWN)
            return target;
        if (!target || !target->hasParent()) return target;
        auto* row = dynamic_cast<GridRow*>(target->getParent());
        if (!row || row == this || row->getParent() != getParent()) return target;
        if (auto* card = row->cardAt(columnOf(current))) return card;
        return target;
    }
};

}  // namespace newpipe
