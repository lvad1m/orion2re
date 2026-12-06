#include "pch.h"

#include "game/chronicle.h"
#include "game/gendraw.h"
#include "game/palette.h"
#include "game/remap.h"

#include <cstring>

// The chronicle's window (chronicle.h, docs/LocalLLM/human-ui.md stage 1): a dimmed screen and a panel of PANEL_WIDTH
// pixels centred on it, the title, then the lines in font LINE_FONT under the heading of their group (font HEADING_FONT,
// the other text colours). Lines that do not fit go to the next page, whose top repeats the heading; every page has the
// height of the tallest, so a page covers the one before. One hidden field covers the screen with the Esc hotkey: a click
// or Esc turns the page, after the last page the window closes. Modelled on Choice_Box (choice_box.cpp): the same startup
// and cleanup.
namespace GENDRAW {

    namespace {
        constexpr int16_t PANEL_WIDTH = 560;
        constexpr int16_t MARGIN = 14;
        constexpr int16_t INDENT = 8;
        constexpr int16_t TITLE_HEIGHT = 30;
        constexpr int16_t HINT_HEIGHT = 22;
        constexpr int16_t PANEL_MAX_HEIGHT = 450;
        constexpr int16_t LINE_GAP = 3;
        constexpr int16_t HEADING_GAP = 5;
        constexpr int16_t LINE_FONT = 2;
        constexpr int16_t HEADING_FONT = 3;
        constexpr int16_t SCREEN_WIDTH = 640;
        constexpr int16_t SCREEN_HEIGHT = 480;
        constexpr int16_t BODY_MAX_HEIGHT = PANEL_MAX_HEIGHT - TITLE_HEIGHT - HINT_HEIGHT - MARGIN;

        struct s_item {
            bool heading = false;
            uint8_t group = 0;
            const char* text = nullptr;
            int16_t height = 0;
        };

        struct s_page {
            size_t from = 0;
            size_t to = 0;
            bool repeat_heading = false;  // the page starts inside a group
            int16_t body = 0;
        };

        void Set_Font_(int16_t font, uint8_t color_1, uint8_t color_2) {
            s_colors colors = *MISC::Font_Colors2(font, color_1, color_2);
            fonts::Set_Remap_Font_Style(font, &colors);
            fonts::Set_Font_LF(0x12);
        }

        int16_t Gap_(const s_item& item) {
            return item.heading ? HEADING_GAP : LINE_GAP;
        }
    } // namespace

    void Darken_For_Report_Window() {
        // A star system shown just before (the scouts' report of a new system, mainpups.cpp) packs its planets' colours
        // into 0xC0..0xFF, where the text box colours live, and leaves the remap table of its pictures behind; the window
        // would be drawn in the planets' colours. Take the range back from the main palette and make the remap table the
        // identity, so that a text box colour is the palette index it names.
        fonts::Load_Palette(0, 0xC0, 0xFF);
        for (int32_t i = 0; i < 256; ++i) remap::picture_remap_color_list[i] = static_cast<uint8_t>(i);
        // The darkening table is built for a palette: a window that comes first in a turn finds the table of the last screen
        // (the diplomats', a battle's), so build it again for the palette in use, as the main screen does before it darkens.
        palette::Set_Palette_Changes(0, 0xFF);
        remap::Update_Glass_Remap_Colors();
        graphics::Darken_Fill(0, 0, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1);
    }

    void Chronicle_Box(const char* title, const std::vector<std::pair<uint8_t, std::string>>& lines,
        const char* const headings[chronicle::GROUP_COUNT], const char* hint) {
        if (lines.empty()) return;
        uint8_t line_1;
        uint8_t line_2;
        uint8_t head_1;
        uint8_t head_2;
        TEXTBOX::Get_Mox_Text_Box_Base_Colors(2, &line_1, &line_2);
        TEXTBOX::Get_Mox_Text_Box_Base_Colors(1, &head_1, &head_2);
        Message_Box_Startup();

        const int16_t inner = PANEL_WIDTH - 2 * MARGIN;

        // The items with their heights: a heading before each group's first line.
        int16_t heading_height[chronicle::GROUP_COUNT] = {};
        Set_Font_(HEADING_FONT, head_1, head_2);
        for (int32_t g = 0; g < chronicle::GROUP_COUNT; ++g) {
            heading_height[g] = FMTPARA::Get_Formatted_Paragraph_Max_Height(inner, headings[g]);
        }
        std::vector<s_item> items;
        int32_t last_group = -1;
        Set_Font_(LINE_FONT, line_1, line_2);
        for (const auto& line : lines) {
            const uint8_t group = line.first < chronicle::GROUP_COUNT ? line.first : 0;
            if (group != last_group) {
                items.push_back(s_item{true, group, headings[group], heading_height[group]});
                last_group = group;
            }
            const int16_t height = FMTPARA::Get_Formatted_Paragraph_Max_Height(inner - INDENT, line.second.c_str());
            items.push_back(s_item{false, group, line.second.c_str(), std::min<int16_t>(height, BODY_MAX_HEIGHT / 2)});
        }

        // The pages. A heading is not left alone at the bottom of a page.
        std::vector<s_page> pages;
        for (size_t i = 0; i < items.size();) {
            s_page page;
            page.from = i;
            page.repeat_heading = !items[i].heading;
            page.body = page.repeat_heading ? heading_height[items[i].group] + HEADING_GAP : 0;
            size_t n = i;
            while (n < items.size()) {
                int16_t need = items[n].height + Gap_(items[n]);
                if (items[n].heading && n + 1 < items.size()) need += items[n + 1].height;
                if (n > i && page.body + need > BODY_MAX_HEIGHT) break;
                page.body += items[n].height + Gap_(items[n]);
                ++n;
            }
            page.to = n;
            pages.push_back(page);
            i = n;
        }
        int16_t tallest = 0;
        for (const s_page& page : pages) tallest = std::max(tallest, page.body);
        const int16_t panel_height = std::min<int16_t>(PANEL_MAX_HEIGHT, TITLE_HEIGHT + tallest + HINT_HEIGHT + MARGIN);
        const int16_t px = (SCREEN_WIDTH - PANEL_WIDTH) / 2;
        const int16_t py = (SCREEN_HEIGHT - panel_height) / 2;

        fields::Add_Hidden_Field(0, 0, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1, "\x1B", 0x29);
        Darken_For_Report_Window();
        for (size_t p = 0; p < pages.size(); ++p) {
            const s_page& page = pages[p];
            graphics::Fill(px, py, px + PANEL_WIDTH - 1, py + panel_height - 1, 0);
            graphics::Box(px, py, PANEL_WIDTH, panel_height, 2, line_2);

            Set_Font_(4, line_1, line_2);
            fonts::Print_Centered(px + PANEL_WIDTH / 2, py + 8, title);

            int16_t y = py + TITLE_HEIGHT;
            if (page.repeat_heading) {
                const uint8_t group = items[page.from].group;
                Set_Font_(HEADING_FONT, head_1, head_2);
                FMTPARA::Print_Formatted_Paragraph(px + MARGIN, y, inner, headings[group], 0);
                y += heading_height[group] + HEADING_GAP;
            }
            for (size_t n = page.from; n < page.to; ++n) {
                const s_item& item = items[n];
                if (item.heading) {
                    Set_Font_(HEADING_FONT, head_1, head_2);
                    FMTPARA::Print_Formatted_Paragraph(px + MARGIN, y, inner, item.text, 0);
                } else {
                    Set_Font_(LINE_FONT, line_1, line_2);
                    FMTPARA::Print_Formatted_Paragraph(px + MARGIN + INDENT, y, inner - INDENT, item.text, 0);
                }
                y += item.height + Gap_(item);
            }

            // The hint at the bottom, "{page}/{pages}" replaced.
            std::string bottom = hint != nullptr ? hint : "";
            const char* const mark = "{page}/{pages}";
            const size_t at = bottom.find(mark);
            if (at != std::string::npos) {
                bottom.replace(at, std::strlen(mark), std::to_string(p + 1) + "/" + std::to_string(pages.size()));
            }
            Set_Font_(LINE_FONT, head_1, head_2);
            fonts::Print_Centered(px + PANEL_WIDTH / 2, py + panel_height - HINT_HEIGHT + 4, bottom.c_str());

            video::Copy_Off_To_Back();
            setvesa::Add_Square_To_Scan_List(0, 0, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1);
            RUSS::Mox_Sync_Update();

            int16_t input = 0;
            do {
                timer::Mark_Time();
                input = fields::Get_Input();
                if (input == 0) RUSS::Mox_Sync_Update();
                timer::Release_Time(2);
            } while (input == 0);
        }

        Message_Box_Cleanup();
        MOX::FULL_DRAW_SCREEN_FLAG = 1;
    }

} // namespace GENDRAW
