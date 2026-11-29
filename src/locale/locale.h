#ifndef LOCALE_H
#define LOCALE_H

#include <string>
#include <vector>
#include <inttypes.h>

#include "strid.h"
#include "default.h"


namespace Locale {
  

class Text
{
public:
    static void SetLangDefault();
    static std::string Get(int32_t id, const std::string &def);
    
    static const size_t kMaxRecordBytes = 65535;  // what one drawn text can hold (16-bit count): longer = the built-in text
    static bool LngFileLoad(const std::string &filename);
    
    
    static std::string Tooltip(uint32_t id)
    {
        return Get(LBL_TIPS + id, DefaultStrings::Tooltips[ id ]);
    }
    
    static std::string Common(uint32_t id)
    {
        return Get(LBL_COMMON + id, DefaultStrings::Commons[ id ]);
    }
    
    static std::string Advice(uint32_t id)
    {
        return Get(LBL_ADVICE + id, DefaultStrings::Advices[ id ]);
    }
    
    static std::string KeyName(uint32_t id)
    {
        return Get(LBL_KEYNAME + id, DefaultStrings::Keynames[ id ]);
    }
    
    static std::string HUD(uint32_t id)
    {
        return Get(LBL_HUDTXT + id, DefaultStrings::HudStrings[ id ]);
    }
    
    static std::string WinName(uint32_t id)
    {
        return Get(LBL_WINNAMES + id, DefaultStrings::WinNames[ id ]);
    }
    
    static std::string Title(uint32_t id)
    {
        return Get(LBL_TITLES + id, DefaultStrings::Titles[ id ]);
    }
    
    static std::string Brief(uint32_t id)
    {
        return Get(LBL_BRIEF + id, DefaultStrings::BriefTexts[ id ]);
    }
    
    static std::string Feedback(uint32_t id)
    {
        return Get(LBL_FEEDBACK + id, DefaultStrings::Feedbacks[ id ]);
    }
    
    static std::string Dialogs(uint32_t id)
    {
        return Get(LBL_DIALOGS + id, DefaultStrings::Dialogs[ id ]);
    }
    
    static std::string Netdlg(uint32_t id)
    {
        return Get(LBL_NETDLG + id, DefaultStrings::NetDlgs[ id ]);
    }
    
    static std::string Inputs(uint32_t id)
    {
        return Get(LBL_INPUTS + id, DefaultStrings::Inputs[ id ]);
    }
    
    static std::string GlobMap(uint32_t id)
    {
        return Get(LBL_GLOBMAP + id, DefaultStrings::GlobMaps[ id ]);
    }
    
    static std::string Help(uint32_t id)
    {
        return Get(LBL_HELP + id, DefaultStrings::Helps[ id ]);
    }
    
    static std::string Advanced(uint32_t id)
    {
        return Get(LBL_ADVANCED + id, DefaultStrings::Advanced[ id ]);
    }

    // The loaded .lng gives id a text of its own (not missing, "<>" or "<OBSOLETE>").
    static bool Has(int32_t id);

    // id has a text in the player's language: the .lng's own, or the port's built-in translation
    // (builtin.h) of a text the 1998 files have no slot for.
    static bool Translated(int32_t id);

    // The game runs in English: an English catalogue (English.lng, or LANGUAGE.lng with Yes / No), or none.
    // Unsupported languages are not English (they keep their own 1998 wordings in Reworded).
    static bool English();

    // A port rewording of a 1998 text that the shipped .lng files translate: the .lng's own
    // text for the new id, else the built-in translation of the new wording, else the new English
    // wording in an English game, else the 1998 translation (never English in another language).
    static std::string Reworded(uint32_t advId, const std::string &old1998)
    {
        if ( Translated(LBL_ADVANCED + advId) || English() )
            return Advanced(advId);
        return old1998;
    }
    
    static std::string VehicleName(uint32_t id, const std::string &dflt)
    {
        return Get(LBL_VEHICLES + id, dflt);
    }
    
    static std::string BuildingName(uint32_t id, const std::string &dflt)
    {
        return Get(LBL_BUILDINGS + id, dflt);
    }
    
    static std::string NetBuildingName(uint32_t id, const std::string &dflt)
    {
        return Get(LBL_NETBUILDS + id, dflt);
    }
    
    static std::string LevelName(uint32_t id, const std::string &dflt)
    {
        return Get(LBL_LEVELNAMES + id, dflt);
    }
    
    static std::string MissionText(uint32_t id, const std::string &dflt)
    {
        return Get(LBL_MISSIONSTXT + id, dflt);
    }
    
    static std::string ToD(uint32_t id, const std::string &dflt)
    {
        return Get(LBL_TODS + id, dflt);
    }
    
    static std::string Font()
    {
        return Get(LBL_COMMON + CMN_FONT, DefaultStrings::Commons[ CMN_FONT ]);
    }
    
    static std::string SmallFont()
    {
        return Get(LBL_COMMON + CMN_SMALLFONT, DefaultStrings::Commons[ CMN_SMALLFONT ]);
    }
    
    static const std::string &GetLocaleName()
    {
        return _localeName;
    }
    
    static void SetLocaleName(const std::string &name)
    {
        _localeName = name;
    }

    // Every string of the loaded language (empty slots included), e.g. to check a font draws them all.
    static const std::vector<std::string> &All()
    {
        return _localeStrings;
    }

    // The built-in translations in use for the loaded language (empty strings where there is none;
    // all empty in English, and empty while BuiltinsOn() is false), e.g. to check a font draws them too.
    static const std::vector<std::string> &Builtins();

    // Built-in translations are used: never on the Quest / Android build; on desktop unless the gate says
    // no (a desktop VR session, set by the world at start-up).
    static bool BuiltinsOn();
    static void SetBuiltinGate(bool (*allowed)());

    // The language of the built-in translations in use ("de", "fr", "ru", "ja"; "" = none).
    static const char *BuiltinCode();

protected:
    static std::string _localeName; // locale name
    static std::vector<std::string> _localeStrings;
    static std::vector<std::string> _builtinStrings; // by id, from builtin.h for the loaded language
    static int _builtinLang;                         // Builtin::Lang
    static int _identity;                            // Builtin::Identity of the loaded catalogue
    static bool (*_builtinGate)();                   // false = no built-ins now (desktop VR)

    static void PickBuiltin();
};

}

#endif