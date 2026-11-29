#include "shell_panel.h"

#include <algorithm>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "font.h"
#include "lstvw.h"
#include "text_wrap.h"

#include <vector>

namespace ShellPanel
{

static CmdStream s_box;   // reused each frame

static int BoxH(NC_STACK_ypaworld *yw, GuiList &list, int rows)
{
    return list.upperVborder + rows * yw->_fontH + list.lowerVborder;
}

int ShownRows(NC_STACK_ypaworld *yw, int msgRows, int maxRows, int minRows)
{
    const int band = (int)(yw->_screenSize.y * (kBottom - kTop));
    // borders of the three boxes + the name row + the message rows
    const int frame = 6 * yw->_fontBorderH + (1 + msgRows) * yw->_fontH;
    const int shown = (band - frame) / yw->_fontH;
    return std::max(minRows, std::min(shown, maxRows));
}

int Place(NC_STACK_ypaworld *yw, GuiList &list, int msgRows)
{
    const int top = (int)(yw->_screenSize.y * kTop);
    list.SetRect(yw, -1, top + BoxH(yw, list, 1));
    const int bottom = (int)(yw->_screenSize.y * kBottom + 0.5f);
    const int msgTop = list.y + list.h;
    int pad = 0;
    while ( pad < 32 && msgTop + BoxH(yw, list, msgRows + pad) < bottom )
        pad++;
    return pad;
}

static void Row(NC_STACK_ypaworld *yw, CmdStream *c, int width, const std::string &text, int colour)
{
    FontUA::ColumnItem col;
    col.txt = text;
    col.width = width - 2 * yw->_fontBorderW + 1;
    col.fontID = 0;
    col.spaceChar = 102;
    col.prefixChar = 102;
    col.postfixChar = 102;
    col.flags = 37;
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '{');
    const SDL_Color &clr = colour == 2 ? yw->_iniColors[63] : (colour == 1 ? yw->_iniColors[60] : yw->_iniColors[61]);
    FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
    FontUA::FormateColumnItem(yw, c, 1, &col);
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

// a 1998 box as wide as the list with its top edge at `top`
static void Box(NC_STACK_ypaworld *yw, GuiList &list, int top, const std::string *texts, const int *colours, int n, int pad)
{
    CmdStream &box = s_box;
    box.clear();
    const int bw = list.w;
    FontUA::reset_tileset(&box, 0);
    FontUA::set_center_xpos(&box, list.x - yw->_screenSize.x / 2);
    FontUA::set_center_ypos(&box, top - yw->_screenSize.y / 2);
    FontUA::set_yheight(&box, list.upperVborder);
    FontUA::store_s8(&box, 'u');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'v');
    FontUA::store_s8(&box, 'w');
    FontUA::next_line(&box);
    static const std::string kBlank(" ");
    for (int i = 0; i < n; i++)
        Row(yw, &box, bw, texts[i].empty() ? kBlank : texts[i], colours[i]);
    for (int i = 0; i < pad; i++)
        Row(yw, &box, bw, kBlank, 0);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_yoff(&box, yw->_guiTiles[0]->h - list.lowerVborder);
    FontUA::store_s8(&box, 'x');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'y');
    FontUA::store_s8(&box, 'z');
    FontUA::set_end(&box);
    GFX::Engine.ProcessDrawSeq(box);
}

void DrawTitle(NC_STACK_ypaworld *yw, GuiList &list, const std::string &title)
{
    const int c = 1;
    Box(yw, list, list.y - BoxH(yw, list, 1), &title, &c, 1, 0);
}

void DrawMessages(NC_STACK_ypaworld *yw, GuiList &list, const std::string &l1, int c1, const std::string &l2, int c2, int pad)
{
    // a message wider than the box (the 1998 look's font is wider) goes on into the blank rows under it,
    // measured in the font the rows are drawn with (as the confirm box)
    TileMap *font = GFX::Engine.GetTileset(0);
    auto measure = [font](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return (w >= 0 || !font) ? w : font->GetWidth(t);
    };
    const int room = list.w - 4 * yw->_fontBorderW;
    std::vector<std::string> t;
    std::vector<int> c;
    int spare = pad;
    const std::string msg[2] = { l1, l2 };
    const int col[2] = { c1, c2 };
    for (int i = 0; i < 2; i++)
    {
        const std::vector<std::string> lines = TextWrap::WrapLines(msg[i], measure, room, 1 + spare);
        spare -= (int)lines.size() - 1;
        for (const std::string &l : lines)
        {
            t.push_back(l);
            c.push_back(col[i]);
        }
    }
    Box(yw, list, list.y + list.h, t.data(), c.data(), (int)t.size(), spare);
}

}
