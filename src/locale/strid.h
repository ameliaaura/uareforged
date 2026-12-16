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
    // 540-549: the Options pages (src/options_pages.h): the SOUND and GAME buttons' hover hints, the notes for a
    // change that does not take effect at once (for Options shown in a mission), and the keys' hint shown while a
    // row chosen with the keys has no hint of its own; 547 the note for a change that applies partly after a restart.
    // 548-549 are free.
    ADV_OPTPAGE_SOUND_HINT = 540,
    ADV_OPTPAGE_GAME_HINT = 541,
    ADV_OPTPAGE_AT_ONCE = 542,
    ADV_OPTPAGE_NEXT_MISSION = 543,
    ADV_OPTPAGE_AFTER_RESTART = 544,
    ADV_OPTPAGE_RELOADS = 545,
    ADV_OPTPAGE_KEYS_HINT = 546,
    ADV_OPTPAGE_PARTLY_RESTART = 547,   // the note for a change that applies partly after a restart (QUALITY)
    // Aircraft recovery (Game page) and helicopter keyboard controls
    ADV_FLYER_RECOVERY = 560,
    ADV_FLYER_RECOVERY_HINT = 561,
    ADV_HELI_TILT = 562,
    ADV_HELI_LIFT = 563,
    ADV_HELI_KEYS = 564,
    // 620-669: the allied computer station as a teammate (src/teammate_link.h): 620-632 what its commander is doing
    // (the narrated ally), 640-643 the line prefix and callsigns, 650-659 the answers to the player's requests, the
    // keys and the words it understands (659: '|'-separated, lower case), 660-661 the in-mission chat line, 662-666
    // the teammate's plan lines (shown instead of a sentence of its own that the game refuses). 633-639, 644-649,
    // 667-669 free; 670-689: the ally's keys (below). (585-619 belong to the skirmish page and end screens.)
    ADV_ALLY_TAKE_POWER = 620,
    ADV_ALLY_TAKE_POWER_FREE = 621,
    ADV_ALLY_TAKE_SECTOR = 622,
    ADV_ALLY_DEFEND = 623,
    ADV_ALLY_HIT_STATION = 624,
    ADV_ALLY_SCOUT = 625,
    ADV_ALLY_BUILD_POWER = 626,
    ADV_ALLY_BUILD_FLAK = 627,
    ADV_ALLY_BUILD_RADAR = 628,
    ADV_ALLY_RELOCATE = 629,
    ADV_ALLY_UNDER_ATTACK = 630,
    ADV_ALLY_ATTACK_OVER = 631,
    ADV_ALLY_ENERGY_LOW = 632,
    ADV_ALLY_LINE = 640,
    ADV_ALLY_CALLSIGN = 641,
    ADV_MATE_CALLSIGN = 642,
    ADV_ALLY_YOU = 643,
    ADV_ALLY_REQ_HELP = 650,
    ADV_ALLY_REQ_ATTACK = 651,
    ADV_ALLY_REQ_HOLD = 652,
    ADV_ALLY_REQ_BUSY = 653,
    ADV_ALLY_REQ_NOSQUAD = 654,
    ADV_ALLY_REQ_NOTARGET = 655,
    ADV_ALLY_REQ_UNKNOWN = 656,
    ADV_ALLY_REQ_OVER = 657,
    ADV_ALLY_KEYS = 658,
    ADV_ALLY_WORDS = 659,
    ADV_CHAT_PROMPT = 660,
    ADV_CHAT_HINT = 661,
    ADV_MATE_PLAN_ATTACK = 662,
    ADV_MATE_PLAN_DEFEND = 663,
    ADV_MATE_PLAN_EXPAND = 664,
    ADV_MATE_PLAN_BUILD = 665,
    ADV_MATE_PLAN_HOLD = 666,
    // 670-682: the ally's keys as bound in Input Settings (src/ally_keys.h): 670-673 the key list's rows, 674-679 the
    // keys line at the start ("Your ally: <items>.", one item per bound key, or none bound), 680-681 the answer to
    // words it does not understand (with the bound request keys, or without), 682 the list separator (a space follows it). 656 and 658
    // (the fixed F5/F6/F8 wording) are no longer shown. 683-689 free.
    ADV_ALLY_INPUT_HELP = 670,
    ADV_ALLY_INPUT_ATTACK = 671,
    ADV_ALLY_INPUT_HOLD = 672,
    ADV_ALLY_INPUT_TALK = 673,
    ADV_ALLY_KEYS_LIST = 674,
    ADV_ALLY_KEY_HELP = 675,
    ADV_ALLY_KEY_ATTACK = 676,
    ADV_ALLY_KEY_HOLD = 677,
    ADV_ALLY_KEY_TALK = 678,
    ADV_ALLY_KEYS_NONE = 679,
    ADV_ALLY_REQ_UNKNOWN_KEYS = 680,
    ADV_ALLY_REQ_UNKNOWN_NOKEYS = 681,
    ADV_ALLY_KEY_SEP = 682,
    // 690-698: the shared station (src/net_shared.h): 690 an order swallowed on a guest (orders come later), 691-692
    // the mission-start line on the guest and on the host, 693 a guest left, 694-696 the end of the host's mission as
    // the guest sees it, 697-698 the refusal of a guest that lacks the mission. 699-704 free.
    ADV_SHARED_ORDERS_LATER = 690,
    ADV_SHARED_START_GUEST = 691,
    ADV_SHARED_START_HOST = 692,
    ADV_SHARED_GUEST_LEFT = 693,
    ADV_SHARED_END_WON = 694,
    ADV_SHARED_END_LOST = 695,
    ADV_SHARED_END_QUIT = 696,
    ADV_SHARED_LEVEL_MISSING = 697,
    ADV_SHARED_LEVEL_HINT = 698,
    // 705-719: orders from a shared-station guest (src/remote_orders.h): 705-713 why the host refused a guest's order
    // (shown on the guest), 714 the host's line when a squad's last order came from another seat. 715-719 free.
    ADV_RORD_ENERGY = 705,
    ADV_RORD_SQUAD = 706,
    ADV_RORD_TARGET = 707,
    ADV_RORD_NOT_ALLOWED = 708,
    ADV_RORD_TOO_MANY = 709,
    ADV_RORD_BLOCKED = 710,
    ADV_RORD_TYPE = 711,
    ADV_RORD_NO_STATION = 712,
    ADV_RORD_UNIT_LIMIT = 713,
    ADV_RORD_TOOK = 714,
    // 720-731: playing together on a shared station (src/shared_play.h): 720 the guest drives a vehicle now, 721-726 why
    // the host refused a drive lease, 727-730 why it ended (destroyed, a state that did not add up, no word, beaming),
    // 731 the host carried out a guest's order. 732-739 free.
    ADV_PLAY_LEASE_GRANTED = 720,
    ADV_PLAY_LEASE_STATION = 721,
    ADV_PLAY_LEASE_TAKEN = 722,
    ADV_PLAY_LEASE_STATE = 723,
    ADV_PLAY_LEASE_NOT_OURS = 724,
    ADV_PLAY_LEASE_NOT_VEHICLE = 725,
    ADV_PLAY_LEASE_NO_MISSION = 726,
    ADV_PLAY_LEASE_DIED = 727,
    ADV_PLAY_LEASE_BROKEN = 728,
    ADV_PLAY_LEASE_GONE = 729,
    ADV_PLAY_LEASE_BEAM = 730,
    ADV_PLAY_ORDER_OK = 731,
    // 740-769: CO-OP CAMPAIGN (src/coop_page.h): 740-741 the title button and its tooltip, 742-754 the page's rows and
    // values, 755 the callsign when the profile has none, 756-757 how to host and join, 758-766 what the page waits for
    // or why it cannot go on (758 the campaign could not be put back, 761 a port in use, 762 the shared loading
    // line), 767-768 the last mission's result in the lobby, 769 the host's mark on a mission won together. The page also uses the Skirmish page's key
    // hint, the network game's data-check line and the Skirmish page's "could not be loaded" line.
    ADV_COOP = 740,
    ADV_COOP_TIP = 741,
    ADV_COOP_CALLSIGN = 742,
    ADV_COOP_HOST = 743,
    ADV_COOP_JOIN = 744,
    ADV_COOP_MISSION = 745,
    ADV_COOP_OPEN = 746,
    ADV_COOP_ADDRESS = 747,
    ADV_COOP_CONNECT = 748,
    ADV_COOP_PLAYERS = 749,
    ADV_COOP_HOSTTAG = 750,
    ADV_COOP_READY = 751,
    ADV_COOP_NOTREADY = 752,
    ADV_COOP_BRIEFING = 753,
    ADV_COOP_LEAVE = 754,
    ADV_COOP_CALLSIGN_DEFAULT = 755,
    ADV_COOP_HINT_HOST = 756,
    ADV_COOP_HINT_JOIN = 757,
    ADV_COOP_RESTORE_FAILED = 758,
    ADV_COOP_WAIT_PLAYER = 759,
    ADV_COOP_WAIT_READY = 760,
    ADV_COOP_PORT_BUSY = 761,
    ADV_COOP_WAIT_HOST = 762,
    ADV_COOP_WAIT_GO = 763,
    ADV_COOP_NOT_COOP = 764,
    ADV_COOP_HOST_LEFT = 765,
    ADV_COOP_REJOIN = 766,
    ADV_COOP_RESULT_WON = 767,
    ADV_COOP_RESULT_NONE = 768,
    ADV_COOP_TOGETHER = 769,
    // 770-779: co-op fixes (src/shared_play.h, src/coop_page.h): 770 a full update from the host ended the guest's
    // drive and the vehicle is gone, 771 the host ended the mission from its menu (the guest rejoins). 772-779 free.
    ADV_PLAY_LEASE_RESYNC = 770,
    ADV_SHARED_END_ENDED = 771,
    // 780-799: the four-seat co-op foundation (src/net_seats.h, src/coop_control.h, src/coop_page.h): the lobby's
    // player count heading, a seat still being checked, a player joined / left / lost, a joiner refused (session full,
    // mission running), 787 the start cancelled at the load barrier. 788-799 free for the foundation's follow-ups.
    ADV_COOP_PLAYERS_COUNT = 780,
    ADV_COOP_CHECKING = 781,
    ADV_COOP_JOINED = 782,
    ADV_COOP_LEFT_SESSION = 783,
    ADV_COOP_LOST = 784,
    ADV_COOP_REFUSED_FULL = 785,
    ADV_COOP_REFUSED_RUNNING = 786,
    ADV_COOP_START_CANCELLED = 787,   // the host's start cancelled at the load barrier (no guest loaded in time)
    // 801-819: the shared debriefing (src/coop_report_text.h, src/kill_credit_hooks.h): the co-op players' block (its
    // heading and columns, the team's line, "other players", default names) and the replay's state. 811-819 free.
    ADV_COOP_TEAM_KILLS = 801,
    ADV_COOP_OTHER_PLAYERS = 802,
    ADV_COOP_PLAYER_HOST = 803,
    ADV_COOP_PLAYER_N = 804,
    ADV_COOP_REPLAY_WAIT = 805,
    ADV_COOP_REPLAY_NONE = 806,
    ADV_COOP_REPLAY_PARTIAL = 807,
    ADV_COOP_PLAYERS_HEADING = 808,
    ADV_COOP_COLUMN_KILLS = 809,
    ADV_COOP_COLUMN_LOSSES = 810,
    // 820-849: four-seat control (src/shared_play.h, src/remote_orders.h): why a station order of a player was refused
    // (place, busy, unseen, forbidden by the mission), a station gun another player is in, a guest's lease bound again
    // after the host's full update, a leader that cannot leave its squad alone. 827-849 free for the control's follow-ups.
    ADV_CTRL_PLACE = 820,
    ADV_CTRL_BUSY = 821,
    ADV_CTRL_UNSEEN = 822,
    ADV_CTRL_FORBIDDEN = 823,
    ADV_CTRL_GUN_TAKEN = 824,
    ADV_CTRL_REBOUND = 825,
    ADV_CTRL_NO_LEADER = 826,   // a leader cannot leave its squad alone (its members would get no new leader)
    // 850-889: the four-seat lobby and flow (src/coop_flow.h, src/coop_page.cpp): the shared pause (menu rows, who
    // paused, the hint), restart and return to the lobby (rows, questions, the END lines, the lobby's waits), the per-seat
    // limits (waiting lines, why a player was left behind). 873-889 free.
    ADV_FLOW_PAUSE_ALL = 850,
    ADV_FLOW_RESUME_ALL = 851,
    ADV_FLOW_PAUSED_BY = 852,
    ADV_FLOW_RESUME_HINT = 853,
    ADV_FLOW_RESTART = 854,
    ADV_FLOW_RETURN = 855,
    ADV_FLOW_ASK_RESTART = 856,
    ADV_FLOW_ASK_RETURN = 857,
    ADV_FLOW_END_RESTART = 858,
    ADV_FLOW_END_RETURN = 859,
    ADV_FLOW_WAIT_RETURN = 860,
    ADV_FLOW_RESTART_WAIT = 861,
    ADV_FLOW_RESTART_TIMEOUT = 862,
    ADV_FLOW_READY_LIMIT = 863,
    ADV_FLOW_BRIEF_LIMIT = 864,
    ADV_FLOW_LEFT_NOT_READY = 865,
    ADV_FLOW_LEFT_NO_BRIEFING = 866,
    ADV_FLOW_LEFT_NO_LOAD = 867,
    ADV_FLOW_LEFT_NO_BEGIN = 868,
    ADV_FLOW_LEFT_NO_RETURN = 869,
    ADV_FLOW_LEFT_NOTE = 870,
    ADV_FLOW_RESULT_RESTART = 871,
    ADV_FLOW_LEFT_NO_END = 872,
    // 890-929: tactical presentation of a shared station (src/coop_tactical.h): a player in one of the station's guns, as
    // the squad manager's station row names it. 896-929 free.
    ADV_TAC_IN_GUN = 890,
    // 891-894: the log line of a station message that is normally only spoken, when a shared guest shows it quietly (late,
    // or during a shared pause); 895: a player in a station gun, the station row's compact form
    ADV_TAC_QUIET_ENEMY_DOWN = 891,
    ADV_TAC_QUIET_CONTACT = 892,
    ADV_TAC_QUIET_UNIT_LOST = 893,
    ADV_TAC_QUIET_REPORT = 894,
    ADV_TAC_GUN_SHORT = 895,
    // 970-980: the shared campaign map of a co-op session (src/coop_map.h): the lobby row, the map's lines, the chat
    // (src/coop_chat.h) and the host's briefing video on a guest.
    ADV_MAP_OPEN = 970,
    ADV_MAP_SHOWING = 971,
    ADV_MAP_WAIT_HOST = 972,
    ADV_MAP_HINT_HOST = 973,
    ADV_MAP_HINT_GUEST = 974,
    ADV_MAP_CAMPAIGN = 975,
    ADV_CHAT = 976,
    ADV_CHAT_TYPE = 977,
    ADV_CHAT_FAST = 978,
    ADV_BRIEF_NO_VIDEO = 979,
    ADV_BRIEF_WAIT_VIDEO = 980,
    // 981-988: the shared map, continued: its back button, a choice on its way, READY waiting for it, its pictures
    // missing, a cancelled briefing (guest and host), a chat line held back, a start under way.
    ADV_MAP_BACK = 981,
    ADV_MAP_PENDING = 982,
    ADV_MAP_READY_WAIT = 983,
    ADV_MAP_NO_PICTURES = 984,
    ADV_BRIEF_CANCELLED = 985,
    ADV_BRIEF_CANCEL_HOST = 986,
    ADV_CHAT_RESTORED = 987,
    ADV_MAP_START_UNDERWAY = 988,
    // 989-997: a co-op campaign's difficulty (src/coop_difficulty_game.h): the lobby's row and its three values, the
    // shared map's line (with the player count the enemy forces are scaled for), the line when the host changes it, the
    // host's hint on the map. 998-999 free.
    ADV_DIFF_ROW = 989,
    ADV_DIFF_EASY = 990,
    ADV_DIFF_NORMAL = 991,
    ADV_DIFF_HARD = 992,
    ADV_DIFF_LINE = 993,        // "%s": a difficulty
    ADV_DIFF_SCALED = 994,      // "%s %d": a difficulty, the players the enemy forces are scaled for
    ADV_DIFF_SET_HOST = 995,    // "%s": a difficulty
    ADV_DIFF_SET_GUEST = 996,   // "%s": a difficulty
    ADV_DIFF_MAP_HINT = 997,    // the host's shared map: how to change the difficulty there
    // 930-969: joining a running co-op mission (src/join_run.h): the host's switch (on / off), the lines about a friend
    // joining, the hold while it joins, the joiner's own lines and why it could not join
    ADV_JOIN_ALLOW_ON = 930,
    ADV_JOIN_ALLOW_OFF = 931,
    ADV_JOIN_JOINING = 932,
    ADV_JOIN_JOINED = 933,
    ADV_JOIN_HOLD = 934,
    ADV_JOIN_RECEIVING = 935,
    ADV_JOIN_LEFT_NO_STATE = 936,
    ADV_JOIN_LEFT_CHANGED = 937,
    ADV_JOIN_FAILED_NOTE = 938,
    ADV_JOIN_IN_PLAY = 939,
    ADV_JOIN_WAITING = 940,   // "%d": seconds expected
    // 941: a guest's route click refused because the squad's route changed first (src/remote_orders.h WHY_ROUTE)
    ADV_RORD_ROUTE = 941,
    // 950-969: the co-op campaign manifest and the campaigns' chain (src/coop_manifest_net.h): the three campaigns' names
    // (950-952 in this order), the campaign line of the shared map, a guest without the host's campaign, the next
    // campaign after a finale, a guest left out of a mission of a campaign it lacks.
    ADV_MAN_RESISTANCE = 950,
    ADV_MAN_GHORKOV = 951,
    ADV_MAN_TAERKASTEN = 952,
    ADV_MAN_CAMPAIGN = 953,   // "%s": a campaign's name
    ADV_MAN_CAMPAIGN_HOST = 954,   // "%s": a campaign's name
    ADV_MAN_MISSING = 955,   // "%s": a campaign's name
    ADV_MAN_DIFFERENT = 956,   // "%s": a campaign's name
    ADV_MAN_WAIT = 957,
    ADV_MAN_SITS_OUT = 958,   // "%s": a player
    ADV_MAN_NEXT = 959,   // "%s": a campaign's name
    ADV_MAN_SWITCHED = 960,   // "%s": a campaign's name
    ADV_MAN_LEFT_NO_CAMPAIGN = 961,
    ADV_MAN_SWITCH_FAILED = 962,
    ADV_MAN_SITS_OUT_FILES = 963,   // "%s": a player
    ADV_MAN_JOIN_NO_CAMPAIGN = 964,
    // 1030-1069: the chat inside a shared mission (src/coop_chat.h), the local co-op diagnostics (src/coop_diag.h) and the
    // host's friendly-fire option (src/coop_combat.h); 1042-1066 the Host Station's movement (src/station_flight.h).
    // 1067-1069 free.
    ADV_FF_ROW = 1030,
    ADV_FF_TIP = 1031,
    ADV_FF_MISSION = 1032,   // "%s"
    ADV_DIAG_EXPORT = 1033,
    ADV_DIAG_SAVED = 1034,   // "%s"
    ADV_DIAG_FAILED = 1035,
    ADV_CHAT_NOT_SENT = 1036,
    ADV_CHAT_KEYS = 1037,
    ADV_CHAT_JOINING = 1038,
    ADV_CHAT_UNCONFIRMED = 1039,
    ADV_DIAG_BUSY = 1040,
    ADV_FF_MAP_HINT = 1041,
    // 1070-1089: the co-op host's router helper (src/net_helper.h): the lobby row, its values, the lines under the list
    // (what it does, the home-network address and the port, the state, the internet address the router reports, what
    // to do when it did not work). 1042-1066 the Host Station's movement (below); 1090-1098 below.
    ADV_UPNP_ROW = 1070,
    ADV_UPNP_ASKING = 1071,
    ADV_UPNP_FORWARDED = 1072,
    ADV_UPNP_REFUSED = 1073,
    ADV_UPNP_NO_ROUTER = 1074,
    ADV_UPNP_TIMED_OUT = 1075,
    ADV_UPNP_TAKEN = 1076,
    ADV_UPNP_UNAVAILABLE = 1077,
    ADV_UPNP_TIP = 1078,   // "%d"
    ADV_UPNP_MSG_ASKING = 1079,   // "%d"
    ADV_UPNP_MSG_FORWARDED = 1080,   // "%d"
    ADV_UPNP_MSG_INTERNET = 1081,   // "%s"
    ADV_UPNP_MSG_NO_EXTERNAL = 1082,
    ADV_UPNP_MSG_PRIVATE = 1083,   // "%s"
    ADV_UPNP_MSG_REFUSED = 1084,   // "%d"
    ADV_UPNP_MSG_NO_ROUTER = 1085,
    ADV_UPNP_MSG_TIMED_OUT = 1086,
    ADV_UPNP_MSG_TAKEN = 1087,   // "%d"
    ADV_UPNP_MSG_BY_HAND = 1088,   // "%d"
    ADV_UPNP_ADDRESSES = 1089,   // "%s %d"
    // 1090-1098: the router helper, continued: not confirmed, a rule of this computer left alone, asking again after the
    // forwarding stopped, the profile not written, the copy key and its two results; 1099: nothing sent, the home network could not be
    // confirmed.
    ADV_UPNP_UNVERIFIED = 1090,
    ADV_UPNP_EXISTING = 1091,
    ADV_UPNP_MSG_UNVERIFIED = 1092,   // "%d"
    ADV_UPNP_MSG_EXISTING = 1093,   // "%d"
    ADV_UPNP_MSG_AGAIN = 1094,
    ADV_UPNP_SAVE_FAILED = 1095,
    ADV_UPNP_COPY_KEY = 1096,   // "%s"
    ADV_UPNP_COPIED = 1097,   // "%s"
    ADV_UPNP_COPY_FAILED = 1098,
    ADV_UPNP_MSG_NOT_CONFINED = 1099,   // the exchange could not be kept to the home network: nothing sent
    // 1100-1139: a saved co-op game (src/coop_save.h, src/coop_save_net.h): the host's in-mission row, its lines and the
    // guests' line; the lobby's saved-game row, its list and the guest's line; why a save cannot be loaded (one text per
    // src/coop_save.h Verdict); the resume's lines. 1102, 1106, 1111, 1125, 1127 take one text (a mission, a campaign,
    // a reason).
    ADV_SAVE_MENU_ROW = 1100,
    ADV_SAVE_HOST_SAVED = 1101,
    ADV_SAVE_SAVED_HOST = 1102,
    ADV_SAVE_NOT_NOW = 1103,
    ADV_SAVE_ROW = 1104,
    ADV_SAVE_NONE = 1105,
    ADV_SAVE_LIST_HEAD = 1106,
    ADV_SAVE_LIST_EMPTY = 1107,
    ADV_SAVE_SINGLE = 1108,
    ADV_SAVE_RESUME = 1109,
    ADV_SAVE_GUEST_ROW = 1110,
    ADV_SAVE_CHOSEN = 1111,
    ADV_SAVE_CLEARED = 1112,
    ADV_SAVE_FIXED = 1113,
    ADV_SAVE_V_SINGLE = 1114,
    ADV_SAVE_V_COOP = 1115,
    ADV_SAVE_V_DAMAGED = 1116,
    ADV_SAVE_V_NEWER = 1117,
    ADV_SAVE_V_CAMPAIGN = 1118,
    ADV_SAVE_V_CONTENT = 1119,
    ADV_SAVE_V_RULES = 1120,
    ADV_SAVE_V_PROGRESS = 1121,
    ADV_SAVE_V_HOST = 1122,
    ADV_SAVE_HOST_LOADING = 1123,
    ADV_SAVE_LOAD_FAILED = 1124,
    ADV_SAVE_RESUMED = 1125,
    ADV_SAVE_LIST_HINT = 1126,
    ADV_SAVE_REFUSED = 1127,
    ADV_SAVE_GUEST_HINT = 1128,
    ADV_SAVE_DROPPED = 1129,
    ADV_SAVE_V_MISSION = 1130,
    ADV_SAVE_PLAYERS_SINCE = 1131,
    ADV_SAVE_ASK_RESTART = 1132,
    ADV_SAVE_NO_FOLDER = 1133,
    ADV_SAVE_NO_READBACK = 1134,
    ADV_SAVE_MAP_HINT = 1135,
    ADV_SAVE_PAGE = 1136,
    ADV_SAVE_HOLD = 1137,
    ADV_SAVE_MAP_LINE = 1138,
    ADV_SAVE_LOAD_FAILED_GUEST = 1139,
    // 1174-1177: the host deletes one of its co-op saves from the lobby's list (asked once more first)
    ADV_SAVE_DELETE_ASK = 1174,      // "%s" (the save: mission - date)
    ADV_SAVE_DELETED = 1175,         // "%s"
    ADV_SAVE_DELETE_FAILED = 1176,
    ADV_SAVE_LIST_HINT_DEL = 1177,
    // 1140-1143: a friend whose game could not accept the host's mission state (its own line, the host's note), and a
    // guest whose connection to the host was lost (in the mission, on the title)
    ADV_JOIN_LEFT_REFUSED = 1140,
    ADV_JOIN_REFUSED_NOTE = 1141,   // "%s"
    ADV_SHARED_END_CONN_LOST = 1142,
    ADV_COOP_HOST_CONN_LOST = 1143,
    // 1144-1147: a guest the host let go because it stopped hearing it, and one the host removed (in the mission, on the
    // title): a live host's removal is never told as the host leaving
    ADV_SHARED_END_DROPPED = 1144,
    ADV_COOP_HOST_DROPPED = 1145,
    ADV_SHARED_END_REMOVED = 1146,
    ADV_COOP_HOST_REMOVED = 1147,
    // 1148: a lobby row's player who sits out the host's campaign (it cannot play it) instead of READY / Not ready
    ADV_MAN_SITS_OUT_TAG = 1148,
    // 1149-1162: co-op invite codes (src/invite_code.h): the host's row and its lines, the join row, the guest's lines
    ADV_INVITE_ROW_HOME = 1149,
    ADV_INVITE_ROW_NET = 1150,
    ADV_INVITE_HOME = 1151,
    ADV_INVITE_NET = 1152,
    ADV_INVITE_HOLDS = 1153,   // "%s"
    ADV_INVITE_COPY_KEY = 1154,
    ADV_INVITE_NONE = 1155,
    ADV_INVITE_ADDRESS = 1156,
    ADV_INVITE_HINT_JOIN = 1157,
    ADV_INVITE_BAD = 1158,
    ADV_INVITE_NEWER = 1159,
    ADV_INVITE_NO_ADDRESS = 1160,
    ADV_INVITE_OTHER_PORT = 1161,   // "%d" "%d"
    ADV_INVITE_COPY_FAILED = 1162,
    // 1163-1165: Join a mission's mode row (host address / invite code), its pointer, a refused paste
    ADV_INVITE_JOIN_WITH = 1163,
    ADV_INVITE_LOOKS_LIKE = 1164,
    ADV_INVITE_PASTE_BAD = 1165,
    // 1166-1168: the internet invite code with the hosted game's join key (src/invite_code.h version 3): what it holds,
    // that joiners need it, a refused code from an earlier hosted game
    ADV_INVITE_HOLDS_KEY = 1166,   // "%s"
    ADV_INVITE_KEY_NEEDED = 1167,
    ADV_INVITE_KEY_OLD = 1168,
    ADV_INVITE_OUTSIDE = 1169,       // "%s" (On / Off)
    // 1170-1171: a join refused because the host needs its join secret (src/net_join.h REFUSE_SECRET)
    ADV_NET_REFUSED_SECRET = 1170,
    ADV_NET_SECRET_HINT = 1171,
    ADV_INVITE_OUTSIDE_OFF = 1172,
    ADV_INVITE_TYPED_ADDRESS = 1173,
    // 1180-1199: joining over the internet without router setup (src/net_punch.h, src/reply_code.h): the host's row and
    // its states (shared with the guest's reply code row), the host's lines, the guest's lines
    ADV_PUNCH_ROW = 1180,
    ADV_PUNCH_V_ASKING = 1181,
    ADV_PUNCH_V_READY = 1182,
    ADV_PUNCH_V_OPENING = 1183,
    ADV_PUNCH_V_OPEN = 1184,
    ADV_PUNCH_V_FAILED = 1185,
    ADV_PUNCH_V_CHANGES = 1186,
    ADV_PUNCH_TIP_OFF = 1187,
    ADV_PUNCH_ASKING = 1188,
    ADV_PUNCH_TIP_READY = 1189,
    ADV_PUNCH_CHANGES = 1190,
    ADV_PUNCH_NO_SERVER = 1191,
    ADV_PUNCH_TIP_OPENING = 1192,
    ADV_PUNCH_TIP_OPEN = 1193,
    ADV_PUNCH_TIP_FAILED = 1194,
    ADV_PUNCH_REPLY_BAD = 1195,
    ADV_PUNCH_REPLY_ROW = 1196,
    ADV_PUNCH_GUEST_READY = 1197,
    ADV_PUNCH_GUEST_CHANGES = 1198,
    ADV_PUNCH_GUEST_FAILED = 1199,
    ADV_PUNCH_REJOIN_CLOSED = 1178,   // (a free id below the block above)
    // 1200-: the co-op tidy-up (2026-12-12): 1200-1202 the guest's wait for the host's paste of its reply code
    ADV_PUNCH_GUEST_WAIT = 1200,   // "%d": seconds left
    ADV_PUNCH_GUEST_QUIET = 1201,
    ADV_PUNCH_GUEST_GONE = 1202,
    ADV_PUNCH_ALL_PENDING = 1203,   // 1203: the host's paste while every free seat has a code pending
    ADV_PUNCH_ON_SESSION = 1204,   // 1204: a reply code pasted while the row was Off
    ADV_REACH_ROW = 1205,   // 1205-1215: the host lobby's "Can friends reach me?" line and its lines
    ADV_REACH_CHECKING = 1206,
    ADV_REACH_NOAUTO = 1207,
    ADV_REACH_ROUTER = 1208,
    ADV_REACH_CODES = 1209,
    ADV_REACH_INNER = 1210,   // 1210: forwarded, but the router's own address is private
    ADV_REACH_TIP_CHECKING = 1211,   // 1211-1215: the lines under the list while the row is selected
    ADV_REACH_TIP_NOAUTO = 1212,
    ADV_REACH_TIP_ROUTER = 1213,
    ADV_REACH_TIP_CODES = 1214,
    ADV_REACH_TIP_INNER = 1215,
    ADV_INVITE_SHORT_KEY = 1216,   // 1216-1239: IPv6 (2026-12-12). 1216-1217: the host's invite row with an IPv6 address:
    ADV_INVITE_BOTH_KEY = 1217,    // S (the controller's RB) chooses the shorter IPv4 code or the IPv4 and IPv6 one
    // 1240-1256: the co-op page in VR (src/coop_keypad.h; 1216-1239 are kept for the IPv6 work): its hints, the host row's reason,
    // the read-only chat, the reply code's row and card, the keypad's lines and key captions
    ADV_VR_HINT = 1240,
    ADV_VR_HINT_JOIN = 1241,
    ADV_VR_HOST_LATER = 1242,      // (unused now; the id stays reserved)
    ADV_VR_CHAT_READONLY = 1243,   // (unused now; the id stays reserved)
    ADV_VR_REPLY_ROW = 1244,
    ADV_VR_PAD_HINT = 1245,
    ADV_VR_PAD_OK = 1246,
    ADV_VR_PAD_TYPO = 1247,
    ADV_VR_PAD_NEWER = 1248,
    ADV_VR_PAD_TYPING = 1249,   // "%d"
    ADV_VR_KEY_SPACE = 1250,
    ADV_VR_KEY_BACK = 1251,
    ADV_VR_KEY_CLEAR = 1252,
    ADV_VR_KEY_CANCEL = 1253,
    ADV_VR_KEY_DONE = 1254,
    ADV_VR_CARD_HEAD = 1255,
    ADV_VR_CARD_LINE = 1256,
    ADV_VR_QUICK = 1257,
    ADV_VR_HELP = 1258,
    ADV_VR_COMING = 1259,
    ADV_VR_THANKS = 1260,
    ADV_VR_REPLY = 1261,
    ADV_VR_REPLY_HINT = 1262,
    ADV_VR_INVITE_HINT = 1263,
    ADV_VR_DELETE = 1264,
    ADV_VR_DELETE_PICK = 1265,
    ADV_VR_DELETE_CONFIRM = 1266,
    ADV_VR_NEXT = 1267,
    ADV_VR_CANCEL = 1268,
    ADV_VR_AWAY = 1269,
    ADV_VR_BACK = 1270,
    ADV_FLOW_HOST_AWAY = 1300,   // 1300 on: the headset's presence. A guest's pause line while the host's headset is off
    ADV_SHARED_END_HOST_ASLEEP = 1301,   // a guest: the host went silent after its headset was taken off
    ADV_COOP_LOST_ASLEEP = 1302,   // "%s": a player whose headset was taken off went silent
    ADV_COOP_SELF_ASLEEP = 1303,   // "%s": the connection ended while this player's own headset was off
    // 1304-1311: pings in a co-op mission (src/coop_ping.h)
    ADV_PING_INPUT = 1304,   // input list: the ping key
    ADV_PING_LOOK = 1305,   // a ping on a place
    ADV_PING_HELP = 1306,   // a ping on an own or allied unit or building
    ADV_PING_ATTACK = 1307,   // a ping on an enemy unit, station or building
    ADV_PING_DIST = 1308,   // "%s": the distance in sectors, one decimal
    ADV_PING_SHOW = 1309,   // Options, Game page
    ADV_PING_SHOW_HINT = 1310,   // its hint
    ADV_PING_SENT = 1311,   // "%s": the kind of a ping this player made (Look here ...)
    // 1312-1321: turning the Host Station (src/station_turn.h)
    ADV_TURN_ROW = 1312,   // the lobby row and the shared map line
    ADV_TURN_LINE = 1313,   // "%s": Off / On
    ADV_TURN_SET_HOST = 1314,   // "%s": Off / On
    ADV_TURN_SET_GUEST = 1315,   // "%s": Off / On
    ADV_TURN_MAP_HINT = 1316,   // the shared map line's keys
    ADV_TURN_TIP = 1317,   // the lobby row's help
    ADV_TURN_MISSION = 1318,   // "%s": Off / On; the mission's notice
    ADV_TURN_BUSY = 1319,   // "%s": the player turning the station now
    ADV_TURN_OPT = 1320,   // Options, Game page: single player
    ADV_TURN_OPT_HINT = 1321,   // its hint
    ADV_STN_ROW = 1042,
    ADV_STN_TELEPORTS = 1043,
    ADV_STN_FLIES = 1044,
    ADV_STN_LINE = 1045,   // "%s"
    ADV_STN_SET_HOST = 1046,   // "%s"
    ADV_STN_SET_GUEST = 1047,   // "%s"
    ADV_STN_MAP_HINT = 1048,
    ADV_STN_TIP = 1049,
    ADV_STN_MISSION = 1050,   // "%s"
    ADV_STN_FLY_HERE = 1051,
    ADV_STN_FLY_STARTED = 1052,
    ADV_STN_LOST_PILOT = 1053,   // "%s"
    ADV_STN_NO_ROUTE = 1054,
    ADV_STN_SITE_TAKEN = 1055,
    ADV_STN_PILOT_LEFT = 1056,
    ADV_STN_WHY_STALE = 1057,
    ADV_STN_WHY_CLOSE = 1058,
    ADV_STN_WHY_SITE = 1059,
    ADV_STN_RESERVE = 1060,
    ADV_STN_MAP_FLYING = 1061,
    ADV_STN_MAP_SETTLING = 1062,
    ADV_STN_MAP_ARRIVED = 1063,
    ADV_STN_MAP_NO_ROUTE = 1064,
    ADV_STN_MAP_SITE = 1065,
    ADV_STN_MAP_PILOT = 1066,
    // 1363 on: the co-op comfort block (1304-1362 left to the block before it). 1363-1373: the debriefing's co-op awards
    // (src/coop_awards.h): the Options row, the heading, one title each (names "%s", figures "%d")
    ADV_AWARDS_ROW = 1363,
    ADV_AWARDS_HEAD = 1364,
    ADV_AWARD_TOP_GUN = 1365,
    ADV_AWARD_NECK = 1366,
    ADV_AWARD_CLEAN = 1367,
    ADV_AWARD_STATION = 1368,
    ADV_AWARD_IRON = 1369,
    ADV_AWARD_SHARP = 1370,
    ADV_AWARD_WINGMAN = 1371,
    ADV_AWARD_ALLROUND = 1372,
    ADV_AWARD_SCRAP = 1373,
    // 1374-1380: the first co-op mission's card (src/newcomer.h): its heading and lines; "%s" = the player's own key
    ADV_COOP_CARD_HEAD = 1374,
    ADV_COOP_CARD_SHARE = 1375,
    ADV_COOP_CARD_JUMP = 1376,
    ADV_COOP_CARD_COLOUR = 1377,
    ADV_COOP_CARD_CHAT = 1378,
    ADV_COOP_CARD_PAUSE = 1379,
    ADV_COOP_CARD_CLOSE = 1380,
    // 1381-1384: codes hidden on screen (src/code_mask.h): the Options row, the word on a hidden code, the co-op
    // page's hint ("%s" = the key to hold) and its H line ("%s" = On / Off)
    ADV_HIDE_CODES_ROW = 1381,
    ADV_HIDE_CODES_SHOW = 1382,
    ADV_HIDE_CODES_HINT = 1383,
    ADV_HIDE_CODES_KEY = 1384,
    // 1385-1387: the players' colours (src/coop_tactical.h SeatColour): the Options row and its two values
    ADV_COLOURS_ROW = 1385,
    ADV_COLOURS_STANDARD = 1386,
    ADV_COLOURS_SAFE = 1387,
    // 1388-1399: the enemy forces by players (src/coop_difficulty_game.h): the host's lobby row, the plain words for each
    // difficulty and for the forces, the summary ("%s" = the difficulty, the forces' sentence), what host and guests are told
    // ("%s" = On / Off) and the map's hint
    ADV_SCALE_ROW = 1388,
    ADV_DIFF_DESC_EASY = 1389,
    ADV_DIFF_DESC_NORMAL = 1390,
    ADV_DIFF_DESC_HARD = 1391,
    ADV_FORCES_USUAL = 1392,
    ADV_FORCES_QUARTER = 1393,
    ADV_FORCES_HALF = 1394,
    ADV_FORCES_OFF = 1395,
    ADV_DIFF_SUMMARY = 1396,
    ADV_SCALE_SET_HOST = 1397,
    ADV_SCALE_SET_GUEST = 1398,
    ADV_SCALE_MAP_HINT = 1399,
    // 1400-1499: the co-op status line and plain errors (src/coop_status.h), the tidy lobby, the automatic network set-up
    // and the invite message (src/coop_page.cpp).
    ADV_ST_MENU = 1400,
    ADV_ST_HOST_PAGE = 1401,
    ADV_ST_SAVES = 1402,
    ADV_ST_JOIN_IDLE = 1403,
    ADV_ST_LOOKING = 1404,
    ADV_ST_LOOKING_ANY = 1405,
    ADV_ST_JOINING = 1406,
    ADV_ST_JOINING_ANY = 1407,
    ADV_ST_GUEST_IN = 1408,
    ADV_ST_GUEST_IN_ANY = 1409,
    ADV_ST_GUEST_IN_VR = 1410,
    ADV_ST_GUEST_IN_VR_ANY = 1411,
    ADV_ST_GUEST_READY = 1412,
    ADV_ST_GUEST_READY_ANY = 1413,
    ADV_ST_HOST_ALONE = 1414,
    ADV_ST_HOST_JOINING = 1415,
    ADV_ST_HOST_NOTREADY = 1416,
    ADV_ST_HOST_ALLREADY = 1417,
    ADV_ST_NOANSWER_NAMED = 1418,
    ADV_ST_NOANSWER = 1419,
    ADV_ST_NOANSWER_DO_NAMED = 1420,
    ADV_ST_NOANSWER_DO = 1421,
    ADV_ST_NOANSWER_ADDR = 1422,
    ADV_ST_VERSION_GUEST = 1423,
    ADV_ST_VERSION_GUEST_ANY = 1424,
    ADV_ST_VERSION_BUILD = 1425,
    ADV_ST_VERSION_BUILD_ANY = 1426,
    ADV_ST_VERSION_DO = 1427,
    ADV_ST_VERSION_HOST = 1428,
    ADV_ST_FULL = 1429,
    ADV_ST_FULL_ANY = 1430,
    ADV_ST_STARTED = 1431,
    ADV_ST_STARTED_ANY = 1432,
    ADV_ST_OLD_INVITE = 1433,
    ADV_ST_OLD_INVITE_ANY = 1434,
    ADV_ST_HOST_ENDED = 1435,
    ADV_ST_HOST_ENDED_ANY = 1436,
    ADV_ST_TRY_AGAIN = 1437,
    ADV_ST_DIAG_ROW = 1438,
    ADV_ST_READY_ROW = 1440,
    ADV_ST_READY_KEY = 1441,
    ADV_ST_READY_UNDO = 1442,
    ADV_ST_YOU = 1443,
    ADV_ST_NOT_READY_YET = 1444,
    ADV_ST_JOINING_TAG = 1445,
    ADV_ST_GUEST_HINT = 1446,
    ADV_ST_GUEST_HINT_ANY = 1447,
    ADV_ST_MENU_INVITE = 1448,
    ADV_ST_MENU_JOIN = 1449,
    ADV_ST_MENU_HELP = 1450,
    ADV_ST_START = 1451,
    ADV_ST_START_WAIT = 1452,
    ADV_ST_COPY_AGAIN = 1453,
    ADV_ST_MORE = 1454,
    ADV_ST_MORE_TAG = 1455,
    ADV_ST_MORE_TAG_GUEST = 1456,
    ADV_ST_NETWORK = 1457,
    ADV_ST_FREE_SEAT = 1458,
    ADV_ST_NET_HINT = 1459,
    ADV_ST_HOST_ALONE2 = 1460,
    ADV_ST_DIAG_SAVED = 1439,
    ADV_ST_NET_CHECKING = 1461,
    ADV_ST_NET_DIRECT = 1462,
    ADV_ST_NET_REPLY = 1463,
    ADV_ST_NET_HOME = 1464,
    ADV_ST_MSG_1 = 1466,
    ADV_ST_MSG_2 = 1467,
    ADV_ST_MSG_3 = 1468,
    ADV_ST_COPIED_WAIT = 1469,
    ADV_ST_COPIED_TAG = 1470,
    ADV_ST_PASTED = 1471,
    ADV_ST_PASTED_ANY = 1472,
    ADV_ST_PASTE_TWO = 1473,
    ADV_ST_PASTE_LONG = 1474,
    ADV_ST_PASTE_NONE = 1475,
    ADV_ST_MENU_INVITE_TAG = 1476,
    ADV_ST_MENU_JOIN_TAG = 1477,
    ADV_ST_MENU_CONTINUE = 1478,
    ADV_ST_INVITE_HINT = 1479,
    // 1480-1499 and 1540-1579: the feedback box's board row, the co-op lobby after a mission, the look card
    ADV_FB_BOARD = 1480,
    ADV_FB_BOARD_WHAT = 1481,
    ADV_ST_NET_HINT_HOST = 1465,
    ADV_ST_BACK_GUEST = 1482,
    ADV_ST_BACK_HOST_WAIT = 1483,
    ADV_ST_BACK_HOST_READY = 1484,
    ADV_ST_BACK_HOST_ALONE = 1485,
    ADV_TIP_LOOK_KEY = 1486,
    ADV_TIP_LOOK_MENU = 1487,
    ADV_TIP_LOOK_PAD = 1488,
    ADV_COOP_MISSION_MAPKEY = 1489,   // the host lobby's Mission row: Enter opens the shared map
    // 1660-1699: the first run: a join link's question on the title (1660-1663), the end of Training 1 / 2
    // (1664-1672), the training step line (1673-1677, 1681), the campaign map's training cue (1678-1680)
    ADV_JL_TITLE = 1660,
    ADV_JL_LINE = 1661,
    ADV_JL_JOIN = 1662,
    ADV_JL_BACK = 1663,
    ADV_TR_DONE1 = 1664,
    ADV_TR_DONE2 = 1665,
    ADV_TR_NEXT2 = 1666,
    ADV_TR_NEXT3 = 1667,
    ADV_TR_GO2 = 1668,
    ADV_TR_GO3 = 1669,
    ADV_TR_MAP = 1670,
    ADV_TR_STAY = 1671,
    ADV_TR_NOT_OPEN = 1672,
    ADV_STEP_CREATE = 1673,
    ADV_STEP_CHOOSE = 1674,
    ADV_STEP_PLACE = 1675,
    ADV_STEP_DONE = 1676,
    ADV_STEP_HIDE = 1677,
    ADV_GLOBE_PLAY1 = 1678,
    ADV_GLOBE_HINT = 1679,
    ADV_GLOBE_STATE = 1680,
    ADV_STEP_REPLAY = 1681,
    // Up to 1399 for the blocks of the next releases (ADV_MAX below; 780-799 the four-seat co-op foundation, 800-1199 the
    // later co-op waves, 1200 on the co-op tidy-up and what follows).
    // 550-552: CONTINUE on the title (src/continue_logic.h): the button; its caption line, the campaign map with the
    // mission it chooses ("Campaign map: <mission>"), or the map alone when no mission is open.
    ADV_TITLE_CONTINUE = 550,
    ADV_CONTINUE_MAP_MISSION = 551,
    ADV_CONTINUE_MAP = 552,
    // 570-609: co-op and network play (reserved 2026-11-30; 565-569 stay free for hotfixes). 570-584: joining a
    // network game (src/net_join.h): why a join was refused, the two versions, the host's address, waiting for a
    // player's data check; 585-608: SKIRMISH (below).
    ADV_NET_REFUSED_STARTED = 570,
    ADV_NET_REFUSED_FULL = 571,
    ADV_NET_REFUSED_VERSION = 572,
    ADV_NET_VERSION_PAIR = 573,
    ADV_NET_REFUSED_DATA = 574,
    ADV_NET_DATA_HINT = 575,
    ADV_NET_REFUSED_NAME = 576,
    ADV_NET_NO_ANSWER = 577,
    ADV_NET_NO_ANSWER_HINT = 578,
    ADV_NET_SEND_FAILED = 579,
    ADV_NET_SEND_FAILED_HINT = 580,
    ADV_NET_OLDER_VERSION = 581,
    ADV_NET_HOST_ADDRESS = 582,
    ADV_NET_GUEST_REFUSED = 583,
    ADV_NET_WAIT_DATA = 584,      // unused since the data check became a warning (kept: the id stays taken)
    // 585-608: SKIRMISH (src/skirmish_page.h, src/skirmish.h): the title button and its tip, the page's rows, its
    // messages, the result, the map title and the mission-start line; 609-610 below.
    ADV_SKIRMISH = 585,
    ADV_SKIRMISH_TIP = 586,
    ADV_SKIRMISH_MAP = 587,
    ADV_SKIRMISH_FACTION = 588,
    ADV_SKIRMISH_ENEMY = 589,
    ADV_SKIRMISH_ALLY = 590,
    ADV_SKIRMISH_OFF = 591,
    ADV_SKIRMISH_START = 592,
    ADV_SKIRMISH_HINT = 593,
    ADV_SKIRMISH_NO_ENEMY = 594,
    ADV_SKIRMISH_ONE_ALLY = 595,
    ADV_SKIRMISH_CANNOT = 596,
    ADV_SKIRMISH_WON = 597,
    ADV_SKIRMISH_LOST = 598,
    ADV_SKIRMISH_LEFT = 599,
    ADV_SKIRMISH_TIME = 600,
    ADV_SKIRMISH_SCORE = 601,
    ADV_SKIRMISH_YOU = 602,
    ADV_SKIRMISH_MAP_ALLY = 603,
    ADV_SKIRMISH_LEGEND = 604,
    ADV_SKIRMISH_LEGEND_ENEMY = 605,
    ADV_SKIRMISH_NOMAPS = 606,
    ADV_SKIRMISH_FAILED = 607,
    ADV_SKIRMISH_BUDGET = 608,
    // 609-610: SKIRMISH, continued (a map that could not be loaded; the result page's hint). The co-op block goes on at
    // 611 (610 used here; the table holds ids up to ADV_MAX - 1).
    ADV_SKIRMISH_LOADFAIL = 609,
    ADV_SKIRMISH_RESULT_HINT = 610,
    // 1500-1529: Windows Firewall and co-op hosting (packaging/windows/launcher/firewall.ps1): the line for the host's
    // status line on Windows, and the hint when friends get no answer
    ADV_FW_ALLOW = 1500,
    ADV_FW_HINT = 1501,
    // 1580-1619: a friend in the host's own home with the internet invite (src/home_join.h) and the reply-code steps on
    // the status line and the host's lobby (src/coop_page.cpp). 1580-1588: the home network's look and the host's summary.
    ADV_HJ_HOME_LOOK = 1580,
    ADV_HJ_HOME_LOOK_ANY = 1581,
    ADV_HJ_HOME_SLOW = 1582,
    ADV_HJ_HOME_CHECK = 1583,
    ADV_HJ_HOME_FAIL = 1584,
    ADV_HJ_HOME_FAIL_DO = 1585,
    ADV_HJ_HOME_NOADDR = 1586,
    ADV_HJ_NET_DIRECT_NH = 1587,
    ADV_HJ_NET_REPLY_NH = 1588,
    // 1589-1611: the reply step on both screens (src/reply_step.h): the guest's numbered steps, the host's prompt, the
    // row on the lobby and the refusals; the invite copied and the join page's first line.
    ADV_HJ_REPLY_STEPS = 1589,
    ADV_HJ_REPLY_STEPS_ANY = 1590,
    ADV_HJ_REPLY_SENT = 1591,
    ADV_HJ_REPLY_SENT_ANY = 1592,
    ADV_HJ_REPLY_CAME = 1593,
    ADV_HJ_REPLY_CAME_ANY = 1594,
    ADV_HJ_HOST_WAIT_OUT = 1595,
    ADV_HJ_HOST_CLIP = 1596,
    ADV_HJ_ROW_PASTE = 1597,
    ADV_HJ_ROW_PASTE_KEY = 1598,
    ADV_HJ_ROW_PASTE_CLIP = 1599,
    ADV_HJ_TAKEN = 1600,
    ADV_HJ_OPEN_FAILED = 1601,
    ADV_HJ_REFUSE_INVITE = 1602,
    ADV_HJ_REFUSE_TEXT = 1603,
    ADV_HJ_REFUSE_TYPO = 1604,
    ADV_HJ_REFUSE_OLD = 1605,
    ADV_HJ_REFUSE_NEWER = 1606,
    ADV_HJ_JOINED = 1607,
    ADV_HJ_COPIED_WAIT = 1608,
    ADV_HJ_JOIN_IDLE = 1609,
    ADV_HJ_REPLY_ROW = 1610,
    // 1611-1612: no internet on the guest's computer: the host is looked for on the home network (src/home_join.h).
    ADV_HJ_OFFLINE_LOOK = 1611,
    ADV_HJ_OFFLINE_LOOK_ANY = 1612,
    // 1613-1619, 1720-1729: the co-op page's step strip and who-sends-what cue (src/coop_steps.h).
    ADV_STEP_COPY = 1613,
    ADV_STEP_SEND = 1614,
    ADV_STEP_FRIEND = 1615,
    ADV_STEP_START = 1616,
    ADV_STEP_NO_DIRECT = 1617,
    ADV_STEP_PASTE_REPLY = 1618,
    ADV_STEP_PASTE_INVITE = 1619,
    ADV_STEP_CONNECT = 1720,
    ADV_STEP_SEND_REPLY = 1721,
    ADV_STEP_READY = 1722,
    ADV_WHO_YOU = 1723,
    ADV_WHO_FRIEND = 1724,
    ADV_WHO_HOST = 1725,
    ADV_WHO_YOUR_INVITE = 1726,
    ADV_WHO_THEIR_INVITE = 1727,
    ADV_WHO_YOUR_REPLY = 1728,
    ADV_WHO_THEIR_REPLY = 1729,
    // 1700-1719: screen fit (src/display_layout.h): what the Aspect row's current choice does, shown on hover in the
    // Reforged look (yw_func2.cpp ShowToolTip 1242).
    ADV_ASPECT_HINT_AUTO43 = 1700,
    // 1701: free (was the older Auto rule's hint; the hint shows in the Reforged look only, where Auto is AUTO43)
    ADV_ASPECT_HINT_KEEP43 = 1702,
    ADV_ASPECT_HINT_FILL = 1703,
    ADV_ASPECT_HINT_STRETCH = 1704,
    // 1730: the copy confirmation while codes are hidden on screen (src/coop_page.cpp; it names no code or address).
    ADV_COPIED_HIDDEN = 1730,
    // 1731: the host's invite copy waiting for a fresh check of its internet address (src/coop_page.cpp CopyWaitsForCheck).
    ADV_COPY_CHECKING = 1731,
    // 1732-1741: Start waits for every friend; only a confirmed question leaves one behind (src/lobby_guard.h, coop_page.cpp HostShowBriefing).
    ADV_LG_WAIT_ONE = 1732,
    ADV_LG_WAIT_MANY = 1733,
    ADV_LG_WAIT_LINE = 1734,
    ADV_LG_AND = 1735,
    ADV_LG_ASK_WITHOUT = 1736,
    ADV_LG_WAIT = 1737,
    ADV_LG_GO_WITHOUT = 1738,
    ADV_LG_WITHOUT_TIP = 1739,
    ADV_LG_SAVE_WAIT = 1740,
    ADV_LG_WAIT_HINT = 1741,
    // 1742-1753: Back, Leave and the invite option in the co-op lobby ask first (src/lobby_guard.h, coop_page.cpp Back, AskRows).
    ADV_LG_ASK_END = 1742,
    ADV_LG_ASK_LEAVE = 1743,
    ADV_LG_STAY = 1744,
    ADV_LG_END = 1745,
    ADV_LG_LEAVE = 1746,
    ADV_LG_STAY_TIP = 1747,
    ADV_LG_OUTSIDE_ROW = 1748,
    ADV_LG_ASK_RELAX = 1749,
    ADV_LG_KEEP = 1750,
    ADV_LG_RELAX = 1751,
    ADV_LG_RELAX_TIP = 1752,
    ADV_LG_OUTSIDE_TIP = 1753,
    // 1754-1760: the rejoin after a mission says which attempt, the last event and the next step, with Stop (src/lobby_guard.h Rejoin, coop_page.cpp RejoinRows).
    ADV_RJ_LINE = 1754,
    ADV_RJ_LAST = 1755,
    ADV_RJ_NEXT = 1756,
    ADV_RJ_TRYING = 1757,
    ADV_RJ_STOP = 1758,
    ADV_RJ_TIP = 1759,
    ADV_RJ_STOPPED = 1760,
    // 1761: the address box's hint in short, when the full one and a message do not fit under the list (coop_page.cpp HintLines).
    ADV_JOIN_HINT_SHORT = 1761,
    // 1762: the host ended the session after a mission: what to do next (coop_page.cpp ToJoinPage).
    ADV_RJ_ENDED_NEXT = 1762,
    // 1763-1766: the host ended the game after a mission: the status line and what counted (coop_page.cpp ToJoinPage, coop_status.h).
    ADV_RJ_ENDED_LINE = 1763,
    ADV_RJ_ENDED_LINE_ANY = 1764,
    ADV_RJ_COUNTED = 1765,
    ADV_RJ_COUNTED_ANY = 1766,
    // 1767-1772: review fixes: an end with no cause, the end of the rejoin tries, Start again past friends not ready (coop_page.cpp).
    ADV_RJ_UNKNOWN = 1767,
    ADV_RJ_GAVE_UP = 1768,
    ADV_RJ_GAVE_UP_NEXT = 1769,
    ADV_RJ_GAVE_UP_REPLY = 1770,
    ADV_LG_START_AGAIN = 1771,
    ADV_LG_MAP_START_AGAIN = 1772,
    ADV_LG_START_HINT = 1773,
    // 1774-1779 and 1682-1684 (the unused end of the first run's block): the host removes a friend from the game in the
    // lobby (coop_page.cpp ASK_REMOVE, src/lobby_guard.h).
    ADV_RM_ASK = 1774,
    ADV_RM_KEEP = 1775,
    ADV_RM_REMOVE = 1776,
    ADV_RM_BACK_TIP = 1777,
    ADV_RM_ROW_TIP = 1778,
    ADV_RM_WAIT_TIP = 1779,
    ADV_RM_NOTE = 1682,
    ADV_RM_GONE = 1683,
    ADV_RM_NOTE_RESUME = 1684,
    // 1780-1819: games on your home network (src/lan_find.h, src/coop_page_lanfind.h, src/lan_ask.h): Join a friend's
    // list, its quiet lines, what stops a join, the host's option, the strip's step, the count line, the host's Off line
    // (1801), the host's requests and the guest's lines about them (1802-1809), a keyless join refused as private
    // (1810-1811), an Off not saved, a search that could not start, a list join's Try again (1812-1814), a rejoin
    // without the key before the host takes requests (1815-1816); 1817-1819 free.
    ADV_LF_HEAD = 1780,
    ADV_LF_LOOKING = 1781,
    ADV_LF_NONE = 1782,
    ADV_LF_NONE_DO = 1783,
    ADV_LF_NO_NETWORK = 1784,
    ADV_LF_BLOCKED_MAC = 1785,
    ADV_LF_BLOCKED = 1786,
    ADV_LF_FULL = 1787,
    ADV_LF_IN_MISSION = 1788,
    ADV_LF_OTHER_VERSION = 1789,
    ADV_LF_RUNNING_OPEN = 1790,
    ADV_LF_WHY_FULL = 1791,
    ADV_LF_WHY_MISSION = 1792,
    ADV_LF_WHY_VERSION = 1793,
    ADV_LF_SHOW_ROW = 1794,
    ADV_LF_SHOW_TIP = 1795,
    ADV_LF_STATUS_PICK = 1796,
    ADV_LF_STATUS_JOIN = 1797,
    ADV_LF_HINT = 1798,
    ADV_STEP_CHOOSE_GAME = 1799,   // the step strip's first join step for a game chosen from that list
    ADV_LF_MORE = 1800,            // the list's count line: more games than rows
    ADV_LF_HOST_OFF = 1801,   // the host lobby, the option Off and nobody in yet
    ADV_LF_ASK = 1802,   // the host's lobby: a request from the home network (the joiner's callsign)
    ADV_LF_ASK_OUT = 1803,   // ... its rows
    ADV_LF_ASK_IN = 1804,
    ADV_LF_ASK_TIP = 1805,   // ... its hint
    ADV_LF_ASKING = 1806,   // the guest: waiting for the host's player
    ADV_NET_REFUSED_DENIED = 1807,   // the guest: the host's player said no (or did not answer)
    ADV_NET_DENIED_HINT = 1808,
    ADV_LF_ASK_ALSO = 1809,   // the host's request: the names waiting behind it
    ADV_LF_KEYLESS = 1810,   // a join without the key refused as private
    ADV_LF_KEYLESS_DO = 1811,   // ... what to ask the host for
    ADV_LF_SAVE_OFF = 1812,   // the host's Off could not be saved
    ADV_LF_START_FAILED = 1813,   // the search could not start
    ADV_LF_RETRY_GONE = 1814,   // Try again on a list join: the game is not listed the same way
    ADV_LF_RJ_NOT_YET = 1815,   // a rejoin without the key: the host takes no request yet (not a final refusal)
    ADV_LF_RJ_NOT_YET_DO = 1816,   // ... what to do: Connect once the host is back in the lobby
    ADV_LOCAL_INVITE = 1817,
    ADV_LOCAL_COPIED = 1818,
    ADV_LOCAL_RETRY = 1819,
    // Short invites. Spare IDs after the lobby messages.
    ADV_MEET_OPENING = 1685,
    ADV_MEET_READY = 1686,
    ADV_MEET_COPIED = 1687,
    ADV_MEET_LONG = 1688,
    ADV_MEET_LOOKUP = 1689,
    ADV_MEET_CONNECT = 1690,
    ADV_MEET_ASK_LONG = 1691,
    ADV_MEET_EXPIRED = 1692,
    ADV_MEET_FULL = 1693,
    ADV_MEET_BUSY = 1694,
    ADV_MEET_CLOSING = 1695,
    ADV_MEET_REPLY = 1696,
    ADV_MEET_HINT = 1697,
    ADV_FIELD_LOST = 1698,
    ADV_FIELD_DIRECT = 1699,
    ADV_RETURN_COPY = 1820,
    ADV_RETURN_ASK = 1821,
    ADV_RETURN_PLAY = 1822,
    ADV_RETURN_SAVE = 1823,
    ADV_RETURN_SAVED = 1824,
    ADV_RETURN_FORGET = 1825,
    ADV_RETURN_GONE = 1826,
    ADV_RETURN_RETIRE = 1827,
    ADV_RETURN_CONFIRM = 1828,
    ADV_RETURN_KNOCK = 1829,
    ADV_RETURN_CAUTION = 1830,
    ADV_RETURN_COPIED = 1831,
    ADV_RETURN_LINK = 1832,
    ADV_RETURN_READY = 1833,
    ADV_RETURN_WAIT = 1834,
    ADV_RETURN_NO = 1835,
    ADV_RETURN_AWAY = 1836,
    ADV_RETURN_TIMEOUT = 1837,
    ADV_RETURN_HOST_TIP = 1838,
    ADV_RETURN_TIP = 1839,
    ADV_RETURN_ERROR = 1840,
    ADV_RETURN_LIMIT = 1841,
    ADV_RETURN_FAILED = 1842,
    ADV_RETURN_SAVE_TIP = 1843,
    ADV_RETURN_CONNECT_TIP = 1844,
    ADV_RETURN_RETRY = 1845,
    ADV_RETURN_CHANGED = 1846,
    ADV_FIELD_NAME = 1847,
    ADV_FIELD_VISIBLE = 1848,
    ADV_FIELD_CHANGE = 1849,
    ADV_FIELD_DONE = 1850,
    ADV_FIELD_NEW = 1851,
    ADV_FIELD_EDIT = 1852,
    ADV_FIELD_CHOOSE = 1853,
    ADV_FIELD_EMPTY = 1854,
    ADV_FIELD_FAIL = 1855,
    ADV_FIELD_CODE = 1856,
    ADV_FIELD_ADDRESS = 1857,
    ADV_FIELD_REPLY = 1858,
    ADV_FIELD_CHAT = 1859,
    ADV_VS_TITLE = 1860,
    ADV_VS_STATIONS = 1861,
    ADV_VS_HELPER = 1862,
    ADV_VS_HOST = 1863,
    ADV_VS_JOIN = 1864,
    ADV_VS_LAN = 1865,
    ADV_VS_DIRECT = 1866,
    ADV_VS_ENTER = 1867,
    ADV_VS_MISMATCH = 1868,
    ADV_VS_UNAVAILABLE = 1869,
    ADV_VS_SWAP = 1870,
    ADV_VS_CODE = 1871,
    ADV_VS_COPY = 1872,
    ADV_VS_COPIED = 1873,
    ADV_VS_WAIT = 1874,
    ADV_VS_IP_HINT = 1875,
    ADV_FB_PROBLEM = 1876,
    ADV_FB_COOP_CODE = 1877,
    ADV_FB_COOP_IP = 1878,
    ADV_FB_VS_CODE = 1879,
    ADV_FB_VS_IP = 1880,
    ADV_FB_CONNECT_FAIL = 1881,
    ADV_MAX = 1882
                             // Raised from 800 (2026-12-03): every id here is 2400 + n in a .lng file; the shipped .lng files
                             // end at 2599, so the new range 3200-3399 holds nothing a retail or player file already uses.
                             // Raised from 1000 (2026-12-06) for the co-op blocks from 1000 on (3400-3499 likewise unused).
                             // Raised from 1100 (2026-12-07) for the co-op blocks from 1100 on (3500-3599 likewise unused).
                             // Raised from 1200 (2026-12-12) for the blocks from 1200 on (3600-3799 likewise unused).
                             // Raised from 1400 (2026-12-14) for the easy-join block 1400-1499 and the block 1500-1529
                             // (3800-3929 likewise unused).
                             // Raised from 1530 (2026-12-14) for the blocks up to 1619 (3930-4019 likewise unused).
};

}

#endif