#pragma once

#include "newpipe/models.hpp"

namespace newpipe {
void open_video_menu(const std::vector<StreamItem>& items, size_t index);
void open_play_queue(size_t selected = 0);
} // namespace newpipe
