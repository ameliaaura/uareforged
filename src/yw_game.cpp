#include <unordered_map>
#include <map>
#include <algorithm>
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#include "vr/vr_radio.h"
#endif
#include <inttypes.h>
#include <string.h>
#include <math.h>
#include "env.h"
#include "join_run_net.h"
#include "includes.h"
#include "yw_internal.h"
#include "pad_script.h"
#include "yw.h"
#include "skirmish.h"
#include "coop_page.h"
#include "kill_credit_hooks.h"
#include "game_clock.h"
#include "yw_net.h"
#include "windp.h"
#include "loaders.h"
#include "reforge.h"
#include "reforge_fx.h"
#include "reforge_trails.h"
#include "reforge_marks.h"
#include "gfxsettings.h"
#include "aituning.h"
#include "obj3d.h"

#include "yparobo.h"
#include "ypagun.h"
#include "font.h"
#include "gui/uacommon.h"
#include "system/inivals.h"
#include "system/perf.h"
#include "reforge_sky.h"
#include "background_mode.h"
#include "wrapal.h"
#include "render_scale.h"
#include "look_switch.h"
#include <algorithm>
#include <chrono>
#include <limits>
#include <list>
#include <map>

extern uint32_t bact_id;


NC_STACK_bitmap * loadDisk_screen(NC_STACK_ypaworld *yw)
{
    SFXEngine::SFXe.StopMusicTrack();

    const char *v3;

    if ( yw->_screenSize.x <= 360 )
        v3 = "disk320.ilbm";
    else if ( yw->_screenSize.x > 600 )
        v3 = "disk640.ilbm";
    else
        v3 = "disk512.ilbm";

    std::string oldRsrc = Common::Env.SetPrefix("rsrc", "data:mc2res");

    NC_STACK_bitmap *disk = Utils::ProxyLoadImage({
        {NC_STACK_rsrc::RSRC_ATT_NAME, std::string(v3)},
        {NC_STACK_bitmap::BMD_ATT_CONVCOLOR, (int32_t)1}});

    Common::Env.SetPrefix("rsrc", oldRsrc);

    return disk;
}

void draw_splashScreen(NC_STACK_ypaworld *yw, NC_STACK_bitmap *splashScreen)
{
    if ( splashScreen )
    {
        GFX::rstr_arg204 a4;

        a4.pbitm = splashScreen->GetBitmap();

        a4.float4  = Common::FRect(-1.0, -1.0, 1.0, 1.0);
        a4.float14 = Common::FRect(-1.0, -1.0, 1.0, 1.0);

        GFX::displ_arg263 v4;
        if (yw->_mousePointers[5])
            v4.bitm = yw->_mousePointers[5]->GetBitmap();
        v4.pointer_id = 6;

        GFX::Engine.SetCursor(v4.pointer_id, 0);

        GFX::Engine.BeginFrame();
        GFX::Engine.raster_func202(&a4);
        GFX::Engine.EndFrame();

        GFX::Engine.BeginFrame();
        GFX::Engine.raster_func202(&a4);
        GFX::Engine.EndFrame();
    }
}

void drawSplashScreenWithTOD(NC_STACK_ypaworld *yw, NC_STACK_bitmap *splashScreen, const std::string &text)
{
    if ( splashScreen )
    {
        GFX::rstr_arg204 a4;

        a4.pbitm = splashScreen->GetBitmap();

        a4.float4  = Common::FRect(-1.0, -1.0, 1.0, 1.0);
        a4.float14 = Common::FRect(-1.0, -1.0, 1.0, 1.0);

        GFX::displ_arg263 v4;
        if (yw->_mousePointers[5])
            v4.bitm = yw->_mousePointers[5]->GetBitmap();
        v4.pointer_id = 6;

        GFX::Engine.SetCursor(v4.pointer_id, 0);

        GFX::Engine.BeginFrame();
        GFX::Engine.raster_func202(&a4);
        splashScreen_OutText(yw, text, yw->_screenSize.x / 7, yw->_screenSize.y / 5);
        GFX::Engine.EndFrame();

        GFX::Engine.BeginFrame();
        GFX::Engine.raster_func202(&a4);
        splashScreen_OutText(yw, text, yw->_screenSize.x / 7, yw->_screenSize.y / 5);
        GFX::Engine.EndFrame();
    }
}

void NC_STACK_ypaworld::PowerStationErase(cellArea *cell)
{
    if (!cell) return;
    
    auto it = _powerStations.find(cell->Id);
    if (it == _powerStations.end())
    {
        /* Oh no, power station info for this sector does not exist.
           So just clear sector purpose field if it was PowerStation*/
        if (cell->PurposeType == cellArea::PT_POWERSTATION)
        {
            cell->PurposeIndex = 0;
            cell->PurposeType = cellArea::PT_NONE;
        }
        
        return;
    }
    
    _powerStations.erase(it);
    
    cell->PurposeIndex = 0;
    cell->PurposeType = cellArea::PT_NONE;
    
    _lvlBuildingsMap(cell->CellId) = 0;
}

void sb_0x44ca90__sub2(NC_STACK_ypaworld *yw, TLevelDescription *mapp)
{
    if (!mapp->Palettes.empty())
    {
        if (!mapp->Palettes[0].empty())
        {
            NC_STACK_bitmap *ilbm = Utils::ProxyLoadImage({
                {NC_STACK_rsrc::RSRC_ATT_NAME, mapp->Palettes[0]},
                {NC_STACK_bitmap::BMD_ATT_HAS_COLORMAP, (int32_t)1}});

            if (ilbm)
            {
                GFX::Engine.SetPalette(*ilbm->getBMD_palette());
                ilbm->Delete();
            }
            else
            {
                ypa_log_out("WARNING: slot #%d [%s] init failed!\n", 0, mapp->Palettes[0].c_str());
            }
        }
    }
}

// HD texture pack key for a level: "<levels assign>-<level file stem>", e.g.
// "levels-l0101" (single level 1), "levels-l100100" (multiplayer level 100),
// "levelsxp-l0101" (the same number in a Metropolis Dawn campaign, which
// assigns levels=levelsxp and would otherwise collide). Derived from the
// registered map directory, so it stays in step with the level id that
// UA_AUTOSTART_LEVEL / the level-select button pass in.
static std::string LevelEnvKey(int levelID, const std::string &mapDir)
{
    std::string assign = Common::Env.GetPrefix("levels");

    if ( assign.empty() )
        assign = "levels";

    std::string file = mapDir; // "levels:single/L0101.ldf"

    size_t sep = file.find_last_of("/\\:");
    if ( sep != std::string::npos )
        file = file.substr(sep + 1);

    size_t dot = file.find_last_of('.');
    if ( dot != std::string::npos )
        file.resize(dot);

    if ( file.empty() )
        file = fmt::sprintf("level%d", levelID);

    return assign + "-" + file;
}

int NC_STACK_ypaworld::LevelCommonLoader(TLevelDescription *mapp, int levelID, int a5)
{
    int ok = 0;

    *mapp = TLevelDescription();

    _gameplayStats.fill( World::TPlayerStatus() );

    _timeStamp = 0;
    _msgTimestampHSReturn = 0;
    _msgTimestampEnemySector = 0;
    _msgTimestampGates = 0;
    _msgTimestampPSUnderAtk = 0;
    _framesElapsed = 0;
    LookSwitch::MissionEntered(); // F10 presses from before this mission no longer count (not on a look reload)

    _levelInfo.LevelID = levelID;
    _levelInfo.Mode = a5;
    _levelInfo.State = TLevelInfo::STATE_PLAYING;

    // Graphics settings (Options > Graphics) take effect here: V2 on/off and the
    // draw distance now; model/renderer levels via a set reload in yw_LoadSet().
    GfxSettings::OnLevelLoad(this);
    ReforgeMarks::OnLevelLoad(); // gfx MARKS: empty pools (no-op at level 0)
    // Enemy commanders (src/aituning.h): the switch or the tuning file, read again at every mission start
    // (a new mission, a saved game); multiplayer always the 1998 commander (ypaworld_func179 says so too)
    AITune::Apply(_isNetGame);
    if ( _GameShell )
    {
        // Only when the window that should be drawn, or the simulation's, differs from the one in
        // force: re-applying an unchanged far view would rescale the sky falloff the ini re-reads
        // reset (not byte-identical to before).
        const bool farView = (_GameShell->GFXFlags & World::GFX_FLAG_FARVIEW) != 0;
        const int ini = System::IniConf::GfxViewSectors.Get<int>();
        auto clampFar = [](int s) { return std::max((int)YW_RENDER_SECTORS_FAR, std::min((int)YW_RENDER_SECTORS_MAX, s)) | 1; };
        const int own = GfxSettings::ViewSectorsChosen(ini);
        const int wantDraw = (farView || own > 0) ? clampFar(own > 0 ? own : GfxSettings::ViewSectors(ini)) : YW_RENDER_SECTORS_DEF;
        const int wantSim = farView ? clampFar(GfxSettings::ViewSectorsSim(ini)) : YW_RENDER_SECTORS_DEF;
        if ( wantDraw != _drawSectors || wantSim != getYW_visSectors() )
            SetFarView(farView);
    }

    // Namespace the HD texture dump/override trees before anything for this
    // level is loaded (the map directory table is filled at startup, so the
    // key is known here even though the level file has not been parsed yet).
    if ( levelID >= 0 && levelID < (int)_globalMapRegions.MapRegions.size() )
        HDTex::SetEnvKey( LevelEnvKey(levelID, _globalMapRegions.MapRegions[levelID].MapDirectory) );
    _levelInfo.OwnerMask = 0;
    _levelInfo.UserMask = 0;

    _cellOnMouse = 0;
    _bactOnMouse = NULL;
    _bactPrevClicked = 0;
    _viewerBact = NULL;
    _userRobo = NULL;
    _userUnit = NULL;
    _makingWaypointsMode = false;
    _gamePaused = false;
    _gamePausedTimeStamp = 0;
    _menuHoldActive = false;
    _menuHoldTimeStamp = 0;
    _joyIgnoreX = 1;
    _joyIgnoreY = 1;
    _joyIgnoreZ = 0;
    _helpURL.clear();
    _prevUnitId = 0;
    _fireBtnIsDown = false;
    _fireBtnDownHappen = false;
    _playerHSDestroyed = false;
    _vehicleSectorRatio = 0;
    _beamEnergyCurrent = 0;
    _invulnerable = 0;

    _levelInfo.Gates.clear();
    _levelInfo.SuperItems.clear();

    _techUpgrades.clear();
    
    _netEvent = TNetGameEvent();
    _countUnitsPerOwner.fill(0);

    _dbgTotalSquadCountMax = 0;
    _dbgTotalVehicleCountMax = 0;
    _dbgTotalFlakCountMax = 0;
    _dbgTotalWeaponCountMax = 0;
    _dbgTotalRoboCountMax = 0;
    
    _playerOwner = 0;

    // every mission starts with the 1998 rule (every owner only its own friend); a skirmish sets its alliance after
    // this (skirmish.h)
    Relations::Reset();
    Skirmish::OnLevelLoad(this, _isNetGame ? -1 : levelID); // never in a network game
    
    /* Set hidden fractions to default world's*/
    _hiddenFractions = _worldHiddenFractions;

    GFX::GfxMode levelMode = _gfxMode;
#ifdef UA_VR_ENABLED
    // VR sessions always play at the default 2D mode (yw_VRDefaultMode: a larger
    // mode only shrinks the panel UI and costs 2D time); the profile's choice is kept
    // for flat play.
    if ( VR::Active() )
        levelMode = yw_VRDefaultMode();
#endif
    // Mission phase first (Fill's box differs between menus and missions even when the
    // logical size does not). LayoutStale: the Interface size / Aspect settings give this
    // mission another logical size than the menus had, even at the same resolution.
    GFX::Engine.SetLayoutPhase(true);
    if ( levelMode != GFX::Engine.GetGfxMode() || _GameShell->IsWindowedFlag() != GFX::Engine.GetGfxMode().windowed
         || GFX::Engine.LayoutStale(true) )
    {
        if ( !GFX::Engine.SetResolution(levelMode, _GameShell->IsWindowedFlag(), true) )
        {
            // the size did not work: the last one that did (before the latest change), else 640 x 480. The game
            // resolution follows what is in use, so the profile (saved after the mission) never keeps a failed size.
            std::vector<Common::Point> tries;
            const Common::Point prev = _GameShell->_gfxModeLastGood;
            if ( prev.x > 0 && prev != Common::Point(levelMode.w, levelMode.h) )
                tries.push_back(prev);
            tries.push_back(Common::Point(GFX::DEFAULT_WIDTH, GFX::DEFAULT_HEIGHT));
            bool ok = false;
            for (const Common::Point &t : tries)
                if ( GFX::GFXEngine::Instance.GetGfxModeIndex(t) >= 0 &&
                     (ok = GFX::Engine.SetResolution(t, _GameShell->IsWindowedFlag(), true)) )
                    break;
            const GFX::GfxMode used = GFX::Engine.GetGfxMode();
            printf("display: %dx%d did not work; playing at %dx%d%s\n", levelMode.w, levelMode.h, used.w, used.h,
                   ok ? " (now the saved game resolution)" : " (no size could be set up cleanly)");
            // only a size the player picked in this session gives way in the profile; a saved one is kept
            // (tried again next mission, written back unchanged)
            if ( ok && !_GameShell->_resChosenThisSession )
                printf("display: %dx%d is the profile's saved size: kept, %dx%d for this mission only\n", levelMode.w,
                       levelMode.h, used.w, used.h);
#ifdef UA_VR_ENABLED
            if ( ok && !VR::Active() && _GameShell->_resChosenThisSession )
#else
            if ( ok && _GameShell->_resChosenThisSession )
#endif
            {
                _gfxMode = used;
                _gameDefaultRes = Common::Point(used.w, used.h);
                _GameShell->_gfxMode = used;
                const int idx = GFX::GFXEngine::Instance.GetGfxModeIndex(Common::Point(used.w, used.h));
                _GameShell->_gfxModeIndex = idx < 0 ? 0 : idx;
                _GameShell->game_default_res = (used.w << 12) | used.h;
                // kept from now on: the first-start screen size is not tried again, and no question comes
                _GameShell->NoteResFitAnswered(_GameShell->UserName);
            }
        }
        else
            _GameShell->_gfxModeLastGood = Common::Point(levelMode.w, levelMode.h);

        _screenSize = GFX::Engine.GetScreenSize();

        GFX::Engine.setWDD_cursor( (_preferences & World::PREF_SOFTMOUSE) != 0 );

        if ( _screenSize.x >= 512 )
        {
            GFX::Engine.LoadFontByDescr( Locale::Text::Font() );
            Gui::UA::LoadFont( Locale::Text::Font() );
        }
        else
        {
            GFX::Engine.LoadFontByDescr( Locale::Text::SmallFont() );
            Gui::UA::LoadFont( Locale::Text::SmallFont() );
        }
    }

    NC_STACK_bitmap *diskScreenImage = loadDisk_screen(this);

    if ( diskScreenImage )
        draw_splashScreen(this, diskScreenImage);


    std::string oldRsrc = Common::Env.SetPrefix("rsrc", "data:fonts");

    int v19 = load_fonts_and_icons();

    Common::Env.SetPrefix("rsrc", oldRsrc);

    if ( !v19 )
        return 0;

    int tod = loadTOD(this, "tod.def");

    int next_tod = tod + 1;
    
    if ( next_tod + 2490 > 2512 )
        next_tod = 0;

    // a skirmish (skirmish.h) and a co-op session (coop_page.h) leave the profile's tip of the day where it was
    if ( !Skirmish::Active() && !CoopPage::KeepsTipOfDay() )
        writeTOD(this, "tod.def", next_tod);

    if ( diskScreenImage )
    {
        drawSplashScreenWithTOD(this, diskScreenImage, Locale::Text::ToD(tod, " "));
        diskScreenImage->Delete();
    }

    _profileFramesCount = 0;
    for (int i = 0; i < PFID_MAX; i++)
    {
        _profileVals[i] = 0;
        _profileMax[i] = 0;
        _profileMin[i] = 100000;
        _profileTotal[i] = 0;
    }

    _history.Clear();
    _historyLastIsTimeStamp = false;
    KillCredit::LevelReset();   // a shared session's kill credits start with the mission's history (kill_credit_hooks.h)

    audio_volume = SFXEngine::SFXe.getMasterVolume();

    _voiceMessage.Reset();

    Common::Env.SetPrefix("rsrc", "data:");

    if ( sub_4DA41C(mapp, _globalMapRegions.MapRegions[_levelInfo.LevelID].MapDirectory) && mapp->IsOk() )
    {
        // The palette-defining inputs of this level's art, for HD pack builds.
        ypa_log_out("hd-textures: level %d [%s] env key '%s' set %d sky '%s'\n",
                    _levelInfo.LevelID, _levelInfo.MapName.c_str(),
                    HDTex::GetEnvKey().c_str(), mapp->SetID, mapp->SkyStr.c_str());

        Common::DeleteAndNull(&_script);
        
        if (mapp->EventLoopID >= 1 && mapp->EventLoopID <= 3)
        {
            _script = new World::LuaEvents(this);
            _script->LoadFile(fmt::sprintf("lesson%d.lua", mapp->EventLoopID));
            _script->CallInit(_timeStamp);
        }
        else if (!_luaScriptName.empty())
        {
            _script = new World::LuaEvents(this);
            _script->LoadFile(_luaScriptName);
            _script->CallInit(_timeStamp);
        }

        _energyAccumMap.Clear();
        _nextPSForUpdate = 0;
        _powerSweepAcc = 0.0f;
        _rateMode = FrameRate::RateMode();   // the 1998 rules until this mission's rate is known

        _inBuildProcess.clear();

        Common::Env.SetPrefix("rsrc", fmt::sprintf("data:set%d", mapp->SetID));

        sb_0x44ca90__sub2(this, mapp);

        if ( yw_LoadSet(mapp->SetID) )
        {
            // Lazy hd models: the states this level can show, before any unit exists.
            Reforge::HdPreloadLevel(this, mapp);

            // Dev aid (sky comparison sheets): UA_SKY_FORCE=<sky> loads objects/<sky>.base instead of the
            // level's own sky (a real level-load path, so the sky's embedded NEWSKY1/2 bitmaps are its own;
            // swapping skies inside a running level reuses the cached ones). Inert unless set.
            const char *skyForce = ReforgeSky::ForcedSky(gfxLevel("SKY", 0)); // NULL at SKY 0 (no env read)
            const std::string skyStr = (skyForce && skyForce[0]) ? std::string("objects/") + skyForce + ".base"
                                                                  : std::string(mapp->SkyStr);
            if ( yw_loadSky(this, skyStr) )
                ok = 1;
        }
    }

    FFeedback_Init();

    return ok;
}

bool NC_STACK_ypaworld::LoadTypeMap(const std::string &mapName)
{
    if ( _lvlTypeMap.IsNull() )
        _lvlTypeMap = World::LoadMapDataFromImage(mapName);
    
    if ( _lvlTypeMap.IsNull() )
        return false;

    SetMapSize(_lvlTypeMap.Size());

    int32_t id = 0;
    for(int y = 0; y < _mapSize.y; y++)
    {
        for (int x = 0; x < _mapSize.x; x++)
        {
            cellArea &cell = _cells(x, y);
            
            TSectorDesc *sectp = &_secTypeArray[ _lvlTypeMap( cell.CellId ) ];

            cell.type_id = _lvlTypeMap( cell.CellId );
            cell.SectorType = sectp->SectorType;
            cell.energy_power = 0;

            if ( sectp->SectorType == 1)
            {
                cell.buildings_health.At(0, 0) = sectp->SubSectors.At(0, 0)->StartHealth;
            }
            else
            {
                for (int bldY = 0; bldY < 3; bldY++)
                    for (int bldX = 0; bldX < 3; bldX++)
                        cell.buildings_health.At(bldX, bldY) = sectp->SubSectors.At(bldX, bldY)->StartHealth;
            }
            
            id++;
        }
    }
    return true;
}

bool NC_STACK_ypaworld::LoadOwnerMap(const std::string &mapName)
{
    _countSectorsPerOwner.fill(0);
    std::fill(std::begin(_sectorsHandedTo), std::end(_sectorsHandedTo), 0);

    if ( _lvlOwnMap.IsNull() )
        _lvlOwnMap = World::LoadMapDataFromImage(mapName);
    
    if ( _lvlOwnMap.IsNull() )
        return false;

    if ( _lvlOwnMap.Size() != _mapSize )
    {
        ypa_log_out("Mapsize mismatch %s: is [%d,%d], should be [%d,%d].\n", mapName.c_str(), _lvlOwnMap.Width(), _lvlOwnMap.Height(), _mapSize.x, _mapSize.y);
        _lvlOwnMap.Clear();
        return false;
    }


    for (uint32_t yy = 0; yy < _lvlOwnMap.Height(); yy++)
    {
        for (uint32_t xx = 0; xx < _lvlOwnMap.Width(); xx++)
        {
            Common::Point cellId(xx, yy);
            if ( IsGamePlaySector( cellId ) )
            {
                _cells(cellId).owner = _lvlOwnMap(cellId);
                _countSectorsPerOwner[ _lvlOwnMap(cellId) ]++;
            }
            else
            {
                _cells(cellId).owner = 0;
                _countSectorsPerOwner[ 0 ]++;
            }
        }
    }

    return true;
}

bool NC_STACK_ypaworld::LoadHightMap(const std::string &mapName)
{
    if ( _lvlHeightMap.IsNull() )
        _lvlHeightMap = World::LoadMapDataFromImage(mapName);
    
    if ( _lvlHeightMap.IsNull() )
        return false;

    if ( _lvlHeightMap.Size() != _mapSize )
    {
        ypa_log_out("Mapsize mismatch %s: is [%d,%d], should be [%d,%d].\n", mapName.c_str(), _lvlHeightMap.Width(), _lvlHeightMap.Height(), _mapSize.x, _mapSize.y);
        _lvlHeightMap.Clear();
        return false;
    }

    for (int y = 0; y < _mapSize.y; y++)
    {
        for (int x = 0; x < _mapSize.x; x++)
        {
            cellArea &cell = _cells(x, y);
            cell.height = (-100.0) * _lvlHeightMap( cell.CellId );
            cell.CenterPos = World::SectorIDToCenterPos3( cell.CellId );
            cell.CenterPos.y = cell.height;
        }
    }

    for (int y = 1; y < _mapSize.y; y++)
    {
        for (int x = 1; x < _mapSize.x; x++)
        {
            _cells(x, y).averg_height = (_cells(x    ,     y).height +
                                         _cells(x - 1,     y).height +
                                         _cells(x - 1, y - 1).height +
                                         _cells(x    , y - 1).height ) / 4.0;
        }
    }

    return true;
}

bool NC_STACK_ypaworld::yw_createRobos(const std::vector<MapRobo> &Robos)
{
    if ( _levelInfo.Mode != 1 )
    {
        _levelInfo.OwnerMask = 0;
        _levelInfo.UserMask = 2;
        
        bool first = true;

        const std::vector<MapRobo> *robos = &Robos;
        bool skirmish = false;
        // a skirmish: a multiplayer map as a solo game (skirmish.h): its chosen stations, the player's first
        std::vector<MapRobo> skirmishRobos;
        if ( Skirmish::Active() )
        {
            skirmishRobos = Skirmish::Robos(Robos);
            robos = &skirmishRobos;
            skirmish = true;
            if ( !skirmishRobos.empty() )
                _levelInfo.UserMask = 1 << skirmishRobos.front().Owner;
        }

        size_t created = 0;
        bool playerCreated = false;

        for ( const MapRobo &roboInf : *robos )
        {
            ypaworld_arg136 v14;
            v14.stPos = vec3d::X0Z(roboInf.Pos) - vec3d::OY(30000.0);
            v14.vect = vec3d::OY(50000.0);
            v14.flags = 0;

            ypaworld_arg146 v15;
            v15.vehicle_id = roboInf.VhclID;
            v15.pos = roboInf.Pos;

            ypaworld_func136(&v14);

            if ( v14.isect )
                v15.pos.y += v14.isectPos.y;

            NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>( ypaworld_func146(&v15) );

            if ( robo )
            {
                created++;
                if ( first )
                    playerCreated = true;

                int v20 = 0;

                ypaworld_func134(robo);

                int v12;

                if ( skirmish )
                {
                    v12 = roboInf.Energy / 4; // every station as a network game starts it
                }
                else if ( !first )
                {
                    v12 = roboInf.Energy;
                }
                else
                {
                    v12 = roboInf.Energy / 4;

                    if ( v12 < _maxRoboEnergy )
                    {
                        v12 = _maxRoboEnergy;
                        v20 = _maxReloadConst;
                    }

                }

                robo->_owner = roboInf.Owner;
                robo->_energy = v12;
                robo->_energy_max = v12;

                if ( !v20 )
                {
                    if ( roboInf.ReloadConst )
                        v20 = roboInf.ReloadConst;
                    else
                        v20 = robo->_energy_max;
                }

                robo->_reload_const = v20;

                robo->setBACT_bactCollisions(1);
                robo->setROBO_fillMode(15);
                robo->setROBO_battVehicle(v12);
                robo->setROBO_battBeam(v12);

                _levelInfo.OwnerMask |= 1 << roboInf.Owner;

                robo->setROBO_epConquer(roboInf.ConBudget);
                robo->setROBO_epDefense(roboInf.DefBudget);
                robo->setROBO_epRadar(roboInf.RadBudget);
                robo->setROBO_epPower(roboInf.PowBudget);
                robo->setROBO_epSafety(roboInf.SafBudget);
                robo->setROBO_epChangeplace(roboInf.CplBudget);
                robo->setROBO_epRobo(roboInf.RobBudget);
                robo->setROBO_epReconnoitre(roboInf.RecBudget);
                robo->setROBO_viewAngle(roboInf.ViewAngle);
                robo->setROBO_safDelay(roboInf.SafDelay);
                robo->setROBO_powDelay(roboInf.PowDelay);
                robo->setROBO_cplDelay(roboInf.CplDelay);
                robo->setROBO_radDelay(roboInf.RadDelay);
                robo->setROBO_defDelay(roboInf.DefDelay);
                robo->setROBO_conDelay(roboInf.ConDelay);
                robo->setROBO_recDelay(roboInf.RecDelay);
                robo->setROBO_robDelay(roboInf.RobDelay);

                if ( first )
                {
                    robo->setBACT_viewer(true);
                    robo->setBACT_inputting(true);
                }
            }
            
            first = false;
        }

        // a skirmish needs every requested station, the player's first: otherwise the start is refused here,
        // before anything that needs the player's station (buddies, gates, the interface) is set up
        if ( skirmish && (!playerCreated || created != robos->size()) )
        {
            Skirmish::StartFailed(playerCreated ? "a requested station could not be created"
                                                : "the player's station could not be created");
            return false;
        }
    }
    return true;
}

bool NC_STACK_ypaworld::LoadBlgMap(const std::string &mapName)
{
    if ( _lvlBuildingsMap.IsNull() )
        _lvlBuildingsMap = World::LoadMapDataFromImage(mapName);
    
    if ( _lvlBuildingsMap.IsNull() )
        return false;

    if ( _lvlBuildingsMap.Size() != _mapSize )
    {
        ypa_log_out("Mapsize mismatch %s: is [%d,%d], should be [%d,%d].\n", mapName.c_str(), _lvlBuildingsMap.Width(), _lvlBuildingsMap.Height(), _mapSize.x, _mapSize.y);
        _lvlBuildingsMap.Clear();
        return false;
    }

    for ( int y = 0; y < _mapSize.y; y++)
    {
        for ( int x = 0; x < _mapSize.x; x++)
        {
            int blg = _lvlBuildingsMap(x, y);
            cellArea &cell = _cells(x, y);
            
            if (blg && cell.owner)
            {
                ypaworld_arg148 arg148;

                arg148.owner = cell.owner;
                arg148.blg_ID = blg;
                arg148.field_C = 1;
                arg148.field_18 = 0;
                arg148.CellId = cell.CellId;

                ypaworld_func148(&arg148);
            }
        }
    }

    return true;
}

void NC_STACK_ypaworld::yw_InitSquads(const std::vector<MapSquad> &squads)
{
    if ( _levelInfo.Mode != 1 )
    {
        size_t i = 0;
        for ( const MapSquad &squad : squads )
        {
            NC_STACK_yparobo *robo = NULL;

            for( NC_STACK_ypabact *unit : _unitsList )
            {
                if ( unit->_bact_type == BACT_TYPES_ROBO && unit->_owner == squad.Owner)
                {
                    robo = dynamic_cast<NC_STACK_yparobo *>(unit);
                    break;
                }
            }

            if ( !robo )
            {
                ypa_log_out("WARNING: yw_InitSquads(): no host robo for squad[%d], owner %d!\n", i, squad.Owner);
            }
            else
            {
                vec3d squadPos;

                ypaworld_arg136 arg136;
                arg136.stPos.x = squad.X;
                arg136.stPos.y = -50000.0;
                arg136.stPos.z = squad.Z;
                arg136.vect = vec3d::OY(100000.0);
                arg136.flags = 0;
                ypaworld_func136(&arg136);

                if ( arg136.isect )
                    squadPos = arg136.isectPos - vec3d::OY(50.0);
                else
                {
                    yw_130arg sect_info;
                    sect_info.pos_x = squad.X;
                    sect_info.pos_z = squad.Z;

                    if ( !GetSectorInfo(&sect_info) )
                    {
                        ypa_log_out("yw_InitSquads(): no valid position for squad[%d]!\n", i);
                        return;
                    }

                    squadPos.x = squad.X;
                    squadPos.y = sect_info.pcell->height;
                    squadPos.z = squad.Z;
                }
                // Create squad by robo method
                robo->MakeSquad( std::vector<int>(squad.Count, squad.VhclID), squadPos, squad.Useable); // yparobo_func133
            }
            
            i++;
        }
    }
}

void NC_STACK_ypaworld::InitBuddies()
{
    if ( !_levelInfo.Buddies.empty() )
    {
        int squad_sn = 0;
        
        std::vector<TMapBuddy> buds = _levelInfo.Buddies;
        while ( 1 )
        {
            std::vector<int> VhclIDS;
            int wrkID = -1;
            for (std::vector<TMapBuddy>::iterator it = buds.begin(); it != buds.end(); )
            {
                if (wrkID == -1 || wrkID == it->CommandID )
                {
                    wrkID = it->CommandID;
                    VhclIDS.push_back(it->Type);
                    it = buds.erase(it);
                }
                else
                    it++;
            }

            if ( wrkID == -1 )
                break;

            vec3d squadPos =    _userRobo->_position +  
                                vec3d(  sin(squad_sn * 1.745) * 500.0,
                                        0.0,
                                        cos(squad_sn * 1.745) * 500.0 );

            ypaworld_arg136 arg136;
            arg136.stPos = squadPos.X0Z() + vec3d(0.5, -50000.0, 0.75);
            arg136.vect = vec3d::OY(100000.0);
            arg136.flags = 0;

            ypaworld_func136(&arg136);

            if ( arg136.isect )
                squadPos.y = arg136.isectPos.y + -100.0;

            NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(_userRobo);

            robo->MakeSquad(VhclIDS, squadPos, true); //robo 133 method

            squad_sn++;
        }
    }
}

void NC_STACK_ypaworld::yw_InitTechUpgradeBuildings()
{
    _upgradeTimeStamp = 0;
    _upgradeBuildId = 0;
    _upgradeVehicleId = 0;
    _upgradeWeaponId = 0;
    _upgradeId = -1;

    for (size_t i = 0; i < _techUpgrades.size(); i++)
    {
        TMapGem &gem = _techUpgrades[i];
        cellArea &cell = _cells(gem.CellId);

        if (gem.BuildingID)
        {
            if ( cell.PurposeType != cellArea::PT_BUILDINGS || gem.BuildingID != cell.PurposeIndex )
            {
                ypaworld_arg148 arg148;
                arg148.owner = cell.owner;
                arg148.blg_ID = gem.BuildingID;
                arg148.CellId = gem.CellId;
                arg148.field_C = 1;
                arg148.field_18 = 0;

                ypaworld_func148(&arg148);
            }
        }

        cell.PurposeType = cellArea::PT_TECHUPGRADE;
        cell.PurposeIndex = i;
    }
}

void NC_STACK_ypaworld::InitGates()
{
    for (size_t i = 0; i < _levelInfo.Gates.size(); i++)
    {
        TMapGate &gate = _levelInfo.Gates[i];

        gate.PCell = &_cells(gate.CellId);

        ypaworld_arg148 arg148;
        arg148.owner = gate.PCell->owner;
        arg148.blg_ID = gate.ClosedBldID;
        arg148.field_C = 1;
        arg148.CellId = gate.CellId;
        arg148.field_18 = 0;

        ypaworld_func148(&arg148);

        gate.PCell->PurposeType = cellArea::PT_GATECLOSED;
        gate.PCell->PurposeIndex = i;

        for (TMapKeySector &ks : gate.KeySectors)
        {
            if ( IsGamePlaySector( ks.CellId ) )
            {
                ks.PCell = &_cells(ks.CellId);
            }
        }
    }
}

void NC_STACK_ypaworld::InitSuperItems()
{
    for ( size_t i = 0; i < _levelInfo.SuperItems.size(); i++ )
    {
        TMapSuperItem &sitem = _levelInfo.SuperItems[i];
        
        sitem.PCell = &_cells(sitem.CellId);

        ypaworld_arg148 arg148;
        arg148.owner = sitem.PCell->owner;
        arg148.blg_ID = sitem.InactiveBldID;
        arg148.field_C = 1;
        arg148.CellId = sitem.CellId;
        arg148.field_18 = 0;

        ypaworld_func148(&arg148);

        sitem.PCell->PurposeType = cellArea::PT_STOUDSON;
        sitem.PCell->PurposeIndex = i;

        for ( TMapKeySector &ks : sitem.KeySectors )
        {
            if ( IsGamePlaySector( ks.CellId ) )
                ks.PCell = &_cells(ks.CellId);
        }

        sitem.ActiveTime = 0;
        sitem.TriggerTime = 0;
        sitem.ActivateOwner = 0;
        sitem.State = TMapSuperItem::STATE_INACTIVE;
    }
}

void NC_STACK_ypaworld::UpdatePowerEnergy()
{
    // Apply power to sectors and clean power matrix for next compute iteration.

    for (int y = 0; y < _mapSize.y; y++)
    {
        for (int x = 0; x < _mapSize.x; x++)
        {
            cellArea &cell = _cells(x, y);
            EnergyAccum &accum = _energyAccumMap(x, y);

            accum.Owner = cell.owner;
            cell.energy_power = accum.Energy; // Apply power to cell
            accum.Energy = 0; // Clean matrix's power
        }
    }

    _nextPSForUpdate = 0; // Next power station for recompute power is first
}


void NC_STACK_ypaworld::CellSetOwner(cellArea *cell, uint8_t owner)
{
    if ( cell->owner != owner )
    {
        HistoryEventAdd( World::History::Conq(cell->CellId.x, cell->CellId.y, owner) );

        if ( cell->PurposeType == cellArea::PT_POWERSTATION )
            HistoryEventAdd( World::History::PowerST(cell->CellId.x, cell->CellId.y, owner) );

        _countSectorsPerOwner[cell->owner]--;
        _countSectorsPerOwner[owner]++;
#ifdef UA_TEST_HOOKS
        Skirmish::NoteSector(cell->owner, owner);
#endif

        cell->owner = owner;
    }
}

void NC_STACK_ypaworld::CellSetNewOwner(cellArea *cell, NC_STACK_ypabact *a5, int newOwner)
{
    int energon[World::FRACTION_MAXCOUNT];

    if ( newOwner < World::OWNER_UNKNOW )
    {
        newOwner = cell->owner;

        for( int &e : energon )
            e = 0;

        for ( NC_STACK_ypabact* &nod : cell->unitsList )
            energon[nod->_owner] += nod->_energy;

        energon[0] = 0;

        if ( !Relations::Any() )
        {
            // the 1998 rule, unchanged: the strongest owner, the old owner on a tie
            for (int i = 0; i < World::FRACTION_MAXCOUNT; i++)
            {
                if ( energon[i] > energon[newOwner] )
                    newOwner = i;
            }
        }
        else
        {
        // The strongest side takes the sector, a side being an owner and its allies (relations.h): a sector
        // never changes hands between allies, it stays with its owner while that owner's side is the
        // strongest. Then the side's strongest member holds it. With no alliance every side is one owner,
        // so this is the 1998 rule unchanged (the strongest owner, the old owner on a tie).
        int sideEnergy[World::FRACTION_MAXCOUNT];
        for (int i = 0; i < World::FRACTION_MAXCOUNT; i++)
        {
            sideEnergy[i] = 0;
            for (int j = 0; j < World::FRACTION_MAXCOUNT; j++)
            {
                if ( Relations::Friendly(i, j) )
                    sideEnergy[i] += energon[j];
            }
        }

        for (int i = 0; i < World::FRACTION_MAXCOUNT; i++)
        {
            if ( sideEnergy[i] > sideEnergy[newOwner] )
                newOwner = i;
        }

        if ( newOwner != cell->owner )
        {
            int strongest = newOwner;
            for (int i = 0; i < World::FRACTION_MAXCOUNT; i++)
            {
                if ( Relations::Allied(newOwner, i) && energon[i] > energon[strongest] )
                    strongest = i;
            }
            newOwner = strongest;
        }
        }
    }

    if ( cell->owner != newOwner )
    {
        if ( cell->PurposeType == cellArea::PT_POWERSTATION )
        {
            if ( _userRobo->_owner == newOwner )
            {
                if ( a5 )
                {
                    yw_arg159 v21;
                    v21.unit = a5;
                    v21.Priority = 78;
                    v21.MsgID = 45;

#ifdef UA_VR_ENABLED
                    VRRadio::SetNextEventPos(cell->CenterPos, 45); // the captured station, not the attacker
#endif
                    ypaworld_func159(&v21);
                }
            }
            else if ( cell->owner == _userRobo->_owner )
            {
                yw_arg159 v24;
                v24.unit = NULL;
                v24.Priority = 78;
                v24.MsgID = 67;

#ifdef UA_VR_ENABLED
                VRRadio::SetNextEventPos(cell->CenterPos, 67); // sector event, no unit
#endif
                ypaworld_func159(&v24);
            }
        }
        else
        {
            for ( const TMapGate &gate : _levelInfo.Gates )
            {
                for ( const TMapKeySector &ks : gate.KeySectors )
                {
                    if ( cell == ks.PCell )
                    {
                        if ( _userRobo->_owner == newOwner )
                        {
                            yw_arg159 v23;
                            v23.unit = NULL;
                            v23.Priority = 80;
                            v23.MsgID = 82;

#ifdef UA_VR_ENABLED
                            VRRadio::SetNextEventPos(cell->CenterPos, 82); // sector event, no unit
#endif
                            ypaworld_func159(&v23);
                        }
                        else if ( _userRobo->_owner == cell->owner )
                        {
                            yw_arg159 v22;
                            v22.unit = NULL;
                            v22.Priority = 80;
                            v22.MsgID = 81;

#ifdef UA_VR_ENABLED
                            VRRadio::SetNextEventPos(cell->CenterPos, 81); // sector event, no unit
#endif
                            ypaworld_func159(&v22);
                        }
                    }
                }
            }
        }
    }

    CellSetOwner(cell, newOwner);
}

void NC_STACK_ypaworld::CellCheckHealth(cellArea *cell, int newOwner, NC_STACK_ypabact *a6)
{
    if ( cell->IsGamePlaySector() )
    {
        int helth = 0;

        for (auto h : cell->buildings_health)
            helth += h;

        if ( cell->PurposeType == cellArea::PT_POWERSTATION )
        {
            if ( helth )
            {
                auto psIt = _powerStations.find(cell->Id);
                if (psIt != _powerStations.end())
                {
                    TPowerStationInfo &psInf = psIt->second;
                    int effPower = (helth * psInf.Power) / 255 ;

                    if ( effPower < 0 )
                        effPower = 0;
                    else if ( effPower > 255 )
                        effPower = 255;

                    psInf.EffectivePower = effPower;
                }
            }
            else
            {
                PowerStationErase(cell);
            }
        }

        /* Fix for vanilla game bug that recalc sector owner after loading
         * saved game. */
        if (newOwner != World::OWNER_NOCHANGE)
        {
            if ( cell->SectorType == 1 )
            {
                if ( helth < 224 )
                    CellSetNewOwner(cell, a6, newOwner);
            }
            else if ( helth < 1728 )
            {
                CellSetNewOwner(cell, a6, newOwner);
            }
        }
    }
    else
    {
        CellSetOwner(cell, 0);
    }
}



TSectorCollision NC_STACK_ypaworld::sub_44DBF8(int _dx, int _dz, int _dxx, int _dzz, int flags)
{
    int v8 = flags;
    
    TSectorCollision tmp;
    tmp.sklt = NULL;
    tmp.Flags = 0;
    tmp.CollisionType = 0;
    
    

    if ( _dxx > 0 && _dxx < 4 * _mapSize.x - 1 && _dzz > 0  &&  _dzz < 4 * _mapSize.y - 1)
    {
        tmp.Cell = Common::Point(_dxx / 4, _dzz / 4);
        
        cellArea &cell = _cells(tmp.Cell);

        if ( _dxx % 4 && _dzz % 4 )
        {
            tmp.CollisionType = 1;

            int v14, v16;

            if ( cell.SectorType == 1 )
            {
                v14 = 0;
                v16 = 0;

                if ( (_dxx / 4) == (_dx / 4)  &&  (_dz / 4) == (_dzz / 4) )
                    v8 = flags & ~1;

                tmp.pos = World::SectorIDToCenterPos3(tmp.Cell);
                tmp.pos.y = cell.height;
            }
            else
            {
                v16 = (_dxx % 4) - 1;
                v14 = 2 - ((_dzz % 4) - 1);

                if ( _dxx == _dx && _dzz == _dz )
                    v8 = flags & ~1;

                tmp.pos.z = -(_dzz * 300.0);
                tmp.pos.x = _dxx * 300.0;
                tmp.pos.y = cell.height;
            }

            tmp.Flags = v8;

            int model_id = GetLegoBld(&cell, v16, v14);

            if ( v8 & 1 )
                tmp.sklt = _legoArray[model_id].UseCollisionSkelet;
            else
                tmp.sklt = _legoArray[model_id].CollisionSkelet;
        }
        else
        {
            tmp.pos.y = 0;
            tmp.pos.x = _dxx * 300.0;
            tmp.pos.z = -(_dzz * 300.0);

            if ( _dxx == _dx && _dzz == _dz )
                v8 = flags & ~1;

            tmp.Flags = v8;

            if ( _dxx % 4 == 0 && _dzz % 4 == 0)
            {
                tmp.sklt = _fillerCross;
                tmp.CollisionType = 4;
            }
            else if ( _dxx % 4 == 0 && _dzz % 4 != 0 )
            {
                tmp.sklt = _fillerSide;
                tmp.CollisionType = 2;
            }
            else if ( _dxx % 4 != 0 && _dzz % 4 == 0 )
            {
                tmp.sklt = _fillerSide;
                tmp.CollisionType = 3;
            }
        }

        if ( tmp.CollisionType && !tmp.sklt )
        {
            ypa_log_out("yw_GetSklt: WARNING, not CZT_INVALID, but Sklt NULL!\n");

            const char *v17 = "UNKNOWN";

            switch ( tmp.CollisionType )
            {
            case 4:
                v17 = "czt_cross_slurp";
                break;
            case 2:
                v17 = "czt_vside_slurp";
                break;
            case 3:
                v17 = "czt_hside_slurp";
                break;
            case 1:
                v17 = "czt_lego";
                break;
            default:
                break;
            }
            ypa_log_out("    Type=%s, sec_x=%d, sec_y=%d.\n", v17, tmp.Cell.x, tmp.Cell.y);

            tmp.CollisionType = 0;
        }
    }
    
    return tmp;
}

void sub_44DF60(UAskeleton::Data *arg, int id)
{
    UAskeleton::Polygon &tr = arg->polygons[id];

    int vtx1 = arg->polygons[id].v[0];
    int vtx2 = arg->polygons[id].v[1];
    int vtx3 = arg->polygons[id].v[2];

    vec3d tmp  = arg->POO[vtx2] - arg->POO[vtx1];
    vec3d tmp2 = arg->POO[vtx3] - arg->POO[vtx2];

    vec3d tmp3 = tmp * tmp2;
    tmp3.normalise();

    tr.A = tmp3.x;
    tr.B = tmp3.y;
    tr.C = tmp3.z;

    tr.D = -tmp3.dot( arg->POO[vtx1] );
}

void NC_STACK_ypaworld::sub_44E07C(TSectorCollision &arg)
{
    if ( arg.CollisionType == 2 )
    {
        cellArea &cur = _cells(arg.Cell);
        cellArea &left = _cells(arg.Cell + Common::Point(-1, 0));

        if ( !(arg.Flags & 1) || fabs( (int)(cur.height - left.height)) < 500.0 )
        {
            UAskeleton::Data *skel = arg.sklt->GetSkelet();
            skel->POO[0].y = left.height;
            skel->POO[1].y = cur.height;
            skel->POO[2].y = cur.height;
            skel->POO[3].y = left.height;

            sub_44DF60(skel, 0);
        }
        else
        {
            arg.sklt = _colsubSkeleton;

            if ( cur.height > left.height )
                arg.pos.y = cur.height;
            else
                arg.pos.y = left.height;
        }
    }
    else if ( arg.CollisionType == 3 )
    {
        cellArea &cur = _cells(arg.Cell);
        cellArea &up = _cells(arg.Cell + Common::Point(0, -1));

        if ( !(arg.Flags & 1) || fabs( (int)(cur.height - up.height)) < 500.0 )
        {
            UAskeleton::Data *skel = arg.sklt->GetSkelet();
            skel->POO[0].y = up.height;
            skel->POO[1].y = up.height;
            skel->POO[2].y = cur.height;
            skel->POO[3].y = cur.height;

            sub_44DF60(skel, 0);
        }
        else
        {
            arg.sklt = _colsubSkeleton;

            if ( cur.height > up.height )
                arg.pos.y = cur.height;
            else
                arg.pos.y = up.height;
        }
    }
    else if ( arg.CollisionType == 4 )
    {

        int kk = 0;

        cellArea &cur = _cells(arg.Cell);
        cellArea &left = _cells(arg.Cell + Common::Point(-1, 0));
        cellArea &up = _cells(arg.Cell + Common::Point(0, -1));
        cellArea &leftup = _cells(arg.Cell + Common::Point(-1, -1));

        if ( arg.Flags & 1 )
        {
            float cs = cur.height;
            float ls = left.height;
            float us = up.height;
            float lus = leftup.height;

            float v15, v16, v17, v18;

            if ( cs >= ls )
                v15 = ls;
            else
                v15 = cs;

            if ( us >= lus )
                v16 = lus;
            else
                v16 = us;

            if ( v15 < v16 )
                v16 = v15;

            if ( cs <= ls )
                v17 = ls;
            else
                v17 = cs;

            if ( us <= lus )
                v18 = lus;
            else
                v18 = us;

            if ( v17 > v18 )
                v18 = v17;

            if ( fabs( (int)(v18 - v16) ) > 300.0 )
            {
                arg.sklt = _colsubSkeleton;
                arg.pos.y = v18;
                kk = 1;
            }
        }
        if ( !kk )
        {
            UAskeleton::Data *skel = arg.sklt->GetSkelet();
            skel->POO[0].y = leftup.height;
            skel->POO[1].y = up.height;
            skel->POO[2].y = cur.height;
            skel->POO[3].y = left.height;
            skel->POO[4].y = cur.averg_height;

            sub_44DF60(skel, 0);
            sub_44DF60(skel, 1);
            sub_44DF60(skel, 2);
            sub_44DF60(skel, 3);
        }
    }
}

int sub_44D36C(const vec3d &v, int id, NC_STACK_skeleton *skeleton)
{
    UAskeleton::Data *sklt = skeleton->GetSkelet();
    
    int v7 = 0;

    const UAskeleton::Polygon &tr = sklt->polygons[id];
    float nX = fabs(tr.A);
    float nY = fabs(tr.B);
    float nZ = fabs(tr.C);

    float maxAx = (nX <= nY ? nY : nX );
    maxAx = (maxAx <= nZ ? nZ : maxAx);

    if ( maxAx == nX )
    {
        int prev = sklt->polygons[id].num_vertices - 1;

        for (int i = 0; i < sklt->polygons[id].num_vertices; i++)
        {
            const UAskeleton::Vertex &cur = sklt->POO[ sklt->polygons[id].v[i] ];
            const UAskeleton::Vertex &prv = sklt->POO[ sklt->polygons[id].v[prev] ];

            if ( ( (prv.z <= v.z && v.z < cur.z) ||
                    (cur.z <= v.z && v.z < prv.z) ) &&
                    prv.y + (cur.y - prv.y) * (v.z - prv.z) / (cur.z - prv.z) > v.y )
            {
                v7 = v7 == 0;
            }

            prev = i;
        }
    }
    else if ( maxAx == nY )
    {
        int prev = sklt->polygons[id].num_vertices - 1;

        for (int i = 0; i < sklt->polygons[id].num_vertices; i++)
        {
            const UAskeleton::Vertex &cur = sklt->POO[ sklt->polygons[id].v[i] ];
            const UAskeleton::Vertex &prv = sklt->POO[ sklt->polygons[id].v[prev] ];

            if ( ( (prv.z <= v.z && v.z < cur.z) ||
                    (cur.z <= v.z && v.z < prv.z) ) &&
                    prv.x + (cur.x - prv.x) * (v.z - prv.z) / (cur.z - prv.z) > v.x )
            {
                v7 = v7 == 0;
            }

            prev = i;
        }
    }
    else if ( maxAx == nZ )
    {
        int prev = sklt->polygons[id].num_vertices - 1;

        for (int i = 0; i < sklt->polygons[id].num_vertices; i++)
        {
            const UAskeleton::Vertex &cur = sklt->POO[ sklt->polygons[id].v[i] ];
            const UAskeleton::Vertex &prv = sklt->POO[ sklt->polygons[id].v[prev] ];

            if ( ( (prv.y <= v.y && v.y < cur.y) ||
                    (cur.y <= v.y && v.y < prv.y) ) &&
                    prv.x + (cur.x - prv.x) * (v.y - prv.y) / (cur.y - prv.y) > v.x )
            {
                v7 = v7 == 0;
            }

            prev = i;
        }
    }
    return v7;
}

void NC_STACK_ypaworld::sub_44D8B8(ypaworld_arg136 *arg, const TSectorCollision &loc)
{
    UAskeleton::Data *skel = loc.sklt->GetSkelet();
    for ( size_t i = 0; i < skel->polygons.size(); i++)
    {
        UAskeleton::Polygon &tr = skel->polygons[i];
        vec3d norm = tr.Normal();

        float v11 = norm.dot(arg->vect);
        if ( v11 > 0.0 )
        {
            float v19 = -(norm.dot( arg->stPos ) + tr.D) / v11;
            if ( v19 > 0.0 && v19 <= 1.0 && v19 < arg->tVal )
            {
                vec3d px = arg->vect * v19 + arg->stPos;

                if ( sub_44D36C(px, i, loc.sklt) )
                {
                    arg->isect = 1;
                    arg->tVal = v19;
                    arg->isectPos = loc.pos + px;
                    arg->polyID = i;
                    arg->skel = loc.sklt->GetSkelet();
                }
            }
        }
    }
}


void NC_STACK_ypaworld::FFeedback_VehicleChanged()
{
    if ( _shellConfIsParsed )
    {
        if ( _preferences & (World::PREF_JOYDISABLE | World::PREF_FFDISABLE) )
            return;
    }

    if ( _userUnit )
    {
        _ffTimeStamp = _timeStamp;

        Input::Engine.ForceFeedback(Input::FF_STATE_STOP, Input::FF_TYPE_ALL);

        int effectType;
        float v13;
        float v14;
        float v15;
        float v16;
        float v17;
        float v18;
        float v19;
        float v22;
        float v24;
        float v25;


        switch ( _userUnit->_bact_type )
        {
        case BACT_TYPES_BACT:
            effectType = Input::FF_TYPE_HELIENGINE;
            v16 = 300.0;
            v13 = 800.0;
            v15 = 1.0;
            v14 = 2.0;
            v25 = 1.0;
            v18 = 0.0;
            v17 = 0.7;
            v24 = 0.3;
            v22 = 1.0;
            v19 = 0.5;
            break;

        case BACT_TYPES_TANK:
        case BACT_TYPES_CAR:
            effectType = Input::FF_TYPE_TANKENGINE;
            v16 = 200.0;
            v13 = 500.0;
            v15 = 0.6;
            v14 = 1.0;
            v25 = 1.0;
            v22 = 1.0;
            v17 = 0.1;
            v24 = 0.3;
            v19 = 0.4;
            v18 = 0.0;
            break;

        case BACT_TYPES_FLYER:
            effectType = Input::FF_TYPE_JETENGINE;
            v16 = 200.0;
            v13 = 500.0;
            v15 = 1.0;
            v14 = 2.0;
            v25 = 1.0;
            v18 = 0.0;
            v17 = 0.1;
            v24 = 0.3;
            v22 = 1.0;
            v19 = 0.75;
            break;

        default:
            effectType = -1;
            break;
        }

        if ( effectType != -1 )
        {
            float v4 = (_userUnit->_mass - v16) / (v13 - v16);
            float v5 = (_userUnit->_maxrot - v15) / (v14 - v15);

            float v21 = (v19 - v24) * v4 + v24;
            float v23 = (v18 - v22) * v4 + v22;

            float v20 = (v17 - v25) * v5 + v25;

            if ( v21 < v24)
                v21 = v24;
            else if (v21 > v19)
                v21 = v19;

            if ( v23 < v18 )
                v23 = v18;
            else if ( v23 > v22)
                v23 = v22;

            if ( v20 < v17)
                v20 = v17;
            else if ( v20 > v25)
                v20 = v25;

            _ffEffectType = effectType;
            _ffPeriod = v23;
            _ffMagnitude = v21;

            Input::Engine.ForceFeedback(Input::FF_STATE_START, effectType, v21, v23);
            Input::Engine.ForceFeedback(Input::FF_STATE_START, Input::FF_TYPE_ROTDAMPER, v20);
        }
    }
}




NC_STACK_ypabact *NC_STACK_ypaworld::yw_createUnit( int model_id)
{
    std::array<const std::string, 11> unit_classes_names
    {
        "dummy.class",      // 0
        "ypabact.class",    // 1
        "ypatank.class",    // 2
        "yparobo.class",    // 3
        "ypamissile.class", // 4
        "ypazepp.class",    // 5
        "ypaflyer.class",   // 6
        "ypaufo.class",     // 7
        "ypacar.class",     // 8
        "ypagun.class",     // 9
        "ypahovercraft.class" //10
    };

    NC_STACK_ypabact *bacto = NULL;

    // Find dead units
    for ( NC_STACK_ypabact * &unit : _deadCacheList )
    {
        if (unit->_bact_type == model_id)
        {
            bacto = unit;
            break;
        }
    }

    if ( !bacto )
    {
        bacto = Nucleus::CTFInit<NC_STACK_ypabact>(unit_classes_names[model_id], 
            {{NC_STACK_ypabact::BACT_ATT_WORLD, this}} );

        if ( !bacto )
            return NULL;
    }

    bacto->Renew(); // Reset bact

    bacto->_gid = bact_id;
    bacto->_owner = 0;

    bacto->_rotation = mat3x3::Ident();

    bact_id++;

    return bacto;
}




void NC_STACK_ypaworld::RenderAdditionalBeeBox(Common::Point sect, TRenderingSector *sct, baseRender_msg *bs77)
{
    sct->dword8 = 0;
    sct->dword4 = 0;

    if ( IsSector( sect ) )
    {
        sct->dword4 = 1;
        sct->p_cell = &_cells( sect );

        vec3d pos = World::SectorIDToCenterPos3( sect );
        pos.y = sct->p_cell->height;

        _beeBox->SetPosition(pos);

        if ( _beeBox->Render(bs77, NULL) )
        {
            sct->dword8 = 1;
        }
    }
}

void NC_STACK_ypaworld::RenderSector(TRenderingSector *sct, baseRender_msg *bs77)
{
    if ( sct->dword8 )
    {
        cellArea *pcell = sct->p_cell;

        int v22 = 0;

        vec3d scel;
        if ( pcell->PurposeType == cellArea::PT_CONSTRUCTING )
        {
            auto it = _inBuildProcess.find(pcell->Id);
            if (it != _inBuildProcess.end())
            {
                TConstructInfo &bldProc = it->second;

                scel = vec3d::OY((float)bldProc.Time / (float)bldProc.EndTime);

                pcell->type_id = _buildProtos[ bldProc.BuildID ].SecType;
                pcell->SectorType = _secTypeArray[ pcell->type_id ].SectorType;

                v22 = 1;
            }
        }

        int v17, v20;

        if ( pcell->SectorType == 1 )
        {
            v17 = 0;
            v20 = 1;
        }
        else
        {
            v17 = -1;
            v20 = 3;
        }

        for (int zz = 0; zz < v20; zz++)
        {
            for (int xx = 0; xx < v20; xx++)
            {
                vec3d pos = sct->p_cell->CenterPos + vec3d((v17 + xx) * 300.0, 0.0, (v17 + zz) * 300.0);

                if ( v22 )
                {
                    NC_STACK_base *bld = _legoArray[ _secTypeArray[ pcell->type_id ].SubSectors.At(xx, zz)->HPModels[0] ].Base;

                    bld->SetStatic(false);

                    bld->SetScale(scel, NC_STACK_base::UF_Y); //Scale only Y
                    bld->SetPosition(pos);
                    
                    NC_STACK_base::CheckOpts( &pcell->BldVPOpts.At(xx, zz), bld );
                    
                    bld->Render(bs77, pcell->BldVPOpts.At(xx, zz));

                    bld->SetStatic(true);
                }
                else
                {
                    NC_STACK_base *bld = Reforge::LegoLod(_legoArray[ GetLegoBld(pcell, xx, zz) ].Base, pos);

                    bld->SetPosition(pos);
                    
                    NC_STACK_base::CheckOpts( &pcell->BldVPOpts.At(xx, zz), bld );
                    
                    bld->Render(bs77, pcell->BldVPOpts.At(xx, zz));
                }
            }
        }
    }

#ifdef UA_VR_ENABLED
    // VR diorama: other owners' units only where the player can see them (the map
    // rule + stealth, as the table / wrist radar). -1 = the normal view (all drawn).
    extern int g_vrDioramaMe;
    extern uint32_t g_vrDioramaSkip;
#endif
    for ( NC_STACK_ypabact* &bact : sct->p_cell->unitsList )
    {
#ifdef UA_VR_ENABLED
        if ( g_vrDioramaSkip && bact->_gid == g_vrDioramaSkip )
            continue; // VR: carried in the hand, drawn there
        if ( g_vrDioramaMe >= 0 && bact->_owner != g_vrDioramaMe &&
             !(bact->_pSector && bact->_pSector->IsCanSee(g_vrDioramaMe) && !bact->IsHiddenFor(g_vrDioramaMe)) )
            continue;
#endif
        if ( sct->dword8 || bact->_bact_type == BACT_TYPES_ROBO)
        {
            // reforge shadows (host-station shadow lighter): tag the station and its guns as
            // light casters. ShadowHostTag() is false at level 0, so the flags stay exactly as before.
            if ( GFX::GFXEngine::ShadowHostTag() && (bact->_bact_type == BACT_TYPES_ROBO ||
                 (bact->_bact_type == BACT_TYPES_GUN && static_cast<NC_STACK_ypagun *>(bact)->IsRoboGun())) )
            {
                const uint32_t of = bs77->flags;
                bs77->flags |= GFX::RFLAGS_SHADOW_HOST;
                bact->Render(bs77);
                bs77->flags = of;
            }
            else
                bact->Render(bs77);
        }
        if ( sct->dword8 )
            ReforgeMarks::OnUnitDrawn(this, bact); // gfx MARKS tracks (returns at once below level 3)
    }
}

void NC_STACK_ypaworld::yw_renderSky(baseRender_msg *rndr_params)
{
    if ( _skyObject )
    {
        float v6 = rndr_params->maxZ;
        uint32_t flags = rndr_params->flags;

        std::string cycNext; // dev aid UA_SKY_CYCLE (inert unless set)
        if ( ReforgeSky::CycleStep(&cycNext) )
        {
            _skyObject->Delete();
            _skyObject = NULL;
            ReforgeSky::Release();
            if ( !yw_loadSky(this, cycNext) || !_skyObject )
                return;
        }

        _skyObject->SetPosition( _viewerBact->_position + vec3d::OY(_skyHeight) );
        ReforgeSky::Tick(_skyObject, _timeStamp); // drift; no-op on the original sky

        rndr_params->maxZ = 32000.0;
        rndr_params->flags = GFX::RFLAGS_SKY | GFX::RFLAGS_COMPUTED_COLOR;
        if ( System::IniConf::GfxNewSky.Get<bool>() )
            rndr_params->flags |= GFX::RFLAGS_DISABLE_ZWRITE;

        _skyObject->Render(rndr_params, NULL);

        rndr_params->maxZ = v6;
        rndr_params->flags = flags;
    }

    // Reforge renderer, local test hook (inert unless set): draw the OBJ
    // at UA_R2_TEST_OBJ as a turntable UA_R2_TEST_DIST units in front of the
    // camera, through the normal queue -> RenderingMesh path. Stand-in until
    // E1's hd-models/ + UA_VIEWER land; not a gameplay object.
    static int r2Init = 0;
    static NC_STACK_base *r2Obj = NULL;
    if (!r2Init)
    {
        r2Init = 1;
        const char *p = getenv("UA_R2_TEST_OBJ");
        if (p && p[0])
        {
            r2Obj = NC_STACK_Obj3D::LoadObj3DDisk(p);
            printf("[R2] test turntable '%s': %s\n", p, r2Obj ? "loaded" : "FAILED");
            if (r2Obj)
            {
                r2Obj->MakeVBO();
                r2Obj->SetVizLimit(16000);
                r2Obj->SetFadeLength(2000);
            }
        }
    }
    if (r2Obj)
    {
        TF::TForm3D *view = TF::Engine.GetViewPoint();
        if (view)
        {
            const char *d = getenv("UA_R2_TEST_DIST");
            float dist = d ? atof(d) : 250.0;
            // Optional view-space offset "x,y" (x right, y down) to park the
            // model clear of HUD windows.
            double ox = 0.0, oy = 0.0;
            if (const char *o = getenv("UA_R2_TEST_OFS"))
                sscanf(o, "%lf,%lf", &ox, &oy);
            r2Obj->SetPosition(view->CalcPos + view->CalcSclRot.Transpose().Transform(vec3d(ox, oy, dist)));
            const char *spin = getenv("UA_R2_TEST_SPIN");
            int deg = spin ? atoi(spin) : (int)((SDL_GetTicks() / 40) % 360);
            r2Obj->SetEulerRotation(20, deg, 0);
            r2Obj->Render(rndr_params, NULL);
            static int dbg = 0;
            if (getenv("UA_R2_TEST_DEBUG") && dbg++ < 3)
                printf("[R2] view (%.0f %.0f %.0f) obj (%.0f %.0f %.0f) maxZ %.0f flags %x\n", view->CalcPos.x, view->CalcPos.y, view->CalcPos.z,
                       r2Obj->TForm().Pos.x, r2Obj->TForm().Pos.y, r2Obj->TForm().Pos.z, rndr_params->maxZ, rndr_params->flags);
        }
    }
}


bool NC_STACK_ypaworld::IsVisibleMapPos(vec2d pos)
{
    Common::Point pt( ((pos.x + 150) / 300) / 4, ((-pos.y + 150) / 300) / 4 );

    if ( !IsGamePlaySector( pt ) || !_viewerBact )
        return false;

#ifdef UA_VR_ENABLED
    // VR diorama: while the miniature is collected the window is a square
    extern bool g_vrDioWinOn;
    extern int g_vrDioWin[4];
    if ( g_vrDioWinOn )
        return pt.x >= g_vrDioWin[0] && pt.x <= g_vrDioWin[2] && pt.y >= g_vrDioWin[1] && pt.y <= g_vrDioWin[3];
#endif
    Common::Point dist = _viewerBact->_cellId.AbsDistance( pt ); 
    if ( dist.x + dist.y <= (_drawSectors - 1) / 2 )
        return true;

    return false;
}

void NC_STACK_ypaworld::RenderSuperWave(vec2d pos, vec2d fromPos, baseRender_msg *arg)
{
    if ( !_stoudsonWaveVehicleId )
        return;
    
    if ( pos.x > 0.0 && pos.y < 0.0 && pos.x < _mapLength.x && -_mapLength.y < pos.y )
    {
        if ( IsVisibleMapPos(pos) )
        {
            int v10 = _vhclProtos[_stoudsonWaveVehicleId].vp_normal;

            NC_STACK_base *wall_base = _vhclModels.at(v10);

            if ( wall_base )
            {
                float v28 = 0.0;

                int v23 = (pos.x + 150) / 300;
                int v26 = (-pos.y + 150) / 300;

                if ( (v23 & 3) && (v26 & 3) )
                {
                    v28 = _cells((v23 / 4), (v26 / 4)).height;
                }
                else
                {
                    ypaworld_arg136 v22;
                    v22.vect = vec3d::OY(50000.0);
                    v22.stPos.x = pos.x;
                    v22.stPos.y = -25000.0;
                    v22.stPos.z = pos.y;
                    v22.flags = 0;

                    ypaworld_func136(&v22);

                    if ( v22.isect )
                    {
                        v28 = v22.isectPos.y;
                    }
                }


                wall_base->TForm().Pos = vec3d(pos.x, v28, pos.y);

                vec2d delt = pos - fromPos;
                delt.normalise();

                wall_base->TForm().SclRot =  mat3x3(delt.y,   0, -delt.x,
                                                      0, 1.0,    0,
                                                    delt.x, 0.0,  delt.y);

                wall_base->Render(arg, NULL);
            }
        }
    }
}

void NC_STACK_ypaworld::RenderSuperItems(baseRender_msg *arg)
{
    // Render super items
    for ( const TMapSuperItem &sitem : _levelInfo.SuperItems )
    {
        if ( sitem.State == TMapSuperItem::STATE_TRIGGED )
        {
            vec2d pos = World::SectorIDToCenterPos2( sitem.CellId );

            float v14 = sqrt( POW2(_mapLength.x) + POW2(_mapLength.y) );

            if ( sitem.CurrentRadius > 300 && sitem.CurrentRadius < v14 )
            {
                float v17 = (2 * sitem.CurrentRadius) * C_PI / 300.0;

                if ( v17 > 2.0 )
                {
                    float v9 = 6.283 / v17;

                    for (float j = 0.0; j < 6.283; j = j + v9 )
                    {
                        vec2d wallpos = vec2d(cos(j), sin(j)) * sitem.CurrentRadius + pos;
                        RenderSuperWave(wallpos, pos, arg);
                    }
                }
            }
        }
    }
}

void NC_STACK_ypaworld::PrepareFiller(cellArea *sct, cellArea *sct2, float v9h, float v8h, bool vertical, TCellFillerCh *out, bool force)
{
    int x = _secTypeArray[ sct->type_id ].SurfaceType;
    int y = _secTypeArray[ sct2->type_id ].SurfaceType;
    
    if (!force && (out->Id1 == x && out->Id2 == y && 
        out->Heights[0] == sct->height && out->Heights[1] == sct2->height && 
        out->Heights[2] == v8h && out->Heights[3] == v9h))
        return;

    NC_STACK_base *bs;
    if (vertical)
        bs = _fillersVertical(x, y);
    else
        bs = _fillersHorizontal(x, y);
    
    UAskeleton::Data *skel = bs->GetSkeleton()->GetSkelet();
    
    vec2d pos = World::SectorIDToCenterPos2( sct2->CellId );

    bs->SetPosition( vec3d::X0Z( pos ), NC_STACK_base::UF_XZ );

    for (int i = 0; i < 4; i++)
        skel->POO[i].y = sct->height;

    for (int i = 4; i < 8; i++)
        skel->POO[i].y = sct2->height;

    skel->POO[8].y = v8h;
    skel->POO[9].y = v9h;
    
    bs->RecalcInternal(true);
    bs->MakeCoordsCache();
    
    out->FreeVBO();
    
    bs->MakeCache(out);
    
    out->MakeVBO();
    
    out->Id1 = x;
    out->Id2 = y;
    out->Heights[0] = sct->height;
    out->Heights[1] = sct2->height;
    out->Heights[2] = v8h;
    out->Heights[3] = v9h;
}

void NC_STACK_ypaworld::PrepareAllFillers()
{
    for (int i = 0; i < _mapSize.x - 1; i++)
    {
        for (int j = 0; j < _mapSize.y - 2; j++)
        {
            cellArea *sct = &_cells(i, j);
            cellArea *sct2 = &_cells(i, j + 1);
            
            float h;
            if (i == _mapSize.x - 1)
                h = sct2->averg_height;
            else
                h = _cells(i + 1, j + 1).averg_height;
            
            PrepareFiller(sct, sct2, sct2->averg_height, h, false, &_cellsHFCache(i, j), true);
        }
    }
    
    for (int i = 0; i < _mapSize.x - 2; i++)
    {
        for (int j = 0; j < _mapSize.y - 1; j++)
        {
            cellArea *sct = &_cells(i, j);
            cellArea *sct2 = &_cells(i + 1, j);
            
            float h;
            if (i == _mapSize.x - 1)
                h = sct2->averg_height;
            else
                h = _cells(i + 1, j + 1).averg_height;
            
            PrepareFiller(sct, sct2, sct2->averg_height, h, true, &_cellsVFCache(i, j), true);
        }
    }
}




// One row/column more than the max sector count: RenderFillers peeks one sector
// beyond the render window ([j + 1][i + 1]) when stitching the landscape.
TRenderingSector rendering_sectors[YW_RENDER_SECTORS_MAX + 1][ YW_RENDER_SECTORS_MAX + 1];

#ifdef UA_VR_ENABLED
int g_vrDioramaMe = -1;
uint32_t g_vrDioramaSkip = 0;
bool g_vrDioWinOn = false; // IsVisibleMapPos uses the diorama window (RenderDiorama only)
int g_vrDioWin[4] = {0, 0, -1, -1};

// The unit with this gid (host stations, squad leaders, members), or NULL.
static NC_STACK_ypabact *VRFindBact(NC_STACK_ypaworld *yw, uint32_t gid)
{
    if ( !gid )
        return NULL;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( r->_gid == gid )
            return r;
        for ( NC_STACK_ypabact *c : r->_kidList )
        {
            if ( c->_gid == gid )
                return c;
            for ( NC_STACK_ypabact *u : c->_kidList )
                if ( u->_gid == gid )
                    return u;
        }
    }
    return NULL;
}
#endif

void NC_STACK_ypaworld::RenderFillers(baseRender_msg *arg)
{
    //Render landscape linking parts
    for (int i = 0; i < _drawSectors; i++)
    {
        for (int j = 0; j < _drawSectors - 1; j++)
        {
            TRenderingSector &sct = rendering_sectors[j][i];
            TRenderingSector &sct2 = rendering_sectors[j + 1][i];
            
            if (sct.dword4 == 1 && sct2.dword4 == 1 && (sct.dword8 == 1 || sct2.dword8 == 1))
            {
                float h;
                if (rendering_sectors[j + 1][i + 1].dword4 == 1)
                    h = rendering_sectors[j + 1][i + 1].p_cell->averg_height;
                else
                    h = sct2.p_cell->averg_height;
                    
                TCellFillerCh &filler = _cellsVFCache( sct2.p_cell->CellId.x - 1, sct2.p_cell->CellId.y );
                PrepareFiller(sct.p_cell, sct2.p_cell, sct2.p_cell->averg_height, h, true, &filler);
                filler.Render(arg);
            }
        }
    }

    for (int i = 0; i < _drawSectors - 1; i++)
    {
        for (int j = 0; j < _drawSectors; j++)
        {
            TRenderingSector &sct = rendering_sectors[j][i];
            TRenderingSector &sct2 = rendering_sectors[j][i + 1];
            
            if (sct.dword4 == 1 && sct2.dword4 == 1 && (sct.dword8 == 1 || sct2.dword8 == 1))
            {
                float h;
                if (rendering_sectors[j + 1][i + 1].dword4 == 1)
                    h = rendering_sectors[j + 1][i + 1].p_cell->averg_height;
                else
                    h = sct2.p_cell->averg_height;
                    
                TCellFillerCh &filler = _cellsHFCache( sct2.p_cell->CellId.x, sct2.p_cell->CellId.y - 1 );
                PrepareFiller(sct.p_cell, sct2.p_cell, sct2.p_cell->averg_height, h, false, &filler);
                filler.Render(arg);
            }
        }
    }
}

// Performance: UA_PERF_CAMPATH=<preset> flies the RENDER camera along a
// scripted path so frame-time runs are in motion and comparable across
// configs. Only what is drawn moves (the view TForm and the sector window
// centre, restored after the 3D pass); the simulation, the player's host
// station, input and the HUD are untouched. Time base: wall clock from the
// first rendered frame of the level, so every config flies the same path in
// the same time whatever its frame rate. Inert unless set.
//   tour  (default) every live host station in owner order, 10 s each: half
//         an orbit at 1300 units, 500 above its cell, looking at the station.
//   orbit one orbit of the map centre per 60 s, radius 30 % of the map, 700 up.
//   still:dx,dz,dist,height,yaw[,pitchTarget]  a FIXED camera (before/after shots):
//         target = the first live host station's cell ground + (dx, dz) world
//         units, eye = target + dist at yaw degrees, height above it.
//   chase:k,dist,height[,ahead]  (floor captures) behind the k-th live tank
//         of the player's host (any tank if none), dist back, height up, looking
//         at the ground ahead of it. Follows the tank every frame.
//   drive:dx,dz,yaw,speed,height  (floor captures) a low camera moving in a
//         straight line from the player's host + (dx, dz) at speed units/s along
//         yaw degrees, height above the (smoothed) ground. Time = frame count x
//         UA_FIXED_PERIOD (default 20 ms), so every run gives the same frames.
//   cell:X,Y[,R,H,T]  (building captures) orbit sector cell X,Y (typ_map
//         column/row) once per T s (default 24) at radius R (700), H above
//         the cell (420), looking at the cell centre 60 above ground.
static bool PerfCamPose(NC_STACK_ypaworld *yw, vec3d *eye, mat3x3 *rot)
{
    // Effects stage: UA_FX_STAGE frames its events (inert unless the stage runs).
    {
        vec3d st;
        if (ReforgeFx::StageCamera(eye, &st) || ReforgeTrails::StageCamera(eye, &st))
        {
            vec3d f = st - *eye;
            f.normalise();
            vec3d r = vec3d(0.0, 1.0, 0.0) * f;
            r.normalise();
            vec3d d = f * r;
            *rot = mat3x3(r.x, r.y, r.z, d.x, d.y, d.z, f.x, f.y, f.z);
            return true;
        }
    }
    // MARKS stage: UA_MARKS_STAGE frames its battle (inert unless the stage runs).
    {
        vec3d st;
        if (ReforgeMarks::StageCamera(eye, &st))
        {
            vec3d f = st - *eye;
            f.normalise();
            vec3d r = vec3d(0.0, 1.0, 0.0) * f;
            r.normalise();
            vec3d d = f * r;
            *rot = mat3x3(r.x, r.y, r.z, d.x, d.y, d.z, f.x, f.y, f.z);
            return true;
        }
    }
    static int preset = -1; // 0 off, 1 tour, 2 orbit, 3 cell, 4 still
    static double cellArg[5] = {0, 0, 700.0, 420.0, 24.0};
    static double still[6] = {0, 0, 300, 120, 0, 0}; // dx,dz,dist,height,yaw[,yaw deg/s: slow pan]
    static double chase[4] = {0, 90, 35, 160};
    static double drive[5] = {0, 0, 0, 120, 30};
    static double framePeriod = 0.02;
    if (preset < 0)
    {
        const char *v = getenv("UA_PERF_CAMPATH");
        preset = (!v || !v[0] || !strcmp(v, "0")) ? 0 : (!strcmp(v, "orbit") ? 2 : 1);
        if (v && !strncmp(v, "cell:", 5))
        {
            preset = 3;
            sscanf(v + 5, "%lf,%lf,%lf,%lf,%lf", &cellArg[0], &cellArg[1], &cellArg[2], &cellArg[3], &cellArg[4]);
        }
        if (v && !strncmp(v, "still:", 6))
        {
            preset = 4;
            sscanf(v + 6, "%lf,%lf,%lf,%lf,%lf,%lf", &still[0], &still[1], &still[2], &still[3], &still[4], &still[5]);
        }
        if (v && !strncmp(v, "chase:", 6))
        {
            preset = 5;
            sscanf(v + 6, "%lf,%lf,%lf,%lf", &chase[0], &chase[1], &chase[2], &chase[3]);
        }
        if (v && !strncmp(v, "drive:", 6))
        {
            preset = 6;
            sscanf(v + 6, "%lf,%lf,%lf,%lf,%lf", &drive[0], &drive[1], &drive[2], &drive[3], &drive[4]);
        }
        if (const char *fp = getenv("UA_FIXED_PERIOD"))
            if (atoi(fp) > 0)
                framePeriod = atoi(fp) / 1000.0;
        if (preset)
            printf("perf: camera path '%s'\n", preset >= 3 ? v : (preset == 2 ? "orbit" : "tour"));
    }
    // First-launch graphics benchmark flies the tour path (gfxsettings.cpp).
    if (!preset && GfxSettings::BenchRunning())
    {
        static bool said = false;
        if (!said)
            printf("perf: camera path 'tour' (gfx bench)\n");
        said = true;
        if (yw->_mapSize.x < 1 || yw->_mapSize.y < 1)
            return false;
    }
    else if (!preset || yw->_mapSize.x < 1 || yw->_mapSize.y < 1)
        return false;
    const int pmode = preset ? preset : 1;

    static uint32_t t0 = 0;
    static int lvl = -1;
    if (lvl != yw->GetLevelInfo().LevelID || !t0)
    {
        lvl = yw->GetLevelInfo().LevelID;
        t0 = SDL_GetTicks();
    }
    const double t = (SDL_GetTicks() - t0) / 1000.0;

    auto groundY = [yw](double x, double z) -> double
    {
        Common::Point c = World::PositionToSectorID(x, z);
        c.x = std::max(0, std::min(yw->_mapSize.x - 1, c.x));
        c.y = std::max(0, std::min(yw->_mapSize.y - 1, c.y));
        return yw->_cells(c.x, c.y).averg_height; // UA world y is DOWN
    };

    // smoothed ground: bilinear over the sector centres' average heights
    auto groundS = [yw](double x, double z) -> double
    {
        const double L = World::CVSectorLength;
        const double fx = x / L - 0.5, fz = -z / L - 0.5;
        const int x0 = (int)floor(fx), z0 = (int)floor(fz);
        const double ax = fx - x0, az = fz - z0;
        auto h = [yw](int cx, int cz) -> double
        {
            cx = std::max(0, std::min(yw->_mapSize.x - 1, cx));
            cz = std::max(0, std::min(yw->_mapSize.y - 1, cz));
            return yw->_cells(cx, cz).averg_height;
        };
        return (h(x0, z0) * (1 - ax) + h(x0 + 1, z0) * ax) * (1 - az) + (h(x0, z0 + 1) * (1 - ax) + h(x0 + 1, z0 + 1) * ax) * az;
    };
    static int64_t camFrames = 0;
    const double tf = (camFrames++) * framePeriod; // frame-count time (chase/drive)

    vec3d target;
    if (pmode == 5)
    {
        std::vector<NC_STACK_ypabact *> tanks, any;
        for (NC_STACK_ypabact *r : yw->_unitsList)
        {
            if (!r)
                continue;
            for (NC_STACK_ypabact *c : r->_kidList)
            {
                if (!c)
                    continue;
                std::vector<NC_STACK_ypabact *> grp(1, c);
                for (NC_STACK_ypabact *u : c->_kidList)
                    if (u)
                        grp.push_back(u);
                for (NC_STACK_ypabact *u : grp)
                    if (u->_bact_type == BACT_TYPES_TANK && u->_status != BACT_STATUS_DEAD)
                        (r == yw->_userRobo ? tanks : any).push_back(u);
            }
        }
        if (tanks.empty())
            tanks = any;
        if (tanks.empty())
            return false;
        NC_STACK_ypabact *tk = tanks[(size_t)std::max(0.0, chase[0]) % tanks.size()];
        vec2d fw = tk->_rotation.AxisZ().XZ();
        if (fw.length() < 1e-3)
            fw = vec2d(0.0, 1.0);
        fw.normalise();
        const vec3d tp = tk->_position;
        const double ex = tp.x - fw.x * chase[1], ez = tp.z - fw.y * chase[1];
        *eye = vec3d(ex, std::min(groundS(ex, ez), tp.y) - chase[2], ez);
        const double ax = tp.x + fw.x * chase[3], az = tp.z + fw.y * chase[3];
        target = vec3d(ax, groundS(ax, az), az);
    }
    else if (pmode == 6)
    {
        static vec3d start;
        static bool started = false;
        if (!started)
        {
            NC_STACK_ypabact *r0 = yw->_userRobo;
            if (!r0)
                return false;
            start = vec3d(r0->_position.x + drive[0], 0.0, r0->_position.z + drive[1]);
            started = true;
            printf("perf: drive start (%.0f, %.0f)\n", start.x, start.z);
        }
        const double ang = drive[2] * M_PI / 180.0;
        const double dx = sin(ang), dz = cos(ang);
        const double px = start.x + dx * drive[3] * tf, pz = start.z + dz * drive[3] * tf;
        *eye = vec3d(px, groundS(px, pz) - drive[4], pz);
        const double ax = px + dx * 220.0, az = pz + dz * 220.0;
        target = vec3d(ax, groundS(ax, az), az);
    }
    else if (pmode == 4)
    {
        NC_STACK_ypabact *r0 = NULL;
        for (NC_STACK_ypabact *b : yw->_unitsList)
            if (b && b->_bact_type == BACT_TYPES_ROBO && b->_status != BACT_STATUS_DEAD && (!r0 || b->_owner < r0->_owner))
                r0 = b;
        if (!r0)
            return false;
        static vec3d anchor;
        static bool anchored = false;
        if (!anchored) // the station may drift; the shot must not
        {
            anchor = vec3d(r0->_position.x, 0.0, r0->_position.z);
            anchored = true;
            printf("perf: still anchor (%.0f, %.0f)\n", anchor.x, anchor.z);
        }
        const double tx = anchor.x + still[0], tz = anchor.z + still[1];
        const double gy = groundY(tx, tz);
        target = vec3d(tx, gy, tz);
        const double ang = (still[4] + still[5] * tf) * M_PI / 180.0; // tf = frame-count time (deterministic)
        const double ex = tx + still[2] * sin(ang), ez = tz + still[2] * cos(ang);
        // height over the higher of target / eye ground (UA y is down): low shots on a
        // slope must not start under the terrain
        *eye = vec3d(ex, std::min(gy, std::min(groundY(ex, ez), groundS(ex, ez))) - still[3], ez);
    }
    else if (pmode == 1)
    {
        std::vector<NC_STACK_ypabact *> robos;
        for (NC_STACK_ypabact *b : yw->_unitsList)
            if (b && b->_bact_type == BACT_TYPES_ROBO && b->_status != BACT_STATUS_DEAD)
                robos.push_back(b);
        if (robos.empty())
            return false;
        std::stable_sort(robos.begin(), robos.end(),
                         [](NC_STACK_ypabact *a, NC_STACK_ypabact *b) { return a->_owner < b->_owner; });
        const int stop = (int)(t / 10.0);
        const double ph = (t - stop * 10.0) / 10.0;
        NC_STACK_ypabact *r = robos[stop % robos.size()];
        const double gy = groundY(r->_position.x, r->_position.z);
        target = vec3d(r->_position.x, gy - 100.0, r->_position.z);
        const double ang = stop * 1.3 + ph * M_PI;
        *eye = vec3d(target.x + 1300.0 * sin(ang), gy - 500.0, target.z + 1300.0 * cos(ang));
    }
    else if (pmode == 3)
    {
        const double cx = (cellArg[0] + 0.5) * World::CVSectorLength;
        const double cz = -(cellArg[1] + 0.5) * World::CVSectorLength;
        const double gy = groundY(cx, cz);
        const double ang = t / std::max(1.0, cellArg[4]) * 2.0 * M_PI;
        target = vec3d(cx, gy - 60.0, cz);
        *eye = vec3d(cx + cellArg[2] * sin(ang), gy - cellArg[3], cz + cellArg[2] * cos(ang));
    }
    else
    {
        const double cx = yw->_mapSize.x * World::CVSectorLength * 0.5;
        const double cz = -yw->_mapSize.y * World::CVSectorLength * 0.5;
        const double R = 0.30 * std::min(yw->_mapSize.x, yw->_mapSize.y) * World::CVSectorLength;
        const double ang = t / 60.0 * 2.0 * M_PI;
        const double gy = groundY(cx, cz);
        target = vec3d(cx, gy, cz);
        *eye = vec3d(cx + R * sin(ang), gy - 700.0, cz + R * cos(ang));
    }

    // Rows = camera right, down, forward in world space (the bact _rotation
    // convention: identity looks along +z with y down).
    vec3d f = target - *eye;
    f.normalise();
    vec3d r = vec3d(0.0, 1.0, 0.0) * f; // cross(down, forward)
    r.normalise();
    vec3d d = f * r;
    *rot = mat3x3(r.x, r.y, r.z, d.x, d.y, d.z, f.x, f.y, f.z);
    return true;
}

#ifdef UA_VR_ENABLED
// ---------------------------------------------------------------------------
// VR diorama static batching. The miniature draws the
// lego buildings and the landscape fillers of a chunk of C x C sectors as one merged
// mesh per material (texture, PBR maps, flags, colour, fog) instead of one draw per
// lego mesh. Each chunk is built by capturing exactly what RenderSector (lego part) and
// RenderFillers would queue, through a view at the chunk origin, then merging the
// captured meshes (positions moved into chunk space). A per-frame signature of the
// chunk's content (lego ids, cell type, heights, filler surfaces / heights, which
// sectors of the window it covers) picks a cached build or triggers a rebuild, so
// destroyed buildings, finished constructions, owner / type changes and window pans
// stay correct. Sectors under construction (scaled each frame) and anything that
// cannot be merged fall back to the per-object path. Units, super items, particles,
// glow and the carried unit are unchanged. Only RenderDiorama uses it.
//   UA_VR_DIO_BATCH=0 off, =n chunk side (1..8, default 8); UA_VR_DIO_BATCH_MS build
//   budget per frame (default 0 = unlimited; with a budget the rest of the chunks draw
//   unbatched until built).
namespace DioBatching
{
struct BMesh
{
    GFX::TMesh mesh;
    float fogStart = 0.0, fogLength = 0.0;
};

struct Batch
{
    std::vector<uint64_t> sig;
    std::list<BMesh> meshes;
    std::vector<GFX::TRenderNode> loose; // dynamic-texture lego meshes: Mesh = the lego's own, TForm chunk-relative
    vec3d origin;
    int tris = 0;
    uint32_t lastUse = 0;
};

struct MatKey
{
    ResBitmap *tex;
    const GFX::TPbrMaterial *pbr;
    uint32_t flags;
    float c[4];
    float fog[2];
    bool operator<(const MatKey &b) const
    {
        if (tex != b.tex) return tex < b.tex;
        if (pbr != b.pbr) return pbr < b.pbr;
        if (flags != b.flags) return flags < b.flags;
        for (int i = 0; i < 4; i++) if (c[i] != b.c[i]) return c[i] < b.c[i];
        if (fog[0] != b.fog[0]) return fog[0] < b.fog[0];
        return fog[1] < b.fog[1];
    }
};

const int kVariants = 3;              // cached builds per chunk (window pans back and forth)
std::map<int, std::vector<Batch *>> g_cache;
const void *g_world = NULL;
int g_mode = -1;                      // chunk side, 0 = off
double g_budgetMs = 0.0;           // 0 = build every missing chunk now (Quest: ~0.4 ms per chunk vs ~11 ms per
                                      // chunk-frame drawn unbatched, so building at once is always cheaper)
uint32_t g_frame = 0;
bool g_skipFill[YW_RENDER_SECTORS_MAX + 1][YW_RENDER_SECTORS_MAX + 1];
bool g_batched[YW_RENDER_SECTORS_MAX + 1][YW_RENDER_SECTORS_MAX + 1];
// stats for the UA_VR_CMD_LOG line
int g_stChunks = 0, g_stBatched = 0, g_stBuilt = 0, g_stDraws = 0, g_stLive = 0;
double g_stBuildMs = 0.0;

void Clear()
{
    for (auto &kv : g_cache)
        for (Batch *b : kv.second)
            delete b; // TMesh frees its VBOs
    g_cache.clear();
    g_stLive = 0;
}

int Mode()
{
    if (g_mode < 0)
    {
        g_mode = 8; // Quest level 41 whole: side 8 = 479 draws, 119.9 fps; side 4 = 1059 draws, 117.3 fps
        if (const char *v = getenv("UA_VR_DIO_BATCH"))
            g_mode = std::max(0, std::min(8, atoi(v)));
        if (const char *v = getenv("UA_VR_DIO_BATCH_MS"))
            g_budgetMs = std::max(0.0, atof(v));
    }
    return g_mode;
}

inline uint64_t FBits(float f) // raw float bits, zero-extended (packed with unsigned shifts)
{
    uint32_t i;
    memcpy(&i, &f, sizeof(i));
    return i;
}
inline uint64_t Pack(uint64_t hi, uint64_t lo) { return (hi << 32) | (lo & 0xffffffffull); }

bool HasParticles(const NC_STACK_base::Instance *inst)
{
    if (!inst)
        return false;
    if (!inst->Particles.empty())
        return true;
    for (const NC_STACK_base::Instance *k : inst->KidsOpts)
        if (HasParticles(k))
            return true;
    return false;
}

bool IsLinearIdentity(const mat4x4 &m)
{
    return fabs(m.m00 - 1.0) < 1e-9 && fabs(m.m11 - 1.0) < 1e-9 && fabs(m.m22 - 1.0) < 1e-9 &&
           fabs(m.m01) < 1e-9 && fabs(m.m02) < 1e-9 && fabs(m.m10) < 1e-9 &&
           fabs(m.m12) < 1e-9 && fabs(m.m20) < 1e-9 && fabs(m.m21) < 1e-9;
}

// Append src (transformed by m) to the merged meshes of its material.
void Merge(std::list<BMesh> &out, std::map<MatKey, BMesh *> &open, const GFX::TRenderNode &n)
{
    const GFX::TMesh &src = *n.Mesh;
    if (src.Vertexes.empty() || src.Indixes.empty())
        return;
    MatKey k;
    k.tex = n.Tex;
    k.pbr = n.Pbr;
    k.flags = n.Flags & ~GFX::RFLAGS_FALLOFF; // decided per frame (Render's rule, on the batch)
    k.c[0] = n.Color.r; k.c[1] = n.Color.g; k.c[2] = n.Color.b; k.c[3] = n.Color.a;
    k.fog[0] = n.FogStart; k.fog[1] = n.FogLength;

    const size_t maxV = (size_t)std::numeric_limits<GFX::IndexType>::max();
    BMesh *dst = NULL;
    auto it = open.find(k);
    if (it != open.end() && it->second->mesh.Vertexes.size() + src.Vertexes.size() <= maxV)
        dst = it->second;
    if (!dst)
    {
        out.emplace_back();
        dst = &out.back();
        dst->mesh.Mat.Tex = k.tex;
        dst->mesh.Mat.Pbr = k.pbr;
        dst->mesh.Mat.Flags = k.flags;
        dst->mesh.Mat.Color = n.Color;
        dst->fogStart = n.FogStart;
        dst->fogLength = n.FogLength;
        open[k] = dst;
    }

    const mat4x4 &m = n.TForm;
    const bool ident = IsLinearIdentity(m);
    const size_t base = dst->mesh.Vertexes.size();
    dst->mesh.Vertexes.reserve(base + src.Vertexes.size());
    for (const GFX::TVertex &sv : src.Vertexes)
    {
        GFX::TVertex v = sv;
        if (ident)
        {
            v.Pos.x = sv.Pos.x + m.m03;
            v.Pos.y = sv.Pos.y + m.m13;
            v.Pos.z = sv.Pos.z + m.m23;
        }
        else
        {
            const vec3d p = m.Transform(vec3d(sv.Pos.x, sv.Pos.y, sv.Pos.z));
            v.Pos.x = p.x; v.Pos.y = p.y; v.Pos.z = p.z;
            // (PBR meshes are never merged: no shading frame to turn here)
        }
        dst->mesh.Vertexes.push_back(v);
    }
    dst->mesh.Indixes.reserve(dst->mesh.Indixes.size() + src.Indixes.size());
    for (GFX::IndexType i : src.Indixes)
        dst->mesh.Indixes.push_back((GFX::IndexType)(base + i));
}
} // namespace DioBatching

void VRDioBatchClear()
{
    DioBatching::Clear();
    DioBatching::g_world = NULL;
}

// The lego part of RenderSector for a finished (not constructing) sector.
static void DioRenderLego(NC_STACK_ypaworld *yw, TRenderingSector *sct, baseRender_msg *arg, bool emitOnly)
{
    cellArea *pcell = sct->p_cell;
    const int v17 = pcell->SectorType == 1 ? 0 : -1;
    const int v20 = pcell->SectorType == 1 ? 1 : 3;
    for (int zz = 0; zz < v20; zz++)
        for (int xx = 0; xx < v20; xx++)
        {
            NC_STACK_base *bld = Reforge::LegoFarFor(yw->_legoArray[ yw->GetLegoBld(pcell, xx, zz) ].Base);
            if ( emitOnly )
            {
                NC_STACK_base::CheckOpts( &pcell->BldVPOpts.At(xx, zz), bld );
                if ( !DioBatching::HasParticles(pcell->BldVPOpts.At(xx, zz)) )
                    continue;
            }
            bld->SetPosition( sct->p_cell->CenterPos + vec3d((v17 + xx) * 300.0, 0.0, (v17 + zz) * 300.0) );
            NC_STACK_base::CheckOpts( &pcell->BldVPOpts.At(xx, zz), bld );
            bld->Render(arg, pcell->BldVPOpts.At(xx, zz));
        }
}

// The units part of RenderSector (same filters as the diorama).
static void DioRenderUnits(TRenderingSector *sct, baseRender_msg *bs77)
{
    for ( NC_STACK_ypabact* &bact : sct->p_cell->unitsList )
    {
        if ( g_vrDioramaSkip && bact->_gid == g_vrDioramaSkip )
            continue;
        if ( g_vrDioramaMe >= 0 && bact->_owner != g_vrDioramaMe &&
             !(bact->_pSector && bact->_pSector->IsCanSee(g_vrDioramaMe) && !bact->IsHiddenFor(g_vrDioramaMe)) )
            continue;
        if ( sct->dword8 || bact->_bact_type == BACT_TYPES_ROBO)
            bact->Render(bs77);
    }
}

// RenderFillers' two loops over the diorama window, minus the fillers a chunk batch drew.
static void DioRenderFillers(NC_STACK_ypaworld *yw, int N, baseRender_msg *arg)
{
    for (int pass = 0; pass < 2; pass++)
    {
        const bool vert = pass == 0;
        for (int i = 0; i < N - (vert ? 0 : 1); i++)
            for (int j = 0; j < N - (vert ? 1 : 0); j++)
            {
                if ( DioBatching::g_skipFill[j][i] )
                    continue;
                TRenderingSector &sct = rendering_sectors[j][i];
                TRenderingSector &sct2 = vert ? rendering_sectors[j + 1][i] : rendering_sectors[j][i + 1];
                if (sct.dword4 == 1 && sct2.dword4 == 1 && (sct.dword8 == 1 || sct2.dword8 == 1))
                {
                    float h;
                    if (rendering_sectors[j + 1][i + 1].dword4 == 1)
                        h = rendering_sectors[j + 1][i + 1].p_cell->averg_height;
                    else
                        h = sct2.p_cell->averg_height;
                    TCellFillerCh &filler = vert ? yw->_cellsVFCache( sct2.p_cell->CellId.x - 1, sct2.p_cell->CellId.y )
                                                 : yw->_cellsHFCache( sct2.p_cell->CellId.x, sct2.p_cell->CellId.y - 1 );
                    yw->PrepareFiller(sct.p_cell, sct2.p_cell, sct2.p_cell->averg_height, h, vert, &filler);
                    filler.Render(arg);
                }
            }
    }
}

// Signature of a chunk's content for this window (independent of the view).
// Window indexes: sectors (x, y) with x in [ax, bx), y in [ay, by).
static void DioChunkSig(NC_STACK_ypaworld *yw, int ax, int bx, int ay, int by, int N, std::vector<uint64_t> &sig)
{
    sig.clear();
    sig.push_back(((uint64_t)(uint16_t)ax << 48) | ((uint64_t)(uint16_t)ay << 32) | ((uint64_t)(uint16_t)bx << 16) | (uint16_t)by);
    for (int y = ay; y < by; y++)
        for (int x = ax; x < bx; x++)
        {
            const TRenderingSector &s = rendering_sectors[x][y];
            if ( !s.dword4 )
            {
                sig.push_back(~0ull);
                continue;
            }
            const cellArea *c = s.p_cell;
            sig.push_back(DioBatching::Pack((uint32_t)c->CellId.x, (uint32_t)c->CellId.y));
            sig.push_back(DioBatching::Pack((uint32_t)c->type_id, (uint32_t)c->SectorType));
            sig.push_back(DioBatching::Pack(DioBatching::FBits(c->CenterPos.x), DioBatching::FBits(c->CenterPos.z)));
            sig.push_back(DioBatching::Pack(DioBatching::FBits(c->CenterPos.y), DioBatching::FBits(c->height)));
            const int n = c->SectorType == 1 ? 1 : 3;
            for (int zz = 0; zz < n; zz++)
                for (int xx = 0; xx < n; xx++)
                    sig.push_back((uint32_t)yw->GetLegoBld(c, xx, zz));
        }
    // the fillers owned by these sectors (as RenderFillers would draw them, view aside)
    for (int pass = 0; pass < 2; pass++)
    {
        const bool vert = pass == 0;
        for (int y = ay; y < by; y++)
            for (int x = ax; x < bx; x++)
            {
                if ( vert ? x >= N - 1 : y >= N - 1 )
                    continue;
                const TRenderingSector &s1 = rendering_sectors[x][y];
                const TRenderingSector &s2 = vert ? rendering_sectors[x + 1][y] : rendering_sectors[x][y + 1];
                if ( !(s1.dword4 == 1 && s2.dword4 == 1) )
                {
                    sig.push_back(~1ull);
                    continue;
                }
                const float h = rendering_sectors[x + 1][y + 1].dword4 == 1 ? rendering_sectors[x + 1][y + 1].p_cell->averg_height
                                                                          : s2.p_cell->averg_height;
                sig.push_back(DioBatching::Pack((uint32_t)yw->_secTypeArray[ s1.p_cell->type_id ].SurfaceType,
                                                (uint32_t)yw->_secTypeArray[ s2.p_cell->type_id ].SurfaceType));
                sig.push_back(DioBatching::Pack(DioBatching::FBits(s1.p_cell->height), DioBatching::FBits(s2.p_cell->height)));
                sig.push_back(DioBatching::Pack(DioBatching::FBits(h), DioBatching::FBits(s2.p_cell->averg_height)));
            }
    }
}

// Capture and merge one chunk. False = something could not be merged (draw it unbatched).
static bool DioBuildChunk(NC_STACK_ypaworld *yw, DioBatching::Batch *b, int ax, int bx, int ay, int by, int N, baseRender_msg *rndrs)
{
    TF::TForm3D *view = TF::Engine.GetViewPoint();
    if ( !view )
        return false;
    const TRenderingSector &s0 = rendering_sectors[ax][ay];
    b->origin = s0.dword4 ? s0.p_cell->CenterPos : vec3d();
    for (int y = ay; y < by && !s0.dword4; y++) // any covered sector as the origin
        for (int x = ax; x < bx; x++)
            if ( rendering_sectors[x][y].dword4 )
            {
                b->origin = rendering_sectors[x][y].p_cell->CenterPos;
                y = by;
                break;
            }

    std::vector<GFX::TRenderNode> cap;
    cap.reserve(512);
    const mat3x3 savedRot = view->CalcSclRot;
    const vec3d savedPos = view->CalcPos;
    view->CalcSclRot = mat3x3::Ident();
    view->CalcPos = b->origin;
    extern bool g_vrNoEmit;
    const bool savedNoEmit = g_vrNoEmit;
    g_vrNoEmit = true;
    baseRender_msg arg = *rndrs;
    arg.flags = 0;
    GFX::Engine.VRSetCapture(&cap);

    for (int y = ay; y < by; y++)
        for (int x = ax; x < bx; x++)
            if ( rendering_sectors[x][y].dword4 )
                DioRenderLego(yw, &rendering_sectors[x][y], &arg, false);
    const size_t legoEnd = cap.size();
    for (int pass = 0; pass < 2; pass++)
    {
        const bool vert = pass == 0;
        for (int y = ay; y < by; y++)
            for (int x = ax; x < bx; x++)
            {
                if ( vert ? x >= N - 1 : y >= N - 1 )
                    continue;
                TRenderingSector &s1 = rendering_sectors[x][y];
                TRenderingSector &s2 = vert ? rendering_sectors[x + 1][y] : rendering_sectors[x][y + 1];
                if ( !(s1.dword4 == 1 && s2.dword4 == 1) )
                    continue;
                const float h = rendering_sectors[x + 1][y + 1].dword4 == 1 ? rendering_sectors[x + 1][y + 1].p_cell->averg_height
                                                                          : s2.p_cell->averg_height;
                TCellFillerCh &filler = vert ? yw->_cellsVFCache( s2.p_cell->CellId.x - 1, s2.p_cell->CellId.y )
                                             : yw->_cellsHFCache( s2.p_cell->CellId.x, s2.p_cell->CellId.y - 1 );
                yw->PrepareFiller(s1.p_cell, s2.p_cell, s2.p_cell->averg_height, h, vert, &filler);
                filler.Render(&arg);
            }
    }

    GFX::Engine.VRSetCapture(NULL);
    g_vrNoEmit = savedNoEmit;
    view->CalcSclRot = savedRot;
    view->CalcPos = savedPos;

    std::map<DioBatching::MatKey, DioBatching::BMesh *> open;
    for (size_t i = 0; i < cap.size(); i++)
    {
        const GFX::TRenderNode &n = cap[i];
        if ( !n.Mesh )
            return false;
        // Kept as individual draws (original mesh, bounds and per-object distance): animated
        // textures; PBR meshes (V2FarFade shades by the draw's projected bounds, and the shading
        // frame stays the object's own); LUMTRACY (sorted back to front per object).
        if ( (n.Flags & (GFX::RFLAGS_DYNAMIC_TEXTURE | GFX::RFLAGS_LUMTRACY)) || n.coordsID >= 0 || n.Pbr )
        {
            if ( i >= legoEnd ) // filler meshes can be rebuilt elsewhere: never keep a pointer
                return false;
            b->loose.push_back(n);
            continue;
        }
        DioBatching::Merge(b->meshes, open, n);
    }
    const bool vbo = GFX::Engine.VBOEnabled();
    for (DioBatching::BMesh &bm : b->meshes)
    {
        bm.mesh.RecalcBoundBox();
        b->tris += bm.mesh.Indixes.size() / 3;
        GFX::Engine.MeshMakeVBO(&bm.mesh);
        if ( vbo ) // the GPU copy is all the draw needs (the index count stays)
            std::vector<GFX::TVertex>().swap(bm.mesh.Vertexes);
    }
    return true;
}

static void DioQueueBatch(DioBatching::Batch *b, baseRender_msg *rndrs)
{
    TF::TForm3D *view = TF::Engine.GetViewPoint();
    mat4x4 tf = view->CalcSclRot;
    tf *= mat4x4(b->origin - view->CalcPos);
    const float distance = tf.getTranslate().length();
    const bool newsky = System::IniConf::GfxNewSky.Get<bool>();
    const float transDist = System::IniConf::GfxSkyDistance.Get<int>();

    for (DioBatching::BMesh &bm : b->meshes)
    {
        GFX::TMesh &msh = bm.mesh;
        rndrs->adeCount += msh.Indixes.size() / 3;
        GFX::TRenderNode &rend = GFX::Engine.AllocRenderNode();
        rend = GFX::TRenderNode( GFX::TRenderNode::TYPE_MESH );
        rend.Distance = distance;
        rend.Color = msh.Mat.Color;
        rend.Pbr = msh.Mat.Pbr;
        rend.Flags = msh.Mat.Flags | rndrs->flags;
        rend.Tex = msh.Mat.Tex;
        if (newsky && !(rend.Flags & GFX::RFLAGS_IGNORE_FALLOFF))
        {
            if ( distance >= transDist ||
                 tf.Transform(msh.BoundBox.Min).XZ().length() >= transDist ||
                 tf.Transform(msh.BoundBox.Max).XZ().length() >= transDist )
                rend.Flags |= GFX::RFLAGS_FALLOFF;
        }
        rend.Mesh = &msh;
        rend.TForm = tf;
        rend.TimeStamp = rndrs->globTime;
        rend.FrameTime = rndrs->frameTime;
        rend.FogStart = bm.fogStart;
        rend.FogLength = bm.fogLength;
        GFX::GFXEngine::Instance.QueueRenderMesh(&rend);
        DioBatching::g_stDraws++;
    }

    for (const GFX::TRenderNode &ln : b->loose) // animated textures: per mesh, as Render does
    {
        GFX::TMesh &msh = *ln.Mesh;
        rndrs->adeCount += msh.Indixes.size() / 3;
        GFX::TRenderNode &rend = GFX::Engine.AllocRenderNode();
        rend = GFX::TRenderNode( GFX::TRenderNode::TYPE_MESH );
        rend.Distance = distance;
        rend.Color = ln.Color;
        rend.Pbr = ln.Pbr;
        rend.Flags = (ln.Flags & ~GFX::RFLAGS_FALLOFF) | rndrs->flags;
        rend.Tex = ln.Tex;
        rend.coordsID = ln.coordsID;
        if ((msh.Mat.Flags & GFX::RFLAGS_DYNAMIC_TEXTURE) && msh.Mat.TexSource)
        {
            msh.Mat.TexSource->SetTime(rndrs->globTime, rndrs->frameTime);
            const uint32_t frameid = msh.Mat.TexSource->GetCurrentFrameID();
            if (frameid < msh.CoordsCache.size())
            {
                rend.Tex = msh.CoordsCache.at(frameid).Tex;
                rend.coordsID = frameid;
            }
        }
        rend.TForm = tf;
        rend.TForm *= ln.TForm;
        const float ldist = rend.TForm.getTranslate().length(); // as Render: the object's own view distance
        rend.Distance = ldist;
        if (newsky && !(rend.Flags & GFX::RFLAGS_IGNORE_FALLOFF))
        {
            if ( ldist >= transDist ||
                 rend.TForm.Transform(msh.BoundBox.Min).XZ().length() >= transDist ||
                 rend.TForm.Transform(msh.BoundBox.Max).XZ().length() >= transDist )
                rend.Flags |= GFX::RFLAGS_FALLOFF;
        }
        rend.Mesh = &msh;
        rend.TimeStamp = rndrs->globTime;
        rend.FrameTime = rndrs->frameTime;
        rend.FogStart = ln.FogStart;
        rend.FogLength = ln.FogLength;
        GFX::GFXEngine::Instance.QueueRenderMesh(&rend);
        DioBatching::g_stDraws++;
    }
}

// The batched sector pass: lego buildings and fillers by chunk (cached merged meshes),
// units per sector. Expects the beebox pass done (dword4 / dword8 / p_cell for the window).
static void DioRenderBatched(NC_STACK_ypaworld *yw, const VR::DioramaWindow &w, int W, int H, int N, baseRender_msg *rndrs)
{
    using namespace DioBatching;
    const int C = g_mode;
    if ( g_world != yw ) // a new world object: nothing cached belongs to it
    {
        Clear();
        g_world = yw;
    }
    g_frame++;
    g_stChunks = g_stBatched = g_stBuilt = g_stDraws = 0;
    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++)
            g_skipFill[j][i] = g_batched[j][i] = false;

    const auto t0 = std::chrono::steady_clock::now();
    double buildMs = 0.0;
    std::vector<uint64_t> sig;
    sig.reserve(1024);

    const int cx0 = w.x0 / C, cx1 = w.x1 / C, cy0 = w.y0 / C, cy1 = w.y1 / C;
    for (int cy = cy0; cy <= cy1; cy++)
        for (int cx = cx0; cx <= cx1; cx++)
        {
            // the chunk's sectors in window indexes
            const int ax = std::max(cx * C, w.x0) - w.x0, bx = std::min(cx * C + C - 1, w.x1) - w.x0 + 1;
            const int ay = std::max(cy * C, w.y0) - w.y0, by = std::min(cy * C + C - 1, w.y1) - w.y0 + 1;
            if ( ax >= bx || ay >= by )
                continue;
            g_stChunks++;

            // constructions (scaled every frame, and they change the cell type) in the chunk or
            // the ring its fillers touch: per-object path
            bool constructing = false, visible = false, any = false;
            for (int y = ay; y <= std::min(by, N - 1) && !constructing; y++)
                for (int x = ax; x <= std::min(bx, N - 1); x++)
                {
                    const TRenderingSector &s = rendering_sectors[x][y];
                    if ( !s.dword4 )
                        continue;
                    if ( s.dword8 )
                        visible = true;
                    if ( x < bx && y < by )
                        any = true;
                    if ( s.p_cell->PurposeType == cellArea::PT_CONSTRUCTING &&
                         yw->_inBuildProcess.find(s.p_cell->Id) != yw->_inBuildProcess.end() )
                    {
                        constructing = true;
                        break;
                    }
                }
            if ( constructing || !any )
                continue;

            DioChunkSig(yw, ax, bx, ay, by, N, sig);
            std::vector<Batch *> &vars = g_cache[cx + cy * 1024];
            Batch *b = NULL;
            for (Batch *v : vars)
                if ( v->sig == sig )
                {
                    b = v;
                    break;
                }
            if ( !b )
            {
                const double spent = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if ( spent > g_budgetMs && g_budgetMs > 0.0 )
                    continue; // built on a later frame; drawn per object now
                const auto tb = std::chrono::steady_clock::now();
                b = new Batch();
                b->sig = sig;
                const bool ok = DioBuildChunk(yw, b, ax, bx, ay, by, N, rndrs);
                buildMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb).count();
                g_stBuilt++;
                if ( !ok )
                {
                    b->meshes.clear();
                    b->loose.clear(); // kept as a "cannot batch" marker for this signature
                }
                if ( (int)vars.size() >= kVariants ) // least recently used out
                {
                    auto lru = std::min_element(vars.begin(), vars.end(), [](Batch *a, Batch *c) { return a->lastUse < c->lastUse; });
                    delete *lru;
                    vars.erase(lru);
                }
                b->tris = ok ? b->tris : -1;
                vars.push_back(b);
            }
            b->lastUse = g_frame;
            if ( b->tris < 0 )
                continue; // could not be merged: per-object path

            g_stBatched++;
            for (int y = ay; y < by; y++)
                for (int x = ax; x < bx; x++)
                    g_batched[x][y] = g_skipFill[x][y] = true;
            if ( visible )
                DioQueueBatch(b, rndrs);
        }

    // per sector: unbatched lego (+ units, as RenderSector), or units + emitters only
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
        {
            TRenderingSector *sct = &rendering_sectors[x][y];
            if ( !sct->dword4 )
                continue;
            if ( !g_batched[x][y] )
            {
                yw->RenderSector(sct, rndrs);
                continue;
            }
            if ( sct->dword8 )
            {
                // particle emitters of the buildings (smoke etc.): Render with the queue off
                const int ade = rndrs->adeCount;
                GFX::Engine.VRSetDropQueue(true);
                DioRenderLego(yw, sct, rndrs, true);
                GFX::Engine.VRSetDropQueue(false);
                rndrs->adeCount = ade;
            }
            DioRenderUnits(sct, rndrs);
        }

    g_stBuildMs = buildMs;
    g_stLive = 0;
    for (auto &kv : g_cache)
        g_stLive += (int)kv.second.size();
}
#endif

#ifdef UA_VR_ENABLED
// VR Living Diorama: collect the gameplay sectors of the window (a square, not the
// viewer's diamond) through the miniature camera VR::DioramaView set: terrain, buildings,
// fillers, units (others' only where seen), super items. The view frustum (the eyes'
// union) culls; nothing is culled by the full-scale view distance.
void NC_STACK_ypaworld::RenderDiorama(const VR::DioramaWindow &w, baseRender_msg *rndrs)
{
    const int W = w.x1 - w.x0 + 1, H = w.y1 - w.y0 + 1;
    const int N = std::max(W, H);
    if ( W <= 0 || H <= 0 || N > YW_RENDER_SECTORS_MAX )
        return;

    const int savedRS = _drawSectors;
    const Common::Point savedCell = _viewerBact->_cellId;
    const auto savedOflags = _viewerBact->_oflags;
    _drawSectors = N; // RenderFillers' window; IsVisibleMapPos (super items) radius
    _viewerBact->_cellId = Common::Point(w.x0 + W / 2, w.y0 + H / 2);
    _viewerBact->_oflags |= BACT_OFLAG_ALWAYSREND; // the player's own unit / station is on the table too
    // UA_VR_DIO_SEEALL=1 (sim dev aid): every unit is drawn (no fog of war)
    static int seeAll = -1;
    if ( seeAll < 0 )
        seeAll = (getenv("UA_VR_DIO_SEEALL") && atoi(getenv("UA_VR_DIO_SEEALL"))) ? 1 : 0;
    g_vrDioramaMe = seeAll ? -1 : w.me;
    g_vrDioramaSkip = w.carryGid;

    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++)
        {
            rendering_sectors[j][i].dword4 = 0;
            rendering_sectors[j][i].dword8 = 0;
        }

    // sim dev aid: UA_VR_DIO_TEST_DESTROY=call,cx,cy flattens the buildings of sector cx,cy
    // (the normal damage path, as a hit would) at that diorama call, so the miniature can be
    // seen to follow a destroyed building. Inert unless set.
    static int tdCall = -2, tdX = 0, tdY = 0, tdCalls = 0;
    if ( tdCall == -2 )
    {
        tdCall = -1;
        if ( const char *v = getenv("UA_VR_DIO_TEST_DESTROY") )
            if ( sscanf(v, "%d,%d,%d", &tdCall, &tdX, &tdY) != 3 )
                tdCall = -1;
    }
    if ( tdCall >= 0 && tdCalls == tdCall && tdX < 0 ) // -1,-1: the built-up sector nearest the window centre
    {
        double best = 1e9;
        for (int y = w.y0; y <= w.y1; y++)
            for (int x = w.x0; x <= w.x1; x++)
            {
                if ( !IsGamePlaySector(Common::Point(x, y)) )
                    continue;
                cellArea &c = _cells(x, y);
                const int n = c.SectorType == 1 ? 1 : 3;
                int built = 0;
                bool weak = true;
                for (int zz = 0; zz < n; zz++)
                    for (int xx = 0; xx < n; xx++)
                    {
                        if ( c.buildings_health.At(xx, zz) > 0 )
                            built++;
                        if ( _legoArray[ GetLegoBld(&c, xx, zz) ].Shield >= 100 )
                            weak = false;
                    }
                if ( c.PurposeType != cellArea::PT_NONE || !weak || built < 2 )
                    continue;
                const double d = hypot(x - (w.x0 + w.x1) * 0.5, y - (w.y0 + w.y1) * 0.5) - built * 0.01;
                if ( d < best )
                {
                    best = d;
                    tdX = x;
                    tdY = y;
                }
            }
    }
    if ( tdCall >= 0 && tdCalls++ == tdCall && IsGamePlaySector(Common::Point(tdX, tdY)) )
    {
        cellArea &tc = _cells(tdX, tdY);
        for (int dz = -1; dz <= 1; dz++)
            for (int dx = -1; dx <= 1; dx++)
            {
                yw_arg129 a;
                a.field_0 = 0;
                a.pos = tc.CenterPos + vec3d(dx * 300.0, 0.0, dz * 300.0);
                a.field_10 = 10000000;
                a.OwnerID = tc.owner;
                a.unit = NULL;
                ypaworld_func129(&a);
            }
        fprintf(stderr, "UAVR diorama: test destroy sector %d,%d at call %d (owner %d, type %d)\n", tdX, tdY, tdCall, tc.owner, tc.type_id);
    }

    const bool batched = DioBatching::Mode() > 0; // VR: static sector batching
    const uint32_t queued0 = GFX::Engine.VRQueuedCount();
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
        {
            const Common::Point c(w.x0 + x, w.y0 + y);
            if ( !IsGamePlaySector(c) )
                continue;
            TRenderingSector *sct = &rendering_sectors[x][y];
            RenderAdditionalBeeBox(c, sct, rndrs);
            if ( sct->dword4 && !batched )
                RenderSector(sct, rndrs);
        }
    if ( batched )
        DioRenderBatched(this, w, W, H, N, rndrs);

    g_vrDioWin[0] = w.x0; g_vrDioWin[1] = w.y0; g_vrDioWin[2] = w.x1; g_vrDioWin[3] = w.y1;
    g_vrDioWinOn = true; // super-item waves: the square window, not the diamond
    RenderSuperItems(rndrs);
    g_vrDioWinOn = false;
    if ( batched )
        DioRenderFillers(this, N, rndrs); // minus the fillers the chunk batches drew
    else
        RenderFillers(rndrs);

    // the hovered unit again, additive: a glow over the real model
    if ( w.hoverGid && w.hoverGid != w.carryGid )
    {
        NC_STACK_ypabact *b = VRFindBact(this, w.hoverGid);
        if ( b && b->_status != BACT_STATUS_DEAD )
        {
            extern bool g_vrNoEmit;
            const uint32_t fl = rndrs->flags;
            rndrs->flags |= GFX::RFLAGS_LUMTRACY;
            g_vrNoEmit = true; // meshes only, the emitters already ran this frame
            b->Render(rndrs);
            g_vrNoEmit = false;
            rndrs->flags = fl;
        }
    }
    // the carried unit at the hand (its own place is skipped above), a little bigger
    if ( w.carryGid )
    {
        NC_STACK_ypabact *b = VRFindBact(this, w.carryGid);
        if ( b && b->_status != BACT_STATUS_DEAD )
        {
            const vec3d pos = b->_tForm.Pos;
            const mat3x3 rot = b->_tForm.SclRot;
            static uint32_t loggedGid = 0;
            if ( loggedGid != w.carryGid && getenv("UA_VR_CMD_LOG") )
            {
                loggedGid = w.carryGid;
                fprintf(stderr, "UAVR diorama: unit %u in the hand: drawn at %.0f,%.0f,%.0f (its place %.0f,%.0f,%.0f), x%.1f\n", w.carryGid,
                        w.carryPos[0], w.carryPos[1], w.carryPos[2], pos.x, pos.y, pos.z, w.carryScale);
            }
            b->_tForm.Pos = vec3d(w.carryPos[0], w.carryPos[1], w.carryPos[2]);
            b->_tForm.SclRot = rot * mat3x3::Scale(vec3d(w.carryScale, w.carryScale, w.carryScale));
            extern bool g_vrNoEmit;
            const uint32_t fl = rndrs->flags;
            rndrs->flags |= GFX::RFLAGS_VR_NOCLIP;
            // no particles at the hand transform (they would stay in the world);
            // the carried unit's emitters pause while it is in the hand
            g_vrNoEmit = true;
            b->Render(rndrs);
            g_vrNoEmit = false;
            rndrs->flags = fl;
            b->_tForm.Pos = pos;
            b->_tForm.SclRot = rot;
        }
    }

    // the draws this frame against the window's sectors (the table sizes the window)
    VR::DioramaReportDraws((int)(GFX::Engine.VRQueuedCount() - queued0), W * H);

    // UA_VR_CMD_LOG: what the miniature shows, every 100 frames (sim evidence)
    static int logEvery = -1, calls = 0;
    if ( logEvery < 0 )
        logEvery = (getenv("UA_VR_CMD_LOG") && strcmp(getenv("UA_VR_CMD_LOG"), "0")) ? 100 : 0;
    if ( logEvery && (calls++ % logEvery) == 0 )
    {
        int vis = 0, tot = 0, own = 0, other = 0, hidden = 0, fx = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                const TRenderingSector &sct = rendering_sectors[x][y];
                if ( !sct.dword4 )
                    continue;
                tot++;
                if ( sct.dword8 )
                    vis++;
                for ( NC_STACK_ypabact *b : sct.p_cell->unitsList )
                {
                    if ( b->_bact_type == BACT_TYPES_MISSLE )
                    {
                        if ( !fx )
                            fprintf(stderr, "UAVR diorama: missile (owner %d) in sector %d,%d\n", b->_owner, sct.p_cell->CellId.x, sct.p_cell->CellId.y);
                        fx++;
                        continue;
                    }
                    if ( b->_owner == w.me ) own++;
                    else if ( b->_pSector && b->_pSector->IsCanSee(w.me) && !b->IsHiddenFor(w.me) ) other++;
                    else hidden++;
                }
            }
        int byOwner[8] = {0};
        for ( NC_STACK_ypabact *r : _unitsList )
        {
            if ( calls == 1 )
                fprintf(stderr, "UAVR diorama: commander %u owner %d type %d in sector %d,%d (%d kids)\n", r->_gid, r->_owner, r->_bact_type, r->_cellId.x, r->_cellId.y, (int)r->_kidList.size());
            byOwner[r->_owner & 7]++;
            for ( NC_STACK_ypabact *c : r->_kidList )
            {
                byOwner[c->_owner & 7]++;
                byOwner[c->_owner & 7] += (int)c->_kidList.size();
            }
        }
        fprintf(stderr, "UAVR diorama: world units by owner %d %d %d %d %d %d %d %d\n", byOwner[0], byOwner[1], byOwner[2], byOwner[3], byOwner[4], byOwner[5], byOwner[6], byOwner[7]);
        fprintf(stderr, "UAVR diorama: call %d, sectors in view %d/%d, units own %d other %d (hidden %d), missiles %d, polys %d\n",
                calls - 1, vis, tot, own, other, hidden, fx, rndrs->adeCount);
        if ( batched )
            fprintf(stderr, "UAVR diorama batch: chunks %d batched %d (side %d), batch draws %d, built %d this frame (%.2f ms), cached %d\n",
                    DioBatching::g_stChunks, DioBatching::g_stBatched, DioBatching::g_mode, DioBatching::g_stDraws,
                    DioBatching::g_stBuilt, DioBatching::g_stBuildMs, DioBatching::g_stLive);
    }

    g_vrDioramaMe = -1;
    g_vrDioramaSkip = 0;
    _viewerBact->_oflags = savedOflags;
    _viewerBact->_cellId = savedCell;
    _drawSectors = savedRS;
}
#endif

void NC_STACK_ypaworld::RenderGame(base_64arg *bs64, int a2)
{
    if ( !_viewerBact )
        return;

    Perf::Scope perfRnd(Perf::RND);

#if UA_RSCALE_ROW
    // render scale: the whole world pass into a smaller target (nothing at 100 %, the default), scaled up into the
    // frame after EndScene below, before the HUD and the 2D layer
    GFX::Engine.WorldPassBegin();
#endif

    TF::TForm3D *v5 = TF::Engine.GetViewPoint();

    ReforgeFx::StageFrame(this, bs64->TimeStamp); // UA_FX_STAGE tooling, inert unless set
    ReforgeTrails::StageFrame(this, bs64->TimeStamp); // UA_TRAILS_STAGE tooling, inert unless set

    const Common::Point perfSavedCell = _viewerBact->_cellId;
    vec3d perfEye;
    mat3x3 perfRot;
    if ( v5 && PerfCamPose(this, &perfEye, &perfRot) )
    {
        v5->Pos = perfEye;
        v5->SclRot = perfRot;
        GFX::Engine.matrixAspectCorrection(v5->SclRot, false);
        Common::Point c = World::PositionToSectorID(perfEye);
        c.x = std::max(0, std::min(_mapSize.x - 1, c.x));
        c.y = std::max(0, std::min(_mapSize.y - 1, c.y));
        _viewerBact->_cellId = c;
    }

#ifdef UA_VR_ENABLED
    // VR: late head pose; the view TForm becomes the centre-eye camera
    // (vehicle camera * head) for the single scene collection below.
    const bool vrWorld = v5 && VR::Active();
    if ( vrWorld )
        VR::BeginWorldView(v5);
    // VR: the Command Deck table shows the world in miniature instead (the view
    // becomes the miniature's camera; the sector window is collected below).
    VR::DioramaWindow dio;
    const bool vrDiorama = vrWorld && VR::DioramaView(v5, &dio);
#endif

    if ( v5 )
        v5->CalcGlobal();

    baseRender_msg rndrs;

    rndrs.flags = 0;
    rndrs.frameTime = bs64->DTime;
    rndrs.globTime = bs64->TimeStamp;
    rndrs.adeCount = 0;

    rndrs.minZ = 1.0;

    if ( _drawSectors == 5 )
        rndrs.maxZ = 1500.0;
    else if ( _drawSectors <= YW_RENDER_SECTORS_FAR )
        rndrs.maxZ = 3500.0;
    else // extended far view: scale the stock 9-sector cull distance with the window radius
        rndrs.maxZ = 3500.0 * ( ((_drawSectors - 1) / 2) / ((YW_RENDER_SECTORS_FAR - 1) / 2.0) );

    // The stock GL far plane (8192) must cover the extended cull distance,
    // or the outer terrain ring gets clipped before it can fade out.
    if ( rndrs.maxZ * 1.25 > GFX::Engine.GetProjectionFar() )
        GFX::Engine.setFrustumClip( GFX::Engine.GetProjectionNear(), rndrs.maxZ * 1.25 );

#ifdef UA_VR_ENABLED
    if ( vrDiorama )
    {
        // View space is the room (UA units): everything on the table is within metres.
        rndrs.maxZ = 2000.0;
        RenderDiorama(dio, &rndrs);
    }
    else
    {
#endif
    int v6 = _drawSectors - 1;

    // Clear the whole window RenderFillers may read (one sector beyond the
    // diamond) so no stale visibility flags survive a view-distance change.
    for (int j = 0; j <= _drawSectors; j++)
    {
        for (int i = 0; i <= _drawSectors; i++)
        {
            rendering_sectors[j][i].dword4 = 0;
            rendering_sectors[j][i].dword8 = 0;
        }
    }

    int v29 = v6 / 2;
    for (int i = 0; i <= v29; i++)
    {
        int v28 = v29 - i;

        for (int j = -i; j <= i; j++)
        {
            TRenderingSector *sct = &rendering_sectors[v29 + j][v29 - v28];

            RenderAdditionalBeeBox( _viewerBact->_cellId + Common::Point(j, -v28), 
                                    sct, &rndrs);

            if ( sct->dword4 )
                RenderSector(sct, &rndrs);

        }

        if ( -v28 != v28 )
        {
            for (int j = -i; j <= i; j++)
            {
                TRenderingSector *sct = &rendering_sectors[v29 + j][v29 + v28];

                RenderAdditionalBeeBox( _viewerBact->_cellId + Common::Point(j, v28), 
                                        sct, &rndrs);

                if ( sct->dword4 )
                    RenderSector(sct, &rndrs);
            }
        }
    }

    
    RenderSuperItems(&rndrs);

    RenderFillers(&rndrs);
#ifdef UA_VR_ENABLED
    }
#endif

    bs64->field_C = rndrs.adeCount;

    _polysCount = rndrs.adeCount;
    _polysDraw = 7777;
    Perf::AddPolys(rndrs.adeCount);


    area_arg_65 rrg;
    rrg.timeStamp = bs64->TimeStamp;
    rrg.frameTime = bs64->DTime;
    rrg.minZ = 1.0;
    rrg.maxZ = rndrs.maxZ;
    rrg.ViewTForm = TF::Engine.GetViewPoint();
    rrg.OwnerTForm = NULL;
    rrg.flags = 0;


#ifdef UA_VR_ENABLED
    if ( vrDiorama )
        World::ParticleViewScale = (float)dio.k; // billboards are sized in view space
#endif
    ParticleSystem().UpdateRender(&rrg, bs64->DTime);
#ifdef UA_VR_ENABLED
    World::ParticleViewScale = 1.0f;
#endif

    ReforgeMarks::Render(this, &rrg); // gfx MARKS: scorch/crater/track decals + smoulder smoke (inert at level 0)
#ifdef UA_VR_ENABLED
    // Trails are world-sized ribbons (not scaled like the particles): on the war-table miniature a fight filled the
    // view with them (level 1 table: 6 fps, ~130 ms eye GPU). None on the miniature.
    if ( ReforgeTrails::Level() && !vrDiorama )
#else
    if ( ReforgeTrails::Level() ) // gfx TRAILS (0 = original: nothing queued)
#endif
        ReforgeTrails::Render(&rrg, bs64->DTime);

    GFX::Engine.BeginScene();
    
#ifdef UA_VR_ENABLED
    if ( _skyRender && !vrDiorama ) // the miniature stands in the room: no sky
#else
    if ( _skyRender )
#endif
        yw_renderSky(&rndrs);

#ifdef UA_VR_ENABLED
    if ( !vrDiorama ) // no sun shadows on the war-table miniature (room-scale view, shadow cascades are world-scale)
#endif
    GFX::Engine.ShadowWorldScene(); // reforge shadows: no-op at level 0
#ifdef UA_VR_ENABLED
    if ( vrWorld )
        VR::RasterizeEyes(); // the queued lists, once per eye
    else
#endif
    GFX::Engine.Rasterize();

    // Reforge ATMOSPHERE level 3: weather particles over the finished world frame (no-op unless built)
    GFX::Engine.AtmosDrawWeather(bs64->DTime / 1000.0f);

    GFX::Engine.EndScene();
#if UA_RSCALE_ROW
    GFX::Engine.WorldPassEnd(); // the world scaled up into the frame (render scale below 100 % only)
#endif

#ifdef UA_VR_ENABLED
    if ( vrWorld )
        VR::EndWorldView(v5); // back to the vehicle camera for the HUD
#endif

    _viewerBact->_cellId = perfSavedCell;

    if ( a2 )
    {
        uint32_t tpm = profiler_begin();
        sb_0x4d7c08__sub0(this);
        _profileVals[PFID_NEWGUITIME] = profiler_end(tpm);
    }
}


void NC_STACK_ypaworld::ResetAccumMap()
{
    for( int y = 0; y < _mapSize.y; y++ )
    {
        for( int x = 0; x < _mapSize.x; x++ )
        {
            EnergyAccum &accum = _energyAccumMap(x, y);
            accum.Energy = 0;
            accum.Owner = _cells(x, y).owner;
        }
    }

    _nextPSForUpdate = 0;
}

void NC_STACK_ypaworld::SetupPowerStationInfo(cellArea *cell, int power)
{
    if (!cell) return;
    
    TPowerStationInfo &ps = _powerStations[cell->Id];

    ps.CellId = cell->CellId;
    ps.Power = power;
    ps.EffectivePower = power;
    ps.pCell = cell;
    
    cell->PurposeType = cellArea::PT_POWERSTATION;
    cell->PurposeIndex = 0;
    
    ResetAccumMap();
}


void NC_STACK_ypaworld::sb_0x456384(const Common::Point &cellId, int ownerid2, int blg_id, int a7)
{
    uamessage_bldVhcl bvMsg;

    cellArea &cell = _cells(cellId);
    World::TBuildingProto *bld = &_buildProtos[ blg_id ];
    TSectorDesc *sectp = &_secTypeArray[ bld->SecType ];

    int v43 = 1;

    NC_STACK_yparobo *robo = NULL;

    if ( cell.IsGamePlaySector() )
    {
        _lvlBuildingsMap(cellId) = blg_id;
        _lvlTypeMap(cellId) = bld->SecType;

        cell.type_id = bld->SecType;
        cell.energy_power = 0;
        cell.PurposeType = cellArea::PT_BUILDINGS;
        cell.SectorType = sectp->SectorType;
        cell.PurposeIndex = blg_id;

        int v49;

        if ( sectp->SectorType == 1 )
        {
            cell.buildings_health.fill(0);
            
            v49 = 1;
        }
        else
        {
            v49 = 3;
        }

        for (int yy = 0; yy < v49; yy++)
        {
            for (int xx = 0; xx < v49; xx++)
                cell.buildings_health.At(xx, yy) = sectp->SubSectors.At(xx, yy)->StartHealth;
        }

        if ( bld->ModelID == 1 )
            SetupPowerStationInfo(&cell, bld->Power);

        CellSetOwner(&cell, ownerid2);

        for( NC_STACK_ypabact * &unit: _unitsList )
        {
            if (unit->_bact_type == BACT_TYPES_ROBO && unit->_owner == ownerid2)
            {
                robo = dynamic_cast<NC_STACK_yparobo *>(unit);
                break;
            }
        }

        // building guns are made only where that station is simulated (versus: by its player; shared: the host)
        if ( _isNetGame && !NetSimulatesRobo(robo) )
            v43 = 0;

        if ( !a7 )
        {
            if ( robo && robo->_status != BACT_STATUS_DEAD && v43 )
            {
                NC_STACK_ypagun *commander = NULL;

                int v39 = robo->getROBO_commCount();

                v39++;

                robo->setROBO_commCount(v39);

                for ( size_t i = 0; i < bld->Guns.size(); i++)
                {
                    World::TBuildingProto::TGun &GunProto = bld->Guns[i];
                    
                    if ( !GunProto.VhclID )
                        break;

                    ypaworld_arg146 v33;
                    v33.vehicle_id = GunProto.VhclID;
                    v33.pos = GunProto.Pos + World::SectorIDToCenterPos3( cellId );

                    NC_STACK_ypabact *gun_obj = ypaworld_func146(&v33);
                    NC_STACK_ypagun *gunn = dynamic_cast<NC_STACK_ypagun *>(gun_obj);

                    if ( gun_obj )
                    {
                        gun_obj->_owner = ownerid2;

                        if (gunn)
                            gunn->ypagun_func128(GunProto.Dir, false);

                        setState_msg v34;
                        v34.newStatus = BACT_STATUS_CREATE;
                        v34.unsetFlags = 0;
                        v34.setFlags = 0;

                        gunn->SetStateInternal(&v34);

                        gun_obj->_scale_time = 500;
                        gun_obj->_scale = vec3d(1.0, 1.0, 1.0);

                        gun_obj->_host_station = robo;
                        gun_obj->_commandID = v39;

                        if ( _isNetGame && i < 8 )
                        {
                            gun_obj->_gid |= ownerid2 << 24;

                            bvMsg.vhcl[i].id = gun_obj->_gid;
                            bvMsg.vhcl[i].base = GunProto.Dir;
                            bvMsg.vhcl[i].pos = gun_obj->_position;
                            bvMsg.vhcl[i].protoID = GunProto.VhclID;
                        }

                        if ( commander )
                        {
                            commander->AddSubject(gunn);
                        }
                        else
                        {
                            commander = gunn;

                            robo->AddSubject(gunn);
                        }
                    }
                }

                if ( _isNetGame )
                {
                    bvMsg.msgID = UAMSG_BUILDINGVHCL;
                    bvMsg.tstamp = _timeStamp;
                    bvMsg.owner = ownerid2;
                    if ( NetIsShared() )
                        bvMsg.msgCnt = robo->_gid;   // shared station: the guns' station (src/net_shared.h)

                    NetBroadcastMessage(&bvMsg, sizeof(bvMsg), true);
                }
            }
        }
    }
}


void NC_STACK_ypaworld::DestroyAllGunsInSector(cellArea *cell)
{
    /*
     * Destroy all GUN units in sector     
     */
    
    // Safe iterator, because it will call ModifyEnergy->Die for units
    for ( NC_STACK_ypabact* itUnit : cell->unitsList.safe_iter() )
    {
        int v5 = 0;

        if ( NetVersus() )   // (a shared mission's host destroys them as solo play does; its guests copy the result)
        {
            // In netgame only destroy own units
            if ( itUnit->_owner == _userUnit->_owner )
            {
                if ( itUnit->_status != BACT_STATUS_DEAD && itUnit->_status != BACT_STATUS_BEAM && itUnit->_status != BACT_STATUS_CREATE )
                {
                    if ( itUnit->_bact_type == BACT_TYPES_GUN )
                    {
                        NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>( itUnit );

                        if (!gun->IsRoboGun())
                            v5 = 1;
                    }
                }
            }
        }
        else
        {
            if ( itUnit->_status != BACT_STATUS_DEAD && itUnit->_status != BACT_STATUS_BEAM && itUnit->_status != BACT_STATUS_CREATE )
            {
                if ( itUnit->_bact_type == BACT_TYPES_GUN )
                {
                    NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>( itUnit );

                    if (!gun->IsRoboGun())
                        v5 = 1;
                }
            }
        }

        if ( v5 )
        {
            bact_arg84 v8;
            v8.energy = -22000000;
            v8.unit = NULL;

            itUnit->ModifyEnergy(&v8);
        }
    }
}

bool NC_STACK_ypaworld::BuildingConstructBegin(cellArea *cell, uint8_t buildID, int owner, int cTime)
{
    if (!cell)
        return false;
    
    if (cell->IsBorder())
        return false;
    
    auto it = _inBuildProcess.find(cell->Id);
    if (it != _inBuildProcess.end())
        return false;
    
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_BUILD_SLOW=<factor> in a network game: every construction takes that many times as long (a saved
    // game can be taken while one is under way)
    if ( _isNetGame )
        if ( const char *slow = getenv("UA_TEST_BUILD_SLOW") )
            cTime *= std::max(1, atoi(slow));
#endif
    TConstructInfo &bldProc = _inBuildProcess[cell->Id];
    bldProc.CellID = cell->CellId;
    bldProc.Time = 0;
    bldProc.EndTime = cTime;
    bldProc.BuildID = buildID;
    bldProc.Owner = owner;
    
    cell->PurposeType = cellArea::PT_CONSTRUCTING;
    
    for (NC_STACK_ypabact * &unit : _unitsList)
    {
        if ( unit->_bact_type == BACT_TYPES_ROBO && owner == unit->_owner )
        {
            SFXEngine::SFXe.startSound(&unit->_soundcarrier, 11);
            break;
        }
    }
    
    return true;
}

int ypaworld_func137__sub0__sub0(UAskeleton::Data *skl, int id, const vec3d &v, float r, vec3d &out)
{
    UAskeleton::Polygon &pg = skl->polygons[id];
    vec3d tmp(0.0, 0.0, 0.0);

    for (int i = 0; i < pg.num_vertices; i++)
    {
        int16_t idd = pg.v[i];
        tmp += static_cast<vec3d> (skl->POO[ idd ]);
    }

    vec3d tmp2 = tmp / pg.num_vertices - v;

    float v26 = tmp2.length();

    if ( v26 <= r )
        return 0;

    out = tmp2 * (r / v26) + v;

    return 1;
}

void NC_STACK_ypaworld::ypaworld_func137__sub0(ypaworld_arg137 *arg, const TSectorCollision &a2)
{
    for (size_t i = 0; i < a2.sklt->GetSkelet()->polygons.size(); i++)
    {
        const UAskeleton::Polygon &tria = a2.sklt->GetSkelet()->polygons[i];

        vec3d t0 = tria.Normal();

        float v9 = t0.dot( arg->pos2 );

        if ( v9 > 0.0 )
        {
            float v26 = -( t0.dot( arg->pos ) + tria.D) / ( t0.dot( t0 ) * arg->radius);

            if ( v26 > 0.0 && v26 <= 1.0 )
            {
                vec3d tx = arg->pos + t0 * (arg->radius * v26);

                int v27 = 0;

                vec3d v18;

                if ( ypaworld_func137__sub0__sub0(a2.sklt->GetSkelet(), i, tx, arg->radius, v18) )
                {
                    if ( sub_44D36C(v18, i, a2.sklt) )
                        v27 = 1;
                }
                else
                    v27 = 1;

                if ( v27 )
                {
                    if ( arg->coll_count < arg->coll_max )
                    {
                        int pos = arg->coll_count;

                        arg->collisions[pos].pos1 = a2.pos + tx;
                        arg->collisions[pos].pos2 = tria.Normal();

                        arg->coll_count++;
                    }
                }
            }
        }
    }
}

NC_STACK_ypabact * NC_STACK_ypaworld::FindBactByCmdOwn(uint32_t commandID, char owner)
{
    for ( NC_STACK_ypabact * &robo : _unitsList )
    {
        if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == owner)
        {
            if ( robo->_commandID == commandID )
            {
                if ( robo->_status == BACT_STATUS_DEAD )
                    return NULL;
                else
                    return robo;
            }
            else
            {
                for ( NC_STACK_ypabact * &unit : robo->_kidList )
                {
                    if ( unit->_commandID == commandID )
                    {
                        if ( unit->_status == BACT_STATUS_DEAD )
                            return NULL;
                        else
                            return unit;
                    }
                }
            }
        }
    }

    return NULL;
}


void NC_STACK_ypaworld::BuildingConstructUpdate(int dtime)
{
    KillCredit::Frame(this);   // a shared session's host: its end time and roster (kill_credit_hooks.h; nothing elsewhere)
    for(auto it  = _inBuildProcess.begin(); it != _inBuildProcess.end(); )
    {
        TConstructInfo &bldProc = it->second;
        bldProc.Time += dtime;

        // a shared station's guest: the building stands when the host says so (yw_net.cpp, its build message), not on
        // this machine's own clock (a hit on the finished building would be dropped while it still shows as building)
        if ( bldProc.Time >= bldProc.EndTime && !NetIsSharedGuest() )
        {
            const TConstructInfo done = bldProc;
            it = _inBuildProcess.erase(it);
            BuildingConstructFinish(done.CellID, done.Owner, done.BuildID);
        }
        else
            ++it;
    }
}

void NC_STACK_ypaworld::BuildingConstructFinishNet(const Common::Point &cellId, int owner, uint8_t buildID)
{
    for (auto it = _inBuildProcess.begin(); it != _inBuildProcess.end(); ++it)
        if ( it->second.CellID == cellId )
        {
            _inBuildProcess.erase(it);
            break;
        }
    BuildingConstructFinish(cellId, owner, buildID);
}

void NC_STACK_ypaworld::BuildingConstructFinish(const Common::Point &cellId, int owner, uint8_t buildID)
{
    {
        {
            cellArea &rCell = _cells( cellId );
            rCell.PurposeType = cellArea::PT_NONE;
            rCell.PurposeIndex = 0;

            sb_0x456384(cellId, owner, buildID, 0);
            yw_NetSharedBuilt(this, cellId, owner, buildID);   // shared host: tell the guests (src/net_shared.h)
#ifdef UA_TEST_HOOKS
            if ( _isNetGame )
            {
                printf("[SAVE-TEST] building %d finished at %d,%d (owner %d) at mission time %d ms\n", (int)buildID, cellId.x, cellId.y, owner,
                       (int)_timeStamp);
                fflush(stdout);
            }
#endif

            if ( owner == _userRobo->_owner )
            {
                if ( _buildProtos[ buildID ].ModelID )
                {
                    yw_arg159 arg159;

                    arg159.unit = _userRobo;
                    arg159.Priority = 65;

                    switch( _buildProtos[ buildID ].ModelID )
                    { 
                        case 1:
                        arg159.MsgID = 36;
                        break;
                        
                        case 2:
                        arg159.MsgID = 38;
                        break;
                    
                        case 3:
                        arg159.MsgID = 37;
                        break;
                        
                        default:
                        arg159.MsgID = 0;
                        break;
                    }

                    ypaworld_func159(&arg159);
                }
            }
        }
    }
}

bool NC_STACK_ypaworld::IsAnyBuildingProcess(int owner) const
{
    for(const auto &it : _inBuildProcess)
    {
        if (it.second.Owner == owner)
            return true;
    }
    return false;
}

void NC_STACK_ypaworld::ypaworld_func64__sub6__sub0()
{
    for(int i = 0; i < 8; i++)
        _countUnitsPerOwner[i] = 0;

    for ( NC_STACK_ypabact * &robo : _unitsList )
    {
        if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_status != BACT_STATUS_DEAD && robo->_status != BACT_STATUS_BEAM )
        {
            for( NC_STACK_ypabact * &comnd : robo->_kidList )
            {
                if ( comnd->_status != BACT_STATUS_DEAD && comnd->_status != BACT_STATUS_BEAM )
                {
                    bool a4 = false;

                    if ( comnd->_bact_type == BACT_TYPES_GUN )
                    {
                        NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>( comnd );
                        a4 = gun->IsRoboGun();
                    }

                    if ( !a4 )
                    {
                        _countUnitsPerOwner[ comnd->_owner ]++;

                        for( NC_STACK_ypabact * &unit : comnd->_kidList )
                        {
                            if ( unit->_status != BACT_STATUS_DEAD && unit->_status != BACT_STATUS_BEAM )
                                _countUnitsPerOwner[ unit->_owner ]++;
                        }
                    }
                }
            }
        }
    }
}


void ypaworld_func64__sub6(NC_STACK_ypaworld *yw)
{
    int v13[8];

    for (int i = 0; i < 8; i++)
        v13[i] = 0;

    for (const auto &ps : yw->_powerStations)
    {
        if (ps.second.pCell)
            v13[ ps.second.pCell->owner ] += ps.second.EffectivePower;
    }

    yw->ypaworld_func64__sub6__sub0();

    for (int i = 0; i < 8; i++)
    {
        v13[i] /= 2;

        if ( v13[i] <= 0 )
        {
            yw->_reloadRatioPositive[i] = 0;
            yw->_reloadRatioClamped[i] = 0;
        }
        else
        {
            int v15 = yw->_countSectorsPerOwner[i];

            if ( v15 < 0 )
                v15 = 0;

            yw->_reloadRatioClamped[i] = (float)v15 / (float)v13[i];
            yw->_reloadRatioPositive[i] = (float)v15 / (float)v13[i];

            if ( yw->NetVersus() )
            {
                if ( yw->_levelUnitLimitType == 1 )
                {
                    int v16 = yw->_countUnitsPerOwner[yw->_userRobo->_owner] - yw->_levelUnitLimit;

                    if ( v16 > 0 )
                    {
                        int v10 = (float)yw->_levelUnitLimitArg * 0.01 * (float)v16;

                        yw->_reloadRatioClamped[i] -= v10;
                        yw->_reloadRatioPositive[i] -= v10;
                    }
                }
            }

            if ( yw->_reloadRatioClamped[i] > 1.0 )
                yw->_reloadRatioClamped[i] = 1.0;
            else if ( yw->_reloadRatioClamped[i] < 0.0 )
                yw->_reloadRatioClamped[i] = 0;

            if ( yw->_reloadRatioPositive[i] < 0.0 )
                yw->_reloadRatioPositive[i] = 0;
        }
    }
}


// UA_AI_STATS — periodic per-faction world-state telemetry on stderr,
// consumed by an A/B test script. LOGGING ONLY, zero gameplay
// effect: reads the same counters the engine already maintains every tick
// (_countSectorsPerOwner incremental, _countUnitsPerOwner recomputed by
// ypaworld_func64__sub6__sub0 just before this is called) plus a read-only
// walk of the unit tree for energy sums. UA_AI_STATS=1 emits every 5000 ms;
// UA_AI_STATS=<ms> (>= 500) overrides the interval. Unset = fully inert.
void ypaworld_EmitAiStats(NC_STACK_ypaworld *yw, uint32_t timeStamp)
{
    static int intervalMs = -2;                 // -2 = env not parsed yet, -1 = disabled
    if ( intervalMs == -2 )
    {
        const char *e = getenv("UA_AI_STATS");
        if ( !e || !e[0] || !strcmp(e, "0") )
            intervalMs = -1;
        else
        {
            int v = atoi(e);
            intervalMs = (v >= 500) ? v : 5000;
        }
    }
    if ( intervalMs < 0 )
        return;

    static uint32_t lastEmit = 0;
    if ( timeStamp < lastEmit )                 // new run / timer reset
        lastEmit = 0;
    if ( lastEmit && timeStamp - lastEmit < (uint32_t)intervalMs )
        return;
    lastEmit = timeStamp;

    int uenergy[8] = {0};
    int squads[8]  = {0};
    int renergy[8] = {0};
    int rmax[8]    = {0};

    for ( NC_STACK_ypabact * &robo : yw->_unitsList )
    {
        if ( robo->_bact_type != BACT_TYPES_ROBO
          || robo->_status == BACT_STATUS_DEAD || robo->_status == BACT_STATUS_BEAM )
            continue;

        int ro = robo->_owner & 7;
        renergy[ro] += robo->_energy;
        rmax[ro]    += robo->_energy_max;

        for ( NC_STACK_ypabact * &comnd : robo->_kidList )
        {
            if ( comnd->_status == BACT_STATUS_DEAD || comnd->_status == BACT_STATUS_BEAM )
                continue;

            bool roboGun = false;
            if ( comnd->_bact_type == BACT_TYPES_GUN )
            {
                NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>( comnd );
                roboGun = gun && gun->IsRoboGun();
            }
            if ( roboGun )
                continue;

            squads[comnd->_owner & 7]++;
            uenergy[comnd->_owner & 7] += comnd->_energy;

            for ( NC_STACK_ypabact * &unit : comnd->_kidList )
            {
                if ( unit->_status != BACT_STATUS_DEAD && unit->_status != BACT_STATUS_BEAM )
                    uenergy[unit->_owner & 7] += unit->_energy;
            }
        }
    }

    for ( int i = 0; i < 8; i++ )
    {
        if ( !yw->_countSectorsPerOwner[i] && !yw->_countUnitsPerOwner[i]
          && !renergy[i] && !uenergy[i] )
            continue;

        fprintf(stderr,
                "[UA_STATS] t=%u own=%d sectors=%u units=%d squads=%d uenergy=%d robo=%d rmax=%d\n",
                timeStamp, i,
                yw->_countSectorsPerOwner[i], yw->_countUnitsPerOwner[i],
                squads[i], uenergy[i], renergy[i], rmax[i]);
    }
    fflush(stderr);
}



#ifdef UA_TEST_HOOKS
// TEST ONLY (UA_TEST_HOOKS builds, never shipped): UA_SPEED_PROBE=1 logs, once per second of REAL
// time (the frames' measured times, 1/1024 s; with UA_SIM_FPS the simulated ones), how far the
// game got: game ticks, frames, the summed path length of every living unit (unit travel per
// real second), live missiles, the host stations' energy and the units per owner.
extern uint32_t g_testFrameMeasured;
void ypaworld_SpeedProbe(NC_STACK_ypaworld *yw)
{
    static int on = -1;
    if ( on < 0 ) { const char *e = getenv("UA_SPEED_PROBE"); on = (e && e[0] == '1') ? 1 : 0; }
    if ( !on )
        return;
    static int level = -1;
    static uint64_t meas = 0, frames = 0, nextSec = 1;
    static uint32_t gt0 = 0;
    static double dist = 0.0;
    static std::unordered_map<const void *, vec3d> last;
    if ( level != yw->_levelInfo.LevelID || yw->_timeStamp < gt0 )
    {
        level = yw->_levelInfo.LevelID; meas = 0; frames = 0; nextSec = 1; gt0 = yw->_timeStamp; dist = 0.0;
        last.clear();
        return;
    }
    meas += g_testFrameMeasured;
    frames++;
    int missiles = 0, alive = 0;
    std::unordered_map<const void *, vec3d> now;
    auto visit = [&](NC_STACK_ypabact *u) {
        if ( u->_status == BACT_STATUS_DEAD || u->_status == BACT_STATUS_BEAM )
            return;
        alive++;
        missiles += (int)u->_missiles_list.size();
        auto it = last.find(u);
        if ( it != last.end() )
        {
            double d = (u->_position - it->second).length();
            if ( d < 2000.0 ) // not a teleport / reuse
                dist += d;
        }
        now[u] = u->_position;
    };
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        visit(robo);
        for ( NC_STACK_ypabact *c : robo->_kidList )
        {
            visit(c);
            for ( NC_STACK_ypabact *k : c->_kidList )
                visit(k);
        }
    }
    last.swap(now);
    if ( meas >= nextSec * 1024 )
    {
        nextSec++;
        // per vehicle type: how far each unit got in this real second (sampled once per second)
        static std::unordered_map<const void *, std::pair<vec3d, int>> secPos;
        static std::map<int, std::vector<float>> perType;
        std::unordered_map<const void *, std::pair<vec3d, int>> secNow;
        for ( auto &kv : last )
        {
            const NC_STACK_ypabact *u = (const NC_STACK_ypabact *)kv.first;
            auto it = secPos.find(kv.first);
            if ( it != secPos.end() && it->second.second == (int)u->_vehicleID && u->_bact_type != BACT_TYPES_ROBO )
            {
                float d = (kv.second - it->second.first).length();
                if ( d > 1.0f && d < 3000.0f )
                    perType[u->_vehicleID].push_back(d);
            }
            secNow[kv.first] = std::make_pair(kv.second, (int)u->_vehicleID);
        }
        secPos.swap(secNow);
        if ( (nextSec - 1) % 30 == 0 )
        {
            std::string line;
            for ( auto &pt : perType )
            {
                if ( pt.second.size() < 20 )
                    continue;
                std::vector<float> v = pt.second;
                std::sort(v.begin(), v.end());
                line += fmt::sprintf(" v%d:n=%d,p50=%.0f,p90=%.0f", pt.first, (int)v.size(), v[v.size() / 2], v[v.size() * 9 / 10]);
            }
            fprintf(stderr, "speedtypes: L%d w=%.0f%s\n", level, meas / 1024.0, line.c_str());
        }
        int ue = 0, ul = 0, um = 0, others = 0;
        for ( NC_STACK_ypabact *robo : yw->_unitsList )
        {
            if ( robo->_bact_type != BACT_TYPES_ROBO || robo->_status == BACT_STATUS_DEAD )
                continue;
            if ( robo == yw->_userRobo )
            {
                NC_STACK_yparobo *r = (NC_STACK_yparobo *)robo;
                ue = r->_energy; ul = r->_roboEnergyLife; um = r->_roboEnergyMove;
            }
            else
                others += robo->_energy;
        }
        fprintf(stderr, "speedprobe: L%d w=%.3f frames=%llu gt=%u dist=%.1f alive=%d missiles=%d hostE=%d life=%d move=%d otherRoboE=%d u1=%d u2=%d u3=%d u4=%d u5=%d u6=%d\n",
                level, meas / 1024.0, (unsigned long long)frames, yw->_timeStamp - gt0, dist, alive, missiles, ue, ul, um, others,
                yw->_countUnitsPerOwner[1], yw->_countUnitsPerOwner[2], yw->_countUnitsPerOwner[3],
                yw->_countUnitsPerOwner[4], yw->_countUnitsPerOwner[5], yw->_countUnitsPerOwner[6]);
        dist = 0.0;
    }
}

// TEST ONLY: UA_TEST_SAVELOAD=<save s>,<load s> saves the mission (as the in-game menu's Save)
// after <save s> real seconds of play and loads it again (menu's Load) at <load s>, logging a
// digest of the world at the save, just before the load and on the first frame after it
// ("saveprobe:"): game time, host station energy / position / heading, units and energy per owner.
static std::string SaveLoadDigest(NC_STACK_ypaworld *yw)
{
    int units[8] = {0};
    double energy[8] = {0};
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        auto add = [&](NC_STACK_ypabact *u) {
            if ( u->_status == BACT_STATUS_DEAD || u->_owner >= 8 )
                return;
            units[u->_owner]++;
            energy[u->_owner] += u->_energy;
        };
        add(robo);
        for ( NC_STACK_ypabact *c : robo->_kidList )
        {
            add(c);
            for ( NC_STACK_ypabact *k : c->_kidList )
                add(k);
        }
    }
    std::string s = fmt::sprintf("level=%d gt=%u", yw->_levelInfo.LevelID, yw->_timeStamp);
    if ( NC_STACK_ypabact *r = yw->_userRobo )
        s += fmt::sprintf(" host=%d pos=%.1f,%.1f,%.1f dir=%.3f,%.3f", r->_energy, r->_position.x, r->_position.y,
                          r->_position.z, r->_rotation.AxisZ().x, r->_rotation.AxisZ().z);
    for ( int o = 0; o < 8; o++ )
        if ( units[o] )
            s += fmt::sprintf(" o%d=%d/%.0f", o, units[o], energy[o]);
    return s;
}

// the soak aid's save / load round trip (src/soak_aid.cpp)
std::string yw_DevSaveDigest(NC_STACK_ypaworld *yw)
{
    return SaveLoadDigest(yw);
}

void ypaworld_SaveLoadProbe(NC_STACK_ypaworld *yw)
{
    static int phase = -1;
    static double saveAt = 0, loadAt = 0, t = 0;
    if ( phase < 0 )
    {
        // UA_TEST_SAVELOAD=<save s>,<load s>: a save, then a load of it; a negative save time: only the load of the save
        // the profile has (a save made by another build)
        const char *e = getenv("UA_TEST_SAVELOAD");
        phase = (e && sscanf(e, "%lf,%lf", &saveAt, &loadAt) == 2 && loadAt > saveAt) ? (saveAt < 0 ? 1 : 0) : 9;
    }
    if ( phase >= 3 )
        return;
    t += g_testFrameMeasured / 1024.0;
    if ( phase == 0 && t >= saveAt && yw->_levelInfo.State == TLevelInfo::STATE_PLAYING )
    {
        fmt::printf("saveprobe: saved %s\n", SaveLoadDigest(yw).c_str());
        yw->_levelInfo.State = TLevelInfo::STATE_SAVE;
        phase = 1;
    }
    else if ( phase == 1 && t >= loadAt && yw->_levelInfo.State == TLevelInfo::STATE_PLAYING )
    {
        fmt::printf("saveprobe: before-load %s\n", SaveLoadDigest(yw).c_str());
        yw->_levelInfo.State = TLevelInfo::STATE_LOAD;
        phase = 2;
    }
    else if ( phase == 2 )
    {
        fmt::printf("saveprobe: loaded %s\n", SaveLoadDigest(yw).c_str());
        phase = 3;
    }
}
#endif


void NC_STACK_ypaworld::RecalcSectorsPowerForPS(const TPowerStationInfo &ps)
{
    int pwrTmp = ps.EffectivePower;
    int powsCount = 0;

    while (pwrTmp > 0)
    {
        pwrTmp >>= 1;
        powsCount++;
    }

    int sdx = -powsCount;
    int edx = powsCount + 1;

    int sdy = -powsCount;
    int edy = powsCount + 1;

    if ( ps.CellId.x + sdx < 1 )
        sdx = 1 - ps.CellId.x;

    if ( ps.CellId.y + sdy < 1 )
        sdy = 1 - ps.CellId.y;

    if ( ps.CellId.x + edx >= _mapSize.x )
        edx = _mapSize.x - ps.CellId.x - 1;

    if ( ps.CellId.y + edy >= _mapSize.y )
        edy = _mapSize.y - ps.CellId.y - 1;

    for (int dy = sdy; dy < edy; dy++)
    {
        for (int dx = sdx; dx < edx; dx++)
        {
            int v17 = ps.EffectivePower  >>  _sqrtTable(abs(dx), abs(dy));

            EnergyAccum &accum = _energyAccumMap(dx + ps.CellId.x, dy + ps.CellId.y);

            if ( accum.Owner == ps.pCell->owner )
            {
                accum.Energy += v17; // Add power to this cell

                if ( accum.Energy > 255 )
                    accum.Energy = 255;
            }

        }
    }
}

void NC_STACK_ypaworld::DoSectorsEnergyRecalc()
{
    // Recompute power on sectors
    if ( !_powerStations.empty() ) // If we have powerstations
    {
        auto itPs = _powerStations.lower_bound(_nextPSForUpdate);
        
        if (itPs == _powerStations.end()) // If we reach end of power stations list, apply power to sectors
        {
            UpdatePowerEnergy(); // Apply power to sectors and clean power matrix for next compute iteration.
        }
        else
        {
            if ( itPs->second.EffectivePower ) // if this power station has power
                RecalcSectorsPowerForPS(itPs->second); // Add power to power matrix

            _nextPSForUpdate = itPs->first + 1; // go to next station in next update loop
        }
    }
}


void NC_STACK_ypaworld::sub_4D12D8(int id, int a3)
{
    if ( JoinRunNet::SuperFollowsHost() )
        return;   // a shared mission's guest: the host's transition only (src/join_run_net.h)
    TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    sitem.State = TMapSuperItem::STATE_ACTIVE;
    sitem.TriggerTime = 0;
    sitem.ActivateOwner = sitem.PCell->owner;

    if ( !a3 )
    {
        sitem.ActiveTime = _timeStamp;
        sitem.LastTenSec = 0;
        sitem.LastSec = 0;
        sitem.CountDown = sitem.TimerValue;
    }

    ypaworld_arg148 arg148;
    arg148.owner = sitem.PCell->owner;
    arg148.blg_ID = sitem.ActiveBldID;
    arg148.field_C = 1;
    arg148.CellId = sitem.CellId;
    arg148.field_18 = 0;

    ypaworld_func148(&arg148);

    sitem.PCell->PurposeType = cellArea::PT_STOUDSON;
    sitem.PCell->PurposeIndex = id;
    JoinRunNet::HostSuperChanged(this, id);   // a shared mission's host: its guests take it

    yw_arg159 arg159;
    arg159.unit = 0;
    arg159.Priority = 94;

    if ( sitem.Type == TMapSuperItem::TYPE_BOMB )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_BOMBACT);
        arg159.MsgID = 70;
    }
    else if ( sitem.Type == TMapSuperItem::TYPE_WAVE )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_WAVEACT);
        arg159.MsgID = 74;
    }
    else
    {
        arg159.MsgID = 0;
        arg159.txt = "Cant happen.";
    }

    ypaworld_func159(&arg159);
}

void NC_STACK_ypaworld::sub_4D1594(int id)
{
    if ( JoinRunNet::SuperFollowsHost() )
        return;   // a shared mission's guest: the host's transition only (src/join_run_net.h)
    TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    sitem.State = TMapSuperItem::STATE_STOPPED;

    ypaworld_arg148 arg148;
    arg148.owner = sitem.PCell->owner;
    arg148.blg_ID = sitem.InactiveBldID;
    arg148.field_C = 1;
    arg148.CellId = sitem.CellId;
    arg148.field_18 = 0;

    ypaworld_func148(&arg148);

    sitem.PCell->PurposeType = cellArea::PT_STOUDSON;
    sitem.PCell->PurposeIndex = id;
    JoinRunNet::HostSuperChanged(this, id);   // a shared mission's host: its guests take it

    yw_arg159 arg159;
    arg159.unit = 0;
    arg159.Priority = 93;

    if ( sitem.Type == TMapSuperItem::TYPE_BOMB )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_BOMBFROZ);
        arg159.MsgID = 72;
    }
    else if ( sitem.Type == TMapSuperItem::TYPE_WAVE )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_WAVEFROZ);
        arg159.MsgID = 76;
    }
    else
    {
        arg159.MsgID = 0;
        arg159.txt = "Cant happen.";
    }

    ypaworld_func159(&arg159);
}

void NC_STACK_ypaworld::sub_4D1444(int id)
{
    if ( JoinRunNet::SuperFollowsHost() )
        return;   // a shared mission's guest: the host's transition only (src/join_run_net.h)
    TMapSuperItem &sitem = _levelInfo.SuperItems[id];
    sitem.State = TMapSuperItem::STATE_TRIGGED;
    sitem.TriggerTime = _timeStamp;

    ypaworld_arg148 arg148;
    arg148.owner = sitem.PCell->owner;
    arg148.blg_ID = sitem.TriggerBldID;
    arg148.field_C = 1;
    arg148.CellId = sitem.CellId;
    arg148.field_18 = 0;

    ypaworld_func148(&arg148);

    sitem.PCell->PurposeType = cellArea::PT_STOUDSON;
    sitem.PCell->PurposeIndex = id;
    JoinRunNet::HostSuperChanged(this, id);   // a shared mission's host: its guests take it

    sitem.LastRadius = 0;

    yw_arg159 arg159;
    arg159.Priority = 95;
    arg159.unit = 0;

    if ( sitem.Type == TMapSuperItem::TYPE_BOMB )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_BOMBTRIG);
        arg159.MsgID = 71;
    }
    else if ( sitem.Type == TMapSuperItem::TYPE_WAVE )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_WAVETRIG);
        arg159.MsgID = 75;
    }
    else
    {
        arg159.MsgID = 0;
        arg159.txt = "Cant happen.";
    }

    ypaworld_func159(&arg159);
}


NC_STACK_ypabact * NC_STACK_ypaworld::sb_0x47b028__sub0(uint32_t bactid)
{
    for ( NC_STACK_ypabact * &station : _unitsList )
    {
        if ( bactid == station->_gid )
            return station;

        for ( NC_STACK_ypabact * &commander : station->_kidList )
        {
            if ( bactid == commander->_gid )
                return station; // CHECK IT

            for ( NC_STACK_ypabact * &slave : commander->_kidList )
            {
                if ( bactid == slave->_gid )
                    return station;  // CHECK IT
            }
        }
    }

    return NULL;
}

void NC_STACK_ypaworld::RefreshUnitPRT(NC_STACK_ypabact *unit, NC_STACK_ypabact *robo, bool isRobo)
{
    bact_arg80 arg80;
    arg80.pos = unit->_position;

    if ( unit->_bact_type == BACT_TYPES_GUN )
        arg80.field_C = 4;
    else
        arg80.field_C = 0;

    unit->SetPosition(&arg80);

    if ( unit->_bact_type == BACT_TYPES_GUN )
    {
        NC_STACK_ypagun *guno = (NC_STACK_ypagun *)unit;

        guno->ypagun_func128(guno->_gunBasis, false);
    }

    setState_msg arg78;
    arg78.newStatus = unit->_status;
    arg78.setFlags = 0;
    arg78.unsetFlags = 0;
    unit->SetState(&arg78);

    if ( unit->_status_flg & BACT_STFLAG_DEATH2 )
    {
        arg78.newStatus = BACT_STATUS_NOPE;
        arg78.unsetFlags = 0;
        arg78.setFlags = BACT_STFLAG_DEATH2;
        unit->SetState(&arg78);
    }

    if ( unit->_status_flg & BACT_STFLAG_FIRE )
    {
        arg78.newStatus = BACT_STATUS_NOPE;
        arg78.unsetFlags = 0;
        arg78.setFlags = BACT_STFLAG_FIRE;
        unit->SetState(&arg78);
    }

    if ( !isRobo )
    {
        unit->_host_station = dynamic_cast<NC_STACK_yparobo *>(robo);
        unit->_owner = robo->_owner;
    }

    if ( unit->_primTtype == BACT_TGT_TYPE_UNIT )
    {
        unit->_primTtype = BACT_TGT_TYPE_NONE;

        setTarget_msg arg67;
        arg67.tgt.pbact = sb_0x47b028__sub0((int)(size_t)unit->_primT.pbact);
        arg67.tgt_type = BACT_TGT_TYPE_UNIT_IND;
        arg67.priority = 0;
        unit->SetTarget(&arg67);
    }

    if ( unit->_primTtype == BACT_TGT_TYPE_CELL )
    {
        unit->_primTtype = BACT_TGT_TYPE_NONE;

        setTarget_msg arg67_1;
        arg67_1.tgt_type = BACT_TGT_TYPE_CELL_IND;
        arg67_1.tgt_pos = unit->_primTpos;
        arg67_1.priority = 0;

        unit->SetTarget(&arg67_1);
    }
}


#if UA_BACKGROUND_ROW
// In background (src/background_mode.h): the sound side, on every change of the window (System's hook, also
// while a video plays: its sound goes through the same OpenAL output), and the pause side, every mission frame.
static BackgroundMode::Sound s_bgSound;
static BackgroundMode::Pause s_bgPause;

void yw_BackgroundChanged(bool background)
{
    const int mode = System::BackgroundSetting();
    const int c = BackgroundMode::SoundChange(s_bgSound, background, mode);
    if ( c == 0 )
        return;
    waldev *dev = SFXEngine::SFXe.digDriver;
    const float g = dev ? dev->SetBackgroundMute(c > 0) : -1.0f;
    if ( c > 0 )
        printf("background: sound muted (in background: %s; gain %.3f kept)\n", BackgroundMode::Key(mode), g);
    else
        printf("background: sound back at gain %.3f\n", g);
}
#endif

// the mission is paused because the window is away (IN BACKGROUND: PAUSE AND MUTE): the graphics benchmark skips
// those frames (they draw the pause screen, not the mission)
bool yw_BackgroundPaused()
{
#if UA_BACKGROUND_ROW
    return s_bgPause.ours;
#else
    return false;
#endif
}

int ypaworld_func64__sub4(NC_STACK_ypaworld *yw, base_64arg *arg)
{
    if ( yw->_isNetGame )
        return 0;

    // The pause gate (src/background_mode.h GateFrame): the Pause key pauses, any key continues, as in 1998. With IN
    // BACKGROUND: PAUSE AND MUTE a single-player mission is also paused while the window is away and only that pause
    // is lifted when it is back; while away no input lifts any pause (KEEP RUNNING / MUTE and VR builds: as 1998).
#if UA_BACKGROUND_ROW
    static BackgroundMode::Pause &pause = s_bgPause;
    const bool bg = System::InBackground();
    const int mode = System::BackgroundSetting();
#else
    static BackgroundMode::Pause pause;
    const bool bg = false;
    const int mode = BackgroundMode::KEEP;
#endif
    static bool lastBg = false;
    BackgroundMode::Gate g = {yw->_gamePaused, (uint32_t)yw->_gamePausedTimeStamp, (uint32_t)arg->TimeStamp};
    int ev = BackgroundMode::EV_NONE;
    const bool pauseKey = arg->field_8->HotKeyID == 32 || arg->field_8->KbdLastHit == Input::KC_PAUSE;
    const int r = BackgroundMode::GateFrame(pause, g, bg, mode, false, pauseKey, arg->field_8->KbdLastHit != Input::KC_NONE, &ev);
    yw->_gamePaused = g.paused;
    yw->_gamePausedTimeStamp = g.pausedStamp;
    arg->TimeStamp = g.timeStamp;
    switch ( ev )
    {
    case BackgroundMode::EV_AUTO_PAUSE: printf("background: mission paused (in background: pause and mute)\n"); break;
    case BackgroundMode::EV_AUTO_LIFT:  printf("background: pause lifted, the window is back\n"); break;
    case BackgroundMode::EV_HELD:       printf("background: input while away dropped: the pause stays (%s)\n", pause.ours ? "automatic" : "the player's"); break;
    case BackgroundMode::EV_KEY_PAUSE:  if ( PadScript::Active() ) fprintf(stderr, "pad script: game paused\n"); break;
    case BackgroundMode::EV_KEY_RESUME: if ( PadScript::Active() ) fprintf(stderr, "pad script: game continues\n"); break;
    default: break;
    }
    if ( bg != lastBg && g.paused && !pause.ours && ev == BackgroundMode::EV_NONE && mode == BackgroundMode::PAUSE )
        printf("background: the mission was already paused by the player: left as it is\n");
    lastBg = bg;
    if ( r == 0 )
        return 0;
    if ( ev == BackgroundMode::EV_KEY_RESUME )
        return 1;   // the resuming frame (as 1998)
    {

        GFX::Engine.BeginFrame();

        /*yw->_win3d->setRSTR_BGpen(0);

        yw->_win3d->raster_func192(NULL);*/

        vec3d a2a = yw->_viewerPosition + vec3d::OY(50000.0);

        SFXEngine::SFXe.sub_423EFC(1, a2a, vec3d(0.0), mat3x3::Ident());

        if ( arg->TimeStamp / 500 & 1 )
        {
            const std::string v6 = Locale::Text::Common(Locale::CMN_PAUSED);

            CmdStream v10;
            v10.reserve(256);

            FontUA::select_tileset(&v10, 15);

            FontUA::set_xpos(&v10, 0);
            FontUA::set_center_ypos(&v10, -yw->_fontH / 2);

            FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &v10, v6, yw->_screenSize.x);

            FontUA::set_end(&v10);

            GFX::Engine.ProcessDrawSeq(v10);
        }

        // a game controller is connected: say which of its buttons continues
        // (any key still does; the pad's other buttons are not keys)
        if ( Input::Engine.PadThrottleButtons() )
        {
            CmdStream v11;
            v11.reserve(256);

            FontUA::select_tileset(&v11, 15);
            FontUA::set_xpos(&v11, 0);
            FontUA::set_center_ypos(&v11, yw->_fontH);
            FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &v11, Locale::Text::Advanced(Locale::ADV_PAUSEPAD), yw->_screenSize.x);
            FontUA::set_end(&v11);

            GFX::Engine.ProcessDrawSeq(v11);
        }

        SFXEngine::SFXe.sb_0x424c74();

        GFX::Engine.EndFrame();
    }
    return 1;
}


void ypaworld_func64__sub2(NC_STACK_ypaworld *yw)
{
    yw->_playerInHSGun = false;

    if ( yw->_userRobo != yw->_userUnit )
    {
        NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);

        for (World::TRoboGun &gun : robo->GetGuns())
        {
            if ( yw->_userUnit == gun.gun_obj )
                yw->_playerInHSGun = true;
        }
    }
}


void ypaworld_func64__sub9(NC_STACK_ypaworld *yw)
{
    for ( size_t i = 0; i < yw->_levelInfo.Gates.size(); i++ )
    {
        const TMapGate &gate = yw->_levelInfo.Gates[i];
        int gateState = cellArea::PT_GATEOPENED;

        if ( gate.PCell->owner == yw->_userRobo->_owner )
        {
            for( const TMapKeySector &ks : gate.KeySectors )
            {
                if (ks.PCell)
                {
                    if (ks.PCell->owner != yw->_userRobo->_owner)
                    {
                        gateState = cellArea::PT_GATECLOSED;
                        break;
                    }
                }
            }
        }
        else
        {
            gateState = cellArea::PT_GATECLOSED;
        }

        if ( gate.PCell->PurposeType != gateState )
        {
            ypaworld_arg148 arg148;
            arg148.owner = gate.PCell->owner;
            arg148.field_C = 1;
            arg148.CellId = gate.CellId;
            arg148.field_18 = 0;

            if ( gateState == cellArea::PT_GATEOPENED )
            {
                arg148.blg_ID = gate.OpenBldID;
            }
            else
            {
                arg148.blg_ID = gate.ClosedBldID;

                yw_arg159 arg159;
                arg159.unit = 0;
                arg159.Priority = 65;
                arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_GATECLOSE);
                arg159.MsgID = 24;

                yw->ypaworld_func159(&arg159);
            }

            yw->ypaworld_func148(&arg148);

            gate.PCell->PurposeType = gateState;
            gate.PCell->PurposeIndex = i;
        }

        if ( gateState == cellArea::PT_GATEOPENED )
        {
            int energ = 0;

            for ( NC_STACK_ypabact* &v8 : gate.PCell->unitsList )
            {
                if ( v8->_status != BACT_STATUS_DEAD && v8->_status != BACT_STATUS_BEAM )
                {
                    if ( v8->_bact_type != BACT_TYPES_ROBO && v8->_bact_type != BACT_TYPES_MISSLE && v8->_bact_type != BACT_TYPES_GUN )
                        energ += (v8->_energy_max + 99) / 100;
                }
            }

            if ( energ <= yw->_beamEnergyCapacity )
            {
                if ( yw->_timeStamp - yw->_msgTimestampGates > 60000 )
                {
                    yw_arg159 arg159_1;
                    arg159_1.unit = 0;
                    arg159_1.Priority = 49;
                    arg159_1.txt = Locale::Text::Feedback(Locale::FEEDBACK_GATEOPEN);
                    arg159_1.MsgID = 23;

                    yw->ypaworld_func159(&arg159_1);
                    yw->_msgTimestampGates = yw->_timeStamp;
                }
            }
            else
            {
                if ( yw->_timeStamp - yw->_msgTimestampGates > 40000 )
                {
                    yw_arg159 arg159_2;
                    arg159_2.unit = 0;
                    arg159_2.Priority = 10;
                    arg159_2.txt = Locale::Text::Feedback(Locale::FEEDBACK_GATEFULL);
                    arg159_2.MsgID = 46;

                    yw->ypaworld_func159(&arg159_2);
                    yw->_msgTimestampGates = yw->_timeStamp;
                }
            }
        }
    }
}


bool NC_STACK_ypaworld::sub_4D11C0(int id, int owner)
{
    const TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    if ( sitem.PCell->owner != owner )
        return false;

    if ( sitem.KeySectors.empty() )
        return true;

    for ( const TMapKeySector &ks : sitem.KeySectors )
    {
        if ( ks.PCell->owner != owner )
            return false;
    }
    return true;
}

bool NC_STACK_ypaworld::sub_4D12A0(int owner)
{
    for ( NC_STACK_ypabact * &unit : _unitsList )
    {
        if ( unit->_bact_type == BACT_TYPES_ROBO && owner == unit->_owner )
            return true;
    }

    return false;
}

void NC_STACK_ypaworld::sub_4D16C4(int id)
{
    if ( JoinRunNet::SuperFollowsHost() )
        return;   // a shared mission's guest: the host's transition only (src/join_run_net.h)
    TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    sitem.State = TMapSuperItem::STATE_INACTIVE;
    sitem.ActiveTime = 0;
    sitem.TriggerTime = 0;
    sitem.ActivateOwner = 0;
    sitem.CountDown = 0;

    ypaworld_arg148 arg148;
    arg148.owner = sitem.PCell->owner;
    arg148.blg_ID = sitem.InactiveBldID;
    arg148.field_C = 1;
    arg148.CellId = sitem.CellId;
    arg148.field_18 = 0;

    ypaworld_func148(&arg148);

    sitem.PCell->PurposeType = cellArea::PT_STOUDSON;
    sitem.PCell->PurposeIndex = id;
    JoinRunNet::HostSuperChanged(this, id);   // a shared mission's host: its guests take it

    yw_arg159 arg159;
    arg159.unit = NULL;
    arg159.Priority = 92;

    if ( sitem.Type == TMapSuperItem::TYPE_BOMB )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_BOMBDEACT);
        arg159.MsgID = 73;
    }
    else if ( sitem.Type == TMapSuperItem::TYPE_WAVE )
    {
        arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_WAVEDEACT);
        arg159.MsgID = 77;
    }
    else
    {
        arg159.MsgID = 0;
        arg159.txt = "Cant happen.";
    }

    ypaworld_func159(&arg159);
}

void NC_STACK_ypaworld::ypaworld_func64__sub19__sub0(int id)
{
    TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    for( NC_STACK_ypabact * &unit : _unitsList )
    {
        if ( unit->_bact_type == BACT_TYPES_ROBO && sitem.ActivateOwner == unit->_owner )
        {
            if ( sub_4D11C0(id, sitem.ActivateOwner) )
            {
                if ( sitem.CountDown > 0 )
                    sitem.CountDown = sitem.CountDown - _frameTime;
                else
                    sub_4D1444(id);
            }
            else if ( !sitem.KeySectors.empty() )
            {
                sub_4D1594(id);
            }
            else
            {
                sub_4D12D8(id, 0);
            }
            return;
        }
    }

    sub_4D16C4(id);
}


void ypaworld_func64__sub19__sub3(NC_STACK_ypaworld *yw, int id)
{
    if ( yw->_GameShell )
    {
        TMapSuperItem &sitem = yw->_levelInfo.SuperItems[id];

        int v4 = sitem.CountDown / 1024;

        if ( v4 < 10 && v4 != sitem.LastSec )
        {
            SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, 3);
            sitem.LastSec = v4;
        }

        int v5 = v4 / 10;
        if ( v5 != sitem.LastTenSec )
        {
            SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, 3);
            sitem.LastTenSec = v5;
        }
    }
}

bool NC_STACK_ypaworld::sub_4D1230(int id, int a3)
{
    const TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    if ( sitem.PCell->owner == a3 )
        return false;

    if ( sitem.KeySectors.empty() )
        return true;

    for ( const TMapKeySector &ks : sitem.KeySectors )
    {
        if (ks.PCell->owner == a3)
            return false;
    }

    return true;
}

void NC_STACK_ypaworld::ypaworld_func64__sub19__sub1(int id)
{
    const TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    for ( NC_STACK_ypabact * &unit : _unitsList )
    {
        if ( unit->_bact_type == BACT_TYPES_ROBO && sitem.ActivateOwner == unit->_owner )
        {
            if ( sub_4D11C0(id, sitem.ActivateOwner) )
                sub_4D12D8(id, 1);
            else if ( sub_4D1230(id, sitem.ActivateOwner) )
                sub_4D16C4(id);
            return;
        }
    }

    sub_4D16C4(id);
}

void NC_STACK_ypaworld::ypaworld_func64__sub19__sub2__sub0__sub0(uint8_t activate, float a5, float a6, float a7)
{
    for(cellArea &cell : _cells)
    {
        for( NC_STACK_ypabact* &bct : cell.unitsList )
        {
            int v9 = 1;

            if ( NetVersus() )   // (a shared mission's host: as solo play; its guests copy the result)
            {
                if ( bct->_owner != _userUnit->_owner || bct->_owner == activate || bct->_status == BACT_STATUS_DEAD )
                    v9 = 0;
            }
            else if ( bct->_owner == activate || bct->_status == BACT_STATUS_DEAD )
            {
                v9 = 0;
            }

            if ( v9 )
            {
                float v10 = a5 - bct->_position.x;
                float v11 = a6 - bct->_position.z;

                if ( sqrt(POW2(v10) + POW2(v11)) < a7 )
                {
                    bact_arg84 arg84;
                    arg84.energy = -22000000;
                    arg84.unit = NULL;

                    bct->ModifyEnergy(&arg84);
                }
            }
        }

    }
}

void NC_STACK_ypaworld::ypaworld_func64__sub19__sub2__sub0(int id)
{
    TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    sitem.CurrentRadius = (_timeStamp - sitem.TriggerTime) * World::CVSectorLength / 2400.0;

    vec2d tmp = World::SectorIDToCenterPos2( sitem.CellId );

    float v19 = sqrt(POW2(_mapLength.x) + POW2(_mapLength.y));

    if ( sitem.CurrentRadius > 300 && sitem.CurrentRadius - sitem.LastRadius > 200 && sitem.CurrentRadius < v19 )
    {
#ifdef UA_TEST_HOOKS
        if ( sitem.LastRadius == 0 && _isNetGame )   // test builds: when a network game's blast wave starts
            printf("[NET-TEST] super item %d blast wave at %d s (%s)\n", id, _timeStamp / 1000,
                   NetIsSharedGuest() ? "shown only, the host's result follows" : "hits sectors and units here");
#endif
        float v9 = (2 * sitem.CurrentRadius) * C_PI / 150.0;

        sitem.LastRadius = sitem.CurrentRadius;

        if ( v9 > 2.0 )
        {
            for (float v25 = 0.0; v25 < 6.283 ; v25 += 6.283 / v9 )
            {
                float v10 = sitem.CurrentRadius;
                float v26 = cos(v25) * v10 + tmp.x;
                float v21 = sin(v25) * v10 + tmp.y;

                if ( v26 > 600.0 && v21 < -600.0 && v26 < _mapLength.x - 600.0 && v21 > -(_mapLength.y - 600.0) )
                {
                    int v12 = _fxLimit;

                    _fxLimit = 2;

                    yw_arg129 arg129;
                    arg129.pos.x = v26;
                    arg129.pos.y = sitem.PCell->height;
                    arg129.pos.z = v21;
                    arg129.field_10 = 200000;
                    arg129.OwnerID = sitem.ActivateOwner;
                    arg129.unit = 0;

                    // a shared station's guest shows the wave only: the sectors it breaks come from the host
                    if ( !NetIsSharedGuest() )
                        ypaworld_func129(&arg129);

                    _fxLimit = v12;
                }
            }
        }
    }

    ypaworld_func64__sub19__sub2__sub0__sub0(sitem.ActivateOwner, tmp.x, tmp.y, sitem.CurrentRadius);
}

void NC_STACK_ypaworld::ypaworld_func64__sub19__sub2(int id)
{
    const TMapSuperItem &sitem = _levelInfo.SuperItems[id];

    if ( !sub_4D1230(id, sitem.ActivateOwner) && sub_4D12A0(sitem.ActivateOwner) )
    {
        if ( sitem.Type == TMapSuperItem::TYPE_BOMB )
            ypaworld_func64__sub19__sub2__sub0(id);
    }
    else
    {
        sub_4D16C4(id);
    }
}

void NC_STACK_ypaworld::ypaworld_func64__sub19()
{
    for (size_t i = 0; i < _levelInfo.SuperItems.size(); i++)
    {
        const TMapSuperItem &sitem = _levelInfo.SuperItems[i];

        if ( sitem.Type != 0 )
        {
            switch ( sitem.State )
            {
            case TMapSuperItem::STATE_INACTIVE:
                if ( sub_4D11C0(i, sitem.PCell->owner) )
                {
                    if ( sub_4D12A0(sitem.PCell->owner) )
                        sub_4D12D8(i, 0);
                }
                break;

            case TMapSuperItem::STATE_ACTIVE:
                ypaworld_func64__sub19__sub0(i);
                ypaworld_func64__sub19__sub3(this, i);
                break;

            case TMapSuperItem::STATE_STOPPED:
                ypaworld_func64__sub19__sub1(i);
                break;

            case TMapSuperItem::STATE_TRIGGED:
                ypaworld_func64__sub19__sub2(i);
                break;

            default:
                break;
            }
        }
    }
}

void NC_STACK_ypaworld::VoiceMessageCalcPositionToUnit()
{
    if ( _voiceMessage.Unit == _userRobo )
    {
        _voiceMessage.Carrier.Position = _userUnit->_position;
    }
    else
    {
        vec3d tmp = _voiceMessage.Unit->_position - _userUnit->_position;

        float v11 = tmp.length();

        if ( v11 > 0.0 )
            tmp *= (100.0 / v11);

        _voiceMessage.Carrier.Position = _userUnit->_position + tmp;
    }
#ifdef UA_VR_ENABLED
    // DIRECTIONAL RADIO on = pan towards the event relative to the head
    VRRadio::VoicePosition(this, _voiceMessage.Unit, &_voiceMessage.Carrier.Position);
#endif
}

void NC_STACK_ypaworld::VoiceMessageUpdate()
{
    if ( _voiceMessage.Priority >= 0 )
    {
        if ( _voiceMessage.Unit->_status != BACT_STATUS_DEAD )
        {
            VoiceMessageCalcPositionToUnit();

            _voiceMessage.Carrier.Vector = _userUnit->_fly_dir * _userUnit->_fly_dir_length;
        }
#ifdef UA_VR_ENABLED
        else // reporter dead (unit lost): keep the voice on the saved place, head-relative
            VRRadio::VoicePosition(this, NULL, &_voiceMessage.Carrier.Position);
#endif

        if ( _voiceMessage.Carrier.Sounds[0].IsEnabled() )
        {
            SFXEngine::SFXe.UpdateSoundCarrier(&_voiceMessage.Carrier);
        }
        else
            _voiceMessage.Reset();
    }
}

void ypaworld_func64__sub3(NC_STACK_ypaworld *yw)
{
    if ( !Relations::Friendly(yw->_userUnit->_pSector->owner, yw->_userRobo->_owner) )
    {
        if ( yw->_userUnit->_pSector->owner )
        {
            if ( Relations::Friendly(yw->_ownerOldCellUserUnit, yw->_userRobo->_owner) || !yw->_ownerOldCellUserUnit )
            {
                if ( yw->_timeStamp - yw->_msgTimestampEnemySector > 10000 )
                {
                    yw_arg159 arg159;
                    arg159.unit = yw->_userUnit;
                    arg159.Priority = 24;
                    arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_ESECTENTER);
                    arg159.MsgID = 22;

                    yw->ypaworld_func159(&arg159);
                }

                yw->_msgTimestampEnemySector = yw->_timeStamp;
            }
        }
    }
}

void NC_STACK_ypaworld::ProfileCalcValues()
{
    _profileFramesCount++;

    if ( _profileFramesCount >= 5 )
    {
        if ( _profileVals[PFID_FPS] > 200 )
            _profileVals[PFID_FPS] = 0;

        for (size_t i = 0; i < PFID_MAX; i++)
        {
            if ( _profileVals[i] != 0 )
            {
                if ( _profileVals[i] < _profileMin[i] )
                    _profileMin[i] = _profileVals[i];

                if ( _profileVals[i] > _profileMax[i] )
                    _profileMax[i] = _profileVals[i];

                _profileTotal[i] += _profileVals[i];
            }
        }
    }
}

int NC_STACK_ypaworld::yw_RestoreVehicleData()
{
    std::string buf = fmt::sprintf("save:%s/%d.rst", _GameShell->UserName, _levelInfo.LevelID);

    ScriptParser::HandlersList parsers {
        new World::Parsers::VhclProtoParser(this),
        new World::Parsers::WeaponProtoParser(this),
        new World::Parsers::BuildProtoParser(this)
    };

    return ScriptParser::ParseFile(buf, parsers, 0);
}

void NC_STACK_ypaworld::EnableLevelPasses()
{
    if ( _levelInfo.State == TLevelInfo::STATE_COMPLETED )
    {
        TMapGate &gate = _levelInfo.Gates[ _levelInfo.GateCompleteID ];

        _globalMapRegions.MapRegions[ _levelInfo.LevelID ].Status = TMapRegionInfo::STATUS_COMPLETED;

        for (int lvl : gate.PassToLevels)
        {
            if ( _globalMapRegions.MapRegions[ lvl ].Status == TMapRegionInfo::STATUS_DISABLED )
                _globalMapRegions.MapRegions[ lvl ].Status = TMapRegionInfo::STATUS_ENABLED;
        }
    }
    // a skirmish has no restart file (an old one of the same level id is not its own); its definitions are read again
    // when the level is taken down (skirmish.h)
    else if ( _levelInfo.State == TLevelInfo::STATE_ABORTED && !Skirmish::DefinitionsPending() && !yw_RestoreVehicleData() )
    {
        ypa_log_out("yw_RestoreVehicleData() failed.\n");
    }
}

void NC_STACK_ypaworld::NetReleaseMissiles(NC_STACK_ypabact *bact)
{
    while(!bact->_missiles_list.empty())
    {
        NC_STACK_ypamissile *misl = bact->_missiles_list.front();
        bact->_missiles_list.pop_front();
        
        if ( misl->_primTtype == BACT_TGT_TYPE_UNIT )
        {
            if ( misl->_primT.pbact )
                misl->_primT.pbact->DeleteAttacker(misl, 0);
            misl->_primTtype = BACT_TGT_TYPE_NONE;
        }

        misl->CleanAttackersTarget();

        misl->_parent = NULL;

        ypaworld_func144(misl);

        misl->_status_flg |= BACT_STFLAG_DEATH1;
    }
}

void NC_STACK_ypaworld::sub_4F1BE8(NC_STACK_ypabact *bct)
{
    if ( bct->_bact_type == BACT_TYPES_GUN )
    {
        NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>( bct );

        // a mounted gun can outlive its station (or be cut loose from it at level end)
        if ( gun && gun->IsRoboGun() && bct->_host_station )
        {
            for (World::TRoboGun &pgun : bct->_host_station->GetGuns())
            {
                if ( bct == pgun.gun_obj )
                    pgun.gun_obj = NULL;
            }
        }
    }
}

void NC_STACK_ypaworld::NetRemove(NC_STACK_ypabact *bct)
{
    while(!bct->_kidList.empty())
    {
        NC_STACK_ypabact *cmnder = bct->_kidList.front();

        while ( !cmnder->_kidList.empty() )
        {
            NC_STACK_ypabact *slave = cmnder->_kidList.front();

            NetReleaseMissiles(slave);
            slave->CleanAttackersTarget();
            sub_4F1BE8(slave);

            slave->_status_flg |= BACT_STFLAG_DEATH1;
            slave->_status = BACT_STATUS_DEAD;

            ypaworld_func144(slave);
        }

        NetReleaseMissiles(cmnder);
        cmnder->CleanAttackersTarget();
        sub_4F1BE8(cmnder);

        cmnder->_status_flg |= BACT_STFLAG_DEATH1;
        cmnder->_status = BACT_STATUS_DEAD;

        ypaworld_func144(cmnder);
    }

    if ( bct->_bact_type == BACT_TYPES_ROBO )
    {
        NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(bct);

        for (World::TRoboGun &gun : robo->GetGuns())
            gun.gun_obj = NULL;
    }

    bct->CleanAttackersTarget();
    NetReleaseMissiles(bct);

    bct->_status = BACT_STATUS_DEAD;

    ypaworld_func144(bct);

    bct->_status_flg |= BACT_STFLAG_DEATH1;
}

void NC_STACK_ypaworld::ProtosFreeSounds()
{
    SFXEngine::SFXe.StopPlayingSounds();

    for (World::TVhclProto &vhcl : _vhclProtos)
    {
        for (World::TVhclSound &sfx : vhcl.sndFX)
            sfx.ClearSounds();
    }

    for (World::TWeapProto &wep : _weaponProtos)
    {
        for (World::TVhclSound &fx : wep.sndFXes)
            fx.ClearSounds();
    }

    for (World::TBuildingProto &proto : _buildProtos)
        proto.SndFX.ClearSounds();
}


void NC_STACK_ypaworld::FFeedback_Update()
{
    if ( _shellConfIsParsed )
    {
        if ( _preferences & (World::PREF_JOYDISABLE | World::PREF_FFDISABLE) )
            return;
    }

    if ( _userUnit )
    {
        if ( _timeStamp - _ffTimeStamp > 250 )
        {
            _ffTimeStamp = _timeStamp;

            if ( _userUnit->_status == BACT_STATUS_DEAD )
            {
                Input::Engine.ForceFeedback(Input::FF_STATE_UPDATE, _ffEffectType);
            }
            else
            {
                if ( _ffEffectType != -1 )
                {
                    float a1 = POW2(_userUnit->_force) - POW2(_userUnit->_mass) * 100.0;

                    if (a1 < 0.0)
                        a1 = 0.0;

                    float v17 = fabs(_userUnit->_fly_dir_length) / ( sqrt(a1) / _userUnit->_airconst_static );
                    if ( v17 >= 1.0 )
                        v17 = 1.0;
                    else if (v17 < 0.0)
                        v17 = 0.0;

                    Input::Engine.ForceFeedback(Input::FF_STATE_UPDATE, _ffEffectType,
                                                        _ffMagnitude, _ffPeriod * v17);
                }
            }
        }

        TSoundSource *top = SFXEngine::SFXe.SndGetTopShake();
        if ( top )
        {
            if ( top->StartTime == SFXEngine::SFXe.currentTime )
            {
                float p1 = top->ShkMag;
                if ( p1 > 1.0 )
                    p1 = 1.0;

                vec3d tmp = top->PCarrier->Position - _userUnit->_position;

                float p2 = top->PShkFx->time;
                float p3 = _userUnit->_rotation.AxisX().dot( tmp );
                float p4 = -_userUnit->_rotation.AxisZ().dot( tmp );

                if ( p2 > 0.0 )
                {
                    Input::Engine.ForceFeedback(Input::FF_STATE_START, Input::FF_TYPE_SHAKE,
                                                        p1, p2, p3, p4);
                }
            }
        }
    }
}

int recorder_startrec(NC_STACK_ypaworld *yw)
{
    TGameRecorder *rcrd = yw->_replayRecorder;

    rcrd->do_record = 0;
    rcrd->field_40 = 0;
    rcrd->seqn++;
    rcrd->level_id = yw->_levelInfo.LevelID;
    rcrd->frame_id = 0;
    rcrd->time = 0;
    rcrd->bacts_count = 0;
    //rcrd->field_34 = 0;
    rcrd->ainf_size = 0;

    rcrd->mfile = IFFile::UAOpenIFFile(fmt::sprintf("env:snaps/m%02d%04d.raw", yw->_levelInfo.LevelID, rcrd->seqn), "wb");

    if ( !rcrd->mfile.OK() )
    {
        return 0;
    }

    rcrd->mfile.pushChunk(TAG_SEQN, TAG_FORM, -1);
    rcrd->mfile.pushChunk(0, TAG_SINF, 4);

    rcrd->mfile.writeU16L(rcrd->seqn);
    rcrd->mfile.writeU16L(rcrd->level_id);

    rcrd->mfile.popChunk();

    rcrd->do_record = 1;
    return 1;
}

void recorder_stoprec(NC_STACK_ypaworld *yw)
{
    TGameRecorder *rcrd = yw->_replayRecorder;
    rcrd->do_record = 0;

    rcrd->mfile.popChunk();

    rcrd->mfile.close();
}

void sb_0x447720(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( inpt->KbdLastHit == Input::KC_NUMMUL && (inpt->ClickInf.flag & TClickBoxInf::FLAG_RM_HOLD || yw->_easyCheatKeys) )
    {
        sub_4476AC(yw);

        yw_arg159 info_msg;
        info_msg.txt = "Screenshot saved.";
        info_msg.unit = NULL;
        info_msg.Priority = 100;
        info_msg.MsgID = 0;

        yw->ypaworld_func159(&info_msg);
    }


    if ( yw->_screenShotSeq )
    {
        if ( inpt->KbdLastHit == Input::KC_NUMDIV && (inpt->ClickInf.flag & TClickBoxInf::FLAG_RM_HOLD || yw->_easyCheatKeys) )
        {
            yw->_screenShotSeq = false;

            yw_arg159 info_msg;
            info_msg.txt = "Screenshotting: stopped.";
            info_msg.unit = NULL;
            info_msg.Priority = 100;
            info_msg.MsgID = 0;

            yw->ypaworld_func159(&info_msg);
        }

        GFX::Engine.SaveScreenshot( fmt::sprintf("env:snaps/s%d_%04d", yw->_screenShotSeqId, yw->_screenShotSeqFrame) );
        
        yw->_screenShotSeqFrame++;
    }
    else if ( inpt->KbdLastHit == Input::KC_NUMDIV && (inpt->ClickInf.flag & 0x100 || yw->_easyCheatKeys) )
    {
        yw->_screenShotSeqFrame = 0;
        yw->_screenShotSeq = true;
        yw->_screenShotSeqId++;

        yw_arg159 info_msg;
        info_msg.txt = "Screenshotting: started.";
        info_msg.unit = NULL;
        info_msg.Priority = 100;
        info_msg.MsgID = 0;

        yw->ypaworld_func159(&info_msg);
    }

    if ( yw->_replayRecorder->do_record )
    {
        if ( inpt->KbdLastHit == Input::KC_NUMMINUS && (inpt->ClickInf.flag & TClickBoxInf::FLAG_RM_HOLD || yw->_easyCheatKeys) )
        {
            recorder_stoprec(yw);

            yw_arg159 info_msg;
            info_msg.txt = "Replay recordering: stopped.";
            info_msg.unit = NULL;
            info_msg.Priority = 100;
            info_msg.MsgID = 0;

            yw->ypaworld_func159(&info_msg);
        }

    }
    else
    {
        if ( inpt->KbdLastHit == Input::KC_NUMMINUS && (inpt->ClickInf.flag & TClickBoxInf::FLAG_RM_HOLD || yw->_easyCheatKeys) )
        {
            recorder_startrec(yw);

            yw_arg159 info_msg;
            info_msg.txt = "Replay recordering: started.";
            info_msg.unit = NULL;
            info_msg.Priority = 100;
            info_msg.MsgID = 0;

            yw->ypaworld_func159(&info_msg);
        }
    }
}

void recorder_update_time(NC_STACK_ypaworld *yw, int dtime)
{
    yw->_replayRecorder->time += dtime;
    yw->_replayRecorder->field_40 -= dtime;
}


void NC_STACK_ypaworld::recorder_store_bact( TGameRecorder *rcrd, World::MissileList &bct_lst)
{
    for( NC_STACK_ypamissile * &bact : bct_lst )
    {
        if ( bact->_gid >= 0xFFFF || bact == _userRobo )
        {
            if ( rcrd->bacts_count < rcrd->bacts.size() )
            {
                rcrd->bacts[ rcrd->bacts_count ] = bact;
                rcrd->bacts_count++;
            }

            recorder_store_bact(rcrd, bact->_missiles_list);
            recorder_store_bact(rcrd, bact->_kidList);
        }
    }
}

void NC_STACK_ypaworld::recorder_store_bact( TGameRecorder *rcrd, World::RefBactList &bct_lst)
{
    for( NC_STACK_ypabact * &bact : bct_lst )
    {
        if ( bact->_gid >= 0xFFFF || bact == _userRobo )
        {
            if ( rcrd->bacts_count < rcrd->bacts.size() )
            {
                rcrd->bacts[ rcrd->bacts_count ] = bact;
                rcrd->bacts_count++;
            }

            recorder_store_bact(rcrd, bact->_missiles_list);
            recorder_store_bact(rcrd, bact->_kidList);
        }
    }
}


void NC_STACK_ypaworld::recorder_world_to_frame(TGameRecorder *rcrd)
{
    rcrd->bacts_count = 0;
    recorder_store_bact(rcrd, _unitsList);

    std::sort(rcrd->bacts.begin(), rcrd->bacts.begin() + rcrd->bacts_count, TGameRecorder::BactSortCompare);

    for (uint32_t i = 0; i < rcrd->bacts_count; i++)
    {
        NC_STACK_ypabact *bact = rcrd->bacts[i];

        trec_bct *oinf = &rcrd->oinf[i];

        oinf->bact_id = bact->_gid;
        oinf->pos = bact->_position;

        vec3d euler = bact->_rotation.GetEuler();

        oinf->rot_x = dround(euler.x * 127.0 / C_2PI);
        oinf->rot_y = dround(euler.y * 127.0 / C_2PI);
        oinf->rot_z = dround(euler.z * 127.0 / C_2PI);

        NC_STACK_base *a4 = bact->GetVP();

        if ( a4 == bact->_vp_normal )
        {
            oinf->vp_id = 1;
        }
        else if ( a4 == bact->_vp_fire )
        {
            oinf->vp_id = 2;
        }
        else if ( a4 == bact->_vp_wait )
        {
            oinf->vp_id = 3;
        }
        else if ( a4 == bact->_vp_dead )
        {
            oinf->vp_id = 4;
        }
        else if ( a4 == bact->_vp_megadeth )
        {
            oinf->vp_id = 5;
        }
        else if ( a4 == bact->_vp_genesis )
        {
            oinf->vp_id = 6;
        }
        else
        {
            oinf->vp_id = 0;
        }

        if (bact->_bact_type == BACT_TYPES_MISSLE)
            oinf->objType = TGameRecorder::OBJ_TYPE_MISSILE;
        else
            oinf->objType = TGameRecorder::OBJ_TYPE_VEHICLE;

        oinf->vhcl_id = bact->_vehicleID;

        TGameRecorder::TSndState &ssnd = rcrd->sound_status[i];
        ssnd.active = 0;

        for (int j = 0; j < 16; j++)
        {
            if (bact->_soundcarrier.Sounds[j].IsEnabled() || 
                bact->_soundcarrier.Sounds[j].IsPFxEnabled() || 
                bact->_soundcarrier.Sounds[j].IsShkEnabled())
                ssnd.active |= 1 << j;
        }

        ssnd.pitch = bact->_soundcarrier.Sounds[0].Pitch;
    }
}

void recorder_pack_soundstates(TGameRecorder *rcrd)
{
    uint8_t *in = (uint8_t *)rcrd->sound_status.data();
    int in_pos = 0;

    uint8_t *output = (uint8_t *)rcrd->ainf.data();
    int out_pos = 0;

    int max_bytes_count = 4 * rcrd->bacts_count;

    while ( in_pos < max_bytes_count )
    {
        if ( in_pos >= max_bytes_count - 1 || in[in_pos] != in[in_pos + 1] )
        {
            int ctrl_byte_pos = out_pos;
            int cnt_bytes = 0;

            while (cnt_bytes < 0x80)
            {
                if ( in_pos >= max_bytes_count )
                    break;
                else if ( in_pos < max_bytes_count - 2 && in[in_pos] == in[in_pos + 1] && in[in_pos] == in[in_pos + 2] )
                    break;

                output[out_pos] = in[in_pos];
                in_pos++;
                out_pos++;

                cnt_bytes++;
            }

            output[ctrl_byte_pos] = cnt_bytes - 1;
        }
        else
        {
            int cnt_bytes = 0;

            uint8_t smplbyte = in[in_pos];
            while ( in_pos < max_bytes_count )
            {
                if ( in[in_pos] != smplbyte )
                    break;

                if ( cnt_bytes >= 0x80 )
                    break;

                in_pos++;
                cnt_bytes++;
            }
            output[out_pos] = 0x101 - cnt_bytes;
            output[out_pos + 1] = smplbyte;
            out_pos += 2;
        }
    }

    rcrd->ainf_size = out_pos;
}

void recorder_unpack_soundstates(TGameRecorder *rcrd)
{
    uint8_t *out = (uint8_t *)rcrd->sound_status.data();
    uint8_t *in = (uint8_t *)rcrd->ainf.data();
    uint8_t *in_end = ((uint8_t *)rcrd->ainf.data()) + rcrd->ainf_size;

    while ( in < in_end )
    {
        uint8_t bt = *in;
        in++;

        if ( bt > 0x80 )
        {
            for (int i = 0; i < 0x101 - bt; i++)
            {
                *out = *in;
                out++;
            }

            in++;
        }
        else if ( bt < 0x80 )
        {
            bt += 1;

            memcpy(out, in, bt);

            out += bt;
            in += bt;
        }
    }
}

void NC_STACK_ypaworld::recorder_write_frame()
{
    TGameRecorder *rcrd = _replayRecorder;

    if ( rcrd->field_40 < 0 )
    {
        recorder_world_to_frame(rcrd);
        rcrd->ctrl_bact_id = _userUnit->_gid;
        recorder_pack_soundstates(rcrd);


        int frame_size = 24;
        int oinf_size = 22 * rcrd->bacts_count;
        int v5 = 0;//16 * rcrd->field_34;

        if ( oinf_size )
        {
            frame_size = oinf_size + 32;

            if ( frame_size & 1 )
                frame_size++;
        }

        if ( rcrd->ainf_size )
        {
            frame_size += rcrd->ainf_size + 8;

            if ( frame_size & 1 )
                frame_size++;
        }

        if ( v5 )
        {
            frame_size += v5 + 8;

            if ( frame_size & 1 )
                frame_size++;
        }
        rcrd->mfile.pushChunk(TAG_FRAM, TAG_FORM, frame_size);
        rcrd->mfile.pushChunk(0, TAG_FINF, 12);

        rcrd->mfile.writeS32L(rcrd->frame_id);
        rcrd->mfile.writeS32L(rcrd->time);
        rcrd->mfile.writeU32L(rcrd->ctrl_bact_id);

        rcrd->mfile.popChunk();

        if ( oinf_size )
        {
            rcrd->mfile.pushChunk(0, TAG_OINF, oinf_size);

            for (uint32_t i = 0; i < rcrd->bacts_count; i++)
            {
                trec_bct *oinf = &rcrd->oinf[i];

                rcrd->mfile.writeU32L(oinf->bact_id);
                TF::Engine.Vec3dWriteIFF(oinf->pos, &rcrd->mfile, false);
                rcrd->mfile.writeS8(oinf->rot_x);
                rcrd->mfile.writeS8(oinf->rot_y);
                rcrd->mfile.writeS8(oinf->rot_z);
                rcrd->mfile.writeU8(oinf->vp_id);
                rcrd->mfile.writeU8(oinf->objType);
                rcrd->mfile.writeU8(oinf->vhcl_id);
            }

            rcrd->mfile.popChunk();
        }

        if ( rcrd->ainf_size )
        {
            rcrd->mfile.pushChunk(0, TAG_AINF, rcrd->ainf_size);
            rcrd->mfile.write(rcrd->ainf.data(), rcrd->ainf_size);
            rcrd->mfile.popChunk();
        }

        if ( v5 )
        {
            //rcrd->mfile.pushChunk(0, TAG_MODE, v5);
            //rcrd->mfile.write(rcrd->field_20, v5);
            //rcrd->mfile.popChunk();
        }

        rcrd->mfile.popChunk();

        //rcrd->field_34 = 0;
        rcrd->field_40 += 250;
        rcrd->frame_id += 1;
    }
}


int recorder_open_replay(TGameRecorder *rcrd)
{
    rcrd->mfile = IFFile( uaOpenFile(rcrd->filename, "rb") );

    if ( !rcrd->mfile.OK() )
    {
        return 0;
    }

    if ( rcrd->mfile.parse() != IFFile::IFF_ERR_OK )
    {
        rcrd->mfile.close();
        return 0;
    }

    if ( rcrd->mfile.GetCurrentChunk().Is(TAG_FORM, TAG_SEQN) )
        return 1;

    return 0;
}


bool NC_STACK_ypaworld::recorder_create_camera()
{
    NC_STACK_ypabact *bacto = Nucleus::CInit<NC_STACK_ypabact>( {{NC_STACK_ypabact::BACT_ATT_WORLD, this}} );

    if ( !bacto )
        return false;

    bacto->Renew();

    bacto->_gid = 0;
    bacto->_owner = 1;

    bacto->_rotation = mat3x3::Ident();

    bacto->_soundcarrier.Clear();

    ypaworld_func134(bacto);

    bacto->setBACT_viewer(true);
    bacto->setBACT_inputting(true);

    _userRobo = bacto;

    TF::Engine.SetViewPoint(&bacto->_tForm);

    return true;
}



void recorder_read_framedata(TGameRecorder *rcrd)
{
    while ( rcrd->mfile.parse() != IFFile::IFF_ERR_EOC )
    {
        const IFFile::Context &v3 = rcrd->mfile.GetCurrentChunk();

        switch ( v3.TAG )
        {
        case TAG_FLSH:
            rcrd->field_78 |= 1;
            rcrd->mfile.parse();
            break;

        case TAG_FINF:
            rcrd->frame_id = rcrd->mfile.readS32L();
            rcrd->time = rcrd->mfile.readS32L();
            rcrd->ctrl_bact_id = rcrd->mfile.readU32L();
            rcrd->mfile.parse();
            break;

        case TAG_OINF:
        {
            rcrd->bacts_count = v3.TAG_SIZE / 22;

            for (uint32_t i = 0; i < rcrd->bacts_count; i++)
            {
                trec_bct *oinf = &rcrd->oinf[i];

                oinf->bact_id = rcrd->mfile.readU32L();
                TF::Engine.Vec3dReadIFF(&oinf->pos, &rcrd->mfile, false);
                oinf->rot_x = rcrd->mfile.readS8();
                oinf->rot_y = rcrd->mfile.readS8();
                oinf->rot_z = rcrd->mfile.readS8();

                oinf->vp_id = rcrd->mfile.readU8();
                oinf->objType = rcrd->mfile.readU8();
                oinf->vhcl_id = rcrd->mfile.readU8();
            }

            rcrd->mfile.parse();
        }
        break;

        case TAG_AINF:
            rcrd->mfile.read(rcrd->ainf.data(), v3.TAG_SIZE);
            rcrd->ainf_size = v3.TAG_SIZE;

            recorder_unpack_soundstates(rcrd);

            rcrd->mfile.parse();
            break;

        case TAG_MODE:
            //rcrd->mfile.read(rcrd->field_20, v3.TAG_SIZE);
            //rcrd->field_34 = v3.TAG_SIZE / 16;

            //rcrd->mfile.parse();
            rcrd->mfile.skipChunk();
            break;

        default:
            rcrd->mfile.skipChunk();
            break;
        }
    }
}

NC_STACK_ypabact *NC_STACK_ypaworld::recorder_newObject(trec_bct *oinf)
{
    NC_STACK_ypabact *bacto = NULL;

    if ( oinf->objType == TGameRecorder::OBJ_TYPE_VEHICLE )
    {
        if ( oinf->vhcl_id )
        {
            ypaworld_arg146 arg146;
            arg146.vehicle_id = oinf->vhcl_id;
            arg146.pos = vec3d(0.0, 0.0, 0.0);

            World::TVhclProto *prot = &_vhclProtos[ oinf->vhcl_id ];

            int v6 = prot->model_id;

            prot->model_id = BACT_TYPES_BACT;

            bacto = ypaworld_func146(&arg146);

            _vhclProtos[oinf->vhcl_id].model_id = v6;
        }
        else
        {

            bacto = Nucleus::CInit<NC_STACK_ypabact>( {{NC_STACK_ypabact::BACT_ATT_WORLD, this}} );
            if ( bacto )
            {
                bacto->Renew();

                bacto->_gid = 0;
                bacto->_owner = 1;

                bacto->_rotation = mat3x3::Ident();
            }
        }
    }
    else
    {
        ypaworld_arg146 arg147;
        arg147.vehicle_id = oinf->vhcl_id;
        arg147.pos = vec3d(0.0, 0.0, 0.0);

        bacto = ypaworld_func147(&arg147);
    }

    if ( bacto )
    {
        bacto->_kidRef.Detach();

        bacto->_gid = oinf->bact_id;
        bacto->_host_station = (NC_STACK_yparobo *)_userUnit;
        bacto->_parent = _userUnit;
    }

    return bacto;
}

void NC_STACK_ypaworld::recorder_set_bact_pos(NC_STACK_ypabact *bact, const vec3d &pos)
{
    yw_130arg arg130;
    arg130.pos_x = pos.x;
    arg130.pos_z = pos.z;

    if ( GetSectorInfo(&arg130) )
    {
        if ( bact->_pSector )
            bact->_cellRef.Detach();

        bact->_cellRef = arg130.pcell->unitsList.push_back(bact);

        bact->_pSector = arg130.pcell;
        bact->_old_pos = bact->_position;
        bact->_position = pos;
        bact->_cellId = arg130.CellId;
    }
}

void NC_STACK_ypaworld::recorder_updateObject(NC_STACK_ypabact *bact, trec_bct *oinf, TGameRecorder::TSndState *ssnd, float a5, float a6)
{
    vec3d bct_pos;
    bct_pos = (oinf->pos - bact->_position) * a5 + bact->_position;

    recorder_set_bact_pos(bact, bct_pos);

    bact->_fly_dir = bact->_position - bact->_old_pos;

    float ln = bact->_fly_dir.length();
    if ( ln > 0.0 )
    {
        bact->_fly_dir /= ln;

        if ( a6 <= 0.0 )
            bact->_fly_dir_length = 0;
        else
            bact->_fly_dir_length = (ln / a6) / 6.0;
    }
    else
    {
        bact->_fly_dir = vec3d::OX(1.0);

        bact->_fly_dir_length = 0;
    }

    mat3x3 tmp = mat3x3::Euler( vec3d(oinf->rot_x, oinf->rot_y, oinf->rot_z) / 127.0 * C_2PI );

    vec3d axisX = (tmp.AxisX() - bact->_rotation.AxisX()) * a5 + bact->_rotation.AxisX();

    if ( axisX.normalise() == 0.0 )
        axisX = vec3d::OX(1.0);

    vec3d axisY = (tmp.AxisY() - bact->_rotation.AxisY()) * a5 + bact->_rotation.AxisY();

    if ( axisY.normalise() == 0.0 )
        axisY = vec3d::OY(1.0);

    vec3d axisZ = (tmp.AxisZ() - bact->_rotation.AxisZ()) * a5 + bact->_rotation.AxisZ();

    if ( axisZ.normalise() == 0.0 )
        axisZ = vec3d::OZ(1.0);

    bact->_rotation = mat3x3::Basis(axisX, axisY, axisZ);

    switch ( oinf->vp_id )
    {
    case 1:
        bact->SetVP(bact->_vp_normal);
        break;

    case 2:
        bact->SetVP(bact->_vp_fire);
        break;

    case 3:
        bact->SetVP(bact->_vp_wait);
        break;

    case 4:
        bact->SetVP(bact->_vp_dead);
        break;

    case 5:
        bact->SetVP(bact->_vp_megadeth);
        break;

    case 6:
        bact->SetVP(bact->_vp_genesis);
        break;

    default:
        break;
    }

    bact->_soundcarrier.Sounds[0].Pitch = ssnd->pitch;

    for(int i = 0; i < 16; i++)
    {
        int v48 = 1 << i;
        if ( v48 & ssnd->active )
        {
            if ( !(bact->_soundFlags & v48) )
            {
                bact->_soundFlags |= v48;
                SFXEngine::SFXe.startSound(&bact->_soundcarrier, i);
            }
        }
        else
        {
            if ( bact->_soundFlags & v48 )
            {
                bact->_soundFlags &= ~v48;

                if ( bact->_soundcarrier.Sounds[i].IsLoop() )
                    SFXEngine::SFXe.sub_424000(&bact->_soundcarrier, i);
            }
        }
    }
}


void NC_STACK_ypaworld::recorder_updateObjectList(TGameRecorder *rcrd, float a5, int period)
{
    float fperiod = period / 1000.0;
    World::RefBactList::iterator it = _userUnit->_kidList.begin();

    uint32_t i = 0;

    while ( i < rcrd->bacts_count )
    {
        trec_bct *oinf = &rcrd->oinf[i];
        TGameRecorder::TSndState &ssnd = rcrd->sound_status[i];

        if ( it != _userUnit->_kidList.end() )
        {
            NC_STACK_ypabact *bact = *it;
            
            if ( oinf->bact_id > bact->_gid )
            {
                it++;

                ypaworld_func144(bact);
            }
            else if ( oinf->bact_id < bact->_gid )
            {
                NC_STACK_ypabact *v10 = recorder_newObject(oinf);

                if ( v10 )
                {
                    recorder_updateObject(v10, oinf, &ssnd, 1.0, fperiod);
                    
                    v10->_kidRef = _userUnit->_kidList.insert(it, v10);

                    i++;
                }
            }
            else // ==
            {
                recorder_updateObject(bact, oinf, &ssnd, a5, fperiod);
                it++;

                i++;
            }
        }
        else
        {
            NC_STACK_ypabact *v13 = recorder_newObject(oinf);

            if ( v13 )
            {
                recorder_updateObject(v13, oinf, &ssnd, 1.0, fperiod);

                v13->_kidRef = _userUnit->_kidList.push_back(v13);
                it = v13->_kidRef;
                it++;

                i++;
            }
        }
    }

    while ( it != _userUnit->_kidList.end() )
    {
        NC_STACK_ypabact *bact = *it;
        it++;

        ypaworld_func144(bact);
    }
}

int NC_STACK_ypaworld::recorder_go_to_frame(TGameRecorder *rcrd, int wanted_frame_id)
{
    int frame_id = wanted_frame_id;
    int cur_frame_id = 0;

    if ( frame_id >= 0 )
    {
        if ( frame_id >= rcrd->field_74 )
            frame_id = rcrd->field_74 - 1;
    }
    else
    {
        frame_id = 0;
    }

    rcrd->mfile.close();

    if ( recorder_open_replay(rcrd) )
    {
        while ( rcrd->mfile.parse() != IFFile::IFF_ERR_EOC )
        {
            if ( rcrd->mfile.GetCurrentChunk().Is(TAG_FORM, TAG_FRAM) )
            {
                if ( cur_frame_id == frame_id )
                {
                    recorder_read_framedata(rcrd);

                    _timeStamp = rcrd->time;

                    recorder_updateObjectList(rcrd, 1.0, 0);
                    return 1;
                }

                cur_frame_id++;
                rcrd->mfile.skipChunk();
            }
            else
            {
                rcrd->mfile.skipChunk();
            }            
        }
    }
    return 0;
}


void NC_STACK_ypaworld::ypaworld_func163__sub1(TGameRecorder *rcrd, int dTime)
{
    if ( dTime )
    {
        rcrd->field_78 &= 0xFFFFFFFE;

        while ( rcrd->field_74 - 1 != rcrd->frame_id  &&  (int32_t)(dTime + _timeStamp) > rcrd->time )
        {
            if ( rcrd->mfile.parse() != IFFile::IFF_ERR_EOF )
            {
                if ( rcrd->mfile.GetCurrentChunk().Is(TAG_FORM, TAG_FRAM) )
                    recorder_read_framedata(rcrd);
            }
        }


        if ( rcrd->field_74 - 1 == rcrd->frame_id )
        {
            recorder_go_to_frame(rcrd, 0);
        }
        else
        {
            if ( rcrd->field_78 & 1 )
            {
                _timeStamp = rcrd->time;
                recorder_updateObjectList(rcrd, 1.0, dTime);
            }
            else
            {
                float v9 = (float)dTime / (float)(rcrd->time - _timeStamp);

                _timeStamp += dTime;

                recorder_updateObjectList(rcrd, v9, dTime);
            }
        }
    }
}

void ypaworld_func163__sub2__sub1(NC_STACK_ypaworld *yw, float fperiod, TInputState *inpt)
{
    TGameRecorder *rcrd = yw->_replayPlayer;

    float v20 = rcrd->rotation_matrix.m20;
    float v18 = rcrd->rotation_matrix.m22;

    float v13 = inpt->Sliders[0] * 250.0 * fperiod;
    float v14 = -inpt->Sliders[2] * 250.0 * fperiod;
    float v15 = -inpt->Sliders[1] * 150.0 * fperiod;

    float v17 = sqrt( POW2(v20) + POW2(v18) );
    if ( v17 > 0.0 )
    {
        v20 /= v17;
        v18 /= v17;
    }

    rcrd->field_44.z += v15 * v18;
    rcrd->field_44.x += v15 * v20;

    float v21 = rcrd->rotation_matrix.m00;
    float v19 = rcrd->rotation_matrix.m02;

    float v16 = sqrt( POW2(v21) + POW2(v19) );
    if ( v16 > 0.0 )
    {
        v21 /= v16;
        v19 /= v16;
    }

    rcrd->field_44.y += v14;
    rcrd->field_44.z += v19 * v13;
    rcrd->field_44.x += v21 * v13;
}

void ypaworld_func163__sub2__sub0(NC_STACK_ypaworld *yw, float fperiod, TInputState *inpt)
{
    float v3 = inpt->Sliders[10] * 2.5 * fperiod;

    if ( fabs(v3) > 0.001 )
        yw->_replayPlayer->rotation_matrix = mat3x3::RotateY(-v3) * yw->_replayPlayer->rotation_matrix;

    float v5 = inpt->Sliders[11] * 2.5 * fperiod;

    if ( fabs(v5) > 0.001 )
    {
        yw->_replayPlayer->rotation_matrix = mat3x3::RotateX(v5) * yw->_replayPlayer->rotation_matrix;
    }
}

void NC_STACK_ypaworld::CameraPrepareRender(TGameRecorder *rcrd, NC_STACK_ypabact *bact, TInputState *inpt)
{
    extern tehMap robo_map;
    extern squadMan squadron_manager;

    float fperiod = inpt->Period / 1000.0;

    if ( inpt->ClickInf.flag & TClickBoxInf::FLAG_RM_DOWN )
    {
        
        if ( _mouseGrabbed )
            _mouseGrabbed = false;
        else if ( inpt->ClickInf.selected_btn != &robo_map  &&  inpt->ClickInf.selected_btn != &squadron_manager )
            _mouseGrabbed = true;
    }

    if ( inpt->Buttons.Is(0) )
        rcrd->rotation_matrix = mat3x3::Ident();

    ypaworld_func163__sub2__sub1(this, fperiod, inpt);

    if ( _mouseGrabbed )
        ypaworld_func163__sub2__sub0(this, fperiod, inpt);

    if ( rcrd->field_80 == 16 )
    {
        recorder_set_bact_pos(bact, rcrd->field_44);
        bact->_rotation = rcrd->rotation_matrix;
    }
    else if ( rcrd->field_80 == 18 )
    {
        for ( NC_STACK_ypabact * &unit : _userRobo->GetKidList() )
        {
            if ( rcrd->field_84 == unit->_gid )
            {
                vec3d v35 = unit->_position + unit->_rotation.Transpose().Transform(rcrd->field_44);
                recorder_set_bact_pos(bact, v35);

                bact->_rotation = rcrd->rotation_matrix * unit->_rotation;
                break;
            }
        } 
    }
    else if ( rcrd->field_80 == 20 )
    {
        for ( NC_STACK_ypabact * &unit : _userRobo->GetKidList() )
        {
            if ( rcrd->ctrl_bact_id == unit->_gid )
            {
                vec3d a3a = unit->_position + unit->_rotation.Transpose().Transform(rcrd->field_44);
                recorder_set_bact_pos(bact, a3a);

                bact->_rotation = rcrd->rotation_matrix * unit->_rotation;
                break;
            }
        }
    }

    bact->_fly_dir = bact->_old_pos - bact->_position;

    float v39 = bact->_fly_dir.length();
    if ( v39 <= 0.0 )
    {
        bact->_fly_dir = vec3d::OX(1.0);
        bact->_fly_dir_length = 0;
    }
    else
    {
        bact->_fly_dir /= v39;

        if ( fperiod <= 0.0 )
            bact->_fly_dir_length = 0;
        else
            bact->_fly_dir_length = (v39 / fperiod) / 6.0;
    }

    bact->_tForm.Pos = bact->_position;
    bact->_tForm.SclRot = bact->_rotation;
}

void sub_445654(NC_STACK_ypaworld *yw, CmdStream *in, char *buf, const char *fmt, ...)
{
    FontUA::copy_position(in);

    va_list va;
    va_start(va, fmt);

    vsprintf(buf, fmt, va);

    va_end(va);

    FontUA::add_txt(in, yw->_screenSize.x, 1, buf);
}

void NC_STACK_ypaworld::debug_count_units()
{
    for (int i = 0; i < 8; i++)
    {
        _dbgSquadCounter[i] = 0;
        _dbgVehicleCounter[i] = 0;
        _dbgFlakCounter[i] = 0;
        _dbgRoboCounter[i] = 0;
        _dbgWeaponCounter[i] = 0;
    }

    _dbgTotalSquadCount = 0;
    _dbgTotalVehicleCount = 0;
    _dbgTotalFlakCount = 0;
    _dbgTotalWeaponCount = 0;
    _dbgTotalRoboCount = 0;

    for ( NC_STACK_ypabact * &robo : _unitsList )
    {
        _dbgRoboCounter[ robo->_owner ]++;

        if ( robo->_owner )
        {
            for ( NC_STACK_ypabact * &commander : robo->_kidList )
            {
                bool v5 = false;

                if ( commander->_bact_type == BACT_TYPES_GUN )
                {
                    v5 = true;
                    _dbgFlakCounter[ commander->_owner ]++;
                }
                else
                {
                    _dbgSquadCounter[ commander->_owner ]++;
                    _dbgVehicleCounter[ commander->_owner ]++;
                }

                _dbgWeaponCounter[ commander->_owner ] += commander->_missiles_list.size();

                for ( NC_STACK_ypabact * &unit : commander->_kidList )
                {
                    if ( v5 )
                        _dbgFlakCounter[ unit->_owner ]++;
                    else
                        _dbgVehicleCounter[ commander->_owner ]++;


                    _dbgWeaponCounter[ commander->_owner ] += unit->_missiles_list.size();
                }
            }
        }
    }

    for (int i = 0; i < 8; i++)
    {
        _dbgTotalSquadCount  += _dbgSquadCounter[i];
        _dbgTotalVehicleCount += _dbgVehicleCounter[i];
        _dbgTotalFlakCount  += _dbgFlakCounter[i];
        _dbgTotalWeaponCount  += _dbgWeaponCounter[i];
        _dbgTotalRoboCount += _dbgRoboCounter[i];
    }

    if ( _dbgTotalSquadCount > _dbgTotalSquadCountMax )
        _dbgTotalSquadCountMax = _dbgTotalSquadCount;

    if ( _dbgTotalVehicleCount > _dbgTotalVehicleCountMax )
        _dbgTotalVehicleCountMax = _dbgTotalVehicleCount;

    if ( _dbgTotalFlakCount > _dbgTotalFlakCountMax )
        _dbgTotalFlakCountMax = _dbgTotalFlakCount;

    if ( _dbgTotalWeaponCount > _dbgTotalWeaponCountMax )
        _dbgTotalWeaponCountMax = _dbgTotalWeaponCount;

    if ( _dbgTotalRoboCount > _dbgTotalRoboCountMax )
        _dbgTotalRoboCountMax = _dbgTotalRoboCount;
}

void NC_STACK_ypaworld::debug_info_draw(TInputState *inpt)
{
    if ( _showDebugMode == 0)
    {
        if ( sub_449678(inpt, Input::KC_F9) )
            _showDebugMode++;
    }
    else
    {

        CmdStream dbg_txt;
        dbg_txt.reserve(4096);
        char buf_sprintf[2048];

        FontUA::select_tileset(&dbg_txt, 15);
        FontUA::set_xpos(&dbg_txt, 8);
        FontUA::set_ypos(&dbg_txt, 16);

        int v104 = 0;

        if ( _showDebugMode == 1 )
        {
            debug_count_units();

            if ( !_buildDate.empty() )
            {
                sub_445654(this, &dbg_txt, buf_sprintf, "build id: %s", _buildDate.c_str());

                FontUA::next_line(&dbg_txt);
            }

            // (a friend who joined a running co-op mission sees the host's mission time: src/join_run_net.h)
            int this_time = GameClock::DisplaySeconds((uint32_t)((int64_t)_timeStamp + JoinRunNet::MissionTimeOrigin()), 1024); // game_clock.h
            int all_time;

            if ( _isNetGame )
                all_time = 0;
            else
                all_time = GameClock::DisplaySeconds((uint64_t)(uint32_t)_timeStamp + (uint32_t)_playersStats[1].ElapsedTime, 1024);

            sub_445654(
                      this,
                      &dbg_txt,
                      buf_sprintf,
                      "time: (this: %02d:%02d:%02d) (all: %02d:%02d:%02d)",
                      this_time / 60 / 60,
                      this_time / 60 % 60,
                      this_time % 60,
                      all_time / 60 / 60,
                      all_time / 60 % 60,
                      all_time % 60 );

            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "prof all: %d", _profileVals[PFID_FRAMETIME]);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "prof fprint: %d", _profileVals[PFID_MARKTIME]);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "prof gui: %d", _profileVals[PFID_GUITIME]);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "prof ai: %d", _profileVals[PFID_UPDATETIME]);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "prof rend: %d", _profileVals[PFID_RENDERTIME]);
            FontUA::next_line(&dbg_txt);
            
            sub_445654(this, &dbg_txt, buf_sprintf, "prof 2d rend: %d", _profileVals[PFID_NEWGUITIME]);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "prof net: %d", _profileVals[PFID_NETTIME]);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "sec type/wtype: %d/%d", _userUnit->_pSector->type_id, _userUnit->_pSector->PurposeType);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "beam energy: %d", _beamEnergyCapacity);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "num sqd: %d,%d", _dbgTotalSquadCount, _dbgTotalSquadCountMax);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "num vhcl: %d,%d", _dbgTotalVehicleCount, _dbgTotalVehicleCountMax);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "num flk: %d,%d", _dbgTotalFlakCount, _dbgTotalFlakCountMax);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "num robo: %d,%d", _dbgTotalRoboCount, _dbgTotalRoboCountMax);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "num wpn: %d,%d", _dbgTotalWeaponCount, _dbgTotalWeaponCountMax);
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "reload const: %d", _userRobo->_reload_const);
            FontUA::next_line(&dbg_txt);

            sub_445654(
                      this,
                      &dbg_txt,
                      buf_sprintf,
                      "num all vhcl: %d,%d,%d,%d,%d,%d,%d,%d",
                      _countUnitsPerOwner[0],
                      _countUnitsPerOwner[1],
                      _countUnitsPerOwner[2],
                      _countUnitsPerOwner[3],
                      _countUnitsPerOwner[4],
                      _countUnitsPerOwner[5],
                      _countUnitsPerOwner[6],
                      _countUnitsPerOwner[7]);
            FontUA::next_line(&dbg_txt);

            sub_445654(
                      this,
                      &dbg_txt,
                      buf_sprintf,
                      "rld ratio: %8.2f,%8.2f,%8.2f,%8.2f,%8.2f,%8.2f,%8.2f,%8.2f",
                      _reloadRatioPositive[0],
                      _reloadRatioPositive[1],
                      _reloadRatioPositive[2],
                      _reloadRatioPositive[3],
                      _reloadRatioPositive[4],
                      _reloadRatioPositive[5],
                      _reloadRatioPositive[6],
                      _reloadRatioPositive[7]);
            FontUA::next_line(&dbg_txt);

            if ( _invulnerable )
                sub_445654(this, &dbg_txt, buf_sprintf, "invulnerable: %s", "YES");
            else
                sub_445654(this, &dbg_txt, buf_sprintf, "invulnerable: %s", "NO");
            FontUA::next_line(&dbg_txt);
        }
        else if ( _showDebugMode == 2 )
        {
            if ( _GameShell && _isNetGame )
            {
                FontUA::next_line(&dbg_txt);
                FontUA::next_line(&dbg_txt);

                for (UserData::TNetPlayerData &pl : _GameShell->netPlayers)
                {
                    if ( pl.Status )
                    {
                        const char *v35;
                        const char *v36;

                        switch ( pl.Owner )
                        {
                        case 1:
                            v35 = "Resistance";
                            break;

                        case 3:
                            v35 = "Mykonier  ";
                            break;

                        case 4:
                            v35 = "Taerkasten";
                            break;

                        case 6:
                            v35 = "Ghorkov   ";
                            break;

                        default:
                            v35 = "Hae?!     ";
                            break;
                        }

                        switch ( pl.Status )
                        {
                        case 1:
                            v36 = "OK";
                            break;

                        case 2:
                            v36 = "makes trouble";
                            break;

                        case 3:
                            v36 = "left the game";
                            break;

                        case 4:
                            v36 = "Removed";
                            break;

                        default:
                            v36 = "Hae?!     ";
                            break;
                        }

                        sub_445654(this, &dbg_txt, buf_sprintf, "%s status: %s latency: %d", v35, v36, pl.Latency);

                        FontUA::next_line(&dbg_txt);
                    }
                }

                FontUA::next_line(&dbg_txt);

                sub_445654(this, &dbg_txt, buf_sprintf, "net send: %d bytes/sec", _GameShell->netsend_speed);
                FontUA::next_line(&dbg_txt);

                sub_445654(this, &dbg_txt, buf_sprintf, "net rcv: %d bytes/sec", _GameShell->netrecv_speed);
                FontUA::next_line(&dbg_txt);

                sub_445654(this, &dbg_txt, buf_sprintf, "packet: %d bytes", _GameShell->net_packet_size);
                FontUA::next_line(&dbg_txt);

                if ( _netInfoOverkill )
                    sub_445654(this, &dbg_txt, buf_sprintf, "WARNING: INFO OVERKILL");

                FontUA::next_line(&dbg_txt);

                if ( _netDriver )
                {
                    int v100[7];
                    _netDriver->GetStats(v100);

                    FontUA::next_line(&dbg_txt);

                    sub_445654(this, &dbg_txt, buf_sprintf, "thread send list now: %d", v100[0]);
                    FontUA::next_line(&dbg_txt);

                    sub_445654(this, &dbg_txt, buf_sprintf, "thread recv list now: %d", v100[1]);
                    FontUA::next_line(&dbg_txt);

                    sub_445654(this, &dbg_txt, buf_sprintf, "thread send list max: %d", v100[3]);
                    FontUA::next_line(&dbg_txt);

                    sub_445654(this, &dbg_txt, buf_sprintf, "thread recv list max: %d", v100[2]);
                    FontUA::next_line(&dbg_txt);

                    sub_445654(this, &dbg_txt, buf_sprintf, "send call now: %d", v100[4]);
                    FontUA::next_line(&dbg_txt);

                    sub_445654(this, &dbg_txt, buf_sprintf, "send call max: %d", v100[5]);
                    FontUA::next_line(&dbg_txt);

                    sub_445654(this, &dbg_txt, buf_sprintf, "send bugs: %d", v100[6]);
                    FontUA::next_line(&dbg_txt);
                }
            }
            else
            {
                sub_445654(this, &dbg_txt, buf_sprintf, "not a network game");
                FontUA::next_line(&dbg_txt);
            }
        }
        else if ( _showDebugMode == 3 )
        {
            for (int i = 0; i < 17; i++)
            {
                sub_445654(this, &dbg_txt, buf_sprintf, "slider[%d] = %f", i, inpt->Sliders[i]);
                FontUA::next_line(&dbg_txt);
            }

            std::string buf;

            for (int i = 0; i < 32; i++)
            {
                if ( inpt->Buttons.Is(i) )
                    buf += 'O';
                else
                    buf += '_';
            }

            sub_445654(this, &dbg_txt, buf_sprintf, buf.c_str());
            FontUA::next_line(&dbg_txt);

            sub_445654(this, &dbg_txt, buf_sprintf, "keycode = %d", inpt->KbdLastDown);
            FontUA::next_line(&dbg_txt);
        }
        else
        {
            int v109 = 0;
            int v110 = 0;

            for ( NC_STACK_ypabact * &bact : _unitsList )
            {
                if (v109)
                    break;

                if ( bact->_bact_type == BACT_TYPES_ROBO && bact->_owner != 1 ) // FIXME owner
                {
                    v110++;

                    if ( _showDebugMode - 3 <= v110 )
                    {
                        NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(bact);

                        v109 = 1;

                        sub_445654(this, &dbg_txt, buf_sprintf, "robo owner %d with energy %d / %d / %d / %d", robo->_owner, robo->_energy, robo->_roboBuildSpare, robo->_roboVehicleSpare, robo->_energy_max);
                        FontUA::next_line(&dbg_txt);

                        const char *v71;
                        const char *v73;

                        switch (robo->_roboBuildingDuty)
                        {
                        case 0x10:
                            v71 = "radar";
                            break;

                        case 0x20:
                            v71 = "powerstation";
                            break;

                        case 0x100:
                            v71 = "flak";
                            break;

                        case 0x20000:
                            v71 = "location";
                            break;

                        default:
                            v71 = "nothing";
                            break;
                        }

                        switch (robo->_roboVehicleDuty)
                        {
                        case 0:
                            v73 = "nothing";
                            break;

                        case 0x40:
                            v73 = "conquer";
                            break;

                        case 0x80:
                            v73 = "defense";
                            break;

                        case 0x80000:
                            v73 = "recon";
                            break;

                        case 0x200000:
                            v73 = "robo";
                            break;

                        default:
                            v73 = "powerstation";
                            break;
                        }

                        sub_445654(this, &dbg_txt, buf_sprintf, "    do build job   >%s<   and vhcl job   >%s<", v71, v73);
                        FontUA::next_line(&dbg_txt);

                        sub_445654(this, &dbg_txt, buf_sprintf, "    wait power %d, radar %d, flak %d, location %d",
                                         robo->_roboPowerDelay / 1000,
                                         robo->_roboRadarDelay / 1000,
                                         robo->_roboSafetyDelay / 1000,
                                         robo->_roboPositionDelay / 1000);

                        FontUA::next_line(&dbg_txt);

                        sub_445654(this, &dbg_txt, buf_sprintf, "    wait conquer %d, defense %d, recon %d, robo %d",
                                         robo->_roboConqDelay / 1000,
                                         robo->_roboEnemyDelay / 1000,
                                         robo->_roboExploreDelay / 1000,
                                         robo->_roboDangerDelay / 1000);
                        FontUA::next_line(&dbg_txt);

                        sub_445654(this, &dbg_txt, buf_sprintf, "    values  ");
                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboPowerDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "power -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "power %d, ", robo->_roboPowerValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboRadarDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "radar -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "radar %d, ", robo->_roboRadarValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboSafetyDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "flak -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "flak %d, ", robo->_roboSafetyValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboPositionDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "power -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "power %d, ", robo->_roboPositionValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboEnemyDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "defense -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "defense %d, ", robo->_roboEnemyValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboConqDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "conquer -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "conquer %d, ", robo->_roboConqValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboExploreDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "recon -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "recon %d, ", robo->_roboExploreValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboDangerDelay > 0 )
                            sub_445654(this, &dbg_txt, buf_sprintf, "robo -1, ");
                        else
                            sub_445654(this, &dbg_txt, buf_sprintf, "robo %d, ", robo->_roboDangerValue);

                        FontUA::next_line(&dbg_txt);

                        if ( robo->_roboState & NC_STACK_yparobo::ROBOSTATE_DOCKINUSE )
                            sub_445654(this, &dbg_txt, buf_sprintf, "dock energy %d time %d", robo->_roboDockEnerg, robo->_roboDockTime);
                    }
                }
            }

            if ( !v109 )
                v104 = 1;
        }


        FontUA::next_line(&dbg_txt);

        sub_445654(this, &dbg_txt, buf_sprintf, "fps: %d", _FPS);
        FontUA::next_line(&dbg_txt);

        sub_445654(this, &dbg_txt, buf_sprintf, "polys: %d,%d", _polysCount, _polysDraw);
        FontUA::next_line(&dbg_txt);

        FontUA::set_end(&dbg_txt);

        GFX::Engine.ProcessDrawSeq(dbg_txt);


        if ( v104 )
        {
            _showDebugMode = 0;
        }
        else
        {
            if ( sub_449678(inpt, Input::KC_F9) )
                _showDebugMode++;
        }
    }
}





void NC_STACK_ypaworld::HistoryAktCreate(NC_STACK_ypabact *bact)
{
    HistoryEventAdd( World::History::VhclCreate(bact->_owner, bact->_vehicleID, bact->_position.x * 256.0 / bact->_wrldSize.x, bact->_position.z * 256.0 / bact->_wrldSize.y) );
}

void NC_STACK_ypaworld::HistoryAktKill(NC_STACK_ypabact *bact)
{
    KillCredit::OnDeath(this, bact);   // a shared session's host: who gets this kill (kill_credit_hooks.h); the record is unchanged

    if ( bact->_killer )
    {
        uint8_t owners = (bact->_killer->_owner << 3) | bact->_owner;

        if ( bact->_killer->getBACT_viewer() || (bact->_killer->_status_flg & BACT_STFLAG_ISVIEW) )
            owners |= 0x80;

        if ( bact->getBACT_viewer() || (bact->_status_flg & BACT_STFLAG_ISVIEW) )
            owners |= 0x40;

        uint16_t vp = bact->_vehicleID;

        if ( bact->_bact_type == BACT_TYPES_ROBO )
            vp |= 0x8000;

        HistoryEventAdd( World::History::VhclKill(owners, vp, bact->_position.x * 256.0 / bact->_wrldSize.x, bact->_position.z * 256.0 / bact->_wrldSize.y) );
    }
}
