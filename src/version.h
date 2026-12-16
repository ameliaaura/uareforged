#ifndef UA_VERSION_H
#define UA_VERSION_H

#include <string>

namespace Common {

// Identity of this port. Shown bottom-right on the title screen (where the
// original shipped a version label), in the SDL window title and in the engine
// log, so a screenshot always says which build produced it.
//
// Note for whoever touches the title screen next: the *button* in the very
// bottom-right corner is NOT a version label — it is the language requester
// (BTN_LANGUAGE, caption = locale string id 86). Every shipped .lng retires
// that id with the "<OBSOLETE>" marker, so its caption comes from the built-in
// default "LOCALE" (see Locale::Text::Get).
constexpr const char *PortName    = "Urban Assault: Reforged";
#ifdef UA_VR_NEWLOOK
constexpr const char *PortVersion = "0.9.2"; // the Quest app (UA Reforged VR)
#else
constexpr const char *PortVersion = "0.9.3";
#endif

// Short label for the title screen (the corner next to the language button) and
// anywhere else a compact identity fits better than the full one. Always made from
// PortVersion above, so it can never show an older number than the build (the engine
// credit, OpenUA, is on the About page and in the README / CREDITS).
#ifdef UA_VR_NEWLOOK
constexpr const char *ShellPrefix = "UA Reforged VR ";
#else
constexpr const char *ShellPrefix = "UA Reforged ";
#endif

#ifndef UA_RELEASE_LABEL
#define UA_RELEASE_LABEL ""
#endif

// The version as players see it: "0.9.3", or "0.9.4 beta 2" for a test release (UA_RELEASE_LABEL, set at build time)
inline std::string VersionText()
{
    const std::string label = UA_RELEASE_LABEL;
    return label.empty() ? std::string(PortVersion) : std::string(PortVersion) + " " + label;
}

inline std::string ShellLabel()
{
    return std::string(ShellPrefix) + VersionText();
}

inline std::string PortIdentity()
{
    return std::string(PortName) + " " + PortVersion;
}

}

#endif
