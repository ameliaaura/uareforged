// A released version's graphics settings writer, as a tool (tests/gfx_legacy_roundtrip.sh builds it from that
// version's own src/gfxsettings.cpp): opens the file the way the game does at start, optionally picks a preset
// in Options > Graphics, and saves (OK), so the file is exactly what that version writes.
//   gfx_legacy_tool <gfx.txt> [preset]
#include "gfxsettings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if ( argc < 2 )
        return 2;
#ifdef _WIN32
    _putenv_s("UA_GFX_FILE", argv[1]);
#else
    setenv("UA_GFX_FILE", argv[1], 1);
#endif
    GfxSettings::Init();
    if ( argc > 2 )
    {
        for (int p = 0; p <= GfxSettings::PRESET_ULTRA; p++)
            if ( !strcmp(GfxSettings::PresetKey(p), argv[2]) )
                GfxSettings::SetPreset(p);
    }
    return GfxSettings::Save() ? 0 : 1;
}
