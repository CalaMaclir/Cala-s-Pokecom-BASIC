#pragma once

namespace rmb::console_layout {

// Shared by the LCD scroll boundary and every REPL/menu body origin.
constexpr int status_rows = 3;

} // namespace rmb::console_layout

namespace rmb::editor_layout {

// Editor chrome keeps the 6x8 grid; only source rows use the selected font.
constexpr int header_rows = 3;
constexpr int footer_first_row = 36;
constexpr int legacy_cell_height = 8;
constexpr int text16_cell_height = 16;
constexpr int text16_top = header_rows * legacy_cell_height;
constexpr int text16_rows =
    (footer_first_row * legacy_cell_height - text16_top) /
    text16_cell_height;

} // namespace rmb::editor_layout
