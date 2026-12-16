// 2026-12-06: the co-op host's router helper, the game's side (src/net_helper_game.h). Adapted in part from
// UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the helper starts with the host's session and stops with it.
// Differences: opt-in, a worker the frame never waits for (its deadline is the worker's own; the frame applies every
// answer whenever it reads them), a bounded wait at quit (src/net_helper.h).

#include "net_helper_game.h"

#include <cstdio>
#include <cstdlib>
#include <memory>

#include "net_helper_worker.h"
#ifdef UA_UPNP
#include "net_helper_upnp.h"
#endif
#ifdef UA_TEST_HOOKS
#include "net_helper_standin.h"
#endif

namespace NetHelpGame
{
namespace
{
using namespace NetHelp;

void Log(const std::string &s)
{
    printf("[UPNP] %s\n", s.c_str());
    fflush(stdout);
}

Lifecycle s_lc;
uint16_t s_port = 0;
std::unique_ptr<Worker> s_worker;   // made at the first question (no thread before the host turns the option on)
bool s_quit = false;

std::unique_ptr<Router> MakeRouter()
{
#ifdef UA_TEST_HOOKS
    // test builds: stand-in gateways under the real exchange (src/net_helper_standin.h), so a scripted run never asks
    // a real router
    if ( const char *t = getenv("UA_TEST_ROUTER") )
    {
        StandInExternalPublic() = true;   // the stand-in's internet address is a documentation one
#ifdef UA_UPNP
        std::vector<StandInIgd::Config> configs;
        if ( StandInSequence::Parse(t, &configs) )
        {
            Log(std::string("the stand-in gateway answers: ") + t);
            return std::unique_ptr<Router>(new StandInSequence(configs, s_port));
        }
#endif
        Log(std::string("UA_TEST_ROUTER=") + t + " is not a stand-in kind: no router");
        return std::unique_ptr<Router>(new StandInRouter(StandInRouter::SI_NONE));
    }
#endif
#ifdef UA_UPNP
    return MakeRouterUpnp();
#else
    return nullptr;
#endif
}

void Apply(Job j, const char *why)
{
    if ( j == JOB_NONE || s_quit )
        return;
    if ( !s_worker )
    {
        if ( j == JOB_REMOVE )
            return;   // nothing was ever asked
        std::unique_ptr<Router> r = MakeRouter();
        if ( !r )
            return;
        uint32_t lease = kLeaseSecs;
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_LEASE=<seconds> asks for a short lease, so a scripted run sees renewals (10..900)
        if ( const char *l = getenv("UA_TEST_LEASE") )
        {
            const long v = strtol(l, nullptr, 10);
            if ( v >= 10 && v <= (long)kLeaseSecs )
                lease = (uint32_t)v;
            Log("test lease: " + std::to_string(lease) + " s");
        }
#endif
        s_worker.reset(new Worker(std::move(r), lease));
    }
    s_worker->SetGeneration(s_lc.gen);
    if ( j == JOB_ASK )
    {
        Log(std::string("asking the router to forward UDP ") + std::to_string(s_port) + " (" + why + ")");
        s_worker->Ask(s_lc.gen, s_port);
    }
    else
    {
        Log(std::string("the forwarding ends (") + why + ")");
        s_worker->Remove();
    }
}

bool BuiltNow()
{
#ifdef UA_UPNP
    return true;
#elif defined(UA_TEST_HOOKS)
    return getenv("UA_TEST_ROUTER") != nullptr;
#else
    return false;
#endif
}
} // namespace

bool Built()
{
    return BuiltNow();
}

bool Option()
{
    return s_lc.option;
}

void SetOption(bool on)
{
    if ( on == s_lc.option )
        return;
    s_lc.built = BuiltNow();
    Log(std::string("the host's option: ") + (on ? "on" : "off"));
    Apply(s_lc.Set(on, s_lc.hosting), on ? "the host turned it on" : "the host turned it off");
}

void HostStarted(uint16_t port)
{
    s_port = port;
    s_lc.built = BuiltNow();
    Apply(s_lc.Set(s_lc.option, true), "the session opened");
}

void HostEnded()
{
    if ( !s_lc.hosting )
        return;
    Apply(s_lc.Set(s_lc.option, false), "the session ended");
}

bool Frame()
{
    // the worker's answers in the order it gave them, whenever this frame comes (also long after: a mission in between
    // changes nothing, no answer is judged by when it is read)
    bool changed = false;
    if ( s_worker )
    {
        Worker::Event e;
        while ( s_worker->Take(&e) )
        {
            if ( !e.reply )
            {
                Log(e.line);
                continue;
            }
            const Outcome o = s_lc.Answered(e.gen, e.r);
            changed = changed || o.changed;
            if ( o.changed )
                Log(std::string("the router: ") + StateName(s_lc.Shown()) + (s_lc.again ? " (the forwarding stopped: asked once more)" : "") +
                    "; internet address reported: " +
                    (e.r.external.empty() ? "none" : Classify(e.r.external) == ADDR_PUBLIC ? "a public one" : "not a public one"));
            Apply(o.job, "the forwarding stopped");
        }
    }
    return changed;
}

bool Again()
{
    return s_lc.again && s_lc.Shown() == ST_ASKING;
}

State Shown()
{
    return BuiltNow() ? s_lc.Shown() : ST_UNAVAILABLE;
}

uint16_t Port()
{
    return s_port;
}

std::string External()
{
    return s_lc.Shown() == ST_FORWARDED ? s_lc.last.external : std::string();
}

std::string RouterLan()
{
    return s_lc.last.lan;
}

void AtQuit()
{
    if ( s_quit )
        return;
    s_quit = true;
    if ( !s_worker )
        return;   // the router was never asked
    const bool held = !s_worker->Idle();
    const bool clean = s_worker->Quit(kQuitWaitMs);
    Worker::Event e;
    while ( s_worker->Take(&e) )
        if ( !e.reply )
            Log(e.line);
    Log(held ? (clean ? "at quit: the router was asked to remove the forwarding" : "at quit: the router did not answer in time (the lease ends the forwarding)")
             : "at quit: nothing to remove");
    s_worker.reset();   // (a thread still in a router call was left behind with its own state: src/net_helper_worker.h)
}
} // namespace NetHelpGame
