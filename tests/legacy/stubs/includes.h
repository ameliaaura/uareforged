// Stub for building a released version's src/gfxsettings.cpp on its own (tests/gfx_legacy_roundtrip.sh).
#pragma once
#include <stdint.h>
#include <strings.h>
namespace Common { struct Point { int x = 1920, y = 1080; }; }
namespace System { inline Common::Point GetResolution() { return Common::Point(); } }
