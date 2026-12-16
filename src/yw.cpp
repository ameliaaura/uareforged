#include "display_layout.h"
#include "display_fit.h"
#include "text_wrap.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#include "vr/vr_radio.h"
#endif
#include "import_page.h"
#include <inttypes.h>
#include <stdexcept>
#include <string.h>
#include <math.h>
#include <string>
#include "includes.h"
#include "yw.h"
#include "station_log.h"
#include "gfxsettings.h"
#include "reforge_marks.h"

#include "yw_internal.h"
#include "pad_page.h"
#include "look_switch.h"
#include "newcomer.h"
#include "cinema_page.h"
#include "pad_script.h"
#include "flyer_watch.h"
#include "test_reliability.h"
#include "skirmish.h"
#include "coop_page.h"
#include "coop_save_net.h"
#include "coop_map.h"
#ifndef __ANDROID__
#include "joy_script.h"
#include "winp.h"
#endif
#include "reforge.h"
#include "loaders.h"

#include "button.h"
#include "font.h"
#include "handover_rule.h"
#include "mg_sight.h"
#include "yparobo.h"
#include "windp.h"
#include "yw_net.h"
#include "log.h"
#include "gui/uacommon.h"
#include "gui/uamsgbox.h"
#include "env.h"
#include "system/inivals.h"
#include "locale/locale.h"
#include "ui_font_cover.h"
#include "version.h"
#include "usage_stats.h"
#include "system/radio.h"
#include "order_queue.h"
#include "teammate_link.h"
#include "ally_keys.h"
#include "coop_ping.h"
#include "system/perf.h"
#include "reforge_sky.h"
#include "bitmap.h"
#include "title_picture.h"
#include "options_layout.h"
#include "options_pages.h"
std::string OptionsRowText(const OptionsPages::Text &t); // yw_func2.cpp
#include "screen_sync.h"
#include "frame_limit.h"
#include "background_mode.h"
#include "monitor_choice.h"
#include "save_safety.h"
#include "report_box.h"
#include "remote_orders.h"
#include "shared_play.h"
#include "station_flight_game.h"
#include "coop_chat.h"
#include "coop_combat.h"
#include "coop_diag.h"
#include "coop_flow_net.h"
#include "coop_tactical.h"
#include "join_run_net.h"
#include "coop_flow.h"
#include "title_boxes.h"
#include "frame_rate.h"
#include <functional>
#include <map>

// Settings page, rows 15-16: with VR active the right half belongs to the
// comfort-vignette controls, so the left labels stop short of it.
static int VRRowLabelWidth(int full, int v120, int checkBoxWidth, int buttonsSpace)
{
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return v120 + checkBoxWidth + 2 * buttonsSpace;
#endif
    (void)v120; (void)checkBoxWidth; (void)buttonsSpace;
    return full;
}

// Settings page, rows 1-3: the page's three free-text rows. With VR active they
// hold the VR controls rows (header + two rows of buttons, see the VR block
// after the tunnel-vision widgets), so their text is replaced.
static std::string VRSettingsText(const std::string &flat, const char *vr)
{
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return vr;
#endif
    (void)vr;
    return flat;
}

// Options page: the "Modernised Videos" box. On the flat desktop page the same setting is
// ADVANCED > "Sharper cutscenes" (it follows the look), so the main page has no second box for it;
// the Quest and the VR page keep the box.
static bool OptionsVideosRow()
{
#ifdef __ANDROID__
    return true;
#else
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return true;
#endif
    return false;
#endif
}

// Options page, the title and the three intro rows (flat desktop): the 1998 text names a Direct3D
// device and a Help that never worked, and is clipped at 640x480; the new short lines say what the
// page does (a language without them keeps its 1998 translation).
static std::string OptionsIntro(uint32_t advId, const std::string &old1998)
{
#ifdef __ANDROID__
    (void)advId;
    return old1998;
#else
    return Locale::Text::Reworded(advId, old1998);
#endif
}

#ifdef UA_VR_ENABLED
// VR controls rows on the Settings page (button ids 1179-1184; 1183-1184 =
// cockpit frame + display rate on row 4, the page's empty spacer row).
std::string VRControlLabel(int id)
{
    switch ( id )
    {
    case 1179: return VR::GroundGripLabel(VR::GroundGripMode());
    case 1180: return VR::CrosshairLabel(VR::CrosshairColour());
    case 1181: return VR::MapBoardOn() ? "MAP BOARD: ON" : "MAP BOARD: OFF (2D MAP)";
    case 1182: return VR::StationTurnLabel(); // SNAP 30 / 45 / 20 / SMOOTH
    case 1183: return VR::CockpitFrameLabel(VR::CockpitFrameSetting()); // OPEN / OPEN+RIM / CLASSIC
    case 1184: return VR::DisplayRateLabel(VR::DisplayRateSetting());
    case 1185: return VR::FpsCounterOn() ? "FPS COUNTER: ON" : "FPS COUNTER: OFF"; // menu
    // shared with the pause panel's Settings page
    case 1176: { const int pct = VR::ComfortVignettePercent();
                 return fmt::sprintf("TUNNEL VISION: %s %d%%", VR::ComfortVignettePreset(pct), pct); }
    case 1178: return VR::CockpitShellsOn() ? "COCKPIT: ON" : "COCKPIT: OFF (PANEL)";
    case 1187: return VR::ControlsCardAuto() ? "CONTROLS CARD: AUTO" : "CONTROLS CARD: OFF";
    case 1188: return "RESTORE VR DEFAULTS"; // Options page, row 1 left
    // VR MODE + the Command Deck extras
    case 1190: return VR::CommandDeck() ? "VR MODE: COMMAND DECK" : "VR MODE: CLASSIC";
    case 1191: return VR::FieldOrders() ? "FIELD ORDERS: ON" : "FIELD ORDERS: OFF";
    case 1192: return VR::WristSquads() ? "WRIST SQUADS: ON" : "WRIST SQUADS: OFF";
    case 1193: return VR::SquadWheel() ? "SQUAD WHEEL: ON" : "SQUAD WHEEL: OFF";
    case 1194: return VR::MapWall() ? "MAP SIZE: WALL" : "MAP SIZE: TABLE";
    case 1196: return VR::DirectionalRadio() ? "DIRECTIONAL RADIO: ON" : "DIRECTIONAL RADIO: OFF"; // directional radio
    case 1197: return VR::QuickStation() ? "QUICK STATION: ON" : "QUICK STATION: OFF"; //
    case 1198: return VR::PanelsFree() ? "PANELS: FREE" : "PANELS: FIXED"; //
    case 1199: return "RESET PANELS"; //
    case 1195: return VR::CommandDeck() ? "COMMAND DECK" : "CLASSIC"; // shell Options button text (row label "VR Mode:")
    default: return " ";
    }
}

void VRRefreshControlRows(NC_STACK_button *page)
{
    if ( !page || !VR::Active() )
        return;
    for (int id = 1179; id <= 1185; id++)
        page->SetText(id, VRControlLabel(id));
    page->SetText(1172, VRControlLabel(1195)); // the Direct3D Device row is the VR MODE row in VR
}
#endif

extern yw_infolog info_log;

int vertMenuSpace;
int dword_5A50B2;
int dword_5A50B2_h;
int word_5A50AE;
int word_5A50BC;
int word_5A50BA;
int word_5A50BE;
int buttonsSpace;
int checkBoxWidth;

int dword_5A50B6;
int dword_5A50B6_h;

int scaledFontHeight;
int bottomButtonsY;
int button1LineWidth;
int bottomSecondBtnPosX;
int bottomThirdBtnPosX;

GuiList stru_5C91D0;

uint32_t bact_id = 0x10000;

// method 169
uint32_t dword_5A7A80;

NC_STACK_ypaworld::NC_STACK_ypaworld()
: _unitsList(this, NC_STACK_ypabact::GetKidRefNode, World::BLIST_UNITS)
, _deadCacheList(this, NC_STACK_ypabact::GetKidRefNode, World::BLIST_CACHE)
, _history(4096)
{
}

namespace World
{
int AssignParser::Handle(ScriptParser::Parser &parser, const std::string &p1, const std::string &p2)
{
	if ( !StriCmp(p1, "end") )
	{
		return ScriptParser::RESULT_SCOPE_END;
	}
	else if ( !p1.empty() && !p2.empty() )
	{
		Common::Env.SetPrefix(p1, p2);
		ypa_log_out("parsing assign.txt: set assign %s to %s\n", p1.c_str(), p2.c_str());
		return ScriptParser::RESULT_OK;
	}
	else
	{
		return ScriptParser::RESULT_BAD_DATA;
	}

    return ScriptParser::RESULT_UNKNOWN;
}

bool ParseAssignFile(const std::string &file)
{
	ScriptParser::HandlersList hndls{
		AssignParser::MakeParser()
	};

	return ScriptParser::ParseFile(file, hndls, 0);
}

}


bool NC_STACK_ypaworld::LoadProtosScript(const std::string &filename)
{
    std::string buf = Common::Env.SetPrefix("rsrc", "data:");

    ScriptParser::HandlersList parsers {
        new World::Parsers::VhclProtoParser(this),
        new World::Parsers::WeaponProtoParser(this),
        new World::Parsers::BuildProtoParser(this)
    };

    bool res = ScriptParser::ParseFile(filename, parsers, ScriptParser::FLAG_NO_SCOPE_SKIP);
    Common::Env.SetPrefix("rsrc", buf);

    return res;
}

bool NC_STACK_ypaworld::ProtosInit()
{
    _vhclProtos.resize(NUM_VHCL_PROTO);
    _weaponProtos.resize(NUM_WEAPON_PROTO);
    _buildProtos.resize(NUM_BUILD_PROTO);
    
    _roboProtos.reserve(NUM_ROBO_PROTO);
    _roboProtos.resize(1);    

    if ( !LoadProtosScript(_initScriptFilePath) )
        return false;

    return true;
}

int yw_InitSceneRecorder(NC_STACK_ypaworld *yw)
{
    yw->_replayRecorder = new TGameRecorder();
    return yw->_replayRecorder != NULL;
}

void yw_setInitScriptLoc(NC_STACK_ypaworld *yw)
{
    bool ok = false;
    FSMgr::FileHandle *fil = uaOpenFileAlloc("env:startup.def", "r");

    if (fil)
    {
        std::string line;
        if ( fil->ReadLine(&line) )
        {
            size_t en = line.find_first_of("\n;");
            if (en != std::string::npos)
                line.erase(en);

            yw->_initScriptFilePath = line;
            ok = true;
        }


        delete fil;
    }

    if (!ok)
        yw->_initScriptFilePath = "data:scripts/startup.scr";
}

size_t NC_STACK_ypaworld::Init(IDVList &stak)
{
    if ( !NC_STACK_nucleus::Init(stak) )
    {
        ypa_log_out("yw_main.c/OM_NEW: _supermethoda() failed!\n");
        return 0;
    }

    Common::Env.SetPrefix("rsrc", "mc2res");
    Common::Env.SetPrefix("data", "Data");
    Common::Env.SetPrefix("save", "Save");
    Common::Env.SetPrefix("help", "Help");
    Common::Env.SetPrefix("mov", "Data:mov");
    Common::Env.SetPrefix("levels", "Levels");
    Common::Env.SetPrefix("mbpix", "levels:mbpix");
    Common::Env.SetPrefix("locale", "locale");
    Common::Env.SetPrefix("scripts", "data:scripts");

    if ( !World::ParseAssignFile("env:assign.txt") )
        ypa_log_out("Warning, no env:assign.txt script.\n");

    yw_setInitScriptLoc(this);

    Locale::Text::SetLangDefault();
#ifdef UA_VR_ENABLED
    // a desktop VR session keeps the 0.8.5 texts (no built-in translations; Locale::Text::BuiltinsOn)
    Locale::Text::SetBuiltinGate([]() { return !VR::Active(); });
#endif
    ypaworld_func166("language"); // Load lang strings

//		if ( !make_CD_CHECK(1, 1, v10, v9) )
//		{
//			func1();
//			return NULL;
//		}

    _vhclModels.clear();
    ClearOverrideModels();

    if ( !ProtosInit() )
    {
        ypa_log_out("ERROR: couldn't initialize prototypes.\n");
        Deinit();
        return 0;
    }

    _screenSize = GFX::Engine.GetScreenSize();

    _unitsList.clear();
    _guiActive.clear();
    _deadCacheList.clear();


    _fxLimit = 16;
    _renderSectors = stak.Get<int32_t>(YW_ATT_VISSECTORS, YW_RENDER_SECTORS_DEF);
    _drawSectors = _renderSectors;
    _normalVizLimit = stak.Get<int32_t>(YW_ATT_NORMVISLIMIT, 1400);
    _simVizLimit = _normalVizLimit;
    _normalFadeLength = stak.Get<int32_t>(YW_ATT_FADELENGTH, 600);
    _skyVizLimit = stak.Get<int32_t>(YW_ATT_SKYVISLIMIT, 4200);
    _skyFadeLength = stak.Get<int32_t>(YW_ATT_SKYFADELENGTH, 1100);
    _mapSize.x = stak.Get<int32_t>(YW_ATT_MAPMAX_X, 64);
    _mapSize.y = stak.Get<int32_t>(YW_ATT_MAPMAX_Y, 64);
    _skyHeight = stak.Get<int32_t>(YW_ATT_SKYHEIGHT, -550);
    _skyRender = stak.Get<bool>(YW_ATT_SKYRENDER, true);
    _doEnergyRecalc = stak.Get<bool>(YW_ATT_DOENERGYRECALC, true);

    _buildDate = stak.Get<std::string>(YW_ATT_BUILD_DATE, "");
    
    for (char &chr : _buildDate)
    {
        chr = toupper(chr);
        if ( chr < ' ' || chr > 'Z' )
            chr = '*';
    }



    _buildHealthModelId[0] = 3;
    for (int i = 1; i <= 100; i++ )
        _buildHealthModelId[i] = 2;
    for (int i = 101; i <= 200; i++ )
        _buildHealthModelId[i] = 1;
    for (int i = 201; i < 256; i++ )
        _buildHealthModelId[i] = 0;

    for (int j = 0; j < 64; j++)
    {
        for (int i = 0; i < 64; i++)
        {
            _sqrtTable(j,i) = sqrt(j * j + i * i);
        }
    }

    _cells.Clear();
    
    if ( !yw_InitSceneRecorder(this) )
    {
        ypa_log_out("yw_main.c/OM_NEW: init scene recorder failed!\n");
        Deinit();
        return 0;
    }

    _shellGfxMode = Common::Point( GFX::DEFAULT_WIDTH, GFX::DEFAULT_HEIGHT );
    _gfxMode = Common::Point( GFX::DEFAULT_WIDTH, GFX::DEFAULT_HEIGHT );
    
    
            
    _shellDefaultRes = Common::Point(640, 480);
    _gameDefaultRes = Common::Point(640, 480);

    if ( !InitMapRegionsNet() )
    {
        ypa_log_out("yw_main.c/OM_NEW: yw_InitLevelNet() failed!\n");
        Deinit();
        return 0;
    }

    if ( !yw_InitNetwork(this) )
    {
        ypa_log_out("yw_main.c/OM_NEW: yw_InitNetwork() failed!\n");
        Deinit();
        return 0;
    }

    _doNotRender = false;
    
    UpdateGuiSettings();

    return 1;
}


size_t NC_STACK_ypaworld::Deinit()
{
    FreeGameDataCursors();
    dprintf("MAKE ME %s\n","ypaworld_func1");
    return NC_STACK_nucleus::Deinit();
}

void sub_445230(NC_STACK_ypaworld *yw)
{
    if ( yw->_viewerBact->getBACT_extraViewer() )
    {
        NC_STACK_ypabact *v4 = yw->_viewerBact;

        yw->_viewerPosition = v4->_position + v4->_rotation.Transpose().Transform(v4->_viewer_position);

        yw->_viewerRotation = yw->_viewerBact->_viewer_rotation;
    }
    else
    {
        yw->_viewerPosition = yw->_viewerBact->_position;

        yw->_viewerRotation = yw->_viewerBact->_rotation;
    }
}

size_t NC_STACK_ypaworld::Process(base_64arg *arg)
{
    extern GuiList gui_lstvw; //In yw_game_ui.cpp
    extern GuiList lstvw2; //In yw_game_ui.cpp
    extern bool SPEED_DOWN_NET; //In yw_net.cpp

    if ( (gui_lstvw.IsClosed() && lstvw2.IsClosed())
            || (arg->field_8->KbdLastHit != Input::KC_RETURN && arg->field_8->KbdLastHit != Input::KC_ESCAPE) )
    {
        _kbdLastKeyHit = Input::KC_NONE;
    }
    else
    {
        _kbdLastKeyHit = arg->field_8->KbdLastHit;
        arg->field_8->KbdLastHit = Input::KC_NONE;
        arg->field_8->KbdLastDown = Input::KC_NONE;
        arg->field_8->HotKeyID = -1;
    }

    _fireFrame++;   // every world frame, paused and held ones too (minigun burst and contact continuity)
    if ( ypaworld_func64__sub4(this, arg) )
    {
        // the Pause key or the background pause took this frame: as on a menu hold, the rate is measured again after
        // it (the mission clock does not move)
        FrameRate::RateRestart(_rateMode);
    }
    else
    {
        uint32_t v92 = profiler_begin();

        _netChatSystem = false;

        // a shared co-op mission: the Pause key asks for the shared pause (any player; the host decides, src/coop_flow_net.h)
        if ( _isNetGame && CoopFlowNet::PauseAvailable(this) &&
             (arg->field_8->HotKeyID == 32 || arg->field_8->KbdLastHit == Input::KC_PAUSE) )
        {
            CoopFlowNet::TogglePause(this);
            arg->field_8->HotKeyID = -1;
            arg->field_8->KbdLastHit = Input::KC_NONE;
        }

        // Single player: while the in-mission menu (or its confirm box) is open the
        // mission holds. The menu, the map and the frame are still drawn from the
        // current state, but no unit moves, no timer runs (game clock and the clock
        // the renderer sees both stand still), world sounds go quiet (as in the 1998
        // pause) and no script, radio or recorder step runs. Closing the menu goes on
        // from the same moment. A shared co-op mission holds the same way on the host and every mirror while the shared
        // pause is on (the network is still read and sent below: nobody times out, the pause can be lifted).
        bool hold = !_doNotRender && _userUnit && (yw_MenuHoldsMission(this) || CoopFlowNet::Held());
        if ( hold )
        {
            if ( !_menuHoldActive )
            {
                _menuHoldActive = true;
                _menuHoldTimeStamp = arg->TimeStamp - arg->DTime;
                ypa_log_out("in-mission menu: mission held\n");
                if ( PadScript::Active() )
                    fprintf(stderr, "pad script: in-mission menu: mission held\n");
            }
            arg->TimeStamp = _menuHoldTimeStamp;
        }
        else if ( _menuHoldActive )
        {
            _menuHoldActive = false;
            arg->TimeStamp = _menuHoldTimeStamp + arg->DTime;
            ypa_log_out("in-mission menu: mission goes on\n");
            if ( PadScript::Active() )
                fprintf(stderr, "pad script: in-mission menu: mission goes on\n");
        }

        if ( _screenShotSeq )
        {
            arg->TimeStamp -= arg->DTime;
            arg->field_8->Period = 40;
            arg->DTime = 40;
            arg->TimeStamp += arg->DTime;
        }

        if ( _userUnit )
        {
            if ( _framesElapsed == 1 )
            {
                _viewerPosition = _userUnit->_position;
                _viewerRotation = _userUnit->_rotation;
            }

            vec3d a3 = _userUnit->_fly_dir * _userUnit->_fly_dir_length;

            if ( hold ) // the listener far above the world, as the 1998 pause does
                SFXEngine::SFXe.sub_423EFC(1, _viewerPosition + vec3d::OY(50000.0), vec3d(0.0), mat3x3::Ident());
            else
                SFXEngine::SFXe.sub_423EFC(arg->DTime, _viewerPosition, a3, _viewerRotation);
        }

        if ( _framesElapsed == 1 )
        {
            // a look switch reloads the mission from a snapshot (src/look_switch.h): not a new start
            const bool lookReload = LookSwitch::TakeReloadStart();
            if ( !lookReload )
            {
                yw_arg159 arg159;
                arg159.unit = _userRobo;
                arg159.Priority = 128;
                arg159.MsgID = 41;

                ypaworld_func159(&arg159);
            }
            LookSwitch::MissionStarted(this, lookReload);
            Newcomer::MissionStarted(this, lookReload); // beginner tip cards (training missions only)

            // the controller settings the mission plays with (logs and harnesses)
            fprintf(stderr, "input: level %d joystick %s, tank stick layout %s, invert aim tanks %s, aircraft %s\n", _levelInfo.LevelID,
                    (_preferences & World::PREF_JOYDISABLE) ? "off" : "on", (_preferences & World::PREF_ALTJOYSTICK) ? "AIM" : "DRIVE",
                    (_preferences & World::PREF_INVERTAIM_TANK) ? "on" : "off", (_preferences & World::PREF_INVERTAIM_AIR) ? "on" : "off");
            PadScript::MissionStarted(); // dev aid UA_PAD_SCRIPT (inert unless set)
#ifndef __ANDROID__
            NC_STACK_winp::StickMissionStarted(); // throttle levers wait until moved (src/joy_devices.h)
            JoyScript::MissionStarted(); // dev aid UA_JOY_SCRIPT (inert unless set)
#endif
        }
#ifndef __ANDROID__
        JoyScript::GameFrame(this);      // dev aid UA_JOY_SCRIPT / UA_JOY_TAKE (inert unless set)
#endif

        ypaworld_func64__sub6(this);
        ypaworld_EmitAiStats(this, arg->TimeStamp);   // UA_AI_STATS (inert unless env set)
        ypaworld_func64__sub2(this);

        if ( !_doNotRender )
        {
            // the CONTROLLER BUTTONS page (over the in-mission menu) takes all input
            if ( PadPage::IsOpen() )
            {
                if ( !ReportBox::IsOpen() ) // the report box open over it: nothing may be taken as a binding
                    PadPage::Handle(this, arg->field_8);
                yw_DskRefreshUnderPadPage(this); // the controller settings rows under it follow its changes
            }
            else
                LookSwitch::HandleInput(this, arg->field_8); // F10 / Shift+F10: look switch, compare screenshot
            Newcomer::HandleInput(this, arg->field_8);       // a tip card on screen: a fresh key / click lets it go (input kept)
            LookSwitch::BenchInput(this, arg->field_8);      // the first-start benchmark: Esc skips it

            // Precompute input (add mouse turn); not on a frame the co-op chat line holds (src/coop_chat.h): no stick,
            // lever, brake or pointer input is made from its masked input
            if ( !CoopChat::HeldThisFrame() )
                ypaworld_func64__sub1(arg->field_8);
#ifdef UA_TEST_HOOKS
            CoopChat::TestWatchInput(arg->field_8);   // test aid UA_TEST_CHAT "watch": what the vehicle gets
#endif
#ifndef __ANDROID__
            JoyScript::GameInput(arg->field_8); // dev aid UA_JOY_SCRIPT: what the vehicle gets (inert unless set)
#endif

            // dev aid UA_PAD_SCRIPT: what the mission got from the controller (the
            // fire / machine gun / missile cam / brake buttons, throttle, keys, hotkeys)
            if ( PadScript::Active() )
            {
                TInputState *in = arg->field_8;
                static const char *const names[4] = { "fire", "missile cam", "machine gun", "brake" };
                static bool was[4] = {};
                static int wasThr = 0;
                for (int i = 0; i < 4; i++)
                {
                    const bool on = in->Buttons.Is(i);
                    if ( on != was[i] )
                        fprintf(stderr, "pad script: game sees %s %s\n", names[i], on ? "down" : "up");
                    was[i] = on;
                }
                const int thr = in->Sliders[14] > 0.5 ? 1 : (in->Sliders[14] < -0.5 ? -1 : 0); // forward = -300 axis = +1 slider
                if ( thr != wasThr )
                    fprintf(stderr, "pad script: game sees throttle %s\n", thr > 0 ? "forward" : (thr < 0 ? "back" : "released"));
                wasThr = thr;
                if ( in->KbdLastHit == Input::KC_ESCAPE || in->KbdLastHit == Input::KC_PAUSE )
                    fprintf(stderr, "pad script: game sees key %s\n", in->KbdLastHit == Input::KC_ESCAPE ? "Esc" : "Pause");
                if ( in->HotKeyID >= 0 )
                    fprintf(stderr, "pad script: game sees hotkey %d\n", in->HotKeyID);
            }

            TClickBoxInf *winp = &arg->field_8->ClickInf;

            if ( _mouseCursorHidden )
            {
                if ( winp->move.ScreenPos != _mouseCursorHidePos )
                    _mouseCursorHidden = false;
            }
            else
            {
                if ( arg->field_8->KbdLastHit != Input::KC_NONE )
                {
                    if ( arg->field_8->KbdLastHit != Input::KC_LMB && arg->field_8->KbdLastHit != Input::KC_RMB && arg->field_8->KbdLastHit != Input::KC_MMB && !(arg->field_8->Buttons.Is(4)) )
                    {
                        _mouseCursorHidden = true;
                        _mouseCursorHidePos = winp->move.ScreenPos;
                    }
                }
            }
        }

        if ( !hold )
            _timeStamp += arg->DTime;
        _frameTime = arg->DTime;
        _framesElapsed++;

        _updateMessage.user_action = World::DOACTION_0;
        _updateMessage.gTime = _timeStamp;
        _updateMessage.frameTime = arg->DTime;
        _updateMessage.units_count = 0;
        _updateMessage.inpt = arg->field_8;
        _FPS = 1024 / arg->DTime;
        _profileVals[PFID_FPS] = _FPS;

        const bool sharedHistory = g_netShared.Active();   // a shared co-op mission: the marker waits for the hold decision
        if ( !hold && !sharedHistory )
            HistoryEventAdd(World::History::Frame(_timeStamp));

        uint32_t v22 = profiler_begin();
        
        if ( _isNetGame )
            yw_NetMsgHndlLoop(this);

        // a shared pause that came in this frame's messages holds this very frame, before any gameplay work (the frame's
        // time step is taken back, no unit, order or timer moves)
        if ( !hold && _isNetGame && !_doNotRender && _userUnit && CoopFlowNet::Held() )
        {
            hold = true;
            _timeStamp -= arg->DTime;
            _updateMessage.gTime = _timeStamp;
            if ( !_menuHoldActive )
            {
                _menuHoldActive = true;
                _menuHoldTimeStamp = arg->TimeStamp - arg->DTime;
            }
            arg->TimeStamp = _menuHoldTimeStamp;
        }
        if ( _isNetGame )
            CoopFlowNet::NoteHold(this, hold);   // test builds: the world's fingerprint when a shared hold begins and ends
        if ( _isNetGame && CoopTactical::g_on )
            CoopTactical::NoteHold(this, CoopFlowNet::Held());   // players' marks, gauges and messages (src/coop_tactical.h)
        if ( _isNetGame && g_netShared.Active() )
        {
            CoopDiag::Frame(arg->DTime, CoopFlowNet::Held());   // the local diagnostics' frame times and pauses (src/coop_diag.h)
            CoopDiag::MissionPoll(this);                        // ... an export written meanwhile: said in the message lines
        }

        // a shared mission: the history's frame marker once the hold is decided (a frame taken back by a shared pause
        // writes none, so the markers never go back), before this frame's gameplay events
        if ( !hold && sharedHistory )
            HistoryEventAdd(World::History::Frame(_timeStamp));

        if ( !_isNetGame || _levelInfo.State != TLevelInfo::STATE_ABORTED )
        {
            _profileVals[PFID_NETTIME] = profiler_end(v22);

            uint32_t v23 = profiler_begin();

            for (cellArea &cell : _cells)
            {
                cell.view_mask = cellArea::ViewMask(cell.owner);
                cell.UnhideMask = 0;
            }

            for (NC_STACK_ypabact* &unit : _unitsList)
                unit->MarkSectorsForView();

            _profileVals[PFID_MARKTIME] = profiler_end(v23);

            if ( !_doNotRender )
            {
                GFX::Engine.BeginFrame();
                /*_win3d->setRSTR_BGpen(0);
                _win3d->raster_func192(NULL);*/
            }

            ypaworld_func64__sub15(this);
            ypaworld_func64__sub16(this);
            ypaworld_func64__sub17(this);
            sub_4C40AC();
            if ( !hold )
            {
                ypaworld_func64__sub9(this);
                ypaworld_func64__sub19();
                BuildingConstructUpdate(arg->DTime);
            }

            if ( !_doNotRender )
            {
                uint32_t v33 = profiler_begin();

                ypaworld_func64__sub8(this);
                ypaworld_func64__sub7(arg->field_8);

                sub_445230(this);

                ypaworld_func64__sub14(this);
                ypaworld_func64__sub21(arg->field_8);

                _profileVals[PFID_GUITIME] = profiler_end(v33);
            }

            // the 1998 or the high-rate rules for this frame (frame_rate.h): chosen after the menus' live settings (a cap
            // or sync change in the network game menu, where the battle runs on, applies on its own frame) and before
            // the power sweep and the units; a hold (menu, pause) starts the choice over
            if ( hold )
                FrameRate::RateRestart(_rateMode);
            else
                FrameRate::RateUpdate(_rateMode, arg->DTime, GFX::Engine.PacedHz());

            if ( _doEnergyRecalc && !hold )
            {
                // one step of the power sweep per 60 fps frame of game time (1998: per rendered frame)
                for ( int n = FrameRate::SweepSteps(_powerSweepAcc, arg->DTime, _rateMode.high); n > 0; n-- )
                    DoSectorsEnergyRecalc();
            }

            if ( _replayRecorder->do_record && !hold )
                recorder_update_time(this, arg->DTime);

            _guiVisor.field_0 = 0;
            _guiVisor.field_4 = 0;

            _ownerOldCellUserUnit = _userUnit->_pSector->owner;

            uint32_t v37 = profiler_begin();
            
#ifdef UA_VR_ENABLED
            VR::CommandWorldHook(this); // VR command layer -> _updateMessage (no-op when VR is off)
#endif
            // Do user commands before any unit state can be changed
            if (_userRobo && !hold)
            {
                // a shared-station guest sends its click to the host instead (src/remote_orders.h; inert unless bound),
                // and the drive lease runs (src/shared_play.h; inert outside a shared mission)
                SharedPlay::Frame(this);
                RemoteOrders::TestFrame(this);
                // a shared station's guest executes no order here: its clicks went to the host above, and an interface
                // action that is not an order is dropped (src/net_shared.h)
                const bool sharedGuest = yw_NetSharedSwallowOrders(this);
                RemoteOrders::BeforeUserCommands(this, &_updateMessage);
                yw_NetSharedDropLeftover(this);
                if (!sharedGuest && _userRobo->_bact_type == BACT_TYPES_ROBO)
                    ((NC_STACK_yparobo *)_userRobo)->HandleUserCommands(&_updateMessage);
                RemoteOrders::HostRun(this);   // the host: guests' orders in arrival order, through the same click path
            }
            // orders that are not the player's clicks (src/order_queue.h), then the allied station as a teammate
            // (src/teammate_link.h): both do nothing in a mission without them
            Teammate::BeforeOrders(this, hold);   // the player's requests first: a hold holds back the queue below
            if ( !hold )
            {
                Orders::ScriptUpdate(this);
                Orders::Run(this);
            }
            Teammate::Frame(this, hold);

#ifdef UA_TEST_HOOKS
            if ( !hold && _isNetGame )
                CoopSaveNet::TestStep(this);   // test aid UA_TEST_RESUME_WEAK: a hit due on the first simulation step
#endif
            for ( NC_STACK_ypabact *unit : _unitsList.safe_iter() )
            {
                if ( hold )
                    break;

                // a station another machine simulates is a copy here (versus: every station but this machine's own;
                // shared station: none on the host, all of them on a guest)
                if (_isNetGame && unit->_bact_type == BACT_TYPES_ROBO && !NetSimulatesRobo(unit))
                    unit->NetUpdate(&_updateMessage);
                else
                    unit->Update(&_updateMessage);

                _updateMessage.units_count++;
            }
            yw_NetSharedGuestView(this, hold);   // a shared station's guest, or a held shared host: the camera (src/net_shared.h)

            _profileVals[PFID_UPDATETIME] = profiler_end(v37);
#ifdef UA_TEST_HOOKS
            if ( !hold )
            {
                ypaworld_SpeedProbe(this);
                ypaworld_SaveLoadProbe(this);
                ypaworld_FlyerWatch(this);
                StationLog::Frame(this);   // test aid UA_STATION_LOG (src/station_log.h)
                ypaworld_ReliabilityProbe(this);
                Skirmish::Update(this);
            }
#endif

            sub_445230(this);

            uint32_t v41 = profiler_begin();

            if ( _isNetGame )
            {
                if ( arg->DTime == 1 )
                    _netFlushTimer -= 20;
                else
                    _netFlushTimer -= arg->DTime;

                if ( _netFlushTimer <= 0 )
                {

                    uint32_t v44 = _netDriver->FlushBroadcastBuffer();

                    _GameShell->netsend_count += v44;

                    if ( !_GameShell->net_packet_min || v44 < _GameShell->net_packet_min )
                        _GameShell->net_packet_min = v44;

                    if ( v44 > _GameShell->net_packet_max )
                        _GameShell->net_packet_max = v44;

                    if ( v44 )
                        _GameShell->net_packet_cnt++;

                    if ( SPEED_DOWN_NET )
                        _netFlushTimer = 1500;
                    else
                        _netFlushTimer = _GameShell->flush_time_norm;
                }
            }
            _profileVals[PFID_NETTIME] += profiler_end(v41);

            // a skirmish (skirmish.h): its start line and its end rule
            if ( !hold )
                Skirmish::Frame(this);
            // a co-op host: the shared station's real destruction ends the mission as lost (src/coop_page.h)
            if ( !hold )
                CoopPage::MissionFrame(this);

            if ( _userUnit )
            {
                if ( _GameShell )
                {
                    _GameShell->samples1_info.Position = _userUnit->_position;
                    SFXEngine::SFXe.UpdateSoundCarrier(&_GameShell->samples1_info);
                }
            }

            //ypaworld_func64__sub22(this); // scene events
            
            if ( !hold )
            {
                if (_script)
                    _script->CallUpdate(_timeStamp, arg->DTime);

                VoiceMessageUpdate(); // update sound messages

                // UA_RADIO=1 only: poll the flavour-chatter sidecar (self-throttled
                // to ~250ms) and push any line into the info log. No-op otherwise.
                Radio::Update(this, _timeStamp);
            }

            const mat3x3 &v57 = SFXEngine::SFXe.sb_0x424c74();
            TF::TForm3D *v58 = TF::Engine.GetViewPoint();

#ifdef UA_VR_ENABLED
            // VR: the cockpit never shakes (sickness); the audio update above
            // still runs, and the shake already reaches the rumble/haptics path
            // (yw_game.cpp SndGetTopShake -> Input FF_TYPE_SHAKE).
            if ( !VR::SuppressViewShake(v57.m00 + v57.m11 + v57.m22) ) // shake angle -> haptics (cockpit)
#endif
            if ( !hold ) // held: no unit update resets the view, so no shake on top
                v58->SclRot = v57 * v58->SclRot;

            if ( !hold )
            {
                if ( _replayRecorder->do_record )
                    recorder_write_frame();

                ypaworld_func64__sub3(this);
            }

            if ( !_doNotRender )
            {
                uint32_t v62 = profiler_begin();

                if ( _userUnit->_cellId ) // if cell is not 0,0
                {
                    if ( hold )
                    {
                        // particles, trails and animated textures stand still too
                        base_64arg held = *arg;
                        held.DTime = 0;
                        RenderGame(&held, 1);
                        arg->field_C = held.field_C;
                    }
                    else
                        RenderGame(arg, 1);

                    if ( _isNetGame )
                        yw_NetDrawStats(this);
                }
                
                debug_info_draw(arg->field_8);
                yw_DrawSaveNotice(this);
                CoopChat::DrawInMission(this); // the co-op chat over the game (nothing outside a shared session)
                CoopFlowNet::DrawPause(this); // a shared co-op pause: who paused (nothing otherwise)
                ReportBox::Draw(this); // Send Feedback (src/report_box.h): last, over everything; nothing unless open

                GFX::Engine.EndFrame();

                _profileVals[PFID_RENDERTIME] = profiler_end(v62);
            }

            FFeedback_Update(); // Do vibrate joystick

            sb_0x447720(this, arg->field_8); // Snaps/ start/stop recording

            _profileVals[PFID_FRAMETIME] = profiler_end(v92);
            _profileVals[PFID_POLYGONS] = _polysDraw;

            ProfileCalcValues();

            if ( !_doNotRender )
            {
                if ( _netChatSystem )
                {
                    _doNotRender = true;

                    dprintf("MAKE ME %s (multiplayer part Messaging)\n", "ypaworld_func64");

//          v66 = get_lang_string(650, "MESSAGE TO");
//
//          sprintf(&v68, "%s %s", v66, yw->field_762E);
//
//          memset(&dlgBox, 0, 40);
//
//          dlgBox.title = &v68;
//          dlgBox.ok = get_lang_string(2, "OK");
//          dlgBox.cancel = get_lang_string(3, "CANCEL");
//          dlgBox.result = 0;
//          dlgBox.timer_context = yw;
//          dlgBox.maxLen = 64;
//          dlgBox.time = 250;
//          dlgBox.startText = "";
//          dlgBox.timer_func = sub_44674C;
//
//          yw->win3d->windd_func322(&dlgBox);
//
                    _doNotRender = false;
//
//          if ( dlgBox.result )
//            sub_4D9418(yw, dlgBox.result, yw->field_762E, yw->field_762A);
                }
            }

            if ( !_helpURL.empty() )
            {
                const std::string help_link = _helpURL;
                _helpURL.clear();

                ypaworld_func185(&help_link); //launch online help
            }

            //exit(1);
        }
    }

    return 1;
}

void sub_47C1EC(NC_STACK_ypaworld *yw, TMapGem *gemProt, int *a3, int *a4)
{
    switch ( yw->_GameShell->netPlayerOwner )
    {
    case 1:
        *a3 = gemProt->NwVprotoNum1;
        *a4 = gemProt->NwBprotoNum1;
        break;

    case 6:
        *a3 = gemProt->NwVprotoNum2;
        *a4 = gemProt->NwBprotoNum2;
        break;

    case 3:
        *a3 = gemProt->NwVprotoNum3;
        *a4 = gemProt->NwBprotoNum3;
        break;

    case 4:
        *a3 = gemProt->NwVprotoNum4;
        *a4 = gemProt->NwBprotoNum4;
        break;

    default:
        *a3 = 0;
        *a4 = 0;
        break;
    }
}

void sub_47C29C(NC_STACK_ypaworld *yw, cellArea *cell, int a3)
{
    TMapGem &gem = yw->_techUpgrades[a3];

    int a3a, a4;
    sub_47C1EC(yw, &gem, &a3a, &a4);

    yw->_upgradeId = a3;
    yw->_upgradeTimeStamp = yw->_timeStamp;
    yw->_upgradeVehicleId = a3a;
    yw->_upgradeWeaponId = 0;
    yw->_upgradeBuildId = a4;

    if ( a3a )
    {
        yw->_vhclProtos[a3a].disable_enable_bitmask = 0;
        yw->_vhclProtos[a3a].disable_enable_bitmask |= 1 << yw->_GameShell->netPlayerOwner;
    }

    if ( a4 )
    {
        yw->_buildProtos[a4].EnableMask = 0;
        yw->_buildProtos[a4].EnableMask |= 1 << yw->_GameShell->netPlayerOwner;
    }

    yw_arg159 v14;
    v14.txt = Locale::Text::Feedback(Locale::FEEDBACK_TECHUP);
    v14.unit = 0;
    v14.Priority = 48;

    if ( gem.Type )
        v14.MsgID = World::Log::GetUpgradeLogID(gem.Type);
    else
        v14.MsgID = 0;

    yw->ypaworld_func159(&v14);

    if ( yw->_isNetGame && yw->_netExclusiveGem )
    {
        uamessage_upgrade upMsg;
        upMsg.msgID = UAMSG_UPGRADE;
        upMsg.owner = yw->_GameShell->netPlayerOwner;
        upMsg.enable = 1;
        upMsg.upgradeID = a3;

        yw->NetBroadcastMessage(&upMsg, sizeof(upMsg), true);
    }

    cell->PurposeType = cellArea::PT_TECHDEACTIVE;
}

void ypaworld_func129__sub1(NC_STACK_ypaworld *yw, cellArea *cell, int a3)
{
    TMapGem &gem = yw->_techUpgrades[a3];

    int a3a;
    int a4;

    sub_47C1EC(yw, &gem, &a3a, &a4);

    if ( a3a )
        yw->_vhclProtos[a3a].disable_enable_bitmask = 0;

    if ( a4 )
        yw->_buildProtos[a4].EnableMask = 0;

    std::string v13 = Locale::Text::Feedback(Locale::FEEDBACK_TECHDOWN) + gem.MsgDefault;

    yw_arg159 arg159;
    arg159.unit = 0;
    arg159.Priority = 80;
    arg159.txt = v13;
    arg159.MsgID = 29;

    yw->ypaworld_func159(&arg159);

    if ( yw->_isNetGame )
    {
        uamessage_upgrade upMsg;
        upMsg.msgID = UAMSG_UPGRADE;
        upMsg.owner = yw->_GameShell->netPlayerOwner;
        upMsg.enable = 0;
        upMsg.upgradeID = a3;

        yw->NetBroadcastMessage(&upMsg, sizeof(upMsg), true);
    }

    cell->PurposeIndex = 0;
    cell->PurposeType = cellArea::PT_NONE;
}

void NC_STACK_ypaworld::yw_ActivateWunderstein(cellArea *cell, int gemid, bool quiet)
{
    // a quiet replay leaves what the interface shows of the last technology as it was
    const int keepV = _upgradeVehicleId, keepB = _upgradeBuildId, keepW = _upgradeWeaponId, keepId = _upgradeId;
    const uint32_t keepT = _upgradeTimeStamp;
    _upgradeVehicleId = 0;
    _upgradeBuildId = 0;
    _upgradeWeaponId = 0;

    _upgradeId = gemid;
    _upgradeTimeStamp = _timeStamp;

    TMapGem &gem = _techUpgrades[gemid];

    if ( !gem.ScriptFile.empty() )
    {
        if ( !LoadProtosScript(gem.ScriptFile) )
            ypa_log_out("yw_ActivateWunderstein: ERROR parsing script %s.\n", gem.ScriptFile.c_str());
    }
    else
    {
        std::string tmp = Common::Env.SetPrefix("rsrc", "data:");

        ScriptParser::HandlersList parsers {
            new World::Parsers::VhclProtoParser(this),
            new World::Parsers::WeaponProtoParser(this),
            new World::Parsers::BuildProtoParser(this)
        };

        ScriptParser::ParseStringList(gem.ActionsList, parsers, ScriptParser::FLAG_NO_SCOPE_SKIP);
        Common::Env.SetPrefix("rsrc", tmp);
    }

    if ( quiet )
    {
        _upgradeVehicleId = keepV;
        _upgradeBuildId = keepB;
        _upgradeWeaponId = keepW;
        _upgradeId = keepId;
        _upgradeTimeStamp = keepT;
        cell->PurposeType = cellArea::PT_TECHDEACTIVE;
        return;
    }

    yw_arg159 arg159;
    arg159.unit = NULL;
    arg159.Priority = 48;
    arg159.txt = Locale::Text::Feedback(Locale::FEEDBACK_TECHUP);

    if ( gem.Type )
        arg159.MsgID = World::Log::GetUpgradeLogID(gem.Type);
    else
        arg159.MsgID = 0;

    ypaworld_func159(&arg159);

    cell->PurposeType = cellArea::PT_TECHDEACTIVE;
}

void sub_44FD6C(NC_STACK_ypaworld *yw, const cellArea &cell, int bldX, int bldY)
{
    Common::Point dist = yw->_viewerBact->_cellId.AbsDistance( cell.CellId );
  
    if ( dist.x + dist.y <= (yw->_renderSectors - 1) / 2 )
    {
        const TLego &v10 = yw->_legoArray[  yw->GetLegoBld(&cell, bldX, bldY) ];

        vec3d ttt = World::SectorIDToCenterPos3( cell.CellId );
        ttt.y = cell.height;

        if ( cell.SectorType != 1 )
        {
            ttt.x += (bldX - 1) * 300.0;
            ttt.z += (bldY - 1) * 300.0;
        }

        ReforgeMarks::OnBuilding(yw, ttt, cell.SectorType == 1); // gfx MARKS (no-op at level 0)
        
        for (const TLego::ExFX &fx : v10.Explosions)
        {
            if ( fx.Index >= yw->_fxLimit )
                break;

            ypaworld_arg146 arg146;
            arg146.vehicle_id = fx.ObjectID;
            arg146.pos = fx.Position + ttt;

            NC_STACK_ypabact *boom = yw->ypaworld_func146(&arg146);

            if ( boom )
            {
                boom->_owner = 0;

                setState_msg arg78;
                arg78.newStatus = BACT_STATUS_DEAD;
                arg78.setFlags = BACT_STFLAG_DEATH1;
                arg78.unsetFlags = 0;
                boom->SetState(&arg78);

                yw->ypaworld_func134(boom);

                bact_arg83 arg83;
                arg83.pos = arg146.pos;
                arg83.energ = 40000;
                arg83.pos2.x = fx.Position.x;
                arg83.pos2.y = -150.0;
                arg83.pos2.z = fx.Position.z;

                float tmp = arg83.pos2.length();

                if ( tmp > 0.1 )
                    arg83.pos2 /= tmp;

                arg83.force = 30.0;
                arg83.mass = 50.0;

                boom->ApplyImpulse(&arg83);
            }
        }
    }
}

void ypaworld_func129__sub0(NC_STACK_ypaworld *yw, const cellArea &cell, yw_arg129 *arg)
{
    if ( cell.PurposeType == cellArea::PT_POWERSTATION )
    {
        if ( cell.owner == yw->_userRobo->_owner )
        {
            if ( arg->unit )
            {
                if ( !Relations::Friendly(yw->_userRobo->_owner, arg->unit->_owner) && yw->_timeStamp - yw->_msgTimestampPSUnderAtk > 5000 )
                {
                    yw->_msgTimestampPSUnderAtk = yw->_timeStamp;

                    yw_arg159 arg159;
                    arg159.unit = NULL;
                    arg159.Priority = 77;
                    arg159.MsgID = 33;

#ifdef UA_VR_ENABLED
                    VRRadio::SetNextEventPos(cell.CenterPos, 33); // the attacked power station
#endif
                    yw->ypaworld_func159(&arg159);
                }
            }
        }
    }
}



void NC_STACK_ypaworld::ypaworld_func129(yw_arg129 *arg)
{
    Common::Point sec = World::PositionToSectorID( arg->pos );
    cellArea &cell = _cells.At(sec);

    if ( cell.IsGamePlaySector() && cell.PurposeType != cellArea::PT_CONSTRUCTING )
    {
        int v8 = (int)(arg->pos.x / 150.0) % 8;

        int v10;

        if ( v8 < 3 )
            v10 = 1;
        else if ( v8 < 5)
            v10 = 2;
        else
            v10 = 3;

        v8 = (int)(-arg->pos.z / 150.0) % 8;

        int v14;

        if ( v8 < 3 )
            v14 = 1;
        else if ( v8 < 5)
            v14 = 2;
        else
            v14 = 3;

        if ( v10 && v14 )
        {
            int bldY;
            int bldX;

            if ( cell.SectorType == 1 )
            {
                bldY = 0;
                bldX = 0;
            }
            else
            {
                bldX = v10 - 1;
                bldY = 2 - (v14 - 1);
            }

            int v16 = cell.buildings_health.At(bldX, bldY);

            // in 64 bits: a large hit energy times the shield factor must not overflow (then kept to 0-255 below)
            const long long dmg = (long long)arg->field_10 * (100 - _legoArray[  GetLegoBld(&cell, bldX, bldY)  ].Shield ) / 100 / 400;
            int v34 = (int)std::max<long long>(-1, std::min<long long>(256, (long long)v16 - dmg));

            if ( v34 < 0 )
                v34 = 0;
            else if ( v34 > 255 )
                v34 = 255;

            int v18 = _buildHealthModelId[v16];
            int v36 = _buildHealthModelId[v34];

            if ( v18 > v36 )
            {
                while ( v18 > v36 )
                {
                    sub_44FD6C(this, cell, bldX, bldY);

                    v18--;
                }
            }
            else if ( v18 < v36 )
            {
                while ( v18 < v36 )
                {
                    sub_44FD6C(this, cell, bldX, bldY);

                    v18++;
                }
            }

            cell.buildings_health.At(bldX, bldY) = v34;

            ypaworld_func129__sub0(this, cell, arg);

            CellCheckHealth(&cell, arg->OwnerID, arg->unit);

            if ( cell.PurposeType == cellArea::PT_TECHUPGRADE )
            {
                if ( _userRobo && _userRobo->_owner == cell.owner )
                {
                    const int gem = cell.PurposeIndex;
                    if ( NetVersus() )
                        sub_47C29C(this, &cell, cell.PurposeIndex);
                    else
                        yw_ActivateWunderstein(&cell, cell.PurposeIndex);                  
                    yw_NetSharedUpgrade(this, sec.x, sec.y, gem);   // a shared host: the guests take it too

                    HistoryEventAdd( World::History::Upgrade(sec.x, sec.y, cell.owner, _techUpgrades[ _upgradeId ].Type, _upgradeVehicleId, _upgradeWeaponId, _upgradeBuildId) );
                }
            }
            else if ( cell.PurposeType == cellArea::PT_TECHDEACTIVE )
            {
                if ( NetVersus() )
                {
                    int v27 = 0;

                    for (auto hlth : cell.buildings_health)
                        v27 += hlth;

                    if ( !v27 )
                        ypaworld_func129__sub1(this, &cell, cell.PurposeIndex);
                }
            }
        }
    }
}


size_t NC_STACK_ypaworld::GetSectorInfo(yw_130arg *arg)
{
    arg->CellId = World::PositionToSectorID( arg->pos_x, arg->pos_z );
    
    if ( !IsSector( arg->CellId ) )
    {
        ypa_log_out("YWM_GETSECTORINFO %d %d max: %d %d\n", arg->CellId.x, arg->CellId.y, _mapSize.x, _mapSize.y);
        ypa_log_out("YWM_GETSECTORINFO ausserhalb!!!\n");

        arg->pcell = NULL;

        return 0;
    }

    arg->pcell = &_cells(arg->CellId);
    return 1;
}


void NC_STACK_ypaworld::ypaworld_func131(NC_STACK_ypabact *bact)
{
    _viewerBact = bact;

    setYW_userVehicle(bact);
}


void NC_STACK_ypaworld::ypaworld_func132(void *arg)
{
    dprintf("MAKE ME %s\n","ypaworld_func132");
}


void NC_STACK_ypaworld::ypaworld_func133(void *arg)
{
    dprintf("MAKE ME %s\n","ypaworld_func133");
}


void NC_STACK_ypaworld::ypaworld_func134(NC_STACK_ypabact *bact)
{
    newMaster_msg arg73;

    arg73.bact = NULL;
    arg73.list = &_unitsList;

    bact->SetNewMaster(&arg73);
}


void NC_STACK_ypaworld::ypaworld_func135(void *arg)
{
    dprintf("MAKE ME %s\n","ypaworld_func135");
}


void NC_STACK_ypaworld::ypaworld_func136(ypaworld_arg136 *arg)
{
    arg->tVal = 2.0;
    arg->isect = 0;

    vec3d stpos = arg->stPos;

    float pos_xx = stpos.x + arg->vect.x;
    float pos_zz = stpos.z + arg->vect.z;

    int dx = (stpos.x + 150) / 300;
    int dxx = (pos_xx + 150) / 300;

    int dz = (-stpos.z + 150) / 300;

    int dzz = (-pos_zz + 150) / 300;

    int elems = 0;
    TSectorCollision a6[4];

    if ( dx == dxx && dz == dzz )
    {
        elems = 1;
        a6[0] = sub_44DBF8(dx, dz, dx, dz, arg->flags);
    }
    else if ( dx == dxx || dz == dzz )
    {
        elems = 2;
        a6[0] = sub_44DBF8(dx, dz, dx,  dz,  arg->flags);
        a6[1] = sub_44DBF8(dx, dz, dxx, dzz, arg->flags);
    }
    else
    {
        elems = 4;
        a6[0] = sub_44DBF8(dx, dz, dx,  dz,  arg->flags);
        a6[1] = sub_44DBF8(dx, dz, dx,  dzz, arg->flags);
        a6[2] = sub_44DBF8(dx, dz, dxx, dz,  arg->flags);
        a6[3] = sub_44DBF8(dx, dz, dxx, dzz, arg->flags);
    }

    for (int i = 0; i < elems; i++)
    {
        if ( a6[i].CollisionType )
        {
            if ( a6[i].CollisionType != 1)
                sub_44E07C(a6[i]);

            arg->stPos = stpos - a6[i].pos;

            sub_44D8B8(arg, a6[i]);

            if ( arg->isect )
                break;
        }
    }
}


void NC_STACK_ypaworld::ypaworld_func137(ypaworld_arg137 *arg)
{
    arg->coll_count = 0;

    vec3d pos = arg->pos;

    int dxx = (pos.x + 150) / 300;
    int dzz = (-pos.z + 150) / 300;
    int xxmr = (pos.x - arg->radius + 150) / 300;
    int zzmr = (-(pos.z - arg->radius) + 150) / 300;
    int xxpr = (pos.x + arg->radius + 150) / 300;
    int zzpr = (-(pos.z + arg->radius) + 150) / 300;

    TSectorCollision a6;

    for (int i = 0; i < 9; i++)
    {
        a6.CollisionType = 0;

        switch ( i )
        {
        case 0:
            a6 = sub_44DBF8(dxx, dzz, dxx, dzz, arg->field_30);
            break;

        case 1:
            if ( dxx != xxmr )
                a6 = sub_44DBF8(dxx, dzz, xxmr, dzz, arg->field_30);
            break;

        case 2:
            if ( dxx != xxpr )
                a6 = sub_44DBF8(dxx, dzz, xxpr, dzz, arg->field_30);
            break;

        case 3:
            if ( dzz != zzmr )
                a6 = sub_44DBF8(dxx, dzz, dxx, zzmr, arg->field_30);
            break;

        case 4:
            if ( dzz != zzpr )
                a6 = sub_44DBF8(dxx, dzz, dxx, zzpr, arg->field_30);
            break;

        case 5:
            if ( dxx != xxmr && dzz != zzmr )
                a6 = sub_44DBF8(dxx, dzz, xxmr, zzmr, arg->field_30);
            break;

        case 6:
            if ( dxx != xxpr && dzz != zzmr )
                a6 = sub_44DBF8(dxx, dzz, xxpr, zzmr, arg->field_30);
            break;

        case 7:
            if ( dxx != xxpr && dzz != zzpr )
                a6 = sub_44DBF8(dxx, dzz, xxpr, zzpr, arg->field_30);
            break;

        case 8:
            if ( dxx != xxmr && dzz != zzpr )
                a6 = sub_44DBF8(dxx, dzz, xxmr, zzpr, arg->field_30);
            break;
        }

        if ( a6.CollisionType )
        {
            if ( a6.CollisionType != 1 )
                sub_44E07C(a6);

            arg->pos = pos - a6.pos;

            ypaworld_func137__sub0(arg, a6);
        }
    }
}


void NC_STACK_ypaworld::ypaworld_func138(void *arg)
{
    dprintf("MAKE ME %s\n","ypaworld_func138");
}


void NC_STACK_ypaworld::ypaworld_func139(GuiBase *lstvw)
{
    if ( !(lstvw->flags & GuiBase::FLAG_WITH_ICON) )
        lstvw->flags &= ~GuiBase::FLAG_ICONIFED;

    if ( lstvw->flags & GuiBase::FLAG_IN_LIST )
        ypaworld_func140(lstvw);

    lstvw->Attach(_guiActive);

    lstvw->flags |= GuiBase::FLAG_IN_LIST;

    if ( lstvw->flags & GuiBase::FLAG_WITH_ICON )
        lstvw->iconBox.pobject = lstvw;

    lstvw->pobject = lstvw;

    if ( lstvw->flags & GuiBase::FLAG_ICONIFED )
        Input::Engine.AddClickBoxFront(&lstvw->iconBox);
    else if ( lstvw->IsOpen() )
        Input::Engine.AddClickBoxFront(lstvw);
}


void NC_STACK_ypaworld::ypaworld_func140(GuiBase *lstvw)
{
    if ( lstvw->flags & GuiBase::FLAG_IN_LIST )
    {
        lstvw->Detach();

        lstvw->flags &= ~GuiBase::FLAG_IN_LIST;

        if ( lstvw->flags & GuiBase::FLAG_ICONIFED )
            Input::Engine.RemClickBox(&lstvw->iconBox);
        else if ( lstvw->IsOpen() )
            Input::Engine.RemClickBox(lstvw);
    }
}


void NC_STACK_ypaworld::ypaworld_func143(void *arg)
{
    dprintf("MAKE ME %s\n","ypaworld_func143");
}


void NC_STACK_ypaworld::ypaworld_func144(NC_STACK_ypabact *bacto)
{
    SharedPlay::UnitGone(bacto);   // a drive lease on it ends (src/shared_play.h; inert without one)

    if ( bacto->_bact_type == BACT_TYPES_MISSLE )
    {
        if ( bacto->_primTtype )
            ypa_log_out("OH NO! The DEATH CACHE BUG is back!\n");
    }

    SFXEngine::SFXe.StopCarrier(&bacto->_soundcarrier);

    newMaster_msg cache;
    cache.bact = NULL;
    cache.list = &_deadCacheList;

    bacto->SetNewMaster(&cache);

    bact_arg80 v6;
    v6.pos.x = 600.0;
    v6.pos.y = -50000.0;
    v6.pos.z = -600.0;
    v6.field_C = 2;

    bacto->SetPosition(&v6);

    bacto->_status_flg |= BACT_STFLAG_NORENDER;
}


size_t NC_STACK_ypaworld::ypaworld_func145(NC_STACK_ypabact *bact)
{
    if ( _viewerBact )
    {
        Common::Point dist = _viewerBact->_cellId.AbsDistance( bact->_cellId );
        if ( dist.x + dist.y <= (_renderSectors - 1) / 2 )
            return 1;
    }

    for ( NC_STACK_ypabact* &station : _unitsList ) //Robos
    {
        if ( station->_status_flg & BACT_STFLAG_ISVIEW )
        {
            Common::Point dist = station->_cellId.AbsDistance( bact->_cellId );
            if ( dist.x + dist.y <= (_renderSectors - 1) / 2 )
                return 1;
        }

        
        for ( NC_STACK_ypabact* &comm : station->_kidList ) // Squad comms
        {
            if ( comm->_status_flg & BACT_STFLAG_ISVIEW )
            {
                Common::Point dist = comm->_cellId.AbsDistance( bact->_cellId );
                if ( dist.x + dist.y <= (_renderSectors - 1) / 2 )
                    return 1;
            }


            for ( NC_STACK_ypabact* &unit : comm->_kidList ) // Squad units
            {
                if ( unit->_status_flg & BACT_STFLAG_ISVIEW )
                {
                    Common::Point dist = unit->_cellId.AbsDistance( bact->_cellId );
                    if ( dist.x + dist.y <= (_renderSectors - 1) / 2 )
                        return 1;
                }
            }
        }
    }

    return 0;
}


NC_STACK_ypabact * NC_STACK_ypaworld::ypaworld_func146(ypaworld_arg146 *vhcl_id)
{
    // (a damaged saved game can name any number: only the 256 vehicle slots exist)
    if ( (int)vhcl_id->vehicle_id < 0 || (int)vhcl_id->vehicle_id >= NUM_VHCL_PROTO )
        return NULL;

    World::TVhclProto &vhcl = _vhclProtos[vhcl_id->vehicle_id];

    NC_STACK_ypabact *bacto = yw_createUnit(vhcl.model_id);

    if ( bacto )
    {
        bacto->_energy = vhcl.energy;
        bacto->_energy_max = vhcl.energy;
        bacto->_shield = vhcl.shield;
        bacto->_mass = vhcl.mass;
        bacto->_force = vhcl.force;
        bacto->_maxrot = vhcl.maxrot;
        bacto->_height = vhcl.height;
        bacto->_radius = vhcl.radius;
        bacto->_viewer_radius = vhcl.vwr_radius;
        bacto->_overeof = vhcl.overeof;
        bacto->_viewer_overeof = vhcl.vwr_overeof;
        bacto->_airconst = vhcl.airconst;
        bacto->_airconst_static = vhcl.airconst;
        bacto->_adist_sector = vhcl.adist_sector;
        bacto->_adist_bact = vhcl.adist_bact;
        bacto->_sdist_sector = vhcl.sdist_sector;
        bacto->_sdist_bact = vhcl.sdist_bact;
        bacto->_radar = vhcl.radar;
        bacto->_gun_radius = vhcl.gun_radius;
        bacto->_gun_power = vhcl.gun_power;
        bacto->_pitch_max = vhcl.max_pitch;
        bacto->_vehicleID = vhcl_id->vehicle_id;
        bacto->_weapon = vhcl.weapon;

        if ( vhcl.weapon == -1 )
            bacto->_weapon_flags = 0;
        else
            bacto->_weapon_flags = _weaponProtos.at( vhcl.weapon )._weaponFlags;

        bacto->_mgun = vhcl.mgun;
        bacto->_fire_pos.x = vhcl.fire_x;
        bacto->_fire_pos.y = vhcl.fire_y;
        bacto->_fire_pos.z = vhcl.fire_z;
        bacto->_gun_angle = vhcl.gun_angle;
        bacto->_gun_angle_user = vhcl.gun_angle;
        bacto->_num_weapons = vhcl.num_weapons;
        bacto->_kill_after_shot = vhcl.kill_after_shot;
        for (int vpi : {vhcl.vp_normal, vhcl.vp_fire, vhcl.vp_dead, vhcl.vp_wait, vhcl.vp_megadeth, vhcl.vp_genesis})
            Reforge::HdEnsure(this, vpi);   // lazy hd models: 0 calls do work when the preload was complete
        bacto->_vp_normal = _vhclModels.at( vhcl.vp_normal );
        bacto->_vp_fire = _vhclModels.at( vhcl.vp_fire );
        bacto->_vp_dead = _vhclModels.at( vhcl.vp_dead );
        bacto->_vp_wait = _vhclModels.at( vhcl.vp_wait );
        bacto->_vp_megadeth = _vhclModels.at( vhcl.vp_megadeth );
        bacto->_vp_genesis = _vhclModels.at( vhcl.vp_genesis );

        bacto->_destroyFX = vhcl.dest_fx;
        bacto->_extDestroyFX = vhcl.ExtDestroyFX;

        for (NC_STACK_base *& vp_fx : bacto->_vp_fx_models)
            vp_fx = NULL;

        bacto->_scale_start = vhcl.scale_fx_p0;
        bacto->_scale_speed = vhcl.scale_fx_p1;
        bacto->_scale_accel = vhcl.scale_fx_p2;
        bacto->_scale_duration = vhcl.scale_fx_p3;
        bacto->_scale_pos = 0;
        
        bacto->_hidden = vhcl.hidden;
        bacto->_unhideRadar = vhcl.unhideRadar;

        for (int i = 0; vhcl.scale_fx_pXX[ i ]; i++ )
        {
            Reforge::HdEnsure(this, vhcl.scale_fx_pXX[ i ]);
            bacto->_vp_fx_models[i] = _vhclModels.at( vhcl.scale_fx_pXX[ i ] );

            bacto->_status_flg |= BACT_STFLAG_SEFFECT;
        }

        bacto->_soundcarrier.Resize(vhcl.sndFX.size());

        for (World::TVhclSound &sfx : vhcl.sndFX)
            sfx.LoadSamples();

        for (size_t i = 0; i < vhcl.sndFX.size(); i++)
        {
            TSoundSource *smpl_inf = &bacto->_soundcarrier.Sounds[ i ];

            smpl_inf->Volume = vhcl.sndFX[i].volume;
            smpl_inf->Pitch = vhcl.sndFX[i].pitch;

            if ( World::TVhclProto::IsLoopingSnd(i) )
                smpl_inf->SetLoop(true);

            if ( vhcl.sndFX[i].MainSample.Sample )
                smpl_inf->PSample = vhcl.sndFX[i].MainSample.Sample->GetSampleData();
            else
                smpl_inf->PSample = 0;

            if ( vhcl.sndFX[i].sndPrm.slot )
            {
                smpl_inf->PPFx = &vhcl.sndFX[i].sndPrm;
                smpl_inf->SetPFx(true);
            }
            else
            {
                smpl_inf->SetPFx(false);
            }

            if ( vhcl.sndFX[i].sndPrm_shk.slot )
            {
                smpl_inf->PShkFx = &vhcl.sndFX[i].sndPrm_shk;
                smpl_inf->SetShk(true);
            }
            else
            {
                smpl_inf->SetShk(false);
            }

            if ( !vhcl.sndFX[i].extS.empty() )
            {
                smpl_inf->PFragments = &vhcl.sndFX[i].extS; //CHECK IT
                smpl_inf->SetFragmented(true);
            }
            else
            {
                smpl_inf->SetFragmented(false);
            }
        }

        bacto->_pitch = bacto->_soundcarrier.Sounds[0].Pitch;
        bacto->_volume = bacto->_soundcarrier.Sounds[0].Volume;

        bacto->SetParameters(vhcl.initParams);

        bact_arg80 arg80;
        arg80.pos = vhcl_id->pos;
        arg80.field_C = 0;
        bacto->SetPosition(&arg80);

        setState_msg arg119;
        arg119.newStatus = BACT_STATUS_NORMAL;
        arg119.setFlags = 0;
        arg119.unsetFlags = 0;
        bacto->SetStateInternal(&arg119);
    }

    return bacto;
}


NC_STACK_ypamissile * NC_STACK_ypaworld::ypaworld_func147(ypaworld_arg146 *arg)
{
    if ( arg->vehicle_id > _weaponProtos.size() )
        return NULL;

    World::TWeapProto &wproto = _weaponProtos.at(arg->vehicle_id);

    if ( !(wproto._weaponFlags & 1) )
        return NULL;

    NC_STACK_ypamissile *wobj = dynamic_cast<NC_STACK_ypamissile *>( yw_createUnit(wproto.unitID) );

    if ( !wobj )
        return NULL;

    wobj->_energy = wproto.energy;
    wobj->_energy_max = wproto.energy;
    wobj->_shield = 0;
    wobj->_mass = wproto.mass;
    wobj->_force = wproto.force;
    wobj->_maxrot = wproto.maxrot;
    wobj->_height = wproto.heightStd;
    wobj->_radius = wproto.radius;
    wobj->_viewer_radius = wproto.vwr_radius;
    wobj->_overeof = wproto.overeof;
    wobj->_viewer_overeof = wproto.vwr_overeof;
    wobj->_airconst = wproto.airconst;
    wobj->_airconst_static = wproto.airconst;
    wobj->_adist_sector = wproto.adistSector;
    wobj->_adist_bact = wproto.adistBact;
    wobj->_vehicleID = arg->vehicle_id;
    wobj->_weapon = 0;

    for (int vpi : {wproto.vp_normal, wproto.vp_fire, wproto.vp_dead, wproto.vp_wait, wproto.vp_megadeth, wproto.vp_genesis})
        Reforge::HdEnsure(this, vpi);
    wobj->_vp_normal =   _vhclModels.at(wproto.vp_normal);
    wobj->_vp_fire =     _vhclModels.at(wproto.vp_fire);
    wobj->_vp_dead =     _vhclModels.at(wproto.vp_dead);
    wobj->_vp_wait =     _vhclModels.at(wproto.vp_wait);
    wobj->_vp_megadeth = _vhclModels.at(wproto.vp_megadeth);
    wobj->_vp_genesis =  _vhclModels.at(wproto.vp_genesis);

    wobj->_destroyFX = wproto.dfx;
    wobj->_extDestroyFX = wproto.ExtDestroyFX;

    int missileType;

    switch(wproto._weaponFlags)
    {
    case 1:
        missileType = NC_STACK_ypamissile::MISL_BOMB;
        break;

    case 7:
        missileType = NC_STACK_ypamissile::MISL_TARGETED;
        break;

    case 11:
        missileType = NC_STACK_ypamissile::MISL_OBSAVOID;
        break;

    case 17:
        missileType = NC_STACK_ypamissile::MISL_GRENADE;
        break;

    default:
        missileType = NC_STACK_ypamissile::MISL_DIRECT;
        break;
    }

    wobj->SetLifeTime(wproto.life_time);
    wobj->SetDelay(wproto.delay_time);
    wobj->SetDriveTime(wproto.drive_time);
    wobj->SetMissileType(missileType);
    wobj->SetPowerHeli(wproto.energy_heli * 1000.0);
    wobj->SetPowerTank(wproto.energy_tank * 1000.0);
    wobj->SetPowerFlyer(wproto.energy_flyer * 1000.0);
    wobj->SetPowerRobo(wproto.energy_robo * 1000.0);

    /* Original bug caused by mixing vararg and float values
       that does not passed as 32-bit float value and
       instead it was passed as 64-bit floats, so it's
       break TAG-Val array alignment.*/
    
    if (_fixWeaponRadius)
    {
        wobj->SetRadiusHeli(wproto.radius_heli);
        wobj->SetRadiusTank(wproto.radius_tank);
        wobj->SetRadiusFlyer(wproto.radius_flyer);
        wobj->SetRadiusRobo(wproto.radius_robo);
    }
    else
    {
        wobj->SetRadiusHeli(0.0);
        wobj->SetRadiusTank(0.0);
        wobj->SetRadiusFlyer(0.0);
        wobj->SetRadiusRobo(0.0);
    }

    wobj->_soundcarrier.Resize(wproto.sndFXes.size());

    for (World::TVhclSound &sfx : wproto.sndFXes)
        sfx.LoadSamples();

    for (size_t i = 0; i < wproto.sndFXes.size(); i++)
    {
        TSoundSource *v25 = &wobj->_soundcarrier.Sounds[i];

        v25->Volume = wproto.sndFXes[i].volume;
        v25->Pitch = wproto.sndFXes[i].pitch;

        if ( i == 0 )
            v25->SetLoop(true);

        if ( wproto.sndFXes[i].MainSample.Sample )
            v25->PSample = wproto.sndFXes[i].MainSample.Sample->GetSampleData();
        else
            v25->PSample = 0;

        if ( wproto.sndFXes[i].sndPrm.slot )
        {
            v25->SetPFx(true);
            v25->PPFx = &wproto.sndFXes[i].sndPrm;
        }
        else
        {
            v25->SetPFx(false);
        }

        if ( wproto.sndFXes[i].sndPrm_shk.slot )
        {
            v25->SetShk(true);
            v25->PShkFx = &wproto.sndFXes[i].sndPrm_shk;
        }
        else
        {
            v25->SetShk(false);
        }

        if ( !wproto.sndFXes[i].extS.empty() )
        {
            v25->SetFragmented(true);
            v25->PFragments = &wproto.sndFXes[i].extS;
        }
        else
        {
            v25->SetFragmented(false);
        }
    }

    wobj->SetParameters(wproto.initParams);

    bact_arg80 arg80;

    arg80.pos = arg->pos;
    arg80.field_C = 1;

    wobj->SetPosition(&arg80);

    setState_msg arg119;

    arg119.setFlags = 0;
    arg119.unsetFlags = 0;
    arg119.newStatus = BACT_STATUS_NORMAL;

    wobj->SetStateInternal(&arg119);

    return wobj;
}


size_t NC_STACK_ypaworld::ypaworld_func148(ypaworld_arg148 *arg)
{
    if (  !arg->field_C 
       && !arg->fromHost
       && !_allowMultiBuildLevel 
       && IsAnyBuildingProcess(arg->owner))
            return false;
        
    cellArea &cell = _cells(arg->CellId);

    bool UserInSec = false;

    for ( NC_STACK_ypabact* &node : cell.unitsList )
    {
        
        // (a shared station's host: a vehicle or gun a guest drives counts as a player's unit too)
        if ( _userUnit == node || node->_bact_type == BACT_TYPES_ROBO || SharedPlay::DrivenByGuest(node) )
        {
            UserInSec = true;
            break;
        }
    }

    if ( _userUnit  &&  &cell == _userUnit->_pSector )
        UserInSec = true;

    // a shared station's host: a vehicle a guest drives counts where it stands now (a report moves it at once; the
    // sector lists follow only in the unit update)
    if ( SharedPlay::g_copyCount && SharedPlay::AnyLeaseAt(SharedPlay::LeaseCells(), arg->CellId.x, arg->CellId.y) )
        UserInSec = true;
    // a shared station that flies: not under its hull either (it may stand near a sector's edge; src/station_flight_game.h)
    if ( StationFlightGame::HullOver(this, arg->CellId.x, arg->CellId.y) )
        UserInSec = true;

    if (cell.IsBorder())
        return 0;
    
    if ( cell.PurposeType == cellArea::PT_CONSTRUCTING )
        return 0;
    else if ( UserInSec  && !arg->field_C && !arg->fromHost )
        return 0;
    else if ( cell.PurposeType == cellArea::PT_POWERSTATION )
        PowerStationErase(&cell);
    else if ( (cell.PurposeType == cellArea::PT_TECHUPGRADE || cell.PurposeType == cellArea::PT_GATECLOSED || cell.PurposeType == cellArea::PT_GATEOPENED) && !arg->field_C )
        return 0;
    else if ( cell.PurposeType == cellArea::PT_TECHDEACTIVE && NetVersus() )
        return 0;

    if ( arg->field_C )
    {
        sb_0x456384(arg->CellId, arg->owner, arg->blg_ID, arg->field_18 & 1);
    }
    else
    {        
        DestroyAllGunsInSector(&cell);

        if ( !BuildingConstructBegin(&cell, arg->blg_ID, arg->owner, World::CVBuildConstructTime) )
            return 0;
    }

    return 1;
}


// The first terrain or building hit on the straight segment from `from` to `to`: true and its distance from `from`.
// Every 300-unit collision tile the segment crosses is tested (mg_sight.h ForEachTile), also both side tiles where it
// passes a tile corner (the long ray below steps 75 units at a time and can step past such a tile).
bool NC_STACK_ypaworld::SceneryTrace(const vec3d &from, const vec3d &to, float *dist)
{
    ypaworld_arg136 arg;
    arg.vect = to - from;
    arg.flags = 0;
    arg.tVal = 2.0;
    arg.isect = false;
    const int sx = (int)floor((from.x + 150.0) / 300.0);
    const int sz = (int)floor((-from.z + 150.0) / 300.0);
    MgSight::ForEachTile(from.x, from.z, to.x, to.z, [&](int tx, int tz)
    {
        TSectorCollision c = sub_44DBF8(sx, sz, tx, tz, arg.flags);
        if ( !c.CollisionType )
            return;
        if ( c.CollisionType != 1 )
            sub_44E07C(c);
        arg.stPos = from - c.pos;
        sub_44D8B8(&arg, c);
    });
    if ( !arg.isect )
        return false;
    *dist = arg.tVal * arg.vect.length();
    return true;
}

void NC_STACK_ypaworld::ypaworld_func149(ypaworld_arg136 *arg)
{
    arg->tVal = 2.0;
    arg->isect = 0;

    vec3d stpos = arg->stPos;

    int v33 = (stpos.x + 150.0) / 75.0 * 16384.0;
    int v34 = (stpos.z - 150.0) / 75.0 * 16384.0;

    float v36 = fabs(arg->vect.x);
    float v39 = fabs(arg->vect.z);

    int v31;
    int v32;
    float v37;

    if ( v36 != 0.0 || v39 != 0.0 )
    {
        if ( v36 <= v39 )
        {
            v32 = (v36 / v39 * 16384.0);

            if ( arg->vect.x < 0.0 )
                v32 = -v32;

            if ( arg->vect.z >= 0.0 )
                v31 = 16384;
            else
                v31 = -16384;

            v37 = v39;
        }
        else
        {
            if ( arg->vect.x >= 0.0 )
                v32 = 16384;
            else
                v32 = -16384;

            v31 = (v39 / v36 * 16384.0);

            if ( arg->vect.z < 0.0 )
                v31 = -v31;

            v37 = v36;
        }
    }
    else
    {
        v31 = 0;
        v37 = 0.0;
        v32 = 0;
    }

    int a2a = v33 >> 16;
    int a3a = -v34 >> 16;

    TSectorCollision a6;
    int v10, v11;

    do // Don't like this :E
    {
        v10 = v33 >> 16;
        v11 = -v34 >> 16;

        a6 = sub_44DBF8(a2a, a3a, v10, v11, arg->flags);

        if ( a6.CollisionType )
        {
            if ( a6.CollisionType != 1 )
                sub_44E07C(a6);

            arg->stPos = stpos - a6.pos;

            sub_44D8B8(arg, a6);

            if ( arg->isect )
                return;
        }

        do // Don't like this :E
        {
            v37 -= 75.0;
            v33 += v32;
            v34 += v31;
        }
        while ( v33 >> 16 == v10 && -v34 >> 16 == v11 && v37 > 0.0 );

    }
    while( v37 > 0.0 );

    int v24 = ((int)((arg->vect.x + stpos.x + 150.0) / 75.0 * 16384.0)) >> 16;
    int v27 = ((int)((arg->vect.z + stpos.z - 150.0) / 75.0 * 16384.0)) >> 16;

    if ( v24 != v10 || -v27 != v11 )
    {
        a6 = sub_44DBF8(a2a, a3a, v24, -v27, arg->flags);

        if ( a6.CollisionType )
        {
            if ( a6.CollisionType != 1 )
                sub_44E07C(a6);

            arg->stPos = stpos - a6.pos;

            sub_44D8B8(arg, a6);
        }
    }
}


void NC_STACK_ypaworld::ypaworld_func150(yw_arg150 *arg)
{
    arg->field_24 = NULL;

    int v6 = arg->pos.x / 300.0 * 16384.0;
    int v7 = arg->pos.z / 300.0 * 16384.0;

    float v47 = fabs(arg->field_18.x);
    float v46 = fabs(arg->field_18.z);

    arg->field_28 = arg->field_18.length();

    int v27, v28, v35;

    if ( v47 != 0.0 || v46 != 0.0 )
    {
        if ( v47 <= v46 )
        {
            v27 = (v47 * 16384.0 / v46);

            if ( arg->field_18.x < 0.0 )
                v27 = -v27;

            if ( arg->field_18.z >= 0.0 )
                v28 = 16384;
            else
                v28 = -16384;

            v35 = v46;
        }
        else
        {
            if ( arg->field_18.x >= 0.0 )
                v27 = 16384;
            else
                v27 = -16384;

            v28 = (v46 * 16384.0 / v47);

            if ( arg->field_18.z < 0.0 )
                v28 = -v28;

            v35 = v47;
        }
    }
    else
    {
        v28 = 0;
        v35 = 0;
        v27 = 0;
    }

    vec3d v41 = arg->field_18 / arg->field_28;

    while ( v35 >= 0 )
    {
        int v12 = -v7 >> 16;
        int v29 = v6 >> 16;

        if ( IsSector( {v29, v12} ) )
        {
            for ( NC_STACK_ypabact* &sect_bacts : _cells(v29, v12).unitsList )
            {
                if ( sect_bacts != arg->unit && sect_bacts->_status != BACT_STATUS_DEAD )
                {
                    if ( !(arg->unit == _userUnit && _playerInHSGun) || sect_bacts != _userRobo )
                    {
                        vec3d v36 = sect_bacts->_position - arg->pos;
                        vec3d v16 = v41 * v36;

                        if ( v16.length() < sect_bacts->_radius )
                        {
                            float v30 = v36.length();

                            if ( v41.dot(v36) / v30 > 0.0 )
                            {
                                if ( arg->field_28 > v30 - sect_bacts->_radius )
                                {
                                    arg->field_24 = sect_bacts;
                                    arg->field_28 = v30 - sect_bacts->_radius;
                                }
                            }
                        }
                    }
                }
            }
        }

        if ( arg->field_24 )
            break;

        do
        {
            v6 += v27;
            v7 += v28;
            v35 -= 300;
        }
        while ( (v6 >> 16) == v29 && (-v7 >> 16) == v12 && v35 >= 0 );
    }
}


// Level end: every unit is about to be freed, in no fixed order (the dead cache first, then the rest). Drop the
// links between units first (who attacks whom, who killed whom, a station gun's station) so that no unit's last
// clean-up reads another unit already freed, and mark each as being cleaned up so that clean-up places no messages.
static void DisposalUnlink(NC_STACK_ypabact *b)
{
    b->_status_flg |= BACT_STFLAG_CLEAN;
    b->_attackersList.clear();
    b->_primTtype = BACT_TGT_TYPE_NONE;
    b->_primT.pbact = NULL;
    b->_secndTtype = BACT_TGT_TYPE_NONE;
    b->_secndT.pbact = NULL;
    b->_killer = NULL;

    if ( b->_bact_type == BACT_TYPES_GUN )
        b->_host_station = NULL;
    else if ( NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(b) )
    {
        for (World::TRoboGun &gun : robo->GetGuns())
            gun.gun_obj = NULL;
    }

    for (NC_STACK_ypamissile *misl : b->_missiles_list)
        DisposalUnlink(misl);
    for (NC_STACK_ypabact *kid : b->_kidList)
        DisposalUnlink(kid);
}

void NC_STACK_ypaworld::DeleteLevel()
{
#ifdef UA_VR_ENABLED
    VR::LevelBoundary(); // Command Deck state never survives into another level / load
    extern void VRDioBatchClear();
    VRDioBatchClear(); // the diorama's merged sector meshes belong to this level
#endif
    Teammate::MissionEnd(this); // the allied teammate's chat line, orders and link end with the mission
    RemoteOrders::MissionReset(); // guests' queued orders, rate limits and squad claims end with the mission
    EnableLevelPasses();

    if ( _levelInfo.State == TLevelInfo::STATE_COMPLETED )
    {
        _prepareDebrief = true;
        if ( _firstContactFaction )
            _levelInfo.JodieFoster[ _firstContactFaction ] = 1;
    }
    else
    {
        _prepareDebrief = false;
    }

    if ( _levelInfo.State == TLevelInfo::STATE_COMPLETED )
    {
        if ( _GameShell )
        {
            // a practice replay (save_safety.h) changes nothing on disk: no older-save
            // marker, no profile write (its progress is undone when the mission ends); a co-op host's win is saved once
            // its score is in, before the debriefing (src/coop_page.h)
            if ( SaveSafety::EndRules(_practiceReplay, true, false, false).saveProfile && !CoopPage::HostCommitsWin() )
            {
            FSMgr::FileHandle *fil = uaOpenFileAlloc(fmt::sprintf("save:%s/sgisold.txt", _GameShell->UserName), "w");

            if ( fil )
                delete fil;
            else
            {
                // the "older mission save" marker could not be made: say so
                ypa_log_out("Warning: sgisold.txt could not be created\n");
                SaveSafety::NoteFailure("sgisold.txt", SDL_GetTicks());
            }

            SaveSettings(_GameShell, fmt::sprintf("%s/user.txt", _GameShell->UserName), World::SDF_ALL);

            if ( !_GameShell->KeepStartDefault && !uaReplaceFile("env:user.def", _GameShell->UserName) )
                SaveSafety::NoteFailure("env:user.def", SDL_GetTicks());
            }
        }
    }

    if ( _isNetGame )
    {
        if ( g_netShared.Active() )
        {
            // first, while the mission's time, pause and seats are as they were at its end (src/coop_diag.h)
            CoopDiag::Event(CoopDiag::EV_MISSION_END, _levelInfo.LevelID, 0);
            CoopDiag::FreezeMission(this);   // kept for the debriefing and the screen after it
        }
        yw_NetSharedMissionEnd(this);   // shared station: the guests' missions end with the host's (src/net_shared.h)
        SharedPlay::MissionStop(this);  // the guest's orders and the drive lease end with the mission (src/shared_play.h)
        CoopFlowNet::MissionStopped(this);
        JoinRunNet::MissionStopped(this);   // joins of this mission end with it (src/join_run_net.h)
        CoopCombat::MissionStopped(this);   // the friendly-fire option is the lobby's again (src/coop_combat.h)
        CoopChat::MissionStopped();         // the chat line closes, no control stays held back (src/coop_chat.h)
        // a shared co-op session whose mission ended by the host's word (won, lost, Exit, restart, return) is kept:
        // everyone goes back to the same lobby in the same seat without reconnecting (src/coop_flow_net.h); otherwise the
        // session closes as every network game's does
        const bool keep = CoopFlowNet::KeepsSession(this);
        if ( keep )
        {
            _GameShell->ypaworld_func151__sub7();
            CoopFlowNet::KeepSession(this);
        }
        else
        {
            if ( !_GameShell->sentAQ )
                NetSendExitMsg(0);

            _GameShell->ypaworld_func151__sub7();
            _GameShell->yw_netcleanup();
        }

        _prepareDebrief = !keep || CoopFlowNet::ShowsDebriefing();   // a restart, a return: straight back
        _gameWasNetGame = true;

        if ( _userUnit )
            _userOwnerIdWasInNetGame = _userUnit->_owner;
    }
    else
    {
        _userOwnerIdWasInNetGame = 0;
        _gameWasNetGame = false;
    }

    if ( _replayRecorder->do_record )
        recorder_stoprec(this);

    _screenShotSeq = false;
    _replayRecorder->do_record = 0;

    NC_STACK_bitmap *disk = loadDisk_screen(this);

    if ( disk )
    {
        draw_splashScreen(this, disk);
        disk->Delete();
    }

    //ypaworld_func151__sub5(this); Free map events
    _voiceMessage.Reset();

    SFXEngine::SFXe.setMasterVolume(audio_volume);

    GUI_Close();

    if ( _skyObject )
    {
        _skyObject->Delete();
        _skyObject = NULL;
        ReforgeSky::Release(); // no-op unless a remastered sky was loaded
    }

    int plowner;
    if ( _userRobo )
        plowner = _userRobo->_owner;
    else
        plowner = 0;

    _disposingLevel = true;
    for (NC_STACK_ypabact *bct : _deadCacheList)
        DisposalUnlink(bct);
    for (NC_STACK_ypabact *bct : _unitsList)
        DisposalUnlink(bct);

    while ( !_deadCacheList.empty() )
    {
        NC_STACK_ypabact *bct = _deadCacheList.front();

        if ( _gameWasNetGame )
        {
            if ( plowner != bct->_owner && bct->_bact_type == BACT_TYPES_ROBO )
                NetRemove(bct);
        }

        bct->Delete();
    }

    while ( !_unitsList.empty() )
    {
        NC_STACK_ypabact *bct = _unitsList.front();

        if ( _gameWasNetGame )
        {
            if ( plowner != bct->_owner && bct->_bact_type == BACT_TYPES_ROBO )
                NetRemove(bct);
        }

        bct->Delete();
    }

    // NetRemove can fill deadcache, so clean it again
    while ( !_deadCacheList.empty() )
        _deadCacheList.front()->Delete();

    _disposingLevel = false;
    ForgetSquadList(); // the squad list held the units just freed

    ProtosFreeSounds();

    sb_0x44ac24(this);

    _powerStations.clear();
    _energyAccumMap.Clear();

    _lvlTypeMap.Clear();
    _lvlOwnMap.Clear();
    _lvlBuildingsMap.Clear();
    _lvlHeightMap.Clear();

    if ( _GameShell )
        _GameShell->samples1_info.Position = vec3d();

    // a co-op campaign host's won mission keeps the definitions it won with, as a single-player win does (they are in
    // the profile it just saved; src/coop_page.h)
    if ( _gameWasNetGame && !CoopPage::HostWonNow(this) )
    {
        LoadProtosScript(_initScriptFilePath);
    }
    else if ( Skirmish::DefinitionsPending() )
        Skirmish::ReloadDefinitions(this); // nothing of a multiplayer map's definitions stays (skirmish.h)
}


void NC_STACK_ypaworld::ypaworld_func153(bact_hudi *arg)
{
    _guiVisor = *arg;
}

void UserData::sub_46D2B4()
{
    int v10 = inpListActiveElement;

    for (int i = 0; i <= 48; i++)
        Input::Engine.SetHotKey(i, "nop");

    for (int i = 1; i < World::INPUT_BIND_MAX; i++)
    {
        inpListActiveElement = i;
        p_YW->ReloadInput(i);
    }

    inpListActiveElement = v10;

    // Runs on shell init and again whenever the input page is OK'd, so the pad
    // picks the engine-hum setting up without a restart.
    Input::Engine.SetEngineRumble( (p_YW->_preferences & World::PREF_ENGINERUMBLE) != 0 );
}


bool NC_STACK_ypaworld::InitGameShell(UserData *usr)
{
    _GameShell = usr;
    usr->p_YW = this;

    _levelInfo.State = TLevelInfo::STATE_MENU;
    usr->EnvMode = ENVMODE_TITLE;

    System::IniConf::ReadFromNucleusIni();

    _netExclusiveGem = System::IniConf::NetGameExclusiveGem.Get<bool>();

    usr->profiles.clear();
    usr->lang_dlls.clear();

    LoadKeyNames();

    listSaveDir("save:");
    listLocaleDir(usr, "locale:");


    usr->userNameDir = "NEWUSER";
    usr->userNameDirCursor = usr->userNameDir.size();

    usr->IgnoreScoreSaving = true;
    usr->diskListActiveElement = 0;
    usr->inpListActiveElement = 1;   

    usr->samples1_info.Clear();    
    usr->samples1_info.Resize(World::SOUND_ID_MAX);
    
//    for (TSoundSource &snd : usr->samples1_info.Sounds)
//    {
//        snd.Volume = 127;
//        snd.Pitch = 0;
//    }

    if ( !usr->ShellSoundsLoad() )
    {
        ypa_log_out("Error: Unable to load from Shell.ini\n");
        return false;
    }
    
    usr->_gfxMode = _gfxMode;
    usr->_gfxModeIndex = GFX::GFXEngine::Instance.GetGfxModeIndex(_gfxMode);
    
    if (usr->_gfxModeIndex < 0)
        usr->_gfxModeIndex = 0;

    usr->InputConfig[World::INPUT_BIND_DRIVE_DIR]   = UserData::TInputConf(World::INPUT_BIND_TYPE_SLIDER, 3,  Input::KC_RIGHT, Input::KC_LEFT);
    usr->InputConfig[World::INPUT_BIND_DRIVE_SPEED] = UserData::TInputConf(World::INPUT_BIND_TYPE_SLIDER, 4,  Input::KC_UP, Input::KC_DOWN);
    usr->InputConfig[World::INPUT_BIND_FLY_DIR]     = UserData::TInputConf(World::INPUT_BIND_TYPE_SLIDER, 0,  Input::KC_RIGHT, Input::KC_LEFT);
    usr->InputConfig[World::INPUT_BIND_FLY_HEIGHT]  = UserData::TInputConf(World::INPUT_BIND_TYPE_SLIDER, 1,  Input::KC_UP, Input::KC_DOWN);
    usr->InputConfig[World::INPUT_BIND_FLY_SPEED]   = UserData::TInputConf(World::INPUT_BIND_TYPE_SLIDER, 2,  Input::KC_CTRL, Input::KC_SHIFT);
    usr->InputConfig[World::INPUT_BIND_GUN_HEIGHT]  = UserData::TInputConf(World::INPUT_BIND_TYPE_SLIDER, 5,  Input::KC_A, Input::KC_Y);
    usr->InputConfig[World::INPUT_BIND_FIRE]        = UserData::TInputConf(World::INPUT_BIND_TYPE_BUTTON, 0,  Input::KC_SPACE);
    usr->InputConfig[World::INPUT_BIND_CAMFIRE]     = UserData::TInputConf(World::INPUT_BIND_TYPE_BUTTON, 1,  Input::KC_TAB);
    usr->InputConfig[World::INPUT_BIND_GUN]         = UserData::TInputConf(World::INPUT_BIND_TYPE_BUTTON, 2,  Input::KC_RETURN);
    usr->InputConfig[World::INPUT_BIND_BRAKE]       = UserData::TInputConf(World::INPUT_BIND_TYPE_BUTTON, 3,  Input::KC_NUM0);
    usr->InputConfig[World::INPUT_BIND_HUD]         = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 25, Input::KC_V);
    usr->InputConfig[World::INPUT_BIND_NEW]         = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 2,  Input::KC_N);
    usr->InputConfig[World::INPUT_BIND_ADD]         = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 3,  Input::KC_A);
    usr->InputConfig[World::INPUT_BIND_ORDER]       = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 0,  Input::KC_O);
    usr->InputConfig[World::INPUT_BIND_ATTACK]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 1,  Input::KC_SPACE);
    usr->InputConfig[World::INPUT_BIND_CONTROL]     = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 4,  Input::KC_C);
    usr->InputConfig[World::INPUT_BIND_AUTOPILOT]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 7,  Input::KC_G);
    usr->InputConfig[World::INPUT_BIND_MAP]         = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 8,  Input::KC_M);
    usr->InputConfig[World::INPUT_BIND_SQ_MANAGE]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 9,  Input::KC_F);
    usr->InputConfig[World::INPUT_BIND_LANDLAYER]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 10, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_OWNER]       = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 11, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_HEIGHT]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 12, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_LOCKVIEW]    = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 14, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_ZOOMIN]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 16, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_ZOOMOUT]     = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 17, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_MINIMAP]     = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 18, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_NEXT_COMM]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 20, Input::KC_F1);
    usr->InputConfig[World::INPUT_BIND_TO_HOST]     = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 21, Input::KC_F2);
    usr->InputConfig[World::INPUT_BIND_NEXT_UNIT]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 22, Input::KC_F3);
    usr->InputConfig[World::INPUT_BIND_TO_COMM]     = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 23, Input::KC_F4);
    usr->InputConfig[World::INPUT_BIND_QUIT]        = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 24, Input::KC_ESCAPE);
    usr->InputConfig[World::INPUT_BIND_LOG_WND]     = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 27, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_LAST_MSG]    = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 31, Input::KC_BACKSPACE);
    usr->InputConfig[World::INPUT_BIND_PAUSE]       = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 32, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_TO_ALL]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 37, Input::KC_NUM5);
    usr->InputConfig[World::INPUT_BIND_AGGR_1]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 38, Input::KC_1);
    usr->InputConfig[World::INPUT_BIND_AGGR_2]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 39, Input::KC_2);
    usr->InputConfig[World::INPUT_BIND_AGGR_3]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 40, Input::KC_3);
    usr->InputConfig[World::INPUT_BIND_AGGR_4]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 41, Input::KC_4);
    usr->InputConfig[World::INPUT_BIND_AGGR_5]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 42, Input::KC_5);
    usr->InputConfig[World::INPUT_BIND_WAPOINT]     = UserData::TInputConf(World::INPUT_BIND_TYPE_BUTTON, 4,  Input::KC_SHIFT);
    usr->InputConfig[World::INPUT_BIND_HELP]        = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 43, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_LAST_SEAT]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 44, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_SET_COMM]    = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 45, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_ANALYZER]    = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, 46, Input::KC_NONE);
    usr->InputConfig[World::INPUT_BIND_REPORT]      = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, ReportBox::kHotkeyId, Input::KC_F12);
#ifndef __ANDROID__
    // the allied station's keys (src/ally_keys.h): 6, 7, 8, T (Reset Defaults gives these too)
    usr->InputConfig[World::INPUT_BIND_ALLY_HELP]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, AllyKeys::HotkeyId(AllyKeys::HELP), Input::KC_6);
    usr->InputConfig[World::INPUT_BIND_ALLY_ATTACK] = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, AllyKeys::HotkeyId(AllyKeys::ATTACK), Input::KC_7);
    usr->InputConfig[World::INPUT_BIND_ALLY_HOLD]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, AllyKeys::HotkeyId(AllyKeys::HOLD), Input::KC_8);
    usr->InputConfig[World::INPUT_BIND_ALLY_TALK]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, AllyKeys::HotkeyId(AllyKeys::TALK), Input::KC_T);
    // the co-op ping (src/coop_ping.h): 9
    usr->InputConfig[World::INPUT_BIND_COOP_PING]   = UserData::TInputConf(World::INPUT_BIND_TYPE_HOTKEY, CoopPing::kHotkeyId, Input::KC_9);
#endif

    usr->sub_46D2B4();

    windp_arg87 v67;

    if (!_netDriver->GetRemoteStart(&v67) )
    {
        ypa_log_out("Error while remote start check\n");
        return  false;
    }

    if ( v67.isClient )
    {
        _GameShell->netPlayerName = v67.callSIGN;

        if ( v67.isHoster )
            _GameShell->isHost = true;
        else
            _GameShell->isHost = false;

        _GameShell->remoteMode = true;

        usr->netLevelID = 0;
        usr->EnvMode = ENVMODE_NETPLAY;

        if ( usr->isHost )
        {
            usr->lobbyPlayers[ _netDriver->GetMyIndex() ].Ready = true;
            usr->rdyStart = true;
            usr->netSelMode = UserData::NETSCREEN_CHOOSE_MAP;
        }
        else
        {
            usr->netSelMode = UserData::NETSCREEN_INSESSION;
        }

        for(uint32_t i = 0; i < _netDriver->GetPlayerCount(); i++)
            _GameShell->lobbyPlayers[i].Name = _netDriver->GetPlayerName(i);

        usr->update_time_norm = 400;
        usr->flush_time_norm = 400;
    }
    else
    {
        _GameShell->remoteMode = false;
    }

    return true;
}


void NC_STACK_ypaworld::DeinitGameShell()
{
    _GameShell->yw_netcleanup();

    _GameShell->profiles.clear();

    _GameShell->lang_dlls.clear();

    SFXEngine::SFXe.StopPlayingSounds();

    for (NC_STACK_sample * &smpl : _GameShell->samples1)
    {
        if (smpl)
        {
            smpl->Delete();
            smpl = NULL;
        }
    }
    
    SFXEngine::SFXe.StopCarrier(&_GameShell->samples1_info);
}


void TMapRegionsNet::UnloadImages()
{
    campaignArt.reset();
    if ( MenuImage )
    {
        MenuImage->Delete();
        MenuImage = NULL;
    }
    if ( RolloverImage )
    {
        RolloverImage->Delete();
        RolloverImage = NULL;
    }
    if ( FinishedImage )
    {
        FinishedImage->Delete();
        FinishedImage = NULL;
    }
    if ( EnabledImage )
    {
        EnabledImage->Delete();
        EnabledImage = NULL;
    }
    if ( MaskImage )
    {
        MaskImage->Delete();
        MaskImage = NULL;
    }
}


void sb_0x4e75e8__sub1(NC_STACK_ypaworld *yw, int mode)
{
    int v37 = 1;

    if ( yw->_globalMapRegions.NumSets )
    {
        std::string oldRsrc = Common::Env.SetPrefix("rsrc", "levels:");

        int v38 = 0;
        int v39 = 65535;
        for (int i = 0; i < yw->_globalMapRegions.NumSets; i++)
        {

            int xx = (yw->_globalMapRegions.background_map[i].Size.x - yw->_screenSize.x);
            int yy = (yw->_globalMapRegions.background_map[i].Size.y - yw->_screenSize.y);

            int sq = sqrt(xx * xx + yy * yy);

            if (sq < v39)
            {
                v38 = i;
                v39 = sq;
            }
        }

        std::string menu_map;
        std::string rollover_map;
        std::string mask_map;
        std::string finished_map;
        std::string enabled_map;

        NC_STACK_bitmap *ilbm_menu_map  = NULL;
        NC_STACK_bitmap *ilbm_rollover_map = NULL;
        NC_STACK_bitmap *ilbm_mask_map = NULL;
        NC_STACK_bitmap *ilbm_finished_map = NULL;
        NC_STACK_bitmap *ilbm_enabled_map = NULL;

        switch ( mode )
        {
        case ENVMODE_TITLE:
        case ENVMODE_INPUT:
        case ENVMODE_SETTINGS:
        case ENVMODE_NETPLAY:
        case ENVMODE_SELLOCALE:
        case ENVMODE_ABOUT:
        case ENVMODE_SELPLAYER:
        case ENVMODE_HELP:
            menu_map  = yw->_globalMapRegions.menu_map[v38].PicName;
            rollover_map = yw->_globalMapRegions.settings_map[v38].PicName;
            break;
        case ENVMODE_TUTORIAL:
            menu_map  = yw->_globalMapRegions.tut_background_map[v38].PicName;
            mask_map = yw->_globalMapRegions.tut_mask_map[v38].PicName;
            rollover_map = yw->_globalMapRegions.tut_rollover_map[v38].PicName;
            break;
        case ENVMODE_SINGLEPLAY:
            menu_map  = yw->_globalMapRegions.background_map[v38].PicName;
            rollover_map = yw->_globalMapRegions.rollover_map[v38].PicName;
            finished_map = yw->_globalMapRegions.finished_map[v38].PicName;
            mask_map = yw->_globalMapRegions.mask_map[v38].PicName;
            enabled_map = yw->_globalMapRegions.enabled_map[v38].PicName;
            break;
        default:
            break;
        }

        if ( !menu_map.empty() )
        {
            ilbm_menu_map = Utils::ProxyLoadImage({
                {NC_STACK_rsrc::RSRC_ATT_NAME, menu_map},
                {NC_STACK_bitmap::BMD_ATT_CONVCOLOR, (int32_t)1} } );
            if ( !ilbm_menu_map )
            {
                ypa_log_out("world.ini: Could not load %s\n", menu_map.c_str());
                v37 = 0;
            }
        }

        if ( !rollover_map.empty() )
        {
            ilbm_rollover_map = Utils::ProxyLoadImage({
                {NC_STACK_rsrc::RSRC_ATT_NAME, rollover_map},
                {NC_STACK_bitmap::BMD_ATT_CONVCOLOR, (int32_t)1} });
            if ( !ilbm_rollover_map )
            {
                ypa_log_out("world.ini: Could not load %s\n", rollover_map.c_str());
                v37 = 0;
            }
        }

        if ( !finished_map.empty() )
        {
            ilbm_finished_map = Utils::ProxyLoadImage({
                {NC_STACK_rsrc::RSRC_ATT_NAME, finished_map},
                {NC_STACK_bitmap::BMD_ATT_CONVCOLOR, (int32_t)1} });
            if ( !ilbm_finished_map )
            {
                ypa_log_out("world.ini: Could not load %s\n", finished_map.c_str());
                v37 = 0;
            }
        }

        if ( !enabled_map.empty() )
        {
            ilbm_enabled_map = Utils::ProxyLoadImage({
                {NC_STACK_rsrc::RSRC_ATT_NAME, enabled_map},
                {NC_STACK_bitmap::BMD_ATT_CONVCOLOR, (int32_t)1} });
            if ( !ilbm_enabled_map )
            {
                ypa_log_out("world.ini: Could not load %s\n", enabled_map.c_str());
                v37 = 0;
            }
        }
        if ( !mask_map.empty() )
        {
            ilbm_mask_map = Utils::ProxyLoadImage({{NC_STACK_rsrc::RSRC_ATT_NAME, mask_map}});
            if ( !ilbm_mask_map )
            {
                ypa_log_out("world.ini: Could not load %s\n", mask_map.c_str());
                v37 = 0;
            }
        }

        Common::Env.SetPrefix("rsrc", oldRsrc);

        if ( !v37 )
        {
            if ( ilbm_menu_map )
            {
                ilbm_menu_map->Delete();
                ilbm_menu_map = NULL;
            }
            if ( ilbm_rollover_map )
            {
                ilbm_rollover_map->Delete();
                ilbm_rollover_map = NULL;
            }
            if ( ilbm_finished_map )
            {
                ilbm_finished_map->Delete();
                ilbm_finished_map = NULL;
            }
            if ( ilbm_enabled_map )
            {
                ilbm_enabled_map->Delete();
                ilbm_enabled_map = NULL;
            }
            if ( ilbm_mask_map )
            {
                ilbm_mask_map->Delete();
                ilbm_mask_map = NULL;
            }
        }
        yw->_globalMapRegions.UnloadImages();
        yw->_globalMapRegions.MenuImage = ilbm_menu_map;
        yw->_globalMapRegions.MaskImage = ilbm_mask_map;
        yw->_globalMapRegions.RolloverImage = ilbm_rollover_map;
        yw->_globalMapRegions.FinishedImage = ilbm_finished_map;
        yw->_globalMapRegions.EnabledImage = ilbm_enabled_map;
    }
}

void sb_0x4e75e8__sub0(NC_STACK_ypaworld *yw)
{
    std::array<Common::Rect, 256> regions;

    if ( yw->_globalMapRegions.MaskImage )
    {
        for (int i = 0; i < 256; i++)
        {
            regions[i].left = 10000;
            regions[i].top = 10000;
            regions[i].right = -10000;
            regions[i].bottom = -10000;
        }

        ResBitmap *bitm = yw->_globalMapRegions.MaskImage->GetBitmap();

        SDL_LockSurface(bitm->swTex);
        for (int y = 0; y < bitm->height; y++ )
        {
            uint8_t *ln = ((uint8_t *)bitm->swTex->pixels + y * bitm->swTex->pitch);

            for (int x = 0; x < bitm->width; x++)
            {
                Common::Rect &rgn = regions.at( ln[x] );

                if ( x < rgn.left )
                    rgn.left = x;

                if ( x > rgn.right )
                    rgn.right = x;

                if ( y < rgn.top )
                    rgn.top = y;

                if ( y > rgn.bottom )
                    rgn.bottom = y;
            }
        }

        for (int i = 0; i < 256; i++)
        {
            TMapRegionInfo &minf = yw->_globalMapRegions.MapRegions[i];

            if ( minf.Status != TMapRegionInfo::STATUS_NONE && minf.Status != TMapRegionInfo::STATUS_NETWORK && regions.at(i).IsValid() )
            {
                minf.Rect.left = 2.0 * ((float)(regions[i].left) / (float)bitm->width) + -1.0;
                minf.Rect.right = 2.0 * ((float)(regions[i].right) / (float)bitm->width) + -1.0;
                minf.Rect.top = 2.0 * ((float)(regions[i].top) / (float)bitm->height) + -1.0;
                minf.Rect.bottom = 2.0 * ((float)(regions[i].bottom) / (float)bitm->height) + -1.0;
            }
            else
                minf.Rect = Common::FRect();
        }
        
        SDL_UnlockSurface(bitm->swTex);
    }
}

// CONTINUE on the title (src/continue_logic.h): which levels the campaign map shows. The map's mask picture (the one
// the map itself uses to find the area under the pointer) is read once and freed; a level with pixels in it is on the
// map. Not readable: empty (every level of the campaign table then counts).
const std::vector<unsigned char> &NC_STACK_ypaworld::CampaignMapLevels()
{
    if ( _campaignMapLevelsTried )
        return _campaignMapLevels;
    _campaignMapLevelsTried = true;
    if ( !_globalMapRegions.NumSets )
        return _campaignMapLevels;
    int best = 0, bestD = 65535;
    for ( int i = 0; i < _globalMapRegions.NumSets; i++ )
    {
        const int xx = _globalMapRegions.background_map[i].Size.x - _screenSize.x;
        const int yy = _globalMapRegions.background_map[i].Size.y - _screenSize.y;
        const int d = sqrt(xx * xx + yy * yy);
        if ( d < bestD )
        {
            best = i;
            bestD = d;
        }
    }
    const std::string name = _globalMapRegions.mask_map[best].PicName;
    if ( name.empty() )
        return _campaignMapLevels;
    const std::string oldRsrc = Common::Env.SetPrefix("rsrc", "levels:");
    NC_STACK_bitmap *mask = Utils::ProxyLoadImage({{NC_STACK_rsrc::RSRC_ATT_NAME, name}});
    Common::Env.SetPrefix("rsrc", oldRsrc);
    if ( !mask )
    {
        ypa_log_out("Continue: the campaign map's mask %s could not be read; every campaign level counts\n", name.c_str());
        return _campaignMapLevels;
    }
    ResBitmap *bm = mask->GetBitmap();
    if ( bm && bm->swTex )
    {
        _campaignMapLevels.assign(256, 0);
        SDL_LockSurface(bm->swTex);
        for ( int y = 0; y < bm->height; y++ )
        {
            const uint8_t *ln = (const uint8_t *)bm->swTex->pixels + y * bm->swTex->pitch;
            for ( int x = 0; x < bm->width; x++ )
                _campaignMapLevels[ln[x]] = 1;
        }
        SDL_UnlockSurface(bm->swTex);
        _campaignMapLevels[0] = 0;
    }
    mask->Delete();
    int n = 0;
    for (unsigned char v : _campaignMapLevels)
        n += v;
    printf("[SEQ] continue: the campaign map shows %d levels\n", n);
    return _campaignMapLevels;
}

void NC_STACK_ypaworld::GameShellInitBkgMode(int mode)
{
    sb_0x4e75e8__sub1(this, mode);
    if ( mode == ENVMODE_TUTORIAL || mode == ENVMODE_SINGLEPLAY )
    {
        _firstContactFaction = 0;
        _briefScreen.Stage = TBriefengScreen::STAGE_NONE;
        // (the shared co-op map keeps its own view and region rectangles: this computer's campaign table is not touched)
        if ( !CoopMap::Shown() )
        {
            _globalMapRegions.SelectedRegion = 0;

            sb_0x4e75e8__sub0(this);
        }

        _tipOfDayId = loadTOD(this, "tod.def");

        int v6 = _tipOfDayId + 1;

        if ( (v6 + 2490) > 2512 )
            v6 = 0;
        if ( !CoopPage::KeepsTipOfDay() )   // a co-op session's briefing leaves the profile's tip of the day (coop_page.h)
            writeTOD(this, "tod.def", v6);
    }
}

bool NC_STACK_ypaworld::GameShellInitBkg()
{
    GFX::Engine.raster_func211(Common::Rect (-(_screenSize.x / 2), -(_screenSize.y / 2), _screenSize.x / 2, _screenSize.y / 2) );
    GameShellInitBkgMode(_GameShell->EnvMode);
    return true;
}

//Controls creation methods
bool NC_STACK_ypaworld::CreateTitleControls(){
    _GameShell->titel_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)0},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)0},
        {NC_STACK_button::BTN_ATT_W, (int32_t)_screenSize.x},
        {NC_STACK_button::BTN_ATT_H, (int32_t)_screenSize.y} } );
    if ( !_GameShell->titel_button )
    {
        ypa_log_out("Unable to create Titel-Button-Object\n");
        return false;
    }

    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;
    // Use even spacing for the Reforged title. The 1998 layout keeps
    // SKIRMISH in the original gap after NETWORK.
    const bool evenTitle = HDTex::TitlePictureOn();
    auto titleY = [&](int i, double orig) { return _screenSize.y * (evenTitle ? TitlePicture::ButtonY(i) : orig); };

    btn_64arg.tileset_down = 19;
    btn_64arg.tileset_up = 18;
    btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
    btn_64arg.field_3A = 30;
    btn_64arg.xpos = _screenSize.x * 0.3328125;
    btn_64arg.ypos = titleY(0, 0.2291666666666666);
    btn_64arg.width = _screenSize.x / 3;
    btn_64arg.caption = Locale::Text::Title(Locale::TITLE_GAME);
    btn_64arg.caption2.clear();
    btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
    btn_64arg.pressedCode = 0;
    btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER;
    btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SINGLE_PLAYER_UP;
    btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
    btn_64arg.txt_r = evenTitle ? TitlePicture::kCaptionR : _iniColors[68].r;
    btn_64arg.txt_g = evenTitle ? TitlePicture::kCaptionG : _iniColors[68].g;
    btn_64arg.txt_b = evenTitle ? TitlePicture::kCaptionB : _iniColors[68].b;

    if ( _GameShell->titel_button->Add(&btn_64arg) )
    {
        btn_64arg.ypos = titleY(1, 0.3083333333333334);
        btn_64arg.caption = Locale::Text::Title(Locale::TITLE_NETWORK);
        btn_64arg.caption2.clear();
        btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_MULTIPLAYER_UP;
        btn_64arg.pressedCode = 0;
        btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
        btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER;

        if ( _GameShell->titel_button->Add(&btn_64arg) )
        {
            // Port addition: SKIRMISH (src/skirmish_page.h), right after NETWORK; desktop only (the Quest and the VR
            // builds have no page for it, TitlePicture::kSkirmishButton); failing to add it must not kill the shell
            // the buttons below them move down one place for each (CO-OP CAMPAIGN, src/coop_page.h, right after
            // SKIRMISH; in every build, right after NETWORK in the Quest and the VR builds; in the 1998 look the two share
            // the gap before INPUT, one alone sits in its middle)
            const int sk = TitlePicture::kSkirm + TitlePicture::kCoop;
            if ( TitlePicture::kSkirmishButton )
            {
            btn_64arg.ypos = titleY(2, TitlePicture::kClassicSkirmY);
            btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_SKIRMISH);
            btn_64arg.caption2.clear();
            btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SKIRMISH_UP;
            btn_64arg.pressedCode = 0;
            btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
            btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SKIRMISH;
            if ( !_GameShell->titel_button->Add(&btn_64arg) )
                ypa_log_out("Titel: SKIRMISH button not added\n");
            }
            if ( TitlePicture::kCoopButton )
            {
                btn_64arg.ypos = titleY(2 + TitlePicture::kSkirm, TitlePicture::kClassicCoopY);
                btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_COOP);
                btn_64arg.caption2.clear();
                btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_COOP_UP;
                btn_64arg.pressedCode = 0;
                btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
                btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_COOP;
                if ( !_GameShell->titel_button->Add(&btn_64arg) )
                    ypa_log_out("Titel: CO-OP CAMPAIGN button not added\n");
            }

            btn_64arg.xpos = _screenSize.x * 0.3328125;
            btn_64arg.ypos = titleY(2 + sk, 0.4333333333333334);
            btn_64arg.width = _screenSize.x / 3;
            btn_64arg.caption = Locale::Text::Title(Locale::TITLE_INPUT);
            btn_64arg.caption2.clear();
            btn_64arg.pressedCode = 0;
            btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
            btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_INPUT_SETTINGS;
            btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_INPUT_SETTINGS_UP;

            if ( _GameShell->titel_button->Add(&btn_64arg) )
            {
                btn_64arg.ypos = titleY(3 + sk, 0.5125);
                btn_64arg.caption = Locale::Text::Title(Locale::TITLE_SETTINGS);
                btn_64arg.caption2.clear();
                btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_OPTIONS_UP;
                btn_64arg.pressedCode = 0;
                btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
                btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS;

                if ( _GameShell->titel_button->Add(&btn_64arg) )
                {
                    btn_64arg.ypos = titleY(4 + sk, 0.5916666666666667);
                    btn_64arg.caption = Locale::Text::Title(Locale::TITLE_PROFILE);
                    btn_64arg.caption2.clear();
                    btn_64arg.pressedCode = 0;
                    btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
                    btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SAVE_LOAD_UP;
                    btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SAVE_LOAD;

                    if ( _GameShell->titel_button->Add(&btn_64arg) )
                    {
                        btn_64arg.xpos = _screenSize.x * (evenTitle ? TitlePicture::kLangX : 0.890625);
                        btn_64arg.ypos = _screenSize.y * (evenTitle ? TitlePicture::kCornerY : 0.9583333333333334);
                        btn_64arg.width = _screenSize.x * 0.1;
                        btn_64arg.caption = Locale::Text::Title(Locale::TITLE_LOCALE);
                        btn_64arg.caption2.clear();
                        btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_LANGUAGE_UP;
                        btn_64arg.pressedCode = 0;
                        btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
                        btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE;

                        if ( _GameShell->titel_button->Add(&btn_64arg) )
                        {
                            // Port addition: CINEMA (the game's videos again, src/cinema_page.h) in
                            // the gap between PROFILE and HELP. Desktop only (videos are skipped on
                            // the Quest); failing to add it must not kill the shell.
#ifndef __ANDROID__
                            btn_64arg.xpos = _screenSize.x * 0.3328125;
                            btn_64arg.ypos = titleY(5 + sk, TitlePicture::kClassicCinemaY);
                            btn_64arg.width = _screenSize.x / 3;
                            btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_CINEMA);
                            btn_64arg.caption2.clear();
                            btn_64arg.pressedCode = 0;
                            btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
                            btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CINEMA;
                            btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_CINEMA_UP;
                            if ( !_GameShell->titel_button->Add(&btn_64arg) )
                                ypa_log_out("Titel: CINEMA button not added\n");
#endif

                            btn_64arg.xpos = _screenSize.x * 0.3328125;
                            btn_64arg.ypos = titleY(6 + sk, 0.7166666666666667);
                            btn_64arg.width = _screenSize.x / 3;
                            btn_64arg.caption = Locale::Text::Title(Locale::TITLE_HELP);
                            btn_64arg.caption2.clear();
                            btn_64arg.pressedCode = 0;
                            btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
                            btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_HELP;
                            btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_HELP_UP;

                            if ( _GameShell->titel_button->Add(&btn_64arg) )
                            {
                                btn_64arg.ypos = titleY(7 + sk, 0.7958333333333333);
                                btn_64arg.caption = Locale::Text::Title(Locale::TITLE_QUIT);
                                btn_64arg.caption2.clear();
                                btn_64arg.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_QUIT_UP;
                                btn_64arg.pressedCode = 0;
                                btn_64arg.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
                                btn_64arg.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT;

                                if ( _GameShell->titel_button->Add(&btn_64arg) )
                                    v70 = 1;
                            }
                        }
                    }
                }
            }
        }
    }

    if ( !v70 )
    {
        ypa_log_out("Unable to add button to Titel\n");
        return false;
    }

    // Port identity, right-aligned on the same baseline as the language button
    // and ending just left of it — the corner the original used for its version
    // string. Passive caption; failing to add it must not kill the shell.
    {
        NC_STACK_button::button_64_arg ver;
        ver.button_type = NC_STACK_button::TYPE_CAPTION;
        ver.tileset_down = 16;
        ver.tileset_up = 16;
        ver.field_3A = 16;
        ver.xpos = _screenSize.x * (evenTitle ? TitlePicture::kVerX : 0.45);
        ver.ypos = _screenSize.y * (evenTitle ? TitlePicture::kCornerY : 0.9583333333333334);
        ver.width = _screenSize.x * (evenTitle ? TitlePicture::kVerW : 0.42);
        ver.caption = Common::ShellLabel();
        ver.caption2.clear();
        ver.downCode = 0;
        ver.upCode = 0;
        ver.pressedCode = 0;
        ver.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::LBL_PORT_VERSION;
        ver.flags = NC_STACK_button::FLAG_TEXT | NC_STACK_button::FLAG_RALIGN;
        ver.txt_r = _iniColors[68].r;
        ver.txt_g = _iniColors[68].g;
        ver.txt_b = _iniColors[68].b;

        if ( !_GameShell->titel_button->Add(&ver) )
            ypa_log_out("Titel: port version label not added\n");
    }

    NC_STACK_button::button_66arg v228;

    if ( _GameShell->lang_dlls.size() <= 1 )
    {
        v228.field_4 = 0;
        v228.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE;
        _GameShell->titel_button->Disable(&v228);
    }

    _GameShell->titel_button->HideScreen();
    // CONTINUE (added when the profile has something to continue): looked at again before the title is used
    _GameShell->titleContinueShown = false;
    _GameShell->continueDirty = true;
    return true;
}

// CONTINUE on the title (src/continue_logic.h): the first button, with a caption line under it saying what it loads;
// the other buttons move to make room (src/title_picture.h: ButtonYC in the Reforged title,
// the kClassic* places in the 1998 look). An empty caption puts the title back
// exactly as it is without CONTINUE.
void NC_STACK_ypaworld::TitleSetContinue(const std::string &caption)
{
    UserData *u = _GameShell;
    if ( !u || !u->titel_button )
        return;
    const bool show = !caption.empty();
    const bool evenTitle = HDTex::TitlePictureOn();
    // the buttons in title order and their 1998 places (CreateTitleControls); SKIRMISH and CO-OP CAMPAIGN only where the
    // title has them
    std::vector<int> kIds = {UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER, UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER,
                             UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_INPUT_SETTINGS, UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS,
                             UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SAVE_LOAD, UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CINEMA,
                             UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_HELP, UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT};
    std::vector<double> kOrigY = {0.2291666666666666, 0.3083333333333334, 0.4333333333333334, 0.5125, 0.5916666666666667,
                                  TitlePicture::kClassicCinemaY, 0.7166666666666667, 0.7958333333333333};
    if ( TitlePicture::kCoopButton )
    {
        kIds.insert(kIds.begin() + 2, UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_COOP);
        kOrigY.insert(kOrigY.begin() + 2, TitlePicture::kClassicCoopY);
    }
    if ( TitlePicture::kSkirmishButton )
    {
        kIds.insert(kIds.begin() + 2, UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SKIRMISH);
        kOrigY.insert(kOrigY.begin() + 2, TitlePicture::kClassicSkirmY);
    }
    for ( int i = 0; i < (int)kIds.size(); i++ )
    {
        double y = kOrigY[i];
        if ( evenTitle )
            y = show ? TitlePicture::ButtonYC(i + 1) : TitlePicture::ButtonY(i);
        else if ( show && i == 0 )
            y = TitlePicture::kClassicGameY;
        else if ( show && i == 1 )
            y = TitlePicture::kClassicNetY;
        else if ( show && kIds[i] == UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SKIRMISH )
            y = TitlePicture::kClassicSkirmYC;
        else if ( show && kIds[i] == UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_COOP )
            y = TitlePicture::kClassicCoopYC;   // (third in the Quest and the VR builds, which have no SKIRMISH)
        NC_STACK_button::button_arg76 mv;
        mv.butID = kIds[i];
        mv.xpos = -1;
        mv.ypos = _screenSize.y * y;
        mv.width = -1;
        u->titel_button->setXYWidth(&mv);
    }

    u->titel_button->Remove(UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CONTINUE);
    u->titel_button->Remove(UIWidgets::MAIN_MENU_WIDGET_IDS::LBL_CONTINUE);
    u->titleContinueShown = false;
    if ( show )
    {
        NC_STACK_button::button_64_arg b;
        b.tileset_down = 19;
        b.tileset_up = 18;
        b.button_type = NC_STACK_button::TYPE_BUTTON;
        b.field_3A = 30;
        b.xpos = _screenSize.x * 0.3328125;
        b.ypos = _screenSize.y * (evenTitle ? TitlePicture::ButtonYC(0) : TitlePicture::kClassicContY);
        b.width = _screenSize.x / 3;
        b.caption = Locale::Text::Advanced(Locale::ADV_TITLE_CONTINUE);
        b.caption2.clear();
        b.downCode = UIWidgets::MAIN_MENU_EVENT_IDS::ALL_DOWN;
        b.pressedCode = 0;
        b.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CONTINUE;
        b.upCode = UIWidgets::MAIN_MENU_EVENT_IDS::BTN_CONTINUE_UP;
        b.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
        b.txt_r = evenTitle ? TitlePicture::kCaptionR : _iniColors[68].r;
        b.txt_g = evenTitle ? TitlePicture::kCaptionG : _iniColors[68].g;
        b.txt_b = evenTitle ? TitlePicture::kCaptionB : _iniColors[68].b;
        const bool added = u->titel_button->Add(&b) != 0;

        // the caption line: passive (no codes, a zero-height click box), as wide as the screen allows round the
        // centre, so a long mission name in any language stays on one line
        NC_STACK_button::button_64_arg c;
        c.button_type = NC_STACK_button::TYPE_CAPTION;
        c.tileset_down = 16;
        c.tileset_up = 16;
        c.field_3A = 16;
        c.xpos = _screenSize.x * 0.05;
        c.ypos = _screenSize.y * (evenTitle ? TitlePicture::kContCapY : TitlePicture::kClassicContCapY);
        c.width = _screenSize.x * 0.9;
        c.caption = caption;
        c.caption2.clear();
        c.downCode = 0;
        c.upCode = 0;
        c.pressedCode = 0;
        c.button_id = UIWidgets::MAIN_MENU_WIDGET_IDS::LBL_CONTINUE;
        c.flags = NC_STACK_button::FLAG_TEXT | NC_STACK_button::FLAG_CENTER;
        c.txt_r = evenTitle ? TitlePicture::kCaptionR : _iniColors[68].r;
        c.txt_g = evenTitle ? TitlePicture::kCaptionG : _iniColors[68].g;
        c.txt_b = evenTitle ? TitlePicture::kCaptionB : _iniColors[68].b;
        if ( added && !u->titel_button->Add(&c) )
            ypa_log_out("Titel: CONTINUE caption not added\n");
        if ( added )
            u->titleContinueShown = true;
        else
        {
            ypa_log_out("Titel: CONTINUE button not added; the title stays as it is without it\n");
            TitleSetContinue(std::string());
            return;
        }
    }
    HDTex::SetTitleContinueRows(evenTitle && u->titleContinueShown);
}

bool NC_STACK_ypaworld::CreateSubBarControls(){
    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;
    dword_5A50B6_h = _screenSize.x / 4 - 20;

    _GameShell->sub_bar_button = Nucleus::CInit<NC_STACK_button>({ 
        {NC_STACK_button::BTN_ATT_X, (int32_t)0},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)(_screenSize.y - _fontH)},
        {NC_STACK_button::BTN_ATT_W, (int32_t)_screenSize.x},
        {NC_STACK_button::BTN_ATT_H, (int32_t)_fontH}});

    if ( !_GameShell->sub_bar_button )
    {
        ypa_log_out("Unable to create Button-Object\n");
        return false;
    }

    v70 = 0;

    btn_64arg.tileset_down = 19;
    btn_64arg.field_3A = 30;
    btn_64arg.ypos = 0;
    btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
    btn_64arg.tileset_up = 18;
    btn_64arg.xpos = dword_5A50B6_h + buttonsSpace;
    btn_64arg.width = dword_5A50B6_h;
    btn_64arg.caption = Locale::Text::GlobMap(Locale::GLOBMAP_REWIND);
    btn_64arg.caption2.clear();
    btn_64arg.downCode = 1251;
    btn_64arg.pressedCode = 0;
    btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
    btn_64arg.button_id = 1011;
    btn_64arg.upCode = 1016;
    btn_64arg.txt_r = _iniColors[68].r;
    btn_64arg.txt_g = _iniColors[68].g;
    btn_64arg.txt_b = _iniColors[68].b;

    if ( _GameShell->sub_bar_button->Add(&btn_64arg) )
    {
        btn_64arg.xpos = 2 * (buttonsSpace + dword_5A50B6_h);
        btn_64arg.caption = Locale::Text::GlobMap(Locale::GLOBMAP_STEPFWD);
        btn_64arg.caption2.clear();
        btn_64arg.downCode = 0;
        btn_64arg.upCode = 1020;
        btn_64arg.pressedCode = 1018;
        btn_64arg.button_id = 1013;

        if ( _GameShell->sub_bar_button->Add(&btn_64arg) )
        {
            btn_64arg.xpos = 0;
            btn_64arg.caption = Locale::Text::GlobMap(Locale::GLOBMAP_START);
            btn_64arg.caption2.clear();
            btn_64arg.upCode = 1019;
            btn_64arg.pressedCode = 0;
            btn_64arg.downCode = 1251;
            btn_64arg.button_id = 1014;

            if ( _GameShell->sub_bar_button->Add(&btn_64arg) )
            {
                btn_64arg.xpos = (_screenSize.x - 3 * dword_5A50B6_h - 2 * buttonsSpace);
                btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_GOTOLDSV);
                btn_64arg.caption2.clear();
                btn_64arg.pressedCode = 0;
                btn_64arg.downCode = 1251;
                btn_64arg.button_id = 1020;
                btn_64arg.upCode = 1026;

                if ( _GameShell->sub_bar_button->Add(&btn_64arg) )
                {
                    btn_64arg.xpos = (_screenSize.x - 2 * dword_5A50B6_h - buttonsSpace);
                    btn_64arg.caption = Locale::Text::GlobMap(Locale::GLOBMAP_LOAD);
                    btn_64arg.caption2.clear();
                    btn_64arg.upCode = 1021;
                    btn_64arg.pressedCode = 0;
                    btn_64arg.downCode = 1251;
                    btn_64arg.button_id = 1015;

                    if ( _GameShell->sub_bar_button->Add(&btn_64arg) )
                    {
                        btn_64arg.xpos = _screenSize.x - dword_5A50B6_h;
                        btn_64arg.caption = Locale::Text::GlobMap(Locale::GLOBMAP_GOBACK);
                        btn_64arg.caption2.clear();
                        btn_64arg.pressedCode = 0;
                        btn_64arg.downCode = 1251;
                        btn_64arg.button_id = 1019;
                        btn_64arg.upCode = 1013;

                        if ( _GameShell->sub_bar_button->Add(&btn_64arg) )
                        {
                            v70 = 1;
                        }
                    }
                }
            }
        }
    }
    if ( v70 )
    {
        btn_64arg.xpos = dword_5A50B6_h + buttonsSpace;
        btn_64arg.width = _screenSize.x - 2 * btn_64arg.xpos;
        btn_64arg.button_id = btn_64arg.upCode = ReportBox::kFeedbackButton;
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_FB_TITLE);
        v70 = _GameShell->sub_bar_button->Add(&btn_64arg);
    }
    if ( !v70 )
    {
        ypa_log_out("Unable to add button to sub-bar\n");
        return false;
    }
    NC_STACK_button::button_66arg v228;
    if ( _GameShell->sgmSaveExist != 1 )
    {
        v228.butID = 1015;
        v228.field_4 = 0;
        _GameShell->sub_bar_button->Disable(&v228);
    }

    v228.field_4 = 0;
    v228.butID = 1014;
    _GameShell->sub_bar_button->Disable(&v228);

    v228.butID = 1013;
    _GameShell->sub_bar_button->Disable(&v228);

    v228.butID = 1011;
    _GameShell->sub_bar_button->Disable(&v228);

    _GameShell->sub_bar_button->HideScreen();
    return true;
}
bool NC_STACK_ypaworld::CreateConfirmControls()
{

    _GameShell->confirm_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)0},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)0},
        {NC_STACK_button::BTN_ATT_W, (int32_t)_screenSize.x},
        {NC_STACK_button::BTN_ATT_H, (int32_t)_screenSize.y}} );
    if ( !_GameShell->confirm_button )
    {
        ypa_log_out("Unable to create Confirm-Button-Object\n");
        return false;
    }

    NC_STACK_button::button_64_arg btn_64arg;
    btn_64arg.tileset_up = 18;
    btn_64arg.tileset_down = 19;
    btn_64arg.field_3A = 30;
    btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
    btn_64arg.xpos = _screenSize.x * 0.25;
    btn_64arg.ypos = _screenSize.y * 0.53125;
    btn_64arg.width = _screenSize.x * 0.125;
    btn_64arg.caption = Locale::Text::Common(Locale::CMN_OK);
    btn_64arg.caption2.clear();
    btn_64arg.pressedCode = 0;
    btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
    btn_64arg.upCode = 1350;
    btn_64arg.downCode = 1251;
    btn_64arg.button_id = 1300;
    btn_64arg.txt_r = _iniColors[68].r;
    btn_64arg.txt_g = _iniColors[68].g;
    btn_64arg.txt_b = _iniColors[68].b;

    if ( _GameShell->confirm_button->Add(&btn_64arg) )
    {
        btn_64arg.xpos = _screenSize.x * 0.625;
        btn_64arg.caption = Locale::Text::Common(Locale::CMN_CANCEL);
        btn_64arg.upCode = 1351;
        btn_64arg.caption2.clear();
        btn_64arg.button_id = 1301;
        btn_64arg.downCode = 1251;
        btn_64arg.pressedCode = 0;

        if ( _GameShell->confirm_button->Add(&btn_64arg) )
        {
            btn_64arg.tileset_down = 16;
            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
            btn_64arg.tileset_up = 16;
            btn_64arg.field_3A = 16;
            btn_64arg.xpos = _screenSize.x * 0.25;
            btn_64arg.ypos = _screenSize.y * 0.4375;
            btn_64arg.caption = " ";
            btn_64arg.caption2.clear();
            btn_64arg.downCode = 0;
            btn_64arg.upCode = 0;
            btn_64arg.pressedCode = 0;
            btn_64arg.flags = NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
            btn_64arg.button_id = 1302;
            btn_64arg.width = _screenSize.x * 0.5;
            btn_64arg.txt_r = _iniColors[60].r;
            btn_64arg.txt_g = _iniColors[60].g;
            btn_64arg.txt_b = _iniColors[60].b;

            if ( _GameShell->confirm_button->Add(&btn_64arg) )
            {
                btn_64arg.button_id = 1303;
                btn_64arg.ypos = _screenSize.y * 0.46875;
                btn_64arg.caption = " ";
                btn_64arg.flags = NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                btn_64arg.caption2.clear();

                _GameShell->confirm_button->Add(&btn_64arg);
            }
        }
    }
    NC_STACK_button::button_66arg v228;
    v228.field_4 = 0;
    v228.butID = 1300;
    _GameShell->confirm_button->Disable(&v228);

    v228.butID = 1301;
    _GameShell->confirm_button->Disable(&v228);

    _GameShell->confirm_button->HideScreen();
    return true;
}
// "KEYS: 1998 / MODERN (WASD) / CUSTOM" (src/key_layout.h): a button in the free left part of the
// Force Feedback row (id 1084); clicking it asks, then switches the keys the two layouts set
// differently. Desktop only: the VR shell keeps its page as it is.
static bool AddInputLayoutButton(NC_STACK_ypaworld *yw, int ypos)
{
#ifdef __ANDROID__
    return true; // the Quest app keeps its page as it is (desktop keyboard and mouse only)
#endif
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return true;
#endif
    NC_STACK_button::button_64_arg a;
    a.tileset_down = 19;
    a.tileset_up = 18;
    a.field_3A = 30;
    a.button_type = NC_STACK_button::TYPE_BUTTON;
    a.xpos = 0;
    a.ypos = ypos;
    a.width = button1LineWidth - buttonsSpace;
    a.caption = Locale::Text::Advanced(Locale::ADV_KEYS_1998);
    a.caption2.clear();
    a.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
    a.downCode = 1251;
    a.upCode = 1084;
    a.pressedCode = 0;
    a.button_id = 1084;
    a.txt_r = yw->_iniColors[68].r;
    a.txt_g = yw->_iniColors[68].g;
    a.txt_b = yw->_iniColors[68].b;
    return yw->_GameShell->button_input_button->Add(&a) != 0;
}

// Input page invert rows, two checkboxes per row (left at the list's left edge, right in
// the joystick row's right column): "Invert vertical aim (tanks)" / "(aircraft)", then
// "Invert mouse up/down" / "left/right" and "Invert steering (controller)" in the two rows
// under it; OK / Cancel / Help come last, under all three.
// "Shift adds to route" (src/route_queue.h): a checkbox in the free left part of the Engine
// Vibration row, under the KEYS button (id 1085, codes 1086 ticked / 1087 cleared). Desktop only.
static bool AddInputRouteBox(NC_STACK_ypaworld *yw, int ypos, int menuWidth)
{
#ifdef __ANDROID__
    return true; // the Quest app keeps its page as it is (desktop keyboard and mouse only)
#endif
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return true;
#endif
    NC_STACK_button::button_64_arg a;
    a.tileset_down = 19;
    a.tileset_up = 18;
    a.field_3A = 30;
    a.button_type = NC_STACK_button::TYPE_CHECKBX;
    a.xpos = 0;
    a.ypos = ypos;
    a.width = checkBoxWidth;
    a.caption = "g";
    a.caption2 = "g";
    a.flags = 0;
    a.downCode = 1086;
    a.upCode = 1087;
    a.pressedCode = 0;
    a.button_id = 1085;
    if ( !yw->_GameShell->button_input_button->Add(&a) )
        return false;

    a = NC_STACK_button::button_64_arg();
    a.tileset_down = 16;
    a.tileset_up = 16;
    a.field_3A = 16;
    a.button_type = NC_STACK_button::TYPE_CAPTION;
    a.xpos = checkBoxWidth + buttonsSpace;
    a.ypos = ypos;
    a.width = menuWidth / 3 - checkBoxWidth - 2 * buttonsSpace; // up to the Engine Vibration checkbox
    a.caption = Locale::Text::Advanced(Locale::ADV_ROUTE_APPEND);
    a.caption2.clear();
    a.button_id = 2;
    a.flags = NC_STACK_button::FLAG_TEXT;
    a.txt_r = yw->_iniColors[60].r;
    a.txt_g = yw->_iniColors[60].g;
    a.txt_b = yw->_iniColors[60].b;
    return yw->_GameShell->button_input_button->Add(&a) != 0;
}

static bool AddInputInvertRow(NC_STACK_ypaworld *yw, int ypos, int menuWidth, int row = 0)
{
    NC_STACK_button::button_64_arg a;
    struct Box { int x, w; int id, down, up; Locale::ADV cap; };
    const int w = menuWidth / 2 - checkBoxWidth - 2 * buttonsSpace;
    const Box rows[3][2] = {
        { { 0, w, 1067, 1070, 1071, Locale::ADV_INVERTAIM_TANK },
          { buttonsSpace + menuWidth / 2, w, 1068, 1072, 1073, Locale::ADV_INVERTAIM_AIR } },
        { { 0, w, 1076, 1080, 1081, Locale::ADV_INVERT_MOUSEY },
          { buttonsSpace + menuWidth / 2, w, 1077, 1082, 1083, Locale::ADV_INVERT_MOUSEX } },
        { { 0, w, 1075, 1078, 1079, Locale::ADV_INVERT_PADX },
          { -1, 0, 0, 0, 0, Locale::ADV_INVERT_PADX } },
    };
#ifdef UA_VR_ENABLED
    // The mouse and controller-steering inverts are desktop play only: VR never captures
    // the mouse and keeps its own controller mapping, so the VR shell does not show them.
    if ( row > 0 && VR::Active() )
    {
        printf("input page: invert row %d not shown (VR)\n", row);
        return true;
    }
#endif
    if ( row > 0 )
        printf("input page: invert row %d shown\n", row);
    for (const auto &b : rows[row])
    {
        if ( b.x < 0 )
            continue;
        a = NC_STACK_button::button_64_arg();
        a.tileset_down = 19;
        a.tileset_up = 18;
        a.field_3A = 30;
        a.button_type = NC_STACK_button::TYPE_CHECKBX;
        a.xpos = b.x;
        a.ypos = ypos;
        a.width = checkBoxWidth;
        a.caption = "g";
        a.caption2 = "g";
        a.flags = 0;
        a.downCode = b.down;
        a.upCode = b.up;
        a.pressedCode = 0;
        a.button_id = b.id;
        if ( !yw->_GameShell->button_input_button->Add(&a) )
            return false;

        a.tileset_down = 16;
        a.tileset_up = 16;
        a.field_3A = 16;
        a.button_type = NC_STACK_button::TYPE_CAPTION;
        a.xpos = b.x + checkBoxWidth + buttonsSpace;
        a.width = b.w;
        a.caption = Locale::Text::Advanced(b.cap);
        a.caption2.clear();
        a.button_id = 2;
        a.downCode = 0;
        a.upCode = 0;
        a.pressedCode = 0;
        a.flags = NC_STACK_button::FLAG_TEXT;
        a.txt_r = yw->_iniColors[60].r;
        a.txt_g = yw->_iniColors[60].g;
        a.txt_b = yw->_iniColors[60].b;
        if ( !yw->_GameShell->button_input_button->Add(&a) )
            return false;
    }
    return true;
}

bool NC_STACK_ypaworld::CreateInputControls()
{
    int menuWidth = _screenSize.x * 0.7;
    int posLeftPaddingX = (_screenSize.x - menuWidth) / 2;
    // OK / Help / Cancel: the last row of the page, under the two desktop invert rows (as on the Options
    // page); in VR those rows are not shown, so the buttons keep their place
    // (the Quest / phone page keeps its 22868e5 places: buttons at bottomButtonsY, inverts under them)
    int inputOkY = bottomButtonsY + 2 * (vertMenuSpace + _fontH);
    int invertY1 = bottomButtonsY, invertY2 = bottomButtonsY + vertMenuSpace + _fontH;
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        inputOkY = bottomButtonsY;
#endif
#ifdef __ANDROID__
    inputOkY = bottomButtonsY;
    invertY1 = bottomButtonsY + 2 * vertMenuSpace + _fontH;
    invertY2 = bottomButtonsY + 3 * vertMenuSpace + 2 * _fontH;
#endif
    
    GuiList::tInit args;
    args.resizeable = false;
#ifdef __ANDROID__
    args.numEntries = World::INPUT_BIND_ALLY_HELP - 1;   // the Quest has no skirmish: no ally keys in its list
#else
    args.numEntries = World::INPUT_BIND_MAX - 1;
#endif
    args.shownEntries = 8;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 8;
    args.withIcon = false;
    args.entryHeight = _fontH;
    args.entryWidth = dword_5A50B2_h;
    args.enabled = true;
    args.vborder = _fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;

    if ( !_GameShell->input_listview.Init(this, args) )
    {
        ypa_log_out("Unable to create Input-ListView\n");
        return false;
    }

    _GameShell->input_listview.x = posLeftPaddingX;
    _GameShell->input_listview.y = scaledFontHeight + (vertMenuSpace + _fontH) * 4;

    _GameShell->button_input_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)posLeftPaddingX},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)scaledFontHeight},
        {NC_STACK_button::BTN_ATT_W, (int32_t)(_screenSize.x - posLeftPaddingX)},
        {NC_STACK_button::BTN_ATT_H, (int32_t)(_screenSize.y - scaledFontHeight)}});
    if ( !_GameShell->button_input_button )
    {
        ypa_log_out("Unable to create Input-Button\n");
        return false;
    }

    // the three intro lines as the .lng has them, unless one is wider than its caption in this font (the 1998 look's
    // bitmap font is wider: the 1998 Russian file's second line, the English one's first): then the same words,
    // wrapped again over the three lines when that cuts off less (src/text_wrap.h). The room is the caption's own
    // width (a TYPE_CAPTION text gets the button's whole width). Not on the Quest, not in a desktop VR session: their
    // page keeps the lines as in 0.8.6.
    std::vector<std::string> inputIntro = { Locale::Text::Dialogs(Locale::DLG_I_TXT2), Locale::Text::Dialogs(Locale::DLG_I_TXT3),
                                            Locale::Text::Dialogs(Locale::DLG_I_TXT4) };
    bool introFit = true;
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        introFit = false;
#endif
#ifndef __ANDROID__
    if ( introFit )
    {
        TileMap *capFont = GFX::Engine.GetTileset(16);
        auto measure = [capFont](const std::string &t) {
            const int w = GFX::Engine.TextWidth(t);
            return (w >= 0 || !capFont) ? w : capFont->GetWidth(t);
        };
        const int room = menuWidth;
        const std::vector<std::string> fitted = TextWrap::FitParagraph(inputIntro, measure, room);
        if ( fitted != inputIntro )
            printf("input page: intro re-wrapped to fit (%d px)\n", room);
        inputIntro = fitted;
    }
#else
    (void)introFit;
#endif
    for (std::string &l : inputIntro)
        if ( l.empty() )
            l = " "; // a caption button refuses an empty caption
    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;

    v70 = 0;
    btn_64arg.tileset_down = 16;
    btn_64arg.tileset_up = 16;
    btn_64arg.field_3A = 16;
    btn_64arg.xpos = 0;
    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
    btn_64arg.ypos = 0;
    btn_64arg.width = menuWidth;
    btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_I_TITLE);
    btn_64arg.downCode = 0;
    btn_64arg.caption2.clear();
    btn_64arg.upCode = 0;
    btn_64arg.pressedCode = 0;
    btn_64arg.button_id = 1057;
    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
    btn_64arg.txt_r = _iniColors[68].r;
    btn_64arg.txt_g = _iniColors[68].g;
    btn_64arg.txt_b = _iniColors[68].b;

    if ( _GameShell->button_input_button->Add(&btn_64arg) )
    {
        btn_64arg.xpos = 0;
        btn_64arg.ypos = vertMenuSpace + _fontH;
        btn_64arg.caption = inputIntro[0];
        btn_64arg.caption2.clear();
        btn_64arg.pressedCode = 0;
        btn_64arg.button_id = 1058;
        btn_64arg.txt_r = _iniColors[60].r;
        btn_64arg.txt_g = _iniColors[60].g;
        btn_64arg.txt_b = _iniColors[60].b;

        if ( _GameShell->button_input_button->Add(&btn_64arg) )
        {
            btn_64arg.xpos = 0;
            btn_64arg.ypos = 2 * (_fontH + vertMenuSpace);
            btn_64arg.caption = inputIntro[1];
            btn_64arg.caption2.clear();
            btn_64arg.pressedCode = 0;
            btn_64arg.button_id = 1059;

            if ( _GameShell->button_input_button->Add(&btn_64arg) )
            {
                btn_64arg.xpos = 0;
                btn_64arg.ypos = 3 * (vertMenuSpace + _fontH);
                btn_64arg.caption = inputIntro[2];
                btn_64arg.caption2.clear();
                btn_64arg.pressedCode = 0;
                btn_64arg.button_id = 1060;

                if ( _GameShell->button_input_button->Add(&btn_64arg) )
                {
                    btn_64arg.tileset_down = 19;
                    btn_64arg.field_3A = 30;
                    btn_64arg.tileset_up = 18;
                    btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                    btn_64arg.xpos = menuWidth / 6;
                    btn_64arg.caption = "g";
                    btn_64arg.caption2 = "g";
                    btn_64arg.upCode = 1051;
                    btn_64arg.pressedCode = 0;
                    btn_64arg.flags = 0;
                    btn_64arg.ypos = 6 * vertMenuSpace + 14 * _fontH;
                    btn_64arg.width = checkBoxWidth;
                    btn_64arg.downCode = 1050;
                    btn_64arg.button_id = 1050;

                    if ( _GameShell->button_input_button->Add(&btn_64arg) )
                    {
                        btn_64arg.tileset_down = 16;
                        btn_64arg.tileset_up = 16;
                        btn_64arg.field_3A = 16;
                        btn_64arg.xpos = (checkBoxWidth + buttonsSpace + menuWidth / 6);
                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                        btn_64arg.width = (menuWidth / 2 - buttonsSpace);
                        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_I_JOYSTICK);
                        btn_64arg.button_id = 2;
                        btn_64arg.caption2.clear();
                        btn_64arg.downCode = 0;
                        btn_64arg.upCode = 0;
                        btn_64arg.pressedCode = 0;
                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                        btn_64arg.txt_r = _iniColors[60].r;
                        btn_64arg.txt_g = _iniColors[60].g;
                        btn_64arg.txt_b = _iniColors[60].b;

                        if ( _GameShell->button_input_button->Add(&btn_64arg) )
                        {
                            btn_64arg.tileset_down = 19;
                            btn_64arg.field_3A = 30;
                            btn_64arg.tileset_up = 18;
                            btn_64arg.caption = "g";
                            btn_64arg.caption2 = "g";
                            btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                            btn_64arg.xpos = buttonsSpace + (menuWidth / 2);
                            btn_64arg.width = checkBoxWidth;
                            btn_64arg.downCode = 1058;
                            btn_64arg.pressedCode = 0;
                            btn_64arg.button_id = 1061;
                            btn_64arg.upCode = 1059;
                            btn_64arg.flags = 0;

                            if ( _GameShell->button_input_button->Add(&btn_64arg) )
                            {
                                btn_64arg.tileset_down = 16;
                                btn_64arg.tileset_up = 16;
                                btn_64arg.field_3A = 16;
                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                btn_64arg.xpos = (checkBoxWidth + (menuWidth / 2) + 2 * buttonsSpace);
                                btn_64arg.width = ((menuWidth / 2) - buttonsSpace);
                                // "Tank stick layout: AIM / DRIVE", follows the checkbox
                                // (UserData::RefreshInputControls); own id for SetText
                                btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_TANKSTICK_DRIVE);
                                btn_64arg.caption2.clear();
                                btn_64arg.downCode = 0;
                                btn_64arg.upCode = 0;
                                btn_64arg.pressedCode = 0;
                                btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                btn_64arg.button_id = 1066;
                                btn_64arg.txt_r = _iniColors[60].r;
                                btn_64arg.txt_g = _iniColors[60].g;
                                btn_64arg.txt_b = _iniColors[60].b;

                                if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                {
                                    btn_64arg.tileset_down = 19;
                                    btn_64arg.field_3A = 30;
                                    btn_64arg.tileset_up = 18;
                                    btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                    btn_64arg.xpos = menuWidth / 3;
                                    btn_64arg.caption = "g";
                                    btn_64arg.caption2 = "g";
                                    btn_64arg.upCode = 1055;
                                    btn_64arg.button_id = 1055;
                                    btn_64arg.ypos = 7 * vertMenuSpace + (15 * _fontH);
                                    btn_64arg.pressedCode = 0;
                                    btn_64arg.width = checkBoxWidth;
                                    btn_64arg.flags = 0;
                                    btn_64arg.downCode = 1056;

                                    if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                    {
                                        btn_64arg.tileset_down = 16;
                                        btn_64arg.tileset_up = 16;
                                        btn_64arg.field_3A = 16;
                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                        btn_64arg.xpos = (checkBoxWidth + (menuWidth / 3) + buttonsSpace);
                                        btn_64arg.width = menuWidth / 2;
                                        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_I_FF);
                                        btn_64arg.button_id = 2;
                                        btn_64arg.caption2.clear();
                                        btn_64arg.downCode = 0;
                                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                        btn_64arg.upCode = 0;
                                        btn_64arg.pressedCode = 0;

                                        if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                        {
                                            btn_64arg.tileset_down = 19;
                                            btn_64arg.tileset_up = 18;
                                            btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                            btn_64arg.field_3A = 30;
                                            // Delete / Reset to defaults / CONTROLLER BUTTONS: three
                                            // columns like the OK / Help / Cancel row (port addition)
                                            btn_64arg.xpos = 0;
                                            btn_64arg.ypos = 5 * vertMenuSpace + 13 * _fontH;
                                            btn_64arg.width = button1LineWidth;
                                            btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_I_DELETE);
                                            btn_64arg.downCode = 1251;
                                            btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                            btn_64arg.caption2.clear();
                                            btn_64arg.pressedCode = 0;
                                            btn_64arg.upCode = 1057;
                                            btn_64arg.button_id = 1056;
                                            btn_64arg.txt_r = _iniColors[68].r;
                                            btn_64arg.txt_g = _iniColors[68].g;
                                            btn_64arg.txt_b = _iniColors[68].b;

                                            if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                            {
                                                btn_64arg.xpos = bottomSecondBtnPosX;
                                                btn_64arg.caption = Locale::Text::Common(Locale::CMN_RESETDEF);
                                                btn_64arg.caption2.clear();
                                                btn_64arg.pressedCode = 0;
                                                btn_64arg.upCode = 1053;
                                                btn_64arg.button_id = 1053;

                                                if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                                {
                                                    btn_64arg.xpos = 0;
                                                    btn_64arg.ypos = inputOkY;
                                                    btn_64arg.width = button1LineWidth;
                                                    btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                                    btn_64arg.caption = Locale::Text::Common(Locale::CMN_OK);
                                                    btn_64arg.caption2.clear();
                                                    btn_64arg.pressedCode = 0;
                                                    btn_64arg.button_id = 1051;
                                                    btn_64arg.upCode = 1052;
                                                    btn_64arg.downCode = 1251;

                                                    if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                                    {
                                                        btn_64arg.xpos = bottomThirdBtnPosX;
                                                        btn_64arg.ypos = inputOkY;
                                                        btn_64arg.width = button1LineWidth;
                                                        btn_64arg.caption = Locale::Text::Common(Locale::CMN_HELP);
                                                        btn_64arg.upCode = 1250;
                                                        btn_64arg.caption2.clear();
                                                        btn_64arg.button_id = 1052;
                                                        btn_64arg.pressedCode = 0;

                                                        if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                                        {
                                                            btn_64arg.xpos = bottomSecondBtnPosX;
                                                            btn_64arg.ypos = inputOkY;
                                                            btn_64arg.width = button1LineWidth;
                                                            btn_64arg.caption = Locale::Text::Common(Locale::CMN_CANCEL);
                                                            btn_64arg.upCode = 1054;
                                                            btn_64arg.button_id = 1054;
                                                            btn_64arg.caption2.clear();
                                                            btn_64arg.pressedCode = 0;

                                                            if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                                            {
                                                                // Port addition: the engine-hum toggle, a row below
                                                                // Force Feedback and laid out to match it.
                                                                btn_64arg.tileset_down = 19;
                                                                btn_64arg.tileset_up = 18;
                                                                btn_64arg.field_3A = 30;
                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                btn_64arg.xpos = menuWidth / 3;
                                                                btn_64arg.ypos = 8 * vertMenuSpace + (16 * _fontH);
                                                                btn_64arg.width = checkBoxWidth;
                                                                btn_64arg.caption = "g";
                                                                btn_64arg.caption2 = "g";
                                                                btn_64arg.flags = 0;
                                                                btn_64arg.downCode = 1062;
                                                                btn_64arg.upCode = 1063;
                                                                btn_64arg.pressedCode = 0;
                                                                btn_64arg.button_id = 1065;

                                                                if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                                                {
                                                                    btn_64arg.tileset_down = 16;
                                                                    btn_64arg.tileset_up = 16;
                                                                    btn_64arg.field_3A = 16;
                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                    btn_64arg.xpos = (checkBoxWidth + (menuWidth / 3) + buttonsSpace);
                                                                    btn_64arg.width = menuWidth / 2;
                                                                    btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_ENGINERUMBLE);
                                                                    btn_64arg.caption2.clear();
                                                                    btn_64arg.button_id = 2;
                                                                    btn_64arg.downCode = 0;
                                                                    btn_64arg.upCode = 0;
                                                                    btn_64arg.pressedCode = 0;
                                                                    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                    btn_64arg.txt_r = _iniColors[60].r;
                                                                    btn_64arg.txt_g = _iniColors[60].g;
                                                                    btn_64arg.txt_b = _iniColors[60].b;

                                                                    if ( _GameShell->button_input_button->Add(&btn_64arg) )
                                                                    {
                                                                        // Port addition: the vertical aim inverts, one row
                                                                        // below, laid out like the joystick row.
                                                                        v70 = AddInputLayoutButton(this, 7 * vertMenuSpace + 15 * _fontH) &&
                                                                              AddInputRouteBox(this, 8 * vertMenuSpace + 16 * _fontH, menuWidth) &&
                                                                              AddInputInvertRow(this, 9 * vertMenuSpace + 17 * _fontH, menuWidth) &&
                                                                              AddInputInvertRow(this, invertY1, menuWidth, 1) &&
                                                                              AddInputInvertRow(this, invertY2, menuWidth, 2) ? 1 : 0;
                                                                    }
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if ( v70 )
    {
        // Port addition: the CONTROLLER BUTTONS page (src/pad_page.h)
        NC_STACK_button::button_64_arg a;
        a.tileset_down = 19;
        a.tileset_up = 18;
        a.field_3A = 30;
        a.button_type = NC_STACK_button::TYPE_BUTTON;
        a.xpos = bottomThirdBtnPosX;
        a.ypos = 5 * vertMenuSpace + 13 * _fontH;
        a.width = button1LineWidth;
        a.caption = Locale::Text::Advanced(Locale::ADV_PADBUTTONS);
        a.caption2.clear();
        a.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
        a.downCode = 1251;
        a.upCode = 1074;
        a.pressedCode = 0;
        a.button_id = 1069;
        a.txt_r = _iniColors[68].r;
        a.txt_g = _iniColors[68].g;
        a.txt_b = _iniColors[68].b;
        v70 = _GameShell->button_input_button->Add(&a) ? 1 : 0;
#ifndef __ANDROID__
        // Port addition: the STICK AND THROTTLE page (src/stick_page.h), in the CONTROLLER
        // BUTTONS / Help column on the "Invert steering (controller)" row (its right half is
        // free); not in the VR shell (that row is not shown there)
        bool stickBtn = v70 != 0;
#ifdef UA_VR_ENABLED
        stickBtn = stickBtn && !VR::Active();
#endif
        if ( stickBtn )
        {
            a.ypos = invertY2;
            a.caption = Locale::Text::Advanced(Locale::ADV_STICK_TITLE);
            a.upCode = 1090;
            a.button_id = 1090;
            v70 = _GameShell->button_input_button->Add(&a) ? 1 : 0;
        }
#endif
    }
    if ( !v70 )
    {
        ypa_log_out("Unable to add input-button\n");
        return false;
    }

    _GameShell->button_input_button->HideScreen();
    return true;
}
bool NC_STACK_ypaworld::CreateVideoControls()
{
    int menuWidth = _screenSize.x * 0.7;
    int posLeftPaddingX = (_screenSize.x - menuWidth) / 2;
    // OK / Help / Cancel: the last row of the page, under the screen-fit row (flat); VR keeps its layout
    int okRowY = bottomButtonsY + vertMenuSpace + _fontH + vertMenuSpace;
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        okRowY = bottomButtonsY;
#endif
    
    int v261 = 0;
    int v3 = 0;

    const std::vector<GFX::TGFXDeviceInfo> &devices = GFX::Engine.GetDevices();
    
    for ( const GFX::TGFXDeviceInfo &dev : devices )
    {
        if ( dev.isCurrent )
        {
            _GameShell->win3d_guid = dev.guid ;

            if ( !StriCmp(dev.name, "software") )
                _GameShell->win3d_name = Locale::Text::Advanced(Locale::ADV_SOFTWARE);
            else
                _GameShell->win3d_name = dev.name;

            v3 = v261;
            break;
        }
        v261++;
    }

    int v294 = menuWidth - 3 * buttonsSpace - _fontVBScrollW;
    int v94 = (menuWidth - 3 * buttonsSpace - _fontVBScrollW) * 0.6;

    GuiList::tInit args;
    args = GuiList::tInit();
    args.resizeable = false;
    args.numEntries = GFX::GFXEngine::Instance.GetAvailableModes().size();
    args.shownEntries = 4;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 4;
    args.withIcon = false;
    args.entryHeight = _fontH;
    args.entryWidth = v94;
    args.enabled = true;
    args.vborder = _fontBorderH;
    args.instantInput = true;
    args.keyboardInput = true;

    if ( !_GameShell->video_listvw.Init(this, args) )
    {
        ypa_log_out("Unable to create Game-Video-Menu\n");
        return false;
    }

    args = GuiList::tInit();
    args.resizeable = false;
    args.numEntries = devices.size();
    args.shownEntries = 4;
    args.firstShownEntry = 0;
    args.selectedEntry = v3;
    args.maxShownEntries = 4;
    args.withIcon = false;
    args.entryHeight = _fontH;
    args.entryWidth = v94;
    args.enabled = true;
    args.vborder = _fontBorderH;
    args.instantInput = true;
    args.keyboardInput = true;

    if ( !_GameShell->d3d_listvw.Init(this, args) )
    {
        ypa_log_out("Unable to create D3D-Menu\n");
        return false;
    }

    _GameShell->video_button = Nucleus::CInit<NC_STACK_button>({
        {NC_STACK_button::BTN_ATT_X, (int32_t)posLeftPaddingX},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)scaledFontHeight},
        {NC_STACK_button::BTN_ATT_W, (int32_t)(_screenSize.x - posLeftPaddingX)},
        {NC_STACK_button::BTN_ATT_H, (int32_t)(_screenSize.y - scaledFontHeight)}});

    if ( !_GameShell->video_button )
    {
        ypa_log_out("Unable to create Video-Button\n");
        return false;
    }

    int v98 = v294 * 0.4;
    int v99 = posLeftPaddingX + buttonsSpace + v98;

    _GameShell->video_listvw.x = v99;
    _GameShell->video_listvw.y = 6 * vertMenuSpace + 6 * _fontH + scaledFontHeight;

    _GameShell->d3d_listvw.x = v99;
    _GameShell->d3d_listvw.y = 7 * vertMenuSpace + 7 * _fontH + scaledFontHeight;

    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;

    v70 = 0;

    btn_64arg.tileset_down = 16;
    btn_64arg.tileset_up = 16;
    btn_64arg.field_3A = 16;
    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
    btn_64arg.xpos = 0;
    btn_64arg.ypos = 0;
    btn_64arg.width = menuWidth;
    btn_64arg.caption = OptionsIntro(Locale::ADV_OPT_TITLE, Locale::Text::Dialogs(Locale::DLG_S_TITLE));
    btn_64arg.caption2.clear();
    btn_64arg.downCode = 0;
    btn_64arg.upCode = 0;
    btn_64arg.pressedCode = 0;
    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
    btn_64arg.button_id = 1168;
    btn_64arg.txt_r = _iniColors[68].r;
    btn_64arg.txt_g = _iniColors[68].g;
    btn_64arg.txt_b = _iniColors[68].b;

    if ( _GameShell->video_button->Add(&btn_64arg) )
    {
        btn_64arg.xpos = 0;
        btn_64arg.ypos = vertMenuSpace + _fontH;
        btn_64arg.width = menuWidth;
        btn_64arg.caption = VRSettingsText(OptionsIntro(Locale::ADV_OPT_TXT2, Locale::Text::Dialogs(Locale::DLG_S_TXT2)), " "); // row 1 = RESTORE VR DEFAULTS + FPS COUNTER
        btn_64arg.caption2.clear();
        btn_64arg.button_id = 1169;
        btn_64arg.txt_r = _iniColors[60].r;
        btn_64arg.txt_g = _iniColors[60].g;
        btn_64arg.txt_b = _iniColors[60].b;

        if ( _GameShell->video_button->Add(&btn_64arg) )
        {
            btn_64arg.xpos = 0;
            btn_64arg.ypos = 2 * (_fontH + vertMenuSpace);
            btn_64arg.width = menuWidth;
            btn_64arg.caption = VRSettingsText(OptionsIntro(Locale::ADV_OPT_TXT3, Locale::Text::Dialogs(Locale::DLG_S_TXT3)), " ");
            btn_64arg.button_id = 1170;
            btn_64arg.caption2.clear();

            if ( _GameShell->video_button->Add(&btn_64arg) )
            {
                btn_64arg.xpos = 0;
                btn_64arg.width = menuWidth;
                btn_64arg.ypos = 3 * (_fontH + vertMenuSpace);
                btn_64arg.caption = VRSettingsText(OptionsIntro(Locale::ADV_OPT_TXT4, Locale::Text::Dialogs(Locale::DLG_S_TXT4)), " ");
                btn_64arg.caption2.clear();
                btn_64arg.button_id = 1171;

                if ( _GameShell->video_button->Add(&btn_64arg) )
                {
                    btn_64arg.tileset_down = 16;
                    btn_64arg.tileset_up = 16;
                    btn_64arg.field_3A = 16;
                    btn_64arg.xpos = 0;
                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                    btn_64arg.ypos = 5 * (_fontH + vertMenuSpace);
                    btn_64arg.width = v98;
                    btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_RES);
                    btn_64arg.caption2.clear();
                    btn_64arg.downCode = 0;
                    btn_64arg.upCode = 0;
                    btn_64arg.pressedCode = 0;
                    btn_64arg.button_id = OptionsLayout::ID_CAP_RES;
                    btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_TEXT;
                    btn_64arg.txt_r = _iniColors[60].r;
                    btn_64arg.txt_g = _iniColors[60].g;
                    btn_64arg.txt_b = _iniColors[60].b;

                    if ( _GameShell->video_button->Add(&btn_64arg) )
                    {
                        btn_64arg.tileset_down = 19;
                        btn_64arg.field_3A = 30;
                        btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                        btn_64arg.caption = yw_ShellResCaption(_gfxMode);
                        btn_64arg.caption2.clear();
                        btn_64arg.pressedCode = 0;
                        btn_64arg.tileset_up = 18;
                        btn_64arg.downCode = 1100;
                        btn_64arg.button_id = 1156;
                        btn_64arg.xpos = buttonsSpace + v294 * 0.4;
                        btn_64arg.upCode = 1101;
                        btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                        btn_64arg.width = v294 * 0.6;
                        btn_64arg.txt_r = _iniColors[68].r;
                        btn_64arg.txt_g = _iniColors[68].g;
                        btn_64arg.txt_b = _iniColors[68].b;

                        if ( _GameShell->video_button->Add(&btn_64arg) )
                        {
                            btn_64arg.tileset_down = 16;
                            btn_64arg.tileset_up = 16;
                            btn_64arg.field_3A = 16;
                            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                            btn_64arg.xpos = 0;
                            btn_64arg.ypos = 2 * (3 * (vertMenuSpace + _fontH));
                            btn_64arg.width = v294 * 0.4;
                            // in VR the Direct3D Device row (only OpenGL exists there) is the VR MODE row
                            btn_64arg.caption = VRSettingsText(OptionsIntro(Locale::ADV_OPT_DEVICE, Locale::Text::Dialogs(Locale::DLG_S_SEL3D)), "VR Mode:");
                            btn_64arg.caption2.clear();
                            btn_64arg.downCode = 0;
                            btn_64arg.upCode = 0;
                            btn_64arg.pressedCode = 0;
                            btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_TEXT;
                            btn_64arg.button_id = OptionsLayout::ID_CAP_DEVICE;
                            btn_64arg.txt_r = _iniColors[60].r;
                            btn_64arg.txt_g = _iniColors[60].g;
                            btn_64arg.txt_b = _iniColors[60].b;

                            if ( _GameShell->video_button->Add(&btn_64arg) )
                            {
                                btn_64arg.width = v294 * 0.6;
                                btn_64arg.tileset_down = 19;
                                btn_64arg.field_3A = 30;
                                btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                btn_64arg.downCode = 1134;
                                btn_64arg.upCode = 1135;
                                btn_64arg.tileset_up = 18;
                                btn_64arg.caption2.clear();
                                btn_64arg.pressedCode = 0;
                                btn_64arg.xpos = buttonsSpace + v294 * 0.4;
                                btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                btn_64arg.caption = _GameShell->win3d_name;
#ifdef UA_VR_ENABLED
                                if ( VR::Active() )
                                {
                                    btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                    btn_64arg.downCode = 0;
                                    btn_64arg.upCode = 1190;
                                    btn_64arg.caption = VRControlLabel(1195);
                                }
#endif
                                btn_64arg.button_id = 1172;
                                btn_64arg.txt_r = _iniColors[68].r;
                                btn_64arg.txt_g = _iniColors[68].g;
                                btn_64arg.txt_b = _iniColors[68].b;

                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                {
                                    int v117 = dword_5A50B2 - 6 * buttonsSpace - 2 * checkBoxWidth;

                                    btn_64arg.tileset_down = 19;
                                    btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                    btn_64arg.tileset_up = 18;
                                    btn_64arg.field_3A = 30;
                                    btn_64arg.xpos = 0;
                                    btn_64arg.caption = "g";
                                    btn_64arg.caption2 = "g";
                                    btn_64arg.downCode = 1102;
                                    btn_64arg.width = checkBoxWidth;
                                    btn_64arg.upCode = 1103;
                                    btn_64arg.ypos = 7 * (vertMenuSpace + _fontH);
                                    btn_64arg.pressedCode = 0;
                                    btn_64arg.flags = 0;
                                    btn_64arg.button_id = 1157;

                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                    {
                                        int v120 = v117 / 2;

                                        btn_64arg.tileset_down = 16;
                                        btn_64arg.tileset_up = 16;
                                        btn_64arg.field_3A = 16;
                                        btn_64arg.xpos = checkBoxWidth + buttonsSpace;
                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                        btn_64arg.width = v120;
                                        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_FARVIEW);
                                        btn_64arg.caption2.clear();
                                        btn_64arg.downCode = 0;
                                        btn_64arg.upCode = 0;
                                        btn_64arg.pressedCode = 0;
                                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                        btn_64arg.button_id = OptionsLayout::ID_CAP_FARVIEW;
                                        btn_64arg.txt_r = _iniColors[60].r;
                                        btn_64arg.txt_g = _iniColors[60].g;
                                        btn_64arg.txt_b = _iniColors[60].b;

                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                        {
                                            btn_64arg.tileset_down = 19;
                                            btn_64arg.tileset_up = 18;
                                            btn_64arg.width = checkBoxWidth;
                                            btn_64arg.caption = "g";
                                            btn_64arg.caption2 = "g";
                                            btn_64arg.field_3A = 30;
                                            btn_64arg.upCode = 1107;
                                            btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                            btn_64arg.downCode = 1106;
                                            btn_64arg.xpos = 3 * buttonsSpace + checkBoxWidth + v120;
                                            btn_64arg.pressedCode = 0;
                                            btn_64arg.flags = 0;
                                            btn_64arg.button_id = 1160;

                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                            {
                                                btn_64arg.tileset_down = 16;
                                                btn_64arg.tileset_up = 16;
                                                btn_64arg.field_3A = 16;
                                                btn_64arg.width = v120;
                                                btn_64arg.xpos = 4 * buttonsSpace + v120 + 2 * checkBoxWidth;
                                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                btn_64arg.caption = VRSettingsText(OptionsIntro(Locale::ADV_OPT_SKY, Locale::Text::Dialogs(Locale::DLG_S_SKY)), Locale::Text::Dialogs(Locale::DLG_S_SKY).c_str());
                                                btn_64arg.caption2.clear();
                                                btn_64arg.downCode = 0;
                                                btn_64arg.upCode = 0;
                                                btn_64arg.pressedCode = 0;
                                                btn_64arg.button_id = OptionsLayout::ID_CAP_SKY;
                                                btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                {
                                                    btn_64arg.tileset_down = 19;
                                                    btn_64arg.tileset_up = 18;
                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                    btn_64arg.xpos = 0;
                                                    btn_64arg.field_3A = 30;
                                                    btn_64arg.width = checkBoxWidth;
                                                    btn_64arg.caption = "g";
                                                    btn_64arg.caption2 = "g";
                                                    btn_64arg.pressedCode = 0;
                                                    btn_64arg.ypos = 8 * (_fontH + vertMenuSpace);
                                                    btn_64arg.downCode = 1132;
                                                    btn_64arg.upCode = 1133;
                                                    btn_64arg.button_id = 1165;
                                                    btn_64arg.flags = 0;

                                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                                    {
                                                        btn_64arg.tileset_down = 16;
                                                        btn_64arg.tileset_up = 16;
                                                        btn_64arg.field_3A = 16;
                                                        btn_64arg.width = v120;
                                                        btn_64arg.xpos = checkBoxWidth + buttonsSpace;
                                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_SWMOUSE);
                                                        btn_64arg.caption2.clear();
                                                        btn_64arg.downCode = 0;
                                                        btn_64arg.upCode = 0;
                                                        btn_64arg.pressedCode = 0;
                                                        btn_64arg.button_id = OptionsLayout::ID_CAP_SWMOUSE;
                                                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                                        {
                                                            btn_64arg.width = checkBoxWidth;
                                                            btn_64arg.tileset_down = 19;
                                                            btn_64arg.tileset_up = 18;
                                                            btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                            btn_64arg.field_3A = 30;
                                                            btn_64arg.downCode = 1130;
                                                            btn_64arg.pressedCode = 0;
                                                            btn_64arg.flags = 0;
                                                            btn_64arg.caption = "g";
                                                            btn_64arg.caption2 = "g";
                                                            btn_64arg.upCode = 1131;
                                                            btn_64arg.button_id = 1166;
                                                            btn_64arg.xpos = 3 * buttonsSpace + checkBoxWidth + v120;

                                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                                            {
                                                                btn_64arg.tileset_down = 16;
                                                                btn_64arg.tileset_up = 16;
                                                                btn_64arg.field_3A = 16;
                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                btn_64arg.xpos = 4 * buttonsSpace + v120 + 2 * checkBoxWidth;
                                                                btn_64arg.width = v120;
                                                                btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_WINDOWEDMODE);
                                                                btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                btn_64arg.caption2.clear();
                                                                btn_64arg.downCode = 0;
                                                                btn_64arg.upCode = 0;
                                                                btn_64arg.pressedCode = 0;
                                                                btn_64arg.button_id = OptionsLayout::ID_CAP_WINDOWED;

                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                {
                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                    btn_64arg.xpos = checkBoxWidth + buttonsSpace;
                                                                    btn_64arg.ypos = 9 * (vertMenuSpace + _fontH);
                                                                    btn_64arg.width = v120;
                                                                    btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_USE16BIT);
                                                                    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                    btn_64arg.caption2.clear();
                                                                    btn_64arg.downCode = 0;
                                                                    btn_64arg.upCode = 0;
                                                                    btn_64arg.pressedCode = 0;
                                                                    btn_64arg.button_id = OptionsLayout::ID_CAP_16BIT;

                                                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                    {
                                                                        btn_64arg.width = checkBoxWidth;
                                                                        btn_64arg.tileset_down = 19;
                                                                        btn_64arg.tileset_up = 18;
                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                        btn_64arg.pressedCode = 0;
                                                                        btn_64arg.flags = 0;
                                                                        btn_64arg.field_3A = 30;
                                                                        btn_64arg.xpos = 0;
                                                                        btn_64arg.button_id = 1150;
                                                                        btn_64arg.caption = "g";
                                                                        btn_64arg.caption2 = "g";
                                                                        btn_64arg.downCode = 1113;
                                                                        btn_64arg.upCode = 1114;

                                                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                        {
                                                                            btn_64arg.tileset_down = 16;
                                                                            btn_64arg.tileset_up = 16;
                                                                            btn_64arg.field_3A = 16;
                                                                            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                            btn_64arg.xpos = v120 + 2 * checkBoxWidth + 4 * buttonsSpace;
                                                                            btn_64arg.width = v120;
                                                                            btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_ENCDAUD);
                                                                            btn_64arg.caption2.clear();
                                                                            btn_64arg.downCode = 0;
                                                                            btn_64arg.upCode = 0;
                                                                            btn_64arg.pressedCode = 0;
                                                                            btn_64arg.button_id = OptionsLayout::ID_CAP_MUSIC;
                                                                            btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                            {
                                                                                btn_64arg.width = checkBoxWidth;
                                                                                btn_64arg.tileset_down = 19;
                                                                                btn_64arg.tileset_up = 18;
                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                                btn_64arg.field_3A = 30;
                                                                                btn_64arg.downCode = 1128;
                                                                                btn_64arg.pressedCode = 0;
                                                                                btn_64arg.flags = 0;
                                                                                btn_64arg.caption = "g";
                                                                                btn_64arg.caption2 = "g";
                                                                                btn_64arg.upCode = 1129;
                                                                                btn_64arg.button_id = 1164;
                                                                                btn_64arg.xpos = 3 * buttonsSpace + checkBoxWidth + v120;

                                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                {
                                                                                    btn_64arg.tileset_down = 19;
                                                                                    btn_64arg.field_3A = 30;
                                                                                    btn_64arg.tileset_up = 18;
                                                                                    btn_64arg.xpos = 0;
                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                                    btn_64arg.width = checkBoxWidth;
                                                                                    btn_64arg.caption = "g";
                                                                                    btn_64arg.caption2 = "g";
                                                                                    btn_64arg.ypos = 10 * (vertMenuSpace + _fontH);
                                                                                    btn_64arg.downCode = 1126;
                                                                                    btn_64arg.pressedCode = 0;
                                                                                    btn_64arg.button_id = 1163;
                                                                                    btn_64arg.upCode = 1127;
                                                                                    btn_64arg.flags = 0;

                                                                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                    {
                                                                                        btn_64arg.tileset_down = 16;
                                                                                        btn_64arg.tileset_up = 16;
                                                                                        btn_64arg.field_3A = 16;
                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                        btn_64arg.xpos = checkBoxWidth + buttonsSpace;
                                                                                        btn_64arg.width = v120 - checkBoxWidth;
                                                                                        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_ENMYINDIC);
                                                                                        btn_64arg.caption2.clear();
                                                                                        btn_64arg.downCode = 0;
                                                                                        btn_64arg.upCode = 0;
                                                                                        btn_64arg.pressedCode = 0;
                                                                                        btn_64arg.button_id = OptionsLayout::ID_CAP_ENEMYIND;
                                                                                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                                                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                        {
                                                                                            btn_64arg.tileset_down = 16;
                                                                                            btn_64arg.tileset_up = 16;
                                                                                            btn_64arg.field_3A = 16;
                                                                                            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                            btn_64arg.xpos = v120 + 2 * checkBoxWidth + 4 * buttonsSpace;
                                                                                            btn_64arg.width = v120;
                                                                                            btn_64arg.caption = VRSettingsText(OptionsIntro(Locale::ADV_OPT_STEREO, Locale::Text::Dialogs(Locale::DLG_S_INVERT)), Locale::Text::Dialogs(Locale::DLG_S_INVERT).c_str());
                                                                                            btn_64arg.caption2.clear();
                                                                                            btn_64arg.downCode = 0;
                                                                                            btn_64arg.upCode = 0;
                                                                                            btn_64arg.pressedCode = 0;
                                                                                            btn_64arg.button_id = OptionsLayout::ID_CAP_STEREO;
                                                                                            btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                                                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                            {
                                                                                                btn_64arg.width = checkBoxWidth;
                                                                                                btn_64arg.tileset_down = 19;
                                                                                                btn_64arg.tileset_up = 18;
                                                                                                btn_64arg.pressedCode = 0;
                                                                                                btn_64arg.flags = 0;
                                                                                                btn_64arg.caption = "g";
                                                                                                btn_64arg.caption2 = "g";
                                                                                                btn_64arg.field_3A = 30;
                                                                                                btn_64arg.button_id = 1151;
                                                                                                btn_64arg.xpos = 3 * buttonsSpace + checkBoxWidth + v120;
                                                                                                btn_64arg.downCode = 1112;
                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                                                btn_64arg.upCode = 1111;

                                                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                {
                                                                                                    btn_64arg.tileset_down = 16;
                                                                                                    btn_64arg.tileset_up = 16;
                                                                                                    btn_64arg.field_3A = 16;
                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                    btn_64arg.xpos = 0;
                                                                                                    btn_64arg.ypos = 11 * (_fontH + vertMenuSpace);
                                                                                                    btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.3;
                                                                                                    btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_DESTRFX);
                                                                                                    btn_64arg.caption2.clear();
                                                                                                    btn_64arg.downCode = 0;
                                                                                                    btn_64arg.upCode = 0;
                                                                                                    btn_64arg.pressedCode = 0;
                                                                                                    btn_64arg.button_id = OptionsLayout::ID_CAP_FX;
                                                                                                    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                                                                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                    {
                                                                                                        NC_STACK_button::Slider v225;

                                                                                                        v225.value = 8;
                                                                                                        v225.max = 16;
                                                                                                        v225.min = 0;

                                                                                                        btn_64arg.caption2.clear();
                                                                                                        btn_64arg.tileset_down = 18;
                                                                                                        btn_64arg.tileset_up = 18;
                                                                                                        btn_64arg.field_3A = 30;
                                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_SLIDER;
                                                                                                        btn_64arg.pressedCode = 1110;
                                                                                                        btn_64arg.button_id = 1159;
                                                                                                        btn_64arg.xpos = buttonsSpace + (dword_5A50B2 - 5 * buttonsSpace) * 0.3;
                                                                                                        btn_64arg.caption = " ";
                                                                                                        btn_64arg.downCode = 1108;
                                                                                                        btn_64arg.flags = 0;
                                                                                                        btn_64arg.field_34 = &v225;
                                                                                                        btn_64arg.upCode = 1109;
                                                                                                        btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.55;

                                                                                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                        {
                                                                                                            btn_64arg.tileset_down = 16;
                                                                                                            btn_64arg.tileset_up = 16;
                                                                                                            btn_64arg.field_3A = 16;
                                                                                                            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                            btn_64arg.caption2.clear();
                                                                                                            btn_64arg.xpos = buttonsSpace + (dword_5A50B2 - 5 * buttonsSpace) * 0.85;
                                                                                                            btn_64arg.downCode = 0;
                                                                                                            btn_64arg.upCode = 0;
                                                                                                            btn_64arg.pressedCode = 0;
                                                                                                            btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.15;
                                                                                                            btn_64arg.button_id = 1158;
                                                                                                            btn_64arg.caption = " 4";
                                                                                                            btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;

                                                                                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                            {
                                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                btn_64arg.xpos = 0;
                                                                                                                btn_64arg.ypos = 12 * (vertMenuSpace + _fontH);
                                                                                                                btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.3;
                                                                                                                btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_FXVOL);
                                                                                                                btn_64arg.caption2.clear();
                                                                                                                btn_64arg.downCode = 0;
                                                                                                                btn_64arg.upCode = 0;
                                                                                                                btn_64arg.pressedCode = 0;
                                                                                                                btn_64arg.button_id = OptionsLayout::ID_CAP_VOL;
                                                                                                                btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                                                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                {
                                                                                                                    btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.55;

                                                                                                                    v225.min = 1;
                                                                                                                    v225.max = 127;
                                                                                                                    v225.value = 100;

                                                                                                                    btn_64arg.field_3A = 30;
                                                                                                                    btn_64arg.tileset_down = 18;
                                                                                                                    btn_64arg.tileset_up = 18;
                                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_SLIDER;
                                                                                                                    btn_64arg.caption2.clear();
                                                                                                                    btn_64arg.button_id = 1152;
                                                                                                                    btn_64arg.xpos = buttonsSpace + (dword_5A50B2 - 5 * buttonsSpace) * 0.3;
                                                                                                                    btn_64arg.caption = " ";
                                                                                                                    btn_64arg.downCode = 1115;
                                                                                                                    btn_64arg.upCode = 1117;
                                                                                                                    btn_64arg.field_34 = &v225;
                                                                                                                    btn_64arg.pressedCode = 1116;
                                                                                                                    btn_64arg.flags = 0;

                                                                                                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                    {
                                                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                        btn_64arg.tileset_down = 16;
                                                                                                                        btn_64arg.tileset_up = 16;
                                                                                                                        btn_64arg.field_3A = 16;
                                                                                                                        btn_64arg.caption = "4";
                                                                                                                        btn_64arg.button_id = 1153;
                                                                                                                        btn_64arg.caption2.clear();
                                                                                                                        btn_64arg.xpos = (2 * buttonsSpace) + (dword_5A50B2 - 5 * buttonsSpace) * 0.85;
                                                                                                                        btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.15;
                                                                                                                        btn_64arg.downCode = 0;
                                                                                                                        btn_64arg.flags = NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                                                                                                        btn_64arg.upCode = 0;
                                                                                                                        btn_64arg.pressedCode = 0;

                                                                                                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                        {
                                                                                                                            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                            btn_64arg.xpos = 0;
                                                                                                                            btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.3;
                                                                                                                            btn_64arg.ypos = 13 * (vertMenuSpace + _fontH);
                                                                                                                            btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_S_CDVOL);
                                                                                                                            btn_64arg.caption2.clear();
                                                                                                                            btn_64arg.downCode = 0;
                                                                                                                            btn_64arg.upCode = 0;
                                                                                                                            btn_64arg.pressedCode = 0;
                                                                                                                            btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                                            btn_64arg.button_id = OptionsLayout::ID_CAP_MVOL;

                                                                                                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                            {
                                                                                                                                btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.55;
                                                                                                                                v225.min = 1;
                                                                                                                                v225.max = 127;
                                                                                                                                v225.value = 100;

                                                                                                                                btn_64arg.tileset_down = 18;
                                                                                                                                btn_64arg.tileset_up = 18;
                                                                                                                                btn_64arg.upCode = 1120;
                                                                                                                                btn_64arg.field_3A = 30;
                                                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_SLIDER;
                                                                                                                                btn_64arg.caption2.clear();
                                                                                                                                btn_64arg.downCode = 1118;
                                                                                                                                btn_64arg.xpos = buttonsSpace + (dword_5A50B2 - 5 * buttonsSpace) * 0.3;
                                                                                                                                btn_64arg.caption = " ";
                                                                                                                                btn_64arg.pressedCode = 1119;
                                                                                                                                btn_64arg.field_34 = &v225;
                                                                                                                                btn_64arg.flags = 0;
                                                                                                                                btn_64arg.button_id = 1154;

                                                                                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                {
                                                                                                                                    btn_64arg.tileset_down = 16;
                                                                                                                                    btn_64arg.tileset_up = 16;
                                                                                                                                    btn_64arg.field_3A = 16;
                                                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                                    btn_64arg.caption = "4";
                                                                                                                                    btn_64arg.caption2.clear();
                                                                                                                                    btn_64arg.downCode = 0;
                                                                                                                                    btn_64arg.upCode = 0;
                                                                                                                                    btn_64arg.pressedCode = 0;
                                                                                                                                    btn_64arg.xpos = (2 * buttonsSpace) + (dword_5A50B2 - 5 * buttonsSpace) * 0.85;
                                                                                                                                    btn_64arg.width = (dword_5A50B2 - 5 * buttonsSpace) * 0.15;
                                                                                                                                    btn_64arg.button_id = 1155;
                                                                                                                                    btn_64arg.flags = NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;

                                                                                                                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                    {
                                                                                                                                        btn_64arg.tileset_up = 18;
                                                                                                                                        btn_64arg.field_3A = 30;
                                                                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                                                                                                                        btn_64arg.xpos = 0;
                                                                                                                                        btn_64arg.ypos = okRowY; // OK / Help / Cancel last on the page
                                                                                                                                        btn_64arg.width = button1LineWidth;
                                                                                                                                        btn_64arg.tileset_down = 19;
                                                                                                                                        btn_64arg.caption = Locale::Text::Common(Locale::CMN_OK);
                                                                                                                                        btn_64arg.upCode = 1124;
                                                                                                                                        btn_64arg.caption2.clear();
                                                                                                                                        btn_64arg.downCode = 0;
                                                                                                                                        btn_64arg.pressedCode = 0;
                                                                                                                                        btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                                                                                                                        btn_64arg.button_id = 1161;
                                                                                                                                        btn_64arg.txt_r = _iniColors[68].r;
                                                                                                                                        btn_64arg.txt_g = _iniColors[68].g;
                                                                                                                                        btn_64arg.txt_b = _iniColors[68].b;

                                                                                                                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                        {
                                                                                                                                            btn_64arg.xpos = bottomThirdBtnPosX;
                                                                                                                                            btn_64arg.ypos = okRowY; // OK / Help / Cancel last on the page
                                                                                                                                            btn_64arg.width = button1LineWidth;
                                                                                                                                            btn_64arg.caption = Locale::Text::Common(Locale::CMN_HELP);
                                                                                                                                            btn_64arg.upCode = 1250;
                                                                                                                                            btn_64arg.caption2.clear();
                                                                                                                                            btn_64arg.downCode = 0;
                                                                                                                                            btn_64arg.pressedCode = 0;
                                                                                                                                            btn_64arg.button_id = 1167;

                                                                                                                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                            {
                                                                                                                                                btn_64arg.xpos = bottomSecondBtnPosX;
                                                                                                                                                btn_64arg.ypos = okRowY; // OK / Help / Cancel last on the page
                                                                                                                                                btn_64arg.width = button1LineWidth;
                                                                                                                                                btn_64arg.caption = Locale::Text::Common(Locale::CMN_CANCEL);
                                                                                                                                                btn_64arg.upCode = 1125;
                                                                                                                                                btn_64arg.caption2.clear();
                                                                                                                                                btn_64arg.downCode = 0;
                                                                                                                                                btn_64arg.pressedCode = 0;
                                                                                                                                                btn_64arg.button_id = 1162;

                                                                                                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                {
                                                                                                                                                    // Port addition: "Modernised Videos" — the
                                                                                                                                                    // hd-fmv redirect toggle. Row 14 is the first
                                                                                                                                                    // free one (13 is the CD-volume slider) and sits
                                                                                                                                                    // well clear of bottomButtonsY; laid out like the
                                                                                                                                                    // enemy-indicator box, but the whole row is free
                                                                                                                                                    // so the label gets all of it.
                                                                                                                                                    btn_64arg.tileset_down = 19;
                                                                                                                                                    btn_64arg.tileset_up = 18;
                                                                                                                                                    btn_64arg.field_3A = 30;
                                                                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                                                                                                    btn_64arg.xpos = 0;
                                                                                                                                                    btn_64arg.ypos = 14 * (vertMenuSpace + _fontH);
                                                                                                                                                    btn_64arg.width = checkBoxWidth;
                                                                                                                                                    btn_64arg.caption = "g";
                                                                                                                                                    btn_64arg.caption2 = "g";
                                                                                                                                                    btn_64arg.flags = 0;
                                                                                                                                                    btn_64arg.downCode = 1136;
                                                                                                                                                    btn_64arg.upCode = 1137;
                                                                                                                                                    btn_64arg.pressedCode = 0;
                                                                                                                                                    btn_64arg.button_id = 1173;

                                                                                                                                                    const bool videosRow = OptionsVideosRow();
    if ( !videosRow || _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                    {
                                                                                                                                                        btn_64arg.tileset_down = 16;
                                                                                                                                                        btn_64arg.tileset_up = 16;
                                                                                                                                                        btn_64arg.field_3A = 16;
                                                                                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                                                        btn_64arg.xpos = checkBoxWidth + buttonsSpace;
                                                                                                                                                        btn_64arg.width = VRRowLabelWidth(v120, v120, checkBoxWidth, buttonsSpace); // flat: right half = Graphics rows; VR: narrowed for the vignette controls
                                                                                                                                                        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_MOVIEHD);
                                                                                                                                                        btn_64arg.caption2.clear();
                                                                                                                                                        btn_64arg.button_id = OptionsLayout::ID_CAP_MOVIEHD;
                                                                                                                                                        btn_64arg.downCode = 0;
                                                                                                                                                        btn_64arg.upCode = 0;
                                                                                                                                                        btn_64arg.pressedCode = 0;
                                                                                                                                                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                                                                        btn_64arg.txt_r = _iniColors[60].r;
                                                                                                                                                        btn_64arg.txt_g = _iniColors[60].g;
                                                                                                                                                        btn_64arg.txt_b = _iniColors[60].b;

                                                                                                                                                        if ( !videosRow || _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                        {
                                                                                                                                                            // Port addition: "Fullscreen Movies" —
                                                                                                                                                            // crop the 4:3 films to cover the window
                                                                                                                                                            // instead of showing bars. Row 15, directly
                                                                                                                                                            // under "Modernised Videos", same layout.
                                                                                                                                                            btn_64arg.tileset_down = 19;
                                                                                                                                                            btn_64arg.tileset_up = 18;
                                                                                                                                                            btn_64arg.field_3A = 30;
                                                                                                                                                            btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                                                                                                            btn_64arg.xpos = 0;
                                                                                                                                                            btn_64arg.ypos = (videosRow ? 15 : 14) * (vertMenuSpace + _fontH); // up a row where the videos box is not
                                                                                                                                                            btn_64arg.width = checkBoxWidth;
                                                                                                                                                            btn_64arg.caption = "g";
                                                                                                                                                            btn_64arg.caption2 = "g";
                                                                                                                                                            btn_64arg.flags = 0;
                                                                                                                                                            btn_64arg.downCode = 1138;
                                                                                                                                                            btn_64arg.upCode = 1139;
                                                                                                                                                            btn_64arg.pressedCode = 0;
                                                                                                                                                            btn_64arg.button_id = 1174;

                                                                                                                                                            if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                            {
                                                                                                                                                                btn_64arg.tileset_down = 16;
                                                                                                                                                                btn_64arg.tileset_up = 16;
                                                                                                                                                                btn_64arg.field_3A = 16;
                                                                                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                                                                btn_64arg.xpos = checkBoxWidth + buttonsSpace;
                                                                                                                                                                btn_64arg.width = VRRowLabelWidth(v120, v120, checkBoxWidth, buttonsSpace); // flat: right half = Graphics rows; VR: narrowed for the vignette controls
                                                                                                                                                                btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_MOVIEFILL);
                                                                                                                                                                btn_64arg.caption2.clear();
                                                                                                                                                                btn_64arg.button_id = OptionsLayout::ID_CAP_MOVIEFILL;
                                                                                                                                                                btn_64arg.downCode = 0;
                                                                                                                                                                btn_64arg.upCode = 0;
                                                                                                                                                                btn_64arg.pressedCode = 0;
                                                                                                                                                                btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                                                                                btn_64arg.txt_r = _iniColors[60].r;
                                                                                                                                                                btn_64arg.txt_g = _iniColors[60].g;
                                                                                                                                                                btn_64arg.txt_b = _iniColors[60].b;

                                                                                                                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                                {
                                                                                                                                                                    // Port addition: "Wall Signatures" —
                                                                                                                                                                    // put the TerraTools artists' 1995
                                                                                                                                                                    // signature back on the city walls.
                                                                                                                                                                    // Row 16, directly under "Fullscreen
                                                                                                                                                                    // Movies", same layout. Row 16 is the
                                                                                                                                                                    // last one that clears bottomButtonsY:
                                                                                                                                                                    // at 640x480 it ends exactly where the
                                                                                                                                                                    // OK/Cancel row starts, so a row 17
                                                                                                                                                                    // would need the page reflowing first.
                                                                                                                                                                    btn_64arg.tileset_down = 19;
                                                                                                                                                                    btn_64arg.tileset_up = 18;
                                                                                                                                                                    btn_64arg.field_3A = 30;
                                                                                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                                                                                                                    btn_64arg.xpos = 0;
                                                                                                                                                                    btn_64arg.ypos = (videosRow ? 16 : 15) * (vertMenuSpace + _fontH);
                                                                                                                                                                    btn_64arg.width = checkBoxWidth;
                                                                                                                                                                    btn_64arg.caption = "g";
                                                                                                                                                                    btn_64arg.caption2 = "g";
                                                                                                                                                                    btn_64arg.flags = 0;
                                                                                                                                                                    btn_64arg.downCode = 1140;
                                                                                                                                                                    btn_64arg.upCode = 1141;
                                                                                                                                                                    btn_64arg.pressedCode = 0;
                                                                                                                                                                    btn_64arg.button_id = 1175;

                                                                                                                                                                    if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                                    {
                                                                                                                                                                        btn_64arg.tileset_down = 16;
                                                                                                                                                                        btn_64arg.tileset_up = 16;
                                                                                                                                                                        btn_64arg.field_3A = 16;
                                                                                                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                                                                        btn_64arg.xpos = checkBoxWidth + buttonsSpace;
                                                                                                                                                                        btn_64arg.width = VRRowLabelWidth(v120, v120, checkBoxWidth, buttonsSpace); // flat: right half = Graphics rows; VR: narrowed for the vignette controls
                                                                                                                                                                        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_WALLSIG);
                                                                                                                                                                        btn_64arg.caption2.clear();
                                                                                                                                                                        btn_64arg.button_id = OptionsLayout::ID_CAP_WALLSIG;
                                                                                                                                                                        btn_64arg.downCode = 0;
                                                                                                                                                                        btn_64arg.upCode = 0;
                                                                                                                                                                        btn_64arg.pressedCode = 0;
                                                                                                                                                                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                                                                                        btn_64arg.txt_r = _iniColors[60].r;
                                                                                                                                                                        btn_64arg.txt_g = _iniColors[60].g;
                                                                                                                                                                        btn_64arg.txt_b = _iniColors[60].b;

                                                                                                                                                                        if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                                        {
#ifdef UA_VR_ENABLED
                                                                                                                                                                            // Port addition (VR only): comfort vignette ("tunnel vision"). The
                                                                                                                                                                            // page has no free row, so it takes the right half of rows 15-16
                                                                                                                                                                            // (their labels are narrowed by VRRowLabelWidth): row 15 a preset
                                                                                                                                                                            // button cycling Off/Low/High (shows the value, "Custom" after the
                                                                                                                                                                            // slider moved), row 16 a 0-100 % slider. Applied live; saved in
                                                                                                                                                                            // the profile (";#!vr_vignette").
                                                                                                                                                                            if ( VR::Active() )
                                                                                                                                                                            {
                                                                                                                                                                                const int vrX = v120 + 2 * checkBoxWidth + 4 * buttonsSpace;
                                                                                                                                                                                const int vrW = dword_5A50B2 - vrX;
                                                                                                                                                                                const int pct = VR::ComfortVignettePercent();
                                                                                                                                                                                btn_64arg.tileset_down = 19;
                                                                                                                                                                                btn_64arg.tileset_up = 18;
                                                                                                                                                                                btn_64arg.field_3A = 30;
                                                                                                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                                                                                                                                                                btn_64arg.xpos = vrX;
                                                                                                                                                                                btn_64arg.ypos = 15 * (vertMenuSpace + _fontH);
                                                                                                                                                                                btn_64arg.width = vrW;
                                                                                                                                                                                btn_64arg.caption = fmt::sprintf("TUNNEL VISION: %s %d%%", VR::ComfortVignettePreset(pct), pct);
                                                                                                                                                                                btn_64arg.caption2.clear();
                                                                                                                                                                                btn_64arg.downCode = 0;
                                                                                                                                                                                btn_64arg.upCode = 1142;
                                                                                                                                                                                btn_64arg.pressedCode = 0;
                                                                                                                                                                                btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                                                                                                                                                                btn_64arg.button_id = 1176;
                                                                                                                                                                                btn_64arg.txt_r = _iniColors[68].r;
                                                                                                                                                                                btn_64arg.txt_g = _iniColors[68].g;
                                                                                                                                                                                btn_64arg.txt_b = _iniColors[68].b;
                                                                                                                                                                                if ( _GameShell->video_button->Add(&btn_64arg) )
                                                                                                                                                                                {
                                                                                                                                                                                    NC_STACK_button::Slider vrSl;
                                                                                                                                                                                    vrSl.min = 0;
                                                                                                                                                                                    vrSl.max = 100;
                                                                                                                                                                                    vrSl.value = pct;
                                                                                                                                                                                    btn_64arg.tileset_down = 18;
                                                                                                                                                                                    btn_64arg.tileset_up = 18;
                                                                                                                                                                                    btn_64arg.field_3A = 30;
                                                                                                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_SLIDER;
                                                                                                                                                                                    btn_64arg.ypos = 16 * (vertMenuSpace + _fontH);
                                                                                                                                                                                    btn_64arg.caption = " ";
                                                                                                                                                                                    btn_64arg.caption2.clear();
                                                                                                                                                                                    btn_64arg.downCode = 1143;
                                                                                                                                                                                    btn_64arg.upCode = 1144;
                                                                                                                                                                                    btn_64arg.pressedCode = 1145;
                                                                                                                                                                                    btn_64arg.flags = 0;
                                                                                                                                                                                    btn_64arg.field_34 = &vrSl;
                                                                                                                                                                                    btn_64arg.button_id = 1177;
                                                                                                                                                                                    _GameShell->video_button->Add(&btn_64arg);
                                                                                                                                                                                    // cockpit: shells + dash screens on/off (right half of row 14).
                                                                                                                                                                                    btn_64arg.tileset_down = 19;
                                                                                                                                                                                    btn_64arg.tileset_up = 18;
                                                                                                                                                                                    btn_64arg.field_3A = 30;
                                                                                                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                                                                                                                                                                    btn_64arg.xpos = vrX;
                                                                                                                                                                                    btn_64arg.ypos = 14 * (vertMenuSpace + _fontH);
                                                                                                                                                                                    btn_64arg.width = vrW;
                                                                                                                                                                                    btn_64arg.caption = VR::CockpitShellsOn() ? "COCKPIT: ON" : "COCKPIT: OFF (PANEL)";
                                                                                                                                                                                    btn_64arg.caption2.clear();
                                                                                                                                                                                    btn_64arg.downCode = 0;
                                                                                                                                                                                    btn_64arg.upCode = 1146;
                                                                                                                                                                                    btn_64arg.pressedCode = 0;
                                                                                                                                                                                    btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                                                                                                                                                                    btn_64arg.field_34 = NULL;
                                                                                                                                                                                    btn_64arg.button_id = 1178;
                                                                                                                                                                                    btn_64arg.txt_r = _iniColors[68].r;
                                                                                                                                                                                    btn_64arg.txt_g = _iniColors[68].g;
                                                                                                                                                                                    btn_64arg.txt_b = _iniColors[68].b;
                                                                                                                                                                                    _GameShell->video_button->Add(&btn_64arg);
                                                                                    // VR controls: rows 2-4, two cycling
                                                                                    // buttons per row, under the "VR CONTROLS" header that replaces the
                                                                                    // page's free text in VR. Applied live, saved in the profile
                                                                                    // (";#!vr_grips", ";#!vr_crosshair", ";#!vr_board", ";#!vr_snapturn").
                                                                                    const int halfW = (dword_5A50B2 - buttonsSpace) / 2;
                                                                                    // RESTORE VR DEFAULTS takes row 1 left (the "VR CONTROLS" header text).
                                                                                    const struct { int id, code, row, col; std::string cap; } vrRows[8] = {
                                                                                        {1188, 1189, 1, 0, VRControlLabel(1188)},
                                                                                        {1179, 1180, 2, 0, VRControlLabel(1179)},
                                                                                        {1180, 1181, 2, 1, VRControlLabel(1180)},
                                                                                        {1181, 1182, 3, 0, VRControlLabel(1181)},
                                                                                        {1182, 1183, 3, 1, VRControlLabel(1182)},
                                                                                        {1183, 1184, 4, 0, VRControlLabel(1183)},
                                                                                        {1184, 1185, 4, 1, VRControlLabel(1184)},
                                                                                        {1185, 1186, 1, 1, VRControlLabel(1185)}, // menu: right of the "VR CONTROLS" header
                                                                                    };
                                                                                    for (const auto &vr : vrRows)
                                                                                    {
                                                                                        btn_64arg.tileset_down = 19;
                                                                                        btn_64arg.tileset_up = 18;
                                                                                        btn_64arg.field_3A = 30;
                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                                                                        btn_64arg.xpos = vr.col ? halfW + buttonsSpace : 0;
                                                                                        btn_64arg.ypos = vr.row * (vertMenuSpace + _fontH);
                                                                                        btn_64arg.width = halfW;
                                                                                        btn_64arg.caption = vr.cap;
                                                                                        btn_64arg.caption2.clear();
                                                                                        btn_64arg.downCode = 0;
                                                                                        btn_64arg.upCode = vr.code;
                                                                                        btn_64arg.pressedCode = 0;
                                                                                        btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                                                                        btn_64arg.field_34 = NULL;
                                                                                        btn_64arg.button_id = vr.id;
                                                                                        btn_64arg.txt_r = _iniColors[68].r;
                                                                                        btn_64arg.txt_g = _iniColors[68].g;
                                                                                        btn_64arg.txt_b = _iniColors[68].b;
                                                                                        _GameShell->video_button->Add(&btn_64arg);
                                                                                    }
                                                                                                                                                                                }
                                                                                                                                                                                v70 = 1;
                                                                                                                                                                            }
                                                                                                                                                                            else // flat (VR not active) = the Graphics rows
#endif
                                                                                                                                                                            // Port addition (graphics settings): Graphics rows in
                                                                                                                                                                            // the free right half of rows 14-16 (same layout as the
                                                                                                                                                                            // right-hand checkbox column above). Row 14: preset
                                                                                                                                                                            // (click = next preset); row 15: feature + its level
                                                                                                                                                                            // (click feature = next feature, click level = next
                                                                                                                                                                            // level for it); row 16: one click back to Original.
                                                                                                                                                                            // Applied with OK like every other option.
                                                                                                                                                                            {
                                                                                                                                                                                const int gx = 3 * buttonsSpace + checkBoxWidth + v120;
                                                                                                                                                                                const int gw = v120 + checkBoxWidth + buttonsSpace;
                                                                                                                                                                                btn_64arg.tileset_down = 19;
                                                                                                                                                                                btn_64arg.tileset_up = 18;
                                                                                                                                                                                btn_64arg.field_3A = 30;
                                                                                                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                                                                                                                                                                btn_64arg.caption2.clear();
                                                                                                                                                                                btn_64arg.downCode = 0;
                                                                                                                                                                                btn_64arg.pressedCode = 0;
                                                                                                                                                                                btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                                                                                                                                                                btn_64arg.txt_r = _iniColors[68].r;
                                                                                                                                                                                btn_64arg.txt_g = _iniColors[68].g;
                                                                                                                                                                                btn_64arg.txt_b = _iniColors[68].b;

                                                                                                                                                                                btn_64arg.xpos = gx;
                                                                                                                                                                                btn_64arg.ypos = 14 * (vertMenuSpace + _fontH);
                                                                                                                                                                                // Row 14: LOOK (1998 / REFORGED) | QUALITY (LOW..ULTRA), the two choices most players need (src/gfx_look.h);
                                                                                                                                                                                // rows 15-16: ADVANCED opens the per-feature rows (GfxMenuRefresh lays them out).
                                                                                                                                                                                _GameShell->gfxRowX = gx;
                                                                                                                                                                                _GameShell->gfxRowW = gw;
                                                                                                                                                                                btn_64arg.width = gw * 45 / 100 - buttonsSpace;   // Look 45 % | Quality 55 % (its value is the longer one)
                                                                                                                                                                                btn_64arg.caption = "LOOK: REFORGED";
                                                                                                                                                                                btn_64arg.upCode = 1142;
                                                                                                                                                                                btn_64arg.button_id = 1176;
                                                                                                                                                                                bool gfxOk = _GameShell->video_button->Add(&btn_64arg) != 0;

                                                                                                                                                                                btn_64arg.xpos = gx + gw * 45 / 100;
                                                                                                                                                                                btn_64arg.width = gw - gw * 45 / 100;
                                                                                                                                                                                btn_64arg.caption = "QUALITY: HIGH";
                                                                                                                                                                                btn_64arg.upCode = 1245;
                                                                                                                                                                                btn_64arg.button_id = 1245;
                                                                                                                                                                                gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
                                                                                                                                                                                btn_64arg.xpos = gx;

                                                                                                                                                                                btn_64arg.ypos = 15 * (vertMenuSpace + _fontH);
                                                                                                                                                                                btn_64arg.width = gw * 0.62 - buttonsSpace;
                                                                                                                                                                                btn_64arg.caption = "REMASTERED UNITS";
                                                                                                                                                                                btn_64arg.upCode = 1143;
                                                                                                                                                                                btn_64arg.button_id = 1177;
                                                                                                                                                                                gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

                                                                                                                                                                                btn_64arg.xpos = gx + gw * 0.62;
                                                                                                                                                                                btn_64arg.width = gw - gw * 0.62;
                                                                                                                                                                                btn_64arg.caption = "ON";
                                                                                                                                                                                btn_64arg.upCode = 1144;
                                                                                                                                                                                btn_64arg.button_id = 1178;
                                                                                                                                                                                gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

                                                                                                                                                                                // Row 16 (ADVANCED open): BACK (left) | Skies: Original / New (right; SKY
                                                                                                                                                                                // the player's own sky choice, kept across presets).
                                                                                                                                                                                btn_64arg.xpos = gx;
                                                                                                                                                                                btn_64arg.ypos = 16 * (vertMenuSpace + _fontH);
                                                                                                                                                                                btn_64arg.width = gw * 0.45 - buttonsSpace;
                                                                                                                                                                                btn_64arg.caption = "BACK";
                                                                                                                                                                                btn_64arg.upCode = 1145;
                                                                                                                                                                                btn_64arg.button_id = 1179;
                                                                                                                                                                                gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

                                                                                                                                                                                btn_64arg.xpos = gx + gw * 0.45;
                                                                                                                                                                                btn_64arg.width = gw - gw * 0.45;
                                                                                                                                                                                btn_64arg.caption = "SKIES: NEW";
                                                                                                                                                                                btn_64arg.upCode = 1146;
                                                                                                                                                                                btn_64arg.button_id = 1180;
                                                                                                                                                                                gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

                                                                                                                                                                                // Port addition (anonymous usage stats, opt-in): the page's empty
    // row 4. Left: the switch, applied at once (not on OK/Cancel): off stops
    // sending and deletes the install number. VR: the pause panel's
    // Settings > CONTROLS, PRIVACY page has the same switch. Right: REPORT A
    // BUG opens the site's feedback form in the browser (VR: the pause menu).
    btn_64arg.xpos = 0;
    btn_64arg.ypos = 4 * (vertMenuSpace + _fontH);
    btn_64arg.width = (gx + gw) * 0.64 - buttonsSpace;
    btn_64arg.caption = yw_UsageStatsCaption();
    btn_64arg.upCode = 1240;
    btn_64arg.button_id = 1240;
    gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

    btn_64arg.xpos = (gx + gw) * 0.64;
    btn_64arg.width = (gx + gw) - (gx + gw) * 0.64;
    btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_REPORT_BUG);
    btn_64arg.upCode = 1241;
    btn_64arg.button_id = 1241;
    gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

    // Port addition (screen fit, src/display_layout.h): ASPECT and INTERFACE,
    // in the row above OK / Cancel / Help, which sit last on the page.
    // Click = next value; applied with OK (menus at once, a mission at its next start).
    // HIGH-DPI (macOS / Linux: the window's drawable on a Retina / scaled display; read
    // before the window opens, so it applies at the next start) is a third button there.
    {
        const int cols = UA_HIGHDPI_ROW ? 3 : 2;
        const int fw = gx + gw;
        const int cw = fw / cols;
        btn_64arg.ypos = bottomButtonsY; // above OK / Cancel (settings before the commit buttons)

        btn_64arg.xpos = 0;
        btn_64arg.width = cw - buttonsSpace;
        btn_64arg.caption = "ASPECT: STRETCH";
        btn_64arg.upCode = 1147;
        btn_64arg.button_id = 1242;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

        btn_64arg.xpos = cw;
        btn_64arg.width = (cols == 2 ? fw - cw : cw - buttonsSpace);
        btn_64arg.caption = "INTERFACE: AUTO";
        btn_64arg.upCode = 1148;
        btn_64arg.button_id = 1243;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

        if ( cols == 3 )
        {
            btn_64arg.xpos = 2 * cw;
            btn_64arg.width = fw - 2 * cw;
            btn_64arg.caption = "HIGH-DPI: OFF";
            btn_64arg.upCode = 1149;
            btn_64arg.button_id = 1244;
            gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        }
    }

    // The reorganised page (src/options_layout.h): the group headings, the Display and compatibility
    // page's title, its button to the ADVANCED page and its Back. Placed and shown by page after the
    // page is built (the placement block below, UserData::OptionsApplyPage). Desktop only: the Quest /
    // phone page keeps its 22868e5 controls.
#ifndef __ANDROID__
    {
        btn_64arg.xpos = 0;
        btn_64arg.ypos = 0;
        btn_64arg.width = menuWidth;
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_GFX_BASIC);
        btn_64arg.upCode = OptionsLayout::CODE_BACK;
        btn_64arg.button_id = OptionsLayout::ID_BACK;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_ADV_TITLE);
        btn_64arg.upCode = OptionsLayout::CODE_TOGFX;
        btn_64arg.button_id = OptionsLayout::ID_TOGFX;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

        // the Sound and Game pages (src/options_layout.h): SOUND | GAME on the Options page, a Back on each page;
        // not on the VR page (it keeps every row on its one page)
#ifdef UA_VR_ENABLED
        if ( !VR::Active() )
#endif
        {
            const struct { int id; Locale::ADV text; } pageBtns[] = {
                {OptionsLayout::ID_TOSOUND, Locale::ADV_OPT_SOUND},
                {OptionsLayout::ID_TOGAME, Locale::ADV_OPT_GAME},
                {OptionsLayout::ID_SOUNDBACK, Locale::ADV_GFX_BASIC},
                {OptionsLayout::ID_GAMEBACK, Locale::ADV_GFX_BASIC},
            };
            for (const auto &pb : pageBtns)
            {
                btn_64arg.caption = Locale::Text::Advanced(pb.text);
                btn_64arg.upCode = pb.id;   // click code = id
                btn_64arg.button_id = pb.id;
                gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
            }
        }

        // the rows that build their own controls (src/options_pages.h ROW_BUILT): caption + slider + number, box +
        // caption, or a button, with the row's ids and codes; placed below with the others. Not on the VR page. A
        // test build's recipe row only with UA_TEST_OPTIONS_ROW=1 (its slot stays free otherwise).
#ifdef UA_VR_ENABLED
        if ( !VR::Active() )
#endif
        for (size_t ri = 0; ri < OptionsPages::kRowCount; ri++)
        {
            const OptionsPages::Row &row = OptionsPages::kRows[ri];
            if ( !(row.flags & OptionsPages::ROW_BUILT) )
                continue;
            if ( row.flags & OptionsPages::ROW_TEST )
            {
#ifdef UA_TEST_HOOKS
                const char *tr = getenv("UA_TEST_OPTIONS_ROW");
                if ( !tr || tr[0] != '1' )
                    continue;
                printf("options: test aid UA_TEST_OPTIONS_ROW: the recipe row is built (row %d)\n", row.key);
#else
                continue;
#endif
            }
            NC_STACK_button::button_64_arg ra;
            auto caption = [&](int id, const std::string &text, int flags) {
                ra = NC_STACK_button::button_64_arg();
                ra.button_type = NC_STACK_button::TYPE_CAPTION;
                ra.tileset_down = 16;
                ra.tileset_up = 16;
                ra.field_3A = 16;
                ra.width = menuWidth / 3;
                ra.caption = text.empty() ? std::string(" ") : text;
                ra.flags = flags;
                ra.button_id = id;
                ra.txt_r = _iniColors[60].r;
                ra.txt_g = _iniColors[60].g;
                ra.txt_b = _iniColors[60].b;
                gfxOk = gfxOk && _GameShell->video_button->Add(&ra);
            };
            const std::string cap = OptionsRowText(row.caption);
            if ( row.kind == OptionsPages::KIND_SLIDER )
            {
                caption(row.label, cap, NC_STACK_button::FLAG_TEXT);
                NC_STACK_button::Slider sl;
                sl.min = row.min;
                sl.max = row.max;
                sl.value = row.min;
                ra = NC_STACK_button::button_64_arg();
                ra.button_type = NC_STACK_button::TYPE_SLIDER;
                ra.tileset_down = 18;
                ra.tileset_up = 18;
                ra.field_3A = 30;
                ra.width = menuWidth / 2;
                ra.caption = " ";
                ra.downCode = row.onCode;
                ra.upCode = row.offCode;
                ra.pressedCode = row.moveCode;
                ra.field_34 = &sl;
                ra.button_id = row.control;
                gfxOk = gfxOk && _GameShell->video_button->Add(&ra);
                if ( row.value )
                    caption(row.value, "0", NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT);
            }
            else if ( row.kind == OptionsPages::KIND_TOGGLE )
            {
                ra = NC_STACK_button::button_64_arg();
                ra.button_type = NC_STACK_button::TYPE_CHECKBX;
                ra.tileset_down = 19;
                ra.tileset_up = 18;
                ra.field_3A = 30;
                ra.width = checkBoxWidth;
                ra.caption = "g";
                ra.caption2 = "g";
                ra.downCode = row.onCode;
                ra.upCode = row.offCode;
                ra.button_id = row.control;
                gfxOk = gfxOk && _GameShell->video_button->Add(&ra);
                caption(row.label, cap, NC_STACK_button::FLAG_TEXT);
            }
            else
            {
                ra = NC_STACK_button::button_64_arg();
                ra.button_type = NC_STACK_button::TYPE_BUTTON;
                ra.tileset_down = 19;
                ra.tileset_up = 18;
                ra.field_3A = 30;
                ra.width = menuWidth / 2;
                ra.caption = cap.empty() ? std::string(" ") : cap;
                ra.upCode = row.onCode;
                ra.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                ra.button_id = row.control;
                ra.txt_r = _iniColors[68].r;
                ra.txt_g = _iniColors[68].g;
                ra.txt_b = _iniColors[68].b;
                gfxOk = gfxOk && _GameShell->video_button->Add(&ra);
            }
        }

        // Reset tips (beginner tips, src/newcomer.h): right of the Game heading; not on the VR page
#ifdef UA_VR_ENABLED
        if ( !VR::Active() )
#endif
        {
            btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_TIPS_RESET);
            btn_64arg.upCode = OptionsLayout::CODE_TIPSRESET;
            btn_64arg.button_id = OptionsLayout::ID_TIPSRESET;
            gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        }

        const struct { int id; Locale::ADV text; } heads[] = {
            {OptionsLayout::ID_DISPTITLE, Locale::ADV_OPT_DISPLAY},
            {OptionsLayout::ID_SOUNDHEAD, Locale::ADV_OPT_SOUND},
            {OptionsLayout::ID_GAMEHEAD, Locale::ADV_OPT_GAME},
        };
        // TV MODE: ON / OFF (src/display_layout.h), a button on the Options page's display block (placed by
        // options_layout.h under "Display Resolution:"); not on the VR page
#ifdef UA_VR_ENABLED
        if ( !VR::Active() )
#endif
        {
            btn_64arg.caption = "TV MODE: OFF";
            btn_64arg.upCode = 1290;
            btn_64arg.button_id = OptionsLayout::ID_TVMODE;
            gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        }
#if UA_SYNC_ROW
        // SCREEN SYNC: ON / OFF (src/screen_sync.h), on the Display and compatibility page beside HIGH-DPI;
        // applied on OK, no restart. Desktop flat builds only (the VR runtime paces VR builds' frames)
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_SCREEN_SYNC) + ": " + Locale::Text::Advanced(Locale::ADV_STATE_ON);
        btn_64arg.upCode = OptionsLayout::CODE_SYNC;
        btn_64arg.button_id = OptionsLayout::ID_SYNC;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
#endif
#if UA_FPSLIMIT_ROW
        // FRAME RATE LIMIT: SCREEN / 30 / 60 / 120 / UNLIMITED (src/frame_limit.h), the whole width under HIGH-DPI |
        // SCREEN SYNC; applied on OK, no restart. Desktop flat builds only (the VR runtime paces VR builds' frames)
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_FPSLIMIT);
        btn_64arg.upCode = OptionsLayout::CODE_FPSLIMIT;
        btn_64arg.button_id = OptionsLayout::ID_FPSLIMIT;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
#endif
#if UA_BACKGROUND_ROW
        // IN BACKGROUND: KEEP RUNNING / MUTE / PAUSE AND MUTE (src/background_mode.h), the whole width under FRAME RATE
        // LIMIT; applied on OK. Desktop flat builds only (the VR runtime owns focus in VR builds)
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_BACKGROUND);
        btn_64arg.upCode = OptionsLayout::CODE_BACKGROUND;
        btn_64arg.button_id = OptionsLayout::ID_BACKGROUND;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
#endif
#if UA_MONITOR_ROW
        // MONITOR: "2: Screen B" (src/monitor_choice.h), under IN BACKGROUND, shown with two displays or more;
        // applied at the next start (Options offers the restart). Desktop flat builds only
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_MONITOR);
        btn_64arg.upCode = OptionsLayout::CODE_MONITOR;
        btn_64arg.button_id = OptionsLayout::ID_MONITOR;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
#endif
        // Show frame rate (Game group): a tick box and its caption, like Wall Signatures
        btn_64arg.tileset_down = 19;
        btn_64arg.tileset_up = 18;
        btn_64arg.field_3A = 30;
        btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
        btn_64arg.width = checkBoxWidth;
        btn_64arg.caption = "g";
        btn_64arg.caption2 = "g";
        btn_64arg.flags = 0;
        btn_64arg.downCode = OptionsLayout::CODE_SHOWFPS_ON;
        btn_64arg.upCode = OptionsLayout::CODE_SHOWFPS_OFF;
        btn_64arg.pressedCode = 0;
        btn_64arg.button_id = OptionsLayout::ID_SHOWFPS;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        btn_64arg.tileset_down = 16;
        btn_64arg.tileset_up = 16;
        btn_64arg.field_3A = 16;
        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_OPT_SHOWFPS);
        btn_64arg.caption2.clear();
        btn_64arg.downCode = 0;
        btn_64arg.upCode = 0;
        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
        btn_64arg.button_id = OptionsLayout::ID_CAP_SHOWFPS;
        btn_64arg.txt_r = _iniColors[60].r;
        btn_64arg.txt_g = _iniColors[60].g;
        btn_64arg.txt_b = _iniColors[60].b;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);

        // Beginner tips (src/newcomer.h): a tick box and its caption beside Show frame rate; not on the VR page
#ifdef UA_VR_ENABLED
        if ( !VR::Active() )
#endif
        {
            btn_64arg.tileset_down = 19;
            btn_64arg.tileset_up = 18;
            btn_64arg.field_3A = 30;
            btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
            btn_64arg.width = checkBoxWidth;
            btn_64arg.caption = "g";
            btn_64arg.caption2 = "g";
            btn_64arg.flags = 0;
            btn_64arg.downCode = OptionsLayout::CODE_TIPS_ON;
            btn_64arg.upCode = OptionsLayout::CODE_TIPS_OFF;
            btn_64arg.pressedCode = 0;
            btn_64arg.button_id = OptionsLayout::ID_TIPS;
            gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
            btn_64arg.tileset_down = 16;
            btn_64arg.tileset_up = 16;
            btn_64arg.field_3A = 16;
            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
            btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_TIPS_ROW);
            btn_64arg.caption2.clear();
            btn_64arg.downCode = 0;
            btn_64arg.upCode = 0;
            btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
            btn_64arg.button_id = OptionsLayout::ID_CAP_TIPS;
            gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        }
        // Enemy commanders (Game group; src/aituning.h): "Enemy commanders:" | its value (a click steps it), the
        // help line under it; on the Display and compatibility page the tuning file's line and Edit tuning file.
        // Captions are set when the page opens (UserData::CommanderRefresh).
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_CMDR);
        btn_64arg.button_id = OptionsLayout::ID_CAP_CMDR;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_CMDR_HELP);
        btn_64arg.button_id = OptionsLayout::ID_CMDR_HELP;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_TUNING_LINE);
        btn_64arg.button_id = OptionsLayout::ID_TUNING_LINE;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        btn_64arg.tileset_down = 19;
        btn_64arg.tileset_up = 18;
        btn_64arg.field_3A = 30;
        btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
        btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
        btn_64arg.txt_r = _iniColors[68].r;
        btn_64arg.txt_g = _iniColors[68].g;
        btn_64arg.txt_b = _iniColors[68].b;
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_VAL_1998);
        btn_64arg.upCode = OptionsLayout::ID_CMDR;
        btn_64arg.button_id = OptionsLayout::ID_CMDR;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_TUNING_EDIT);
        btn_64arg.upCode = OptionsLayout::ID_TUNING_EDIT;
        btn_64arg.button_id = OptionsLayout::ID_TUNING_EDIT;
        gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        btn_64arg.upCode = 0;

        for (const auto &h : heads)
        {
            btn_64arg.tileset_down = 16;
            btn_64arg.tileset_up = 16;
            btn_64arg.field_3A = 16;
            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
            btn_64arg.caption = Locale::Text::Advanced(h.text);
            btn_64arg.caption2.clear();
            btn_64arg.downCode = 0;
            btn_64arg.upCode = 0;
            btn_64arg.pressedCode = 0;
            btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
            btn_64arg.button_id = h.id;
            btn_64arg.txt_r = _iniColors[68].r;
            btn_64arg.txt_g = _iniColors[68].g;
            btn_64arg.txt_b = _iniColors[68].b;
            gfxOk = gfxOk && _GameShell->video_button->Add(&btn_64arg);
        }
    }
#endif

                                                                                                                                                                                if ( gfxOk )
                                                                                                                                                                                    v70 = 1;
                                                                                                                                                                            }
                                                                                                                                                                        }
                                                                                                                                                                    }
                                                                                                                                                                }
                                                                                                                                                            }
                                                                                                                                                        }
                                                                                                                                                    }
                                                                                                                                                }
                                                                                                                                            }
                                                                                                                                        }
                                                                                                                                    }
                                                                                                                                }
                                                                                                                            }
                                                                                                                        }
                                                                                                                    }
                                                                                                                }
                                                                                                            }
                                                                                                        }
                                                                                                    }
                                                                                                }
                                                                                            }
                                                                                        }
                                                                                    }
                                                                                }
                                                                            }
                                                                        }
                                                                    }
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if ( !v70 )
    {
        ypa_log_out("Unable to add video-button\n");
        return false;
    }

    NC_STACK_button::button_66arg v229;
    v229.butID = 1151;
    v229.field_4 = ((_GameShell->soundFlags & World::SF_INVERTLR) == 0) + 1;

    _GameShell->video_button->SetState(&v229);

#ifndef __ANDROID__   // the Quest / phone page keeps its 22868e5 places
#ifdef UA_VR_ENABLED
    if ( !VR::Active() )
#endif
    {
        // the flat page: every control to its place on the Options or the Display and compatibility page
        // (src/options_layout.h); the VR page keeps the places it was built with
        OptionsLayout::Metrics m;
        m.width = menuWidth;
        m.rowStep = _fontH + vertMenuSpace;
        m.rowH = _fontH;
        m.bottomY = bottomButtonsY;
        m.okY = okRowY;
        m.gap = buttonsSpace;
        m.box = checkBoxWidth;
        m.listX = buttonsSpace + v294 * 0.4;   // where the two drop-down lists were built to open
        m.listW = v294 * 0.6;
        for (const OptionsLayout::Item &it : OptionsPages::AllItems())   // kItems and the built rows' controls
        {
            if ( it.kind == OptionsLayout::K_HIDDEN || OptionsLayout::KeepsOwnPlace(it) )
                continue;
            const OptionsLayout::Rect r = OptionsLayout::Place(it, m);
            NC_STACK_button::button_arg76 xy;
            xy.butID = it.id;
            xy.xpos = r.x;
            xy.ypos = r.y;
            xy.width = r.w;
            _GameShell->video_button->setXYWidth(&xy);
            if ( it.id == OptionsLayout::ID_TVMODE )
                _GameShell->tvBtnW = r.w;
            else if ( it.id == OptionsLayout::ID_UISIZE )
                _GameShell->uiBtnW = r.w;
            else if ( it.id == OptionsLayout::ID_SYNC )
                _GameShell->syncBtnW = r.w;
        }
        const OptionsLayout::Rect res = OptionsLayout::Place(*OptionsLayout::Find(OptionsLayout::ID_RES), m);
        const OptionsLayout::Rect dev = OptionsLayout::Place(*OptionsLayout::Find(OptionsLayout::ID_DEVICE), m);
        _GameShell->video_listvw.x = posLeftPaddingX + res.x;
        _GameShell->video_listvw.y = scaledFontHeight + res.y + m.rowStep;
        _GameShell->d3d_listvw.x = posLeftPaddingX + dev.x;
        _GameShell->d3d_listvw.y = scaledFontHeight + dev.y + m.rowStep;
        // LOOK | QUALITY and ADVANCED span the page (GfxMenuRefresh sizes their captions from these)
        _GameShell->gfxRowX = 0;
        _GameShell->gfxRowW = menuWidth;
        _GameShell->optionsPage = OptionsLayout::PAGE_MAIN;
        // the one help line: in a language whose .lng has no text for it the 1998 translation of that row is the
        // middle of a three-row sentence, so the row shows the whole new line there (built-in translation, else English)
        if ( !Locale::Text::English() && !Locale::Text::Has(Locale::LBL_ADVANCED + Locale::ADV_OPT_TXT3) )
            _GameShell->video_button->SetText(OptionsLayout::ID_TXT3, Locale::Text::Advanced(Locale::ADV_OPT_TXT3));
    }
#endif

    _GameShell->video_button->HideScreen();

    // Options > Graphics > ADVANCED: its own page over the same area (the Options page hides while it is open).
    // Row 0 the title; rows 1-17 "label | value" (value = button, a click steps it; one column, so translated
    // labels have room); then the restart note | RESTART NOW (shown only while a change here needs a restart);
    // last row RESET | BACK.
    // Ids: values / codes 1401.., labels 1421.., 1450 title, 1451 note, 1452 RESTART NOW, 1453 RESET, 1454 BACK,
    // 1455 the Display and compatibility page.
#ifdef UA_VR_ENABLED
    if ( !VR::Active() )
#endif
    {
        _GameShell->gfxadv_button = Nucleus::CInit<NC_STACK_button>({
            {NC_STACK_button::BTN_ATT_X, (int32_t)posLeftPaddingX},
            {NC_STACK_button::BTN_ATT_Y, (int32_t)scaledFontHeight},
            {NC_STACK_button::BTN_ATT_W, (int32_t)(_screenSize.x - posLeftPaddingX)},
            {NC_STACK_button::BTN_ATT_H, (int32_t)(_screenSize.y - scaledFontHeight)}});
        NC_STACK_button *ab = _GameShell->gfxadv_button;
        bool ok = ab != NULL;
        const int rowH = _fontH + 1;   // 17 rows + title + the restart row above the last row
        const int half = (menuWidth - buttonsSpace) / 2;
        const int lw = menuWidth * 0.6;
        NC_STACK_button::button_64_arg a;
        auto caption = [&](int id, int x, int y, int w, bool center) {
            a = NC_STACK_button::button_64_arg();
            a.tileset_down = 16;
            a.tileset_up = 16;
            a.field_3A = 16;
            a.button_type = NC_STACK_button::TYPE_CAPTION;
            a.xpos = x;
            a.ypos = y;
            a.width = w;
            a.caption = " ";
            a.flags = NC_STACK_button::FLAG_TEXT | (center ? NC_STACK_button::FLAG_CENTER : 0);
            a.button_id = id;
            a.txt_r = _iniColors[60].r;
            a.txt_g = _iniColors[60].g;
            a.txt_b = _iniColors[60].b;
            ok = ok && ab->Add(&a);
        };
        auto button = [&](int id, int x, int y, int w) {
            a = NC_STACK_button::button_64_arg();
            a.tileset_down = 19;
            a.tileset_up = 18;
            a.field_3A = 30;
            a.button_type = NC_STACK_button::TYPE_BUTTON;
            a.xpos = x;
            a.ypos = y;
            a.width = w;
            a.caption = " ";
            a.upCode = id;
            a.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
            a.button_id = id;
            a.txt_r = _iniColors[68].r;
            a.txt_g = _iniColors[68].g;
            a.txt_b = _iniColors[68].b;
            ok = ok && ab->Add(&a);
        };
        if ( ok )
        {
            // row 0: the title | the button to the Display and compatibility page (the other page has the same
            // pair the other way round, in the same place)
#ifdef __ANDROID__
            caption(1450, 0, 0, menuWidth, false);   // the Quest / phone page: as in 22868e5 (no Display page there)
#else
            caption(1450, 0, 0, menuWidth * 60 / 100 - buttonsSpace, false);
            button(OptionsLayout::ID_ADV_TODISPLAY, menuWidth * 60 / 100, 0, menuWidth - menuWidth * 60 / 100);
#endif
            for (int i = 0; i < 18; i++)
            {
                const int row = 1 + i;
                caption(1421 + i, 0, row * rowH, lw - buttonsSpace, false);
                button(1401 + i, lw, row * rowH, menuWidth - lw);
            }
            // the restart row sits just above RESET | BACK (row 18 is the spare slot, never shown)
            const int restartY = okRowY - rowH - vertMenuSpace;
            caption(1451, 0, restartY, lw - buttonsSpace, false);
            button(1452, lw, restartY, menuWidth - lw);
            button(1453, 0, okRowY, half);
            button(1454, half + buttonsSpace, okRowY, half);
        }
        if ( !ok )
        {
            ypa_log_out("Unable to add the advanced graphics page\n");
            return false;
        }
        ab->HideScreen();
    }
    return true;
}
bool NC_STACK_ypaworld::CreateDiskControls()
{
    int menuWidth = _screenSize.x * 0.7;
    int posLeftPaddingX = (_screenSize.x - menuWidth) / 2;
    
    GuiList::tInit args;
    args = GuiList::tInit();
    args.resizeable = false;
    args.numEntries = _GameShell->profiles.size();
    args.shownEntries = 10;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 10;
    args.withIcon = false;
    args.entryHeight = _fontH;
    args.entryWidth = menuWidth;
    args.enabled = true;
    args.vborder = _fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;

    if ( !_GameShell->disk_listvw.Init(this, args) )
    {
        ypa_log_out("Unable to create disk-listview\n");
        return false;
    }

    _GameShell->disk_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)posLeftPaddingX},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)scaledFontHeight},
        {NC_STACK_button::BTN_ATT_W, (int32_t)(_screenSize.x - posLeftPaddingX)},
        {NC_STACK_button::BTN_ATT_H, (int32_t)(_screenSize.y - scaledFontHeight)}} );

    if ( !_GameShell->disk_button )
    {
        ypa_log_out("Unable to create disk-buttonobject\n");
        return false;
    }

    _GameShell->disk_listvw.x = posLeftPaddingX;
    _GameShell->disk_listvw.y = 4 * (vertMenuSpace + _fontH) + scaledFontHeight;

    _GameShell->userNameDir = _GameShell->UserName;

    _GameShell->userNameDirCursor = _GameShell->userNameDir.size();

    std::string v223 = _GameShell->userNameDir;

    if ( _GameShell->diskScreenMode )
        v223 += "h";

    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;

    v70 = 0;

    btn_64arg.tileset_down = 16;
    btn_64arg.tileset_up = 16;
    btn_64arg.field_3A = 16;
    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;

    btn_64arg.xpos = 0;
    btn_64arg.ypos = 0;
    btn_64arg.width = menuWidth;
    btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_TITLE);
    btn_64arg.caption2.clear();
    btn_64arg.button_id = 1108;
    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
    btn_64arg.txt_r = _iniColors[68].r;
    btn_64arg.txt_g = _iniColors[68].g;
    btn_64arg.txt_b = _iniColors[68].b;

    if ( _GameShell->disk_button->Add(&btn_64arg) )
    {
        btn_64arg.xpos = 0;
        btn_64arg.ypos = buttonsSpace + _fontH;
        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_TXT2);
        btn_64arg.button_id = 1109;
        btn_64arg.caption2.clear();
        btn_64arg.txt_r = _iniColors[60].r;
        btn_64arg.txt_g = _iniColors[60].g;
        btn_64arg.txt_b = _iniColors[60].b;

        if ( _GameShell->disk_button->Add(&btn_64arg))
        {
            btn_64arg.xpos = 0;
            btn_64arg.ypos = 2 * (_fontH + buttonsSpace);
            btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_TXT3);
            btn_64arg.caption2.clear();
            btn_64arg.button_id = 1110;

            if ( _GameShell->disk_button->Add(&btn_64arg) )
            {
                btn_64arg.xpos = 0;
                btn_64arg.ypos = 3 * (buttonsSpace + _fontH);
                btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_TXT4);
                btn_64arg.caption2.clear();
                btn_64arg.button_id = 1111;

                if ( _GameShell->disk_button->Add(&btn_64arg) )
                {
                    btn_64arg.tileset_down = 17;
                    btn_64arg.tileset_up = 17;
                    btn_64arg.field_3A = 17;
                    btn_64arg.xpos = 0;
                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                    btn_64arg.width = menuWidth;
                    btn_64arg.caption2.clear();
                    btn_64arg.downCode = 0;
                    btn_64arg.upCode = 0;
                    btn_64arg.pressedCode = 0;
                    btn_64arg.caption = v223.c_str();
                    btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                    btn_64arg.button_id = 1100;
                    btn_64arg.ypos = 6 * buttonsSpace + 14 * _fontH;

                    if ( _GameShell->disk_button->Add(&btn_64arg) )
                    {
                        btn_64arg.tileset_down = 19;
                        btn_64arg.tileset_up = 18;
                        btn_64arg.field_3A = 30;
                        btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                        btn_64arg.xpos = buttonsSpace + (menuWidth - 3 * buttonsSpace) * 0.25;
                        btn_64arg.ypos = 7 * buttonsSpace + 15 * _fontH;
                        btn_64arg.width = (menuWidth - 3 * buttonsSpace) * 0.25;
                        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_LOAD);
                        btn_64arg.downCode = 1251;
                        btn_64arg.upCode = 1160;
                        btn_64arg.caption2.clear();
                        btn_64arg.pressedCode = 0;
                        btn_64arg.button_id = 1101;
                        btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                        btn_64arg.txt_r = _iniColors[68].r;
                        btn_64arg.txt_g = _iniColors[68].g;
                        btn_64arg.txt_b = _iniColors[68].b;

                        if ( _GameShell->disk_button->Add(&btn_64arg) )
                        {
                            btn_64arg.xpos = (3 * buttonsSpace) + (menuWidth - 3 * buttonsSpace) * 0.75;
                            btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_DELETE);;
                            btn_64arg.caption2.clear();
                            btn_64arg.upCode = 1161;
                            btn_64arg.button_id = 1102;

                            if ( _GameShell->disk_button->Add(&btn_64arg) )
                            {
                                btn_64arg.xpos = 0;
                                btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_NEW);
                                btn_64arg.button_id = 1103;
                                btn_64arg.caption2.clear();
                                btn_64arg.upCode = 1162;

                                if ( _GameShell->disk_button->Add(&btn_64arg) )
                                {
                                    btn_64arg.xpos = (2 * buttonsSpace) + (menuWidth - 3 * buttonsSpace) * 0.5;
                                    btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_P_SAVE);
                                    btn_64arg.button_id = 1104;
                                    btn_64arg.caption2.clear();
                                    btn_64arg.upCode = 1163;

                                    if ( _GameShell->disk_button->Add(&btn_64arg) )
                                    {
                                        btn_64arg.xpos = 0;
                                        btn_64arg.ypos = bottomButtonsY;
                                        btn_64arg.width = button1LineWidth;
                                        btn_64arg.caption = Locale::Text::Common(Locale::CMN_OK);
                                        btn_64arg.caption2.clear();
                                        btn_64arg.downCode = 1251;
                                        btn_64arg.button_id = 1105;
                                        btn_64arg.pressedCode = 0;
                                        btn_64arg.upCode = 1164;

                                        if ( _GameShell->disk_button->Add(&btn_64arg) )
                                        {
                                            btn_64arg.ypos = bottomButtonsY;
                                            btn_64arg.width = button1LineWidth;
                                            btn_64arg.xpos = bottomThirdBtnPosX;
                                            btn_64arg.caption = Locale::Text::Common(Locale::CMN_HELP);
                                            btn_64arg.button_id = 1107;
                                            btn_64arg.caption2.clear();
                                            btn_64arg.upCode = 1250;

                                            if ( _GameShell->disk_button->Add(&btn_64arg) )
                                            {
                                                btn_64arg.ypos = bottomButtonsY;
                                                btn_64arg.width = button1LineWidth;
                                                btn_64arg.xpos = bottomSecondBtnPosX;
                                                btn_64arg.caption = Locale::Text::Common(Locale::CMN_CANCEL);
                                                btn_64arg.button_id = 1106;
                                                btn_64arg.caption2.clear();
                                                btn_64arg.upCode = 1165;

                                                if ( _GameShell->disk_button->Add(&btn_64arg) )
                                                {
                                                    v70 = 1;
                                                    // IMPORT SAVES (import_page.h): its own row under LOAD / NEW /
                                                    // SAVE / DELETE, as wide as two of them; nothing else moves.
                                                    // Desktop only (not on the Quest, not in a VR session).
                                                    if ( ImportPage::Offered() )
                                                    {
                                                        const int quarter = (menuWidth - 3 * buttonsSpace) * 0.25;
                                                        btn_64arg.xpos = 0;
                                                        btn_64arg.ypos = 8 * buttonsSpace + 16 * _fontH;
                                                        btn_64arg.width = 2 * quarter + buttonsSpace;
                                                        btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_IMPORT_SAVES);
                                                        btn_64arg.caption2.clear();
                                                        btn_64arg.button_id = ImportPage::kButtonId;
                                                        btn_64arg.upCode = ImportPage::kButtonCode;
                                                        if ( !_GameShell->disk_button->Add(&btn_64arg) )
                                                            v70 = 0;
                                                        printf("import: IMPORT SAVES at %d,%d %dx%d (bottom row at %d)\n",
                                                               btn_64arg.xpos + posLeftPaddingX, btn_64arg.ypos + scaledFontHeight,
                                                               btn_64arg.width, _fontH, bottomButtonsY + scaledFontHeight);
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    
    if ( !v70 )
    {
        ypa_log_out("Unable to add button to disk-buttonobject\n");
        return false;
    }


    _GameShell->disk_button->HideScreen();
    NC_STACK_button::button_66arg v228;
    v228.field_4 = 0;
    v228.butID = 1105;
    _GameShell->disk_button->Disable(&v228);
    return true;
}
bool NC_STACK_ypaworld::CreateLocaleControls()
{
    int menuWidth = _screenSize.x * 0.7;
    int posLeftPaddingX = (_screenSize.x - menuWidth) / 2;
    
    GuiList::tInit args;
    args = GuiList::tInit();
    args.resizeable = false;
    args.numEntries = 10;
    args.shownEntries = 10;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 10;
    args.withIcon = false;
    args.entryHeight = _fontH;
    args.entryWidth = menuWidth - _fontVBScrollW;
    args.enabled = true;
    args.vborder = _fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;


    if ( !_GameShell->local_listvw.Init(this, args) )
    {
        ypa_log_out("Unable to create local-listview\n");
        return false;
    }

    _GameShell->locale_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)posLeftPaddingX},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)scaledFontHeight},
        {NC_STACK_button::BTN_ATT_W, (int32_t)(_screenSize.x - posLeftPaddingX)},
        {NC_STACK_button::BTN_ATT_H, (int32_t)(_screenSize.y - scaledFontHeight)}} );

    if ( !_GameShell->locale_button )
    {
        ypa_log_out("Unable to create locale-buttonobject\n");
        return false;
    }

    _GameShell->local_listvw.x = posLeftPaddingX;
    _GameShell->local_listvw.y = 4 * (vertMenuSpace + _fontH) + scaledFontHeight;

    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;

    v70 = 0;
    btn_64arg.tileset_down = 16;
    btn_64arg.tileset_up = 16;
    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
    btn_64arg.xpos = 0;
    btn_64arg.width = menuWidth;
    btn_64arg.field_3A = 30;
    btn_64arg.ypos = 0;
    btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_L_TITLE);
    btn_64arg.caption2.clear();
    btn_64arg.downCode = 0;
    btn_64arg.upCode = 0;
    btn_64arg.pressedCode = 0;
    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
    btn_64arg.button_id = 1253;
    btn_64arg.txt_r = _iniColors[68].r;
    btn_64arg.txt_g = _iniColors[68].g;
    btn_64arg.txt_b = _iniColors[68].b;

    if ( _GameShell->locale_button->Add(&btn_64arg) )
    {
        btn_64arg.xpos = 0;
        btn_64arg.ypos = vertMenuSpace + _fontH;
        btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_L_TXT2);
        btn_64arg.caption2.clear();
        btn_64arg.button_id = 1254;
        btn_64arg.txt_r = _iniColors[60].r;
        btn_64arg.txt_g = _iniColors[60].g;
        btn_64arg.txt_b = _iniColors[60].b;

        if ( _GameShell->locale_button->Add(&btn_64arg) )
        {
            btn_64arg.xpos = 0;
            btn_64arg.ypos = 2 * (_fontH + vertMenuSpace);
            btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_L_TXT3);
            btn_64arg.caption2.clear();
            btn_64arg.button_id = 1255;

            if ( _GameShell->locale_button->Add(&btn_64arg) )
            {
                btn_64arg.xpos = 0;
                btn_64arg.ypos = 3 * (vertMenuSpace + _fontH);
                btn_64arg.caption = Locale::Text::Dialogs(Locale::DLG_L_TXT4);
                btn_64arg.caption2.clear();
                btn_64arg.button_id = 1256;

                if ( _GameShell->locale_button->Add(&btn_64arg) )
                {
                    btn_64arg.tileset_down = 19;
                    btn_64arg.tileset_up = 18;
                    btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                    btn_64arg.field_3A = 30;
                    btn_64arg.xpos = 0;
                    btn_64arg.ypos = bottomButtonsY;
                    btn_64arg.width = button1LineWidth;
                    btn_64arg.caption = Locale::Text::Common(Locale::CMN_OK);
                    btn_64arg.caption2.clear();
                    btn_64arg.downCode = 0;
                    btn_64arg.pressedCode = 0;
                    btn_64arg.upCode = 1300;
                    btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                    btn_64arg.button_id = 1250;
                    btn_64arg.txt_r = _iniColors[68].r;
                    btn_64arg.txt_g = _iniColors[68].g;
                    btn_64arg.txt_b = _iniColors[68].b;

                    if ( _GameShell->locale_button->Add(&btn_64arg) )
                    {
                        btn_64arg.xpos = bottomThirdBtnPosX;
                        btn_64arg.ypos = bottomButtonsY;
                        btn_64arg.width = button1LineWidth;
                        btn_64arg.caption = Locale::Text::Common(Locale::CMN_HELP);
                        btn_64arg.button_id = 1252;
                        btn_64arg.caption2.clear();
                        btn_64arg.downCode = 0;
                        btn_64arg.upCode = 1250;
                        btn_64arg.pressedCode = 0;

                        if ( _GameShell->locale_button->Add(&btn_64arg) )
                        {
                            btn_64arg.xpos = bottomSecondBtnPosX;
                            btn_64arg.ypos = bottomButtonsY;
                            btn_64arg.width = button1LineWidth;
                            btn_64arg.caption = Locale::Text::Common(Locale::CMN_CANCEL);
                            btn_64arg.caption2.clear();
                            btn_64arg.downCode = 0;
                            btn_64arg.pressedCode = 0;
                            btn_64arg.upCode = 1301;
                            btn_64arg.button_id = 1251;

                            if ( _GameShell->locale_button->Add(&btn_64arg) )
                                v70 = 1;
                        }
                    }
                }
            }
        }
    }
    if ( !v70 )
    {
        ypa_log_out("Unable to add locale-button\n");
        return false;
    }

    _GameShell->locale_button->HideScreen();
    return true;
}
bool NC_STACK_ypaworld::CreateAboutControls(){
    _GameShell->about_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)0},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)scaledFontHeight},
        {NC_STACK_button::BTN_ATT_W, (int32_t)(_screenSize.x - 0)},
        {NC_STACK_button::BTN_ATT_H, (int32_t)(_screenSize.y - scaledFontHeight)}} );

    if ( !_GameShell->about_button )
    {
        ypa_log_out("Unable to create sound-buttonobject\n");
        return false;
    }
    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;
    v70 = 0;
    btn_64arg.tileset_down = 16;
    btn_64arg.tileset_up = 16;
    btn_64arg.field_3A = 16;
    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
    btn_64arg.xpos = 0;
    btn_64arg.width = (_screenSize.x - 4 * buttonsSpace);
    btn_64arg.caption2.clear();
    btn_64arg.downCode = 0;
    btn_64arg.upCode = 0;
    btn_64arg.pressedCode = 0;
    btn_64arg.button_id = 2;
    btn_64arg.ypos = vertMenuSpace + _fontH;
    btn_64arg.flags = NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
    btn_64arg.caption = "Fuer den Kauf dieses erzgebirgischen Qualitaetsspielzeuges bedanken sich";
    btn_64arg.txt_r = _iniColors[68].r;
    btn_64arg.txt_g = _iniColors[68].g;
    btn_64arg.txt_b = _iniColors[68].b;

    if ( _GameShell->about_button->Add(&btn_64arg) )
    {
        btn_64arg.ypos = 2 * (_fontH + vertMenuSpace);
        btn_64arg.caption = "Bernd Beyreuther,";

        if ( _GameShell->about_button->Add(&btn_64arg) )
        {
            btn_64arg.ypos = 3 * (vertMenuSpace + _fontH);
            btn_64arg.caption = "Andre 'Floh' Weissflog, Andreas Flemming,";

            if ( _GameShell->about_button->Add(&btn_64arg) )
            {
                btn_64arg.ypos = 4 * (_fontH + vertMenuSpace);
                btn_64arg.caption = "Stefan 'Metzel Hetzel' Karau, Sylvius Lack,";

                if ( _GameShell->about_button->Add(&btn_64arg) )
                {
                    btn_64arg.ypos = 5 * (vertMenuSpace + _fontH);
                    btn_64arg.caption = "Dietmar 'Didi' Koebelin, Nico Nitsch, Steffen Priebus, ";

                    if ( _GameShell->about_button->Add(&btn_64arg) )
                    {
                        btn_64arg.ypos = 6 * (_fontH + vertMenuSpace);
                        btn_64arg.caption = "Stefan Warias, Henrik Volkening und";

                        if ( _GameShell->about_button->Add(&btn_64arg) )
                        {
                            btn_64arg.ypos = 7 * (vertMenuSpace + _fontH);
                            btn_64arg.caption = "Uta Kapp";

                            if ( _GameShell->about_button->Add(&btn_64arg) )
                            {
                                btn_64arg.ypos = 8 * (_fontH + vertMenuSpace);
                                btn_64arg.caption = " ";

                                if ( _GameShell->about_button->Add(&btn_64arg) )
                                {
                                    btn_64arg.ypos = 9 * (_fontH + vertMenuSpace);
                                    btn_64arg.caption = "Unser Dank gilt:";

                                    if ( _GameShell->about_button->Add(&btn_64arg) )
                                    {
                                        btn_64arg.ypos = 10 * (_fontH + vertMenuSpace);
                                        btn_64arg.caption = "dem gesamten Microsoft Team, besonders";

                                        if ( _GameShell->about_button->Add(&btn_64arg) )
                                        {
                                            btn_64arg.ypos = 11 * (vertMenuSpace + _fontH);
                                            btn_64arg.caption = "Michael Lyons, Jonathan Sposato und Earnest Yuen";

                                            if ( _GameShell->about_button->Add(&btn_64arg) )
                                            {
                                                btn_64arg.ypos = 12 * (_fontH + vertMenuSpace);
                                                btn_64arg.caption = "weiterhin";

                                                if ( _GameShell->about_button->Add(&btn_64arg) )
                                                {
                                                    btn_64arg.ypos = 13 * (_fontH + vertMenuSpace);
                                                    btn_64arg.caption = "Robert Birker, Andre 'Goetz' Blechschmidt, Jan Blechschmidt, Stephan Bludau,";

                                                    if ( _GameShell->about_button->Add(&btn_64arg) )
                                                    {
                                                        btn_64arg.ypos = 14 * (_fontH + vertMenuSpace);
                                                        btn_64arg.caption = "Andre Kunth, Markus Lorenz, Dirk Mansbart";

                                                        if ( _GameShell->about_button->Add(&btn_64arg) )
                                                        {
                                                            btn_64arg.ypos = 15 * (vertMenuSpace + _fontH);
                                                            btn_64arg.caption = "und natuerlich";

                                                            if ( _GameShell->about_button->Add(&btn_64arg) )
                                                            {
                                                                btn_64arg.ypos = 16 * (_fontH + vertMenuSpace);
                                                                btn_64arg.caption = "        GoldEd - dPaint - SAS/C";

                                                                if ( _GameShell->about_button->Add(&btn_64arg) )
                                                                {
                                                                    // Port addition: where the "Wall
                                                                    // Signatures" toggle gets its story.
                                                                    // This page already credits Bernd
                                                                    // Beyreuther by name eleven rows up,
                                                                    // which is exactly why the line
                                                                    // belongs here and not in a tooltip.
                                                                    // Rows 17-18 clear the page: it is
                                                                    // _screenSize.y - scaledFontHeight
                                                                    // tall (416px at 640x480) and row 18
                                                                    // ends at 358.
                                                                    btn_64arg.ypos = 17 * (vertMenuSpace + _fontH);
                                                                    btn_64arg.caption = " ";

                                                                    if ( _GameShell->about_button->Add(&btn_64arg) )
                                                                    {
                                                                        btn_64arg.ypos = 18 * (_fontH + vertMenuSpace);
                                                                        btn_64arg.caption = "Wall Signatures restores TerraTools artist Bernd Beyreuther's 1995 signature on city walls.";

                                                                        if ( _GameShell->about_button->Add(&btn_64arg) )
                                                                        {
                                                                            // Port addition: the engine credit (the title screen's corner shows only the version)
    btn_64arg.ypos = 19 * (_fontH + vertMenuSpace);
    btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_ABOUT_OPENUA);
    if ( !_GameShell->about_button->Add(&btn_64arg) )
        ypa_log_out("About: engine credit row not added\n");
    v70 = 1;
                                                                        }
                                                                    }
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if ( !v70 )
    {
        ypa_log_out("Unable to add about-button\n");
        return false;
    }

    _GameShell->about_button->HideScreen();
    return true;
}
bool NC_STACK_ypaworld::CreateNetworkControls()
{
    // Ready takes the place of Start for a guest. Keep their widths identical.
    const int bar = int(_screenSize.x * 0.7) - 3 * buttonsSpace;
    const int actionWidth = bar * 22 / 100;
    const int helpWidth = bar * 16 / 100;
    const int helpX = 2 * (actionWidth + buttonsSpace);
    int posLeftPaddingX = (_screenSize.x * 0.3) / 2;
    
    GuiList::tInit args;
    args = GuiList::tInit();
    args.resizeable = false;
    args.numEntries = 12;
    args.shownEntries = 12;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 12;
    args.withIcon = false;
    args.entryHeight = _fontH;
    args.entryWidth = dword_5A50B2_h;
    args.enabled = true;
    args.vborder = _fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;

    if ( !_GameShell->network_listvw.Init(this, args) )
    {
        ypa_log_out("Unable to create network-listview\n");
        return false;
    }

    int nypos = scaledFontHeight - _fontH;

    _GameShell->network_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)posLeftPaddingX},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)nypos},
        {NC_STACK_button::BTN_ATT_W, (int32_t)(_screenSize.x - posLeftPaddingX)},
        {NC_STACK_button::BTN_ATT_H, (int32_t)(_screenSize.y - nypos)}});
    if ( !_GameShell->network_button )
    {
        ypa_log_out("Unable to create network-buttonobject\n");
        return false;
    }

    _GameShell->netListY = 3 * (vertMenuSpace + _fontH) + nypos;

    _GameShell->network_listvw.x = posLeftPaddingX;
    _GameShell->network_listvw.y = _GameShell->netListY;

    int v70 = 0;
    NC_STACK_button::button_64_arg btn_64arg;

    btn_64arg.tileset_down = 17;
    btn_64arg.tileset_up = 17;
    btn_64arg.field_3A = 17;
    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
    btn_64arg.xpos = 0;
    btn_64arg.caption = "???";
    btn_64arg.caption2.clear();
    btn_64arg.downCode = 0;
    btn_64arg.upCode = 0;
    btn_64arg.pressedCode = 0;
    btn_64arg.ypos = 14 * (vertMenuSpace + _fontH);
    btn_64arg.button_id = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX;
    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
    btn_64arg.width = dword_5A50B6 * 0.8;
    btn_64arg.txt_r = _iniColors[60].r;
    btn_64arg.txt_g = _iniColors[60].g;
    btn_64arg.txt_b = _iniColors[60].b;


    v70 = 0;

    if ( _GameShell->network_button->Add(&btn_64arg) )
    {
        btn_64arg.tileset_down = 19;
        btn_64arg.tileset_up = 18;
        btn_64arg.xpos = buttonsSpace + dword_5A50B6 * 0.8;
        btn_64arg.field_3A = 30;
        btn_64arg.width = dword_5A50B6 * 0.2 - buttonsSpace;
        btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
        btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_SEND);
        btn_64arg.caption2.clear();
        btn_64arg.upCode = 1210;
        btn_64arg.pressedCode = 0;
        btn_64arg.button_id = 1225;
        btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
        btn_64arg.txt_r = _iniColors[68].r;
        btn_64arg.txt_g = _iniColors[68].g;
        btn_64arg.txt_b = _iniColors[68].b;

        if ( _GameShell->network_button->Add(&btn_64arg) )
        {
            int v284 = ((dword_5A50B6 - 3 * buttonsSpace) * 0.25 - 3 * buttonsSpace) * 0.25;

            TileMap *v198 = GFX::Engine.GetTileset(8);

            btn_64arg.tileset_down = 16;
            btn_64arg.tileset_up = 16;
            btn_64arg.field_3A = 16;
            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
            btn_64arg.ypos = (15 * (vertMenuSpace + _fontH));
            btn_64arg.xpos = 0;
            btn_64arg.width = dword_5A50B6 * 0.4 - 2 * buttonsSpace;
            btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_SELRACE);
            btn_64arg.caption2.clear();
            btn_64arg.downCode = 0;
            btn_64arg.flags = NC_STACK_button::FLAG_TEXT | NC_STACK_button::FLAG_RALIGN;
            btn_64arg.button_id = 1220;
            btn_64arg.txt_r = _iniColors[60].r;
            btn_64arg.txt_g = _iniColors[60].g;
            btn_64arg.txt_b = _iniColors[60].b;

            if ( _GameShell->network_button->Add(&btn_64arg) )
            {
                btn_64arg.tileset_down = 8;
                btn_64arg.tileset_up = 8;
                btn_64arg.field_3A = 30;
                btn_64arg.button_type = 4;
                btn_64arg.xpos += btn_64arg.width + 2 * buttonsSpace;
                btn_64arg.width = v198->map[65].w;
                btn_64arg.caption = "A";
                btn_64arg.caption2 = "B";
                btn_64arg.button_id = 1206;
                btn_64arg.downCode = 1204;
                btn_64arg.flags = 0;

                if ( _GameShell->network_button->Add(&btn_64arg) )
                {
                    btn_64arg.caption = "C";
                    btn_64arg.caption2 = "D";
                    btn_64arg.downCode = 1205;
                    btn_64arg.button_id = 1207;
                    btn_64arg.xpos += v284 + buttonsSpace;

                    if ( _GameShell->network_button->Add(&btn_64arg) )
                    {
                        btn_64arg.caption = "E";
                        btn_64arg.caption2 = "F";
                        btn_64arg.downCode = 1206;
                        btn_64arg.button_id = 1208;
                        btn_64arg.xpos += v284 + buttonsSpace;

                        if ( _GameShell->network_button->Add(&btn_64arg) )
                        {
                            btn_64arg.caption = "G";
                            btn_64arg.caption2 = "H";
                            btn_64arg.downCode = 1207;
                            btn_64arg.button_id = 1209;
                            btn_64arg.xpos += v284 + buttonsSpace;

                            if ( _GameShell->network_button->Add(&btn_64arg) )
                            {
                                btn_64arg.tileset_down = 19;
                                btn_64arg.tileset_up = 18;
                                btn_64arg.field_3A = 30;
                                btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                btn_64arg.xpos += v284 + 2 * buttonsSpace;
                                btn_64arg.width = dword_5A50B2_h - btn_64arg.xpos;
                                btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_BACK);
                                btn_64arg.caption2.clear();
                                btn_64arg.pressedCode = 0;
                                btn_64arg.button_id = 1205;
                                btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                btn_64arg.upCode = 1203;
                                btn_64arg.downCode = 1251;
                                btn_64arg.txt_r = _iniColors[68].r;
                                btn_64arg.txt_g = _iniColors[68].g;
                                btn_64arg.txt_b = _iniColors[68].b;

                                if ( _GameShell->network_button->Add(&btn_64arg) )
                                {
                                    btn_64arg.tileset_down = 16;
                                    btn_64arg.xpos = 0;
                                    btn_64arg.ypos = 0;
                                    btn_64arg.tileset_up = 16;
                                    btn_64arg.field_3A = 16;
                                    btn_64arg.width = dword_5A50B2_h;
                                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                    btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_SELPROV);
                                    btn_64arg.caption2.clear();
                                    btn_64arg.downCode = 0;
                                    btn_64arg.upCode = 0;
                                    btn_64arg.button_id = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE;
                                    btn_64arg.pressedCode = 0;
                                    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;

                                    if ( _GameShell->network_button->Add(&btn_64arg) )
                                    {
                                        btn_64arg.xpos = 0;
                                        btn_64arg.ypos = buttonsSpace + _fontH;
                                        btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_TXT2);
                                        btn_64arg.caption2.clear();
                                        btn_64arg.button_id = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1;
                                        btn_64arg.txt_r = _iniColors[60].r;
                                        btn_64arg.txt_g = _iniColors[60].g;
                                        btn_64arg.txt_b = _iniColors[60].b;

                                        if ( _GameShell->network_button->Add(&btn_64arg) )
                                        {
                                            btn_64arg.xpos = 0;
                                            btn_64arg.ypos = 2 * (_fontH + buttonsSpace);
                                            btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_TXT3);
                                            btn_64arg.caption2.clear();
                                            btn_64arg.button_id = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2;

                                            if ( _GameShell->network_button->Add(&btn_64arg) )
                                            {
                                                btn_64arg.tileset_down = 19;
                                                btn_64arg.tileset_up = 18;
                                                btn_64arg.button_type = NC_STACK_button::TYPE_BUTTON;
                                                btn_64arg.field_3A = 30;
                                                btn_64arg.xpos = dword_5A50B6 * 0.3;
                                                btn_64arg.ypos = (buttonsSpace + _fontH) * 15.2;
                                                btn_64arg.width = dword_5A50B6 * 0.4;
                                                btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_NEW);
                                                btn_64arg.button_id = UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SESSTION;
                                                btn_64arg.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
                                                btn_64arg.downCode = 1251;
                                                btn_64arg.upCode = 1201;
                                                btn_64arg.caption2.clear();
                                                btn_64arg.pressedCode = 0;
                                                btn_64arg.txt_r = _iniColors[68].r;
                                                btn_64arg.txt_g = _iniColors[68].g;
                                                btn_64arg.txt_b = _iniColors[68].b;

                                                if ( _GameShell->network_button->Add(&btn_64arg) )
                                                {
                                                    btn_64arg.xpos = 0;
                                                    btn_64arg.ypos = bottomButtonsY + _fontH;
                                                    btn_64arg.width = actionWidth;
                                                    btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_NEXT);
                                                    btn_64arg.caption2.clear();
                                                    btn_64arg.pressedCode = 0;
                                                    btn_64arg.button_id = 1201;
                                                    btn_64arg.upCode = 1200;

                                                    if ( _GameShell->network_button->Add(&btn_64arg) )
                                                    {
                                                        btn_64arg.xpos = helpX;
                                                        btn_64arg.ypos = bottomButtonsY + _fontH;
                                                        btn_64arg.width = helpWidth;
                                                        btn_64arg.caption = Locale::Text::Common(Locale::CMN_HELP);
                                                        btn_64arg.caption2.clear();
                                                        btn_64arg.upCode = 1250;
                                                        btn_64arg.pressedCode = 0;
                                                        btn_64arg.button_id = 1218;

                                                        if ( _GameShell->network_button->Add(&btn_64arg) )
                                                        {
                                                            btn_64arg.xpos = actionWidth + buttonsSpace;
                                                            btn_64arg.ypos = bottomButtonsY + _fontH;
                                                            btn_64arg.width = actionWidth;
                                                            btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_CANCEL);
                                                            btn_64arg.caption2.clear();
                                                            btn_64arg.upCode = 1202;
                                                            btn_64arg.pressedCode = 0;
                                                            btn_64arg.button_id = 1203;

                                                            if ( _GameShell->network_button->Add(&btn_64arg) )
                                                            {
                                                                int v204;

                                                                if ( _screenSize.x < 512 )
                                                                    v204 = 6 * checkBoxWidth;
                                                                else
                                                                    v204 = 4 * checkBoxWidth;

                                                                btn_64arg.tileset_down = 16;
                                                                btn_64arg.tileset_up = 16;
                                                                btn_64arg.field_3A = 16;
                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                btn_64arg.xpos = v204 + checkBoxWidth;
                                                                btn_64arg.ypos = 4 * (_fontH + buttonsSpace);
                                                                btn_64arg.caption = " ";
                                                                btn_64arg.width = dword_5A50B2_h - v204 - checkBoxWidth;
                                                                btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                btn_64arg.caption2.clear();
                                                                btn_64arg.downCode = 0;
                                                                btn_64arg.upCode = 0;
                                                                btn_64arg.pressedCode = 0;
                                                                btn_64arg.button_id = 1210;
                                                                btn_64arg.txt_r = _iniColors[60].r;
                                                                btn_64arg.txt_g = _iniColors[60].g;
                                                                btn_64arg.txt_b = _iniColors[60].b;

                                                                if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                {
                                                                    btn_64arg.ypos = 5 * (buttonsSpace + _fontH);
                                                                    btn_64arg.button_id = 1211;

                                                                    if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                    {
                                                                        btn_64arg.ypos = 6 * (buttonsSpace + _fontH);
                                                                        btn_64arg.button_id = 1212;

                                                                        if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                        {
                                                                            btn_64arg.ypos = 7 * (buttonsSpace + _fontH);
                                                                            btn_64arg.button_id = 1213;

                                                                            if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                            {
                                                                                btn_64arg.tileset_down = 8;
                                                                                btn_64arg.tileset_up = 8;
                                                                                btn_64arg.field_3A = 8;
                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                btn_64arg.xpos = 0;
                                                                                btn_64arg.width = v204;
                                                                                btn_64arg.caption2.clear();
                                                                                btn_64arg.downCode = 0;
                                                                                btn_64arg.upCode = 0;
                                                                                btn_64arg.ypos = 4 * (_fontH + buttonsSpace);
                                                                                btn_64arg.pressedCode = 0;
                                                                                btn_64arg.caption = " ";
                                                                                btn_64arg.flags = 0;
                                                                                btn_64arg.button_id = 1214;
                                                                                btn_64arg.txt_r = _iniColors[60].r;
                                                                                btn_64arg.txt_g = _iniColors[60].g;
                                                                                btn_64arg.txt_b = _iniColors[60].b;

                                                                                if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                {
                                                                                    btn_64arg.ypos = 5 * (_fontH + buttonsSpace);
                                                                                    btn_64arg.button_id = 1215;

                                                                                    if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                    {
                                                                                        btn_64arg.ypos = 6 * (buttonsSpace + _fontH);
                                                                                        btn_64arg.button_id = 1216;

                                                                                        if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                        {
                                                                                            btn_64arg.ypos = 7 * (buttonsSpace + _fontH);
                                                                                            btn_64arg.button_id = 1217;

                                                                                            if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                            {
                                                                                                btn_64arg.tileset_down = 19;
                                                                                                btn_64arg.tileset_up = 18;
                                                                                                btn_64arg.xpos = 0;
                                                                                                btn_64arg.field_3A = 30;
                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CHECKBX;
                                                                                                btn_64arg.width = checkBoxWidth;
                                                                                                btn_64arg.caption = "g";
                                                                                                btn_64arg.caption2 = "g";
                                                                                                btn_64arg.pressedCode = 0;
                                                                                                btn_64arg.button_id = 1219;
                                                                                                btn_64arg.ypos = bottomButtonsY + _fontH;
                                                                                                btn_64arg.downCode = 1208;
                                                                                                btn_64arg.flags = 0;
                                                                                                btn_64arg.upCode = 1209;

                                                                                                if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                                {
                                                                                                    btn_64arg.tileset_down = 16;
                                                                                                    btn_64arg.tileset_up = 16;
                                                                                                    btn_64arg.field_3A = 16;
                                                                                                    btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                    btn_64arg.xpos += buttonsSpace + checkBoxWidth;
                                                                                                    btn_64arg.width = actionWidth - checkBoxWidth - buttonsSpace;
                                                                                                    btn_64arg.caption = Locale::Text::Netdlg(Locale::NETDLG_READY);
                                                                                                    btn_64arg.caption2.clear();
                                                                                                    btn_64arg.downCode = 0;
                                                                                                    btn_64arg.upCode = 0;
                                                                                                    btn_64arg.pressedCode = 0;
                                                                                                    btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                    btn_64arg.button_id = 1221;

                                                                                                    if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                                    {
                                                                                                        btn_64arg.xpos = 0;
                                                                                                        btn_64arg.tileset_down = 16;
                                                                                                        btn_64arg.tileset_up = 16;
                                                                                                        btn_64arg.field_3A = 16;
                                                                                                        btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                        btn_64arg.ypos = 3 * (_fontH + buttonsSpace);
                                                                                                        btn_64arg.width = dword_5A50B6 * 0.3;
                                                                                                        btn_64arg.caption = Locale::Text::Get(Locale::LBL_YOUPLAY, Locale::DefaultStrings::YouPlay);
                                                                                                        btn_64arg.caption2.clear();
                                                                                                        btn_64arg.downCode = 0;
                                                                                                        btn_64arg.upCode = 0;
                                                                                                        btn_64arg.pressedCode = 0;
                                                                                                        btn_64arg.button_id = 1227;
                                                                                                        btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                        btn_64arg.txt_r = _iniColors[68].r;
                                                                                                        btn_64arg.txt_g = _iniColors[68].g;
                                                                                                        btn_64arg.txt_b = _iniColors[68].b;

                                                                                                        if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                                        {
                                                                                                            btn_64arg.xpos = dword_5A50B6 * 0.3;
                                                                                                            btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                            btn_64arg.width = dword_5A50B6 * 0.7;
                                                                                                            btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                            btn_64arg.button_id = 1226;
                                                                                                            btn_64arg.caption = "...";

                                                                                                            if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                                            {
                                                                                                                btn_64arg.tileset_down = 16;
                                                                                                                btn_64arg.tileset_up = 16;
                                                                                                                btn_64arg.field_3A = 16;
                                                                                                                btn_64arg.button_type = NC_STACK_button::TYPE_CAPTION;
                                                                                                                btn_64arg.xpos = 0;
                                                                                                                btn_64arg.ypos = (14 * (vertMenuSpace + _fontH));
                                                                                                                btn_64arg.width = dword_5A50B2_h;
                                                                                                                btn_64arg.caption = Locale::Text::Advanced(Locale::ADV_REFRESHSESS);
                                                                                                                btn_64arg.caption2.clear();
                                                                                                                btn_64arg.downCode = 0;
                                                                                                                btn_64arg.upCode = 0;
                                                                                                                btn_64arg.pressedCode = 0;
                                                                                                                btn_64arg.button_id = 1228;
                                                                                                                btn_64arg.flags = NC_STACK_button::FLAG_TEXT;
                                                                                                                btn_64arg.txt_r = _iniColors[60].r;
                                                                                                                btn_64arg.txt_g = _iniColors[60].g;
                                                                                                                btn_64arg.txt_b = _iniColors[60].b;

                                                                                                                if ( _GameShell->network_button->Add(&btn_64arg) )
                                                                                                                    v70 = 1;
                                                                                                            }
                                                                                                        }
                                                                                                    }
                                                                                                }
                                                                                            }
                                                                                        }
                                                                                    }
                                                                                }
                                                                            }
                                                                        }
                                                                    }
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if ( v70 )
    {
        NC_STACK_button::button_64_arg feedback{};
        feedback.button_type = NC_STACK_button::TYPE_BUTTON;
        feedback.button_id = feedback.upCode = ReportBox::kFeedbackButton;
        feedback.downCode = 1251;
        feedback.tileset_down = 19;
        feedback.tileset_up = 18;
        feedback.field_3A = 30;
        feedback.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
        feedback.txt_r = _iniColors[68].r;
        feedback.txt_g = _iniColors[68].g;
        feedback.txt_b = _iniColors[68].b;
        feedback.xpos = helpX + helpWidth + buttonsSpace;
        feedback.ypos = bottomButtonsY + _fontH;
        feedback.width = bar - 2 * actionWidth - helpWidth;
        feedback.caption = Locale::Text::Advanced(Locale::ADV_FB_TITLE);
        v70 = _GameShell->network_button->Add(&feedback);
    }

    if ( !v70 )
    {
        ypa_log_out("Unable to add network-button\n");
        return false;
    }
    NC_STACK_button::button_66arg v228;
    v228.butID = 1210;
    v228.field_4 = 0;
    _GameShell->network_button->Disable(&v228);

    v228.butID = 1211;
    _GameShell->network_button->Disable(&v228);

    v228.butID = 1212;
    _GameShell->network_button->Disable(&v228);

    v228.butID = 1213;
    _GameShell->network_button->Disable(&v228);

    v228.butID = 1214;
    _GameShell->network_button->Disable(&v228);

    v228.butID = 1215;
    _GameShell->network_button->Disable(&v228);

    v228.butID = 1216;
    _GameShell->network_button->Disable(&v228);

    v228.butID = 1217;
    _GameShell->network_button->Disable(&v228);

    _GameShell->network_button->HideScreen();
    return true;
}
bool NC_STACK_ypaworld::OpenGameShell()
{
    printf("OpenGameShell\n");

    // Shell art is set 46 and shares no palette with any level.
    HDTex::SetEnvKey("shell");

    SetGameShellVideoMode( _GameShell->IsWindowedFlag() );

    if ( !yw_LoadSet(46) )
    {
        ypa_log_out("Unable to load set for shell\n");
        return false;
    }

    _GameShell->sgmSaveExist = 0;
    _GameShell->confFirstKey = true;
    _GameShell->lastInputEvent = 0;
    _GameShell->p_YW->_upScreenBorder = 0;
    _GameShell->keyCatchMode = false;
    _GameShell->p_YW->_helpURL.clear();
    _GameShell->blocked = false;

    if ( _GameShell->default_lang_dll )
    {
        if ( ! ypaworld_func166(*_GameShell->default_lang_dll) )
            ypa_log_out("Warning: Catalogue not found\n");
    }
    else
    {
        ypa_log_out("Warning: No Language selected, use default set\n");
    }

    ypaworld_func156__sub1(_GameShell);

    if ( !GameShellInitBkg() )
    {
        ypa_log_out("Could not init level select stuff!\n");
        return false;
    }

    GFX::displ_arg263 v233;

    if (_mousePointers[0])
        v233.bitm = _mousePointers[0]->GetBitmap();
    v233.pointer_id = 1;

    GFX::Engine.SetCursor(v233.pointer_id, 0);

    

    if ( _GameShell->GFXFlags & World::GFX_FLAG_SOFTMOUSE )
    {
        GFX::Engine.setWDD_cursor(1);
    }
    else
    {
        GFX::Engine.setWDD_cursor(0);
    }

    LoadKeyNames();

    
    _GameShell->InputConfigTitle[World::INPUT_BIND_PAUSE]       = Locale::Text::Inputs(Locale::INPUTS_PAUSE);
    _GameShell->InputConfigTitle[World::INPUT_BIND_QUIT]        = Locale::Text::Inputs(Locale::INPUTS_QUIT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_DRIVE_DIR]   = Locale::Text::Inputs(Locale::INPUTS_DRIVEDIR);
    _GameShell->InputConfigTitle[World::INPUT_BIND_DRIVE_SPEED] = Locale::Text::Inputs(Locale::INPUTS_DRIVESPD);
    _GameShell->InputConfigTitle[World::INPUT_BIND_GUN_HEIGHT]  = Locale::Text::Inputs(Locale::INPUTS_GUNHGHT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_FLY_HEIGHT]  = Locale::Text::Inputs(Locale::INPUTS_FLYHGHT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_FLY_SPEED]   = Locale::Text::Inputs(Locale::INPUTS_FLYSPD);
    _GameShell->InputConfigTitle[World::INPUT_BIND_FLY_DIR]     = Locale::Text::Inputs(Locale::INPUTS_FLYDIR);
    _GameShell->InputConfigTitle[World::INPUT_BIND_BRAKE]       = Locale::Text::Inputs(Locale::INPUTS_STOP);
    _GameShell->InputConfigTitle[World::INPUT_BIND_FIRE]        = Locale::Text::Inputs(Locale::INPUTS_FIRE);
    _GameShell->InputConfigTitle[World::INPUT_BIND_CAMFIRE]     = Locale::Text::Inputs(Locale::INPUTS_FIREVW);
    _GameShell->InputConfigTitle[World::INPUT_BIND_GUN]         = Locale::Text::Inputs(Locale::INPUTS_FIREGUN);
    _GameShell->InputConfigTitle[World::INPUT_BIND_SET_COMM]    = Locale::Text::Inputs(Locale::INPUTS_MAKECOMM);
    _GameShell->InputConfigTitle[World::INPUT_BIND_HUD]         = Locale::Text::Inputs(Locale::INPUTS_HEADUPDISP);
    _GameShell->InputConfigTitle[World::INPUT_BIND_AUTOPILOT]   = Locale::Text::Inputs(Locale::INPUTS_AUTOPILOT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ORDER]       = Locale::Text::Inputs(Locale::INPUTS_ORDER);
    _GameShell->InputConfigTitle[World::INPUT_BIND_NEW]         = Locale::Text::Inputs(Locale::INPUTS_NEW);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ADD]         = Locale::Text::Inputs(Locale::INPUTS_ADD);
    _GameShell->InputConfigTitle[World::INPUT_BIND_SQ_MANAGE]   = Locale::Text::Inputs(Locale::INPUTS_FINDER);
    _GameShell->InputConfigTitle[World::INPUT_BIND_AGGR_1]      = Locale::Text::Inputs(Locale::INPUTS_AGGR1);
    _GameShell->InputConfigTitle[World::INPUT_BIND_AGGR_2]      = Locale::Text::Inputs(Locale::INPUTS_AGGR2);
    _GameShell->InputConfigTitle[World::INPUT_BIND_AGGR_3]      = Locale::Text::Inputs(Locale::INPUTS_AGGR3);
    _GameShell->InputConfigTitle[World::INPUT_BIND_AGGR_4]      = Locale::Text::Inputs(Locale::INPUTS_AGGR4);
    _GameShell->InputConfigTitle[World::INPUT_BIND_AGGR_5]      = Locale::Text::Inputs(Locale::INPUTS_AGGR5);
    _GameShell->InputConfigTitle[World::INPUT_BIND_MAP]         = Locale::Text::Inputs(Locale::INPUTS_MAP);
    _GameShell->InputConfigTitle[World::INPUT_BIND_WAPOINT]     = Locale::Text::Inputs(Locale::INPUTS_SELWAYPT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_LANDLAYER]   = Locale::Text::Inputs(Locale::INPUTS_LANDSCAPE);
    _GameShell->InputConfigTitle[World::INPUT_BIND_OWNER]       = Locale::Text::Inputs(Locale::INPUTS_OWNER);
    _GameShell->InputConfigTitle[World::INPUT_BIND_HEIGHT]      = Locale::Text::Inputs(Locale::INPUTS_HEIGHT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_MINIMAP]     = Locale::Text::Inputs(Locale::INPUTS_MAPMINI);
    _GameShell->InputConfigTitle[World::INPUT_BIND_LOCKVIEW]    = Locale::Text::Inputs(Locale::INPUTS_LOCKVW);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ZOOMIN]      = Locale::Text::Inputs(Locale::INPUTS_ZOOMIN);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ZOOMOUT]     = Locale::Text::Inputs(Locale::INPUTS_ZOOMOUT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_LOG_WND]     = Locale::Text::Inputs(Locale::INPUTS_LOGWIN);
    _GameShell->InputConfigTitle[World::INPUT_BIND_CONTROL]     = Locale::Text::Inputs(Locale::INPUTS_CONTROL);
    _GameShell->InputConfigTitle[World::INPUT_BIND_LAST_SEAT]   = Locale::Text::Inputs(Locale::INPUTS_TOLASTOCCUP);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ATTACK]      = Locale::Text::Inputs(Locale::INPUTS_FIGHT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_TO_HOST]     = Locale::Text::Inputs(Locale::INPUTS_TOROBO);
    _GameShell->InputConfigTitle[World::INPUT_BIND_TO_COMM]     = Locale::Text::Inputs(Locale::INPUTS_TOCOMM);
    _GameShell->InputConfigTitle[World::INPUT_BIND_NEXT_UNIT]   = Locale::Text::Inputs(Locale::INPUTS_NEXTUNIT);
    _GameShell->InputConfigTitle[World::INPUT_BIND_NEXT_COMM]   = Locale::Text::Inputs(Locale::INPUTS_NEXTCOM);
    _GameShell->InputConfigTitle[World::INPUT_BIND_LAST_MSG]    = Locale::Text::Inputs(Locale::INPUTS_JUMPLASTMSNG);
    _GameShell->InputConfigTitle[World::INPUT_BIND_TO_ALL]      = Locale::Text::Inputs(Locale::INPUTS_MSGTOALL);
    _GameShell->InputConfigTitle[World::INPUT_BIND_HELP]        = Locale::Text::Inputs(Locale::INPUTS_HELP);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ANALYZER]    = Locale::Text::Inputs(Locale::INPUTS_ANALYZER);
    _GameShell->InputConfigTitle[World::INPUT_BIND_REPORT]      = Locale::Text::Advanced(Locale::ADV_FB_INPUT);
#ifndef __ANDROID__
    _GameShell->InputConfigTitle[World::INPUT_BIND_ALLY_HELP]   = Locale::Text::Advanced(Locale::ADV_ALLY_INPUT_HELP);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ALLY_ATTACK] = Locale::Text::Advanced(Locale::ADV_ALLY_INPUT_ATTACK);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ALLY_HOLD]   = Locale::Text::Advanced(Locale::ADV_ALLY_INPUT_HOLD);
    _GameShell->InputConfigTitle[World::INPUT_BIND_ALLY_TALK]   = Locale::Text::Advanced(Locale::ADV_ALLY_INPUT_TALK);
    _GameShell->InputConfigTitle[World::INPUT_BIND_COOP_PING]   = Locale::Text::Advanced(Locale::ADV_PING_INPUT);
#endif

 

    if ( _screenSize.x < 512 )
    {
        buttonsSpace = 2;
        vertMenuSpace = 2;
        checkBoxWidth = 8;
        dword_5A50B2 = 210;
        word_5A50AE = 200;
        word_5A50BC = 220;
        word_5A50BA = 300;
        word_5A50BE = 270;
    }
    else
    {
        buttonsSpace = 3;
        vertMenuSpace = 3;
        checkBoxWidth = 16;
        dword_5A50B2 = 380;
        word_5A50AE = 280;
        word_5A50BC = 390;
        word_5A50BA = 500;
        word_5A50BE = 480;
    }
    
    int menuWidth = _screenSize.x * 0.7;
    int menuHeight = _screenSize.y * 0.8;

    scaledFontHeight = _fontH;
    if ( _screenSize.x >= 512 )
        scaledFontHeight += (_screenSize.y - 384) / 2;

    

    if ( _screenSize.x < 512 )
        bottomButtonsY = menuHeight - _fontH;
    else
        bottomButtonsY = menuHeight - _fontH - (_screenSize.y - 384) / 2;

    button1LineWidth = ( menuWidth - 2 * buttonsSpace )/ 3;



    bottomSecondBtnPosX = buttonsSpace + button1LineWidth;
    bottomThirdBtnPosX = 2 * buttonsSpace + 2 * button1LineWidth;

    printf("Creating CreateTitleControls\n");
    if (!this->CreateTitleControls()) return false;
    printf("Creating CreateSubBarControls\n");
    if (!this->CreateSubBarControls()) return false;
    printf("Creating CreateConfirmControls\n");
    if (!this->CreateConfirmControls()) return false;    


    dword_5A50B2_h = menuWidth - _fontVBScrollW;

    
    printf("Creating CreateInputControls\n");    
    if (!this->CreateInputControls()) return false;
    printf("Creating CreateVideoControls\n");
    if (!this->CreateVideoControls()) return false;
    printf("Creating CreateDiskControls\n");
    if (!this->CreateDiskControls()) return false;
    printf("Creating CreateLocaleControls\n");
    if (!this->CreateLocaleControls()) return false;
    printf("Creating CreateAboutControls\n");
    if (!this->CreateAboutControls()) return false;
    

    dword_5A50B6 = menuWidth - _fontVBScrollW;

    if (!this->CreateNetworkControls()) return false;

    switch (_GameShell->EnvMode)
    {
    default:
        _GameShell->titel_button->ShowScreen();
        break;
    case ENVMODE_TUTORIAL:
    case ENVMODE_SINGLEPLAY:
        _GameShell->sub_bar_button->ShowScreen();

        if ( _GameShell->GameIsOver )
        {
            NC_STACK_button::button_66arg v231;
            v231.field_4 = 0;
            v231.butID = 1014;

            _GameShell->sub_bar_button->Disable(&v231);

            v231.butID = 1013;
            _GameShell->sub_bar_button->Disable(&v231);
        }
        break;
    case ENVMODE_NETPLAY:
        _GameShell->network_button->ShowScreen();
        break;
    }


    UpdateGameShell();

    SFXEngine::SFXe.startSound(&_GameShell->samples1_info, 6);

    _GameShell->HasInited = true;

    if ( _GameShell->remoteMode )
    {
        _GameShell->GameShellUiOpenNetwork();
        _GameShell->p_YW->_isNetGame = true;
        _GameShell->FreeFraction = (World::OWNER_GHOR_BIT | World::OWNER_MYKO_BIT | World::OWNER_TAER_BIT);
        _GameShell->SelectedFraction = World::OWNER_RESIST_BIT;
    }
    else if ( !(CoopFlowNet::SessionKept() && _GameShell->netSelMode == UserData::NETSCREEN_INSESSION) )   // a kept co-op
    {                                                                                                   // session stays
        _GameShell->yw_netcleanup();
        _GameShell->netSelMode = UserData::NETSCREEN_MODE_SELECT;
    }

    _GameShell->netSel = -1;

    if ( _GameShell->p_YW->_preferences & World::PREF_CDMUSICDISABLE )
    {
        SFXEngine::SFXe.StopMusicTrack();
        SFXEngine::SFXe.SetMusicTrack(_GameShell->shelltrack, _GameShell->shelltrack__adv.min_delay, _GameShell->shelltrack__adv.max_delay);
        SFXEngine::SFXe.PlayMusicTrack();
    }

    return true;
}


void NC_STACK_ypaworld::CloseGameShell()
{
    if ( _GameShell->HasInited )
    {       
        if ( _GameShell->confirm_button )
        {
            _GameShell->confirm_button->HideScreen();
            _GameShell->confirm_button->Delete();
        }
        _GameShell->confirm_button = NULL;

        if ( _GameShell->sub_bar_button )
        {
            _GameShell->sub_bar_button->HideScreen();
            _GameShell->sub_bar_button->Delete();
        }
        _GameShell->sub_bar_button = NULL;

        if ( _GameShell->titel_button )
        {
            _GameShell->titel_button->HideScreen();
            _GameShell->titel_button->Delete();
        }
        _GameShell->titel_button = NULL;

        if ( _GameShell->button_input_button )
        {
            if ( _GameShell->input_listview.IsOpen() )
                _GameShell->p_YW->GuiWinClose( &_GameShell->input_listview );
            _GameShell->input_listview.Free();

            _GameShell->button_input_button->HideScreen();
            _GameShell->button_input_button->Delete();
            _GameShell->button_input_button = NULL;
        }

        if ( _GameShell->video_button )
        {
            if ( _GameShell->video_listvw.IsOpen() )
                _GameShell->p_YW->GuiWinClose( &_GameShell->video_listvw );
            _GameShell->video_listvw.Free();

            if ( _GameShell->d3d_listvw.IsOpen() )
                _GameShell->p_YW->GuiWinClose( &_GameShell->d3d_listvw );
            _GameShell->d3d_listvw.Free();

            _GameShell->video_button->HideScreen();
            _GameShell->video_button->Delete();
            _GameShell->video_button = NULL;
        }
        if ( _GameShell->gfxadv_button )
        {
            _GameShell->gfxadv_button->HideScreen();
            _GameShell->gfxadv_button->Delete();
            _GameShell->gfxadv_button = NULL;
        }

        if ( _GameShell->disk_button )
        {
            if ( _GameShell->disk_listvw.IsOpen() )
                _GameShell->p_YW->GuiWinClose( &_GameShell->disk_listvw );
            _GameShell->disk_listvw.Free();

            _GameShell->disk_button->HideScreen();
            _GameShell->disk_button->Delete();
            _GameShell->disk_button = NULL;
        }

        if ( _GameShell->locale_button )
        {
            if ( _GameShell->local_listvw.IsOpen() )
                _GameShell->p_YW->GuiWinClose( &_GameShell->local_listvw );
            _GameShell->local_listvw.Free();

            _GameShell->locale_button->HideScreen();
            _GameShell->locale_button->Delete();
            _GameShell->locale_button = NULL;
        }

        if ( _GameShell->about_button )
        {
            _GameShell->about_button->HideScreen();
            _GameShell->about_button->Delete();
            _GameShell->about_button = NULL;
        }

        if ( _GameShell->network_button )
        {
            if ( _GameShell->network_listvw.IsOpen() )
                _GameShell->p_YW->GuiWinClose( &_GameShell->network_listvw );
            _GameShell->network_listvw.Free();

            _GameShell->network_button->HideScreen();
            _GameShell->network_button->Delete();
            _GameShell->network_button = NULL;
        }

        SFXEngine::SFXe.StopPlayingSounds();

        _globalMapRegions.UnloadImages();

        if ( _GameShell->EnvMode == ENVMODE_TUTORIAL || _GameShell->EnvMode == ENVMODE_SINGLEPLAY )
        {
            if ( _levelInfo.State == TLevelInfo::STATE_BRIEFING )
            {
                FreeBriefing();
            }
            else if ( _levelInfo.State == TLevelInfo::STATE_DEBRIEFING )
            {
                FreeDebrief();
            }
        }

        sb_0x44ac24(this);

        _GameShell->HasInited = false;
    }
}

//Draw bkg or briefing
void NC_STACK_ypaworld::GameShellBkgProcess()
{
    if ( _GameShell->EnvModeChanged )
        GameShellInitBkgMode(_GameShell->EnvMode);

    switch(_GameShell->EnvMode)
    {
    case ENVMODE_TUTORIAL:
    case ENVMODE_SINGLEPLAY:
        ypaworld_func158__sub4__sub1();
        break;

    case ENVMODE_TITLE:
        GameShellBlitBkg(_globalMapRegions.MenuImage);
        break;

    default:
        GameShellBlitBkg(_globalMapRegions.RolloverImage);
        break;
    }
}

// After a save that could not be written: two lines near the top of the screen for
// SaveSafety::kNoticeMs (menu and mission), so the player knows before quitting.
// A saved mission that could not be loaded after the mission was taken down: the menu comes back and says so
// for SaveSafety::kNoticeMs (drawn by yw_DrawSaveNotice when no failed-save notice is up).
static uint32_t s_loadFailedMs = 0;
static int s_loadFailedText = Locale::ADV_SAVE_DAMAGED;   // what the notice says (a refused co-op save: its reason)
void yw_NoteLoadFailed()
{
    s_loadFailedMs = SDL_GetTicks() ? SDL_GetTicks() : 1;
    s_loadFailedText = Locale::ADV_SAVE_DAMAGED;
}

// the same notice with another text (a saved co-op game refused in single player: src/coop_save_net.h)
void yw_NoteLoadRefused(int textId)
{
    s_loadFailedMs = SDL_GetTicks() ? SDL_GetTicks() : 1;
    s_loadFailedText = textId;
}

// The saving-failed notice's rectangle this frame (empty when none is up): the one place its rows are worked out, used
// by the notice itself and by the F10 card that keeps clear of it (look_switch.cpp), sampled once per frame so the
// two can never disagree at the moment the notice ends.
// (the frame counter does not advance on every screen the notice is drawn on: the answer is also renewed after 50 ms)
static int s_noticeRows = 0;
DisplayLayout::Box yw_SaveNoticeBox(NC_STACK_ypaworld *yw)
{
    static uint32_t frame = 0xffffffffu, at = 0;
    static DisplayLayout::Box box;
#ifdef __ANDROID__
    (void)yw;
    return box;   // Quest: no notice for this desktop release
#else
    const uint32_t now = SDL_GetTicks();
    if ( frame != yw->_framesElapsed || (uint32_t)(now - at) > 50 )
    {
        frame = yw->_framesElapsed;
        at = now;
        s_noticeRows = !SaveSafety::NoticeActive(now) ? 0 : (SaveSafety::QuitRetryPending(now) ? 3 : 2);
        box = DisplayFit::NoticeBox(yw->_upScreenBorder, yw->_fontH, yw->_guiTiles[15]->h, s_noticeRows, yw->_screenSize.x);
    }
    return box;
#endif
}

// The one-line damaged-save notice's rectangle (empty when it is not drawn): a card keeps clear of it.
DisplayLayout::Box yw_LoadFailedBox(NC_STACK_ypaworld *yw)
{
#ifdef __ANDROID__
    (void)yw;
    return DisplayLayout::Box();
#else
    if ( !s_loadFailedMs || (uint32_t)(SDL_GetTicks() - s_loadFailedMs) >= SaveSafety::kNoticeMs || yw_SaveNoticeBox(yw).h > 0 )
        return DisplayLayout::Box();
    const std::string t = Locale::Text::Advanced(s_loadFailedText);
    const int tw = GFX::Engine.TextWidth(t);
    const int w = std::min((int)yw->_screenSize.x, tw >= 0 ? tw : (int)yw->_guiTiles[15]->GetWidth(t));
    return DisplayLayout::Box((yw->_screenSize.x - w) / 2, yw->_upScreenBorder + yw->_fontH * 2, w, yw->_guiTiles[15]->h);
#endif
}

void yw_DrawSaveNotice(NC_STACK_ypaworld *yw)
{
#ifdef __ANDROID__
    return;   // Quest: unchanged for this desktop release
#endif
    const DisplayLayout::Box notice = yw_SaveNoticeBox(yw);
    if ( notice.h <= 0 )
    {
        if ( s_loadFailedMs && (uint32_t)(SDL_GetTicks() - s_loadFailedMs) < SaveSafety::kNoticeMs )
        {
            CmdStream lb;
            lb.reserve(512);
            FontUA::select_tileset(&lb, 15);
            FontUA::set_xpos(&lb, 0);
            FontUA::set_ypos(&lb, yw->_upScreenBorder + yw->_fontH * 2);
            FontUA::set_txtColor(&lb, 255, 96, 64);
            FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &lb, Locale::Text::Advanced(s_loadFailedText), yw->_screenSize.x);
            FontUA::set_end(&lb);
            GFX::Engine.ProcessDrawSeq(lb);
        }
        return;
    }

    CmdStream buf;
    buf.reserve(1024);

    FontUA::select_tileset(&buf, 15);
    FontUA::set_xpos(&buf, 0);
    FontUA::set_ypos(&buf, notice.y);
    FontUA::set_txtColor(&buf, 255, 96, 64);
    // the first line says why (save_safety.h: the step the last write stopped at)
    const SaveSafety::NoticeReason why = SaveSafety::ReasonFor(SaveSafety::LastFailStage(), 0);
    const int line1 = why == SaveSafety::REASON_DISK_FULL ? Locale::ADV_SAVEFULL :
                      (why == SaveSafety::REASON_IN_USE ? Locale::ADV_SAVEBUSY : Locale::ADV_SAVEFAILED);
    FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf, Locale::Text::Advanced(line1), yw->_screenSize.x);
    FontUA::next_line(&buf);
    FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf, Locale::Text::Advanced(Locale::ADV_SAVEFAILED2), yw->_screenSize.x);
    if ( s_noticeRows >= 3 )   // the third row: the quit-again line (yw_SaveNoticeBox)
    {
        FontUA::next_line(&buf);
        FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf, Locale::Text::Advanced(Locale::ADV_QUITAGAIN), yw->_screenSize.x);
    }
    FontUA::set_end(&buf);

    GFX::Engine.ProcessDrawSeq(buf);
}

void yw_NoteTooltipBox(const DisplayLayout::Box &b); // yw_game_ui.cpp

void draw_tooltip(NC_STACK_ypaworld *yw, bool keyboardHint)
{
    // The idle pointer hides before a keyboard entry hint has finished.
    if ( yw->_mouseGrabbed || (yw->_toolTipId && (keyboardHint || !yw->_mouseCursorHidden)) )
    {
        int v15 = -(yw->_fontH + yw->_downScreenBorder + yw->_fontH / 4);
        std::string v2;
        
        if ( yw->_toolTipHotKeyId != -1 )
        {
            int16_t keycode = Input::Engine.GetHotKey(yw->_toolTipHotKeyId);

            if ( keycode != Input::KC_NONE )
            {
                if ( yw->_GameShell && !Input::Engine.KeyTitle.at(keycode).empty())
                {
                    v2 = fmt::sprintf("[%s]", Input::Engine.KeyTitle.at(keycode));
                    v15 = -(yw->_downScreenBorder + 2 * yw->_fontH + yw->_fontH / 4);
                }
            }
        }

        CmdStream buf;
        buf.reserve(1024);

        FontUA::select_tileset(&buf, 15);
        FontUA::set_xpos(&buf, 0);
        FontUA::set_ypos(&buf, v15);

        if ( !v2.empty() )
        {
            FontUA::set_txtColor(&buf, yw->_iniColors[61].r, yw->_iniColors[61].g, yw->_iniColors[61].b);

            FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf, v2.c_str(), yw->_screenSize.x);

            FontUA::next_line(&buf);
        }

        FontUA::set_txtColor(&buf, yw->_iniColors[63].r, yw->_iniColors[63].g, yw->_iniColors[63].b);

        FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf,  yw->GetTooltipString() , yw->_screenSize.x);

        FontUA::set_end(&buf);

        if ( Newcomer::Active() || LookSwitch::HintVisible() )
        {
            // where the line(s) went (the cards keep clear of them): centred, from v15 up from the bottom
            auto width = [yw](const std::string &t) {
                const int tw = GFX::Engine.TextWidth(t);
                return tw >= 0 ? tw : (int)yw->_guiTiles[15]->GetWidth(t);
            };
            const int w = std::min((int)yw->_screenSize.x, std::max(width(yw->GetTooltipString()), v2.empty() ? 0 : width(v2)));
            const int rows = v2.empty() ? 1 : 2;
            yw_NoteTooltipBox(DisplayLayout::Box((yw->_screenSize.x - w) / 2, yw->_screenSize.y + v15, w, rows * yw->_fontH));
        }

        GFX::Engine.ProcessDrawSeq(buf);
    }
    
    yw->_toolTipHotKeyId = -1;
    yw->_toolTipId = 0;
}

//Make screenshot
void sub_4476AC(NC_STACK_ypaworld *yw)
{
    GFX::Engine.SaveScreenshot(fmt::sprintf("env:snaps/f_%04d", yw->_screenShotCount));
    
    yw->_screenShotCount++;
}

//FIXME
int PrevMouseX = 0;
int PrevMouseY = 0;

bool NC_STACK_ypaworld::IsAnyInput(TInputState *struc)
{
    bool click = (struc->ClickInf.flag & ~TClickBoxInf::FLAG_OK);
    bool mousemove = struc->ClickInf.move.ScreenPos.x != PrevMouseX || PrevMouseY != struc->ClickInf.move.ScreenPos.y;

    PrevMouseX = struc->ClickInf.move.ScreenPos.x;
    PrevMouseY = struc->ClickInf.move.ScreenPos.y;

    return struc->KbdLastDown != Input::KC_NONE || struc->KbdLastHit != Input::KC_NONE || struc->HotKeyID >= 0 || click || mousemove;
}

void NC_STACK_ypaworld::ProcessGameShell()
{
    _GameShell->envAction.action = EnvAction::ACTION_NONE;

    SFXEngine::SFXe.sub_423EFC(_GameShell->DTime, vec3d(0.0), vec3d(0.0), mat3x3::Ident());

    GFX::Engine.BeginFrame();

    int oldMode = _GameShell->EnvMode;
    _GameShell->EnvModeChanged = false;

    _GameShell->GameShellUiHandleInput();

    if ( oldMode != _GameShell->EnvMode || _GameShell->DevEnvModePending )
        _GameShell->EnvModeChanged = true;
    _GameShell->DevEnvModePending = false;

    GameShellBkgProcess();

    draw_tooltip(this);
    yw_DrawSaveNotice(this);

    ypaworld_func158__sub3(this, _GameShell);

    if ( _isNetGame )
    {
        _netFlushTimer -= _GameShell->DTime;
        if ( _netFlushTimer <= 0 )
        {
            _netDriver->FlushBroadcastBuffer();

            _netFlushTimer = 100;
        }
    }

    SFXEngine::SFXe.UpdateSoundCarrier(&_GameShell->samples1_info);

    SFXEngine::SFXe.sb_0x424c74();
    
    ReportBox::Draw(this); // Send Feedback (src/report_box.h): over the menu screen's buttons; nothing unless open
#ifdef UA_TEST_HOOKS
    CoopPage::ShotAid(this); // UA_COOP_SHOT: screenshots of menu frames (src/coop_page.h)
#endif

    GFX::Engine.EndFrame();

    
    if ( sub_449678(_GameShell->Input, Input::KC_NUMMUL) )
        sub_4476AC(this);

    if ( _GameShell->netSelMode == UserData::NETSCREEN_INSESSION )
    {
        yw_CheckCRCs(this);
    }

    // the report box open or a question on screen: the player is busy, no demo (it rebuilds the shell, and a question
    // left behind would be gone from the screen while it still takes the title's input; src/title_boxes.h)
    if ( IsAnyInput(_GameShell->Input) || TitleBoxes::DemoHeld(_GameShell->confirmMode, ReportBox::IsOpen()) )
        _GameShell->lastInputEvent = _GameShell->GlobalTime;

    if ( (_GameShell->GlobalTime - _GameShell->lastInputEvent) > World::CVDemoWait && _GameShell->EnvMode == ENVMODE_TITLE )
        _GameShell->envAction.action = EnvAction::ACTION_REPLAY;

    _GameShell->GameIsOver = false;

    if ( !_helpURL.empty() )
    {
        const std::string v22 = _helpURL;
        ypaworld_func185(&v22);

        _helpURL.clear();
    }
}


// A quiet entry (src/coop_tactical.h: a shared guest's station message that arrived late or during a shared pause): its
// lines go into the message log only: no line over the play view, no voice, not the last sender (no blinking mark, no
// "last message" jump to it), its time the previous entry's (no blink window moves), never written over by the next
// low-priority message
static void yw_LogQuiet(NC_STACK_ypaworld *yw, const std::string &txt)
{
    size_t at = 0;
    while ( at < txt.size() )
    {
        const size_t nl = txt.find('\n', at);
        const size_t len = (nl == std::string::npos ? txt.size() : nl) - at;
        if ( len )
        {
            const int when = info_log.msgs[info_log.field_24C].field_4;
            info_log.msg_count++;
            if ( info_log.msg_count >= 64 )
                info_log.msg_count = 0;
            if ( info_log.field_254 == info_log.msg_count )
            {
                info_log.field_254++;
                if ( info_log.field_254 >= 64 )
                    info_log.field_254 = 0;
            }
            if ( ++info_log.numEntries > 64 )
                info_log.numEntries = 64;
            inflog_msg *m = &info_log.msgs[info_log.msg_count];
            m->id = 0;
            m->field_4 = when;
            m->field_8 = 0;
            const size_t n = std::min(len, sizeof(m->txt) - 1);
            memcpy(m->txt, txt.data() + at, n);
            m->txt[n] = 0;
            info_log.field_24C = info_log.msg_count;
            info_log.field_250 = 100;
#ifdef UA_TEST_HOOKS
            printf("[TAC] t=%u quiet log line: %s\n", yw->_timeStamp, m->txt);
            fflush(stdout);
#endif
        }
        if ( nl == std::string::npos )
            break;
        at = nl + 1;
    }
    (void)yw;
}

void NC_STACK_ypaworld::ypaworld_func159(yw_arg159 *arg)
{
    if ( arg->logOnly )
    {
        yw_LogQuiet(this, arg->txt);
        return;
    }

    // UA_RADIO=1 only: this is the engine's single chokepoint for "something
    // noteworthy happened", so one hook here covers every event the game
    // already considers radio-worthy. No-op when the variable is unset.
    Radio::NotifyEvent(this, arg);
    Newcomer::NoteEvent(this, arg->MsgID, arg->unit); // beginner tip cards: read only, inert unless they run
#ifdef UA_VR_ENABLED
    VRRadio::NoteEvent(this, arg); // directional radio (place + type of the event)
#endif

    if ( arg->MsgID )
        VoiceMessagePlayMsg(arg->unit, arg->Priority, arg->MsgID);

    if ( arg->unit )
        info_log.field_255C = arg->unit->_gid;
    else
        info_log.field_255C = 0;

    info_log.field_2560 = _timeStamp;
    info_log.field_2564 = arg->MsgID;

    if ( !arg->txt.empty() )
    {
        inflog_msg *v6;

        if ( info_log.field_250 >= 5 )
        {
            info_log.msg_count++;

            if ( info_log.msg_count >= 64 )
                info_log.msg_count = 0;

            if ( info_log.field_254 == info_log.msg_count )
            {
                info_log.field_254++;

                if ( info_log.field_254 >= 64 )
                    info_log.field_254 = 0;
            }

            info_log.numEntries++;;

            if ( info_log.numEntries > 64 )
                info_log.numEntries = 64;

            v6 = &info_log.msgs[info_log.msg_count];

            info_log.field_24C = info_log.msg_count;
        }
        else
        {
            info_log.msg_count = info_log.field_24C;

            v6 = &info_log.msgs[info_log.field_24C];
        }

        info_log.field_256C = 5000;
        info_log.field_2568 = 1;
        info_log.field_250 = arg->Priority;

        if ( arg->unit )
            v6->id = arg->unit->_gid;
        else
            v6->id = 0;

        v6->field_8 = 7000;
        v6->field_4 = _timeStamp;

        const char *v5 = arg->txt.c_str();

        int v10 = 0;

        while ( *v5 )
        {
            if ( *v5 == '\n' )
            {
                v6->txt[v10] = 0;

                v10 = 0;

                info_log.msg_count++;

                if ( info_log.msg_count >= 64 )
                    info_log.msg_count = 0;

                if ( info_log.field_254 == info_log.msg_count )
                {
                    info_log.field_254++;

                    if ( info_log.field_254 >= 64 )
                        info_log.field_254 = 0;
                }

                info_log.numEntries++;

                if ( info_log.numEntries > 64 )
                    info_log.numEntries = 64;

                info_log.field_256C += 5000;
                info_log.field_2568++;

                v6 = &info_log.msgs[ info_log.msg_count ];

                if ( arg->unit )
                    v6->id = arg->unit->_gid;
                else
                    v6->id = 0;

                v6->field_8 = 7000;
                v6->field_4 = 0;
            }
            else if ( v10 < 125 )
            {
                v6->txt[v10] = *v5;
                v10++;
            }

            v5++;
        }

        v6->txt[v10] = 0;

        info_log.firstShownEntries = info_log.numEntries - info_log.shownEntries;

        if ( info_log.firstShownEntries < 0 )
            info_log.firstShownEntries = 0;
    }
}


void NC_STACK_ypaworld::ypaworld_func160(void *arg)
{
    dprintf("MAKE ME %s\n","ypaworld_func160");
}

// Load Level
size_t NC_STACK_ypaworld::ypaworld_func161(yw_arg161 *arg)
{
    int ok = 0;
    TLevelDescription mapp;
    
    _particles.Clear();

    Perf::LevelLoadBegin(arg->lvlID);

    if ( LevelCommonLoader(&mapp, arg->lvlID, arg->field_4) )
    {
        if ( LoadTypeMap(mapp.TypStr) )
        {
            if ( LoadOwnerMap( mapp.OwnStr) )
            {
                if ( LoadHightMap(mapp.HgtStr) )
                {
                    if ( yw_createRobos(mapp.Robos) )
                    {
                        if ( LoadBlgMap(mapp.BlgStr) )
                        {
                            if ( _levelInfo.Mode != 1 )
                            {
                                yw_InitSquads(mapp.Squads);
                                // a skirmish starts with the chosen stations only: the campaign's carried units stay
                                // in the campaign (their records come back with the pre-mission copy) (skirmish.h)
                                // (and none without a player station: a damaged mission whose station could not be made; the
                                // caller refuses such a mission)
                                if ( !Skirmish::Active() && _userRobo )
                                    InitBuddies();

                                for (int yy = 0; yy < _mapSize.y; yy++)
                                {
                                    for (int xx = 0; xx < _mapSize.x; xx++)
                                    {
                                        CellCheckHealth(&_cells(xx, yy), World::OWNER_RECALC, NULL);
                                    }
                                }

                                yw_InitTechUpgradeBuildings();
                                InitGates();
                                InitSuperItems();
                                UpdatePowerEnergy();
                            }
                            
                            PrepareAllFillers();

                            if ( sb_0x451034(this) )
                                ok = 1;
                        }
                    }
                }
            }
        }
    }

    Perf::LevelLoadEnd(arg->lvlID, ok != 0);

#ifdef UA_VR_ENABLED
    if ( ok && VR::Active() )
    {
        const uint32_t ip = InputPrefs();
        fprintf(stderr, "UAVR input: level %d profile joystick %s altjoystick %s -> controls joystick %s altjoystick %s\n",
                arg->lvlID, (_preferences & World::PREF_JOYDISABLE) ? "no" : "yes", (_preferences & World::PREF_ALTJOYSTICK) ? "yes" : "no",
                (ip & World::PREF_JOYDISABLE) ? "no" : "yes", (ip & World::PREF_ALTJOYSTICK) ? "yes" : "no");
    }
#endif

    // Performance: unit census (vehicle id -> visproto index of vp_normal), so
    // stress configs can target the unit types that are really in the level.
    if ( ok && Perf::On() )
    {
        std::map<int, int> perType;
        int total = 0;
        std::function<void(NC_STACK_ypabact *)> walk = [&](NC_STACK_ypabact *b)
        {
            if ( !b )
                return;
            total++;
            perType[b->_vehicleID]++;
            for ( NC_STACK_ypabact *k : b->GetKidList() )
                walk(k);
        };
        for ( NC_STACK_ypabact *b : _unitsList )
            walk(b);
        std::string line;
        for ( auto &kv : perType )
        {
            int vp = (kv.first >= 0 && kv.first < (int)_vhclProtos.size()) ? _vhclProtos[kv.first].vp_normal : -1;
            line += fmt::sprintf(" %d:vp%d:x%d", kv.first, vp, kv.second);
        }
        Perf::Log("perf: level %d units %d types %d |%s\n", arg->lvlID, total, (int)perType.size(), line.c_str());
    }

    if ( !ok )
    {
        printf("Load level not OK\n");
        DeleteLevel();
    }

    return ok;
}


size_t NC_STACK_ypaworld::ypaworld_func162(const std::string &fname)
{
    _replayPlayer = new TGameRecorder();

    if ( !_replayPlayer )
        return 0;

    TGameRecorder *repl = _replayPlayer;

    repl->filename = fname;
    _timeStamp = 0;

    if ( !recorder_open_replay(repl) )
        return 0;

    while ( repl->mfile.parse() != IFFile::IFF_ERR_EOC )
    {
        const IFFile::Context &v13 = repl->mfile.GetCurrentChunk();

        if ( v13.Is(TAG_SINF) )
        {
            repl->seqn = repl->mfile.readU16L();
            repl->level_id = repl->mfile.readU16L();
            repl->mfile.parse();
        }
        else if ( v13.Is(TAG_FORM, TAG_FRAM) )
        {
            repl->field_74++;
            repl->mfile.skipChunk();
        }
        else
        {
            repl->mfile.skipChunk();
        }        
    }

    
    repl->mfile.close();

    yw_arg161 arg161;
    arg161.field_4 = 1;
    arg161.lvlID = repl->level_id;

    if ( !ypaworld_func161(&arg161) )
        return 0;

    if ( !recorder_create_camera() )
    {
        ypa_log_out("PLAYER ERROR: could not create virtual camera!\n");
        ypaworld_func164();

        return 0;
    }

    repl->field_44 = vec3d(0.0, 0.0, 0.0);
    repl->rotation_matrix = mat3x3::Ident();

    if ( !recorder_go_to_frame(repl, 0) )
    {
        ypa_log_out("PLAYER ERROR: could not position on 1st frame!\n");
        ypaworld_func164();
        return 0;
    }

    yw_arg165 arg165;

    arg165.field_0 = 2;
    arg165.frame = 0;
    ypaworld_func165(&arg165);

    arg165.field_0 = 20;
    arg165.frame = 0;
    ypaworld_func165(&arg165);

    return 1;
}


void NC_STACK_ypaworld::ypaworld_func163(base_64arg *arg)
{
    TGameRecorder *repl = _replayPlayer;
    uint32_t v33 = profiler_begin();

    _framesElapsed++;
    _updateMessage.user_action = World::DOACTION_0;
    _updateMessage.gTime = arg->TimeStamp;
    _updateMessage.frameTime = arg->DTime;
    _updateMessage.units_count = 0;
    _updateMessage.inpt = arg->field_8;
    _FPS = 1024 / arg->DTime;

    _profileVals[PFID_FPS] = _FPS;

    GFX::Engine.BeginFrame();

    /*_win3d->setRSTR_BGpen(0);

    _win3d->raster_func192(NULL);*/

    sub_4C40AC();

    _guiVisor.field_0 = 0;
    _guiVisor.field_4 = 0;

    if ( repl->field_7C != 1 )
        ypaworld_func163__sub1(repl, arg->DTime);

    CameraPrepareRender(repl, _userUnit, arg->field_8);

    vec3d a3a = _userUnit->_fly_dir * _userUnit->_fly_dir_length;

    SFXEngine::SFXe.sub_423EFC(arg->DTime, _userUnit->_position, a3a, _userUnit->_rotation);

    for ( NC_STACK_ypabact* &bct : _userUnit->_kidList )
    {
        bct->_tForm.Pos = bct->_position;

        bct->_tForm.SclRot = bct->_rotation.Transpose();

        bct->_soundcarrier.Position = bct->_position;

        bct->_soundcarrier.Vector = bct->_fly_dir * bct->_fly_dir_length;

        SFXEngine::SFXe.UpdateSoundCarrier(&bct->_soundcarrier);
    }

    const mat3x3 &v25 = SFXEngine::SFXe.sb_0x424c74();
    TF::TForm3D *v26 = TF::Engine.GetViewPoint();

    v26->SclRot = v25 * v26->SclRot;

    uint32_t v28 = profiler_begin();

    RenderGame(arg, 0);

    debug_info_draw(arg->field_8);
    yw_DrawSaveNotice(this);
    ReportBox::Draw(this);

    GFX::Engine.EndFrame();

    _profileVals[PFID_UPDATETIME] = profiler_end(v28);

    sb_0x447720(this, arg->field_8);

    _profileVals[PFID_FRAMETIME] = profiler_end(v33);
    _profileVals[PFID_POLYGONS] = _polysDraw;

    ProfileCalcValues();
}



void NC_STACK_ypaworld::ypaworld_func164()
{
    if ( _replayPlayer )
    {
        _replayPlayer->mfile.close();

        DeleteLevel();

        delete _replayPlayer;
        _replayPlayer = NULL;
    }
}


void NC_STACK_ypaworld::ypaworld_func165(yw_arg165 *arg)
{
    TGameRecorder *repl = _replayPlayer;

    if ( (repl->field_80 == 18 || repl->field_80 == 19 || repl->field_80 == 20) && (arg->field_0 == 16 || arg->field_0 == 17) )
    {
        repl->field_44 = _userUnit->_position;
        repl->rotation_matrix = _userUnit->_rotation;
    }

    if ( arg->field_0 == 1 || arg->field_0 == 2 )
    {
        repl->field_7C = arg->field_0;
    }
    else if ( arg->field_0 == 3 )
    {
        recorder_go_to_frame(repl, arg->frame);
    }
    else if ( arg->field_0 == 4 )
    {
        recorder_go_to_frame(repl, repl->frame_id + 1);
    }
    else if ( arg->field_0 == 5 )
    {
        recorder_go_to_frame(repl, repl->frame_id - 1);
    }
    else if ( arg->field_0 == 7 )
    {
        recorder_go_to_frame(repl, repl->frame_id + arg->frame);
    }
    else if ( arg->field_0 == 16 || arg->field_0 == 17 )
    {
        repl->field_84 = 0;
        repl->field_80 = arg->field_0;
    }
    else if ( arg->field_0 == 18 || arg->field_0 == 19 || arg->field_0 == 20 )
    {
        repl->field_80 = arg->field_0;
        repl->field_84 = arg->frame;

        repl->field_44 = vec3d(0.0, 0.0, 0.0);
        repl->rotation_matrix = mat3x3::Ident();
    }
    else
    {
        repl->field_7C = 1;
    }
}

size_t NC_STACK_ypaworld::ypaworld_func166(const std::string &langname)
{
    Locale::Text::SetLangDefault();
    
    Locale::Text::SetLocaleName(langname);

    // a missing, empty or unusable catalogue: the defaults, texts AND font (a failed language switch used to
    // keep the previous language's font with the English texts)
    const bool loaded = Locale::Text::LngFileLoad( fmt::sprintf("locale:%s.lng", langname) );
    if ( !loaded )
    {
        Locale::Text::SetLangDefault();
        fmt::printf("locale: %s not usable - the built-in English texts and font\n", langname);
    }
    if ( Locale::Text::BuiltinCode()[0] )
        fmt::printf("locale: %s, built-in translations: %s\n", langname, Locale::Text::BuiltinCode());
    
    std::string fontStr;

    if ( _screenSize.x >= 512 )
        fontStr = Locale::Text::Font();
    else
        fontStr = Locale::Text::SmallFont();

    // UI graphics modern style (UISTYLE 1, UI >= 2): the OFL face Rajdhani SemiBold
    // (fonts/), slightly larger - it is narrow - when it is installed. Rajdhani has
    // Latin letters only: a language with a character it lacks (Russian, Japanese)
    // keeps the language's own 1998 font, or every label would be empty boxes.
    if ( HDTex::UiLevel() >= 2 && HDTex::UiStyle() == 1 )
    {
        std::vector<std::string> sp = Stok::Split(fontStr, ",");
        int h = (sp.size() > 1 && !sp[1].empty()) ? std::stoi(sp[1]) : 12;
        h = h + (h + 3) / 5;
        if ( HDTex::UiRoot() != "hd-textures/" )   // the release's own UI packs (UA_UI_DIR) carry the font
            System::AddFontDir(HDTex::UiRoot() + "fonts");
        if ( TTF_Font *t = System::LoadFont("Rajdhani SemiBold", h) )
        {
            uint32_t missing = 0;
            // the .lng and the port's built-in translations of the same language (builtin.h)
            auto has = [t](uint32_t cp) { return TTF_GlyphIsProvided32(t, cp) != 0; };
            const bool covers = UiFontCover::Covers(Locale::Text::All(), has, &missing) &&
                                UiFontCover::Covers(Locale::Text::Builtins(), has, &missing);
            TTF_CloseFont(t);
            if ( covers )
            {
                fontStr = fmt::sprintf("Rajdhani SemiBold,%d", h);
                fmt::printf("ui-modern: UI font %s\n", fontStr);
            }
            else
                fmt::printf("ui-modern: Rajdhani has no U+%04X (language %s) - keeping the language's font %s\n",
                            missing, langname, fontStr);
        }
    }

    GFX::Engine.LoadFontByDescr(fontStr);
    Gui::UA::LoadFont(fontStr);

    return loaded ? 1 : 0;
}


// Update menu values
void NC_STACK_ypaworld::UpdateGameShell()
{
    if ( _GameShell->diskListActiveElement )
    {
        _GameShell->disk_listvw.PosOnSelected(_GameShell->diskListActiveElement - 1);

        NC_STACK_button::button_66arg v18;
        v18.field_4 = 1;
        v18.butID = 1101;
        _GameShell->disk_button->Enable(&v18);

        v18.butID = 1102;
        _GameShell->disk_button->Enable(&v18);

        v18.butID = 1103;
        _GameShell->disk_button->Enable(&v18);
    }
    else
    {
        NC_STACK_button::button_66arg v18;
        v18.field_4 = 1;
        v18.butID = 1101;
        _GameShell->disk_button->Disable(&v18);

        v18.butID = 1102;
        _GameShell->disk_button->Disable(&v18);

        v18.butID = 1103;
        _GameShell->disk_button->Disable(&v18);
    }

    NC_STACK_button::button_66arg v16;
    v16.butID = 1151;
    v16.field_4 = ((_GameShell->soundFlags & World::SF_INVERTLR) == 0) + 1;

    _GameShell->video_button->SetState(&v16);


    v16.butID = 1150;
    v16.field_4 = ((_GameShell->GFXFlags & World::GFX_FLAG_16BITTEXTURE) == 0) + 1;
    _GameShell->video_button->SetState(&v16);

    v16.field_4 = ((_GameShell->soundFlags & World::SF_CDSOUND) == 0) + 1;
    v16.butID = 1164;
    _GameShell->video_button->SetState(&v16);

    NC_STACK_button::Slider *tmp = _GameShell->video_button->GetSliderData(1152);
    tmp->value = _GameShell->soundVolume;

    _GameShell->video_button->Refresh(1152);

    tmp = _GameShell->video_button->GetSliderData(1154);
    tmp->value = _GameShell->musicVolume;

    _GameShell->video_button->Refresh(1154);

    v16.butID = 1163;
    v16.field_4 = (_GameShell->enemyIndicator == 0) + 1;
    _GameShell->video_button->SetState(&v16);

    v16.butID = 1157;
    v16.field_4 = ((_GameShell->GFXFlags & World::GFX_FLAG_FARVIEW) == 0) + 1;
    _GameShell->video_button->SetState(&v16);

    v16.field_4 = ((_GameShell->GFXFlags & World::GFX_FLAG_SKYRENDER) == 0) + 1;
    v16.butID = 1160;
    _GameShell->video_button->SetState(&v16);

    v16.butID = 1173;
    v16.field_4 = (!GfxSettings::VideosHd((_GameShell->p_YW->_preferences & World::PREF_MOVIEHD) != 0)) + 1; // what plays (the look rules)
    _GameShell->video_button->SetState(&v16);

    v16.butID = 1174;
    v16.field_4 = ((_GameShell->p_YW->_preferences & World::PREF_MOVIEFILL) == 0) + 1;
    _GameShell->video_button->SetState(&v16);

    v16.butID = 1175;
    v16.field_4 = ((_GameShell->p_YW->_preferences & World::PREF_WALLSIG) == 0) + 1;
    _GameShell->video_button->SetState(&v16);

    v16.butID = 1165;
    v16.field_4 = ((_GameShell->GFXFlags & World::GFX_FLAG_SOFTMOUSE) == 0) + 1;
    _GameShell->video_button->SetState(&v16);

    v16.butID = 1166;
    v16.field_4 = (!_GameShell->IsWindowedFlag()) + 1;
    _GameShell->video_button->SetState(&v16);

    _GameShell->video_button->SetText(1156, yw_ShellResCaption(_GameShell->p_YW->_gfxMode));

    tmp = _GameShell->video_button->GetSliderData(1159);
    tmp->value = _GameShell->fxnumber;

    _GameShell->video_button->Refresh(1159);
#ifdef UA_VR_ENABLED
    if ( NC_STACK_button::Slider *vrSl = _GameShell->video_button->GetSliderData(1177) )
    {
        vrSl->value = VR::ComfortVignettePercent(); // profile just loaded
        _GameShell->video_button->Refresh(1177);
    }
    if ( VR::Active() )
    {
        _GameShell->video_button->SetText(1178, VR::CockpitShellsOn() ? "COCKPIT: ON" : "COCKPIT: OFF (PANEL)");
        VRRefreshControlRows(_GameShell->video_button); // rows: profile just loaded
    }
#endif

    _GameShell->RefreshInputControls();

    if ( _GameShell->inpListActiveElement )
    {
        int v7 = _GameShell->inpListActiveElement - 1;
        int v8 = _GameShell->input_listview.maxShownEntries + _GameShell->input_listview.firstShownEntries;

        if ( v7 >= _GameShell->input_listview.firstShownEntries && v7 < v8 )
        {
            if ( v8 > _GameShell->input_listview.numEntries )
                _GameShell->input_listview.firstShownEntries = _GameShell->input_listview.numEntries - _GameShell->input_listview.maxShownEntries;

            if ( _GameShell->input_listview.firstShownEntries < 0 )
                _GameShell->input_listview.firstShownEntries = 0;
        }
        else if ( _GameShell->input_listview.numEntries - v7 <= _GameShell->input_listview.maxShownEntries )
        {
            _GameShell->input_listview.firstShownEntries = _GameShell->input_listview.numEntries - _GameShell->input_listview.maxShownEntries;
        }
        else
        {
            _GameShell->input_listview.firstShownEntries = v7;
        }
    }
}


size_t NC_STACK_ypaworld::ypaworld_func168(NC_STACK_ypabact *bact)
{
    if ( bact->_bact_type == BACT_TYPES_GUN || bact->_bact_type == BACT_TYPES_MISSLE )
        return 1;

    if ( bact->_owner == _userRobo->_owner )
    {
        if ( bact->_pSector->PurposeType == cellArea::PT_GATEOPENED )
        {
            if ( _userRobo == bact )
            {
                _levelInfo.State = TLevelInfo::STATE_COMPLETED;
                _levelInfo.GateCompleteID = bact->_pSector->PurposeIndex;
            }
            else
            {
                _beamEnergyCurrent += (bact->_energy_max + 99) / 100;

                if ( _beamEnergyCurrent <= _beamEnergyCapacity )
                    _levelInfo.Buddies.push_back( TMapBuddy( bact->_commandID, bact->_vehicleID, bact->_energy ) );
                else
                    return 0;
            }
        }
    }
    return 1;
}

int NC_STACK_ypaworld::LoadingParseSaveFile(const std::string &filename)
{
    int lvlnum;
    ScriptParser::HandlersList parsers
    {
        new World::Parsers::UserParser(this),
        new World::Parsers::SaveRoboParser(this),
        new World::Parsers::SaveSquadParser(this), // commander and units
        new World::Parsers::SaveGemParser(this),
        new World::Parsers::VhclProtoParser(this),
        new World::Parsers::WeaponProtoParser(this),
        new World::Parsers::BuildProtoParser(this),
        new World::Parsers::SaveExtraViewParser(this),
        new World::Parsers::SaveKwFactorParser(this),
        new World::Parsers::SaveGlobalsParser(this),
        new World::Parsers::SaveOwnerMapParser(this),
        new World::Parsers::SaveBuildingMapParser(this),
        new World::Parsers::SaveEnergyMapParser(this),
        new World::Parsers::SaveLevelNumParser(this, &lvlnum),
        new World::Parsers::LevelStatusParser(this, true),
        new World::Parsers::SaveHistoryParser(this),
        new World::Parsers::SaveMasksParser(this),
        new World::Parsers::SaveSuperBombParser(this),
    };
    
    if (World::IsModsAllow(false))
        parsers.push_back( new World::Parsers::SaveLuaScriptParser(this) );

    // a saved game: no included files, a number that cannot be read is an error (no message box)
    World::Parsers::SaveBact::ResetLoadState();
    return ParseSaveSource(filename, parsers, ScriptParser::FLAG_NO_SCOPE_SKIP | ScriptParser::FLAG_NO_INCLUDE |
                                   ScriptParser::FLAG_STRICT_NUMBERS);
}

// the save file, or the bytes LoadGameText gave (a CR before a LF left out, as a text-mode read leaves it)
bool NC_STACK_ypaworld::ParseSaveSource(const std::string &saveFile, ScriptParser::HandlersList &parsers, int flags)
{
    if ( !_loadSaveText )
        return ScriptParser::ParseFile(saveFile, parsers, flags);
    std::string text;
    text.reserve(_loadSaveText->size());
    for ( size_t i = 0; i < _loadSaveText->size(); i++ )
        if ( !((*_loadSaveText)[i] == '\r' && i + 1 < _loadSaveText->size() && (*_loadSaveText)[i + 1] == '\n') )
            text += (*_loadSaveText)[i];
    return ScriptParser::ParseStringList(SaveSafety::SplitLines(text), parsers, flags);
}

size_t NC_STACK_ypaworld::LoadGameText(const std::string &name, const std::string &text)
{
    _loadSaveText = &text;
    const size_t r = LoadGame(name);
    _loadSaveText = nullptr;
    return r;
}

void NC_STACK_ypaworld::LoadingUnitsRefresh()
{
    for ( NC_STACK_ypabact* &station : _unitsList )
    {
        RefreshUnitPRT(station, station, true);

        for ( NC_STACK_ypabact* &commander : station->_kidList )
        {
            RefreshUnitPRT(commander, station, false);

            for ( NC_STACK_ypabact* &slave : commander->_kidList )
                RefreshUnitPRT(slave, station, false);
        }
    }

    NC_STACK_yparobo *userRobo = dynamic_cast<NC_STACK_yparobo *>(_userRobo);
    if ( _extraViewEnable && (!userRobo || _extraViewNumber < 0 || _extraViewNumber >= (int)userRobo->_roboGuns.size()) )
        _extraViewEnable = false;   // a damaged saved game: no such gun on the Host Station

    if ( _extraViewEnable )
    {
        NC_STACK_yparobo *robo = userRobo;

        if ( robo->_roboGuns.at(_extraViewNumber).gun_obj )
        {
            robo->_roboGuns.at(_extraViewNumber).gun_obj->setBACT_viewer(true);
            robo->_roboGuns.at(_extraViewNumber).gun_obj->setBACT_inputting(true);
        }
    }
}

size_t NC_STACK_ypaworld::LoadGame(const std::string &saveFile)
{
    bool loadOK = false;

    if ( !_loadSaveText && !uaFileExist(saveFile) )
        return _loadLookSnapshot ? 0 : 1; // the look snapshot must be there; the 1998 slots keep their old meaning

    if ( saveFile.find(".sgm") != std::string::npos || saveFile.find(".SGM") != std::string::npos )
    {
        _maxReloadConst = 0;
        _maxRoboEnergy = 0;
    }

    int lvlnum = 0;
    
    ScriptParser::HandlersList parsers
    {
        new World::Parsers::SaveLevelNumParser(this, &lvlnum),
    };

    ParseSaveSource(saveFile, parsers, ScriptParser::FLAG_NO_INCLUDE | ScriptParser::FLAG_STRICT_NUMBERS);

    // a file without a level number (damaged, cut off, a 4-byte file) is not a save: building a level from
    // an unset number crashed the game
    if ( lvlnum < 1 || lvlnum > 255 )
    {
        ypa_log_out("LoadGame: %s has no valid level number (%d); not loaded\n", saveFile.c_str(), lvlnum);
        return 0;
    }

    _extraViewNumber = -1;
    _extraViewEnable = false;

    TLevelDescription mapp;
    
    _particles.Clear();

    if ( LevelCommonLoader(&mapp, lvlnum, 0) )
    {
        if ( LoadTypeMap(mapp.TypStr) )
        {
            if ( LoadOwnerMap(mapp.OwnStr) )
            {
                if ( LoadHightMap(mapp.HgtStr) )
                {
                    if ( LoadBlgMap(mapp.BlgStr) )
                        loadOK = true;
                }
            }
        }
    }

    if ( !loadOK )
    {
        DeleteLevel();
        _userRobo = NULL;
        _userUnit = NULL;
        return 0;
    }

    _levelInfo.OwnerMask = 0;
    _levelInfo.UserMask = 0;

    bact_id = 0x10000;
    dword_5A7A80 = 0;

    InitSuperItems();

    _lvlPrimevalTypeMap = _lvlTypeMap;
    _lvlPrimevalOwnMap = _lvlOwnMap;

    // A damaged saved game is refused here, whatever is wrong with it: the half-built level is taken down and
    // the caller handles the failure (the mission goes on, starts fresh or the menu comes back).
    bool parsed = false;
    try
    {
        parsed = LoadingParseSaveFile(saveFile);
    }
    catch ( const std::exception &e )
    {
        ypa_log_out("LoadGame: %s could not be read (%s)\n", saveFile.c_str(), e.what());
        parsed = false;
    }
    if ( parsed && !dynamic_cast<NC_STACK_yparobo *>(_userRobo) )
    {
        ypa_log_out("LoadGame: %s has no Host Station for the player\n", saveFile.c_str());
        parsed = false;
    }
    if ( !parsed )
    {
        ypa_log_out("LoadGame: %s is damaged; not loaded\n", saveFile.c_str());
        DeleteLevel();
        _userRobo = NULL;
        _userUnit = NULL;
        return 0;
    }

    // a training lesson saved after its question was put (the comment line SaveGame writes): not asked again. A
    // mission save only (not the look switch's snapshot, nor a restart from the mission's start)
    if ( !_loadLookSnapshot && (saveFile.find(".sgm") != std::string::npos || saveFile.find(".SGM") != std::string::npos) )
    {
        std::string text;
        if ( _loadSaveText )
            text = *_loadSaveText;
        else if ( FSMgr::FileHandle *f = uaOpenFileAlloc(saveFile, "r") )
        {
            char buf[16384];
            size_t n;
            while ( (n = f->read(buf, sizeof(buf))) > 0 )
                text.append(buf, n);
            delete f;
        }
        if ( text.find(fmt::sprintf("\n; lesson question asked %d", _levelInfo.LevelID)) != std::string::npos )
            Newcomer::LessonAskedInSave(this);
    }

    dword_5A7A80++;
    bact_id++;

    if ( _userRobo )
        dynamic_cast<NC_STACK_yparobo *>(_userRobo) ->setROBO_commCount(dword_5A7A80);

    LoadingUnitsRefresh();

    if ( saveFile.find(".fin") != std::string::npos || saveFile.find(".FIN") != std::string::npos )
        InitBuddies();

    for(int y = 0; y < _mapSize.y; y++)
    {
        for(int x = 0; x < _mapSize.x; x++)
        {
            CellCheckHealth(&_cells(x, y), World::OWNER_NOCHANGE, NULL);
        }
    }

    InitGates();
    UpdatePowerEnergy();
    
    PrepareAllFillers();

    if ( !sb_0x451034(this) )
    {
        DeleteLevel();
        _userRobo = NULL;
        _userUnit = NULL;
        return 0;
    }

    printf("LoadGame: level %d loaded from %s at game time %d ms\n", lvlnum, saveFile.c_str(), _timeStamp);
    return 1;
}


size_t NC_STACK_ypaworld::SaveGame(const std::string &saveFile)
{
    bool write_ok = true;
    // a skirmish is never written anywhere: no save, restart, look snapshot or resume file (skirmish.h)
    if ( Skirmish::RefuseSave(saveFile.c_str()) )
        return 0;

    // the look switch's snapshot (SaveLookSnapshot) is not the player's save: it never
    // touches the profile's "older save" marker or any other profile file
    const bool issgm_save = !_saveLookSnapshot && (saveFile.find(".sgm") != std::string::npos || saveFile.find(".SGM") != std::string::npos);

    int write_modifers;
    int write_user;
    int write_level_statuses;

    bool isfin_save = saveFile.find(".fin") != std::string::npos || saveFile.find(".FIN") != std::string::npos;

    if ( isfin_save )
    {
        _maxRoboEnergy = _userRobo->_energy_max;
        write_modifers = 0;
        write_user = 0;
        write_level_statuses = 0;
        _maxReloadConst = _userRobo->_reload_const;
    }
    else
    {
        write_level_statuses = 1;
        write_modifers = 1;
        write_user = 1;
    }
    
    // Force to write last frame timestamp into history
    if (_historyLastIsTimeStamp)
        _history.Write( _historyLastFrame.MakeByteArray() );

    // Built in memory, written to disk in one step once complete (save_safety.h):
    // a save that fails half way never cuts the old file short.
    FSMgr::MemFileHandle memFile;
    FSMgr::MemFileHandle *fil = &memFile;

    if ( write_modifers )
    {
        if ( !yw_write_item_modifers(this, fil) )
            write_ok = false;
    }

    if ( write_user )
    {
        if ( !yw_write_user(fil, _GameShell) )
            write_ok = false;
    }

    // every section must succeed: a save with a section missing or cut is never committed
    write_ok = write_ok && yw_write_levelnum(this, fil);
    if ( write_ok )
    {
        yw_write_ownermap(this, fil);
        yw_write_buildmap(this, fil);
        yw_write_energymap(this, fil);
    }
    write_ok = write_ok && yw_write_units(fil);
    write_ok = write_ok && yw_write_wunderinfo(this, fil);
    write_ok = write_ok && yw_write_kwfactor(this, fil);
    write_ok = write_ok && yw_write_globals(this, fil);
    write_ok = write_ok && yw_write_superbomb(this, fil);

    if ( write_ok && write_level_statuses )
    {
        for (int i = 0; i < 256; i++)
        {
            if ( _globalMapRegions.MapRegions[i].Status != TMapRegionInfo::STATUS_NONE )
            {
                if ( !yw_write_level_status(fil, this, i) )
                {
                    write_ok = false;
                    break;
                }
            }
        }
    }

    if ( write_ok && !isfin_save )
    {
        write_ok = yw_write_history(this, fil) && write_ok;
        write_ok = yw_write_masks(this, fil) && write_ok;
    }
    
    // a training lesson saved after the game asked how to go on (Newcomer::LessonGoalMet): a comment line, which every
    // reader of saves skips (older builds too); the load reads it back so the loaded lesson does not ask again
    if ( !_saveLookSnapshot && Newcomer::LessonEndAsked() )
        fil->printf("\n; lesson question asked %d\n", _levelInfo.LevelID);

    if (_script)
    {
        std::string buf = _script->GetSaveString();
        
        if (!buf.empty())
        {
            fil->printf("\nbegin_luascript\n");
            fil->printf("%s\n", buf.c_str());
            fil->printf("EOF\n");
            fil->printf("end\n");
        }
    }

    if ( memFile.Failed() )
        write_ok = false;   // a formatting error anywhere in the text

    if ( _saveLookSnapshot )
    {
        // The look switch's snapshot (ENV/look_<pid>.sgm) is not a player save: its own
        // validated writer as before (complete-file marker, every write, the flush and the
        // close checked; LookSnapshotValid), no save notice, no profile marker.
        if ( !write_ok )
            return 0;
        memFile.printf("\n; look-snapshot-end %d\n", _levelInfo.LevelID);
        FSMgr::FileHandle *lf = uaOpenFileAlloc(saveFile, "w");
        if ( !lf )
            return 0;
        lf->write(memFile.Data().data(), memFile.Data().size());
        const bool ok = lf->CloseChecked() && !memFile.Failed();
        delete lf;
        return ok ? 1 : 0;
    }

    if ( !write_ok )
    {
        ypa_log_out("Savegame %s not written: building it failed, the old file is kept\n", saveFile.c_str());
        SaveSafety::NoteFailure(saveFile, SDL_GetTicks());
        return 0;
    }

    // a saved co-op game (src/coop_save_net.h): its co-op header in front of the 1998 body; it is not the profile's
    // mission save, so the older-save marker stays as it is
    const bool coopSave = CoopSaveNet::Wrapping();
    if ( coopSave )
    {
        // the bytes only, taken in this frame: the host's save writes, syncs and reads them back off the frame
        CoopSaveNet::Capture(memFile.Data());
        return 1;
    }
    if ( !uaReplaceFile(saveFile, memFile.Data()) )
    {
        SaveSafety::NoteFailure(saveFile, SDL_GetTicks());
        return 0;
    }

    // the older-save marker goes only once the new mission save is on disk
    if ( issgm_save && !coopSave && uaFileExist(fmt::sprintf("save:%s/sgisold.txt", _GameShell->UserName))
         && !uaDeleteFile( fmt::sprintf("save:%s/sgisold.txt", _GameShell->UserName) ) )
        ypa_log_out("Note: sgisold.txt could not be removed; the older-save warning stays\n");

    return 1;
}

bool NC_STACK_ypaworld::SaveLookSnapshot(const std::string &saveFile)
{
    _saveLookSnapshot = true;
    const bool ok = SaveGame(saveFile) != 0;
    _saveLookSnapshot = false;
    return ok;
}


// Saving game
// The name of the pre-mission snapshot (UserData::SaveBuildProtoState).
static const char *const kBuildProtoSnapshotName = "settings.tmp";

// The settings text of the given parts, built in memory (no file is touched; the callsign file is written by the user
// part only when a profile is saved, src/coop_page.h). `name` is only for the log and the saving-failed notice.
bool NC_STACK_ypaworld::SettingsText(UserData *usr, uint32_t sdfMask, std::string *out, const std::string &fileName)
{
    // Built in memory and written to disk in one step once every part is complete
    // (save_safety.h). Before, the file was opened (emptied) first, so a save that
    // failed part way, or a folder that refused the write, could leave the profile
    // empty or cut short: play time 00:00:00 and the technology lost.
    FSMgr::MemFileHandle memFile;
    FSMgr::MemFileHandle *sfil = &memFile;

    if ( (sdfMask & World::SDF_USER) && !yw_write_user(sfil, usr) )
    {
        ypa_log_out("Unable to write user data to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( (sdfMask & World::SDF_INPUT) && !yw_write_input(sfil, usr) )
    {
        ypa_log_out("Unable to write input data to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( (sdfMask & World::SDF_SOUND) && !yw_write_sound(sfil, usr) )
    {
        ypa_log_out("Unable to write sound data to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( (sdfMask & World::SDF_VIDEO) && !yw_write_video(sfil, usr) )
    {
        ypa_log_out("Unable to write video data to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( (sdfMask & World::SDF_SCORE) && !yw_write_levels_statuses(sfil, usr->p_YW) )
    {
        ypa_log_out("Unable to write score data to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( (sdfMask & World::SDF_BUDDY) && !yw_write_buddies(sfil, usr->p_YW) )
    {
        ypa_log_out("Unable to write buddies to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( (sdfMask & World::SDF_SHELL) && !yw_write_shell(sfil, usr) )
    {
        ypa_log_out("Unable to write shell data to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( (sdfMask & World::SDF_PROTO) && !yw_write_item_modifers(usr->p_YW, sfil) )
    {
        ypa_log_out("Unable to write build info to file\n");
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    if ( memFile.Failed() )
    {
        ypa_log_out("Unable to format %s, the old file is kept\n", fileName.c_str());
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }
    *out = memFile.Data();
    return true;
}

// Start-up: put back the clean state taken before the first profile was read, so that a profile that failed half way
// leaves nothing in the next attempt (main.cpp). Parsed as the pre-mission snapshot is, from memory.
bool NC_STACK_ypaworld::RestoreSettingsText(const std::string &text)
{
    const std::string keep = _GameShell->BuildProtoSnapshot;
    _GameShell->BuildProtoSnapshot = text;
    _GameShell->IgnoreScoreSaving = true; // (nothing is saved on the way)
    const bool ok = LoadSettings(kBuildProtoSnapshotName, _GameShell->UserName, World::SDF_ALL, false, false) != 0;
    _GameShell->BuildProtoSnapshot = keep;
    return ok;
}

bool NC_STACK_ypaworld::SaveSettings(UserData *usr, const std::string &fileName, uint32_t sdfMask)
{
    if ( fileName.empty() )
    {
        ypa_log_out("No names for save action\n");
        return false;
    }

    // a co-op session's live campaign state may hold a briefing's, a mission's or a debriefing's rules, or could not be
    // put back: no profile file is written from it (src/coop_page.h)
    if ( !CoopPage::ProfileWriteAllowed(fileName) )
    {
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());   // reported as a save that failed (the notice is shown)
        return false;
    }

    std::string data;
    if ( !SettingsText(usr, sdfMask, &data, fileName) )
        return false;

#ifdef __ANDROID__
    // Quest: unchanged for this desktop release (the snapshot is the settings.tmp file)
    if ( fileName == kBuildProtoSnapshotName )
        return uaReplaceFile(fmt::sprintf("save:%s", fileName), data);
#endif

    // The state an aborted mission goes back to: kept in memory, so it never depends
    // on the save folder. settings.tmp is still written when it can be (as before).
    if ( fileName == kBuildProtoSnapshotName )
    {
        if ( usr )
            usr->BuildProtoSnapshot = data;
        if ( !uaReplaceFile(fmt::sprintf("save:%s", fileName), data) )
            ypa_log_out("Note: %s not written (save folder not writable?); the copy in memory is used\n", fileName.c_str());
        return true;
    }

    if ( !uaReplaceFile(fmt::sprintf("save:%s", fileName), data) )
    {
        SaveSafety::NoteFailure(fileName, SDL_GetTicks());
        return false;
    }

    return true;
}



void NC_STACK_ypaworld::AddSettingsParsers(ScriptParser::HandlersList &parsers, uint32_t sdfMask)
{
    if ( sdfMask & World::SDF_USER )
        parsers += new World::Parsers::UserParser(this);

    if ( sdfMask & World::SDF_INPUT )
        parsers += new World::Parsers::InputParser(this);

    if ( sdfMask & World::SDF_VIDEO )
        parsers += new World::Parsers::VideoParser(this);

    if ( sdfMask & World::SDF_SOUND )
        parsers += new World::Parsers::SoundParser(this);

    if ( sdfMask & World::SDF_SCORE )
        parsers += new World::Parsers::LevelStatusParser(this, true);

    if ( sdfMask & World::SDF_BUDDY )
        parsers += new World::Parsers::BuddyParser(this);

    if ( sdfMask & World::SDF_SHELL )
        parsers += new World::Parsers::ShellParser(this);

    if ( sdfMask & World::SDF_PROTO )
    {
        parsers += new World::Parsers::VhclProtoParser(this);
        parsers += new World::Parsers::WeaponProtoParser(this);
        parsers += new World::Parsers::BuildProtoParser(this);
    }
}

int NC_STACK_ypaworld::ParseSettingsFile(const std::string &fname, uint32_t sdfMask)
{
    ScriptParser::HandlersList parsers;
    AddSettingsParsers(parsers, sdfMask);

    // FLAG_WARN_UNKNOWN: this is the ONLY path that reads a user-owned profile
    // (SAVE/<name>/user.txt, settings.tmp), and it is the only ParseFile call
    // that gets the tolerant treatment. Level saves (LoadingParseSaveFile),
    // level/proto content and world.ini keep their hard failure, so genuinely
    // bad game data still stops loudly rather than loading half a world.
    //
    // The proto scopes below (SDF_PROTO) ride along because they live in the
    // same physical file and cannot be split per-handler; that is the right
    // outcome anyway, since a future build adding a proto modifier key would
    // otherwise brick the previous build in exactly the same way.
    return ScriptParser::ParseFile(fname, parsers, ScriptParser::FLAG_WARN_UNKNOWN);
}

// Load user settings (Global save)
size_t NC_STACK_ypaworld::LoadSettings(const std::string &fileName, const std::string &userName, uint32_t sdfMask, bool updateGameShell, bool playIntro)
{
    if ( sdfMask & World::SDF_SCORE )
    {
        if ( _GameShell->IgnoreScoreSaving )
        {
            _GameShell->IgnoreScoreSaving = false;
        }
        else
        {
            SaveSettings(_GameShell, fmt::sprintf("%s/user.txt", _GameShell->UserName), World::SDF_ALL);
        }
    }

    _GameShell->savedDataFlags = 0;
    if ( (sdfMask & World::SDF_VIDEO) && fileName != kBuildProtoSnapshotName )
    {
        if ( StriCmp(userName, _GameShell->UserName) )
            System::NativeProfileChanged();   // a native choice pending for the last profile is not this one's
        GFX::GFXEngine::Instance.ClearKeptModes();   // the incoming profile's saved sizes only
        _GameShell->ResetProfileVideo(); // the incoming profile's own size and window flag, nothing from the last one
        _GameShell->_profileProgress = false;
    }

    if ( sdfMask & World::SDF_BUDDY )
        _levelInfo.Buddies.clear();
    bool parsed;
#ifdef __ANDROID__
    if ( false )
#else
    if ( fileName == kBuildProtoSnapshotName && !_GameShell->BuildProtoSnapshot.empty() )
#endif
    {
        // the copy taken before the mission (SaveSettings), never a stale file on disk
        ScriptParser::HandlersList parsers;
        AddSettingsParsers(parsers, sdfMask);
        parsed = ScriptParser::ParseStringList(SaveSafety::SplitLines(_GameShell->BuildProtoSnapshot), parsers, ScriptParser::FLAG_WARN_UNKNOWN);
    }
    else
        parsed = ParseSettingsFile(fmt::sprintf("save:%s", fileName), sdfMask);

    if ( !parsed )
    {
        ypa_log_out("Error while loading information from %s\n", fileName.c_str());
        return 0;
    }
#ifdef UA_VR_ENABLED
    // one-shot upgrade of a pre- profile in a VR session (crosshair, frame,
    // resolution); a no-op for current profiles and with VR off.
    if ( (sdfMask & World::SDF_INPUT) && (sdfMask & World::SDF_VIDEO) )
        yw_VRProfileMigrate(this, fileName);
#endif
    if ( (sdfMask & World::SDF_VIDEO) && fileName != kBuildProtoSnapshotName ) // a profile, not the mission copy
        _GameShell->FitResolutionAfterLoad(userName);
    
    if (playIntro && !_GameShell->remoteMode)
    {
        SetGameShellVideoMode( _GameShell->IsWindowedFlag() );
        PlayIntroMovie();
    }

    if ( updateGameShell && !_GameShell->HasInited && !OpenGameShell() ) // Init menus
    {
        ypa_log_out("Unable to open GameShell\n");
        return 0;
    }
    

    if ( (sdfMask & World::SDF_SCORE) && (_GameShell->savedDataFlags & World::SDF_SCORE) )
    {
        _GameShell->UserName = userName;
    }

    if ( sdfMask & World::SDF_INPUT )
        _GameShell->InputConfCopyToBackup();

    if ( updateGameShell )
        UpdateGameShell(); // Update menu values

    // a profile loaded again after a co-op session could not put its campaign back (src/coop_page.h)
    if ( (sdfMask & World::SDF_PROTO) && fileName != kBuildProtoSnapshotName )
        CoopPage::ProfileLoaded(this, userName);

    return 1;
}


bool NC_STACK_ypaworld::ReloadInput(size_t id)
{
    std::string keyConfStr;

    if ( id < 1 || id >= _GameShell->InputConfig.size() )
        return false;

    UserData::TInputConf &kconf = _GameShell->InputConfig.at(id);

    // the ally's keys (src/ally_keys.h) and the co-op ping are not in the engine's hotkey table: only their own code
    // reads their rows
    if ( id >= (size_t)World::INPUT_BIND_ALLY_HELP && id <= (size_t)World::INPUT_BIND_COOP_PING )
        return true;

    if ( Input::Engine.KeyNamesTable.at(kconf.PKeyCode).Name.empty() )
        return false;

    if ( kconf.Type == World::INPUT_BIND_TYPE_SLIDER && Input::Engine.KeyNamesTable.at(kconf.NKeyCode).Name.empty() )
        return false;

    if ( kconf.Type == World::INPUT_BIND_TYPE_SLIDER )
    {
        keyConfStr += "~#";
        keyConfStr += "winp:";
        keyConfStr += Input::Engine.KeyNamesTable.at(kconf.NKeyCode).Name;
        keyConfStr += " #";
        keyConfStr += "winp:";
    }
    else if ( kconf.Type == World::INPUT_BIND_TYPE_BUTTON )
    {
        keyConfStr += "winp:";
    }

    if ( Input::Engine.KeyNamesTable.at(kconf.PKeyCode).Name.empty() )
        return false;

    keyConfStr += Input::Engine.KeyNamesTable.at(kconf.PKeyCode).Name;

    if ( kconf.Type == World::INPUT_BIND_TYPE_HOTKEY )
    {
        if ( !Input::Engine.SetHotKey(kconf.KeyID, keyConfStr) )
            ypa_log_out("input.engine: WARNING: Hotkey[%d] (%s) not accepted.\n", kconf.KeyID, keyConfStr.c_str());
    }
    else
    {
        if ( kconf.Type == World::INPUT_BIND_TYPE_BUTTON )
        {
            if ( !Input::Engine.SetInputExpression(false, kconf.KeyID, keyConfStr) )
                ypa_log_out("input.engine: WARNING: Button[%d] (%s) not accepted.\n", kconf.KeyID, keyConfStr.c_str());
        }
        else
        {
            if ( !Input::Engine.SetInputExpression(true, kconf.KeyID, keyConfStr) )
                ypa_log_out("input.engine: WARNING: Slider[%d] (%s) not accepted.\n", kconf.KeyID, keyConfStr.c_str());
        }
    }
    kconf.NKeyCodeBkp = kconf.NKeyCode;
    kconf.PKeyCodeBkp = kconf.PKeyCode;
    return true;
}


size_t NC_STACK_ypaworld::SetGameShellVideoMode(bool windowed)
{
    UserData *usr = _GameShell;
    
    if (System::IniConf::MenuWindowed.Get<bool>())
        windowed = true;

    GFX::Engine.SetLayoutPhase(false); // menus: shell phase whether or not the mode changes
    if ( _shellGfxMode == GFX::Engine.GetGfxMode() && windowed == GFX::Engine.GetGfxMode().windowed
         && !GFX::Engine.LayoutStale(false) )
        return 1;

    int v6;

    if ( usr->HasInited )
    {
        CloseGameShell();
        v6 = 1;
    }
    else
    {
        v6 = 0;
    }

    GFX::Engine.SetResolution( _shellGfxMode, windowed );

    _screenSize = GFX::Engine.GetScreenSize();

    if ( v6 && !OpenGameShell())
    {
        ypa_log_out("Error: Unable to open GameShell with mode %d x %d\n", _shellGfxMode.x, _shellGfxMode.y);

        return 0;
    }

    if ( usr->GFXFlags & World::GFX_FLAG_SOFTMOUSE )
    {
        GFX::Engine.setWDD_cursor(1);
    }
    else
    {
        GFX::Engine.setWDD_cursor(0);
    }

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

    return 1;
}


size_t NC_STACK_ypaworld::ReloadLanguage()
{
    if ( !_GameShell->default_lang_dll )
    {
        ypa_log_out("Set Language, but no language selected\n");
        return 0;
    }

    int v6;

    if ( _GameShell->HasInited )
    {
        CloseGameShell();
        v6 = 1;
    }
    else
    {
        v6 = 0;
    }

    if ( !ypaworld_func166(*_GameShell->default_lang_dll) )
        ypa_log_out("Warning: SETLANGUAGE failed\n");

    if ( v6 && !OpenGameShell() )
    {
        ypa_log_out("Unable to open GameShell\n");
        return 0;
    }

    return 1;
}


void NC_STACK_ypaworld::ypaworld_func176(yw_arg176 *arg)
{
    arg->field_4 = _reloadRatioClamped[arg->owner];
    arg->field_8 = _reloadRatioPositive[arg->owner];
}


void NC_STACK_ypaworld::ypaworld_func177(yw_arg177 *arg)
{
    //Reown sectors for new owner

    if ( !arg->field_4 ) //New owner
        return;

    if ( arg->bact == _userRobo )
        _playerHSDestroyed = true;

    // a station destroyed by its own ally (blast, crossfire): the kill stays the ally's, but it wins nothing: no
    // beam bonus and no sectors; they stay with the dead owner as after a kill by no one (relations.h)
    if ( Relations::Allied(arg->bact->_owner, arg->field_4) )
    {
#ifdef UA_TEST_HOOKS
        Skirmish::NoteDropped("an allied station's death: no sectors, no bonus for its ally");
#endif
        return;
    }

    if ( _userRobo )
    {
        if ( _userRobo->_owner == arg->field_4 )
            _beamEnergyCapacity += _beamEnergyAdd;
    }

    // a shared station's guest works out neither the hand-over nor its technology awards: the host does, its sectors
    // arrive through the sector sync and each award through the shared upgrade message (src/net_shared.h)
    if ( NetIsSharedGuest() )
        return;

    // another station of the same owner keeps the sectors, but not a wreck of one (handover_rule.h)
    for ( NC_STACK_ypabact* &unit : _unitsList )
    {
        const Handover::Station other = { unit->_bact_type == BACT_TYPES_ROBO, unit == arg->bact, unit->_owner,
                                          unit->_status == BACT_STATUS_DEAD,
                                          (unit->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2)) != 0 };
        if ( Handover::KeepsSectors(other, arg->bact->_owner) )
            return;
    }

    _sectorsHandedTo[arg->bact->_owner & 7] = arg->field_4;

    for (int i = 0; i < _mapSize.y; i++)
    {
        for (int j = 0; j < _mapSize.x; j++)
        {
            cellArea &v9 = _cells(j, i);

            if ( v9.owner == arg->bact->_owner )
                CellSetOwner(&v9, arg->field_4);
        }
    }

    if ( !_userRobo )
        return;

    if ( _userRobo->_owner != arg->field_4 )
        return;

    for (int i = 0; i < _mapSize.y; i++)
    {
        for (int j = 0; j < _mapSize.x; j++)
        {
            cellArea &v15 = _cells(j, i);

            if ( v15.PurposeType == cellArea::PT_TECHUPGRADE && v15.owner == _userRobo->_owner )
            {

                const int gem = v15.PurposeIndex;
                if ( NetVersus() )
                    sub_47C29C(this, &v15, v15.PurposeIndex);
                else
                    yw_ActivateWunderstein(&v15, v15.PurposeIndex);
                yw_NetSharedUpgrade(this, j, i, gem);   // a shared host: the guests take it too (as a captured one)
                
                HistoryEventAdd( World::History::Upgrade(j, i, v15.owner, _techUpgrades[ _upgradeId ].Type, _upgradeVehicleId, _upgradeWeaponId, _upgradeBuildId) );
            }

        }
    }
}

// A sector hit from another machine (UAMSG_SECTORENERGY) may have been sent before that machine learnt of a station's
// death and still name the dead owner: it stands for the one the sectors went to here, unless the owner has a living
// station again (handover_rule.h)
int NC_STACK_ypaworld::LateHitOwner(int sectOwner)
{
    if ( sectOwner <= 0 || sectOwner >= World::FRACTION_MAXCOUNT || !_sectorsHandedTo[sectOwner] )
        return sectOwner;

    for ( NC_STACK_ypabact *unit : _unitsList )
    {
        const Handover::Station s = { unit->_bact_type == BACT_TYPES_ROBO, false, unit->_owner, unit->_status == BACT_STATUS_DEAD,
                                      (unit->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2)) != 0 };
        if ( Handover::KeepsSectors(s, sectOwner) )
            return sectOwner;
    }
    return Handover::LateHitOwner(sectOwner, _sectorsHandedTo);
}

//179 method in yw_net


void NC_STACK_ypaworld::ypaworld_func180(yw_arg180 *arg)
{
    if ( _shellConfIsParsed )
    {
        if ( _preferences & (World::PREF_JOYDISABLE | World::PREF_FFDISABLE) )
            return;
    }
    
    switch ( arg->effects_type )
    {
    case 0:
        Input::Engine.ForceFeedback(Input::FF_STATE_START, Input::FF_TYPE_MISSILEFIRE);
        break;

    case 1:
        Input::Engine.ForceFeedback(Input::FF_STATE_START, Input::FF_TYPE_GRENADEFIRE);
        break;

    case 2:
        Input::Engine.ForceFeedback(Input::FF_STATE_START, Input::FF_TYPE_BOMBFIRE);
        break;

    case 3:
        Input::Engine.ForceFeedback(Input::FF_STATE_START, Input::FF_TYPE_MINIGUN);
        break;

    case 4:
        Input::Engine.ForceFeedback(Input::FF_STATE_STOP, Input::FF_TYPE_MINIGUN);
        break;

    case 5:
    {
        NC_STACK_ypabact *bct = _userUnit;
        Input::Engine.ForceFeedback(Input::FF_STATE_START, Input::FF_TYPE_COLLISION,
            arg->field_4, 0.0,
            (arg->field_C - bct->_position.z) * bct->_rotation.m02 + (arg->field_8 - bct->_position.x) * bct->_rotation.m00,
            -((arg->field_8 - bct->_position.x) * bct->_rotation.m20 + (arg->field_C - bct->_position.z) * bct->_rotation.m22));

    }
    break;

    default:
        break;
    }
}


// Shared station (src/net_shared.h): every message carries the sender's seat; a guest sends nothing that speaks for
// the world (it simulates nothing); the start message says the mode. Outside a shared session nothing changes.
bool yw_NetSharedOutgoing(NC_STACK_ypaworld *yw, uamessage_base *data)
{
    if ( !g_netShared.Active() )
    {
        // the reserved bytes a shared session writes are 0 in every other game (reused buffers included)
        data->p[0] = 0;
        data->p[1] = 0;
        data->p[2] = 0;   // the phase byte a shared session writes (no 1998 message writes it)
#ifdef UA_TEST_HOOKS
        yw_NetTestCountHeader(data);   // the reserved header bytes as they leave (a versus game after a shared one)
#endif
        return true;
    }
    if ( g_netShared.Guest() && !NetShared::GuestMayOriginate(data->msgID, g_netShared.PhaseNow(yw->_isNetGameStarted)) )
    {
        static uint32_t dropped = 0;
        if ( ++dropped <= 5 || (dropped % 500) == 0 )
            log_netlog("[SHARED] a guest does not send message %u (it simulates nothing; %u held back)\n", data->msgID, dropped);
        return false;
    }
    NetShared::PutSeat(data, g_netShared.mySeat);
    // byte 14: the start message says the mode; every other shared message carries this start's tag (src/coop_flow.h
    // StartTag; 0 before the first start), so a message of an earlier start is dropped before its handler
    NetShared::PutMode(data, (data->msgID == UAMSG_LOAD && g_netShared.Host()) ? NetShared::kModeShared
                                                                             : CoopFlow::StartTag(g_netShared.startId));
    NetMsgCheck::PutPhase(data, g_netShared.PhaseNow(yw->_isNetGameStarted));   // byte 15: the sender's phase
    return true;
}

bool NC_STACK_ypaworld::NetSendMessage(uamessage_base *data, size_t dataSize, const std::string &recvID, bool garantee)
{
    if (_GameShell->noSent)
        return false;
    if ( !yw_NetSharedOutgoing(this, data) )
        return false;

    return _netDriver->Send(data, dataSize, recvID, garantee);
}

bool NC_STACK_ypaworld::NetBroadcastMessage(uamessage_base *data, size_t dataSize, bool garantee)
{
    if (_GameShell->noSent)
        return false;
    if ( !yw_NetSharedOutgoing(this, data) )
        return false;
    
    if ( _GameShell->netPlayerOwner != 0 && data->msgID != UAMSG_VHCLENERGY )
        _GameShell->msgcount++; 

    // a shared station's guest: only the host uses what a guest says (ready, receipts, checksums, summaries), so it
    // goes to the host's connection alone instead of being relayed to every other guest (chat still goes to all)
    if ( g_netShared.Guest() && data->msgID != UAMSG_MESSAGE && _netDriver->HostId() )
        return _netDriver->SendTo(_netDriver->HostId(), data, dataSize, garantee);

    return _netDriver->Broadcast(data, dataSize, garantee);
}

int ypaworld_func183__sub0(int lvlID, const char *userName)
{
    FSMgr::FileHandle *fil = uaOpenFileAlloc( fmt::sprintf("save:%s/%d.fin", userName, lvlID) , "r");

    if ( !fil )
        return 0;

    delete fil;
    return 1;
}

// Advanced Create Level
size_t NC_STACK_ypaworld::ypaworld_func183(yw_arg161 *arg)
{
    int v6;

    // A won mission played again (save_safety.h): by default the player lands in the
    // finished map exactly as in 1998 and is asked right away whether to stay or replay it
    // from the start (built fresh as the first time; idea from DroidUA, GPL-2, commit
    // 86f02fd). Such a replay is practice: campaign progress is unchanged when it ends.
    // UA_REPLAY_WON=fresh / 1998 for tests. The Quest and desktop VR sessions: 1998, as before.
    const bool completed = _globalMapRegions.MapRegions[ arg->lvlID ].Status == TMapRegionInfo::STATUS_COMPLETED;
    SaveSafety::ReplayMode replayMode = SaveSafety::CurrentReplayMode();
    if ( _forceFreshStart )
        replayMode = SaveSafety::REPLAY_FRESH;
    _forceFreshStart = false;
#if defined(__ANDROID__)
    replayMode = SaveSafety::REPLAY_1998;
#elif defined(UA_VR_ENABLED)
    if ( VR::Active() )
        replayMode = SaveSafety::REPLAY_1998;
#endif
    if ( _isNetGame )
        replayMode = SaveSafety::REPLAY_1998;

    const bool wonState = SaveSafety::LoadWonState(completed, completed && ypaworld_func183__sub0(arg->lvlID, _GameShell->UserName.c_str()), replayMode);

    ClearWonReplay();
    _practiceReplay = SaveSafety::IsPracticeReplay(completed, !wonState && replayMode == SaveSafety::REPLAY_FRESH);
    if ( completed )
        ypa_log_out("Level %d was won before: %s\n", arg->lvlID,
                    _practiceReplay ? "practice replay from the start (campaign progress unchanged)" :
                    !wonState ? "starting it fresh" :
                    (replayMode == SaveSafety::REPLAY_ASK ? "loading its won end state, asking replay / stay" : "loading its won end state (1998)"));

    if ( wonState )
    {
        std::string savename = fmt::sprintf("save:%s/%d.fin", _GameShell->UserName, arg->lvlID);
        v6 = LoadGame(savename);

        if ( !v6 )
        {
            // the won end state is damaged: the mission is built fresh instead, as a replay from the start
            // (practice: campaign progress is unchanged when it ends), and the player is told
            ypa_log_out("Warning: in YWM_ADVANCEDCREATELEVEL: YWM_LOADGAME of %s failed; level %d built fresh instead\n",
                        savename.c_str(), arg->lvlID);
            _practiceReplay = true;
            v6 = ypaworld_func161(arg);
            if ( v6 )
            {
                yw_arg159 m;
                m.txt = Locale::Text::Advanced(Locale::ADV_SAVE_DAMAGED);
                m.unit = NULL;
                m.Priority = 100;
                m.MsgID = 0;
                ypaworld_func159(&m);
            }
            else
                ypa_log_out("Warning: in YWM_ADVANCEDCREATELEVEL: YWM_CREATELEVEL %d failed!\n", arg->lvlID);
        }
        else
        {
            _wonStateLoaded = true;
            _offerReplayChoice = SaveSafety::OfferReplayChoice(true, replayMode);
            _askReplayNow = _offerReplayChoice;
        }

        if ( _wonStateLoaded && _userRobo )
            _userRobo->_energy = _userRobo->_energy_max;
    }
    else
    {
        v6 = ypaworld_func161(arg);

        if ( !v6 )
            ypa_log_out("Warning: in YWM_ADVANCEDCREATELEVEL: YWM_CREATELEVEL %d failed!\n", arg->lvlID);
    }

    bool restartFile = v6 != 0;
    restartFile = restartFile && !Skirmish::RefuseSave("the restart file"); // skirmish.h: never in the campaign slots
    if ( restartFile )
    {
        if ( !SaveGame(fmt::sprintf("save:%s/%d.rst", _GameShell->UserName, _levelInfo.LevelID)) )
            ypa_log_out("Warning: could not create restart file for level %d, user %s.\n", _levelInfo.LevelID, _GameShell->UserName.c_str());
    }

    _lvlPrimevalTypeMap = _lvlTypeMap;
    _lvlPrimevalOwnMap = _lvlOwnMap;

    return v6;
}


void NC_STACK_ypaworld::HistoryEventAdd(const World::History::Record &arg)
{
    switch ( arg.type )
    {
    case World::History::TYPE_FRAME: // Do not write timestamp every frame, wait for any another data
        _historyLastIsTimeStamp = true;
        _historyLastFrame = static_cast<const World::History::Frame&>(arg);
        break;
                
    case World::History::TYPE_CONQ:
    case World::History::TYPE_VHCLKILL:
    case World::History::TYPE_VHCLCREATE:
    case World::History::TYPE_POWERST:
    case World::History::TYPE_UPGRADE:
        
        if (_historyLastIsTimeStamp) // If
            _history.Write(_historyLastFrame.MakeByteArray());
            
        _history.Write(arg.MakeByteArray());
        
        _historyLastIsTimeStamp = false;
        
        if (_GameShell && _GameShell->isHost )
            arg.AddScore(&_gameplayStats);
        break;

    default:
        break;
    }

    
}


// Help (title button, the Options page's Help, F1 in the shell, the in-mission "?" after its
// question): the 1998 game opened local HTML pages that were never shipped (the help folder). The
// port opens the site's How to play page in the system browser instead, through the same opener as
// Report a Bug (yw_OpenHowToPlay, main.cpp); the engine itself makes no network call. The Quest app
// keeps the 1998 behaviour (nothing opens there).
void NC_STACK_ypaworld::ypaworld_func185(const void *arg)
{
    (void)arg; // the 1998 page name: every Help now leads to the same page
    yw_OpenHowToPlay();
}


void NC_STACK_ypaworld::setYW_normVisLimit(int limit)
{
    _normalVizLimit = limit;
}

void NC_STACK_ypaworld::setYW_fadeLength(int len)
{
    _normalFadeLength = len;
}

void NC_STACK_ypaworld::setYW_skyVisLimit(int limit)
{
    _skyVizLimit = limit;
}

void NC_STACK_ypaworld::setYW_skyFadeLength(int len)
{
    _skyFadeLength = len;
}

void NC_STACK_ypaworld::setYW_skyHeight(int hght)
{
    _skyHeight = hght;
}

void NC_STACK_ypaworld::setYW_skyRender(int dorender)
{
    _skyRender = dorender;
}

void NC_STACK_ypaworld::setYW_doEnergyRecalc(int doRecalc)
{
    _doEnergyRecalc = doRecalc;
}

void NC_STACK_ypaworld::setYW_visSectors(int visSectors)
{
    if ( visSectors < 1 )
        visSectors = 1;
    else if ( visSectors > YW_RENDER_SECTORS_MAX )
        visSectors = YW_RENDER_SECTORS_MAX;

    _renderSectors = visSectors;
}

void NC_STACK_ypaworld::setYW_userHostStation(NC_STACK_ypabact *host)
{
    _userRobo = host;
    _playerOwner = host->_owner;
}

void NC_STACK_ypaworld::setYW_userVehicle(NC_STACK_ypabact *bact)
{
    if ( bact != _userUnit )
    {
        NC_STACK_ypabact *oldpBact = _userUnit;

        if ( oldpBact )
            _prevUnitId = oldpBact->_gid;

        _userUnit = bact;

        _vehicleTakenControlTimestamp = _timeStamp;
        _vehicleTakenCommandId = _userUnit->_commandID;
        _guiDragDefaultMouse = false;

        if ( _userUnit->_bact_type == BACT_TYPES_ROBO )
        {
            _joyIgnoreY = 1;
            _joyIgnoreX = 1;
        }

        FFeedback_VehicleChanged();

        if ( oldpBact )
            ypaworld_func2__sub0__sub1(this, oldpBact, _userUnit);
    }
}

void NC_STACK_ypaworld::setYW_screenW(int w)
{
    _screenSize.x = w;
}

void NC_STACK_ypaworld::setYW_screenH(int h)
{
    _screenSize.y = h;
}

void NC_STACK_ypaworld::setYW_dontRender(bool drndr)
{
    _doNotRender = drndr;
}


int NC_STACK_ypaworld::getYW_mapSizeX()
{
    return _mapSize.x;
}

int NC_STACK_ypaworld::getYW_mapSizeY()
{
    return _mapSize.y;
}

Common::Point NC_STACK_ypaworld::GetMapSize()
{
    return _mapSize;
}

int NC_STACK_ypaworld::getYW_normVisLimit()
{
    return _normalVizLimit;
}

int NC_STACK_ypaworld::getYW_fadeLength()
{
    return _normalFadeLength;
}

int NC_STACK_ypaworld::getYW_skyHeight()
{
    return _skyHeight;
}

int NC_STACK_ypaworld::getYW_skyRender()
{
    return _skyRender;
}

int NC_STACK_ypaworld::getYW_doEnergyRecalc()
{
    return _doEnergyRecalc;
}

int NC_STACK_ypaworld::getYW_visSectors()
{
    return _renderSectors;
}

NC_STACK_ypabact *NC_STACK_ypaworld::getYW_userHostStation()
{
    return _userRobo;
}

NC_STACK_ypabact *NC_STACK_ypaworld::getYW_userVehicle()
{
    return _userUnit;
}


int NC_STACK_ypaworld::getYW_lvlFinished()
{
    if ( _levelInfo.State != TLevelInfo::STATE_COMPLETED && _levelInfo.State != TLevelInfo::STATE_ABORTED )
        return 0;

    return 1;
}

int NC_STACK_ypaworld::getYW_screenW()
{
    return _screenSize.x;
}

int NC_STACK_ypaworld::getYW_screenH()
{
    return _screenSize.y;
}

TLevelInfo &NC_STACK_ypaworld::GetLevelInfo()
{
    return _levelInfo;
}

int NC_STACK_ypaworld::getYW_destroyFX()
{
    return _fxLimit;
}

NC_STACK_windp *NC_STACK_ypaworld::getYW_pNET()
{
    return _netDriver;
}

int NC_STACK_ypaworld::getYW_invulnerable()
{
    return _invulnerable;
}



int NC_STACK_ypaworld::TestVehicle(int protoID, int job)
{
    const World::TVhclProto &proto = _vhclProtos[ protoID ];

    World::TWeapProto *wpn;

    if ( proto.weapon == -1 )
        wpn = NULL;
    else
        wpn = &_weaponProtos.at( proto.weapon );

    switch ( job )
    {
    case 1:
        if ( (proto.mgun == -1 && !wpn) || proto.model_id == BACT_TYPES_UFO )
            return -1;

        return proto.job_fightrobo;
        break;

    case 2:
        if ( (proto.mgun == -1 && !wpn) || proto.model_id == BACT_TYPES_UFO )
            return -1;

        return proto.job_fighttank;
        break;

    case 4:
        if ( (proto.mgun == -1 && !wpn) || proto.model_id == BACT_TYPES_UFO )
            return -1;

        return proto.job_fighthelicopter;
        break;

    case 3:
        if ( (proto.mgun == -1 && !wpn) || proto.model_id == BACT_TYPES_UFO )
            return -1;

        return proto.job_fightflyer;
        break;

    case 5:
        return proto.job_reconnoitre;
        break;

    case 6:
        if ( !wpn || proto.model_id == BACT_TYPES_UFO )
            return -1;

        return proto.job_conquer;
        break;

    default:
        break;
    }
    return -1;
}


void NC_STACK_ypaworld::UpdateGuiSettings()
{
    Gui::UA::_UATextColor = _iniColors[60];
    Gui::UA::_UAButtonTextColor = _iniColors[68];

    

    /*for (uint8_t i = 0; i < ypaworld.tiles.size(); i++)
        Gui::UA::_UATiles[i] = ypaworld.tiles[i];*/
}

void NC_STACK_ypaworld::LoadGuiFonts()
{
    std::string old = Common::Env.SetPrefix("rsrc", "data:set46");

    Gui::UA::_UATiles[Gui::UA::TILESET_46DEFAULT] = yw_LoadFont("default.font"); //0
    Gui::UA::_UATiles[Gui::UA::TILESET_46MAPC16] = yw_LoadFont("mapcur16.font"); //18
    Gui::UA::_UATiles[Gui::UA::TILESET_46MAPC32] = yw_LoadFont("mapcur32.font"); //19
    Gui::UA::_UATiles[Gui::UA::TILESET_46ENERGY] = yw_LoadFont("energy.font"); //30
    
    Common::Env.SetPrefix("rsrc", "data:fonts");
    Gui::UA::_UATiles[Gui::UA::TILESET_DEFAULT]     = yw_LoadFont("default.font"); //0
    Gui::UA::_UATiles[Gui::UA::TILESET_MENUGRAY]    = yw_LoadFont("menugray.font"); //6
    Gui::UA::_UATiles[Gui::UA::TILESET_ICONNS]      = yw_LoadFont("icon_ns.font"); //24
    Gui::UA::_UATiles[Gui::UA::TILESET_ICONPS]      = yw_LoadFont("icon_ps.font"); //25
    Gui::UA::_UATiles[Gui::UA::TILESET_MAPHORZ]     = yw_LoadFont("maphorz.font"); //11
    Gui::UA::_UATiles[Gui::UA::TILESET_MAPVERT]     = yw_LoadFont("mapvert.font"); //12
    Gui::UA::_UATiles[Gui::UA::TILESET_MAPVERT1]    = yw_LoadFont("mapvert1.font"); //13

    Common::Env.SetPrefix("rsrc", old);    
}

void NC_STACK_ypaworld::CreateNewGuiElements()
{
    _GameShell->_menuMsgBox = new Gui::UABlockMsgBox(Gui::UAMessageBox::TYPE_INMENU);
    _GameShell->_menuMsgBox->SetEnable(false);
    Gui::Root::Instance.AddWidget(_GameShell->_menuMsgBox);
}

void NC_STACK_ypaworld::DeleteNewGuiElements()
{
    delete _GameShell->_menuMsgBox;
    _GameShell->_menuMsgBox = NULL;
}

SDL_Color NC_STACK_ypaworld::GetColor(int colorID)
{
    return _iniColors.at(colorID);
}



cellArea *NC_STACK_ypaworld::GetSector(int32_t x, int32_t y)
{
    if (_cells.empty())
        return NULL;
    
    if (x >= 0 && x < _mapSize.x
    &&  y >= 0 && y < _mapSize.y)
        return &_cells(x, y); 
    return NULL;
}

cellArea *NC_STACK_ypaworld::GetSector(const Common::Point &sec)
{
    if (_cells.empty())
        return NULL;
    
    if (sec.x >= 0 && sec.x < _mapSize.x
    &&  sec.y >= 0 && sec.y < _mapSize.y)
        return &_cells(sec.x, sec.y); 
    return NULL;
}

cellArea *NC_STACK_ypaworld::GetSector(size_t id)
{
    if (_cells.empty())
        return NULL;
    
    if (id >= 0 && id < _cells.size())
        return &_cells.At(id);
    return NULL;
}

cellArea &NC_STACK_ypaworld::SectorAt(int32_t x, int32_t y)
{
    return _cells(x, y);
}

cellArea &NC_STACK_ypaworld::SectorAt(const Common::Point &sec)
{
    return _cells.At(sec);
}

cellArea &NC_STACK_ypaworld::SectorAt(size_t id)
{
    return _cells.At(id);
}

void NC_STACK_ypaworld::SetMapSize(const Common::Point &sz)
{
    _mapSize = sz;

    _mapLength = vec2d( _mapSize.x * World::CVSectorLength, _mapSize.y * World::CVSectorLength );
    
    _cells.Clear();
    _cells.Resize(sz);
    
    int32_t id = 0;
    for (int y = 0; y < sz.y; y++)
    {
        for (int x = 0; x < sz.x; x++)
        {
            cellArea &cell = _cells(x, y);
            cell.Id = id;
            cell.CellId = Common::Point(x, y);
            
            if (x == 0 || y == 0 || x == sz.x - 1 || y == sz.y - 1)
                cell.Flags |= cellArea::CF_BORDER;
            
            id++;
        }
    }
    
    _cellsVFCache.Clear();
    _cellsVFCache.Resize(sz.x, sz.y);
    
    _cellsHFCache.Clear();
    _cellsHFCache.Resize(sz.x, sz.y);
    
    _energyAccumMap.Clear();
    _energyAccumMap.Resize(sz);
}

bool NC_STACK_ypaworld::IsGamePlaySector(const Common::Point &sz) const
{
    return sz.x > 0 && sz.x < (_mapSize.x - 1) && sz.y > 0 && sz.y < (_mapSize.y - 1)
        && (uint32_t)sz.x < _cells.Width() && (uint32_t)sz.y < _cells.Height(); // and the sectors still exist
}

bool NC_STACK_ypaworld::IsSectorBorder(const Common::Point &sz, int border) const
{
    return sz.x < border || sz.x >= (_mapSize.x - border) || sz.y < border || sz.y >= (_mapSize.y - border);
}

bool NC_STACK_ypaworld::IsSector(const Common::Point &sz) const
{
    // the map size can outlive the sectors (a late call after the level is freed): check the sectors too
    return sz.x >= 0 && sz.x < _mapSize.x  && sz.y >= 0 && sz.y < _mapSize.y
        && (uint32_t)sz.x < _cells.Width() && (uint32_t)sz.y < _cells.Height();
}

Common::PlaneVector<cellArea> &NC_STACK_ypaworld::Sectors()
{
    return _cells;
}

int32_t NC_STACK_ypaworld::GetLegoBld(const cellArea *cell, int bldX, int bldY)
{
    TSubSectorDesc *ssec = _secTypeArray[ cell->type_id ].SubSectors.At(bldX, bldY);
    int32_t hlth = cell->buildings_health.Get(bldX, bldY);
    return ssec->HPModels[ _buildHealthModelId[ hlth ] ];
}

int32_t NC_STACK_ypaworld::GetLegoBld(const Common::Point &cell, int bldX, int bldY)
{
    return GetLegoBld(&SectorAt(cell), bldX, bldY);
}

TCellFillerCh::~TCellFillerCh()
{
    FreeVBO();
}

void TCellFillerCh::FreeVBO()
{
    for (GFX::TMesh &msh : Meshes)
        GFX::Engine.MeshFreeVBO( &msh );
}

void TCellFillerCh::MakeVBO()
{
    for (GFX::TMesh &msh : Meshes)
        GFX::Engine.MeshMakeVBO( &msh );
}