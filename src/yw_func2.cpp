#include "return_links.h"
#include "flyer_recovery.h"
#include "key_layout.h"
#include "keys_ask.h"
#include "keys_answer.h"
#include "title_boxes.h"
#include <algorithm>
#include <set>
#include "display_layout.h"
#include "display_modes.h"
#include "display_fit.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
// Tunnel-vision value when the Settings page was entered (Cancel restores it).
static int s_vrVignetteOnEntry = -1;
static int s_vrCockpitOnEntry = -1; // cockpit setting, restored by Cancel
#endif
#include <inttypes.h>
#include <string.h>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "pad_page.h"
#ifndef __ANDROID__
#include "stick_page.h"
#endif
#include "cinema_page.h"
#include "skirmish_page.h"
#include "coop_page.h"
#include "meet_code.h"
#include "join_link.h"
#include "coop_save_net.h"
#include "coop_map.h"
#include "kill_credit_hooks.h"
#include "coop_flow.h"
#include "winp.h"
#include "fresh_press.h"
#include "look_switch.h"
#include "newcomer.h"
#include "coop_prefs.h"
#include "station_turn_game.h"
#include "pad_remap.h"
#include "reforge.h"
#include "font.h"
#include "button.h"

#include "yw_net.h"
#include "windp.h"
#include "net_join.h"
#include "join_target.h"

#include <math.h>

#include "gui/uamsgbox.h"
#include "env.h"
#include "system/movie.h"
#include "system/inivals.h"
#include "bitmap.h"
#include "loaders.h"
#include "obj3d.h"
#include "gfxsettings.h"
#include "gfx_look.h"
#include "app_restart.h"
#include "usage_stats.h"
#include "report_box.h"
#include "reforge_sky.h"
#include "import_page.h"
#include "save_import.h"
#include "system/atmos.h"
#include "options_layout.h"
#include "options_pages.h"
#include "screen_sync.h"
#include "frame_limit.h"
#include "background_mode.h"
#include "monitor_choice.h"
#include "render_scale.h"
#include "locale/format_sig.h"
#include "confirm_box.h"
#include "text_wrap.h"

bool yw_ShowFps();               // Options > Show frame rate (yw_game_ui.cpp)
void yw_SetShowFps(bool on);
#include "aituning.h"
#include "continue_logic.h"
#include "campaign_ui.h"
#include "newcomer_logic.h"
#if defined(_WIN32)
#include <direct.h>
#else
#include <unistd.h>
#endif
#ifdef UA_VR_ENABLED
// VR controls rows (yw.cpp): labels + values restored by Cancel.
std::string VRControlLabel(int id);
void VRRefreshControlRows(NC_STACK_button *page);
static int s_vrGripsOnEntry = -1, s_vrXhairOnEntry = -1, s_vrBoardOnEntry = -1, s_vrTurnOnEntry = -1;
static int s_vrFrameOnEntry = -1, s_vrHzOnEntry = -1; // rows
static int s_vrFpsOnEntry = -1; // menu row
static int s_vrSnapDegOnEntry = -1, s_vrCardOnEntry = -1;
static int s_vrModeOnEntry = -1, s_vrExtraOnEntry[VR::MODE_EXTRA_COUNT] = {-1, -1, -1, -1, -1, -1}, s_vrPanelsOnEntry = -1; // // (pause panel rows; restored by Cancel after RESTORE)
static bool s_vrResRestorePending = false; // RESTORE VR DEFAULTS clicked; OK commits the full resolution reset
#endif

extern int vertMenuSpace;
extern int dword_5A50B2;
extern int dword_5A50B2_h;
extern int word_5A50AE;
extern int word_5A50BC;
extern int word_5A50BA;
extern int word_5A50BE;
extern int buttonsSpace;

extern int dword_5A50B6;
extern int dword_5A50B6_h;

// Briefing model turntable: degrees for this frame. "frameTime / 5" per frame was 3 degrees
// per 18-tick frame at the 60 fps cap but nothing above ~200 fps; the same 1 degree per
// 6 ticks, with the remainder carried, turns at the 60 fps speed at any frame rate.
static int BriefTurnDegrees(int frameTime)
{
    static int rest = 0;
    rest += frameTime;
    const int deg = rest / 6;
    rest -= deg * 6;
    return deg;
}

void sb_0x4eb94c__sub0(NC_STACK_ypaworld *yw, bool clockwise, int a3, vec3d *pos, baseRender_msg *arg)
{
    //brf_obj *brobj = &yw->brief.brf_objs + obj_id; // Only one object

    Reforge::HdEnsure(yw, yw->_vhclProtos[ yw->_briefScreen.ViewingObject.ID ].vp_normal );
    NC_STACK_base *model_base = yw->_vhclModels.at( yw->_vhclProtos[ yw->_briefScreen.ViewingObject.ID ].vp_normal );
    
    model_base->SetVizLimit(16000);
    model_base->SetFadeLength(100);

    model_base->SetPosition(*pos);

    if (clockwise)
    {
        yw->_briefScreen.ViewingObjectAngle += BriefTurnDegrees(arg->frameTime);
        if ( yw->_briefScreen.ViewingObjectAngle >= 360 )
            yw->_briefScreen.ViewingObjectAngle -= 360;
    }
    else
    {
        yw->_briefScreen.ViewingObjectAngle -= BriefTurnDegrees(arg->frameTime);
        if ( yw->_briefScreen.ViewingObjectAngle < 0 )
            yw->_briefScreen.ViewingObjectAngle += 360;
    }

    model_base->SetEulerRotation( a3 + 10, yw->_briefScreen.ViewingObjectAngle, 0);
    //printf("Try DRAW %d\n", (int)model_base);
    
    NC_STACK_base::CheckOpts(&yw->_briefScreen.ViewingObject.VP, model_base);
    
    model_base->Render(arg, yw->_briefScreen.ViewingObject.VP); //Draw vehicle
}

void sb_0x4eb94c__sub1(NC_STACK_ypaworld *yw, bool clockwise, int rot, vec3d *pos, baseRender_msg *arg)
{
    TSectorDesc *scType = &yw->_secTypeArray[yw->_briefScreen.ViewingObject.ID];

    NC_STACK_base *v7 = yw->_vhclModels.at(0);

    if (clockwise)
    {
        yw->_briefScreen.ViewingObjectAngle += BriefTurnDegrees(arg->frameTime);
        if ( yw->_briefScreen.ViewingObjectAngle >= 360 )
            yw->_briefScreen.ViewingObjectAngle -= 360;
    }
    else
    {
        yw->_briefScreen.ViewingObjectAngle -= BriefTurnDegrees(arg->frameTime);
        if ( yw->_briefScreen.ViewingObjectAngle < 0 )
            yw->_briefScreen.ViewingObjectAngle += 360;
    }

    v7->SetEulerRotation(rot + 10, yw->_briefScreen.ViewingObjectAngle, 0);

    int first;
    int demens;

    if ( scType->SectorType == 1 )
    {
        first = 0;
        demens = 1;
    }
    else
    {
        first = -1;
        demens = 3;
    }

    int v22 = first;
    for (int y = 0; y < demens; y++)
    {
        int v30 = first;
        for (int x = 0; x < demens; x++)
        {
            vec3d inSectorPos = vec3d(v30, 0.0, v22) * 300.0;

            NC_STACK_base *lego = yw->_legoArray[ scType->SubSectors.At(x, y)->HPModels[0] ].Base;
            lego->SetStatic(false);
            lego->SetVizLimit(16000);
            lego->SetFadeLength(100);

            lego->SetEulerRotation(rot + 10, yw->_briefScreen.ViewingObjectAngle, 0);
            lego->SetPosition( *pos + v7->TForm().SclRot.Transform( inSectorPos ) );
            
            NC_STACK_base::CheckOpts(&yw->_briefScreen.ViewingObject.VP, lego);
            
            lego->Render(arg, yw->_briefScreen.ViewingObject.VP);
            
            v30++;
        }
        v22++;
    }
}

void sb_0x4eb94c(NC_STACK_ypaworld *yw, TBriefengScreen *brf, TInputState *struc, int a5)
{
    brf->ObjRenderParams.frameTime = struc->Period;
    brf->ObjRenderParams.globTime = brf->CurrTime;

    TF::TForm3D v14;
    v14.Scale = vec3d(1.0, 1.0, 1.0);
    v14.SclRot = mat3x3::Ident();

    TF::Engine.SetViewPoint(&v14);
    v14.CalcGlobal();

    vec3d pos;

    if ( brf->ViewingObject ) // Not none
    {
        pos.x = (brf->ViewingObjectRect.right + brf->ViewingObjectRect.left) / 2.0;
        pos.y = (brf->ViewingObjectRect.bottom + brf->ViewingObjectRect.top) / 2.0;

        float v16 = 9600.0; // the sector's distances, also for any other kind of object (not drawn)
        float v17 = 3600.0;
        float v18;
        int rot;

        if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_SECTOR )
        {
            v16 = 9600.0;
            v17 = 3600.0;
        }
        else if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_VEHICLE )
        {
            float radius = yw->_vhclProtos[brf->ViewingObject.ID].radius;

            v17 = radius * 7.0;
            v16 = radius * 32.0;
        }

        if ( a5 >= 500 )
        {
            v18 = v17;
            rot = 0;
        }
        else
        {
            v18 = v16 + (v17 - v16) * a5 / 500.0;
            rot = -90 * a5 / 500 + 90;
        }

        pos.z = v18;
        pos.y = pos.y * v18;
        pos.x = pos.x * v18;

        if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_SECTOR )
        {
            sb_0x4eb94c__sub1(yw, true, rot, &pos, &brf->ObjRenderParams);
        }
        else if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_VEHICLE )
        {
            sb_0x4eb94c__sub0(yw, true, rot, &pos, &brf->ObjRenderParams);
        }
    }
}

void ypaworld_func158__DrawVehicle(NC_STACK_ypaworld *yw, TBriefengScreen *brf, TInputState *struc)
{
    GFX::Engine.SetFBOBlending(1);
    GFX::Engine.BeginScene();

    brf->ObjRenderParams.frameTime = 1;
    brf->ObjRenderParams.globTime = 1;
    brf->ObjRenderParams.adeCount = 0;
    brf->ObjRenderParams.minZ = 17.0;
    brf->ObjRenderParams.maxZ = 32000.0;
    brf->ObjRenderParams.flags = GFX::RFLAGS_IGNORE_FALLOFF;

    if ( brf->ViewingObject ) // Not none
    {
        int v7 = brf->CurrTime - brf->ViewingObjectStartTime;
        if ( v7 > 50 )
            sb_0x4eb94c(yw, brf, struc, v7 - 50);
    }
    
    GFX::Engine.Rasterize();

    GFX::Engine.EndScene();
    GFX::Engine.SetFBOBlending(0);
}



// The first-start preview describes the proposed Modern layout. The settings
// page describes the keys currently shown, including any edits in progress.
static std::string yw_KeyActionTitle(const UserData *u, int row, bool modernHeli)
{
    if ( modernHeli && row == World::INPUT_BIND_FLY_SPEED )
        return Locale::Text::Advanced(Locale::ADV_HELI_TILT);
    if ( modernHeli && row == World::INPUT_BIND_GUN_HEIGHT )
        return Locale::Text::Advanced(Locale::ADV_HELI_LIFT);
    return u->InputConfigTitle[row];
}

void yw_draw_input_list(NC_STACK_ypaworld *yw, UserData *usr)
{
    usr->input_listview.SetRect(yw, -2, -2);
    GFX::Engine.GetTileset(0);
    
    usr->input_listview.itemBlock.clear();

    usr->input_listview.ItemsPreLayout(yw, &usr->input_listview.itemBlock, 0, "uvw");

    for (int i = 1; i <= usr->input_listview.shownEntries; i++ )
    {
        int v24 = i + usr->input_listview.firstShownEntries;
        if ( !usr->InputConfigTitle[v24].empty() )
        {
            FontUA::ColumnItem a1a[2];

            int v33;
            int v31;
            int v32;
            int v30;

            if ( v24 == usr->inpListActiveElement )
            {
                v30 = 98;
                v31 = 100;
                v32 = 9;
                v33 = 99;
            }
            else
            {
                v30 = 102;
                v31 = 102;
                v32 = 0;
                v33 = 102;
            }

            int v34 = usr->input_listview.entryWidth - 2 * usr->p_YW->_fontBorderW + 1;

            std::string v19;

            if ( usr->InputConfig[ v24 ].Type == World::INPUT_BIND_TYPE_SLIDER )
            {
                std::string negKeyName, posKeyName;
                if ( usr->InputConfig[ v24 ].NKeyCode )
                    negKeyName = Input::Engine.KeyTitle.at( usr->InputConfig[ v24 ].NKeyCode );
                else
                    negKeyName = "-";

                if ( usr->InputConfig[ v24 ].PKeyCode )
                    posKeyName = Input::Engine.KeyTitle.at( usr->InputConfig[ v24 ].PKeyCode );
                else
                    posKeyName = "-";

                if ( usr->InputConfig[ v24 ].SetFlags & UserData::TInputConf::IF_FIRST )
                    posKeyName = Locale::Text::Dialogs(Locale::DLG_I_UNK);

                if ( usr->InputConfig[ v24 ].SetFlags & UserData::TInputConf::IF_SECOND )
                    negKeyName = Locale::Text::Dialogs(Locale::DLG_I_UNK);

                v19 = fmt::sprintf("%s/%s", negKeyName, posKeyName);
            }
            else
            {
                if ( usr->InputConfig[ v24 ].PKeyCode )
                    v19 = Input::Engine.KeyTitle.at( usr->InputConfig[ v24 ].PKeyCode );
                else
                    v19 = "-";

                if ( usr->InputConfig[ v24 ].SetFlags & UserData::TInputConf::IF_FIRST )
                    v19 = Locale::Text::Dialogs(Locale::DLG_I_UNK);
            }

            a1a[0].txt = yw_KeyActionTitle(usr, v24, usr->ModernHelicopterKeys());
            a1a[0].width = v34 * 0.68;
            a1a[0].fontID = v32;
            a1a[0].spaceChar = v33;
            a1a[0].prefixChar = v30;
            a1a[0].postfixChar = 0;
            a1a[0].flags = 37;

            a1a[1].txt = v19;
            a1a[1].width = v34 - v34 * 0.68;
            a1a[1].fontID = v32;
            a1a[1].spaceChar = v33;
            a1a[1].prefixChar = 0;
            a1a[1].postfixChar = v31;
            a1a[1].flags = 38;

            FontUA::select_tileset(&usr->input_listview.itemBlock, 0);
            FontUA::store_s8(&usr->input_listview.itemBlock, '{'); // Left wnd border

            if ( v24 == usr->inpListActiveElement )
            {
                FontUA::set_txtColor(&usr->input_listview.itemBlock, usr->p_YW->_iniColors[62].r, usr->p_YW->_iniColors[62].g, usr->p_YW->_iniColors[62].b);
            }
            else
            {
                FontUA::set_txtColor(&usr->input_listview.itemBlock, usr->p_YW->_iniColors[61].r, usr->p_YW->_iniColors[61].g, usr->p_YW->_iniColors[61].b);
            }

            FormateColumnItem(yw, &usr->input_listview.itemBlock, 2, a1a);

            FontUA::select_tileset(&usr->input_listview.itemBlock, 0);
            FontUA::store_s8(&usr->input_listview.itemBlock, '}'); // Right wnd border
            FontUA::next_line(&usr->input_listview.itemBlock);
        }
    }
    usr->input_listview.ItemsPostLayout(yw, &usr->input_listview.itemBlock, 0, "xyz");
    FontUA::set_end(&usr->input_listview.itemBlock);

    GFX::Engine.ProcessDrawSeq(usr->input_listview.cmdCommands, &usr->input_listview.cmdInclude);
}


void NC_STACK_ypaworld::LoadKeyNames()
{
    for (std::string &a: Input::Engine.KeyTitle)
        a.clear();

    Input::Engine.KeyTitle[Input::KC_NONE]       = "*"; // Locale::Text::GetKeyNameString(Locale::KEYNAME_NOP);
    Input::Engine.KeyTitle[Input::KC_ESCAPE]     = Locale::Text::KeyName(Locale::KEYNAME_ESC);
    Input::Engine.KeyTitle[Input::KC_SPACE]      = Locale::Text::KeyName(Locale::KEYNAME_SPACE);
    Input::Engine.KeyTitle[Input::KC_UP]         = Locale::Text::KeyName(Locale::KEYNAME_UP);
    Input::Engine.KeyTitle[Input::KC_DOWN]       = Locale::Text::KeyName(Locale::KEYNAME_DOWN);
    Input::Engine.KeyTitle[Input::KC_LEFT]       = Locale::Text::KeyName(Locale::KEYNAME_LEFT);
    Input::Engine.KeyTitle[Input::KC_RIGHT]      = Locale::Text::KeyName(Locale::KEYNAME_RIGHT);
    Input::Engine.KeyTitle[Input::KC_F1]         = Locale::Text::KeyName(Locale::KEYNAME_F1);
    Input::Engine.KeyTitle[Input::KC_F2]         = Locale::Text::KeyName(Locale::KEYNAME_F2);
    Input::Engine.KeyTitle[Input::KC_F3]         = Locale::Text::KeyName(Locale::KEYNAME_F3);
    Input::Engine.KeyTitle[Input::KC_F4]         = Locale::Text::KeyName(Locale::KEYNAME_F4);
    Input::Engine.KeyTitle[Input::KC_F5]         = Locale::Text::KeyName(Locale::KEYNAME_F5);
    Input::Engine.KeyTitle[Input::KC_F6]         = Locale::Text::KeyName(Locale::KEYNAME_F6);
    Input::Engine.KeyTitle[Input::KC_F7]         = Locale::Text::KeyName(Locale::KEYNAME_F7);
    Input::Engine.KeyTitle[Input::KC_F8]         = Locale::Text::KeyName(Locale::KEYNAME_F8);
    Input::Engine.KeyTitle[Input::KC_F9]         = Locale::Text::KeyName(Locale::KEYNAME_F9);
    Input::Engine.KeyTitle[Input::KC_F10]        = Locale::Text::KeyName(Locale::KEYNAME_F10);
    Input::Engine.KeyTitle[Input::KC_F11]        = Locale::Text::KeyName(Locale::KEYNAME_F11);
    Input::Engine.KeyTitle[Input::KC_F12]        = Locale::Text::KeyName(Locale::KEYNAME_F12);
    Input::Engine.KeyTitle[Input::KC_BACKSPACE]  = Locale::Text::KeyName(Locale::KEYNAME_BACK);
    Input::Engine.KeyTitle[Input::KC_TAB]        = Locale::Text::KeyName(Locale::KEYNAME_TAB);
    Input::Engine.KeyTitle[Input::KC_CLEAR]      = Locale::Text::KeyName(Locale::KEYNAME_CLEAR);
    Input::Engine.KeyTitle[Input::KC_RETURN]     = Locale::Text::KeyName(Locale::KEYNAME_RETURN);
    Input::Engine.KeyTitle[Input::KC_CTRL]       = Locale::Text::KeyName(Locale::KEYNAME_CTRL);
    Input::Engine.KeyTitle[Input::KC_SHIFT]      = Locale::Text::KeyName(Locale::KEYNAME_SHIFT);
    Input::Engine.KeyTitle[Input::KC_ALT]        = Locale::Text::KeyName(Locale::KEYNAME_ALT);
    Input::Engine.KeyTitle[Input::KC_PAUSE]      = Locale::Text::KeyName(Locale::KEYNAME_PAUSE);
    Input::Engine.KeyTitle[Input::KC_PGUP]       = Locale::Text::KeyName(Locale::KEYNAME_PGUP);
    Input::Engine.KeyTitle[Input::KC_PGDOWN]     = Locale::Text::KeyName(Locale::KEYNAME_PGDOWN);
    Input::Engine.KeyTitle[Input::KC_END]        = Locale::Text::KeyName(Locale::KEYNAME_END);
    Input::Engine.KeyTitle[Input::KC_HOME]       = Locale::Text::KeyName(Locale::KEYNAME_HOME);
    Input::Engine.KeyTitle[Input::KC_SELECT]     = Locale::Text::KeyName(Locale::KEYNAME_SELECT);
    Input::Engine.KeyTitle[Input::KC_EXECUTE]    = Locale::Text::KeyName(Locale::KEYNAME_EXEC);
    Input::Engine.KeyTitle[Input::KC_SNAPSHOT]   = Locale::Text::KeyName(Locale::KEYNAME_PRINT);
    Input::Engine.KeyTitle[Input::KC_INSERT]     = Locale::Text::KeyName(Locale::KEYNAME_INS);
    Input::Engine.KeyTitle[Input::KC_DELETE]     = Locale::Text::KeyName(Locale::KEYNAME_DEL);
    Input::Engine.KeyTitle[Input::KC_HELP]       = Locale::Text::KeyName(Locale::KEYNAME_HELP);
    Input::Engine.KeyTitle[Input::KC_1]          = Locale::Text::KeyName(Locale::KEYNAME_1);
    Input::Engine.KeyTitle[Input::KC_2]          = Locale::Text::KeyName(Locale::KEYNAME_2);
    Input::Engine.KeyTitle[Input::KC_3]          = Locale::Text::KeyName(Locale::KEYNAME_3);
    Input::Engine.KeyTitle[Input::KC_4]          = Locale::Text::KeyName(Locale::KEYNAME_4);
    Input::Engine.KeyTitle[Input::KC_5]          = Locale::Text::KeyName(Locale::KEYNAME_5);
    Input::Engine.KeyTitle[Input::KC_6]          = Locale::Text::KeyName(Locale::KEYNAME_6);
    Input::Engine.KeyTitle[Input::KC_7]          = Locale::Text::KeyName(Locale::KEYNAME_7);
    Input::Engine.KeyTitle[Input::KC_8]          = Locale::Text::KeyName(Locale::KEYNAME_8);
    Input::Engine.KeyTitle[Input::KC_9]          = Locale::Text::KeyName(Locale::KEYNAME_9);
    Input::Engine.KeyTitle[Input::KC_0]          = Locale::Text::KeyName(Locale::KEYNAME_0);
    Input::Engine.KeyTitle[Input::KC_A]          = Locale::Text::KeyName(Locale::KEYNAME_A);
    Input::Engine.KeyTitle[Input::KC_B]          = Locale::Text::KeyName(Locale::KEYNAME_B);
    Input::Engine.KeyTitle[Input::KC_C]          = Locale::Text::KeyName(Locale::KEYNAME_C);
    Input::Engine.KeyTitle[Input::KC_D]          = Locale::Text::KeyName(Locale::KEYNAME_D);
    Input::Engine.KeyTitle[Input::KC_E]          = Locale::Text::KeyName(Locale::KEYNAME_E);
    Input::Engine.KeyTitle[Input::KC_F]          = Locale::Text::KeyName(Locale::KEYNAME_F);
    Input::Engine.KeyTitle[Input::KC_G]          = Locale::Text::KeyName(Locale::KEYNAME_G);
    Input::Engine.KeyTitle[Input::KC_H]          = Locale::Text::KeyName(Locale::KEYNAME_H);
    Input::Engine.KeyTitle[Input::KC_I]          = Locale::Text::KeyName(Locale::KEYNAME_I);
    Input::Engine.KeyTitle[Input::KC_J]          = Locale::Text::KeyName(Locale::KEYNAME_J);
    Input::Engine.KeyTitle[Input::KC_K]          = Locale::Text::KeyName(Locale::KEYNAME_K);
    Input::Engine.KeyTitle[Input::KC_L]          = Locale::Text::KeyName(Locale::KEYNAME_L);
    Input::Engine.KeyTitle[Input::KC_M]          = Locale::Text::KeyName(Locale::KEYNAME_M);
    Input::Engine.KeyTitle[Input::KC_N]          = Locale::Text::KeyName(Locale::KEYNAME_N);
    Input::Engine.KeyTitle[Input::KC_O]          = Locale::Text::KeyName(Locale::KEYNAME_O);
    Input::Engine.KeyTitle[Input::KC_P]          = Locale::Text::KeyName(Locale::KEYNAME_P);
    Input::Engine.KeyTitle[Input::KC_Q]          = Locale::Text::KeyName(Locale::KEYNAME_Q);
    Input::Engine.KeyTitle[Input::KC_R]          = Locale::Text::KeyName(Locale::KEYNAME_R);
    Input::Engine.KeyTitle[Input::KC_S]          = Locale::Text::KeyName(Locale::KEYNAME_S);
    Input::Engine.KeyTitle[Input::KC_T]          = Locale::Text::KeyName(Locale::KEYNAME_T);
    Input::Engine.KeyTitle[Input::KC_U]          = Locale::Text::KeyName(Locale::KEYNAME_U);
    Input::Engine.KeyTitle[Input::KC_V]          = Locale::Text::KeyName(Locale::KEYNAME_V);
    Input::Engine.KeyTitle[Input::KC_W]          = Locale::Text::KeyName(Locale::KEYNAME_W);
    Input::Engine.KeyTitle[Input::KC_X]          = Locale::Text::KeyName(Locale::KEYNAME_X);
    Input::Engine.KeyTitle[Input::KC_Y]          = Locale::Text::KeyName(Locale::KEYNAME_Y);
    Input::Engine.KeyTitle[Input::KC_Z]          = Locale::Text::KeyName(Locale::KEYNAME_Z);
    Input::Engine.KeyTitle[Input::KC_NUM0]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_0);
    Input::Engine.KeyTitle[Input::KC_NUM1]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_1);
    Input::Engine.KeyTitle[Input::KC_NUM2]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_2);
    Input::Engine.KeyTitle[Input::KC_NUM3]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_3);
    Input::Engine.KeyTitle[Input::KC_NUM4]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_4);
    Input::Engine.KeyTitle[Input::KC_NUM5]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_5);
    Input::Engine.KeyTitle[Input::KC_NUM6]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_6);
    Input::Engine.KeyTitle[Input::KC_NUM7]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_7);
    Input::Engine.KeyTitle[Input::KC_NUM8]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_8);
    Input::Engine.KeyTitle[Input::KC_NUM9]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_9);
    Input::Engine.KeyTitle[Input::KC_NUMMUL]     = Locale::Text::KeyName(Locale::KEYNAME_MUL);
    Input::Engine.KeyTitle[Input::KC_NUMPLUS]    = Locale::Text::KeyName(Locale::KEYNAME_ADD);
    Input::Engine.KeyTitle[Input::KC_NUMDOT]     = Locale::Text::KeyName(Locale::KEYNAME_DOT);
    Input::Engine.KeyTitle[Input::KC_NUMMINUS]   = Locale::Text::KeyName(Locale::KEYNAME_SUB);
    Input::Engine.KeyTitle[Input::KC_NUMENTER]   = Locale::Text::KeyName(Locale::KEYNAME_ENTER);
    Input::Engine.KeyTitle[Input::KC_NUMDIV]     = Locale::Text::KeyName(Locale::KEYNAME_DIV);
    Input::Engine.KeyTitle[Input::KC_EXTRA1]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_1);
    Input::Engine.KeyTitle[Input::KC_EXTRA2]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_2);
    Input::Engine.KeyTitle[Input::KC_EXTRA3]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_3);
    Input::Engine.KeyTitle[Input::KC_EXTRA4]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_4);
    Input::Engine.KeyTitle[Input::KC_EXTRA5]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_5);
    Input::Engine.KeyTitle[Input::KC_EXTRA6]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_6);
    Input::Engine.KeyTitle[Input::KC_EXTRA7]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_7);
    Input::Engine.KeyTitle[Input::KC_EXTRA8]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_8);
    Input::Engine.KeyTitle[Input::KC_EXTRA9]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_9);
    Input::Engine.KeyTitle[Input::KC_EXTRA10]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_10);
    Input::Engine.KeyTitle[Input::KC_EXTRA11]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_11);
    Input::Engine.KeyTitle[Input::KC_EXTRA12]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_12);
    Input::Engine.KeyTitle[Input::KC_EXTRA13]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_13);
    Input::Engine.KeyTitle[Input::KC_EXTRA14]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_14);
    Input::Engine.KeyTitle[Input::KC_EXTRA15]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_15);
    Input::Engine.KeyTitle[Input::KC_EXTRA16]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_16);
    Input::Engine.KeyTitle[Input::KC_EXTRA17]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_17);
    Input::Engine.KeyTitle[Input::KC_EXTRA18]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_18);
    
    Input::Engine.KeyTitle[Input::KC_MMB]        = Locale::Text::KeyName(Locale::KEYNAME_MIDDLE_MOUSE);

    Input::Engine.KeyTitle[Input::KC_JOYB0]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB0);
    Input::Engine.KeyTitle[Input::KC_JOYB1]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB1);
    Input::Engine.KeyTitle[Input::KC_JOYB2]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB2);
    Input::Engine.KeyTitle[Input::KC_JOYB3]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB3);
    Input::Engine.KeyTitle[Input::KC_JOYB4]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB4);
    Input::Engine.KeyTitle[Input::KC_JOYB5]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB5);
    Input::Engine.KeyTitle[Input::KC_JOYB6]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB6);
    Input::Engine.KeyTitle[Input::KC_JOYB7]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB7);

#ifndef __ANDROID__
    // Character keys by position: show what the player's keyboard has there (AZERTY, QWERTZ, Dvorak
    // punctuation ...), so the key list and the hints name the key the player actually presses
    // (src/key_layout.h KeyLabel: one printable character the game font has, else the locale's name).
    struct Pos { SDL_Scancode sc; int kc; const char *us; };
    std::vector<Pos> keys;
    for (int i = 0; i < 26; i++)
    {
        static const char *const az[] = {"A","B","C","D","E","F","G","H","I","J","K","L","M","N","O","P","Q","R","S","T","U","V","W","X","Y","Z"};
        keys.push_back({(SDL_Scancode)(SDL_SCANCODE_A + i), Input::KC_A + i, az[i]});
    }
    const Pos punct[] = {
        {SDL_SCANCODE_COMMA, Input::KC_EXTRA1, ","}, {SDL_SCANCODE_PERIOD, Input::KC_EXTRA2, "."},
        {SDL_SCANCODE_MINUS, Input::KC_EXTRA3, "-"}, {SDL_SCANCODE_SEMICOLON, Input::KC_EXTRA5, ";"},
        {SDL_SCANCODE_EQUALS, Input::KC_EXTRA6, "="}, {SDL_SCANCODE_GRAVE, Input::KC_EXTRA7, "`"},
        {SDL_SCANCODE_APOSTROPHE, Input::KC_EXTRA8, "'"}, {SDL_SCANCODE_SLASH, Input::KC_EXTRA9, "/"},
        {SDL_SCANCODE_RIGHTBRACKET, Input::KC_EXTRA10, "]"}, {SDL_SCANCODE_BACKSLASH, Input::KC_EXTRA11, "\\"},
        {SDL_SCANCODE_LEFTBRACKET, Input::KC_EXTRA12, "["},
    };
    for (const Pos &p : punct)
        keys.push_back(p);
    for (const Pos &p : keys)
    {
        std::string &title = Input::Engine.KeyTitle[p.kc];
        if ( title.empty() )
            continue; // a key the game does not name stays unnamed
        std::string sdlName = SDL_GetKeyName(SDL_GetKeyFromScancode(p.sc));
#ifdef UA_TEST_HOOKS
        // test aid (test builds only): UA_TEST_KEYLAYOUT=azerty names the letter keys as a French AZERTY keyboard
        // does (A<->Q, Z<->W), for hidden runs on a machine with another layout
        if ( const char *tl = getenv("UA_TEST_KEYLAYOUT") )
            if ( !strcmp(tl, "azerty") && strlen(p.us) == 1 )
            {
                static const char *const from = "AQZW", *const to = "QAWZ";
                if ( const char *f = strchr(from, p.us[0]) )
                    sdlName = std::string(1, to[f - from]);
            }
#endif
        const std::string named = KeyLayout::KeyLabel(p.us, sdlName.c_str(), title);
        if ( named != title )
        {
            printf("key names: the %s position is %s on this keyboard\n", p.us, named.c_str());
            title = named;
        }
    }
#endif
}


int yw_loadSky(NC_STACK_ypaworld *yw, const std::string &skyname)
{
    std::string tmprsrc = Common::Env.SetPrefix("rsrc", "data:");
    
    std::string skyfilename = fmt::sprintf("data:%s", skyname);

    NC_STACK_base *sky = Utils::ProxyLoadBase(skyfilename);
    yw->_skyObject = sky;
    if ( !sky )
    {
        ypa_log_out("Couldn't create %s\n", skyfilename.c_str());
        return 0;
    }
    
    Common::Env.SetPrefix("rsrc", tmprsrc);
    
    sky->SetStatic(true); // Don't rotate sky
    // Reforge SKY: level 0 returns before touching anything.
    // SKY3D (3D cloud towers) is read only when SKY > 0, so SKY 0 stays the untouched path.
    const int skyLevel = gfxLevel("SKY", 0);
    const bool newSky = ReforgeSky::Apply(sky, skyname, yw->_skyHeight, skyLevel,
                                          skyLevel > 0 ? gfxLevel("SKY3D", 0) : 0);
    // Reforge ATMOSPHERE: per-level light/haze from this sky. Level 0 returns before any file access;
    // AtmosRefresh then has nothing to switch (no program was ever built from an atmosphere text).
    Atmos::OnLevelLoad(yw, skyname, newSky);
    GFX::Engine.AtmosRefresh();
    sky->SetVizLimit(yw->_skyVizLimit);
    sky->SetFadeLength(yw->_skyFadeLength);
    sky->ComputeStaticFog();
    sky->MakeVBO();
    return 1;
}

void NC_STACK_ypaworld::listSaveDir(const std::string &saveDir)
{
    auto savedStatuses = _playersStats;
    auto savedCallsign = _GameShell->netPlayerName;
    auto savedMaxroboenrgy = _maxRoboEnergy;
    auto savedMaxreloadconst = _maxReloadConst;

    FSMgr::DirIter dir = uaOpenDir(saveDir);
    if ( dir )
    {
        FSMgr::iNode *dirNode;
        while ( dir.getNext(&dirNode) )
        {
            if ( dirNode->getType() == FSMgr::iNode::NTYPE_DIR )
            {
                // (never the hidden work folder of an import that was cut off: SaveImport::IsWorkFolderName)
                if ( StriCmp(dirNode->getName(), ".") && StriCmp(dirNode->getName(), "..") &&
                     !SaveImport::IsWorkFolderName(dirNode->getName()) )
                {
                    _GameShell->profiles.emplace_back();
                    ProfilesNode &profile = _GameShell->profiles.back();

                    profile.name = dirNode->getName();

                    ScriptParser::HandlersList hndls{
                        new World::Parsers::UserParser(this)
                    };
                    std::string buf = fmt::sprintf("%s/%s/user.txt\n", saveDir, dirNode->getName());

                    if ( !ScriptParser::ParseFile(buf, hndls,0) )
                        ypa_log_out("Warning, cannot parse %s for time scanning\n", buf.c_str());
                    profile.fraction = 1;
                    profile.totalElapsedTime = _playersStats[1].ElapsedTime;
                }
            }
        }
    }
    else
    {
        ypa_log_out("Unknown Game-Directory %s\n", saveDir.c_str());
    }

    _playersStats = savedStatuses;
    _maxReloadConst = savedMaxreloadconst;
    _maxRoboEnergy = savedMaxroboenrgy;
    _GameShell->netPlayerName = savedCallsign;
}


void listLocaleDir(UserData *usr, const char *dirname)
{
    std::string *deflng = NULL;
    FSMgr::DirIter dir = uaOpenDir(dirname);
    if ( dir )
    {
        FSMgr::iNode *v18;
        while ( dir.getNext(&v18) )
        {
            std::string tmp = v18->getName();
            size_t v3 = tmp.rfind(".LNG");
            if ( v3 == std::string::npos )
                v3 = tmp.rfind(".lng");;
            /*if ( !v3 )
              v3 = strstr(v18.e_name, ".dll");
            if ( !v3 )
              v3 = strstr(v18.e_name, ".DLL");*/

            if ( v18->getType() == FSMgr::iNode::NTYPE_FILE && v3 != std::string::npos )
            {
                tmp.erase(v3);

                for (size_t i = 0; i < tmp.length(); i++)
                    tmp[i] = std::toupper(tmp[i]);

                bool finded = false;

                for(const auto &x : usr->lang_dlls)
                {
                    if ( !StriCmp( x, tmp ) )
                    {
                        finded = true;
                        break;
                    }
                }

                if ( !finded )
                {
                    usr->lang_dlls.emplace_back();
                    std::string &elm = usr->lang_dlls.back();

                    elm = tmp;

                    if ( !StriCmp(elm, "language") )
                        deflng = &elm;
                }
            }
        }
    }
    else
    {
        ypa_log_out("Unknown Locale-Directory %s\n", dirname);
    }

    if ( deflng )
        usr->default_lang_dll = deflng;
}

void UserData::sub_46A7F8()
{
    disk_button->HideScreen();

    p_YW->GuiWinClose( &disk_listvw );

    if ( diskEnterFromMapSelect )
    {
        EnvMode = ENVMODE_SINGLEPLAY;
        sub_bar_button->ShowScreen();
    }
    else
    {
        EnvMode = ENVMODE_TITLE;
        titel_button->ShowScreen();
    }

    NC_STACK_button::button_66arg v3;
    v3.field_4 = 2;
    v3.butID = 1156;
    video_button->SetState(&v3);

    diskScreenMode = 0;
}



void NC_STACK_ypaworld::PlayIntroMovie()
{
    if ( !_movies[World::MOVIE_INTRO].empty() )
    {
        std::string buf = correctSeparatorAndExt( Common::Env.ApplyPrefix(_movies[World::MOVIE_INTRO]) );
        
        if ( System::IniConf::GfxMoviePlayer.Get<bool>() )
        {
            GFX::Engine.EndFrame();
            System::Movie.PlayMovie(buf, _GameShell->soundVolume);
            GFX::Engine.BeginFrame();
        }

        Input::Engine.QueryInput(&input_states);
        input_states.KbdLastHit = Input::KC_NONE;
        input_states.KbdLastDown = Input::KC_NONE;
        input_states.HotKeyID = -1;
    }
}



void ypaworld_func156__sub1(UserData *usr)
{
    usr->mapDescriptions.clear();
    
    for (size_t i = 0; i < usr->p_YW->_globalMapRegions.MapRegions.size(); i++)
    {
        if (usr->p_YW->_globalMapRegions.MapRegions[i].Status == TMapRegionInfo::STATUS_NETWORK)
            usr->mapDescriptions.push_back( UserData::TMapDescription(i, usr->p_YW->GetLevelName(i)) );
    }

    std::stable_sort(usr->mapDescriptions.begin(), usr->mapDescriptions.end(), UserData::TMapDescription::compare);
}


void UserData::GameShellUiOpenNetwork()
{
    titel_button->HideScreen();

    network_button->ShowScreen();

    EnvMode = ENVMODE_NETPLAY;

    p_YW->GuiWinClose( &network_listvw );
    p_YW->GuiWinOpen( &network_listvw );
}



void sb_0x46ca74__sub0(const std::string &a1, const std::string &a2)
{
    // copy a save file in one step: the target is only replaced by a complete copy
    FSMgr::FileHandle *f1 = uaOpenFileAlloc(a1, "r");
    if ( f1 )
    {
        std::string data;
        char v9[300];

        while ( f1->gets(v9, 299) )
            data += v9;

        delete f1;

        if ( !data.empty() && !uaReplaceFile(a2, data) )
            SaveSafety::NoteFailure(a2, SDL_GetTicks());
    }
}

void  UserData::sb_0x46ca74()
{
    std::string oldsave;

    if ( diskListActiveElement )
    {
        if ( StriCmp(userNameDir, UserName) )
            sub_46D0F8(fmt::sprintf("save:%s", userNameDir));
    }
    else
    {
        profiles.emplace_back();
        ProfilesNode &profile = profiles.back();

        profile.name = userNameDir;

        std::string tmp = fmt::sprintf("save:%s", userNameDir);
        if ( !uaCreateDir(tmp) )
        {
            ypa_log_out("Unable to create directory %s\n", tmp.c_str());
            return;
        }

        disk_listvw.numEntries++;
        diskListActiveElement = disk_listvw.numEntries;
    }

    const bool profileSaved = p_YW->SaveSettings(this, fmt::sprintf("%s/user.txt", userNameDir), World::SDF_ALL);
    if ( !profileSaved )
        ypa_log_out("Warning! Error while saving user data for %s\n", userNameDir.c_str());

    oldsave = fmt::sprintf("save:%s", UserName);

    if ( StriCmp(userNameDir, UserName) )
    {
        FSMgr::DirIter dir = uaOpenDir(oldsave);
        if ( dir )
        {
            FSMgr::iNode *a2a;
            while ( dir.getNext(&a2a) )
            {
                std::string tmp = a2a->getName();
                // real save files only (a name ending in the extension; never a
                // leftover "0.sgm.tmpXXXX" from an interrupted write)
                // (and the start-up resolution answer, SAVE/<profile>/resfit.txt)
                if ( a2a->getType() == FSMgr::iNode::NTYPE_FILE && (SaveSafety::IsSaveFileName(tmp) || !StriCmp(tmp, "resfit.txt") || !StriCmp(tmp, KeysAnswer::kFile)) )
                {
                    std::string v11 = fmt::sprintf("%s/%s", oldsave, tmp);
                    std::string v12 = fmt::sprintf("save:%s/%s", userNameDir, tmp);
                    sb_0x46ca74__sub0(v11.c_str(), v12.c_str());
                }
            }
        }
    }

    // Send Feedback's name to credit and reports list go along with "Save as" (the same player), only when the new
    // profile itself was saved: a failed save publishes nothing new
    if ( StriCmp(userNameDir, UserName) )
    {
        const std::string copied = profileSaved ? ReportBox::CopyProfileFiles(UserName, userNameDir) : "nothing copied";
        printf("save as: profile %s %s; Send Feedback files: %s\n", userNameDir.c_str(), profileSaved ? "saved" : "NOT saved",
               copied.c_str());
    }

    if ( _resFitAsked )
        NoteResFitAnswered(userNameDir); // the answer goes with the copy (also when it was only in user.txt)

    diskScreenMode = 0;
    UserName = userNameDir;
    KeepStartDefault = false; // the player chose a profile: it may become the default again

    disk_button->HideScreen();

    p_YW->GuiWinClose( &disk_listvw );

    if ( diskEnterFromMapSelect )
    {
        EnvMode = ENVMODE_SINGLEPLAY;

        sub_bar_button->ShowScreen();
    }
    else
    {
        EnvMode = ENVMODE_TITLE;

        titel_button->ShowScreen();
    }
}

void sb_0x47f810(NC_STACK_ypaworld *yw)
{
    yw->_roboProtos.clear();
    yw->_buildProtos.clear();
    
    yw->_weaponProtos.clear();

    yw->_vhclProtos.clear();
}

void sub_44A1FC(NC_STACK_ypaworld *yw)
{
    int v2 = 0;

    if ( yw->_GameShell )
    {
        FSMgr::FileHandle *fil = uaOpenFileAlloc("env:levels.def", "r");

        if ( fil )
        {
            std::string line;
            if ( fil->ReadLine(&line) )
            {
                Stok parse(line, "\t ,");
                std::string token;
                while( parse.GetNext(&token) )
                {
                    uint32_t tmp = std::stol(token, 0, 10);

                    if (tmp < 256)
                        yw->_globalMapRegions.MapRegions[tmp].Status = TMapRegionInfo::STATUS_ENABLED;
                }
            }

            v2 = 1;
            delete fil;
        }
    }

    if ( !v2 )
    {
        yw->_globalMapRegions.MapRegions[1].Status = TMapRegionInfo::STATUS_ENABLED;
        yw->_globalMapRegions.MapRegions[25].Status = TMapRegionInfo::STATUS_ENABLED;
        yw->_globalMapRegions.MapRegions[26].Status = TMapRegionInfo::STATUS_ENABLED;
        yw->_globalMapRegions.MapRegions[27].Status = TMapRegionInfo::STATUS_ENABLED;
    }
}

static void yw_KeysAskRowsOff(UserData *u); // the keys question's extra rows go when any box closes or opens

void UserData::sb_0x46cdf8()
{
    if ( ! p_YW->SaveSettings(this, fmt::sprintf("%s/user.txt", UserName), World::SDF_ALL) )
        ypa_log_out("Warning! Error while saving user data for %s\n", UserName.c_str());

    if ( diskListActiveElement )
    {
        sub_46D0F8(fmt::sprintf("save:%s", userNameDir));
    }
    else
    {
        profiles.emplace_back();
        ProfilesNode &profile = profiles.back();

        profile.name = userNameDir;

        std::string v10 = fmt::sprintf("save:%s", userNameDir);

        if ( !uaCreateDir(v10) )
        {
            ypa_log_out("Unable to create directory %s\n", v10.c_str());
            return;
        }

        UserName = userNameDir;
        KeepStartDefault = false; // the player chose a profile: it may become the default again
        disk_listvw.numEntries++;
        diskListActiveElement = disk_listvw.numEntries;
    }

    p_YW->_levelInfo.Buddies.clear();

    sb_0x47f810(p_YW);
    
    Common::DeleteAndNull(&p_YW->_script);

    if ( p_YW->ProtosInit() )
    {
        for (TMapRegionInfo &mp : p_YW->_globalMapRegions.MapRegions)
        {
            if ( mp.Status != TMapRegionInfo::STATUS_NONE && mp.Status != TMapRegionInfo::STATUS_NETWORK )
                mp.Status = TMapRegionInfo::STATUS_DISABLED;
        }

        sub_44A1FC(p_YW);

        p_YW->_maxRoboEnergy = 0;
        p_YW->_maxReloadConst = 0;

        p_YW->_playersStats.fill(World::TPlayerStatus());

        diskScreenMode = 0;

        p_YW->_beamEnergyCapacity = p_YW->_beamEnergyStart;

        p_YW->_levelInfo.JodieFoster.fill(0);

        sgmSaveExist = 0;

        disk_button->HideScreen();

        p_YW->GuiWinClose( &disk_listvw );

        EnvMode = ENVMODE_SINGLEPLAY;

        sub_bar_button->ShowScreen();
    }
    else
    {
        ypa_log_out("Warning, error while parsing prototypes\n");
    }
}

void UserData::sub_46D960()
{
    NC_STACK_button::button_66arg v4;
    v4.butID = 1300;
    confirm_button->Disable(&v4);

    v4.butID = 1301;
    confirm_button->Disable(&v4);

    confirm_button->HideScreen();

    confirmMode = 0;
    yw_KeysAskRowsOff(this);
}

// Sector count -> the stock proportions scaled with the window radius (9 = classic 1998 "Far view").
static int ClampFarSectors(int sectors)
{
    if ( sectors < YW_RENDER_SECTORS_FAR )
        sectors = YW_RENDER_SECTORS_FAR;
    else if ( sectors > YW_RENDER_SECTORS_MAX )
        sectors = YW_RENDER_SECTORS_MAX;
    return sectors | 1; // the render window is a diamond centered on the viewer
}

static float FarScale(int sectors)
{
    return ((sectors - 1) / 2) / ((YW_RENDER_SECTORS_FAR - 1) / 2.0);
}

void NC_STACK_ypaworld::SetFarView(bool farvw)
{
    // The configured "new sky" falloff distances (they alpha-fade everything
    // into the sky) — remembered before any scaling so repeated toggles don't
    // compound.
    static const int32_t baseSkyDistance = System::IniConf::GfxSkyDistance.Get<int>();
    static const int32_t baseSkyLength = System::IniConf::GfxSkyLength.Get<int>();
    const int ini = System::IniConf::GfxViewSectors.Get<int>();

    // SIMULATION (collision / terrain avoidance eligibility, build effects, 3D picking range):
    // exactly what 0.8.5 used for the same settings, whatever is drawn. Far view on: the DRAWDIST
    // level's count (MAX simulates as FAR); off: the 1998 near window.
    const int simSectors = farvw ? ClampFarSectors(GfxSettings::ViewSectorsSim(ini)) : YW_RENDER_SECTORS_DEF;
    setYW_visSectors(simSectors);
    _simVizLimit = farvw ? (int32_t)(2100 * FarScale(simSectors)) : 1400;

    // DRAWN (rendering only): an own Draw distance (0.8.6+) applies on its own; without one the
    // Far view switch decides as before. Gfx.view_sectors (UA_VIEW_SECTORS) is GAME's count; the
    // vis limit, fog fade and sky falloff scale with the window radius (stock proportions, farther out).
    const int own = GfxSettings::ViewSectorsChosen(ini);
    if ( farvw || own > 0 )
    {
        const int sectors = ClampFarSectors(own > 0 ? own : GfxSettings::ViewSectors(ini));
        const float scale = FarScale(sectors);

        _drawSectors = sectors;
        printf("gfx: draw distance %d sectors (%s), simulation %d\n", sectors,
               own > 0 ? (farvw ? "own choice" : "own choice, far view off") : "far view", simSectors);
        setYW_normVisLimit(2100 * scale);
        setYW_fadeLength(900 * scale);

        System::IniConf::GfxSkyDistance.Value = (int32_t)(baseSkyDistance * scale);
        System::IniConf::GfxSkyLength.Value = (int32_t)(baseSkyLength * scale);
    }
    else
    {
        _drawSectors = YW_RENDER_SECTORS_DEF;
        printf("gfx: draw distance 5 sectors (far view off), simulation %d\n", simSectors);
        setYW_normVisLimit(1400);
        setYW_fadeLength(600);

        System::IniConf::GfxSkyDistance.Value = baseSkyDistance;
        System::IniConf::GfxSkyLength.Value = baseSkyLength;
    }
}

#if UA_SYNC_ROW
// SCREEN SYNC: asks for req (src/screen_sync.h values) at once, then the frame cap; Options OK and the in-mission
// Settings page (yw_game_ui.cpp). A request the driver refuses stores nothing (false: what was in effect stays).
bool yw_ApplyScreenSync(int req, const char *who)
{
    const int eff = GFX::Engine.SetScreenSync(req);
    const int ini = System::IniConf::GfxVsync.Get<int>();
    bool ok = true;
    if ( ScreenSync::OkStore(ini, req, eff) == ScreenSync::STORE_KEEP )
    {
        printf("display: screen sync %s refused, %s stays in effect; nothing stored (%s)\n", ScreenSync::Key(req),
               ScreenSync::Key(eff), who);
        ok = false;
    }
    else
        System::SetVsyncSetting(req, who);
    GFX::Engine.ApplyFrameCap();
    return ok;
}
#endif

//Options OK
// High-DPI as it was when the game started (it is read before the window opens): a change is a restart change
static int s_highDpiAtStart = -1;
static int s_highDpiShown = -1;   // the HIGH-DPI row as Options last showed it (ON also for the native choice)
static int s_syncShown = -1;      // the SCREEN SYNC row as Options last showed it (what was in effect)
static int s_fpsLimitShown = FrameLimit::NONE; // the FRAME RATE LIMIT row as Options last showed it
static int s_monitorShown = -1;   // the MONITOR row as Options last showed it (the display the window was on)
static std::vector<std::string> s_monitorNames; // the displays as Options last listed them (the row: two or more)

// The native entry of the resolution list (display_modes.h): a row the player chose in Options (also the
// row already in use) stores or clears the native choice for the display the window is on; opening and
// closing the list touches nothing.
static void yw_ApplyNativeChoice(bool chosen, const GFX::GfxMode &m)
{
    const int idx = GFX::GFXEngine::Instance.GetGfxModeIndex(Common::Point(m.w, m.h));
    const bool native = idx >= 0 && GFX::GFXEngine::Instance.GetAvailableModes().at(idx).native;
    const int disp = System::WindowDisplay();
    switch ( DisplayModes::NativeAfterOk(chosen, native, GFX::Engine.NativeNeedsPixels(), System::DisplayScaled(disp)) )
    {
    case DisplayModes::NATIVE_SET:
        System::SetNativeChoice(Common::Point(m.w, m.h), disp);
        break;
    case DisplayModes::NATIVE_CLEAR:
        System::SetNativeChoice(Common::Point(), -1);
        break;
    default:
        break;
    }
}

void UserData::sb_0x46aa8c()
{
    NC_STACK_ypaworld *yw = p_YW;
    _gfxSaveFailed = false;   // a graphics save below that fails: no restart offer (the saving-failed notice is up)

    bool forceChange = false;
    Common::Point resolution;

    if ( _settingsChangeOptions & 0x200 )
    {
        if ( confSoundFlags & World::SF_CDSOUND )
        {
            soundFlags |= World::SF_CDSOUND;
            yw->_preferences |= World::PREF_CDMUSICDISABLE;

            SFXEngine::SFXe.SetMusicIgnoreCommandsFlag(true);
            if ( shelltrack )
            {
                SFXEngine::SFXe.SetMusicTrack(shelltrack, shelltrack__adv.min_delay, shelltrack__adv.max_delay);
                SFXEngine::SFXe.PlayMusicTrack();
            }
        }
        else
        {
            soundFlags &= ~World::SF_CDSOUND;
            yw->_preferences &= ~World::PREF_CDMUSICDISABLE;

            SFXEngine::SFXe.StopMusicTrack();
            SFXEngine::SFXe.SetMusicIgnoreCommandsFlag(false);
        }

    }

    if ( _settingsChangeOptions & 2 )
    {
        if ( confSoundFlags & World::SF_INVERTLR )
        {
            soundFlags |= World::SF_INVERTLR;
            SFXEngine::SFXe.setReverseStereo(1);
        }
        else
        {
            soundFlags &= ~World::SF_INVERTLR;
            SFXEngine::SFXe.setReverseStereo(0);
        }
    }

    if ( _settingsChangeOptions & 0x10 )
    {
        if ( confGFXFlags & World::GFX_FLAG_FARVIEW )
        {
            GFXFlags |= World::GFX_FLAG_FARVIEW;
            p_YW->SetFarView(true);
        }
        else
        {
            GFXFlags &= ~World::GFX_FLAG_FARVIEW;
            p_YW->SetFarView(false);
        }
    }

    if ( _settingsChangeOptions & 8 )
    {
        if ( confGFXFlags & World::GFX_FLAG_SKYRENDER )
        {
            GFXFlags |= World::GFX_FLAG_SKYRENDER;
            yw->setYW_skyRender(1);
        }
        else
        {
            GFXFlags &= ~World::GFX_FLAG_SKYRENDER;
            yw->setYW_skyRender(0);
        }

    }

    if ( _settingsChangeOptions & 0x800 )
    {
        if ( confGFXFlags & World::GFX_FLAG_SOFTMOUSE )
        {
            GFXFlags |= World::GFX_FLAG_SOFTMOUSE;
            yw->_preferences |= World::PREF_SOFTMOUSE;
            GFX::Engine.setWDD_cursor(1);
        }
        else
        {
            GFXFlags &= ~World::GFX_FLAG_SOFTMOUSE;
            yw->_preferences &= ~World::PREF_SOFTMOUSE;
            GFX::Engine.setWDD_cursor(0);
        }

    }

    if ( _settingsChangeOptions & 0x20 )
    {
        enemyIndicator = confEnemyIndicator;

        if ( enemyIndicator )
            p_YW->_preferences |= World::PREF_ENEMYINDICATOR;
        else
            p_YW->_preferences &= ~World::PREF_ENEMYINDICATOR;
    }

    if ( _settingsChangeOptions & 0x40 )
    {
        fxnumber = confFxNumber;
        yw->_fxLimit = fxnumber;
    }

    if ( _settingsChangeOptions & 0x100 )
    {
        musicVolume = confMusicVolume;

        SFXEngine::SFXe.SetMusicVolume(confMusicVolume);
    }

    if ( _settingsChangeOptions & 0x80 )
    {
        soundVolume = confSoundVolume;
        SFXEngine::SFXe.setMasterVolume(soundVolume);
    }

    if ( _settingsChangeOptions & 1 )
    {
        const bool sizeChanged = _gfxMode != p_YW->_gfxMode && _gfxMode;
        const bool chosen = sizeChanged || _resRowPicked;   // an explicit row choice counts even at the same size
        if ( chosen )
            _resChosenThisSession = true;
        if ( sizeChanged )
        {
            _gfxModeLastGood = Common::Point(p_YW->_gfxMode.w, p_YW->_gfxMode.h);
            p_YW->_gfxMode = _gfxMode;
        }
        NoteResFitAnswered(UserName); // a size chosen in Options: the start-up question is never asked
        if ( p_YW->_gfxMode )
            yw_ApplyNativeChoice(chosen, p_YW->_gfxMode);
    }
#ifdef UA_VR_ENABLED
    // RESTORE VR DEFAULTS also resets "videomode" (_gameDefaultRes),
    // which the resolution list never touches.
    if ( s_vrResRestorePending )
        yw_VRResetResolution(p_YW);
    s_vrResRestorePending = false;
#endif

    if ( _settingsChangeOptions & 0x1000 )
    {
        if ( !conf3DGuid.empty() )
        {
            if ( StriCmp(conf3DGuid, win3d_guid) )
            {
                win3d_name = conf3DName;
                win3d_guid = conf3DGuid;

                GFX::Engine.SetDeviceByGUID(win3d_guid); //Save to file current gfx device

                p_YW->_gfxMode = Common::Point(GFX::DEFAULT_WIDTH, GFX::DEFAULT_HEIGHT);
                forceChange = true;
            }
        }
    }

    if ( _settingsChangeOptions & 4 )
    {
        if ( confGFXFlags & World::GFX_FLAG_16BITTEXTURE )
        {
            GFXFlags |= World::GFX_FLAG_16BITTEXTURE;
            GFX::Engine.setWDD_16bitTex(1);
        }
        else
        {
            GFXFlags &= ~World::GFX_FLAG_16BITTEXTURE;
            GFX::Engine.setWDD_16bitTex(0);
        }

        forceChange = true;
    }

    if ( _settingsChangeOptions & 0x400 )
    {
        if ( confGFXFlags & World::GFX_FLAG_WINDOWED )
            GFXFlags |= World::GFX_FLAG_WINDOWED;
        else
            GFXFlags &= ~World::GFX_FLAG_WINDOWED;

        forceChange = true;
    }

    if ( _settingsChangeOptions & 0x2000 )
    {
        // "Modernised Videos". Nothing to reinitialise — the next movie asks
        // TMovie which file to open — so no forceChange here.
        if ( confMovieHDEnabled )
            yw->_preferences |= World::PREF_MOVIEHD;
        else
            yw->_preferences &= ~World::PREF_MOVIEHD;

#ifndef __ANDROID__
        // under the look rules the tick box is the cutscenes' own choice (ADVANCED shows it as On / Off)
        if ( GfxSettings::LookMode() )
        {
            confVideos = confMovieHDEnabled ? GfxSettings::VIDEOS_HD : GfxSettings::VIDEOS_1998;
            _settingsChangeOptions |= 0x10000;
        }
#endif
        System::TMovie::SetHDEnabled(GfxSettings::VideosHd(confMovieHDEnabled));
    }

    if ( _settingsChangeOptions & 0x4000 )
    {
        // "Fullscreen Movies". Like the HD toggle, the next movie just asks
        // TMovie how to frame itself, so nothing needs reinitialising.
        if ( confMovieFillEnabled )
            yw->_preferences |= World::PREF_MOVIEFILL;
        else
            yw->_preferences &= ~World::PREF_MOVIEFILL;

        System::TMovie::SetFillEnabled(confMovieFillEnabled);
    }

    if ( _settingsChangeOptions & 0x8000 )
    {
        // "Wall Signatures". Textures already uploaded keep whatever they were
        // built with, so the change shows on the next level load — no
        // forceChange, because re-creating the video mode would not re-decode
        // the sheets either.
        if ( confWallSigEnabled )
            yw->_preferences |= World::PREF_WALLSIG;
        else
            yw->_preferences &= ~World::PREF_WALLSIG;

        HDTex::SetSignaturesEnabled(confWallSigEnabled);
    }

    if ( _settingsChangeOptions & 0x80000 )
        yw_SetShowFps(confShowFps);   // Show frame rate: shown from the next mission frame, no restart
    if ( _settingsChangeOptions & 0x100000 )
        Newcomer::SetTipsOn(p_YW, confTips); // Beginner tips: this profile, from the next mission
    if ( _settingsChangeOptions & 0x200000 )
    {   // Help stuck aircraft: from the next mission, saved with the profile (src/flyer_recovery.h)
        FlyerRecovery::SetChoice(confFlyerRecovery);
        printf("options: stuck aircraft recovery %s\n", FlyerRecovery::Key(confFlyerRecovery));
    }
    if ( _settingsChangeOptions & 0x400000 )
    {   // co-op display choices: at once, saved with the profile (src/coop_prefs.h)
        CoopPrefs::Current() = confCoop;
        printf("options: co-op awards %s, hide invite codes %s, player colours %s, show pings %s\n", CoopPrefs::OnOff(confCoop.awards),
               CoopPrefs::OnOff(confCoop.hideCodes), CoopPrefs::ColoursKey(confCoop.seatColours), CoopPrefs::OnOff(confCoop.pings));
    }
    if ( _settingsChangeOptions & 0x800000 )
    {   // Turn the Host Station: at once, saved with the profile (src/station_turn_game.h)
        StationTurnGame::g_solo = confStationTurning;
        printf("options: station turning %s\n", confStationTurning ? "on" : "off");
    }

    if ( _settingsChangeOptions & 0x40000 )
    {
        // View shape: applies at once (a shader value), saved with the graphics settings.
        if ( confViewShape != GfxSettings::GetViewShape() )
        {
            GfxSettings::SetViewShape(confViewShape);
            if ( !GfxSettings::Save() )
                _gfxSaveFailed = true;
            printf("gfx: view shape %s (Options)\n", confViewShape == GfxSettings::VIEWSHAPE_WIDE ? "wide" : "round (1998)");
        }
    }

    if ( _settingsChangeOptions & 0x10000 )
    {
        // Graphics preset / per-feature levels: saved now, applied at the next
        // level load (V2 + draw distance directly, models via a set reload).
        // LOOK + QUALITY first (they reset the per-feature rows), then the per-feature rows as set.
        {
#ifdef __ANDROID__
            // the Quest app keeps the preset rules (its own LOOK row; gfx_look.h is desktop)
            GfxSettings::SetPreset(confGfxPreset >= 0 ? confGfxPreset : GfxLook::PresetFor(confLook, confQuality));
#else
            GfxSettings::SetLookQuality(confLook, confQuality);
#endif
            // a device row (render scale) keeps its level through SetLookQuality: set (or clear) it as shown
            for (int f = 0; f < std::min(GfxSettings::FeatureCount(), 32); f++)
                if ( confGfxOverride[f] >= 0 || GfxSettings::DeviceRow(f) )
                    GfxSettings::SetOverride(f, confGfxOverride[f]);
            GfxSettings::SetSkies(confGfxSkies);
            GfxSettings::SetDrawOwn(confDrawOwn);
            GfxSettings::SetVideos(confVideos);
            if ( !GfxSettings::Save() )
                _gfxSaveFailed = true;
            // cutscenes follow the look (or the own choice)
            System::TMovie::SetHDEnabled(GfxSettings::VideosHd((yw->_preferences & World::PREF_MOVIEHD) != 0));
        }
    }

    if ( _settingsChangeOptions & 0x20000 )
    {
        // Screen fit: the menus' box changes at once, a mission's logical size at its start;
        // saved with the profile (video section). High-DPI: stored, applies at the next start.
        if ( confAspect != GFX::Engine.PlayerAspect() || confUiSize != GFX::Engine.PlayerUiSize() )
        {
            GFX::Engine.SetDisplayLayout(confAspect, confUiSize);
            printf("screen fit: aspect %s, interface %s (Options)\n", DisplayLayout::AspectKey(confAspect),
                   DisplayLayout::UiSizeKey(confUiSize));
        }
        // the row as shown (ON also while the native choice gives the high-DPI drawable): turning it
        // OFF clears the native choice too, so the two never disagree
        if ( confHighDpi != (s_highDpiShown > 0) )
        {
            if ( DisplayModes::NativeAfterHighDpiRow(s_highDpiShown > 0, confHighDpi) == DisplayModes::NATIVE_CLEAR )
                System::SetNativeChoice(Common::Point(), -1);
            if ( confHighDpi != System::HighDpiSetting() )
                System::SetHighDpiSetting(confHighDpi);
        }
        if ( confTvMode != GFX::Engine.PlayerTvMode() )
        {
            GFX::Engine.SetTvMode(confTvMode);
            printf("screen fit: tv mode %s (Options)\n", DisplayLayout::TvModeKey(confTvMode));
        }
#if UA_SYNC_ROW
        // Screen sync: only a switched row asks for a change (an adaptive 2 stays 2 while the row stays ON),
        // applied at once with the frame cap, no restart. A request the driver refuses stores nothing and the
        // row shows what is in effect again.
        const int req = ScreenSync::OkRequest(s_syncShown > 0, confScreenSync, System::VsyncSetting());
        if ( req >= 0 )
        {
            if ( !yw_ApplyScreenSync(req, "Options") )
                confScreenSync = ScreenSync::RowOn(GFX::Engine.SyncInEffect());
            s_syncShown = confScreenSync ? 1 : 0;
        }
#endif
#if UA_FPSLIMIT_ROW
        // Frame rate limit: only a changed row asks for a change (a hand-set gfx.maxfps the row does not list stays
        // as it is while the row shows it); stored beside the other display choices, applied at once
        const int fpsReq = FrameLimit::OkRequest(s_fpsLimitShown, confFpsLimit);
        if ( fpsReq != FrameLimit::NONE )
        {
            System::SetFrameLimitSetting(fpsReq);
            s_fpsLimitShown = fpsReq;
            GFX::Engine.ApplyFrameCap();
        }
#endif
#if UA_MONITOR_ROW
        // Monitor: a changed row stores the display it showed (by its name, found in a fresh list) for the next start
        // (the restart is offered below); a display unplugged while the page was open is not replaced by another one
        if ( MonitorChoice::OkStores(s_monitorShown, confMonitor) )
        {
            const std::vector<std::string> fresh = System::DisplayNames();
            const int target = MonitorChoice::OkTarget(confMonitor, s_monitorNames, fresh);
            if ( target >= 0 )
            {
                System::SetMonitorSetting(target, fresh[target]);
                confMonitor = s_monitorShown = target;
            }
            else
            {
                printf("options: monitor %s is no longer connected: nothing stored\n",
                       MonitorChoice::Caption(confMonitor, s_monitorNames[confMonitor]).c_str());
                confMonitor = s_monitorShown = MonitorChoice::RowAtOpen(System::MonitorSetting(), System::WindowDisplay(), (int)fresh.size());
            }
            s_monitorNames = fresh;
        }
#endif
#if UA_BACKGROUND_ROW
        // In background: stored and in force from the window's next change (a window in front now has nothing to undo)
        if ( BackgroundMode::Normalize(confBackground) != System::BackgroundSetting() )
            System::SetBackgroundSetting(confBackground);
#endif
    }

    if ( forceChange )
    {
        yw->SetGameShellVideoMode( IsWindowedFlag() );

        int v24 = 0;
        for (const GFX::GfxMode &nod : GFX::GFXEngine::Instance.GetAvailableModes())
        {
            if ( yw->_gfxMode == nod )
            {
                _gfxModeIndex = v24;
                video_button->SetText(1156, yw_ShellResCaption(nod));

                break;
            }

            v24++;
        }
    }

    if ( confCommanderChanged && confCommander != AITune::Choice() )
    {
        // ENEMY COMMANDERS: from the next mission start (src/aituning.h); saved with the profile
        AITune::SetChoice(confCommander);
        printf("options: enemy commanders %s from the next mission\n", AITune::ChoiceKey(confCommander));
    }
    confCommanderChanged = false;

    _settingsChangeOptions = 0;
    _resRowPicked = false;
    EnvMode = ENVMODE_TITLE;

    confGfxAdvanced = false;
    if ( gfxadv_button )
        gfxadv_button->HideScreen();
    video_button->HideScreen();

    if ( video_listvw.IsOpen() )
        p_YW->GuiWinClose( &video_listvw );

    if ( d3d_listvw.IsOpen() )
        p_YW->GuiWinClose( &d3d_listvw );

    NC_STACK_button::button_66arg v38;
    v38.field_4 = 2;
    v38.butID = 1156;

    video_button->SetState(&v38);

    v38.butID = 1172;
    video_button->SetState(&v38);

    titel_button->ShowScreen();

    // a change that only a new start shows (the interface pack / style, High-DPI): offer the restart
    // (asked from GameShellUiHandleInput: a confirm box that called this one closes after it)
    // a save that failed (now, or earlier and not fixed since: GfxSettings::UnsavedChanges) means the settings in force
    // are not on disk: never a restart then
    if ( _gfxSaveFailed || GfxSettings::UnsavedChanges() )
        printf("gfx: graphics settings not saved: no restart offered\n");
    else if ( HDTex::UiRestartPending() || (s_highDpiAtStart >= 0 && (System::HighDpiSetting() ? 1 : 0) != s_highDpiAtStart) ||
              System::DisplayRestartDue() || System::MonitorRestartDue() )
        _restartPromptDue = true;
}

// confirm box captions and widths for the two-button modes (7 restart, 8 look choice); ShowConfirmDialog
// puts the 1998 OK / CANCEL back for every other mode
static void yw_ConfirmButtons(NC_STACK_ypaworld *yw, NC_STACK_button *b, const std::string &left, int leftId,
                              const std::string &right, int rightId)
{
    NC_STACK_button::button_arg76 xy;
    // two wider buttons, inside the box (the 1998 OK / CANCEL are an eighth of the screen)
    xy.ypos = -1;
    xy.width = yw->_screenSize.x * 0.22;
    xy.butID = leftId;
    xy.xpos = yw->_screenSize.x * 0.26;
    b->setXYWidth(&xy);
    xy.butID = rightId;
    xy.xpos = yw->_screenSize.x * 0.52;
    b->setXYWidth(&xy);
    b->SetText(leftId, left);
    b->SetText(rightId, right);
}

// the restart / look-choice boxes sit over the title menu: its buttons go while the box is up (their captions are
// drawn on the text layer, over the box), and come back when it closes (GameShellUiHandleInput)
static bool s_titleHiddenForBox = false;
static void yw_HideTitleForBox(UserData *u)
{
    if ( u->EnvMode == ENVMODE_TITLE && u->titel_button )
    {
        u->titel_button->HideScreen();
        s_titleHiddenForBox = true;
    }
}

void UserData::ShowRestartPrompt()
{
    yw_HideTitleForBox(this);
    ShowConfirmDialog(7, Locale::Text::Advanced(Locale::ADV_RESTART_NOTE), "", 0);
    yw_ConfirmButtons(p_YW, confirm_button, Locale::Text::Advanced(Locale::ADV_RESTART_NOW), 1300,
                      Locale::Text::Advanced(Locale::ADV_RESTART_LATER), 1301);
    printf("shell: restart prompt shown\n");
}

void UserData::ShowLookChoice()
{
    // 1998 on the left, REFORGED on the right; Enter / OK (and Esc) = REFORGED, the default
    yw_HideTitleForBox(this);
    ShowConfirmDialog(8, Locale::Text::Advanced(Locale::ADV_CHOOSE_TITLE), Locale::Text::Advanced(Locale::ADV_CHOOSE_LINE), 0);
    yw_ConfirmButtons(p_YW, confirm_button, Locale::Text::Advanced(Locale::ADV_LOOK_1998), 1301,
                      "> " + Locale::Text::Advanced(Locale::ADV_LOOK_REFORGED) + " <", 1300);
    printf("shell: first-start look choice shown\n");
}

// "New to Urban Assault? Start here:" (src/newcomer.h): START HERE (Enter / OK) on the left, NO THANKS (Esc) on the right
static void yw_ShowNewcomerCard(UserData *u)
{
    yw_HideTitleForBox(u);
    u->ShowConfirmDialog(ConfirmBox::NEWCOMER, Locale::Text::Advanced(Locale::ADV_NEW_TITLE1), Locale::Text::Advanced(Locale::ADV_NEW_TITLE2), 0);
    yw_ConfirmButtons(u->p_YW, u->confirm_button, "> " + Locale::Text::Advanced(Locale::ADV_NEW_START) + " <", 1300,
                      Locale::Text::Advanced(Locale::ADV_NEW_NOTHANKS), 1301);
    Newcomer::TitleCardShown(u->p_YW);
}
static bool s_newcomerChecked = false;   // the title card was considered on this title visit
static bool s_joinLinkVisit = false;     // a join link's question was shown on this title visit (no training card)

// "Join this game?": the game was started by a join link (src/join_link.h, src/title_boxes.h); JOIN opens Join a friend
// with the link's invite filled in (src/join_offer.h: the link comes first), BACK / Esc drops the link
// A join link across RESTART NOW (src/join_link.h): the old start leaves a note when its link was answered; the new
// start reads it once, before the title's boxes (the launchers start the engine again with the original arguments)
static const char *kJoinLinkNote = "env:joinlink_restart.txt";

void yw_JoinLinkNoteRestart()
{
    const std::string note = JoinLink::RestartNote((unsigned long)time(nullptr));
    if ( note.empty() )
        return;
    if ( uaReplaceFile(kJoinLinkNote, note) )
        printf("[JOINLINK] restart: the link was answered; the new start will not ask again\n");
    else
        printf("[JOINLINK] restart: could not leave the note (a launcher may ask again)\n");
}

static void yw_JoinLinkReadNote()
{
    std::string note;
    {
        FSMgr::FileHandle f = uaOpenFile(kJoinLinkNote, "rb");
        if ( !f.OK() )
            return;
        char buf[512];
        const size_t n = f.read(buf, sizeof(buf));
        note.assign(buf, n);
    }
    uaDeleteFile(kJoinLinkNote);   // read once
    if ( JoinLink::DropAfterRestart(note, (unsigned long)time(nullptr)) )
        printf("[JOINLINK] the link was answered before the restart: dropped, the title does not ask again\n");
}

static FreshPress s_joinLinkFresh;   // only a fresh press after "Join this game?" showed answers it (src/fresh_press.h)
static uint32_t s_joinLinkFrame = 0;

static void yw_ShowJoinLinkBox(UserData *u)
{
    yw_HideTitleForBox(u);
    u->ShowConfirmDialog(ConfirmBox::JOIN_LINK, Locale::Text::Advanced(Locale::ADV_JL_TITLE), Locale::Text::Advanced(Locale::ADV_JL_LINE), 0);
    yw_ConfirmButtons(u->p_YW, u->confirm_button, "> " + Locale::Text::Advanced(Locale::ADV_JL_JOIN) + " <", 1300,
                      Locale::Text::Advanced(Locale::ADV_JL_BACK), 1301);
    s_joinLinkVisit = true;
    NC_STACK_winp::TakePadPresses();   // only controller presses made while the question is up answer it
    s_joinLinkFrame = 0;
    s_joinLinkFresh.Changed(0);
    printf("[JOINLINK] the title asks: join this game?\n");
#ifdef UA_TEST_HOOKS
    Newcomer::RequestShotFor("joinlink_question");
#endif
}

// "640 x 480" as the Options list writes it
static std::string yw_SizeText(const Common::Point &p)
{
    return GFX::GfxMode::GenName(p.x, p.y);
}

static void yw_FillSize(std::string *s, const std::string &v)
{
    size_t at = s->find("%s");
    if ( at != std::string::npos )
        s->replace(at, 2, v);
}

// The game resolution (missions) to mode m: the profile's "videomode" and ";#!gfxmode" and the Options
// page's pending choice (as yw_VRResetResolution); it applies at the next mission start, the menus keep theirs.
static void yw_SetGameResolution(UserData *u, const GFX::GfxMode &m)
{
    NC_STACK_ypaworld *yw = u->p_YW;
    yw->_gfxMode = m;
    yw->_gameDefaultRes = Common::Point(m.w, m.h);
    u->_gfxMode = m;
    const int idx = GFX::GFXEngine::Instance.GetGfxModeIndex(Common::Point(m.w, m.h));
    u->_gfxModeIndex = idx < 0 ? 0 : idx;
    u->video_listvw.selectedEntry = u->_gfxModeIndex;
    u->game_default_res = (m.w << 12) | m.h;
}

// the mode-list entry of the screen's own size, if offered (false: keep what the profile has)
static bool yw_DesktopMode(GFX::GfxMode *out, Common::Point *desk)
{
    Common::Point d;
    if ( !System::DesktopSize(&d) )
        return false;
    *desk = d;
    for (const GFX::GfxMode &m : GFX::GFXEngine::Instance.GetAvailableModes())
        if ( m.w == d.x && m.h == d.y )
        {
            *out = m;
            return true;
        }
    return false;
}

// the screen's own size: borderless at the desktop's size always works, so the 1998 "not all resolutions ...
// black screen" warning is not shown for it
static bool yw_IsDesktopSize(const GFX::GfxMode &m)
{
    Common::Point d;
    return System::DesktopSize(&d) && m.w == d.x && m.h == d.y;
}

// Not in test harnesses (their profiles and screenshots stay as they are) unless UA_RES_FIT=1;
// UA_RES_FIT=0 turns it off. Never in VR (the VR layer plays at its own 2D size) or on the Quest.
static bool yw_ResFitAllowed()
{
#ifdef __ANDROID__
    return false;
#else
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false;
#endif
    if ( GFX::Engine.VRMode() )
        return false;
    if ( const char *e = getenv("UA_RES_FIT") )
        return e[0] && e[0] != '0';
    return !GfxSettings::HarnessRun();
#endif
}

// SAVE/<profile>/resfit.txt: the start-up question was answered for this profile. A file of its own because
// 0.8.5 and older rewrite user.txt without lines they do not know (";#!resfit" is written too, for reading).
static std::string yw_ResFitFile(const std::string &profile)
{
    return fmt::sprintf("save:%s/resfit.txt", profile);
}

// The side file is there and says "resfit = 1" (an empty or partial file is not an answer).
static bool yw_ResFitFileSeen(const std::string &profile)
{
    if ( profile.empty() )
        return false;
    FSMgr::FileHandle *f = uaOpenFileAlloc(yw_ResFitFile(profile), "r");
    if ( !f )
        return false;
    bool yes = false;
    std::string line;
    while ( f->ReadLine(&line) )
        if ( line.compare(0, 6, "resfit") == 0 && line.find('1') != std::string::npos )
            yes = true;
    delete f;
    return yes;
}

void UserData::NoteResFitAnswered(const std::string &profile)
{
    _resFitAsked = true;
    if ( profile.empty() || yw_ResFitFileSeen(profile) )
        return;
    const std::string data = "; the start-up resolution question was answered for this profile (never asked again)\nresfit = 1\n";
    if ( !uaReplaceFile(yw_ResFitFile(profile), data) )
        printf("display: could not write %s (the question may come back)\n", yw_ResFitFile(profile).c_str());
}

void UserData::ResetProfileVideo()
{
    // a profile without resolution lines means the 1998 default (640 x 480, full screen), never the size or
    // window flag of the profile that was open before
    _savedMode = Common::Point();
    _resFitAsked = false;
    _resFitPromptDue = false;
    GFXFlags &= ~World::GFX_FLAG_WINDOWED;
    const GFX::GfxMode d = GFX::GFXEngine::Instance.sub_41F68C();
    _resChosenThisSession = false;
    p_YW->_gfxMode = d;
    p_YW->_gameDefaultRes = Common::Point(d.w, d.h);
    _gfxMode = d;
    const int idx = GFX::GFXEngine::Instance.GetGfxModeIndex(Common::Point(d.w, d.h));
    _gfxModeIndex = idx < 0 ? 0 : idx;
}

// progress: what the parser saw in this profile (a completed level, player statistics or play time; reset before
// each profile is read) or a mission / restart save in its folder (*.sgm, *.rst, *.fin)
static bool yw_ProfileHasProgress(UserData *u, const std::string &profile)
{
    if ( u->_profileProgress )
        return true;
    if ( profile.empty() )
        return false;
    FSMgr::DirIter dir = uaOpenDir(fmt::sprintf("save:%s", profile));
    if ( dir )
    {
        FSMgr::iNode *n;
        while ( dir.getNext(&n) )
        {
            const std::string name = n->getName();
            if ( n->getType() == FSMgr::iNode::NTYPE_FILE && name.size() > 4 && name[name.size() - 4] == '.' &&
                 (!StriCmp(name.substr(name.size() - 3), "sgm") || !StriCmp(name.substr(name.size() - 3), "rst") ||
                  !StriCmp(name.substr(name.size() - 3), "fin")) )
                return true;
        }
    }
    return false;
}

// for the beginner tips (src/newcomer.cpp): this profile's progress, and mission saves in any other profile folder
bool yw_ProfileHasProgressNow(UserData *u, const std::string &profile)
{
    return yw_ProfileHasProgress(u, profile);
}

bool yw_OtherProfileHasSaves(const std::string &profile)
{
    FSMgr::DirIter save = uaOpenDir("save:");
    if ( !save )
        return false;
    FSMgr::iNode *d;
    while ( save.getNext(&d) )
    {
        if ( d->getType() != FSMgr::iNode::NTYPE_DIR || d->getName() == "." || d->getName() == ".." ||
             !StriCmp(d->getName(), profile) )
            continue;
        FSMgr::DirIter dir = uaOpenDir(fmt::sprintf("save:%s", d->getName()));
        if ( !dir )
            continue;
        FSMgr::iNode *n;
        while ( dir.getNext(&n) )
        {
            const std::string name = n->getName();
            if ( n->getType() == FSMgr::iNode::NTYPE_FILE && name.size() > 4 && name[name.size() - 4] == '.' &&
                 (!StriCmp(name.substr(name.size() - 3), "sgm") || !StriCmp(name.substr(name.size() - 3), "rst") ||
                  !StriCmp(name.substr(name.size() - 3), "fin")) )
                return true;
        }
    }
    return false;
}

void UserData::FitResolutionAfterLoad(const std::string &profile)
{
    _resFitPromptDue = false;
    if ( yw_ResFitFileSeen(profile) )
        _resFitAsked = true;
    DisplayFit::Profile p;
    p.firstSetup = GfxSettings::NewPlayerStart();
    p.saved = DisplayLayout::Size(_savedMode.x, _savedMode.y);
    p.windowed = IsWindowedFlag();
    p.hasProgress = yw_ProfileHasProgress(this, profile);
    p.asked = _resFitAsked;
    GFX::GfxMode m;
    Common::Point desk;
    const bool offered = yw_DesktopMode(&m, &desk);
    const DisplayFit::Action a = DisplayFit::Decide(p, DisplayLayout::Size(desk.x, desk.y), offered, yw_ResFitAllowed());
    printf("display: profile %s: saved %dx%d%s, %s, %s%s -> %s\n", profile.c_str(), _savedMode.x, _savedMode.y,
           p.windowed ? " windowed" : "", p.hasProgress ? "progress" : "no progress", p.asked ? "answered" : "not asked",
           p.firstSetup ? ", new player's first start" : "",
           a == DisplayFit::FIT_APPLY ? "screen size" : (a == DisplayFit::FIT_ASK ? "ask" : "as saved"));
    if ( a == DisplayFit::FIT_APPLY )
    {
        // a new player (first start after the setup) or a brand-new profile: 640 x 480 is the default, not a choice
        _gfxModeLastGood = Common::Point(p_YW->_gfxMode.w, p_YW->_gfxMode.h);
        yw_SetGameResolution(this, m);
        NoteResFitAnswered(profile); // recorded: never asked, never changed again
        printf("display: %s at 640 x 480: game resolution %d x %d (the screen's own size)\n",
               p.firstSetup ? "new player's first start" : "new profile", m.w, m.h);
    }
    else if ( a == DisplayFit::FIT_ASK )
    {
        _resFitDesk = desk;
        _resFitProfile = profile;
        _resFitPromptDue = true;
        printf("display: profile at 640 x 480: the title screen offers %d x %d once\n", desk.x, desk.y);
    }
}

void UserData::ShowResFitPrompt()
{
    _resFitPromptDue = false;
    const std::string cur = yw_SizeText(Common::Point(p_YW->_gfxMode.w, p_YW->_gfxMode.h));
    const std::string own = yw_SizeText(_resFitDesk);
    std::string l1 = Locale::Text::Advanced(Locale::ADV_RESFIT_NOW), l2 = Locale::Text::Advanced(Locale::ADV_RESFIT_ASK);
    std::string use = Locale::Text::Advanced(Locale::ADV_RESFIT_USE), keep = Locale::Text::Advanced(Locale::ADV_RESFIT_KEEP);
    yw_FillSize(&l1, cur);
    yw_FillSize(&l2, own);
    yw_FillSize(&use, own);
    yw_FillSize(&keep, cur);
    // USE (the default: Enter / OK) on the left, KEEP (Esc) on the right
    yw_HideTitleForBox(this);
    ShowConfirmDialog(9, l1, l2, 0);
    yw_ConfirmButtons(p_YW, confirm_button, "> " + use + " <", 1300, keep, 1301);
    printf("shell: resolution prompt shown (%s -> %s)\n", cur.c_str(), own.c_str());
}


void UserData::sub_46DC1C()
{
    // closed to new players BEFORE the start is announced: nobody can be let in too late for it
    int closed = NC_STACK_windp::LOCK_STARTED;
    p_YW->_netDriver->LockSession(&closed);

    // (a shared station: what is checked is the connections that are there NOW, for this level; otherwise the
    // session opens again and the caller tries again: the automatic start, or the player's START)
    if ( g_netShared.Host() )
    {
        std::string waiting;
        std::set<uint64_t> checked;   // the start's set (GO / Restart): only its seats are checked
        for ( const NetSeats::Binding &b : g_netShared.startSet )
            checked.insert(b.conn);
        if ( !yw_NetSharedDataConfirmed(p_YW, &waiting, g_netShared.startSet.empty() ? nullptr : &checked) )
        {
            int open = NC_STACK_windp::LOCK_OPEN;
            p_YW->_netDriver->LockSession(&open);
            fmt::printf("[SHARED] start held: the mission data of %s is not confirmed yet\n", waiting);
            return;
        }
    }

    uamessage_load lvlMsg;
    lvlMsg.msgID = UAMSG_LOAD;
    lvlMsg.owner = 0;
    lvlMsg.level = netLevelID;
    if ( g_netShared.Host() )
    {
        // a shared station: this start's id, made now and named in the start message (header count field, unused by
        // the start message): every loaded receipt, BEGIN, END and co-op message of this start carries it, and its low
        // byte goes on every shared message, so nothing of an earlier start of the same level is taken for this one
        g_netShared.startId = CoopFlow::MakeStartId(g_netShared.startId, SDL_GetTicks() * 2654435761u ^ (uint32_t)netLevelID << 20);
        lvlMsg.msgCnt = g_netShared.startId;
        fmt::printf("[SHARED] host: start %08x (serial %u, tag %d) for level %d\n", g_netShared.startId,
                    CoopFlow::StartSerial(g_netShared.startId), (int)CoopFlow::StartTag(g_netShared.startId), netLevelID);
    }
#ifdef UA_TEST_HOOKS
    // UA_TEST_SHARED_LOADLVL=<level>: the start names another mission than the one agreed (a guest must refuse it)
    if ( const char *ll = getenv("UA_TEST_SHARED_LOADLVL") )
    {
        lvlMsg.level = atoi(ll);
        fmt::printf("[NET-TEST] the start names level %d instead of %d\n", (int)lvlMsg.level, netLevelID);
    }
#endif

    // a resume of the host's saved co-op game: the host starts alone, its guests get their start as friends joining the
    // running mission (src/coop_save_net.h); no start goes to anyone now
    if ( !CoopSaveNet::HostStartsAlone() )
        p_YW->NetBroadcastMessage(&lvlMsg, sizeof(lvlMsg), true);
    else
        fmt::printf("[SHARED] host: start %08x resumes a saved game: the host starts alone, its guests follow\n", lvlMsg.msgCnt);

#ifdef UA_TEST_HOOKS
    // UA_TEST_SHARED_BADCELL on a shared host: a sector snapshot and a building's completion right behind the start,
    // before any guest has the map (each guest must drop them, not crash)
    if ( g_netShared.Host() && getenv("UA_TEST_SHARED_BADCELL") )
    {
        uamessage_sharedCells m;
        m.msgID = UAMSG_SHAREDCELLS;
        m.owner = 1;
        m.level = netLevelID;
        m.count = 1;
        m.cells[0].index = 3;
        m.cells[0].health[4] = 200;
        p_YW->NetBroadcastMessage(&m, sizeof(m), true);
        uamessage_shared b;
        b.msgID = UAMSG_SHARED;
        b.owner = 1;
        b.kind = uamessage_shared::KIND_BUILT;
        b.level = netLevelID;
        b.value[0] = 2;
        b.value[1] = 2;
        p_YW->NetBroadcastMessage(&b, sizeof(b), true);
        fmt::printf("[NET-TEST] host sent a sector snapshot and a building completion behind the start\n");
    }
#endif
    p_YW->_netDriver->FlushBroadcastBuffer();

    CoopPage::Versus::Stop();
    envAction.action = EnvAction::ACTION_NETPLAY;
    envAction.params[0] = netLevelID;
    network_listvw.firstShownEntries = 0;
    envAction.params[1] = netLevelID;

    yw_NetPrintStartInfo();
}


int UserData::ypaworld_func158__sub0__sub7()
{
    FSMgr::FileHandle *fl = uaOpenFileAlloc(fmt::sprintf("save:%s/sgisold.txt",UserName), "r");
    if ( !fl )
        return 0;

    delete fl;
    return 1;
}



std::string OptionsRowText(const OptionsPages::Text &t);

void UserData::ShowToolTip(int id)
{
    // the Options pages' newer buttons and rows (SOUND, GAME, their Back, the rows built from the row table): the
    // row's own hint on hover too, as the keys' focus shows it
    if ( EnvMode == ENVMODE_SETTINGS )
    {
        const OptionsPages::Row *row = OptionsPages::ByButton(id);
        if ( row && ((row->flags & OptionsPages::ROW_BUILT) || ((row->kind == OptionsPages::KIND_PAGE ||
                     row->kind == OptionsPages::KIND_BACK) && OptionsPages::InSetPage(row->target))) )
        {
            if ( row->hint.block == OptionsPages::TXT_TOOLTIP )
                p_YW->SetShowingTooltip(row->hint.id);
            else if ( row->hint.block != OptionsPages::TXT_NONE )
                p_YW->SetShowingTooltipText(OptionsRowText(row->hint));
            return;
        }
    }
    switch (id)
    {
    default:
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SAVE_LOAD:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_PROFILESCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_INPUT_SETTINGS:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_INPUTSCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_VIDEOSCREEN);
        break;

    case 1005:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SOUNDSCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_QUIT);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LANGSCREEN);
        break;

    case 1011:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_BRIEFRESET);
        break;

    case 1013:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_BRIEFFAST);
        break;

    case 1014:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_PLAYLEVEL);
        break;

    case 1015:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LOADLAST);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SKIRMISH:
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_SKIRMISH_TIP));
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_COOP:
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_COOP_TIP));
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_HELP:
    case 1052:
    case 1107:
    case 1167:
    case 1218:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_HELP);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LVLSELECTMAP);
        break;

    case 1019:
        if ( p_YW->_levelInfo.State == TLevelInfo::STATE_MENU )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_TOMAIN);
        else if ( p_YW->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_EXITDEBRIEF);
        else
            p_YW->SetShowingTooltip(Locale::TIP_MENU_BACKTOLVLSEL);
        break;

    case 1020:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_GOTOLOADSAVE);
        break;

    case 1050:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_USEJOY);
        break;

    case 1051:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_APPLY);
        break;

    case 1053:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_RESET);
        break;

    case 1054:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_CANCEL);
        break;

    case 1055:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_FFJOY);
        break;

    case 1056:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_REMOVEKEY);
        break;

    case 1061:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_ALTJOY);
        break;

    case 1101:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LOADUSER);
        break;

    case 1102:
        p_YW->SetShowingTooltip(Locale::TIP_PROFILE_DEL);
        break;

    case 1103:
        p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_NEW);
        break;

    case 1104:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SAVEUSER);
        break;

    case 1105:
        switch ( diskScreenMode )
        {
        case 1:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_SAVETHIS);
            break;
        case 2:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_LOADTHIS);
            break;
        case 3:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_NEWTHIS);
            break;
        case 4:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_DELTHIS);
            break;
        default:
            break;
        }
        break;

    case 1106:
        switch ( diskScreenMode )
        {
        case 0:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_CLOSE);
            break;
        case 1:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELSAVE);
            break;
        case 2:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELLOAD);
            break;
        case 3:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELNEW);
            break;
        case 4:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELDEL);
            break;
        default:
            break;
        }
        break;
    case 1150:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_16BITTEX);
        break;

    case 1151:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_CHANNELS);
        break;

    case 1152:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_FXVOLUME);
        break;

    case 1154:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_MUSICVOLUME);
        break;

    case 1156:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_RESOLUTION);
        break;

    case 1157:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_FARDEPTH);
        break;

    case 1159:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_EXPLODES);
        break;

    case 1160:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_SKY);
        break;

    case 1161:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_APPLY);
        break;

    case 1162:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_CLOSE);
        break;

    case 1163:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_ENEMYSIGNS);
        break;

    case 1164:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_MUSIC);
        break;

    case 1165:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_HWSWMOUSE);
        break;

    case 1166:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_WINDOWED); // windowed
        break;

    case 1172:
#ifdef UA_VR_ENABLED
        if ( VR::Active() )
            break; // the row is VR MODE in VR (no "SELECT 3D DEVICE" tip)
#endif
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SEL3DDEV);
        break;

    case 1201:
        switch ( netSelMode )
        {
        case NETSCREEN_MODE_SELECT:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSELPROV);
            break;
        case NETSCREEN_SESSION_SELECT:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSELSESS);
            break;
        case NETSCREEN_ENTER_NAME:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETPLNAME);
            break;
        case NETSCREEN_CHOOSE_MAP:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSELLVL);
            break;
        case NETSCREEN_INSESSION:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSTART);
            break;
        default:
            break;
        }
        break;

    case 1202:
        if ( netSelMode == NETSCREEN_SESSION_SELECT )
        {
            p_YW->SetShowingTooltip(Locale::TIP_MENU_SELNEWLEVEL);
        }
        else if ( netSelMode == NETSCREEN_INSESSION )
        {
            p_YW->SetShowingTooltip(Locale::TIP_MENU_SENDTOALL);
        }
        break;

    case 1203:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_NETCLOSE);
        break;

    case 1205:
        switch ( netSelMode )
        {
        case NETSCREEN_SESSION_SELECT:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETBACKPLAYER);
            break;
        case NETSCREEN_ENTER_NAME:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETBACKPROV);
            break;
        case NETSCREEN_CHOOSE_MAP:
        case NETSCREEN_INSESSION:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETBACKSESS);
            break;
        default:
            break;
        }
        break;

    case 1206:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELRESIST);
        break;

    case 1207:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELGHOR);
        break;

    case 1208:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELMYKO);
        break;

    case 1209:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELTAER);
        break;

    case 1219:
        if ( rdyStart )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NOTREADY);
        else
            p_YW->SetShowingTooltip(Locale::TIP_MENU_READY);
        break;

    case 1225:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SENDMSG);
        break;

    case 1250:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LANGCHOOSE);
        break;

    case 1251:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LANGEXIT);
        break;

    case 1252:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_HELP);
        break;

    case 1290:
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_TV_HINT));
        break;

#if UA_SYNC_ROW
    case OptionsLayout::ID_SYNC:
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_SCREEN_SYNC_HINT));
        break;
#endif
#if UA_FPSLIMIT_ROW
    case OptionsLayout::ID_FPSLIMIT:
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_FPSLIMIT_HINT));
        break;
#endif
#if UA_MONITOR_ROW
    case OptionsLayout::ID_MONITOR:
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_MONITOR_HINT));
        break;
#endif
#if UA_BACKGROUND_ROW
    case OptionsLayout::ID_BACKGROUND:
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_BACKGROUND_HINT));
        break;
#endif

    case 1242:
        // Aspect: what the choice on the button does (display_layout.h). The Reforged look only (the 1998 look's
        // Options stay as they were); not in VR (the frame is the headset's).
        if ( !GfxSettings::StartLookReforged() )
            break;
#ifdef UA_VR_ENABLED
        if ( VR::Active() )
            break;
#endif
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(
            confAspect == DisplayLayout::ASPECT_KEEP43  ? Locale::ADV_ASPECT_HINT_KEEP43
          : confAspect == DisplayLayout::ASPECT_FILL    ? Locale::ADV_ASPECT_HINT_FILL
          : confAspect == DisplayLayout::ASPECT_STRETCH ? Locale::ADV_ASPECT_HINT_STRETCH
                                                        : Locale::ADV_ASPECT_HINT_AUTO43));
        break;

    case 1243:
        // Interface size sizes the mission screen only (DisplayLayout::Logical: the menus keep the chosen mode),
        // so a change shows nothing on this page; the hint says where and when it does. Not in VR (the VR layer
        // owns the panel's size there and the setting does not apply).
#ifdef UA_VR_ENABLED
        if ( VR::Active() )
            break;
#endif
        p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_UISIZE_HINT));
        break;
    }
}

// The mouse / controller-steering invert rows exist in desktop play only (VR: not shown,
// clicks ignored, the profile's values kept as they are).
static bool yw_DesktopInverts()
{
#ifdef UA_VR_ENABLED
    return !VR::Active();
#else
    return true;
#endif
}

// Screen-fit captions ("ASPECT: KEEP 4:3", "INTERFACE: 2X"); words from the locale.
std::string yw_AspectCaption(int a)
{
    const Locale::ADV v = a == DisplayLayout::ASPECT_KEEP43 ? Locale::ADV_ASPECT_KEEP43
                        : (a == DisplayLayout::ASPECT_FILL ? Locale::ADV_ASPECT_FILL
                        : (a == DisplayLayout::ASPECT_STRETCH ? Locale::ADV_ASPECT_STRETCH : Locale::ADV_UISIZE_AUTO));
    return Locale::Text::Advanced(Locale::ADV_ASPECT) + ": " + Locale::Text::Advanced(v);
}

std::string yw_UiSizeCaption(int s)
{
    const std::string v = s == DisplayLayout::UISIZE_AUTO ? Locale::Text::Advanced(Locale::ADV_UISIZE_AUTO)
                        : std::string(DisplayLayout::UiSizeKey(s)) + "X";
#ifdef __ANDROID__
    return Locale::Text::Advanced(Locale::ADV_UISIZE) + ": " + v;   // the Quest / phone page keeps its 1998-era words
#else
    return Locale::Text::Advanced(Locale::ADV_UISIZE2) + ": " + v;
#endif
}

std::string yw_TvModeCaption(bool on)
{
    return Locale::Text::Advanced(Locale::ADV_TV_MODE) + ": " +
           Locale::Text::Advanced(on ? Locale::ADV_STATE_ON : Locale::ADV_STATE_OFF);
}

// "LOOK: %s" style captions from the locale: plain substitution of the first %s (no printf of text)
static std::string yw_FillText(const std::string &fmtStr, const std::string &a)
{
    std::string f = fmtStr;
    const size_t at = f.find("%s");
    if ( at == std::string::npos )
        return f + " " + a;
    f.replace(at, 2, a);
    return f;
}

// a caption that fits its button, else the short form (a long translation: "Quality: Automatic" -> "Automatic"),
// measured in the font the button text is drawn with (the TTF menu font; the bitmap font when there is none) against
// the button less its border pieces ('a' / 'c' of its tileset: enabled 18, greyed 30) and a little room
static std::string yw_Fit(int tileset, const std::string &full, const std::string &shortText, int width)
{
    TileMap *t = GFX::Engine.GetTileset(tileset);
    int w = GFX::Engine.TextWidth(full);
    if ( w < 0 && t )
        w = t->GetWidth(full);
    const int room = width - (t ? t->map['a'].w + t->map['c'].w : 0) - 2;
    if ( width <= 0 || w <= room )
        return full;
    return shortText;
}

static std::string yw_LookName(int look)
{
    return Locale::Text::Advanced(look == GfxLook::LOOK_1998 ? Locale::ADV_VAL_1998 : Locale::ADV_VAL_REFORGED);
}

static std::string yw_QualityName(int q)
{
    switch ( q )
    {
    case GfxLook::P_LOW:    return Locale::Text::Advanced(Locale::ADV_GFX_Q_LOW);
    case GfxLook::P_MEDIUM: return Locale::Text::Advanced(Locale::ADV_GFX_Q_MEDIUM);
    case GfxLook::P_HIGH:   return Locale::Text::Advanced(Locale::ADV_GFX_Q_HIGH);
    case GfxLook::P_ULTRA:  return Locale::Text::Advanced(Locale::ADV_GFX_Q_ULTRA);
    default:                return Locale::Text::Advanced(Locale::ADV_GFX_Q_AUTO);
    }
}

// A row's level without an override in the conf copy: the preset column, the interface rows from the look
static int yw_ConfPresetLevel(int preset, int look, int f)
{
    return GfxSettings::RowLevel(preset, look, f);
}

// Options > Graphics > ADVANCED: the rows of the page (button 1401 + index, label 1421 + index), two columns.
// SKY and SKY3D are one row (Sky: 1998 / Reforged / Reforged + 3D, the Skies choice); FOG is View shape (shader
// renderer only); VIDEOS the cutscenes (as the look / on / off).
enum { ADV_FEATURE, ADV_SKY, ADV_FOG, ADV_VIDEOS };
struct GfxAdvRow { int kind; const char *feature; Locale::ADV label; };
static const GfxAdvRow kGfxAdvRows[] = {
    {ADV_FEATURE, "HDMODELS",  Locale::ADV_ROW_UNITS},
    {ADV_FEATURE, "BUILDINGS", Locale::ADV_ROW_BUILDINGS},
    {ADV_FEATURE, "HDTEX",     Locale::ADV_ROW_HDTEX},
    {ADV_FEATURE, "V2",        Locale::ADV_ROW_LIGHTING},
    {ADV_FEATURE, "FX",        Locale::ADV_ROW_FX},
    {ADV_FEATURE, "FLOOR",     Locale::ADV_ROW_GROUND},
    {ADV_FEATURE, "DRAWDIST",  Locale::ADV_ROW_VIEWDIST},
    {ADV_SKY,     "SKY",       Locale::ADV_ROW_SKY},
    {ADV_FEATURE, "ATMOS",     Locale::ADV_ROW_WEATHER},
    {ADV_FEATURE, "SHADOWS",   Locale::ADV_ROW_SHADOWS},
    {ADV_FEATURE, "GLOW",      Locale::ADV_ROW_GLOW},
    {ADV_FEATURE, "MARKS",     Locale::ADV_ROW_MARKS},
    {ADV_FEATURE, "TRAILS",    Locale::ADV_ROW_TRAILS},
    {ADV_FOG,     "",          Locale::ADV_ROW_FOG},
    {ADV_FEATURE, "UI",        Locale::ADV_ROW_SHARPUI},
    {ADV_FEATURE, "UISTYLE",   Locale::ADV_ROW_MENUSTYLE},
    {ADV_VIDEOS,  "",          Locale::ADV_ROW_VIDEOS},
#if UA_RSCALE_ROW
    {ADV_FEATURE, "RSCALE",    Locale::ADV_ROW_RSCALE},   // render scale: desktop flat builds (src/render_scale.h)
#endif
};
static const int kGfxAdvRowCount = sizeof(kGfxAdvRows) / sizeof(kGfxAdvRows[0]);
static const int kGfxAdvSlots = 18;  // button slots built in yw.cpp

// rows that only switch on / off (any level above 0 = on: off <-> the quality's own level)
static bool yw_GfxOnOff(const char *n)
{
    return !strcmp(n, "HDMODELS") || !strcmp(n, "HDTEX") || !strcmp(n, "FLOOR");
}

// the value of a feature row at a level, in plain words
static std::string yw_GfxValue(const char *n, int lv)
{
    using namespace Locale;
    auto t = [](ADV id) { return Text::Advanced(id); };
    if ( yw_GfxOnOff(n) )
        return t(lv > 0 ? ADV_VAL_ON : ADV_VAL_OFF);
    if ( !strcmp(n, "V2") )
        return t(lv <= 0 ? ADV_VAL_1998 : lv == 1 ? ADV_VAL_SOFT : lv == 2 ? ADV_VAL_FULL : ADV_VAL_MAX);
    if ( !strcmp(n, "DRAWDIST") )
        return t(lv <= 0 ? ADV_VAL_1998 : lv == 1 ? ADV_VAL_SHORT : lv == 2 ? ADV_GFX_Q_MEDIUM : lv == 3 ? ADV_VAL_FAR : ADV_VAL_MAXIMUM);
    if ( !strcmp(n, "UI") )
        return t(lv <= 0 ? ADV_VAL_OFF : lv == 1 ? ADV_VAL_ICONS : lv == 2 ? ADV_VAL_ON : ADV_VAL_4K);
    if ( !strcmp(n, "UISTYLE") )
        return t(lv <= 0 ? ADV_VAL_1998 : ADV_VAL_REFORGED);
    if ( !strcmp(n, "RSCALE") )
    {
        // "75 %" (the language's own form: "75%" in Japanese)
        std::string out;
        const std::string pct = std::to_string(RenderScale::Percent(lv));
        return FormatSig::FillOne(t(ADV_VAL_PERCENT), pct, &out) ? out : pct + "%";
    }
    return t(lv <= 0 ? ADV_VAL_OFF : lv == 1 ? ADV_GFX_Q_LOW : lv == 2 ? ADV_GFX_Q_MEDIUM : ADV_GFX_Q_HIGH);
}


// Graphics rows: conf copy from the live settings.
void UserData::GfxMenuLoad()
{
    if ( s_highDpiAtStart < 0 )
        s_highDpiAtStart = System::HighDpiSetting() ? 1 : 0;
    confLook = GfxSettings::EffectiveLook();
    confQuality = GfxSettings::GetQuality();
    if ( !GfxSettings::LookMode() )
    {
        // the preset rules (no saved file yet, a VR preset): show the look and quality that preset means
        const int p = GfxSettings::GetPreset();
        confLook = (p == GfxSettings::PRESET_NONE || p == GfxSettings::PRESET_ORIGINAL || p == GfxSettings::PRESET_VRCLASSIC)
                 ? GfxLook::LOOK_1998 : GfxLook::LOOK_REFORGED;
        confQuality = GfxLook::IsQuality(p) ? p : GfxLook::QUALITY_UNSET;
    }
    confGfxPreset = GfxSettings::GetPreset();
    if ( confGfxPreset < 0 )
        confGfxPreset = GfxLook::PresetFor(confLook, confQuality);
    for (int f = 0; f < 32; f++)
        confGfxOverride[f] = f < GfxSettings::FeatureCount() ? GfxSettings::GetOverride(f) : -1;
    confGfxSkies = GfxSettings::GetSkies();
    confViewShape = GfxSettings::GetViewShape();
    confDrawOwn = GfxSettings::GetDrawOwn();
    confVideos = GfxSettings::GetVideos();
    confAspect = GFX::Engine.PlayerAspect();
    confUiSize = GFX::Engine.PlayerUiSize();
    confHighDpi = System::HighDpiSetting() || (System::NativeApplied() && System::HighDpiActive());
    s_highDpiShown = confHighDpi ? 1 : 0;
    confTvMode = GFX::Engine.PlayerTvMode();
    System::VsyncSetting();   // checks a stored choice against gfx.vsync (logs a change)
    confScreenSync = ScreenSync::RowOn(GFX::Engine.SyncInEffect());
    s_syncShown = confScreenSync ? 1 : 0;
#if UA_FPSLIMIT_ROW
    confFpsLimit = System::FrameLimitSetting();   // checks a stored choice against gfx.maxfps (logs a change)
    s_fpsLimitShown = confFpsLimit;
#endif
#if UA_BACKGROUND_ROW
    confBackground = System::BackgroundSetting();
#endif
#if UA_MONITOR_ROW
    // the displays now (one can be plugged in or out while the game runs); the row shows a choice waiting for the next
    // start (OK, then Later), so it can be changed back, else the window's own display
    s_monitorNames = System::DisplayNames();
    {
        const int pending = System::MonitorSetting();
        const int win = System::WindowDisplay();
        confMonitor = MonitorChoice::RowAtOpen(pending != win ? pending : -1, win, (int)s_monitorNames.size());
        s_monitorShown = confMonitor;
        if ( MonitorChoice::RowShown((int)s_monitorNames.size()) )
            printf("options: monitor row: %d displays, the window is on %d, the row shows %s%s\n", (int)s_monitorNames.size(), win + 1,
                   MonitorChoice::Caption(confMonitor, s_monitorNames[confMonitor]).c_str(),
                   confMonitor != win ? " (chosen for the next start)" : "");
    }
#endif
    GfxMenuRefresh();
}

// the conf copy's level of a feature row (what OK would apply)
static int yw_ConfLevel(UserData *u, int f)
{
    if ( f < 0 )
        return 0;
    if ( GfxSettings::EnvLocked(f) )
        return GfxSettings::EffectiveLevel(f);
    if ( f == GfxSettings::FeatureIndex("DRAWDIST") && u->confDrawOwn >= 0 )
        return u->confDrawOwn;
    return u->confGfxOverride[f] >= 0 ? u->confGfxOverride[f] : yw_ConfPresetLevel(u->confGfxPreset, u->confLook, f);
}

// a change in the conf copy that only a restart shows (the interface pack / style, High-DPI)
static bool yw_ConfNeedsRestart(UserData *u)
{
    const int ui = yw_ConfLevel(u, GfxSettings::FeatureIndex("UI")), st = yw_ConfLevel(u, GfxSettings::FeatureIndex("UISTYLE"));
    return HDTex::UiRestartPendingFor(ui, st) ||
           (s_highDpiShown >= 0 && (u->confHighDpi ? 1 : 0) != s_highDpiShown) ||
           MonitorChoice::OkStores(s_monitorShown, u->confMonitor);
}

void UserData::GfxMenuRefresh()
{
    if ( !video_button )
        return;
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return; // in VR the page's right half holds the VR rows (ids 1176-1180 are theirs); LOOK is a pause-panel row
#endif
    bool custom = confDrawOwn >= 0;
    for (int i = 0; i < std::min(GfxSettings::FeatureCount(), 32); i++)
        custom = custom || confGfxOverride[i] >= 0;

    // Look | Quality (QUALITY greyed under 1998 by OptionsApplyPage: the 1998 game has nothing to scale)
    video_button->SetText(1176, yw_Fit(18, yw_FillText(Locale::Text::Advanced(Locale::ADV_GFX_LOOK), yw_LookName(confLook)),
                                       yw_LookName(confLook), gfxRowW * 45 / 100 - 3));
    {
        // greyed under 1998 (the 1998 game has nothing to scale): "Quality: -" when the kept value does not fit
        const int ts = confLook == GfxLook::LOOK_1998 ? 30 : 18, w = gfxRowW - gfxRowW * 45 / 100;
        const std::string q = yw_FillText(Locale::Text::Advanced(Locale::ADV_GFX_QUALITY), yw_QualityName(confQuality));
        std::string shortQ = yw_QualityName(confQuality);
        if ( confLook == GfxLook::LOOK_1998 )
            shortQ = yw_Fit(ts, yw_FillText(Locale::Text::Advanced(Locale::ADV_GFX_QUALITY), "-"), "-", w);
        video_button->SetText(1245, yw_Fit(ts, q, shortQ, w));
    }
    // ADVANCED: the whole width (opens its page)
    if ( gfxRowW > 0 )
    {
        NC_STACK_button::button_arg76 xy;
        xy.ypos = -1;
        xy.butID = 1177;
        xy.xpos = gfxRowX;
        xy.width = gfxRowW;
        video_button->setXYWidth(&xy);
    }
#ifdef __ANDROID__
    video_button->SetText(1177, Locale::Text::Advanced(Locale::ADV_GFX_ADVANCED) + (custom ? "*" : ""));
#else
    video_button->SetText(1177, Locale::Text::Advanced(Locale::ADV_OPT_ADVANCED) + (custom ? "*" : ""));
#endif
    video_button->SetText(1242, yw_AspectCaption(confAspect));
    {
        // Interface size: with TV mode on, AUTO is TV mode's size ("INTERFACE SIZE: TV MODE"); a size picked
        // by hand stays a choice. A caption that does not fit its button with a little air (a wide font:
        // Russian, Japanese) uses the short form. uiBtnW / tvBtnW 0 = not the flat page: full captions.
        const bool tvAuto = confTvMode && confUiSize == DisplayLayout::UISIZE_AUTO;
        const std::string val = tvAuto ? Locale::Text::Advanced(Locale::ADV_TV_MODE)
                              : (confUiSize == DisplayLayout::UISIZE_AUTO ? Locale::Text::Advanced(Locale::ADV_UISIZE_AUTO)
                                                                          : std::string(DisplayLayout::UiSizeKey(confUiSize)) + "X");
        std::string full = yw_UiSizeCaption(confUiSize);
        if ( tvAuto )
            full = full.substr(0, full.rfind(": ") + 2) + val;
        video_button->SetText(1243, yw_Fit(18, full, "UI: " + val, uiBtnW > 0 ? uiBtnW - 6 : 0));
    }
#if UA_HIGHDPI_ROW
    video_button->SetText(1244, Locale::Text::Advanced(Locale::ADV_HIGHDPI) + ": " +
                                Locale::Text::Advanced(confHighDpi ? Locale::ADV_STATE_ON : Locale::ADV_STATE_OFF));
#endif
#if UA_TV_ROW
    video_button->SetText(1290, yw_Fit(18, yw_TvModeCaption(confTvMode),
                                       "TV: " + Locale::Text::Advanced(confTvMode ? Locale::ADV_STATE_ON : Locale::ADV_STATE_OFF),
                                       tvBtnW > 0 ? tvBtnW - 6 : 0));
#endif
#if UA_SYNC_ROW
    {
        // "SCREEN SYNC: ON" from the catalogue; where a translation does not fit the half-width button,
        // "SCREEN SYNC:ON", then the state alone
        const std::string label = Locale::Text::Advanced(Locale::ADV_SCREEN_SYNC);
        const std::string state = Locale::Text::Advanced(confScreenSync ? Locale::ADV_STATE_ON : Locale::ADV_STATE_OFF);
        const int w = syncBtnW > 0 ? syncBtnW - 6 : 0;
        video_button->SetText(OptionsLayout::ID_SYNC, yw_Fit(18, label + ": " + state, yw_Fit(18, label + ":" + state, state, w), w));
    }
#endif
#if UA_FPSLIMIT_ROW
    {
        // "FRAME RATE LIMIT: SCREEN"; a number the row does not list (a hand-set gfx.maxfps) shows as itself
        const int v = FrameLimit::Normalize(confFpsLimit);
        const std::string state = v == FrameLimit::SCREEN ? Locale::Text::Advanced(Locale::ADV_FPSLIMIT_SCREEN)
                                : v == FrameLimit::UNLIMITED ? Locale::Text::Advanced(Locale::ADV_FPSLIMIT_UNLIMITED)
                                : std::to_string(v);
        const std::string label = Locale::Text::Advanced(Locale::ADV_FPSLIMIT);
        const int w = gfxRowW > 0 ? gfxRowW - 6 : 0;
        video_button->SetText(OptionsLayout::ID_FPSLIMIT, yw_Fit(18, label + ": " + state, state, w));
    }
#endif
#if UA_MONITOR_ROW
    if ( confMonitor >= 0 && confMonitor < (int)s_monitorNames.size() )
    {
        // "MONITOR: 2: Screen B"; a name too long for the row is cut by the fit
        const std::string state = MonitorChoice::Caption(confMonitor, s_monitorNames[confMonitor]);
        const int w = gfxRowW > 0 ? gfxRowW - 6 : 0;
        video_button->SetText(OptionsLayout::ID_MONITOR, yw_Fit(18, Locale::Text::Advanced(Locale::ADV_MONITOR) + ": " + state,
                                                              std::to_string(confMonitor + 1), w));
    }
#endif
#if UA_BACKGROUND_ROW
    {
        // "IN BACKGROUND: PAUSE AND MUTE"
        static const Locale::ADV vals[] = {Locale::ADV_BACKGROUND_KEEP, Locale::ADV_BACKGROUND_MUTE, Locale::ADV_BACKGROUND_PAUSE};
        const std::string state = Locale::Text::Advanced(vals[BackgroundMode::Normalize(confBackground)]);
        const int w = gfxRowW > 0 ? gfxRowW - 6 : 0;
        video_button->SetText(OptionsLayout::ID_BACKGROUND, yw_Fit(18, Locale::Text::Advanced(Locale::ADV_BACKGROUND) + ": " + state, state, w));
    }
#endif

    // which controls the open page shows (Options or Display and compatibility); greys QUALITY under 1998
    OptionsApplyPage();

    // the ADVANCED page
    NC_STACK_button *ab = gfxadv_button;
    if ( !ab )
        return;
    ab->SetText(1450, Locale::Text::Advanced(Locale::ADV_ADV_TITLE));
#ifndef __ANDROID__
    {
        const int w = gfxRowW > 0 ? gfxRowW - gfxRowW * 60 / 100 : 0;
        ab->SetText(OptionsLayout::ID_ADV_TODISPLAY, yw_Fit(18, Locale::Text::Advanced(Locale::ADV_OPT_DISPLAY),
                                                             Locale::Text::Advanced(Locale::ADV_OPT_DISPLAY), w));
    }
#endif
    const int skyF = GfxSettings::FeatureIndex("SKY");
    const int s3F = GfxSettings::FeatureIndex("SKY3D");
    for (int i = 0; i < kGfxAdvSlots; i++)
    {
        NC_STACK_button::button_66arg b;
        b.field_4 = 0;
        const bool used = i < kGfxAdvRowCount && (kGfxAdvRows[i].kind != ADV_FOG || GFX::Engine.ShaderRenderer());
        for (int id : {1401 + i, 1421 + i})
        {
            b.butID = id;
            if ( used )
                ab->Enable(&b);
            else
                ab->Disable(&b);
        }
        if ( !used )
            continue;
        const GfxAdvRow &r = kGfxAdvRows[i];
        std::string v;
        if ( r.kind == ADV_FEATURE )
        {
            const int f = GfxSettings::FeatureIndex(r.feature);
            // render scale on a context without framebuffer objects (legacy GL): always drawn at 100 %, shown so
            const bool rsOff = !strcmp(r.feature, "RSCALE") && !GFX::Engine.RenderScaleAvailable();
            v = yw_GfxValue(r.feature, rsOff ? 0 : yw_ConfLevel(this, f));
        }
        else if ( r.kind == ADV_SKY )
        {
            const int sk = GfxSettings::EnvLocked(skyF) ? GfxSettings::EffectiveLevel(skyF)
                         : GfxSettings::SkiesFor(confGfxPreset, confGfxOverride[skyF], confGfxSkies);
            const int s3 = sk <= 0 ? 0 : GfxSettings::EnvLocked(s3F) ? GfxSettings::EffectiveLevel(s3F)
                         : GfxSettings::Sky3dFor(confGfxPreset, confGfxOverride[s3F], confGfxSkies, confLook);
            v = Locale::Text::Advanced(sk <= 0 ? Locale::ADV_VAL_1998 : (s3 > 0 ? Locale::ADV_VAL_SKY3D : Locale::ADV_VAL_REFORGED));
        }
        else if ( r.kind == ADV_FOG )
            v = Locale::Text::Advanced(confViewShape == GfxSettings::VIEWSHAPE_WIDE ? Locale::ADV_VAL_WIDE : Locale::ADV_VAL_ROUND);
        else
#ifdef __ANDROID__
            v = Locale::Text::Advanced(confVideos == GfxSettings::VIDEOS_LOOK ? Locale::ADV_VAL_ASLOOK
                                       : (confVideos == GfxSettings::VIDEOS_HD ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF));
#else
            v = Locale::Text::Advanced(confVideos == GfxSettings::VIDEOS_LOOK ? Locale::ADV_VAL_MATCHLOOK
                                       : (confVideos == GfxSettings::VIDEOS_HD ? Locale::ADV_VAL_SHARPER : Locale::ADV_VAL_1998));
#endif
        Locale::ADV label = r.label;
#ifndef __ANDROID__
        if ( r.kind == ADV_VIDEOS )
            label = Locale::ADV_ROW_CUTSCENES;   // "Cutscenes: Match look / Sharper / 1998"
#endif
        ab->SetText(1421 + i, Locale::Text::Advanced(label));
        ab->SetText(1401 + i, v);
    }
    // the restart note + RESTART NOW while a change on these pages needs a new start
    const bool restart = yw_ConfNeedsRestart(this) && !GfxSettings::UnsavedChanges();
    NC_STACK_button::button_66arg b;
    b.field_4 = 0;
    for (int id : {1451, 1452})
    {
        b.butID = id;
        if ( restart )
            ab->Enable(&b);
        else
            ab->Disable(&b);
    }
    ab->SetText(1451, Locale::Text::Advanced(Locale::ADV_RESTART_NOTE));
    ab->SetText(1452, Locale::Text::Advanced(Locale::ADV_RESTART_NOW));
    ab->SetText(1453, Locale::Text::Advanced(Locale::ADV_ADV_RESET));
    ab->SetText(1454, Locale::Text::Advanced(Locale::ADV_GFX_BASIC));
}

// The flat Options button set holds two pages (src/options_layout.h): show the open page's controls, hide the
// others. QUALITY stays greyed under the 1998 look; the old Graphics-row buttons 1178-1180 stay hidden.
void UserData::OptionsApplyPage()
{
    if ( !video_button )
        return;
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return;
#endif
#ifdef __ANDROID__
    // the Quest / phone page keeps its 22868e5 controls and places: QUALITY greyed under 1998, ADVANCED shown,
    // the old Graphics-row buttons hidden
    {
        NC_STACK_button::button_66arg en;
        en.butID = 1245;
        en.field_4 = 1;
        if ( confLook == GfxLook::LOOK_1998 )
            video_button->Disable(&en);
        else
            video_button->Enable(&en);
        en.field_4 = 0;
        for (int id : {1178, 1179, 1180})
        {
            en.butID = id;
            video_button->Disable(&en);
        }
        en.butID = 1177;
        video_button->Enable(&en);
        return;
    }
#endif
    static const std::vector<OptionsLayout::Item> items = OptionsPages::AllItems();
    for (const OptionsLayout::Item &it : items)
    {
        NC_STACK_button::button_66arg b;
        b.butID = it.id;
        b.field_4 = 0;
        if ( it.page != optionsPage )
            video_button->Disable(&b);
#if UA_MONITOR_ROW
        else if ( it.id == OptionsLayout::ID_MONITOR && !MonitorChoice::RowShown((int)s_monitorNames.size()) )
            video_button->Disable(&b);   // one display: no row
#endif
        else if ( (it.id == OptionsLayout::ID_QUALITY && confLook == GfxLook::LOOK_1998) ||
                  (it.id == OptionsLayout::ID_CMDR && p_YW->_isNetGame) )
        {
            // greyed, still drawn (QUALITY: the 1998 game has nothing to scale; the value is kept. Enemy commanders
            // in a network game: every player plays 1998 there, see its help line). Enable first: a page that
            // hid it cleared its draw flag, and a greying Disable keeps the flag as it finds it
            video_button->Enable(&b);
            b.field_4 = 1;
            video_button->Disable(&b);
        }
        else
            video_button->Enable(&b);
    }
    // the page titles' buttons: the other page's name, shortened where the column is narrow
    if ( gfxRowW > 0 )
    {
        const int w = gfxRowW - gfxRowW * 60 / 100;
        video_button->SetText(OptionsLayout::ID_TOGFX, yw_Fit(18, Locale::Text::Advanced(Locale::ADV_ADV_TITLE),
                                                              Locale::Text::Advanced(Locale::ADV_GFX_ADVANCED), w));
    }
}

static void yw_CloseOptionLists(UserData *u);
static void yw_OpenAdvancedPage(UserData *u);

// a text of the Options rows (src/options_pages.h Text) in the loaded language
std::string OptionsRowText(const OptionsPages::Text &t)
{
    switch ( t.block )
    {
    case OptionsPages::TXT_ADVANCED: return Locale::Text::Advanced(t.id);
    case OptionsPages::TXT_DIALOGS:  return Locale::Text::Dialogs(t.id);
    case OptionsPages::TXT_TOOLTIP:  return Locale::Text::Tooltip(t.id);
    case OptionsPages::TXT_COMMON:   return Locale::Text::Common(t.id);
    default:                         return std::string();
    }
}

// The Options pages' rows (src/options_pages.h) in the title shell. kShellValues gives each Setting its storage: the
// Options copy OK applies (with its change bit), what is heard or seen at once while a slider moves, and a slider's
// press / release (the sound volume's sample). Every other part of a row (controls, events, focus, steps, pages)
// comes from the row table. The flat desktop page builds the new controls; the VR and Quest pages keep their own,
// but share the tick boxes' and sliders' events and values.
namespace
{
struct ShellValue
{
    int setting;
    int changeBit;                        // _settingsChangeOptions: what OK applies
    int (*get)(UserData *u);              // the Options copy
    void (*set)(UserData *u, int v);
    void (*live)(UserData *u, int v);     // SLIDER: applied at once while it moves (nullptr: OK applies it)
    void (*press)(UserData *u);           // SLIDER: pressed
    void (*release)(UserData *u);         // SLIDER: let go
};

#ifdef UA_TEST_HOOKS
int s_testRowValue = 10;   // the test builds' recipe rows: kept only for the run, never stored
int s_testCycleValue = 1;
#endif
static_assert(OptionsPages::SET_COUNT <= 32, "UserData::optionsSnapshot holds every Setting");

void yw_Flag(uint8_t &flags, uint8_t bit, int on)
{
    if ( on )
        flags |= bit;
    else
        flags &= ~bit;
}

const ShellValue kShellValues[] = {
    {OptionsPages::SET_SOUND_VOLUME, 0x80,
     [](UserData *u) { return (int)u->confSoundVolume; }, [](UserData *u, int v) { u->confSoundVolume = v; },
     [](UserData *, int v) { SFXEngine::SFXe.setMasterVolume(v); },
     [](UserData *u) { SFXEngine::SFXe.startSound(&u->samples1_info, 0); },
     [](UserData *u) { SFXEngine::SFXe.sub_424000(&u->samples1_info, 0); }},
    {OptionsPages::SET_MUSIC_VOLUME, 0x100,
     [](UserData *u) { return (int)u->confMusicVolume; }, [](UserData *u, int v) { u->confMusicVolume = v; },
     [](UserData *, int v) { SFXEngine::SFXe.SetMusicVolume(v); }, nullptr, nullptr},
    {OptionsPages::SET_EXPLOSIONS, 0x40,
     [](UserData *u) { return (int)u->confFxNumber; }, [](UserData *u, int v) { u->confFxNumber = v; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_MUSIC, 0x200,
     [](UserData *u) { return (u->confSoundFlags & World::SF_CDSOUND) ? 1 : 0; },
     [](UserData *u, int v) { yw_Flag(u->confSoundFlags, World::SF_CDSOUND, v); }, nullptr, nullptr, nullptr},
    {OptionsPages::SET_SWAP_LR, 2,
     [](UserData *u) { return (u->confSoundFlags & World::SF_INVERTLR) ? 1 : 0; },
     [](UserData *u, int v) { yw_Flag(u->confSoundFlags, World::SF_INVERTLR, v); }, nullptr, nullptr, nullptr},
    {OptionsPages::SET_ENEMY_INDICATORS, 0x20,
     [](UserData *u) { return u->confEnemyIndicator ? 1 : 0; }, [](UserData *u, int v) { u->confEnemyIndicator = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_WALL_SIGNATURES, 0x8000,
     [](UserData *u) { return u->confWallSigEnabled ? 1 : 0; }, [](UserData *u, int v) { u->confWallSigEnabled = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_SHOW_FPS, 0x80000,
     [](UserData *u) { return u->confShowFps ? 1 : 0; }, [](UserData *u, int v) { u->confShowFps = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_BEGINNER_TIPS, 0x100000,
     [](UserData *u) { return u->confTips ? 1 : 0; }, [](UserData *u, int v) { u->confTips = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_FLYER_RECOVERY, 0x200000,
     [](UserData *u) { return u->confFlyerRecovery ? 1 : 0; }, [](UserData *u, int v) { u->confFlyerRecovery = v != 0; },
     nullptr, nullptr, nullptr},
    // co-op display choices: kept in the Options copy, applied on OK (a change bit of their own)
    {OptionsPages::SET_COOP_AWARDS, 0x400000,
     [](UserData *u) { return u->confCoop.awards ? 1 : 0; }, [](UserData *u, int v) { u->confCoop.awards = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_HIDE_CODES, 0x400000,
     [](UserData *u) { return u->confCoop.hideCodes ? 1 : 0; }, [](UserData *u, int v) { u->confCoop.hideCodes = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_SEAT_COLOURS, 0x400000,
     [](UserData *u) { return u->confCoop.seatColours; }, [](UserData *u, int v) { u->confCoop.seatColours = v; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_SHOW_PINGS, 0x400000,
     [](UserData *u) { return u->confCoop.pings ? 1 : 0; }, [](UserData *u, int v) { u->confCoop.pings = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_STATION_TURNING, 0x800000,
     [](UserData *u) { return u->confStationTurning ? 1 : 0; }, [](UserData *u, int v) { u->confStationTurning = v != 0; },
     nullptr, nullptr, nullptr},
    {OptionsPages::SET_WINDOWED, 0x400,
     [](UserData *u) { return (u->confGFXFlags & World::GFX_FLAG_WINDOWED) ? 1 : 0; },
     [](UserData *u, int v) { yw_Flag(u->confGFXFlags, World::GFX_FLAG_WINDOWED, v); }, nullptr, nullptr, nullptr},
#ifdef UA_TEST_HOOKS
    {OptionsPages::SET_TEST, 0,
     [](UserData *) { return s_testRowValue; },
     [](UserData *, int v) { if ( v != s_testRowValue ) printf("options: test row value %d\n", v); s_testRowValue = v; },
     [](UserData *, int v) { static int heard = -1; if ( v != heard ) printf("options: test row heard %d\n", v); heard = v; },
     [](UserData *) { printf("options: test row pressed\n"); }, [](UserData *) { printf("options: test row let go\n"); }},
    {OptionsPages::SET_TEST_CYCLE, 0,
     [](UserData *) { return s_testCycleValue; },
     [](UserData *, int v) { if ( v != s_testCycleValue ) printf("options: test cycle value %d\n", v); s_testCycleValue = v; },
     nullptr, nullptr, nullptr},
#endif
};

const ShellValue *yw_ShellValue(int setting)
{
    for (const ShellValue &v : kShellValues)
        if ( v.setting == setting && setting != OptionsPages::SET_NONE )
            return &v;
    return nullptr;
}

class ShellRows : public OptionsPages::Host
{
public:
    explicit ShellRows(UserData *u) : _u(u) {}
    bool Usable(const OptionsPages::Row &r) override { return _u->OptionsRowUsable(r.key); }
    int Get(const OptionsPages::Row &r) override { return _u->OptionsRowGet(r.key); }
    void Set(const OptionsPages::Row &r, int v) override { _u->OptionsRowSet(r.key, v); }
    void Click(const OptionsPages::Row &r) override
    {
        // the button's own action: its click, handled this frame by the page's click handler as the mouse's
        _u->optionsInjectCode = r.onCode;
        printf("options: keys: click %d (row %d)\n", r.onCode, r.key);
    }
    void OpenPage(const OptionsPages::Row &r, int page) override
    {
        printf("options: keys: open page %d (row %d)\n", page, r.key);
        if ( OptionsPages::InSetPage(page) )
        {
            _u->OptionsPageTo(page);
            _u->GfxMenuRefresh();
        }
        else if ( page == OptionsLayout::PAGE_ADVANCED )
            yw_OpenAdvancedPage(_u);
    }
private:
    UserData *_u;
};
}

bool UserData::OptionsRowUsable(int key)
{
    const OptionsPages::Row *r = OptionsPages::Find(key);
    if ( !r || !video_button || r->page != optionsPage )
        return false;
    const int i = video_button->GetIndexByID(r->control);
    if ( i < 0 )
        return false;   // not built in this build (Beginner tips on the VR page, the test row without its switch)
    const int f = video_button->field_d8[i].flags;
    return (f & NC_STACK_button::FLAG_DRAW) && !(f & NC_STACK_button::FLAG_DISABLED);
}

int UserData::OptionsRowGet(int key)
{
    const OptionsPages::Row *r = OptionsPages::Find(key);
    if ( !r || !video_button )
        return 0;
    if ( r->kind == OptionsPages::KIND_SLIDER )
    {
        NC_STACK_button::Slider *sl = video_button->GetSliderData(r->control);
        return sl ? sl->value : 0;
    }
    if ( r->kind == OptionsPages::KIND_CYCLE )
    {
        const ShellValue *sv = yw_ShellValue(r->setting);
        return sv ? sv->get(this) : 0;
    }
    // a tick box: what it shows, the flag its drawing and the mouse's toggle use (FLAG_PRESSED; FLAG_DOWN is cleared
    // across the page by every mouse press)
    const int i = video_button->GetIndexByID(r->control);
    return i >= 0 && (video_button->field_d8[i].flags & NC_STACK_button::FLAG_PRESSED) ? 1 : 0;
}

// Tick boxes and sliders of the Options pages, from a key / the controller and from a tick box's own click: the
// control shows the value, the Options copy takes it (kShellValues), and the change counts for OK as it always did.
void UserData::OptionsRowSet(int key, int v)
{
    const OptionsPages::Row *r = OptionsPages::Find(key);
    if ( !r || !video_button )
        return;
    const ShellValue *sv = yw_ShellValue(r->setting);
    if ( r->kind == OptionsPages::KIND_SLIDER )
    {
        NC_STACK_button::Slider *sl = video_button->GetSliderData(r->control);
        if ( !sl )
            return;
        sl->value = std::max((int)sl->min, std::min((int)sl->max, v));
        video_button->Refresh(r->control);
        // as the slider's own press marks it; heard / seen at once (also on Cancel, when the frame's read stops)
        if ( sv )
        {
            if ( r->flags & OptionsPages::ROW_BUILT )
                sv->set(this, sl->value);
            if ( sv->live )
                sv->live(this, sl->value);
            if ( !optionsCancelling )
                _settingsChangeOptions |= sv->changeBit;
        }
        if ( r->value )
            video_button->SetText(r->value, fmt::sprintf("%d", sl->value));
        return;
    }
    if ( r->kind == OptionsPages::KIND_CYCLE )
    {
        // a cycle of the table: the Options copy, the change for OK, the button's "caption: value"
        if ( !sv || r->count <= 0 )
            return;
        sv->set(this, ((v % r->count) + r->count) % r->count);
        if ( !optionsCancelling )
            _settingsChangeOptions |= sv->changeBit;
        OptionsCycleCaption(*r);
        return;
    }
    if ( r->kind != OptionsPages::KIND_TOGGLE )
        return;
    NC_STACK_button::button_66arg st;
    st.butID = r->control;
    st.field_4 = v ? 1 : 2;   // 1 = ticked, 2 = clear
    video_button->SetState(&st);
    if ( sv )
    {
        sv->set(this, v ? 1 : 0);
        if ( !optionsCancelling )
            _settingsChangeOptions |= sv->changeBit;
    }
}

// a cycle row's button: "caption: value name" from the row's names, fitted to the button
void UserData::OptionsCycleCaption(const OptionsPages::Row &r)
{
    const ShellValue *sv = yw_ShellValue(r.setting);
    if ( !sv || !video_button || video_button->GetIndexByID(r.control) < 0 )
        return;
    const std::string name = OptionsRowText(OptionsPages::CycleName(r, sv->get(this)));
    video_button->SetText(r.control, OptionsRowText(r.caption) + ": " + name);
}

// a control's own event, looked up in the row table: tick boxes, sliders and the page buttons of this button set.
// False: not a row's event (the host's own buttons keep their click handlers).
bool UserData::OptionsRowEvent(int code)
{
    OptionsPages::Event ev = OptionsPages::EV_NONE;
    const OptionsPages::Row *r = OptionsPages::ByCode(code, &ev);
    if ( !r )
        return false;
#ifdef UA_VR_ENABLED
    if ( VR::Active() && ev == OptionsPages::EV_PAGE )
        return false;   // the VR page has no page buttons; its codes are its own
#endif
    const ShellValue *sv = yw_ShellValue(r->setting);
    ShellRows host(this);
    if ( OptionsPages::Dispatch(*r, ev, host) )   // tick boxes, cycles, page buttons: the table's own rule
        return true;
    switch ( ev )
    {
    case OptionsPages::EV_PRESS:
        if ( sv )
        {
            _settingsChangeOptions |= sv->changeBit;
            if ( sv->press )
                sv->press(this);
        }
        break;
    case OptionsPages::EV_RELEASE:
        if ( sv && sv->release )
            sv->release(this);
        break;
    default:
        break;   // EV_MOVE: the frame's slider read takes the value
    }
    return true;
}

// every frame: each slider row's value from its control, its number shown, the Options copy and the live preview
// (the volumes are heard at once, as the 1998 page did)
void UserData::OptionsSlidersFrame()
{
    if ( !video_button )
        return;
    for (size_t i = 0; i < OptionsPages::kRowCount; i++)
    {
        const OptionsPages::Row &r = OptionsPages::kRows[i];
        if ( r.kind != OptionsPages::KIND_SLIDER )
            continue;
        // a built row's control holds the Options copy only while Options is open (OptionsBuiltRowsLoad fills it
        // when it opens); the 1998 sliders are read every frame, as they always were
        if ( (r.flags & OptionsPages::ROW_BUILT) && EnvMode != ENVMODE_SETTINGS )
            continue;
        NC_STACK_button::Slider *sl = video_button->GetSliderData(r.control);
        if ( !sl )
            continue;
        if ( r.value )
            video_button->SetText(r.value, fmt::sprintf("%d", sl->value));
        if ( const ShellValue *sv = yw_ShellValue(r.setting) )
        {
            sv->set(this, sl->value);
            if ( sv->live )
                sv->live(this, sl->value);
        }
    }
}

// the built rows' controls show the Options copy (when Options opens; the 1998 rows are set by their own code)
void UserData::OptionsBuiltRowsLoad()
{
    if ( !video_button )
        return;
    for (size_t i = 0; i < OptionsPages::kRowCount; i++)
    {
        const OptionsPages::Row &r = OptionsPages::kRows[i];
        const ShellValue *sv = yw_ShellValue(r.setting);
        if ( !(r.flags & OptionsPages::ROW_BUILT) || !sv || video_button->GetIndexByID(r.control) < 0 )
            continue;
        if ( r.kind == OptionsPages::KIND_SLIDER )
        {
            if ( NC_STACK_button::Slider *sl = video_button->GetSliderData(r.control) )
            {
                sl->value = std::max((int)sl->min, std::min((int)sl->max, sv->get(this)));
                video_button->Refresh(r.control);
            }
        }
        else if ( r.kind == OptionsPages::KIND_TOGGLE )
        {
            NC_STACK_button::button_66arg st;
            st.butID = r.control;
            st.field_4 = sv->get(this) ? 1 : 2;
            video_button->SetState(&st);
        }
        else if ( r.kind == OptionsPages::KIND_CYCLE )
            OptionsCycleCaption(r);
    }
    // the live rows' values for Cancel (OptionsPages::Snapshot / CancelLive)
    ShellRows host(this);
    for (int &v : optionsSnapshot)
        v = 0;
    OptionsPages::Snapshot(host, optionsSnapshot);
}

// Cancel / Esc: the live rows heard or seen at once go back to the values Options opened with (the table's rule;
// the 1998 volumes are also reset by their own code, to the same values)
void UserData::OptionsRowsCancel()
{
    if ( !video_button || EnvMode != ENVMODE_SETTINGS )
        return;
    ShellRows host(this);
    optionsCancelling = true;
    const int n = OptionsPages::CancelLive(host, optionsSnapshot);
    optionsCancelling = false;
    if ( n )
        printf("options: cancel: %d live row(s) put back\n", n);
}

// open a page of the Options button set: its drop-down lists closed (they belong to the page they open from); a
// focus chosen with the keys goes back to the button that opened the page left (SOUND, GAME), else to the new page's
// first row
void UserData::OptionsPageTo(int page)
{
    yw_CloseOptionLists(this);
    const int from = optionsPage;
    optionsPage = page;
    OptionsApplyPage();
    {
        ShellRows host(this);
        optionsFocus = OptionsPages::FocusAfterPage(from, page, optionsFocus, host);
    }
    static const char *const names[OptionsLayout::PAGE_COUNT] = {"options", "display", "none", "sound", "game", "advanced"};
    printf("options: page %s\n", page >= 0 && page < OptionsLayout::PAGE_COUNT ? names[page] : "?");
}

// The controller on the Options pages, TV mode off: the pages with row navigation (Options, Sound, Game; the Options
// page's Resolution list included) read the D-pad, A and B themselves while they are the view and nothing else is
// open on them: no list but Resolution's, no box (confirmation, restart offer), no Report a bug, no text field. Those
// three buttons' bindings do not fire there; every other button keeps its binding (Menu, Help, ...). Everywhere else
// (ADVANCED, Display, a box, Report a bug, the title, a mission, TV mode with its pointer, a window in the background)
// the controller is exactly as in 0.8.7.
static const uint32_t kOptionsPadButtons = (1u << PadRemap::BTN_DPUP) | (1u << PadRemap::BTN_DPDOWN) |
                                           (1u << PadRemap::BTN_DPLEFT) | (1u << PadRemap::BTN_DPRIGHT) |
                                           (1u << PadRemap::BTN_A) | (1u << PadRemap::BTN_B);

bool UserData::OptionsPadWanted(bool menuScreen)
{
#ifdef __ANDROID__
    (void)menuScreen;
    return false;
#else
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false;
#endif
    return menuScreen && EnvMode == ENVMODE_SETTINGS && !GFX::Engine.TvMode() && !System::InBackground() &&
           (optionsPage == OptionsLayout::PAGE_MAIN || optionsPage == OptionsLayout::PAGE_SOUND ||
            optionsPage == OptionsLayout::PAGE_GAME) &&
           !confGfxAdvanced && !confirmMode && !ReportBox::IsOpen() && !d3d_listvw.IsOpen() &&
           !ImportPage::IsOpen();
#endif
}

// Every frame BEFORE the input is polled (main loop): take or give back the three buttons for this frame. Given back
// at once when the window goes to the background, when Options closes by any way, or a box / page without rows
// opens; a button still held then does its binding only after a release. Taken, earlier presses are dropped.
void UserData::OptionsPadFrame(bool menuScreen)
{
#ifndef __ANDROID__
    const bool want = OptionsPadWanted(menuScreen);
    if ( want != optionsPadOwned )
    {
        NC_STACK_winp::SetPadOwned(want ? kOptionsPadButtons : 0);
        optionsPadOwned = want;
        printf("options: controller D-pad / A / B %s\n", want ? "read by the Options page" : "back to their bindings");
    }
#else
    (void)menuScreen;
#endif
}

// Before the page reads its input, every shell frame:
//   - the fresh-press rule: Enter that is already down when a page, list or box appears (or Options closes into the
//     title and its restart offer) does nothing until it is let go; a new press acts. In Options a held Enter's
//     repeats never act. The controller's A acts only on a new press already (pages read its down edges; TV mode's
//     pointer clicks on a new press).
//   - a mouse or pointer press on the page lets the keys' choice go before any key acts this frame;
//   - the controller's presses, while Options owns the D-pad / A / B: to the Resolution list when it is open (up /
//     down move it, A chooses, B closes it), else to the rows (OptionsKeys).
void UserData::OptionsPreInput(TInputState *inpt)
{
#ifdef __ANDROID__
    (void)inpt;
#else
    bool vr = false;
#ifdef UA_VR_ENABLED
    vr = VR::Active();
#endif
    // what the player sees now; Enter held across a change of it is not a new press
    const uint32_t view = (uint32_t)EnvMode | ((uint32_t)optionsPage << 4) | (confGfxAdvanced ? 0x100u : 0u) |
                          ((uint32_t)confirmMode << 9) | (video_listvw.IsOpen() ? 0x10000u : 0u) |
                          (d3d_listvw.IsOpen() ? 0x20000u : 0u) | (ReportBox::IsOpen() ? 0x40000u : 0u);
    const bool enterHit = inpt->KbdLastHit == Input::KC_RETURN || inpt->KbdLastHit == Input::KC_NUMENTER;
    const bool enterDown = inpt->KbdLastDown == Input::KC_RETURN || inpt->KbdLastDown == Input::KC_NUMENTER;
    const bool repeat = enterHit && NC_STACK_winp::LastHitWasRepeat();
    if ( view != optionsView && (enterDown || repeat) && !optionsEnterLatch )
    {
        optionsEnterLatch = true;
        printf("options: Enter held into a new view: it acts again only after a release\n");
    }
    optionsView = view;
    if ( optionsEnterLatch )
    {
        if ( enterHit && !repeat )
            optionsEnterLatch = false;   // let go and pressed again: a new press
        else if ( !enterDown && !enterHit )
            optionsEnterLatch = false;   // let go
        else if ( enterHit )
            inpt->KbdLastHit = Input::KC_NONE;
    }
    const bool inOptions = EnvMode == ENVMODE_SETTINGS && !vr;
    if ( inOptions && inpt->KbdLastHit == Input::KC_RETURN && NC_STACK_winp::LastHitWasRepeat() )
        inpt->KbdLastHit = Input::KC_NONE;   // held Enter's repeats never act in Options
    // the mouse first: a press or release on the page lets the keys' choice go before a key acts
    if ( inOptions && (inpt->ClickInf.flag & (TClickBoxInf::FLAG_LM_DOWN | TClickBoxInf::FLAG_LM_UP)) &&
         optionsFocus >= 0 )
    {
        printf("options: mouse press: the keys' choice (row %d) is let go\n", optionsFocus);
        optionsFocus = -1;
    }
    optionsPad = 0;
    // a box or a page without rows opened during the last frame: the buttons go back now (OptionsPadFrame also
    // checks before the next poll); this frame's presses were polled while owned and are dropped
    if ( optionsPadOwned && !OptionsPadWanted(true) )
    {
        NC_STACK_winp::TakePadPresses();
        OptionsPadFrame(false);
        return;
    }
    if ( !optionsPadOwned )
        return;   // the controller as in 0.8.7: its presses are not read here
    const uint32_t p = NC_STACK_winp::TakePadPresses();
    if ( !p )
        return;
    const uint32_t up = (1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP);
    const uint32_t down = (1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN);
    if ( video_listvw.IsOpen() )
    {
        if ( p & up )
            inpt->KbdLastHit = Input::KC_UP;
        else if ( p & down )
            inpt->KbdLastHit = Input::KC_DOWN;
        else if ( p & (1u << PadRemap::BTN_A) )
        {
            inpt->KbdLastHit = Input::KC_RETURN;
            printf("options: controller A: the list's choice\n");
        }
        else if ( p & (1u << PadRemap::BTN_B) )
        {
            yw_CloseOptionLists(this);
            printf("options: controller B: list closed\n");
        }
        return;
    }
    optionsPad = p & (kOptionsPadButtons | (1u << NC_STACK_winp::PAD_STICK_UP) | (1u << NC_STACK_winp::PAD_STICK_DOWN));
#endif
}

// The keys and the controller on the Options, Sound and Game pages (OptionsPages::Handle): Up / Down (D-pad, left
// stick) choose a row, Left / Right step its value, Enter (A) changes, clicks or opens it. Enter with no row chosen
// stays OK, as it always was; the controller's A with no row chosen chooses the first row instead (it never applies
// by itself). B = Esc. Not while a list, a box or the ADVANCED page has the keys (OptionsPreInput routes the
// controller there).
bool UserData::OptionsKeys(TInputState *inpt)
{
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false;
#endif
#ifdef __ANDROID__
    (void)inpt;
    return false;
#else
    const uint32_t pad = optionsPad;
    optionsPad = 0;
    if ( confGfxAdvanced || confirmMode || video_listvw.IsOpen() || d3d_listvw.IsOpen() || ReportBox::IsOpen() )
        return false;
    OptionsPages::Key k = OptionsPages::KEY_NONE;
    bool fromPad = false;
    switch ( inpt->KbdLastHit )
    {
    case Input::KC_UP:     k = OptionsPages::KEY_UP; break;
    case Input::KC_DOWN:   k = OptionsPages::KEY_DOWN; break;
    case Input::KC_LEFT:   k = OptionsPages::KEY_LEFT; break;
    case Input::KC_RIGHT:  k = OptionsPages::KEY_RIGHT; break;
    case Input::KC_RETURN: k = OptionsPages::KEY_ENTER; break;
    default: break;
    }
    if ( k == OptionsPages::KEY_NONE && pad )
    {
        fromPad = true;
        if ( pad & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP)) )
            k = OptionsPages::KEY_UP;
        else if ( pad & ((1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN)) )
            k = OptionsPages::KEY_DOWN;
        else if ( pad & (1u << PadRemap::BTN_DPLEFT) )
            k = OptionsPages::KEY_LEFT;
        else if ( pad & (1u << PadRemap::BTN_DPRIGHT) )
            k = OptionsPages::KEY_RIGHT;
        else if ( pad & (1u << PadRemap::BTN_A) )
            k = optionsFocus >= 0 ? OptionsPages::KEY_ENTER : OptionsPages::KEY_DOWN;
        else if ( pad & (1u << PadRemap::BTN_B) )
        {
            inpt->KbdLastHit = Input::KC_ESCAPE;   // B = Esc: back from a page, else close Options as Esc does
            printf("options: controller B (Esc)\n");
            return false;
        }
    }
    if ( k == OptionsPages::KEY_NONE )
        return false;
    ShellRows host(this);
    const int before = optionsFocus;
    const OptionsPages::Result res = OptionsPages::Handle(optionsPage, optionsFocus, k, host);
    if ( res == OptionsPages::RES_NONE )
        return false;
    if ( optionsFocus != before )
        printf("options: %s: row %d\n", fromPad ? "controller" : "keys", optionsFocus);
    else
        printf("options: %s: row %d %s\n", fromPad ? "controller" : "keys", optionsFocus,
               res == OptionsPages::RES_CHANGED ? "changed" : "(nothing to change)");
    return true;   // a key used on a chosen row never falls through (Enter is not OK while a row is chosen)
#endif
}

// the focused row's caption in the selected-row colour with "> " in front (the CONTROLLER BUTTONS page's colour);
// the mark comes off the row the focus left. A caption a page refresh rewrote is marked again from its new text.
// While the mouse points at nothing the hint line shows the row's hint (the keys' hint when it has none).
void UserData::OptionsFocusMark()
{
    if ( !video_button )
        return;
    int want = 0;
    const OptionsPages::Row *r = nullptr;
    if ( EnvMode == ENVMODE_SETTINGS && !confGfxAdvanced && optionsFocus >= 0 )
    {
        r = OptionsPages::Find(optionsFocus);
        if ( r && OptionsRowUsable(r->key) )
            want = r->label;
        else
            r = nullptr;
    }
    if ( optionsMarkId && optionsMarkId != want )
    {
        const int i = video_button->GetIndexByID(optionsMarkId);
        if ( i >= 0 )
        {
            NC_STACK_button::button_str2 &b = video_button->field_d8[i];
            if ( b.caption == optionsMarkText )
                video_button->SetText(optionsMarkId, optionsMarkBase);
            b.txt_r = optionsMarkR;
            b.txt_g = optionsMarkG;
            b.txt_b = optionsMarkB;
        }
        optionsMarkId = 0;
    }
    if ( !want )
        return;
    const int i = video_button->GetIndexByID(want);
    if ( i < 0 )
        return;
    NC_STACK_button::button_str2 &b = video_button->field_d8[i];
    if ( optionsMarkId != want )
    {
        optionsMarkR = b.txt_r;
        optionsMarkG = b.txt_g;
        optionsMarkB = b.txt_b;
        optionsMarkId = want;
        optionsMarkText.clear();
    }
    if ( b.caption != optionsMarkText )
    {
        optionsMarkBase = b.caption;
        optionsMarkText = "> " + b.caption;
        video_button->SetText(want, optionsMarkText);
    }
    const SDL_Color &sel = p_YW->_iniColors[62];
    b.txt_r = sel.r;
    b.txt_g = sel.g;
    b.txt_b = sel.b;
    if ( p_YW->_toolTipId == 0 )
    {
        switch ( r->hint.block )
        {
        case OptionsPages::TXT_TOOLTIP:
            p_YW->SetShowingTooltip(r->hint.id);
            break;
        case OptionsPages::TXT_ADVANCED:
        case OptionsPages::TXT_DIALOGS:
        case OptionsPages::TXT_COMMON:
            p_YW->SetShowingTooltipText(OptionsRowText(r->hint));
            break;
        default:
            p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_OPTPAGE_KEYS_HINT));
            break;
        }
    }
}

// a resolution picked in the list and not yet applied that needs its confirm (Options OK / Enter ask the same)
static bool yw_ResChangePending(UserData *u)
{
    return (u->_settingsChangeOptions & 1) && u->_gfxMode != u->p_YW->_gfxMode && u->_gfxMode &&
           !yw_IsDesktopSize(u->_gfxMode);
}

// close the Options page's drop-down lists when a page change takes them off the screen, and lift their opener
// buttons as the lists' own close does (else the next click on the opener only lifts it)
static void yw_CloseOptionLists(UserData *u)
{
    NC_STACK_button::button_66arg st;
    st.field_4 = 2;
    if ( u->video_listvw.IsOpen() )
    {
        u->p_YW->GuiWinClose( &u->video_listvw );
        st.butID = 1156;
        u->video_button->SetState(&st);
    }
    if ( u->d3d_listvw.IsOpen() )
    {
        u->p_YW->GuiWinClose( &u->d3d_listvw );
        st.butID = 1172;
        u->video_button->SetState(&st);
    }
}

// open / close the ADVANCED page (the Options page hides while it is open)
static void yw_GfxAdvShow(UserData *u, bool open)
{
    u->confGfxAdvanced = open && u->gfxadv_button;
    if ( !u->gfxadv_button )
        return;
    if ( u->confGfxAdvanced )
    {
        u->video_button->HideScreen();
        u->gfxadv_button->ShowScreen();
    }
    else
    {
        u->gfxadv_button->HideScreen();
        if ( u->EnvMode == ENVMODE_SETTINGS )
            u->video_button->ShowScreen();
    }
}

// ADVANCED: its own page over the Options pages (the resolution list belongs to the Options page)
static void yw_OpenAdvancedPage(UserData *u)
{
#ifndef __ANDROID__
    yw_CloseOptionLists(u);
#endif
    yw_GfxAdvShow(u, true);
    u->GfxMenuRefresh();
}

// one step of a feature row: off <-> the quality's own level for on/off rows, else the next level
static void yw_GfxStepFeature(UserData *u, int f)
{
    if ( f < 0 || GfxSettings::EnvLocked(f) )
        return;
    const char *n = GfxSettings::FeatureName(f);
    if ( !strcmp(n, "RSCALE") && !GFX::Engine.RenderScaleAvailable() )
        return;   // no framebuffer objects on this OpenGL: render scale stays at 100 %
    const int skyF = GfxSettings::FeatureIndex("SKY");
    const int s3F = GfxSettings::FeatureIndex("SKY3D");
    (void)skyF;
    (void)s3F;
    if ( !strcmp(n, "DRAWDIST") )
    {
        // the quality's -> 1998 -> Short -> Medium -> Far -> Maximum -> the quality's (any own level)
        u->confDrawOwn = u->confDrawOwn >= GfxSettings::MaxLevel(f) ? -1 : u->confDrawOwn + 1;
        u->confGfxOverride[f] = (u->confDrawOwn < 0 || u->confDrawOwn == GfxSettings::PresetLevel(u->confGfxPreset, f)) ? -1 : u->confDrawOwn;
        return;
    }
    const int base = yw_ConfPresetLevel(u->confGfxPreset, u->confLook, f);
    const int cur = u->confGfxOverride[f] >= 0 ? u->confGfxOverride[f] : base;
    int nxt;
    if ( yw_GfxOnOff(n) )
        nxt = cur > 0 ? 0 : std::max(base, 1);
    else if ( !strcmp(n, "UISTYLE") )
        nxt = cur > 0 ? 0 : 1;
    else
        nxt = (cur + 1) % (GfxSettings::MaxLevel(f) + 1);
    u->confGfxOverride[f] = (nxt == base) ? -1 : nxt;
}

// Graphics rows: one click. Options page: 1142 LOOK, 1245 QUALITY, 1143 ADVANCED (opens its page); 1147 Aspect,
// 1148 Interface size, 1149 High-DPI. ADVANCED page: 1401.. a row's value, 1452 RESTART NOW, 1453 reset to the
// quality's, 1454 / 1145 BACK. 1144 / 1146 (older click scripts): the first row's level / the Sky row.
void UserData::GfxMenuCode(int code)
{
    // Graphics rows: edit the conf copy; OK applies.
    if ( code >= 1147 && code <= 1149 )
    {
        // Screen fit (ASPECT / INTERFACE / HIGH-DPI): next value; OK applies it on its own
        // (0x20000), never as a graphics-preset write.
        if ( code == 1147 )
            confAspect = DisplayLayout::NextAspect(confAspect);
        else if ( code == 1148 )
            confUiSize = DisplayLayout::NextUiSize(confUiSize);
        else
            confHighDpi = !confHighDpi;
        _settingsChangeOptions |= 0x20000;
        GfxMenuRefresh();
        return;
    }
#if UA_MONITOR_ROW
    if ( code == OptionsLayout::CODE_MONITOR )
    {
        // MONITOR: the next display; OK stores it for the next start and offers the restart (0x20000)
        confMonitor = MonitorChoice::Next(confMonitor, (int)s_monitorNames.size());
        _settingsChangeOptions |= 0x20000;
        GfxMenuRefresh();
        return;
    }
#endif
#if UA_BACKGROUND_ROW
    if ( code == OptionsLayout::CODE_BACKGROUND )
    {
        // IN BACKGROUND: the next value; OK applies it with the other display settings (0x20000)
        confBackground = BackgroundMode::Next(confBackground);
        _settingsChangeOptions |= 0x20000;
        GfxMenuRefresh();
        return;
    }
#endif
#if UA_FPSLIMIT_ROW
    if ( code == OptionsLayout::CODE_FPSLIMIT )
    {
        // FRAME RATE LIMIT: the next step; OK applies it with the other display settings (0x20000)
        confFpsLimit = FrameLimit::Next(confFpsLimit, System::IniConf::GfxMaxFps.Get<int>());
        _settingsChangeOptions |= 0x20000;
        GfxMenuRefresh();
        return;
    }
#endif
#if UA_SYNC_ROW
    if ( code == OptionsLayout::CODE_SYNC )
    {
        // SCREEN SYNC: on / off; OK applies it with the other display settings (0x20000)
        confScreenSync = !confScreenSync;
        _settingsChangeOptions |= 0x20000;
        GfxMenuRefresh();
        return;
    }
#endif
    if ( code == 1290 )
    {
        // TV MODE: on / off; OK applies it with the other screen-fit settings. Turning it on
        // puts Interface size back to AUTO (TV mode's size), so the switch always shows its
        // effect; a size picked afterwards is kept.
        confTvMode = !confTvMode;
        if ( confTvMode )
            confUiSize = DisplayLayout::UISIZE_AUTO;
        _settingsChangeOptions |= 0x20000;
        GfxMenuRefresh();
        return;
    }
    if ( code == 1142 || code == 1245 )
    {
        // LOOK: 1998 <-> REFORGED (everything together: per-feature rows, own draw distance and skies back to the
        // look's own). QUALITY: LOW -> MEDIUM -> HIGH -> ULTRA (REFORGED only; per-feature rows and the own draw
        // distance back to the quality's, the skies choice stays).
        if ( code == 1142 )
        {
            confLook = confLook == GfxLook::LOOK_1998 ? GfxLook::LOOK_REFORGED : GfxLook::LOOK_1998;
            confGfxSkies = GfxSettings::SKIES_FOLLOW;
        }
        else
        {
            if ( confLook == GfxLook::LOOK_1998 )
                return;
            confQuality = GfxLook::NextQuality(confQuality);
        }
        confGfxPreset = GfxLook::PresetFor(confLook, confQuality);
        for (int f = 0; f < 32; f++)
            if ( !GfxSettings::DeviceRow(f) )   // render scale: a device choice, kept
                confGfxOverride[f] = -1;
        confDrawOwn = -1;
    }
    else if ( code == 1143 )
    {
        yw_OpenAdvancedPage(this);   // only a view change: nothing to apply
        return;
    }
    else if ( code == 1145 || code == 1454 )
    {
        optionsPage = OptionsLayout::PAGE_MAIN;
        yw_GfxAdvShow(this, false);  // BACK: the rows keep what was set; OK on the Options page applies
        GfxMenuRefresh();
        return;
    }
    else if ( OptionsRowEvent(code) )
        return;   // a page button of the row table (SOUND, GAME, their Back): only a view change, OK applies the rest
    else if ( code == OptionsLayout::ID_ADV_TODISPLAY || code == OptionsLayout::CODE_TOGFX || code == OptionsLayout::CODE_BACK )
    {
        // only a view change, nothing to apply: ADVANCED -> Display and compatibility, its "Advanced graphics" back
        // to ADVANCED, its Back to Options (OK there applies everything, as from the ADVANCED page)
        yw_CloseOptionLists(this);
        if ( code == OptionsLayout::ID_ADV_TODISPLAY )
        {
            optionsPage = OptionsLayout::PAGE_DISPLAY;
            yw_GfxAdvShow(this, false);
        }
        else if ( code == OptionsLayout::CODE_TOGFX )
        {
            optionsPage = OptionsLayout::PAGE_MAIN;
            yw_GfxAdvShow(this, true);
        }
        else
            optionsPage = OptionsLayout::PAGE_MAIN;
        printf("options: page %s\n", confGfxAdvanced ? "advanced graphics" : optionsPage ? "display" : "options");
        GfxMenuRefresh();
        return;
    }
    else if ( code == 1453 )
    {
        // reset to the quality's: every row back to what LOOK + QUALITY give (own choices too)
        for (int f = 0; f < 32; f++)
            confGfxOverride[f] = -1;
        confDrawOwn = -1;
        confGfxSkies = GfxSettings::SKIES_FOLLOW;
        confViewShape = GfxSettings::VIEWSHAPE_ROUND;
        confVideos = GfxSettings::VIDEOS_LOOK;
        _settingsChangeOptions |= 0x40000;
    }
    else if ( code == 1452 )
    {
        // RESTART NOW from the ADVANCED page: apply everything as OK does, then start again. A resolution picked on
        // the Options page and not yet confirmed goes through its confirm first, as with OK: nothing is applied here
        // then; the box's OK applies everything, and the title offers the restart a change still needs.
        optionsPage = OptionsLayout::PAGE_MAIN;
        yw_GfxAdvShow(this, false);
        if ( yw_ResChangePending(this) )
        {
            printf("options: restart now: the new resolution is confirmed first\n");
            GfxMenuRefresh();
            ShowConfirmDialog(5, Locale::Text::Dialogs(Locale::DLG_S_RESCHANGE), Locale::Text::Dialogs(Locale::DLG_S_RESWARN), 0);
            return;
        }
        sb_0x46aa8c();
        _restartPromptDue = false;
        if ( _gfxSaveFailed || GfxSettings::UnsavedChanges() )
            return;   // not saved: a new start would bring the old settings back (the notice says why)
        AppRestart::Request("options (advanced)");
        envAction.action = EnvAction::ACTION_QUIT;
        return;
    }
    else if ( code == 1146 || (code >= 1401 && code < 1401 + kGfxAdvRowCount && kGfxAdvRows[code - 1401].kind == ADV_SKY) )
    {
        // Sky: 1998 -> Reforged -> Reforged + 3D clouds -> 1998 (the Skies choice, kept when the quality changes).
        // The step starts from what the row shows.
        const int skyF = GfxSettings::FeatureIndex("SKY");
        const int s3F = GfxSettings::FeatureIndex("SKY3D");
        const int cur = GfxSettings::SkiesFor(confGfxPreset, skyF >= 0 ? confGfxOverride[skyF] : -1, confGfxSkies);
        const int cur3 = GfxSettings::Sky3dFor(confGfxPreset, s3F >= 0 ? confGfxOverride[s3F] : -1, confGfxSkies, confLook);
        confGfxSkies = cur <= 0 ? GfxSettings::SKIES_NEW
                     : (cur3 <= 0 ? GfxSettings::SKIES_NEW3D : GfxSettings::SKIES_ORIGINAL);
        if ( skyF >= 0 )
            confGfxOverride[skyF] = -1;   // the choice decides both sky rows
        if ( s3F >= 0 )
            confGfxOverride[s3F] = -1;
    }
    else if ( code == 1144 || (code >= 1401 && code < 1401 + kGfxAdvRowCount) )
    {
        const GfxAdvRow &r = kGfxAdvRows[code == 1144 ? 0 : code - 1401];
        if ( r.kind == ADV_FOG )
        {
            confViewShape = confViewShape == GfxSettings::VIEWSHAPE_WIDE ? GfxSettings::VIEWSHAPE_ROUND
                                                                        : GfxSettings::VIEWSHAPE_WIDE;
            _settingsChangeOptions |= 0x40000;   // own choice: no preset write
            GfxMenuRefresh();
            return;
        }
        if ( r.kind == ADV_VIDEOS )
            confVideos = confVideos == GfxSettings::VIDEOS_LOOK ? GfxSettings::VIDEOS_HD
                       : (confVideos == GfxSettings::VIDEOS_HD ? GfxSettings::VIDEOS_1998 : GfxSettings::VIDEOS_LOOK);
        else
            yw_GfxStepFeature(this, GfxSettings::FeatureIndex(r.feature));
    }
    else
        return;
    _settingsChangeOptions |= 0x10000;
    GfxMenuRefresh();
}

// Go to options menu
void yw_UrlOpenFailed(NC_STACK_ypaworld *yw, const std::string &url)
{
    if ( !yw )
        return;
    const std::string l1 = Locale::Text::Advanced(Locale::ADV_OPEN_FAIL);
    const int st = yw->_levelInfo.State;
    if ( st == TLevelInfo::STATE_PLAYING || st == TLevelInfo::STATE_PAUSED )
    {
        // in a mission: one message line (the menu may be open over the battle)
        yw_arg159 m;
        m.txt = l1 + " " + url;
        m.unit = NULL;
        m.Priority = 100;
        m.MsgID = 0;
        yw->ypaworld_func159(&m);
        yw_MenuNotice(yw, l1, url); // the message log is hidden under the open menu: a box under it too
    }
    else if ( yw->_GameShell )
        yw->_GameShell->ShowConfirmDialog(ConfirmBox::URL_FAILED, l1, url, 1); // title / Options: a box with OK (its own mode: OK runs nothing)
    printf("open url: told the player to type %s\n", url.c_str());
}

std::string yw_UsageStatsCaption()
{
    return Locale::Text::Advanced(UsageStats::Enabled() ? Locale::ADV_STATS_ON : Locale::ADV_STATS_OFF);
}

void yw_UsageStatsToggle()
{
    UsageStats::SetEnabledByUser(!UsageStats::Enabled());
    printf("usage stats: %s (Options)\n", UsageStats::Enabled() ? "on" : "off");
}

// ---- Options: ENEMY COMMANDERS + Edit tuning file (src/aituning.h) ----

#if !defined(__ANDROID__)
bool yw_OpenSystem(const std::string &target); // main.cpp: the system opener (UA_OPEN_URL_LOG notes it in test runs)

// the tuning file's full path, for the box that names it
static std::string yw_TuningAbsPath(const std::string &path)
{
    const bool absolute = (!path.empty() && (path[0] == '/' || path[0] == '\\')) || (path.size() > 1 && path[1] == ':');
    if ( absolute )
        return path;
    char cwd[4096];
    if ( !getcwd(cwd, sizeof(cwd)) )
        return path;
    std::string d(cwd);
#if defined(_WIN32)
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    if ( !d.empty() && d.back() != '/' && d.back() != '\\' )
        d += sep;
    return d + path;
}

// what the system opener gets for a file or folder: macOS opens by file:// address, Windows and Linux by path
static std::string yw_OpenTarget(const std::string &abs)
{
#if defined(__APPLE__)
    return AITune::FileUrl(abs);
#else
    return abs;
#endif
}

// The box's lines hold 46 characters in both looks (the 1998 look's face is wider than the modern one the box
// measures with), so the box texts are kept to that and a path loses leading folders ("...") until it fits: the
// file's own name and the folders just above it always show (the full path is in the log).
static const size_t kBoxChars = 46;
static std::string yw_FitPath(const std::string &path)
{
    std::string p = path;
    for (int guard = 0; guard < 64 && p.size() > kBoxChars; guard++)
    {
        const size_t from = p.compare(0, 3, "...") == 0 ? 4 : 1;
        const size_t cut = p.find_first_of("/\\", from);
        if ( cut == std::string::npos )
            break;
        p = "..." + p.substr(cut);
    }
    return p;
}

// an information box with OK (ConfirmBox::TUNING_INFO; the Options page stays under it)
static void yw_TuningBox(UserData *u, Locale::ADV l1, const std::string &l2)
{
    u->ShowConfirmDialog(ConfirmBox::TUNING_INFO, Locale::Text::Advanced(l1), yw_FitPath(l2), 1);
}
#endif

void UserData::CommanderRefresh()
{
    if ( !video_button )
        return;
    const bool file = AITune::FileExists(AITune::FilePath());
    // a network game plays 1998 whatever is chosen: the button says so (greyed by OptionsApplyPage)
    const Locale::ADV v = p_YW->_isNetGame ? Locale::ADV_VAL_1998 : file ? Locale::ADV_CMDR_CUSTOM
                        : (confCommander == AITune::CHOICE_SMARTER ? Locale::ADV_CMDR_SMARTER : Locale::ADV_VAL_1998);
    video_button->SetText(OptionsLayout::ID_CMDR, Locale::Text::Advanced(v));
}

void UserData::CommanderCode(int code)
{
#if defined(__ANDROID__)
    (void)code;
#else
    const std::string path = AITune::FilePath();
    if ( code == OptionsLayout::ID_CMDR )
    {
        if ( p_YW->_isNetGame )
        {
            printf("options: enemy commanders: a network game plays 1998 (switch not used)\n");
            return;
        }
        if ( AITune::FileExists(path) )
        {
            // the file wins over the switch: offer to put it aside (OK = use the switch, CANCEL = keep the file)
            ShowConfirmDialog(ConfirmBox::TUNING_FILE, Locale::Text::Advanced(Locale::ADV_CMDR_FILE_L1), Locale::Text::Advanced(Locale::ADV_CMDR_FILE_L2), 0);
            printf("options: enemy commanders: the tuning file decides; asked whether to use the switch instead\n");
            return;
        }
        confCommander = confCommander == AITune::CHOICE_SMARTER ? AITune::CHOICE_1998 : AITune::CHOICE_SMARTER;
        confCommanderChanged = true;
        printf("options: enemy commanders: %s (applies with OK, from the next mission)\n", AITune::ChoiceKey(confCommander));
        CommanderRefresh();
    }
    else if ( code == OptionsLayout::ID_TUNING_EDIT )
    {
        // Edit tuning file: make it if there is none (the player's own put-aside file first, else the shipped
        // example, else the built-in values), open it in the text editor, else its folder, else name it in a box
        std::string base;
        if ( char *b = SDL_GetBasePath() )
        {
            base = b;
            SDL_free(b);
        }
        const AITune::EEnsure e = AITune::EnsureFile(path, AITune::ExampleCandidates(base));
        const std::string abs = yw_TuningAbsPath(path);
        static const char *what[] = {"already there", "put-aside file restored", "made from the shipped example",
                                     "made from the built-in values (no example found)", "could not be made"};
        printf("tuning file: %s: %s\n", abs.c_str(), what[e]);
        if ( e == AITune::ENSURE_FAILED )
        {
            yw_TuningBox(this, Locale::ADV_TUNING_FAILED, abs);
            return;
        }
        Locale::ADV l1 = Locale::ADV_TUNING_OPENED;
        if ( !yw_OpenSystem(yw_OpenTarget(abs)) )
        {
            std::string dir = abs;
            const size_t slash = dir.find_last_of("/\\");
            dir = slash == std::string::npos ? std::string(".") : dir.substr(0, slash + 1);
            l1 = yw_OpenSystem(yw_OpenTarget(dir)) ? Locale::ADV_TUNING_FOLDER : Locale::ADV_TUNING_OPENIT;
            printf("tuning file: %s\n", l1 == Locale::ADV_TUNING_FOLDER ? "the editor could not be opened; its folder is open"
                                                                        : "neither the editor nor the folder could be opened");
        }
        yw_TuningBox(this, l1, abs);
        CommanderRefresh();
    }
#endif
}

void UserData::CommanderTurnOffFile()
{
#if !defined(__ANDROID__)
    const std::string path = AITune::FilePath();
    const std::string off = AITune::TurnOff(path);
    if ( !off.empty() )
        printf("options: tuning file renamed to %s: the switch decides again\n", off.c_str());
    else
    {
        printf("options: the tuning file %s could not be renamed\n", path.c_str());
        yw_TuningBox(this, Locale::ADV_CMDR_FILE_L1, yw_TuningAbsPath(path));
    }
    CommanderRefresh();
#endif
}

void UserData::ShowOptionsMenu()
{
    printf("shell: Options page opened\n");
    titel_button->HideScreen();

    confGfxAdvanced = false;
    optionsPage = OptionsLayout::PAGE_MAIN;
    optionsFocus = -1;          // no row chosen: the mouse page as always until a key chooses one
    OptionsFocusMark();         // a mark left from the last visit comes off
    optionsInjectCode = 0;
    if ( gfxadv_button )
        gfxadv_button->HideScreen();
#ifndef __ANDROID__
    {
        confShowFps = yw_ShowFps();
        NC_STACK_button::button_66arg fb;
        fb.butID = OptionsLayout::ID_SHOWFPS;
        fb.field_4 = confShowFps ? 1 : 2;   // 1 = ticked, 2 = clear
        video_button->SetState(&fb);
        confTips = Newcomer::TipsOn(p_YW);   // Beginner tips (this profile)
        confFlyerRecovery = FlyerRecovery::Choice(); // Help stuck aircraft (built row: OptionsBuiltRowsLoad)
        confCoop = CoopPrefs::Current();             // the co-op display choices (built rows)
        confStationTurning = StationTurnGame::g_solo; // Turn the Host Station (built row)
        fb.butID = OptionsLayout::ID_TIPS;
        fb.field_4 = confTips ? 1 : 2;
        video_button->SetState(&fb);
        video_button->SetText(OptionsLayout::ID_TIPSRESET, Locale::Text::Advanced(Locale::ADV_TIPS_RESET));
    }
#endif
    GfxMenuLoad();
#ifdef UA_VR_ENABLED
    if ( !VR::Active() )
#endif
    {
        video_button->SetText(1240, yw_UsageStatsCaption()); // may have changed in VR / at start-up
        // REPORT A BUG opens the in-game box: the button names its key as bound now (Input Settings)
        const std::string k = ReportBox::KeyName(p_YW);
        video_button->SetText(1241, Locale::Text::Advanced(Locale::ADV_REPORT_BUG) + (k.empty() ? std::string() : " (" + k + ")"));
    }
    confCommander = AITune::Choice();
    confCommanderChanged = false;
    OptionsBuiltRowsLoad();   // the rows that build their own controls show the Options copy
    CommanderRefresh();

    video_button->ShowScreen();

    EnvMode = ENVMODE_SETTINGS;

    if ( video_listvw.IsOpen() )
    {
        p_YW->GuiWinClose( &video_listvw );
        p_YW->GuiWinOpen( &video_listvw );
    }

    SyncModeList();
}

// The resolution list is built here, when Options (or its dropdown) opens, for the
// window's current display and pixel scale, and never while the dropdown is open (a
// display or scale change closes it; the next open rebuilds). The choice is kept by its
// dimensions (_gfxMode); list indices are recomputed on every build.
void UserData::SyncModeList()
{
    GFX::GFXEngine::Instance.RebuildModeList();
    const int n = (int)GFX::GFXEngine::Instance.GetAvailableModes().size();
    int idx = -1;
    if ( _gfxMode.w > 0 && _gfxMode.h > 0 )
        idx = GFX::GFXEngine::Instance.GetGfxModeIndex(Common::Point(_gfxMode.w, _gfxMode.h));
    _gfxModeIndex = idx;                      // -1: the chosen size is not offered on this display
    if ( idx < 0 && _gfxMode.native )
    {
        // the size is not listed here (kept by the profile, or the window on another display): no native mark
        _gfxMode.native = false;
        if ( video_button )
            video_button->SetText(1156, yw_ShellResCaption(_gfxMode));
    }
    if ( idx >= 0 )
    {
        // this display's entry (its native mark), the closed row's caption with it
        const bool win = _gfxMode.windowed;
        _gfxMode = GFX::GFXEngine::Instance.GetAvailableModes().at(idx);
        _gfxMode.windowed = win;
        if ( video_button )
            video_button->SetText(1156, yw_ShellResCaption(_gfxMode));
    }
    video_listvw.numEntries = n;
    video_listvw.selectedEntry = idx < 0 ? 0 : idx;
    int first = video_listvw.firstShownEntries;
    if ( video_listvw.selectedEntry < first || video_listvw.selectedEntry >= first + video_listvw.shownEntries )
        first = video_listvw.selectedEntry;
    if ( first > n - video_listvw.shownEntries )
        first = n - video_listvw.shownEntries;
    video_listvw.firstShownEntries = first < 0 ? 0 : first;
    _resListOpenSel = video_listvw.selectedEntry;
    printf("options: %d resolutions, selected %dx%d at index %d\n", n, _gfxMode.w, _gfxMode.h, idx);
}

void UserData::ShowSaveLoadMenu()
{
    titel_button->HideScreen();

    disk_button->ShowScreen();

    EnvMode = ENVMODE_SELPLAYER;

    for( ProfileList::iterator it = profiles.begin(); it != profiles.end(); it++ )
    {
        if ( !StriCmp(it->name, UserName))
        {
            it->totalElapsedTime = p_YW->_playersStats[1].ElapsedTime;
            break;
        }
    }
    p_YW->GuiWinClose( &disk_listvw );
    p_YW->GuiWinOpen( &disk_listvw );
}

void UserData::ShowInputSettings()
{
    titel_button->HideScreen();

    button_input_button->ShowScreen();

    EnvMode = ENVMODE_INPUT;
    // the layout and route settings start from the profile each time the page opens
    confRouteAppend = (p_YW->_preferences & World::PREF_ROUTE_APPEND) != 0;
    RefreshInputControls();
    p_YW->GuiWinClose( &input_listview );
    p_YW->GuiWinOpen( &input_listview );
}

void sub_4D9550(NC_STACK_ypaworld *yw, int arg)
{
    UserData *usr = yw->_GameShell;

    std::string oldRsrc = Common::Env.SetPrefix("rsrc", "data:");

    std::string wavName;
    if ( usr->default_lang_dll )
        wavName = fmt::sprintf("sounds/speech/%s/9%d.wav", *usr->default_lang_dll, arg);
    else
        wavName = fmt::sprintf("sounds/speech/language/9%d.wav", arg);

    if ( !uaFileExist(std::string("rsrc:") + wavName) )
        wavName = fmt::sprintf("sounds/speech/language/9%d.wav", arg);
    
    NC_STACK_sample *&pSmpl = usr->samples1.at(World::SOUND_ID_CHAT);

    if ( pSmpl )
    {
        SFXEngine::SFXe.sub_424000(&usr->samples1_info, World::SOUND_ID_CHAT);
        SFXEngine::SFXe.ForceStopSource(&usr->samples1_info, World::SOUND_ID_CHAT);
        pSmpl->Delete();
        pSmpl = NULL;
    }

    pSmpl = Nucleus::CInit<NC_STACK_wav>({{NC_STACK_rsrc::RSRC_ATT_NAME, wavName}});
    if ( pSmpl )
    {
        TSoundSource &pSnd = usr->samples1_info.Sounds.at(World::SOUND_ID_CHAT);
        pSnd.Volume = 500;
        pSnd.Pitch = 0;
        pSnd.PSample = pSmpl->GetSampleData();
        
        SFXEngine::SFXe.startSound(&usr->samples1_info, World::SOUND_ID_CHAT);
    }

    Common::Env.SetPrefix("rsrc", oldRsrc);
}

void sub_4D0C24(NC_STACK_ypaworld *yw, const std::string &a1, const std::string &a2)
{
    UserData *usr = yw->_GameShell;

    if ( StriCmp(a1, usr->lastSender) )
    {
        if ( usr->msgBuffers.size() )
            usr->msgBuffers.pop_front();

        usr->msgBuffers.push_back( fmt::sprintf("> %s:", a1));
        usr->lastSender = a1;
    }

    if ( usr->msgBuffers.size() >= 31 )
        usr->msgBuffers.pop_front();

    usr->msgBuffers.push_back( a2 );
   
    if ( usr->netSelMode == UserData::NETSCREEN_INSESSION )
    {
        int v22 = usr->msgBuffers.size() - 6;

        if ( v22 < 0 )
            v22 = 0;

        yw->_GameShell->network_listvw.firstShownEntries = v22;


        yw->_GameShell->network_listvw.numEntries = yw->_GameShell->msgBuffers.size();

        int v24;

        if ( usr->network_listvw.numEntries >= 6 )
            v24 = 6;
        else
            v24 = usr->network_listvw.numEntries;

        yw->_GameShell->network_listvw.shownEntries = v24;
    }
}


void UserData::yw_returnToTitle()
{
    yw_calcPlayerScore(p_YW);
    p_YW->FreeDebrief();

    sub_bar_button->HideScreen();

    titel_button->ShowScreen();

    EnvMode = ENVMODE_TITLE;
    returnToTitle = false;
}

void UserData::ShowLanguageMenu()
{
    titel_button->HideScreen();

    locale_button->ShowScreen();

    EnvMode = ENVMODE_SELLOCALE;
    p_YW->GuiWinClose( &local_listvw );
    p_YW->GuiWinOpen( &local_listvw );

    int i = 0;
    for(const auto &x : lang_dlls)
    {
        if ( &x == default_lang_dll )
            break;

        i++;
    }

    local_listvw.selectedEntry = i;
}

// false: not left yet (a shared guest's debriefing still waiting for the host's totals closes by itself once they
// show, kill_credit_hooks.h); nothing else of the leave happens meanwhile
bool sub_4EDCD8(NC_STACK_ypaworld *yw)
{
    if ( yw->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING && CoopDebrief::HoldClose(yw) )
        return false;
    yw->_briefScreen.Stage = TBriefengScreen::STAGE_CANCEL;
    return true;
}

void UserData::ShowMenuMsgBox(int code, const std::string &txt1, const std::string &txt2, bool okOnly)
{
    _menuMsgBoxCode = code;
    
    Gui::UAMessageBox *bx = _menuMsgBox->GetMsgBox();
    bx->SetInform(okOnly);
    bx->Result = 0;
    bx->SetTexts(txt1, txt2);
    
    _menuMsgBox->ToFront();
    _menuMsgBox->SetEnable(true);
}


void UserData::ShowConfirmDialog( int a2, const std::string &txt1, const std::string &txt2, int a5)
{
    yw_KeysAskRowsOff(this); // every box but the keys question has the 1998 two caption rows
    confirmMode = a2;

    // the 1998 captions and width (modes 7 / 8 relabel them after this call)
    confirm_button->SetText(1300, Locale::Text::Common(Locale::CMN_OK));
    confirm_button->SetText(1301, Locale::Text::Common(Locale::CMN_CANCEL));
    {
        NC_STACK_button::button_arg76 w;
        w.xpos = -1;
        w.ypos = -1;
        w.width = p_YW->_screenSize.x * 0.125;
        w.butID = 1300;
        confirm_button->setXYWidth(&w);
        w.butID = 1301;
        confirm_button->setXYWidth(&w);
        NC_STACK_button::button_66arg off;
        off.butID = 1301;
        off.field_4 = 0;
        confirm_button->Disable(&off); // setXYWidth made it clickable; enabled below only for two buttons
    }

    NC_STACK_button::button_66arg v12;
    v12.butID = 1300;
    confirm_button->Enable(&v12);


    NC_STACK_button::button_arg76 v10;

    if ( a5 )
    {
        v10.butID = 1300;
        v10.xpos = p_YW->_screenSize.x * 0.4375;
        v10.ypos = -1;
        v10.width = -1;
        //v11 = -1;
        confirm_button->setXYWidth(&v10);
    }
    else
    {
        v12.butID = 1301;
        confirm_button->Enable(&v12);

        v10.butID = 1300;
        v10.xpos = p_YW->_screenSize.x * 0.25;
        v10.ypos = -1;
        v10.width = -1;
        //v11 = -1;
        confirm_button->setXYWidth(&v10);

        v10.butID = 1301;
        v10.xpos = p_YW->_screenSize.x * 0.625;
        confirm_button->setXYWidth(&v10);
    }

    // the two lines as the .lng has them, unless one is wider than the box in this font (the 1998 look's
    // bitmap font is wider): then split again where both fit (src/text_wrap.h)
    TileMap *capFont = GFX::Engine.GetTileset(16);
    auto measure = [capFont](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return (w >= 0 || !capFont) ? w : capFont->GetWidth(t);
    };
    const int room = p_YW->_screenSize.x * 0.5 - (capFont ? capFont->map['a'].w : 8);
#ifdef __ANDROID__
    const std::pair<std::string, std::string> lines(txt1, txt2);   // the Quest / phone boxes as they were
    (void)measure;
    (void)room;
#else
    const std::pair<std::string, std::string> lines = TextWrap::WrapTwoLines(txt1, txt2, measure, room);
#endif
    if ( lines.first != txt1 )
        printf("confirm box: text re-wrapped to fit (%d px)\n", room);

    confirm_button->SetText(1302, lines.first);

    if ( !lines.second.empty() )
        confirm_button->SetText(1303, lines.second);
    else
        confirm_button->SetText(1303, " ");

    confirm_button->ShowScreen();
}

void ypaworld_func158__sub0__sub9(NC_STACK_ypaworld *yw)
{
    yw->_briefScreen.Stage = TBriefengScreen::STAGE_PLAYLEVEL;
}

void ShowInputSettings2(NC_STACK_ypaworld *yw)
{
    if ( CoopMap::BriefStep(yw, true) )   // (a co-op briefing: the host's page steps are the guests' too)
        yw->_briefScreen.TimerStatus = TBriefengScreen::TIMER_RESTART;
}

void ShowInputSettings1(NC_STACK_ypaworld *yw)
{
    if ( CoopMap::BriefStep(yw, false) )
        yw->_briefScreen.TimerStatus = TBriefengScreen::TIMER_FAST;
}


void UserData::InputConfCancel()
{
    for(TInputConf &konf : InputConfig)
    {
        konf.PKeyCode = konf.PKeyCodeBkp;
        konf.NKeyCode = konf.NKeyCodeBkp;
    }
}

void UserData::InputPageCancel()
{
    EnvMode = ENVMODE_TITLE;
    InputConfCancel();

    NC_STACK_button::button_66arg v6;
    v6.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_INPUT_SETTINGS;
    v6.field_4 = 2;
    sub_bar_button->SetState(&v6);

    inputChangedParts = 0;

    RefreshInputControls();

    button_input_button->HideScreen();

    p_YW->GuiWinClose( &input_listview );

    titel_button->ShowScreen();
}

static int s_keysShown = -1; // the caption on the keys page's KEYS button (-1: set it again)

void UserData::RefreshInputControls()
{
    if ( !button_input_button )
        return;

    const uint32_t p = p_YW->_preferences;
    NC_STACK_button::button_66arg v6;
    // field_4: 1 = ticked, 2 = clear
    const struct { int id; bool on; } boxes[] = {
        { 1050, !(p & World::PREF_JOYDISABLE) },
        { 1061, altJoystickEnabled },
        { 1055, !(p & World::PREF_FFDISABLE) },   // ticked = force feedback on
        { 1065, (p & World::PREF_ENGINERUMBLE) != 0 },
        { 1067, (p & World::PREF_INVERTAIM_TANK) != 0 },
        { 1068, (p & World::PREF_INVERTAIM_AIR) != 0 },
        { 1075, (p & World::PREF_INVERT_PAD_X) != 0 },
        { 1076, (p & World::PREF_INVERT_MOUSE_Y) != 0 },
        { 1077, (p & World::PREF_INVERT_MOUSE_X) != 0 },
        { 1085, (p & World::PREF_ROUTE_APPEND) != 0 },
    };
    for (const auto &b : boxes)
    {
        if ( ((b.id >= 1075 && b.id <= 1077) || b.id == 1085) && !yw_DesktopInverts() )
            continue; // not on the VR shell's page
        v6.butID = b.id;
        v6.field_4 = b.on ? 1 : 2;
        button_input_button->SetState(&v6);
    }
    button_input_button->SetText(1066, Locale::Text::Advanced(altJoystickEnabled ? Locale::ADV_TANKSTICK_AIM : Locale::ADV_TANKSTICK_DRIVE));
    if ( EnvMode != ENVMODE_INPUT )
        confRouteAppend = (p & World::PREF_ROUTE_APPEND) != 0;
    s_keysShown = -1;
    RefreshKeyLayoutButton();
}

// ---------------------------------------------------------------------------------------------
// Keyboard layouts on the keys page (src/key_layout.h). The layout shown is worked out from the
// keys themselves (1998 / WASD / CUSTOM), never from a stored setting. A switch changes only the
// keys the two layouts set differently; Reset Defaults gives the factory keys of the layout in
// effect (asking which when it is CUSTOM). Both change key codes only: no profile file is read,
// so no other setting (joystick, inverts, VR, video ...) can change. OK keeps the keys, Cancel
// puts the old ones back.
// ---------------------------------------------------------------------------------------------

// Use the Modern keyboard shortcut only with its stock flight and lift pairs.
// Existing WASD profiles work without rewriting a save. A player who has chosen
// different keys for one of these axes keeps the explicit aircraft bindings.
bool UserData::ModernHelicopterKeys() const
{
    const auto &nose = InputConfig[World::INPUT_BIND_FLY_HEIGHT];
    const auto &speed = InputConfig[World::INPUT_BIND_FLY_SPEED];
    const auto &lift = InputConfig[World::INPUT_BIND_GUN_HEIGHT];
    return nose.NKeyCode == Input::KC_UP && nose.PKeyCode == Input::KC_DOWN
        && speed.NKeyCode == Input::KC_S && speed.PKeyCode == Input::KC_W
        && lift.NKeyCode == Input::KC_F && lift.PKeyCode == Input::KC_R;
}

// the page's keys, named as input.def names them (the engine's own key names)
static std::vector<KeyLayout::Binding> yw_PageBinds(const UserData *u)
{
    std::vector<KeyLayout::Binding> out;
    auto name = [](int16_t c) { return c > 0 ? Input::Engine.KeyNamesTable.at(c).Name : std::string(); };
    for (size_t i = 1; i < u->InputConfig.size(); i++)
    {
        const UserData::TInputConf &k = u->InputConfig[i];
        const int t = k.Type == World::INPUT_BIND_TYPE_SLIDER ? KeyLayout::BIND_SLIDER
                    : (k.Type == World::INPUT_BIND_TYPE_BUTTON ? KeyLayout::BIND_BUTTON
                    : (k.Type == World::INPUT_BIND_TYPE_HOTKEY ? KeyLayout::BIND_HOTKEY : 0));
        if ( t )
            out.push_back({t, k.KeyID, t == KeyLayout::BIND_SLIDER ? name(k.NKeyCode) : std::string(), name(k.PKeyCode)});
    }
    return out;
}

static int yw_ConfIndex(int type, int slot)
{
    const uint32_t t = type == KeyLayout::BIND_SLIDER ? World::INPUT_BIND_TYPE_SLIDER
                     : (type == KeyLayout::BIND_BUTTON ? World::INPUT_BIND_TYPE_BUTTON : World::INPUT_BIND_TYPE_HOTKEY);
    return UserData::InputIndexFromConfig(t, slot);
}

// write bindings back to the page's keys (only the ones named; "" = no key)
static void yw_SetPageBinds(UserData *u, const std::vector<KeyLayout::Binding> &binds)
{
    for (const KeyLayout::Binding &b : binds)
    {
        const int idx = yw_ConfIndex(b.type, b.slot);
        const int16_t pos = b.pos.empty() ? (int16_t)Input::KC_NONE : Input::Engine.GetKeyIDByName(b.pos);
        const int16_t neg = b.neg.empty() ? (int16_t)Input::KC_NONE : Input::Engine.GetKeyIDByName(b.neg);
        if ( idx < 0 || pos < 0 || neg < 0 )
        {
            ypa_log_out("input page: key %s / %s for slot %d not known, left as it was\n", b.neg.c_str(), b.pos.c_str(), b.slot);
            continue;
        }
        UserData::TInputConf &k = u->InputConfig[idx];
        k.PKeyCode = pos;
        if ( b.type == KeyLayout::BIND_SLIDER )
            k.NKeyCode = neg;
    }
}

static KeyLayout::Layout s_keysTarget = KeyLayout::LAYOUT_WASD;
static KeyLayout::Plan s_keysPlan;
static std::vector<std::string> s_keysAsk;       // conflicting keys, asked one by one
static size_t s_keysAt = 0;
static std::set<std::string> s_keysKeep;         // ... the ones the player keeps

// "KEYS: 1998" / "KEYS: MODERN (WASD)" / "KEYS: CUSTOM", from the page's keys
void UserData::RefreshKeyLayoutButton()
{
    if ( !button_input_button )
        return;
    const int l = KeyLayout::Detect(yw_PageBinds(this));
    if ( l == s_keysShown )
        return;
    s_keysShown = l;
    button_input_button->SetText(1084, Locale::Text::Advanced(l == KeyLayout::LAYOUT_WASD ? Locale::ADV_KEYS_WASD
                                 : (l == KeyLayout::LAYOUT_1998 ? Locale::ADV_KEYS_1998 : Locale::ADV_KEYS_CUSTOM)));
}

static std::string yw_Fill1(std::string s, const std::string &v)
{
    const size_t at = s.find("%s");
    if ( at != std::string::npos )
        s.replace(at, 2, v);
    return s;
}

// "1998 or WASD?" (switch from CUSTOM: KEYS_WHICH; Reset Defaults from CUSTOM: KEYS_RESET; src/confirm_box.h)
void UserData::KeysAskWhich(int mode)
{
    ShowConfirmDialog(mode, Locale::Text::Advanced(Locale::ADV_KEYS_WHICH), std::string(), 0);
    yw_ConfirmButtons(p_YW, confirm_button, Locale::Text::Advanced(Locale::ADV_KEYS_1998), 1300,
                      Locale::Text::Advanced(Locale::ADV_KEYS_WASD), 1301);
}

// a key as the game shows it (the key list's own name: the player's keyboard for character keys,
// LoadKeyNames), for the WASD layout's key names ("W", "A" ...)
static std::string yw_KeyShownName(const std::string &key)
{
    const int16_t code = Input::Engine.GetKeyIDByName(key);
    if ( code > 0 && !Input::Engine.KeyTitle.at(code).empty() )
        return Input::Engine.KeyTitle.at(code);
    std::string up = key;
    for (char &c : up)
        c = (char)toupper((unsigned char)c);
    return up;
}

// the KEYS button
void UserData::KeysButton()
{
    const KeyLayout::Layout l = KeyLayout::Detect(yw_PageBinds(this));
    if ( l == KeyLayout::LAYOUT_CUSTOM )
    {
        KeysAskWhich(ConfirmBox::KEYS_WHICH);
        return;
    }
    s_keysTarget = l == KeyLayout::LAYOUT_1998 ? KeyLayout::LAYOUT_WASD : KeyLayout::LAYOUT_1998;
    // the four driving keys by the names this keyboard has (Z Q S D on AZERTY), as the first-start question
    const std::string ask = s_keysTarget == KeyLayout::LAYOUT_WASD
        ? KeysAsk::WithDriveKeys(Locale::Text::Advanced(Locale::ADV_KEYS_ASK_WASD), KeysAsk::DriveKeys(yw_KeyShownName))
        : Locale::Text::Advanced(Locale::ADV_KEYS_ASK_1998);
    printf("keys: KEYS confirmation: %s\n", ask.c_str());
    ShowConfirmDialog(ConfirmBox::KEYS_SWITCH, ask, Locale::Text::Advanced(Locale::ADV_KEYS_OTHERS), 0);
}

// Reset Defaults
void UserData::KeysResetButton()
{
    const KeyLayout::Layout l = KeyLayout::Detect(yw_PageBinds(this));
    if ( l == KeyLayout::LAYOUT_CUSTOM )
        KeysAskWhich(ConfirmBox::KEYS_RESET);
    else
        KeysReset(l);
}

// the next conflicting key (KEYS_CONFLICT: KEEP MINE / REPLACE), or carry the switch out
void UserData::KeysNextConflict()
{
    if ( s_keysAt < s_keysAsk.size() )
    {
        const std::string &key = s_keysAsk[s_keysAt];
        std::string holder;
        for (const KeyLayout::Conflict &k : s_keysPlan.conflicts)
            if ( k.key == key && holder.empty() )
            {
                const int idx = yw_ConfIndex(k.type, k.slot);
                holder = idx > 0 ? InputConfigTitle[idx] : std::string("?");
            }
        const int16_t code = Input::Engine.GetKeyIDByName(key);
        const std::string label = code > 0 && !Input::Engine.KeyTitle.at(code).empty() ? Input::Engine.KeyTitle.at(code) : key;
        ShowConfirmDialog(ConfirmBox::KEYS_CONFLICT, yw_Fill1(Locale::Text::Advanced(Locale::ADV_KEYS_YOURS), label), holder, 0);
        yw_ConfirmButtons(p_YW, confirm_button, Locale::Text::Advanced(Locale::ADV_KEYS_KEEP), 1300,
                          Locale::Text::Advanced(Locale::ADV_KEYS_TAKE), 1301);
        printf("input page: key %s is the player's own key for \"%s\": asked\n", key.c_str(), holder.c_str());
        return;
    }
    std::vector<KeyLayout::Binding> binds = yw_PageBinds(this);
    const std::vector<KeyLayout::Conflict> lost = KeyLayout::ApplyPlan(binds, s_keysPlan, s_keysKeep);
    yw_SetPageBinds(this, binds);
    printf("input page: key layout %s applied (%d keys changed, %d kept by the player, %d taken from other actions)\n",
           s_keysPlan.target == KeyLayout::LAYOUT_WASD ? "WASD" : "1998", (int)s_keysPlan.changes.size(),
           (int)s_keysKeep.size(), (int)lost.size());
    RefreshKeyLayoutButton();
}

void UserData::KeysSwitch(int target)
{
    s_keysPlan = KeyLayout::PlanSwitch(yw_PageBinds(this), (KeyLayout::Layout)target);
    s_keysAsk.clear();
    for (const KeyLayout::Conflict &k : s_keysPlan.conflicts)
        if ( std::find(s_keysAsk.begin(), s_keysAsk.end(), k.key) == s_keysAsk.end() )
            s_keysAsk.push_back(k.key);
    s_keysAt = 0;
    s_keysKeep.clear();
    KeysNextConflict();
}

// Reset Defaults: the factory keys of a layout (src/key_layout.h, the same in every language);
// actions the 1998 file does not have keep the engine's own default
void UserData::KeysReset(int layout)
{
    static bool checked = false;
    if ( !checked )
    {
        // the built-in table is the 1998 factory file: say so (or what differs) once, when the file is there
        checked = true;
        if ( FSMgr::FileHandle *f = uaOpenFileAlloc("data:settings/language/input.def", "r") )
        {
            std::string text, line;
            while ( f->ReadLine(&line) )
                text += line + "\n";
            delete f;
            const std::vector<std::string> d = KeyLayout::Diff(KeyLayout::Factory1998(), KeyLayout::ParseFactory(text));
            if ( d.empty() )
                printf("input page: factory keys: the built-in 1998 table matches DATA/SETTINGS/LANGUAGE/input.def\n");
            for (const std::string &s : d)
                printf("input page: factory keys: input.def differs: %s\n", s.c_str());
        }
    }
    for (TInputConf &konf : InputConfig)
    {
        konf.PKeyCode = konf.PKeyCodeDef;
        konf.NKeyCode = konf.NKeyCodeDef;
    }
    yw_SetPageBinds(this, KeyLayout::Factory((KeyLayout::Layout)layout));
    printf("input page: Reset Defaults: the %s factory keys\n", layout == KeyLayout::LAYOUT_WASD ? "WASD" : "1998");
    RefreshKeyLayoutButton();
}

// an answer to one of the keys page's questions: 0 = the left button / Enter, 1 = the right button, 2 = Esc
void UserData::KeysAnswer(int mode, int answer)
{
    if ( mode == ConfirmBox::KEYS_SWITCH )
    {
        if ( answer == 0 )
            KeysSwitch(s_keysTarget);
        else
            printf("input page: key layout kept\n");
    }
    else if ( mode == ConfirmBox::KEYS_WHICH || mode == ConfirmBox::KEYS_RESET )
    {
        if ( answer == 2 )
            printf("input page: key layout kept\n");
        else if ( mode == ConfirmBox::KEYS_WHICH )
            KeysSwitch(answer == 0 ? KeyLayout::LAYOUT_1998 : KeyLayout::LAYOUT_WASD);
        else
            KeysReset(answer == 0 ? KeyLayout::LAYOUT_1998 : KeyLayout::LAYOUT_WASD);
    }
    else if ( mode == ConfirmBox::KEYS_CONFLICT )
    {
        if ( answer == 2 )
        {
            printf("input page: key layout switch left (Esc), nothing changed\n");
            return;
        }
        if ( answer == 0 )
            s_keysKeep.insert(s_keysAsk[s_keysAt]);
        printf("input page: key %s: %s\n", s_keysAsk[s_keysAt].c_str(), answer == 0 ? "kept for the player's own action" : "replaced");
        s_keysAt++;
        KeysNextConflict();
    }
}

// ---------------------------------------------------------------------------------------------
// The keys question on the title (src/keys_ask.h): a new player chooses the 1998 keys or the modern
// WASD layout once, and sees what the modern layout moves. The box is the confirm box with more caption
// rows (ids 1304.., added while it is up and removed when any box opens or closes), wider rows, the
// buttons one row under the last, and a panel that grows with the rows (yw_KeysAskPanel). Its answer is
// kept in SAVE/<profile>/keysask.txt (src/keys_answer.h).
// ---------------------------------------------------------------------------------------------
static const int kKeysAskFirstRow = 1304;
static int s_keysAskExtraRows = 0;        // caption rows added (0 = the 1998 box as it is)
static int s_keysAskRowCount = 0;         // the rows of the box shown
static bool s_keysAskChecked = false;     // shown or found not due on this title visit
static int s_keysAskCandidate = -1;       // this title visit: could be due (1), cannot (0), not looked yet (-1)

static void yw_KeysAskRowsOff(UserData *u)
{
    if ( !s_keysAskRowCount || !u->confirm_button )
        return;
    for (int i = 0; i < s_keysAskExtraRows; i++)
        u->confirm_button->Remove(kKeysAskFirstRow + i);
    s_keysAskExtraRows = 0;
    s_keysAskRowCount = 0;
    // the two caption rows and the buttons back where CreateConfirmControls put them
    const Common::Point &sz = u->p_YW->_screenSize;
    NC_STACK_button::button_arg76 w;
    w.xpos = sz.x * 0.25;
    w.width = sz.x * 0.5;
    w.butID = 1302;
    w.ypos = sz.y * 0.4375;
    u->confirm_button->setXYWidth(&w);
    w.butID = 1303;
    w.ypos = sz.y * 0.46875;
    u->confirm_button->setXYWidth(&w);
    w.xpos = -1;
    w.width = -1;
    w.ypos = sz.y * 0.53125;
    w.butID = 1300;
    u->confirm_button->setXYWidth(&w);
    w.butID = 1301;
    u->confirm_button->setXYWidth(&w);
}

// the panel behind the keys question: from above its first row to under its buttons, as wide as the rows with the
// 1998 box's margins (ypaworld_func158__confirm_draw); false (nothing changed) for every other box
bool yw_KeysAskPanel(UserData *u, int *x, int *y, int *w, int *h)
{
    if ( !s_keysAskRowCount || u->confirmMode != ConfirmBox::KEYS_ASK )
        return false;
    const Common::Point &sz = u->p_YW->_screenSize;
    *x = sz.x * 0.13;
    *w = sz.x * 0.74;
    *y = sz.y * KeysAsk::PanelTop();
    *h = sz.y * (KeysAsk::PanelBottom((size_t)s_keysAskRowCount) - KeysAsk::PanelTop());
    return true;
}

static std::string yw_KeysAnswerFile(const std::string &profile)
{
    return fmt::sprintf("save:%s/%s", profile, KeysAnswer::kFile);
}

static KeysAnswer::Value yw_KeysAnswerRead(const std::string &profile)
{
    if ( profile.empty() )
        return KeysAnswer::NONE;
    FSMgr::FileHandle *f = uaOpenFileAlloc(yw_KeysAnswerFile(profile), "r");
    if ( !f )
        return KeysAnswer::NONE;
    std::string text, line;
    while ( f->ReadLine(&line) && text.size() < 4096 )
        text += line + "\n";
    delete f;
    return KeysAnswer::Parse(text);
}

// the profile's facts for the keys question (src/keys_ask.h), from the profile itself
static bool yw_KeysAskFacts(UserData *u, KeysAsk::Facts *f)
{
    NewcomerLogic::Facts p;
    if ( !Newcomer::ProfileFacts(u->p_YW, &p) )
        return false;
    f->desktop = p.desktop;
    f->netGame = p.netGame;
    f->scripted = p.scripted;
    // progress: the profile's statistics and won levels, and its mission saves except the benchmark's restart file
    // (NewcomerLogic's hasProgress counts that file, which the first-start benchmark itself writes)
    std::vector<std::string> files;
    if ( FSMgr::DirIter dir = uaOpenDir(fmt::sprintf("save:%s", u->UserName)) )
    {
        FSMgr::iNode *n;
        while ( dir.getNext(&n) )
            if ( n->getType() == FSMgr::iNode::NTYPE_FILE )
                files.push_back(n->getName());
    }
    f->hasProgress = u->_profileProgress || KeysAsk::SavesAreProgress(files, GfxSettings::BenchLevel());
    f->otherProfileProgress = p.otherProfileProgress;
    f->training1Won = p.training1Won;
    f->answer = yw_KeysAnswerRead(u->UserName);
    f->keys = yw_PageBinds(u);
    f->env = getenv("UA_KEYS_ASK");
    return true;
}

// the profile is asked now (log = say why or why not). The first time a profile is found due (no marker yet), it is
// recorded as "keys = pending": a mission started before the question came (e.g. Training 1 clicked into before the
// first-start benchmark) then does not cancel it; the answer replaces the marker.
static bool yw_KeysAskDue(UserData *u, bool log)
{
    KeysAsk::Facts f;
    if ( !yw_KeysAskFacts(u, &f) )
        return false;
    if ( KeysAsk::MarkPending(f) )
    {
        const bool ok = uaReplaceFile(yw_KeysAnswerFile(u->UserName), KeysAnswer::Serialize(KeysAnswer::PENDING));
        printf("keys: profile %s is a new player's: question pending%s\n", u->UserName.c_str(), ok ? "" : " (could not be written)");
        if ( ok )
            f.answer = KeysAnswer::PENDING;
    }
    const char *why = KeysAsk::WhyNot(f);
    if ( log )
    {
        printf("keys: question for profile %s: %s%s%s\n", u->UserName.c_str(), *why ? "not asked: " : "due", why,
               !*why && f.answer == KeysAnswer::PENDING ? " (pending)" : "");
        if ( !KeysAsk::Untouched(f.keys) )
        {
            int shown = 0; // which keys are the player's own (the first few)
            for (const std::string &d : KeyLayout::Diff(KeyLayout::Factory1998(), f.keys))
                if ( shown++ < 4 )
                    printf("keys: profile key not the factory one: %s\n", d.c_str());
        }
    }
    return !*why;
}

#ifdef UA_TEST_HOOKS
// test aid UA_KEYS_ASK_TEXT=long: every text of the box (and the action names) about 1.7 times as long, as a
// translation might be, to see the rows wrap in the font the box draws (test builds only)
static bool yw_KeysAskLongTexts()
{
    const char *v = getenv("UA_KEYS_ASK_TEXT");
    return v && (!strcmp(v, "long") || !strcmp(v, "huge"));
}
// UA_KEYS_ASK_TEXT=huge: about 4 times English (the short form must take over)
static bool yw_KeysAskHugeTexts()
{
    const char *v = getenv("UA_KEYS_ASK_TEXT");
    return v && !strcmp(v, "huge");
}
#endif

static void yw_ShowKeysAsk(UserData *u)
{
    NC_STACK_ypaworld *yw = u->p_YW;
    const std::vector<KeyLayout::Binding> binds = yw_PageBinds(u);
    bool longTexts = false;
#ifdef UA_TEST_HOOKS
    longTexts = yw_KeysAskLongTexts();
#endif
    auto name = [](const std::string &key) { return yw_KeyShownName(key); };
    auto title = [u, longTexts](int type, int slot) {
        const int idx = yw_ConfIndex(type, slot);
        const std::string t = idx > 0 ? yw_KeyActionTitle(u, idx, true) : std::string("?");
        return longTexts ? t + " (Tastenbelegung)" : t;
    };
    // measured in the font the caption rows are drawn with (tileset 16; the Reforged look's own text width when it
    // has one), in the shell's own units, at the rows' real width (the same measure ShowConfirmDialog wraps with)
    TileMap *capFont = GFX::Engine.GetTileset(16);
    auto measure = [capFont](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return (w >= 0 || !capFont) ? w : capFont->GetWidth(t);
    };
    const int rowX = yw->_screenSize.x * 0.15, rowW = yw->_screenSize.x * 0.70;
    const int room = rowW - (capFont ? capFont->map['a'].w * 2 : 16);
    KeysAsk::Texts t;
    t.title = Locale::Text::Advanced(Locale::ADV_KEYASK_TITLE);
    t.line1998 = Locale::Text::Advanced(Locale::ADV_KEYASK_1998);
    t.lineModern = Locale::Text::Advanced(Locale::ADV_KEYASK_MODERN);
    t.item = Locale::Text::Advanced(Locale::ADV_KEYASK_ITEM);
    t.later = Locale::Text::Advanced(Locale::ADV_KEYASK_LATER);
    t.shortModern = Locale::Text::Advanced(Locale::ADV_KEYASK_SHORT);
    if ( longTexts )
    {
        t.title = "Mit welchen Tasten moechtest du spielen? Bitte waehle jetzt.";
        t.line1998 = "1998: Die Pfeiltasten steuern Fahrzeuge und Flugzeuge wie im Original.";
        t.lineModern = "MODERN: %s steuern Fahrzeuge und Flugzeuge. Diese Tasten aendern sich:";
        t.item = "%s: jetzt %s (vorher %s)";
        t.later = "Du kannst es jederzeit aendern: Eingabe > TASTEN.";
#ifdef UA_TEST_HOOKS
        if ( yw_KeysAskHugeTexts() )
        {
            const std::string more = " Diese Zeile ist absichtlich sehr lang, damit sie in mehrere Zeilen umbrochen werden muss.";
            t.title += more;
            t.line1998 += more;
            t.lineModern += more;
            t.item += more;
            t.later += more;
        }
#endif
        t.shortModern = "MODERN: %s steuern Fahrzeuge und Flugzeuge; einige Tasten von 1998 wandern. Alles: Eingabe > TASTEN.";
    }
    const KeysAsk::Layout l = KeysAsk::Rows(t, KeysAsk::DriveKeys(name), KeysAsk::Moves(binds, name, title),
                                            measure, room, KeysAsk::kMaxRows);
    const std::vector<std::string> &rows = l.rows;
    const size_t n = rows.size();

    yw_HideTitleForBox(u);
    u->ShowConfirmDialog(ConfirmBox::KEYS_ASK, " ", " ", 0);
    yw_ConfirmButtons(yw, u->confirm_button, "> " + Locale::Text::Advanced(Locale::ADV_KEYASK_BTN_1998) + " <", 1300,
                      Locale::Text::Advanced(Locale::ADV_KEYASK_BTN_MODERN), 1301);
    const Common::Point &sz = yw->_screenSize;
    // the last two rows are the 1998 box's own caption rows (1302 / 1303), moved and widened; the others are added
    NC_STACK_button::button_arg76 w;
    for (int id = 1302; id <= 1303; id++)
    {
        const size_t i = n - 2 + (id - 1302);
        w.xpos = rowX;
        w.width = rowW;
        w.ypos = sz.y * KeysAsk::RowY(i);
        w.butID = id;
        u->confirm_button->setXYWidth(&w);
        u->confirm_button->SetText(id, rows[i].empty() ? std::string(" ") : rows[i]);
    }
    w.xpos = -1;
    w.width = -1;
    w.ypos = sz.y * KeysAsk::ButtonY(n);
    w.butID = 1300;
    u->confirm_button->setXYWidth(&w);
    w.butID = 1301;
    u->confirm_button->setXYWidth(&w);
    s_keysAskExtraRows = 0;
    for (size_t i = 0; i + 2 < n; i++)
    {
        NC_STACK_button::button_64_arg a;
        a.tileset_up = 16;
        a.tileset_down = 16;
        a.field_3A = 16;
        a.button_type = NC_STACK_button::TYPE_CAPTION;
        a.xpos = rowX;
        a.ypos = sz.y * KeysAsk::RowY(i);
        a.width = rowW;
        a.caption = rows[i].empty() ? std::string(" ") : rows[i];
        a.caption2.clear();
        a.downCode = 0;
        a.upCode = 0;
        a.pressedCode = 0;
        a.flags = NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
        a.button_id = kKeysAskFirstRow + (int)i;
        a.txt_r = yw->_iniColors[60].r;
        a.txt_g = yw->_iniColors[60].g;
        a.txt_b = yw->_iniColors[60].b;
        if ( u->confirm_button->Add(&a) )
            s_keysAskExtraRows++;
    }
    s_keysAskRowCount = (int)n;
    int widest = 0;
    for (const std::string &r : rows)
        widest = std::max(widest, measure(r));
    printf("keys: question shown (%d rows, widest %d of %d px%s%s%s%s, buttons at %.0f of %d)\n", (int)n, widest, room,
           l.wrapped ? ", wrapped" : "", l.dropped1998 ? ", without the 1998 row" : "", l.compact ? ", short form" : "",
           l.fits ? "" : ", a word wider than the box", sz.y * KeysAsk::ButtonY(n), sz.y);
    for (const std::string &r : rows)
        printf("keys: row \"%s\" (%d px)\n", r.c_str(), measure(r));
#ifdef UA_TEST_HOOKS
    Newcomer::RequestShotFor("keys_question"); // test builds: UA_TIPS_SHOT=1 takes its picture
#endif
}

// the answer: MODERN = the Input page's WASD switch (no key of the player's own is in the way: KeysAsk::Due), made
// live as Input OK does and saved; it is recorded only when that save worked (KeysAsk::RecordAnswer): a profile
// that could not be saved still has the 1998 keys on disk and is asked again. 1998 = nothing changes, recorded.
static void yw_KeysAskAnswer(UserData *u, bool modern)
{
    bool saved = true;
    if ( modern )
    {
        std::vector<KeyLayout::Binding> binds = yw_PageBinds(u);
        const KeyLayout::Plan plan = KeyLayout::PlanSwitch(binds, KeyLayout::LAYOUT_WASD);
        KeyLayout::ApplyPlan(binds, plan, {});
        yw_SetPageBinds(u, binds);
        u->sub_46D2B4();
        u->InputConfCopyToBackup();
        s_keysShown = -1;
        u->RefreshKeyLayoutButton();
        saved = u->p_YW->SaveSettings(u, fmt::sprintf("%s/user.txt", u->UserName), World::SDF_ALL);
        printf("keys: modern (WASD) layout applied (%d keys changed)%s\n", (int)plan.changes.size(),
               saved ? ", profile saved" : ", the profile could NOT be saved: the 1998 keys are still on disk");
    }
    else
        printf("keys: 1998 keys kept\n");
    if ( !KeysAsk::RecordAnswer(modern, saved) )
    {
        printf("keys: answer not recorded for profile %s: the question comes again at the next start\n", u->UserName.c_str());
        return;
    }
    const std::string file = yw_KeysAnswerFile(u->UserName);
    const bool ok = uaReplaceFile(file, KeysAnswer::Serialize(modern ? KeysAnswer::MODERN : KeysAnswer::KEPT_1998));
    printf("keys: question answered for profile %s: %s%s\n", u->UserName.c_str(), modern ? "modern (WASD)" : "1998",
           ok ? "" : " (the answer could not be written: asked again next start unless the keys changed)");
}

void UserData::InputConfCopyToBackup()
{
    for(TInputConf &konf : InputConfig)
    {
        konf.PKeyCodeBkp = konf.PKeyCode;
        konf.NKeyCodeBkp = konf.NKeyCode;
    }
}

int NC_STACK_ypaworld::InputConfigLoadDefault()
{
    std::string file = fmt::sprintf("data:settings/%s/input.def", Locale::Text::GetLocaleName());

    ScriptParser::HandlersList hndls
    {
        new World::Parsers::InputParser(this)
    };

    return ScriptParser::ParseFile(file, hndls, 0);
}

void UserData::sub_46C5F0()
{
    const std::vector<GFX::GfxMode> &modes = GFX::GFXEngine::Instance.GetAvailableModes();
    const int sel = video_listvw.selectedEntry;
    if ( sel < 0 || sel >= (int)modes.size() )
        return; // out of range (never trust a row index across list changes)
    if ( sel != _gfxModeIndex )
    {
        _gfxModeIndex = sel;

        _gfxMode = modes[sel];
        video_button->SetText(1156, yw_ShellResCaption(_gfxMode));
    }
}

//Options Cancel
void UserData::sub_46A3C0()
{
    OptionsRowsCancel();   // the live rows back to their values from when Options opened (before the page closes)
    yw_GfxAdvShow(this, false);
    GfxMenuLoad();

    _settingsChangeOptions = 0;
    _resRowPicked = false;
    EnvMode = ENVMODE_TITLE;

    int gfxId = GFX::GFXEngine::Instance.GetGfxModeIndex(p_YW->_gfxMode);
    
    if (gfxId < 0)
        gfxId = 0;

    video_listvw.selectedEntry = gfxId;
    _gfxModeIndex = gfxId;
    _gfxMode = p_YW->_gfxMode;

    video_button->SetText(1156, yw_ShellResCaption(_gfxMode));

    video_button->SetText(1172, win3d_name);

    conf3DGuid = win3d_guid;
    conf3DName = win3d_name;

    NC_STACK_button::button_66arg v10;
    v10.butID = 1151;
    v10.field_4 = ((soundFlags & World::SF_INVERTLR) == 0) + 1;
    video_button->SetState(&v10);

    v10.field_4 = ((soundFlags & World::SF_CDSOUND) == 0) + 1;
    v10.butID = 1164;
    video_button->SetState(&v10);

    v10.butID = 1157;
    v10.field_4 = ((GFXFlags & World::GFX_FLAG_FARVIEW) == 0) + 1;
    video_button->SetState(&v10);

    v10.field_4 = ((GFXFlags & World::GFX_FLAG_SKYRENDER) == 0) + 1;
    v10.butID = 1160;
    video_button->SetState(&v10);

    v10.butID = 1150;
    v10.field_4 = ((GFXFlags & World::GFX_FLAG_16BITTEXTURE) == 0) + 1;
    video_button->SetState(&v10);

    v10.butID = 1166;
    v10.field_4 = (!IsWindowedFlag()) + 1;
    video_button->SetState(&v10);

    v10.butID = 1173;
    // under the look rules the tick box shows what plays (the look, or the own choice)
    v10.field_4 = (!GfxSettings::VideosHd((p_YW->_preferences & World::PREF_MOVIEHD) != 0)) + 1;
    video_button->SetState(&v10);

    v10.butID = 1174;
    v10.field_4 = ((p_YW->_preferences & World::PREF_MOVIEFILL) == 0) + 1;
    video_button->SetState(&v10);

    v10.butID = 1175;
    v10.field_4 = ((p_YW->_preferences & World::PREF_WALLSIG) == 0) + 1;
    video_button->SetState(&v10);

    v10.butID = 1165;
    v10.field_4 = ((GFXFlags & World::GFX_FLAG_SOFTMOUSE) == 0) + 1;
    video_button->SetState(&v10);

    v10.field_4 = (enemyIndicator == 0) + 1;
    v10.butID = 1163;
    video_button->SetState(&v10);

    NC_STACK_button::Slider *tmp = video_button->GetSliderData(1159);
    tmp->value = fxnumber;
    video_button->Refresh(1159);

    tmp = video_button->GetSliderData(1152);
    tmp->value = soundVolume;
    video_button->Refresh(1152);

#ifdef UA_VR_ENABLED
    // Cancel: back to the tunnel-vision value from before the page was opened.
    if ( s_vrVignetteOnEntry >= 0 )
        VR::SetComfortVignettePercent(s_vrVignetteOnEntry);
    if ( s_vrCockpitOnEntry >= 0 )
        VR::SetCockpitShellsOn(s_vrCockpitOnEntry != 0);
    if ( s_vrGripsOnEntry >= 0 )
    {
        VR::SetGroundGripMode(s_vrGripsOnEntry);
        VR::SetCrosshairColour(s_vrXhairOnEntry);
        VR::SetMapBoardOn(s_vrBoardOnEntry != 0);
        VR::SetStationSnapTurn(s_vrTurnOnEntry != 0);
        VR::SetCockpitFrame(s_vrFrameOnEntry);
        VR::SetDisplayRateSetting(s_vrHzOnEntry);
        VR::SetFpsCounterOn(s_vrFpsOnEntry > 0);
        s_vrResRestorePending = false; // Cancel drops a pending resolution reset
        if ( s_vrSnapDegOnEntry > 0 )
            VR::SetStationSnapDeg(s_vrSnapDegOnEntry);
        if ( s_vrCardOnEntry >= 0 )
            VR::SetControlsCardAuto(s_vrCardOnEntry != 0);
        if ( s_vrModeOnEntry >= 0 )
        {
            VR::SetCommandDeck(s_vrModeOnEntry != 0);
            for (int i = 0; i < VR::MODE_EXTRA_COUNT; i++)
                VR::SetModeExtraRaw(i, s_vrExtraOnEntry[i]);
        }
        if ( s_vrPanelsOnEntry >= 0 )
            VR::SetPanelsFree(s_vrPanelsOnEntry != 0); //
    }
    if ( VR::Active() )
    {
        video_button->SetText(1178, VR::CockpitShellsOn() ? "COCKPIT: ON" : "COCKPIT: OFF (PANEL)");
        VRRefreshControlRows(video_button);
    }
    if ( NC_STACK_button::Slider *vrSl = video_button->GetSliderData(1177) )
    {
        vrSl->value = VR::ComfortVignettePercent();
        video_button->Refresh(1177);
    }
#endif

    tmp = video_button->GetSliderData(1154);
    tmp->value = musicVolume;
    video_button->Refresh(1154);

    video_button->HideScreen();

    if ( video_listvw.IsOpen() )
        p_YW->GuiWinClose( &video_listvw );

    if ( d3d_listvw.IsOpen() )
        p_YW->GuiWinClose( &d3d_listvw );

    titel_button->ShowScreen();

    v10.field_4 = 2;
    v10.butID = 1156;
    video_button->SetState(&v10);

    v10.butID = 1172;
    video_button->SetState(&v10);
}

void  UserData::UpdateSelected3DDevFromList()
{
    std::string name;
    std::string guid;

    const std::vector<GFX::TGFXDeviceInfo> &devices = GFX::Engine.GetDevices();
    
    if ((size_t)d3d_listvw.selectedEntry < devices.size())
    {
        const GFX::TGFXDeviceInfo &dev = devices.at(d3d_listvw.selectedEntry);
        if ( !StriCmp(dev.name, "software") )
            name = Locale::Text::Advanced(Locale::ADV_SOFTWARE);
        else
            name = dev.name;

        guid = dev.guid;
    }

    conf3DName = name;
    conf3DGuid = guid;

    video_button->SetText(1172, name);
}

void UserData::sub_46C914()
{
    if ( diskListActiveElement )
    {
        ProfileList::iterator it = profiles.begin();

        for (int i = 0; i < diskListActiveElement - 1; i++) // check usr->field_1612 - 1
            it++;

        EnvMode = ENVMODE_SINGLEPLAY;
printf("%s, %d\n",__FILE__, __LINE__);
        p_YW->LoadSettings(fmt::sprintf("%s/user.txt", it->name),
                           it->name,
                           World::SDF_ALL,
                           true);
printf("%s, %d\n",__FILE__, __LINE__);
        UserName = it->name;
        userNameDir = it->name;
        KeepStartDefault = false; // the player chose a profile: it may become the default again


        diskScreenMode = 0;
        sgmSaveExist = 0;

        disk_button->HideScreen();

        p_YW->GuiWinClose( &disk_listvw );

        sub_bar_button->ShowScreen();
    }
}

void sub_46D0F8(const std::string &path)
{
    FSMgr::DirIter dir = uaOpenDir(path);
    if ( dir )
    {
        FSMgr::iNode *v5;

        while ( dir.getNext(&v5) )
        {
            if ( v5->getType() == FSMgr::iNode::NTYPE_FILE || (v5->getName().compare(".") && v5->getName().compare("..")) )
                uaDeleteFile(fmt::sprintf("%s/%s", path, v5->getName()));
        }
    }
}

void UserData::sub_46C748()
{
    if ( diskListActiveElement )
    {
        if ( StriCmp(userNameDir, UserName) )
        {

            ProfileList::iterator it = profiles.begin();

            for (int i = 0; i < diskListActiveElement - 1; i++) // check usr->field_1612 - 1
                it++;

            ProfileList::iterator nextIt = std::next(it);

            bool HasElements;

            if ( nextIt != profiles.end() )
                HasElements = true;
            else
            {
                nextIt = std::prev(it);
                HasElements = false;
            }

            std::string a1 = fmt::sprintf("save:%s", it->name);

            if ( !Meet::Bookmarks::Erase(it->name) )
            {
                SaveSafety::NoteFailure(a1, SDL_GetTicks());
                return;
            }
            sub_46D0F8(a1);

            if ( !uaDeleteDir(a1) )
            {
                // the folder is still there (a file the game could not remove): the profile stays in the list,
                // and the save notice says the save folder cannot be written
                ypa_log_out("profile %s: its folder could not be removed; kept in the list\n", it->name.c_str());
                SaveSafety::NoteFailure(a1, SDL_GetTicks());
                return;
            }
            printf("profile %s deleted (folder removed)\n", it->name.c_str());

            profiles.erase(it);

            disk_listvw.numEntries--;
            if ( profiles.empty() )
            {
                diskListActiveElement = 0;
                userNameDir = "NEWUSER";
            }
            else
            {
                if ( !HasElements )
                    diskListActiveElement--;

                userNameDir = nextIt->name;
            }

            userNameDirCursor = userNameDir.size();

            if ( diskListActiveElement )
                disk_listvw.PosOnSelected(diskListActiveElement - 1);

            diskScreenMode = 0;

            disk_button->HideScreen();

            p_YW->GuiWinClose( &disk_listvw );

            if ( diskEnterFromMapSelect )
            {
                EnvMode = ENVMODE_SINGLEPLAY;
                sub_bar_button->ShowScreen();
            }
            else
            {
                EnvMode = ENVMODE_TITLE;
                titel_button->ShowScreen();
            }
        }
    }
}

void UserData::sub_46B0E0()
{
    Engine::StringList::iterator lang = std::next(lang_dlls.begin(), local_listvw.selectedEntry);

    prev_lang = &(*lang);

    if ( prev_lang != default_lang_dll )
    {
        if ( prev_lang )
        {
            default_lang_dll = prev_lang;
            p_YW->ReloadLanguage();
        }
    }

    EnvMode = ENVMODE_TITLE;

    prev_lang = default_lang_dll;

    locale_button->HideScreen();

    p_YW->GuiWinClose( &local_listvw );

    titel_button->ShowScreen();
}

void UserData::ExitFromLanguageMenu()
{
    EnvMode = ENVMODE_TITLE;

    prev_lang = default_lang_dll;

    locale_button->HideScreen();

    p_YW->GuiWinClose( &local_listvw );

    titel_button->ShowScreen();
}


int NC_STACK_ypaworld::sub_449678(TInputState *struc, int kkode)
{
    return struc->KbdLastHit == kkode && ( (struc->ClickInf.flag & TClickBoxInf::FLAG_RM_HOLD) || _easyCheatKeys );
}

void UserData::ShowAbout()
{
    titel_button->HideScreen();

    about_button->ShowScreen();

    EnvMode = ENVMODE_ABOUT;
}


int ypaworld_func158__sub0__sub6(char a1)
{
    if (a1 == '/' || a1 == '\\' || a1 == ':' || a1 == '*' || a1 == '?' || a1 == '"' || a1 == '<' || a1 == '>' || a1 == '|')
        return 0;

    return 1;
}




// Why the last join failed, in two lines for the address screen (src/net_join.h). False when nothing was refused.
static bool yw_NetRefusalLines(NC_STACK_windp *dp, std::string *l1, std::string *l2)
{
    using namespace Locale;
    const std::string detail = dp->LastRefusalDetail();
    switch ( dp->LastRefusal() )
    {
    case NetJoin::REFUSE_STARTED: *l1 = Text::Advanced(ADV_NET_REFUSED_STARTED); *l2 = " "; return true;
    case NetJoin::REFUSE_FULL: *l1 = Text::Advanced(ADV_NET_REFUSED_FULL); *l2 = " "; return true;
    case NetJoin::REFUSE_VERSION:
    {
        const std::string older = Text::Advanced(ADV_NET_OLDER_VERSION);
        *l1 = Text::Advanced(ADV_NET_REFUSED_VERSION);
        *l2 = NetJoin::FillTwo(Text::Advanced(ADV_NET_VERSION_PAIR), NetJoin::ShownVersion(detail, dp->JoinIdent(), older),
                               NetJoin::ShownVersion(dp->JoinIdent(), detail, older));
        return true;
    }
    case NetJoin::REFUSE_DATA:
        if ( detail == "mission" )   // a shared station's mission is missing here (src/net_shared.h)
        {
            *l1 = Text::Advanced(ADV_SHARED_LEVEL_MISSING);
            *l2 = Text::Advanced(ADV_SHARED_LEVEL_HINT);
            return true;
        }
        *l1 = Text::Advanced(ADV_NET_REFUSED_DATA); *l2 = Text::Advanced(ADV_NET_DATA_HINT); return true;
    case NetJoin::REFUSE_NAME: *l1 = Text::Advanced(ADV_NET_REFUSED_NAME); *l2 = " "; return true;
    case NetJoin::REFUSE_SECRET: *l1 = Text::Advanced(ADV_NET_REFUSED_SECRET); *l2 = Text::Advanced(ADV_NET_SECRET_HINT); return true;
    case NetJoin::REFUSE_DENIED: *l1 = Text::Advanced(ADV_NET_REFUSED_DENIED); *l2 = Text::Advanced(ADV_NET_DENIED_HINT); return true;
    case NetJoin::REFUSE_NO_ANSWER: *l1 = Text::Advanced(ADV_NET_NO_ANSWER); *l2 = Text::Advanced(ADV_NET_NO_ANSWER_HINT); return true;
    case NetJoin::REFUSE_SEND_FAILED:
        *l1 = NetJoin::FillTwo(Text::Advanced(ADV_NET_SEND_FAILED), detail.empty() ? "?" : detail, "");
        *l2 = Text::Advanced(ADV_NET_SEND_FAILED_HINT);
        return true;
    default:
        return false;
    }
}

// the same two lines for other pages (the CO-OP CAMPAIGN page, src/coop_page.h)
bool yw_NetRefusalText(NC_STACK_windp *dp, std::string *l1, std::string *l2)
{
    return yw_NetRefusalLines(dp, l1, l2);
}

void UserData::ConnectToServer(std::string connStr){
    if ( Meet::GroupedCode(connStr) )
    {
        p_YW->_netDriver->SetRefusal(NetJoin::REFUSE_SECRET, {});
        return;
    }
    fmt::printf("Connecting to: %s\n", JoinTarget::LogText(connStr));   // (a text that reads as an invite code is not printed)
    if ( p_YW->_netDriver->Connect(connStr) )
        ConnectedToServer();
    else
    {
        std::string l1, l2;
        if ( yw_NetRefusalLines(p_YW->_netDriver, &l1, &l2) )
            fmt::printf("Can't connect: %s | %s\n", l1, l2);
        else
            printf("Can't connect: Time OUT\n");
    }
}


void UserData::ConnectedToServer()
{
    if (p_YW->_netDriver->HasLobby())
    {
        netSelMode = NETSCREEN_SESSION_SELECT;
        netSel = -1;
        network_listvw.firstShownEntries = 0;

        p_YW->GuiWinOpen( &network_listvw );
    }
    else
    {
        JoinLobbyLessGame();
    }
}


// Dev aid (multiplayer): env-driven multiplayer automation so a machine can
// host or join a LAN game with nobody driving the menus.
//   UA_MP_HOST=<n>      auto-host: 1 = first network map, else level id <n>
//   UA_MP_JOIN=<ip>     auto-connect to <ip>:61234, retrying until the host
//                       appears (each attempt blocks ~5 s in windp::Connect)
//   UA_MP_NAME=<name>   player callsign (defaults HOST / GUEST)
//   UA_MP_AUTOSTART=1   host only: start the game once a 2nd player joined
// Called once per menu frame from ProcessMenuFrame(); inert without env vars.
// It reuses the exact UI code paths (AfterMapChoose / ConnectToServer), so
// engine state matches a hand-driven session.
void UserData::MpAutoDrive()
{
    enum MpState { MP_INIT, MP_SETTLE, MP_TRY_JOIN, MP_LOBBY_HOST, MP_DONE };
    static MpState state = MP_INIT;
    static int frames = 0;          // generic per-state frame countdown
    static int attempts = 0;
    static bool hostMode = false;
    static bool autoStart = false;
    static bool graceArmed = false;
    static std::string joinIp;
    static std::string callsign;
    static int hostLevel = 0;
    static int sharedLevel = 0;     // UA_MP_SHARED (test builds): host a shared station on this campaign level

#ifdef UA_TEST_HOOKS
    // UA_TEST_SHARED_LOAD_DELAY (yw_net.cpp): the accepted start loads now
    {
        extern int g_netTestLoadDelay, g_netTestLoadLevel;
        if ( g_netTestLoadDelay > 0 && --g_netTestLoadDelay == 0 && envAction.action == EnvAction::ACTION_NONE )
        {
            fmt::printf("[NET-TEST] the start loads now\n");
            envAction.action = EnvAction::ACTION_NETPLAY;
            envAction.params[0] = g_netTestLoadLevel;
            envAction.params[1] = g_netTestLoadLevel;
        }
    }
    // UA_TEST_MP_LEAVE_LOBBY=<frames> on a guest: it leaves the lobby that many menu frames after joining, and quits
    {
        static int leaveIn = -2;
        if ( leaveIn == -2 )
        {
            const char *lv = getenv("UA_TEST_MP_LEAVE_LOBBY");
            leaveIn = lv ? std::max(1, atoi(lv)) : -1;
        }
        if ( leaveIn > 0 && !hostMode && netSelMode == NETSCREEN_INSESSION && !p_YW->_isNetGameStarted && --leaveIn == 0 )
        {
            fmt::printf("[NET-TEST] leaving the lobby\n");
            yw_netcleanup();
            envAction.action = EnvAction::ACTION_QUIT;
            return;
        }
    }
    // UA_TEST_NET_CRC_DELAY (windp.cpp): the held-back data checksum
    {
        extern int g_netTestCrcDelay;
        if ( g_netTestCrcDelay > 0 && --g_netTestCrcDelay == 0 && netLevelID > 0 && netSelMode == NETSCREEN_INSESSION )
        {
            fmt::printf("[NET-TEST] data checksum sent now\n");
            p_YW->SendCRC(netLevelID);
        }
    }
    // UA_MP_THEN_VERSUS=<map>: after the first network mission, the same two games meet again for a versus game on
    // <map> in the same process (the host hosts it, the guest joins), then quit as usual
    static bool thenDone = false;
    const char *thenVersus = getenv("UA_MP_THEN_VERSUS");
    if ( thenVersus && !thenDone && state == MP_DONE && p_YW->_gameWasNetGame && !p_YW->_isNetGame &&
         envAction.action == EnvAction::ACTION_NONE )
    {
        thenDone = true;
        yw_NetTestNewMission();
        sharedLevel = 0;
        autoStart = hostMode;
        graceArmed = false;
        attempts = 0;
        if ( hostMode )
        {
            hostLevel = atoi(thenVersus);
            frames = 300;
            state = MP_SETTLE;
        }
        else
        {
            frames = 900;
            state = MP_TRY_JOIN;
        }
        fmt::printf("[MP-AUTO] next: a versus game on map %s in this process\n", thenVersus);
        return;
    }
    // UA_MP_QUIT_AFTER: the test mission was left; quit through the normal Exit once back in the menus
    {
        static int quitFrames = -1;
        if ( yw_NetTestQuitWanted() && (!thenVersus || thenDone) && envAction.action == EnvAction::ACTION_NONE &&
             !p_YW->_isNetGameStarted )
        {
            if ( quitFrames < 0 )
                quitFrames = 120;
            else if ( quitFrames > 0 && --quitFrames == 0 )
            {
                fmt::printf("[MP-AUTO] test mission over: quit\n");
                envAction.action = EnvAction::ACTION_QUIT;
            }
        }
    }
#endif

#ifdef UA_TEST_HOOKS
    // UA_MP_RETRY=1: a refused joiner tries once more (a fresh connection must work after a refusal)
    {
        static int retried = 0;
        const char *rt = getenv("UA_MP_RETRY");
        if ( state == MP_DONE && !hostMode && rt && atoi(rt) && retried == 0 &&
             p_YW->_netDriver->LastRefusal() != NetJoin::REFUSE_NONE &&
             p_YW->_netDriver->LastRefusal() != NetJoin::REFUSE_NO_ANSWER && netSelMode == NETSCREEN_ENTER_IP )
        {
            retried = 1;
            attempts = 1;
            frames = 300;
            state = MP_TRY_JOIN;
            fmt::printf("[MP-AUTO] retrying once after the refusal\n");
            return;
        }
    }
#endif

    if (state == MP_DONE)
        return;

    if (state == MP_INIT)
    {
#ifdef UA_TEST_HOOKS
        // UA_MP_START_AFTER=<frames>: the auto host or join waits that many menu frames first (another script runs
        // before it, e.g. a co-op join attempt on the co-op page)
        {
            static int waited = 0;
            const char *sa = getenv("UA_MP_START_AFTER");
            if ( sa && waited < atoi(sa) )
            {
                waited++;
                return;
            }
        }
#endif
        const char *h = getenv("UA_MP_HOST");
        const char *j = getenv("UA_MP_JOIN");
        const char *n = getenv("UA_MP_NAME");
        const char *a = getenv("UA_MP_AUTOSTART");
#ifdef UA_TEST_HOOKS
        // Test aid UA_MP_SHARED=<campaign level id>: host a SHARED STATION session on that single-player mission
        // (src/net_shared.h; the guest joins with UA_MP_JOIN as usual). No lobby page for it yet.
        if ( const char *sh = getenv("UA_MP_SHARED") )
        {
            sharedLevel = atoi(sh);
            if ( sharedLevel > 0 && sharedLevel < 256 && !(h && *h) )
                h = sh;
        }
#endif

        if (h && *h)
        {
            hostMode = true;
            hostLevel = atoi(h);
        }
        else if (j && *j)
        {
            hostMode = false;
            joinIp = j;
        }
        else
        {
            state = MP_DONE;
            return;
        }

        callsign = (n && *n) ? n : (hostMode ? "HOST" : "GUEST");
        autoStart = a && atoi(a) != 0;

        frames = 90;                // same settle delay as UA_AUTOSTART_LEVEL
        state = MP_SETTLE;
        return;
    }

    if (frames > 0)
    {
        frames--;
        return;
    }

    if (state == MP_SETTLE)
    {
        if (!hostMode)
        {
            state = MP_TRY_JOIN;
            return;
        }

        if ( sharedLevel > 0 && sharedLevel < 256 )
        {
            const TMapRegionInfo &mi = p_YW->_globalMapRegions.MapRegions[sharedLevel];
            if ( mi.MapDirectory.empty() || mi.Status == TMapRegionInfo::STATUS_NETWORK )
            {
                fmt::printf("[MP-AUTO] level %d is not a single-player mission here: no shared station\n", sharedLevel);
                state = MP_DONE;
                return;
            }
            GameShellUiOpenNetwork();
            p_YW->_netDriver->SetMode(true);
            netPlayerName = callsign;
            p_YW->_netDriver->SetWantedName(netPlayerName);
            update_time_norm = 200;
            flush_time_norm = 200;
            isHost = true;
            yw_NetSharedSetSession(p_YW, true, sharedLevel);
            netLevelID = sharedLevel;
            netLevelName = p_YW->GetLevelName(sharedLevel);
            netSel = 0;
            netSelMode = NETSCREEN_CHOOSE_MAP;
            AfterMapChoose();
            fmt::printf("[MP-AUTO] hosting a SHARED STATION on '%s' (campaign level %d) as %s\n", netLevelName.c_str(), netLevelID,
                        netPlayerName.c_str());
            state = autoStart ? MP_LOBBY_HOST : MP_DONE;
            return;
        }

        ypaworld_func156__sub1(this);   // fill mapDescriptions (network maps)
        if (mapDescriptions.empty())
        {
            fmt::printf("[MP-AUTO] no network maps in this data set, aborting\n");
            state = MP_DONE;
            return;
        }

        int lvl = -1;
        if (hostLevel > 1)
        {
            for (const TMapDescription &d : mapDescriptions)
            {
                if (d.id == hostLevel)
                {
                    lvl = d.id;
                    break;
                }
            }
            if (lvl < 0)
                fmt::printf("[MP-AUTO] level %d is not a network map, using the first one\n", hostLevel);
        }
        if (lvl < 0)
            lvl = mapDescriptions.front().id;

        GameShellUiOpenNetwork();

#ifdef UA_TEST_HOOKS
        if ( getenv("UA_TEST_VERSUS_CODE") )
        {
            netSel = 0;
            yw_NetOKProvider();
            if ( !CoopPage::Versus::Active() ) { state = MP_DONE; return; }
        }
        else
#endif
            p_YW->_netDriver->SetMode(true);
        netPlayerName = callsign;
        p_YW->_netDriver->SetWantedName(netPlayerName);
        update_time_norm = 200;
        flush_time_norm = 200;

        isHost = true;
        netLevelID = lvl;
        netLevelName = p_YW->GetLevelName(lvl);
        netSel = 0;
        netSelMode = NETSCREEN_CHOOSE_MAP;

        AfterMapChoose();               // -> Host() on UDP 61234, lobby screen

        fmt::printf("[MP-AUTO] hosting '%s' (level %d) as %s on UDP port 61234\n",
                    netLevelName.c_str(), netLevelID, netPlayerName.c_str());

        if (autoStart)
        {
            state = MP_LOBBY_HOST;
        }
        else
        {
            fmt::printf("[MP-AUTO] waiting in lobby - press START when everyone is in\n");
            state = MP_DONE;
        }
        return;
    }

    if (state == MP_TRY_JOIN)
    {
        attempts++;
        fmt::printf("[MP-AUTO] connecting to %s as %s (attempt %d)\n",
                    Meet::GroupedCode(joinIp) ? std::string("[code]") : JoinTarget::LogText(joinIp), callsign.c_str(), attempts);   // (a text that reads as a code is not printed)

        if (attempts == 1)
        {
            GameShellUiOpenNetwork();
        }
        else
        {
            // A timed-out connect leaves the ZNDClient in STATUS_CONNECTING and
            // ZNDClient::Start() refuses to run again - rebuild it from scratch.
            SDL_Delay(100);             // let its worker threads leave the loop
            p_YW->_netDriver->Reset(NULL);
        }

#ifdef UA_TEST_HOOKS
        if ( getenv("UA_TEST_VERSUS_CODE") )
        {
            netSel = 1;
            yw_NetOKProvider();
            if ( !CoopPage::Versus::Active() ) { state = MP_DONE; return; }
        }
        else
#endif
            p_YW->_netDriver->SetMode(false);
        netPlayerName = callsign;
        p_YW->_netDriver->SetWantedName(netPlayerName);
        update_time_norm = 200;
        flush_time_norm = 200;
        netSelMode = NETSCREEN_ENTER_IP;

#ifdef UA_TEST_HOOKS
        if ( const char *code = getenv("UA_TEST_VERSUS_CODE") )
        {
            netName = code;
            netNameCurPos = netName.size();
            CoopPage::Versus::Join(p_YW, netName);
            state = MP_DONE;
            return;
        }
#endif
        ConnectToServer(joinIp);        // on success -> JoinLobbyLessGame()

        if (netSelMode == NETSCREEN_INSESSION)
        {
            fmt::printf("[MP-AUTO] joined session '%s' (level %d '%s') - waiting for host to start\n",
                        p_YW->_netDriver->GetCurrentSessionName().c_str(),
                        netLevelID, netLevelName.c_str());
            state = MP_DONE;
        }
        else if ( p_YW->_netDriver->LastRefusal() != NetJoin::REFUSE_NONE &&
                  p_YW->_netDriver->LastRefusal() != NetJoin::REFUSE_NO_ANSWER )
        {
            // the host answered "no": waiting does not help (the address screen shows why)
            std::string l1, l2;
            yw_NetRefusalLines(p_YW->_netDriver, &l1, &l2);
            fmt::printf("[MP-AUTO] refused (reason %d): %s | %s\n", (int)p_YW->_netDriver->LastRefusal(), l1, l2);
            state = MP_DONE;
        }
        else if (attempts >= 60)
        {
            fmt::printf("[MP-AUTO] no host at %s after %d attempts, giving up (menu stays usable)\n",
                        JoinTarget::LogText(joinIp), attempts);
            state = MP_DONE;
        }
        else
        {
            frames = 300;               // retry in ~5 s
        }
        return;
    }

    if (state == MP_LOBBY_HOST)
    {
        if (p_YW->_netDriver->GetPlayerCount() >= 2)
        {
            if (!graceArmed)
            {
                graceArmed = true;
                frames = 240;           // let welcome/fraction exchange settle
                fmt::printf("[MP-AUTO] player 2 is in - auto-starting in ~4 s\n");
                return;
            }
            fmt::printf("[MP-AUTO] auto-starting network game (level %d)\n", netLevelID);
            sub_46DC1C();               // broadcast UAMSG_LOAD + ACTION_NETPLAY
            if ( envAction.action == EnvAction::ACTION_NETPLAY )
                state = MP_DONE;
            else
                frames = 120;           // held (a player's data not confirmed yet): try again in ~2 s
        }
        else
        {
            graceArmed = false;
        }
        return;
    }
}


// The first-start look choice was answered: saved; when the interface already loaded is not the chosen look's
// art (1998 sheets / the Reforged pack), the game starts again at once (the player does not need to know: it is
// part of the first start). A sharper pack alone (the benchmark chose Ultra) waits for the next start.
static void yw_LookChosen(UserData *u, int look)
{
    Newcomer::NewPlayerLookChosen(u->p_YW); // a new player's profile gets the "New to Urban Assault?" card (recorded now)
    const bool saved = GfxSettings::ChooseLook(look);
    System::TMovie::SetHDEnabled(GfxSettings::VideosHd((u->p_YW->_preferences & World::PREF_MOVIEHD) != 0));
    if ( !saved )
    {
        // not written (the saving-failed notice is up): the look holds for this run, no restart (a new start would
        // ask again); the interface stays as loaded until a start that can save
        printf("shell: look choice not saved: no restart\n");
        return;
    }
    if ( HDTex::UiRestartPending(true) )
    {
        AppRestart::Request("first-start look choice: the interface follows the look");
        u->envAction.action = EnvAction::ACTION_QUIT;
    }
}

// What closing a confirm box does (src/confirm_box.h: the action for its mode and the button or key)
static void yw_ConfirmDo(UserData *u, int mode, ConfirmBox::Action act)
{
    // one mode per box (src/confirm_box.h): the answer belongs to the box that was shown
    const bool ok = act == ConfirmBox::ACT_RESTART_NOW || act == ConfirmBox::ACT_LOOK_REFORGED ||
                    act == ConfirmBox::ACT_RESFIT_USE || act == ConfirmBox::ACT_TUNING_TURN_OFF;
    switch ( act )
    {
    case ConfirmBox::ACT_RESTART_NOW:
        AppRestart::Request("options");
        u->envAction.action = EnvAction::ACTION_QUIT;
        break;
    case ConfirmBox::ACT_RESTART_LATER:
        printf("shell: restart later\n");
        break;
    case ConfirmBox::ACT_LOOK_REFORGED:
    case ConfirmBox::ACT_LOOK_1998:
        yw_LookChosen(u, ok ? GfxLook::LOOK_REFORGED : GfxLook::LOOK_1998);
        break;
    case ConfirmBox::ACT_NEWCOMER_START:
    case ConfirmBox::ACT_NEWCOMER_NO:
        // the newcomer card: START HERE opens the campaign map as Single-Player does, and Training Mission 1's
        // briefing a few frames later (Newcomer::ShellFrame); NO THANKS / Esc: not shown again (Help brings it back)
        Newcomer::TitleCardAnswered(u->p_YW, act == ConfirmBox::ACT_NEWCOMER_START);
        if ( act == ConfirmBox::ACT_NEWCOMER_START && u->EnvMode == ENVMODE_TITLE )
        {
            u->sub_bar_button->ShowScreen();
            u->titel_button->HideScreen();
            u->EnvMode = ENVMODE_SINGLEPLAY;
        }
        break;
    case ConfirmBox::ACT_KEYSASK_1998:
    case ConfirmBox::ACT_KEYSASK_MODERN:
        yw_KeysAskAnswer(u, act == ConfirmBox::ACT_KEYSASK_MODERN);
        break;
    case ConfirmBox::ACT_JOINLINK_JOIN:
        // a new press on JOIN: Join a friend opens with the link's invite and waits for Enter (never joins by itself)
        printf("[JOINLINK] JOIN: the Co-op page opens on Join a friend\n");
        if ( u->EnvMode == ENVMODE_TITLE && JoinLink::Pending() )
        {
            // the press that answered is used up here: it never reaches the page (one press, one action)
            u->Input->KbdLastHit = u->Input->KbdLastDown = Input::KC_NONE;
            u->Input->ClickInf.flag = 0;
            CoopPage::Open(u->p_YW);
        }
        break;
    case ConfirmBox::ACT_JOINLINK_BACK:
        JoinLink::Take();   // used up: the title stays, nothing joins
        printf("[JOINLINK] BACK: the link is dropped\n");
        break;
    case ConfirmBox::ACT_TUNING_TURN_OFF:
        // Enemy commanders with a tuning file: OK = rename it and use the switch; CANCEL / Esc = keep the file
        u->CommanderTurnOffFile();
        break;
    case ConfirmBox::ACT_TUNING_KEEP:
        printf("options: tuning file kept\n");
        break;
    case ConfirmBox::ACT_KEYS_LEFT:
    case ConfirmBox::ACT_KEYS_RIGHT:
    case ConfirmBox::ACT_KEYS_ESC:
        // the keys page's questions (KEYS_*): 0 = the left button / Enter, 1 = the right one, 2 = Esc
        u->KeysAnswer(mode, act == ConfirmBox::ACT_KEYS_LEFT ? 0 : (act == ConfirmBox::ACT_KEYS_RIGHT ? 1 : 2));
        break;
    case ConfirmBox::ACT_RESFIT_USE:
    case ConfirmBox::ACT_RESFIT_KEEP:
    {
        // the start-up resolution question: either answer is kept for the profile, never asked again. USE applies
        // exactly the size on the button (if the display changed meanwhile and no longer offers it: kept, said so).
        // The mode itself is tried at the next mission start; a size that fails there falls back (yw_game.cpp).
        const int idx = GFX::GFXEngine::Instance.GetGfxModeIndex(u->_resFitDesk);
        if ( ok && idx >= 0 )
        {
            const GFX::GfxMode m = GFX::GFXEngine::Instance.GetAvailableModes().at(idx);
            u->_gfxModeLastGood = Common::Point(u->p_YW->_gfxMode.w, u->p_YW->_gfxMode.h);
            yw_SetGameResolution(u, m);
            u->_resChosenThisSession = true;
            printf("shell: resolution prompt: use %d x %d\n", m.w, m.h);
        }
        else if ( ok )
            printf("shell: resolution prompt: %d x %d is no longer offered on this display; keeping %d x %d\n",
                   u->_resFitDesk.x, u->_resFitDesk.y, u->p_YW->_gfxMode.w, u->p_YW->_gfxMode.h);
        else
            printf("shell: resolution prompt: keep %d x %d\n", u->p_YW->_gfxMode.w, u->p_YW->_gfxMode.h);
        u->NoteResFitAnswered(u->_resFitProfile.empty() ? u->UserName : u->_resFitProfile);
        if ( !u->SaveSettings() )
            printf("shell: resolution answer: the profile could not be saved (the answer itself is kept)\n");
        break;
    }
    default:
        if ( ConfirmBox::InfoOnly(mode) )
            printf("shell: information box %d closed\n", mode);
        break;
    }
}

// OK / Enter (ok) or the right button (!ok) of the box in mode `mode`
static void yw_ConfirmLookRestart(UserData *u, int mode, bool ok)
{
    yw_ConfirmDo(u, mode, ConfirmBox::Answer(mode, ok));
}

// Esc on the box in mode `mode` (the restart offer = LATER, the look choice = REFORGED, the keys page = leave)
static void yw_ConfirmEsc(UserData *u, int mode)
{
    yw_ConfirmDo(u, mode, ConfirmBox::Escape(mode));
}

void UserData::GameShellUiHandleInput()
{
    int v3 = 0;

    // first, before any screen or box reads a key: the fresh-press rule for Enter, the mouse before the keys, and the
    // controller's D-pad / A / B on the Options pages that read them (src/options_pages.h)
    OptionsPreInput(Input);

    // the restart offer after OK in Options, and the first-start look choice once the title menu is up
    Newcomer::ShellFrame(p_YW); // START HERE: Training Mission 1's briefing once the campaign map is up
    if ( s_titleHiddenForBox && confirmMode != 7 && confirmMode != 8 && confirmMode != 9 && confirmMode != ConfirmBox::NEWCOMER &&
         confirmMode != ConfirmBox::KEYS_ASK && confirmMode != ConfirmBox::JOIN_LINK )
    {
        s_titleHiddenForBox = false;
        if ( EnvMode == ENVMODE_TITLE && titel_button )
            titel_button->ShowScreen();
    }
#ifdef UA_TEST_HOOKS
    {
        // test aid: UA_TEST_RESTART_AT=<frames> asks for RESTART NOW after that many title frames with no box or page
        // up (as the restart offer's RESTART NOW does); once: the variable is cleared for the new start
        static int raFrames = 0;
        raFrames = EnvMode == ENVMODE_TITLE && !confirmMode && !CoopPage::IsOpen() ? raFrames + 1 : 0;
        if ( const char *ra = getenv("UA_TEST_RESTART_AT") )
            if ( atoi(ra) > 0 && raFrames >= atoi(ra) && !confirmMode && !AppRestart::Requested() )
            {
                printf("[SEQ] test aid: RESTART NOW at title frame %d\n", raFrames);
#ifdef _WIN32
                _putenv("UA_TEST_RESTART_AT=");
#else
                unsetenv("UA_TEST_RESTART_AT");
#endif
                AppRestart::Request("test aid");
            }
    }
#endif
    {
        static int titleFrames = 0, bareFrames = 0;
        titleFrames = EnvMode == ENVMODE_TITLE ? titleFrames + 1 : 0;
        // a page over the title keeps title mode: the title's boxes wait until the bare title shows again
        const bool titlePage = CoopPage::IsOpen() || SkirmishPage::IsOpen() || CinemaPage::IsOpen();
        bareFrames = EnvMode == ENVMODE_TITLE && !titlePage ? bareFrames + 1 : 0;
        // the title's own boxes, one at a time and in order (src/title_boxes.h)
        TitleBoxes::State tb;
        tb.boxOpen = confirmMode != 0;
        tb.onTitle = EnvMode == ENVMODE_TITLE;
        tb.pageOpen = titlePage;
        tb.titleFrames = bareFrames;
        tb.restartDue = _restartPromptDue;
        tb.lookDue = GfxSettings::LookChoiceDue();
        tb.benchPending = GfxSettings::BenchPending();
        tb.benchStuck = GfxSettings::BenchStuck();
        tb.appRestart = AppRestart::Requested();
        tb.keysChecked = s_keysAskChecked;
        tb.resFitDue = _resFitPromptDue;
        tb.newcomerChecked = s_newcomerChecked;
        tb.feedbackOpen = ReportBox::IsOpen();
        if ( s_keysAskCandidate < 0 && titleFrames >= 30 && EnvMode == ENVMODE_TITLE && !confirmMode )
            s_keysAskCandidate = yw_KeysAskDue(this, true) ? 1 : 0; // once per title visit (logged): wait for it only if it can come
        tb.keysCandidate = s_keysAskCandidate != 0;
        static bool noteRead = false;
        if ( !noteRead && EnvMode == ENVMODE_TITLE )
        {
            noteRead = true;
            yw_JoinLinkReadNote();
        }
        tb.joinLinkPending = JoinLink::Pending();
        tb.joinLinkVisit = s_joinLinkVisit;
        switch ( TitleBoxes::Next(tb) )
        {
        case TitleBoxes::BOX_RESTART:
            _restartPromptDue = false;
            ShowRestartPrompt();
            break;
        case TitleBoxes::BOX_LOOK:
            ShowLookChoice();
            break;
        case TitleBoxes::BOX_KEYS:
            // a new player's keys question (src/keys_ask.h): after the look choice and the first-start benchmark,
            // before the resolution question and "New to Urban Assault?"; considered once per title visit
            s_keysAskChecked = true;
            if ( yw_KeysAskDue(this, false) )   // still due after the benchmark (said why above)
                yw_ShowKeysAsk(this);
            else
                yw_KeysAskDue(this, true);      // no longer due: says why
            break;
        case TitleBoxes::BOX_JOINLINK:
            yw_ShowJoinLinkBox(this);
            break;
        case TitleBoxes::BOX_RESFIT:
            ShowResFitPrompt();
            break;
        case TitleBoxes::BOX_NEWCOMER:
            // once per title visit (a new player's profile only; src/newcomer.h)
            s_newcomerChecked = true;
            if ( Newcomer::TitleCardDue(p_YW) )
                yw_ShowNewcomerCard(this);
            break;
        default:
            break;
        }
        if ( titleFrames == 0 )
        {
            s_newcomerChecked = false;
            s_joinLinkVisit = false;
            s_keysAskChecked = false;
            s_keysAskCandidate = -1;
        }
#ifdef UA_TEST_HOOKS
        // test aid (test builds only): UA_KEYS_EARLY_PLAY=<frames>: as a player who clicks into the campaign that many
        // title frames after the look choice, before the first-start benchmark: the campaign map and Training Mission 1
        // (as START HERE: UA_NEWCOMER_PLAY starts its briefing), and back to the title once the mission is over
        {
            static int stage = 0, frames = 0;
            static uint32_t lastTick = 0;
            const char *ep = getenv("UA_KEYS_EARLY_PLAY");
            const uint32_t now = SDL_GetTicks();
            if ( ep && ep[0] )
            {
                if ( stage == 0 && EnvMode == ENVMODE_TITLE && !confirmMode && !GfxSettings::LookChoiceDue() &&
                     GfxSettings::BenchPending() && ++frames >= atoi(ep) )
                {
                    printf("[SEQ] test aid: into the campaign before the benchmark (Training Mission 1)\n");
                    Newcomer::TitleCardAnswered(p_YW, true);
                    sub_bar_button->ShowScreen();
                    titel_button->HideScreen();
                    EnvMode = ENVMODE_SINGLEPLAY;
                    stage = 1;
                }
                else if ( stage == 1 && lastTick && now - lastTick > 3000 )
                    stage = 2;          // a mission ran in between (the shell was not called for a while)
                else if ( stage >= 2 && EnvMode == ENVMODE_SINGLEPLAY && ++stage > 62 )
                {
                    printf("[SEQ] test aid: back to the title after the mission\n");
                    sub_bar_button->HideScreen();
                    titel_button->ShowScreen();
                    EnvMode = ENVMODE_TITLE;
                    stage = -1;
                }
            }
            lastTick = now;
        }
        // test aid (test builds only): UA_KEYS_ASK_ANSWER=1998|modern|esc[:<frames>] answers the keys question after
        // that many frames (60) on screen
        {
            static int keysAskFrames = 0;
            keysAskFrames = confirmMode == ConfirmBox::KEYS_ASK ? keysAskFrames + 1 : 0;
            const char *ka = getenv("UA_KEYS_ASK_ANSWER");
            int wait = ka && strchr(ka, ':') ? atoi(strchr(ka, ':') + 1) : 60;
            if ( wait < 1 )
                wait = 1;   // never with no box on screen
            if ( ka && ka[0] && confirmMode == ConfirmBox::KEYS_ASK && keysAskFrames >= wait )
            {
                const bool esc = !strncmp(ka, "esc", 3), modern = !strncmp(ka, "modern", 6);
                printf("[SEQ] test aid: keys question answered %s\n", esc ? "esc" : (modern ? "modern" : "1998"));
                sub_46D960();
                if ( esc )
                    yw_ConfirmEsc(this, ConfirmBox::KEYS_ASK);
                else
                    yw_ConfirmLookRestart(this, ConfirmBox::KEYS_ASK, !modern);
                keysAskFrames = 0;
            }
        }
        // dev aid: UA_LOOK_ANSWER=1998|reforged[:<frames>] / UA_RESTART_ANSWER=now|later[:<frames>] answer the look choice /
        // the restart offer after that many frames (60) on screen. Inert unless set. (UA_JOINLINK_ANSWER=join|back: test
        // builds only, a join link is never answered without the player)
        const bool joinLinkAid = confirmMode == ConfirmBox::JOIN_LINK;
        static int askedFrames = 0;
        // UA_COMMANDER_ANSWER=use|keep[:<frames>] answers the tuning file box the same way; UA_INFO_ANSWER=ok[:<frames>]
        // presses OK on an information box (Edit tuning file, browser could not be opened).
        const bool info = confirmMode == ConfirmBox::TUNING_INFO || confirmMode == ConfirmBox::URL_FAILED;
        askedFrames = (confirmMode == 7 || confirmMode == 8 || confirmMode == 9 || confirmMode == 10 || confirmMode == ConfirmBox::NEWCOMER || joinLinkAid || info) ? askedFrames + 1 : 0;
        const char *ans = getenv(info ? "UA_INFO_ANSWER" : confirmMode == 8 ? "UA_LOOK_ANSWER" : (confirmMode == 9 ? "UA_RES_ANSWER"
                                 : (confirmMode == 10 ? "UA_COMMANDER_ANSWER"
                                 : (confirmMode == ConfirmBox::NEWCOMER ? "UA_NEWCOMER_ANSWER"
                                 : (joinLinkAid ? "UA_JOINLINK_ANSWER" : "UA_RESTART_ANSWER")))));
        // UA_KEYS_ANSWER=<answer>,<answer>...[:<frames>] answers the keys page's questions in turn, each after that
        // many frames (60) on screen: ok / keep / 1998 = the left button, cancel / replace / wasd = the right one, esc
        {
            static int keysFrames = 0;
            static size_t keysNext = 0;
            const char *ka = getenv("UA_KEYS_ANSWER");
            keysFrames = ConfirmBox::Keys(confirmMode) ? keysFrames + 1 : 0;
            if ( ka && ka[0] && keysFrames > 0 )
            {
                std::string all(ka);
                int wait = 60;
                const size_t colon = all.find(':');
                if ( colon != std::string::npos )
                {
                    wait = atoi(all.c_str() + colon + 1);
                    all.erase(colon);
                }
                std::vector<std::string> tok;
                for (size_t at = 0; at <= all.size(); )
                {
                    const size_t comma = all.find(',', at);
                    tok.push_back(all.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
                    if ( comma == std::string::npos )
                        break;
                    at = comma + 1;
                }
                if ( keysFrames >= wait && keysNext < tok.size() )
                {
                    const std::string &w = tok[keysNext++];
                    const int answer = (w == "esc") ? 2 : ((w == "cancel" || w == "replace" || w == "wasd") ? 1 : 0);
                    const int mode = confirmMode;
                    printf("[SEQ] dev aid: keys question %d answered %s\n", mode, w.c_str());
                    sub_46D960();
                    KeysAnswer(mode, answer);
                    keysFrames = 0;
                }
            }
        }
        if ( askedFrames > 0 && ans && ans[0] )
        {
            const char *c = strchr(ans, ':');
            if ( askedFrames >= (c ? atoi(c + 1) : 60) )
            {
                const bool ok = info ? true : confirmMode == 8 ? strncmp(ans, "1998", 4) != 0
                              : ((confirmMode == 9 || confirmMode == 10) ? strncmp(ans, "use", 3) == 0
                              : (confirmMode == ConfirmBox::NEWCOMER ? strncmp(ans, "start", 5) == 0
                              : (confirmMode == ConfirmBox::JOIN_LINK ? strncmp(ans, "join", 4) == 0 : strncmp(ans, "now", 3) == 0)));
                const int mode = confirmMode;
                printf("[SEQ] dev aid: confirm mode %d answered %s\n", mode, ok ? "ok" : "cancel");
                sub_46D960();
                yw_ConfirmLookRestart(this, mode, ok);
                askedFrames = 0;
            }
        }
#endif
    }

    // the keyboard layout changed (system settings): the key names follow (desktop)
    if ( NC_STACK_winp::TakeKeymapChanged() )
    {
        p_YW->LoadKeyNames();
        printf("key names: keyboard layout changed, names read again\n");
    }

    // the CONTROLLER BUTTONS page takes all input while it is open (src/pad_page.h)
    // (not while the report box is open over it: nothing it reads may be taken as a binding)
    if ( PadPage::IsOpen() && !ReportBox::IsOpen() )
    {
        if ( EnvMode == ENVMODE_INPUT )
            PadPage::Handle(p_YW, Input);
        else
            PadPage::Close(p_YW);
    }

#ifndef __ANDROID__
    // the STICK AND THROTTLE page likewise (src/stick_page.h)
    if ( StickPage::IsOpen() && !ReportBox::IsOpen() )
    {
        if ( EnvMode == ENVMODE_INPUT )
            StickPage::Handle(p_YW, Input);
        else
            StickPage::Close(p_YW);
    }
#endif

    // the CINEMA page (title screen) likewise (src/cinema_page.h)
    if ( CinemaPage::IsOpen() && !ReportBox::IsOpen() )
    {
        if ( EnvMode == ENVMODE_TITLE && !confirmMode )   // (an open box owns the input: the page waits)
            CinemaPage::Handle(p_YW, Input);
        else
            CinemaPage::Close(p_YW);
    }

    // and the SKIRMISH page (src/skirmish_page.h)
    if ( SkirmishPage::IsOpen() && !ReportBox::IsOpen() )
    {
        if ( EnvMode == ENVMODE_TITLE && !confirmMode )   // (an open box owns the input: the page waits)
            SkirmishPage::Handle(p_YW, Input);
        else
            SkirmishPage::Close(p_YW);
    }

    // and the CO-OP CAMPAIGN page (src/coop_page.h)
    if ( CoopPage::IsOpen() && !ReportBox::IsOpen() )
    {
        if ( EnvMode == ENVMODE_TITLE && !confirmMode )   // (an open box owns the input: the page waits)
            CoopPage::Handle(p_YW, Input);
        else
            CoopPage::Close(p_YW);
    }

    if ( Input->ClickInf.flag & TClickBoxInf::FLAG_BTN_DOWN )
        SFXEngine::SFXe.startSound(&samples1_info, 3);

    if ( netSelMode != NETSCREEN_MODE_SELECT )
        yw_HandleNetMsg(p_YW);
    CoopPage::Frame(p_YW);   // a co-op campaign session after the network messages (src/coop_page.h)

    if ( netSelMode == NETSCREEN_SESSION_SELECT )
    {
        if ( p_YW->_netDriver->GetProvType() == 4 )
        {
            if ( modemAskSession )
            {
                if ( Input->KbdLastHit == Input::KC_SPACE )
                {
                    GFX::Engine.windd_func320(NULL);
                    p_YW->_netDriver->EnumSessions(NULL);
                    GFX::Engine.windd_func321(NULL);
                }
            }
        }
        else if ( p_YW->_netDriver->GetProvType() != 3 || Input->KbdLastHit == Input::KC_SPACE )
        {
            p_YW->_netDriver->EnumSessions(NULL);
        }
    }

    NC_STACK_button::button_66arg v408;
    NC_STACK_button::button_66arg v410;

    v410.field_4 = 0;
    v410.butID = ReportBox::kFeedbackButton;
    sub_bar_button->Disable(&v410);
    v410.butID = 1015;
    sub_bar_button->Disable(&v410);
    v410.butID = 1011;
    sub_bar_button->Disable(&v410);
    v410.butID = 1019;
    sub_bar_button->Disable(&v410);
    v410.butID = 1014;
    sub_bar_button->Disable(&v410);
    v410.butID = 1013;
    sub_bar_button->Disable(&v410);
    v410.butID = 1020;
    sub_bar_button->Disable(&v410);

    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_INPUT_SETTINGS;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SAVE_LOAD;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_HELP;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CINEMA;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SKIRMISH;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_COOP;
    titel_button->Disable(&v410);
    v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CONTINUE;
    titel_button->Disable(&v410);

    NC_STACK_button::button_arg76 v393;
    v393.ypos = -1;
    v393.width = -1;
    //v394 = -1;
    v393.butID = 1014;
    v393.xpos = 0;
    sub_bar_button->setXYWidth(&v393);

    v393.butID = 1019;
    v393.xpos = p_YW->_screenSize.x - dword_5A50B6_h;
    sub_bar_button->setXYWidth(&v393);

    v393.butID = 1011;
    v393.xpos = buttonsSpace + dword_5A50B6_h;
    sub_bar_button->setXYWidth(&v393);

    sub_bar_button->SetText(1019,  Locale::Text::GlobMap(Locale::GLOBMAP_GOBACK));
    if ( CoopMap::Shown() )   // the shared co-op map's back button goes to the co-op lobby
        sub_bar_button->SetText(1019, Locale::Text::Advanced(Locale::ADV_MAP_BACK));

    if ( p_YW->_levelInfo.State != TLevelInfo::STATE_MENU )
    {
        if ( p_YW->_levelInfo.State != TLevelInfo::STATE_DEBRIEFING && !GameIsOver )
        {
            v410.butID = 1014;
            if ( !CoopPage::GuestBriefing() )   // a co-op guest's briefing: the host starts the mission (BACK stays)
                sub_bar_button->Enable(&v410);

            v393.butID = 1014;
            v393.xpos = p_YW->_screenSize.x - dword_5A50B6_h;
            sub_bar_button->setXYWidth(&v393);

            v393.butID = 1019;
            v393.xpos = 0;
            sub_bar_button->setXYWidth(&v393);

            sub_bar_button->SetText(1019, Locale::Text::Advanced(Locale::ADV_BACK));
        }

        if ( p_YW->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING )
        {
            v410.butID = 1011;
            sub_bar_button->Enable(&v410);

            v393.butID = 1011;
            v393.xpos = 0;
            sub_bar_button->setXYWidth(&v393);

            sub_bar_button->SetText(1019, Locale::Text::Advanced(Locale::ADV_CONTINUE));
            v410.butID = ReportBox::kFeedbackButton;
            if ( ReportBox::CanShow(p_YW) ) sub_bar_button->Enable(&v410);
            sub_bar_button->SetText(ReportBox::kFeedbackButton, ReportBox::MenuLabel(p_YW));
        }

        v410.butID = 1019;
        sub_bar_button->Enable(&v410);

        button_input_button->HideScreen();
        video_button->HideScreen();
        disk_button->HideScreen();
        locale_button->HideScreen();
        network_button->HideScreen();

        p_YW->GuiWinClose( &input_listview );
        p_YW->GuiWinClose( &video_listvw );
        p_YW->GuiWinClose( &disk_listvw );
        p_YW->GuiWinClose( &local_listvw );
        p_YW->GuiWinClose( &network_listvw );
    }
    else if ( EnvMode == ENVMODE_TITLE )
    {
        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_INPUT_SETTINGS;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS;
        titel_button->Enable(&v410);

        v410.butID = 1001;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE;
        if ( lang_dlls.size() > 1 )
            titel_button->Enable(&v410);
        else
            titel_button->Disable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_HELP;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CINEMA;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SKIRMISH;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_COOP;
        titel_button->Enable(&v410);

        v410.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CONTINUE;
        titel_button->Enable(&v410);
    }
    else if ( EnvMode == ENVMODE_SINGLEPLAY || EnvMode == ENVMODE_TUTORIAL )
    {
        if ( !sgmSaveExist )
        {
            if ( IsHasSGM(UserName, 0) )
                sgmSaveExist = 1;
            else
                sgmSaveExist = 2; // No, and We check it, so do not check it twice
        }

        // (the shared co-op map: no saved missions, no save page; GO BACK is the lobby)
        if ( sgmSaveExist == 1 && !CoopMap::Shown() )
        {
            v410.butID = 1015;
            sub_bar_button->Enable(&v410);
        }

        v410.butID = 1019;
        sub_bar_button->Enable(&v410);

        v410.butID = 1020;
        if ( !CoopMap::Shown() )
            sub_bar_button->Enable(&v410);
    }

    if ( confirmMode )
        v3 = 1;

    NC_STACK_button::ResCode r = confirm_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 1350 ) // OK
        {
            switch ( confirmMode )
            {
            case 1:
            {
                sgmSaveExist = 0;
                p_YW->_isNetGame = false;

                sub_bar_button->HideScreen();

                envAction.action = EnvAction::ACTION_LOAD;
                envAction.params[0] = 0;
            }
            break;

            case 2:
                sub_46DC1C();
                break;
            case 3:
                sb_0x46ca74();
                break;
            case 4:
                sub_46D960();
                break;
            case 5:
                sb_0x46aa8c();
                break;
            case 6:
                sb_0x46cdf8();
                break;
            default:
                break;
            }
            const int mode = confirmMode;
            sub_46D960();
            yw_ConfirmLookRestart(this, mode, true);
        }
        else if ( r.code == 1351 ) // Cancel
        {
            if ( confirmMode == 3 || confirmMode == 6 )
                diskScreenMode = 0;

            const int mode = confirmMode;
            sub_46D960();
            yw_ConfirmLookRestart(this, mode, false);
        }
    }

    if ( confirmMode == ConfirmBox::JOIN_LINK )
    {
        // "Join this game?" with a controller alone (TV mode off: no pointer): a fresh A = JOIN, B = BACK. With TV
        // mode's pointer in use A is its click (one target) and B its Esc. The Esc key is always BACK, even when the
        // menu key was moved to another key (the hotkey below then never comes).
        const uint32_t pad = NC_STACK_winp::TakePadPresses();
        const bool ptr = NC_STACK_winp::PadPointerOn();
        ++s_joinLinkFrame;
        const bool padJoin = !ptr && (pad & (1u << PadRemap::BTN_A)) && s_joinLinkFresh.Takes(s_joinLinkFrame, false);
        if ( (Input->KbdLastHit == Input::KC_RETURN || Input->KbdLastHit == Input::KC_NUMENTER)
             && !s_joinLinkFresh.Takes(s_joinLinkFrame, NC_STACK_winp::LastHitWasRepeat()) )
            Input->KbdLastHit = Input->KbdLastDown = Input::KC_NONE;   // a held Enter (or one from before it showed) is not JOIN
        const bool padBack = !ptr && (pad & (1u << PadRemap::BTN_B));
        const bool escKey = Input->KbdLastHit == Input::KC_ESCAPE && Input->HotKeyID != 24;
        if ( padJoin || padBack || escKey )
        {
            printf("[JOINLINK] %s\n", padJoin ? "the controller's A: JOIN" : (padBack ? "the controller's B: BACK" : "the Esc key: BACK"));
            const int mode = confirmMode;
            sub_46D960();
            yw_ConfirmLookRestart(this, mode, padJoin);
            Input->KbdLastHit = Input->KbdLastDown = Input::KC_NONE;
            Input->HotKeyID = -1;
        }
    }
    if ( confirmMode )
    {
        if ( Input->HotKeyID == 24 )
        {
            if ( confirmMode == 3 || confirmMode == 6 )
                diskScreenMode = 0;
            const int mode = confirmMode;
            sub_46D960();
            // Esc: the restart offer = LATER; the look choice = the default (REFORGED); the keys page = leave as it was
            yw_ConfirmEsc(this, mode);
        }
        if ( Input->KbdLastHit == Input::KC_RETURN )
        {
            printf("Line = %d\n", __LINE__);
            switch ( confirmMode )
            {
            case 1:
            {
                sgmSaveExist = 0;
                p_YW->_isNetGame = false;
                sub_bar_button->HideScreen();
                envAction.action = EnvAction::ACTION_LOAD;
                envAction.params[0] = 0;
            }
            break;
            case 2:
                sub_46DC1C();
                break;
            case 3:
                sb_0x46ca74();
                break;
            case 4:
                sub_46D960();
                break;
            case 5:
                sb_0x46aa8c();
                break;
            case 6:
                sb_0x46cdf8();
                break;
            default:
                break;
            }
            const int mode = confirmMode;
            sub_46D960();
            yw_ConfirmLookRestart(this, mode, true);
        }
    }

    if ( v3 )
    {
        Input->ClickInf.flag = 0;
        Input->KbdLastHit = Input::KC_NONE;
        Input->KbdLastDown = Input::KC_NONE;
        Input->chr = 0;
        Input->HotKeyID = -1;
    }    

    // F1 = Help on the title and Options screens (the 1998 Help action is unbound by default; in a mission
    // F1 stays Next Commander). First keydown only, never while a box asks something.
    const bool f1 = NC_STACK_winp::TakeHelpKeyPress() && !v3;
    if ( EnvMode == ENVMODE_TITLE && (Input->HotKeyID == 43 || (f1 && !CinemaPage::IsOpen() && !SkirmishPage::IsOpen() && !CoopPage::IsOpen())) )
        p_YW->_helpURL = Locale::Text::Help(Locale::HELP_MAIN);

    // CONTINUE (src/continue_logic.h): looked at again on every arrival at the title, after a profile change and when
    // the title was built again; the map's choice from it ends when the map is left
    bool continueFire = false, continueArmed = false;
    NC_STACK_button::ResCode titleEnter;   // Enter on the title's highlighted button (not Continue)
    {
        static int lastMode = -1;
        static std::string lastUser;
        if ( EnvMode != ENVMODE_SINGLEPLAY )
            p_YW->_continueMapChoice = 0;
        if ( EnvMode == ENVMODE_TITLE && (continueDirty || lastMode != ENVMODE_TITLE || lastUser != UserName) )
        {
            continueDirty = false;
            lastUser = UserName;
            ContinueRefresh();
        }
        lastMode = EnvMode;

        // a fresh press only: Enter (main or keypad) that is not a key repeat, or a click, on the uncovered title, with
        // no key or button held since something covered it (a box, a page, a prompt) or since before the title was up
        static ContinueLogic::Arm arm;
        const bool interactive = EnvMode == ENVMODE_TITLE && titleContinueShown && titel_button->visible && !v3 && !confirmMode &&
                                 p_YW->_levelInfo.State == TLevelInfo::STATE_MENU && !CinemaPage::IsOpen() && !SkirmishPage::IsOpen() && !CoopPage::IsOpen() && !ImportPage::IsOpen() &&
                                 !PadPage::IsOpen() && !ReportBox::IsOpen();
        const bool enterDown = Input->KbdLastDown == Input::KC_RETURN || Input->KbdLastDown == Input::KC_NUMENTER;
        const bool enterHit = (Input->KbdLastHit == Input::KC_RETURN || Input->KbdLastHit == Input::KC_NUMENTER) &&
                              !NC_STACK_winp::LastHitWasRepeat();
        const bool held = enterDown || (Input->ClickInf.flag & (TClickBoxInf::FLAG_LM_DOWN | TClickBoxInf::FLAG_LM_HOLD));
        continueArmed = arm.armed && interactive;
        continueFire = ContinueLogic::Fires(arm, interactive, enterHit);
        ContinueLogic::ArmFrame(arm, interactive, held);
        // the title's one highlighted button (the Reforged drawing, src/campaign_ui.h TitleFocus): Enter acts on it, with
        // Continue's fresh-press rule; on Continue it is Continue as above
        static ContinueLogic::Arm enterArm;
        const bool titleFree = EnvMode == ENVMODE_TITLE && titel_button->visible && !v3 && !confirmMode &&
                               p_YW->_levelInfo.State == TLevelInfo::STATE_MENU && !CinemaPage::IsOpen() && !SkirmishPage::IsOpen() &&
                               !CoopPage::IsOpen() && !ImportPage::IsOpen() && !PadPage::IsOpen() && !ReportBox::IsOpen();
        const bool enterFires = ContinueLogic::Fires(enterArm, titleFree, enterHit);
        ContinueLogic::ArmFrame(enterArm, titleFree, held);
        CampaignUI::TitleFocusFrame(p_YW, titel_button, Input, titleFree);
        if ( titleFree && CampaignUI::TitleFocusShown() )
        {
            const int f = CampaignUI::TitleFocus(p_YW, titel_button);
            if ( f >= 0 && titel_button->field_d8[f].button_id != UIWidgets::BTN_CONTINUE )
            {
                continueFire = false;
                if ( enterFires )
                {
                    titleEnter = NC_STACK_button::ResCode(titel_button->field_d8[f].up_id, titel_button->field_d8[f].button_id);
                    Input->KbdLastHit = Input::KC_NONE;
                    printf("title: Enter on the highlighted button %d (id %d)\n", f, titel_button->field_d8[f].button_id);
                }
            }
        }
        // a join link (src/join_link.h): asked on the title as soon as it is free (TitleBoxes BOX_JOINLINK), not only
        // when Continue is shown
    }
    if ( continueFire )
    {
        Input->KbdLastHit = Input::KC_NONE;
        ContinuePressed();
    }

    r = titel_button->ProcessWidgetsEvents(Input);
    if ( titleEnter && !r.code )
        r = titleEnter;

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_CONTINUE_UP )
        {
            if ( continueArmed )   // the release of a click that began on the uncovered title
                ContinuePressed();
            else
                printf("[SEQ] continue: a click that did not start on the uncovered title: ignored\n");
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SAVE_LOAD_UP )
        {
            ShowSaveLoadMenu();
            diskEnterFromMapSelect = false;
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_OPTIONS_UP )
        {
            ShowOptionsMenu();
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_INPUT_SETTINGS_UP )
        {
            ShowInputSettings();
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_LANGUAGE_UP )
        {
            ShowLanguageMenu();
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_QUIT_UP )
        {
            titel_button->HideScreen();

            envAction.action = EnvAction::ACTION_QUIT;
            SFXEngine::SFXe.startSound(&samples1_info, 4);
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_MULTIPLAYER_UP )
        {
            GameShellUiOpenNetwork();
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SINGLE_PLAYER_UP )
        {
            sub_bar_button->ShowScreen();

            titel_button->HideScreen();

            EnvMode = ENVMODE_SINGLEPLAY;
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_HELP_UP )
        {
            Newcomer::HelpPressed(p_YW);  // a new player who said NO THANKS gets the title card again
            s_newcomerChecked = false;
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_MAIN);
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_CINEMA_UP )
        {
            CinemaPage::Open(p_YW);
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SKIRMISH_UP )
        {
            SkirmishPage::Open(p_YW);
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_COOP_UP )
        {
            CoopPage::Open(p_YW);
        }
    }

    // (a co-op guest's deferred leave of the debriefing comes due as an Esc, kill_credit_hooks.h TakeCloseDue)
    if ( (EnvMode == ENVMODE_SINGLEPLAY || EnvMode == ENVMODE_TUTORIAL) && (Input->HotKeyID == 24 || CoopDebrief::TakeCloseDue()) )
    {
        if ( p_YW->_levelInfo.State != TLevelInfo::STATE_MENU )
        {
            if ( sub_4EDCD8(p_YW) )
            {
                if ( p_YW->_preferences & World::PREF_CDMUSICDISABLE )
                {
                    SFXEngine::SFXe.StopMusicTrack();
                    if ( shelltrack )
                    {
                        SFXEngine::SFXe.SetMusicTrack(shelltrack, shelltrack__adv.min_delay, shelltrack__adv.max_delay);
                        SFXEngine::SFXe.PlayMusicTrack();
                    }
                }
                if ( returnToTitle )
                    yw_returnToTitle();
            }
        }
        else if ( CoopMap::Shown() )
            CoopMap::Back(p_YW);   // Esc on the shared co-op map: the lobby page
        else
        {
            sub_bar_button->HideScreen();

            titel_button->ShowScreen();

            EnvMode = ENVMODE_TITLE;
        }
    }

    r = sub_bar_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);
        switch ( r.code )
        {
        case ReportBox::kFeedbackButton:
            if ( p_YW->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING )
                ReportBox::Open(p_YW, "results");
            return;
        case 1013:
            if ( p_YW->_levelInfo.State != TLevelInfo::STATE_MENU )
            {
                if ( sub_4EDCD8(p_YW) )
                {
                    if ( p_YW->_preferences & World::PREF_CDMUSICDISABLE )
                    {
                        SFXEngine::SFXe.StopMusicTrack();
                        if ( shelltrack )
                        {
                            SFXEngine::SFXe.SetMusicTrack(shelltrack, shelltrack__adv.min_delay, shelltrack__adv.max_delay);
                            SFXEngine::SFXe.PlayMusicTrack();
                        }
                    }
                    if ( returnToTitle )
                        yw_returnToTitle();
                }
            }
            else if ( CoopMap::Shown() )
                CoopMap::Back(p_YW);   // GO BACK on the shared co-op map: the lobby page
            else
            {
                sub_bar_button->HideScreen();

                titel_button->ShowScreen();

                EnvMode = ENVMODE_TITLE;
            }
            break;

        case 1019:
        {
            if ( CoopPage::GuestBriefing() )
                break;   // a co-op guest's briefing: the host starts the mission (src/coop_page.h)
            sgmSaveExist = 0;
            p_YW->_isNetGame = false;

            sub_bar_button->HideScreen();

            ypaworld_func158__sub0__sub9(p_YW);
        }
        break;

        case 1021:
            if ( CoopPage::InBriefing() || CoopMap::Shown() )
                break;   // no saved games in a co-op briefing or on the shared map
            if ( ypaworld_func158__sub0__sub7() )
            {
                ShowConfirmDialog(1, Locale::Text::Advanced(Locale::ADV_WANTTOLOAD)
                            , Locale::Text::Advanced(Locale::ADV_DISCARDPROGRESS), 0);
            }
            else
            {
                ShowConfirmDialog(1, Locale::Text::Advanced(Locale::ADV_RLYLOAD)
                            , Locale::Text::Advanced(Locale::ADV_2440), 0);
            }
            break;

        case 1016:
            ShowInputSettings2(p_YW);
            break;

        case 1020:
            ShowInputSettings1(p_YW);
            break;

        case 1026:
            if ( CoopPage::InBriefing() || CoopMap::Shown() )
                break;
            ShowSaveLoadMenu();
            diskEnterFromMapSelect = true;
            break;

        default:
            break;
        }
    }

    if ( EnvMode == ENVMODE_INPUT )
    {
        if ( !keyCatchMode && Input->HotKeyID == 43 )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_INPUTCONF);

        if ( Input->KbdLastHit != Input::KC_NONE )
        {
            if ( keyCatchMode )
            {
                input_listview.listFlags &= ~GuiList::GLIST_FLAG_KEYB_INPUT;

                if ( !Input::Engine.KeyTitle.at( Input->KbdLastHit ).empty() )
                {
                    if ( confFirstKey )
                    {
                        InputConfig[inpListActiveElement].PKeyCode = Input->KbdLastHit;

                        if ( InputConfig[inpListActiveElement].Type == World::INPUT_BIND_TYPE_SLIDER )
                            confFirstKey = false;

                        keyCatchMode = false;
                        InputConfig[inpListActiveElement].SetFlags = 0;
                    }
                    else
                    {
                        InputConfig[inpListActiveElement].NKeyCode = Input->KbdLastHit;
                        InputConfig[inpListActiveElement].SetFlags &= ~TInputConf::IF_SECOND;
                        confFirstKey = true;
                    }
                }
                Input->KbdLastHit = Input::KC_NONE;
            }
            else
            {
                input_listview.listFlags |= GuiList::GLIST_FLAG_KEYB_INPUT;

                if ( Input->KbdLastHit == Input::KC_BACKSPACE  || Input->KbdLastHit == Input::KC_DELETE)
                {
                    if (InputConfig[inpListActiveElement].Type != World::INPUT_BIND_TYPE_SLIDER)
                        InputConfig[inpListActiveElement].PKeyCode = 0;
                }
                else if ( Input->KbdLastHit == Input::KC_RETURN )
                {
                                printf("Line = %d\n", __LINE__);

                    InputConfig[inpListActiveElement].SetFlags = (TInputConf::IF_FIRST | TInputConf::IF_SECOND);
                    keyCatchMode = true;
                    if ( InputConfig[inpListActiveElement].Type == World::INPUT_BIND_TYPE_SLIDER )
                        confFirstKey = false;
                }
                else if ( Input->KbdLastHit == Input::KC_ESCAPE )
                {
                    InputPageCancel();
                }
            }
        }
    }

    if ( InputConfig[inpListActiveElement].Type == World::INPUT_BIND_TYPE_SLIDER )
    {
        v410.field_4 = 0;
        v410.butID = 1056;
        button_input_button->Disable(&v410);
    }
    else
    {
        v410.field_4 = 0;
        v410.butID = 1056;
        button_input_button->Enable(&v410);
    }

    r = button_input_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if (r.code == 1050)
        {
            confJoystickEnabled = true;
            inputChangedParts |= ICHG_JOYSTICK;
        }
        else if (r.code == 1051)
        {
            confJoystickEnabled = false;
            inputChangedParts |= ICHG_JOYSTICK;
        }
        else if (r.code == 1052) // on OK press
        {
            if ( inputChangedParts & ICHG_JOYSTICK )
            {
                joystickEnabled = confJoystickEnabled;
                if ( confJoystickEnabled )
                    p_YW->_preferences &= ~World::PREF_JOYDISABLE;
                else
                    p_YW->_preferences |= World::PREF_JOYDISABLE;
            }

            if ( inputChangedParts & ICHG_ALTJOYSTICK )
            {
                altJoystickEnabled = confAltJoystickEnabled;
                if ( confAltJoystickEnabled )
                    p_YW->_preferences |= World::PREF_ALTJOYSTICK;
                else
                    p_YW->_preferences &= ~World::PREF_ALTJOYSTICK;
            }

            if ( inputChangedParts & ICHG_INVERTAIMTANK )
            {
                if ( confInvertAimTank )
                    p_YW->_preferences |= World::PREF_INVERTAIM_TANK;
                else
                    p_YW->_preferences &= ~World::PREF_INVERTAIM_TANK;
            }

            if ( inputChangedParts & ICHG_INVERTAIMAIR )
            {
                if ( confInvertAimAir )
                    p_YW->_preferences |= World::PREF_INVERTAIM_AIR;
                else
                    p_YW->_preferences &= ~World::PREF_INVERTAIM_AIR;
            }

            if ( inputChangedParts & ICHG_INVERTMORE )
            {
                const struct { bool on; uint32_t bit; } more[] = {
                    { confInvertPadX, World::PREF_INVERT_PAD_X },
                    { confInvertMouseY, World::PREF_INVERT_MOUSE_Y },
                    { confInvertMouseX, World::PREF_INVERT_MOUSE_X },
                };
                for (const auto &m : more)
                {
                    if ( m.on )
                        p_YW->_preferences |= m.bit;
                    else
                        p_YW->_preferences &= ~m.bit;
                }
            }

            if ( inputChangedParts & ICHG_FORCEFEEDBACK )
            {
                if ( confFFEnabled )
                    p_YW->_preferences &= ~World::PREF_FFDISABLE;
                else
                    p_YW->_preferences |= World::PREF_FFDISABLE;
            }

            if ( inputChangedParts & ICHG_ENGINERUMBLE )
            {
                if ( confEngineRumbleEnabled )
                    p_YW->_preferences |= World::PREF_ENGINERUMBLE;
                else
                    p_YW->_preferences &= ~World::PREF_ENGINERUMBLE;
            }

            if ( inputChangedParts & ICHG_ROUTEAPPEND )
            {
                if ( confRouteAppend )
                    p_YW->_preferences |= World::PREF_ROUTE_APPEND;
                else
                    p_YW->_preferences &= ~World::PREF_ROUTE_APPEND;
            }

            inputChangedParts = 0;
            sub_46D2B4();
            InputConfCopyToBackup();

            button_input_button->HideScreen();

            titel_button->ShowScreen();

            p_YW->GuiWinClose( &input_listview );
            EnvMode = ENVMODE_TITLE;
        }
        else if (r.code == 1053)
        {
            KeysResetButton();
        }
        else if (r.code == 1074)
        {
            PadPage::Open(p_YW, false);
        }
#ifndef __ANDROID__
        else if (r.code == 1090)
        {
            StickPage::Open(p_YW);
        }
#endif
        else if (r.code == 1084)
        {
            KeysButton();
        }
        else if (r.code == 1086 || r.code == 1087)
        {
            confRouteAppend = (r.code == 1086);
            inputChangedParts |= ICHG_ROUTEAPPEND;
        }
        else if (r.code == 1054)
        {
            InputPageCancel();
        }
        else if ( r.code == 1055 )
        {
            confFFEnabled = false;
            inputChangedParts |= ICHG_FORCEFEEDBACK;
        }
        else if ( r.code == 1056 )
        {
            confFFEnabled = true;
            inputChangedParts |= ICHG_FORCEFEEDBACK;
        }
        else if ( r.code == 1057 )
        {
            InputConfig[ inpListActiveElement ].PKeyCode = 0;
        }
        else if ( r.code == 1058 )
        {
            confAltJoystickEnabled = true;
            inputChangedParts |= ICHG_ALTJOYSTICK;
            button_input_button->SetText(1066, Locale::Text::Advanced(Locale::ADV_TANKSTICK_AIM));
        }
        else if ( r.code == 1059 )
        {
            confAltJoystickEnabled = false;
            inputChangedParts |= ICHG_ALTJOYSTICK;
            button_input_button->SetText(1066, Locale::Text::Advanced(Locale::ADV_TANKSTICK_DRIVE));
        }
        else if ( r.code == 1070 || r.code == 1071 )
        {
            confInvertAimTank = (r.code == 1070);
            inputChangedParts |= ICHG_INVERTAIMTANK;
        }
        else if ( r.code == 1072 || r.code == 1073 )
        {
            confInvertAimAir = (r.code == 1072);
            inputChangedParts |= ICHG_INVERTAIMAIR;
        }
        else if ( r.code >= 1078 && r.code <= 1083 && yw_DesktopInverts() )
        {
            // the more inverts start from the live state, so OK only changes what was clicked
            if ( !(inputChangedParts & ICHG_INVERTMORE) )
            {
                confInvertPadX = (p_YW->_preferences & World::PREF_INVERT_PAD_X) != 0;
                confInvertMouseY = (p_YW->_preferences & World::PREF_INVERT_MOUSE_Y) != 0;
                confInvertMouseX = (p_YW->_preferences & World::PREF_INVERT_MOUSE_X) != 0;
            }
            if ( r.code <= 1079 )
                confInvertPadX = (r.code == 1078);
            else if ( r.code <= 1081 )
                confInvertMouseY = (r.code == 1080);
            else
                confInvertMouseX = (r.code == 1082);
            inputChangedParts |= ICHG_INVERTMORE;
        }
        else if ( r.code == 1062 )
        {
            confEngineRumbleEnabled = true;
            inputChangedParts |= ICHG_ENGINERUMBLE;
        }
        else if ( r.code == 1063 )
        {
            confEngineRumbleEnabled = false;
            inputChangedParts |= ICHG_ENGINERUMBLE;
        }
        else if ( r.code == 1250 )
        {
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_INPUTCONF);
            keyCatchMode = false;
        }
    }

    if ( EnvMode == ENVMODE_INPUT )
    {
        RefreshKeyLayoutButton(); // follows the keys (a key set in the list can make the layout CUSTOM)
        input_listview.InputHandle(p_YW, Input);

        inpListActiveElement = input_listview.selectedEntry + 1;

        if ( input_listview.listFlags & GuiList::GLIST_FLAG_IN_SELECT )
        {
            InputConfig[ inpListActiveElement ].SetFlags = 0;
            confFirstKey = true;
            keyCatchMode = false;
        }
        input_listview.Formate(p_YW);
    }

    if ( EnvMode == ENVMODE_SETTINGS )
    {
        // rows chosen and changed with the keys / the controller (src/options_pages.h); a key used there does
        // nothing else (Enter with no row chosen is still OK below)
        if ( OptionsKeys(Input) )
        {
            Input->KbdLastHit = Input::KC_NONE;
            Input->KbdLastDown = Input::KC_NONE;
        }
        if ( Input->KbdLastHit == Input::KC_RETURN )
        {
                        printf("Line = %d\n", __LINE__);

            if ( video_listvw.IsClosed() && d3d_listvw.IsClosed() )
            {
                if ( _settingsChangeOptions & 1 && _gfxMode != p_YW->_gfxMode && _gfxMode && !yw_IsDesktopSize(_gfxMode) )
                {
                    ShowConfirmDialog(5, Locale::Text::Dialogs(Locale::DLG_S_RESCHANGE)
                                , Locale::Text::Dialogs(Locale::DLG_S_RESWARN), 0);
                }
                else
                {
                    sb_0x46aa8c();
                }
            }

            if ( video_listvw.IsOpen() )
            {
                p_YW->GuiWinClose( &video_listvw );

                if ( video_listvw.IsClosed() )
                {
                    v408.butID = 1156;
                    v408.field_4 = 2;

                    video_button->SetState(&v408);
                }

                // Enter applies the highlight only when the player moved it (DisplayModes::RowChosen): the default
                // highlight of a list whose size is absent changes nothing
                if ( DisplayModes::RowChosen(false, _resListOpenSel, video_listvw.selectedEntry) )
                {
                    _resRowPicked = true;
                    _settingsChangeOptions |= 1;
                    sub_46C5F0();
                }
            }

        }
        else if ( Input->KbdLastHit == Input::KC_ESCAPE && confGfxAdvanced )
            GfxMenuCode(1454);   // Esc on the ADVANCED page: back to the Options page
        else if ( Input->KbdLastHit == Input::KC_ESCAPE && optionsPage == OptionsLayout::PAGE_DISPLAY )
            GfxMenuCode(OptionsLayout::CODE_BACK);   // Esc on Display and compatibility: back to the Options page
        else if ( Input->KbdLastHit == Input::KC_ESCAPE && optionsPage == OptionsLayout::PAGE_SOUND )
            GfxMenuCode(OptionsLayout::CODE_SOUNDBACK);   // Esc on Sound: back to the Options page
        else if ( Input->KbdLastHit == Input::KC_ESCAPE && optionsPage == OptionsLayout::PAGE_GAME )
            GfxMenuCode(OptionsLayout::CODE_GAMEBACK);    // Esc on Game: back to the Options page
        else if ( Input->KbdLastHit == Input::KC_ESCAPE )
        {
            sub_46A3C0();
            EnvMode = ENVMODE_TITLE;
        }
        if ( Input->HotKeyID == 43 || (f1 && !confGfxAdvanced && video_listvw.IsClosed() && d3d_listvw.IsClosed()) )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SETTINGS);
    }

    // the ADVANCED page (Options > Graphics): its clicks
    if ( EnvMode == ENVMODE_SETTINGS && confGfxAdvanced && gfxadv_button )
    {
        NC_STACK_button::ResCode ar = gfxadv_button->ProcessWidgetsEvents(Input);
        if ( ar && ar.code >= 1401 && ar.code <= OptionsLayout::ID_ADV_TODISPLAY )
            GfxMenuCode(ar.code);
        // the Render scale row's hover hint (its value button and its label)
        for (int i = 0; ar.btn && i < kGfxAdvRowCount; i++)
            if ( !strcmp(kGfxAdvRows[i].feature, "RSCALE") && (ar.btn == 1401 + i || ar.btn == 1421 + i) )
                p_YW->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_RSCALE_HINT));
    }

    r = video_button->ProcessWidgetsEvents(Input);
    if ( optionsInjectCode )
    {
        // a button row clicked with the keys / controller (OptionsKeys): its click code, handled as the mouse's
        if ( !r.code )
            r = NC_STACK_button::ResCode(optionsInjectCode);
        optionsInjectCode = 0;
    }

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( OptionsRowEvent(r.code) )
            ;   // a row's own event: tick boxes, sliders, page buttons (src/options_pages.h)
        else
#ifdef UA_VR_ENABLED
        if ( r.code == 1100 && VR::Active() )
        {
            // the resolution is fixed in VR (yw_VRDefaultMode); the list stays closed.
            NC_STACK_button::button_66arg vrRes;
            vrRes.butID = 1156;
            vrRes.field_4 = 2;
            video_button->SetState(&vrRes);
            video_button->SetText(1156, yw_ShellResCaption(_gfxMode));
            Input->ClickInf.flag &= ~TClickBoxInf::FLAG_LM_DOWN;
            fprintf(stderr, "UAVR settings: display resolution is fixed in VR (%s)\n", yw_ShellResCaption(_gfxMode).c_str());
        }
        else
#endif
        if ( r.code == 1100 )
        {
            SyncModeList(); // the list for the display the window is on now
            p_YW->GuiWinOpen( &video_listvw );
            SFXEngine::SFXe.startSound(&samples1_info, 7);

            Input->ClickInf.flag &= ~TClickBoxInf::FLAG_LM_DOWN;
        }
        else if ( r.code == 1101 )
        {
            p_YW->GuiWinClose( &video_listvw );
        }
        else if ( r.code == 1102 )
        {
            _settingsChangeOptions |= 0x10;
            confGFXFlags |= World::GFX_FLAG_FARVIEW;
        }
        else if ( r.code == 1103 )
        {
            confGFXFlags &= ~World::GFX_FLAG_FARVIEW;
            _settingsChangeOptions |= 0x10;
        }
        else if ( r.code == 1106 )
        {
            _settingsChangeOptions |= 8;
            confGFXFlags |= World::GFX_FLAG_SKYRENDER;
        }
        else if ( r.code == 1107 )
        {
            confGFXFlags &= ~World::GFX_FLAG_SKYRENDER;
            _settingsChangeOptions |= 8;
        }
        else if ( r.code == 1113 )
        {
            confGFXFlags |= World::GFX_FLAG_16BITTEXTURE;
            _settingsChangeOptions |= 4;
        }
        else if ( r.code == 1114 )
        {
            confGFXFlags &= ~World::GFX_FLAG_16BITTEXTURE;
            _settingsChangeOptions |= 4;
        }
        else if ( r.code == 1124 )
        {
            if ( (_settingsChangeOptions & 1) &&  _gfxMode != p_YW->_gfxMode && _gfxMode && !yw_IsDesktopSize(_gfxMode) )
            {
                ShowConfirmDialog(5, Locale::Text::Dialogs(Locale::DLG_S_RESCHANGE)
                            , Locale::Text::Dialogs(Locale::DLG_S_RESWARN), 0);
            }
            else
            {
                sb_0x46aa8c();
            }
        }
        else if ( r.code == 1125 ) // Options CANCEL
        {
            sub_46A3C0();
        }
        else if ( r.code == 1132 )
        {
            _settingsChangeOptions |= 0x800;
            confGFXFlags |= World::GFX_FLAG_SOFTMOUSE;
        }
        else if ( r.code == 1133 )
        {
            confGFXFlags &= ~World::GFX_FLAG_SOFTMOUSE;
            _settingsChangeOptions |= 0x800;
        }
        else if ( r.code == 1134 )
        {
            p_YW->GuiWinOpen( &d3d_listvw );
            SFXEngine::SFXe.startSound(&samples1_info, 7);

            Input->ClickInf.flag &= ~TClickBoxInf::FLAG_LM_DOWN;
        }
        else if ( r.code == 1135 )
        {
            p_YW->GuiWinClose( &d3d_listvw );
        }
        else if ( r.code == 1136 )
        {
            confMovieHDEnabled = true;
            _settingsChangeOptions |= 0x2000;
        }
        else if ( r.code == 1137 )
        {
            confMovieHDEnabled = false;
            _settingsChangeOptions |= 0x2000;
        }
        else if ( r.code == 1138 )
        {
            confMovieFillEnabled = true;
            _settingsChangeOptions |= 0x4000;
        }
        else if ( r.code == 1139 )
        {
            confMovieFillEnabled = false;
            _settingsChangeOptions |= 0x4000;
        }
#ifdef UA_VR_ENABLED
        else if ( VR::Active() && r.code == 1142 ) // 1142-1146 = the Graphics rows when VR is off
        {
            // VR tunnel-vision preset button: Off -> Low -> High (applied live)
            const int pct = VR::CycleComfortVignette();
            if ( NC_STACK_button::Slider *sl = video_button->GetSliderData(1177) )
            {
                sl->value = pct;
                video_button->Refresh(1177);
            }
        }
        else if ( VR::Active() && r.code == 1146 )
        {
            // cockpit shells on/off (applied live; off = the flat HUD panel)
            VR::SetCockpitShellsOn(!VR::CockpitShellsOn());
            video_button->SetText(1178, VR::CockpitShellsOn() ? "COCKPIT: ON" : "COCKPIT: OFF (PANEL)");
        }
        else if ( r.code == 1190 )
        {
            // VR MODE (the Direct3D Device row in VR). Applied live; Cancel restores it.
            VR::SetCommandDeck(!VR::CommandDeck());
            video_button->SetText(1172, VRControlLabel(1195));
            fprintf(stderr, "UAVR settings: %s\n", VRControlLabel(1190).c_str());
        }
        else if ( r.code == 1189 )
        {
            // RESTORE VR DEFAULTS: every VR row + the game resolution (pending until
            // OK, like a resolution picked in the list; Cancel undoes all of it).
            yw_VRRestoreDefaults();
            const GFX::GfxMode def = yw_VRDefaultMode();
            const int idx = GFX::GFXEngine::Instance.GetGfxModeIndex(def);
            _gfxModeIndex = idx < 0 ? 0 : idx;
            video_listvw.selectedEntry = _gfxModeIndex;
            _gfxMode = def;
            _settingsChangeOptions |= 1;
            s_vrResRestorePending = true;
            video_button->SetText(1156, yw_ShellResCaption(_gfxMode));
            if ( NC_STACK_button::Slider *sl = video_button->GetSliderData(1177) )
            {
                sl->value = VR::ComfortVignettePercent();
                video_button->Refresh(1177);
            }
            video_button->SetText(1178, VRControlLabel(1178));
            VRRefreshControlRows(video_button);
        }
        else if ( r.code >= 1180 && r.code <= 1186 )
        {
            // VR controls rows: each click cycles the value (applied live)
            if ( r.code == 1180 )
                VR::SetGroundGripMode((VR::GroundGripMode() + 1) % VR::GRIP_COUNT);
            else if ( r.code == 1181 )
                VR::SetCrosshairColour((VR::CrosshairColour() + 1) % VR::XHAIR_COUNT);
            else if ( r.code == 1182 )
                VR::SetMapBoardOn(!VR::MapBoardOn());
            else if ( r.code == 1183 )
                VR::CycleStationTurn(); // SNAP 30 -> 45 -> 20 -> SMOOTH
            else if ( r.code == 1184 )
                VR::SetCockpitFrame((VR::CockpitFrameSetting() + 1) % VR::FRAME_COUNT); //: open -> open+rim -> classic
            else if ( r.code == 1185 )
                VR::SetDisplayRateSetting(VR::NextDisplayRateSetting(VR::DisplayRateSetting())); //
            else
                VR::SetFpsCounterOn(!VR::FpsCounterOn()); // menu
            const int id = r.code - 1;
            video_button->SetText(id, VRControlLabel(id));
            fprintf(stderr, "UAVR settings: %s\n", VRControlLabel(id).c_str());
        }
#endif
        else if ( r.code >= 1147 && r.code <= 1149 ) // ASPECT / INTERFACE / HIGH-DPI
            GfxMenuCode(r.code);
        else if ( r.code == 1290 ) // TV MODE
            GfxMenuCode(r.code);
#if UA_SYNC_ROW
        else if ( r.code == OptionsLayout::CODE_SYNC ) // SCREEN SYNC (Display and compatibility)
            GfxMenuCode(r.code);
#endif
#if UA_FPSLIMIT_ROW
        else if ( r.code == OptionsLayout::CODE_FPSLIMIT ) // FRAME RATE LIMIT (Display and compatibility)
            GfxMenuCode(r.code);
#endif
#if UA_BACKGROUND_ROW
        else if ( r.code == OptionsLayout::CODE_BACKGROUND ) // IN BACKGROUND (Display and compatibility)
            GfxMenuCode(r.code);
#endif
#if UA_MONITOR_ROW
        else if ( r.code == OptionsLayout::CODE_MONITOR ) // MONITOR (Display and compatibility, two displays or more)
            GfxMenuCode(r.code);
#endif
        else if ( r.code == 1245 ) // QUALITY (flat only: the button exists only there)
            GfxMenuCode(r.code);
        else if ( r.code == OptionsLayout::CODE_TOGFX || r.code == OptionsLayout::CODE_BACK ) // Display page (flat only)
            GfxMenuCode(r.code);
        else if ( r.code == OptionsLayout::CODE_TIPSRESET ) // Reset tips: at once (all cards again, the title card back)
        {
            Newcomer::ResetTips(p_YW);
            confTips = true;
            NC_STACK_button::button_66arg tb;
            tb.butID = OptionsLayout::ID_TIPS;
            tb.field_4 = 1;
            video_button->SetState(&tb);
            video_button->SetText(OptionsLayout::ID_TIPSRESET, Locale::Text::Advanced(Locale::ADV_TIPS_RESET_DONE));
        }
        else if ( r.code >= 1142 && r.code <= 1146
#ifdef UA_VR_ENABLED
                  && !VR::Active() // in VR 1143/1144 are the vignette slider's codes
#endif
                )
            GfxMenuCode(r.code);
        else if ( r.code == 1240 )
        {
            // SEND ANONYMOUS USAGE STATS: applied at once (docs/usage-stats.md)
            yw_UsageStatsToggle();
            video_button->SetText(1240, yw_UsageStatsCaption());
        }
        else if ( r.code == 1241 )
        {
            // REPORT A BUG: the in-game report box (src/report_box.h); in VR (and where the box cannot open) the
            // site's form in the browser as before (docs/usage-stats.md, bug_report)
            ReportBox::Open(p_YW, "options");
            if ( !ReportBox::IsOpen() )
                StatsReportBug();
        }
        else if ( r.code == OptionsLayout::ID_CMDR || r.code == OptionsLayout::ID_TUNING_EDIT )
            CommanderCode(r.code); // Enemy commanders / Edit tuning file (flat desktop only: the buttons exist only there)
        else if ( r.code == 1250 )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SETTINGS);
    }

    if ( EnvMode == ENVMODE_SETTINGS && video_listvw.IsOpen() && GFX::GFXEngine::Instance.ModeListStale() )
    {
        // the window moved to another display or changed pixel scale: the open list is
        // that of the old one; close it (reopening rebuilds it)
        p_YW->GuiWinClose( &video_listvw );
        v408.field_4 = 2;
        v408.butID = 1156;
        video_button->SetState(&v408);
        printf("options: resolution list closed (display or scale changed)\n");
    }

    if ( EnvMode == ENVMODE_SETTINGS && video_listvw.IsOpen() )
    {
        video_listvw.InputHandle(p_YW, Input);

        if ( video_listvw.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
        {
            _settingsChangeOptions |= 1;
            _resRowPicked = true;   // a clicked row, also the one in use
            
            if (!remoteMode)
                sub_46C5F0();
        }

        if ( video_listvw.IsClosed() )
        {
            v408.field_4 = 2;
            v408.butID = 1156;

            video_button->SetState(&v408);
        }

        video_listvw.Formate(p_YW);
    }

    if ( EnvMode == ENVMODE_SETTINGS && d3d_listvw.IsOpen() )
    {
        d3d_listvw.InputHandle(p_YW, Input);

        if ( d3d_listvw.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
        {
            _settingsChangeOptions |= 0x1000;
            
            if (!remoteMode)
                UpdateSelected3DDevFromList();
        }

        if ( d3d_listvw.IsClosed() )
        {
            v408.field_4 = 2;
            v408.butID = 1172;

            video_button->SetState(&v408);
        }

        d3d_listvw.Formate(p_YW);
    }

#ifdef UA_VR_ENABLED
    // VR tunnel-vision slider (VR sessions only): live value + preset label.
    if ( EnvMode != ENVMODE_SETTINGS )
        s_vrVignetteOnEntry = VR::ComfortVignettePercent();
    if ( EnvMode != ENVMODE_SETTINGS )
    {
        s_vrCockpitOnEntry = VR::CockpitShellsOn() ? 1 : 0;
        s_vrGripsOnEntry = VR::GroundGripMode();
        s_vrXhairOnEntry = VR::CrosshairColour();
        s_vrBoardOnEntry = VR::MapBoardOn() ? 1 : 0;
        s_vrTurnOnEntry = VR::StationSnapTurn() ? 1 : 0;
        s_vrFrameOnEntry = VR::CockpitFrameSetting();
        s_vrHzOnEntry = VR::DisplayRateSetting();
        s_vrFpsOnEntry = VR::FpsCounterOn() ? 1 : 0;
        s_vrSnapDegOnEntry = VR::StationSnapDeg();
        s_vrCardOnEntry = VR::ControlsCardAuto() ? 1 : 0;
        s_vrModeOnEntry = VR::CommandDeck() ? 1 : 0;
        s_vrPanelsOnEntry = VR::PanelsFree() ? 1 : 0; //
        for (int i = 0; i < VR::MODE_EXTRA_COUNT; i++)
            s_vrExtraOnEntry[i] = VR::ModeExtraRaw(i);
        s_vrResRestorePending = false;
    }
    if ( NC_STACK_button::Slider *vrSl = video_button->GetSliderData(1177) )
    {
        // only a slider MOVE sets the value (a profile load must not be
        // overwritten by a stale slider; UpdateGameShell resyncs the slider)
        static int vrSeen = -1;
        if ( vrSeen >= 0 && vrSl->value != vrSeen )
            VR::SetComfortVignettePercent(vrSl->value);
        vrSeen = vrSl->value;
        const int pct = VR::ComfortVignettePercent();
        video_button->SetText(1176, fmt::sprintf("TUNNEL VISION: %s %d%%", VR::ComfortVignettePreset(pct), pct));
    }
#endif

    // the sliders' values (explosions, sound and music volume, and any slider row): number, Options copy, preview
    OptionsSlidersFrame();

    // the keys' focus mark on the Options pages (and off them when the page closed)
    if ( optionsMarkId || optionsFocus >= 0 )
        OptionsFocusMark();

    if ( EnvMode == ENVMODE_SELPLAYER && !ImportPage::IsOpen() ) //Load/Save (the import page takes the keys while open)
    {
        if ( Input->KbdLastHit != Input::KC_NONE || Input->chr )
        {
            if ( diskScreenMode )
            {
                if ( Input->KbdLastHit == Input::KC_BACKSPACE )
                {
                    if ( userNameDirCursor > 0 )
                    {
                        userNameDir.erase( userNameDirCursor - 1, 1 );
                        userNameDirCursor--;
                    }
                }
                else if ( Input->KbdLastHit == Input::KC_RETURN )
                {
//                                printf("Line = %d\n", __LINE__);
                    // (the folder-name rule applies only when a profile is made: below; an existing one is loaded,
                    // overwritten or deleted by its list entry)
                    {
                        switch ( diskScreenMode )
                        {
                        case 1:
                            if ( diskListActiveElement )
                            {
                                ShowConfirmDialog(3, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                            , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                            }
                            else if (userNameDir.size() > 0 && CheckValidUsername(userNameDir))
                            {
                                sb_0x46ca74();
                            }
                            break;

                        case 2:
                            sub_46C914();
                            break;

                        case 3:
                            if ( diskListActiveElement )
                            {
                                ShowConfirmDialog(6, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                            , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                            }
                            else if (userNameDir.size() > 0 && CheckValidUsername(userNameDir))
                            {
                                sb_0x46cdf8();
                            }
                            break;

                        case 4:
                            sub_46C748();
                            break;

                        default:
                            break;
                        }
                    }
                }
                else if ( Input->KbdLastHit == Input::KC_ESCAPE )
                {
                    diskScreenMode = 0;
                }
                else if ( Input->KbdLastHit == Input::KC_LEFT )
                {
                    if ( userNameDirCursor > 0 )
                        userNameDirCursor--;
                }
                else if ( Input->KbdLastHit == Input::KC_RIGHT )
                {
                    if ( userNameDirCursor < (int)userNameDir.size() )
                        userNameDirCursor++;
                }
                else if ( Input->KbdLastHit == Input::KC_DELETE )
                {
                    if ( userNameDirCursor < (int)userNameDir.size() )
                        userNameDir.erase(userNameDirCursor, 1);
                }

                if ( userNameDir.size() < 32 )
                {
                    if ( Input->chr >= ' ' )
                    {
                        if ( ypaworld_func158__sub0__sub6(Input->chr) )
                        {
                            userNameDir.insert(userNameDirCursor, 1, Input->chr);
                            userNameDirCursor++;
                        }
                    }
                }
            }
            else
            {
                if ( Input->KbdLastHit == Input::KC_ESCAPE )
                    sub_46A7F8();

                if ( Input->HotKeyID == 43 )
                    p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SAVEGAME);

            }

            if ( diskListActiveElement )
                disk_listvw.PosOnSelected(diskListActiveElement - 1);
        }
    }


    diskListActiveElement = 0;
    int v108 = 1;

    for ( ProfileList::iterator it = profiles.begin(); it != profiles.end(); it++)
    {
        if ( !StriCmp(it->name, userNameDir) )
        {
            diskListActiveElement = v108;
            break;
        }
        v108++;
    }

    r = disk_button->ProcessWidgetsEvents(Input);

    if ( r && !ImportPage::IsOpen() )   // the import page handles the page's buttons while open
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 103 )
        {
            sub_46A7F8();
        }
        else if ( r.code == ImportPage::kButtonCode && !diskScreenMode )
        {
            ImportPage::Open(this, true);   // and the folder window right away
            r.code = 0;                     // this click is used up
        }
        else if ( r.code == 1160 )
        {
            diskScreenMode = 2;

            if ( !diskListActiveElement )
            {
                userNameDir = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);
            }
            
            userNameDirCursor = userNameDir.size();
                        
            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1161 )
        {
            diskScreenMode = 4;
            if ( !diskListActiveElement )
            {
                userNameDir = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);
            }
            
            userNameDirCursor = userNameDir.size();

            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1162 )
        {
            diskScreenMode = 3;

            std::string tmp = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);

            int maxN = 0;

            for (ProfileList::iterator it = profiles.begin(); it != profiles.end(); it++)
            {
                if ( !StriCmp(tmp, it->name.substr(0, tmp.size())) )
                {
                    int n = ProfileNumberSuffix( it->name.substr(tmp.size()) );

                    if ( n > maxN )
                        maxN = n;
                }
            }

            userNameDir = fmt::sprintf("%s%d", tmp, maxN + 1);
            
            userNameDirCursor = userNameDir.size();

            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1163 )
        {
            diskScreenMode = 1;
            if ( !diskListActiveElement )
            {
                userNameDir = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);
            }

            userNameDirCursor = userNameDir.size();

            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1164)
        {
            // (the folder-name rule applies only when a profile is made: below; an existing one is loaded,
            // overwritten or deleted by its list entry)
            {
                switch ( diskScreenMode )
                {
                case 1:
                    if ( diskListActiveElement )
                    {
                        ShowConfirmDialog(3, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                    , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                    }
                    else if (CheckValidUsername(userNameDir))
                    {
                        sb_0x46ca74();
                    }
                    break;
                case 2:
                    sub_46C914();
                    break;
                case 3:
                    if ( diskListActiveElement )
                    {
                        ShowConfirmDialog(6, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                    , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                    }
                    else if (CheckValidUsername(userNameDir))
                    {
                        sb_0x46cdf8();
                    }
                    break;
                case 4:
                    sub_46C748();
                    break;
                default:
                    break;
                }
            }
        }
        else if (r.code == 1165)
        {
            if ( diskScreenMode )
            {
                diskScreenMode = 0;
            }
            else
                sub_46A7F8();
        }
        else if (r.code == 1250)
        {
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SAVEGAME);
            diskScreenMode = 0;
        }
    }

    if ( EnvMode == ENVMODE_SELPLAYER && !ImportPage::IsOpen() ) // Multiplayer
    {
        disk_listvw.InputHandle(p_YW, Input);

        if ( disk_listvw.listFlags & GuiList::GLIST_FLAG_IN_SELECT || Input->KbdLastHit == Input::KC_UP || Input->KbdLastHit == Input::KC_DOWN )
        {
            diskListActiveElement = disk_listvw.selectedEntry + 1;

            if ( diskListActiveElement < 1 )
                diskListActiveElement = 1;

            if ( diskListActiveElement > disk_listvw.numEntries  )
                diskListActiveElement = disk_listvw.numEntries;


            ProfileList::iterator it = profiles.begin();

            for (int i = 0; i < diskListActiveElement - 1; i++) // check field_1612 - 1
            {
                if ( it == profiles.end() )
                {
                    diskListActiveElement = 0;
                    break;
                }

                it++;
            }

            if (it != profiles.end())
            {
                userNameDir = it->name;
                userNameDirCursor = userNameDir.size();
            }
        }
        disk_listvw.Formate(p_YW);
    }

    if ( diskScreenMode )
    {
        v410.butID = 1105;
        disk_button->Enable(&v410);

        v410.field_4 = 0;
        v410.butID = 1104;
        disk_button->Disable(&v410);

        v410.butID = 1101;
        disk_button->Disable(&v410);

        v410.butID = 1102;
        disk_button->Disable(&v410);

        v410.butID = 1103;
        disk_button->Disable(&v410);

        v410.butID = 1100;
        disk_button->Disable(&v410);

        if ( diskScreenMode == 4 )
        {
            v410.field_4 = 0;
            v410.butID = 1105;

            if ( !diskListActiveElement || !StriCmp(userNameDir, UserName) )
                disk_button->Disable(&v410);
            else
                disk_button->Enable(&v410);
        }

        if ( diskScreenMode == 2 && !diskListActiveElement )
        {
            v410.field_4 = 0;
            v410.butID = 1105;
            disk_button->Disable(&v410);
        }

        if ( diskScreenMode == 1 || diskScreenMode == 3 )
        {
            v410.butID = 1100;
            disk_button->Enable(&v410);
        }

        std::string tmp = userNameDir;
        tmp.insert(userNameDirCursor, 1, '_');
        
        disk_button->SetText(1100, tmp);
    }
    else
    {
        v410.field_4 = 0;
        v410.butID = 1105;
        disk_button->Disable(&v410);

        v410.butID = 1104;
        disk_button->Enable(&v410);

        v410.butID = 1101;
        disk_button->Enable(&v410);

        v410.butID = 1103;
        disk_button->Enable(&v410);

        v410.butID = 1100;
        disk_button->Disable(&v410);

        v410.butID = 1102;
        if ( !StriCmp(userNameDir, UserName) )
            disk_button->Disable(&v410);
        else
            disk_button->Enable(&v410);

        disk_button->SetText(1100, userNameDir);
    }

    // IMPORT SAVES: only on the page itself, not while a name is typed for LOAD / SAVE / NEW / DELETE
    if ( ImportPage::Offered() )
    {
        v410.field_4 = 0;
        v410.butID = ImportPage::kButtonId;
        if ( diskScreenMode )
            disk_button->Disable(&v410);
        else
            disk_button->Enable(&v410);
    }
    if ( ImportPage::IsOpen() )
    {
        if ( EnvMode == ENVMODE_SELPLAYER )
            ImportPage::Process(this, r.code);
        else
            ImportPage::Close(this);
    }

    if ( EnvMode == ENVMODE_SELLOCALE )
    {

        if ( Input->KbdLastHit == Input::KC_RETURN )
        {
                        printf("Line = %d\n", __LINE__);

            sub_46B0E0();
        }
        else if ( Input->KbdLastHit == Input::KC_ESCAPE )
        {
            ExitFromLanguageMenu();
        }

        if ( Input->HotKeyID == 43 )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_LOCALE);
    }


    r = locale_button->ProcessWidgetsEvents(Input);

    if (r)
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 103 )
        {
            ExitFromLanguageMenu();
        }
        else if ( r.code == 1250 )
        {
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_LOCALE);
        }
        else if ( r.code == 1300 )
        {
            sub_46B0E0();
        }
        else if ( r.code == 1301 )
        {
            ExitFromLanguageMenu();
        }
    }

    if ( EnvMode == ENVMODE_SELLOCALE ) //Locale
    {
        local_listvw.InputHandle(p_YW, Input);

        if ( local_listvw.listFlags & GuiList::GLIST_FLAG_IN_SELECT )
        {
            Engine::StringList::iterator it = std::next(lang_dlls.begin(), local_listvw.selectedEntry);

            prev_lang = &(*it);
        }

        local_listvw.Formate(p_YW);
    }

    r = about_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.code == 103 )
        {
            EnvMode = ENVMODE_TITLE;

            about_button->HideScreen();
        }
    }

    if ( EnvMode == ENVMODE_ABOUT )
    {
        if ( Input->KbdLastHit == Input::KC_RETURN || Input->KbdLastHit == Input::KC_ESCAPE )
        {
                        printf("Line = %d\n", __LINE__);

            EnvMode = ENVMODE_TITLE;

            about_button->HideScreen();

            titel_button->ShowScreen();
        }
    }

    if ( EnvMode == ENVMODE_TITLE )
    {
        if ( aboutDlgKeyCount && GlobalTime - aboutDlgLastKeyTime >= 700 )
        {
            aboutDlgKeyCount = 0;
        }
        else
        {
            switch ( aboutDlgKeyCount )
            {
            case 0:
                if ( p_YW->sub_449678(Input, Input::KC_A) ) // VK_A
                {
                    aboutDlgLastKeyTime = GlobalTime;
                    aboutDlgKeyCount++;
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;

            case 1:
                if ( p_YW->sub_449678(Input, Input::KC_M) )
                {
                    aboutDlgLastKeyTime = GlobalTime;
                    aboutDlgKeyCount++;
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;

            case 2:
                if ( p_YW->sub_449678(Input, Input::KC_O) )
                {
                    aboutDlgLastKeyTime = GlobalTime;
                    aboutDlgKeyCount++;
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;

            case 3:
                if ( p_YW->sub_449678(Input, Input::KC_K) )
                {
                    ShowAbout();
                    SFXEngine::SFXe.startSound(&samples1_info, World::SOUND_ID_SECRET);
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;
            default:
                break;
            }
        }
    }
    else
    {
        aboutDlgKeyCount = 0;
    }

    switch ( netSelMode )
    {
    case NETSCREEN_MODE_SELECT:
        nInputMode = 0;
        network_listvw.maxShownEntries = 12;
        netListY = 3 * (p_YW->_fontH + vertMenuSpace);
        break;
    case NETSCREEN_SESSION_SELECT:
        nInputMode = 0;
        network_listvw.maxShownEntries = 12;
        netListY = 3 * (p_YW->_fontH + vertMenuSpace);
        break;
    case NETSCREEN_CHOOSE_MAP:
        nInputMode = 0;
        network_listvw.maxShownEntries = 12;
        netListY = 3 * (p_YW->_fontH + vertMenuSpace);
        break;
    case NETSCREEN_ENTER_NAME:
        network_listvw.maxShownEntries = 12;
        nInputMode = 1;
        break;
    case NETSCREEN_ENTER_IP:
        network_listvw.maxShownEntries = 12;
        nInputMode = 1;
        break;
    case NETSCREEN_INSESSION:
        nInputMode = 1;
        network_listvw.maxShownEntries = 6;
        netListY = p_YW->_fontH * 9.5 + 2 * vertMenuSpace;
        break;
    default:
        break;
    }

    uamessage_fraction fracMsg;

    r = network_button->ProcessWidgetsEvents(Input);
    if ( r.code == ReportBox::kFeedbackButton )
    {
        ReportBox::Open(p_YW, "multiplayer");
        return;
    }

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 1204 || r.code == 1205 || r.code == 1206 || r.code == 1207 )
        {
            fracMsg.msgID = UAMSG_FRACTION;
            fracMsg.owner = 0;
        }

        if ( r.code == 103 || r.code == 1202 )
        {
            ExitFromNetworkToMain();
        }
        else if ( r.code == 1204 )
        {
            fracMsg.freefrac = SelectedFraction;
            FreeFraction |= SelectedFraction;
            fracMsg.newfrac = World::OWNER_RESIST_BIT;
            SelectedFraction = World::OWNER_RESIST_BIT;
            FreeFraction &= ~World::OWNER_RESIST_BIT;

            p_YW->NetBroadcastMessage(&fracMsg, sizeof(fracMsg), true);
        }
        else if ( r.code == 1205 )
        {
            fracMsg.freefrac = SelectedFraction;
            FreeFraction |= SelectedFraction;
            fracMsg.newfrac = World::OWNER_GHOR_BIT;
            FreeFraction &= ~World::OWNER_GHOR_BIT;
            SelectedFraction = World::OWNER_GHOR_BIT;

            p_YW->NetBroadcastMessage(&fracMsg, sizeof(fracMsg), true);
        }
        else if ( r.code == 1206 )
        {
            fracMsg.freefrac = SelectedFraction;
            FreeFraction |= SelectedFraction;
            fracMsg.newfrac = World::OWNER_MYKO_BIT;
            SelectedFraction = World::OWNER_MYKO_BIT;
            FreeFraction &= ~World::OWNER_MYKO_BIT;

            p_YW->NetBroadcastMessage(&fracMsg, sizeof(fracMsg), true);
        }
        else if ( r.code == 1207 )
        {
            fracMsg.freefrac = SelectedFraction;
            FreeFraction |= SelectedFraction;
            fracMsg.newfrac = World::OWNER_TAER_BIT;
            SelectedFraction = World::OWNER_TAER_BIT;
            FreeFraction &= ~World::OWNER_TAER_BIT;

            p_YW->NetBroadcastMessage(&fracMsg, sizeof(fracMsg), true);
        }

        switch ( netSelMode )
        {
        case NETSCREEN_MODE_SELECT:
            if ( r.code == 1200 )
            {
                yw_NetOKProvider();
            }
            else if ( r.code == 1250 )
            {
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELPROV);
            }
            break;

        case NETSCREEN_SESSION_SELECT:
            if ( r.code == 1200 )
            {
                yw_JoinNetGame();
            }
            else if ( r.code == 1201 )
            {
                isHost = true;
                netSel = -1;
                network_listvw.firstShownEntries = 0;
                netSelMode = NETSCREEN_CHOOSE_MAP;
            }
            else if ( r.code == 1250 )
            {
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELSESS);
            }
            break;

        case NETSCREEN_ENTER_IP:
            if ( r.code == 1200 ){
                if ( CoopPage::Versus::Active() )
                {
                    CoopPage::Versus::Join(p_YW, netName);
                    break;
                }
                if ( !netName.empty() )
                {
                    std::string ip = netName;
                    netName = "";
                    ConnectToServer(ip);
                }
                else
                {
                    netName = "127.0.0.1";
                    netNameCurPos = netName.size();
                }
            }
            break;

        case NETSCREEN_ENTER_NAME:
            if ( r.code == 1200 )
            {
                if ( !netName.empty() )
                {
                    netPlayerName = netName;
                    netName = "";
                }
                p_YW->_netDriver->SetWantedName(netPlayerName);
                switch ( p_YW->_netDriver->GetMode() )
                {
                    case 1:
                        isHost = true;
                        netSel = -1;
                        network_listvw.firstShownEntries = 0;
                        netSelMode = NETSCREEN_CHOOSE_MAP;
                        p_YW->GuiWinOpen( &network_listvw );
                        break;

                    case 2:
                    {
                        netSelMode = NETSCREEN_ENTER_IP;
                        netName = "";
                        netNameCurPos = 0;
                    }
                        break;

                    default:
                        break;
                }
            }
            else if ( r.code == 1201 )
            {
//                if ( str17_NOT_FALSE )
//                {
//                    windd_dlgBox v339;
//                    memset(&v339, 0, sizeof(windd_dlgBox));
//
//                    v339.title = get_lang_string(413, "ENTER CALLSIGN");
//                    v339.ok = get_lang_string(2, "OK");
//                    v339.cancel = get_lang_string(3, "CANCEL");
//                    v339.maxLen = 32;
//                    v339.timer_func = NULL;
//                    v339.startText = netName;
//
//                    windd->windd_func322(&v339);
//
//                    if ( v339.result )
//                    {
//                        strncpy(netName, v339.result, 64);
//                        netName[63] = 0;
//                    }
//                }
            }
            else if ( r.code == 1250 )
            {
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETNAME);
            }
            break;

        case NETSCREEN_CHOOSE_MAP:
            if ( r.code == 1200 )
            {
                AfterMapChoose();
            }
            else if ( r.code == 1250 )
            {
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELLVL);
            }
            break;

        case NETSCREEN_INSESSION:
            if ( r.code == 1200 )
            {
                if ( isHost )
                {
                    std::string v425;
                    std::string v425_1;

                    if ( p_YW->_netDriver->GetPlayerCount() <= 1 )
                    {
                        ShowConfirmDialog(2, Locale::Text::Advanced(Locale::ADV_WANTSTART)
                                    , Locale::Text::Advanced(Locale::ADV_NETALONE), 0);
                    }
                    else
                    {
                        sub_46DC1C();
                    }
                }
            }
            else if ( r.code == 1203 )
            {
                if ( isHost )
                {
                    netSel = -1;
                    network_listvw.firstShownEntries = 0;
                    msgBuffers.clear();
                    lastSender.clear();
                    netName = "";
                    netSelMode = NETSCREEN_CHOOSE_MAP;
                }
            }
            else if ( r.code == 1208 )
            {
                uamessage_ready rdyMsg;

                rdyStart = true;
                
                int myIndex = p_YW->_netDriver->GetMyIndex();
                
                if (myIndex >= 0)
                    lobbyPlayers[myIndex].Ready = true;

                rdyMsg.msgID = UAMSG_READY;
                rdyMsg.owner = 0;
                rdyMsg.rdy = 1;

                p_YW->NetBroadcastMessage(&rdyMsg, sizeof(rdyMsg), true);

                p_YW->_netDriver->FlushBroadcastBuffer();
            }
            else if ( r.code == 1209 )
            {
                uamessage_ready rdyMsg;

                rdyStart = false;
                
                int myIndex = p_YW->_netDriver->GetMyIndex();
                
                if (myIndex >= 0)
                    lobbyPlayers[myIndex].Ready = false;

                rdyMsg.msgID = UAMSG_READY;
                rdyMsg.owner = 0;
                rdyMsg.rdy = 0;

                p_YW->NetBroadcastMessage(&rdyMsg, sizeof(rdyMsg), true);

                p_YW->_netDriver->FlushBroadcastBuffer();
            }
            else if ( r.code == 1210 )
            {
//                if ( str17_NOT_FALSE )
//                {
//                    windd_dlgBox v316;
//                    memset(&v316, 0, sizeof(windd_dlgBox));
//
//                    v316.title = get_lang_string(422, "ENTER MESSAGE");
//                    v316.ok = get_lang_string(2, "OK");
//                    v316.cancel = get_lang_string(3, "CANCEL");
//                    v316.startText = netName;
//                    v316.timer_func = NULL;
//                    v316.maxLen = 64;
//
//                    windd->windd_func322(&v316);
//
//                    if ( v316.result )
//                    {
//                        strncpy(netName, v316.result, 64);
//                        netName[63] = 0;
//                    }
//                }

                if ( !netName.empty() )
                {
                    uamessage_message msgMsg;
                    msgMsg.msgID = UAMSG_MESSAGE;
                    msgMsg.owner = 0;

                    strncpy(msgMsg.message, netName.c_str(), 64);

                    p_YW->NetBroadcastMessage(&msgMsg, sizeof(msgMsg), true);

                    sub_4D0C24(p_YW, netPlayerName, msgMsg.message);

                    netName = "";
                    netNameCurPos = 0;

                    int v223 = strtol(msgMsg.message, NULL, 0);
                    if ( v223 > 0 )
                        sub_4D9550(p_YW, v223);
                }
            }
            else if ( r.code == 1250 )
            {
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSTRTSCR);
            }
            break;
        default:
            break;
        }
    }

    if ( EnvMode == ENVMODE_NETPLAY )
    {
        int a4 = network_button->getBTN_y();

        network_listvw.y = netListY + a4;

        network_listvw.InputHandle(p_YW, Input);

        if ( (network_listvw.listFlags & GuiList::GLIST_FLAG_IN_SELECT) || Input->KbdLastHit == Input::KC_UP || Input->KbdLastHit == Input::KC_DOWN )
        {
            netSel = network_listvw.selectedEntry;

            switch ( netSelMode )
            {
            case NETSCREEN_MODE_SELECT:
            case NETSCREEN_SESSION_SELECT:
                nInputMode = 0;
                break;
            case NETSCREEN_CHOOSE_MAP:
            {
                uint32_t playerCount = p_YW->_netDriver->GetPlayerCount();

                int filteredID = 0;

                for (const UserData::TMapDescription &desc : mapDescriptions)
                {
                    if ( playerCount <= 1 || playerCount <= p_YW->_globalMapRegions.MapRegions.at( desc.id ).RoboCount)
                    {
                        if ( filteredID == netSel )
                        {
                            netLevelName = desc.pstring;
                            netLevelID = desc.id;
                            break;
                        }

                        filteredID++;
                    }
                }
            }
            break;

            default:
                break;
            }

            netNameCurPos = netName.size();
        }

        network_listvw.Formate(p_YW);
    }

    if ( EnvMode == ENVMODE_NETPLAY )
    {
        if ( Input->KbdLastHit != Input::KC_NONE || Input->chr || Input->HotKeyID >= 0 )
        {
            const bool shortcut = Input::Engine.GetKeyState(Input::KC_CTRL) || (SDL_GetModState() & KMOD_GUI);
            const bool paste = shortcut && Input->KbdLastHit == Input::KC_V && netSelMode == NETSCREEN_ENTER_IP;
            const bool copy = shortcut && Input->KbdLastHit == Input::KC_C && netSelMode == NETSCREEN_INSESSION &&
                              CoopPage::Versus::Active();
            if ( copy ) CoopPage::Versus::Copy();
            if ( nInputMode && !copy && !paste && !CoopPage::Versus::Busy() )
            {
                uint32_t v233;

                if ( netSelMode == NETSCREEN_ENTER_NAME )
                    v233 = 32;
                else
                    v233 = 38;

                if ( netName.size() < v233 )
                {
                    if ( Input->chr > ' ' && Input->chr != '*' )
                    {
                        if (netNameCurPos <= (int)netName.size())
                        {
                            netName.insert(netNameCurPos, 1, Input->chr);
                            netNameCurPos++;
                        }                           
                    }
                }

                if ( Input->KbdLastHit == Input::KC_BACKSPACE && netNameCurPos > 0 )
                {
                    if (netNameCurPos > 0 && (int)netName.size() >= netNameCurPos)
                    {
                        netName.erase(netNameCurPos - 1, 1);                        
                        netNameCurPos--;
                    }
                }
                else if ( Input->KbdLastHit == Input::KC_LEFT )
                {
                    if ( netNameCurPos > 0 )
                        netNameCurPos--;
                }
                else if ( Input->KbdLastHit == Input::KC_RIGHT )
                {
                    if ( netNameCurPos < (int)netName.size() )
                        netNameCurPos++;
                }
                else if ( Input->KbdLastHit == Input::KC_DELETE && netNameCurPos < (int)netName.size() )
                {
                    if ( netNameCurPos < (int)netName.size() )
                        netName.erase(netNameCurPos, 1);
                }
            }

            if ( Input->KbdLastHit == Input::KC_RETURN )
            {
                switch ( netSelMode )
                {
                case NETSCREEN_MODE_SELECT:
                    yw_NetOKProvider();
                    break;

                case NETSCREEN_SESSION_SELECT:
                    if ( network_listvw.numEntries )
                    {
                        yw_JoinNetGame();
                    }
                    else
                    {
                        isHost = true;
                        netSel = -1;
                        netSelMode = NETSCREEN_CHOOSE_MAP;
                        network_listvw.firstShownEntries = 0;
                    }
                    break;

                case NETSCREEN_ENTER_NAME:
                    if ( !netName.empty() )
                    {
                        netPlayerName = netName;
                        netName = "";

                        p_YW->_netDriver->SetWantedName(netPlayerName);
                        switch ( p_YW->_netDriver->GetMode() )
                        {
                            case 1:
                                isHost = true;
                                netSel = -1;
                                network_listvw.firstShownEntries = 0;
                                netSelMode = NETSCREEN_CHOOSE_MAP;
                                p_YW->GuiWinOpen( &network_listvw );
                                break;

                            case 2:
                            {
                                netSelMode = NETSCREEN_ENTER_IP;
                                netName = "";
                                netNameCurPos = 0;
                            }
                                break;

                            default:
                                break;
                        }
                    }
                    break;
                
                case NETSCREEN_ENTER_IP:
                    {
                        if ( CoopPage::Versus::Active() )
                        {
                            CoopPage::Versus::Join(p_YW, netName);
                            break;
                        }
                        if ( !netName.empty() )
                        {
                            std::string ip = netName;
                            netName = "";
                            ConnectToServer(ip);
                        }
                        else
                        {
                            netName = "127.0.0.1";
                            netNameCurPos = netName.size();
                        }
                    }
                    break;

                case NETSCREEN_CHOOSE_MAP:
                    AfterMapChoose();
                    break;
                case NETSCREEN_INSESSION:
                    if ( !netName.empty() )
                    {
                        uamessage_message msgMsg;
                        msgMsg.msgID = UAMSG_MESSAGE;
                        msgMsg.owner = 0;

                        strncpy(msgMsg.message, netName.c_str(), 64);

                        p_YW->NetBroadcastMessage(&msgMsg, sizeof(msgMsg), true);

                        sub_4D0C24(p_YW, netPlayerName, msgMsg.message);
                        netName.clear();
                        netNameCurPos = 0;

                        int v271 = strtol(msgMsg.message, NULL, 0);
                        if ( v271 > 0 )
                            sub_4D9550(p_YW, v271);
                    }
                    break;
                default:
                    break;
                }
            }
            else if ( Input->KbdLastHit == Input::KC_ESCAPE )
            {
                ExitFromNetworkToMain();
            }

            if ( Input->HotKeyID == 43 && !nInputMode )
            {
                switch ( netSelMode )
                {
                case NETSCREEN_MODE_SELECT:
                    p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELPROV);
                    break;
                case NETSCREEN_SESSION_SELECT:
                    p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELSESS);
                    break;
                case NETSCREEN_ENTER_NAME:
                    p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETNAME);
                    break;
                case NETSCREEN_CHOOSE_MAP:
                    p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELLVL);
                    break;
                case NETSCREEN_INSESSION:
                    p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSTRTSCR);
                    break;
                default:
                    break;
                }
            }
            
            if ( paste && !CoopPage::Versus::Busy() )
            {
                if ( char *text = SDL_GetClipboardText() )
                {
                    const std::string value = CoopPage::Versus::Active() ? Meet::Display(Meet::Code(text)) : std::string(text);
                    if ( !value.empty() && value.size() <= 38 && value.find_first_of("\r\n\t") == std::string::npos )
                    {
                        netName = value;
                        netNameCurPos = netName.size();
                    }
                    SDL_free(text);
                }
            }

            if ( netSel != -1 ){
                network_listvw.PosOnSelected(netSel);
            }

            Input->KbdLastHit = Input::KC_NONE;
        }
    }

    if ( isHost )
    {
        if ( netSelMode == NETSCREEN_INSESSION && envAction.action != EnvAction::ACTION_NETPLAY )
        {
            // the places: the map's stations; a shared station's session has its four seats (src/net_seats.h)
            const int places = g_netShared.Host() ? NetSeats::kSeats : p_YW->_globalMapRegions.MapRegions[ netLevelID ].RoboCount;
            if ( (int)p_YW->_netDriver->GetPlayerCount() < places )
            {
                if ( blocked )
                {
                    int v357 = 0;
                    p_YW->_netDriver->LockSession(&v357);

                    blocked = false;
                }
            }
            else if ( !blocked )
            {
                int v357 = NC_STACK_windp::LOCK_FULL;   // every place taken: a late joiner is told "full"
                p_YW->_netDriver->LockSession(&v357);

                blocked = true;
            }
        }
    }

    v410.butID = 1201;
    network_button->Enable(&v410);

    v410.butID = 1205;
    network_button->Disable(&v410);

    v410.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SESSTION;
    network_button->Disable(&v410);

    v410.butID = 1203;
    network_button->Enable(&v410);

    v410.butID = 1225;
    network_button->Disable(&v410);

    v410.butID = 1226;
    network_button->Disable(&v410);

    v410.butID = 1227;
    network_button->Disable(&v410);

    network_button->SetText(1201, Locale::Text::Common(Locale::CMN_OK));
    v410.butID = ReportBox::kFeedbackButton;
    if ( ReportBox::CanShow(p_YW) )
    {
        network_button->Enable(&v410);
        network_button->SetText(ReportBox::kFeedbackButton, CoopPage::JoinFeedback(p_YW).empty()
            ? ReportBox::MenuLabel(p_YW) : Locale::Text::Advanced(Locale::ADV_FB_PROBLEM));
    }
    else
        network_button->Disable(&v410);

    v410.butID = 1220;
    network_button->Disable(&v410);

    v410.butID = 1206;
    network_button->Disable(&v410);

    v410.butID = 1207;
    network_button->Disable(&v410);

    v410.butID = 1208;
    network_button->Disable(&v410);

    v410.butID = 1209;
    network_button->Disable(&v410);

    v410.butID = 1219;
    network_button->Disable(&v410);

    v410.butID = 1221;
    network_button->Disable(&v410);

    v410.field_4 = 0;
    v410.butID = 1210;
    network_button->Disable(&v410);

    v410.butID = 1211;
    network_button->Disable(&v410);

    v410.butID = 1212;
    network_button->Disable(&v410);

    v410.butID = 1213;
    network_button->Disable(&v410);

    v410.butID = 1214;
    network_button->Disable(&v410);

    v410.butID = 1215;
    network_button->Disable(&v410);

    v410.butID = 1216;
    network_button->Disable(&v410);

    v410.butID = 1217;
    network_button->Disable(&v410);

    if ( (netSelMode != NETSCREEN_SESSION_SELECT || p_YW->_netDriver->GetProvType() != 3)
            && (netSelMode != NETSCREEN_SESSION_SELECT || modemAskSession != 1 || p_YW->_netDriver->GetProvType() != 4)
            && netSelMode != NETSCREEN_MODE_SELECT )
    {
        v410.butID = 1228;
        network_button->Disable(&v410);
    }
    else
    {
        std::string v280;

        if ( netSelMode != NETSCREEN_MODE_SELECT )
        {
            v280 = Locale::Text::Advanced(Locale::ADV_REFRESHSESS);
        }
        else
        {
            if ( !p_YW->_netTcpAddress.empty() )
            {
                v280 = fmt::sprintf("%s  %s",  Locale::Text::Advanced(Locale::ADV_YOURIP) , p_YW->_netTcpAddress);
            }
            else
                v280 = " ";
        }

        network_button->SetText(1228, v280);

        v410.butID = 1228;
        network_button->Enable(&v410);
    }

    if ( !nInputMode && (netSelMode != NETSCREEN_ENTER_NAME || netSelMode != NETSCREEN_ENTER_IP) )
    {
        v410.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX;
        network_button->Disable(&v410);
    }
    else
    {
        v410.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX;
        network_button->Enable(&v410);

        v393.xpos = -1;
        v393.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX;

        if ( netSelMode == NETSCREEN_ENTER_NAME || netSelMode == NETSCREEN_ENTER_IP)
        {
            v393.width = dword_5A50B6;
            v393.ypos = 3 * (vertMenuSpace + p_YW->_fontH);
        }
        else
        {
            v393.width = dword_5A50B6 * 0.8;
            v393.ypos = 14 * (vertMenuSpace + p_YW->_fontH);
        }

        network_button->setXYWidth(&v393);

        std::string tmp = netSelMode == NETSCREEN_ENTER_IP && CoopPage::Versus::Active() ?
                          CoopPage::Versus::Shown(netName) : netName;
        if (tmp.size() >= (size_t)netNameCurPos)
            tmp.insert(netNameCurPos, 1, '_');
        
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX, tmp);
    }

    v393.xpos = -1;
    v393.width = -1;
    v393.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SESSTION;

    if ( netSelMode == 2 )
    {
        v393.ypos = 4 * (vertMenuSpace + p_YW->_fontH);
    }
    else
    {
        v393.ypos = (vertMenuSpace + p_YW->_fontH) * 15.2;
    }

    network_button->setXYWidth(&v393);

    switch ( netSelMode )
    {
    case NETSCREEN_MODE_SELECT:
        v410.field_4 = 0;
        v410.butID = 1205;

        network_button->Disable(&v410);

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, CoopPage::Versus::Available() ? Locale::Text::Advanced(Locale::ADV_VS_TITLE) : Locale::Text::Netdlg(Locale::NETDLG_SELPROV));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, CoopPage::Versus::Available() ? Locale::Text::Advanced(Locale::ADV_VS_STATIONS) : Locale::Text::Netdlg(Locale::NETDLG_TXT2));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2,
            Locale::Text::Advanced(CoopPage::Versus::Available() && netSel < 2 ? Locale::ADV_VS_HELPER : Locale::ADV_VS_IP_HINT));
        break;

    case NETSCREEN_SESSION_SELECT:
    {
        if ( p_YW->_netDriver->GetProvType() != 4 || !modemAskSession )
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SESSTION, Locale::Text::Netdlg(Locale::NETDLG_NEW));

            v410.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SESSTION;
            network_button->Enable(&v410);
        }

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_SELSESS));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_TXT5));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_TXT6));

        windp_getNameMsg msg;
        msg.id = 0;

        if ( p_YW->_netDriver->GetSessionName(&msg) )
        {
            network_button->SetText(1201, Locale::Text::Netdlg(Locale::NETDLG_JOIN));
        }
        else if ( p_YW->_netDriver->GetProvType() != 4 || modemAskSession )
        {
            v410.butID = 1201;
            network_button->Disable(&v410);
        }
        else
        {
            network_button->SetText(1201, Locale::Text::Netdlg(Locale::NETDLG_CONNECT));
        }
    }
    break;

    case NETSCREEN_ENTER_NAME:
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_ENTERPL));
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_TXT11));
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_TXT12));
        break;

    case NETSCREEN_ENTER_IP:
    {
        if ( CoopPage::Versus::Active() )
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, CoopPage::Versus::Title());
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, CoopPage::Versus::Hint());
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, CoopPage::Versus::Detail());
            break;
        }
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Advanced(Locale::ADV_VS_DIRECT));
        // after a refused or unanswered join: why, in place of the two description lines
        std::string l1, l2;
        if ( p_YW->_netDriver->LastRefusal() == NetJoin::REFUSE_SECRET && CoopPage::Versus::Available() )
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Advanced(Locale::ADV_NET_REFUSED_SECRET));
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Advanced(Locale::ADV_VS_JOIN));
        }
        else if ( yw_NetRefusalLines(p_YW->_netDriver, &l1, &l2) )
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, l1);
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, l2);
        }
        else
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Advanced(Locale::ADV_FIELD_ADDRESS));
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Advanced(Locale::ADV_VS_IP_HINT));
        }
        break;
    }

    case NETSCREEN_CHOOSE_MAP:
        if ( remoteMode )
        {
            v410.butID = 1205;
            network_button->Disable(&v410);
        }

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_SELLVL));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_TXT8));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_TXT9));
        break;

    case NETSCREEN_INSESSION:
        v410.butID = 1225;
        network_button->Enable(&v410);

        network_button->SetText(1225, Locale::Text::Netdlg(Locale::NETDLG_SEND));

        v410.butID = 1226;
        network_button->Enable(&v410);

        v410.butID = 1227;
        network_button->Enable(&v410);

        if ( netLevelID )
            network_button->SetText(1226, netLevelName);
        else
            network_button->SetText(1226, " ");

        if ( isHost )
        {  // Change map 
            v410.butID = 1205;
            //network_button->show(&v410);
        }

        if ( rdyStart )
        {
            if ( !isHost )
            {
                v410.butID = 1205;
                network_button->Disable(&v410);
            }
        }

        v410.butID = 1220;
        network_button->Enable(&v410);

        if ( netLevelID > 0 && netLevelID < 256 )
        {

            if ( !isHost && rdyStart )
            {
                v410.butID = 1220;
                network_button->Disable(&v410);
            }
            else
            {
                v410.butID = 1206;
                if ( p_YW->_globalMapRegions.MapRegions[ netLevelID ].IsFraction(World::OWNER_RESIST) )
                    network_button->Enable(&v410);
                else
                    network_button->Disable(&v410);

                v410.butID = 1207;
                if ( p_YW->_globalMapRegions.MapRegions[ netLevelID ].IsFraction(World::OWNER_GHOR) )
                    network_button->Enable(&v410);
                else
                    network_button->Disable(&v410);

                v410.butID = 1208;
                if ( p_YW->_globalMapRegions.MapRegions[ netLevelID ].IsFraction(World::OWNER_MYKO) )
                    network_button->Enable(&v410);
                else
                    network_button->Disable(&v410);

                v410.butID = 1209;
                if ( p_YW->_globalMapRegions.MapRegions[ netLevelID ].IsFraction(World::OWNER_TAER) )
                    network_button->Enable(&v410);
                else
                    network_button->Disable(&v410);
            }

            v408.butID = 0;

            switch ( SelectedFraction )
            {
            case World::OWNER_RESIST_BIT:
                v408.butID = 1206;
                break;
            case World::OWNER_GHOR_BIT:
                v408.butID = 1207;
                break;
                case World::OWNER_MYKO_BIT:
                v408.butID = 1208;
                break;
            case World::OWNER_TAER_BIT:
                v408.butID = 1209;
                break;
                
            default:
                break;
            }

            if ( v408.butID )
            {
                v408.field_4 = 1;
                network_button->SetState(&v408);
            }

            int FractionErrorMask = 0;

            netGameCanStart = true;
            isWelcmd = true;

            // First of all if fraction not allowed - fill 
            if ( !p_YW->_globalMapRegions.MapRegions[netLevelID].IsFraction(World::OWNER_RESIST) )
                FractionErrorMask |= World::OWNER_RESIST_BIT;

            if ( !p_YW->_globalMapRegions.MapRegions[netLevelID].IsFraction(World::OWNER_GHOR) )
                FractionErrorMask |= World::OWNER_GHOR_BIT;

            if ( !p_YW->_globalMapRegions.MapRegions[netLevelID].IsFraction(World::OWNER_MYKO) )
                FractionErrorMask |= World::OWNER_MYKO_BIT;

            if ( !p_YW->_globalMapRegions.MapRegions[netLevelID].IsFraction(World::OWNER_TAER) )
                FractionErrorMask |= World::OWNER_TAER_BIT;

            // which lobby slot holds each faction; -1 = nobody yet (0 is the host's slot, so not 0). A faction
            // the map does not allow is never assigned: its conflict then marks only the player who chose it.
            int FractionPlID[World::CVFractionsCount];
            for (int &slot : FractionPlID)
                slot = -1;
            auto markHolder = [&](int faction) {
                const int slot = FractionPlID[faction];
                if ( slot >= 0 && slot < (int)lobbyPlayers.size() )
                    lobbyPlayers[slot].IsTrouble = true;
            };

            for ( TDPPlayerData &p : p_YW->_netDriver->GetPlayersData() )
            {
                int fraction;

                if ( p.IsItMe() )
                    fraction = SelectedFraction;
                else
                    fraction = lobbyPlayers[p.Index].NetFraction;

                if ( fraction & FractionErrorMask )
                {
                    lobbyPlayers[p.Index].IsTrouble = true;
                    netGameCanStart = false;

                    switch ( fraction )
                    {
                    case World::OWNER_RESIST_BIT:
                        markHolder(World::OWNER_RESIST);
                        break;
                    case World::OWNER_GHOR_BIT:
                        markHolder(World::OWNER_GHOR);
                        break;
                    case World::OWNER_MYKO_BIT:
                        markHolder(World::OWNER_MYKO);
                        break;
                    case World::OWNER_TAER_BIT:
                        markHolder(World::OWNER_TAER);
                        break;
                    default:
                        break;
                    }
                }
                else
                {
                    lobbyPlayers[p.Index].IsTrouble = false;

                    switch ( fraction )
                    {
                    case World::OWNER_RESIST_BIT:
                        FractionPlID[World::OWNER_RESIST] = p.Index;
                        break;
                    case World::OWNER_GHOR_BIT:
                        FractionPlID[World::OWNER_GHOR] = p.Index;
                        break;
                    case World::OWNER_MYKO_BIT:
                        FractionPlID[World::OWNER_MYKO] = p.Index;
                        break;
                    case World::OWNER_TAER_BIT:
                        FractionPlID[World::OWNER_TAER] = p.Index;
                        break;
                    default:
                        break;
                    }

                }
                
                FractionErrorMask |= fraction;
            }
        }

        for ( TDPPlayerData &p : p_YW->_netDriver->GetPlayersData() )
        {
            if ( !p.IsItMe() )
            {
                if ( !lobbyPlayers[p.Index].Ready )
                    netGameCanStart = false;

                if ( !lobbyPlayers[p.Index].Welcomed )
                    isWelcmd = false;
            }
        }

        if ( isHost )
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, CoopPage::Versus::Active() ? CoopPage::Versus::Title() : Locale::Text::Netdlg(Locale::NETDLG_STARTOR));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, CoopPage::Versus::Active() ? CoopPage::Versus::Hint() : Locale::Text::Netdlg(Locale::NETDLG_TXT14));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, CoopPage::Versus::Active() ? Locale::Text::Advanced(Locale::ADV_VS_STATIONS) : Locale::Text::Netdlg(Locale::NETDLG_TXT15));

            network_button->SetText(1201, Locale::Text::Netdlg(Locale::NETDLG_START));

            if ( !netGameCanStart )
            {
                v410.field_4 = 0;
                v410.butID = 1201;
                network_button->Disable(&v410);
            }
        }
        else
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_WAITOR));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_TXT17));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_TXT18));

            if ( isWelcmd )
            {
                v410.butID = 1219;
                network_button->Enable(&v410);

                v410.butID = 1221;
                network_button->Enable(&v410);
            }

            v410.butID = 1201;
            network_button->Disable(&v410);
        }
        v410.butID = 1210;
        network_button->Enable(&v410);

        v410.butID = 1211;
        network_button->Enable(&v410);

        v410.butID = 1212;
        network_button->Enable(&v410);

        v410.butID = 1213;
        network_button->Enable(&v410);

        v410.butID = 1214;
        network_button->Enable(&v410);

        v410.butID = 1215;
        network_button->Enable(&v410);

        v410.butID = 1216;
        network_button->Enable(&v410);

        v410.butID = 1217;
        network_button->Enable(&v410);

        for (size_t i = 0; i < World::CVMaxNetPlayers; i++)
        {
            int v370 = 0;
            TDPPlayerData pData;
            bool v304 = p_YW->_netDriver->GetPlayerData(i, &pData);

            std::string name = " ";
            int btID = 0;

            switch ( i )
            {
            case 0:
                v370 = 1214;
                btID = 1210;
                if ( v304 )
                    name = pData.name;
                break;

            case 1:
                v370 = 1215;
                btID = 1211;
                if ( v304 )
                    name = pData.name;
                break;

            case 2:
                v370 = 1216;
                btID = 1212;
                if ( v304 )
                    name = pData.name;
                break;

            case 3:
                v370 = 1217;
                btID = 1213;
                if ( v304 )
                    name = pData.name;
                break;

            default:
                break;
            }

            network_button->SetText(btID, name);

            std::string v339("     "); // 5 spaces
            
            if ( v304 )
            {
                int v305;

                if ( pData.IsItMe() )
                {
                    v305 = SelectedFraction;
                }
                else
                {
                    v305 = lobbyPlayers[pData.Index].NetFraction;
                }

                switch ( v305 )
                {
                case World::OWNER_RESIST_BIT:
                    v339[0] = 'P';
                    break;
                case World::OWNER_GHOR_BIT:
                    v339[0] = 'R';
                    break;
                case World::OWNER_MYKO_BIT:
                    v339[0] = 'T';
                    break;
                case World::OWNER_TAER_BIT:
                    v339[0] = 'V';
                    break;
                default:
                    break;
                }
                if ( lobbyPlayers[pData.Index].IsTrouble && ((GlobalTime / 300) & 1) )
                    v339[1] = 'f';

                if ( lobbyPlayers[pData.Index].Ready )
                    v339[2] = 'h';
            }

            network_button->SetText(v370, v339);
        }
        break;

    default:
        break;
    }

}

bool UserData::LoadSample(int sampleID, const std::string &file)
{
    std::string rsrc = Common::Env.SetPrefix("rsrc", "data:");

    NC_STACK_wav *wav = Nucleus::CInit<NC_STACK_wav>({{NC_STACK_rsrc::RSRC_ATT_NAME, std::string(file)}});
    if ( !wav )
        return false;

    samples1[sampleID] = wav;
    samples1_info.Sounds[sampleID].PSample = wav->GetSampleData();

    if (sampleID == World::SOUND_ID_VOLUME ||
        sampleID == World::SOUND_ID_SLIDER ||
        sampleID == World::SOUND_ID_TEXTAPPEAR ||
        sampleID == World::SOUND_ID_TIMERCOUNT)
        samples1_info.Sounds[sampleID].SetLoop(true);

    Common::Env.SetPrefix("rsrc", rsrc);
    return true;
}

bool UserData::SaveBuildProtoState()
{
    return p_YW->SaveSettings(this, "settings.tmp", (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER));
}

bool UserData::SaveSettings()
{
    // nothing of the profile (nor the start-up profile name) while a co-op session's state is not sound (coop_page.h)
    if ( !CoopPage::ProfileWriteAllowed("user.txt") )
    {
        SaveSafety::NoteFailure("user.txt", SDL_GetTicks());
        return false;
    }
    bool ok = p_YW->SaveSettings(this, fmt::sprintf("%s/user.txt", UserName), World::SDF_ALL);

    // the profile the game starts with next time: a failure here is shown too (not after start-up fell back from a
    // default profile it could not read: that one stays the default, start_profile.h)
    if ( !KeepStartDefault && !uaReplaceFile("env:user.def", UserName) )
    {
        SaveSafety::NoteFailure("env:user.def", SDL_GetTicks());
        ok = false;
    }
    return ok;
}

bool UserData::ShellSoundsLoad()
{
    ScriptParser::HandlersList hndls {
        new World::Parsers::ShellSoundParser(this),
        new World::Parsers::ShellTracksParser(this),
    };

    return ScriptParser::ParseFile("env:world.ini", hndls, 0) || ScriptParser::ParseFile("data:world.ini", hndls, 0);
}

int UserData::InputIndexFromConfig(uint32_t type, uint32_t index)
{
    static const std::array<int, 5> BUTTON
    {
        World::INPUT_BIND_FIRE,       World::INPUT_BIND_CAMFIRE,
        World::INPUT_BIND_GUN,        World::INPUT_BIND_BRAKE,
        World::INPUT_BIND_WAPOINT
    };

    static const std::array<int, 6> SLIDER
    {
        World::INPUT_BIND_FLY_DIR,    World::INPUT_BIND_FLY_HEIGHT,
        World::INPUT_BIND_FLY_SPEED,  World::INPUT_BIND_DRIVE_DIR,
        World::INPUT_BIND_DRIVE_SPEED,World::INPUT_BIND_GUN_HEIGHT,
    };

    static const std::array<int, 53> HOTKEY
    {
        World::INPUT_BIND_ORDER,      World::INPUT_BIND_ATTACK,
        World::INPUT_BIND_NEW,        World::INPUT_BIND_ADD,
        World::INPUT_BIND_CONTROL,    -1,
        -1,                           World::INPUT_BIND_AUTOPILOT,
        World::INPUT_BIND_MAP,        World::INPUT_BIND_SQ_MANAGE,

        // 10
        World::INPUT_BIND_LANDLAYER,  World::INPUT_BIND_OWNER,
        World::INPUT_BIND_HEIGHT,     -1,
        World::INPUT_BIND_LOCKVIEW,   -1,
        World::INPUT_BIND_ZOOMIN,     World::INPUT_BIND_ZOOMOUT,
        World::INPUT_BIND_MINIMAP,    -1,

        // 20
        World::INPUT_BIND_NEXT_COMM,  World::INPUT_BIND_TO_HOST,
        World::INPUT_BIND_NEXT_UNIT,  World::INPUT_BIND_TO_COMM,
        World::INPUT_BIND_QUIT,       World::INPUT_BIND_HUD,
        -1,                           World::INPUT_BIND_LOG_WND,
        -1,                           -1,

        // 30
        -1,                           World::INPUT_BIND_LAST_MSG,
        World::INPUT_BIND_PAUSE,      -1,
        -1,                           -1,
        -1,                           World::INPUT_BIND_TO_ALL,
        World::INPUT_BIND_AGGR_1,     World::INPUT_BIND_AGGR_2,

        // 40
        World::INPUT_BIND_AGGR_3,     World::INPUT_BIND_AGGR_4,
        World::INPUT_BIND_AGGR_5,     World::INPUT_BIND_HELP,
        World::INPUT_BIND_LAST_SEAT,  World::INPUT_BIND_SET_COMM,
        World::INPUT_BIND_ANALYZER,   World::INPUT_BIND_REPORT,

        // 48: the allied station's keys (src/ally_keys.h)
        World::INPUT_BIND_ALLY_HELP,  World::INPUT_BIND_ALLY_ATTACK,
        World::INPUT_BIND_ALLY_HOLD,  World::INPUT_BIND_ALLY_TALK,

        // 52: the co-op ping (src/coop_ping.h)
        World::INPUT_BIND_COOP_PING
    };

    if ( type == World::INPUT_BIND_TYPE_BUTTON && index < BUTTON.size())
        return BUTTON[index];
    else if ( type == World::INPUT_BIND_TYPE_SLIDER && index < SLIDER.size() )
        return SLIDER[index];
    else if ( type == World::INPUT_BIND_TYPE_HOTKEY && index < HOTKEY.size() )
        return HOTKEY[index];
    return -1;
}

bool UserData::IsHasSGM(const std::string &username, int id)
{
    return IsLoadableSave( fmt::sprintf("save:%s/%d.sgm", username, id) );
}

bool UserData::IsLoadableSave(const std::string &path)
{
    if ( !uaFileExist(path) )
        return false;
    FSMgr::FileHandle *f = uaOpenFileAlloc(path, "rb");
    if ( !f )
        return false;
    std::string text;
    char buf[16384];
    size_t n;
    while ( (n = f->read(buf, sizeof(buf))) > 0 && text.size() < 64 * 1024 * 1024 )
        text.append(buf, n);
    delete f;
    if ( SaveImport::SaveFileLevel(text) < 1 )
    {
        ypa_log_out("%s is not a save the game can load (damaged or empty); it is not offered\n", path.c_str());
        return false;
    }
    return true;
}

// ---- CONTINUE on the title (src/continue_logic.h) ----
static ContinueLogic::Choice yw_ContinueDecide(UserData *u)
{
    static const int kTraining[] = {NewcomerLogic::kTraining1, NewcomerLogic::kTraining2, NewcomerLogic::kTraining3};
    std::vector<int> st;
    for (const TMapRegionInfo &m : u->p_YW->_globalMapRegions.MapRegions)
        st.push_back(m.Status);
    ContinueLogic::Facts f;
#ifdef __ANDROID__
    f.allowed = false;   // the Quest's title keeps its own layout
#else
    f.allowed = !GFX::Engine.VRMode() && !u->p_YW->_isNetGame;
#ifdef UA_VR_ENABLED
    f.allowed = f.allowed && !VR::Active();
#endif
#endif
    f.status = st.data();
    f.count = (int)st.size();
    f.training = kTraining;
    f.trainingCount = 3;
    const std::vector<unsigned char> &onMap = u->p_YW->CampaignMapLevels();
    if ( onMap.size() >= st.size() )
        f.onMap = onMap.data();
    return ContinueLogic::Decide(f);
}

void UserData::ContinueRefresh()
{
    const ContinueLogic::Choice c = yw_ContinueDecide(this);
    std::string caption;
    if ( c.shown )
    {
        caption = Locale::Text::Advanced(Locale::ADV_CONTINUE_MAP);
        if ( c.mission > 0 )
        {
            const std::string f = Locale::Text::Advanced(Locale::ADV_CONTINUE_MAP_MISSION);
            const size_t at = f.find("%s");
            caption = at == std::string::npos ? f : f.substr(0, at) + p_YW->GetLevelName(c.mission) + f.substr(at + 2);
        }
    }
    printf("[SEQ] continue: profile %s: %s, mission %d\n", UserName.c_str(), c.shown ? "shown" : "not shown", c.mission);
    fflush(stdout);
    // nothing to show and nothing shown (button and picture): the title is left exactly as it was built (also every
    // VR / Quest title)
    if ( caption.empty() && !titleContinueShown && !HDTex::TitleContinueRows() )
        return;
    p_YW->TitleSetContinue(caption);
    if ( !caption.empty() )
    {
        printf("[SEQ] continue: caption \"%s\"\n", caption.c_str());
        fflush(stdout);
    }
}

// CONTINUE pressed: the campaign map, exactly as the single-player entry opens it, with the chosen open mission held as
// the map's selection (continue_logic.h MapSelection). Nothing is loaded, read or written.
void UserData::ContinuePressed()
{
    const ContinueLogic::Choice c = yw_ContinueDecide(this);
    if ( !c.shown )
    {
        ContinueRefresh();   // the campaign changed under it (cannot happen on the title today): the title as it is now
        return;
    }
    sub_bar_button->ShowScreen();
    titel_button->HideScreen();
    EnvMode = ENVMODE_SINGLEPLAY;
    p_YW->_continueMapChoice = c.mission;
    p_YW->_continueChoicePointer = Common::Point(Input->ClickInf.move.ScreenPos.x, Input->ClickInf.move.ScreenPos.y);
    printf("[SEQ] continue: campaign map, mission %d chosen\n", c.mission);
    fflush(stdout);
}

bool UserData::IsHasRestartForLevel(const std::string &username, int id)
{
    return IsLoadableSave( fmt::sprintf("save:%s/%d.rst", username, id) );
}

