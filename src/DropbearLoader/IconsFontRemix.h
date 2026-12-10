// Codepoints from Remix Icon v4.6.0 fonts/remixicon.css:
// https://github.com/Remix-Design/RemixIcon/blob/v4.6.0/fonts/remixicon.css
#pragma once

// Written as explicit UTF-8 byte escapes so the constants stay const char* under
// C++20, where u8 literals are char8_t and depend on the compiler's code page.

#define FONT_ICON_FILE_NAME_RI "remixicon.ttf"

#define ICON_MIN_RI 0xea58
#define ICON_MAX_RI 0xf49e

#define ICON_RI_ARROW_GO_BACK_LINE "\xEE\xA9\x98"
#define ICON_RI_CLOSE_CIRCLE_FILL "\xEE\xAE\x96"
#define ICON_RI_CLOSE_CIRCLE_LINE "\xEE\xAE\x97"
#define ICON_RI_CLOSE_FILL "\xEE\xAE\x98"
#define ICON_RI_CLOSE_LINE "\xEE\xAE\x99"
#define ICON_RI_CPU_LINE "\xEE\xAF\xB0"
#define ICON_RI_DELETE_BIN_FILL "\xEE\xB0\xA9"
#define ICON_RI_DELETE_BIN_LINE "\xEE\xB0\xAA"
#define ICON_RI_EXPAND_WIDTH_LINE "\xEF\x92\x9E"
#define ICON_RI_FILE_ADD_LINE "\xEE\xB3\x89"
#define ICON_RI_FILE_COPY_FILL "\xEE\xB3\x94"
#define ICON_RI_FILE_COPY_LINE "\xEE\xB3\x95"
#define ICON_RI_FOLDER_ADD_LINE "\xEE\xB5\x9A"
#define ICON_RI_MAGIC_FILL "\xEE\xBB\xA9"
#define ICON_RI_MAGIC_LINE "\xEE\xBB\xAA"
#define ICON_RI_PENCIL_LINE "\xEE\xBF\xA0"
#define ICON_RI_SAVE_3_FILL "\xEF\x82\xB0"
#define ICON_RI_SAVE_3_LINE "\xEF\x82\xB1"
#define ICON_RI_SETTINGS_3_FILL "\xEF\x83\xA5"
#define ICON_RI_SETTINGS_3_LINE "\xEF\x83\xA6"
#define ICON_RI_TIMER_LINE "\xEF\x88\x95"
