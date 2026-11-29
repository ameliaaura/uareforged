#ifndef LOCALE_STRID_H
#define LOCALE_STRID_H


namespace Locale {
    
enum LOCALE_BLOCK 
{   
    LBL_COMMON      = 0,
    LBL_HUDTXT      = 30,
    LBL_WINNAMES    = 50,
    LBL_TITLES      = 80,
    LBL_BRIEF       = 150,
    LBL_FEEDBACK    = 200,
    LBL_DIALOGS     = 300,
    LBL_NETDLG      = 400,
    LBL_INPUTS      = 500,
    LBL_YOUPLAY     = 600,
    LBL_GLOBMAP     = 640,
    LBL_WAITINGFOR  = 651,
    LBL_ADVICE      = 700,
    LBL_HELP        = 750,
    LBL_TIPS        = 800,
    LBL_KEYNAME     = 1000,
    LBL_VEHICLES    = 1200,
    LBL_BUILDINGS   = 1500,
    LBL_NETBUILDS   = 1700,
    LBL_LEVELNAMES  = 1800,
    LBL_MISSIONSTXT = 2100,
    LBL_ADVANCED    = 2400,
    LBL_TODS        = 2490  // up to 2512 (23 tips)
};    




enum CMN
{
    CMN_YES         = 0,
    CMN_NO          = 1,
    CMN_OK          = 2,
    CMN_CANCEL      = 3,
    CMN_LOAD        = 4,
    CMN_SAVE        = 5,
    CMN_WELCOME     = 6,
    CMN_EXITMISN    = 7,
    CMN_RESTART     = 8,
    CMN_CONTINUE    = 9,
    CMN_UNITDESTR   = 10,
    CMN_HSDESTR     = 11,
    CMN_MISNCONT    = 12,
    CMN_RESETDEF    = 13,
    CMN_PAUSED      = 14,
    CMN_FONT        = 15,
    CMN_SMALLFONT   = 16,
    CMN_SYSTEXTINPT = 17,
    CMN_BOMBNAME    = 18,
    CMN_WAVENAME    = 19,
    CMN_HELP        = 20,
    CMN_GAMENAME    = 21,
    
    CMN_MAX
};

enum HUDSTR
{
    HUDSTR_DMG  = 2,
    HUDSTR_RLD  = 3,
    HUDSTR_OK   = 4,
    HUDSTR_EGY  = 5,
    HUDSTR_AMR  = 6,
    
    HUDSTR_MAX
};

enum WINNAME
{
    WINNAME_MAP     = 0,
    WINNAME_FINDER  = 1,
    WINNAME_LOG     = 2,
    WINNAME_EXIT    = 3,
    
    WINNAME_MAX
};

enum TITLE
{
    TITLE_GAME     = 0,
    TITLE_NETWORK  = 1,
    TITLE_INPUT    = 3,
    TITLE_SETTINGS = 4,
    TITLE_PROFILE  = 5,
    TITLE_LOCALE   = 6,
    TITLE_HELP     = 7,
    TITLE_QUIT     = 8,
    
    TITLE_MAX
};

enum BRIEF
{
    BRIEF_YOU       = 0,
    BRIEF_PRIM      = 1,
    BRIEF_TECH      = 2,
    BRIEF_ENMYHS    = 3,
    BRIEF_ENMYFORCE = 4,
    BRIEF_OWNFORCES = 5,
    BRIEF_GATE      = 6,
    BRIEF_KEYSECT   = 7,
    BRIEF_TECH2     = 8,
    BRIEF_GATE2     = 9,
    BRIEF_PS        = 10,
    
    BRIEF_MAX
};

enum FEEDBACK
{
    FEEDBACK_SECTCONQ   = 2,
    FEEDBACK_FOUNDEHS   = 6,
    FEEDBACK_HSDESTR    = 11,
    FEEDBACK_OWNHSDESTR = 12,
    FEEDBACK_ENMYNEARHS = 13,
    FEEDBACK_REQSUP     = 18,
    FEEDBACK_TECHUP     = 21,
    FEEDBACK_ESECTENTER = 22,
    FEEDBACK_GATEOPEN   = 23,
    FEEDBACK_GATECLOSE  = 24,
    FEEDBACK_TECHDOWN   = 29,
    FEEDBACK_FLAKDESTR  = 31,
    FEEDBACK_RADARDESTR = 32,
    FEEDBACK_ATKPS      = 33,
    FEEDBACK_ATKFLAK    = 34,
    FEEDBACK_ATKRADAR   = 35,
    FEEDBACK_HSENERGY   = 40,
    FEEDBACK_BOMBACT    = 50,
    FEEDBACK_BOMBTRIG   = 51,
    FEEDBACK_BOMBFROZ   = 52,
    FEEDBACK_BOMBDEACT  = 53,
    FEEDBACK_WAVEACT    = 54,
    FEEDBACK_WAVETRIG   = 55,
    FEEDBACK_WAVEFROZ   = 56,
    FEEDBACK_WAVEDEACT  = 57,
    FEEDBACK_GATEFULL   = 58,
    FEEDBACK_GAMESAVED  = 59,
    
    FEEDBACK_MAX
};

enum DIALOGS
{
    DLG_I_JOYSTICK  = 5,
    DLG_I_FF        = 6,
    DLG_I_DELETE    = 7,
    DLG_I_UNK       = 8,
    DLG_I_TITLE     = 9,
    DLG_I_TXT2      = 10,
    DLG_I_TXT3      = 11,
    DLG_I_TXT4      = 12,
    
    DLG_S_FXVOL     = 21,
    DLG_S_INVERT    = 23,
    DLG_S_CDVOL     = 24,
    DLG_S_ENMYINDIC = 25,
    DLG_S_ENCDAUD   = 26,
    DLG_S_TITLE     = 27,
    DLG_S_TXT2      = 28,
    DLG_S_TXT3      = 29,
    DLG_S_TXT4      = 30,
    DLG_S_RES       = 40,
    DLG_S_RESCHANGE = 41,
    DLG_S_RESWARN   = 42,
    DLG_S_DESTRFX   = 43,
    DLG_S_FARVIEW   = 44,
    DLG_S_SKY       = 45,
    DLG_S_SWMOUSE   = 50,
    DLG_S_SEL3D     = 52,
    
    DLG_P_LOAD      = 60,
    DLG_P_SAVE      = 61,
    DLG_P_DELETE    = 62,
    DLG_P_NEW       = 63,
    DLG_P_UNNAMED   = 66,
    DLG_P_TITLE     = 67,
    DLG_P_TXT2      = 68,
    DLG_P_TXT3      = 69,
    DLG_P_TXT4      = 70,
    
    DLG_L_TITLE     = 95,
    DLG_L_TXT2      = 96,
    DLG_L_TXT3      = 97,
    DLG_L_TXT4      = 98,
    
    DLG_MAX
};

enum NETDLG
{
    NETDLG_NEXT     = 0,
    NETDLG_BACK     = 1,
    NETDLG_NEW      = 2,
    NETDLG_CANCEL   = 3,
    NETDLG_SEND     = 5,
    NETDLG_JOIN     = 6,
    NETDLG_START    = 7,
    NETDLG_READY    = 9,
    NETDLG_SELPROV  = 10,
    NETDLG_SELSESS  = 11,
    NETDLG_SELLVL   = 12,
    NETDLG_ENTERPL  = 13,
    NETDLG_STARTOR  = 14,
    NETDLG_WAITOR   = 15,
    NETDLG_CONNECT  = 21,
    NETDLG_SELRACE  = 24,
    NETDLG_TXT2     = 25,
    NETDLG_TXT3     = 26,
    NETDLG_TXT5     = 28,
    NETDLG_TXT6     = 29,
    NETDLG_TXT8     = 31,
    NETDLG_TXT9     = 32,
    NETDLG_TXT11    = 34,
    NETDLG_TXT12    = 35,
    NETDLG_TXT14    = 37,
    NETDLG_TXT15    = 38,
    NETDLG_TXT17    = 40,
    NETDLG_TXT18    = 41,

    NETDLG_MAX
};

enum INPUTS
{
    INPUTS_DRIVEDIR     = 0,
    INPUTS_DRIVESPD     = 1,
    INPUTS_FLYHGHT      = 2,
    INPUTS_FLYSPD       = 3,
    INPUTS_FLYDIR       = 4,
    INPUTS_STOP         = 5,
    INPUTS_FIRE         = 6,
    INPUTS_FIREVW       = 7,
    INPUTS_FIREGUN      = 8,
    INPUTS_GUNHGHT      = 11,
    INPUTS_ORDER        = 13,
    INPUTS_FIGHT        = 14,
    INPUTS_NEW          = 15,
    INPUTS_ADD          = 16,
    INPUTS_CONTROL      = 17,
    INPUTS_AUTOPILOT    = 20,
    INPUTS_MAP          = 21,
    INPUTS_FINDER       = 22,
    INPUTS_LANDSCAPE    = 23,
    INPUTS_OWNER        = 24,
    INPUTS_HEIGHT       = 25,
    INPUTS_LOCKVW       = 27,
    INPUTS_ZOOMIN       = 29,
    INPUTS_ZOOMOUT      = 30,
    INPUTS_MAPMINI      = 31,
    INPUTS_NEXTCOM      = 32,
    INPUTS_TOROBO       = 33,
    INPUTS_NEXTUNIT     = 34,
    INPUTS_TOCOMM       = 35,
    INPUTS_QUIT         = 36,
    INPUTS_LOGWIN       = 38,
    INPUTS_HEADUPDISP   = 41,
    INPUTS_JUMPLASTMSNG = 43,
    INPUTS_PAUSE        = 44,
    INPUTS_MSGTOALL     = 52,
    INPUTS_AGGR1        = 53,
    INPUTS_AGGR2        = 54,
    INPUTS_AGGR3        = 55,
    INPUTS_AGGR4        = 56,
    INPUTS_AGGR5        = 57,
    INPUTS_SELWAYPT     = 58,
    INPUTS_HELP         = 59,
    INPUTS_TOLASTOCCUP  = 60,
    INPUTS_MAKECOMM     = 61,
    INPUTS_ANALYZER     = 62,
    
    INPUTS_MAX
};

enum GLOBMAP
{
    GLOBMAP_REWIND  = 0,
    GLOBMAP_STEPFWD = 1,
    GLOBMAP_LOAD    = 2,
    GLOBMAP_START   = 3,
    GLOBMAP_GOBACK  = 4,
    
    GLOBMAP_MAX     
};

enum TIP
{
    TIP_NONE        = 0,
    
    TIP_GUI_GIVEORDERS      = 1,
    TIP_GUI_GOINTOGUNS      = 2,
    TIP_GUI_NEWSQUAD        = 3,
    TIP_GUI_ADDSQUAD        = 4,
    TIP_GUI_TAKECONTROL     = 5,
    TIP_GUI_BUILD           = 6,
    TIP_GUI_TELEPORT        = 7,
    TIP_GUI_MAPWND          = 8,
    TIP_GUI_FINDERWND       = 9,
    TIP_GUI_MSGWND          = 10,
    TIP_GUI_ENERGYWND       = 11,
    
    TIP_GUI_AGGR_0          = 12,
    TIP_GUI_AGGR_1          = 13,
    TIP_GUI_AGGR_2          = 14,
    TIP_GUI_AGGR_3          = 15,
    TIP_GUI_AGGR_4          = 16,
    
    TIP_GUI_GOTOHS          = 17,
    TIP_GUI_GOTOCMDR        = 18,
    TIP_GUI_NEXTUNIT        = 19,
    TIP_GUI_NEXTCMDR        = 20,
    
    TIP_GUI_PAUSECANCEL     = 21,
    
    TIP_MAP_DETAIL          = 22,
    TIP_MAP_OWNERS          = 23,
    TIP_MAP_EINFO           = 24,
    TIP_MAP_UNLOCK          = 25,
    TIP_MAP_LOCKVIEWER      = 26,
    TIP_MAP_LOCKSQUAD       = 27,
    TIP_MAP_ZOOMOUT         = 28,
    TIP_MAP_ZOOMIN          = 29,
    TIP_MAP_SIZE            = 30,
    
    TIP_FINDER_WAITORDER    = 31,
    TIP_FINDER_FIGHTING     = 32,
    TIP_FINDER_MOVE         = 33,
    TIP_FINDER_ESCAPE       = 34,
    
    TIP_ENERGY_RELOAD       = 35,
    TIP_ENERGY_MAIN         = 36,
    TIP_ENERGY_CREATION     = 37,
    TIP_ENERGY_BUILDING     = 38,
    TIP_ENERGY_TELEPORT     = 39,
    
    TIP_SEL_ANOTHERACT      = 40,
    TIP_SEL_DEFENSEGUN      = 41,
    TIP_SEL_VEHICLETYPE     = 42,
    TIP_SEL_BUILDTYPE       = 43,
    
    TIP_HUD_SHOWHIDE        = 44,
    TIP_CTRLASTSNDR         = 45,
    
    TIP_COUNTINSQUAD        = 46,
    TIP_ANALYZER            = 47,
    TIP_ONLINEHELP          = 48,
    
    TIP_DO_SELECT           = 64,
    TIP_DO_MOVE             = 65,
    TIP_DO_ATKSECTOR        = 66,
    TIP_DO_ATKVHCL          = 67,
    TIP_DO_NEWSQUAD         = 68,
    TIP_DO_ADDSQUAD         = 69,
    TIP_DO_CONTROL          = 70,
    TIP_DO_BUILD            = 71,
    TIP_DO_TELEPORT         = 72,
    
    TIP_MENU_EXITDEBRIEF    = 73,
    TIP_MENU_GOTOLOADSAVE   = 74,
    TIP_MENU_SEL3DDEV       = 75,
    TIP_MENU_SENDMSG        = 76,
    TIP_MENU_ALTJOY         = 77,
    TIP_MENU_16BITTEX       = 78,
    TIP_MENU_DRAWPRIMITIVE  = 79,
    
    TIP_MOUSECAPTURED       = 80,
    
    TIP_UNITLIMIT           = 81,
    
    TIP_MENU_WINDOWED       = 85,
    
    TIP_ERR_NOTARGET        = 96,
    TIP_ERR_NOROOM          = 97,
    TIP_ERR_NOENERGY        = 98,
    TIP_ERR_NOTOWNED        = 99,
    TIP_ERR_BUILD_TOOFAR    = 100,
    TIP_ERR_BUILD_TOOCLOSE  = 101,
    TIP_ERR_BUILD_INPROC    = 102,
    TIP_ERR_UNITSINSECTOR   = 103,
    TIP_ERR_SECTORJAGGY     = 104,
    TIP_ERR_LOCUNKNOWN      = 105,
    
    TIP_MENU_LVLSELECTMAP   = 106,
    TIP_MENU_GOTRAIN        = 107,
    TIP_MENU_LANGCHOOSE     = 108,
    TIP_MENU_LANGEXIT       = 109,
    TIP_MENU_SELNEWLEVEL    = 110,
    TIP_MENU_SENDTOALL      = 111,
    TIP_MENU_SELRESIST      = 112,
    TIP_MENU_SELGHOR        = 113,
    TIP_MENU_SELMYKO        = 114,
    TIP_MENU_SELTAER        = 115,
    TIP_MENU_READY          = 116,
    TIP_MENU_NOTREADY       = 117,
    
    TIP_MENU_LOADUSER       = 118,
    TIP_MENU_SAVEUSER       = 119,
    
    TIP_MENU_INPUTSCREEN    = 120,
    TIP_MENU_VIDEOSCREEN    = 121,
    TIP_MENU_SOUNDSCREEN    = 122,
    TIP_MENU_PROFILESCREEN  = 123,
    TIP_MENU_LANGSCREEN     = 124,
    
    TIP_MENU_BRIEFCTRL      = 125,
    TIP_MENU_BRIEFSTOP      = 126,
    TIP_MENU_LOADLAST       = 127,
    TIP_MENU_BRIEFFAST      = 128,
    TIP_MENU_BRIEFRESET     = 129,
    TIP_MENU_PLAYLEVEL      = 130,
    TIP_MENU_QUIT           = 131,
    TIP_MENU_PRESSADDS      = 132,
    TIP_MENU_USEKEY         = 133,
    TIP_MENU_SOUNDLEFT      = 134,
    TIP_MENU_SOUNDRIGHT     = 135,
    TIP_MENU_NETSCREEN      = 136,
    TIP_MENU_HELP           = 137,
    TIP_MENU_TOMAIN         = 138,
    TIP_MENU_BACKTOLVLSEL   = 139,
    TIP_MENU_NETCLOSE       = 140,
    TIP_MENU_NETHELP        = 141,
    TIP_MENU_NETSELPROV     = 142,
    TIP_MENU_NETPLNAME      = 143,
    TIP_MENU_NETSELLVL      = 144,
    TIP_MENU_NETSELSESS     = 145,
    TIP_MENU_NETSTART       = 146,
    TIP_MENU_NETBACKPROV    = 147,
    TIP_MENU_NETBACKPLAYER  = 148,
    TIP_MENU_NETBACKSESS    = 149,

    TIP_MENU_151            = 151,
    TIP_MENU_152            = 152,
    TIP_MENU_153            = 153,
    TIP_MENU_154            = 154,
    TIP_MENU_155            = 155,
    TIP_MENU_156            = 156,
    TIP_MENU_157            = 157,
    TIP_MENU_158            = 158,
    TIP_MENU_159            = 159,
    TIP_MENU_160            = 160,
    TIP_MENU_161            = 161,
    TIP_MENU_162            = 162,
    TIP_MENU_163            = 163,
    TIP_MENU_164            = 164,
    TIP_MENU_165            = 165,
    TIP_MENU_166            = 166,
    TIP_MENU_167            = 167,
    
    TIP_PROFILE_DEL         = 168,
    TIP_PFOFILE_NEW         = 169,
    TIP_PFOFILE_LOADTHIS    = 170,
    TIP_PFOFILE_SAVETHIS    = 171,
    TIP_PFOFILE_DELTHIS     = 172,
    TIP_PFOFILE_NEWTHIS     = 173,
    TIP_PFOFILE_CLOSE       = 174,
    TIP_PROFILE_CANCELLOAD  = 175,
    TIP_PROFILE_CANCELSAVE  = 176,
    TIP_PROFILE_CANCELDEL   = 177,
    TIP_PROFILE_CANCELNEW   = 178,
    
    TIP_CONF_CLOSE          = 179,
    TIP_CONF_APPLY          = 180,
    TIP_CONF_RESOLUTION     = 181,
    TIP_CONF_FXSND          = 182,
    TIP_CONF_CHANNELS       = 183,
    TIP_CONF_FARDEPTH       = 184,
    TIP_CONF_SKY            = 185,
    TIP_CONF_FILTERING      = 186,
    TIP_CONF_MUSIC          = 187,
    TIP_CONF_HWSWMOUSE      = 188,
    TIP_CONF_ENEMYSIGNS     = 189,
    TIP_CONF_FXVOLUME       = 190,
    TIP_CONF_MUSICVOLUME    = 191,
    TIP_CONF_EXPLODES       = 192,
    
    TIP_INPUT_APPLY         = 193,
    TIP_INPUT_CANCEL        = 194,
    TIP_INPUT_RESET         = 195,
    TIP_INPUT_USEJOY        = 196,
    TIP_INPUT_FFJOY         = 197,
    TIP_INPUT_REMOVEKEY     = 198,
    
    TIP_MAX
};

enum ADVICE
{
    ADVICE_ESCAPETOPS   = 0,
    ADVICE_SCREWED      = 1,
    ADVICE_DEFENDHS     = 2,
    ADVICE_SENDFORCES   = 3,
    ADVICE_CONQPOWEREFF = 4,
    ADVICE_BEAMTOSTRONG = 5,
    ADVICE_CONQPS       = 6,
    ADVICE_BUILDPS      = 7,
    ADVICE_CONQTECH     = 8,
    ADVICE_CONQGATE     = 9,
    ADVICE_CONQKEYGATE  = 10,
    ADVICE_COLLECTTOPS  = 11,
    ADVICE_COLLECTTOHS  = 12,
    ADVICE_EXPLORE      = 13,
    ADVICE_CONQLAND     = 14,
    ADVICE_FORCESTOBEAM = 15,
    ADVICE_NOPROBLEM    = 16,
    
    ADVICE_MAX
};

enum HELPS
{
    HELP_MAIN       = 0,
    HELP_NETSELPROV = 3,
    HELP_NETNAME    = 4,
    HELP_NETSELSESS = 5,
    HELP_NETSELLVL  = 6,
    HELP_NETSTRTSCR = 7,
    HELP_SAVEGAME   = 8,
    HELP_INPUTCONF  = 9,
    HELP_SETTINGS   = 10,
    HELP_LOCALE     = 11,
    HELP_MAPWND     = 14,
    HELP_FINDERWND  = 15,
    HELP_GAMEMENU   = 16,
    HELP_GAMEPLAY   = 17,
    
    HELP_MAX
};

enum KEYNAME
{   
    KEYNAME_NOP = 0,
    KEYNAME_ESC = 1,
    KEYNAME_SPACE = 2,
    KEYNAME_UP = 3,
    KEYNAME_DOWN = 4,
    KEYNAME_LEFT = 5,
    KEYNAME_RIGHT = 6,
    KEYNAME_F1 = 7,
    KEYNAME_F2 = 8,
    KEYNAME_F3 = 9,
    KEYNAME_F4 = 10,
    KEYNAME_F5 = 11,
    KEYNAME_F6 = 12,
    KEYNAME_F7 = 13,
    KEYNAME_F8 = 14,
    KEYNAME_F9 = 15,
    KEYNAME_F10 = 16,
    KEYNAME_F11 = 17,
    KEYNAME_F12 = 18,
    KEYNAME_BACK = 19,
    KEYNAME_TAB = 20,
    KEYNAME_CLEAR = 21,
    KEYNAME_RETURN = 22,
    KEYNAME_CTRL = 23,
    KEYNAME_SHIFT = 24,
    KEYNAME_ALT = 25,
    KEYNAME_PAUSE = 26,
    KEYNAME_PGUP = 27,
    KEYNAME_PGDOWN = 28,
    KEYNAME_END = 29,
    KEYNAME_HOME = 30,
    KEYNAME_SELECT = 31,
    KEYNAME_EXEC = 32,
    KEYNAME_PRINT = 33,
    KEYNAME_INS = 34,
    KEYNAME_DEL = 35,
    KEYNAME_HELP = 36,
    KEYNAME_1 = 37,
    KEYNAME_2 = 38,
    KEYNAME_3 = 39,
    KEYNAME_4 = 40,
    KEYNAME_5 = 41,
    KEYNAME_6 = 42,
    KEYNAME_7 = 43,
    KEYNAME_8 = 44,
    KEYNAME_9 = 45,
    KEYNAME_0 = 46,
    KEYNAME_A = 47,
    KEYNAME_B = 48,
    KEYNAME_C = 49,
    KEYNAME_D = 50,
    KEYNAME_E = 51,
    KEYNAME_F = 52,
    KEYNAME_G = 53,
    KEYNAME_H = 54,
    KEYNAME_I = 55,
    KEYNAME_J = 56,
    KEYNAME_K = 57,
    KEYNAME_L = 58,
    KEYNAME_M = 59,
    KEYNAME_N = 60,
    KEYNAME_O = 61,
    KEYNAME_P = 62,
    KEYNAME_Q = 63,
    KEYNAME_R = 64,
    KEYNAME_S = 65,
    KEYNAME_T = 66,
    KEYNAME_U = 67,
    KEYNAME_V = 68,
    KEYNAME_W = 69,
    KEYNAME_X = 70,
    KEYNAME_Y = 71,
    KEYNAME_Z = 72,
    KEYNAME_NUM_0 = 73,
    KEYNAME_NUM_1 = 74,
    KEYNAME_NUM_2 = 75,
    KEYNAME_NUM_3 = 76,
    KEYNAME_NUM_4 = 77,
    KEYNAME_NUM_5 = 78,
    KEYNAME_NUM_6 = 79,
    KEYNAME_NUM_7 = 80,
    KEYNAME_NUM_8 = 81,
    KEYNAME_NUM_9 = 82,
    KEYNAME_MUL = 83,
    KEYNAME_ADD = 84,
    KEYNAME_DOT = 85,
    KEYNAME_SUB = 86,
    KEYNAME_ENTER = 87,
    KEYNAME_DIV = 88,
    KEYNAME_EXTRA_1 = 89,
    KEYNAME_EXTRA_2 = 90,
    KEYNAME_EXTRA_3 = 91,
    KEYNAME_EXTRA_4 = 92,
    KEYNAME_EXTRA_5 = 93,
    KEYNAME_EXTRA_6 = 94,
    KEYNAME_EXTRA_7 = 95,
    KEYNAME_EXTRA_8 = 96,
    KEYNAME_EXTRA_9 = 97,
    KEYNAME_EXTRA_10 = 98,
    KEYNAME_EXTRA_11 = 99,
    KEYNAME_EXTRA_12 = 100,
    KEYNAME_EXTRA_13 = 101,
    KEYNAME_EXTRA_14 = 102,
    KEYNAME_EXTRA_15 = 103,
    KEYNAME_EXTRA_16 = 104,
    KEYNAME_EXTRA_17 = 105,
    KEYNAME_EXTRA_18 = 106,
    
    KEYNAME_MIDDLE_MOUSE = 121,
    
    KEYNAME_JOYB0 = 123,
    KEYNAME_JOYB1 = 124,
    KEYNAME_JOYB2 = 125,
    KEYNAME_JOYB3 = 126,
    KEYNAME_JOYB4 = 127,
    KEYNAME_JOYB5 = 128,
    KEYNAME_JOYB6 = 129,
    KEYNAME_JOYB7 = 130,
    KEYNAME_MAX
};

enum ADV
{
    ADV_ERRHEAD = 0,
    ADV_ERRNOSESS = 1,
    ADV_REFRESHSESS = 2,
    ADV_COMPUTER = 3,
    ADV_HASHMISS = 4,
    ADV_HOSTLATENCY = 5,
    ADV_CLILATENCY = 6,
    ADV_NETSTATUS = 7,
    ADV_UNRESPROBLM = 8,
    ADV_NETISOK = 9,
    ADV_RESIST = 11,
    ADV_SULG = 12,
    ADV_MYKO = 13,
    ADV_TAER = 14,
    ADV_BLKSCT = 15,
    ADV_GHOR = 16,
    ADV_NEUTRAL = 17,
    ADV_CONTINUE = 20,
    ADV_GOTOLDSV = 22,
    ADV_WAIT1 = 23,
    ADV_WAIT2 = 24,
    ADV_KICKEDPROBLEM = 25,
    ADV_LVLAUTOFINISH = 26,
    ADV_PLREMOVED = 27,
    ADV_COZNETPROBLEM = 28,
    ADV_NOCONNTOPL = 29,
    ADV_FINISHIFNOT = 30,
    ADV_USE16BIT = 31,
    ADV_ALTJOYMODEL = 33,
    ADV_WANTTOLOAD = 34,
    ADV_WANTSTART = 35,
    ADV_WANTOVERWRITE = 36,
    ADV_YOURIP = 37,
    ADV_BACK = 38,
    ADV_DISCARDPROGRESS = 39,
    ADV_2440 = 40,
    ADV_EXISTSAVEDGAME = 41,
    ADV_NETALONE = 42,
    ADV_WINDOWEDMODE = 45,
    ADV_KILLSFACTION = 50,
    ADV_KILLSBYPLAYER = 51,
    ADV_KILLSALL = 52,
    ADV_SCORE = 53,
    ADV_MISSIONTIME = 54,
    ADV_OVERALLTIME = 55,
    ADV_PLAYTIME = 56,
    ADV_SCOREMISSION = 57,
    ADV_SCOREOVERALL = 58,
    ADV_WEAPONUPG = 59,
    ADV_ARMORUPG = 60,
    ADV_NEWVEHICLE = 61,
    ADV_NEWBUILDING = 62,
    ADV_RADARUPG = 63,
    ADV_COMBINEDUPG = 64,
    ADV_GENERICUPG = 65,
    ADV_LOADINGOBJ = 67,
    ADV_VICTORY = 68,
    ADV_DEFEATED = 69,
    ADV_EXITRAINING = 70,
    ADV_TRIGGERED = 71,
    ADV_SOFTWARE = 72,
    ADV_UNITS = 73,
    ADV_VSROBO = 74,
    ADV_VSTANK = 75,
    ADV_VSPLANE = 76,
    ADV_VSHELI = 77,
    ADV_RECON = 78,
    ADV_CAPTURE = 79,
    ADV_RLYEXIT = 80,
    ADV_RLYSAVE = 81,
    ADV_RLYLOAD = 82,
    ADV_RLYRESTART = 83,
    ADV_RLYHELP = 86,
    // Port addition. 2488 is "<>" (a retired-entry marker, cleared at load) in
    // every shipped .lng, so this id always falls through to the built-in
    // default and cannot collide with a translated string.
    ADV_ENGINERUMBLE = 88,
    // Port addition, same reasoning as 2488 above: 2489 is "<>" in every
    // shipped English/German/French/Russian .lng and whitespace-only in the
    // Japanese one, so it always falls through to the built-in default.
    ADV_MOVIEHD = 89,
    // Port addition: "Fullscreen Movies". NOT 90 — 2490 is a real, translated
    // hint string ("Tip: Playing the first three training missions...") in every
    // shipped .lng, so claiming it would caption the checkbox with that hint.
    // 2513 is the first id above it that is "<>" or blank everywhere, so this
    // one genuinely falls through to the built-in default. The gap is
    // deliberate; the array is sparse and the unused slots cost an empty
    // std::string each.
    ADV_MOVIEFILL = 113,
    // Port addition: "Wall Signatures". 2514 is the id straight above
    // ADV_MOVIEFILL's 2513 and carries "<>" in every shipped .lng — English,
    // German, French, Russian and Japanese, base game and Metropolis Dawn —
    // so it falls through to the built-in default and cannot caption the
    // checkbox with a translated string meant for something else.
    ADV_WALLSIG = 114,
    // Port additions: controller settings (Options > Input and the in-mission menu)
    // and the pad line of the pause screen. 2515..2520 are "<>" or absent in every
    // shipped .lng (base game and Metropolis Dawn), so they always come from the
    // built-in defaults. The tank stick layout no longer shows 2433 ("Alternate
    // Joystick Tank Controls"): the game folder's own .lng would keep that old caption.
    ADV_TANKSTICK_AIM = 115,
    ADV_TANKSTICK_DRIVE = 116,
    ADV_INVERTAIM_TANK = 117,
    ADV_INVERTAIM_AIR = 118,
    ADV_CTRLSETTINGS = 119,
    ADV_PAUSEPAD = 120,
    // Port additions: the CONTROLLER BUTTONS page (game controller button remapping).
    // 2521..2525 are "<>" in every shipped .lng we have (base game English, French,
    // German, Russian, Japanese, LANGUAGE), so they come from the built-in defaults. The page's action captions
    // and result words: 451..468 (ADV_PADACT_FORWARD..).
    ADV_PADBUTTONS = 121,
    ADV_PADPRESS = 122,
    ADV_PADRESET = 123,
    ADV_PADHINT = 124,
    ADV_PADNOPAD = 125,
    // Port additions: the look switch (1998 / Reforged), the compare screenshot and the
    // Cinema page. 2526..2545 are "<>" or blank in every shipped .lng we have (base game
    // English, French, German, Russian, Japanese, LANGUAGE; checked up to 2549), so they
    // come from the built-in defaults unless a translation fills them in.
    ADV_CINEMA = 126,
    ADV_CIN_INTRO = 127,
    ADV_CIN_BRIEFING = 128,
    ADV_CIN_CONTACT = 129,
    ADV_CIN_WIN = 130,
    ADV_CIN_LOSE = 131,
    ADV_CIN_LOCKED = 132,
    ADV_CIN_HINT = 133,
    ADV_LOOK_HINT1 = 134,
    ADV_LOOK_HINT2 = 135,
    ADV_LOOK_ROW = 136,
    ADV_LOOK_1998 = 137,
    ADV_LOOK_REFORGED = 138,
    ADV_LOOK_COMPARE = 139,
    ADV_LOOK_HINTROW = 140,
    ADV_LOOK_SAVED = 141,
    ADV_LOOK_UNAVAIL = 142,
    ADV_LOOK_NOW = 143,
    ADV_CIN_INTRO2 = 144,
    ADV_CIN_NOVIDEO = 145,
    // 2546..2551: "<>" or blank in every shipped .lng we have (checked up to 2560).
    ADV_LOOK_FAILED = 146,
    ADV_LOOK_CMPFAIL = 147,
    ADV_LOOK_ON = 148,
    ADV_LOOK_OFF = 149,
    ADV_CIN_OFF = 150,
    ADV_CIN_FAILED = 151,
    ADV_LOOK_LOST = 152,      // 2552: "<>" or blank in every shipped .lng (checked up to 2560)
    ADV_LOOK_BEAM = 153,
    // Port additions: screen fit + more inverts (Options and the in-mission controller
    // page). 2554..2566 are "<>" in every shipped .lng we have (base game English, French,
    // German, Russian, Japanese, LANGUAGE), so they come from the built-in defaults.
    ADV_INVERT_PADX = 154,
    ADV_INVERT_MOUSEY = 155,
    ADV_INVERT_MOUSEX = 156,
    ADV_ASPECT = 157,
    ADV_ASPECT_STRETCH = 158,
    ADV_ASPECT_KEEP43 = 159,
    ADV_ASPECT_FILL = 160,
    ADV_UISIZE = 161,
    ADV_UISIZE_AUTO = 162,
    ADV_HIGHDPI = 163,
    ADV_STATE_ON = 164,
    ADV_STATE_OFF = 165,
    ADV_STATE_FMT = 166,
    // Port additions: the notice after a save that could not be written (menu and
    // mission). 2567..2568 are "<>" in every shipped .lng (base game English,
    // French, German, Russian, Japanese, LANGUAGE), so they come from the built-in defaults.
    ADV_SAVEFAILED = 167,
    ADV_SAVEFAILED2 = 168,
    // Port additions: replaying a won mission (the question page of the in-mission menu
    // and its REPLAY FROM START row). 2569..2573 are "<>" in every shipped .lng.
    ADV_WONTITLE = 169,
    ADV_WONREPLAY = 170,
    ADV_WONSTAY = 171,
    ADV_REPLAYSTART = 172,
    ADV_RLYREPLAY = 173,
    ADV_QUITAGAIN = 174,   // 2574: "<>" in every shipped .lng
    ADV_SAVEFULL = 175,    // 2575, 2576: "<>" in every shipped .lng
    ADV_SAVEBUSY = 176,
    ADV_WONNOTE = 177,     // 2577: "<>" in every shipped .lng
    // View shape (Options > Graphics); 2578..2580 are "<>"
    // in every shipped .lng (English, French, German, Russian, Japanese, LANGUAGE).
    ADV_VIEWSHAPE = 178,
    ADV_VIEWSHAPE_ROUND = 179,
    ADV_VIEWSHAPE_WIDE = 180,
    // Graphics LOOK + QUALITY, the restart prompt, the look switch's KEEP THIS LOOK row and the
    // first-start look choice; 2581..2600 are "<>" in every shipped .lng (English, French, German,
    // Russian, Japanese, LANGUAGE, localexp), so they come from the built-in defaults.
    ADV_GFX_LOOK = 181,
    ADV_GFX_QUALITY = 182,
    ADV_GFX_Q_LOW = 183,
    ADV_GFX_Q_MEDIUM = 184,
    ADV_GFX_Q_HIGH = 185,
    ADV_GFX_Q_ULTRA = 186,
    ADV_GFX_Q_AUTO = 187,
    ADV_GFX_ADVANCED = 188,
    ADV_RESTART_NOTE = 189,
    ADV_RESTART_NOW = 190,
    ADV_RESTART_LATER = 191,
    ADV_RESTART_FINISH = 192,
    ADV_LOOK_KEEP = 193,
    ADV_LOOK_KEPT = 194,
    ADV_CHOOSE_TITLE = 195,
    ADV_CHOOSE_LINE = 196,
    ADV_GFX_BASIC = 197,
    // The first-start benchmark's caption and Options > Graphics > ADVANCED (labels and values);
    // 2598..2633: "<>" or not present in every shipped .lng (the table holds ids up to ADV_MAX - 1).
    ADV_BENCH_CAPTION = 198,
    ADV_ADV_TITLE = 199,
    ADV_ADV_RESET = 200,
    ADV_ROW_UNITS = 201,
    ADV_ROW_BUILDINGS = 202,
    ADV_ROW_HDTEX = 203,
    ADV_ROW_LIGHTING = 204,
    ADV_ROW_FX = 205,
    ADV_ROW_GROUND = 206,
    ADV_ROW_VIEWDIST = 207,
    ADV_ROW_SKY = 208,
    ADV_ROW_WEATHER = 209,
    ADV_ROW_SHADOWS = 210,
    ADV_ROW_GLOW = 211,
    ADV_ROW_MARKS = 212,
    ADV_ROW_TRAILS = 213,
    ADV_ROW_FOG = 214,
    ADV_ROW_SHARPUI = 215,
    ADV_ROW_MENUSTYLE = 216,
    ADV_ROW_VIDEOS = 217,
    ADV_VAL_OFF = 218,
    ADV_VAL_ON = 219,
    ADV_VAL_SOFT = 220,
    ADV_VAL_FULL = 221,
    ADV_VAL_MAX = 222,
    ADV_VAL_SHORT = 223,
    ADV_VAL_FAR = 224,
    ADV_VAL_MAXIMUM = 225,
    ADV_VAL_ICONS = 226,
    ADV_VAL_4K = 227,
    ADV_VAL_1998 = 228,
    ADV_VAL_REFORGED = 229,
    ADV_VAL_SKY3D = 230,
    ADV_VAL_ASLOOK = 231,
    ADV_VAL_ROUND = 232,
    ADV_VAL_WIDE = 233,
    // 234..: in-game wording (Help, title, pause menu, after-win tip, Options intro); .lng 2634..
    ADV_HELP_ASK = 234,
    ADV_PAUSED = 235,
    ADV_MENU_TO_REFORGED = 236,
    ADV_MENU_TO_1998 = 237,
    ADV_MENU_COMPARE = 238,
    ADV_MENU_TIPROW = 239,
    ADV_WIN_TIP = 240,
    ADV_OPT_TITLE = 241,
    ADV_OPT_TXT2 = 242,
    ADV_OPT_TXT3 = 243,
    ADV_OPT_TXT4 = 244,
    ADV_STATS_ON = 245,
    ADV_STATS_OFF = 246,
    ADV_REPORT_BUG = 247,
    ADV_PAD_JOY = 248,
    ADV_PAD_FF = 249,
    ADV_ABOUT_OPENUA = 250,
    ADV_OPEN_FAIL = 251,
    ADV_GAME_MENU = 252,
    ADV_RESFIT_NOW = 253,
    ADV_RESFIT_ASK = 254,
    ADV_RESFIT_USE = 255,
    ADV_RESFIT_KEEP = 256,
    ADV_OPT_SOUND = 257,
    ADV_OPT_GAME = 258,
    ADV_OPT_DISPLAY = 259,
    ADV_VAL_SHARPER = 260,
    ADV_OPT_DEVICE = 261,
    ADV_OPT_SKY = 262,
    ADV_OPT_STEREO = 263,
    ADV_OPT_ADVANCED = 264,
    ADV_VAL_MATCHLOOK = 265,
    ADV_ROW_CUTSCENES = 266,
    ADV_MENU_TIPROW2 = 267,
    ADV_UISIZE2 = 268,
    ADV_OPT_SHOWFPS = 269,   // the last id of this block: other work starts at 270
    // 365..410: "New to Urban Assault?" (title card, beginner tip cards, their Options rows); .lng 2765..
    ADV_NEW_TITLE1 = 365,
    ADV_NEW_TITLE2 = 366,
    ADV_NEW_START = 367,
    ADV_NEW_NOTHANKS = 368,
    ADV_TIPS_ROW = 369,
    ADV_TIPS_RESET = 370,
    ADV_TIPS_RESET_DONE = 371,
    ADV_TIP_FIRST = 372,     // the cards: two lines each, NewcomerLogic::Card order (372..397)
    ADV_TIP_LAST = 397,
    ADV_TIP_SECTOR_GATE = 398,   // the sector card's second line in a level with a Transporter Gate

    // 399..406: the keys question on the title (src/keys_ask.h)
    ADV_KEYASK_TITLE = 399,
    ADV_KEYASK_1998 = 400,
    ADV_KEYASK_MODERN = 401,     // %s = the four driving keys
    ADV_KEYASK_ITEM = 402,       // %s action, %s new key(s), %s old key(s)
    ADV_KEYASK_LATER = 403,
    ADV_KEYASK_SHORT = 404,      // the short form when the full list does not fit; %s = the four driving keys
    ADV_KEYASK_BTN_1998 = 405,
    ADV_KEYASK_BTN_MODERN = 406,
    // 410..429: Send Feedback's name to credit and "Your reports" (src/report_box.h, src/report_list.h); "a|b|c" texts
    // are short parts picked by position (keep the "|" and the order when translating)
    ADV_FB_CREDIT = 410,          // the field's label
    ADV_FB_CREDIT_NOTE = 411,     // the line beside it
    ADV_FB_CREDIT_SHOWN = 412,    // "What is sent": label | value when empty
    ADV_FB_LIST_BTN = 413,        // the box's button
    ADV_FB_LIST_TITLE = 414,
    ADV_FB_LIST_INFO = 415,
    ADV_FB_LIST_COLS = 416,       // column heads
    ADV_FB_LIST_EMPTY = 417,
    ADV_FB_LIST_STATUS = 418,     // received | on the board (#n, status) | fixed in (version) | not on the board | short form
    ADV_FB_LIST_STWORDS = 419,    // the board's ticket states: new | looking | planned | fixed | not planned
    ADV_FB_LIST_BUTTONS = 420,    // REFRESH | OPEN ON THE BOARD | FORGET THIS LIST | BACK | PREVIOUS | NEXT | confirm (%s reports)
    ADV_FB_LIST_CHECK = 421,      // asking | done | no answer | wait (%s minutes) | nothing to ask
    ADV_FB_LIST_DETAIL = 422,     // sent (date, reference) | last checked (date) | not checked yet | page | opened | not opened (address)
    ADV_FB_LIST_NOTES = 423,      // not saved | not deleted | deleted | damaged
    ADV_FB_SENT_LISTED = 424,     // after "Sent": where to see what becomes of it
    ADV_FB_CREDIT_ERR = 425,      // the board refused the name | the name could not be cleared

    // 285..296: Import saves (Save/Load page)
    ADV_IMPORT_SAVES = 285,
    ADV_IMPORT_LEFTOUT = 286,
    ADV_IMPORT_TXT1 = 287,
    ADV_IMPORT_TXT2 = 288,
    ADV_IMPORT_CHOOSE = 289,
    ADV_IMPORT_DO = 290,
    ADV_IMPORT_FOUND = 291,
    ADV_SAVE_DAMAGED = 292,     // a saved mission file could not be loaded (in a mission or the menu)
    ADV_IMPORT_DONE = 293,
    ADV_IMPORT_WON = 294,
    ADV_IMPORT_DAMAGED = 295,
    ADV_IMPORT_CAMPAIGN = 296,
    // 297..308: TV mode (Options, the hint line); .lng 2697..
    ADV_TV_MODE = 297,
    ADV_TV_HINT = 298,
    // the STICK AND THROTTLE page (src/stick_page.h): ids 343-364
    ADV_STICK_TITLE = 343,
    ADV_STICK_HINT = 344,
    ADV_STICK_MOVE = 345,
    ADV_STICK_PRESS = 346,
    ADV_STICK_NONE = 347,
    ADV_STICK_CONNECTED = 348,
    ADV_STICK_INVERT = 349,
    ADV_STICK_DEADZONE = 350,
    ADV_STICK_RESPONSE = 351,
    ADV_STICK_LINEAR = 352,
    ADV_STICK_GENTLE = 353,
    ADV_STICK_SOFT = 354,
    ADV_STICK_LEVER = 355,
    ADV_STICK_CLEAR = 356,
    ADV_STICK_TAKEN = 357,
    ADV_STICK_AX_STEER = 358,
    ADV_STICK_AX_PITCH = 359,
    ADV_STICK_AX_THROTTLE = 360,
    ADV_STICK_AX_RUDDER = 361,
    ADV_STICK_AX_GUNY = 362,
    ADV_STICK_AX_GUNX = 363,
    ADV_STICK_WORDS = 364,   // "|"-separated words, keep the order (see default.cpp)
    // 273..284: keyboard layouts and Shift-click routes (Input Settings); .lng 2673..2684
    ADV_KEYS_1998 = 273,
    ADV_KEYS_WASD = 274,
    ADV_KEYS_ASK_WASD = 275,
    ADV_KEYS_ASK_1998 = 276,
    ADV_KEYS_OTHERS = 277,
    ADV_ROUTE_APPEND = 278,
    ADV_KEYS_CUSTOM = 279,
    ADV_KEYS_WHICH = 280,
    ADV_KEYS_YOURS = 281,
    ADV_KEYS_KEEP = 282,
    ADV_KEYS_TAKE = 283,
    ADV_ROUTE_FULL = 284,
    // 311..330: the in-game report box (Send Feedback, src/report_box.h). "a|b|c" texts are short parts of one
    // line, picked by position (keep the "|" and the order when translating).
    ADV_FB_TITLE = 311,
    ADV_FB_TYPES = 312,
    ADV_FB_PROMPT = 313,
    ADV_FB_SHOT = 314,
    ADV_FB_SENT_HEAD = 315,
    ADV_FB_LABELS = 316,
    ADV_FB_VALUES = 317,
    ADV_FB_PRIVACY = 318,
    ADV_FB_BUTTONS = 319,
    ADV_FB_SENDING = 320,
    ADV_FB_SENT = 321,
    ADV_FB_FAIL_NET = 322,
    ADV_FB_FAIL_TIME = 323,
    ADV_FB_FAIL_SIZE = 324,
    ADV_FB_FAIL_RATE = 325,
    ADV_FB_FAIL_REFUSED = 326,
    ADV_FB_FAIL_DOWN = 327,
    ADV_FB_NOTES = 328,
    ADV_FB_HELP = 329,
    ADV_FB_INPUT = 330,   // the last id of this block
    // 331..342: enemy commanders switch + tuning file (Options; src/aituning.h)
    ADV_CMDR = 331,
    ADV_TUNING_LINE = 332,
    ADV_CMDR_SMARTER = 333,
    ADV_CMDR_CUSTOM = 334,
    ADV_CMDR_HELP = 335,
    ADV_CMDR_FILE_L1 = 336,
    ADV_CMDR_FILE_L2 = 337,
    ADV_TUNING_EDIT = 338,
    ADV_TUNING_OPENED = 339,
    ADV_TUNING_FOLDER = 340,
    ADV_TUNING_OPENIT = 341,
    ADV_TUNING_FAILED = 342,
    // 451..468: the CONTROLLER BUTTONS page (src/pad_page.cpp), also the button rows of the STICK AND THROTTLE
    // page: the captions of the actions the 1998 key list has no line for (src/pad_remap.cpp ActionTextId; the
    // others show the 1998 key list's own caption), then the page's short result words. .lng 2851..2868 are
    // not in any shipped .lng file.
    ADV_PADACT_FORWARD = 451,
    ADV_PADACT_REVERSE = 452,
    ADV_PADACT_AIMUP = 453,
    ADV_PADACT_AIMDOWN = 454,
    ADV_PADACT_AIMLEFT = 455,
    ADV_PADACT_AIMRIGHT = 456,
    ADV_PADACT_MENU = 457,
    ADV_PADACT_PAUSE = 458,
    ADV_PADACT_PAUSE2 = 459,
    ADV_PADACT_JOYB4 = 460,
    ADV_PADACT_JOYB5 = 461,
    ADV_PADACT_JOYB6 = 462,
    ADV_PADACT_JOYB7 = 463,
    ADV_PAD_SWAPPED = 464,      // "Swapped: <action>: <button>"
    ADV_PAD_UNCHANGED = 465,    // "<action>: <button> (unchanged)"
    ADV_PAD_CANCELLED = 466,
    ADV_PAD_TIMEOUT = 467,
    ADV_PAD_DONE = 468,         // "Reset to defaults: done"
    // 469..480: the controller's button names that are words (PadRemap::ButtonLabelTextId); the printed names
    // (A, Cross, LB, R2 ...) stay as they are. .lng 2869..2880 are not in any shipped .lng file.
    ADV_PADBTN_DUP = 469,
    ADV_PADBTN_DDOWN = 470,
    ADV_PADBTN_DLEFT = 471,
    ADV_PADBTN_DRIGHT = 472,
    ADV_PADBTN_TOUCHCLICK = 473,
    ADV_PADBTN_TOUCH = 474,
    ADV_PADBTN_LSCLICK = 475,
    ADV_PADBTN_RSCLICK = 476,
    ADV_PADBTN_L3 = 477,
    ADV_PADBTN_R3 = 478,
    ADV_PADBTN_XBOX = 479,
    ADV_PADBTN_PS = 480,
    // 481..493: the controller presets and stick choices (src/pad_remap.h Preset / Nose / Side), the hints under
    // the in-mission controller settings, the page's controller name. .lng 2881..2893 are not in any shipped .lng file.
    ADV_PADSET_1998 = 481,      // the controller preset row (CONTROLLER BUTTONS page, in-mission controller settings)
    ADV_PADSET_MODERN = 482,
    ADV_PADSET_CUSTOM = 483,
    ADV_PADNOSE_LEFT = 484,      // aircraft nose row (PadRemap::Nose order)
    ADV_PADNOSE_RIGHT = 485,
    ADV_PADNOSE_BOTH = 486,
    ADV_PADSIDE_TURNAIM = 487,      // tank right stick row (PadRemap::Side order)
    ADV_PADSIDE_AIM = 488,
    ADV_PADSIDE_UPDOWN = 489,
    ADV_PAD_TANKHINT = 490,      // hint under the in-mission controller settings: the Tank stick layout row
    ADV_PAD_NOSEHINT = 491,      // hint while the aircraft nose is on the right stick
    ADV_PAD_KEPT = 492,      // after leaving CUSTOM for a preset
    ADV_PAD_NAME = 493,      // %s = the connected controller's name
    // 494: after the resolution list's entry of the screen's real pixel size (display_modes.h).
    // .lng 2894 is not in any shipped .lng file.
    ADV_RES_NATIVE = 494,
    // 495-496: the SCREEN SYNC row (Options > Display and compatibility) and its hover hint. 497 is free.
    ADV_SCREEN_SYNC = 495,
    ADV_SCREEN_SYNC_HINT = 496,
    // 498: the Interface size row's hover hint (Options): what the setting sizes and when it shows.
    ADV_UISIZE_HINT = 498,
    // 500-503: the FRAME RATE LIMIT row (Options > Display and compatibility), its hover hint and its two named
    // values (the others are numbers). .lng 2900.. are not in any shipped .lng file.
    ADV_FPSLIMIT = 500,
    ADV_FPSLIMIT_HINT = 501,
    ADV_FPSLIMIT_SCREEN = 502,
    ADV_FPSLIMIT_UNLIMITED = 503,
    // 504-508: the IN BACKGROUND row (Options > Display and compatibility), its values in src/background_mode.h
    // order (keep running, mute, pause and mute) and its hover hint.
    ADV_BACKGROUND = 504,
    ADV_BACKGROUND_KEEP = 505,
    ADV_BACKGROUND_MUTE = 506,
    ADV_BACKGROUND_PAUSE = 507,
    ADV_BACKGROUND_HINT = 508,
    // 509-510: the MONITOR row (Options > Display and compatibility, two displays or more) and its hover hint; its
    // values are the displays' numbers and the names the system gives them.
    ADV_MONITOR = 509,
    ADV_MONITOR_HINT = 510,
    // 511: the in-mission menu's Settings row, which opens the page of settings that apply at once
    // (src/live_settings.h). 512-529 are reserved for that page.
    ADV_MENU_SETTINGS = 511,
    // 530-539: Render scale (Options > Graphics > ADVANCED; src/render_scale.h): the row, its hover hint, the value
    // ("%s %%" = "75 %"). 533..539 are free.
    ADV_ROW_RSCALE = 530,
    ADV_RSCALE_HINT = 531,
    ADV_VAL_PERCENT = 532,
    ADV_MAX = 560            // the table covers ids up to 559 (every block of this release)
};

}

#endif