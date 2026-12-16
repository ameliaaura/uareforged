// Joining a network game (src/net_join.h): identities, the host's decision, what the player is shown. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/net_join_test.cpp -o net_join_test
#include "net_join.h"

#include <cstdio>
#include <string>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

int main()
{
    using namespace NetJoin;
    const std::string v093 = MakeIdent(kProtocol, VersionText("0.9.3", ""), "1a2b3c4");
    const std::string v093b = MakeIdent(kProtocol, VersionText("0.9.3", ""), "9f9f9f9");
    const std::string v094b2 = MakeIdent(kProtocol, VersionText("0.9.4", "beta 2"), "5e5e5e5");
    const std::string v094b3 = MakeIdent(kProtocol, VersionText("0.9.4", "beta 3"), "5e5e5e5");
    const std::string oldProto = MakeIdent(kProtocol - 1, VersionText("0.9.3", ""), "1a2b3c4");

    Check(v093 == "UAR|2|0.9.3|1a2b3c4", "identity text");
    Check(v094b2 == "UAR|2|0.9.4 beta 2|5e5e5e5", "beta identity text");

    Ident id;
    Check(ParseIdent(v094b2, &id) && id.protocol == kProtocol && id.version == "0.9.4 beta 2" && id.build == "5e5e5e5",
          "parse a beta identity");
    Check(!ParseIdent("", &id), "empty is not an identity");
    Check(!ParseIdent("UAR|2|0.9.3", &id), "missing build");
    Check(!ParseIdent("UAR|x|0.9.3|b", &id), "protocol must be a number");
    Check(!ParseIdent("UAR|2||b", &id), "empty version");
    Check(!ParseIdent("UAR|2|a|b|c", &id), "too many fields");
    Check(!ParseIdent("XYZ|2|a|b", &id), "wrong prefix");
    Check(!ParseIdent(std::string("UAR|2|") + std::string(300, 'a') + "|b", &id), "overlong identity");
    Check(MakeIdent(2, "0.9|3\x01", "b|x") == "UAR|2|0.9%7C3%01|b%7Cx", "separators and control bytes are escaped, not removed");
    Check(MakeIdent(2, "a|b", "x") != MakeIdent(2, "a_b", "x") && MakeIdent(2, "a%7Cb", "x") != MakeIdent(2, "a|b", "x"),
          "escaping never makes two values equal");
    Check(MakeIdent(2, "1", std::string(100, 'f')).size() > 100, "long build ids are not cut off");
    const std::string unk = MakeIdent(kProtocol, "0.9.3", kUnknownBuild);
    Check(CheckJoin(unk, unk, true, true) == REFUSE_VERSION, "a build without a known source plays with nobody");
    const std::string devA = MakeIdent(kProtocol, "0.9.3", "dev-1a2b3c4d5e6f"), relA = MakeIdent(kProtocol, "0.9.3", "1a2b3c4d5e6f");
    Check(CheckJoin(devA, devA, true, true) == REFUSE_NONE, "development builds of one commit play together");
    Check(CheckJoin(relA, devA, true, true) == REFUSE_VERSION, "a development build never plays with a release");

    // the host's decision
    Check(CheckJoin(v093, v093, true, true) == REFUSE_NONE, "same build joins");
    Check(CheckJoin(v093, v093b, true, true) == REFUSE_VERSION, "same version, other build: refused");
    Check(CheckJoin(v094b2, v094b3, true, true) == REFUSE_VERSION, "a beta only with the same beta");
    Check(CheckJoin(v094b2, v093, true, true) == REFUSE_VERSION, "beta and final do not mix");
    Check(CheckJoin(v093, oldProto, true, true) == REFUSE_VERSION, "other protocol: refused");
    Check(CheckJoin(v093, "", true, true) == REFUSE_VERSION, "a game that sends no identity (0.9.2 and older)");
    Check(CheckJoin(v093, "garbage", true, true) == REFUSE_VERSION, "garbage identity");
    Check(CheckJoin(v093, v093, false, true) == REFUSE_STARTED, "game already started");
    Check(CheckJoin(v093, v093, true, false) == REFUSE_FULL, "game full");
    Check(CheckJoin(v093, v093, false, false) == REFUSE_STARTED, "started wins over full");
    Check(CheckJoin(v093, v093b, false, false) == REFUSE_VERSION, "a different version is said first");

    // the editions of one build: the VR app (New Look) shows 0.9.2, the desktop game 0.8.7; the number is not compared
    {
        const std::string desk = MakeIdent(kProtocol, "0.8.7", "dev-0123456789ab", kSharedCap);
        const std::string vr = MakeIdent(kProtocol, "0.9.2", "dev-0123456789ab", kSharedCap);
        Check(CheckJoin(desk, vr, true, true) == REFUSE_NONE, "VR guest of the same build joins a desktop host");
        Check(CheckJoin(vr, desk, true, true) == REFUSE_NONE, "desktop guest of the same build joins a VR host");
        Check(CheckJoin(MakeIdent(kProtocol, "0.8.7", "0123456789ab"), MakeIdent(kProtocol, "0.9.2", "0123456789ab"), true, true) == REFUSE_NONE,
              "release editions of one commit (versus identity) play together");
        Check(CheckJoin(desk, MakeIdent(kProtocol, "0.9.2", "dev-ba9876543210", kSharedCap), true, true) == REFUSE_VERSION,
              "VR of another build: refused");
        Check(CheckJoin(desk, MakeIdent(kProtocol + 1, "0.9.2", "dev-0123456789ab", kSharedCap), true, true) == REFUSE_VERSION,
              "VR of another protocol: refused");
        Check(CheckJoin(desk, MakeIdent(kProtocol, "0.9.2", "dev-0123456789ab"), true, true) == REFUSE_VERSION,
              "VR without the co-op capability at a co-op host: refused");
        Check(CheckJoin(desk, MakeIdent(kProtocol, "0.9.2 beta 1", "dev-0123456789ab", kSharedCap), true, true) == REFUSE_VERSION,
              "a release label still has to match");
        Check(ReleaseLabel("0.9.4 beta 2") == "beta 2" && ReleaseLabel("0.9.3").empty(), "release label");
        Check(ShownVersion(vr, MakeIdent(kProtocol, "0.8.7", "dev-ba9876543210", kSharedCap), "?") == "0.9.2",
              "another build of the other edition: its own number is shown");
    }

    // old and new games side by side: an old game (b7e7965 and before) compares the version's number too (OldCheck below,
    // its rule as it was); the identity sent is the same text in both, so an old game sees exactly what it saw before
    {
        auto OldCheck = [](const std::string &hi, const std::string &gi) {
            Ident h, g;
            if ( gi.empty() || !ParseIdent(gi, &g) || !ParseIdent(hi, &h) )
                return REFUSE_VERSION;
            if ( g.protocol != h.protocol || g.version != h.version || g.build != h.build )
                return REFUSE_VERSION;
            if ( HasCap(h.caps, kSharedCap) && !HasCap(g.caps, kSharedCap) )
                return REFUSE_VERSION;
            return h.build == kUnknownBuild ? REFUSE_VERSION : REFUSE_NONE;
        };
        const std::string oldDesk = MakeIdent(kProtocol, "0.8.7", "dev-b7e796500000", kSharedCap);
        const std::string oldVr = MakeIdent(kProtocol, "0.9.2", "dev-b7e796500000", kSharedCap);
        const std::string newDesk = MakeIdent(kProtocol, "0.8.7", "dev-0123456789ab", kSharedCap);
        const std::string newVr = MakeIdent(kProtocol, "0.9.2", "dev-0123456789ab", kSharedCap);
        // old hosts (their own rule)
        Check(OldCheck(oldDesk, oldDesk) == REFUSE_NONE, "old desktop + old desktop of one build: still together");
        Check(OldCheck(oldDesk, oldVr) == REFUSE_VERSION && OldCheck(oldVr, oldDesk) == REFUSE_VERSION, "old editions: still apart");
        Check(OldCheck(oldDesk, newDesk) == REFUSE_VERSION && OldCheck(oldDesk, newVr) == REFUSE_VERSION, "old host refuses new builds");
        // new hosts (this rule)
        Check(CheckJoin(newDesk, newDesk, true, true) == REFUSE_NONE && CheckJoin(newDesk, newVr, true, true) == REFUSE_NONE &&
              CheckJoin(newVr, newDesk, true, true) == REFUSE_NONE, "new editions of one build: together");
        Check(CheckJoin(newDesk, oldDesk, true, true) == REFUSE_VERSION && CheckJoin(newDesk, oldVr, true, true) == REFUSE_VERSION &&
              CheckJoin(newVr, oldDesk, true, true) == REFUSE_VERSION, "new host refuses old builds");
        // the two rules differ only where the builds are equal (then both games run the same one)
        const std::string all[] = {oldDesk, oldVr, newDesk, newVr};
        for ( const std::string &a : all )
            for ( const std::string &b : all )
            {
                Ident ia, ib;
                ParseIdent(a, &ia);
                ParseIdent(b, &ib);
                if ( ia.build != ib.build )
                    Check(OldCheck(a, b) == CheckJoin(a, b, true, true), "other builds: the same refusal under either rule");
            }
        // what each side is shown on a refusal: the other's number and, when the numbers agree, the build
        Check(ShownVersion(newDesk, oldDesk, "?") == "0.8.7 (build dev-0123456789ab)", "old desktop told of a new desktop host");
        Check(ShownVersion(newVr, oldDesk, "?") == "0.9.2", "old desktop told of a new VR host");
    }

    // what the joining player sees
    const std::string older = "an older version";
    Check(ShownVersion(v094b2, v093, older) == "0.9.4 beta 2", "versions differ: just the version");
    Check(ShownVersion(v093b, v093, older) == "0.9.3 (build 9f9f9f9)", "only the build differs: the build is named");
    Check(ShownVersion("", v093, older) == older, "unknown identity");
    Check(FillTwo("Host: %s   This game: %s", "0.9.4 beta 2", "0.9.3") == "Host: 0.9.4 beta 2   This game: 0.9.3",
          "both versions named");
    Check(FillTwo("%s could not (%s) %s 100%", "a", "b") == "a could not (b) %s 100%", "only two filled, other % kept");

    // refusal numbers travel on the network: they must never change
    Check(REFUSE_STARTED == 1 && REFUSE_FULL == 2 && REFUSE_VERSION == 3 && REFUSE_DATA == 4 && REFUSE_NAME == 5,
          "refusal numbers are stable");
    Check(REFUSE_NO_ANSWER == 6 && REFUSE_SEND_FAILED == 7 && REFUSE_SECRET == 8, "the join secret's refusal is new, the others keep their numbers");
    Check(REFUSE_DENIED == 9, "the host's player's no is new, the others keep their numbers");

    // the shared capability: a co-op host requires it; ordinary versus is unchanged
    {
        using namespace NetJoin;
        const std::string plain = MakeIdent(2, "0.9.4", "abc");
        const std::string coop = MakeIdent(2, "0.9.4", "abc", kSharedCap);
        Ident i;
        Check(ParseIdent(coop, &i) && i.build == "abc" && i.caps == "C15", "the capability parses off the build");
        Check(ParseIdent(plain, &i) && i.build == "abc" && i.caps.empty(), "a plain identity has none");
        Check(plain == "UAR|2|0.9.4|abc", "a plain identity is exactly as before");
        Check(CheckJoin(plain, plain, true, true) == REFUSE_NONE, "versus host, versus joiner: as before");
        Check(CheckJoin(coop, coop, true, true) == REFUSE_NONE, "co-op host, co-op joiner: admitted");
        Check(CheckJoin(coop, plain, true, true) == REFUSE_VERSION, "co-op host, a joiner without the capability (a two-seat build): refused");
        Check(CheckJoin(plain, coop, true, true) == REFUSE_NONE, "versus host, a co-op joiner: the build matches (its page then sees no co-op session)");
        Check(MakeIdent(2, "0.9.4", "a;b") == "UAR|2|0.9.4|a;b" && ParseIdent(MakeIdent(2, "0.9.4", "a;b"), &i) && i.build == "a;b" && i.caps.empty(),
              "a ';' in a versus build is encoded as before and never read as capabilities");
        Check(MakeIdent(2, "0.9.4;x", "b") == "UAR|2|0.9.4;x|b", "a ';' in a versus version: as before");
        Check(coop == "UAR|2|0.9.4|abc|C15", "the capability is a fourth field");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C4", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the four-seat wire before joins in progress: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C5", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the shared map wire before joins in progress: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C6", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the wire before the targets and routes: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C7", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the wire before the campaign manifest: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C8", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the manifest before the difficulty: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C9", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the difficulty without the chat inside a mission: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C10", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the manifest before the station's movement: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C11", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the manifest without the saved game: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C12", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the wire without the refusal's reason: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C13", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the join without the challenge and the session token: refused");
        Check(CheckJoin(coop, "UAR|2|0.9.4|abc|C14", true, true) == REFUSE_VERSION,
              "co-op host, a joiner of the wire without the pings and the station's turning: refused");
        Check(!ParseIdent("UAR|2|0.9.4|abc|C4|X", &i) && !ParseIdent("UAR|2|0.9.4|abc|", &i) && !ParseIdent("UAR|2|0.9.4|abc|c4", &i),
              "no fifth field, no empty or malformed capabilities");
        Check(HasCap("X,C4", "C4") && !HasCap("C40", "C4") && !HasCap("", "C4"), "capability lists");
    }

    // the capability is per transport attempt and off by default: no exit path leaves it on for an ordinary game
    {
        using namespace NetJoin;
        JoinCaps c;
        Check(!c.shared && c.Caps().empty(), "off by default");
        c.NewAttempt(); c.CoopAttempt();
        Check(c.shared && c.Caps() == kSharedCap, "a co-op attempt carries it");
        c.NewAttempt();
        Check(!c.shared, "a co-op join that found a versus host, then a versus attempt: off");
        c.CoopAttempt(); c.Reset();
        Check(!c.shared, "a failed or abandoned co-op host or join (the transport reset): off");
        c.CoopAttempt(); c.Reset(); c.NewAttempt();
        Check(!c.shared, "the co-op page closed, then ordinary hosting: off");
        c.CoopAttempt(); c.NewAttempt();
        Check(!c.shared && MakeIdent(2, "0.9.4", "abc", c.Caps()) == "UAR|2|0.9.4|abc", "a versus identity after a co-op attempt is the plain one");
    }

    printf("net_join_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
