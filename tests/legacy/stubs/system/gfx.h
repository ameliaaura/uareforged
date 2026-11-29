// Stub (tests/gfx_legacy_roundtrip.sh): the renderer calls the settings file makes, doing nothing.
#pragma once
namespace GFX
{
struct LegacyTestEngine
{
    void SetRenderV2(bool) {}
    void SetGround(bool) {}
    void ShadowsApply() {}
    void SetFadeRound(bool) {}
};
static LegacyTestEngine Engine;
}
