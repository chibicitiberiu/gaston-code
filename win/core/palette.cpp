/* palette.cpp -- ScreenPalette, out of line. See core/rc_cpp.h. */
#include "core/rc_cpp.h"

ScreenPalette::ScreenPalette(HDC mem, HDC screen) : d(0), pal(0), prev(0)
{
    if (!(GetDeviceCaps(screen, RASTERCAPS) & RC_PALETTE))
        return;
    struct { WORD ver; WORD n; PALETTEENTRY e[256]; } lp;
    lp.ver = 0x300;
    lp.n = (WORD)GetSystemPaletteEntries(screen, 0, 256, lp.e);
    if (lp.n == 0)
        return;
    pal = CreatePalette((LOGPALETTE *)&lp);
    if (!pal)
        return;
    d = mem;
    prev = SelectPalette(mem, pal, FALSE);
    RealizePalette(mem);
}

ScreenPalette::~ScreenPalette()
{
    if (d && prev) SelectPalette(d, prev, FALSE);
    if (pal) DeleteObject(pal);
}
