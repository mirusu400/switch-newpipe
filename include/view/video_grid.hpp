#pragma once
#include <algorithm>
#include <functional>
#include "view/stream_card.hpp"
#include "view/video_menu.hpp"
#include "view/grid_row.hpp"
#include "newpipe/i18n.hpp"
#include "newpipe/log.hpp"

namespace newpipe {
using VideoAction = std::function<void(size_t)>;
enum class VideoRows { Paged, All };

// Keep the existing rows and scroll position. Only newly revealed cards
// start thumbnail loads. The owner clears the grid when replacing items.
inline void append_video_rows(brls::Box* grid, const std::vector<StreamItem>& items,
                              VideoAction play, VideoAction info, VideoRows mode = VideoRows::Paged,
                              size_t start = 0, size_t startColumn = 0) {
    constexpr size_t kGridColumns = 4;
    const size_t end = mode == VideoRows::All ? items.size() : std::min(items.size(), start + 2 * kGridColumns);
    logf("feed: render %zu-%zu total=%zu", start, end, items.size());
    GridRow* lastRow = nullptr;
    brls::View* first = nullptr;
    for (size_t i = start; i < end; i += kGridColumns) {
        auto* row = new GridRow();
        row->setMarginBottom(8);

        for (size_t j = i; j < i + kGridColumns && j < end; j++) {
            auto* card = new StreamCard();
            card->setData(items[j]);
            const size_t idx = j;
            card->registerClickAction([play, idx](brls::View*) {
                play(idx);
                return true;
            });
            card->registerAction(newpipe::tr("common/info"), brls::ControllerButton::BUTTON_Y, [info, idx](brls::View*) {
                info(idx);
                return true;
            });
            card->registerAction(tr("queue/menu"), brls::BUTTON_RT, [&items, idx](brls::View*) {
                open_video_menu(items, idx);
                return true;
            });
            card->addGestureRecognizer(new brls::TapGestureRecognizer(card));
            row->addView(card);
        }

        grid->addView(row);
        if (i == start) first = row->cardAt(startColumn);
        lastRow = row;
    }
    if (start && first) brls::Application::giveFocus(first);
    if (!lastRow || end == items.size()) return;
    auto* more = new brls::Button();
    more->setText(tr("detail/more_action"));
    more->setHeight(52);
    more->registerClickAction([grid, &items, play, info, end, more, lastRow](brls::View*) {
        if (more->getVisibility() == brls::Visibility::GONE) return true;
        more->setVisibility(brls::Visibility::GONE);
        const size_t column = lastRow->columnOf(lastRow->getLastFocusedView());
        append_video_rows(grid, items, play, info, VideoRows::Paged, end, column);
        return true;
    });
    grid->addView(more);
}
} // namespace newpipe
